// Canopy Keys - SoundFont instrument rack for live keys players
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.
//
// SoundFont: a loaded .sf2 file. Wraps TinySoundFont (tsf.h, MIT) and keeps every
// call that can allocate memory off the audio thread. After load() returns, the
// object is real-time safe: noteOn / noteOff / render never allocate.

#pragma once
#include <string>
#include <vector>
#include <cstdint>
#include <cstddef>

struct tsf; // TinySoundFont handle (opaque here)

namespace canopy
{
struct PresetInfo
{
    int bank = 0;
    int program = 0;
    std::string name;
};

class SoundFont
{
public:
    SoundFont();
    ~SoundFont();

    SoundFont (const SoundFont&) = delete;
    SoundFont& operator= (const SoundFont&) = delete;

    // Load from raw bytes of an .sf2 (or .sf3 is NOT supported - plain sf2 only).
    // Builds the preset list, sets the output format and pre-allocates `maxVoices`
    // voices so the audio thread never reallocates. Call off the audio thread.
    bool load (const void* bytes, size_t numBytes, double sampleRate, int maxVoices, std::string& error);

    bool isLoaded() const { return font != nullptr; }
    const std::vector<PresetInfo>& presets() const { return presetList; }
    int numPresets() const { return (int) presetList.size(); }
    int findPreset (int bank, int program) const;
    const std::string& path() const { return sourcePath; }
    void setPath (const std::string& p) { sourcePath = p; }
    size_t sampleBytes() const { return sampleMemory; }
    double outputSampleRate() const { return sampleRate; }

    // ----- real-time safe from here on (audio thread) -----
    void setSampleRate (double sr);           // only when not rendering (prepareToPlay)
    void setMaxVoices (int n);                // only when not rendering
    void selectPreset (int presetIndex);
    int  currentPreset() const { return activePreset; }
    void noteOn (int key, float velocity01);
    void noteOff (int key);
    void allNotesOff();                       // release (respects sustain)
    void allSoundOff();                       // very short fade-out (no click)
    void killAllVoices();                     // hard stop, this sample (panic)
    void setSustain (bool on);
    void setPitchWheel (int value0to16383);
    void setPitchBendRange (float semitones);
    void setVolume (float linear01);
    void setPan (float minus1to1);
    void setTuning (float semitones);
    void controlChange (int cc, int value);
    void render (float* interleavedStereo, int numFrames, bool mix);
    int  activeVoices() const;

private:
    tsf* font = nullptr;
    std::vector<PresetInfo> presetList;
    std::string sourcePath;
    size_t sampleMemory = 0;
    int activePreset = -1;
    int maxVoices = 128;
    double sampleRate = 48000.0;
};
} // namespace canopy
