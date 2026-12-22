// Canopy Keys - tutorial videos: cameras, the on-screen keyboard and the chord names in one picture.
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#pragma once
#include <JuceHeader.h>
#include "Video.h"
#include "../Music/Recorder.h"
#include "../Music/MicRecorder.h"
#include <deque>

namespace canopy
{
struct StudioScene { NoteSet notes; juce::String chord, lyric; };
enum class StudioLayout { HandsBig = 0, FaceBig, SideBySide, Stacked };
static constexpr int kStudioW = 1280, kStudioH = 720, kStudioFps = 30;

void drawStudio (juce::Graphics& g, const juce::Image& face, const juce::Image& hands, const StudioScene& scene, StudioLayout layout, bool mirrorFace);

class StudioEngine : private juce::Thread
{
public:
    StudioEngine (Recorder& r, MicRecorder& m) : juce::Thread ("Canopy studio"), recorder (r), mic (m) {}
    ~StudioEngine() override;

    // ---- message thread
    juce::String useCamera (int slot, const juce::String& id);            // slot 0 = face, 1 = hands; "" = none. Returns an error or "".
    juce::String cameraId (int slot) const { return ids[(size_t) slot]; }
    void setWatching (bool on);                                           // the preview is on screen
    void setLook (StudioLayout l, bool mirrorFace) { layout = (int) l; mirror = mirrorFace; }
    void setScene (StudioScene s);
    juce::Image preview() const { const juce::ScopedLock sl (previewLock); return shown; }
    juce::uint32 framesShown() const { return frameCount.load(); }

    bool startVideo (const juce::File& file, double keysRate);            // right after Recorder::start
    void finishVideo();                                                   // right after Recorder::stop
    bool makingVideo() const { return state.load() != 0; }
    juce::String takeResult (juce::File& file);                           // once finished: "" + file, or what went wrong + File()
    bool hasResult() const { return resultReady.load(); }

private:
    void run() override;
    void compose (juce::Image& target);
    void pullAudio (VideoWriter& w, bool last);
    void frameFrom (int slot, const juce::uint8* px, int w, int h, int stride);
    void finished (const juce::String& error);

    Recorder& recorder;
    MicRecorder& mic;
    std::array<juce::String, 2> ids;
    std::array<std::unique_ptr<Camera>, 2> cameras;
    mutable juce::CriticalSection frameLock, previewLock, sceneLock;
    std::array<juce::Image, 2> latest;
    juce::Image shown;
    std::deque<std::pair<double, StudioScene>> scenes;
    std::atomic<int> layout { 0 }, state { 0 };                           // state: 0 idle, 1 recording, 2 finishing
    std::atomic<bool> mirror { true }, watching { false }, resultReady { false };
    std::atomic<juce::uint32> frameCount { 0 };
    juce::File videoFile;
    double rate = 48000.0;
    juce::String result, audioTrouble;

    // audio on its way into the file
    std::vector<float> keys, voice, mixed;
    juce::int64 framesOut = 0, voiceBase = 0;
};
} // namespace canopy
