// Canopy Keys - SoundFont instrument rack for live keys players
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.
//
// SampleStore: direct-from-disk sample streaming for one .sf2 file.
//
// The file's sample pool is divided into pages of 16384 frames (32 KB of 16-bit audio, plus one
// guard frame so linear interpolation never crosses a page). Pages that hold the first part of
// every sample are "pinned" in RAM when the font loads, so a note can start instantly. Everything
// else is read on demand by a background disk thread, ahead of each playing voice. A global
// memory budget evicts the least recently used unpinned pages.
//
// One SampleStore per file path, shared by every SoundFont (layer, plugin instance) that uses it.
//
// Thread model:
//   audio threads   -> resolve() / request() / touch: atomics only, never block, never allocate
//   loader thread   -> open(), pinRange(): may block on disk
//   disk thread     -> serves requests, evicts, frees retired pages after a grace period

#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace canopy
{
class SampleStore
{
public:
    static constexpr unsigned kPageShift  = 14;
    static constexpr unsigned kPageFrames = 1u << kPageShift;
    static constexpr unsigned kPageMask   = kPageFrames - 1u;
    static constexpr size_t   kPageBytes  = (kPageFrames + 1) * sizeof (int16_t);

    // Returns the store for this path (shared if already open). Fails if the file can't be opened.
    static std::shared_ptr<SampleStore> open (const std::string& path, std::string& error);
    ~SampleStore();

    const std::string& path() const { return filePath; }

    // --- loader thread -------------------------------------------------------
    // Called once the .sf2 header has been parsed: where the sample pool lives in the file.
    // Returns false if another opener already set a different layout (file changed on disk).
    bool setSampleRegion (uint64_t offsetBytes, uint32_t frameCount, std::string& error);
    // Synchronously read and pin the pages covering [firstFrame, firstFrame + numFrames).
    void pinRange (uint32_t firstFrame, uint32_t numFrames);
    uint32_t frameCount() const { return numFrames; }

    // --- audio thread ---------------------------------------------------------
    // Page data (kPageFrames + 1 shorts) if resident, else nullptr. Marks the page as recently used.
    const int16_t* resolve (uint32_t page);
    // Ask the disk thread to bring a page in. Cheap and idempotent.
    void request (uint32_t page);
    bool isResident (uint32_t page) const;
    unsigned pagesFor (uint32_t frames) const { return (frames + kPageFrames - 1) >> kPageShift; }

    // --- settings / stats (any thread) --------------------------------------
    static void setGlobalBudgetBytes (size_t bytes);
    static size_t globalBudgetBytes();
    static size_t globalResidentBytes();
    static size_t globalPinnedBytes();
    static unsigned globalMisses();        // audio-thread reads of a non-resident page (the audible kind)
    static void addMisses (unsigned n);
    size_t residentBytes() const { return residentPages.load() * kPageBytes; }
    size_t pinnedBytes() const { return pinnedPages.load() * kPageBytes; }
    unsigned pendingRequests() const;
    // Tests: block until the disk thread has nothing queued.
    void waitUntilIdle (int timeoutMs = 5000);

private:
    explicit SampleStore (const std::string& path, std::FILE* f);
    void diskThreadMain();
    bool readPage (uint32_t page, int16_t* dest);
    void evictIfOverBudget();
    void freeGraveyard (bool all);

    enum State : uint8_t { Empty = 0, Requested, Loading, Resident };
    struct Page
    {
        std::atomic<const int16_t*> data { nullptr };
        std::atomic<uint8_t> state { Empty };
        std::atomic<uint32_t> lastTouch { 0 };
        std::atomic<bool> pinned { false };
    };

    // Bounded multi-producer / single-consumer queue of page indices (Vyukov).
    struct Queue
    {
        explicit Queue (size_t capacityPow2);
        bool push (uint32_t v);
        bool pop (uint32_t& v);
        size_t approxSize() const;
        struct Cell { std::atomic<size_t> seq; uint32_t value; };
        std::vector<Cell> cells;
        size_t mask;
        alignas (64) std::atomic<size_t> enqueuePos { 0 };
        alignas (64) std::atomic<size_t> dequeuePos { 0 };
    };

    std::string filePath;
    std::FILE* file = nullptr;
    std::mutex fileLock;
    uint64_t sampleOffsetBytes = 0;
    uint32_t numFrames = 0;
    std::atomic<bool> layoutSet { false };

    std::vector<Page> pages;          // sized in setSampleRegion; never resized afterwards
    std::atomic<size_t> numPages { 0 };
    Queue requests { 8192 };
    std::atomic<uint32_t> tick { 1 };  // advanced by the disk thread (~every 10 ms)
    std::atomic<size_t> residentPages { 0 }, pinnedPages { 0 };
    std::atomic<unsigned> queued { 0 };

    struct Grave { const int16_t* data; uint32_t tick; };
    std::vector<Grave> graveyard;      // disk thread only
    size_t evictCursor = 0;            // disk thread only

    std::thread disk;
    std::atomic<bool> stop { false };
};
} // namespace canopy
