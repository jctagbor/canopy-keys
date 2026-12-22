// Canopy Keys - puts sung words and played chords together.
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.
// No JUCE dependency (tested by canopy_chord_test). Text is UTF-8.

#pragma once
#include <string>
#include <vector>

namespace canopy
{
struct SungWord { double start = 0.0, end = 0.0; std::string text; };       // seconds in the recording
struct PlayedChord { double time = 0.0; std::string name; };
struct TimedLine { double start = 0.0, end = 0.0; std::string text; };      // a line of the sheet, chords removed

// Words from a transcriber, tidied: no empty or bracketed noise ("[Music]", "(applause)"), times in order.
std::vector<SungWord> tidyWords (std::vector<SungWord> words);

// Speech models mark roughly when a word is heard, not how long it is held. This uses the loudness of
// the voice (one value every `hop` seconds) to find where phrases really begin and how long words last.
void fitToVoice (std::vector<SungWord>& words, const std::vector<float>& loudness, double hop);

// Lyrics with each chord in [brackets] at the syllable it was played on. A breath starts a new line,
// a long gap a new verse; chords played with no singing stand on their own.
std::string buildLyricSheet (const std::vector<SungWord>& words, const std::vector<PlayedChord>& chords);

// When each line of an (edited) sheet is sung: matches its words to what was heard, so corrected
// spelling, added and removed words keep the rest in time.
std::vector<TimedLine> timeLines (const std::string& sheet, const std::vector<SungWord>& heard);
int lineAt (const std::vector<TimedLine>& lines, double time);              // -1 when nothing is being sung

size_t syllableStart (const std::string& word, double fraction);            // byte offset; used to split words
} // namespace canopy
