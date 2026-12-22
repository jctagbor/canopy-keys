// Canopy Keys - finds, downloads and opens the newest release.
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#pragma once
#include <JuceHeader.h>
#include <atomic>

namespace canopy
{
struct Release { juce::String version, page, url, sha256; juce::int64 bytes = 0; bool valid() const { return version.isNotEmpty(); } };

class Updater : private juce::Thread
{
public:
    Updater() : juce::Thread ("Canopy updater") {}
    ~Updater() override { signalThreadShouldExit(); stopThread (15000); }

    void check (std::function<void (bool reached, Release newer)> done);          // newer.valid() = there is an update
    void download (const Release& r, std::function<void (juce::File installer, juce::String error)> done);
    bool busy() const { return isThreadRunning(); }
    float progress() const { return fraction.load(); }

    static bool isNewer (const juce::String& a, const juce::String& than);
    static Release parse (const juce::String& json, const juce::String& platformSuffix);   // from GitHub's "latest release"
    static juce::String platformSuffix();

private:
    void run() override { if (work) work(); }
    std::function<void()> work;
    std::atomic<float> fraction { 0.0f };
};
} // namespace canopy
