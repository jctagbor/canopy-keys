// Canopy Keys - the Songs tab: recordings, chord timeline, words + chords, printing.
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.
// Included by PluginEditor.cpp only (it uses the small helpers defined there).

#pragma once

namespace canopy
{
// The chords of a recording as a scrolling row of blocks. Click = jump there; click again, right-click
// or double-click = change it.
class TimelineStrip : public juce::Component
{
public:
    std::function<void (int)> onPick, onMenu;
    std::function<void (double)> onAddAt;

    void setSong (const Song* s) { song = s; selected = -1; playhead = 0.0; resized(); repaint(); }
    void songChanged() { selected = juce::jmin (selected, song != nullptr ? (int) song->chords.size() - 1 : -1); resized(); repaint(); }
    void setPlayhead (double t, bool follow)
    {
        playhead = t;
        if (song == nullptr) return;
        const int now = song->chordIndexAt (t);
        if (follow && now != selected) { selected = now; if (now >= 0) reveal (now); }
        repaint();
    }
    int selected = -1;

    // Width wanted for all blocks; the owner puts this component in a Viewport.
    int idealWidth() const { return song == nullptr ? 0 : (int) song->chords.size() * blockW + 4; }

    void paint (juce::Graphics& g) override
    {
        if (song == nullptr) return;
        if (song->chords.empty())
        {
            g.setColour (col::muted);
            g.setFont (font (13.0f));
            g.drawText ("No chords were heard in this recording.", getLocalBounds().reduced (8, 0), juce::Justification::centredLeft);
            return;
        }
        const auto clip = g.getClipBounds();
        for (int i = juce::jmax (0, clip.getX() / blockW); i < (int) song->chords.size() && i * blockW < clip.getRight(); ++i)
        {
            auto r = block (i).toFloat().reduced (2.0f);
            g.setColour (i == selected ? col::accent : col::panel2);
            g.fillRoundedRectangle (r, 6.0f);
            if (i == selected && playhead > 0.0)
            {
                const double a = song->chords[(size_t) i].time, b = i + 1 < (int) song->chords.size() ? song->chords[(size_t) i + 1].time : juce::jmax (song->length, a + 0.1);
                g.setColour (col::bg.withAlpha (0.35f));
                g.fillRect (r.removeFromBottom (4.0f).withWidth (r.getWidth() * (float) juce::jlimit (0.0, 1.0, (playhead - a) / (b - a))).reduced (4.0f, 0.0f));
            }
            g.setColour (i == selected ? col::bg : col::text);
            g.setFont (font (17.0f, true));
            g.drawFittedText (song->chords[(size_t) i].name, r.toNearestInt().reduced (4, 0).withTrimmedBottom (12), juce::Justification::centred, 1, 0.5f);
            g.setColour (i == selected ? col::bg.withAlpha (0.7f) : col::muted);
            g.setFont (font (10.5f));
            g.drawText (clockText (song->chords[(size_t) i].time), r.toNearestInt().removeFromBottom (15), juce::Justification::centred);
        }
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (song == nullptr || e.mouseWasDraggedSinceMouseDown()) return;
        const int i = e.x / blockW;
        if (i < 0 || i >= (int) song->chords.size()) return;
        const bool again = i == selected;
        selected = i;
        repaint();
        if (e.mods.isPopupMenu() || again) { if (onMenu) onMenu (i); }
        else if (onPick) onPick (i);
    }

private:
    static constexpr int blockW = 78;
    juce::Rectangle<int> block (int i) const { return { i * blockW + 2, 0, blockW, getHeight() }; }
    void reveal (int i)
    {
        if (auto* v = findParentComponentOfClass<juce::Viewport>())
        {
            const auto b = block (i);
            if (b.getX() < v->getViewPositionX() || b.getRight() > v->getViewPositionX() + v->getViewWidth())
                v->setViewPosition (juce::jmax (0, b.getX() - blockW), 0);
        }
    }
    const Song* song = nullptr;
    double playhead = 0.0;
};

// The printed pages, as they will come out of the printer.
class PagePreview : public juce::Component
{
public:
    void setPages (std::vector<SheetPage> p, PaperSize s) { pages = std::move (p); paper = s; repaint(); }
    int heightFor (int width) const { return (int) std::ceil (pages.size() * (pageH (width) + 10.0f)); }
    void paint (juce::Graphics& g) override
    {
        const float scale = pageW (getWidth()) / paper.w;
        const float x = ((float) getWidth() - pageW (getWidth())) / 2.0f;
        float y = 0.0f;
        for (const auto& pg : pages)
        {
            const juce::Rectangle<float> r (x, y, paper.w * scale, paper.h * scale);
            if (g.getClipBounds().toFloat().intersects (r))
            {
                const juce::Graphics::ScopedSaveState ss (g);
                g.setColour (juce::Colours::white);
                g.fillRect (r);
                g.addTransform (juce::AffineTransform::scale (scale).translated (r.getX(), r.getY()));
                drawSheetPage (g, pg);
            }
            y += r.getHeight() + 10.0f;
        }
    }
private:
    static float pageW (int width) { return (float) juce::jmin (width, 820); }
    float pageH (int width) const { return paper.h * pageW (width) / paper.w; }
    std::vector<SheetPage> pages;
    PaperSize paper = kLetter;
};

class SongsTab : public juce::Component, private juce::ListBoxModel, private juce::Timer
{
public:
    SongsTab (KeysEditor& e) : ed (e), p (e.processor)
    {
        list.setModel (this);
        addAndMakeVisible (list);
        auto mk = [this] (juce::TextButton& b, const juce::String& t, const juce::String& tip, std::function<void()> f)
        {
            b.setButtonText (t); b.setTooltip (tip); b.onClick = std::move (f); addAndMakeVisible (b);
        };
        mk (newSong, "+ Write a song", "Start a chord sheet without recording first", [this] { createBlank(); });
        mk (remove, "Delete", "Move this song to the trash", [this] { askDelete(); });
        mk (play, "Play", "Play the recording; the keys and chords light up again", [this] { togglePlay(); });
        mk (view, "See the page", "Switch between writing and the printed page", [this] { setPageView (! pageView); });
        mk (addLive, "+ Chord I'm playing", "Puts the chord showing on the Play tab at the cursor", [this] { insertChordText (p.liveChordName()); });
        mk (addNext, "+ Next chord", "Puts the next chord of the recording at the cursor", [this] { insertNext(); });
        mk (rebuild, "Start over", "Replace the sheet with just the chords from the recording", [this] { askRebuild(); });
        mk (savePdf, "Save PDF...", "Save the chord sheet as a PDF", [this] { exportPdf(); });
        mk (print, "Print...", "Open the chord sheet ready to print", [this] { openForPrinting(); });
        mk (exportAudio, isMobileDevice() ? "Share audio + MIDI" : "Export audio + MIDI...", "The recording as .wav and .mid", [this] { exportRecording(); });

        auto field = [this] (juce::TextEditor& t, const juce::String& hint, juce::String Song::* member)
        {
            t.setTextToShowWhenEmpty (hint, col::muted);
            t.setFont (font (15.0f));
            t.setJustification (juce::Justification::centredLeft);
            t.setSelectAllWhenFocused (true);
            t.onTextChange = [this, &t, member] { song.*member = t.getText(); touched(); };
            t.onReturnKey = [&t] { t.giveAwayKeyboardFocus(); };
            addAndMakeVisible (t);
        };
        field (title, "Song title", &Song::title);
        field (author, "Written by", &Song::author);
        field (key, "Key", &Song::key);

        paper.addItem ("US Letter", 1);
        paper.addItem ("A4", 2);
        paper.setSelectedId ((int) p.uiState().getProperty ("paper", 1), juce::dontSendNotification);
        paper.onChange = [this] { p.uiState().setProperty ("paper", paper.getSelectedId(), nullptr); if (pageView) refreshPages(); };
        addAndMakeVisible (paper);

        pos.setSliderStyle (juce::Slider::LinearHorizontal);
        pos.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        pos.onValueChange = [this] { if (pos.isMouseButtonDown()) seekTo (pos.getValue()); };
        addAndMakeVisible (pos);
        styleLabel (time, 12.0f, false, col::muted, juce::Justification::centredRight);
        addAndMakeVisible (time);

        strip.onPick = [this] (int i) { seekTo (song.chords[(size_t) i].time); };
        strip.onMenu = [this] (int i) { chordMenu (i); };
        stripView.setViewedComponent (&strip, false);
        stripView.setScrollBarsShown (false, true);
        stripView.setScrollBarThickness (7);
        addAndMakeVisible (stripView);

        sheet.setMultiLine (true);
        sheet.setReturnKeyStartsNewLine (true);
        sheet.setFont (font (16.0f));
        sheet.setIndents (10, 8);
        sheet.setTextToShowWhenEmpty ("Type your words here. Put each chord in [brackets] right before the syllable it lands on.", col::muted);
        sheet.onTextChange = [this] { song.sheet = sheet.getText(); song.sheetEdited = true; touched(); };
        addAndMakeVisible (sheet);
        pagesView.setViewedComponent (&pages, false);
        pagesView.setScrollBarsShown (true, false);
        addChildComponent (pagesView);

        styleLabel (empty, 15.0f, false, col::muted, juce::Justification::centred);
        empty.setText ("Your songs live here.\n\nPress Record on the Play tab and play: the chords are written down for you, ready for words and printing. "
                       "Or press \"+ Write a song\" to start from a blank page.", juce::dontSendNotification);
        empty.setMinimumHorizontalScale (1.0f);
        addAndMakeVisible (empty);

        reload ({});
        startTimerHz (30);
    }

    ~SongsTab() override
    {
        stopPlaying();
        saveNow();
    }

    // Shows the library again; selects `folder` (or keeps the current song, or picks the newest).
    void reload (const juce::File& folder)
    {
        saveNow();
        rows.clear();
        for (const auto& f : Song::library())
        {
            Song s;
            if (Song::load (f, s, false)) rows.push_back ({ f, s.title, s.created, s.length });
        }
        list.updateContent();
        const auto want = folder != juce::File() ? folder : song.folder;
        int row = rows.empty() ? -1 : 0;
        for (size_t i = 0; i < rows.size(); ++i) if (rows[i].folder == want) row = (int) i;
        if (row >= 0) { list.selectRow (row); if (rows[(size_t) row].folder != song.folder) openSong (rows[(size_t) row].folder); }
        else openSong ({});
        list.repaint();
    }

    void refresh()
    {
        if (p.lastSong != juce::File() && p.lastSong != lastSeen) { lastSeen = p.lastSong; reload (lastSeen); }
        updateEnablement();
    }

    void setPageView (bool shouldShowPage)
    {
        pageView = shouldShowPage;
        view.setButtonText (pageView ? "Back to writing" : "See the page");
        if (pageView) refreshPages();
        updateEnablement();
        resized();
    }

    int contentHeight (int width, int availH) { return ed.compactLayout() ? layoutCompact (width, availH, false) : 0; }

    void resized() override
    {
        list.setRowHeight (46);
        if (ed.compactLayout()) layoutCompact (getWidth(), getParentHeight() > 0 ? getParentHeight() : getHeight(), true);
        else layoutDesktop();
        sizeStrip();
        if (pageView) pages.setSize (juce::jmax (50, pagesView.getWidth() - pagesView.getScrollBarThickness()), pages.heightFor (pagesView.getWidth() - pagesView.getScrollBarThickness()));
    }

    void paint (juce::Graphics& g) override
    {
        if (! empty.isVisible() && song.hasAudio())
        {
            g.setColour (col::panel);
            g.fillRoundedRectangle (stripView.getBounds().toFloat(), 6.0f);
        }
    }

private:
    struct Row { juce::File folder; juce::String title; juce::int64 created; double length; };

    // ---- list
    int getNumRows() override { return (int) rows.size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool isSelected) override
    {
        if (row < 0 || row >= (int) rows.size()) return;
        const auto& r = rows[(size_t) row];
        if (isSelected) { g.setColour (col::panel2); g.fillRect (0, 0, w, h); g.setColour (col::accent); g.fillRect (0, 0, 4, h); }
        g.setColour (isSelected ? col::accent : col::text);
        g.setFont (font (15.0f, true));
        g.drawText (r.title.trim().isEmpty() ? juce::String ("Untitled") : r.title, 12, 5, w - 18, 20, juce::Justification::centredLeft);
        g.setColour (col::muted);
        g.setFont (font (11.5f));
        g.drawText (juce::Time (r.created).formatted ("%d %b %Y") + (r.length > 0 ? "   " + clockText (r.length) : juce::String ("   words only")), 12, 25, w - 18, 15, juce::Justification::centredLeft);
    }
    void selectedRowsChanged (int row) override
    {
        if (row >= 0 && row < (int) rows.size() && rows[(size_t) row].folder != song.folder) { saveNow(); openSong (rows[(size_t) row].folder); }
    }

    // ---- song
    void openSong (const juce::File& folder)
    {
        stopPlaying();
        song = {};
        if (folder != juce::File()) Song::load (folder, song, true);
        dirty = 0;
        title.setText (song.title, false);
        author.setText (song.author, false);
        key.setText (song.key, false);
        sheet.setText (song.sheet, false);
        pos.setRange (0.0, juce::jmax (0.1, song.length), 0.0);
        pos.setValue (0.0, juce::dontSendNotification);
        strip.setSong (&song);
        showTime (0.0);
        if (pageView) refreshPages();
        updateEnablement();
        if (auto* parent = getParentComponent()) if (auto* host = parent->getParentComponent()) host->resized();
        resized();
        repaint();
    }

    void touched() { dirty = 30; if (pageView) refreshPages(); }

    void saveNow()
    {
        if (dirty == 0 || song.folder == juce::File()) return;
        dirty = 0;
        song.save();
        for (auto& r : rows) if (r.folder == song.folder) r.title = song.title;
        list.repaint();
    }

    void chordsEdited()
    {
        sheet.setText (song.sheet, false);
        strip.songChanged();
        sizeStrip();
        touched();
    }

    void createBlank()
    {
        saveNow();
        const auto now = juce::Time::getCurrentTime();
        Song s;
        s.folder = Song::createFolder (now);
        s.created = now.toMilliseconds();
        s.title = "New song";
        s.sheetEdited = true;
        if (! s.save()) { alert ("Couldn't save in " + Song::libraryFolder().getFullPathName()); return; }
        setPageView (false);
        reload (s.folder);
        title.grabKeyboardFocus();
    }

    void askDelete()
    {
        if (song.folder == juce::File()) return;
        const auto folder = song.folder;
        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Delete song",
                                            "Delete \"" + song.title + "\"" + (song.hasAudio() ? " and its recording?" : "?"), "Delete", "Cancel", nullptr,
                                            juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<SongsTab> (this), folder] (int ok)
        {
            if (ok != 1 || safe == nullptr) return;
            safe->stopPlaying();
            safe->dirty = 0;
            if (! folder.moveToTrash() && isMobileDevice()) folder.deleteRecursively();
            if (safe->song.folder == folder) safe->song = {};
            safe->reload ({});
        }));
    }

    void askRebuild()
    {
        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Start over",
                                            "Replace everything on the sheet with just the chords from the recording? Any words you typed will be lost.", "Replace", "Cancel", nullptr,
                                            juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<SongsTab> (this)] (int ok)
        {
            if (ok == 1 && safe != nullptr) { safe->song.rebuildSheet(); safe->chordsEdited(); }
        }));
    }

    void insertChordText (const juce::String& name)
    {
        if (name.isEmpty()) return;
        sheet.insertTextAtCaret ("[" + name + "]");
        sheet.grabKeyboardFocus();
    }

    // "Next" = the recording's chord number n, where n chords already come before the cursor.
    void insertNext()
    {
        const auto before = sheet.getText().substring (0, sheet.getCaretPosition());
        int n = 0;
        for (int a = before.indexOfChar ('['); a >= 0;)
        {
            const int b = before.indexOfChar (a, ']');
            if (b < 0) break;
            if (looksLikeChordName (before.substring (a + 1, b).trim().toStdString())) ++n;
            a = before.indexOfChar (b, '[');
        }
        if (n < (int) song.chords.size()) insertChordText (song.chords[(size_t) n].name);
    }

    void chordMenu (int i)
    {
        juce::PopupMenu m;
        m.addSectionHeader (song.chords[(size_t) i].name + "  at " + clockText (song.chords[(size_t) i].time));
        juce::Component::SafePointer<SongsTab> safe (this);
        m.addItem ("Rename...", [safe, i]
        {
            if (safe == nullptr) return;
            askForText (safe, "Rename chord", "Chord name", safe->song.chords[(size_t) i].name, [safe, i] (const juce::String& s) { if (safe != nullptr) { safe->song.renameChord (i, s); safe->chordsEdited(); } });
        });
        m.addItem ("Add a chord after this...", [safe, i]
        {
            if (safe == nullptr) return;
            askForText (safe, "Add chord", "Chord name", {}, [safe, i] (const juce::String& s)
            {
                if (safe == nullptr) return;
                const auto& c = safe->song.chords;
                const double a = c[(size_t) i].time, b = i + 1 < (int) c.size() ? c[(size_t) i + 1].time : safe->song.length;
                safe->song.insertChord ((a + b) / 2.0, s);
                safe->chordsEdited();
            });
        });
        m.addItem ("Remove", [safe, i] { if (safe != nullptr) { safe->song.removeChord (i); safe->chordsEdited(); } });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&strip).withMousePosition());
    }

    // ---- playback
    void togglePlay()
    {
        if (p.recorder.isPlaying()) { stopPlaying(); return; }
        const double from = pos.getValue() > song.length - 0.2 ? 0.0 : pos.getValue();
        if (! p.recorder.play (song.audioFile(), from)) { alert ("This recording can't be opened."); return; }
        playingHere = true;
        play.setButtonText ("Stop");
    }
    void stopPlaying()
    {
        if (playingHere) p.recorder.stopPlayback();
        playingHere = false;
        p.replayNotes.reset();
        p.replayChord = {};
        play.setButtonText ("Play");
    }
    void seekTo (double t)
    {
        if (playingHere) p.recorder.seek (t);
        pos.setValue (t, juce::dontSendNotification);
        strip.setPlayhead (t, true);
        showTime (t);
    }
    void showTime (double t) { time.setText (clockText (t) + " / " + clockText (song.length), juce::dontSendNotification); }

    void timerCallback() override
    {
        if (playingHere)
        {
            if (! p.recorder.isPlaying() || p.recorder.playbackFinished()) { stopPlaying(); seekTo (0.0); }
            else
            {
                const double t = p.recorder.position();
                if (! pos.isMouseButtonDown()) pos.setValue (t, juce::dontSendNotification);
                strip.setPlayhead (t, true);
                showTime (t);
                p.replayNotes = song.notesAt (t);
                const int i = song.chordIndexAt (t);
                p.replayChord = i >= 0 ? song.chords[(size_t) i].name : juce::String();
            }
        }
        if (dirty > 0 && --dirty == 0) { dirty = 1; saveNow(); }
        const auto live = p.liveChordName();
        if (live != lastLive) { lastLive = live; addLive.setButtonText (live.isEmpty() ? "+ Chord I'm playing" : "+ Playing: " + live); addLive.setEnabled (live.isNotEmpty()); }
    }

    // ---- output
    PaperSize paperSize() const { return paper.getSelectedId() == 2 ? kA4 : kLetter; }
    std::vector<SheetPage> buildPages() const { return layoutSheet (song.title, song.author, song.key, song.sheet, paperSize()); }
    void refreshPages()
    {
        pages.setPages (buildPages(), paperSize());
        const int w = juce::jmax (50, pagesView.getWidth() - pagesView.getScrollBarThickness());
        pages.setSize (w, pages.heightFor (w));
    }
    juce::String fileName() const
    {
        const auto n = juce::File::createLegalFileName (song.title.trim());
        return n.isEmpty() ? juce::String ("Canopy Keys song") : n;
    }
    void alert (const juce::String& text) { juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Songs", text); }

    void exportPdf()
    {
        saveNow();
        chooser = std::make_unique<juce::FileChooser> ("Save chord sheet", juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (fileName() + ".pdf"), "*.pdf");
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
                              [this] (const juce::FileChooser& fc)
        {
            saveToChosenFile (fc, [this] (const juce::File& f) { if (! writeSheetPdf (f, buildPages(), paperSize(), song.title)) alert ("The PDF could not be saved there."); }, "pdf");
        });
    }

    // Hands the page to the system's own viewer, whose Print command knows every printer.
    void openForPrinting()
    {
        saveNow();
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Canopy Keys print");
        dir.createDirectory();
        const auto f = dir.getChildFile (fileName() + ".pdf");
        if (! writeSheetPdf (f, buildPages(), paperSize(), song.title)) { alert ("The page could not be prepared. Is the disk full?"); return; }
        if (isMobileDevice()) shareBox = juce::ContentSharer::shareFilesScoped ({ juce::URL (f) }, [] (bool, const juce::String&) {}, this);
        else if (! f.startAsProcess()) alert ("No PDF viewer was found. Use Save PDF and open the file yourself.");
    }

    void exportRecording()
    {
        if (isMobileDevice())
        {
            shareBox = juce::ContentSharer::shareFilesScoped ({ juce::URL (song.audioFile()), juce::URL (song.midiFile()) }, [] (bool, const juce::String&) {}, this);
            return;
        }
        chooser = std::make_unique<juce::FileChooser> ("Export audio (the .mid is saved next to it)", juce::File::getSpecialLocation (juce::File::userDesktopDirectory).getChildFile (fileName() + ".wav"), "*.wav");
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
                              [this] (const juce::FileChooser& fc)
        {
            auto f = fc.getResult();
            if (f == juce::File()) return;
            f = f.withFileExtension ("wav");
            const auto mid = f.withFileExtension ("mid");
            const bool ok = song.audioFile().copyFileTo (f) && song.midiFile().copyFileTo (mid.existsAsFile() ? mid.getNonexistentSibling() : mid);
            if (! ok) alert ("The recording could not be copied there.");
        });
    }

    // ---- layout
    void updateEnablement()
    {
        const bool any = song.folder != juce::File(), audio = any && song.hasAudio(), rec = p.recorder.isRecording();
        empty.setVisible (! any);
        for (juce::Component* c : { (juce::Component*) &title, (juce::Component*) &author, (juce::Component*) &key, (juce::Component*) &view, (juce::Component*) &paper,
                                    (juce::Component*) &savePdf, (juce::Component*) &print, (juce::Component*) &remove }) c->setVisible (any);
        for (juce::Component* c : { (juce::Component*) &play, (juce::Component*) &pos, (juce::Component*) &time, (juce::Component*) &stripView, (juce::Component*) &exportAudio }) c->setVisible (audio);
        addLive.setVisible (any && ! pageView);
        addNext.setVisible (audio && ! pageView);
        rebuild.setVisible (audio && ! pageView);
        sheet.setVisible (any && ! pageView);
        pagesView.setVisible (any && pageView);
        play.setEnabled (! rec);
    }

    void sizeStrip()
    {
        strip.setSize (juce::jmax (stripView.getWidth(), strip.idealWidth()), stripView.getHeight() - (strip.idealWidth() > stripView.getWidth() ? stripView.getScrollBarThickness() : 0));
    }

    void layoutDesktop()
    {
        auto r = getLocalBounds().reduced (14, 10);
        auto left = r.removeFromLeft (220);
        r.removeFromLeft (14);
        newSong.setBounds (left.removeFromTop (32)); left.removeFromTop (6);
        remove.setBounds (left.removeFromBottom (28)); left.removeFromBottom (6);
        list.setBounds (left);
        empty.setBounds (r.withSizeKeepingCentre (juce::jmin (460, r.getWidth()), 180));

        auto row = r.removeFromTop (30);
        key.setBounds (row.removeFromRight (110)); row.removeFromRight (6);
        author.setBounds (row.removeFromRight (190)); row.removeFromRight (6);
        title.setBounds (row);
        r.removeFromTop (8);
        if (song.hasAudio())
        {
            row = r.removeFromTop (30);
            play.setBounds (row.removeFromLeft (80)); row.removeFromLeft (8);
            time.setBounds (row.removeFromRight (92));
            pos.setBounds (row);
            r.removeFromTop (4);
            stripView.setBounds (r.removeFromTop (58));
            r.removeFromTop (8);
        }
        row = r.removeFromTop (30);
        view.setBounds (row.removeFromRight (130)); row.removeFromRight (6);
        addLive.setBounds (row.removeFromLeft (170)); row.removeFromLeft (6);
        addNext.setBounds (row.removeFromLeft (120)); row.removeFromLeft (6);
        rebuild.setBounds (row.removeFromLeft (100));
        r.removeFromTop (6);
        row = r.removeFromBottom (32);
        r.removeFromBottom (8);
        print.setBounds (row.removeFromLeft (100)); row.removeFromLeft (6);
        savePdf.setBounds (row.removeFromLeft (110)); row.removeFromLeft (6);
        paper.setBounds (row.removeFromLeft (110)); row.removeFromLeft (6);
        exportAudio.setBounds (row.removeFromRight (190));
        sheet.setBounds (r);
        pagesView.setBounds (r);
    }

    int layoutCompact (int width, int availH, bool apply)
    {
        auto put = [apply] (juce::Component& c, juce::Rectangle<int> b) { if (apply) c.setBounds (b); };
        Rows q { 10, width - 20, 8 };
        const bool any = song.folder != juce::File();
        auto pair = [&] (juce::Component& a, juce::Component& b) { auto r = q.next (40); put (a, r.removeFromLeft ((r.getWidth() - 6) / 2)); r.removeFromLeft (6); put (b, r); };
        if (any) pair (newSong, remove); else put (newSong, q.next (40));
        if (! any)
        {
            put (list, {});
            put (empty, q.next (200));
            return q.y + 8;
        }
        put (list, q.next (juce::jlimit (92, 184, (int) rows.size() * 46)));
        put (title, q.next (38));
        { auto r = q.next (38); put (key, r.removeFromRight (r.getWidth() / 3)); r.removeFromRight (6); put (author, r); }
        if (song.hasAudio())
        {
            auto r = q.next (40);
            put (play, r.removeFromLeft (80)); r.removeFromLeft (6);
            put (time, r.removeFromRight (88));
            put (pos, r);
            put (stripView, q.next (60));
        }
        put (view, q.next (40));
        if (! pageView)
        {
            if (song.hasAudio()) { pair (addLive, addNext); put (rebuild, q.next (36)); }
            else put (addLive, q.next (40));
        }
        const auto area = q.next (juce::jmax (280, availH - 160));
        put (sheet, area);
        put (pagesView, area);
        pair (print, savePdf);
        if (song.hasAudio()) pair (paper, exportAudio); else put (paper, q.next (40));
        return q.y + 8;
    }

    KeysEditor& ed;
    KeysProcessor& p;
    Song song;
    std::vector<Row> rows;
    juce::File lastSeen;
    juce::String lastLive { "?" };
    int dirty = 0;                       // timer ticks until the song is saved, 0 = saved
    bool pageView = false, playingHere = false;
    juce::ListBox list;
    juce::TextButton newSong, remove, play, view, addLive, addNext, rebuild, savePdf, print, exportAudio;
    juce::TextEditor title, author, key, sheet;
    juce::ComboBox paper;
    juce::Slider pos;
    juce::Label time, empty;
    juce::Viewport stripView, pagesView;
    TimelineStrip strip;
    PagePreview pages;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::ScopedMessageBox shareBox;
};
} // namespace canopy
