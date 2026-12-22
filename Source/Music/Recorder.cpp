// Canopy Keys - records what you play (audio + MIDI together) and plays recordings back.
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#include "Recorder.h"

namespace canopy
{
Recorder::Recorder()
{
    formats.registerBasicFormats();
}

Recorder::~Recorder()
{
    if (recording) { Song s; stop (s); }
    stopPlayback();
    disk.stopThread (4000);
}

// ---------------------------------------------------------------- audio thread
void Recorder::prepare (double rate, int blockSize)
{
    // A recording can't change sample rate halfway: close it off; the UI saves what there is.
    if (std::abs (rate - sampleRate.load()) > 0.5)
    {
        const juce::SpinLock::ScopedLockType sl (writerLock);
        if (active != nullptr) { active = nullptr; lost = true; }
    }
    sampleRate = rate;
    const int n = juce::jmax (blockSize, 512);
    scratch.setSize (2, n);
    transport.prepareToPlay (n, rate);
    voice.prepareToPlay (n, rate);
}

void Recorder::pushMidi (const juce::MidiMessage& m, int frame)
{
    const int size = m.getRawDataSize();
    if (size < 1 || size > 3) return;
    const auto scope = fifo.write (1);
    if (scope.blockSize1 <= 0) return;
    auto& it = items[(size_t) scope.startIndex1];
    const auto* raw = m.getRawData();
    for (int i = 0; i < 3; ++i) it.b[i] = i < size ? raw[i] : (juce::uint8) 0;
    it.liveTime = clock.load() + frame / sampleRate.load();
    const juce::SpinLock::ScopedTryLockType sl (writerLock);
    it.sample = sl.isLocked() && active != nullptr ? written.load() + frame : -1;
}

void Recorder::addPlayback (float* left, float* right, int n)
{
    if (! mixing.load()) return;
    for (int done = 0; done < n;)
    {
        const int len = juce::jmin (n - done, scratch.getNumSamples());
        if (len <= 0) return;
        juce::AudioSourceChannelInfo info (&scratch, 0, len);
        for (auto* t : { &transport, &voice })
        {
            t->getNextAudioBlock (info);
            juce::FloatVectorOperations::add (left + done, scratch.getReadPointer (0), len);
            juce::FloatVectorOperations::add (right + done, scratch.getReadPointer (1), len);
        }
        done += len;
    }
}

void Recorder::capture (const float* left, const float* right, int n)
{
    clock = clock.load() + n / sampleRate.load();
    const juce::SpinLock::ScopedTryLockType sl (writerLock);
    if (! sl.isLocked() || active == nullptr) return;
    if (firstMs.load() < 0.0) firstMs = juce::Time::getMillisecondCounterHiRes();
    const float* chans[] = { left, right };
    // Only count what was stored, so notes and audio stay together even if the disk stalls.
    if (active->write (chans, n)) written += n; else { overflow = true; return; }
    if (tapping.load())
    {
        const auto scope = tapFifo.write (n);
        int src = 0;
        auto put = [&] (int start, int count) { for (int i = 0; i < count; ++i, ++src) { tapData[(size_t) (start + i) * 2] = left[src]; tapData[(size_t) (start + i) * 2 + 1] = right[src]; } };
        put (scope.startIndex1, scope.blockSize1);
        put (scope.startIndex2, scope.blockSize2);
    }
}

// ---------------------------------------------------------------- recording
bool Recorder::start (juce::String& error)
{
    if (recording) return true;
    stopPlayback();
    pump();
    const auto now = juce::Time::getCurrentTime();
    song = {};
    song.folder = Song::createFolder (now);
    song.created = now.toMilliseconds();
    song.title = now.formatted ("Recording %d %b, %H:%M");
    recordRate = sampleRate.load();

    auto os = song.audioFile().createOutputStream();
    std::unique_ptr<juce::AudioFormatWriter> w;
    if (os != nullptr) w.reset (juce::WavAudioFormat().createWriterFor (os.get(), recordRate, 2, 24, {}, 0));
    if (w == nullptr)
    {
        error = "Couldn't create a recording in " + Song::libraryFolder().getFullPathName();
        song.folder.deleteRecursively();
        return false;
    }
    os.release();   // the writer owns it now
    if (! disk.isThreadRunning()) disk.startThread();
    writer = std::make_unique<juce::AudioFormatWriter::ThreadedWriter> (w.release(), disk, 1 << 18);
    writer->setFlushInterval ((int) recordRate * 5);   // a crash loses seconds, not the take
    written = 0;
    firstMs = -1.0;
    overflow = false;
    lost = false;
    {
        const juce::SpinLock::ScopedLockType sl (writerLock);
        active = writer.get();
    }
    recording = true;
    return true;
}

bool Recorder::stop (Song& out)
{
    if (! recording) return false;
    {
        const juce::SpinLock::ScopedLockType sl (writerLock);
        active = nullptr;
    }
    pump();
    writer.reset();   // writes what's left and closes the file
    recording = false;
    lost = false;
    song.length = (double) written.load() / recordRate;

    // Lift anything still held when recording stopped, so no note hangs in the MIDI file.
    const auto still = song.notesAt (1.0e12);
    for (size_t n = 0; n < 128; ++n) if (still[n]) song.events.push_back ({ song.length, 0x80, (juce::uint8) n, 0 });
    song.saveMidi();
    out = std::move (song);
    song = {};
    return true;
}

void Recorder::readTap (std::vector<float>& out)
{
    const auto scope = tapFifo.read (tapFifo.getNumReady());
    auto take = [&] (int start, int count) { out.insert (out.end(), tapData.begin() + start * 2, tapData.begin() + (start + count) * 2); };
    take (scope.startIndex1, scope.blockSize1);
    take (scope.startIndex2, scope.blockSize2);
}

double Recorder::recordedSeconds() const { return recording ? (double) written.load() / recordRate : 0.0; }

void Recorder::pump()
{
    const auto scope = fifo.read (fifo.getNumReady());
    auto take = [this] (int start, int count)
    {
        for (int i = start; i < start + count; ++i)
        {
            const auto& it = items[(size_t) i];
            const int type = it.b[0] & 0xf0;
            if (recording && it.sample >= 0)
                song.events.push_back ({ (double) it.sample / recordRate, it.b[0], it.b[1], it.b[2] });
            const bool note = type == 0x90 || type == 0x80;
            if (note && it.b[1] >= ignoreLow && it.b[1] <= ignoreHigh) continue;
            if (type == 0x90 && it.b[2] > 0) live.noteOn (it.liveTime, it.b[1]);
            else if (note) live.noteOff (it.liveTime, it.b[1]);
            else if (type == 0xb0 && it.b[1] == 64) live.pedal (it.liveTime, it.b[2] >= 64);
            else if (type == 0xb0 && (it.b[1] == 120 || it.b[1] == 123)) live.reset();
        }
    };
    take (scope.startIndex1, scope.blockSize1);
    take (scope.startIndex2, scope.blockSize2);
    live.advance (clock.load());
}

// ---------------------------------------------------------------- playback
bool Recorder::play (const juce::File& audio, const juce::File& vocal, double from)
{
    if (recording) return false;
    stopPlayback();
    auto* reader = formats.createReaderFor (audio);
    if (reader == nullptr) return false;
    source = std::make_unique<juce::AudioFormatReaderSource> (reader, true);
    if (! disk.isThreadRunning()) disk.startThread();
    transport.setSource (source.get(), 65536, &disk, reader->sampleRate);
    transport.setPosition (from);
    if (auto* vr = vocal.existsAsFile() ? formats.createReaderFor (vocal) : nullptr)
    {
        voiceSource = std::make_unique<juce::AudioFormatReaderSource> (vr, true);
        voice.setSource (voiceSource.get(), 65536, &disk, vr->sampleRate);
        voice.setPosition (from);
        voice.start();
    }
    transport.start();
    playing = true;
    mixing = true;
    return true;
}

void Recorder::stopPlayback()
{
    transport.stop();        // fades out over the next block
    voice.stop();
    mixing = false;
    transport.setSource (nullptr);
    voice.setSource (nullptr);
    source = nullptr;
    voiceSource = nullptr;
    playing = false;
}
} // namespace canopy
