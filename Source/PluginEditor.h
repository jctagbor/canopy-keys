// Canopy Keys - SoundFont instrument rack for live keys players
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#pragma once
#include <JuceHeader.h>
#include "PluginProcessor.h"
#include "LookAndFeel.h"

namespace canopy
{
class PlayTab;
class LayersTab;
class SetlistTab;
class MidiTab;

class KeysEditor : public juce::AudioProcessorEditor,
                   private juce::ChangeListener,
                   private juce::Timer,
                   public juce::FileDragAndDropTarget
{
public:
    explicit KeysEditor (KeysProcessor&);
    ~KeysEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    bool keyStateChanged (bool isKeyDown) override;
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;

    // Shared helpers for the tabs.
    void chooseSoundFont (int layerIndex);        // async file chooser -> loads into layer
    void showLayer (int layerIndex);              // switches to the Layers tab
    KeysProcessor& processor;
    CanopyLookAndFeel lnf;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;

    juce::TabbedComponent tabs { juce::TabbedButtonBar::TabsAtTop };
    std::unique_ptr<PlayTab> play;
    std::unique_ptr<LayersTab> layers;
    std::unique_ptr<SetlistTab> setlist;
    std::unique_ptr<MidiTab> midi;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::Label footer;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KeysEditor)
};
} // namespace canopy
