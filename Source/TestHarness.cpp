// Canopy Keys - headless processor test (no host, no window).
//   cmake --build build --target canopy_test && ./build/canopy_test_artefacts/canopy_test path/to/some.sf2
#include "PluginProcessor.h"
#include <cstdio>

using namespace canopy;
static int failures = 0;
#define CHECK(cond, msg) do { if (cond) printf ("  ok   %s\n", msg); else { printf ("  FAIL %s\n", msg); ++failures; } } while (0)

static void pump (int ms)
{
    juce::MessageManager::getInstance()->runDispatchLoopUntil (ms);
}

static float runBlocks (KeysProcessor& p, juce::AudioBuffer<float>& buf, juce::MidiBuffer& midi, int blocks)
{
    float peak = 0.0f;
    for (int i = 0; i < blocks; ++i)
    {
        p.processBlock (buf, midi);
        midi.clear();
        peak = juce::jmax (peak, buf.getMagnitude (0, 0, buf.getNumSamples()));
    }
    return peak;
}

static bool waitForLoad (KeysProcessor& p, int layer, int timeoutMs)
{
    for (int t = 0; t < timeoutMs; t += 20)
    {
        pump (20);
        juce::AudioBuffer<float> b (2, 64); juce::MidiBuffer m;
        p.processBlock (b, m);   // the audio thread is what installs the font
        if (p.isLayerLoaded (layer) && ! p.isLayerLoading (layer)) return true;
        if (p.getLayerStatus (layer).isNotEmpty() && ! p.isLayerLoading (layer)) { printf ("    load error: %s\n", p.getLayerStatus (layer).toRawUTF8()); return false; }
    }
    return false;
}

int main (int argc, char** argv)
{
    if (argc < 2) { printf ("usage: canopy_test file.sf2\n"); return 2; }
    juce::ScopedJuceInitialiser_GUI init;
    const juce::File sf2 (juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]));

    {
        KeysProcessor p;
        p.prepareToPlay (48000.0, 256);
        juce::AudioBuffer<float> buf (2, 256);
        juce::MidiBuffer midi;

        printf ("Loading\n");
        p.loadLayerFile (0, sf2);
        CHECK (p.isLayerLoading (0), "layer reports loading");
        CHECK (waitForLoad (p, 0, 10000), "layer 0 loaded asynchronously");
        CHECK (p.getLayerDisplayName (0) == sf2.getFileNameWithoutExtension(), "display name is the file name");
        CHECK (p.getLayerPresetName (0).isNotEmpty(), "preset name available");

        printf ("Playing\n");
        midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
        float peak = runBlocks (p, buf, midi, 20);
        CHECK (peak > 0.001f, "audio out for middle C");
        CHECK (p.activeVoices.load() > 0, "voice count reported");
        midi.addEvent (juce::MidiMessage::noteOff (1, 60), 0);
        runBlocks (p, buf, midi, 400);

        // Pads zone is silent and forwarded on the MIDI output bus.
        midi.addEvent (juce::MidiMessage::noteOn (1, 28, (juce::uint8) 100), 0);
        p.processBlock (buf, midi);
        CHECK (! midi.isEmpty(), "pad-zone note forwarded to MIDI out");
        midi.clear();
        peak = runBlocks (p, buf, midi, 10);
        CHECK (peak < 1e-5f, "pad-zone note silent in Keys");
        midi.addEvent (juce::MidiMessage::noteOff (1, 28), 0);
        runBlocks (p, buf, midi, 5);

        // A normal note is NOT forwarded when forwarding is 'Pads zone only'.
        midi.addEvent (juce::MidiMessage::noteOn (1, 72, (juce::uint8) 100), 0);
        p.processBlock (buf, midi);
        CHECK (midi.isEmpty(), "normal note not forwarded");
        midi.clear();
        midi.addEvent (juce::MidiMessage::noteOff (1, 72), 0);
        runBlocks (p, buf, midi, 400);

        // Second layer: same file, transposed, restricted range.
        p.loadLayerFile (1, sf2);
        CHECK (waitForLoad (p, 1, 10000), "layer 1 loaded");
        p.setParamPlain (ID::layer (1, "lokey"), 60);
        p.setParamPlain (ID::layer (1, "transpose"), 12);
        p.setLayerPreset (1, 2);
        pump (10);
        p.processBlock (buf, midi);
        CHECK (p.getLayerPreset (1) == 2, "preset change applied");

        // MIDI learn: map a footswitch note to Next.
        printf ("Setlist + MIDI learn\n");
        p.addItemFromCurrent ("Opening");
        p.setParamPlain (ID::layer (0, "level"), 0.3f);
        p.addItemFromCurrent ("Prayer");
        CHECK (p.getSetlist().getNumChildren() == 2, "two setlist items");
        p.startLearn (MidiAction::Next);
        midi.addEvent (juce::MidiMessage::noteOn (1, 100, (juce::uint8) 100), 0);
        p.processBlock (buf, midi); midi.clear();
        pump (20);
        CHECK (p.describeMapping (MidiAction::Next).contains ("100"), "note learned for Next");
        p.goToItem (0);
        pump (20);
        CHECK (std::abs (p.paramValue (ID::layer (0, "level")) - 0.8f) < 0.01f, "item 0 restored level 0.8");
        midi.addEvent (juce::MidiMessage::noteOn (1, 100, (juce::uint8) 100), 0);
        p.processBlock (buf, midi); midi.clear();
        pump (50);
        CHECK (p.getCurrentItem() == 1, "footswitch advanced the setlist");
        CHECK (std::abs (p.paramValue (ID::layer (0, "level")) - 0.3f) < 0.01f, "item 1 restored level 0.3");
        p.processBlock (buf, midi);
        CHECK (! midi.isEmpty(), "setlist step sent Canopy Link messages on MIDI out");
        midi.clear();

        // Save / load setlist file.
        auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("canopy_keys_test_setlist.json");
        CHECK (p.saveSetlist (tmp), "setlist saved");
        p.removeItem (1); p.removeItem (0);
        juce::String err;
        CHECK (p.loadSetlist (tmp, err) && p.getSetlist().getNumChildren() == 2, "setlist loaded back");
        tmp.deleteFile();

        // Import a Canopy Pads setlist (names only).
        auto pads = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("pads_setlist.json");
        pads.replaceWithText ("{\"app\":\"Canopy Pads\",\"version\":1,\"items\":[{\"name\":\"Welcome\",\"key\":3},{\"name\":\"Altar call\",\"key\":7}]}");
        juce::String report;
        CHECK (p.importPadsSetlist (pads, report) && p.getSetlist().getNumChildren() == 2 && p.getSetlist().getChild (1)["name"].toString() == "Altar call", "Pads setlist imported by name");
        pads.deleteFile();

        // State round trip into a fresh processor.
        printf ("State\n");
        juce::MemoryBlock state;
        p.getStateInformation (state);
        KeysProcessor q;
        q.prepareToPlay (44100.0, 128);
        q.setStateInformation (state.getData(), (int) state.getSize());
        CHECK (q.getLayerPath (0) == sf2.getFullPathName() && q.getLayerPath (1) == sf2.getFullPathName(), "layer paths restored");
        CHECK (waitForLoad (q, 1, 10000), "fonts reloaded from state");
        CHECK (q.getLayerPreset (1) == 2, "preset restored from state");
        CHECK (q.getSetlist().getNumChildren() == 2, "setlist restored");
        CHECK (q.describeMapping (MidiAction::Next).contains ("100"), "MIDI mapping restored");
        CHECK ((int) q.paramValue (ID::layer (1, "transpose")) == 12, "parameter restored");

        // Clear + reload while playing doesn't crash and frees the font.
        p.clearLayer (1);
        pump (300);
        p.processBlock (buf, midi);
        pump (300);
        CHECK (! p.isLayerLoaded (1), "layer cleared");
        p.uiPanic();
        pump (200);

        // Record four chords, check audio + MIDI + chord timeline, edit, print, replay.
        printf ("Record, chords, chord sheet\n");
        p.setParamPlain (ID::padsilent, 1.0f);
        CHECK (p.startRecording(), "recording started");
        const int chords[4][4] = { { 43, 59, 62, 67 }, { 42, 57, 62, 69 }, { 40, 55, 59, 64 }, { 48, 55, 60, 64 } };
        const int perSecond = (int) (48000 / 256);
        auto play = [&] (int blocks) { for (int i = 0; i < blocks; ++i) { p.processBlock (buf, midi); midi.clear(); if (i % 20 == 0) pump (1); } };
        juce::String liveSeen;
        float loudest = 0.0f;
        for (auto& c : chords)
        {
            for (int n : c) midi.addEvent (juce::MidiMessage::noteOn (1, n, (juce::uint8) 90), 10);
            midi.addEvent (juce::MidiMessage::noteOn (1, 26, (juce::uint8) 90), 12);   // pad-zone drone key: must not affect chords
            play (perSecond);
            loudest = juce::jmax (loudest, buf.getMagnitude (0, 0, 256));
            p.pumpRecorder();
            liveSeen << p.liveChordName() << " ";
            for (int n : c) midi.addEvent (juce::MidiMessage::noteOff (1, n), 10);
            midi.addEvent (juce::MidiMessage::noteOff (1, 26), 12);
            play (perSecond / 2);
        }
        CHECK (liveSeen == "G D/F# Em C ", ("live chord names: " + liveSeen).toRawUTF8());
        const double secs = p.recorder.recordedSeconds();
        p.stopRecording();
        Song s;
        CHECK (Song::load (p.lastSong, s, true), "song saved and loaded");
        CHECK (std::abs (s.length - secs) < 0.001 && std::abs (s.length - 4 * (perSecond + perSecond / 2) * 256 / 48000.0) < 0.001, "length is exact");
        juce::String names;
        for (auto& c : s.chords) names << c.name << " ";
        CHECK (names == "G D/F# Em C ", ("timeline: " + names).toRawUTF8());
        CHECK (s.key == "G major", "key found");
        CHECK (s.sheet == "[G]  [D/F#]  [Em]  [C]", "automatic sheet");
        CHECK (s.events.size() == 40, "all 40 note events in the MIDI file");
        CHECK (std::abs (s.chords[1].time - 1.5 * perSecond * 256 / 48000.0) < 0.02, "chord times line up with the audio");
        {
            juce::AudioFormatManager fm; fm.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> rd (fm.createReaderFor (s.audioFile()));
            CHECK (rd != nullptr && rd->numChannels == 2 && rd->sampleRate == 48000.0, "wav is stereo 48 kHz");
            juce::AudioBuffer<float> a (2, 9600);
            rd->read (&a, 0, 9600, 0, true, true);
            CHECK (a.getMagnitude (0, 9600) > 0.001f && loudest > 0.0f, "wav contains the sound");
            int first = 0; while (first < 9600 && std::abs (a.getSample (0, first)) < 1.0e-4f) ++first;
            CHECK (first < 1200, "sound starts with the first note");
        }

        s.renameChord (3, "Cadd9");
        CHECK (s.sheet.endsWith ("[Cadd9]"), "rename follows into an untouched sheet");
        s.sheet = juce::String::fromUTF8 ("Verse 1:\n[G]Here I am to [D/F#]sing (a song)\n[Em]M\xc9\x9b" "da wo ase [Cadd9]Onyame\n\n[Chorus]\n[G]La [C]la");
        s.sheetEdited = true;
        s.renameChord (1, "D");
        CHECK (s.sheet.contains ("[D]sing"), "rename follows into an edited sheet");
        s.title = "Test (song)"; s.author = "JC";
        const auto pages = layoutSheet (s.title, s.author, s.key, s.sheet, kLetter);
        CHECK (pages.size() == 1, "one page");
        const auto pdf = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("canopy_test_sheet.pdf");
        CHECK (writeSheetPdf (pdf, pages, kLetter, s.title), "PDF written");
        juce::String longSheet;
        for (int i = 0; i < 80; ++i) longSheet << "[G]A line that is long enough that it has to wrap when it reaches the [D/F#]right hand edge of the page, see " << i << "\n";
        const auto many = layoutSheet ("Long", "", "", longSheet, kA4);
        bool inside = true;
        for (auto& pg : many) for (auto& it : pg.items)
            inside = inside && it.y < kA4.h - 20 && it.x + juce::GlyphArrangement::getStringWidth (juce::Font (juce::FontOptions (it.size, it.bold ? juce::Font::bold : juce::Font::plain)), it.text.trimEnd()) < kA4.w - 40;
        CHECK (many.size() > 3 && inside, "long songs wrap and flow onto more pages inside the margins");

        CHECK (p.recorder.play (s.audioFile(), 0.0), "replay starts");
        pump (300);
        float replayPeak = 0.0f;
        for (int i = 0; i < 40; ++i) { p.processBlock (buf, midi); midi.clear(); replayPeak = juce::jmax (replayPeak, buf.getMagnitude (0, 0, 256)); pump (3); }
        CHECK (replayPeak > 0.001f && p.recorder.position() > 0.1, "replay is audible and moves");
        CHECK (s.notesAt (0.5)[67] && ! s.notesAt (1.4)[67], "keys to light come from the recording");
        p.recorder.stopPlayback();

        // Changing sample rate mid-take closes the take instead of corrupting it.
        CHECK (p.startRecording(), "second take");
        play (50);
        p.prepareToPlay (44100.0, 256);
        p.pumpRecorder();
        CHECK (! p.recorder.isRecording() && p.lastSong.getChildFile ("song.json").existsAsFile(), "sample-rate change saves the take");
        p.lastSong.deleteRecursively();
        s.folder.deleteRecursively();

        // Music folder refuses writes (Windows "Controlled folder access" etc.): songs go to app data instead.
        const auto music = Song::libraryFolders()[0];
        CHECK (Song::libraryFolder() == music, "songs normally live in Music");
        music.deleteRecursively();
        music.replaceWithText ("in the way");
        CHECK (p.startRecording(), "recording still starts when Music is blocked");
        play (50);
        p.stopRecording();
        CHECK (p.lastSong.isAChildOf (Song::libraryFolders()[1]) && Song::library().contains (p.lastSong), "song saved in app data and listed");
        p.lastSong.deleteRecursively();
        music.deleteFile();
    }
    printf ("%s (%d failures)\n", failures == 0 ? "ALL PASSED" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
