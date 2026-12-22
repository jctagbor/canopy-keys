// Canopy Keys - chord names, live chord tracking, chord timelines and key detection.
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#include "Chords.h"
#include <algorithm>
#include <cstring>

namespace canopy
{
namespace
{
constexpr int mask (std::initializer_list<int> ivs) { int m = 0; for (int i : ivs) m |= 1 << i; return m; }

struct Template { int notes; const char* name; int cost; bool fifthOptional; };

// cost is in hundredths; +100 for an inversion, +150 for a missing fifth.
const Template kTemplates[] = {
    { mask ({ 0, 4, 7 }), "", 0, false },
    { mask ({ 0, 3, 7 }), "m", 5, false },
    { mask ({ 0, 4, 7, 10 }), "7", 20, true },
    { mask ({ 0, 4, 7, 11 }), "maj7", 20, true },
    { mask ({ 0, 3, 7, 10 }), "m7", 20, true },
    { mask ({ 0, 5, 7 }), "sus4", 30, false },
    { mask ({ 0, 2, 7 }), "sus2", 30, false },
    { mask ({ 0, 3, 6 }), "dim", 30, false },
    { mask ({ 0, 4, 8 }), "aug", 30, false },
    { mask ({ 0, 4, 7, 9 }), "6", 40, false },
    { mask ({ 0, 3, 7, 9 }), "m6", 50, false },
    { mask ({ 0, 3, 6, 9 }), "dim7", 30, false },
    { mask ({ 0, 3, 6, 10 }), "m7b5", 40, false },
    { mask ({ 0, 3, 7, 11 }), "m(maj7)", 45, true },
    { mask ({ 0, 2, 4, 7 }), "add9", 40, true },
    { mask ({ 0, 2, 3, 7 }), "m(add9)", 45, false },
    { mask ({ 0, 4, 5, 7 }), "add4", 50, false },
    { mask ({ 0, 3, 5, 7 }), "m(add4)", 55, false },
    { mask ({ 0, 2, 5, 7 }), "sus2sus4", 55, false },
    { mask ({ 0, 5, 7, 10 }), "7sus4", 40, true },
    { mask ({ 0, 2, 7, 10 }), "7sus2", 60, false },
    { mask ({ 0, 2, 7, 11 }), "maj7sus2", 60, false },
    { mask ({ 0, 4, 8, 10 }), "7#5", 50, false },
    { mask ({ 0, 4, 8, 11 }), "maj7#5", 55, false },
    { mask ({ 0, 4, 6, 10 }), "7b5", 55, false },
    { mask ({ 0, 2, 4, 7, 10 }), "9", 40, true },
    { mask ({ 0, 2, 4, 7, 11 }), "maj9", 45, true },
    { mask ({ 0, 2, 3, 7, 10 }), "m9", 40, true },
    { mask ({ 0, 2, 5, 7, 10 }), "9sus4", 60, true },
    { mask ({ 0, 2, 4, 7, 9 }), "6/9", 50, true },
    { mask ({ 0, 2, 3, 7, 9 }), "m6/9", 60, false },
    { mask ({ 0, 1, 4, 7, 10 }), "7b9", 55, true },
    { mask ({ 0, 3, 4, 7, 10 }), "7#9", 55, true },
    { mask ({ 0, 4, 6, 7, 10 }), "7#11", 60, false },
    { mask ({ 0, 4, 7, 8, 10 }), "7b13", 60, false },
    { mask ({ 0, 4, 6, 7, 11 }), "maj7#11", 60, false },
    { mask ({ 0, 4, 7, 9, 10 }), "13", 60, true },
    { mask ({ 0, 4, 7, 9, 11 }), "maj13", 65, true },
    { mask ({ 0, 3, 5, 7, 10 }), "m11", 55, true },
    { mask ({ 0, 2, 4, 5, 7, 10 }), "11", 65, false },
    { mask ({ 0, 2, 3, 5, 7, 10 }), "m11", 55, true },
    { mask ({ 0, 2, 4, 7, 9, 10 }), "13", 60, true },
    { mask ({ 0, 2, 4, 7, 9, 11 }), "maj13", 65, true },
    { mask ({ 0, 2, 4, 6, 7, 10 }), "9#11", 65, true },
    { mask ({ 0, 2, 4, 6, 7, 11 }), "maj9#11", 65, true },
    { mask ({ 0, 2, 3, 7, 9, 10 }), "m13", 65, true },
    { mask ({ 0, 2, 5, 7, 9, 10 }), "13sus4", 65, true },
};

const char* const kSharp[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
const char* const kFlat[12]  = { "C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B" };
const char* const kMixed[12] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
const char* const kTension[12] = { "", "b9", "9", "#9", "3", "11", "#11", "5", "b13", "13", "b7", "maj7" };

int classes (const NoteSet& n) { int m = 0; for (size_t i = 0; i < 128; ++i) if (n[i]) m |= 1 << (i % 12); return m; }
int rotate (int m, int root) { return ((m >> root) | (m << (12 - root))) & 0xfff; }
int count (int m) { int c = 0; for (; m; m &= m - 1) ++c; return c; }
bool isMinorish (const std::string& q) { return (! q.empty() && q[0] == 'm' && q.compare (0, 3, "maj") != 0) || q.compare (0, 3, "dim") == 0; }

// Cheapest exact reading of a set of pitch classes with this bass.
void search (int pcs, int bass, Chord& best)
{
    for (int root = 0; root < 12; ++root)
    {
        if (! (pcs & (1 << root))) continue;
        const int rel = rotate (pcs, root);
        for (const auto& t : kTemplates)
        {
            int cost = t.cost + (root == bass ? 0 : 100);
            if (rel == t.notes) {}
            else if (t.fifthOptional && rel == (t.notes & ~(1 << 7))) cost += 150;
            else continue;
            if (! best.valid() || cost < best.cost) { best.root = root; best.bass = bass; best.quality = t.name; best.cost = cost; }
        }
    }
}
} // namespace

int pitchCount (const NoteSet& notes) { return count (classes (notes)); }

Chord identifyChord (const NoteSet& notes)
{
    Chord best;
    const int pcs = classes (notes);
    const int n = count (pcs);
    if (n < 2) return best;
    size_t low = 0;
    while (! notes[low]) ++low;
    const int bass = (int) low % 12;

    if (n == 2)
    {
        // Root + fifth (either way up) is a power chord; any other pair is just an interval.
        for (int root = 0; root < 12; ++root)
            if ((pcs & (1 << root)) && rotate (pcs, root) == mask ({ 0, 7 })) { best.root = best.bass = root; best.quality = "5"; }
        return best;
    }

    search (pcs, bass, best);

    // A plain chord over a foreign bass note: C/D, Fmaj7/G...
    const int upper = pcs & ~(1 << bass);
    if (count (upper) >= 3)
        for (int root = 0; root < 12; ++root)
        {
            if (! (upper & (1 << root))) continue;
            const int rel = rotate (upper, root);
            int cost = -1; const char* q = nullptr;
            if (rel == mask ({ 0, 4, 7 }))          { q = "";     cost = 115; }
            else if (rel == mask ({ 0, 3, 7 }))     { q = "m";    cost = 118; }
            else if (rel == mask ({ 0, 4, 7, 11 })) { q = "maj7"; cost = 150; }
            else if (rel == mask ({ 0, 3, 7, 10 })) { q = "m7";   cost = 155; }
            else if (rel == mask ({ 0, 4, 7, 10 })) { q = "7";    cost = 155; }
            if (q != nullptr && (! best.valid() || cost < best.cost)) { best.root = root; best.bass = bass; best.quality = q; best.cost = cost; }
        }
    if (best.valid()) return best;

    // Nothing textbook: the closest chord plus one extra note, e.g. "C7(add b9)".
    for (int root = 0; root < 12; ++root)
    {
        if (! (pcs & (1 << root))) continue;
        const int rel = rotate (pcs, root);
        for (const auto& t : kTemplates)
        {
            const int extra = rel & ~t.notes;
            if ((t.notes & ~rel) != 0 || count (extra) != 1) continue;
            int iv = 0;
            while (! (extra & (1 << iv))) ++iv;
            const int cost = 300 + t.cost + (root == bass ? 0 : 100) - 40 * count (t.notes);
            if (! best.valid() || cost < best.cost)
            {
                best.root = root; best.bass = bass; best.cost = cost;
                best.quality = std::string (t.name) + "(add " + kTension[iv] + ")";
            }
        }
    }
    return best;
}

std::string pitchName (int pc, Spelling s)
{
    pc = ((pc % 12) + 12) % 12;
    return s == Spelling::Sharps ? kSharp[pc] : s == Spelling::Flats ? kFlat[pc] : kMixed[pc];
}

std::string chordName (const Chord& c, Spelling s)
{
    if (! c.valid()) return {};
    std::string root = pitchName (c.root, s);
    if (s == Spelling::Auto && c.root == 8 && isMinorish (c.quality)) root = "G#";   // G#m, not Abm
    std::string out = root + c.quality;
    if (c.bass >= 0 && c.bass != c.root)
    {
        Spelling bs = s;
        if (s == Spelling::Auto)
        {
            // Spell the bass so it belongs to the chord: E/G#, A/C#, but Gm/Bb, C/Bb.
            const int iv = (c.bass - c.root + 12) % 12;
            const bool sharp = root.size() > 1 ? root[1] == '#' : (iv == 2 || iv == 4 || iv == 6 || iv == 7 || iv == 9 || iv == 11);
            bs = sharp ? Spelling::Sharps : Spelling::Flats;
        }
        out += "/" + pitchName (c.bass, bs);
    }
    return out;
}

bool looksLikeChordName (const std::string& s)
{
    if (s == "N.C." || s == "NC") return true;
    size_t i = 0;
    if (s.empty() || s[0] < 'A' || s[0] > 'G') return false;
    ++i;
    if (i < s.size() && (s[i] == '#' || s[i] == 'b')) ++i;
    static const char* const words[] = { "maj", "Maj", "min", "dim", "aug", "sus", "add", "no", "m", "M" };
    while (i < s.size())
    {
        bool ok = false;
        for (auto* w : words)
            if (s.compare (i, std::strlen (w), w) == 0) { i += std::strlen (w); ok = true; break; }
        if (ok) continue;
        if (s[i] == '/' && i + 1 < s.size() && s[i + 1] >= 'A' && s[i + 1] <= 'G')
        {
            i += 2;
            if (i < s.size() && (s[i] == '#' || s[i] == 'b')) ++i;
            return i == s.size();
        }
        if (std::strchr ("0123456789#b()+-/ ", s[i]) == nullptr) return false;
        ++i;
    }
    return true;
}

// ---------------------------------------------------------------- tracker
void ChordTracker::reset()
{
    held.reset(); ringing.reset(); fresh.reset(); loose.reset();
    pedalDown = pending = pendingIsRelease = chordFromHands = chordThisPedal = false;
    gestureStart = -1.0;
    cur = {};
}

void ChordTracker::noteOn (double t, int note)
{
    if (note < 0 || note > 127) return;
    advance (t);
    held.set ((size_t) note);
    if (gestureStart < 0) { gestureStart = t; fresh.reset(); }
    fresh.set ((size_t) note);
    pending = true; pendingIsRelease = false;
    due = t + 0.05;
}

void ChordTracker::noteOff (double t, int note)
{
    if (note < 0 || note > 127 || ! held[(size_t) note]) return;
    advance (t);
    const bool striking = pending && ! pendingIsRelease;
    // Don't lose a very short stab: settle a waiting strike before its own notes come off.
    const bool stab = striking && fresh[(size_t) note];
    if (stab) evaluate();
    held.reset ((size_t) note);
    if (pedalDown) ringing.set ((size_t) note);
    // The previous chord's fingers lifting just after the new one lands (legato) don't restart the wait.
    if (striking && ! stab) { due = std::max (due, t + 0.02); return; }
    pending = true; pendingIsRelease = true;
    due = t + 0.18;
}

void ChordTracker::pedal (double t, bool down)
{
    advance (t);
    if (down == pedalDown) return;
    pedalDown = down;
    ringing.reset();
    chordFromHands = chordThisPedal = false;
}

void ChordTracker::advance (double t)
{
    if (pending && t >= due) evaluate();
}

void ChordTracker::evaluate()
{
    pending = false;
    const double start = gestureStart >= 0 ? gestureStart : due;
    gestureStart = -1.0;

    Chord c;
    const int n = pitchCount (held);
    if (! pendingIsRelease || n >= 3) c = identifyChord (held);
    if (c.valid()) { chordFromHands = true; chordThisPedal = true; }
    else if (! pendingIsRelease && pedalDown && ! chordFromHands && (! chordThisPedal || cur.isPower()))
    {
        // Broken chord under the pedal: read what's ringing together, until it makes a chord.
        c = identifyChord (held | ringing);
        if (c.cost >= 200) c = {};
        if (c.valid()) chordThisPedal = true;
    }
    if (c.valid()) loose.reset();
    else if (! pendingIsRelease) loose = held;
    if (! c.valid() || c == cur) return;
    cur = c;
    if (keepHistory) changes.push_back ({ start, c, pendingIsRelease });
}

// ---------------------------------------------------------------- offline
std::vector<TimedChord> chordTimeline (const std::vector<PlayedEvent>& events, double length, int ignoreLow, int ignoreHigh)
{
    ChordTracker tr;
    tr.keepHistory = true;
    for (const auto& e : events)
    {
        const int type = e.status & 0xf0;
        if ((type == 0x90 || type == 0x80) && e.data1 >= ignoreLow && e.data1 <= ignoreHigh) continue;
        if (type == 0x90 && e.data2 > 0) tr.noteOn (e.time, e.data1);
        else if (type == 0x90 || type == 0x80) tr.noteOff (e.time, e.data1);
        else if (type == 0xb0 && e.data1 == 64) tr.pedal (e.time, e.data2 >= 64);
    }
    tr.advance (1.0e12);

    std::vector<TimedChord> out;
    for (size_t i = 0; i < tr.changes.size(); ++i)
    {
        const auto& ch = tr.changes[i];
        const double end = i + 1 < tr.changes.size() ? tr.changes[i + 1].time : std::max (length, ch.time);
        const double dur = end - ch.time;
        if (! out.empty())
        {
            auto& prev = out.back();
            // Old notes held a little too long: what's left once they lift is the chord that was meant.
            if (ch.fromRelease && ch.time - prev.time < 0.6) { prev.chord = ch.chord; prev.end = end; continue; }
            const bool sameRoot = prev.chord.root == ch.chord.root;
            if (sameRoot && prev.chord.isPower() && prev.end - prev.time < 1.2) { prev.chord = ch.chord; prev.end = end; continue; }   // root+5th, then the rest
            const bool last = i + 1 == tr.changes.size();
            // Passing notes over a held chord (C - Cadd9 - C) and accidental flickers.
            if (! last && ((sameRoot && prev.chord.bass == ch.chord.bass && dur < 0.6) || dur < 0.15)) { prev.end = end; continue; }
            if (prev.chord == ch.chord) { prev.end = end; continue; }
        }
        out.push_back ({ ch.time, end, ch.chord });
    }
    return out;
}

std::vector<MelodyNote> melodyTimeline (const std::vector<PlayedEvent>& events, int ignoreLow, int ignoreHigh)
{
    std::vector<MelodyNote> out;
    NoteSet held;
    for (size_t i = 0; i < events.size();)
    {
        const auto& e = events[i];
        const int type = e.status & 0xf0;
        const bool skip = e.data1 >= ignoreLow && e.data1 <= ignoreHigh;
        if ((type == 0x80 || (type == 0x90 && e.data2 == 0))) { held.reset (e.data1 & 127); ++i; continue; }
        if (type != 0x90 || skip) { ++i; continue; }
        // Everything struck within 60 ms counts as one move of the hand.
        int count = 0, top = -1;
        size_t j = i;
        for (; j < events.size() && events[j].time - e.time < 0.06; ++j)
        {
            const auto& f = events[j];
            const int t = f.status & 0xf0;
            if (t == 0x90 && f.data2 > 0 && ! (f.data1 >= ignoreLow && f.data1 <= ignoreHigh)) { ++count; top = std::max (top, (int) f.data1); held.set (f.data1 & 127); }
            else if (t == 0x80 || t == 0x90) held.reset (f.data1 & 127);
        }
        bool highest = true;
        for (int n = top + 1; n < 128; ++n) highest = highest && ! held[(size_t) n];
        if (count <= 2 && highest) out.push_back ({ e.time, top });
        i = j;
    }
    return out;
}

Key detectKey (const std::vector<TimedChord>& chords)
{
    Key best;
    if (chords.empty()) return best;
    double total = 0.0, bestScore = -1.0e9;
    for (const auto& c : chords) total += std::max (0.1, c.end - c.time);
    //                         I  .  ii .  iii IV .  V  .  vi .  vii     (0 = not in key, 1 = major, 2 = minor/dim)
    static const int maj[12] = { 1, 0, 2, 0, 2, 1, 0, 1, 0, 2, 0, 2 };
    static const int min[12] = { 2, 0, 2, 1, 0, 2, 0, 3, 1, 0, 1, 0 };   // 3 = either (V or v)
    for (int k = 0; k < 24; ++k)
    {
        const int tonic = k % 12;
        const bool minor = k >= 12;
        double score = 0.0;
        for (const auto& c : chords)
        {
            const double w = std::max (0.1, c.end - c.time);
            const int want = (minor ? min : maj)[(c.chord.root - tonic + 12) % 12];
            const bool neutral = c.chord.isPower() || c.chord.quality.find ("sus") != std::string::npos;
            const int q = isMinorish (c.chord.quality) ? 2 : 1;
            score += w * (want == 0 ? -0.6 : neutral || want == 3 || want == q ? 1.0 : 0.1);
            if (c.chord.root == tonic && (neutral || q == (minor ? 2 : 1))) score += 0.35 * w;
        }
        const auto& first = chords.front().chord; const auto& lastc = chords.back().chord;
        const int q = minor ? 2 : 1;
        if (first.root == tonic && (isMinorish (first.quality) ? 2 : 1) == q) score += 0.10 * total;
        if (lastc.root == tonic && (isMinorish (lastc.quality) ? 2 : 1) == q) score += 0.15 * total;
        if (score > bestScore) { bestScore = score; best.tonic = tonic; best.minor = minor; }
    }
    return best;
}

Spelling spellingForKey (const Key& k)
{
    if (k.tonic < 0) return Spelling::Auto;
    const int major = k.minor ? (k.tonic + 3) % 12 : k.tonic;
    switch (major) { case 5: case 10: case 3: case 8: case 1: return Spelling::Flats; case 0: return Spelling::Auto; default: return Spelling::Sharps; }
}

std::string keyName (const Key& k)
{
    if (k.tonic < 0) return {};
    return pitchName (k.tonic, spellingForKey (k)) + (k.minor ? " minor" : " major");
}
} // namespace canopy
