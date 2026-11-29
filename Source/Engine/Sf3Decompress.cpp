// Canopy Keys - SoundFont instrument rack for live keys players
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#include "Sf3Decompress.h"
#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <system_error>
#include <vector>

#define STB_VORBIS_HEADER_ONLY
#ifndef STB_VORBIS_NO_PUSHDATA_API
 #define STB_VORBIS_NO_PUSHDATA_API
#endif
#if defined(__clang__)
 #pragma clang diagnostic push
 #pragma clang diagnostic ignored "-Weverything"
#elif defined(__GNUC__)
 #pragma GCC diagnostic push
 #pragma GCC diagnostic ignored "-Wold-style-cast"
 #pragma GCC diagnostic ignored "-Wzero-as-null-pointer-constant"
#elif defined(_MSC_VER)
 #pragma warning(push, 0)
#endif
#include "stb_vorbis.c"   // declarations only; the decoder itself is compiled from stb_vorbis.c
#if defined(__clang__)
 #pragma clang diagnostic pop
#elif defined(__GNUC__)
 #pragma GCC diagnostic pop
#elif defined(_MSC_VER)
 #pragma warning(pop)
#endif

namespace fs = std::filesystem;

namespace canopy
{
namespace
{
fs::path toPath (const std::string& utf8)
{
   #if defined(_WIN32)
    return fs::u8path (utf8);
   #else
    return fs::path (utf8);
   #endif
}

std::string fromPath (const fs::path& p)
{
   #if defined(_WIN32)
    const auto u = p.u8string();
    return std::string (u.begin(), u.end());
   #else
    return p.string();
   #endif
}

uint32_t rd32 (const uint8_t* p) { return (uint32_t) p[0] | ((uint32_t) p[1] << 8) | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24); }
uint16_t rd16 (const uint8_t* p) { return (uint16_t) (p[0] | (p[1] << 8)); }
void wr32 (uint8_t* p, uint32_t v) { p[0] = (uint8_t) v; p[1] = (uint8_t) (v >> 8); p[2] = (uint8_t) (v >> 16); p[3] = (uint8_t) (v >> 24); }
void wr16 (uint8_t* p, uint16_t v) { p[0] = (uint8_t) v; p[1] = (uint8_t) (v >> 8); }
bool is4 (const uint8_t* p, const char* id) { return std::memcmp (p, id, 4) == 0; }

struct Chunk { const uint8_t* id; const uint8_t* data; uint32_t size; };

// Children of a RIFF/LIST body. Stops quietly at a truncated chunk.
std::vector<Chunk> children (const uint8_t* body, size_t size)
{
    std::vector<Chunk> out;
    size_t pos = 0;
    while (pos + 8 <= size)
    {
        const uint32_t sz = rd32 (body + pos + 4);
        if (pos + 8 + sz > size) break;
        out.push_back ({ body + pos, body + pos + 8, sz });
        pos += 8 + sz + (sz & 1u);
    }
    return out;
}

const Chunk* findList (const std::vector<Chunk>& cs, const char* type)
{
    for (const auto& c : cs) if (is4 (c.id, "LIST") && c.size >= 4 && is4 (c.data, type)) return &c;
    return nullptr;
}

// Output writer that remembers where chunk sizes have to be patched once their length is known.
struct Writer
{
    std::FILE* f = nullptr;
    uint64_t pos = 0;
    bool ok = true;
    void bytes (const void* p, size_t n) { if (ok && n > 0 && std::fwrite (p, 1, n, f) != n) ok = false; pos += n; }
    void id (const char* s) { bytes (s, 4); }
    void u32 (uint32_t v) { uint8_t b[4]; wr32 (b, v); bytes (b, 4); }
    uint64_t placeholder() { const uint64_t at = pos; u32 (0); return at; }
    void patch (uint64_t at, uint32_t v)
    {
        if (! ok) return;
        uint8_t b[4]; wr32 (b, v);
       #if defined(_WIN32)
        ok = _fseeki64 (f, (long long) at, SEEK_SET) == 0 && std::fwrite (b, 1, 4, f) == 4 && _fseeki64 (f, 0, SEEK_END) == 0;
       #else
        ok = fseeko (f, (off_t) at, SEEK_SET) == 0 && std::fwrite (b, 1, 4, f) == 4 && fseeko (f, 0, SEEK_END) == 0;
       #endif
    }
    void chunk (const Chunk& c) { bytes (c.id, 4); u32 (c.size); bytes (c.data, c.size); if (c.size & 1u) { const uint8_t z = 0; bytes (&z, 1); } }
};

// Decodes one Ogg Vorbis stream to 16-bit mono (stereo SoundFonts store each side as its own sample).
bool decodeOgg (const uint8_t* data, size_t size, std::vector<int16_t>& out)
{
    out.clear();
    int err = 0;
    stb_vorbis* v = stb_vorbis_open_memory (data, (int) size, &err, nullptr);
    if (v == nullptr) return false;
    const unsigned total = stb_vorbis_stream_length_in_samples (v);
    if (total > 0 && total < (1u << 28)) out.reserve (total);
    int16_t buf[4096];
    for (;;)
    {
        const int n = stb_vorbis_get_samples_short_interleaved (v, 1, buf, (int) (sizeof (buf) / sizeof (buf[0])));
        if (n <= 0) break;
        out.insert (out.end(), buf, buf + n);
    }
    stb_vorbis_close (v);
    return ! out.empty();
}

bool readWholeFile (const fs::path& p, std::vector<uint8_t>& data, std::string& error)
{
    std::ifstream in (p, std::ios::binary);
    if (! in) { error = "Could not open file"; return false; }
    in.seekg (0, std::ios::end);
    const auto len = (std::streamoff) in.tellg();
    if (len <= 0) { error = "File is empty"; return false; }
    if ((uint64_t) len > 0xffffffffull) { error = "File is larger than 4 GB"; return false; }
    in.seekg (0, std::ios::beg);
    try { data.resize ((size_t) len); } catch (...) { error = "Out of memory reading the .sf3"; return false; }
    in.read ((char*) data.data(), len);
    if (! in) { error = "Could not read file"; return false; }
    return true;
}

std::mutex cacheLock;
std::condition_variable cacheCv;
std::set<std::string> inProgress;
std::string cacheDir;
} // namespace

bool isCompressedSoundFont (const char* head, size_t n)
{
    if (n < 12 || std::memcmp (head, "RIFF", 4) != 0 || std::memcmp (head + 8, "sfbk", 4) != 0) return false;
    // ifil sits near the start of LIST INFO; its first word is the major version.
    const std::string s (head, std::min<size_t> (n, 512));
    const size_t at = s.find ("ifil");
    return at != std::string::npos && at + 10 <= n && rd16 ((const uint8_t*) head + at + 8) >= 3;
}

bool decompressSf3 (const std::string& sf3Path, const std::string& sf2Path, std::string& error,
                    const std::function<void (float)>& progress)
{
    std::vector<uint8_t> file;
    if (! readWholeFile (toPath (sf3Path), file, error)) return false;
    const uint8_t* b = file.data();
    if (file.size() < 12 || ! is4 (b, "RIFF") || ! is4 (b + 8, "sfbk")) { error = "Not a SoundFont file"; return false; }
    const size_t riffSize = std::min<size_t> (rd32 (b + 4), file.size() - 8);
    if (riffSize < 4) { error = "SoundFont is damaged"; return false; }

    const auto top = children (b + 12, riffSize - 4);
    const Chunk* info = findList (top, "INFO");
    const Chunk* sdta = findList (top, "sdta");
    const Chunk* pdta = findList (top, "pdta");
    if (info == nullptr || sdta == nullptr || pdta == nullptr) { error = "This .sf3 is incomplete or damaged (missing INFO/sdta/pdta)."; return false; }

    const auto sdtaKids = children (sdta->data + 4, sdta->size - 4);   // sm24 (if any) is dropped
    const Chunk* smpl = nullptr;
    for (const auto& c : sdtaKids) if (is4 (c.id, "smpl")) smpl = &c;
    if (smpl == nullptr) { error = "This .sf3 has no sample data."; return false; }

    const auto pdtaKids = children (pdta->data + 4, pdta->size - 4);
    const Chunk* shdr = nullptr;
    for (const auto& c : pdtaKids) if (is4 (c.id, "shdr")) shdr = &c;
    if (shdr == nullptr || shdr->size < 46 || shdr->size % 46 != 0) { error = "This .sf3 has no valid sample headers."; return false; }

    const uint32_t numHeaders = shdr->size / 46;            // last one is the terminal "EOS" record
    std::vector<uint8_t> newShdr (shdr->data, shdr->data + shdr->size);

    const fs::path outPath = toPath (sf2Path);
    fs::path partPath = outPath; partPath += ".part";
    std::error_code ec;
    if (! outPath.parent_path().empty()) fs::create_directories (outPath.parent_path(), ec);

   #if defined(_WIN32)
    std::FILE* f = _wfopen (partPath.wstring().c_str(), L"wb");
   #else
    std::FILE* f = std::fopen (partPath.c_str(), "wb");
   #endif
    if (f == nullptr) { error = "Could not write the decompressed copy to " + fromPath (outPath.parent_path()); return false; }

    Writer w; w.f = f;
    w.id ("RIFF"); const uint64_t riffAt = w.placeholder(); w.id ("sfbk");

    // INFO, with the version rewritten to 2.04 (uncompressed).
    {
        w.id ("LIST"); const uint64_t at = w.placeholder(); const uint64_t start = w.pos; w.id ("INFO");
        for (const auto& c : children (info->data + 4, info->size - 4))
        {
            if (is4 (c.id, "ifil") && c.size >= 4)
            {
                uint8_t v[4]; wr16 (v, 2); wr16 (v + 2, 4);
                w.id ("ifil"); w.u32 (4); w.bytes (v, 4);
            }
            else w.chunk (c);
        }
        w.patch (at, (uint32_t) (w.pos - start));
    }

    // sdta: every sample decoded to 16-bit PCM, each followed by 46 zero frames as the SF2 spec requires.
    uint64_t smplBytes = 0;
    {
        w.id ("LIST"); const uint64_t listAt = w.placeholder(); const uint64_t listStart = w.pos; w.id ("sdta");
        w.id ("smpl"); const uint64_t smplAt = w.placeholder(); const uint64_t smplStart = w.pos;
        const int16_t zeros[46] = {};
        std::vector<int16_t> pcm;
        uint32_t frame = 0;   // write position in frames
        const uint8_t* raw = smpl->data;
        const uint32_t rawSize = smpl->size;

        for (uint32_t i = 0; i + 1 < numHeaders && w.ok; ++i)
        {
            uint8_t* h = newShdr.data() + i * 46;
            const uint32_t start = rd32 (h + 20), end = rd32 (h + 24), loopS = rd32 (h + 28), loopE = rd32 (h + 32);
            const uint16_t type = rd16 (h + 44);
            const bool rom = (type & 0x8000u) != 0;
            pcm.clear();
            uint32_t relLoopS = 0, relLoopE = 0;

            if (rom) { /* ROM samples have no data in the file; leave them empty */ }
            else if ((type & 0x30u) != 0 && end > start && end <= rawSize && end - start >= 4 && is4 (raw + start, "OggS"))
            {
                // Compressed: start/end are byte offsets of the Ogg stream, loops are frames from the sample start.
                if (! decodeOgg (raw + start, end - start, pcm))
                {
                    std::fclose (f); fs::remove (partPath, ec);
                    error = "Could not decode sample \"" + std::string ((const char*) h, strnlen ((const char*) h, 20)) + "\" in this .sf3 - the file may be damaged.";
                    return false;
                }
                relLoopS = loopS; relLoopE = loopE;
            }
            else if ((type & 0x30u) == 0 && end > start && (uint64_t) end * 2 <= rawSize)
            {
                // Plain PCM inside an .sf3: frame offsets, absolute loops.
                pcm.assign ((const int16_t*) (const void*) (raw + (size_t) start * 2), (const int16_t*) (const void*) (raw + (size_t) end * 2));
                relLoopS = loopS >= start ? loopS - start : 0;
                relLoopE = loopE >= start ? loopE - start : 0;
            }

            const uint32_t len = (uint32_t) pcm.size();
            relLoopS = std::min (relLoopS, len);
            relLoopE = std::min (relLoopE, len);
            if (relLoopE < relLoopS) relLoopE = relLoopS;

            if (len > 0)
            {
               #if defined(__BIG_ENDIAN__) || (defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)
                for (auto& s : pcm) s = (int16_t) (((uint16_t) s >> 8) | ((uint16_t) s << 8));
               #endif
                w.bytes (pcm.data(), (size_t) len * 2);
                w.bytes (zeros, sizeof (zeros));
            }
            wr32 (h + 20, len > 0 ? frame : 0);
            wr32 (h + 24, len > 0 ? frame + len : 0);
            wr32 (h + 28, len > 0 ? frame + relLoopS : 0);
            wr32 (h + 32, len > 0 ? frame + relLoopE : 0);
            wr16 (h + 44, (uint16_t) (type & ~0x30u));
            if (len > 0) frame += len + 46;
            if ((uint64_t) frame * 2 > 0xfff00000ull) { std::fclose (f); fs::remove (partPath, ec); error = "Decoded samples exceed the 4 GB SoundFont limit."; return false; }
            if (progress && (i & 15u) == 0) progress ((float) i / (float) numHeaders);
        }
        // Terminal record.
        {
            uint8_t* h = newShdr.data() + (numHeaders - 1) * 46;
            wr32 (h + 20, 0); wr32 (h + 24, 0); wr32 (h + 28, 0); wr32 (h + 32, 0);
        }
        smplBytes = w.pos - smplStart;
        w.patch (smplAt, (uint32_t) smplBytes);
        w.patch (listAt, (uint32_t) (w.pos - listStart));
    }

    // pdta: copied as-is except for the rewritten sample headers.
    {
        w.id ("LIST"); const uint64_t at = w.placeholder(); const uint64_t start = w.pos; w.id ("pdta");
        for (const auto& c : pdtaKids)
        {
            if (is4 (c.id, "shdr")) { w.id ("shdr"); w.u32 ((uint32_t) newShdr.size()); w.bytes (newShdr.data(), newShdr.size()); }
            else w.chunk (c);
        }
        w.patch (at, (uint32_t) (w.pos - start));
    }
    w.patch (riffAt, (uint32_t) (w.pos - 8));

    const bool wroteOk = w.ok && std::fflush (f) == 0;
    std::fclose (f);
    if (! wroteOk) { fs::remove (partPath, ec); error = "Ran out of disk space writing the decompressed copy of this .sf3."; return false; }
    fs::rename (partPath, outPath, ec);
    if (ec) { fs::remove (outPath, ec); fs::rename (partPath, outPath, ec); }
    if (ec) { fs::remove (partPath, ec); error = "Could not save the decompressed copy: " + ec.message(); return false; }
    if (progress) progress (1.0f);
    return true;
}

void setSf3CacheFolder (const std::string& folder)
{
    std::lock_guard<std::mutex> l (cacheLock);
    cacheDir = folder;
}

std::string sf3CacheFolder()
{
    std::lock_guard<std::mutex> l (cacheLock);
    if (! cacheDir.empty()) return cacheDir;
    std::error_code ec;
    auto t = fs::temp_directory_path (ec);
    return fromPath ((ec ? fs::path (".") : t) / "CanopyKeys-sf3");
}

std::string decompressedCopyOf (const std::string& sf3Path, std::string& error, const std::function<void (float)>& progress)
{
    std::error_code ec;
    const fs::path src = toPath (sf3Path);
    const auto size = fs::file_size (src, ec);
    if (ec) { error = "Could not open file"; return {}; }
    const auto mtime = fs::last_write_time (src, ec);
    const long long stamp = ec ? 0 : (long long) mtime.time_since_epoch().count();

    // Cache key: FNV-1a of path + size + modification time.
    uint64_t hsh = 1469598103934665603ull;
    auto mix = [&hsh] (const void* p, size_t n) { for (size_t i = 0; i < n; ++i) { hsh ^= ((const uint8_t*) p)[i]; hsh *= 1099511628211ull; } };
    const std::string canon = fromPath (fs::weakly_canonical (src, ec));
    mix (canon.data(), canon.size()); mix (&size, sizeof (size)); mix (&stamp, sizeof (stamp));
    char hex[17]; std::snprintf (hex, sizeof (hex), "%016llx", (unsigned long long) hsh);

    std::string stem = fromPath (src.stem());
    if (stem.size() > 60) stem.resize (60);
    const fs::path out = toPath (sf3CacheFolder()) / toPath (stem + "-" + hex + ".sf2");
    const std::string outStr = fromPath (out);

    {
        // One decode per file even when several layers or instances load it at once.
        std::unique_lock<std::mutex> l (cacheLock);
        cacheCv.wait (l, [&] { return inProgress.count (outStr) == 0; });
        if (fs::exists (out, ec)) return outStr;
        inProgress.insert (outStr);
    }
    const bool ok = decompressSf3 (sf3Path, outStr, error, progress);
    {
        std::lock_guard<std::mutex> l (cacheLock);
        inProgress.erase (outStr);
    }
    cacheCv.notify_all();
    return ok ? outStr : std::string();
}
} // namespace canopy
