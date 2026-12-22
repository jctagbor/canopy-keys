// Canopy Keys - SoundFont instrument rack for live keys players
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Engine/SampleStore.h"
#include "Engine/Sf3Decompress.h"
#include "Music/AppSettings.h"
#include <thread>

namespace canopy
{
static const char* const kNoteNamesSharp[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

// ---------------------------------------------------------------- parameters
juce::AudioProcessorValueTreeState::ParameterLayout KeysProcessor::createLayout()
{
    using P = juce::AudioParameterFloat;
    using I = juce::AudioParameterInt;
    using B = juce::AudioParameterBool;
    using C = juce::AudioParameterChoice;
    juce::AudioProcessorValueTreeState::ParameterLayout L;
    auto range01 = juce::NormalisableRange<float> (0.0f, 1.0f, 0.001f);
    auto pct = [] (float v, int) { return juce::String (juce::roundToInt (v * 100.0f)) + "%"; };

    L.add (std::make_unique<P> (juce::ParameterID { ID::master, 1 }, "Master", range01, 0.8f, juce::AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
    L.add (std::make_unique<P> (juce::ParameterID { ID::revmix, 1 }, "Reverb", range01, 0.12f, juce::AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
    L.add (std::make_unique<P> (juce::ParameterID { ID::revsize, 1 }, "Reverb size", range01, 0.55f, juce::AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
    L.add (std::make_unique<P> (juce::ParameterID { ID::chomix, 1 }, "Chorus", range01, 0.0f, juce::AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
    L.add (std::make_unique<I> (juce::ParameterID { ID::padlow, 1 }, "Pads zone low", 0, 127, 24));
    L.add (std::make_unique<I> (juce::ParameterID { ID::padhigh, 1 }, "Pads zone high", 0, 127, 35));
    L.add (std::make_unique<B> (juce::ParameterID { ID::padsilent, 1 }, "Pads zone silent in Keys", true));
    L.add (std::make_unique<C> (juce::ParameterID { ID::linkfwd, 1 }, "Canopy Link forward", juce::StringArray { "Off", "Pads zone only", "Everything" }, 1));
    L.add (std::make_unique<I> (juce::ParameterID { ID::bend, 1 }, "Pitch bend range", 0, 24, 2));
    L.add (std::make_unique<I> (juce::ParameterID { ID::voices, 1 }, "Voices per layer", 32, 512, 128));
    {
        const int ramMB = (int) juce::SystemStats::getMemorySizeInMegabytes();
       #if JUCE_ANDROID || JUCE_IOS
        // Phones: the OS kills apps that hold too much RAM, and big/little cores make many render
        // threads counter-productive at small buffer sizes.
        const int defCache = juce::jlimit (256, 1536, ramMB > 0 ? ramMB / 10 : 768);
       #else
        const int defCache = juce::jlimit (512, 4096, ramMB > 0 ? ramMB / 4 : 1024);
       #endif
        L.add (std::make_unique<I> (juce::ParameterID { ID::cache, 1 }, "Sample cache (MB)", 256, 16384, defCache));
        const int hw = (int) std::thread::hardware_concurrency();
       #if JUCE_ANDROID || JUCE_IOS
        const int defThreads = juce::jlimit (1, 2, hw > 0 ? hw / 2 : 2);
       #else
        const int defThreads = juce::jlimit (1, 4, hw > 0 ? hw / 2 : 2);
       #endif
        L.add (std::make_unique<I> (juce::ParameterID { ID::threads, 1 }, "Render threads", 1, 8, defThreads));
    }
    L.add (std::make_unique<P> (juce::ParameterID { ID::tune, 1 }, "Master tune", juce::NormalisableRange<float> (-100.0f, 100.0f, 1.0f), 0.0f,
                                juce::AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return juce::String ((int) v) + " ct  (A=" + juce::String (440.0 * std::pow (2.0, v / 1200.0), 1) + ")"; })));

    for (int i = 0; i < kLayers; ++i)
    {
        const juce::String n = "L" + juce::String (i + 1) + " ";
        auto id = [i] (const char* name) { return juce::ParameterID { ID::layer (i, name), 1 }; };
        L.add (std::make_unique<P> (id ("level"), n + "Level", range01, 0.8f, juce::AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        L.add (std::make_unique<P> (id ("pan"), n + "Pan", juce::NormalisableRange<float> (-1.0f, 1.0f, 0.01f), 0.0f));
        L.add (std::make_unique<I> (id ("transpose"), n + "Transpose", -24, 24, 0));
        L.add (std::make_unique<P> (id ("tune"), n + "Fine tune", juce::NormalisableRange<float> (-100.0f, 100.0f, 1.0f), 0.0f));
        L.add (std::make_unique<I> (id ("lokey"), n + "Low key", 0, 127, 0));
        L.add (std::make_unique<I> (id ("hikey"), n + "High key", 0, 127, 127));
        L.add (std::make_unique<I> (id ("lovel"), n + "Low velocity", 1, 127, 1));
        L.add (std::make_unique<I> (id ("hivel"), n + "High velocity", 1, 127, 127));
        L.add (std::make_unique<I> (id ("chan"), n + "MIDI channel", 0, 16, 0));
        L.add (std::make_unique<B> (id ("mute"), n + "Mute", false));
        L.add (std::make_unique<B> (id ("solo"), n + "Solo", false));
        L.add (std::make_unique<P> (id ("velcurve"), n + "Velocity curve", juce::NormalisableRange<float> (-1.0f, 1.0f, 0.01f), 0.0f));
        L.add (std::make_unique<B> (id ("sustain"), n + "Sustain pedal", true));
        L.add (std::make_unique<B> (id ("pbend"), n + "Pitch bend", true));
    }
    return L;
}

KeysProcessor::KeysProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "CanopyKeys", createLayout())
{
    // .sf3 files are decoded once into plain .sf2 copies kept here (see Engine/Sf3Decompress.h).
   #if JUCE_WINDOWS
    const auto sf3Cache = juce::File::getSpecialLocation (juce::File::windowsLocalAppData).getChildFile ("Tagbor Audio/Canopy Keys/Decompressed SF3");
   #elif JUCE_MAC
    const auto sf3Cache = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Library/Caches/Canopy Keys/Decompressed SF3");
   #else
    const auto sf3Cache = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Canopy Keys/Decompressed SF3");
   #endif
    setSf3CacheFolder (sf3Cache.getFullPathName().toStdString());

    for (int i = 0; i < kLayers; ++i)
    {
        loadState[(size_t) i].store (0);
        lastRequestedPreset[(size_t) i] = -1;
        for (int k = 0; k < lpCount; ++k) lp[(size_t) i][(size_t) k] = apvts.getRawParameterValue (ID::layer (i, ID::layerNames[k]));
    }
    const juce::String globals[11] = { ID::master, ID::revmix, ID::revsize, ID::chomix, ID::padlow, ID::padhigh, ID::padsilent, ID::linkfwd, ID::bend, ID::voices, ID::tune };
    for (int k = 0; k < 11; ++k) gp[k] = apvts.getRawParameterValue (globals[k]);
    events.reserve (2048);
    getSetlist();
    apvts.state.getOrCreateChildWithName ("midimap", nullptr);
    apvts.state.getOrCreateChildWithName ("layers", nullptr);
    apvts.state.getOrCreateChildWithName ("link", nullptr);
    openLinkPort();
    startTimer (150);
}

KeysProcessor::~KeysProcessor()
{
    stopTimer();
    if (recorder.isRecording()) stopRecording();   // quitting mid-take keeps the take
    transcriber.cancel();
    loader.removeAllJobs (true, 5000);
    for (auto& r : results) delete r.font;
    for (auto& r : waiting) delete r.font;
    for (int i = 0; i < kLayers; ++i) delete rack.collectRetired (i);
    linkOutPtr = nullptr;
}

// ---------------------------------------------------------------- audio
void KeysProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    sr = sampleRate;
    blockSize = samplesPerBlock;
    voicesAtPrepare = (int) paramValue (ID::voices);
    rack.prepare (sr, samplesPerBlock, voicesAtPrepare);
    applyEngineSettings();

    juce::dsp::ProcessSpec spec { sr, (juce::uint32) juce::jmax (1, samplesPerBlock), 2 };
    reverb.prepare (spec);
    chorus.prepare (spec);
    chorus.setRate (0.6f);
    chorus.setDepth (0.25f);
    chorus.setCentreDelay (7.0f);
    chorus.setFeedback (0.0f);
    wet.setSize (2, juce::jmax (1, samplesPerBlock));
    keyboardState.reset();
    sustainDownAudio = false;
    recorder.prepare (sr, samplesPerBlock);
}

bool KeysProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono();
}

LayerSettings KeysProcessor::settingsFor (int i) const
{
    const auto& p = lp[(size_t) i];
    LayerSettings s;
    s.level     = p[lpLevel]->load();
    s.pan       = p[lpPan]->load();
    s.transpose = (int) p[lpTranspose]->load();
    s.tuneCents = p[lpTune]->load();
    s.lowKey    = (int) p[lpLoKey]->load();
    s.highKey   = (int) p[lpHiKey]->load();
    if (s.highKey < s.lowKey) std::swap (s.lowKey, s.highKey);
    s.lowVel    = (int) p[lpLoVel]->load();
    s.highVel   = (int) p[lpHiVel]->load();
    if (s.highVel < s.lowVel) std::swap (s.lowVel, s.highVel);
    s.midiChannel = (int) p[lpChan]->load();
    s.mute      = p[lpMute]->load() > 0.5f;
    s.solo      = p[lpSolo]->load() > 0.5f;
    s.velCurve  = p[lpVelCurve]->load();
    s.sustain   = p[lpSustain]->load() > 0.5f;
    s.pitchBend = p[lpPBend]->load() > 0.5f;
    return s;
}

void KeysProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    if (n <= 0) return;

    // Watches how long each block takes against the time there is for it.
    struct Stopwatch
    {
        KeysProcessor& p; const double budget; const juce::int64 start = juce::Time::getHighResolutionTicks();
        ~Stopwatch()
        {
            const double used = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - start) / budget;
            p.audioLoad = juce::jmax ((float) used, p.audioLoad.load() * 0.98f);
            if (used > 0.95) ++p.lateBlocks;
        }
    } stopwatch { *this, n / sr };

    rack.installPending();
    for (int i = 0; i < kLayers; ++i) rack.setLayerSettings (i, settingsFor (i));

    RackSettings rs;
    rs.padLow = (int) gp[4]->load();
    rs.padHigh = (int) gp[5]->load();
    if (rs.padHigh < rs.padLow) std::swap (rs.padLow, rs.padHigh);
    rs.padSilent = gp[6]->load() > 0.5f;
    rs.master = gp[0]->load();
    rs.bendRange = gp[8]->load();
    rs.masterTuneCents = gp[10]->load();
    rack.setRackSettings (rs);

    // Merge the on-screen keyboard into the incoming MIDI.
    keyboardState.processNextMidiBuffer (midi, 0, n, true);

    const int fwd = (int) gp[7]->load();
    auto* link = linkOutPtr.load (std::memory_order_acquire);
    scratchMidi.clear();
    events.clear();

    for (const auto meta : midi)
    {
        const auto m = meta.getMessage();
        const int frame = juce::jlimit (0, n - 1, meta.samplePosition);
        if (handleControlMidi (m)) continue;   // consumed by MIDI learn / a mapped action

        const bool noteish = m.isNoteOnOrOff();
        if (noteish) lastNoteIn = m.getNoteNumber();
        if (m.isController() && m.getControllerNumber() == 64) { sustainDownAudio = m.getControllerValue() >= 64; sustainHeld = sustainDownAudio; }

        if (noteish || m.isController() || m.isPitchWheel() || m.isChannelPressure() || m.isAftertouch())
        {
            MidiEvent e;
            e.frame = frame;
            const auto* raw = m.getRawData();
            e.status = raw[0];
            e.data1 = m.getRawDataSize() > 1 ? raw[1] : 0;
            e.data2 = m.getRawDataSize() > 2 ? raw[2] : 0;
            recorder.pushMidi (m, frame);
            if (m.isChannelPressure() || m.isAftertouch()) continue;  // not used by the rack
            if (events.size() < events.capacity()) events.push_back (e);
        }

        // Canopy Link: hand the Pads zone (or everything) to Canopy Pads.
        bool forward = false;
        if (fwd == 2) forward = true;
        else if (fwd == 1) forward = (noteish && rack.isInPadZone (m.getNoteNumber())) || (m.isController() && m.getControllerNumber() == 64);
        if (forward)
        {
            scratchMidi.addEvent (m, frame);
            if (link != nullptr) link->sendMessageNow (m);
        }
    }

    // Audio.
    if (buffer.getNumChannels() == 0) { midi.clear(); flushLinkMessages (midi); return; }
    float* left = buffer.getWritePointer (0);
    float* right = buffer.getNumChannels() > 1 ? buffer.getWritePointer (1) : nullptr;
    if (right == nullptr) { wet.setSize (2, n, false, false, true); right = wet.getWritePointer (1); }
    rack.render (left, right, n, events.data(), (int) events.size());

    // Effects (stereo).
    const float rmix = gp[1]->load();
    const float cmix = gp[3]->load();
    if (buffer.getNumChannels() > 1)
    {
        juce::dsp::AudioBlock<float> block (buffer);
        if (cmix > 0.001f)
        {
            chorus.setMix (cmix);
            chorus.process (juce::dsp::ProcessContextReplacing<float> (block));
        }
        if (rmix > 0.001f)
        {
            juce::dsp::Reverb::Parameters p;
            p.roomSize = gp[2]->load();
            p.damping = 0.4f;
            p.width = 1.0f;
            p.wetLevel = rmix * 0.8f;
            p.dryLevel = 1.0f - rmix * 0.35f;
            reverb.setParameters (p);
            reverb.process (juce::dsp::ProcessContextReplacing<float> (block));
        }
    }
    else
    {
        // Mono output: fold the right channel in.
        recorder.addPlayback (left, right, n);
        recorder.capture (left, right, n);
        juce::FloatVectorOperations::add (left, right, n);
        juce::FloatVectorOperations::multiply (left, 0.5f, n);
    }
    if (buffer.getNumChannels() > 1)
    {
        recorder.addPlayback (left, right, n);
        recorder.capture (left, right, n);
    }

    float peak = 0.0f;
    for (int c = 0; c < buffer.getNumChannels(); ++c) peak = juce::jmax (peak, buffer.getMagnitude (c, 0, n));
    outputPeak = peak;
    activeVoices = rack.activeVoices();

    // MIDI out: only what we forward on the link.
    midi.swapWith (scratchMidi);
    flushLinkMessages (midi);
}

// Returns true when the message was eaten by learn / a mapped action.
bool KeysProcessor::handleControlMidi (const juce::MidiMessage& m)
{
    const bool noteOn = m.isNoteOn();
    const bool cc = m.isController();
    if (! (noteOn || cc || m.isNoteOff())) return false;
    const int num = noteOn || m.isNoteOff() ? m.getNoteNumber() : m.getControllerNumber();
    const int chan = m.getChannel();

    // Key-range learn (layer or Pads zone).
    const int rl = rangeLearnLayer.load();
    if (rl != -1 && noteOn)
    {
        const int step = rangeLearnStep.load();
        if (step == 1) { reqRangeLow = num; reqRangeLayer = rl; rangeLearnStep = 2; }
        else if (step == 2) { reqRangeHigh = num; reqRangeLayer = rl; rangeLearnStep = 0; rangeLearnLayer = -1; }
        triggerAsyncUpdate();
        return true;
    }
    if (rl != -1 && m.isNoteOff()) return true;

    // MIDI learn.
    const int target = learnTarget.load();
    if (target >= 0 && target < (int) MidiAction::Count && (noteOn || cc))
    {
        auto& mp = mappings[target];
        mp.type = noteOn ? 1 : 2;
        mp.number = num;
        mp.channel = chan;
        learnTarget = -1;
        reqLearnedAction = target;
        triggerAsyncUpdate();
        return true;
    }

    // Mapped actions.
    bool consumed = false;
    for (int a = 0; a < (int) MidiAction::Count; ++a)
    {
        auto& mp = mappings[a];
        const int type = mp.type.load();
        if (type == 0 || mp.number.load() != num) continue;
        if (mp.channel.load() != 0 && mp.channel.load() != chan) continue;
        if (type == 1 && ! (noteOn || m.isNoteOff())) continue;
        if (type == 2 && ! cc) continue;
        consumed = true;
        if (type == 1 && m.isNoteOff()) continue;

        bool fire = true;
        if (type == 2)
        {
            const int v = m.getControllerValue();
            if ((MidiAction) a == MidiAction::Volume) { reqVolume = (float) v / 127.0f; triggerAsyncUpdate(); continue; }
            fire = v >= 64 && lastCC[a] < 64;
            lastCC[a] = v;
        }
        if (! fire) continue;
        switch ((MidiAction) a)
        {
            case MidiAction::Next:        reqNext = 1; triggerAsyncUpdate(); break;
            case MidiAction::Prev:        reqPrev = 1; triggerAsyncUpdate(); break;
            case MidiAction::Panic:       rack.panic(); break;
            case MidiAction::AllNotesOff: rack.allNotesOff(); break;
            case MidiAction::Volume:      break;
            default:
                reqToggleLayer.fetch_or (1 << (a - (int) MidiAction::ToggleL1));
                triggerAsyncUpdate();
                break;
        }
    }
    return consumed;
}

void KeysProcessor::queueLinkMessage (const juce::MidiMessage& m)
{
    const auto scope = linkFifo.write (1);
    if (scope.blockSize1 > 0) linkQueue[(size_t) scope.startIndex1] = m;
}

void KeysProcessor::flushLinkMessages (juce::MidiBuffer& hostOut)
{
    auto* link = linkOutPtr.load (std::memory_order_acquire);
    const auto scope = linkFifo.read (linkFifo.getNumReady());
    auto send = [&] (int start, int count)
    {
        for (int i = 0; i < count; ++i)
        {
            const auto& m = linkQueue[(size_t) (start + i)];
            hostOut.addEvent (m, 0);
            if (link != nullptr) link->sendMessageNow (m);
        }
    };
    send (scope.startIndex1, scope.blockSize1);
    send (scope.startIndex2, scope.blockSize2);
}

// ---------------------------------------------------------------- message-thread plumbing
void KeysProcessor::handleAsyncUpdate()
{
    deliverLoadResults();
    if (reqNext.exchange (0)) nextItem();
    if (reqPrev.exchange (0)) prevItem();
    const float vol = reqVolume.exchange (-1.0f);
    if (vol >= 0.0f) setParamNormalised (ID::master, vol);
    const int toggles = reqToggleLayer.exchange (0);
    for (int i = 0; i < kLayers; ++i)
        if (toggles & (1 << i)) setParamPlain (ID::layer (i, "mute"), paramValue (ID::layer (i, "mute")) > 0.5f ? 0.0f : 1.0f);

    const int layer = reqRangeLayer.load();
    const int lo = reqRangeLow.exchange (-1);
    const int hi = reqRangeHigh.exchange (-1);
    if (lo >= 0 && layer != -1)
    {
        if (layer == -2) setParamPlain (ID::padlow, (float) lo); else setParamPlain (ID::layer (layer, "lokey"), (float) lo);
    }
    if (hi >= 0 && layer != -1)
    {
        const juce::String loId = layer == -2 ? ID::padlow : ID::layer (layer, "lokey");
        const juce::String hiId = layer == -2 ? ID::padhigh : ID::layer (layer, "hikey");
        int l = (int) paramValue (loId), h = hi;
        if (h < l) std::swap (l, h);
        setParamPlain (loId, (float) l);
        setParamPlain (hiId, (float) h);
        reqRangeLayer = -1;
    }
    const int learned = reqLearnedAction.exchange (-1);
    if (learned >= 0) writeMappingToState ((MidiAction) learned);
    stateChanged.sendChangeMessage();
}

void KeysProcessor::applyEngineSettings()
{
    const int cacheMB = (int) paramValue (ID::cache);
    const int threads = (int) paramValue (ID::threads);
    if (cacheMB != appliedCacheMB) { SampleStore::setGlobalBudgetBytes ((size_t) cacheMB * 1048576); appliedCacheMB = cacheMB; }
    if (threads != rack.renderThreads()) rack.setRenderThreads (threads);
}

void KeysProcessor::timerCallback()
{
    applyEngineSettings();
    pumpRecorder();
    // Delete fonts the audio thread has retired, then retry anything that was waiting for that.
    bool changed = false;
    for (int i = 0; i < kLayers; ++i)
    {
        if (auto* old = rack.collectRetired (i)) { delete old; changed = true; }
        // The audio thread installs posted fonts; notice when it has, so the UI can show them.
        const auto* now = rack.peek (i);
        if (now != lastSeen[(size_t) i])
        {
            lastSeen[(size_t) i] = now;
            if (loadState[(size_t) i].load() == 1 && ! rack.swapInFlight (i)) loadState[(size_t) i] = 0;
            changed = true;
        }
    }
    if (! waiting.empty())
    {
        auto pendingList = std::move (waiting);
        waiting.clear();
        for (auto& r : pendingList)
        {
            if (rack.post (r.layer, r.font)) changed = true; else waiting.push_back (r);
        }
    }
    if (changed) stateChanged.sendChangeMessage();
}

void KeysProcessor::setParamNormalised (const juce::String& id, float normalised)
{
    if (auto* p = apvts.getParameter (id)) { p->beginChangeGesture(); p->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, normalised)); p->endChangeGesture(); }
}

void KeysProcessor::setParamPlain (const juce::String& id, float plain)
{
    if (auto* p = apvts.getParameter (id)) setParamNormalised (id, p->convertTo0to1 (plain));
}

size_t KeysProcessor::streamingResidentBytes() { return SampleStore::globalResidentBytes(); }
size_t KeysProcessor::streamingBudgetBytes()   { return SampleStore::globalBudgetBytes(); }
unsigned KeysProcessor::streamingMisses()      { return SampleStore::globalMisses(); }

void KeysProcessor::uiPanic() { rack.panic(); recorder.resetLive(); }
void KeysProcessor::uiAllNotesOff() { rack.allNotesOff(); recorder.resetLive(); }

// ---------------------------------------------------------------- chords & recording
void KeysProcessor::pumpRecorder()
{
    // The Pads zone is a drone switch, not part of the harmony.
    const bool pads = paramValue (ID::padsilent) > 0.5f;
    const int a = (int) paramValue (ID::padlow), b = (int) paramValue (ID::padhigh);
    recorder.ignoreLow = pads ? juce::jmin (a, b) : -1;
    recorder.ignoreHigh = pads ? juce::jmax (a, b) : -1;
    recorder.pump();
    {
        StudioScene scene;
        scene.notes = recorder.live.heldNotes();
        const auto loose = liveNotesName();
        scene.chord = loose.isNotEmpty() ? loose : liveChordName();
        studio.setScene (std::move (scene));
    }
    if (recorder.isRecording() && recorder.interrupted()) stopRecording();
}

juce::String KeysProcessor::liveChordName() const { return chordName (recorder.live.current(), spelling()); }

bool KeysProcessor::showNotes() const { return (bool) apvts.state.getChildWithName ("ui").getProperty ("notes", true); }
void KeysProcessor::setShowNotes (bool on) { uiState().setProperty ("notes", on, nullptr); stateChanged.sendChangeMessage(); }

const SpeechModel& KeysProcessor::speechModel()
{
    const auto id = appSettings().getValue ("speechModel", "best");
    for (const auto& m : speechModels()) if (id == m.id) return m;
    return speechModels().front();
}

void KeysProcessor::writeLyrics (const juce::File& folder)
{
    Song s;
    if (! Song::load (folder, s, false) || ! s.hasVocal()) return;
    lyricsProblem = {};
    transcriber.start (s.vocalFile(), folder, speechModel(), appSettings().getValue ("lyricsLanguage"), [this] (bool ok, Transcriber::Result r)
    {
        // The song may have been edited or deleted while we listened: start from what's on disk now.
        Song song;
        if (ok && Song::load (r.song, song, false)) { song.setWords (std::move (r.words)); song.save(); lyricsReady = r.song; }
        else if (! ok) lyricsProblem = transcriber.error();
        stateChanged.sendChangeMessage();
    });
    stateChanged.sendChangeMessage();
}

juce::String KeysProcessor::liveNotesName() const
{
    if (! showNotes()) return {};
    juce::StringArray names;
    const auto& n = recorder.live.looseNotes();
    for (int i = 0; i < 128; ++i)
        if (n[(size_t) i]) names.add (juce::String (pitchName (i, spelling())) + juce::String (i / 12 - 1));
    return names.joinIntoString ("  ");
}

Spelling KeysProcessor::spelling() const
{
    return (Spelling) juce::jlimit (0, 2, (int) apvts.state.getChildWithName ("ui").getProperty ("spelling", 0));
}

void KeysProcessor::setSpelling (Spelling s)
{
    uiState().setProperty ("spelling", (int) s, nullptr);
    stateChanged.sendChangeMessage();
}

bool KeysProcessor::startRecording (bool withVideo)
{
    juce::String error;
    if (withVideo && studio.makingVideo()) return false;
    recorder.setTap (withVideo);
    mic.setTap (withVideo && mic.isOn());
    const bool ok = recorder.start (error);
    if (ok && mic.isOn() && ! mic.start (recorder.songFolder().getChildFile ("vocal-raw.wav")))
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Record", "The microphone couldn't start, so only the keys are being recorded.");
    if (ok && withVideo) studio.startVideo (recorder.songFolder().getChildFile ("video.mp4"), sr);
    if (! ok) juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Record", error);
    stateChanged.sendChangeMessage();
    return ok;
}

void KeysProcessor::stopRecording()
{
    const bool gaps = recorder.diskFellBehind();
    Song s;
    const double zero = recorder.startedMs();
    if (! recorder.stop (s)) return;
    studio.finishVideo();
    const bool sang = mic.stop (s.vocalFile(), zero, s.length);
    if (s.length <= 0.0)
    {
        s.folder.deleteRecursively();
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Record",
                                                "Nothing was recorded, because no sound device is running. Choose one in the audio settings and try again.");
        stateChanged.sendChangeMessage();
        return;
    }
    s.analyse (spelling(), recorder.ignoreLow, recorder.ignoreHigh);
    const bool saved = s.save();
    lastSong = s.folder;
    // Write the words down straight away if the speech model is already here; otherwise the Songs tab offers it.
    if (saved && sang && Transcriber::available() && Transcriber::hasModel (speechModel()) && ! transcriber.busy()) writeLyrics (s.folder);
    if (gaps || ! saved)
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Record",
                                                saved ? "The disk couldn't keep up for a moment, so this recording has a small gap."
                                                      : "The recording could not be saved completely. Is the disk full?");
    stateChanged.sendChangeMessage();
}

juce::String KeysProcessor::midiNoteName (int note)
{
    return juce::String (kNoteNamesSharp[((note % 12) + 12) % 12]) + juce::String (note / 12 - 1);
}

// ---------------------------------------------------------------- layers
juce::ValueTree KeysProcessor::layerNode (int index, bool create)
{
    auto layers = apvts.state.getOrCreateChildWithName ("layers", nullptr);
    for (auto c : layers) if ((int) c["index"] == index) return c;
    if (! create) return {};
    juce::ValueTree node ("layer");
    node.setProperty ("index", index, nullptr);
    layers.appendChild (node, nullptr);
    return node;
}

struct KeysProcessor::LoadJob : public juce::ThreadPoolJob
{
    LoadJob (KeysProcessor& o, int layerIndex, juce::File file, int bank, int program, double sampleRate, int voices)
        : ThreadPoolJob ("Load " + file.getFileName()), owner (o), layer (layerIndex), f (std::move (file)), wantBank (bank), wantProgram (program), sr (sampleRate), maxVoices (voices) {}

    JobStatus runJob() override
    {
        LoadResult r { layer, nullptr, {}, 0, f.getFullPathName() };
        if (! f.existsAsFile()) r.error = "File not found";
        else
        {
            // Streams from disk: reads the header and pins the first ~0.7 s of every sample; the rest is
            // fetched by the SampleStore's disk thread while playing.
            auto* sf = new SoundFont();
            std::string err;
            if (sf->loadStreaming (f.getFullPathName().toStdString(), sr, maxVoices, err))
            {
                int idx = wantBank >= 0 ? sf->findPreset (wantBank, wantProgram) : -1;
                if (idx < 0) idx = 0;
                sf->selectPreset (idx);
                r.font = sf;
                r.presetIndex = idx;
            }
            else { r.error = err; delete sf; }
        }
        {
            const juce::ScopedLock sl (owner.resultLock);
            owner.results.push_back (r);
        }
        owner.triggerAsyncUpdate();
        return jobHasFinished;
    }

    KeysProcessor& owner;
    int layer;
    juce::File f;
    int wantBank, wantProgram;
    double sr;
    int maxVoices;
};

void KeysProcessor::loadLayerFile (int index, const juce::File& f)
{
    if (index < 0 || index >= kLayers) return;
    auto node = layerNode (index, true);
    const bool sameFile = node["path"].toString() == f.getFullPathName();
    const int bank = sameFile ? (int) node.getProperty ("bank", -1) : -1;
    const int prog = sameFile ? (int) node.getProperty ("program", 0) : 0;
    node.setProperty ("path", f.getFullPathName(), nullptr);
    node.setProperty ("name", f.getFileNameWithoutExtension(), nullptr);
    loadState[(size_t) index] = 1;
    loadError[(size_t) index] = {};
    setLastSoundFontFolder (f.getParentDirectory());
    loader.addJob (new LoadJob (*this, index, f, bank, prog, sr, (int) paramValue (ID::voices)), true);
    stateChanged.sendChangeMessage();
}

void KeysProcessor::loadLayerFiles (const juce::Array<juce::File>& files)
{
    for (const auto& f : files)
    {
        const int slot = firstEmptyLayer();
        if (slot < 0) break;
        // Mark the slot as taken straight away so the next file goes to the next layer.
        layerNode (slot, true).setProperty ("path", f.getFullPathName(), nullptr);
        loadLayerFile (slot, f);
    }
}

void KeysProcessor::deliverLoadResults()
{
    std::vector<LoadResult> batch;
    {
        const juce::ScopedLock sl (resultLock);
        batch.swap (results);
    }
    for (auto& r : batch)
    {
        auto node = layerNode (r.layer, true);
        // A newer load for this layer may have been requested since; ignore stale results.
        if (node["path"].toString() != r.path) { delete r.font; continue; }
        if (r.font == nullptr)
        {
            loadState[(size_t) r.layer] = 2;
            loadError[(size_t) r.layer] = r.error;
            continue;
        }
        const auto& p = r.font->presets()[(size_t) r.presetIndex];
        node.setProperty ("bank", p.bank, nullptr);
        node.setProperty ("program", p.program, nullptr);
        // loadState stays 1 ("Loading...") until the audio thread has installed it (see timerCallback).
        if (! rack.post (r.layer, r.font)) waiting.push_back (r);
    }
}

void KeysProcessor::clearLayer (int index)
{
    if (index < 0 || index >= kLayers) return;
    auto layers = apvts.state.getOrCreateChildWithName ("layers", nullptr);
    for (int i = layers.getNumChildren(); --i >= 0;)
        if ((int) layers.getChild (i)["index"] == index) layers.removeChild (i, nullptr);
    loadState[(size_t) index] = 0;
    loadError[(size_t) index] = {};
    LoadResult r { index, nullptr, {}, 0, {} };
    if (! rack.post (index, nullptr)) waiting.push_back (r);
    stateChanged.sendChangeMessage();
}

void KeysProcessor::setLayerPreset (int index, int presetIndex)
{
    auto* sf = rack.peek (index);
    if (sf == nullptr || presetIndex < 0 || presetIndex >= sf->numPresets()) return;
    const auto& p = sf->presets()[(size_t) presetIndex];
    auto node = layerNode (index, true);
    node.setProperty ("bank", p.bank, nullptr);
    node.setProperty ("program", p.program, nullptr);
    rack.requestPreset (index, presetIndex);
    stateChanged.sendChangeMessage();
}

int KeysProcessor::getLayerPreset (int index) const
{
    auto* sf = rack.peek (index);
    if (sf == nullptr) return -1;
    // Prefer the preset the state asks for (the audio thread applies it within a block).
    auto node = const_cast<KeysProcessor*> (this)->layerNode (index, false);
    if (node.isValid() && node.hasProperty ("bank"))
    {
        const int idx = sf->findPreset ((int) node["bank"], (int) node["program"]);
        if (idx >= 0) return idx;
    }
    return sf->currentPreset();
}

juce::String KeysProcessor::getLayerPath (int index) const
{
    auto node = const_cast<KeysProcessor*> (this)->layerNode (index, false);
    return node.isValid() ? node["path"].toString() : juce::String();
}

juce::String KeysProcessor::getLayerDisplayName (int index) const
{
    auto node = const_cast<KeysProcessor*> (this)->layerNode (index, false);
    if (! node.isValid() || node["path"].toString().isEmpty()) return "Empty";
    return node["name"].toString().isNotEmpty() ? node["name"].toString() : juce::File (node["path"].toString()).getFileNameWithoutExtension();
}

juce::String KeysProcessor::getLayerPresetName (int index) const
{
    auto* sf = rack.peek (index);
    const int p = getLayerPreset (index);
    if (sf == nullptr || p < 0) return {};
    const auto& info = sf->presets()[(size_t) p];
    return juce::String (info.bank) + ":" + juce::String (info.program).paddedLeft ('0', 3) + "  " + juce::String (info.name);
}

juce::String KeysProcessor::getLayerStatus (int index) const
{
    const int s = loadState[(size_t) index].load();
    if (s == 1) return getLayerPath (index).endsWithIgnoreCase (".sf3")
                     ? "Loading... (an .sf3 is decompressed once, so its first load takes longer)"
                     : "Loading...";
    if (s == 2) return loadError[(size_t) index];
    return {};
}

int KeysProcessor::firstEmptyLayer() const
{
    for (int i = 0; i < kLayers; ++i) if (getLayerPath (i).isEmpty()) return i;
    return -1;
}

juce::File KeysProcessor::lastSoundFontFolder() const
{
    if (lastFolder.isDirectory()) return lastFolder;
    const auto saved = juce::File (apvts.state.getChildWithName ("link")["lastFolder"].toString());
    if (saved.isDirectory()) return saved;
    return juce::File::getSpecialLocation (juce::File::userMusicDirectory);
}

void KeysProcessor::setLastSoundFontFolder (const juce::File& f)
{
    lastFolder = f;
    apvts.state.getOrCreateChildWithName ("link", nullptr).setProperty ("lastFolder", f.getFullPathName(), nullptr);
}

void KeysProcessor::restoreLayersFromState()
{
    for (int i = 0; i < kLayers; ++i)
    {
        auto node = layerNode (i, false);
        const juce::String path = node.isValid() ? node["path"].toString() : juce::String();
        if (path.isEmpty())
        {
            if (isLayerLoaded (i) || loadState[(size_t) i].load() == 1) clearLayer (i);
            continue;
        }
        const int bank = (int) node.getProperty ("bank", -1), prog = (int) node.getProperty ("program", 0);
        if (isLayerLoaded (i) && getLayerPath (i) == path && rack.peek (i)->path() == path.toStdString())
        {
            const int idx = rack.peek (i)->findPreset (bank, prog);
            if (idx >= 0) rack.requestPreset (i, idx);
            continue;
        }
        loadState[(size_t) i] = 1;
        loadError[(size_t) i] = {};
        loader.addJob (new LoadJob (*this, i, juce::File (path), bank, prog, sr, (int) paramValue (ID::voices)), true);
    }
}

// ---------------------------------------------------------------- MIDI map persistence
void KeysProcessor::writeMappingToState (MidiAction a)
{
    auto mapTree = apvts.state.getOrCreateChildWithName ("midimap", nullptr);
    juce::ValueTree node;
    for (auto c : mapTree) if ((int) c["action"] == (int) a) node = c;
    if (! node.isValid()) { node = juce::ValueTree ("map"); node.setProperty ("action", (int) a, nullptr); mapTree.appendChild (node, nullptr); }
    auto& mp = mappings[(int) a];
    node.setProperty ("type", mp.type.load(), nullptr);
    node.setProperty ("number", mp.number.load(), nullptr);
    node.setProperty ("channel", mp.channel.load(), nullptr);
}

void KeysProcessor::refreshMappingsFromState()
{
    for (auto& mp : mappings) { mp.type = 0; mp.number = -1; mp.channel = 0; }
    auto mapTree = apvts.state.getChildWithName ("midimap");
    for (auto c : mapTree)
    {
        const int a = c["action"];
        if (a < 0 || a >= (int) MidiAction::Count) continue;
        mappings[a].type = (int) c["type"];
        mappings[a].number = (int) c["number"];
        mappings[a].channel = (int) c["channel"];
    }
}

void KeysProcessor::clearMapping (MidiAction a)
{
    auto& mp = mappings[(int) a];
    mp.type = 0; mp.number = -1; mp.channel = 0;
    writeMappingToState (a);
    stateChanged.sendChangeMessage();
}

juce::String KeysProcessor::describeMapping (MidiAction a) const
{
    auto& mp = mappings[(int) a];
    if (mp.type == 1) return "Note " + midiNoteName (mp.number) + " (" + juce::String (mp.number.load()) + ")";
    if (mp.type == 2) return "CC " + juce::String (mp.number.load());
    return "-";
}

// ---------------------------------------------------------------- setlist
static const char* const kGlobalItemParams[] = { "master", "revmix", "revsize", "chomix", "tune" };

void KeysProcessor::addItemFromCurrent (const juce::String& name)
{
    juce::ValueTree item ("item");
    item.setProperty ("name", name.isEmpty() ? "Item " + juce::String (getSetlist().getNumChildren() + 1) : name, nullptr);
    getSetlist().appendChild (item, nullptr);
    updateItemFromCurrent (getSetlist().getNumChildren() - 1);
}

void KeysProcessor::updateItemFromCurrent (int index)
{
    auto item = getSetlist().getChild (index);
    if (! item.isValid()) return;
    for (auto* id : kGlobalItemParams) item.setProperty (id, paramValue (id), nullptr);
    for (int i = 0; i < kLayers; ++i)
    {
        auto node = layerNode (i, false);
        const juce::String pre = "l" + juce::String (i + 1) + "_";
        item.setProperty (pre + "path", node.isValid() ? node["path"] : juce::var (""), nullptr);
        item.setProperty (pre + "bank", node.isValid() ? node.getProperty ("bank", -1) : juce::var (-1), nullptr);
        item.setProperty (pre + "program", node.isValid() ? node.getProperty ("program", 0) : juce::var (0), nullptr);
        for (auto* name : ID::layerNames) item.setProperty (ID::layer (i, name), paramValue (ID::layer (i, name)), nullptr);
    }
    stateChanged.sendChangeMessage();
}

void KeysProcessor::applyItem (const juce::ValueTree& item)
{
    for (auto* id : kGlobalItemParams) if (item.hasProperty (id)) setParamPlain (id, (float) (double) item[id]);
    for (int i = 0; i < kLayers; ++i)
    {
        const juce::String pre = "l" + juce::String (i + 1) + "_";
        for (auto* name : ID::layerNames)
            if (item.hasProperty (ID::layer (i, name))) setParamPlain (ID::layer (i, name), (float) (double) item[ID::layer (i, name)]);
        if (! item.hasProperty (pre + "path")) continue;
        const juce::String path = item[pre + "path"].toString();
        const int bank = (int) item.getProperty (pre + "bank", -1), prog = (int) item.getProperty (pre + "program", 0);
        if (path.isEmpty()) { if (! getLayerPath (i).isEmpty()) clearLayer (i); continue; }
        auto node = layerNode (i, true);
        node.setProperty ("path", path, nullptr);
        node.setProperty ("name", juce::File (path).getFileNameWithoutExtension(), nullptr);
        node.setProperty ("bank", bank, nullptr);
        node.setProperty ("program", prog, nullptr);
        if (isLayerLoaded (i) && rack.peek (i)->path() == path.toStdString())
        {
            const int idx = rack.peek (i)->findPreset (bank, prog);
            rack.requestPreset (i, idx >= 0 ? idx : 0);
        }
        else
        {
            loadState[(size_t) i] = 1;
            loadError[(size_t) i] = {};
            loader.addJob (new LoadJob (*this, i, juce::File (path), bank, prog, sr, (int) paramValue (ID::voices)), true);
        }
    }
}

void KeysProcessor::goToItem (int index)
{
    auto item = getSetlist().getChild (index);
    if (! item.isValid()) return;
    const int previous = currentItem;
    currentItem = index;
    applyItem (item);
    // Tell Canopy Pads (and the host) that the setlist moved.
    queueLinkMessage (juce::MidiMessage::programChange (16, juce::jlimit (0, 127, index)));
    if (previous >= 0 && index == previous - 1) queueLinkMessage (juce::MidiMessage::controllerEvent (16, kLinkPrevCC, 127));
    else queueLinkMessage (juce::MidiMessage::controllerEvent (16, kLinkNextCC, 127));
    stateChanged.sendChangeMessage();
}

void KeysProcessor::nextItem()
{
    const int n = getSetlist().getNumChildren();
    if (n > 0) goToItem ((currentItem + 1) % n);
}

void KeysProcessor::prevItem()
{
    const int n = getSetlist().getNumChildren();
    if (n > 0) goToItem (currentItem <= 0 ? n - 1 : currentItem - 1);
}

void KeysProcessor::removeItem (int index)
{
    getSetlist().removeChild (index, nullptr);
    if (currentItem >= getSetlist().getNumChildren()) currentItem = getSetlist().getNumChildren() - 1;
    stateChanged.sendChangeMessage();
}

void KeysProcessor::moveItem (int index, int delta)
{
    const int n = getSetlist().getNumChildren();
    const int to = index + delta;
    if (index < 0 || index >= n || to < 0 || to >= n) return;
    getSetlist().moveChild (index, to, nullptr);
    if (currentItem == index) currentItem = to;
    stateChanged.sendChangeMessage();
}

void KeysProcessor::renameItem (int index, const juce::String& name)
{
    auto item = getSetlist().getChild (index);
    if (item.isValid()) { item.setProperty ("name", name, nullptr); stateChanged.sendChangeMessage(); }
}

bool KeysProcessor::saveSetlist (const juce::File& f)
{
    juce::Array<juce::var> arr;
    for (auto item : getSetlist())
    {
        auto* o = new juce::DynamicObject();
        for (int i = 0; i < item.getNumProperties(); ++i)
        {
            auto name = item.getPropertyName (i);
            o->setProperty (name, item[name]);
        }
        arr.add (juce::var (o));
    }
    auto* root = new juce::DynamicObject();
    root->setProperty ("app", "Canopy Keys");
    root->setProperty ("version", 1);
    root->setProperty ("items", arr);
    return f.replaceWithText (juce::JSON::toString (juce::var (root), false));
}

bool KeysProcessor::loadSetlist (const juce::File& f, juce::String& error)
{
    auto parsed = juce::JSON::parse (f);
    auto* root = parsed.getDynamicObject();
    if (root == nullptr || ! root->hasProperty ("items")) { error = "Not a Canopy setlist file"; return false; }
    if (root->getProperty ("app").toString() == "Canopy Pads") return importPadsSetlist (f, error);
    auto* items = root->getProperty ("items").getArray();
    if (items == nullptr) { error = "Setlist has no items"; return false; }
    auto list = getSetlist();
    list.removeAllChildren (nullptr);
    for (auto& v : *items)
    {
        auto* o = v.getDynamicObject();
        if (o == nullptr) continue;
        juce::ValueTree item ("item");
        for (auto& p : o->getProperties()) item.setProperty (p.name, p.value, nullptr);
        list.appendChild (item, nullptr);
    }
    currentItem = list.getNumChildren() > 0 ? 0 : -1;
    if (currentItem == 0) applyItem (list.getChild (0));
    stateChanged.sendChangeMessage();
    return true;
}

bool KeysProcessor::importPadsSetlist (const juce::File& f, juce::String& report)
{
    auto parsed = juce::JSON::parse (f);
    auto* root = parsed.getDynamicObject();
    if (root == nullptr || ! root->hasProperty ("items")) { report = "Not a Canopy setlist file"; return false; }
    auto* items = root->getProperty ("items").getArray();
    if (items == nullptr) { report = "Setlist has no items"; return false; }
    auto list = getSetlist();
    list.removeAllChildren (nullptr);
    int n = 0;
    for (auto& v : *items)
    {
        auto* o = v.getDynamicObject();
        if (o == nullptr) continue;
        addItemFromCurrent (o->getProperty ("name").toString());
        ++n;
    }
    currentItem = n > 0 ? 0 : -1;
    report = juce::String (n) + " item" + (n == 1 ? "" : "s") + " imported from Canopy Pads. Each one starts with your current rack - set the sounds for each song and press Update.";
    stateChanged.sendChangeMessage();
    return true;
}

// ---------------------------------------------------------------- Canopy Link port
void KeysProcessor::openLinkPort()
{
    if (! juce::JUCEApplicationBase::isStandaloneApp()) return;   // in a host the MIDI output bus carries the link
    const juce::String wanted = apvts.state.getChildWithName ("link")["output"].toString();
    std::unique_ptr<juce::MidiOutput> out;
    virtualPort = false;
   #if JUCE_MAC || JUCE_LINUX || JUCE_IOS
    if (wanted.isEmpty())
    {
        out = juce::MidiOutput::createNewDevice ("Canopy Link");
        virtualPort = out != nullptr;
    }
   #endif
    if (out == nullptr && wanted.isNotEmpty())
        for (const auto& d : juce::MidiOutput::getAvailableDevices())
            if (d.name == wanted) { out = juce::MidiOutput::openDevice (d.identifier); break; }

    linkOutPtr = nullptr;
    // The audio thread may still be inside sendMessageNow on the old port for a few microseconds;
    // keep the old object alive until the processor goes away rather than racing it.
    if (linkOut != nullptr) retiredLinkPorts.push_back (std::move (linkOut));
    linkOut = std::move (out);
    linkOutPtr = linkOut.get();
    linkActive = linkOut != nullptr;
}

juce::StringArray KeysProcessor::linkOutputChoices() const
{
    juce::StringArray names;
    for (const auto& d : juce::MidiOutput::getAvailableDevices()) names.add (d.name);
    return names;
}

juce::String KeysProcessor::linkOutputName() const
{
    if (virtualPort) return "Canopy Link (virtual port)";
    return linkOut != nullptr ? linkOut->getName() : juce::String();
}

void KeysProcessor::setLinkOutput (const juce::String& deviceName)
{
    apvts.state.getOrCreateChildWithName ("link", nullptr).setProperty ("output", deviceName, nullptr);
    openLinkPort();
    stateChanged.sendChangeMessage();
}

void KeysProcessor::sendLinkTest()
{
    queueLinkMessage (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100));
    juce::Timer::callAfterDelay (400, [this] { queueLinkMessage (juce::MidiMessage::noteOff (1, 60)); });
}

// ---------------------------------------------------------------- state
void KeysProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, destData);
}

void KeysProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
    {
        if (xml->hasTagName (apvts.state.getType()))
        {
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
            getSetlist();
            apvts.state.getOrCreateChildWithName ("midimap", nullptr);
            apvts.state.getOrCreateChildWithName ("layers", nullptr);
            apvts.state.getOrCreateChildWithName ("link", nullptr);
            refreshMappingsFromState();
            restoreLayersFromState();
            if (juce::JUCEApplicationBase::isStandaloneApp()) openLinkPort();
            currentItem = getSetlist().getNumChildren() > 0 ? 0 : -1;
            stateChanged.sendChangeMessage();
        }
    }
}

juce::AudioProcessorEditor* KeysProcessor::createEditor() { return new KeysEditor (*this); }
} // namespace canopy

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new canopy::KeysProcessor(); }

// ---------------------------------------------------------------- importing (Android)
namespace canopy
{
juce::File KeysProcessor::importedSoundFontFolder()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("SoundFonts");
}

juce::Array<juce::File> KeysProcessor::importedSoundFonts() const
{
    juce::Array<juce::File> out;
    for (const auto& f : importedSoundFontFolder().findChildFiles (juce::File::findFiles, false, "*"))
        if (f.hasFileExtension (".sf2;.sf3")) out.add (f);
    struct ByName { static int compareElements (const juce::File& a, const juce::File& b) { return a.getFileName().compareNatural (b.getFileName()); } } cmp;
    out.sort (cmp);
    return out;
}

bool KeysProcessor::isSoundFontInUse (const juce::File& f) const
{
    for (int i = 0; i < kLayers; ++i)
        if (juce::File (getLayerPath (i)) == f) return true;
    return false;
}

juce::String KeysProcessor::importStatus() const
{
    const juce::ScopedLock sl (importLock);
    return importText;
}

void KeysProcessor::importSoundFonts (const juce::Array<juce::URL>& urls, int layerIndex)
{
    auto setText = [this] (const juce::String& t) { const juce::ScopedLock sl (importLock); importText = t; };
    importer.addJob ([this, urls, layerIndex, setText]
    {
        const auto folder = importedSoundFontFolder();
        folder.createDirectory();
        juce::Array<juce::File> done;
        juce::StringArray problems;
        for (const auto& url : urls)
        {
            juce::String name;
            juce::int64 total = -1;
            std::unique_ptr<juce::InputStream> in;
           #if JUCE_ANDROID
            const auto doc = juce::AndroidDocument::fromDocument (url);
            if (doc.hasValue())
            {
                const auto info = doc.getInfo();
                name = info.getName();
                total = info.getSizeInBytes();
                in = doc.createInputStream();
            }
           #else
            const auto local = url.getLocalFile();
            name = local.getFileName();
            total = local.getSize();
            in = local.createInputStream();
           #endif
            if (name.isEmpty()) name = juce::URL::removeEscapeChars (url.getFileName()).fromLastOccurrenceOf ("/", false, false);
            name = juce::File::createLegalFileName (name);
            if (! name.endsWithIgnoreCase (".sf2") && ! name.endsWithIgnoreCase (".sf3")) { problems.add (name + " is not a .sf2 / .sf3 SoundFont"); continue; }
            if (in == nullptr) { problems.add ("Could not open " + name); continue; }
            if (total <= 0) total = in->getTotalLength();

            const auto dest = folder.getChildFile (name);
            if (dest.existsAsFile() && total > 0 && dest.getSize() == total) { done.add (dest); continue; }   // already imported

            const auto part = dest.withFileExtension (dest.getFileExtension().substring (1) + ".part");
            part.deleteFile();
            bool ok = false;
            {
                juce::FileOutputStream out (part);
                if (out.openedOk())
                {
                    juce::HeapBlock<char> buf (1 << 20);
                    juce::int64 copied = 0;
                    int lastPct = -1;
                    ok = true;
                    for (;;)
                    {
                        const int n = in->read (buf.get(), 1 << 20);
                        if (n <= 0) break;
                        if (! out.write (buf.get(), (size_t) n)) { ok = false; break; }
                        copied += n;
                        const int pct = total > 0 ? (int) (100 * copied / total) : -1;
                        if (pct != lastPct)
                        {
                            lastPct = pct;
                            setText ("Importing " + name + (pct >= 0 ? "  " + juce::String (pct) + "%" : juce::String ("  ") + juce::File::descriptionOfSizeInBytes (copied)));
                        }
                    }
                    out.flush();
                    ok = ok && out.getStatus().wasOk() && (total <= 0 || copied == total);
                }
            }
            if (ok && part.moveFileTo (dest)) done.add (dest);
            else { part.deleteFile(); problems.add ("Could not copy " + name + " (is the phone's storage full?)"); }
        }
        setText ({});
        juce::MessageManager::callAsync ([this, done, problems, layerIndex]
        {
            if (! done.isEmpty())
            {
                if (layerIndex >= 0) loadLayerFile (layerIndex, done[0]);
                else loadLayerFiles (done);
            }
            if (! problems.isEmpty())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Import", problems.joinIntoString ("\n"));
            stateChanged.sendChangeMessage();
        });
    });
}
} // namespace canopy
