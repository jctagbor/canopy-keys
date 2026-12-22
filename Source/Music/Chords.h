// Canopy Keys - chord names, live chord tracking, chord timelines and key detection.
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.
// No JUCE dependency (tested by canopy_chord_test).

#pragma once
#include <bitset>
#include <string>
#include <vector>

namespace canopy
{
enum class Spelling { Auto = 0, Sharps, Flats };

struct Chord
{
    int root = -1;              // pitch class, -1 = no chord
    int bass = -1;              // pitch class of the lowest note
    std::string quality;        // "", "m", "7", "maj7", "sus4", "5"...
    int cost = 0;               // how far from a textbook spelling (lower = more certain)

    bool valid() const { return root >= 0; }
    bool isPower() const { return quality == "5"; }
    bool operator== (const Chord& o) const { return root == o.root && bass == o.bass && quality == o.quality; }
    bool operator!= (const Chord& o) const { return ! (*this == o); }
};

using NoteSet = std::bitset<128>;

// Names the notes held. Needs a power chord or at least three different notes; otherwise invalid.
Chord identifyChord (const NoteSet& notes);
std::string chordName (const Chord& c, Spelling s);
std::string pitchName (int pitchClass, Spelling s);
int pitchCount (const NoteSet& notes);          // number of different pitch classes
bool looksLikeChordName (const std::string& s);  // "F#m7/C#" yes, "Chorus" no

// Follows playing over time and settles on chord names: rolled chords are given a moment to
// complete, letting go doesn't flash half-chords, and broken chords under the pedal are gathered.
class ChordTracker
{
public:
    struct Change { double time; Chord chord; bool fromRelease; };
    void noteOn (double t, int note);
    void noteOff (double t, int note);
    void pedal (double t, bool down);
    void advance (double t);                    // call regularly (live) or before each event (offline)
    void reset();
    const Chord& current() const { return cur; }
    bool sounding() const { return held.any() || (pedalDown && ringing.any()); }
    const NoteSet& heldNotes() const { return held; }
    // The last keys struck when they don't make a chord (one note, two notes, a cluster); empty otherwise.
    const NoteSet& looseNotes() const { return loose; }
    std::vector<Change> changes;                // appended to when keepHistory is on
    bool keepHistory = false;

private:
    void evaluate();
    NoteSet loose;
    NoteSet held, ringing, fresh;               // fresh = struck in the gesture being settled
    bool pedalDown = false, pending = false, pendingIsRelease = false;
    bool chordFromHands = false, chordThisPedal = false;
    double due = 0.0, gestureStart = -1.0;
    Chord cur;
};

struct PlayedEvent { double time; unsigned char status, data1, data2; };
struct TimedChord  { double time, end; Chord chord; };

// The chords played in a performance, in order. Notes in [ignoreLow, ignoreHigh] (the Pads zone) are skipped.
std::vector<TimedChord> chordTimeline (const std::vector<PlayedEvent>& events, double length, int ignoreLow = -1, int ignoreHigh = -1);

// The tune: the top line of single notes, without notes that were struck as part of a chord.
struct MelodyNote { double time; int note; };
std::vector<MelodyNote> melodyTimeline (const std::vector<PlayedEvent>& events, int ignoreLow = -1, int ignoreHigh = -1);

struct Key { int tonic = -1; bool minor = false; };
Key detectKey (const std::vector<TimedChord>& chords);
Spelling spellingForKey (const Key& k);
std::string keyName (const Key& k);             // "G major", "E minor"
} // namespace canopy
