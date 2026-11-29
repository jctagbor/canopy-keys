// Canopy Keys - SoundFont instrument rack for live keys players
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#include "PluginEditor.h"

namespace canopy
{
using SA = juce::AudioProcessorValueTreeState::SliderAttachment;
using BA = juce::AudioProcessorValueTreeState::ButtonAttachment;
using CA = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

static juce::Font font (float size, bool bold = false)
{
    return juce::Font (juce::FontOptions (size, bold ? juce::Font::bold : juce::Font::plain));
}

static void styleLabel (juce::Label& l, float size, bool bold, juce::Colour c, juce::Justification j = juce::Justification::centredLeft)
{
    l.setFont (font (size, bold));
    l.setColour (juce::Label::textColourId, c);
    l.setJustificationType (j);
}

static void askForText (juce::Component* parent, const juce::String& title, const juce::String& prompt, const juce::String& initial,
                        std::function<void (const juce::String&)> onOk)
{
    auto* w = new juce::AlertWindow (title, prompt, juce::MessageBoxIconType::NoIcon, parent);
    w->addTextEditor ("text", initial, {});
    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, onOk] (int result)
    {
        if (result == 1) onOk (w->getTextEditorContents ("text"));
    }), true);
}

// ---------------------------------------------------------------- small widgets
class Knob : public juce::Component
{
public:
    Knob (const juce::String& name, const juce::String& suffix = {})
    {
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 64, 16);
        slider.setTextValueSuffix (suffix);
        addAndMakeVisible (slider);
        label.setText (name, juce::dontSendNotification);
        styleLabel (label, 12.0f, true, col::muted, juce::Justification::centred);
        addAndMakeVisible (label);
    }
    void resized() override
    {
        auto r = getLocalBounds();
        label.setBounds (r.removeFromTop (16));
        slider.setBounds (r);
    }
    juce::Slider slider;
    juce::Label label;
};

// Keyboard that shades the Canopy Pads zone and the selected layer's range.
class ZoneKeyboard : public juce::MidiKeyboardComponent
{
public:
    ZoneKeyboard (KeysProcessor& p) : MidiKeyboardComponent (p.keyboardState, juce::MidiKeyboardComponent::horizontalKeyboard), proc (p)
    {
        setAvailableRange (21, 108);
        setOctaveForMiddleC (4);
        setKeyWidth (14.0f);
        setScrollButtonsVisible (false);
        setColour (juce::MidiKeyboardComponent::whiteNoteColourId, juce::Colour (0xffe9e3d6));
        setColour (juce::MidiKeyboardComponent::blackNoteColourId, juce::Colour (0xff2a3340));
        setColour (juce::MidiKeyboardComponent::keyDownOverlayColourId, col::accent.withAlpha (0.8f));
        setColour (juce::MidiKeyboardComponent::mouseOverKeyOverlayColourId, col::accent.withAlpha (0.3f));
        setColour (juce::MidiKeyboardComponent::keySeparatorLineColourId, juce::Colour (0xff9a9488));
        setColour (juce::MidiKeyboardComponent::textLabelColourId, col::bg);
        setColour (juce::MidiKeyboardComponent::shadowColourId, juce::Colours::transparentBlack);
    }
    void drawWhiteNote (int midiNoteNumber, juce::Graphics& g, juce::Rectangle<float> area, bool isDown, bool isOver,
                        juce::Colour lineColour, juce::Colour textColour) override
    {
        MidiKeyboardComponent::drawWhiteNote (midiNoteNumber, g, area, isDown, isOver, lineColour, textColour);
        overlay (midiNoteNumber, g, area);
    }
    void drawBlackNote (int midiNoteNumber, juce::Graphics& g, juce::Rectangle<float> area, bool isDown, bool isOver, juce::Colour noteFillColour) override
    {
        MidiKeyboardComponent::drawBlackNote (midiNoteNumber, g, area, isDown, isOver, noteFillColour);
        overlay (midiNoteNumber, g, area);
    }
    int highlightLayer = -1;   // shade this layer's key range
private:
    void overlay (int note, juce::Graphics& g, juce::Rectangle<float> area)
    {
        const int lo = (int) proc.paramValue (ID::padlow), hi = (int) proc.paramValue (ID::padhigh);
        if (proc.paramValue (ID::padsilent) > 0.5f && note >= juce::jmin (lo, hi) && note <= juce::jmax (lo, hi))
        {
            g.setColour (col::gold.withAlpha (0.35f));
            g.fillRect (area);
        }
        if (highlightLayer >= 0)
        {
            const int llo = (int) proc.paramValue (ID::layer (highlightLayer, "lokey")), lhi = (int) proc.paramValue (ID::layer (highlightLayer, "hikey"));
            if (note >= juce::jmin (llo, lhi) && note <= juce::jmax (llo, lhi))
            {
                g.setColour (col::accent.withAlpha (0.25f));
                g.fillRect (area.removeFromBottom (area.getHeight() * 0.25f));
            }
        }
    }
    KeysProcessor& proc;
};

// ---------------------------------------------------------------- one row of the rack
class LayerStrip : public juce::Component
{
public:
    LayerStrip (KeysEditor& e, int i) : ed (e), p (e.processor), index (i)
    {
        number.setButtonText (juce::String (i + 1));
        number.setTooltip ("Edit this layer");
        number.onClick = [this] { ed.showLayer (index); };
        addAndMakeVisible (number);

        name.setTooltip ("Click to choose a SoundFont (.sf2 or .sf3) for this layer");
        name.onClick = [this] { ed.chooseSoundFont (index); };
        addAndMakeVisible (name);

        preset.setTextWhenNothingSelected ("No SoundFont loaded");
        preset.onChange = [this] { if (preset.getSelectedId() > 0) p.setLayerPreset (index, preset.getSelectedId() - 1); };
        addAndMakeVisible (preset);

        level.setSliderStyle (juce::Slider::LinearHorizontal);
        level.setTextBoxStyle (juce::Slider::TextBoxRight, false, 44, 16);
        addAndMakeVisible (level);
        levelAtt = std::make_unique<SA> (p.apvts, ID::layer (i, "level"), level);

        mute.setButtonText ("M"); mute.setClickingTogglesState (true); mute.setTooltip ("Mute");
        solo.setButtonText ("S"); solo.setClickingTogglesState (true); solo.setTooltip ("Solo");
        mute.setColour (juce::TextButton::buttonOnColourId, col::danger);
        solo.setColour (juce::TextButton::buttonOnColourId, col::gold);
        addAndMakeVisible (mute); addAndMakeVisible (solo);
        muteAtt = std::make_unique<BA> (p.apvts, ID::layer (i, "mute"), mute);
        soloAtt = std::make_unique<BA> (p.apvts, ID::layer (i, "solo"), solo);

        styleLabel (range, 12.0f, false, col::muted, juce::Justification::centred);
        addAndMakeVisible (range);
        styleLabel (status, 11.0f, false, col::gold, juce::Justification::centredLeft);
        addAndMakeVisible (status);
        refresh();
    }

    void refresh()
    {
        const bool loaded = p.isLayerLoaded (index);
        name.setButtonText (p.getLayerDisplayName (index));
        name.setColour (juce::TextButton::textColourOffId, loaded ? col::text : col::muted);

        const auto* sf = p.rack.peek (index);
        if (sf != lastFont)
        {
            lastFont = sf;
            preset.clear (juce::dontSendNotification);
            if (sf != nullptr)
            {
                const auto& list = sf->presets();
                for (int k = 0; k < (int) list.size(); ++k)
                    preset.addItem (juce::String (list[(size_t) k].bank) + ":" + juce::String (list[(size_t) k].program).paddedLeft ('0', 3) + "  " + juce::String (list[(size_t) k].name), k + 1);
            }
        }
        const int cur = p.getLayerPreset (index);
        if (cur >= 0 && preset.getSelectedId() != cur + 1) preset.setSelectedId (cur + 1, juce::dontSendNotification);
        preset.setEnabled (loaded);

        const int lo = (int) p.paramValue (ID::layer (index, "lokey")), hi = (int) p.paramValue (ID::layer (index, "hikey"));
        const int tr = (int) p.paramValue (ID::layer (index, "transpose"));
        juce::String r = KeysProcessor::midiNoteName (juce::jmin (lo, hi)) + " - " + KeysProcessor::midiNoteName (juce::jmax (lo, hi));
        if (tr != 0) r += "  " + juce::String (tr > 0 ? "+" : "") + juce::String (tr);
        range.setText (r, juce::dontSendNotification);
        const auto st = p.getLayerStatus (index);
        status.setText (st, juce::dontSendNotification);
        status.setColour (juce::Label::textColourId, st.startsWith ("Loading") ? col::gold : col::danger);
        if (status.isVisible() != st.isNotEmpty()) { status.setVisible (st.isNotEmpty()); resized(); }
    }

    void paint (juce::Graphics& g) override
    {
        const bool loaded = p.isLayerLoaded (index);
        g.setColour (loaded ? col::panel2 : col::panel);
        g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), 8.0f);
        if (p.paramValue (ID::layer (index, "mute")) > 0.5f)
        {
            g.setColour (col::danger.withAlpha (0.08f));
            g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), 8.0f);
        }
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (8, 6);
        number.setBounds (r.removeFromLeft (30));
        r.removeFromLeft (6);
        name.setBounds (r.removeFromLeft (170));
        r.removeFromLeft (6);
        auto right = r;
        solo.setBounds (right.removeFromRight (28)); right.removeFromRight (4);
        mute.setBounds (right.removeFromRight (28)); right.removeFromRight (8);
        level.setBounds (right.removeFromRight (190)); right.removeFromRight (8);
        range.setBounds (right.removeFromRight (120));
        right.removeFromRight (6);
        if (status.isVisible()) { status.setBounds (right.removeFromRight (160)); right.removeFromRight (6); }
        preset.setBounds (right);
    }

    KeysEditor& ed;
    KeysProcessor& p;
    int index;
    juce::TextButton number, name, mute, solo;
    juce::ComboBox preset;
    juce::Slider level;
    juce::Label range, status;
    const SoundFont* lastFont = nullptr;
    std::unique_ptr<SA> levelAtt;
    std::unique_ptr<BA> muteAtt, soloAtt;
};

// ---------------------------------------------------------------- PLAY tab
class PlayTab : public juce::Component
{
public:
    PlayTab (KeysEditor& e) : ed (e), p (e.processor), keyboard (e.processor)
    {
        title.setText ("CANOPY KEYS", juce::dontSendNotification);
        styleLabel (title, 22.0f, true, col::text);
        addAndMakeVisible (title);
        subtitle.setText ("SoundFont rack - every layer is a .sf2 / .sf3 with its own range, level and sound", juce::dontSendNotification);
        styleLabel (subtitle, 12.0f, false, col::muted);
        addAndMakeVisible (subtitle);

        styleLabel (latency, 12.0f, false, col::muted, juce::Justification::centredRight);
        addAndMakeVisible (latency);
        styleLabel (voices, 12.0f, false, col::muted, juce::Justification::centredRight);
        addAndMakeVisible (voices);
        styleLabel (stream, 12.0f, false, col::muted, juce::Justification::centredRight);
        addAndMakeVisible (stream);
        styleLabel (link, 12.0f, true, col::accent, juce::Justification::centredRight);
        addAndMakeVisible (link);

        add.setButtonText ("+ Add SoundFont");
        add.onClick = [this] { ed.chooseSoundFont (-1); };
        addAndMakeVisible (add);
        allOff.setButtonText ("Notes off");
        allOff.onClick = [this] { p.uiAllNotesOff(); };
        addAndMakeVisible (allOff);
        panic.setButtonText ("PANIC");
        panic.setColour (juce::TextButton::buttonColourId, col::danger.withAlpha (0.8f));
        panic.onClick = [this] { p.uiPanic(); };
        addAndMakeVisible (panic);

        addAndMakeVisible (master); masterAtt = std::make_unique<SA> (p.apvts, ID::master, master.slider);
        addAndMakeVisible (reverb); reverbAtt = std::make_unique<SA> (p.apvts, ID::revmix, reverb.slider);
        addAndMakeVisible (chorus); chorusAtt = std::make_unique<SA> (p.apvts, ID::chomix, chorus.slider);

        for (int i = 0; i < kLayers; ++i)
        {
            strips.add (new LayerStrip (e, i));
            addAndMakeVisible (strips.getLast());
        }
        addAndMakeVisible (keyboard);
        hint.setText ("Drop .sf2 / .sf3 files anywhere on this window. Gold keys = Canopy Pads zone (silent here, handed to Pads).", juce::dontSendNotification);
        styleLabel (hint, 11.0f, false, col::muted, juce::Justification::centred);
        addAndMakeVisible (hint);
    }

    void refresh()
    {
        for (auto* s : strips) s->refresh();
        link.setText (p.linkActive ? "LINK: " + p.linkOutputName().toUpperCase() : (juce::JUCEApplicationBase::isStandaloneApp() ? "LINK: OFF" : "LINK: VIA HOST MIDI OUT"), juce::dontSendNotification);
        keyboard.repaint();
        repaint();
    }

    void tick()
    {
        const double sr = p.currentSampleRate();
        const int bs = p.currentBlockSize();
        latency.setText (juce::String (bs) + " samples @ " + juce::String (sr / 1000.0, 1) + " kHz  =  " + juce::String (1000.0 * bs / juce::jmax (1.0, sr), 1) + " ms", juce::dontSendNotification);
        voices.setText (juce::String (p.activeVoices.load()) + " voices  -  " + juce::String (p.rack.renderThreads()) + (p.rack.renderThreads() == 1 ? " core" : " cores"), juce::dontSendNotification);
        const unsigned misses = KeysProcessor::streamingMisses();
        stream.setText ("Streaming: " + juce::String (KeysProcessor::streamingResidentBytes() / 1048576) + " MB in RAM of " + juce::String (KeysProcessor::streamingBudgetBytes() / 1048576) + " MB cache  -  "
                        + (misses == 0 ? juce::String ("no dropouts") : juce::String (misses) + " dropout" + (misses == 1 ? "" : "s")), juce::dontSendNotification);
        stream.setColour (juce::Label::textColourId, misses == 0 ? col::muted : col::danger);
        const float pk = p.outputPeak.load();
        if (std::abs (pk - lastPeak) > 0.01f) { lastPeak = pk; repaint (meter); }
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (col::panel);
        g.fillRoundedRectangle (meter.toFloat(), 4.0f);
        const float db = juce::Decibels::gainToDecibels (lastPeak, -60.0f);
        const float frac = juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
        g.setColour (db > -1.0f ? col::danger : col::accent);
        g.fillRoundedRectangle (meter.toFloat().withWidth (meter.getWidth() * frac), 4.0f);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (14, 8);
        auto top = r.removeFromTop (96);
        auto left = top.removeFromLeft (340);
        title.setBounds (left.removeFromTop (30));
        subtitle.setBounds (left.removeFromTop (18));
        auto btns = left.removeFromTop (30).withTrimmedTop (6);
        add.setBounds (btns.removeFromLeft (140)); btns.removeFromLeft (6);
        allOff.setBounds (btns.removeFromLeft (84)); btns.removeFromLeft (6);
        panic.setBounds (btns.removeFromLeft (80));

        auto right = top.removeFromRight (330);
        link.setBounds (right.removeFromTop (18));
        latency.setBounds (right.removeFromTop (18));
        voices.setBounds (right.removeFromTop (18));
        stream.setBounds (right.removeFromTop (18));
        meter = right.removeFromTop (12).withTrimmedTop (3).withTrimmedLeft (60);

        auto knobs = top.withTrimmedLeft (10);
        master.setBounds (knobs.removeFromLeft (90));
        reverb.setBounds (knobs.removeFromLeft (90));
        chorus.setBounds (knobs.removeFromLeft (90));

        r.removeFromTop (4);
        keyboard.setBounds (r.removeFromBottom (74));
        keyboard.setKeyWidth ((float) keyboard.getWidth() / 52.0f);   // 88 keys = 52 white keys
        hint.setBounds (r.removeFromBottom (18));
        const int rowH = juce::jmin (52, r.getHeight() / kLayers);
        for (auto* s : strips) s->setBounds (r.removeFromTop (rowH).reduced (0, 1));
    }

    KeysEditor& ed;
    KeysProcessor& p;
    juce::Label title, subtitle, latency, voices, stream, link, hint;
    juce::TextButton add, allOff, panic;
    Knob master { "MASTER" }, reverb { "REVERB" }, chorus { "CHORUS" };
    std::unique_ptr<SA> masterAtt, reverbAtt, chorusAtt;
    juce::OwnedArray<LayerStrip> strips;
    ZoneKeyboard keyboard;
    juce::Rectangle<int> meter;
    float lastPeak = 0.0f;
};

// ---------------------------------------------------------------- LAYERS tab
class LayersTab : public juce::Component
{
public:
    LayersTab (KeysEditor& e) : ed (e), p (e.processor)
    {
        for (int i = 0; i < kLayers; ++i)
        {
            auto* b = new juce::TextButton (juce::String (i + 1));
            b->setClickingTogglesState (true);
            b->setRadioGroupId (77);
            b->onClick = [this, i] { selectLayer (i); };
            addAndMakeVisible (b);
            pick.add (b);
        }
        styleLabel (heading, 18.0f, true, col::text);
        addAndMakeVisible (heading);
        styleLabel (info, 12.0f, false, col::muted);
        addAndMakeVisible (info);
        load.setButtonText ("Load SoundFont...");
        load.onClick = [this] { ed.chooseSoundFont (current); };
        addAndMakeVisible (load);
        clear.setButtonText ("Clear");
        clear.onClick = [this] { p.clearLayer (current); };
        addAndMakeVisible (clear);

        presetFilter.setTextToShowWhenEmpty ("Search presets...", col::muted);
        presetFilter.onTextChange = [this] { rebuildPresets (true); };
        addAndMakeVisible (presetFilter);
        preset.setTextWhenNothingSelected ("No SoundFont loaded");
        preset.onChange = [this] { if (preset.getSelectedId() > 0) p.setLayerPreset (current, preset.getSelectedId() - 1); };
        addAndMakeVisible (preset);

        for (auto* k : { &level, &pan, &transpose, &tune, &velcurve }) addAndMakeVisible (k);
        transpose.slider.setTextValueSuffix (" st");
        tune.slider.setTextValueSuffix (" ct");

        auto noteSlider = [this] (juce::Slider& s, juce::Label& l, const juce::String& text)
        {
            s.setSliderStyle (juce::Slider::LinearHorizontal);
            s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 54, 18);
            s.textFromValueFunction = [] (double v) { return KeysProcessor::midiNoteName ((int) v); };
            addAndMakeVisible (s);
            l.setText (text, juce::dontSendNotification);
            styleLabel (l, 12.0f, true, col::muted);
            addAndMakeVisible (l);
        };
        noteSlider (lokey, lokeyL, "Low key");
        noteSlider (hikey, hikeyL, "High key");
        auto plainSlider = [this] (juce::Slider& s, juce::Label& l, const juce::String& text)
        {
            s.setSliderStyle (juce::Slider::LinearHorizontal);
            s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 54, 18);
            addAndMakeVisible (s);
            l.setText (text, juce::dontSendNotification);
            styleLabel (l, 12.0f, true, col::muted);
            addAndMakeVisible (l);
        };
        plainSlider (lovel, lovelL, "Low velocity");
        plainSlider (hivel, hivelL, "High velocity");

        learnRange.setButtonText ("Learn range from keyboard");
        learnRange.onClick = [this]
        {
            if (p.rangeLearnStep.load() > 0) { p.cancelLearn(); }
            else p.startRangeLearn (current);
            refresh();
        };
        addAndMakeVisible (learnRange);
        fullRange.setButtonText ("Full keyboard");
        fullRange.onClick = [this] { p.setParamPlain (ID::layer (current, "lokey"), 0); p.setParamPlain (ID::layer (current, "hikey"), 127); };
        addAndMakeVisible (fullRange);

        chan.addItem ("Omni (all channels)", 1);
        for (int c = 1; c <= 16; ++c) chan.addItem ("Channel " + juce::String (c), c + 1);
        addAndMakeVisible (chan);
        chanL.setText ("MIDI channel", juce::dontSendNotification);
        styleLabel (chanL, 12.0f, true, col::muted);
        addAndMakeVisible (chanL);
        sustain.setButtonText ("Sustain pedal");
        pbend.setButtonText ("Pitch bend");
        addAndMakeVisible (sustain); addAndMakeVisible (pbend);

        tip.setText ("Tips: split a piano and a bass by giving them different key ranges. Layer strings under a piano with a lower level. "
                     "Use velocity ranges to swap sounds when you play harder. Transpose shifts the layer in semitones.", juce::dontSendNotification);
        styleLabel (tip, 11.0f, false, col::muted);
        addAndMakeVisible (tip);

        selectLayer (0);
    }

    void selectLayer (int i)
    {
        current = juce::jlimit (0, kLayers - 1, i);
        pick[current]->setToggleState (true, juce::dontSendNotification);
        auto id = [this] (const char* n) { return ID::layer (current, n); };
        levelAtt = std::make_unique<SA> (p.apvts, id ("level"), level.slider);
        panAtt = std::make_unique<SA> (p.apvts, id ("pan"), pan.slider);
        transposeAtt = std::make_unique<SA> (p.apvts, id ("transpose"), transpose.slider);
        tuneAtt = std::make_unique<SA> (p.apvts, id ("tune"), tune.slider);
        velcurveAtt = std::make_unique<SA> (p.apvts, id ("velcurve"), velcurve.slider);
        lokeyAtt = std::make_unique<SA> (p.apvts, id ("lokey"), lokey);
        hikeyAtt = std::make_unique<SA> (p.apvts, id ("hikey"), hikey);
        // The attachment installs the parameter's numeric text; we want note names.
        for (auto* sl : { &lokey, &hikey }) { sl->textFromValueFunction = [] (double v) { return KeysProcessor::midiNoteName ((int) v); }; sl->updateText(); }
        lovelAtt = std::make_unique<SA> (p.apvts, id ("lovel"), lovel);
        hivelAtt = std::make_unique<SA> (p.apvts, id ("hivel"), hivel);
        chanAtt = std::make_unique<CA> (p.apvts, id ("chan"), chan);
        sustainAtt = std::make_unique<BA> (p.apvts, id ("sustain"), sustain);
        pbendAtt = std::make_unique<BA> (p.apvts, id ("pbend"), pbend);
        lastFont = (const SoundFont*) 1;   // force a preset rebuild
        refresh();
    }

    void rebuildPresets (bool fromFilter)
    {
        const auto* sf = p.rack.peek (current);
        preset.clear (juce::dontSendNotification);
        if (sf == nullptr) return;
        const juce::String f = presetFilter.getText().trim().toLowerCase();
        const auto& list = sf->presets();
        for (int k = 0; k < (int) list.size(); ++k)
        {
            const juce::String name (list[(size_t) k].name);
            const juce::String text = juce::String (list[(size_t) k].bank) + ":" + juce::String (list[(size_t) k].program).paddedLeft ('0', 3) + "  " + name;
            if (f.isEmpty() || text.toLowerCase().contains (f)) preset.addItem (text, k + 1);
        }
        const int cur = p.getLayerPreset (current);
        if (cur >= 0) preset.setSelectedId (cur + 1, juce::dontSendNotification);
        if (fromFilter && preset.getNumItems() == 1 && f.isNotEmpty()) preset.setSelectedItemIndex (0, juce::sendNotification);
    }

    void refresh()
    {
        for (int i = 0; i < kLayers; ++i)
        {
            auto name = p.getLayerDisplayName (i);
            pick[i]->setButtonText (juce::String (i + 1) + "  " + (name.length() > 16 ? name.substring (0, 15) + "..." : name));
            pick[i]->setColour (juce::TextButton::textColourOffId, p.isLayerLoaded (i) ? col::text : col::muted);
        }
        const auto* sf = p.rack.peek (current);
        heading.setText ("Layer " + juce::String (current + 1) + "  -  " + p.getLayerDisplayName (current), juce::dontSendNotification);
        juce::String st = p.getLayerStatus (current);
        if (sf != nullptr)
            st = juce::String (sf->numPresets()) + " presets  -  ~" + juce::String (juce::jmax (1, juce::roundToInt (sf->resident() / 1048576.0))) + " MB in RAM (streamed from disk)  -  " + juce::String (sf->path());
        else if (st.isEmpty()) st = "Click Load SoundFont (or drop a .sf2 / .sf3 on the window) to put a SoundFont on this layer.";
        info.setText (st, juce::dontSendNotification);
        if (sf != lastFont) { lastFont = sf; rebuildPresets (false); }
        else { const int cur = p.getLayerPreset (current); if (cur >= 0 && preset.getSelectedId() != cur + 1) preset.setSelectedId (cur + 1, juce::dontSendNotification); }
        preset.setEnabled (sf != nullptr);
        clear.setEnabled (! p.getLayerPath (current).isEmpty());
        const int step = p.rangeLearnStep.load();
        const bool mine = p.rangeLearnLayer.load() == current;
        learnRange.setButtonText (step == 1 && mine ? "Play the LOWEST key..." : step == 2 && mine ? "Now play the HIGHEST key..." : "Learn range from keyboard");
        learnRange.setToggleState (step > 0 && mine, juce::dontSendNotification);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (14, 10);
        auto left = r.removeFromLeft (170);
        for (auto* b : pick) { b->setBounds (left.removeFromTop (36)); left.removeFromTop (4); }
        r.removeFromLeft (14);
        heading.setBounds (r.removeFromTop (26));
        info.setBounds (r.removeFromTop (18));
        r.removeFromTop (6);
        auto row = r.removeFromTop (28);
        load.setBounds (row.removeFromLeft (130)); row.removeFromLeft (6);
        clear.setBounds (row.removeFromLeft (70)); row.removeFromLeft (12);
        presetFilter.setBounds (row.removeFromLeft (170)); row.removeFromLeft (6);
        preset.setBounds (row);
        r.removeFromTop (10);
        auto knobs = r.removeFromTop (96);
        for (auto* k : { &level, &pan, &transpose, &tune, &velcurve }) k->setBounds (knobs.removeFromLeft (100));
        r.removeFromTop (8);
        auto grid = [&] (juce::Label& l, juce::Slider& s)
        {
            auto line = r.removeFromTop (26);
            l.setBounds (line.removeFromLeft (100));
            s.setBounds (line);
            r.removeFromTop (2);
        };
        grid (lokeyL, lokey);
        grid (hikeyL, hikey);
        auto rb = r.removeFromTop (28);
        rb.removeFromLeft (100);
        learnRange.setBounds (rb.removeFromLeft (220)); rb.removeFromLeft (6);
        fullRange.setBounds (rb.removeFromLeft (120));
        r.removeFromTop (6);
        grid (lovelL, lovel);
        grid (hivelL, hivel);
        r.removeFromTop (6);
        auto cl = r.removeFromTop (28);
        chanL.setBounds (cl.removeFromLeft (100));
        chan.setBounds (cl.removeFromLeft (200)); cl.removeFromLeft (16);
        sustain.setBounds (cl.removeFromLeft (130));
        pbend.setBounds (cl.removeFromLeft (120));
        r.removeFromTop (10);
        tip.setBounds (r.removeFromTop (44));
    }

    KeysEditor& ed;
    KeysProcessor& p;
    int current = 0;
    juce::OwnedArray<juce::TextButton> pick;
    juce::Label heading, info, lokeyL, hikeyL, lovelL, hivelL, chanL, tip;
    juce::TextButton load, clear, learnRange, fullRange;
    juce::TextEditor presetFilter;
    juce::ComboBox preset, chan;
    Knob level { "LEVEL" }, pan { "PAN" }, transpose { "TRANSPOSE" }, tune { "FINE TUNE" }, velcurve { "VEL CURVE" };
    juce::Slider lokey, hikey, lovel, hivel;
    juce::ToggleButton sustain, pbend;
    std::unique_ptr<SA> levelAtt, panAtt, transposeAtt, tuneAtt, velcurveAtt, lokeyAtt, hikeyAtt, lovelAtt, hivelAtt;
    std::unique_ptr<CA> chanAtt;
    std::unique_ptr<BA> sustainAtt, pbendAtt;
    const SoundFont* lastFont = nullptr;
};

// ---------------------------------------------------------------- SETLIST tab
class SetlistTab : public juce::Component, private juce::ListBoxModel
{
public:
    SetlistTab (KeysEditor& e) : ed (e), p (e.processor)
    {
        list.setModel (this);
        list.setRowHeight (30);
        addAndMakeVisible (list);
        auto mk = [this] (juce::TextButton& b, const juce::String& t, std::function<void()> f) { b.setButtonText (t); b.onClick = std::move (f); addAndMakeVisible (b); };
        mk (add, "Add current rack", [this] { askForText (this, "New setlist item", "Name (song, moment...)", "Song " + juce::String (p.getSetlist().getNumChildren() + 1), [this] (const juce::String& s) { p.addItemFromCurrent (s); }); });
        mk (update, "Update", [this] { if (list.getSelectedRow() >= 0) p.updateItemFromCurrent (list.getSelectedRow()); });
        mk (rename, "Rename", [this]
        {
            const int row = list.getSelectedRow();
            if (row < 0) return;
            askForText (this, "Rename", "New name", p.getSetlist().getChild (row)["name"].toString(), [this, row] (const juce::String& s) { p.renameItem (row, s); });
        });
        mk (remove, "Remove", [this] { if (list.getSelectedRow() >= 0) p.removeItem (list.getSelectedRow()); });
        mk (up, "Up", [this] { const int r = list.getSelectedRow(); if (r > 0) { p.moveItem (r, -1); list.selectRow (r - 1); } });
        mk (down, "Down", [this] { const int r = list.getSelectedRow(); if (r >= 0) { p.moveItem (r, 1); list.selectRow (juce::jmin (r + 1, p.getSetlist().getNumChildren() - 1)); } });
        mk (go, "Go to selected", [this] { if (list.getSelectedRow() >= 0) p.goToItem (list.getSelectedRow()); });
        mk (prev, "< Prev", [this] { p.prevItem(); });
        mk (next, "Next >", [this] { p.nextItem(); });
        mk (save, "Save...", [this]
        {
            chooser = std::make_unique<juce::FileChooser> ("Save setlist", juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Canopy Keys setlist.json"), "*.json");
            chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
                                  [this] (const juce::FileChooser& fc) { auto f = fc.getResult(); if (f != juce::File()) p.saveSetlist (f.withFileExtension ("json")); });
        });
        mk (load, "Load...", [this]
        {
            chooser = std::make_unique<juce::FileChooser> ("Load setlist", juce::File::getSpecialLocation (juce::File::userDocumentsDirectory), "*.json");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
            {
                auto f = fc.getResult();
                if (f == juce::File()) return;
                juce::String err;
                if (! p.loadSetlist (f, err)) juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Setlist", err);
                else if (err.isNotEmpty()) juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Setlist", err);
            });
        });
        mk (importPads, "Import Canopy Pads setlist...", [this]
        {
            chooser = std::make_unique<juce::FileChooser> ("Import a Canopy Pads setlist", juce::File::getSpecialLocation (juce::File::userDocumentsDirectory), "*.json");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
            {
                auto f = fc.getResult();
                if (f == juce::File()) return;
                juce::String report;
                p.importPadsSetlist (f, report);
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Import", report);
            });
        });
        help.setText ("Each item stores the whole rack: which SoundFont is on each layer, its preset, ranges, levels and effects. "
                      "Step through with the arrows, a footswitch (MIDI & Link tab), or the computer keys [ and ]. "
                      "When Canopy Keys steps, it tells Canopy Pads to step too (see MIDI & Link).", juce::dontSendNotification);
        styleLabel (help, 11.0f, false, col::muted);
        addAndMakeVisible (help);
    }

    void refresh() { list.updateContent(); list.repaint(); }

    int getNumRows() override { return p.getSetlist().getNumChildren(); }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
    {
        const bool current = row == p.getCurrentItem();
        if (selected) { g.setColour (col::panel2); g.fillRect (0, 0, w, h); }
        if (current) { g.setColour (col::accent); g.fillRect (0, 0, 4, h); }
        g.setColour (current ? col::accent : col::text);
        g.setFont (font (15.0f, current));
        g.drawText (juce::String (row + 1) + ".  " + p.getSetlist().getChild (row)["name"].toString(), 14, 0, w - 20, h, juce::Justification::centredLeft);
    }
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override { p.goToItem (row); }
    void listBoxItemClicked (int row, const juce::MouseEvent& e) override { if (e.mods.isPopupMenu()) p.goToItem (row); }
    void returnKeyPressed (int row) override { p.goToItem (row); }

    void resized() override
    {
        auto r = getLocalBounds().reduced (14, 10);
        help.setBounds (r.removeFromBottom (44));
        auto right = r.removeFromRight (230);
        r.removeFromRight (12);
        list.setBounds (r);
        for (auto* b : { &add, &update, &rename, &remove, &up, &down, &go, &prev, &next, &save, &load, &importPads })
        {
            b->setBounds (right.removeFromTop (30));
            right.removeFromTop (6);
            if (b == &down || b == &next) right.removeFromTop (10);
        }
    }

    KeysEditor& ed;
    KeysProcessor& p;
    juce::ListBox list;
    juce::TextButton add, update, rename, remove, up, down, go, prev, next, save, load, importPads;
    juce::Label help;
    std::unique_ptr<juce::FileChooser> chooser;
};

// ---------------------------------------------------------------- MIDI & LINK tab
class MidiTab : public juce::Component
{
public:
    MidiTab (KeysEditor& e) : ed (e), p (e.processor)
    {
        auto section = [this] (juce::Label& l, const juce::String& t) { l.setText (t, juce::dontSendNotification); styleLabel (l, 14.0f, true, col::accent); addAndMakeVisible (l); };
        section (zoneH, "CANOPY PADS ZONE");
        section (linkH, "CANOPY LINK");
        section (mapH, "FOOTSWITCH / CONTROLLER MAPPINGS");
        section (engH, "ENGINE");

        auto noteSlider = [this] (juce::Slider& s, juce::Label& l, const juce::String& text)
        {
            s.setSliderStyle (juce::Slider::LinearHorizontal);
            s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 54, 18);
            s.textFromValueFunction = [] (double v) { return KeysProcessor::midiNoteName ((int) v); };
            addAndMakeVisible (s);
            l.setText (text, juce::dontSendNotification);
            styleLabel (l, 12.0f, true, col::muted);
            addAndMakeVisible (l);
        };
        noteSlider (padlow, padlowL, "Zone low");
        noteSlider (padhigh, padhighL, "Zone high");
        padlowAtt = std::make_unique<SA> (p.apvts, ID::padlow, padlow);
        padhighAtt = std::make_unique<SA> (p.apvts, ID::padhigh, padhigh);
        for (auto* sl : { &padlow, &padhigh }) { sl->textFromValueFunction = [] (double v) { return KeysProcessor::midiNoteName ((int) v); }; sl->updateText(); }
        padsilent.setButtonText ("Keys stays silent in this zone (Pads plays it)");
        addAndMakeVisible (padsilent);
        padsilentAtt = std::make_unique<BA> (p.apvts, ID::padsilent, padsilent);
        learnZone.setButtonText ("Learn zone from keyboard");
        learnZone.onClick = [this] { if (p.rangeLearnStep.load() > 0) p.cancelLearn(); else p.startRangeLearn (-2); refresh(); };
        addAndMakeVisible (learnZone);
        zoneText.setText ("Set this to the same drone zone you use in Canopy Pads (C1-B1 by default). Keys ignores those notes so your piano never plays in the pad octave.", juce::dontSendNotification);
        styleLabel (zoneText, 11.0f, false, col::muted);
        addAndMakeVisible (zoneText);

        fwdL.setText ("Forward to Pads", juce::dontSendNotification);
        styleLabel (fwdL, 12.0f, true, col::muted);
        addAndMakeVisible (fwdL);
        fwd.addItemList ({ "Off", "Pads zone only", "Everything" }, 1);
        addAndMakeVisible (fwd);
        fwdAtt = std::make_unique<CA> (p.apvts, ID::linkfwd, fwd);
        outL.setText ("Link output", juce::dontSendNotification);
        styleLabel (outL, 12.0f, true, col::muted);
        addAndMakeVisible (outL);
        out.onChange = [this] { if (out.getSelectedId() == 1) p.setLinkOutput ({}); else if (out.getSelectedId() > 1) p.setLinkOutput (out.getText()); };
        addAndMakeVisible (out);
        test.setButtonText ("Send test note");
        test.onClick = [this] { p.sendLinkTest(); };
        addAndMakeVisible (test);
        styleLabel (linkText, 11.0f, false, col::muted);
        addAndMakeVisible (linkText);

        bendL.setText ("Pitch bend range", juce::dontSendNotification); styleLabel (bendL, 12.0f, true, col::muted); addAndMakeVisible (bendL);
        bend.setSliderStyle (juce::Slider::LinearHorizontal); bend.setTextBoxStyle (juce::Slider::TextBoxRight, false, 54, 18); bend.setTextValueSuffix (" st"); addAndMakeVisible (bend);
        bendAtt = std::make_unique<SA> (p.apvts, ID::bend, bend);
        tuneL.setText ("Master tune", juce::dontSendNotification); styleLabel (tuneL, 12.0f, true, col::muted); addAndMakeVisible (tuneL);
        tuneS.setSliderStyle (juce::Slider::LinearHorizontal); tuneS.setTextBoxStyle (juce::Slider::TextBoxRight, false, 120, 18); tuneS.setDoubleClickReturnValue (true, 0.0); addAndMakeVisible (tuneS);
        tuneAtt = std::make_unique<SA> (p.apvts, ID::tune, tuneS);
        cacheL.setText ("Sample cache", juce::dontSendNotification); styleLabel (cacheL, 12.0f, true, col::muted); addAndMakeVisible (cacheL);
        cacheS.setSliderStyle (juce::Slider::LinearHorizontal); cacheS.setTextBoxStyle (juce::Slider::TextBoxRight, false, 80, 18); cacheS.setTextValueSuffix (" MB"); addAndMakeVisible (cacheS);
        cacheAtt = std::make_unique<SA> (p.apvts, ID::cache, cacheS);
        threadsL.setText ("Render threads", juce::dontSendNotification); styleLabel (threadsL, 12.0f, true, col::muted); addAndMakeVisible (threadsL);
        threadsS.setSliderStyle (juce::Slider::LinearHorizontal); threadsS.setTextBoxStyle (juce::Slider::TextBoxRight, false, 54, 18); addAndMakeVisible (threadsS);
        threadsAtt = std::make_unique<SA> (p.apvts, ID::threads, threadsS);
        voicesL.setText ("Voices per layer", juce::dontSendNotification); styleLabel (voicesL, 12.0f, true, col::muted); addAndMakeVisible (voicesL);
        voicesS.setSliderStyle (juce::Slider::LinearHorizontal); voicesS.setTextBoxStyle (juce::Slider::TextBoxRight, false, 54, 18); addAndMakeVisible (voicesS);
        voicesAtt = std::make_unique<SA> (p.apvts, ID::voices, voicesS);
        engText.setText ("SoundFonts stream from disk: only the start of each sample lives in RAM, the rest is read just ahead of playback. Sample cache is the most RAM Keys will use for that; "
                         "if the Play tab ever shows dropouts, raise it (or lower it if the rest of your Mac is starving). Render threads spreads voices over CPU cores. "
                         "Master tune shifts every layer (double-click resets to A=440). Standalone latency: Options -> smallest buffer your interface handles cleanly (Mac 64-128 samples; Windows: your interface's ASIO driver).", juce::dontSendNotification);
        styleLabel (engText, 11.0f, false, col::muted);
        addAndMakeVisible (engText);

        for (int a = 0; a < (int) MidiAction::Count; ++a)
        {
            auto* row = new MapRow (p, (MidiAction) a, [this] { refresh(); });
            mapRows.add (row);
            mapHolder.addAndMakeVisible (row);
        }
        mapView.setViewedComponent (&mapHolder, false);
        mapView.setScrollBarsShown (true, false);
        addAndMakeVisible (mapView);
        refresh();
    }

    struct MapRow : public juce::Component
    {
        MapRow (KeysProcessor& proc, MidiAction a, std::function<void()> onChange) : p (proc), action (a)
        {
            name.setText (kActionNames[(int) a], juce::dontSendNotification);
            styleLabel (name, 13.0f, false, col::text);
            addAndMakeVisible (name);
            styleLabel (mapping, 13.0f, true, col::accent);
            addAndMakeVisible (mapping);
            learn.setButtonText ("Learn");
            learn.onClick = [this, onChange] { if (p.learnTarget.load() == (int) action) p.cancelLearn(); else p.startLearn (action); onChange(); };
            addAndMakeVisible (learn);
            clear.setButtonText ("Clear");
            clear.onClick = [this] { p.clearMapping (action); };
            addAndMakeVisible (clear);
        }
        void refresh()
        {
            mapping.setText (p.describeMapping (action), juce::dontSendNotification);
            const bool learning = p.learnTarget.load() == (int) action;
            learn.setButtonText (learning ? "Press a key / pedal..." : "Learn");
            learn.setToggleState (learning, juce::dontSendNotification);
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (0, 2);
            clear.setBounds (r.removeFromRight (60)); r.removeFromRight (6);
            learn.setBounds (r.removeFromRight (150)); r.removeFromRight (10);
            mapping.setBounds (r.removeFromRight (130));
            name.setBounds (r);
        }
        KeysProcessor& p;
        MidiAction action;
        juce::Label name, mapping;
        juce::TextButton learn, clear;
    };

    void refresh()
    {
        for (auto* r : mapRows) r->refresh();
        const int step = p.rangeLearnStep.load();
        const bool mine = p.rangeLearnLayer.load() == -2;
        learnZone.setButtonText (step == 1 && mine ? "Play the LOWEST pad key..." : step == 2 && mine ? "Now the HIGHEST pad key..." : "Learn zone from keyboard");
        learnZone.setToggleState (step > 0 && mine, juce::dontSendNotification);

        const bool standalone = juce::JUCEApplicationBase::isStandaloneApp();
        out.setVisible (standalone); outL.setVisible (standalone); test.setVisible (standalone);
        if (standalone)
        {
            const auto names = p.linkOutputChoices();
            if (names != lastOutputs || out.getNumItems() == 0)
            {
                lastOutputs = names;
                out.clear (juce::dontSendNotification);
               #if JUCE_MAC || JUCE_LINUX
                out.addItem ("Canopy Link (built-in virtual port)", 1);
               #else
                out.addItem ("None", 1);
               #endif
                for (int i = 0; i < names.size(); ++i) out.addItem (names[i], i + 2);
            }
            const auto cur = p.linkUsesVirtualPort() ? juce::String() : p.linkOutputName();
            int sel = 1;
            for (int i = 0; i < names.size(); ++i) if (names[i] == cur && cur.isNotEmpty()) sel = i + 2;
            out.setSelectedId (sel, juce::dontSendNotification);
           #if JUCE_MAC || JUCE_LINUX
            linkText.setText ("Standalone: Keys publishes a virtual MIDI port called \"Canopy Link\". In Canopy Pads, choose it as a MIDI input. "
                              "Pad-zone notes go there, and when the setlist steps Keys sends CC " + juce::String (kLinkNextCC) + " (next) / CC " + juce::String (kLinkPrevCC) + " (prev) - MIDI-learn those in Pads. In MainStage / a DAW both plugins just hear the same keyboard; Keys' MIDI output carries the same messages.", juce::dontSendNotification);
           #else
            linkText.setText ("Standalone on Windows: install the free loopMIDI, create a port, pick it here, and choose the same port as a MIDI input in Canopy Pads. "
                              "Pad-zone notes go there, and when the setlist steps Keys sends CC " + juce::String (kLinkNextCC) + " (next) / CC " + juce::String (kLinkPrevCC) + " (prev) - MIDI-learn those in Pads. In a DAW both plugins just hear the same keyboard; Keys' MIDI output carries the same messages.", juce::dontSendNotification);
           #endif
        }
        else
            linkText.setText ("Inside a host: put Canopy Pads on its own instrument track listening to the same keyboard (it ignores notes outside its drone zone, Keys ignores notes inside it). "
                              "Keys' MIDI output also carries the pad-zone notes and CC " + juce::String (kLinkNextCC) + "/" + juce::String (kLinkPrevCC) + " setlist steps if your DAW can route plugin MIDI out.", juce::dontSendNotification);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (14, 10);
        auto leftCol = r.removeFromLeft (470);
        r.removeFromLeft (16);

        zoneH.setBounds (leftCol.removeFromTop (22));
        auto line = leftCol.removeFromTop (26); padlowL.setBounds (line.removeFromLeft (90)); padlow.setBounds (line);
        line = leftCol.removeFromTop (26); padhighL.setBounds (line.removeFromLeft (90)); padhigh.setBounds (line);
        line = leftCol.removeFromTop (28); learnZone.setBounds (line.removeFromLeft (220)); line.removeFromLeft (8); padsilent.setBounds (line);
        zoneText.setBounds (leftCol.removeFromTop (34));
        leftCol.removeFromTop (10);

        linkH.setBounds (leftCol.removeFromTop (22));
        line = leftCol.removeFromTop (26); fwdL.setBounds (line.removeFromLeft (110)); fwd.setBounds (line.removeFromLeft (200));
        line = leftCol.removeFromTop (28); outL.setBounds (line.removeFromLeft (110)); test.setBounds (line.removeFromRight (120)); line.removeFromRight (6); out.setBounds (line);
        linkText.setBounds (leftCol.removeFromTop (74));
        leftCol.removeFromTop (10);

        engH.setBounds (leftCol.removeFromTop (22));
        line = leftCol.removeFromTop (26); tuneL.setBounds (line.removeFromLeft (110)); tuneS.setBounds (line);
        line = leftCol.removeFromTop (26); bendL.setBounds (line.removeFromLeft (110)); bend.setBounds (line);
        line = leftCol.removeFromTop (26); voicesL.setBounds (line.removeFromLeft (110)); voicesS.setBounds (line);
        line = leftCol.removeFromTop (26); cacheL.setBounds (line.removeFromLeft (110)); cacheS.setBounds (line);
        line = leftCol.removeFromTop (26); threadsL.setBounds (line.removeFromLeft (110)); threadsS.setBounds (line);
        engText.setBounds (leftCol.removeFromTop (84));

        mapH.setBounds (r.removeFromTop (22));
        mapView.setBounds (r);
        const int rowH = 30;
        mapHolder.setSize (r.getWidth() - 10, rowH * mapRows.size());
        for (int i = 0; i < mapRows.size(); ++i) mapRows[i]->setBounds (0, i * rowH, mapHolder.getWidth(), rowH);
    }

    KeysEditor& ed;
    KeysProcessor& p;
    juce::Label zoneH, linkH, mapH, engH, padlowL, padhighL, zoneText, fwdL, outL, linkText, bendL, voicesL, tuneL, cacheL, threadsL, engText;
    juce::Slider padlow, padhigh, bend, voicesS, tuneS, cacheS, threadsS;
    juce::ToggleButton padsilent;
    juce::TextButton learnZone, test;
    juce::ComboBox fwd, out;
    juce::StringArray lastOutputs;
    std::unique_ptr<SA> padlowAtt, padhighAtt, bendAtt, voicesAtt, tuneAtt, cacheAtt, threadsAtt;
    std::unique_ptr<BA> padsilentAtt;
    std::unique_ptr<CA> fwdAtt;
    juce::Viewport mapView;
    juce::Component mapHolder;
    juce::OwnedArray<MapRow> mapRows;
};

// ---------------------------------------------------------------- editor
KeysEditor::KeysEditor (KeysProcessor& p) : AudioProcessorEditor (&p), processor (p)
{
    setLookAndFeel (&lnf);
    play = std::make_unique<PlayTab> (*this);
    layers = std::make_unique<LayersTab> (*this);
    setlist = std::make_unique<SetlistTab> (*this);
    midi = std::make_unique<MidiTab> (*this);
    tabs.addTab ("Play", col::bg, play.get(), false);
    tabs.addTab ("Layers", col::bg, layers.get(), false);
    tabs.addTab ("Setlist", col::bg, setlist.get(), false);
    tabs.addTab ("MIDI & Link", col::bg, midi.get(), false);
    tabs.setTabBarDepth (36);
    addAndMakeVisible (tabs);

    footer.setText ("Canopy Keys " + juce::String (JucePlugin_VersionString) + "  -  Tagbor Audio  -  made by John Carl Tagbor  -  free & open source", juce::dontSendNotification);
    styleLabel (footer, 11.0f, false, col::muted, juce::Justification::centred);
    addAndMakeVisible (footer);

    processor.stateChanged.addChangeListener (this);
    changeListenerCallback (nullptr);
    setSize (1000, 700);
    setWantsKeyboardFocus (true);
    startTimerHz (12);
}

KeysEditor::~KeysEditor()
{
    processor.stateChanged.removeChangeListener (this);
    setLookAndFeel (nullptr);
}

void KeysEditor::paint (juce::Graphics& g) { g.fillAll (col::bg); }

void KeysEditor::resized()
{
    auto r = getLocalBounds();
    footer.setBounds (r.removeFromBottom (20));
    tabs.setBounds (r);
}

void KeysEditor::changeListenerCallback (juce::ChangeBroadcaster*)
{
    play->refresh();
    layers->refresh();
    setlist->refresh();
    midi->refresh();
}

void KeysEditor::timerCallback()
{
    play->tick();
    // Learn buttons change state from the audio thread; keep the labels honest.
    static int slow = 0;
    if (++slow % 6 == 0) { layers->refresh(); midi->refresh(); }
    play->keyboard.highlightLayer = tabs.getCurrentTabIndex() == 1 ? layers->current : -1;
}

// Computer keys: Esc = panic, [ ] = setlist, everything else goes to the on-screen keyboard
// (A W S E D F T G Y H U J = C..B, Z/X octave down/up) so a laptop works with no MIDI keyboard.
bool KeysEditor::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::escapeKey) { processor.uiPanic(); return true; }
    if (k.getTextCharacter() == '[') { processor.prevItem(); return true; }
    if (k.getTextCharacter() == ']') { processor.nextItem(); return true; }
    if (k == juce::KeyPress::spaceKey) { processor.uiAllNotesOff(); return true; }
    return play->keyboard.keyPressed (k);
}

bool KeysEditor::keyStateChanged (bool isKeyDown)
{
    return play->keyboard.keyStateChanged (isKeyDown);
}

bool KeysEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& f : files) if (f.endsWithIgnoreCase (".sf2") || f.endsWithIgnoreCase (".sf3")) return true;
    return false;
}

void KeysEditor::filesDropped (const juce::StringArray& files, int x, int y)
{
    juce::Array<juce::File> sf2;
    for (const auto& f : files) if (f.endsWithIgnoreCase (".sf2") || f.endsWithIgnoreCase (".sf3")) sf2.add (juce::File (f));
    if (sf2.isEmpty()) return;
    // Dropped on a rack row in the Play tab? Put the first file there.
    if (tabs.getCurrentTabIndex() == 0)
    {
        auto local = play->getLocalPoint (this, juce::Point<int> (x, y));
        for (int i = 0; i < play->strips.size(); ++i)
            if (play->strips[i]->getBounds().contains (local))
            {
                processor.loadLayerFile (i, sf2[0]);
                sf2.remove (0);
                break;
            }
    }
    else if (tabs.getCurrentTabIndex() == 1)
    {
        processor.loadLayerFile (layers->current, sf2[0]);
        sf2.remove (0);
    }
    if (! sf2.isEmpty()) processor.loadLayerFiles (sf2);
}

void KeysEditor::chooseSoundFont (int layerIndex)
{
    chooser = std::make_unique<juce::FileChooser> (layerIndex >= 0 ? "Choose a SoundFont for layer " + juce::String (layerIndex + 1) : "Add SoundFonts",
                                                   processor.lastSoundFontFolder(), "*.sf2;*.SF2;*.sf3;*.SF3");
    int mode = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;
    if (layerIndex < 0) mode |= juce::FileBrowserComponent::canSelectMultipleItems;
    chooser->launchAsync (mode, [this, layerIndex] (const juce::FileChooser& fc)
    {
        auto files = fc.getResults();
        if (files.isEmpty()) return;
        if (layerIndex >= 0) processor.loadLayerFile (layerIndex, files[0]);
        else processor.loadLayerFiles (files);
    });
}

void KeysEditor::showLayer (int layerIndex)
{
    layers->selectLayer (layerIndex);
    tabs.setCurrentTabIndex (1);
}
} // namespace canopy
