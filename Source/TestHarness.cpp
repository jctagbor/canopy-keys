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
    }
    printf ("%s (%d failures)\n", failures == 0 ? "ALL PASSED" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
