// Canopy Keys - SoundFont instrument rack for live keys players
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#include "SoundFont.h"
#include "SampleStore.h"
#include "Sf3Decompress.h"
#include <algorithm>
#include <mutex>
#include <string>
#include <cstdio>
#if defined(_WIN32)
 #define WIN32_LEAN_AND_MEAN
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

// tsf.h is third-party C; keep its warnings out of our build.
#if defined(__clang__)
 #pragma clang diagnostic push
 #pragma clang diagnostic ignored "-Weverything"
#elif defined(__GNUC__)
 #pragma GCC diagnostic push
 #pragma GCC diagnostic ignored "-Wsign-conversion"
 #pragma GCC diagnostic ignored "-Wzero-as-null-pointer-constant"
 #pragma GCC diagnostic ignored "-Wfloat-equal"
 #pragma GCC diagnostic ignored "-Wconversion"
 #pragma GCC diagnostic ignored "-Wshadow"
 #pragma GCC diagnostic ignored "-Wunused-parameter"
 #pragma GCC diagnostic ignored "-Wunused-function"
 #pragma GCC diagnostic ignored "-Wold-style-cast"
 #pragma GCC diagnostic ignored "-Wswitch-enum"
 #pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
 #pragma GCC diagnostic ignored "-Wcast-align"
 #pragma GCC diagnostic ignored "-Wredundant-decls"
 #pragma GCC diagnostic ignored "-Wstrict-aliasing"
#elif defined(_MSC_VER)
 #pragma warning(push, 0)
#endif
#define TSF_IMPLEMENTATION
#define TSF_NO_STDIO
#include "tsf.h"
#if defined(__clang__)
 #pragma clang diagnostic pop
#elif defined(__GNUC__)
 #pragma GCC diagnostic pop
#elif defined(_MSC_VER)
 #pragma warning(pop)
#endif

namespace canopy
{
// Every layer drives exactly one tsf channel. Channel 0 is initialised at load
// time so nothing allocates later.
static constexpr int kChannel = 0;

SoundFont::SoundFont() {}

SoundFont::~SoundFont()
{
    if (font != nullptr) tsf_close (font);
    store.reset();
}

static bool looksLikeSf2 (const char* p, size_t n)
{
    return n >= 12 && p[0] == 'R' && p[1] == 'I' && p[2] == 'F' && p[3] == 'F' && p[8] == 's' && p[9] == 'f' && p[10] == 'b' && p[11] == 'k';
}

static bool preflight (const char* p, size_t numBytes, std::string& error, bool allowCompressed = false)
{
    if (! looksLikeSf2 (p, numBytes)) { error = "Not a SoundFont (.sf2 / .sf3) file"; return false; }
    // RIFF declares its own length; a shorter file was cut off while downloading or copying.
    const size_t declared = (size_t) ((unsigned char) p[4] | ((unsigned char) p[5] << 8) | ((unsigned char) p[6] << 16) | ((size_t) (unsigned char) p[7] << 24)) + 8;
    if (declared > numBytes + 1)
    {
        error = "File is incomplete: it should be " + std::to_string (declared / 1048576) + " MB but is only "
              + std::to_string (numBytes / 1048576) + " MB. The download or copy was cut off - get the file again.";
        return false;
    }
    // Compressed SoundFonts (.sf3, Ogg Vorbis samples) are decoded to a cached .sf2 by loadStreaming().
    if (! allowCompressed && isCompressedSoundFont (p, numBytes))
    {
        error = "This is a compressed SoundFont (.sf3); load it from a file so it can be decompressed.";
        return false;
    }
    return true;
}

bool SoundFont::load (const void* bytes, size_t numBytes, double sr, int voices, std::string& error)
{
    if (font != nullptr) { tsf_close (font); font = nullptr; }
    store.reset();
    presetList.clear();
    activePreset = -1;

    if (bytes == nullptr || numBytes < 12) { error = "File is empty"; return false; }
    if (numBytes > (size_t) 0x7fffffff) { error = "File is larger than 2 GB"; return false; }
    if (! preflight ((const char*) bytes, numBytes, error)) return false;

    font = tsf_load_memory (bytes, (int) numBytes);
    if (font == nullptr) { error = "Could not read this SoundFont - the file may be damaged."; return false; }
    sampleMemory = numBytes * 2;   // 16-bit in the file, float in RAM
    return finishLoad (sr, voices, error);
}

// tsf_stream over a FILE*, with tell() so the loader can record where the sample pool starts.
struct FileStream
{
    std::FILE* f;
    static int read (void* d, void* ptr, unsigned int size) { return (int) std::fread (ptr, 1, size, ((FileStream*) d)->f); }
    static int skip (void* d, unsigned int count)
    {
       #if defined(_WIN32)
        return _fseeki64 (((FileStream*) d)->f, (long long) count, SEEK_CUR) == 0;
       #else
        return fseeko (((FileStream*) d)->f, (off_t) count, SEEK_CUR) == 0;
       #endif
    }
    static unsigned long long tell (void* d)
    {
       #if defined(_WIN32)
        return (unsigned long long) _ftelli64 (((FileStream*) d)->f);
       #else
        return (unsigned long long) ftello (((FileStream*) d)->f);
       #endif
    }
};

bool SoundFont::loadStreaming (const std::string& path, double sr, int voices, std::string& error, uint32_t preloadFrames)
{
    if (font != nullptr) { tsf_close (font); font = nullptr; }
    store.reset();
    presetList.clear();
    activePreset = -1;

    std::FILE* f = nullptr;
   #if defined(_WIN32)
    {
        // open through the store's own helper rules: UTF-8 path -> wide
        const int n = MultiByteToWideChar (CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
        std::wstring w ((size_t) (n > 0 ? n : 1), L'\0');
        if (n > 0) MultiByteToWideChar (CP_UTF8, 0, path.c_str(), -1, &w[0], n);
        f = _wfopen (w.c_str(), L"rb");
    }
   #else
    f = std::fopen (path.c_str(), "rb");
   #endif
    if (f == nullptr) { error = "Could not open file"; return false; }

    // Header checks on the first 4 KB, file size from the OS.
    char head[4096];
    const size_t got = std::fread (head, 1, sizeof (head), f);
   #if defined(_WIN32)
    _fseeki64 (f, 0, SEEK_END); const unsigned long long fileSize = (unsigned long long) _ftelli64 (f); _fseeki64 (f, 0, SEEK_SET);
   #else
    fseeko (f, 0, SEEK_END); const unsigned long long fileSize = (unsigned long long) ftello (f); fseeko (f, 0, SEEK_SET);
   #endif
    if (got < 12) { std::fclose (f); error = "File is empty"; return false; }
    if (! preflight (head, (size_t) fileSize, error, true)) { std::fclose (f); return false; }

    if (isCompressedSoundFont (head, got))
    {
        // .sf3: decode once into a cached 16-bit .sf2 and stream that. The layer keeps the .sf3's path.
        std::fclose (f);
        const std::string copy = decompressedCopyOf (path, error, sf3Progress);
        if (copy.empty()) return false;
        std::FILE* probe = nullptr;
       #if defined(_WIN32)
        {
            const int n = MultiByteToWideChar (CP_UTF8, 0, copy.c_str(), -1, nullptr, 0);
            std::wstring w ((size_t) (n > 0 ? n : 1), L'\0');
            if (n > 0) MultiByteToWideChar (CP_UTF8, 0, copy.c_str(), -1, &w[0], n);
            probe = _wfopen (w.c_str(), L"rb");
        }
       #else
        probe = std::fopen (copy.c_str(), "rb");
       #endif
        char h2[512] = {};
        const size_t g2 = probe != nullptr ? std::fread (h2, 1, sizeof (h2), probe) : 0;
        if (probe != nullptr) std::fclose (probe);
        if (g2 < 12 || isCompressedSoundFont (h2, g2)) { error = "Could not decompress this .sf3"; return false; }
        if (! loadStreaming (copy, sr, voices, error, preloadFrames)) return false;
        sourcePath = path;
        compressedSource = true;
        return true;
    }
    compressedSource = false;

    store = SampleStore::open (path, error);
    if (store == nullptr) { std::fclose (f); return false; }

    {
        // tsf_load_streaming hands the provider over through file-scope state; one parse at a time.
        static std::mutex parseLock;
        std::lock_guard<std::mutex> lock (parseLock);
        FileStream fs { f };
        tsf_stream stream { &fs, &FileStream::read, &FileStream::skip, &FileStream::tell };
        font = tsf_load_streaming (&stream, store.get());
    }
    std::fclose (f);
    if (font == nullptr) { store.reset(); error = "Could not read this SoundFont - the file may be damaged."; return false; }

    if (! store->setSampleRegion (font->fontSampleOffsetBytes, font->fontSampleCount, error)) { tsf_close (font); font = nullptr; store.reset(); return false; }

    // Pin the head of every sample region so notes start instantly from RAM.
    for (int i = 0; i < font->presetNum; ++i)
        for (struct tsf_region* r = font->presets[i].regions, *e = r + font->presets[i].regionNum; r != e; ++r)
        {
            if (r->end <= r->offset) continue;
            const uint32_t len = std::min<uint32_t> (preloadFrames, r->end - r->offset);
            store->pinRange (r->offset, len);
        }
    sampleMemory = store->residentBytes();
    sourcePath = path;
    return finishLoad (sr, voices, error);
}

bool SoundFont::finishLoad (double sr, int voices, std::string& error)
{
    sampleRate = sr;
    maxVoices = voices < 8 ? 8 : voices;
    tsf_set_output (font, TSF_STEREO_INTERLEAVED, (int) sampleRate, 0.0f);
    if (! tsf_set_max_voices (font, maxVoices))
    {
        tsf_close (font); font = nullptr; store.reset();
        error = "Out of memory while preparing voices";
        return false;
    }

    const int n = tsf_get_presetcount (font);
    presetList.reserve ((size_t) n);
    for (int i = 0; i < n; ++i)
    {
        PresetInfo info;
        info.bank = font->presets[i].bank;
        info.program = font->presets[i].preset;
        info.name = tsf_get_presetname (font, i);
        if (info.name.empty()) info.name = "Preset " + std::to_string (i + 1);
        presetList.push_back (info);
    }
    if (n == 0) { tsf_close (font); font = nullptr; store.reset(); error = "This SoundFont has no presets"; return false; }

    // Create channel 0 now (allocates) and pick the first preset.
    tsf_channel_set_presetindex (font, kChannel, 0);
    tsf_channel_set_volume (font, kChannel, 1.0f);
    tsf_channel_set_pan (font, kChannel, 0.5f);
    activePreset = 0;
    return true;
}

void SoundFont::prefetch (float lookaheadSeconds)
{
    if (font == nullptr || store == nullptr) return;
    for (struct tsf_voice* v = font->voices, *end = v + font->voiceNum; v != end; ++v)
    {
        if (v->playingPreset == -1 || v->region == nullptr) continue;
        const struct tsf_region* r = v->region;
        const double ratio = tsf_timecents2Secsd (v->pitchInputTimecents) * v->pitchOutputFactor;
        const uint32_t ahead = (uint32_t) std::min (1e8, ratio * lookaheadSeconds * sampleRate) + SampleStore::kPageFrames;
        const uint32_t cur = (uint32_t) v->sourceSamplePosition;
        const bool looping = v->loopStart < v->loopEnd;
        const uint32_t stopAt = looping ? std::min (r->end, v->loopEnd + 1u) : r->end;
        const uint32_t to = std::min<uint64_t> ((uint64_t) cur + ahead, stopAt);
        int budget = 8;
        for (uint32_t pg = cur >> SampleStore::kPageShift; pg <= (to >> SampleStore::kPageShift) && budget > 0; ++pg, --budget)
            store->request (pg);
        if (looping && (uint64_t) cur + ahead > v->loopEnd)
        {
            // We'll wrap inside the lookahead window: fetch the start of the loop too.
            const uint64_t over = (uint64_t) cur + ahead - v->loopEnd;
            const uint32_t to2 = (uint32_t) std::min<uint64_t> ((uint64_t) v->loopStart + over, v->loopEnd);
            for (uint32_t pg = v->loopStart >> SampleStore::kPageShift; pg <= (to2 >> SampleStore::kPageShift) && budget > 0; ++pg, --budget)
                store->request (pg);
        }
    }
}

unsigned SoundFont::missCount() const { return font != nullptr ? font->canopyMisses : 0; }
size_t SoundFont::resident() const { return store != nullptr ? store->residentBytes() : sampleMemory; }

int SoundFont::findPreset (int bank, int program) const
{
    for (int i = 0; i < (int) presetList.size(); ++i)
        if (presetList[(size_t) i].bank == bank && presetList[(size_t) i].program == program) return i;
    return -1;
}

void SoundFont::setSampleRate (double sr)
{
    sampleRate = sr;
    if (font != nullptr) tsf_set_output (font, TSF_STEREO_INTERLEAVED, (int) sr, 0.0f);
}

void SoundFont::setMaxVoices (int n)
{
    maxVoices = n < 8 ? 8 : n;
    if (font != nullptr) tsf_set_max_voices (font, maxVoices);
}

void SoundFont::selectPreset (int presetIndex)
{
    if (font == nullptr || presetIndex < 0 || presetIndex >= (int) presetList.size() || presetIndex == activePreset) return;
    tsf_channel_sounds_off_all (font, kChannel);
    tsf_channel_set_presetindex (font, kChannel, presetIndex);
    activePreset = presetIndex;
}

void SoundFont::noteOn (int key, float velocity01)
{
    if (font == nullptr) return;
    if (velocity01 < 0.0f) velocity01 = 0.0f;
    if (velocity01 > 1.0f) velocity01 = 1.0f;
    tsf_channel_note_on (font, kChannel, key, velocity01);
}

void SoundFont::noteOff (int key)           { if (font) tsf_channel_note_off (font, kChannel, key); }
void SoundFont::allNotesOff()               { if (font) tsf_channel_note_off_all (font, kChannel); }
void SoundFont::allSoundOff()               { if (font) tsf_channel_sounds_off_all (font, kChannel); }
void SoundFont::killAllVoices()
{
    if (font == nullptr) return;
    for (struct tsf_voice* v = font->voices, *end = v + font->voiceNum; v != end; ++v) v->playingPreset = -1;
}
void SoundFont::setSustain (bool on)        { if (font) tsf_channel_set_sustain (font, kChannel, on ? 1 : 0); }
void SoundFont::setPitchWheel (int v)       { if (font) tsf_channel_set_pitchwheel (font, kChannel, v < 0 ? 0 : (v > 16383 ? 16383 : v)); }
void SoundFont::setPitchBendRange (float s) { if (font) tsf_channel_set_pitchrange (font, kChannel, s); }
void SoundFont::setVolume (float v)         { if (font) tsf_channel_set_volume (font, kChannel, v < 0.0f ? 0.0f : v); }
void SoundFont::setPan (float p)            { if (font) tsf_channel_set_pan (font, kChannel, 0.5f + 0.5f * (p < -1.0f ? -1.0f : (p > 1.0f ? 1.0f : p))); }
void SoundFont::setTuning (float semis)     { if (font) tsf_channel_set_tuning (font, kChannel, semis); }
void SoundFont::controlChange (int cc, int value) { if (font) tsf_channel_midi_control (font, kChannel, cc, value); }

void SoundFont::render (float* out, int numFrames, bool mix)
{
    if (font == nullptr)
    {
        if (! mix) for (int i = 0; i < numFrames * 2; ++i) out[i] = 0.0f;
        return;
    }
    tsf_render_float (font, out, numFrames, mix ? 1 : 0);
}

void SoundFont::renderSubset (float* out, int numFrames, bool mix, int first, int stride)
{
    if (font == nullptr)
    {
        if (! mix) for (int i = 0; i < numFrames * 2; ++i) out[i] = 0.0f;
        return;
    }
    tsf_render_float_subset (font, out, numFrames, mix ? 1 : 0, first, stride);
}

int SoundFont::activeVoices() const
{
    return font != nullptr ? tsf_active_voice_count (font) : 0;
}
} // namespace canopy
