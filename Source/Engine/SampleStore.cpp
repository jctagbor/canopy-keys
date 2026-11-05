// Canopy Keys - SoundFont instrument rack for live keys players
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#include "SampleStore.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <map>

#if defined(_WIN32)
 #define WIN32_LEAN_AND_MEAN
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace canopy
{
// ---------------------------------------------------------------- globals
static std::atomic<size_t> gBudgetBytes { (size_t) 1024 * 1024 * 1024 };
static std::atomic<size_t> gResidentPages { 0 };
static std::atomic<size_t> gPinnedPages { 0 };
static std::atomic<unsigned> gMisses { 0 };
static std::mutex gRegistryLock;
static std::map<std::string, std::weak_ptr<SampleStore>>& registry() { static std::map<std::string, std::weak_ptr<SampleStore>> r; return r; }

void SampleStore::setGlobalBudgetBytes (size_t b) { gBudgetBytes.store (b < (size_t) 64 * 1024 * 1024 ? (size_t) 64 * 1024 * 1024 : b); }
size_t SampleStore::globalBudgetBytes()           { return gBudgetBytes.load(); }
size_t SampleStore::globalResidentBytes()         { return gResidentPages.load() * kPageBytes; }
size_t SampleStore::globalPinnedBytes()           { return gPinnedPages.load() * kPageBytes; }
unsigned SampleStore::globalMisses()              { return gMisses.load(); }
void SampleStore::addMisses (unsigned n)          { if (n) gMisses.fetch_add (n); }

// ---------------------------------------------------------------- file helpers
static std::FILE* openRead (const std::string& utf8Path)
{
   #if defined(_WIN32)
    const int n = MultiByteToWideChar (CP_UTF8, 0, utf8Path.c_str(), -1, nullptr, 0);
    std::wstring w ((size_t) (n > 0 ? n : 1), L'\0');
    if (n > 0) MultiByteToWideChar (CP_UTF8, 0, utf8Path.c_str(), -1, &w[0], n);
    return _wfopen (w.c_str(), L"rb");
   #else
    return std::fopen (utf8Path.c_str(), "rb");
   #endif
}

static bool seekTo (std::FILE* f, uint64_t pos)
{
   #if defined(_WIN32)
    return _fseeki64 (f, (long long) pos, SEEK_SET) == 0;
   #else
    return fseeko (f, (off_t) pos, SEEK_SET) == 0;
   #endif
}

// ---------------------------------------------------------------- queue
SampleStore::Queue::Queue (size_t capacityPow2) : cells (capacityPow2), mask (capacityPow2 - 1)
{
    for (size_t i = 0; i < capacityPow2; ++i) cells[i].seq.store (i, std::memory_order_relaxed);
}

bool SampleStore::Queue::push (uint32_t v)
{
    size_t pos = enqueuePos.load (std::memory_order_relaxed);
    for (;;)
    {
        Cell& c = cells[pos & mask];
        const size_t seq = c.seq.load (std::memory_order_acquire);
        const intptr_t dif = (intptr_t) seq - (intptr_t) pos;
        if (dif == 0)
        {
            if (enqueuePos.compare_exchange_weak (pos, pos + 1, std::memory_order_relaxed)) { c.value = v; c.seq.store (pos + 1, std::memory_order_release); return true; }
        }
        else if (dif < 0) return false;   // full
        else pos = enqueuePos.load (std::memory_order_relaxed);
    }
}

bool SampleStore::Queue::pop (uint32_t& v)
{
    size_t pos = dequeuePos.load (std::memory_order_relaxed);
    for (;;)
    {
        Cell& c = cells[pos & mask];
        const size_t seq = c.seq.load (std::memory_order_acquire);
        const intptr_t dif = (intptr_t) seq - (intptr_t) (pos + 1);
        if (dif == 0)
        {
            if (dequeuePos.compare_exchange_weak (pos, pos + 1, std::memory_order_relaxed)) { v = c.value; c.seq.store (pos + mask + 1, std::memory_order_release); return true; }
        }
        else if (dif < 0) return false;   // empty
        else pos = dequeuePos.load (std::memory_order_relaxed);
    }
}

size_t SampleStore::Queue::approxSize() const
{
    const size_t e = enqueuePos.load (std::memory_order_relaxed), d = dequeuePos.load (std::memory_order_relaxed);
    return e > d ? e - d : 0;
}

// ---------------------------------------------------------------- lifecycle
std::shared_ptr<SampleStore> SampleStore::open (const std::string& path, std::string& error)
{
    std::lock_guard<std::mutex> lock (gRegistryLock);
    auto& reg = registry();
    if (auto it = reg.find (path); it != reg.end())
        if (auto existing = it->second.lock()) return existing;

    std::FILE* f = openRead (path);
    if (f == nullptr) { error = "Could not open file"; return nullptr; }
    std::shared_ptr<SampleStore> store (new SampleStore (path, f));
    reg[path] = store;
    return store;
}

SampleStore::SampleStore (const std::string& p, std::FILE* f) : filePath (p), file (f)
{
    disk = std::thread ([this] { diskThreadMain(); });
}

SampleStore::~SampleStore()
{
    stop = true;
    if (disk.joinable()) disk.join();
    {
        std::lock_guard<std::mutex> lock (gRegistryLock);
        auto& reg = registry();
        if (auto it = reg.find (filePath); it != reg.end() && it->second.expired()) reg.erase (it);
    }
    freeGraveyard (true);
    for (auto& pg : pages)
    {
        if (const int16_t* d = pg.data.exchange (nullptr))
        {
            delete[] d;
            gResidentPages.fetch_sub (1);
            if (pg.pinned.load()) gPinnedPages.fetch_sub (1);
        }
    }
    if (file != nullptr) std::fclose (file);
}

bool SampleStore::setSampleRegion (uint64_t offsetBytes, uint32_t frames, std::string& error)
{
    if (layoutSet.load (std::memory_order_acquire))
    {
        if (offsetBytes != sampleOffsetBytes || frames != numFrames) { error = "File changed on disk since it was first loaded - restart to reload it"; return false; }
        return true;
    }
    sampleOffsetBytes = offsetBytes;
    numFrames = frames;
    const size_t n = ((size_t) frames + kPageFrames - 1) >> kPageShift;
    pages = std::vector<Page> (n);
    numPages.store (n, std::memory_order_release);
    layoutSet.store (true, std::memory_order_release);
    return true;
}

bool SampleStore::readPage (uint32_t page, int16_t* dest)
{
    const uint64_t firstFrame = (uint64_t) page << kPageShift;
    if (firstFrame >= numFrames) return false;
    const uint64_t want = std::min<uint64_t> (kPageFrames + 1, numFrames - firstFrame);   // + guard frame
    std::lock_guard<std::mutex> lock (fileLock);
    if (! seekTo (file, sampleOffsetBytes + firstFrame * sizeof (int16_t))) return false;
    const size_t got = std::fread (dest, sizeof (int16_t), (size_t) want, file);
    if (got < want) std::memset (dest + got, 0, (size_t) (kPageFrames + 1 - got) * sizeof (int16_t));
    return got > 0;
}

void SampleStore::pinRange (uint32_t firstFrame, uint32_t frames)
{
    if (! layoutSet.load (std::memory_order_acquire) || frames == 0) return;
    const uint64_t last = std::min<uint64_t> ((uint64_t) firstFrame + frames - 1, numFrames ? numFrames - 1 : 0);
    for (uint64_t pg = firstFrame >> kPageShift; pg <= (last >> kPageShift) && pg < pages.size(); ++pg)
    {
        Page& p = pages[(size_t) pg];
        if (! p.pinned.exchange (true)) { pinnedPages.fetch_add (1); gPinnedPages.fetch_add (1); }
        if (p.data.load (std::memory_order_acquire) != nullptr) continue;
        // Claim it from whatever state the disk thread left it in.
        uint8_t st = p.state.load();
        if (st == Loading) { continue; }   // disk thread is on it; it will become resident shortly
        auto* buf = new int16_t[kPageFrames + 1];
        if (! readPage ((uint32_t) pg, buf)) { delete[] buf; continue; }
        const int16_t* expected = nullptr;
        if (p.data.compare_exchange_strong (expected, buf, std::memory_order_acq_rel))
        {
            p.state.store (Resident, std::memory_order_release);
            residentPages.fetch_add (1); gResidentPages.fetch_add (1);
        }
        else delete[] buf;   // raced with the disk thread; theirs won
    }
}

// ---------------------------------------------------------------- audio thread
const int16_t* SampleStore::resolve (uint32_t page)
{
    if (page >= numPages.load (std::memory_order_acquire)) return nullptr;
    Page& p = pages[page];
    const int16_t* d = p.data.load (std::memory_order_acquire);
    if (d != nullptr) p.lastTouch.store (tick.load (std::memory_order_relaxed), std::memory_order_relaxed);
    return d;
}

bool SampleStore::isResident (uint32_t page) const
{
    return page < numPages.load (std::memory_order_acquire) && pages[page].data.load (std::memory_order_acquire) != nullptr;
}

void SampleStore::request (uint32_t page)
{
    if (page >= numPages.load (std::memory_order_acquire)) return;
    Page& p = pages[page];
    if (p.data.load (std::memory_order_acquire) != nullptr) { p.lastTouch.store (tick.load (std::memory_order_relaxed), std::memory_order_relaxed); return; }
    uint8_t expected = Empty;
    if (p.state.compare_exchange_strong (expected, Requested, std::memory_order_acq_rel))
    {
        if (requests.push (page)) queued.fetch_add (1, std::memory_order_relaxed);
        else p.state.store (Empty, std::memory_order_release);   // queue full; the next block retries
    }
}

unsigned SampleStore::pendingRequests() const { return queued.load (std::memory_order_relaxed); }

void SampleStore::waitUntilIdle (int timeoutMs)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds (timeoutMs);
    while (queued.load() > 0 && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for (std::chrono::milliseconds (1));
}

// ---------------------------------------------------------------- disk thread
void SampleStore::diskThreadMain()
{
    auto lastTick = std::chrono::steady_clock::now();
    while (! stop.load (std::memory_order_relaxed))
    {
        bool didWork = false;
        uint32_t page;
        int served = 0;
        while (served < 64 && requests.pop (page))
        {
            queued.fetch_sub (1, std::memory_order_relaxed);
            ++served;
            if (page >= pages.size()) continue;
            Page& p = pages[page];
            uint8_t expected = Requested;
            if (! p.state.compare_exchange_strong (expected, Loading)) continue;   // already resident / pinned meanwhile
            auto* buf = new int16_t[kPageFrames + 1];
            if (readPage (page, buf))
            {
                const int16_t* none = nullptr;
                if (p.data.compare_exchange_strong (none, buf, std::memory_order_acq_rel))
                {
                    p.lastTouch.store (tick.load (std::memory_order_relaxed), std::memory_order_relaxed);
                    p.state.store (Resident, std::memory_order_release);
                    residentPages.fetch_add (1); gResidentPages.fetch_add (1);
                }
                else { delete[] buf; p.state.store (Resident, std::memory_order_release); }
            }
            else { delete[] buf; p.state.store (Empty, std::memory_order_release); }
            didWork = true;
        }

        const auto now = std::chrono::steady_clock::now();
        if (now - lastTick >= std::chrono::milliseconds (10))
        {
            tick.fetch_add (1, std::memory_order_relaxed);
            lastTick = now;
            evictIfOverBudget();
            freeGraveyard (false);
        }
        if (! didWork) std::this_thread::sleep_for (std::chrono::microseconds (500));
    }
}

void SampleStore::evictIfOverBudget()
{
    const size_t budgetPages = gBudgetBytes.load() / kPageBytes;
    if (gResidentPages.load() <= budgetPages || pages.empty()) return;
    const uint32_t now = tick.load (std::memory_order_relaxed);
    // Pages untouched for ~2 s are candidates (200 ticks of 10 ms). Scan a bounded window per call.
    const uint32_t oldAge = 200;
    size_t scanned = 0;
    while (scanned < 4096 && gResidentPages.load() > budgetPages)
    {
        Page& p = pages[evictCursor];
        evictCursor = (evictCursor + 1) % pages.size();
        ++scanned;
        if (p.pinned.load (std::memory_order_relaxed)) continue;
        if (p.state.load (std::memory_order_acquire) != Resident) continue;
        if (now - p.lastTouch.load (std::memory_order_relaxed) < oldAge) continue;
        uint8_t expected = Resident;
        if (! p.state.compare_exchange_strong (expected, Empty)) continue;
        if (const int16_t* d = p.data.exchange (nullptr, std::memory_order_acq_rel))
        {
            graveyard.push_back ({ d, now });
            residentPages.fetch_sub (1); gResidentPages.fetch_sub (1);
        }
    }
}

void SampleStore::freeGraveyard (bool all)
{
    // A voice that fetched the pointer just before eviction finishes its block long before 20 ticks (200 ms).
    const uint32_t now = tick.load (std::memory_order_relaxed);
    auto keep = std::remove_if (graveyard.begin(), graveyard.end(), [&] (const Grave& g)
    {
        if (all || now - g.tick >= 20) { delete[] g.data; return true; }
        return false;
    });
    graveyard.erase (keep, graveyard.end());
}
} // namespace canopy

// tsf.h (C linkage) calls this from the voice renderer.
extern "C" const short* tsf_canopy_resolve_page (void* provider, unsigned int pageIndex)
{
    return static_cast<canopy::SampleStore*> (provider)->resolve (pageIndex);
}
