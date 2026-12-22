// Canopy Keys - records the singer from any microphone, next to the instrument.
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#include "MicRecorder.h"

namespace canopy
{
// Shared-mode drivers only: the instrument may be holding the ASIO or exclusive-mode one.
static bool usableType (const juce::String& t)
{
    return ! t.containsIgnoreCase ("ASIO") && ! t.containsIgnoreCase ("Exclusive") && ! t.containsIgnoreCase ("Low Latency") && ! t.containsIgnoreCase ("DirectSound");
}

MicRecorder::~MicRecorder()
{
    if (devices != nullptr) { devices->removeAudioCallback (this); devices->closeAudioDevice(); }
    active = nullptr;
    writer.reset();
    disk.stopThread (3000);
}

juce::StringArray MicRecorder::inputs()
{
    juce::AudioDeviceManager m;
    juce::StringArray names;
    for (auto* t : m.getAvailableDeviceTypes())
        if (usableType (t->getTypeName())) { t->scanForDevices(); names.addArray (t->getDeviceNames (true)); }
    names.removeDuplicates (false);
    return names;
}

void MicRecorder::choose (const juce::String& inputName, std::function<void (const juce::String&)> done)
{
    if (recording) return;
    if (devices != nullptr) { devices->removeAudioCallback (this); devices->closeAudioDevice(); devices = nullptr; }
    name = {};
    if (inputName.isEmpty()) { if (done) done ({}); return; }
    juce::RuntimePermissions::request (juce::RuntimePermissions::recordAudio, [weak = juce::WeakReference<MicRecorder> (this), inputName, done] (bool granted)
    {
        juce::MessageManager::callAsync ([weak, inputName, done, granted]
        {
            if (weak == nullptr) return;
            const auto err = granted ? weak->open (inputName) : juce::String ("Canopy Keys isn't allowed to use the microphone. You can change that in your system's privacy settings.");
            if (done) done (err);
        });
    });
}

juce::String MicRecorder::open (const juce::String& inputName)
{
    auto m = std::make_unique<juce::AudioDeviceManager>();
    for (auto* t : m->getAvailableDeviceTypes())
    {
        if (! usableType (t->getTypeName())) continue;
        t->scanForDevices();
        if (! t->getDeviceNames (true).contains (inputName)) continue;
        m->setCurrentAudioDeviceType (t->getTypeName(), true);
        juce::AudioDeviceManager::AudioDeviceSetup s;
        s.inputDeviceName = inputName;
        s.outputDeviceName = {};
        s.bufferSize = 512;
        s.useDefaultInputChannels = true;
        s.useDefaultOutputChannels = false;
        const auto err = m->initialise (2, 0, nullptr, false, {}, &s);
        if (err.isNotEmpty()) return err;
        if (m->getCurrentAudioDevice() == nullptr) return "This microphone couldn't be opened.";
        devices = std::move (m);
        name = inputName;
        devices->addAudioCallback (this);
        return {};
    }
    return "This microphone isn't connected.";
}

void MicRecorder::audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut, int n, const juce::AudioIODeviceCallbackContext&)
{
    const double nowMs = juce::Time::getMillisecondCounterHiRes();
    for (int c = 0; c < numOut; ++c) if (out[c] != nullptr) juce::FloatVectorOperations::clear (out[c], n);
    if (mono.getNumSamples() < n) mono.setSize (1, n, false, false, true);
    auto* d = mono.getWritePointer (0);
    juce::FloatVectorOperations::clear (d, n);
    // Many interfaces show a mic on one of two channels: take the sum, not the average.
    for (int c = 0; c < numIn; ++c) if (in[c] != nullptr) juce::FloatVectorOperations::add (d, in[c], n);
    const float p = mono.getMagnitude (0, n);
    if (p > peak.load()) peak = p;

    const juce::SpinLock::ScopedTryLockType sl (writerLock);
    if (! sl.isLocked() || active == nullptr) return;
    if (firstMs.load() < 0.0) firstMs = nowMs - 1000.0 * n / rate.load() - latencyMs.load();   // when this block's first sample was in the air
    const float* chans[] = { d };
    active->write (chans, n);
    if (tapping.load())
    {
        const auto scope = tapFifo.write (n);
        if (scope.blockSize1 > 0) juce::FloatVectorOperations::copy (tapData.data() + scope.startIndex1, d, scope.blockSize1);
        if (scope.blockSize2 > 0) juce::FloatVectorOperations::copy (tapData.data() + scope.startIndex2, d + scope.blockSize1, scope.blockSize2);
    }
}

void MicRecorder::readTap (std::vector<float>& out)
{
    const auto scope = tapFifo.read (tapFifo.getNumReady());
    out.insert (out.end(), tapData.begin() + scope.startIndex1, tapData.begin() + scope.startIndex1 + scope.blockSize1);
    out.insert (out.end(), tapData.begin() + scope.startIndex2, tapData.begin() + scope.startIndex2 + scope.blockSize2);
}

bool MicRecorder::start (const juce::File& rawFile)
{
    if (! isOn() || recording) return false;
    raw = rawFile;
    auto os = raw.createOutputStream();
    std::unique_ptr<juce::AudioFormatWriter> w;
    if (os != nullptr) w.reset (juce::WavAudioFormat().createWriterFor (os.get(), rate.load(), 1, 24, {}, 0));
    if (w == nullptr) return false;
    os.release();
    if (! disk.isThreadRunning()) disk.startThread();
    writer = std::make_unique<juce::AudioFormatWriter::ThreadedWriter> (w.release(), disk, 1 << 17);
    firstMs = -1.0;
    { const juce::SpinLock::ScopedLockType sl (writerLock); active = writer.get(); }
    return recording = true;
}

bool MicRecorder::stop (const juce::File& dest, double zeroMs, double length)
{
    if (! recording) return false;
    { const juce::SpinLock::ScopedLockType sl (writerLock); active = nullptr; }
    writer.reset();
    recording = false;
    const bool ok = firstMs.load() >= 0.0 && alignFile (raw, dest, (firstMs.load() - zeroMs) / 1000.0, length);
    if (ok) raw.deleteFile();
    return ok;
}

bool MicRecorder::alignFile (const juce::File& rawFile, const juce::File& dest, double offset, double length)
{
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> rd (fm.createReaderFor (rawFile));
    if (rd == nullptr || length <= 0.0) return false;
    dest.deleteFile();
    auto os = dest.createOutputStream();
    if (os == nullptr) return false;
    std::unique_ptr<juce::AudioFormatWriter> w (juce::WavAudioFormat().createWriterFor (os.get(), rd->sampleRate, 1, 24, {}, 0));
    if (w == nullptr) return false;
    os.release();
    // Reading before the start or past the end of a file gives silence, which is just what's needed.
    const auto from = (juce::int64) std::llround (-offset * rd->sampleRate);
    const auto total = (juce::int64) std::llround (length * rd->sampleRate);
    juce::AudioBuffer<float> b (1, 65536);
    for (juce::int64 done = 0; done < total;)
    {
        const int n = (int) juce::jmin ((juce::int64) b.getNumSamples(), total - done);
        b.clear();
        rd->read (&b, 0, n, from + done, true, false);
        if (! w->writeFromAudioSampleBuffer (b, 0, n)) return false;
        done += n;
    }
    return true;
}
} // namespace canopy
