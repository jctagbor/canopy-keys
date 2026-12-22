// Canopy Keys - cameras in, video file out. Each platform's own media system does the work:
// Video_mac.mm (AVFoundation), Video_windows.cpp (Media Foundation), Video_none.cpp elsewhere.
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#pragma once
#include <JuceHeader.h>

namespace canopy
{
struct CameraInfo { juce::String id, name; };

class Camera
{
public:
    // Called on a camera thread. Pixels are 32-bit BGRA, top row first.
    using FrameFn = std::function<void (const juce::uint8* bgra, int width, int height, int bytesPerRow)>;
    virtual ~Camera() = default;

    static bool supported();
    static juce::Array<CameraInfo> list();
    static void askPermission (std::function<void (bool)> done);                       // done on the message thread
    static std::unique_ptr<Camera> open (const juce::String& id, FrameFn onFrame, juce::String& error);
};

class VideoWriter
{
public:
    virtual ~VideoWriter() = default;
    // H.264 + AAC in an .mp4. Frames are BGRA, top row first, `width` x `height`, tightly packed (width * 4).
    static std::unique_ptr<VideoWriter> create (const juce::File& file, int width, int height, int fps, int sampleRate, juce::String& error);
    virtual bool addFrame (const juce::uint8* bgra, double seconds) = 0;
    virtual bool addAudio (const float* interleavedStereo, int numFrames, juce::int64 firstFrame) = 0;
    virtual bool finish (juce::String& error) = 0;
    juce::String problem;      // why addFrame / addAudio said no
};
} // namespace canopy
