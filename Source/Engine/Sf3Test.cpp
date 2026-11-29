// Canopy Keys - .sf3 support test (no JUCE).
//   cmake --build build --target canopy_sf3_test
//   ./build/canopy_sf3_test original.sf2 compressed.sf3 [mixed.sf3]
// The .sf3 files must have been made from original.sf2 (same samples, Ogg Vorbis encoded).
// Checks: decoded sample layout matches the original exactly, PCM within lossy-codec tolerance
// (raw-PCM samples inside an .sf3 bit-exact), streamed playback ~= the .sf2, cache reuse,
// concurrent loads decode once, damaged files fail cleanly.

#include "SoundFont.h"
#include "Sf3Decompress.h"
#include <algorithm>
#include <atomic>
#include <functional>
#include <iterator>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

using namespace canopy;
namespace fs = std::filesystem;

static int failures = 0;
#define CHECK(c, msg) do { if (c) std::printf ("  ok   %s\n", msg); else { std::printf ("  FAIL %s\n", msg); ++failures; } } while (0)

struct Sample { std::string name; uint32_t start, end, loopS, loopE, rate; uint16_t type; };
struct Parsed { std::vector<Sample> samples; std::vector<int16_t> pcm; int major = 0; };

static std::vector<uint8_t> readAll (const std::string& p)
{
    std::ifstream in (p, std::ios::binary);
    return std::vector<uint8_t> ((std::istreambuf_iterator<char> (in)), {});
}
static uint32_t r32 (const uint8_t* p) { uint32_t v; std::memcpy (&v, p, 4); return v; }

static bool parseSf2 (const std::string& path, Parsed& out)
{
    auto b = readAll (path);
    if (b.size() < 12) return false;
    std::function<void (size_t, size_t)> walk = [&] (size_t off, size_t end)
    {
        while (off + 8 <= end)
        {
            const uint32_t sz = r32 (&b[off + 4]);
            const char* id = (const char*) &b[off];
            if (! std::memcmp (id, "LIST", 4)) walk (off + 12, off + 8 + sz);
            else if (! std::memcmp (id, "ifil", 4)) out.major = b[off + 8] | (b[off + 9] << 8);
            else if (! std::memcmp (id, "smpl", 4)) out.pcm.assign ((const int16_t*) (const void*) &b[off + 8], (const int16_t*) (const void*) &b[off + 8 + (sz & ~1u)]);
            else if (! std::memcmp (id, "shdr", 4))
                for (uint32_t i = 0; i + 1 < sz / 46; ++i)
                {
                    const uint8_t* h = &b[off + 8 + i * 46];
                    Sample s; s.name.assign ((const char*) h, strnlen ((const char*) h, 20));
                    s.start = r32 (h + 20); s.end = r32 (h + 24); s.loopS = r32 (h + 28); s.loopE = r32 (h + 32); s.rate = r32 (h + 36);
                    std::memcpy (&s.type, h + 44, 2);
                    out.samples.push_back (s);
                }
            off += 8 + sz + (sz & 1u);
        }
    };
    walk (12, std::min<size_t> (b.size(), 8 + r32 (&b[4])));
    return ! out.samples.empty();
}

static std::vector<float> renderNotes (SoundFont& sf, int preset, double sr)
{
    sf.selectPreset (preset);
    std::vector<float> out;
    std::vector<float> buf (512 * 2);
    const int keys[] = { 48, 60, 64, 67, 72 };
    for (int k : keys) sf.noteOn (k, 0.8f);
    for (int blk = 0; blk < (int) (sr * 1.5 / 512); ++blk)
    {
        if (blk == (int) (sr * 1.0 / 512)) for (int k : keys) sf.noteOff (k);
        // Streaming: give the disk thread time like a real-time callback would.
        sf.prefetch();
        std::this_thread::sleep_for (std::chrono::microseconds (300));
        sf.render (buf.data(), 512, false);
        out.insert (out.end(), buf.begin(), buf.end());
    }
    sf.killAllVoices();
    return out;
}

static double snrDb (const std::vector<float>& ref, const std::vector<float>& x)
{
    double s = 0, n = 0;
    for (size_t i = 0; i < std::min (ref.size(), x.size()); ++i) { s += ref[i] * (double) ref[i]; const double d = ref[i] - (double) x[i]; n += d * d; }
    if (s < 1e-12) return 999;
    return n < 1e-20 ? 999 : 10 * std::log10 (s / n);
}

static void checkSf3 (const std::string& sf2Path, const std::string& sf3Path, bool expectSomeExact)
{
    std::printf ("\n== %s\n", sf3Path.c_str());
    {
        std::ifstream in (sf3Path, std::ios::binary); char h[512] = {}; in.read (h, sizeof (h));
        CHECK (isCompressedSoundFont (h, (size_t) in.gcount()), "detected as compressed");
        std::ifstream in2 (sf2Path, std::ios::binary); char h2[512] = {}; in2.read (h2, sizeof (h2));
        CHECK (! isCompressedSoundFont (h2, (size_t) in2.gcount()), ".sf2 not detected as compressed");
    }

    std::string err;
    const auto t0 = std::chrono::steady_clock::now();
    const std::string copy = decompressedCopyOf (sf3Path, err);
    const double firstMs = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
    CHECK (! copy.empty(), ("decompressed (" + std::to_string ((int) firstMs) + " ms) " + err).c_str());
    if (copy.empty()) return;

    Parsed a, d;
    parseSf2 (sf2Path, a); parseSf2 (copy, d);
    CHECK (d.major == 2, "decoded copy declares version 2");
    CHECK (a.samples.size() == d.samples.size(), "same number of samples");
    size_t layoutOk = 0, exact = 0, lossyOk = 0, nonEmpty = 0; double worst = 999;
    for (size_t i = 0; i < std::min (a.samples.size(), d.samples.size()); ++i)
    {
        const auto& x = a.samples[i]; const auto& y = d.samples[i];
        if (x.end <= x.start) { layoutOk += (y.end == y.start); continue; }
        ++nonEmpty;
        const bool lay = (y.end - y.start) == (x.end - x.start) && (y.loopS - y.start) == (x.loopS - x.start)
                      && (y.loopE - y.start) == (x.loopE - x.start) && y.rate == x.rate && y.type == x.type && y.name == x.name
                      && y.end + 46 <= d.pcm.size();
        layoutOk += lay;
        if (! lay) { if (layoutOk + 3 > i) std::printf ("    layout differs: %s len %u/%u loop %u-%u / %u-%u type %u/%u\n", x.name.c_str(), x.end - x.start, y.end - y.start, x.loopS - x.start, x.loopE - x.start, y.loopS - y.start, y.loopE - y.start, x.type, y.type); continue; }
        double s = 0, n = 0; bool same = true;
        for (uint32_t k = 0; k < x.end - x.start; ++k)
        {
            const double p = a.pcm[x.start + k], q = d.pcm[y.start + k];
            s += p * p; n += (p - q) * (p - q); same &= (p == q);
        }
        bool padZero = true;
        for (uint32_t k = 0; k < 46; ++k) padZero &= d.pcm[y.end + k] == 0;
        if (same) { ++exact; if (padZero) ++lossyOk; continue; }
        const double snr = s < 1 ? 999 : 10 * std::log10 (s / std::max (n, 1e-9));
        worst = std::min (worst, snr);
        if (snr > 10 && padZero) ++lossyOk;   // Vorbis is perceptual: 25-45 dB on tonal samples, 11-15 dB on noise-like drums (same with libvorbis)
    }
    CHECK (layoutOk == a.samples.size(), ("sample lengths/loops/rates/types identical (" + std::to_string (layoutOk) + "/" + std::to_string (a.samples.size()) + ")").c_str());
    CHECK (lossyOk == nonEmpty, ("decoded PCM close to original, 46-frame zero pads (" + std::to_string (lossyOk) + "/" + std::to_string (nonEmpty) + ", worst " + std::to_string ((int) worst) + " dB)").c_str());
    if (expectSomeExact) CHECK (exact > nonEmpty / 4, ("raw-PCM samples in the .sf3 bit-exact (" + std::to_string (exact) + ")").c_str());

    // Cache reuse: second call is instant and returns the same file.
    const auto t1 = std::chrono::steady_clock::now();
    const std::string again = decompressedCopyOf (sf3Path, err);
    const double secondMs = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t1).count();
    CHECK (again == copy && secondMs < 50, ("second load reuses the cache (" + std::to_string (secondMs) + " ms)").c_str());

    // Streaming playback vs the original .sf2.
    const double sr = 48000;
    SoundFont orig, comp;
    CHECK (orig.loadStreaming (sf2Path, sr, 64, err), "original .sf2 streams");
    CHECK (comp.loadStreaming (sf3Path, sr, 64, err), ("the .sf3 loads through loadStreaming " + err).c_str());
    CHECK (comp.path() == sf3Path && comp.wasCompressed(), "layer keeps the .sf3 path (saved sessions point at the .sf3)");
    CHECK (orig.numPresets() == comp.numPresets() && orig.numPresets() > 0, ("same presets (" + std::to_string (comp.numPresets()) + ")").c_str());
    bool namesSame = true;
    for (int i = 0; i < std::min (orig.numPresets(), comp.numPresets()); ++i)
        namesSame &= orig.presets()[(size_t) i].name == comp.presets()[(size_t) i].name && orig.presets()[(size_t) i].program == comp.presets()[(size_t) i].program;
    CHECK (namesSame, "preset names/numbers identical");
    double worstPlay = 999; int played = 0;
    for (int p : { 0, 4, 19, 24, 40, 48, 56, 73, 88 })
    {
        if (p >= comp.numPresets()) continue;
        const auto r = renderNotes (orig, p, sr), x = renderNotes (comp, p, sr);
        worstPlay = std::min (worstPlay, snrDb (r, x)); ++played;
    }
    CHECK (played > 0 && worstPlay > 15, ("playback matches the .sf2 across " + std::to_string (played) + " presets (worst " + std::to_string ((int) worstPlay) + " dB SNR)").c_str());
    CHECK (comp.missCount() == 0, "no streaming misses");
}

int main (int argc, char** argv)
{
    if (argc < 3) { std::printf ("usage: canopy_sf3_test original.sf2 compressed.sf3 [mixed.sf3]\n"); return 2; }
    const fs::path cache = fs::temp_directory_path() / ("canopy-sf3-test-" + std::to_string ((long long) std::chrono::steady_clock::now().time_since_epoch().count()));
    setSf3CacheFolder (cache.string());
    CHECK (sf3CacheFolder() == cache.string(), "cache folder set");

    checkSf3 (argv[1], argv[2], false);
    if (argc > 3) checkSf3 (argv[1], argv[3], true);

    std::printf ("\n== concurrency, errors\n");
    {
        // Fresh cache: 6 threads load the same .sf3 at once -> exactly one decoded file, all succeed.
        setSf3CacheFolder ((cache / "concurrent").string());
        std::atomic<int> ok { 0 };
        std::vector<std::thread> ts;
        for (int i = 0; i < 6; ++i) ts.emplace_back ([&] { SoundFont s; std::string e; if (s.loadStreaming (argv[2], 48000, 32, e)) ++ok; });
        for (auto& t : ts) t.join();
        int files = 0, parts = 0;
        for (auto& e : fs::directory_iterator (cache / "concurrent")) { ++files; parts += e.path().extension() == ".part"; }
        CHECK (ok == 6 && files == 1 && parts == 0, ("6 simultaneous loads, one decode (" + std::to_string (files) + " file)").c_str());
    }
    {
        // Truncated .sf3 -> clear error, no leftover .part.
        auto bytes = readAll (argv[2]);
        const auto bad = cache / "truncated.sf3";
        std::ofstream (bad, std::ios::binary).write ((const char*) bytes.data(), (std::streamsize) (bytes.size() / 2));
        SoundFont s; std::string e;
        CHECK (! s.loadStreaming (bad.string(), 48000, 32, e) && e.find ("incomplete") != std::string::npos, ("truncated .sf3 refused: " + e).c_str());

        // Corrupt an Ogg stream (keep the length) -> decode error, nothing left in the cache.
        auto broken = bytes;
        size_t ogg = 0; int seen = 0;
        for (size_t i = 0; i + 4 < broken.size(); ++i) if (! std::memcmp (&broken[i], "OggS", 4) && ++seen == 3) { ogg = i; break; }
        for (size_t i = ogg; i < ogg + 400 && i < broken.size(); ++i) broken[i] = (uint8_t) (i * 37);
        const auto bad2 = cache / "corrupt.sf3";
        std::ofstream (bad2, std::ios::binary).write ((const char*) broken.data(), (std::streamsize) broken.size());
        setSf3CacheFolder ((cache / "corrupt").string());
        SoundFont s2; std::string e2;
        const bool loaded = s2.loadStreaming (bad2.string(), 48000, 32, e2);
        int left = 0; std::error_code ec;
        if (fs::exists (cache / "corrupt", ec)) for (auto& f : fs::directory_iterator (cache / "corrupt")) left += f.path().extension() == ".part";
        CHECK (! loaded && left == 0, ("corrupt Ogg data refused cleanly: " + e2).c_str());
    }
    {
        SoundFont s; std::string e;
        auto bytes = readAll (argv[2]);
        CHECK (! s.load (bytes.data(), bytes.size(), 48000, 32, e) && e.find ("sf3") != std::string::npos, "in-RAM load of .sf3 bytes gives a clear message");
    }
    std::error_code ec; fs::remove_all (cache, ec);
    std::printf ("\n%s (%d failure%s)\n", failures ? "FAILED" : "ALL PASSED", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
