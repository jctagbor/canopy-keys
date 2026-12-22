// Canopy Keys - puts sung words and played chords together.
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#include "Lyrics.h"
#include "Chords.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace canopy
{
static bool isCont (char c) { return ((unsigned char) c & 0xc0) == 0x80; }
static std::string trimmed (const std::string& s)
{
    const auto a = s.find_first_not_of (" \t\r\n");
    return a == std::string::npos ? std::string() : s.substr (a, s.find_last_not_of (" \t\r\n") - a + 1);
}
// Letters only, lower case: "You're," and "youre" match.
static std::string bare (const std::string& s)
{
    std::string o;
    for (size_t i = 0; i < s.size(); ++i)
    {
        const char c = s[i];
        if ((unsigned char) c == 0xe2) { i += 2; continue; }   // U+2000-2FFF: curly quotes, dashes, music notes
        if ((unsigned char) c >= 0x80) o += c;
        else if (std::isalnum ((unsigned char) c)) o += (char) std::tolower ((unsigned char) c);
    }
    return o;
}

std::vector<SungWord> tidyWords (std::vector<SungWord> words)
{
    std::vector<SungWord> out;
    char open = 0;
    for (auto w : words)
    {
        w.text = trimmed (w.text);
        if (w.text.empty()) continue;
        // Sound descriptions can span several words: [ Music playing ]
        const bool starts = w.text[0] == '[' || w.text[0] == '(' || w.text[0] == '*';
        if (open == 0 && starts) open = w.text[0] == '[' ? ']' : w.text[0] == '(' ? ')' : '*';
        if (open != 0) { if (w.text.back() == open && (open != '*' || w.text.size() > 1 || ! starts)) open = 0; continue; }
        if (bare (w.text).empty())
        {
            if (w.text != "-" && w.text.size() <= 2 && ! out.empty() && (unsigned char) w.text[0] < 0x80) out.back().text += w.text;   // a stray comma
            continue;
        }
        w.start = std::max (w.start, out.empty() ? 0.0 : out.back().start);
        w.end = std::max (w.end, w.start + 0.02);
        out.push_back (w);
    }
    // Nobody holds a word past the next one.
    for (size_t i = 0; i + 1 < out.size(); ++i) out[i].end = std::max (out[i].start + 0.01, std::min (out[i].end, out[i + 1].start));
    return out;
}

void fitToVoice (std::vector<SungWord>& words, const std::vector<float>& loud, double hop)
{
    if (loud.size() < 10 || words.empty() || hop <= 0.0) return;
    auto sorted = loud;
    std::sort (sorted.begin(), sorted.end());
    const float voice = sorted[sorted.size() * 95 / 100], quiet = voice * 0.1f;   // 20 dB below strong singing
    if (voice <= 0.0f) return;
    auto at = [&] (double t) { return loud[(size_t) std::clamp (t / hop, 0.0, (double) (loud.size() - 1))]; };
    for (size_t i = 0; i < words.size(); ++i)
    {
        auto& w = words[i];
        const double floorT = i == 0 ? 0.0 : words[i - 1].start + 0.05;
        // Walk back to where this sound began; mid-phrase there's no gap to find, so just undo the usual lag.
        double t = w.start;
        while (t > w.start - 0.45 && t > floorT && at (t) >= quiet) t -= hop;
        w.start = at (t) < quiet && t < w.start ? std::min (w.start, t + hop) : std::max (floorT, w.start - 0.06);
    }
    for (size_t i = 0; i < words.size(); ++i)
    {
        auto& w = words[i];
        const double limit = i + 1 < words.size() ? words[i + 1].start : (double) loud.size() * hop;
        double t = std::min (w.start + 0.1, limit), silentSince = -1.0, end = std::min (w.start + 0.1, limit);
        for (; t < limit && t < w.start + 15.0; t += hop)
        {
            if (at (t) >= quiet) { silentSince = -1.0; end = t + hop; }
            else if (silentSince < 0.0) silentSince = t;
            else if (t - silentSince > 0.18) break;   // a consonant dips for less than this
        }
        w.end = std::max (w.start + 0.05, std::min (end, limit));
    }
}

// Where syllables may begin: before a consonant that is followed by a vowel, after an earlier vowel.
size_t syllableStart (const std::string& word, double fraction)
{
    auto vowel = [&] (size_t i) { const char c = (char) std::tolower ((unsigned char) word[i]); return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'y' || (unsigned char) word[i] >= 0xc0; };
    std::vector<size_t> starts { 0 };
    bool seen = false;
    for (size_t i = 0; i + 1 < word.size(); ++i)
    {
        if (isCont (word[i])) continue;
        if (seen && ! vowel (i) && vowel (i + 1) && std::isalpha ((unsigned char) word[i]))
        {
            const bool silentE = i + 2 >= word.size() - (std::isalpha ((unsigned char) word.back()) ? 0u : 1u) && std::tolower ((unsigned char) word[i + 1]) == 'e';
            size_t at = i;
            // Keep pairs that sound as one together: "wor-thy", "bro-ther".
            if (at > 0 && std::tolower ((unsigned char) word[at]) == 'h' && ! vowel (at - 1)) --at;
            if (! silentE && at > starts.back()) starts.push_back (at);
        }
        if (vowel (i)) seen = true;
    }
    const size_t idx = std::min (starts.size() - 1, (size_t) std::max (0.0, std::floor (fraction * (double) starts.size() + 0.25)));
    return starts[idx];
}

std::string buildLyricSheet (const std::vector<SungWord>& words, const std::vector<PlayedChord>& chords)
{
    constexpr double early = 0.6, late = 0.22;   // a chord this close to a word's start belongs to it
    struct Placed { size_t offset; std::string name; };
    std::vector<std::vector<Placed>> on (words.size());
    std::vector<std::vector<std::string>> before (words.size() + 1);   // played on their own, before word i
    for (const auto& c : chords)
    {
        size_t next = 0;
        while (next < words.size() && words[next].start < c.time) ++next;
        if (next > 0)
        {
            const auto& w = words[next - 1];
            const double len = std::max (0.05, w.end - w.start), into = c.time - w.start;
            if (into <= late) { on[next - 1].push_back ({ 0, c.name }); continue; }
            // Still holding the word - unless the next one is about to land.
            if (c.time < w.end && ! (next < words.size() && words[next].start - c.time < 0.2))
            {
                size_t at = syllableStart (w.text, into / len);
                if (at == 0 && into / len > 0.4) at = w.text.size();                                   // changes while the word is held
                if (! on[next - 1].empty() && at <= on[next - 1].back().offset) at = w.text.size();   // a second chord on a held syllable
                on[next - 1].push_back ({ at, c.name });
                continue;
            }
        }
        if (next < words.size() && words[next].start - c.time <= early) on[next].push_back ({ 0, c.name });
        else before[next].push_back (c.name);
    }

    std::string out, line;
    int inLine = 0;
    auto flush = [&] { while (! line.empty() && line.back() == ' ') line.pop_back(); if (! line.empty()) out += line + "\n"; line.clear(); inLine = 0; };
    auto loose = [&] (size_t i, bool ownLine)
    {
        if (before[i].empty()) return;
        if (ownLine) flush();
        for (const auto& n : before[i]) line += "[" + n + "]  ";
        if (ownLine) flush();
    };
    for (size_t i = 0; i < words.size(); ++i)
    {
        const double gap = i == 0 ? 1.0e6 : words[i].start - words[i - 1].end;
        const char last = i == 0 ? ' ' : words[i - 1].text.back();
        const bool sentence = last == '.' || last == '?' || last == '!' || last == ',' || last == ';';
        const bool newVerse = i > 0 && gap > 5.0;
        const bool newLine = i > 0 && (gap > 1.1 || (sentence && (gap > 0.35 || inLine >= 4) && inLine >= 3) || inLine >= 11);
        if (newVerse) { flush(); loose (i, true); out += "\n"; }
        else if (newLine || i == 0) { if (i > 0) loose (i, false); flush(); if (i == 0) { loose (i, true); if (! out.empty()) out += "\n"; } }
        else loose (i, false);

        std::string w = words[i].text;
        for (size_t k = on[i].size(); k-- > 0;) w.insert (std::min (on[i][k].offset, w.size()), "[" + on[i][k].name + "]");
        line += w + " ";
        ++inLine;
    }
    const bool tail = ! words.empty() && before[words.size()].size() > 4;
    if (tail) { flush(); out += "\n"; }
    loose (words.size(), false);
    flush();
    while (! out.empty() && out.back() == '\n') out.pop_back();
    return out;
}

// ---------------------------------------------------------------- timing an edited sheet
std::vector<TimedLine> timeLines (const std::string& sheet, const std::vector<SungWord>& heard)
{
    struct W { std::string b; size_t line; int match = -1; };
    std::vector<std::string> lines;
    std::vector<W> ws;
    for (size_t p = 0; p <= sheet.size();)
    {
        const size_t e = std::min (sheet.find ('\n', p), sheet.size());
        const auto raw = sheet.substr (p, e - p);
        p = e + 1;
        std::string plain;
        for (size_t i = 0; i < raw.size();)
        {
            const size_t c = raw[i] == '[' ? raw.find (']', i) : std::string::npos;
            if (c != std::string::npos) i = c + 1; else plain += raw[i++];
        }
        plain = trimmed (plain);
        if (plain.empty() || (plain.back() == ':' && raw.find ('[') == std::string::npos)) continue;   // chords only, or a heading
        lines.push_back (plain);
        for (size_t a = 0; a < plain.size();)
        {
            const size_t b = std::min (plain.find (' ', a), plain.size());
            const auto w = bare (plain.substr (a, b - a));
            if (! w.empty()) ws.push_back ({ w, lines.size() - 1 });
            a = b + 1;
        }
    }
    if (ws.empty() || heard.empty()) return {};

    // Edit distance between the sheet and what was heard; similar spellings cost less than strangers.
    const size_t n = ws.size(), m = heard.size();
    std::vector<std::string> hb;
    for (const auto& h : heard) hb.push_back (bare (h.text));
    std::vector<float> d ((n + 1) * (m + 1));
    auto at = [&] (size_t i, size_t j) -> float& { return d[i * (m + 1) + j]; };
    auto swap = [&] (size_t i, size_t j) { return ws[i].b == hb[j] ? 0.0f : ws[i].b[0] == (hb[j].empty() ? '\0' : hb[j][0]) ? 0.7f : 1.2f; };
    for (size_t i = 0; i <= n; ++i) at (i, 0) = (float) i;
    for (size_t j = 0; j <= m; ++j) at (0, j) = (float) j;
    for (size_t i = 1; i <= n; ++i)
        for (size_t j = 1; j <= m; ++j)
            at (i, j) = std::min ({ at (i - 1, j) + 1, at (i, j - 1) + 1, at (i - 1, j - 1) + swap (i - 1, j - 1) });
    for (size_t i = n, j = m; i > 0 && j > 0;)
    {
        if (std::abs (at (i, j) - (at (i - 1, j - 1) + swap (i - 1, j - 1))) < 1.0e-4f) { ws[i - 1].match = (int) j - 1; --i; --j; }
        else if (std::abs (at (i, j) - (at (i - 1, j) + 1)) < 1.0e-4f) --i;
        else --j;
    }

    std::vector<TimedLine> out;
    for (const auto& w : ws)
    {
        if (w.match < 0) continue;
        const auto& h = heard[(size_t) w.match];
        if (out.empty() || out.back().text != lines[w.line] || h.start - out.back().end > 8.0) out.push_back ({ h.start, h.end, lines[w.line] });
        else out.back().end = h.end;
    }
    return out;
}

int lineAt (const std::vector<TimedLine>& lines, double t)
{
    for (size_t i = lines.size(); i-- > 0;)
        if (t >= lines[i].start - 0.4) return t < lines[i].end + 1.5 ? (int) i : -1;
    return -1;
}
} // namespace canopy
