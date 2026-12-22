// Canopy Keys - SoundFont instrument rack for live keys players
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#pragma once
#include <JuceHeader.h>
#include "Engine/LayerRack.h"
#include "Music/Recorder.h"
#include "Music/MicRecorder.h"
#include "Music/Transcriber.h"
#include "Studio/Studio.h"
#include <atomic>
#include <array>
#include <memory>

namespace canopy
{
static constexpr int kLayers = LayerRack::kMaxLayers;

// Parameter ids. Per-layer ids are "l<N>_<name>" with N = 1..kLayers.
namespace ID
{
    static const juce::String master = "master", revmix = "revmix", revsize = "revsize", chomix = "chomix",
        padlow = "padlow", padhigh = "padhigh", padsilent = "padsilent", linkfwd = "linkfwd",
        bend = "bend", voices = "voices", tune = "tune", cache = "cache", threads = "threads";
    static const char* const layerNames[] = { "level", "pan", "transpose", "tune", "lokey", "hikey", "lovel", "hivel",
                                              "chan", "mute", "solo", "velcurve", "sustain", "pbend" };
    inline juce::String layer (int index, const char* name) { return "l" + juce::String (index + 1) + "_" + name; }
}

// Things a footswitch / controller can be mapped to.
enum class MidiAction { Next = 0, Prev, Panic, AllNotesOff, Volume, ToggleL1, ToggleL2, ToggleL3, ToggleL4,
                        ToggleL5, ToggleL6, ToggleL7, ToggleL8, Count };
static const char* const kActionNames[(int) MidiAction::Count] =
    { "Next setlist item", "Previous setlist item", "Panic (instant silence)", "All notes off (release)",
      "Master volume (CC)", "Toggle layer 1", "Toggle layer 2", "Toggle layer 3", "Toggle layer 4",
      "Toggle layer 5", "Toggle layer 6", "Toggle layer 7", "Toggle layer 8" };

struct MidiMapping
{
    std::atomic<int> type { 0 };     // 0 none, 1 note, 2 cc
    std::atomic<int> number { -1 };
    std::atomic<int> channel { 0 };  // 0 = any
};

// Canopy Link: the messages Keys sends to Canopy Pads when the setlist steps.
// Map "Next setlist item" / "Previous setlist item" in Canopy Pads to these.
static constexpr int kLinkNextCC = 111, kLinkPrevCC = 110;

class KeysProcessor : public juce::AudioProcessor,
                      private juce::AsyncUpdater,
                      private juce::Timer
{
public:
    KeysProcessor();
    ~KeysProcessor() override;

    using AudioProcessor::processBlock;
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 8.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState apvts;
    LayerRack rack;
    juce::MidiKeyboardState keyboardState;   // on-screen / computer keyboard

    // ---- Layers (message thread)
    void loadLayerFile (int index, const juce::File& f);        // async; selects preset 0 (or the last used one)
    void loadLayerFiles (const juce::Array<juce::File>& files); // fills empty layers in order
    void clearLayer (int index);
    void setLayerPreset (int index, int presetIndex);
    int  getLayerPreset (int index) const;                       // -1 if nothing loaded
    juce::String getLayerPath (int index) const;
    juce::String getLayerDisplayName (int index) const;          // file name or "Empty"
    juce::String getLayerPresetName (int index) const;
    juce::String getLayerStatus (int index) const;               // "Loading…", error text, or ""
    bool isLayerLoading (int index) const { return loadState[(size_t) index].load() == 1; }
    bool isLayerLoaded (int index) const { return rack.peek (index) != nullptr; }
    int  firstEmptyLayer() const;
    juce::File lastSoundFontFolder() const;

    // Android: the system picker gives content:// links, but streaming needs a seekable file, so
    // picked SoundFonts are copied once into app storage (background thread) and then loaded.
    // layerIndex < 0 fills empty layers. importStatus() is "" when idle, else progress text.
    void importSoundFonts (const juce::Array<juce::URL>& urls, int layerIndex);
    juce::String importStatus() const;
    static juce::File importedSoundFontFolder();
    juce::Array<juce::File> importedSoundFonts() const;        // sorted by name
    bool isSoundFontInUse (const juce::File& f) const;
    void setLastSoundFontFolder (const juce::File&);

    // ---- Streaming stats (any thread)
    static size_t streamingResidentBytes();
    static size_t streamingBudgetBytes();
    static unsigned streamingMisses();

    // ---- Display state
    std::atomic<int>   activeVoices { 0 };
    std::atomic<float> outputPeak { 0.0f };
    std::atomic<bool>  sustainHeld { false };
    std::atomic<int>   lastNoteIn { -1 };
    std::atomic<bool>  linkActive { false };
    std::atomic<int>   lateBlocks { 0 };               // blocks that took too long to compute: these crackle
    std::atomic<float> audioLoad { 0.0f };             // share of the time available that is being used, 0..1

    // ---- MIDI learn
    MidiMapping mappings[(int) MidiAction::Count];
    std::atomic<int> learnTarget { -1 };        // MidiAction index while learning, -1 idle
    std::atomic<int> rangeLearnLayer { -1 };    // layer index while learning a key range, -1 idle; -2 = pad zone
    std::atomic<int> rangeLearnStep { 0 };      // 0 idle, 1 waiting for low, 2 waiting for high
    void startLearn (MidiAction a) { learnTarget = (int) a; }
    void cancelLearn() { learnTarget = -1; rangeLearnLayer = -1; rangeLearnStep = 0; }
    void clearMapping (MidiAction a);
    void startRangeLearn (int layerOrPadZone) { rangeLearnLayer = layerOrPadZone; rangeLearnStep = 1; }
    juce::String describeMapping (MidiAction a) const;

    // ---- Setlist (message thread)
    juce::ValueTree getSetlist() { return apvts.state.getOrCreateChildWithName ("setlist", nullptr); }
    int  getCurrentItem() const { return currentItem; }
    void addItemFromCurrent (const juce::String& name);
    void updateItemFromCurrent (int index);
    void goToItem (int index);
    void nextItem();
    void prevItem();
    void removeItem (int index);
    void moveItem (int index, int delta);
    void renameItem (int index, const juce::String& name);
    bool saveSetlist (const juce::File& f);
    bool loadSetlist (const juce::File& f, juce::String& error);
    bool importPadsSetlist (const juce::File& f, juce::String& report);   // names/order from a Canopy Pads setlist

    // ---- Canopy Link (standalone: virtual MIDI port / chosen output)
    juce::StringArray linkOutputChoices() const;     // Windows: available MIDI outputs
    juce::String linkOutputName() const;
    void setLinkOutput (const juce::String& deviceName);   // empty = none / built-in virtual port
    bool linkUsesVirtualPort() const { return virtualPort; }
    void sendLinkTest();                               // sends a middle C blip to the link

    // ---- Chords, recording and replay (message thread)
    Recorder recorder;
    MicRecorder mic;
    Transcriber transcriber;
    StudioEngine studio { recorder, mic };
    bool showNotes() const;                            // display single notes too, or chords only
    void setShowNotes (bool on);
    void writeLyrics (const juce::File& songFolder);   // listens to that song's voice recording (downloads the model first if needed)
    juce::File lyricsReady;                            // song whose words were just written
    juce::String lyricsProblem;
    static const SpeechModel& speechModel();
    void pumpRecorder();                               // timer + editor: feeds the live chord display
    juce::String liveChordName() const;                // "" until something has been played
    juce::String liveNotesName() const;                // "C4" or "C4  E4" when the keys struck aren't a chord, else ""
    Spelling spelling() const;                         // sharps / flats choice, saved with the session
    void setSpelling (Spelling s);
    bool startRecording (bool withVideo = false);                             // false (with an alert) if the file can't be created
    void stopRecording();                              // analyses the chords, saves the song, sets lastSong
    juce::File lastSong;                               // folder of the newest recording this session
    NoteSet replayNotes;                               // lit on the keyboard while a recording plays back
    juce::String replayChord, replayLyric;

    // ---- Misc
    juce::ValueTree uiState() { return apvts.state.getOrCreateChildWithName ("ui", nullptr); }
    void uiPanic();
    void uiAllNotesOff();
    double currentSampleRate() const { return sr; }
    int currentBlockSize() const { return blockSize; }
    juce::ChangeBroadcaster stateChanged;    // fires on the message thread when layers/setlist/mappings change
    static juce::String midiNoteName (int note);
    static juce::String paramLayerId (int index, const char* name) { return ID::layer (index, name); }
    float paramValue (const juce::String& id) const { return apvts.getRawParameterValue (id)->load(); }
    void setParamPlain (const juce::String& id, float plain);

private:
    struct LoadJob;
    struct LoadResult { int layer; SoundFont* font; juce::String error; int presetIndex; juce::String path; };

    juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    void handleAsyncUpdate() override;
    void timerCallback() override;
    bool handleControlMidi (const juce::MidiMessage& m);      // learn + mapped actions (audio thread); true = consumed
    void refreshMappingsFromState();
    void writeMappingToState (MidiAction a);
    void applyItem (const juce::ValueTree& item);
    void setParamNormalised (const juce::String& id, float normalised);
    void restoreLayersFromState();
    void applyEngineSettings();
    int appliedCacheMB = -1;
    juce::ValueTree layerNode (int index, bool create);
    void queueLinkMessage (const juce::MidiMessage& m);
    void flushLinkMessages (juce::MidiBuffer& hostOut);
    void deliverLoadResults();
    LayerSettings settingsFor (int index) const;
    void openLinkPort();

    double sr = 48000.0;
    int blockSize = 512;
    int voicesAtPrepare = 128;

    // audio-thread scratch
    std::vector<MidiEvent> events;
    juce::MidiBuffer scratchMidi;
    juce::dsp::Reverb reverb;
    juce::dsp::Chorus<float> chorus;
    juce::AudioBuffer<float> wet;
    bool sustainDownAudio = false;

    // loading
    juce::ThreadPool loader { 2 };
    juce::ThreadPool importer { 1 };
    mutable juce::CriticalSection importLock;
    juce::String importText;
    juce::CriticalSection resultLock;
    std::vector<LoadResult> results;          // produced by loader threads
    std::vector<LoadResult> waiting;          // message thread: could not post yet (swap in flight)
    std::array<std::atomic<int>, kLayers> loadState {};   // 0 idle, 1 loading, 2 error
    std::array<juce::String, kLayers> loadError;
    std::array<int, kLayers> lastRequestedPreset {};
    std::array<const SoundFont*, kLayers> lastSeen {};

    // link
    std::unique_ptr<juce::MidiOutput> linkOut;
    std::vector<std::unique_ptr<juce::MidiOutput>> retiredLinkPorts;
    std::atomic<juce::MidiOutput*> linkOutPtr { nullptr };
    bool virtualPort = false;
    juce::AbstractFifo linkFifo { 256 };
    std::array<juce::MidiMessage, 256> linkQueue;

    // Audio -> message thread requests (handled in handleAsyncUpdate)
    std::atomic<int>   reqNext { 0 }, reqPrev { 0 }, reqStateChanged { 0 };
    std::atomic<int>   reqToggleLayer { 0 };   // bitmask
    std::atomic<float> reqVolume { -1.0f };
    std::atomic<int>   reqRangeLow { -1 }, reqRangeHigh { -1 }, reqRangeLayer { -1 };
    std::atomic<int>   reqLearnedAction { -1 };

    int currentItem = -1;
    juce::File lastFolder;
    int lastCC[(int) MidiAction::Count] = { 0 };

    // Cached raw parameter pointers so the audio thread never does string lookups.
    enum LP { lpLevel = 0, lpPan, lpTranspose, lpTune, lpLoKey, lpHiKey, lpLoVel, lpHiVel, lpChan, lpMute, lpSolo, lpVelCurve, lpSustain, lpPBend, lpCount };
    std::array<std::array<std::atomic<float>*, lpCount>, kLayers> lp {};
    std::atomic<float>* gp[11] = {};   // master, revmix, revsize, chomix, padlow, padhigh, padsilent, linkfwd, bend, voices, tune

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KeysProcessor)
};
} // namespace canopy
