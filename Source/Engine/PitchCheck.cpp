// Canopy Keys - developer tool: measures the pitch a SoundFont actually produces for A4 (MIDI 69)
// through the rack, so tuning problems can be caught without ears.
//   g++ -O2 -std=c++17 Source/Engine/PitchCheck.cpp Source/Engine/SoundFont.cpp Source/Engine/LayerRack.cpp -o pitch_check
//   ./pitch_check file.sf2 [presetIndex] [loadRate] [playRate]
#include "LayerRack.h"
#include <cstdio>
#include <cmath>
#include <fstream>
#include <vector>
#include <string>
#include <cstdlib>

using namespace canopy;

static SoundFont* loadFont (const std::string& path, double sr)
{
    std::ifstream in (path, std::ios::binary);
    std::vector<char> bytes ((std::istreambuf_iterator<char> (in)), std::istreambuf_iterator<char>());
    auto* sf = new SoundFont();
    std::string err;
    if (! sf->load (bytes.data(), bytes.size(), sr, 64, err)) { printf ("load failed: %s\n", err.c_str()); delete sf; return nullptr; }
    return sf;
}

// Fundamental via normalised autocorrelation over a 1-second window, searching 27.5 Hz..2 kHz.
static double estimateHz (const std::vector<float>& x, double sr)
{
    const int n = (int) x.size();
    const int minLag = (int) (sr / 2000.0), maxLag = (int) (sr / 27.5);
    double best = 0, bestLag = 0;
    for (int lag = minLag; lag < maxLag && lag < n / 2; ++lag)
    {
        double num = 0, d1 = 0, d2 = 0;
        for (int i = 0; i + lag < n; ++i) { num += (double) x[(size_t) i] * x[(size_t) (i + lag)]; d1 += (double) x[(size_t) i] * x[(size_t) i]; d2 += (double) x[(size_t) (i + lag)] * x[(size_t) (i + lag)]; }
        const double r = num / std::sqrt (d1 * d2 + 1e-12);
        if (r > best) { best = r; bestLag = lag; }
    }
    // Octave errors: autocorrelation peaks at every multiple of the period; take the smallest lag
    // whose correlation is within 5% of the best.
    for (int lag = minLag; lag < (int) bestLag; ++lag)
    {
        double num = 0, d1 = 0, d2 = 0;
        for (int i = 0; i + lag < n; ++i) { num += (double) x[(size_t) i] * x[(size_t) (i + lag)]; d1 += (double) x[(size_t) i] * x[(size_t) i]; d2 += (double) x[(size_t) (i + lag)] * x[(size_t) (i + lag)]; }
        if (num / std::sqrt (d1 * d2 + 1e-12) > best * 0.95) { bestLag = lag; break; }
    }
    if (bestLag <= 0) return 0.0;
    // Parabolic interpolation around the chosen lag for sub-sample precision.
    auto corr = [&] (int lag) { double num = 0, d1 = 0, d2 = 0; for (int i = 0; i + lag < n; ++i) { num += (double) x[(size_t) i] * x[(size_t) (i + lag)]; d1 += (double) x[(size_t) i] * x[(size_t) i]; d2 += (double) x[(size_t) (i + lag)] * x[(size_t) (i + lag)]; } return num / std::sqrt (d1 * d2 + 1e-12); };
    const int k = (int) bestLag;
    const double a = corr (k - 1), b = corr (k), c = corr (k + 1);
    const double denom = a - 2 * b + c;
    const double off = std::fabs (denom) > 1e-12 ? 0.5 * (a - c) / denom : 0.0;
    return sr / (k + off);
}

int main (int argc, char** argv)
{
    if (argc < 2) { printf ("usage: pitch_check file.sf2 [presetIndex] [loadRate] [playRate]\n"); return 2; }
    const int preset = argc > 2 ? atoi (argv[2]) : 0;
    const int note = getenv ("NOTE") ? atoi (getenv ("NOTE")) : 69;
    const double loadRate = argc > 3 ? atof (argv[3]) : 48000.0;
    const double playRate = argc > 4 ? atof (argv[4]) : 48000.0;
    const int block = 512;

    SoundFont* sf = loadFont (argv[1], loadRate);
    if (! sf) return 1;
    printf ("%s\n  preset %d: %s   (loaded for %.0f Hz, played at %.0f Hz)\n", argv[1], preset, sf->presets()[(size_t) preset].name.c_str(), loadRate, playRate);
    sf->selectPreset (preset);

    LayerRack rack;
    rack.prepare (playRate, block, 64);
    RackSettings rs; rs.master = 1.0f; rs.padSilent = false; rack.setRackSettings (rs);
    rack.post (0, sf);
    rack.installPending();

    std::vector<float> L ((size_t) block), R ((size_t) block), take;
    MidiEvent on { 0, 0x90, (uint8_t) note, 100 };
    rack.render (L.data(), R.data(), block, &on, 1);
    // skip 300 ms of attack, then collect 1 s
    const int skip = (int) (0.3 * playRate / block), keep = (int) (1.0 * playRate / block);
    for (int i = 0; i < skip; ++i) rack.render (L.data(), R.data(), block, nullptr, 0);
    for (int i = 0; i < keep; ++i) { rack.render (L.data(), R.data(), block, nullptr, 0); take.insert (take.end(), L.begin(), L.end()); }

    if (argc > 5)   // optional: dump the analysed audio as a raw float32 mono file for offline analysis
    {
        std::ofstream o (argv[5], std::ios::binary);
        o.write ((const char*) take.data(), (std::streamsize) (take.size() * sizeof (float)));
    }
    const double hz = estimateHz (take, playRate);
    const double cents = 1200.0 * std::log2 (hz / 440.0);
    printf ("  A4 measured: %.2f Hz  (%+.0f cents from 440)\n", hz, cents);
    return std::fabs (cents) < 15 ? 0 : 1;
}
