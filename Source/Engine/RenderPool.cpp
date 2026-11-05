// Canopy Keys - SoundFont instrument rack for live keys players
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#include "RenderPool.h"
#include "SoundFont.h"
#include <algorithm>
#include <chrono>
#include <cstring>

#if defined(_WIN32)
 #define WIN32_LEAN_AND_MEAN
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#else
 #include <pthread.h>
 #include <sched.h>
#endif

namespace canopy
{
static void makeRealtime()
{
   #if defined(_WIN32)
    SetThreadPriority (GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    // "Pro Audio" MMCSS class, if avrt.dll is present (it is on every desktop Windows).
    if (HMODULE avrt = LoadLibraryW (L"avrt.dll"))
    {
        typedef HANDLE (WINAPI *SetFn) (LPCWSTR, LPDWORD);
        if (auto set = (SetFn) GetProcAddress (avrt, "AvSetMmThreadCharacteristicsW")) { DWORD idx = 0; set (L"Pro Audio", &idx); }
    }
   #else
    // macOS honours this for ordinary users; Linux needs CAP_SYS_NICE and we just carry on if it refuses.
    sched_param sp {};
    const int policy = SCHED_FIFO;
    const int maxP = sched_get_priority_max (policy), minP = sched_get_priority_min (policy);
    sp.sched_priority = minP + (maxP - minP) * 3 / 4;
    pthread_setschedparam (pthread_self(), policy, &sp);
   #endif
}

RenderPool::RenderPool() {}
RenderPool::~RenderPool() { stopWorkers(); }

void RenderPool::setThreads (int total)
{
    total = std::max (1, std::min (total, 8));
    if (total == numThreads) return;
    stopWorkers();
    numThreads = total;
    startWorkers();
}

void RenderPool::prepare (int maxBlockFrames)
{
    if (maxBlockFrames <= maxBlock) return;
    stopWorkers();
    maxBlock = maxBlockFrames;
    startWorkers();
}

void RenderPool::startWorkers()
{
    if (numThreads <= 1 || maxBlock <= 0) return;
    quitting = false;
    workers = std::vector<Worker> ((size_t) numThreads - 1);
    for (int i = 0; i < numThreads - 1; ++i)
    {
        workers[(size_t) i].buffer.assign ((size_t) maxBlock * 2, 0.0f);
        workers[(size_t) i].thread = std::thread ([this, i] { workerMain (i); });
    }
}

void RenderPool::stopWorkers()
{
    if (workers.empty()) return;
    {
        std::lock_guard<std::mutex> lock (m);
        quitting = true;
        generation.fetch_add (1);
    }
    cv.notify_all();
    for (auto& w : workers) if (w.thread.joinable()) w.thread.join();
    workers.clear();
}

void RenderPool::workerMain (int index)
{
    makeRealtime();
    unsigned seen = generation.load();
    for (;;)
    {
        {
            std::unique_lock<std::mutex> lock (m);
            cv.wait (lock, [&] { return generation.load (std::memory_order_acquire) != seen; });
            seen = generation.load (std::memory_order_acquire);
        }
        if (quitting.load()) return;
        auto& buf = workers[(size_t) index].buffer;
        bool mixed = false;
        for (int f = 0; f < jobNumFonts; ++f)
        {
            if (jobFonts[f] == nullptr) continue;
            jobFonts[f]->renderSubset (buf.data(), jobFrames, mixed, index + 1, numThreads);
            mixed = true;
        }
        if (! mixed) std::memset (buf.data(), 0, sizeof (float) * (size_t) jobFrames * 2);
        pending.fetch_sub (1, std::memory_order_acq_rel);
    }
}

void RenderPool::render (SoundFont* const* fonts, int numFonts, float* out, int numFrames)
{
    numFrames = std::min (numFrames, maxBlock > 0 ? maxBlock : numFrames);
    const int nWorkers = (int) workers.size();
    if (nWorkers == 0)
    {
        bool mixed = false;
        for (int f = 0; f < numFonts; ++f) if (fonts[f] != nullptr) { fonts[f]->render (out, numFrames, mixed); mixed = true; }
        if (! mixed) std::memset (out, 0, sizeof (float) * (size_t) numFrames * 2);
        return;
    }

    // Publish the job and wake the workers.
    jobFonts = fonts; jobNumFonts = numFonts; jobFrames = numFrames;
    pending.store (nWorkers, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock (m);
        generation.fetch_add (1, std::memory_order_acq_rel);
    }
    cv.notify_all();

    // Slice 0 on this thread.
    bool mixed = false;
    for (int f = 0; f < numFonts; ++f) if (fonts[f] != nullptr) { fonts[f]->renderSubset (out, numFrames, mixed, 0, numThreads); mixed = true; }
    if (! mixed) std::memset (out, 0, sizeof (float) * (size_t) numFrames * 2);

    // Wait for the workers (they finish within a fraction of the block).
    while (pending.load (std::memory_order_acquire) > 0) std::this_thread::yield();

    for (auto& w : workers)
        for (int i = 0; i < numFrames * 2; ++i) out[i] += w.buffer[(size_t) i];
}
} // namespace canopy
