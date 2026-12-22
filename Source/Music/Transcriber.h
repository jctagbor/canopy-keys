// Canopy Keys - turns a recorded voice into words with times, on this computer (whisper.cpp).
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#pragma once
#include <JuceHeader.h>
#include "Lyrics.h"
#include <atomic>

namespace canopy
{
// The speech models people can choose from; downloaded once, on first use.
struct SpeechModel { const char* id; const char* label; const char* file; juce::int64 bytes; int alignmentPreset; };
const std::vector<SpeechModel>& speechModels();

class Transcriber : private juce::Thread
{
public:
    enum class State { Idle, Downloading, Listening, Done, Failed };
    struct Result { juce::File song; std::vector<SungWord> words; };

    Transcriber() : juce::Thread ("Canopy lyrics") {}
    ~Transcriber() override { cancel(); }

    static bool available();                         // false where speech recognition isn't built in (Android)
    static juce::File modelFile (const SpeechModel&);
    static bool hasModel (const SpeechModel&);

    // Message thread. Downloads the model if needed, then transcribes. onFinished runs on the message thread.
    bool start (const juce::File& audio, const juce::File& songFolder, const SpeechModel&, const juce::String& language,
                std::function<void (bool ok, Result)> onFinished);
    void cancel();
    bool busy() const { return isThreadRunning(); }
    State state() const { return now.load(); }
    float progress() const { return fraction.load(); }   // 0..1 of the current step
    juce::String error() const { const juce::ScopedLock sl (lock); return problem; }
    juce::File song() const { return job.song; }

    // Blocking worker, also used by the test tool.
    static bool transcribe (const juce::File& audio, const juce::File& model, int alignmentPreset, const juce::String& language,
                            std::vector<SungWord>& out, juce::String& error, std::atomic<float>* progress, std::function<bool()> shouldStop);

private:
    void run() override;
    bool download (juce::String& error);
    struct Job { juce::File audio, song; const SpeechModel* model = nullptr; juce::String language; std::function<void (bool, Result)> done; } job;
    std::atomic<State> now { State::Idle };
    std::atomic<float> fraction { 0.0f };
    juce::CriticalSection lock;
    juce::String problem;
};
} // namespace canopy
