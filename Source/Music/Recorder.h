// Canopy Keys - records what you play (audio + MIDI together) and plays recordings back.
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#pragma once
#include <JuceHeader.h>
#include "Song.h"
#include <array>
#include <atomic>

namespace canopy
{
class Recorder
{
public:
    Recorder();
    ~Recorder();

    // ---- audio thread
    void prepare (double sampleRate, int blockSize);
    void pushMidi (const juce::MidiMessage& m, int frame);      // call before process() for the same block
    void addPlayback (float* left, float* right, int n);        // mixes the replay in
    void capture (const float* left, const float* right, int n);// the finished output of this block

    // ---- message thread
    bool start (juce::String& error);
    bool stop (Song& out);                                      // false if nothing was being recorded
    bool isRecording() const { return recording; }
    juce::File songFolder() const { return song.folder; }
    bool interrupted() const { return lost.load(); }            // the sample rate changed under us
    double startedMs() const { return firstMs.load(); }         // Time::getMillisecondCounterHiRes at 0:00 of the recording
    double recordedSeconds() const;
    // A copy of what's being recorded, for the video. Reading appends to `out`.
    void setTap (bool on) { if (on) tapFifo.reset(); tapping = on; }
    void readTap (std::vector<float>& out);
    bool diskFellBehind() const { return overflow.load(); }

    void pump();                                                // moves MIDI from the audio thread; feeds the chord tracker
    ChordTracker live;
    int ignoreLow = -1, ignoreHigh = -1;                        // Pads zone, not part of chords
    void resetLive() { live.reset(); }

    bool play (const juce::File& audio, const juce::File& vocal, double from);   // vocal may not exist
    void setBalance (float keysGain, float voiceGain) { transport.setGain (keysGain); voice.setGain (voiceGain); }
    void stopPlayback();
    bool isPlaying() const { return playing; }
    double position() const { return transport.getCurrentPosition(); }
    void seek (double seconds) { transport.setPosition (seconds); voice.setPosition (seconds); }
    bool playbackFinished() const { return playing && transport.hasStreamFinished(); }

private:
    struct Item { double liveTime; juce::int64 sample; juce::uint8 b[3]; };   // sample = -1 when not recording
    juce::AbstractFifo fifo { 8192 };
    std::array<Item, 8192> items;
    std::atomic<double> sampleRate { 48000.0 };
    std::atomic<double> clock { 0.0 };                          // seconds of audio processed: drives the live tracker

    juce::TimeSliceThread disk { "Canopy recorder" };
    juce::SpinLock writerLock;
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> writer;
    juce::AudioFormatWriter::ThreadedWriter* active = nullptr;  // guarded by writerLock
    std::atomic<juce::int64> written { 0 };
    std::atomic<double> firstMs { -1.0 };
    juce::AbstractFifo tapFifo { 1 << 18 };
    std::vector<float> tapData = std::vector<float> (2 << 18);
    std::atomic<bool> tapping { false };
    std::atomic<bool> overflow { false }, lost { false };
    bool recording = false;
    double recordRate = 48000.0;
    Song song;

    juce::AudioFormatManager formats;
    std::unique_ptr<juce::AudioFormatReaderSource> source, voiceSource;
    juce::AudioTransportSource transport, voice;
    juce::AudioBuffer<float> scratch;
    std::atomic<bool> mixing { false };
    bool playing = false;
};
} // namespace canopy
