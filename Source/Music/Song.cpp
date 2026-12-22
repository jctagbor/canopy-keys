// Canopy Keys - songs: a recording (audio + MIDI), its chord timeline and its printable chord sheet.
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#include "Song.h"
#include "AppSettings.h"

namespace canopy
{
// ---------------------------------------------------------------- files
// Really try it: Windows' "Controlled folder access", a disconnected OneDrive or a redirected Music
// folder can all refuse writes that look allowed.
static bool canWriteIn (const juce::File& dir)
{
    if (! dir.createDirectory()) return false;
    const auto probe = dir.getChildFile (".canopy-write-test");
    const bool ok = probe.replaceWithText ("ok") && probe.loadFileAsString() == "ok";
    probe.deleteFile();
    return ok;
}

juce::Array<juce::File> Song::libraryFolders()
{
    juce::Array<juce::File> out;
    const auto chosen = appSettings().getValue ("songsFolder");
    if (juce::File::isAbsolutePath (chosen)) out.add (juce::File (chosen));
   #if ! (JUCE_ANDROID || JUCE_IOS)
    out.addIfNotAlreadyThere (juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Canopy Keys"));
   #endif
    out.addIfNotAlreadyThere (appDataFolder().getChildFile ("Songs"));
    return out;
}

static juce::File chosen;   // settled once per run, checked again if it stops working

void Song::chooseLibraryFolder (const juce::File& f)
{
    appSettings().setValue ("songsFolder", f == juce::File() ? juce::String() : f.getFullPathName());
    appSettings().saveIfNeeded();
    chosen = juce::File();
}

juce::File Song::libraryFolder()
{
    if (chosen != juce::File() && canWriteIn (chosen)) return chosen;
    for (const auto& f : libraryFolders())
        if (canWriteIn (f)) return chosen = f;
    return libraryFolders()[0];
}

juce::File Song::createFolder (const juce::Time& when)
{
    auto f = libraryFolder().getNonexistentChildFile (when.formatted ("%Y-%m-%d %H.%M.%S"), "", false);
    f.createDirectory();
    return f;
}

juce::Array<juce::File> Song::library()
{
    juce::Array<juce::File> out;
    for (const auto& lib : libraryFolders())
        for (const auto& d : lib.findChildFiles (juce::File::findDirectories, false))
            if (d.getChildFile ("song.json").existsAsFile()) out.add (d);
    struct Newest { static int compareElements (const juce::File& a, const juce::File& b) { return b.getFileName().compare (a.getFileName()); } } cmp;
    out.sort (cmp);
    return out;
}

bool Song::save() const
{
    auto* o = new juce::DynamicObject();
    const juce::var root (o);
    o->setProperty ("app", "Canopy Keys");
    o->setProperty ("version", 1);
    o->setProperty ("title", title);
    o->setProperty ("author", author);
    o->setProperty ("key", key);
    o->setProperty ("length", length);
    o->setProperty ("created", created);
    o->setProperty ("sheet", sheet);
    o->setProperty ("sheetEdited", sheetEdited);
    juce::Array<juce::var> arr;
    for (const auto& c : chords)
    {
        auto* co = new juce::DynamicObject();
        co->setProperty ("time", c.time);
        co->setProperty ("chord", c.name);
        arr.add (juce::var (co));
    }
    o->setProperty ("chords", arr);
    juce::Array<juce::var> ws;
    for (const auto& w : words)
    {
        auto* wo = new juce::DynamicObject();
        wo->setProperty ("start", w.start);
        wo->setProperty ("end", w.end);
        wo->setProperty ("text", juce::String::fromUTF8 (w.text.c_str()));
        ws.add (juce::var (wo));
    }
    o->setProperty ("words", ws);
    return folder.createDirectory().wasOk() && folder.getChildFile ("song.json").replaceWithText (juce::JSON::toString (root));
}

// 960 ticks per quarter at 120 bpm: 1920 ticks = 1 second.
static constexpr double kTicksPerSecond = 1920.0;

bool Song::saveMidi() const
{
    juce::MidiMessageSequence seq;
    seq.addEvent (juce::MidiMessage::tempoMetaEvent (500000));
    for (const auto& e : events)
    {
        const int type = e.status & 0xf0;
        auto m = type == 0xc0 || type == 0xd0 ? juce::MidiMessage (e.status, e.data1) : juce::MidiMessage (e.status, e.data1, e.data2);
        seq.addEvent (m.withTimeStamp (e.time * kTicksPerSecond));
    }
    juce::MidiFile mf;
    mf.setTicksPerQuarterNote (960);
    mf.addTrack (seq);
    const auto dest = midiFile();
    dest.deleteFile();
    juce::FileOutputStream os (dest);
    return os.openedOk() && mf.writeTo (os, 0);
}

bool Song::load (const juce::File& folder, Song& out, bool withEvents)
{
    const auto v = juce::JSON::parse (folder.getChildFile ("song.json"));
    auto* o = v.getDynamicObject();
    if (o == nullptr) return false;
    out = {};
    out.folder = folder;
    out.title = o->getProperty ("title").toString();
    out.author = o->getProperty ("author").toString();
    out.key = o->getProperty ("key").toString();
    out.length = (double) o->getProperty ("length");
    out.created = (juce::int64) o->getProperty ("created");
    out.sheet = o->getProperty ("sheet").toString();
    out.sheetEdited = (bool) o->getProperty ("sheetEdited");
    if (auto* arr = o->getProperty ("chords").getArray())
        for (const auto& c : *arr) out.chords.push_back ({ (double) c.getProperty ("time", 0.0), c.getProperty ("chord", "").toString() });
    if (auto* arr = o->getProperty ("words").getArray())
        for (const auto& w : *arr) out.words.push_back ({ (double) w.getProperty ("start", 0.0), (double) w.getProperty ("end", 0.0), w.getProperty ("text", "").toString().toStdString() });

    if (withEvents && out.midiFile().existsAsFile())
    {
        juce::FileInputStream is (out.midiFile());
        juce::MidiFile mf;
        if (is.openedOk() && mf.readFrom (is))
        {
            mf.convertTimestampTicksToSeconds();
            for (int t = 0; t < mf.getNumTracks(); ++t)
                for (const auto* h : *mf.getTrack (t))
                {
                    const auto& m = h->message;
                    if (m.isMetaEvent() || m.isSysEx()) continue;
                    const auto* raw = m.getRawData();
                    out.events.push_back ({ m.getTimeStamp(), raw[0], m.getRawDataSize() > 1 ? raw[1] : (juce::uint8) 0, m.getRawDataSize() > 2 ? raw[2] : (juce::uint8) 0 });
                }
        }
    }
    return true;
}

// ---------------------------------------------------------------- timeline
void Song::analyse (Spelling preferred, int ignoreLow, int ignoreHigh)
{
    const auto found = chordTimeline (events, length, ignoreLow, ignoreHigh);
    const auto k = detectKey (found);
    const auto spell = preferred == Spelling::Auto ? spellingForKey (k) : preferred;
    key = keyName (k);
    chords.clear();
    for (const auto& c : found) chords.push_back ({ c.time, juce::String (chordName (c.chord, spell)) });
    rebuildSheet();
}

void Song::setWords (std::vector<SungWord> heard)
{
    words = std::move (heard);
    std::vector<PlayedChord> played;
    for (const auto& c : chords) played.push_back ({ c.time, c.name.toStdString() });
    sheet = juce::String::fromUTF8 (buildLyricSheet (words, played).c_str());
    sheetEdited = true;
}

void Song::findMelody (int ignoreLow, int ignoreHigh) { melody = melodyTimeline (events, ignoreLow, ignoreHigh); }

// Until words are added the sheet is just the chords, four to a line, with a new line after a long pause.
void Song::rebuildSheet()
{
    juce::String s;
    int onLine = 0;
    for (size_t i = 0; i < chords.size(); ++i)
    {
        if (onLine == 4) { s << "\n"; onLine = 0; }
        s << (onLine > 0 ? "  " : "") << "[" << chords[i].name << "]";
        ++onLine;
    }
    sheet = s;
    sheetEdited = false;
}

// Position of the n-th [chord] in the sheet, as a range covering the name only.
static juce::Range<int> nthChordInSheet (const juce::String& sheet, int n)
{
    int from = 0;
    for (;;)
    {
        const int a = sheet.indexOfChar (from, '[');
        const int b = a < 0 ? -1 : sheet.indexOfChar (a, ']');
        if (b < 0) return {};
        if (looksLikeChordName (sheet.substring (a + 1, b).trim().toStdString()) && n-- == 0) return { a + 1, b };
        from = b + 1;
    }
}

void Song::renameChord (int index, const juce::String& newName)
{
    if (index < 0 || index >= (int) chords.size() || newName.trim().isEmpty()) return;
    const auto old = chords[(size_t) index].name;
    chords[(size_t) index].name = newName.trim();
    if (! sheetEdited) { rebuildSheet(); return; }
    // Keep a sheet that already has words in step, as long as this chord is still where it was.
    const auto r = nthChordInSheet (sheet, index);
    if (! r.isEmpty() && sheet.substring (r.getStart(), r.getEnd()).trim() == old)
        sheet = sheet.replaceSection (r.getStart(), r.getLength(), newName.trim());
}

void Song::removeChord (int index)
{
    if (index < 0 || index >= (int) chords.size()) return;
    const auto old = chords[(size_t) index].name;
    chords.erase (chords.begin() + index);
    if (! sheetEdited) { rebuildSheet(); return; }
    const auto r = nthChordInSheet (sheet, index);
    if (! r.isEmpty() && sheet.substring (r.getStart(), r.getEnd()).trim() == old)
        sheet = sheet.replaceSection (r.getStart() - 1, r.getLength() + 2, {});
}

void Song::insertChord (double time, const juce::String& name)
{
    if (name.trim().isEmpty()) return;
    auto it = chords.begin();
    while (it != chords.end() && it->time <= time) ++it;
    chords.insert (it, { time, name.trim() });
    if (! sheetEdited) rebuildSheet();
}

int Song::chordIndexAt (double time) const
{
    int found = -1;
    for (size_t i = 0; i < chords.size() && chords[i].time <= time; ++i) found = (int) i;
    return found;
}

NoteSet Song::notesAt (double time) const
{
    NoteSet on;
    for (const auto& e : events)
    {
        if (e.time > time) break;
        const int type = e.status & 0xf0;
        if (type == 0x90 && e.data2 > 0) on.set (e.data1 & 127);
        else if (type == 0x90 || type == 0x80) on.reset (e.data1 & 127);
    }
    return on;
}

// ---------------------------------------------------------------- page layout
static juce::Font sheetFont (float size, bool bold)
{
    return juce::Font (juce::FontOptions (size, bold ? juce::Font::bold : juce::Font::plain));
}
static float widthOf (const juce::String& s, float size, bool bold)
{
    return s.isEmpty() ? 0.0f : juce::GlyphArrangement::getStringWidth (sheetFont (size, bold), s);
}

std::vector<SheetPage> layoutSheet (const juce::String& title, const juce::String& author, const juce::String& key,
                                    const juce::String& sheet, PaperSize paper)
{
    const float margin = 54.0f, right = paper.w - margin, bottom = paper.h - 54.0f;
    const float lyricSize = 12.0f, chordSize = 12.0f, headSize = 12.5f;
    const float chordH = 15.0f, lyricH = 16.0f, gapH = 12.0f;
    const auto ink = juce::Colours::black, grey = juce::Colour (0xff666666), chordInk = juce::Colour (0xff1d6b55);

    std::vector<SheetPage> pages (1);
    float y = margin;
    auto add = [&] (float x, float baseline, float size, bool bold, const juce::String& t, juce::Colour c)
    {
        if (t.trim().isNotEmpty()) pages.back().items.push_back ({ x, baseline, size, bold, t, c });
    };
    auto need = [&] (float h) { if (y + h > bottom) { pages.emplace_back(); y = margin; } };

    // Heading: shrink a long title to fit rather than run off the page.
    const auto shownTitle = title.trim().isEmpty() ? juce::String ("Untitled") : title.trim();
    const float titleSize = juce::jmax (12.0f, juce::jmin (22.0f, 22.0f * (right - margin) / juce::jmax (1.0f, widthOf (shownTitle, 22.0f, true))));
    y += 20.0f;
    add (margin, y, titleSize, true, shownTitle, ink);
    juce::StringArray sub;
    if (author.trim().isNotEmpty()) sub.add (author.trim());
    if (key.trim().isNotEmpty()) sub.add ("Key: " + key.trim());
    if (! sub.isEmpty()) { y += 17.0f; add (margin, y, 11.0f, false, sub.joinIntoString ("     "), grey); }
    y += 22.0f;

    struct Unit { juce::String chord, word; float w = 0.0f, chordW = 0.0f; bool canBreakBefore = false; };

    auto lines = juce::StringArray::fromLines (sheet.trimEnd());
    for (int li = 0; li < lines.size(); ++li)
    {
        const auto line = lines[li].trimEnd();
        if (line.trim().isEmpty()) { y += gapH; continue; }

        // Section headings: "Verse 1:" or "[Chorus]".
        const auto t = line.trim();
        const bool bracketed = t.startsWithChar ('[') && t.endsWithChar (']') && t.indexOfChar (1, '[') < 0
                               && ! looksLikeChordName (t.substring (1, t.length() - 1).trim().toStdString());
        if (bracketed || (t.endsWithChar (':') && ! t.containsChar ('[')))
        {
            need (headSize + 8.0f + chordH + lyricH);   // never leave a heading alone at the foot of a page
            y += headSize + 2.0f;
            add (margin, y, headSize, true, bracketed ? t.substring (1, t.length() - 1).trim() : t.dropLastCharacters (1), ink);
            y += 6.0f;
            continue;
        }

        // Split into units: a chord (optional) and the run of text up to the next chord or space.
        std::vector<Unit> units;
        juce::String chord, word;
        bool breakable = false, anyChord = false, anyWord = false;
        auto flush = [&] (bool endsWithSpace)
        {
            if (chord.isEmpty() && word.isEmpty()) return;
            Unit u;
            u.chord = chord; u.word = word; u.canBreakBefore = breakable;
            u.w = widthOf (word, lyricSize, false);
            u.chordW = chord.isEmpty() ? 0.0f : widthOf (chord, chordSize, true);
            units.push_back (u);
            anyChord = anyChord || chord.isNotEmpty();
            anyWord = anyWord || word.trim().isNotEmpty();
            chord = {}; word = {};
            breakable = endsWithSpace;
        };
        for (int i = 0; i < line.length();)
        {
            const auto ch = line[i];
            const int close = ch == '[' ? line.indexOfChar (i, ']') : -1;
            if (close > 0)
            {
                const bool pendingChord = chord.isNotEmpty();
                flush (pendingChord || word.endsWithChar (' '));
                chord = line.substring (i + 1, close).trim();
                i = close + 1;
                continue;
            }
            word += juce::String::charToString (ch);
            ++i;
            if (ch == ' ' && i < line.length() && line[i] != ' ') flush (true);
        }
        flush (true);
        if (! anyWord)   // chords only: spread them out
            for (auto& u : units) u.w = juce::jmax (u.chordW + 24.0f, 72.0f);

        // Where a unit goes: words run on naturally, and only move over when two chords would collide.
        auto place = [] (const Unit& u, float& x, float& chordEnd)
        {
            if (u.chord.isNotEmpty()) { x = juce::jmax (x, chordEnd); chordEnd = x + u.chordW + 6.0f; }
            const float at = x;
            x += u.w;
            return at;
        };

        // Break into rows that fit.
        size_t start = 0;
        while (start < units.size())
        {
            float x = margin, chordEnd = margin;
            size_t end = start, lastBreak = start;
            while (end < units.size())
            {
                if (end > start && units[end].canBreakBefore) lastBreak = end;
                const float at = place (units[end], x, chordEnd);
                if (end > start && at + juce::jmax (widthOf (units[end].word.trimEnd(), lyricSize, false), units[end].chordW) > right) break;
                ++end;
            }
            if (end < units.size() && lastBreak > start) end = lastBreak;

            const float rowH = (anyChord ? chordH : 0.0f) + (anyWord ? lyricH : 4.0f);
            need (rowH);
            const float chordY = y + chordH - 2.0f, wordY = y + (anyChord ? chordH : 0.0f) + lyricH - 3.0f;
            x = chordEnd = margin;
            for (size_t k = start; k < end; ++k)
            {
                const float at = place (units[k], x, chordEnd);
                add (at, chordY, chordSize, true, units[k].chord, chordInk);
                add (at, wordY, lyricSize, false, units[k].word, ink);
            }
            y += rowH;
            start = end;
        }
        y += 3.0f;
    }

    if (pages.size() > 1)
        for (size_t p = 0; p < pages.size(); ++p)
        {
            const auto s = "Page " + juce::String ((int) p + 1) + " of " + juce::String ((int) pages.size());
            pages[p].items.push_back ({ right - widthOf (s, 9.0f, false), paper.h - 32.0f, 9.0f, false, s, grey });
        }
    return pages;
}

void drawSheetPage (juce::Graphics& g, const SheetPage& page)
{
    for (const auto& t : page.items)
    {
        juce::GlyphArrangement ga;
        ga.addLineOfText (sheetFont (t.size, t.bold), t.text, t.x, t.y);
        g.setColour (t.colour);
        ga.draw (g);
    }
}

// ---------------------------------------------------------------- PDF
// Letters are written as outlines, so any language prints exactly as previewed without embedding
// fonts; an invisible text layer on top keeps the page searchable and copyable (Latin letters).
static juce::String num (float v)
{
    auto s = juce::String (v, 2);
    if (s.containsChar ('.')) s = s.trimCharactersAtEnd ("0").trimCharactersAtEnd (".");
    return s == "-0" || s.isEmpty() ? juce::String ("0") : s;
}

static void appendPath (juce::MemoryOutputStream& o, const juce::Path& path, float pageH)
{
    float cx = 0, cy = 0;
    auto pt = [&] (float x, float y) { o << num (x) << " " << num (pageH - y) << " "; };
    for (juce::Path::Iterator i (path); i.next();)
        switch (i.elementType)
        {
            case juce::Path::Iterator::startNewSubPath: pt (i.x1, i.y1); o << "m\n"; cx = i.x1; cy = i.y1; break;
            case juce::Path::Iterator::lineTo:          pt (i.x1, i.y1); o << "l\n"; cx = i.x1; cy = i.y1; break;
            case juce::Path::Iterator::quadraticTo:
                pt (cx + (i.x1 - cx) * 2 / 3, cy + (i.y1 - cy) * 2 / 3);
                pt (i.x2 + (i.x1 - i.x2) * 2 / 3, i.y2 + (i.y1 - i.y2) * 2 / 3);
                pt (i.x2, i.y2); o << "c\n"; cx = i.x2; cy = i.y2; break;
            case juce::Path::Iterator::cubicTo:
                pt (i.x1, i.y1); pt (i.x2, i.y2); pt (i.x3, i.y3); o << "c\n"; cx = i.x3; cy = i.y3; break;
            case juce::Path::Iterator::closePath: o << "h\n"; break;
        }
}

static juce::String pdfText (const juce::String& s)
{
    juce::String out ("(");
    for (auto p = s.getCharPointer(); ! p.isEmpty();)
    {
        const auto c = p.getAndAdvance();
        if (c == '(' || c == ')' || c == '\\') out << "\\" << juce::String::charToString (c);
        else if (c >= 32 && c < 127) out << juce::String::charToString (c);
        else if (c >= 160 && c < 256) out << "\\" << juce::String ((int) c / 64) << juce::String (((int) c / 8) % 8) << juce::String ((int) c % 8);
        else out << "?";
    }
    return out + ")";
}

bool writeSheetPdf (const juce::File& dest, const std::vector<SheetPage>& pages, PaperSize paper, const juce::String& title)
{
    juce::MemoryOutputStream o;
    std::vector<juce::int64> offsets;
    auto begin = [&] { offsets.push_back ((juce::int64) o.getDataSize()); o << (int) offsets.size() << " 0 obj\n"; };
    o << "%PDF-1.4\n%";
    for (int b : { 0xe2, 0xe3, 0xcf, 0xd3 }) o.writeByte ((char) b);
    o << "\n";

    // 1 catalog, 2 page tree, 3 info, 4/5 fonts, then a page + its contents for each page.
    begin(); o << "<< /Type /Catalog /Pages 2 0 R >>\nendobj\n";
    begin(); o << "<< /Type /Pages /Count " << (int) pages.size() << " /Kids [";
    for (size_t p = 0; p < pages.size(); ++p) o << (int) (6 + p * 2) << " 0 R ";
    o << "] >>\nendobj\n";
    begin(); o << "<< /Title " << pdfText (title) << " /Creator (Canopy Keys) >>\nendobj\n";
    begin(); o << "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>\nendobj\n";
    begin(); o << "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold /Encoding /WinAnsiEncoding >>\nendobj\n";

    for (size_t p = 0; p < pages.size(); ++p)
    {
        juce::MemoryOutputStream c;
        for (const auto& t : pages[p].items)
        {
            juce::GlyphArrangement ga;
            ga.addLineOfText (sheetFont (t.size, t.bold), t.text, t.x, t.y);
            juce::Path path;
            ga.createPath (path);
            c << num (t.colour.getFloatRed()) << " " << num (t.colour.getFloatGreen()) << " " << num (t.colour.getFloatBlue()) << " rg\n";
            appendPath (c, path, paper.h);
            c << (path.isUsingNonZeroWinding() ? "f\n" : "f*\n");
            c << "BT 3 Tr /" << (t.bold ? "F2 " : "F1 ") << num (t.size * 0.86f) << " Tf " << num (t.x) << " " << num (paper.h - t.y) << " Td " << pdfText (t.text) << " Tj ET\n";
        }
        juce::MemoryOutputStream packed;
        { juce::GZIPCompressorOutputStream z (packed, 9); z.write (c.getData(), c.getDataSize()); }

        begin(); o << "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 " << num (paper.w) << " " << num (paper.h)
                   << "] /Resources << /Font << /F1 4 0 R /F2 5 0 R >> >> /Contents " << (int) (7 + p * 2) << " 0 R >>\nendobj\n";
        begin(); o << "<< /Length " << (int) packed.getDataSize() << " /Filter /FlateDecode >>\nstream\n";
        o.write (packed.getData(), packed.getDataSize());
        o << "\nendstream\nendobj\n";
    }

    const auto xref = (juce::int64) o.getDataSize();
    o << "xref\n0 " << (int) offsets.size() + 1 << "\n0000000000 65535 f \n";
    for (auto off : offsets) o << juce::String (off).paddedLeft ('0', 10) << " 00000 n \n";
    o << "trailer\n<< /Size " << (int) offsets.size() + 1 << " /Root 1 0 R /Info 3 0 R >>\nstartxref\n" << juce::String (xref) << "\n%%EOF\n";
    return dest.replaceWithData (o.getData(), o.getDataSize());
}
} // namespace canopy
