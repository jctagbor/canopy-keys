// Canopy Keys - songs: a recording (audio + MIDI), its chord timeline and its printable chord sheet.
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#pragma once
#include <JuceHeader.h>
#include "Chords.h"
#include "Lyrics.h"

namespace canopy
{
// One song = one folder: song.json, and for recordings audio.wav + performance.mid.
struct Song
{
    struct ChordAt { double time = 0.0; juce::String name; };

    juce::File folder;
    juce::String title, author, key;
    double length = 0.0;
    juce::int64 created = 0;                 // ms since epoch
    std::vector<ChordAt> chords;             // the timeline, editable
    juce::String sheet;                      // lyrics with [chords] inline
    bool sheetEdited = false;                // false = still the automatic one, follows the timeline
    std::vector<PlayedEvent> events;
    std::vector<MelodyNote> melody;          // single notes of the tune, worked out from events
    std::vector<SungWord> words;             // what was heard in the voice recording

    juce::File audioFile() const { return folder.getChildFile ("audio.wav"); }
    juce::File midiFile() const  { return folder.getChildFile ("performance.mid"); }
    juce::File vocalFile() const { return folder.getChildFile ("vocal.wav"); }
    bool hasVocal() const        { return hasAudio() && vocalFile().existsAsFile(); }
    bool hasAudio() const        { return length > 0.0 && audioFile().existsAsFile(); }

    bool save() const;                       // song.json only
    bool saveMidi() const;
    static bool load (const juce::File& folder, Song& out, bool withEvents);

    // Fills chords / key / sheet from events.
    void analyse (Spelling preferred, int ignoreLow, int ignoreHigh);
    void rebuildSheet();
    void setWords (std::vector<SungWord> heard);   // writes the sheet: words with the chords on their syllables
    void findMelody (int ignoreLow, int ignoreHigh);
    std::vector<TimedLine> sungLines() const { return timeLines (sheet.toStdString(), words); }
    void renameChord (int index, const juce::String& newName);
    void removeChord (int index);
    void insertChord (double time, const juce::String& name);
    int  chordIndexAt (double time) const;   // -1 before the first
    NoteSet notesAt (double time) const;     // keys down at a moment of the recording

    static juce::File libraryFolder();        // where new songs go: Music, or app data if Music can't be written
    static void chooseLibraryFolder (const juce::File&);   // File() = back to the usual place
    static juce::Array<juce::File> libraryFolders();   // everywhere songs may be
    static juce::File createFolder (const juce::Time& when);
    static juce::Array<juce::File> library(); // newest first
};

// ---- The printed page. One layout drives both the on-screen preview and the PDF.
struct SheetText { float x, y, size; bool bold; juce::String text; juce::Colour colour; };   // y = baseline
struct SheetPage { std::vector<SheetText> items; };
struct PaperSize { float w, h; };            // points
inline constexpr PaperSize kLetter { 612.0f, 792.0f }, kA4 { 595.3f, 841.9f };

std::vector<SheetPage> layoutSheet (const juce::String& title, const juce::String& author, const juce::String& key,
                                    const juce::String& sheet, PaperSize paper);
void drawSheetPage (juce::Graphics&, const SheetPage&);
bool writeSheetPdf (const juce::File& dest, const std::vector<SheetPage>& pages, PaperSize paper, const juce::String& title);
} // namespace canopy
