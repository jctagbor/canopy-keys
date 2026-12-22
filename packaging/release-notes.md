**Canopy Keys 1.5.0** — SoundFont instrument rack for live keys players, by John Carl Tagbor.

**Download:**
- `…-mac.dmg` — Apple Silicon + Intel, macOS 11+. Standalone app + AU (MainStage / Logic) + VST3.
- `…-windows-setup.exe` — Windows 10/11 64-bit. Standalone app + VST3.
- `…-android.apk` — Android 8+ phones and tablets (64-bit ARM, e.g. Pixel, Galaxy). Standalone app.

> Mac: this is an unsigned community build, so the first time macOS will say it can't verify the developer — right-click the installer → Open → Open.
>
> Android: open the .apk on the phone (from Files / Downloads) and allow "Install unknown apps" for that app when asked. If an older Canopy Keys build won't update with "App not installed", uninstall it first.

**1.5.0: sing it, film it**
- **Lyrics from your singing.** Turn on a microphone, record, press *Write my words*: the words appear with each chord over the syllable you played it on, ready to correct and print. Listening happens on your own computer. (Mac, Windows)
- **Studio tab.** Face camera, hands camera, on-screen keyboard and chord names in one video, with your keys and your voice. (Mac, Windows)
- **Notes as well as chords.** Single notes and pairs show by name; switch between *Notes* and *Chords* next to the display. *Show melody* puts the tune on a song's timeline.
- **Updates from inside the app.** A gold Update button appears when there's a new version.
- **Songs folder.** Keep songs wherever you like. If your computer blocks the Music folder, the app uses its own folder automatically.
- **Less crackling.** The Play tab shows the processor load, and offers a safer buffer with one click when the computer can't keep up.

**1.4.1:** fixes "Couldn't save in C:\Users..." on PCs where Windows blocks new apps from the Music folder. Recordings and songs are then kept in the app's own data folder automatically.

**1.4.0: see your chords, record, write, print**
- **Chord display.** The chord you're playing, in big letters above the keyboard: F#7, C5, Dm7/G, Cadd9 and so on, with inversions as slash chords. Broken chords under the sustain pedal are gathered into one name. Choose automatic, sharps or flats.
- **Record.** One button records audio and MIDI together. Play a recording back and the keys and chords light up again.
- **Songs tab.** Every chord you played, in order, on a timeline you can edit. Add your words with chords in [brackets], or start a song from a blank page.
- **Print.** A clean chord sheet with title, writer and key, as a PDF or straight to your PDF viewer's Print command. US Letter or A4. Export the .wav and .mid too.
- **Full screen** in the standalone app (button at the top right, or F11; Esc leaves). Everything scales up with the window, which can now be maximised or resized, in a DAW too.
- In full screen, Esc leaves full screen; the PANIC button still stops all sound.

**1.3.0: Android, and a layout that fits any screen**
- **Android app.** The full rack — 8 layers, setlist, MIDI learn, Canopy Link output, reverb/chorus, disk streaming — on phones and tablets, with low-latency audio (AAudio via Oboe).
- **Adapts to the device.** Phones in portrait get a stacked layout with two-line layer rows; landscape phones and portrait tablets get a compact one-band header; tablets in landscape and the desktop keep the full layout. Every tab scrolls when it doesn't fit, buttons are finger-sized, and the on-screen keyboard keeps playable keys and scrolls (arrows at each end). Rotating is instant, and the camera cutout and system bars are kept clear.
- **SoundFonts on Android:** tap a layer's name → *Import from phone storage…*. The file is copied into the app once (progress shows on the Play tab) and then appears in that menu for instant loading on any layer; delete imported copies from the same menu.
- **MIDI on Android:** USB MIDI keyboards (USB-C / OTG) are picked up as soon as they're plugged in. *MIDI & Setup → Connect Bluetooth MIDI…* pairs BLE MIDI keyboards and controllers. *Audio & MIDI settings…* (also on the Play tab) sets the buffer size.
- The rack is saved automatically every few seconds on phones, since Android can close background apps without warning.

**1.2.0: .sf3**
- Compressed SoundFonts (`.sf3`, Ogg Vorbis samples — e.g. MuseScore's) load like `.sf2`. The first load decodes the file once into a cache; after that it loads instantly and streams with the same low RAM use.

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
- Clear messages for files that can't load: an incomplete download now says how big the file should be.

**Everything it does**
- Up to 8 `.sf2` / `.sf3` SoundFonts at once, each with its own preset, key range, velocity range, transpose, fine tune, level, pan and MIDI channel
- Drag-and-drop loading on a background thread; the rack keeps playing while a big font loads
- Lock-free, allocation-free audio thread with pre-allocated voices: latency = your audio interface buffer
- Per-layer velocity curve, sustain-pedal and pitch-bend switches; master reverb and chorus
- Setlist that recalls the whole rack, footswitch Next/Prev, full MIDI learn, laptop-keyboard playing
- Canopy Link: silent Pads zone, virtual "Canopy Link" MIDI port (Mac) / loopMIDI output (Windows), CC 111/110 setlist steps to Canopy Pads, Canopy Pads setlist import

Full guide: https://github.com/jctagbor/canopy-keys#readme
