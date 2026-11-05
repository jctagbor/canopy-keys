// Canopy Keys - headless engine test. No JUCE needed:
//   g++ -O2 -std=c++17 Source/Engine/EngineTest.cpp Source/Engine/SoundFont.cpp Source/Engine/LayerRack.cpp -o engine_test
//   ./engine_test path/to/some.sf2
#include "LayerRack.h"
#include <cstdio>
#include <cmath>
#include <fstream>
#include <vector>
#include <string>
#include <chrono>

using namespace canopy;

static int failures = 0;
#define CHECK(cond, msg) do { if (cond) printf("  ok   %s\n", msg); else { printf("  FAIL %s\n", msg); ++failures; } } while (0)

static SoundFont* loadFont (const std::string& path, double sr)
{
    std::ifstream in (path, std::ios::binary);
    if (! in) { printf ("cannot open %s\n", path.c_str()); return nullptr; }
    std::vector<char> bytes ((std::istreambuf_iterator<char> (in)), std::istreambuf_iterator<char>());
    auto* sf = new SoundFont();
    std::string err;
    if (! sf->load (bytes.data(), bytes.size(), sr, 128, err)) { printf ("load failed: %s\n", err.c_str()); delete sf; return nullptr; }
    sf->setPath (path);
    return sf;
}

static float rms (const std::vector<float>& l, const std::vector<float>& r)
{
    double acc = 0;
    for (size_t i = 0; i < l.size(); ++i) acc += (double) l[i] * l[i] + (double) r[i] * r[i];
    return (float) std::sqrt (acc / (double) (l.size() * 2));
}

int main (int argc, char** argv)
{
    if (argc < 2) { printf ("usage: engine_test file.sf2\n"); return 2; }
    const double sr = 48000.0;
    const int block = 256;

    printf ("Loading %s\n", argv[1]);
    auto t0 = std::chrono::steady_clock::now();
    SoundFont* a = loadFont (argv[1], sr);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds> (std::chrono::steady_clock::now() - t0).count();
    if (! a) return 1;
    printf ("  %d presets in %lld ms, ~%.1f MB of sample RAM\n", a->numPresets(), (long long) ms, a->sampleBytes() / 1048576.0);
    for (int i = 0; i < a->numPresets() && i < 5; ++i)
        printf ("    [%d] bank %d prog %d  %s\n", i, a->presets()[(size_t) i].bank, a->presets()[(size_t) i].program, a->presets()[(size_t) i].name.c_str());

    LayerRack rack;
    rack.prepare (sr, block, 128);
    std::vector<float> L ((size_t) block), R ((size_t) block);

    // Layer 0: full keyboard. Layer 1: same file, only above C4, transposed +12.
    SoundFont* b = loadFont (argv[1], sr);
    CHECK (rack.post (0, a), "post layer 0");
    CHECK (rack.post (1, b), "post layer 1");
    CHECK (rack.swapInFlight (0), "swap pending before audio thread runs");

    LayerSettings s0; s0.level = 0.9f;
    LayerSettings s1; s1.lowKey = 60; s1.transpose = 12; s1.level = 0.5f; s1.pan = 0.7f;
    rack.setLayerSettings (0, s0);
    rack.setLayerSettings (1, s1);
    RackSettings rs; rs.master = 1.0f; rs.padLow = 24; rs.padHigh = 35; rs.padSilent = true;
    rack.setRackSettings (rs);

    rack.installPending();
    rack.render (L.data(), R.data(), block, nullptr, 0);
    CHECK (! rack.swapInFlight (0), "swap completed on audio thread");
    CHECK (rms (L, R) < 1e-6f, "silence with no notes");

    // Note in the Pads zone must be silent (Canopy Link hand-off).
    MidiEvent padOn { 0, 0x90, 28, 100 };
    rack.render (L.data(), R.data(), block, &padOn, 1);
    for (int i = 0; i < 4; ++i) rack.render (L.data(), R.data(), block, nullptr, 0);
    CHECK (rms (L, R) < 1e-6f, "pad-zone note is silent in Keys");
    CHECK (! rack.isNoteHeld (0, 28), "pad-zone note not tracked as held");
    MidiEvent padOff { 0, 0x80, 28, 0 };
    rack.render (L.data(), R.data(), block, &padOff, 1);

    // Middle C: layer 0 plays C4, layer 1 plays C5.
    MidiEvent on { 10, 0x90, 60, 100 };
    rack.render (L.data(), R.data(), block, &on, 1);
    float peak = 0; for (int i = 0; i < block; ++i) peak = std::max (peak, std::fabs (L[(size_t) i]));
    CHECK (rack.isNoteHeld (0, 60) && rack.isNoteHeld (1, 60), "note tracked on both layers");
    float level = 0;
    for (int i = 0; i < 20; ++i) { rack.render (L.data(), R.data(), block, nullptr, 0); level = std::max (level, rms (L, R)); }
    CHECK (level > 1e-4f, "audio produced for middle C");
    CHECK (rack.activeVoices() > 0, "voices active");
    printf ("  level %.4f, voices %d\n", level, rack.activeVoices());

    // Low note: only layer 0 (layer 1 starts at C4).
    MidiEvent off { 0, 0x80, 60, 0 };
    rack.render (L.data(), R.data(), block, &off, 1);
    for (int i = 0; i < 400; ++i) rack.render (L.data(), R.data(), block, nullptr, 0); // let release die
    MidiEvent low { 0, 0x90, 48, 100 };
    rack.render (L.data(), R.data(), block, &low, 1);
    CHECK (rack.isNoteHeld (0, 48) && ! rack.isNoteHeld (1, 48), "key range respected");

    // Change transpose while the note is held: note-off must still stop the original key.
    s0.transpose = 5; rack.setLayerSettings (0, s0);
    MidiEvent lowOff { 0, 0x80, 48, 0 };
    rack.render (L.data(), R.data(), block, &lowOff, 1);
    CHECK (! rack.isNoteHeld (0, 48), "note-off after transpose change");

    // Sustain pedal holds the note after note-off.
    MidiEvent ped { 0, 0xB0, 64, 127 }, n2 { 1, 0x90, 64, 90 }, n2off { 2, 0x80, 64, 0 };
    MidiEvent evs[3] = { ped, n2, n2off };
    rack.render (L.data(), R.data(), block, evs, 3);
    for (int i = 0; i < 60; ++i) rack.render (L.data(), R.data(), block, nullptr, 0);
    const int voicesWithPedal = rack.activeVoices();
    MidiEvent pedUp { 0, 0xB0, 64, 0 };
    rack.render (L.data(), R.data(), block, &pedUp, 1);
    for (int i = 0; i < 400; ++i) rack.render (L.data(), R.data(), block, nullptr, 0);
    CHECK (voicesWithPedal > 0 && rack.activeVoices() < voicesWithPedal, "sustain pedal holds, release stops");

    // Mute + solo.
    s1.solo = true; rack.setLayerSettings (1, s1);
    MidiEvent n3 { 0, 0x90, 72, 100 };
    rack.render (L.data(), R.data(), block, &n3, 1);
    CHECK (! rack.isNoteHeld (0, 72) && rack.isNoteHeld (1, 72), "solo on layer 1 silences layer 0");
    rack.panic();
    rack.render (L.data(), R.data(), block, nullptr, 0);   // voices end within the next block
    CHECK (rack.activeVoices() == 0, "panic kills all voices");
    s1.solo = false; rack.setLayerSettings (1, s1);

    // Hot swap layer 0 while playing; old font must come back via collectRetired.
    MidiEvent n4 { 0, 0x90, 55, 100 };
    rack.render (L.data(), R.data(), block, &n4, 1);
    SoundFont* c = loadFont (argv[1], sr);
    CHECK (rack.post (0, c), "post replacement font");
    rack.installPending();
    rack.render (L.data(), R.data(), block, nullptr, 0);
    SoundFont* old = rack.collectRetired (0);
    CHECK (old == a, "old font handed back for deletion");
    delete old;
    CHECK (rack.peek (0) == c, "new font installed");
    CHECK (! rack.swapInFlight (0), "no swap in flight after collect");

    // Preset switch request.
    if (c->numPresets() > 1)
    {
        rack.requestPreset (0, 1);
        rack.installPending();
        CHECK (rack.currentPresetOf (0) == 1, "preset switched on audio thread");
    }

    // Unload layer 1.
    CHECK (rack.post (1, nullptr), "post unload");
    rack.installPending();
    delete rack.collectRetired (1);
    CHECK (rack.peek (1) == nullptr, "layer 1 unloaded");

    // Sample-rate pinning: a font loaded for 48 kHz posted to a rack running at 44.1 kHz must be re-pinned on install.
    {
        LayerRack r44; r44.prepare (44100.0, block, 128);
        SoundFont* f48 = loadFont (argv[1], 48000.0);
        CHECK (f48->outputSampleRate() == 48000.0, "font prepared at 48 kHz");
        r44.post (0, f48);
        r44.installPending();
        CHECK (r44.peek (0)->outputSampleRate() == 44100.0, "installed font re-pinned to the rack's 44.1 kHz");
        // And the audio is sample-identical to a font loaded natively at 44.1 kHz.
        LayerRack ref; ref.prepare (44100.0, block, 128); ref.post (0, loadFont (argv[1], 44100.0)); ref.installPending();
        RackSettings one; one.master = 1.0f; r44.setRackSettings (one); ref.setRackSettings (one);
        MidiEvent c4 { 0, 0x90, 60, 100 };
        std::vector<float> aL ((size_t) block), aR ((size_t) block), bL ((size_t) block), bR ((size_t) block);
        double diff = 0, energy = 0;
        r44.render (aL.data(), aR.data(), block, &c4, 1); ref.render (bL.data(), bR.data(), block, &c4, 1);
        for (int i = 0; i < 30; ++i)
        {
            r44.render (aL.data(), aR.data(), block, nullptr, 0); ref.render (bL.data(), bR.data(), block, nullptr, 0);
            for (int n = 0; n < block; ++n) { diff += std::fabs (aL[(size_t) n] - bL[(size_t) n]); energy += std::fabs (bL[(size_t) n]); }
        }
        CHECK (energy > 1.0 && diff / energy < 1e-4, "re-pinned font renders identically to a native 44.1 kHz load");
    }

    // Render-cost check: 8 layers of the same font, 32-note chord, measure CPU per block.
    LayerRack big; big.prepare (sr, block, 128);
    std::vector<SoundFont*> fonts;
    for (int i = 0; i < LayerRack::kMaxLayers; ++i) { auto* f = loadFont (argv[1], sr); fonts.push_back (f); big.post (i, f); }
    big.setRackSettings (rs);
    big.installPending();
    std::vector<MidiEvent> chord;
    for (int n = 40; n < 72; ++n) chord.push_back (MidiEvent { 0, 0x90, (uint8_t) n, 100 });
    big.render (L.data(), R.data(), block, chord.data(), (int) chord.size());
    t0 = std::chrono::steady_clock::now();
    const int blocks = 400;
    for (int i = 0; i < blocks; ++i) big.render (L.data(), R.data(), block, nullptr, 0);
    const double us = std::chrono::duration_cast<std::chrono::microseconds> (std::chrono::steady_clock::now() - t0).count() / (double) blocks;
    const double budget = block / sr * 1e6;
    printf ("  8 layers x 32 notes: %.0f us per %d-sample block (budget %.0f us, %.1f%% CPU), %d voices\n", us, block, budget, 100.0 * us / budget, big.activeVoices());
    CHECK (us < budget, "8-layer render fits in the real-time budget");

    printf ("%s (%d failures)\n", failures == 0 ? "ALL PASSED" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
