// Canopy Keys - chord naming / tracking / timeline tests (no JUCE).
#include "Chords.h"
#include <algorithm>
#include <cstdio>
#include <initializer_list>
using namespace canopy;
static int failures = 0;
static void eq (const std::string& got, const std::string& want, const std::string& what)
{
    const bool ok = got == want;
    printf ("  %s %-28s %s%s\n", ok ? "ok  " : "FAIL", what.c_str(), got.c_str(), ok ? "" : ("   wanted " + want).c_str());
    if (! ok) ++failures;
}
static std::string name (std::initializer_list<int> n, Spelling s = Spelling::Auto)
{
    NoteSet set; for (int i : n) set.set ((size_t) i);
    return chordName (identifyChord (set), s);
}
static void strike (std::vector<PlayedEvent>& ev, double on, double off, std::initializer_list<int> notes, double roll = 0.01)
{
    double t = on; for (int n : notes) { ev.push_back ({ t, 0x90, (unsigned char) n, 90 }); t += roll; }
    t = off; for (int n : notes) { ev.push_back ({ t, 0x80, (unsigned char) n, 0 }); t += 0.02; }
}
static std::string line (std::vector<PlayedEvent> ev, double len)
{
    std::stable_sort (ev.begin(), ev.end(), [] (auto& a, auto& b) { return a.time < b.time; });
    // A real key has to come up before it can be struck again: move stale note-offs before the re-strike.
    std::vector<PlayedEvent> real; int stale[128] = {}; bool down[128] = {};
    for (auto e : ev)
    {
        const bool note = (e.status & 0xf0) == 0x90 || (e.status & 0xf0) == 0x80;
        if (note && e.status == 0x90) { if (down[e.data1]) { real.push_back ({ e.time - 0.03, 0x80, e.data1, 0 }); ++stale[e.data1]; } down[e.data1] = true; }
        if (note && e.status == 0x80) { if (stale[e.data1] > 0) { --stale[e.data1]; continue; } down[e.data1] = false; }
        real.push_back (e);
    }
    ev = real;
    std::stable_sort (ev.begin(), ev.end(), [] (auto& a, auto& b) { return a.time < b.time; });
    std::string s; for (auto& c : chordTimeline (ev, len, 24, 35)) s += (s.empty() ? "" : " ") + chordName (c.chord, Spelling::Auto);
    return s;
}
int main()
{
    printf ("Names\n");
    eq (name ({ 60, 64, 67 }), "C", "C E G");
    eq (name ({ 48, 60, 64, 67, 72 }), "C", "doubled C");
    eq (name ({ 54, 58, 61, 64 }), "F#7", "F# A# C# E");
    eq (name ({ 54, 58, 61, 64 }, Spelling::Flats), "Gb7", "same, flats");
    eq (name ({ 60, 67 }), "C5", "C G");
    eq (name ({ 55, 60 }), "C5", "G C (fourth)");
    eq (name ({ 60, 64 }), "", "C E is an interval");
    eq (name ({ 60 }), "", "single note");
    eq (name ({ 52, 60, 67 }), "C/E", "E C G");
    eq (name ({ 54, 62, 69 }), "D/F#", "F# D A");
    eq (name ({ 56, 64, 71 }), "E/G#", "G# E B");
    eq (name ({ 58, 67, 74 }), "Gm/Bb", "Bb G D");
    eq (name ({ 57, 60, 64, 67 }), "Am7", "A C E G");
    eq (name ({ 48, 57, 64, 67 }), "C6", "C A E G");
    eq (name ({ 60, 64, 67, 71 }), "Cmaj7", "C E G B");
    eq (name ({ 60, 63, 67 }), "Cm", "C Eb G");
    eq (name ({ 60, 63, 66 }), "Cdim", "C Eb Gb");
    eq (name ({ 60, 64, 68 }), "Caug", "C E G#");
    eq (name ({ 60, 65, 67 }), "Csus4", "C F G");
    eq (name ({ 60, 62, 67 }), "Csus2", "C D G");
    eq (name ({ 60, 63, 66, 69 }), "Cdim7", "C Eb Gb A");
    eq (name ({ 59, 62, 65, 69 }), "Bm7b5", "B D F A");
    eq (name ({ 48, 64, 67, 74 }), "Cadd9", "C E G D");
    eq (name ({ 48, 64, 67, 70, 74 }), "C9", "C E G Bb D");
    eq (name ({ 48, 64, 70 }), "C7", "C E Bb shell");
    eq (name ({ 50, 60, 64, 67 }), "C/D", "D C E G");
    eq (name ({ 48, 58, 62, 65 }), "Bb/C", "C Bb D F");
    eq (name ({ 48, 53, 57, 65 }), "F/C", "C F A");
    eq (name ({ 55, 65, 69, 72, 76 }), "Fmaj9/G", "G F A C E");
    eq (name ({ 56, 59, 63 }), "G#m", "G# B D#");
    eq (name ({ 56, 60, 63 }), "Ab", "Ab C Eb");
    eq (name ({ 43, 53, 57, 62, 72 }), "G9sus4", "G F A D C");
    eq (name ({ 40, 56, 62, 67 }), "E7#9", "Hendrix");
    int unnamed = 0, total = 0;
    for (int m = 1; m < 4096; ++m) { NoteSet s; int n = 0; for (int i = 0; i < 12; ++i) if (m & (1 << i)) { s.set ((size_t) (60 + i)); ++n; } if (n >= 3 && n <= 4) { ++total; if (! identifyChord (s).valid()) ++unnamed; } }
    printf ("  info 3-4 note clusters left unnamed: %d of %d\n", unnamed, total);

    printf ("Chord text\n");
    for (auto* s : { "C", "F#m7b5", "Bb/D", "Gsus4", "C6/9", "Cm(maj7)", "Aadd9/C#" }) eq (looksLikeChordName (s) ? "yes" : "no", "yes", s);
    for (auto* s : { "Chorus", "Bridge", "Ending", "Verse 1", "Coda", "" }) eq (looksLikeChordName (s) ? "yes" : "no", "no", s);

    printf ("Timeline\n");
    std::vector<PlayedEvent> ev;
    strike (ev, 0.0, 1.8, { 48, 60, 64, 67 });
    strike (ev, 2.0, 3.8, { 47, 59, 62, 67 }, 0.03);        // rolled G/B
    strike (ev, 4.0, 5.8, { 45, 57, 60, 64 });
    strike (ev, 6.0, 7.8, { 41, 57, 60, 65 });
    eq (line (ev, 8.0), "C G/B Am F", "four chords");
    { auto k = detectKey (chordTimeline (ev, 8.0)); eq (keyName (k), "C major", "key"); }
    auto mel = ev; strike (mel, 0.8, 1.0, { 74 });          // passing D over the C
    eq (line (mel, 8.0), "C G/B Am F", "passing melody note ignored");
    auto pad = ev; strike (pad, 0.0, 7.9, { 26 });
    eq (line (pad, 8.0), "C G/B Am F", "pads zone ignored");
    std::vector<PlayedEvent> arp;                            // broken chords under the pedal
    auto pedal = [&] (double t, int v) { arp.push_back ({ t, 0xb0, 64, (unsigned char) v }); };
    pedal (0.0, 127); double t = 0.1; for (int n : { 48, 55, 64, 67, 72 }) { strike (arp, t, t + 0.2, { n }); t += 0.25; } pedal (1.9, 0);
    pedal (2.0, 127); t = 2.1; for (int n : { 45, 52, 60, 64, 69 }) { strike (arp, t, t + 0.2, { n }); t += 0.25; } pedal (3.9, 0);
    eq (line (arp, 4.0), "C Am", "arpeggios with pedal");
    std::vector<PlayedEvent> sus; strike (sus, 0.0, 2.0, { 48, 60, 67 });
    sus.push_back ({ 0.005, 0x90, 65, 90 }); sus.push_back ({ 1.0, 0x90, 64, 90 }); sus.push_back ({ 1.02, 0x80, 65, 0 }); sus.push_back ({ 2.0, 0x80, 64, 0 });
    eq (line (sus, 2.2), "Csus4 C", "sus4 resolves");
    std::vector<PlayedEvent> g; strike (g, 0, 2, { 43, 59, 62, 67 }); strike (g, 2, 4, { 42, 57, 62, 66 }); strike (g, 4, 6, { 40, 55, 59, 64 }); strike (g, 6, 8, { 36 + 12, 55, 60, 64 }); strike (g, 8, 10, { 43, 59, 62, 67 });
    eq (line (g, 10), "G D/F# Em C G", "G progression"); eq (keyName (detectKey (chordTimeline (g, 10))), "G major", "key");
    std::vector<PlayedEvent> lg; strike (lg, 0, 2.2, { 43, 59, 62, 67 }); strike (lg, 2, 4.2, { 40, 55, 59, 64 }); strike (lg, 4, 6, { 48, 55, 60, 64 });
    eq (line (lg, 6), "G Em C", "200 ms of overlap between chords");
    std::vector<PlayedEvent> st; strike (st, 0, 0.03, { 48, 60, 64, 67 }, 0.001); strike (st, 1, 1.03, { 53, 60, 65, 69 }, 0.001);
    eq (line (st, 2), "C F", "very short stabs");
    {
        ChordTracker tr; tr.noteOn (0, 60); tr.advance (0.1);
        eq (tr.looseNotes().count() == 1 && ! tr.current().valid() ? "yes" : "no", "yes", "single note is shown");
        tr.noteOn (0.2, 64); tr.advance (0.3); eq (tr.looseNotes().count() == 2 ? "yes" : "no", "yes", "two notes are shown");
        tr.noteOn (0.4, 67); tr.advance (0.5); eq (tr.looseNotes().none() ? chordName (tr.current(), Spelling::Auto) : "", "C", "then the chord takes over");
        for (int n : { 60, 64, 67 }) tr.noteOff (0.6 + n * 0.001, n);
        tr.advance (1.0); eq (tr.looseNotes().none() ? "yes" : "no", "yes", "letting go doesn't flash notes");
        tr.noteOn (1.2, 74); tr.advance (1.3); eq (tr.looseNotes()[74] ? "yes" : "no", "yes", "a melody note after a chord");
    }
    printf ("%s (%d failures)\n", failures ? "FAILED" : "ALL PASSED", failures);
    return failures ? 1 : 0;
}
