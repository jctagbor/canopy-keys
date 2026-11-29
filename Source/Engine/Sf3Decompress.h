// Canopy Keys - SoundFont instrument rack for live keys players
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.
//
// SF3 support. An .sf3 is an .sf2 whose samples are Ogg Vorbis streams (MuseScore's format,
// ifil major version 3). Ogg can't be read at random positions cheaply, which the disk-streaming
// engine needs, so the first time an .sf3 is loaded it is decoded once into a plain 16-bit .sf2 in
// a cache folder. Every later load (and every layer / plugin instance) streams that cached .sf2
// exactly like any other SoundFont. The cache entry is keyed on the source path, size and
// modification time, so editing or replacing the .sf3 makes a fresh copy.

#pragma once
#include <string>
#include <cstddef>
#include <functional>

namespace canopy
{
// True if the first bytes of a RIFF sfbk file declare a compressed SoundFont (ifil major >= 3).
bool isCompressedSoundFont (const char* head, size_t numBytes);

// Decodes `sf3Path` into an uncompressed .sf2 at `sf2Path` (written to a .part file, then renamed).
// `progress` (optional) receives 0..1 from the calling thread. Returns false with `error` set.
bool decompressSf3 (const std::string& sf3Path, const std::string& sf2Path, std::string& error,
                    const std::function<void (float)>& progress = {});

// Folder for decoded copies. Default: <system temp>/CanopyKeys-sf3. The plug-in sets a
// per-user cache folder at start-up. Thread-safe.
void setSf3CacheFolder (const std::string& folder);
std::string sf3CacheFolder();

// Returns the cached .sf2 for `sf3Path`, decoding it first if there is no up-to-date copy.
// Concurrent calls for the same file decode it only once. Empty string + `error` on failure.
std::string decompressedCopyOf (const std::string& sf3Path, std::string& error,
                                const std::function<void (float)>& progress = {});
} // namespace canopy
