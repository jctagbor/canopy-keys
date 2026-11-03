// Canopy Keys - developer tool: opens the editor in a window with a SoundFont loaded so the UI can be
// screenshotted / eyeballed without a host.   usage: canopy_ui_preview some.sf2 [tabIndex] [seconds]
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

        window = std::make_unique<juce::DocumentWindow> ("Canopy Keys", juce::Colours::black, juce::DocumentWindow::allButtons);
        auto* ed = dynamic_cast<KeysEditor*> (processor->createEditor());
        window->setContentOwned (ed, true);
        window->centreWithSize (ed->getWidth(), ed->getHeight());
        window->setVisible (true);

        // Drive the audio thread from a timer so loads install and the keyboard shows held notes.
        pump.processor = processor.get();
        pump.startTimer (10);
        juce::Timer::callAfterDelay (1500, [ed, tab, this]
        {
            if (auto* tabs = dynamic_cast<juce::TabbedComponent*> (ed->getChildComponent (0))) tabs->setCurrentTabIndex (tab);
            processor->keyboardState.noteOn (1, 48, 0.8f);
            processor->keyboardState.noteOn (1, 52, 0.8f);
            processor->keyboardState.noteOn (1, 55, 0.8f);
            processor->keyboardState.noteOn (1, 64, 0.8f);
        });
        juce::Timer::callAfterDelay (secs * 1000, [] { juce::JUCEApplication::getInstance()->systemRequestedQuit(); });
    }

    void shutdown() override { pump.stopTimer(); window = nullptr; processor = nullptr; }

    struct Pump : public juce::Timer
    {
        KeysProcessor* processor = nullptr;
        juce::AudioBuffer<float> buf { 2, 128 };
        juce::MidiBuffer midi;
        void timerCallback() override { if (processor) { processor->processBlock (buf, midi); midi.clear(); } }
    } pump;
    std::unique_ptr<KeysProcessor> processor;
    std::unique_ptr<juce::DocumentWindow> window;
};

START_JUCE_APPLICATION (PreviewApp)
