// Canopy Keys - SoundFont instrument rack for live keys players
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#pragma once
#include <JuceHeader.h>
#include "PluginProcessor.h"
#include "LookAndFeel.h"
#include "Music/Updater.h"

namespace canopy
{
class PlayTab;
class LayersTab;
class SetlistTab;
class SongsTab;
class StudioTab;
class MidiTab;
class ScrollHost;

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
    void parentHierarchyChanged() override;
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;

    // Shared helpers for the tabs.
    void chooseSoundFont (int layerIndex);        // async file chooser -> loads into layer
    void showSongs();                             // Songs tab, on the newest recording
    void showTab (int index);
    void checkForUpdate (bool askedByUser);
    void showSongPage();                          // Songs tab, printed-page view
    bool canGoFullScreen() const;
    bool isFullScreen() const;
    void toggleFullScreen();
    void showLayer (int layerIndex);              // switches to the Layers tab
    void showDeviceSettings();                    // standalone audio/MIDI settings (phones have no Options button)
    void showBluetoothMidi();                     // Android/iOS Bluetooth MIDI pairing
    // Layout class from the usable area: compact = phones and tablet portrait, narrow = phone portrait.
    bool compactLayout() const { return contentArea.getWidth() < 960 || contentArea.getHeight() < 640; }
    bool narrowLayout() const  { return contentArea.getWidth() < 720; }
    KeysProcessor& processor;
    CanopyLookAndFeel lnf;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    juce::Rectangle<int> safeArea() const;        // editor area clear of camera cutouts / system bars
    void importFromDevice (int layerIndex);       // Android: pick files via the system picker, copy them in

    juce::Rectangle<int> contentArea { 0, 0, 1000, 700 };
    int autosaveTicks = 0, lastSavedHash = 0;

    juce::Component root;                         // everything, scaled up on big windows
    void installUpdate();
    juce::TextButton fullScreen, update;
    Updater updater;
    Release available;
    juce::TabbedComponent tabs { juce::TabbedButtonBar::TabsAtTop };
    std::unique_ptr<PlayTab> play;
    std::unique_ptr<LayersTab> layers;
    std::unique_ptr<SetlistTab> setlist;
    std::unique_ptr<SongsTab> songs;
    std::unique_ptr<StudioTab> studio;
    std::unique_ptr<MidiTab> midi;
    std::unique_ptr<ScrollHost> layersHost, setlistHost, songsHost, midiHost;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::Label footer;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KeysEditor)
};
} // namespace canopy
