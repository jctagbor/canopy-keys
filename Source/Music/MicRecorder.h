// Canopy Keys - records the singer from any microphone, next to the instrument.
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#pragma once
#include <JuceHeader.h>
#include <atomic>

namespace canopy
{
// The microphone has its own audio device, separate from the one the instrument plays through, so
// it works with any interface (and inside a DAW) and can never add latency to the keys.
class MicRecorder : private juce::AudioIODeviceCallback
{
public:
    MicRecorder() = default;
    ~MicRecorder() override;

    static juce::StringArray inputs();                          // names for a menu
    void choose (const juce::String& inputName, std::function<void (const juce::String& error)> done);   // "" = off; asks permission
    juce::String chosen() const { return name; }
    bool isOn() const { return name.isNotEmpty() && devices != nullptr; }
    float level() { return peak.exchange (0.0f); }

    bool start (const juce::File& rawFile);
    // Finishes and writes `dest`, lined up so that its 0:00 is `zeroMs` (Time::getMillisecondCounterHiRes)
    // and exactly `length` seconds long. False if there was nothing to keep.
    bool stop (const juce::File& dest, double zeroMs, double length);
    bool isRecording() const { return recording; }

    // A copy of what's being recorded, for the video. Reading appends to `out`.
    void setTap (bool on) { if (on) tapFifo.reset(); tapping = on; }
    void readTap (std::vector<float>& out);
    double startedMs() const { return firstMs.load(); }        // -1 until the first sound arrives
    double sampleRate() const { return rate.load(); }

    static bool alignFile (const juce::File& raw, const juce::File& dest, double offsetSeconds, double length);

private:
    void audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut, int n, const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice* d) override { rate = d->getCurrentSampleRate(); latencyMs = 1000.0 * d->getInputLatencyInSamples() / juce::jmax (1.0, rate.load()); }
    void audioDeviceStopped() override {}
    juce::String open (const juce::String& inputName);

    std::unique_ptr<juce::AudioDeviceManager> devices;
    juce::String name;
    std::atomic<double> rate { 48000.0 }, latencyMs { 0.0 }, firstMs { -1.0 };
    std::atomic<float> peak { 0.0f };
    juce::TimeSliceThread disk { "Canopy mic" };
    juce::SpinLock writerLock;
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> writer;
    juce::AudioFormatWriter::ThreadedWriter* active = nullptr;
    juce::AbstractFifo tapFifo { 1 << 18 };
    std::vector<float> tapData = std::vector<float> (1 << 18);
    std::atomic<bool> tapping { false };
    juce::AudioBuffer<float> mono;
    juce::File raw;
    bool recording = false;
    JUCE_DECLARE_WEAK_REFERENCEABLE (MicRecorder)
};
} // namespace canopy
