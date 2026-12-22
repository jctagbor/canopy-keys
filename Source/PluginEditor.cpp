// Canopy Keys - SoundFont instrument rack for live keys players
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#include "PluginEditor.h"
#include "Music/AppSettings.h"
#if JucePlugin_Build_Standalone
 #include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>
#endif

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

static juce::String clockText (double secs)
{
    const int s = (int) juce::jmax (0.0, secs);
    return juce::String (s / 60) + ":" + juce::String (s % 60).paddedLeft ('0', 2);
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

// ---------------------------------------------------------------- adaptive layout helpers
// Desktop (the 1000x700 window, tablets in landscape) uses the original layouts. Anything smaller
// - a phone in either orientation, a tablet in portrait - uses "compact" layouts: bigger touch
// targets, stacked rows, and tabs that scroll when they don't fit. "Narrow" = phone portrait.
static bool isMobileDevice()
{
   #if JUCE_ANDROID || JUCE_IOS
    return true;
   #else
    return false;
   #endif
}

// Height a label needs to show all its text word-wrapped at `width`.
static int textHeight (const juce::Label& l, int width)
{
    if (width <= 12 || l.getText().isEmpty()) return 0;
    juce::AttributedString s;
    s.setWordWrap (juce::AttributedString::byWord);
    s.append (l.getText(), l.getFont());
    juce::TextLayout t;
    t.createLayout (s, (float) (width - 12));   // Label's default border is 5 px each side
    return (int) std::ceil (t.getHeight()) + 6;
}

// Long help texts: wrap onto more lines in compact layouts (whose heights come from textHeight)
// instead of being squeezed sideways; desktop layouts keep the default squeeze-to-fit.
static void wrapLabels (bool wrap, std::initializer_list<juce::Label*> labels)
{
    for (auto* l : labels) l->setMinimumHorizontalScale (wrap ? 1.0f : 0.0f);
}

// Touch drags on these adjust the control instead of scrolling the page.
static void keepDragsLocal (juce::Component& c)
{
    for (auto* ch : c.getChildren())
    {
        if (dynamic_cast<juce::Slider*> (ch) != nullptr || dynamic_cast<juce::TextEditor*> (ch) != nullptr
            || dynamic_cast<juce::MidiKeyboardComponent*> (ch) != nullptr)
            ch->setViewportIgnoreDragFlag (true);
        keepDragsLocal (*ch);
    }
}

// Stacks rows top to bottom and keeps track of the height used, so one function can both lay out
// a tab and report how tall it needs to be.
struct Rows
{
    int x, w, y;
    juce::Rectangle<int> next (int h, int gap = 6) { juce::Rectangle<int> r (x, y, w, h); y += h + gap; return r; }
    void gap (int g) { y += g; }
};

// Puts a tab in a vertical scroller. `heightFor (width, visibleHeight)` returns how tall the tab
// wants to be, or 0 for "exactly the visible height" (the desktop layouts).
class ScrollHost : public juce::Component
{
public:
    using HeightFn = std::function<int (int, int)>;
    ScrollHost (juce::Component& c, HeightFn fn) : content (c), heightFor (std::move (fn))
    {
        view.setViewedComponent (&content, false);
        view.setScrollBarsShown (true, false);
        view.setScrollBarThickness (isMobileDevice() ? 6 : 10);
        view.setScrollOnDragMode (juce::Viewport::ScrollOnDragMode::nonHover);
        addAndMakeVisible (view);
        keepDragsLocal (content);
    }
    void resized() override
    {
        view.setBounds (getLocalBounds());
        int w = getWidth();
        int h = heightFor (w, getHeight());
        if (h > getHeight()) { w -= view.getScrollBarThickness(); h = heightFor (w, getHeight()); }
        content.setSize (w, juce::jmax (h, getHeight()));
    }
private:
    juce::Viewport view;
    juce::Component& content;
    HeightFn heightFor;
};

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
        isDown = isDown || proc.replayNotes[(size_t) midiNoteNumber];   // lit by a recording playing back
        MidiKeyboardComponent::drawWhiteNote (midiNoteNumber, g, area, isDown, isOver, lineColour, textColour);
        overlay (midiNoteNumber, g, area);
    }
    void drawBlackNote (int midiNoteNumber, juce::Graphics& g, juce::Rectangle<float> area, bool isDown, bool isOver, juce::Colour noteFillColour) override
    {
        isDown = isDown || proc.replayNotes[(size_t) midiNoteNumber];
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
        const int w = getWidth();
        if (w < 640)
        {
            // Phone portrait: two lines - [# name range M S] / [preset level].
            auto top = r.removeFromTop (r.getHeight() / 2).withTrimmedBottom (2);
            auto bot = r.withTrimmedTop (2);
            number.setBounds (top.removeFromLeft (40)); top.removeFromLeft (6);
            solo.setBounds (top.removeFromRight (40)); top.removeFromRight (4);
            mute.setBounds (top.removeFromRight (40)); top.removeFromRight (6);
            range.setVisible (! status.isVisible());
            if (status.isVisible()) { status.setBounds (top.removeFromRight (top.getWidth() / 2)); top.removeFromRight (4); }
            else { range.setBounds (top.removeFromRight (juce::jmin (104, top.getWidth() / 3))); top.removeFromRight (4); }
            name.setBounds (top);
            level.setBounds (bot.removeFromRight (juce::jmin (170, bot.getWidth() * 2 / 5))); bot.removeFromRight (6);
            preset.setBounds (bot);
            return;
        }
        const bool touch = w < 960;   // compact single line: bigger buttons
        const int bw = touch ? 40 : 28;
        number.setBounds (r.removeFromLeft (touch ? 40 : 30));
        r.removeFromLeft (6);
        name.setBounds (r.removeFromLeft (juce::jlimit (120, 170, w / 6)));
        r.removeFromLeft (6);
        auto right = r;
        solo.setBounds (right.removeFromRight (bw)); right.removeFromRight (4);
        mute.setBounds (right.removeFromRight (bw)); right.removeFromRight (8);
        level.setBounds (right.removeFromRight (juce::jlimit (120, 190, w / 5))); right.removeFromRight (8);
        range.setVisible (w >= 820);
        if (range.isVisible()) { range.setBounds (right.removeFromRight (120)); right.removeFromRight (6); }
        if (status.isVisible()) { status.setBounds (right.removeFromRight (juce::jmin (160, right.getWidth() / 2))); right.removeFromRight (6); }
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

// ---------------------------------------------------------------- chord display + record button
class ChordBar : public juce::Component, private juce::Timer
{
public:
    ChordBar (KeysEditor& e) : ed (e), p (e.processor)
    {
        record.onClick = [this] { if (p.recorder.isRecording()) p.stopRecording(); else p.startRecording(); tick(); };
        record.setTooltip ("Record what you play: audio, notes and chords");
        addAndMakeVisible (record);
        open.setButtonText ("Open song");
        open.setTooltip ("Add words to the recording you just made, or print it");
        open.onClick = [this] { ed.showSongs(); };
        addChildComponent (open);
        spell.setTooltip ("How black keys are named: automatic, sharps or flats");
        spell.onClick = [this] { p.setSpelling ((Spelling) (((int) p.spelling() + 1) % 3)); tick(); };
        addAndMakeVisible (spell);
        mode.setTooltip ("Notes + chords shows every key you play; Chords shows chord names only");
        mode.onClick = [this] { p.setShowNotes (! p.showNotes()); tick(); };
        addAndMakeVisible (mode);
        micButton.setTooltip ("Choose a microphone to record your singing with the keys");
        micButton.onClick = [this] { micMenu(); };
        addChildComponent (micButton);
        micButton.setVisible (! isMobileDevice());
        setMouseClickGrabsKeyboardFocus (false);
        const auto saved = appSettings().getValue ("mic");
        if (saved.isNotEmpty() && ! isMobileDevice() && ! p.mic.isOn() && juce::JUCEApplicationBase::isStandaloneApp())
            juce::Timer::callAfterDelay (1500, [safe = juce::Component::SafePointer<ChordBar> (this), saved] { if (safe != nullptr) safe->p.mic.choose (saved, {}); });
        startTimerHz (30);
        tick();
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (col::panel);
        g.fillRoundedRectangle (r, 8.0f);
        g.setColour (p.recorder.isRecording() ? col::danger : lit ? col::accent : col::line);
        g.drawRoundedRectangle (r, 8.0f, p.recorder.isRecording() || lit ? 2.0f : 1.0f);
        auto area = textArea;
        if (micLevel > 0.0f)
        {
            auto m = micButton.getBounds().toFloat().removeFromBottom (3.0f).translated (0.0f, 4.0f);
            g.setColour (micLevel > 0.95f ? col::danger : col::accent);
            g.fillRoundedRectangle (m.withWidth (m.getWidth() * juce::jlimit (0.02f, 1.0f, std::sqrt (micLevel))), 1.5f);
        }
        if (chord.isEmpty())
        {
            g.setColour (col::muted);
            g.setFont (font (12.5f));
            g.drawFittedText (isMobileDevice() ? "Play and the note or chord shows here."
                                               : "Play and the note or chord shows here.  Drop .sf2 / .sf3 files anywhere on this window.\nGold keys = Canopy Pads zone (silent here, handed to Pads).",
                              area, juce::Justification::centred, 3, 0.8f);
            return;
        }
        const bool withWords = lyric.isNotEmpty();
        const auto words = withWords ? area.removeFromBottom (area.getHeight() * 2 / 5) : juce::Rectangle<int>();
        if (withWords)
        {
            g.setColour (col::gold);
            g.setFont (font (juce::jmin (22.0f, (float) words.getHeight() * 0.8f), true));
            g.drawFittedText (lyric, words, juce::Justification::centred, 1, 0.5f);
        }
        const float big = juce::jmin ((float) area.getHeight() * 0.86f, 64.0f) * (notesOnly ? 0.8f : 1.0f);
        const float w = juce::GlyphArrangement::getStringWidth (font (big, true), chord);
        const float size = w > (float) area.getWidth() ? big * (float) area.getWidth() / w : big;
        g.setColour (lit ? (notesOnly ? col::accent : col::text) : col::muted.withAlpha (0.7f));
        g.setFont (font (size, true));
        g.drawText (chord, area, juce::Justification::centred, false);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (8, 0);
        const bool narrow = getWidth() < 560;
        const int bh = juce::jmin (38, getHeight() - 12);
        const int side = narrow ? 92 : 214;
        auto right = r.removeFromRight (side);
        auto left = r.removeFromLeft (narrow ? 52 : side);
        if (narrow)
        {
            auto two = left.removeFromLeft (48).withSizeKeepingCentre (48, juce::jmin (getHeight() - 8, 68));
            mode.setBounds (two.removeFromTop (two.getHeight() / 2 - 2)); two.removeFromTop (4);
            spell.setBounds (two);
        }
        else
        {
            const int h = juce::jmin (30, bh);
            spell.setBounds (left.removeFromLeft (50).withSizeKeepingCentre (50, h)); left.removeFromLeft (4);
            mode.setBounds (left.removeFromLeft (84).withSizeKeepingCentre (84, h)); left.removeFromLeft (4);
            micButton.setBounds (left.withSizeKeepingCentre (left.getWidth(), h));
        }
        if (narrow)
        {
            auto col = right.withSizeKeepingCentre (side, juce::jmin (getHeight() - 8, open.isVisible() ? 74 : bh));
            if (open.isVisible()) { open.setBounds (col.removeFromBottom (col.getHeight() / 2 - 2)); col.removeFromBottom (4); }
            record.setBounds (col);
        }
        else
        {
            record.setBounds (right.removeFromRight (106).withSizeKeepingCentre (106, bh));
            right.removeFromRight (6);
            open.setBounds (right.withSizeKeepingCentre (right.getWidth(), bh));
        }
        textArea = r.reduced (6, 2);
    }

private:
    void micMenu()
    {
        if (p.recorder.isRecording()) return;
        juce::PopupMenu m;
        m.addSectionHeader ("Record my voice with");
        juce::Component::SafePointer<ChordBar> safe (this);
        auto pick = [safe] (const juce::String& n)
        {
            if (safe == nullptr) return;
            appSettings().setValue ("mic", n);
            safe->p.mic.choose (n, [] (const juce::String& err) { if (err.isNotEmpty()) juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Microphone", err); });
        };
        m.addItem ("No microphone", true, ! p.mic.isOn(), [pick] { pick ({}); });
        for (const auto& n : MicRecorder::inputs()) m.addItem (n, true, p.mic.chosen() == n, [pick, n] { pick (n); });
        m.addSeparator();
        m.addItem ("Tip: wear headphones, so the mic hears you and not the keys", false, false, {});
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&micButton));
    }

    void timerCallback() override { tick(); }
    void tick()
    {
        p.pumpRecorder();
        const juce::String modeText = p.showNotes() ? (getWidth() < 560 ? "Notes" : "Notes") : juce::String ("Chords");
        if (mode.getButtonText() != modeText) mode.setButtonText (modeText);
        const juce::String micText = p.mic.isOn() ? "Mic on" : "Mic off";
        if (micButton.getButtonText() != micText)
        {
            micButton.setButtonText (micText);
            micButton.setColour (juce::TextButton::textColourOffId, p.mic.isOn() ? col::accent : col::muted);
        }
        const float lv = p.mic.isOn() ? juce::jmax (p.mic.level(), micLevel * 0.85f) : 0.0f;
        if (std::abs (lv - micLevel) > 0.004f) { micLevel = lv; repaint (micButton.getBounds().expanded (0, 6)); }
        const auto nowLyric = p.recorder.isPlaying() ? p.replayLyric : juce::String();
        if (nowLyric != lyric) { lyric = nowLyric; repaint(); }
        const bool rec = p.recorder.isRecording(), replay = p.recorder.isPlaying();
        const bool showReplay = replay && p.replayChord.isNotEmpty();
        const auto loose = showReplay ? juce::String() : p.liveNotesName();
        const auto name = showReplay ? p.replayChord : loose.isNotEmpty() ? loose : p.liveChordName();
        const bool nowLit = name.isNotEmpty() && (replay ? p.replayNotes.any() : p.recorder.live.sounding());
        const juce::String recText = rec ? "Stop  " + clockText (p.recorder.recordedSeconds()) : juce::String ("Record");
        if (record.getButtonText() != recText)
        {
            record.setButtonText (recText);
            record.setColour (juce::TextButton::buttonColourId, rec ? col::danger : col::danger.withAlpha (0.45f));
        }
        const bool canOpen = ! rec && p.lastSong != juce::File();
        if (open.isVisible() != canOpen) { open.setVisible (canOpen); resized(); }
        const int s = (int) p.spelling();
        const juce::String st = s == 1 ? "C#" : s == 2 ? "Db" : "# / b";
        if (spell.getButtonText() != st) spell.setButtonText (st);
        if (name != chord || nowLit != lit || rec != wasRec || notesOnly != loose.isNotEmpty()) { notesOnly = loose.isNotEmpty(); chord = name; lit = nowLit; wasRec = rec; repaint(); }
    }

    KeysEditor& ed;
    KeysProcessor& p;
    juce::TextButton record, open, spell, mode, micButton;
    juce::String chord, lyric;
    float micLevel = 0.0f;
    bool lit = false, wasRec = false, notesOnly = false;
    juce::Rectangle<int> textArea;
};

// ---------------------------------------------------------------- PLAY tab
class PlayTab : public juce::Component
{
public:
    PlayTab (KeysEditor& e) : ed (e), p (e.processor), chordBar (e), keyboard (e.processor)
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

        settings.setButtonText ("Audio / MIDI");
        settings.onClick = [this] { ed.showDeviceSettings(); };
        addChildComponent (settings);

        for (int i = 0; i < kLayers; ++i)
        {
            strips.add (new LayerStrip (e, i));
            stripHolder.addAndMakeVisible (strips.getLast());
        }
        stripView.setViewedComponent (&stripHolder, false);
        stripView.setScrollBarsShown (true, false);
        stripView.setScrollBarThickness (isMobileDevice() ? 6 : 10);
        stripView.setScrollOnDragMode (juce::Viewport::ScrollOnDragMode::nonHover);
        addAndMakeVisible (stripView);
        keepDragsLocal (stripHolder);
        addAndMakeVisible (keyboard);
        keyboard.setScrollButtonWidth (28);
        addAndMakeVisible (chordBar);
        fixCrackles.setButtonText ("Crackling? Click for a safer buffer");
        fixCrackles.setColour (juce::TextButton::buttonColourId, col::gold);
        fixCrackles.setColour (juce::TextButton::textColourOffId, col::bg);
        fixCrackles.onClick = [this] { raiseBuffer(); };
        addChildComponent (fixCrackles);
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
        voices.setText (juce::String (p.activeVoices.load()) + " voices  -  " + juce::String (p.rack.renderThreads()) + (p.rack.renderThreads() == 1 ? " core" : " cores") + "  -  load " + juce::String (juce::roundToInt (100.0f * juce::jmin (1.0f, p.audioLoad.load()))) + "%", juce::dontSendNotification);
        watchForCrackles();
        const unsigned misses = KeysProcessor::streamingMisses();
        stream.setText ("Streaming: " + juce::String (KeysProcessor::streamingResidentBytes() / 1048576) + " MB in RAM of " + juce::String (KeysProcessor::streamingBudgetBytes() / 1048576) + " MB cache  -  "
                        + (misses == 0 ? juce::String ("no dropouts") : juce::String (misses) + " dropout" + (misses == 1 ? "" : "s")), juce::dontSendNotification);
        stream.setColour (juce::Label::textColourId, misses == 0 ? col::muted : col::danger);
        const auto imp = p.importStatus();
        if (imp.isNotEmpty()) { link.setText (imp, juce::dontSendNotification); link.setColour (juce::Label::textColourId, col::gold); importShown = true; }
        else if (importShown) { importShown = false; link.setColour (juce::Label::textColourId, col::accent); refresh(); }
        if (p.replayNotes != shownReplay) { shownReplay = p.replayNotes; keyboard.repaint(); }
        const float pk = p.outputPeak.load();
        if (std::abs (pk - lastPeak) > 0.01f) { lastPeak = pk; repaint (meter); }
    }

    // Blocks that miss their deadline are heard as crackles. When they keep coming, say so and offer the fix.
    void watchForCrackles()
    {
        const auto now = juce::Time::getMillisecondCounter();
        const int late = p.lateBlocks.load();
        if (now - lateSince > 10000) { lateBase = late; lateSince = now; }
        if (late - lateBase >= 4) { crackleUntil = now + 30000; lateBase = late; }
        const bool show = now < crackleUntil;
        if (show != fixCrackles.isVisible()) { fixCrackles.setVisible (show); voices.setVisible (! show); }
    }

    void raiseBuffer()
    {
        crackleUntil = 0;
       #if JucePlugin_Build_Standalone
        if (auto* holder = juce::JUCEApplicationBase::isStandaloneApp() ? juce::StandalonePluginHolder::getInstance() : nullptr)
        {
            auto setup = holder->deviceManager.getAudioDeviceSetup();
            if (auto* d = holder->deviceManager.getCurrentAudioDevice())
                for (int size : d->getAvailableBufferSizes())
                    if (size > d->getCurrentBufferSizeSamples())
                    {
                        setup.bufferSize = size;
                        const auto err = holder->deviceManager.setAudioDeviceSetup (setup, true);
                        if (err.isNotEmpty()) juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Audio", err);
                        return;
                    }
        }
       #endif
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Crackling",
                                                "The computer can't keep up at this buffer size. Choose a bigger buffer in your audio settings, or lower Voices per layer in the MIDI & Link tab.");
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
        layoutAll();
        fixCrackles.setBounds (voices.getBounds().withTrimmedLeft (juce::jmax (0, voices.getWidth() - 260)));
        fixCrackles.toFront (false);
    }

    void layoutAll()
    {
        const bool compact = ed.compactLayout(), narrow = ed.narrowLayout();
        settings.setVisible (isMobileDevice());
        subtitle.setVisible (! compact);
        for (auto* l : { &latency, &voices, &stream, &link })
            l->setJustificationType (narrow ? juce::Justification::centredLeft : juce::Justification::centredRight);

        if (! compact)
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
            if (settings.isVisible()) { btns.removeFromLeft (6); settings.setBounds (btns.removeFromLeft (100)); }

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
            layoutKeyboard (r.removeFromBottom (74), false);
            r.removeFromBottom (6);
            chordBar.setBounds (r.removeFromBottom (juce::jlimit (60, 84, r.getHeight() / 6)));
            r.removeFromBottom (4);
            layoutStrips (r, juce::jmin (52, r.getHeight() / kLayers));
            return;
        }

        auto r = getLocalBounds().reduced (8, 6);
        if (narrow)
        {
            // Phone portrait.
            auto row = r.removeFromTop (36);
            panic.setBounds (row.removeFromRight (80)); row.removeFromRight (6);
            if (settings.isVisible()) { settings.setBounds (row.removeFromRight (104)); row.removeFromRight (6); }
            title.setBounds (row);
            r.removeFromTop (6);
            row = r.removeFromTop (40);
            allOff.setBounds (row.removeFromRight (104)); row.removeFromRight (6);
            add.setBounds (row);
            r.removeFromTop (4);
            auto knobs = r.removeFromTop (88);
            const int kw = knobs.getWidth() / 3;
            master.setBounds (knobs.removeFromLeft (kw)); reverb.setBounds (knobs.removeFromLeft (kw)); chorus.setBounds (knobs);
            link.setBounds (r.removeFromTop (16));
            latency.setBounds (r.removeFromTop (16));
            voices.setBounds (r.removeFromTop (16));
            stream.setBounds (r.removeFromTop (16));
            meter = r.removeFromTop (12).withTrimmedTop (4).reduced (5, 0);
            r.removeFromTop (4);
            layoutKeyboard (r.removeFromBottom (juce::jlimit (96, 140, r.getHeight() / 5)), isMobileDevice());
        }
        else
        {
            // Phone landscape / tablet portrait: one header band.
            auto top = r.removeFromTop (84);
            auto left = top.removeFromLeft (juce::jmin (420, top.getWidth() / 2));
            title.setBounds (left.removeFromTop (30));
            auto btns = left.removeFromTop (40).withTrimmedTop (4);
            const int n = settings.isVisible() ? 4 : 3;
            const int bw = (btns.getWidth() - 6 * (n - 1)) / n;
            add.setBounds (btns.removeFromLeft (bw)); btns.removeFromLeft (6);
            allOff.setBounds (btns.removeFromLeft (bw)); btns.removeFromLeft (6);
            panic.setBounds (btns.removeFromLeft (bw));
            if (settings.isVisible()) { btns.removeFromLeft (6); settings.setBounds (btns); }
            auto knobs = top.removeFromLeft (juce::jmin (230, top.getWidth() / 2)).withTrimmedLeft (8);
            const int kw = knobs.getWidth() / 3;
            master.setBounds (knobs.removeFromLeft (kw)); reverb.setBounds (knobs.removeFromLeft (kw)); chorus.setBounds (knobs);
            link.setBounds (top.removeFromTop (16));
            latency.setBounds (top.removeFromTop (16));
            voices.setBounds (top.removeFromTop (16));
            stream.setBounds (top.removeFromTop (16));
            meter = top.removeFromTop (12).withTrimmedTop (3).withTrimmedLeft (60);
            r.removeFromTop (4);
            layoutKeyboard (r.removeFromBottom (r.getHeight() < 360 ? 84 : 104), isMobileDevice());
        }
        r.removeFromBottom (4);
        chordBar.setBounds (r.removeFromBottom (narrow ? 82 : r.getHeight() < 260 ? 48 : 64));
        r.removeFromBottom (4);
        layoutStrips (r, narrow ? 78 : 48);
    }

    // Rack rows live in their own scroller: on a phone they scroll, on desktop they just fit.
    void layoutStrips (juce::Rectangle<int> area, int rowH)
    {
        stripView.setBounds (area);
        const int total = rowH * kLayers;
        const int w = area.getWidth() - (total > area.getHeight() ? stripView.getScrollBarThickness() : 0);
        stripHolder.setSize (w, juce::jmax (total, area.getHeight()));
        for (int i = 0; i < strips.size(); ++i) strips[i]->setBounds (juce::Rectangle<int> (0, i * rowH, w, rowH).reduced (0, 1));
    }

    // Desktop shows all 88 keys. On a touch screen keys must stay finger-sized, so the keyboard
    // scrolls (arrows at the ends) and starts at C3.
    void layoutKeyboard (juce::Rectangle<int> area, bool touchSized)
    {
        keyboard.setBounds (area);
        const float fit = (float) area.getWidth() / 52.0f;   // 88 keys = 52 white keys
        const float kw = touchSized ? juce::jmax (fit, 34.0f) : fit;
        const bool scrolls = kw > fit + 0.5f;
        keyboard.setScrollButtonsVisible (scrolls);
        keyboard.setKeyWidth (kw);
        if (scrolls && ! keyboardPlaced) { keyboard.setLowestVisibleKey (48); keyboardPlaced = true; }
        if (! scrolls) { keyboard.setLowestVisibleKey (21); keyboardPlaced = false; }
    }

    KeysEditor& ed;
    KeysProcessor& p;
    juce::Label title, subtitle, latency, voices, stream, link;
    juce::TextButton add, allOff, panic, settings;
    Knob master { "MASTER" }, reverb { "REVERB" }, chorus { "CHORUS" };
    std::unique_ptr<SA> masterAtt, reverbAtt, chorusAtt;
    juce::OwnedArray<LayerStrip> strips;
    juce::Viewport stripView;
    juce::Component stripHolder;
    ChordBar chordBar;
    ZoneKeyboard keyboard;
    NoteSet shownReplay;
    juce::TextButton fixCrackles;
    juce::uint32 lateSince = 0, crackleUntil = 0;
    int lateBase = 0;
    bool keyboardPlaced = false;
    bool importShown = false;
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

    // Phone / tablet-portrait layout. Returns the height used (also when not applying bounds).
    int layoutCompact (int width, bool apply)
    {
        const bool narrow = ed.narrowLayout();
        auto put = [apply] (juce::Component& c, juce::Rectangle<int> b) { if (apply) c.setBounds (b); };
        Rows rows { 10, width - 20, 8 };
        {
            auto row = rows.next (40);
            const int bw = row.getWidth() / kLayers;
            for (int i = 0; i < kLayers; ++i) put (*pick[i], (i == kLayers - 1 ? row : row.removeFromLeft (bw)).reduced (2, 0));
        }
        rows.gap (2);
        put (heading, rows.next (26, 0));
        put (info, rows.next (textHeight (info, rows.w), 4));
        if (narrow)
        {
            auto row = rows.next (40);
            put (clear, row.removeFromRight (84)); row.removeFromRight (6);
            put (load, row);
            put (presetFilter, rows.next (36));
            put (preset, rows.next (40));
        }
        else
        {
            auto row = rows.next (40);
            put (load, row.removeFromLeft (150)); row.removeFromLeft (6);
            put (clear, row.removeFromLeft (74)); row.removeFromLeft (10);
            put (presetFilter, row.removeFromLeft (juce::jmin (200, row.getWidth() / 3))); row.removeFromLeft (6);
            put (preset, row);
        }
        rows.gap (4);
        {
            juce::Component* ks[] = { &level, &pan, &transpose, &tune, &velcurve };
            const int perRow = rows.w >= 500 ? 5 : 3;
            const int kw = juce::jmin (110, rows.w / perRow);
            auto row = rows.next (96);
            for (int k = 0; k < 5; ++k)
            {
                if (k == perRow) row = rows.next (96);
                put (*ks[k], row.removeFromLeft (kw));
            }
        }
        const int lw = narrow ? 98 : 110;
        auto grid = [&] (juce::Label& l, juce::Slider& sl) { auto line = rows.next (36, 2); put (l, line.removeFromLeft (lw)); put (sl, line); };
        grid (lokeyL, lokey);
        grid (hikeyL, hikey);
        {
            auto row = rows.next (40);
            if (! narrow) row.removeFromLeft (lw);
            put (fullRange, row.removeFromRight (124)); row.removeFromRight (6);
            put (learnRange, row);
        }
        rows.gap (4);
        grid (lovelL, lovel);
        grid (hivelL, hivel);
        rows.gap (4);
        {
            auto row = rows.next (40);
            put (chanL, row.removeFromLeft (lw));
            if (narrow) { put (chan, row); row = rows.next (40); }
            else { put (chan, row.removeFromLeft (220)); row.removeFromLeft (16); }
            put (sustain, row.removeFromLeft (150));
            put (pbend, row.removeFromLeft (130));
        }
        rows.gap (6);
        put (tip, rows.next (textHeight (tip, rows.w)));
        return rows.y + 8;
    }

    int contentHeight (int width) { return ed.compactLayout() ? layoutCompact (width, false) : 0; }

    void resized() override
    {
        wrapLabels (ed.compactLayout(), { &info, &tip });
        if (ed.compactLayout()) { layoutCompact (getWidth(), true); return; }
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
// File choosers: on Android the system picker returns content:// links, not paths. These turn a
// chooser result into something the processor's File-based load/save can use.
static juce::File chosenFileToRead (const juce::FileChooser& fc)
{
   #if JUCE_ANDROID
    const auto url = fc.getURLResult();
    if (url.isEmpty()) return {};
    if (url.isLocalFile()) return url.getLocalFile();
    auto in = juce::AndroidDocument::fromDocument (url).createInputStream();
    if (in == nullptr) return {};
    auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("canopy-picked.json");
    tmp.deleteFile();
    {
        juce::FileOutputStream os (tmp);
        if (! os.openedOk()) return {};
        os.writeFromInputStream (*in, -1);
    }
    return tmp;
   #else
    return fc.getResult();
   #endif
}

static void saveToChosenFile (const juce::FileChooser& fc, const std::function<void (const juce::File&)>& write, const juce::String& extension = "json")
{
   #if JUCE_ANDROID
    const auto url = fc.getURLResult();
    if (url.isEmpty()) return;
    if (url.isLocalFile()) { write (url.getLocalFile()); return; }
    auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("canopy-save." + extension);
    tmp.deleteFile();
    write (tmp);
    auto out = juce::AndroidDocument::fromDocument (url).createOutputStream();
    juce::FileInputStream in (tmp);
    if (out == nullptr || ! in.openedOk())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Save", "Could not write to the chosen location.");
        return;
    }
    out->writeFromInputStream (in, -1);
    out->flush();
   #else
    const auto f = fc.getResult();
    if (f != juce::File()) write (f.withFileExtension (extension));
   #endif
}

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
                                  [this] (const juce::FileChooser& fc) { saveToChosenFile (fc, [this] (const juce::File& f) { p.saveSetlist (f); }); });
        });
        mk (load, "Load...", [this]
        {
            chooser = std::make_unique<juce::FileChooser> ("Load setlist", juce::File::getSpecialLocation (juce::File::userDocumentsDirectory), "*.json");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
            {
                auto f = chosenFileToRead (fc);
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
                auto f = chosenFileToRead (fc);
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

    // Phone / tablet-portrait layout. The list is sized so the page fits the screen when it can
    // (so only the list scrolls); returns the height used.
    int layoutCompact (int width, int availH, bool apply)
    {
        auto put = [apply] (juce::Component& c, juce::Rectangle<int> b) { if (apply) c.setBounds (b); };
        Rows rows { 10, width - 20, 8 };
        juce::TextButton* order[] = { &go, &prev, &next, &add, &update, &rename, &remove, &up, &down, &save, &load, &importPads };
        const int helpH = textHeight (help, rows.w);
        if (ed.narrowLayout())
        {
            const int bh = 40, gridH = 4 * bh + 3 * 6;
            put (list, rows.next (juce::jmax (160, availH - helpH - gridH - 40), 8));
            for (int rr = 0; rr < 4; ++rr)
            {
                auto row = rows.next (bh);
                const int bw = (row.getWidth() - 12) / 3;
                for (int c = 0; c < 3; ++c)
                {
                    put (*order[rr * 3 + c], c == 2 ? row : row.removeFromLeft (bw));
                    if (c < 2) row.removeFromLeft (6);
                }
            }
        }
        else
        {
            const int bh = 38, gridH = 6 * bh + 5 * 6;
            auto area = rows.next (juce::jmax (gridH, availH - helpH - 32), 8);
            auto right = area.removeFromRight (juce::jmin (270, area.getWidth() / 2));
            area.removeFromRight (10);
            put (list, area);
            for (int rr = 0; rr < 6; ++rr)
            {
                auto row = right.removeFromTop (bh); right.removeFromTop (6);
                const int bw = (row.getWidth() - 6) / 2;
                put (*order[rr * 2], row.removeFromLeft (bw)); row.removeFromLeft (6);
                put (*order[rr * 2 + 1], row);
            }
        }
        put (help, rows.next (helpH));
        return rows.y + 8;
    }

    int contentHeight (int width, int availH) { return ed.compactLayout() ? layoutCompact (width, availH, false) : 0; }

    void resized() override
    {
        list.setRowHeight (ed.compactLayout() ? 44 : 30);
        wrapLabels (ed.compactLayout(), { &help });
        if (ed.compactLayout()) { layoutCompact (getWidth(), getParentHeight() > 0 ? getParentHeight() : getHeight(), true); return; }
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

} // namespace canopy
#include "SongsTab.h"
#include "Studio/StudioTab.h"
namespace canopy
{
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
        section (devH, "AUDIO & MIDI DEVICES");
        audioBtn.setButtonText ("Audio & MIDI settings...");
        audioBtn.onClick = [this] { ed.showDeviceSettings(); };
        btBtn.setButtonText ("Connect Bluetooth MIDI...");
        btBtn.onClick = [this] { ed.showBluetoothMidi(); };
        addAndMakeVisible (audioBtn); addAndMakeVisible (btBtn);
        devText.setText ("USB MIDI keyboards are picked up automatically when you plug them in (use a USB-C OTG adapter or cable). "
                         "Bluetooth MIDI keyboards: tap Connect Bluetooth MIDI, pair it there, and it will appear as an input. "
                         "Audio & MIDI settings sets the output and buffer size - the smallest buffer that plays without crackles gives the lowest latency.", juce::dontSendNotification);
        styleLabel (devText, 11.0f, false, col::muted);
        addAndMakeVisible (devText);
        for (juce::Component* c : { (juce::Component*) &devH, (juce::Component*) &audioBtn, (juce::Component*) &btBtn, (juce::Component*) &devText }) c->setVisible (isMobileDevice());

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
        if (isMobileDevice())
            engText.setText ("SoundFonts stream from storage: only the start of each sample lives in RAM, the rest is read just ahead of playback. Sample cache is the most RAM Keys will use for that; "
                             "if the Play tab ever shows dropouts, raise it. Render threads spreads voices over CPU cores (2 suits most phones). "
                             "Master tune shifts every layer (double-tap resets to A=440).", juce::dontSendNotification);
        else
        engText.setText ("SoundFonts stream from disk: only the start of each sample lives in RAM, the rest is read just ahead of playback. Sample cache is the most RAM Keys will use for that; "
                         "if the Play tab ever shows dropouts, raise it (or lower it if the rest of your Mac is starving). Render threads spreads voices over CPU cores. "
                         "Master tune shifts every layer (double-click resets to A=440). Standalone latency: Options -> smallest buffer your interface handles cleanly (Mac 64-128 samples; Windows: your interface's ASIO driver).", juce::dontSendNotification);
        styleLabel (engText, 11.0f, false, col::muted);
        addAndMakeVisible (engText);

        updateBtn.setButtonText ("Check for updates");
        updateBtn.onClick = [this] { ed.checkForUpdate (true); };
        addAndMakeVisible (updateBtn);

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
            const bool small = getWidth() < 600;
            clear.setBounds (r.removeFromRight (60)); r.removeFromRight (6);
            learn.setBounds (r.removeFromRight (small ? 104 : 150)); r.removeFromRight (small ? 6 : 10);
            mapping.setBounds (r.removeFromRight (small ? 92 : 130));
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
           #elif JUCE_ANDROID
            linkText.setText ("On Android, Canopy Link sends pad-zone notes and setlist steps (CC " + juce::String (kLinkNextCC) + " next / CC " + juce::String (kLinkPrevCC) + " prev) to the MIDI output you pick here - "
                              "for example a USB or Bluetooth MIDI interface feeding a computer running Canopy Pads.", juce::dontSendNotification);
           #else
            linkText.setText ("Standalone on Windows: install the free loopMIDI, create a port, pick it here, and choose the same port as a MIDI input in Canopy Pads. "
                              "Pad-zone notes go there, and when the setlist steps Keys sends CC " + juce::String (kLinkNextCC) + " (next) / CC " + juce::String (kLinkPrevCC) + " (prev) - MIDI-learn those in Pads. In a DAW both plugins just hear the same keyboard; Keys' MIDI output carries the same messages.", juce::dontSendNotification);
           #endif
        }
        else
            linkText.setText ("Inside a host: put Canopy Pads on its own instrument track listening to the same keyboard (it ignores notes outside its drone zone, Keys ignores notes inside it). "
                              "Keys' MIDI output also carries the pad-zone notes and CC " + juce::String (kLinkNextCC) + "/" + juce::String (kLinkPrevCC) + " setlist steps if your DAW can route plugin MIDI out.", juce::dontSendNotification);
    }

    // Phone / tablet-portrait layout: one column (two on wide screens), mappings listed in full.
    int layoutCompact (int width, bool apply)
    {
        auto put = [apply] (juce::Component& c, juce::Rectangle<int> b) { if (apply) c.setBounds (b); };
        const bool twoCol = width >= 900;
        const int colW = twoCol ? (width - 20 - 16) / 2 : width - 20;
        Rows rows { 10, colW, 8 };
        const int lw = 116;
        auto line = [&] (juce::Label& l, juce::Component& c) { auto ln = rows.next (36, 2); put (l, ln.removeFromLeft (lw)); put (c, ln); };
        if (devH.isVisible())
        {
            put (devH, rows.next (22, 4));
            auto ln = rows.next (40);
            const int bw = (ln.getWidth() - 6) / 2;
            put (audioBtn, ln.removeFromLeft (bw)); ln.removeFromLeft (6);
            put (btBtn, ln);
            put (devText, rows.next (textHeight (devText, rows.w), 12));
        }
        put (zoneH, rows.next (22, 4));
        line (padlowL, padlow);
        line (padhighL, padhigh);
        put (learnZone, rows.next (40));
        put (padsilent, rows.next (36, 2));
        put (zoneText, rows.next (textHeight (zoneText, rows.w), 12));

        put (linkH, rows.next (22, 4));
        line (fwdL, fwd);
        if (out.isVisible())
        {
            auto ln = rows.next (40);
            put (outL, ln.removeFromLeft (lw));
            put (test, ln.removeFromRight (juce::jmin (130, ln.getWidth() / 3))); ln.removeFromRight (6);
            put (out, ln);
        }
        put (linkText, rows.next (textHeight (linkText, rows.w), 12));

        put (engH, rows.next (22, 4));
        line (tuneL, tuneS);
        line (bendL, bend);
        line (voicesL, voicesS);
        line (cacheL, cacheS);
        line (threadsL, threadsS);
        put (engText, rows.next (textHeight (engText, rows.w), 12));
        put (updateBtn, rows.next (40));
        const int leftBottom = rows.y;

        if (twoCol) rows = Rows { 10 + colW + 16, colW, 8 };
        put (mapH, rows.next (22, 4));
        const int rowH = 42;
        auto mv = rows.next (rowH * mapRows.size());
        put (mapView, mv);
        if (apply)
        {
            mapHolder.setSize (mv.getWidth(), rowH * mapRows.size());
            for (int i = 0; i < mapRows.size(); ++i) mapRows[i]->setBounds (0, i * rowH, mapHolder.getWidth(), rowH);
        }
        return juce::jmax (leftBottom, rows.y) + 8;
    }

    int contentHeight (int width) { return ed.compactLayout() ? layoutCompact (width, false) : 0; }

    void resized() override
    {
        wrapLabels (ed.compactLayout(), { &zoneText, &linkText, &engText, &devText });
        if (ed.compactLayout()) { layoutCompact (getWidth(), true); return; }
        auto r = getLocalBounds().reduced (14, 10);
        if (devH.isVisible())
        {
            // Tablets in landscape: devices strip across the top.
            auto d = r.removeFromTop (30);
            devH.setBounds (d.removeFromLeft (220));
            audioBtn.setBounds (d.removeFromLeft (200)); d.removeFromLeft (8);
            btBtn.setBounds (d.removeFromLeft (210));
            devText.setBounds ({});
            r.removeFromTop (8);
        }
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

        {
            auto h = leftCol.removeFromTop (26);
            updateBtn.setBounds (h.removeFromRight (160));
            engH.setBounds (h);
        }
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
    juce::Label devH, devText;
    juce::TextButton audioBtn, btBtn, updateBtn;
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
    songs = std::make_unique<SongsTab> (*this);
    if (Camera::supported()) studio = std::make_unique<StudioTab> (*this);
    midi = std::make_unique<MidiTab> (*this);
    layersHost = std::make_unique<ScrollHost> (*layers, [this] (int w, int) { return layers->contentHeight (w); });
    setlistHost = std::make_unique<ScrollHost> (*setlist, [this] (int w, int h) { return setlist->contentHeight (w, h); });
    songsHost = std::make_unique<ScrollHost> (*songs, [this] (int w, int h) { return songs->contentHeight (w, h); });
    midiHost = std::make_unique<ScrollHost> (*midi, [this] (int w, int) { return midi->contentHeight (w); });
    tabs.addTab ("Play", col::bg, play.get(), false);
    tabs.addTab ("Layers", col::bg, layersHost.get(), false);
    tabs.addTab ("Setlist", col::bg, setlistHost.get(), false);
    tabs.addTab ("Songs", col::bg, songsHost.get(), false);
    if (studio != nullptr) tabs.addTab ("Studio", col::bg, studio.get(), false);
    tabs.addTab (isMobileDevice() ? "MIDI & Setup" : "MIDI & Link", col::bg, midiHost.get(), false);
    tabs.setTabBarDepth (36);
    addAndMakeVisible (root);
    root.addAndMakeVisible (tabs);

    footer.setText ("Canopy Keys " + juce::String (JucePlugin_VersionString) + "  -  Tagbor Audio  -  made by John Carl Tagbor  -  free & open source", juce::dontSendNotification);
    styleLabel (footer, 11.0f, false, col::muted, juce::Justification::centred);
    root.addAndMakeVisible (footer);

    // Full screen belongs to the standalone app; inside a DAW the host owns the window (drag its corner instead).
    fullScreen.setButtonText ("Full screen");
    fullScreen.setTooltip ("Fill the whole screen (F11, or Esc to leave)");
    fullScreen.onClick = [this] { toggleFullScreen(); };
    root.addChildComponent (fullScreen);
    fullScreen.setVisible (canGoFullScreen());

    update.setColour (juce::TextButton::buttonColourId, col::gold);
    update.setColour (juce::TextButton::textColourOffId, col::bg);
    update.onClick = [this] { installUpdate(); };
    root.addChildComponent (update);
    // A quiet look once a day, in the app only (never inside a DAW).
    const auto today = juce::Time::getCurrentTime().toISO8601 (false).substring (0, 8);
    if (juce::JUCEApplicationBase::isStandaloneApp() && Updater::platformSuffix().isNotEmpty() && appSettings().getBoolValue ("autoUpdateCheck", true))
        juce::Timer::callAfterDelay (4000, [safe = juce::Component::SafePointer<KeysEditor> (this), today]
        {
            if (safe == nullptr) return;
            if (appSettings().getValue ("updateChecked") != today || appSettings().getValue ("updateSeen").isNotEmpty()) safe->checkForUpdate (false);
        });

    processor.stateChanged.addChangeListener (this);
    changeListenerCallback (nullptr);
    if (isMobileDevice()) setSize (1000, 700);
    else
    {
        // Any size you like, remembered with the session; the first time, 1000 x 760 if the screen has room.
        setResizable (true, ! canGoFullScreen());
        setResizeLimits (760, 560, 8000, 6000);
        int maxW = 8000, maxH = 6000;
        if (const auto* d = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
        {
            maxW = juce::jmax (760, d->userArea.getWidth() - 20);
            maxH = juce::jmax (560, d->userArea.getHeight() - 50);
        }
        const auto ui = processor.uiState();
        setSize (juce::jlimit (760, maxW, (int) ui.getProperty ("width", 1000)), juce::jlimit (560, maxH, (int) ui.getProperty ("height", 760)));
    }
    setWantsKeyboardFocus (true);
    startTimerHz (12);
}

KeysEditor::~KeysEditor()
{
    processor.stateChanged.removeChangeListener (this);
    setLookAndFeel (nullptr);
}

void KeysEditor::paint (juce::Graphics& g) { g.fillAll (col::bg); }

juce::Rectangle<int> KeysEditor::safeArea() const
{
    auto r = getLocalBounds();
   #if JUCE_ANDROID || JUCE_IOS
    // Full-screen on a phone: keep controls out from under the camera cutout, status bar and
    // gesture bar. Works whether or not the window itself already avoids them.
    if (isShowing())
        if (const auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForRect (getScreenBounds()))
        {
            const auto safeScreen = d->safeAreaInsets.subtractedFrom (d->totalArea);
            const auto local = getLocalArea (nullptr, safeScreen).getIntersection (r);
            if (local.getWidth() > 200 && local.getHeight() > 200) r = local;
        }
   #endif
    return r;
}

void KeysEditor::resized()
{
    auto r = safeArea();
    // On a big window or full screen everything grows, so it can be read from the bench.
    const float scale = isMobileDevice() ? 1.0f : juce::jlimit (1.0f, 4.0f, juce::jmin ((float) r.getWidth() / 1000.0f, (float) r.getHeight() / 740.0f));
    root.setTransform (juce::AffineTransform::scale (scale));
    root.setBounds (getLocalBounds().withSize ((int) std::ceil ((float) getWidth() / scale), (int) std::ceil ((float) getHeight() / scale)));
    if (scale > 1.0f) r = root.getLocalBounds();
    contentArea = r;
    const bool compact = compactLayout();
    footer.setVisible (! compact);
    if (! compact) footer.setBounds (r.removeFromBottom (20));
    tabs.setTabBarDepth (compact ? 42 : 36);
    tabs.setBounds (r);
    fullScreen.setVisible (canGoFullScreen() && r.getWidth() >= 740);
    update.setBounds (r.getRight() - (fullScreen.isVisible() ? 118 + 156 : 158), r.getY() + 4, 150, tabs.getTabBarDepth() - 8);
    if (update.getX() < 6 * 108) update.setBounds (juce::Rectangle<int> (r.getWidth(), 28).withPosition (r.getX(), r.getBottom() - 28).reduced (8, 0));
    fullScreen.setBounds (r.getRight() - 118, r.getY() + 4, 108, tabs.getTabBarDepth() - 8);
}

// ---- updates
void KeysEditor::checkForUpdate (bool askedByUser)
{
    if (updater.busy()) return;
    updater.check ([safe = juce::Component::SafePointer<KeysEditor> (this), askedByUser] (bool reached, Release newer)
    {
        if (safe == nullptr) return;
        if (reached)
        {
            appSettings().setValue ("updateChecked", juce::Time::getCurrentTime().toISO8601 (false).substring (0, 8));
            appSettings().setValue ("updateSeen", newer.version);
        }
        safe->available = newer;
        safe->update.setButtonText ("Update to " + newer.version);
        safe->update.setVisible (newer.valid());
        safe->resized();
        if (askedByUser && ! newer.valid())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Updates",
                                                    reached ? "You have the newest version, " + juce::String (JucePlugin_VersionString) + "."
                                                            : juce::String ("GitHub couldn't be reached. Check your internet connection and try again."));
    });
}

void KeysEditor::installUpdate()
{
    if (! available.valid() || updater.busy()) return;
    if (processor.recorder.isRecording())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Update", "Stop the recording first, then update.");
        return;
    }
    // Android downloads and installs apps through the browser; elsewhere fall back to the page if there's no file.
    if (isMobileDevice() || available.url.isEmpty()) { juce::URL (available.url.isNotEmpty() ? available.url : available.page).launchInDefaultBrowser(); return; }
    updater.download (available, [safe = juce::Component::SafePointer<KeysEditor> (this)] (juce::File installer, juce::String error)
    {
        if (safe == nullptr) return;
        safe->update.setButtonText ("Update to " + safe->available.version);
        if (error.isNotEmpty()) { juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Update", error); return; }
        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Ready to update",
                                            "The new version has been downloaded. Canopy Keys will close and the installer will open."
                                          #if JUCE_MAC
                                            " Double-click the package in the window that appears."
                                          #endif
                                            , "Update now", "Later", nullptr,
                                            juce::ModalCallbackFunction::create ([safe, installer] (int ok)
        {
            if (ok != 1 || safe == nullptr) return;
            if (safe->processor.recorder.isRecording()) return;
            if (installer.startAsProcess() && juce::JUCEApplicationBase::isStandaloneApp())
                juce::Timer::callAfterDelay (600, [] { if (auto* app = juce::JUCEApplicationBase::getInstance()) app->systemRequestedQuit(); });
        }));
    });
}

// ---- full screen (standalone, desktop)
bool KeysEditor::canGoFullScreen() const { return ! isMobileDevice() && juce::JUCEApplicationBase::isStandaloneApp(); }

bool KeysEditor::isFullScreen() const
{
    return canGoFullScreen() && juce::Desktop::getInstance().getKioskModeComponent() != nullptr;
}

void KeysEditor::toggleFullScreen()
{
    if (! canGoFullScreen()) return;
    const bool on = ! isFullScreen();
    juce::Desktop::getInstance().setKioskModeComponent (on ? getTopLevelComponent() : nullptr, false);
    fullScreen.setButtonText (on ? "Exit full screen" : "Full screen");
    grabKeyboardFocus();
}

void KeysEditor::parentHierarchyChanged()
{
    // The standalone window comes with minimise and close only; give it maximise too.
    if (canGoFullScreen())
        if (auto* w = findParentComponentOfClass<juce::DocumentWindow>())
            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<juce::DocumentWindow> (w)]
            {
                if (safe != nullptr) safe->setTitleBarButtonsRequired (juce::DocumentWindow::allButtons, false);
            });
}

void KeysEditor::showSongs()
{
    songs->reload (processor.lastSong);
    tabs.setCurrentTabIndex (3);
}

void KeysEditor::showSongPage() { songs->setPageView (true); }
void KeysEditor::showTab (int index) { tabs.setCurrentTabIndex (index); }

void KeysEditor::showDeviceSettings()
{
   #if JucePlugin_Build_Standalone && (JUCE_ANDROID || JUCE_IOS)
    if (auto* holder = juce::StandalonePluginHolder::getInstance())
        holder->showAudioSettingsDialog();
   #endif
}

void KeysEditor::showBluetoothMidi()
{
   #if JUCE_ANDROID || JUCE_IOS
    if (juce::BluetoothMidiDevicePairingDialogue::isAvailable())
        juce::BluetoothMidiDevicePairingDialogue::open();
    else
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Bluetooth MIDI",
                                                "Bluetooth MIDI isn't available on this device (or Bluetooth is switched off).");
   #endif
}

void KeysEditor::changeListenerCallback (juce::ChangeBroadcaster*)
{
    play->refresh();
    layers->refresh();
    setlist->refresh();
    songs->refresh();
    midi->refresh();
}

void KeysEditor::timerCallback()
{
   #if JUCE_ANDROID || JUCE_IOS
    if (safeArea() != contentArea) resized();
   #endif
   #if JucePlugin_Build_Standalone && (JUCE_ANDROID || JUCE_IOS)
    // Phones kill background apps without asking them to quit, so the standalone wrapper's
    // save-on-quit isn't enough: save the rack every few seconds whenever it has changed.
    if (++autosaveTicks >= 48)
    {
        autosaveTicks = 0;
        juce::MemoryBlock mb;
        processor.getStateInformation (mb);
        const int h = mb.toBase64Encoding().hashCode();
        if (h != lastSavedHash)
            if (auto* holder = juce::StandalonePluginHolder::getInstance())
            {
                holder->savePluginState();
                lastSavedHash = h;
            }
    }
   #endif
    play->tick();
    if (update.isVisible() && updater.busy()) update.setButtonText ("Downloading " + juce::String (juce::roundToInt (100.0f * updater.progress())) + "%");
    if (! isMobileDevice() && ! isFullScreen())
    {
        auto* w = findParentComponentOfClass<juce::ResizableWindow>();
        if (w == nullptr || ! w->isFullScreen())   // remember the size it had before maximising
        {
            auto ui = processor.uiState();
            ui.setProperty ("width", getWidth(), nullptr);
            ui.setProperty ("height", getHeight(), nullptr);
        }
    }
    // Learn buttons change state from the audio thread; keep the labels honest.
    static int slow = 0;
    if (++slow % 6 == 0) { layers->refresh(); midi->refresh(); }
    play->keyboard.highlightLayer = tabs.getCurrentTabIndex() == 1 ? layers->current : -1;
}

// Computer keys: Esc = panic (in full screen: leave it), F11 = full screen, [ ] = setlist, everything else goes to the on-screen keyboard
// (A W S E D F T G Y H U J = C..B, Z/X octave down/up) so a laptop works with no MIDI keyboard.
bool KeysEditor::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress (juce::KeyPress::F11Key) || k == juce::KeyPress ('f', juce::ModifierKeys::commandModifier | juce::ModifierKeys::ctrlModifier, 0)) { toggleFullScreen(); return canGoFullScreen(); }
    if (k == juce::KeyPress::escapeKey && isFullScreen()) { toggleFullScreen(); return true; }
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
        const auto screen = localPointToGlobal (juce::Point<int> (x, y));
        for (int i = 0; i < play->strips.size(); ++i)
            if (play->strips[i]->isShowing() && play->strips[i]->getScreenBounds().contains (screen))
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
   #if JUCE_ANDROID
    // Android hands apps content:// links, not file paths, and the streaming engine needs a real
    // file it can seek in. So SoundFonts are imported once into the app's own storage; after that
    // they load instantly from this menu.
    juce::PopupMenu m;
    m.addSectionHeader (layerIndex >= 0 ? "SoundFont for layer " + juce::String (layerIndex + 1) : "Add SoundFonts");
    m.addItem ("Import from phone storage...", [this, layerIndex] { importFromDevice (layerIndex); });
    const auto imported = processor.importedSoundFonts();
    if (! imported.isEmpty())
    {
        m.addSeparator();
        m.addSectionHeader ("Imported");
        for (const auto& f : imported)
        {
            const juce::String label = f.getFileName() + "   (" + juce::File::descriptionOfSizeInBytes (f.getSize()) + ")";
            m.addItem (label, [this, layerIndex, f]
            {
                if (layerIndex >= 0) processor.loadLayerFile (layerIndex, f);
                else processor.loadLayerFiles ({ f });
            });
        }
        juce::PopupMenu del;
        for (const auto& f : imported)
            del.addItem (f.getFileName(), [this, f]
            {
                if (processor.isSoundFontInUse (f))
                {
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "In use",
                                                            f.getFileName() + " is loaded on a layer. Clear that layer first, then delete it.");
                    return;
                }
                juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Delete imported SoundFont",
                                                    "Remove " + f.getFileName() + " from Canopy Keys? (The original on your phone is not touched.)",
                                                    "Delete", "Cancel", nullptr,
                                                    juce::ModalCallbackFunction::create ([this, f] (int ok) { if (ok == 1) { f.deleteFile(); processor.stateChanged.sendChangeMessage(); } }));
            });
        m.addSeparator();
        m.addSubMenu ("Delete an imported SoundFont", del);
    }
    m.showMenuAsync (juce::PopupMenu::Options().withParentComponent (this).withMinimumWidth (juce::jmin (getWidth() - 40, 360)));
    return;
   #endif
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

void KeysEditor::importFromDevice (int layerIndex)
{
    // "*" because Android has no MIME type for .sf2/.sf3; the processor checks the extension.
    chooser = std::make_unique<juce::FileChooser> (layerIndex >= 0 ? "Choose a SoundFont for layer " + juce::String (layerIndex + 1) : "Choose SoundFonts", juce::File(), "*");
    int mode = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;
    if (layerIndex < 0) mode |= juce::FileBrowserComponent::canSelectMultipleItems;
    chooser->launchAsync (mode, [this, layerIndex] (const juce::FileChooser& fc)
    {
        const auto urls = fc.getURLResults();
        if (! urls.isEmpty()) processor.importSoundFonts (urls, layerIndex);
    });
}

void KeysEditor::showLayer (int layerIndex)
{
    layers->selectLayer (layerIndex);
    tabs.setCurrentTabIndex (1);
}
} // namespace canopy
