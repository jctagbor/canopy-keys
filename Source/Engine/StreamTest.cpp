// Canopy Keys - disk-streaming engine test. No JUCE needed:
//   g++ -O2 -std=c++17 -pthread Source/Engine/StreamTest.cpp Source/Engine/SoundFont.cpp Source/Engine/LayerRack.cpp Source/Engine/SampleStore.cpp -o stream_test
//   ./stream_test file.sf2 [bigfile.sf2]
//
// Checks: streamed output is sample-identical to the all-in-RAM engine; no cache misses under
// real-time pacing; resident memory stays near the budget; eviction and re-fetch work; two
// layers on the same file share one cache; a torture run with many voices across the keyboard.
#include "LayerRack.h"
#include "SampleStore.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <thread>
#include <vector>
#include <string>
#include <cstdlib>

using namespace canopy;
static int failures = 0;
#define CHECK(cond, msg) do { if (cond) printf ("  ok   %s\n", msg); else { printf ("  FAIL %s\n", msg); ++failures; } } while (0)

static long rssMB()
{
   #if defined(__linux__)
    std::ifstream f ("/proc/self/statm"); long pages = 0, res = 0; f >> pages >> res; return res * 4096 / 1048576;
   #else
    return 0;   // reported as 0 where /proc is unavailable; the memory checks below use the store's own counters
   #endif
}

static SoundFont* loadRam (const std::string& path, double sr)
{
    std::ifstream in (path, std::ios::binary);
    std::vector<char> bytes ((std::istreambuf_iterator<char> (in)), std::istreambuf_iterator<char>());
    auto* sf = new SoundFont(); std::string err;
    if (! sf->load (bytes.data(), bytes.size(), sr, 128, err)) { printf ("RAM load failed: %s\n", err.c_str()); delete sf; return nullptr; }
    return sf;
}

static SoundFont* loadStream (const std::string& path, double sr, uint32_t preload = 32768)
{
    auto* sf = new SoundFont(); std::string err;
    if (! sf->loadStreaming (path, sr, 128, err, preload)) { printf ("stream load failed: %s\n", err.c_str()); delete sf; return nullptr; }
    return sf;
}

struct Rig
{
    LayerRack rack; std::vector<float> L, R; int block; double sr;
    Rig (double sampleRate, int blockSize) : L ((size_t) blockSize), R ((size_t) blockSize), block (blockSize), sr (sampleRate)
    {
        rack.prepare (sr, block, 128);
        RackSettings rs; rs.master = 1.0f; rs.padSilent = false; rack.setRackSettings (rs);
    }
    void put (int layer, SoundFont* f) { rack.post (layer, f); rack.installPending(); }
    void run (const MidiEvent* ev, int n) { rack.installPending(); rack.render (L.data(), R.data(), block, ev, n); }
};

int main (int argc, char** argv)
{
    if (argc < 2) { printf ("usage: stream_test file.sf2 [bigfile.sf2]\n"); return 2; }
    const std::string path = argv[1];
    const double sr = 48000.0; const int block = 256;
    SampleStore::setGlobalBudgetBytes ((size_t) 512 * 1048576);

    // ---------------------------------------------------------------- 1. identity vs RAM engine
    printf ("1. Streamed audio == RAM audio (%s)\n", path.c_str());
    {
        Rig a (sr, block), b (sr, block);
        SoundFont* ram = loadRam (path, sr);
        SoundFont* st = loadStream (path, sr);
        if (! ram || ! st) return 1;
        printf ("  presets %d / %d, pinned %.1f MB, store resident %.1f MB\n", ram->numPresets(), st->numPresets(), st->sampleStore()->pinnedBytes() / 1048576.0, st->resident() / 1048576.0);
        CHECK (ram->numPresets() == st->numPresets(), "same preset list");
        a.put (0, ram); b.put (0, st);
        // Pre-warm: make the stream engine have everything it needs so the comparison is about math, not timing.
        std::vector<MidiEvent> chord = { {0,0x90,48,100}, {0,0x90,55,100}, {0,0x90,64,100}, {0,0x90,67,100}, {0,0x90,72,100} };
        double diff = 0, energy = 0; int blocks = (int) (sr / block) * 4;   // 4 s, well past the preload and into loops
        a.run (chord.data(), (int) chord.size()); b.run (chord.data(), (int) chord.size());
        for (int i = 0; i < blocks; ++i)
        {
            if (i % 20 == 0) st->sampleStore()->waitUntilIdle();   // simulate "disk keeps up"; the pacing test below checks it really does
            a.run (nullptr, 0); b.run (nullptr, 0);
            for (int n = 0; n < block; ++n) { diff += std::fabs (a.L[(size_t) n] - b.L[(size_t) n]) + std::fabs (a.R[(size_t) n] - b.R[(size_t) n]); energy += std::fabs (a.L[(size_t) n]) + std::fabs (a.R[(size_t) n]); }
            if (i == blocks / 2) { MidiEvent off[5]; for (int k = 0; k < 5; ++k) { off[k] = chord[(size_t) k]; off[k].status = 0x80; } a.run (off, 5); b.run (off, 5); }
        }
        printf ("  energy %.1f, abs diff %.6f (%.2e relative), misses %u\n", energy, diff, diff / (energy + 1e-9), st->missCount());
        CHECK (energy > 10.0, "reference produced audio");
        CHECK (diff / (energy + 1e-9) < 1e-5, "streamed output matches RAM engine (sample-identical within float rounding)");
        CHECK (st->missCount() == 0, "no cache misses during identity run");
        a.put (0, nullptr); b.put (0, nullptr); delete a.rack.collectRetired (0); delete b.rack.collectRetired (0);
    }

    // ---------------------------------------------------------------- 2. real-time pacing, no waits
    printf ("2. Real-time pacing: play for 6 s with no help from the test\n");
    {
        Rig r (sr, block);
        SoundFont* st = loadStream (path, sr);
        r.put (0, st);
        const auto blockDur = std::chrono::duration<double> (block / sr);
        auto next = std::chrono::steady_clock::now();
        int blocks = (int) (sr / block) * 6, note = 36; double worstUs = 0;
        for (int i = 0; i < blocks; ++i)
        {
            MidiEvent ev[2]; int n = 0;
            if (i % 12 == 0) { ev[n++] = { 0, 0x90, (uint8_t) note, 100 }; if (note > 40) ev[n++] = { 0, 0x80, (uint8_t) (note - 7), 0 }; note = 36 + (note - 36 + 5) % 48; }
            const auto t0 = std::chrono::steady_clock::now();
            r.run (ev, n);
            worstUs = std::max (worstUs, std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now() - t0).count());
            next += std::chrono::duration_cast<std::chrono::steady_clock::duration> (blockDur);
            std::this_thread::sleep_until (next);
        }
        printf ("  misses %u, worst block %.0f us of %.0f us budget, resident %.1f MB, voices %d\n", st->missCount(), worstUs, block / sr * 1e6, st->resident() / 1048576.0, r.rack.activeVoices());
        CHECK (st->missCount() == 0, "zero misses under real-time pacing");
        CHECK (worstUs < block / sr * 1e6, "every block rendered inside its deadline");
        r.put (0, nullptr); delete r.rack.collectRetired (0);
    }

    // ---------------------------------------------------------------- 3. shared cache
    printf ("3. Two layers, same file -> one cache\n");
    {
        Rig r (sr, block);
        SoundFont* s1 = loadStream (path, sr); SoundFont* s2 = loadStream (path, sr);
        CHECK (s1->sampleStore() == s2->sampleStore(), "both layers share the SampleStore");
        const size_t before = SampleStore::globalResidentBytes();
        r.put (0, s1); r.put (1, s2);
        CHECK (SampleStore::globalResidentBytes() == before, "second layer added no sample memory");
        r.put (0, nullptr); r.put (1, nullptr); delete r.rack.collectRetired (0); delete r.rack.collectRetired (1);
    }

    // ---------------------------------------------------------------- 4. big font (optional): memory, budget, eviction, torture
    if (argc > 2)
    {
        const std::string big = argv[2];
        printf ("4. Big font: %s\n", big.c_str());
        const long rss0 = rssMB();
        auto t0 = std::chrono::steady_clock::now();
        SoundFont* st = loadStream (big, sr);
        if (! st) return 1;
        const double loadMs = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
        std::ifstream f (big, std::ios::binary | std::ios::ate); const double fileMB = (double) f.tellg() / 1048576.0;
        printf ("  file %.0f MB, loaded in %.0f ms, %d presets, pinned %.0f MB, process RSS %ld -> %ld MB\n", fileMB, loadMs, st->numPresets(), st->sampleStore()->pinnedBytes() / 1048576.0, rss0, rssMB());
        CHECK (st->sampleStore()->pinnedBytes() < (size_t) (fileMB * 0.35 * 1048576), "pinned memory < 35% of file size");
        if (rssMB() > 0) CHECK (rssMB() - rss0 < (long) (fileMB * 0.5), "process memory grew by < half the file size");

        const size_t budgetMB = getenv ("BUDGET_MB") ? (size_t) atoi (getenv ("BUDGET_MB")) : 256;
        SampleStore::setGlobalBudgetBytes (budgetMB * 1048576);
        Rig r (sr, block); r.put (0, st);
        // Torture: sustain-pedal style, 6 notes/s sweeping the keyboard, 20 s, real-time paced. Pianos
        // fire several voices per note; this builds up well over a hundred voices.
        const auto blockDur = std::chrono::duration<double> (block / sr);
        auto next = std::chrono::steady_clock::now();
        const int blocks = (int) (sr / block) * 20; int note = 30, held = 0; double worstUs = 0; int maxVoices = 0; size_t maxResident = 0;
        MidiEvent ped { 0, 0xB0, 64, 127 }; r.run (&ped, 1);
        for (int i = 0; i < blocks; ++i)
        {
            MidiEvent ev[2]; int n = 0;
            if (i % 31 == 0) { ev[n++] = { 0, 0x90, (uint8_t) note, (uint8_t) (60 + (note * 7) % 60) }; ev[n++] = { 0, 0x80, (uint8_t) note, 0 }; note = 30 + (note - 30 + 7) % 66; ++held; }
            if (i % ((int) (sr / block) * 4) == 0 && i > 0) { MidiEvent up { 0, 0xB0, 64, 0 }, dn { 1, 0xB0, 64, 127 }; MidiEvent pp[2] = { up, dn }; r.run (pp, 2); }
            const auto s0 = std::chrono::steady_clock::now();
            r.run (ev, n);
            worstUs = std::max (worstUs, std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now() - s0).count());
            maxVoices = std::max (maxVoices, r.rack.activeVoices());
            maxResident = std::max (maxResident, SampleStore::globalResidentBytes());
            next += std::chrono::duration_cast<std::chrono::steady_clock::duration> (blockDur);
            std::this_thread::sleep_until (next);
        }
        printf ("  notes %d, peak voices %d, misses %u, worst block %.0f us (budget %.0f), peak resident %.0f MB (budget %zu, pinned %.0f), RSS %ld MB\n",
                held, maxVoices, st->missCount(), worstUs, block / sr * 1e6, maxResident / 1048576.0, budgetMB, st->sampleStore()->pinnedBytes() / 1048576.0, rssMB());
        CHECK (st->missCount() == 0, "zero misses in 20 s torture run");
        CHECK (worstUs < block / sr * 1e6, "every torture block inside its deadline");
        CHECK (maxResident < std::max (budgetMB * 1048576, st->sampleStore()->pinnedBytes()) + (size_t) 48 * 1048576, "resident memory stayed near budget (eviction works)");
        // Eviction really released pages: after silence, resident should drift back toward pinned.
        r.rack.panic(); r.run (nullptr, 0);
        std::this_thread::sleep_for (std::chrono::milliseconds (2500));
        for (int i = 0; i < 20; ++i) { std::this_thread::sleep_for (std::chrono::milliseconds (50)); }
        printf ("  resident after 3 s of silence: %.0f MB\n", SampleStore::globalResidentBytes() / 1048576.0);
        r.put (0, nullptr); delete r.rack.collectRetired (0);
        CHECK (SampleStore::globalResidentBytes() == 0, "all pages freed when the font is unloaded");
    }

    // ---------------------------------------------------------------- 5. multi-core rendering
    printf ("5. Multi-core rendering: identical output, less time per block\n");
    {
        const std::string f = argc > 2 ? argv[2] : path;
        auto timeIt = [&] (int threads, std::vector<float>& capture) -> double
        {
            Rig r (sr, block);
            r.rack.setRenderThreads (threads);
            for (int l = 0; l < 4; ++l) r.put (l, loadStream (f, sr));
            std::vector<MidiEvent> chord;
            for (int n = 36; n < 84; n += 2) chord.push_back ({ 0, 0x90, (uint8_t) n, 100 });
            r.run (chord.data(), (int) chord.size());
            for (int l = 0; l < 4; ++l) r.rack.peek (l)->sampleStore()->waitUntilIdle();
            for (int i = 0; i < 40; ++i) r.run (nullptr, 0);   // settle: all voices well into sustain, pages resident
            const int blocks = 300; double total = 0;
            capture.clear();
            for (int i = 0; i < blocks; ++i)
            {
                const auto t0 = std::chrono::steady_clock::now();
                r.run (nullptr, 0);
                total += std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now() - t0).count();
                if (i < 20) capture.insert (capture.end(), r.L.begin(), r.L.end());
            }
            printf ("  %d thread(s): %d voices, %.0f us per block (budget %.0f)\n", threads, r.rack.activeVoices(), total / blocks, block / sr * 1e6);
            for (int l = 0; l < 4; ++l) { r.put (l, nullptr); delete r.rack.collectRetired (l); }
            return total / blocks;
        };
        std::vector<float> one, many;
        const double t1 = timeIt (1, one);
        const int hw = (int) std::max (2u, std::min (4u, std::thread::hardware_concurrency()));
        const double tn = timeIt (hw, many);
        double d = 0; for (size_t i = 0; i < one.size() && i < many.size(); ++i) d += std::fabs (one[i] - many[i]);
        CHECK (one.size() == many.size() && d < 1e-6, "multi-core output identical to single-core");
        CHECK (hw < 2 || tn < t1 * 0.8, "multi-core render is at least 20% faster");
    }

    // ---------------------------------------------------------------- 6. concert: every file given, one per layer, tight buffer
    if (argc > 3)
    {
        const int cBlock = 128; const double cSr = 48000.0;
        printf ("6. Concert: %d layers at %d samples / %.0f kHz, 30 s, real-time paced\n", argc - 1, cBlock, cSr / 1000);
        SampleStore::setGlobalBudgetBytes ((size_t) 768 * 1048576);
        Rig r (cSr, cBlock);
        r.rack.setRenderThreads (getenv ("THREADS") ? atoi (getenv ("THREADS")) : (int) std::max (1u, std::min (4u, std::thread::hardware_concurrency())));
        std::vector<SoundFont*> fonts;
        std::vector<std::pair<double,int>> slow;   // (us, block) of blocks over budget
        const long rss0 = rssMB();
        for (int i = 1; i < argc && i <= LayerRack::kMaxLayers; ++i) { auto* f = loadStream (argv[i], cSr); if (! f) return 1; fonts.push_back (f); r.put (i - 1, f); }
        printf ("  loaded %zu fonts, pinned %.0f MB total, RSS %ld -> %ld MB\n", fonts.size(), SampleStore::globalPinnedBytes() / 1048576.0, rss0, rssMB());
        // A worship-style progression: 4-note chords in the left hand + melody on top, pedal down per chord.
        const int chords[4][4] = { {48,55,60,64}, {53,57,60,65}, {45,52,57,60}, {43,50,55,59} };
        const auto blockDur = std::chrono::duration<double> (cBlock / cSr);
        auto next = std::chrono::steady_clock::now();
        const int blocks = (int) (cSr / cBlock) * 30; const int perChord = (int) (cSr / cBlock) * 2;
        double worstUs = 0, totalUs = 0; int maxVoices = 0; int chordIdx = 0; int melody = 72;
        for (int i = 0; i < blocks; ++i)
        {
            std::vector<MidiEvent> ev;
            if (i % perChord == 0)
            {
                ev.push_back ({ 0, 0xB0, 64, 0 });
                for (int k = 0; k < 4; ++k) ev.push_back ({ 0, 0x80, (uint8_t) chords[(chordIdx + 3) % 4][k], 0 });
                for (int k = 0; k < 4; ++k) ev.push_back ({ 1, 0x90, (uint8_t) chords[chordIdx % 4][k], (uint8_t) (70 + k * 5) });
                ev.push_back ({ 2, 0xB0, 64, 127 });
                ++chordIdx;
            }
            if (i % (perChord / 4) == 0) { ev.push_back ({ 0, 0x80, (uint8_t) melody, 0 }); melody = 72 + (melody - 72 + 2) % 12; ev.push_back ({ 0, 0x90, (uint8_t) melody, 95 }); }
            const auto s0 = std::chrono::steady_clock::now();
            r.run (ev.data(), (int) ev.size());
            const double us = std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now() - s0).count();
            worstUs = std::max (worstUs, us); totalUs += us;
            if (us > cBlock / cSr * 1e6) slow.push_back ({ us, i });
            maxVoices = std::max (maxVoices, r.rack.activeVoices());
            next += std::chrono::duration_cast<std::chrono::steady_clock::duration> (blockDur);
            std::this_thread::sleep_until (next);
        }
        unsigned misses = 0; for (auto* f : fonts) misses += f->missCount();
        printf ("  peak voices %d, misses %u, avg block %.0f us, worst %.0f us (budget %.0f), resident %.0f MB, RSS %ld MB\n",
                maxVoices, misses, totalUs / blocks, worstUs, cBlock / cSr * 1e6, SampleStore::globalResidentBytes() / 1048576.0, rssMB());
        for (auto& sl : slow) printf ("    over budget: block %d at %.1f s took %.0f us\n", sl.second, sl.second * cBlock / cSr, sl.first);
        CHECK (misses == 0, "concert: zero dropouts");
        CHECK (worstUs < cBlock / cSr * 1e6, "concert: every 128-sample block inside 2.7 ms");
        for (size_t i = 0; i < fonts.size(); ++i) { r.put ((int) i, nullptr); delete r.rack.collectRetired ((int) i); }
    }

    printf ("%s (%d failures)\n", failures == 0 ? "ALL PASSED" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
