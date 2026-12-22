// Canopy Keys - the Studio tab: cameras, layout and recording a tutorial video.
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.
// Included by PluginEditor.cpp only (it uses the small helpers defined there).

#pragma once

namespace canopy
{
class StudioTab : public juce::Component, private juce::Timer
{
public:
    StudioTab (KeysEditor& e) : ed (e), p (e.processor)
    {
        for (int i = 0; i < 2; ++i)
        {
            auto& c = cam[(size_t) i];
            c.onChange = [this, i] { cameraPicked (i); };
            c.setTooltip (i == 0 ? "The camera that shows your face" : "The camera that shows your hands on the keys");
            addAndMakeVisible (c);
        }
        look.addItemList ({ "Hands big, face in the corner", "Face big, hands in the corner", "Side by side", "One above the other" }, 1);
        look.setSelectedId (appSettings().getIntValue ("studioLayout", 1), juce::dontSendNotification);
        look.onChange = [this] { appSettings().setValue ("studioLayout", look.getSelectedId()); applyLook(); };
        addAndMakeVisible (look);
        mirror.setButtonText ("Mirror my face");
        mirror.setToggleState (appSettings().getBoolValue ("studioMirror", true), juce::dontSendNotification);
        mirror.onClick = [this] { appSettings().setValue ("studioMirror", mirror.getToggleState()); applyLook(); };
        addAndMakeVisible (mirror);
        record.onClick = [this] { if (p.recorder.isRecording()) p.stopRecording(); else p.startRecording (true); };
        addAndMakeVisible (record);
        show.setButtonText ("Show the video");
        show.onClick = [this] { if (made.existsAsFile()) made.revealToUser(); };
        addChildComponent (show);
        styleLabel (status, 13.0f, false, col::muted, juce::Justification::centredLeft);
        status.setMinimumHorizontalScale (0.8f);
        addAndMakeVisible (status);
        applyLook();
        startTimerHz (30);
    }
    ~StudioTab() override { release(); }

    void visibilityChanged() override { check(); }
    void parentHierarchyChanged() override { check(); }

    int contentHeight (int, int) { return 0; }

    void paint (juce::Graphics& g) override
    {
        g.setColour (col::panel);
        g.fillRect (picture);
        const auto img = p.studio.preview();
        if (img.isValid()) g.drawImage (img, picture.toFloat(), juce::RectanglePlacement::centred);
        if (p.studio.makingVideo()) { g.setColour (col::danger); g.drawRect (picture, 3); }
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (14, 10);
        auto top = r.removeFromTop (32);
        const int w = (top.getWidth() - 18 - 140) / 3;
        cam[0].setBounds (top.removeFromLeft (w)); top.removeFromLeft (6);
        cam[1].setBounds (top.removeFromLeft (w)); top.removeFromLeft (6);
        look.setBounds (top.removeFromLeft (w)); top.removeFromLeft (6);
        mirror.setBounds (top);
        r.removeFromTop (8);
        auto bottom = r.removeFromBottom (40);
        r.removeFromBottom (8);
        record.setBounds (bottom.removeFromLeft (170)); bottom.removeFromLeft (8);
        show.setBounds (bottom.removeFromRight (140)); bottom.removeFromRight (8);
        status.setBounds (bottom);
        const float s = juce::jmin ((float) r.getWidth() / kStudioW, (float) r.getHeight() / kStudioH);
        picture = r.withSizeKeepingCentre ((int) (kStudioW * s), (int) (kStudioH * s));
    }

private:
    void applyLook() { p.studio.setLook ((StudioLayout) juce::jlimit (0, 3, look.getSelectedId() - 1), mirror.getToggleState()); }

    // Cameras run only while this tab is showing or a video is being made, so their lights go off with it.
    void check()
    {
        const bool now = isShowing() || (previewOnly && isVisible() && getParentComponent() != nullptr);
        if (now == active) return;
        active = now;
        if (now)
        {
            p.studio.setWatching (true);
            Camera::askPermission ([safe = juce::Component::SafePointer<StudioTab> (this)] (bool ok) { if (safe != nullptr && safe->active) safe->connect (ok); });
        }
        else if (! p.studio.makingVideo()) release();
    }
    void release()
    {
        p.studio.setWatching (false);
        if (! p.studio.makingVideo()) { p.studio.useCamera (0, {}); p.studio.useCamera (1, {}); }
    }
    void connect (bool allowed)
    {
        problem = allowed ? juce::String() : juce::String ("Canopy Keys isn't allowed to use the camera. You can change that in your system's privacy settings.");
        list = allowed ? Camera::list() : juce::Array<CameraInfo>();
        for (int i = 0; i < 2; ++i)
        {
            auto& c = cam[(size_t) i];
            c.clear (juce::dontSendNotification);
            c.addItem (i == 0 ? "Face camera: none" : "Hands camera: none", 1);
            const auto saved = appSettings().getValue (key (i));
            int pick = 1;
            for (int k = 0; k < list.size(); ++k)
            {
                c.addItem ((i == 0 ? "Face: " : "Hands: ") + list[k].name, k + 2);
                if (list[k].id == saved) pick = k + 2;
            }
            if (saved.isEmpty() && i == 0 && list.size() == 1) pick = 2;   // one camera: just use it
            c.setSelectedId (pick, juce::dontSendNotification);
            cameraPicked (i);
        }
    }
    static juce::String key (int slot) { return slot == 0 ? "studioFace" : "studioHands"; }
    void cameraPicked (int slot)
    {
        const int k = cam[(size_t) slot].getSelectedId() - 2;
        const auto id = k >= 0 && k < list.size() ? list[k].id : juce::String();
        const auto err = p.studio.useCamera (slot, id);
        if (err.isEmpty()) { if (id.isNotEmpty() || k == -1) appSettings().setValue (key (slot), id); problem = {}; }
        else { problem = err; cam[(size_t) slot].setSelectedId (1, juce::dontSendNotification); }
    }

    void timerCallback() override
    {
        check();
        if (p.studio.hasResult())
        {
            const auto err = p.studio.takeResult (made);
            if (err.isNotEmpty()) juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Video", err);
            if (! active) release();
        }
        if (! active) return;
        const bool rec = p.recorder.isRecording(), video = p.studio.makingVideo();
        const juce::String t = rec ? "Stop  " + clockText (p.recorder.recordedSeconds()) : video ? juce::String ("Finishing...") : juce::String ("Record video");
        if (record.getButtonText() != t)
        {
            record.setButtonText (t);
            record.setEnabled (rec || ! video);
            record.setColour (juce::TextButton::buttonColourId, rec ? col::danger : col::danger.withAlpha (0.45f));
        }
        for (juce::Component* c : { (juce::Component*) &cam[0], (juce::Component*) &cam[1] }) c->setEnabled (! video);
        show.setVisible (made.existsAsFile() && ! video);
        const juce::String s = problem.isNotEmpty() ? problem
                             : video ? juce::String ("Everything in the picture above is being recorded, with your keys") + (p.mic.isOn() ? " and your voice." : ".")
                             : made.existsAsFile() ? "Saved with the song: " + made.getFullPathName()
                             : juce::String ("The picture above is what gets recorded. ") + (p.mic.isOn() ? "Your voice: " + p.mic.chosen() + "." : juce::String ("To record your voice too, turn the mic on in the Play tab."));
        if (status.getText() != s) status.setText (s, juce::dontSendNotification);
        if (p.studio.framesShown() != lastFrame) { lastFrame = p.studio.framesShown(); repaint (picture.expanded (3)); }
    }

    KeysEditor& ed;
    KeysProcessor& p;
    std::array<juce::ComboBox, 2> cam;
    juce::ComboBox look;
    juce::ToggleButton mirror;
    juce::TextButton record, show;
    juce::Label status;
    juce::Array<CameraInfo> list;
    juce::Rectangle<int> picture;
    juce::String problem;
    juce::File made;
    juce::uint32 lastFrame = 0;
    bool active = false;
    const bool previewOnly = juce::SystemStats::getEnvironmentVariable ("CANOPY_STUDIO_PREVIEW", {}).isNotEmpty();
};
} // namespace canopy
