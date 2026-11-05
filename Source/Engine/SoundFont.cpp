// Canopy Keys - SoundFont instrument rack for live keys players
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#include "SoundFont.h"
#include <algorithm>
#include <string>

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
}

bool SoundFont::load (const void* bytes, size_t numBytes, double sr, int voices, std::string& error)
{
    if (font != nullptr) { tsf_close (font); font = nullptr; }
    presetList.clear();
    activePreset = -1;

    if (bytes == nullptr || numBytes < 12) { error = "File is empty"; return false; }
    if (numBytes > (size_t) 0x7fffffff) { error = "File is larger than 2 GB"; return false; }

    const char* p = (const char*) bytes;
    if (! (p[0] == 'R' && p[1] == 'I' && p[2] == 'F' && p[3] == 'F' && p[8] == 's' && p[9] == 'f' && p[10] == 'b' && p[11] == 'k'))
    {
        error = "Not a SoundFont (.sf2) file";
        return false;
    }

    // RIFF declares its own length; a shorter file was cut off while downloading or copying.
    const size_t declared = (size_t) ((unsigned char) p[4] | ((unsigned char) p[5] << 8) | ((unsigned char) p[6] << 16) | ((size_t) (unsigned char) p[7] << 24)) + 8;
    if (declared > numBytes + 1)
    {
        error = "File is incomplete: it should be " + std::to_string (declared / 1048576) + " MB but is only "
              + std::to_string (numBytes / 1048576) + " MB. The download or copy was cut off - get the file again.";
        return false;
    }
    // Compressed SoundFonts (.sf3 / ifil major 3, Ogg Vorbis samples) are not supported by this engine.
    const size_t ifil = std::string (p, std::min<size_t> (numBytes, 256)).find ("ifil");
    if (ifil != std::string::npos && ifil + 10 <= numBytes && (unsigned char) p[ifil + 8] >= 3)
    {
        error = "This is a compressed SoundFont (version 3 / .sf3). Convert it to .sf2 with Polyphone and load that.";
        return false;
    }

    font = tsf_load_memory (bytes, (int) numBytes);
    if (font == nullptr)
    {
        error = "Could not read this SoundFont - the file may be damaged.";
        return false;
    }

    sampleRate = sr;
    maxVoices = voices < 8 ? 8 : voices;
    tsf_set_output (font, TSF_STEREO_INTERLEAVED, (int) sampleRate, 0.0f);
    if (! tsf_set_max_voices (font, maxVoices))
    {
        tsf_close (font); font = nullptr;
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
    if (n == 0) { tsf_close (font); font = nullptr; error = "This SoundFont has no presets"; return false; }

    // Rough RAM figure: the sf2 stores 16-bit samples, tsf keeps them as 32-bit float.
    sampleMemory = numBytes * 2;

    // Create channel 0 now (allocates) and pick the first preset.
    tsf_channel_set_presetindex (font, kChannel, 0);
    tsf_channel_set_volume (font, kChannel, 1.0f);
    tsf_channel_set_pan (font, kChannel, 0.5f);
    activePreset = 0;
    return true;
}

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

int SoundFont::activeVoices() const
{
    return font != nullptr ? tsf_active_voice_count (font) : 0;
}
} // namespace canopy
