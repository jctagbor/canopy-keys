// Canopy Keys - developer tool: opens the editor in a window with a SoundFont loaded so the UI can be
// screenshotted / eyeballed without a host.   usage: canopy_ui_preview some.sf2 [tabIndex] [seconds]
// Snapshot mode (no window): canopy_ui_preview some.sf2 tabIndex seconds width height out.png
//   renders the editor at width x height (e.g. 448 960 = phone portrait) and writes a PNG.
#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace canopy;

class PreviewApp : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return "Canopy Keys preview"; }
    const juce::String getApplicationVersion() override { return "1.0"; }

    void initialise (const juce::String& cmd) override
    {
        auto args = juce::StringArray::fromTokens (cmd, true);
        args.removeEmptyStrings();
        juce::File sf2 (juce::File::getCurrentWorkingDirectory().getChildFile (args[0].unquoted()));
        const int tab = args.size() > 1 ? args[1].getIntValue() : 0;
        const int secs = args.size() > 2 ? args[2].getIntValue() : 8;

        processor = std::make_unique<KeysProcessor>();
        processor->prepareToPlay (48000.0, 128);
        processor->loadLayerFile (0, sf2);
        processor->loadLayerFile (1, sf2);
        processor->setParamPlain (ID::layer (1, "lokey"), 60);
        processor->setParamPlain (ID::layer (1, "transpose"), 12);
        processor->setParamPlain (ID::layer (1, "level"), 0.45f);
        processor->addItemFromCurrent ("Welcome");
        processor->addItemFromCurrent ("Altar call");
        processor->addItemFromCurrent ("Closing");

        // CANOPY_PREVIEW_SONG=1 puts a demo recording in the library (for screenshots; set HOME to a scratch folder).
        if (juce::SystemStats::getEnvironmentVariable ("CANOPY_PREVIEW_SONG", {}).isNotEmpty())
        {
            Song s;
            s.folder = Song::createFolder (juce::Time::getCurrentTime());
            s.created = juce::Time::currentTimeMillis();
            s.title = "Morning light";
            s.author = "John Carl Tagbor";
            const std::vector<std::vector<int>> chords { { 43, 59, 62, 67 }, { 42, 57, 62, 69 }, { 40, 55, 59, 64 }, { 48, 55, 60, 64, 62 }, { 43, 59, 62, 67 }, { 47, 55, 62, 67 }, { 48, 55, 60, 64 }, { 38, 57, 60, 66 }, { 43, 59, 62, 67 } };
            double t = 0.0;
            for (auto& c : chords)
            {
                for (int n : c) s.events.push_back ({ t, 0x90, (juce::uint8) n, 90 });
                for (int n : c) s.events.push_back ({ t + 1.9, 0x80, (juce::uint8) n, 0 });
                t += 2.2;
            }
            s.length = t;
            s.analyse (Spelling::Auto, -1, -1);
            s.sheet = "Verse 1:\n[G]Morning light is [D/F#]breaking through\n[Em]Every shadow [Cadd9]turns to blue\n[G]Hold me close till the [G/B]night is gone\n[C]I will rise and [D7]sing this song [G]\n\nChorus:\n[C]Oh, sing it [G/B]loud\n[D7]Lift it over the [G]crowd";
            s.sheetEdited = true;
            s.words = { { 0.1, 0.6, "Morning" }, { 0.6, 1.0, "light" } };
            for (int n : { 71, 74, 72, 67, 69 }) { s.events.push_back ({ 0.9 + (n % 7) * 2.2, 0x90, (juce::uint8) n, 90 }); s.events.push_back ({ 1.3 + (n % 7) * 2.2, 0x80, (juce::uint8) n, 0 }); }
            std::stable_sort (s.events.begin(), s.events.end(), [] (const PlayedEvent& a, const PlayedEvent& b) { return a.time < b.time; });
            s.save(); s.saveMidi();
            juce::AudioBuffer<float> quiet (2, (int) (t * 8000)); quiet.clear();
            std::unique_ptr<juce::AudioFormatWriter> w (juce::WavAudioFormat().createWriterFor (s.audioFile().createOutputStream().release(), 8000.0, 2, 16, {}, 0));
            if (w != nullptr) w->writeFromAudioSampleBuffer (quiet, 0, quiet.getNumSamples());
            w.reset();
            s.audioFile().copyFileTo (s.vocalFile());
        }

        auto* ed = dynamic_cast<KeysEditor*> (processor->createEditor());
        const bool snapshot = args.size() > 5;
        if (snapshot)
        {
            const int w = args[3].getIntValue(), h = args[4].getIntValue();
            const juce::File out (juce::File::getCurrentWorkingDirectory().getChildFile (args[5].unquoted()));
            snapEditor.reset (ed);
            ed->setSize (w, h);
            juce::Timer::callAfterDelay (juce::jmax (500, secs * 1000 - 300), [ed, out]
            {
                ed->resized();
                auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 2.0f);
                out.deleteFile();
                juce::FileOutputStream os (out);
                juce::PNGImageFormat().writeImageToStream (img, os);
            });
        }
        else
        {
            window = std::make_unique<juce::DocumentWindow> ("Canopy Keys", juce::Colours::black, juce::DocumentWindow::allButtons);
            window->setContentOwned (ed, true);
            window->centreWithSize (ed->getWidth(), ed->getHeight());
            window->setVisible (true);
        }

        // Drive the audio thread from a timer so loads install and the keyboard shows held notes.
        pump.processor = processor.get();
        pump.startTimer (10);
        juce::Timer::callAfterDelay (1500, [ed, tab, this]
        {
            ed->showTab (tab);
            if (juce::SystemStats::getEnvironmentVariable ("CANOPY_PREVIEW_PAGE", {}).isNotEmpty()) ed->showSongPage();
            // CANOPY_PREVIEW_NOTES="54 58 61 64" chooses the chord held in the picture.
            const auto held = juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("CANOPY_PREVIEW_NOTES", "48 52 55 64"), false);
            for (const auto& n : held) processor->keyboardState.noteOn (1, n.getIntValue(), 0.8f);
        });
        juce::Timer::callAfterDelay (secs * 1000, [] { juce::JUCEApplication::getInstance()->systemRequestedQuit(); });
    }

    void shutdown() override { pump.stopTimer(); window = nullptr; snapEditor = nullptr; processor = nullptr; }

    struct Pump : public juce::Timer
    {
        KeysProcessor* processor = nullptr;
        juce::AudioBuffer<float> buf { 2, 128 };
        juce::MidiBuffer midi;
        void timerCallback() override { if (processor) { processor->processBlock (buf, midi); midi.clear(); } }
    } pump;
    std::unique_ptr<KeysProcessor> processor;
    std::unique_ptr<juce::DocumentWindow> window;
    std::unique_ptr<juce::Component> snapEditor;
};

START_JUCE_APPLICATION (PreviewApp)
