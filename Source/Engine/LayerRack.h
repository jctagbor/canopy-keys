// Canopy Keys - SoundFont instrument rack for live keys players
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.
//
// LayerRack: up to kMaxLayers SoundFonts playing at once, each with its own key
// range, velocity range, transpose, tune, level, pan and MIDI channel. The rack
// owns the SoundFont objects. Loading happens on another thread; the audio thread
// swaps a freshly loaded font in with one atomic exchange and hands the old one
// back for deletion off the audio thread. No locks, no allocation while rendering.

#pragma once
#include "SoundFont.h"
#include "RenderPool.h"
#include <atomic>
#include <array>
#include <cstdint>

namespace canopy
{
struct MidiEvent
{
    int frame = 0;            // sample offset inside the block
    uint8_t status = 0;       // full status byte (type | channel)
    uint8_t data1 = 0;
    uint8_t data2 = 0;

    int  type()    const { return status & 0xF0; }
    int  channel() const { return (status & 0x0F) + 1; }  // 1..16
    bool isNoteOn()  const { return type() == 0x90 && data2 > 0; }
    bool isNoteOff() const { return type() == 0x80 || (type() == 0x90 && data2 == 0); }
    bool isCC()      const { return type() == 0xB0; }
    bool isPitchBend() const { return type() == 0xE0; }
};

struct LayerSettings
{
    bool  mute = false;
    bool  solo = false;
    float level = 0.8f;       // 0..1 linear
    float pan = 0.0f;         // -1..1
    float tuneCents = 0.0f;   // -100..100
    int   transpose = 0;      // semitones
    int   lowKey = 0, highKey = 127;
    int   lowVel = 1, highVel = 127;
    int   midiChannel = 0;    // 0 = omni, 1..16
    float velCurve = 0.0f;    // -1 (harder) .. 1 (softer)
    bool  sustain = true;     // responds to the sustain pedal
    bool  pitchBend = true;   // responds to the pitch wheel
};

struct RackSettings
{
    int   padLow = 24, padHigh = 35;   // Canopy Pads drone zone (C1..B1 by default)
    bool  padSilent = true;            // notes in the zone are not played by the layers
    float master = 0.8f;               // 0..1 linear
    float bendRange = 2.0f;            // semitones
    float masterTuneCents = 0.0f;      // global fine tune, -100..100 (A=440 at 0)
};

class LayerRack
{
public:
    static constexpr int kMaxLayers = 8;

    LayerRack();
    ~LayerRack();

    // --- message thread -------------------------------------------------
    // Hand a freshly loaded font to layer `index`. Returns false (and keeps
    // ownership with the caller) if the layer still has a swap in flight; try
    // again after collectRetired(). Passing nullptr unloads the layer.
    bool post (int index, SoundFont* font);
    bool swapInFlight (int index) const;
    // Picks up a font the audio thread has replaced; caller deletes it.
    SoundFont* collectRetired (int index);
    // Asks the audio thread to switch preset on an already-loaded layer.
    void requestPreset (int index, int presetIndex);

    // Read-only access for the UI. The pointer is valid until the next
    // swap - UI code must only read presets()/path(), never render.
    const SoundFont* peek (int index) const { return current[(size_t) index].load (std::memory_order_acquire); }
    int currentPresetOf (int index) const;

    // --- audio thread ---------------------------------------------------
    void prepare (double sampleRate, int maxBlockSize, int maxVoicesPerLayer);
    // Not from the audio thread: number of CPU threads used to render voices (1 = audio thread only).
    void setRenderThreads (int n) { pool.setThreads (n); }
    int  renderThreads() const { return pool.threads(); }
    void setLayerSettings (int index, const LayerSettings& s) { settings[(size_t) index] = s; }
    void setRackSettings (const RackSettings& s) { rack = s; }
    void installPending();   // call at the top of each block
    // Renders numFrames into left/right (overwriting). Events must be sorted by frame.
    void render (float* left, float* right, int numFrames, const MidiEvent* events, int numEvents);
    void panic();            // immediate silence on all layers
    void allNotesOff();      // gentle (releases)
    int  activeVoices() const;
    double currentSampleRate() const { return sampleRate; }
    bool isInPadZone (int note) const { return note >= rack.padLow && note <= rack.padHigh; }
    // Keys currently held per layer (for a UI keyboard display): bit i = note i.
    bool isNoteHeld (int index, int note) const { return played[(size_t) index][(size_t) note] >= 0; }

private:
    void handleEvent (const MidiEvent& e);
    void applySettings (int index, SoundFont& sf);
    bool layerListens (int index, int channel) const;

    std::array<std::atomic<SoundFont*>, kMaxLayers> current {};
    std::array<std::atomic<SoundFont*>, kMaxLayers> pending {};
    std::array<std::atomic<bool>, kMaxLayers> pendingFlag {};
    std::array<std::atomic<SoundFont*>, kMaxLayers> retired {};
    std::array<std::atomic<int>, kMaxLayers> presetRequest {};
    std::array<LayerSettings, kMaxLayers> settings {};
    std::array<LayerSettings, kMaxLayers> applied {};   // what the font currently has
    std::array<std::array<int16_t, 128>, kMaxLayers> played {};  // incoming note -> key sent to the font, -1 none
    std::array<bool, kMaxLayers> sustainDown {};
    std::array<unsigned, kMaxLayers> lastMisses {};
    RackSettings rack;
    RenderPool pool;
    double sampleRate = 48000.0;
    int maxBlock = 0;
    int maxVoices = 128;
    float* scratch = nullptr;   // interleaved stereo, maxBlock frames
};
} // namespace canopy
