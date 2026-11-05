**Canopy Keys 1.1.0** — SoundFont instrument rack for live keys players, by John Carl Tagbor.

**Download:** `…-mac.dmg` (Apple Silicon + Intel, macOS 11+) or `…-windows-setup.exe` (Windows 10/11 64-bit). Installs the standalone app plus the AU (MainStage / Logic) and VST3 (Ableton, Studio One, Reaper…) plugins.

> Mac: this is an unsigned community build, so the first time macOS will say it can't verify the developer — right-click the installer → Open → Open.

**1.1.0: disk streaming**
- SoundFonts now **stream from disk** instead of being loaded whole into RAM. Only the first ~0.7 s of every sample is pinned; the rest is read by a background thread just ahead of each voice. Alicias Keys (1.8 GB) went from ~3.7 GB of RAM to ~120 MB; CFX Grand (1 GB) to ~105 MB. Loading takes a third of a second.
- **One cache per file:** the same .sf2 on two layers, or in two plugin instances, costs no extra memory.
- **Sample cache** setting (MIDI & Link → Engine) caps total RAM for samples; defaults to a quarter of your machine's memory. The Play tab shows the live figure and a dropout counter.
- **Multi-core rendering:** voices are spread across CPU cores (*Render threads*, default half your cores).
- Voice stealing now takes the oldest voice instead of dropping new notes at the polyphony cap.
- Measured (Linux, real-time priority): Alicias Keys + CFX Grand + two pads, 254 voices, 128-sample buffer, 30 s — zero dropouts, 211 µs average per 2.7 ms block, 335 MB total.

**1.0.1 fixes**
- **Tuning:** SoundFonts loaded while the audio device was still starting (a restored MainStage concert, or the standalone reopening its last session) were prepared for 48 kHz and could play about a semitone flat on a 44.1 kHz device. Every font is now pinned to the live sample rate the moment it's installed. Verified: A4 within ±5 cents on real pad and piano fonts at 44.1 and 48 kHz.
- New **Master tune** (MIDI & Link → Engine): shift every layer together, ±100 cents, double-click to return to A=440. Saved with setlist items.
- Clear messages for files that can't load: an incomplete download now says how big the file should be; a compressed .sf3 says to convert it.

**In this release**
- Up to 8 `.sf2` SoundFonts at once, each with its own preset, key range, velocity range, transpose, fine tune, level, pan and MIDI channel
- Drag-and-drop loading on a background thread; the rack keeps playing while a big font loads
- Lock-free, allocation-free audio thread with pre-allocated voices: latency = your audio interface buffer
- Per-layer velocity curve, sustain-pedal and pitch-bend switches; master reverb and chorus
- Setlist that recalls the whole rack, footswitch Next/Prev, full MIDI learn, laptop-keyboard playing
- Canopy Link: silent Pads zone, virtual "Canopy Link" MIDI port (Mac) / loopMIDI output (Windows), CC 111/110 setlist steps to Canopy Pads, Canopy Pads setlist import

Full guide: https://github.com/jctagbor/canopy-keys#readme
