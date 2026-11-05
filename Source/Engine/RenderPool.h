// Canopy Keys - SoundFont instrument rack for live keys players
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.
//
// RenderPool: renders the voices of all loaded layers across several CPU cores.
// Voices are independent, so each thread takes every Nth voice of every layer into its own
// buffer; the audio thread renders slice 0 itself, waits for the others, and sums.
// Workers sleep on a condition variable between blocks (no idle spinning) and run at
// real-time priority where the OS allows it.

#pragma once
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

namespace canopy
{
class SoundFont;

class RenderPool
{
public:
    RenderPool();
    ~RenderPool();

    // Number of threads that will render (including the audio thread). 1 = no workers.
    void setThreads (int total);
    int  threads() const { return numThreads; }
    void prepare (int maxBlockFrames);

    // Renders `numFonts` fonts into `out` (interleaved stereo, overwritten). Audio thread only.
    void render (SoundFont* const* fonts, int numFonts, float* out, int numFrames);

private:
    struct Worker
    {
        std::thread thread;
        std::vector<float> buffer;      // interleaved stereo scratch
    };
    void workerMain (int index);
    void stopWorkers();
    void startWorkers();

    int numThreads = 1;
    int maxBlock = 0;
    std::vector<Worker> workers;

    // job
    std::mutex m;
    std::condition_variable cv;
    std::atomic<unsigned> generation { 0 };
    std::atomic<int> pending { 0 };
    std::atomic<bool> quitting { false };
    SoundFont* const* jobFonts = nullptr;
    int jobNumFonts = 0;
    int jobFrames = 0;
};
} // namespace canopy
