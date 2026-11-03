**Canopy Keys 1.0** — SoundFont instrument rack for live keys players, by John Carl Tagbor.

**Download:** `…-mac.dmg` (Apple Silicon + Intel, macOS 11+) or `…-windows-setup.exe` (Windows 10/11 64-bit). Installs the standalone app plus the AU (MainStage / Logic) and VST3 (Ableton, Studio One, Reaper…) plugins.

> Mac: this is an unsigned community build, so the first time macOS will say it can't verify the developer — right-click the installer → Open → Open.

**In this release**
- Up to 8 `.sf2` SoundFonts at once, each with its own preset, key range, velocity range, transpose, fine tune, level, pan and MIDI channel
- Drag-and-drop loading on a background thread; the rack keeps playing while a big font loads
- Lock-free, allocation-free audio thread with pre-allocated voices: latency = your audio interface buffer
- Per-layer velocity curve, sustain-pedal and pitch-bend switches; master reverb and chorus
- Setlist that recalls the whole rack, footswitch Next/Prev, full MIDI learn, laptop-keyboard playing
- Canopy Link: silent Pads zone, virtual "Canopy Link" MIDI port (Mac) / loopMIDI output (Windows), CC 111/110 setlist steps to Canopy Pads, Canopy Pads setlist import

Full guide: https://github.com/jctagbor/canopy-keys#readme
