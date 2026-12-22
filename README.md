<p align="center">
  <img src="docs/media/play-tab.png" alt="Canopy Keys" width="760">
</p>

<h1 align="center">Canopy Keys</h1>
<p align="center"><b>Every SoundFont you own, in one rack, on stage. Zero fuss, low latency.</b></p>
<p align="center">
  Free &nbsp;·&nbsp; Mac + Windows + Android &nbsp;·&nbsp; AU (MainStage / Logic) &nbsp;·&nbsp; VST3 (Ableton, Studio One, Reaper, FL Studio…) &nbsp;·&nbsp; Standalone app
</p>
<p align="center">
  <a href="https://github.com/jctagbor/canopy-keys/releases/latest"><b>⬇ Download the latest release</b></a>
</p>

---

You have a folder of `.sf2` / `.sf3` files — that perfect Rhodes, a choir, a cathedral organ, a bass you found years ago. Canopy Keys loads **up to eight of them at once**, gives each its own key range, velocity range, level and transpose, and plays them from any MIDI keyboard with the latency of your audio interface — nothing added. It's the sibling of [Canopy Pads](https://github.com/jctagbor/canopy-pads): the two talk to each other, so one keyboard and one footswitch run both.

**New in 1.5:** sing while you play and get the words written down with the chords on the right syllables, make tutorial videos with two cameras and the on-screen keyboard, see single notes as well as chords, choose where songs are kept, and update from inside the app.

## Install (2 minutes)

**Mac** — download `Canopy-Keys-…-mac.dmg` from [Releases](https://github.com/jctagbor/canopy-keys/releases/latest), open it, double-click the installer. It puts the app in Applications and the AU + VST3 plugins where MainStage, Logic and Ableton look for them. Apple Silicon and Intel, macOS 11 and up.

> macOS will say it "cannot verify the developer" the first time — this is a free community build. **Right-click the installer → Open → Open.** Once.

**Windows** — download `Canopy-Keys-…-windows-setup.exe`, run it. Installs the app and the VST3. Windows 10/11, 64-bit.

Then restart your music software. From 1.5 on, the app tells you when there's a new version (gold **Update** button, or **MIDI & Link → Check for updates**), downloads it and opens the installer.

**Android** — download `Canopy-Keys-…-android.apk` on the phone, open it, and allow "Install unknown apps" for your browser / Files app when asked. Android 8+, 64-bit ARM (Pixel, Galaxy, most phones and tablets from the last several years). The layout adapts to the screen — portrait or landscape, phone or tablet.
- **SoundFonts:** tap a layer's name → *Import from phone storage…* — the file is copied into the app once, then listed in that menu for instant loading.
- **Keyboards:** USB MIDI (USB-C / OTG adapter) works as soon as it's plugged in; Bluetooth MIDI: *MIDI & Setup → Connect Bluetooth MIDI…*. *Audio / MIDI* on the Play tab sets the buffer size (smaller = lower latency, until it crackles).

**Build it yourself** (no releases yet, or you want the latest): download this repo, then double-click `Build Canopy Keys (Mac).command` or right-click `Build Canopy Keys (Windows).bat` → Run as administrator. The script fetches the free compiler tools if needed; first build takes 10–20 minutes.

## Quick start

1. Open **Canopy Keys** (or add it as an instrument in MainStage / your DAW).
2. **Drop one or more `.sf2` or `.sf3` files on the window**, or click **+ Add SoundFont**. Each file lands on its own layer.
3. Pick a preset from the drop-down on the layer (type in the search box on the **Layers** tab if the font has hundreds).
4. Play.

Standalone: click **Options** (top-left) to choose your audio interface, buffer size and MIDI keyboard. No keyboard handy? `A W S E D F T G Y H U J` = C through B, `Z`/`X` octave, **Esc** panic, **Space** notes off, **[ ]** step the setlist, **F11** full screen (Esc leaves it).

## What's inside

| | |
|---|---|
| **8 layers** | Any `.sf2` or `.sf3` on each, all playing at once. Load the same file twice with different presets. |
| **Splits & layers** | Per layer: key range (**Learn range from keyboard** — play the lowest and highest key), velocity range, transpose ±24, fine tune, level, pan, MIDI channel (omni or 1–16) |
| **Velocity curve** | Softer or harder response per layer, so a sampled piano feels right on *your* keyboard |
| **Sustain & bend** | Sustain pedal and pitch bend per layer (turn them off for a pad or organ layer), bend range 0–24 |
| **Effects** | Reverb (size + mix) and chorus on the master bus |
| **Tuning** | Master tune ±100 cents for the whole rack (A=440 reference shown), fine tune per layer |
| **Setlist** | Save the entire rack — every file, preset, range and level — as a named item. Step with arrows, a footswitch, or `[` `]`. Save/load as a file. |
| **MIDI learn** | Any pedal or knob → Next / Previous / Panic / Notes off / Master volume / Toggle any layer |
| **Notes & chords** | The name of the note or chord under your hands, in big letters: `C4`, `F#7`, `C5`, `Dm7/G`, `G/B`… Rolled and broken chords (with the pedal) are gathered into one name. Switch between **Notes** (everything) and **Chords** (chord names only); **# / b** picks automatic, sharps or flats. |
| **Record** | Audio and MIDI together, with every chord written down in order. Play it back and the keys and chord names light up again. |
| **Lyrics from your singing** | Turn on a microphone, record, and Canopy Keys writes the words with each chord over the syllable you played it on. It listens on your own computer. Mac and Windows. |
| **Studio** | Face camera, hands camera, on-screen keyboard and chord names in one 720p video. Mac and Windows. |
| **Songs & chord sheets** | Add your words, fix chords, then print or save a PDF (US Letter or A4) — see below |
| **Full screen** | Fills the screen and scales everything up so you can read it from the bench. The window can also be maximised or dragged to any size, and remembers it. |
| **Latency** | Voices are pre-allocated, loading happens on a background thread, and the audio thread never takes a lock or allocates memory. Your buffer size *is* your latency. |
| **Disk streaming** | SoundFonts are not loaded into RAM. Only the first ~0.7 s of every sample is kept in memory; the rest streams from your SSD just ahead of playback, like Kontakt or Keyscape. A 1.8 GB piano uses about 120 MB. The *Sample cache* setting caps the total; the Play tab shows what's in use and whether anything ever dropped out. |
| **Multi-core** | Voices are rendered across several CPU cores (*Render threads* in MIDI & Link → Engine) |
| **Canopy Link** | Works with Canopy Pads — see below |
| **Big fonts** | A 1 GB piano loads in well under a second; the same file on two layers (or two plugin instances) shares one cache |

<p align="center"><img src="docs/media/layers-tab.png" alt="Layers tab" width="700"></p>

### Record a song, add the words, print it

<p align="center"><img src="docs/media/songs-tab.png" alt="Songs tab: recording, chord timeline and words with chords" width="700"></p>

1. On the **Play** tab press **Record**, play, press **Stop**, then **Open song**.
2. The **Songs** tab shows every chord on a timeline. Click a chord to jump there; click it again to rename it, remove it or add one after it. The key is worked out for you, and you can overtype it.
3. Type your words, with each chord in `[brackets]` right before the syllable it lands on: `[G]Morning light is [D/F#]breaking through`. **+ Playing** drops in the chord under your hands, **+ Next chord** the next one from the recording. A line ending in a colon (`Chorus:`) becomes a heading.
4. **See the page** shows exactly what will print. **Print…** opens it in your PDF viewer (Preview on a Mac), where you press Print; on Android it opens the share sheet. **Save PDF…** keeps a copy, and **Export audio + MIDI…** gives you the `.wav` and `.mid`.

**Sing it instead of typing it.** On the Play tab click **Mic off** and choose your microphone, then record as usual. In the Songs tab press **Write my words**. The first time, it downloads a speech model (574 MB, or 148 MB for the quicker one); after that it needs no internet. Wear headphones so the mic hears you and not the keys. Sung words are harder to hear than spoken ones, so expect to correct some; the chords and timing stay put when you do. While a song plays back, the line you're singing shows with the chord. Twi isn't among the languages the speech model knows.

**Show melody** adds single notes to the timeline. **Songs folder…** lets you keep songs in Dropbox, OneDrive or anywhere else.

No recording? **+ Write a song** starts from a blank page. Songs are kept in `Music/Canopy Keys`, one folder each. If your computer blocks that folder, they go in the app's own data folder instead (`%APPDATA%\Tagbor Audio\Canopy Keys\Songs` on Windows).

<p align="center"><img src="docs/media/song-page.png" alt="The printed chord sheet" width="700"></p>

### Make a tutorial video

The **Studio** tab (Mac and Windows) shows exactly what will be recorded. Pick a face camera and a hands camera (one is fine too), choose a layout, and press **Record video**. You get an `.mp4` with your cameras, the on-screen keyboard, the chord names, your keys and your voice, and the song itself in the Songs tab. Cameras are only on while the Studio tab is open or a video is being made.

### Crackling?

The Play tab shows the **load** and counts **dropouts**. If the computer can't keep up, a gold button appears that moves you to the next safer buffer size with one click.

### Canopy Link: Keys + Pads together

Canopy Pads drones from the bottom octave of your keyboard; Canopy Keys plays everything above it. They're built to share one keyboard and one footswitch:

- **Pads zone.** Keys leaves the drone zone (C1–B1 by default, same as Pads) **silent**, so your piano never plays in the pad octave. Set it on the **MIDI & Link** tab (there's a Learn button) to match whatever zone you use in Pads.
- **Inside MainStage / a DAW:** put Pads and Keys on two instrument strips listening to the same keyboard. Done — Pads ignores notes outside its zone, Keys ignores notes inside it.
- **Standalone on Mac:** Keys publishes a virtual MIDI port called **Canopy Link**. In Canopy Pads' Options, pick it as a MIDI input. Keys forwards the pad-zone notes to it (or everything, your choice).
- **Standalone on Windows:** install the free [loopMIDI](https://www.tobias-erichsen.de/software/loopmidi.html), create a port, choose it as Keys' link output and as Pads' MIDI input.
- **One footswitch for both setlists.** When Keys steps its setlist it sends **CC 111** (next) / **CC 110** (prev) on the link. In Pads, MIDI-learn *Next setlist item* to CC 111 and *Previous* to CC 110 — then the footswitch mapped in Keys moves both. (Keys can also **import a Canopy Pads setlist** so the two lists share names and order.)

### Recipes

- **Sunday keys** — L1 piano (full range), L2 strings at 35% from C3 up, L3 bass below C3 transposed −12, reverb 15%
- **Worship layer** — L1 Rhodes, L2 pad at 30% with sustain pedal *off* so it keeps blooming while the Rhodes chords release
- **Choir swell** — L1 choir from C4 up with velocity range 1–80, L2 brighter choir same range velocity 81–127: play harder, get the bigger choir

## Latency

Canopy Keys adds no latency of its own — what you get is the audio interface's buffer. In the standalone app: **Options → Audio** and pick the smallest buffer your interface handles cleanly (64 or 128 samples is typical; 128 samples at 48 kHz is 2.7 ms). The Play tab shows the current figure.

- **Mac:** CoreAudio, any interface, nothing to install.
- **Windows:** choose your interface's **ASIO** driver (the Windows build script fetches Steinberg's ASIO SDK from Steinberg so the build supports it), or **Windows Audio (Exclusive Mode)** if you have no ASIO driver. Plain shared-mode Windows Audio adds 10–30 ms and is only for checking sounds.

## How it compares

n-Track Studio Suite+ is a full DAW with a multilayer sampler, 400+ sample instruments and a loop library. Canopy Keys is not a DAW — it's the one job a live keys player actually needs done, done better: unlimited `.sf2` libraries (yours, free, no subscription), eight at once with real splits and velocity layers, a setlist that recalls the whole rack with one footswitch, latency that's just your interface, and a link to Canopy Pads. Open source, MIT, no account, no yearly fee.

## Technical

- JUCE 8 · C++17 · CMake. Synthesis via [TinySoundFont](https://github.com/schellingb/TinySoundFont) (MIT), vendored in `Source/Engine/tsf.h` with Canopy patches (marked `CANOPY`) for page-based sample reads, voice-subset rendering and oldest-voice stealing. Loads `.sf2` and compressed `.sf3` (Ogg Vorbis, MuseScore format): an `.sf3` is decoded once by [stb_vorbis](https://github.com/nothings/stb) (public domain) into a cached 16-bit `.sf2` (`~/Library/Caches/Canopy Keys/Decompressed SF3` on Mac, `%LOCALAPPDATA%\Tagbor Audio\Canopy Keys\Decompressed SF3` on Windows) and streamed from there; later loads are instant. Delete that folder any time to reclaim disk space.
- `Source/Engine/SampleStore` is the disk streamer: 16 K-frame pages of 16-bit audio, a lock-free request queue from the audio thread to one disk thread per file, pinned sample heads, LRU eviction against a global budget, and a grace period before freed pages are released. `RenderPool` splits every layer's voices across worker threads at real-time priority.
- The engine (`Source/Engine`) has no JUCE dependency and a headless test: `g++ -O2 -std=c++17 Source/Engine/EngineTest.cpp Source/Engine/SoundFont.cpp Source/Engine/LayerRack.cpp -o engine_test && ./engine_test some.sf2`.
- The streaming engine has its own: `cmake --build build --target canopy_stream_test`, then `canopy_stream_test small.sf2 bigpiano.sf2 [more.sf2 ...]` — it proves streamed output is sample-identical to an all-in-RAM render, plays a 20 s torture run and a 30 s four-layer "concert" under real-time pacing and fails on any cache miss or late block.
- `.sf3` support has its own: `cmake --build build --target canopy_sf3_test`, then `canopy_sf3_test original.sf2 made-from-it.sf3` — checks the decoded sample layout is identical, audio matches, the cache is reused and damaged files fail cleanly.
- Chord names, timelines and key detection (`Source/Music/Chords`, no JUCE) have their own: `cmake --build build --target canopy_chord_test && ./build/canopy_chord_test`.
- Recording is lock-free on the audio thread's side: MIDI goes through a FIFO and audio through a background writer (24-bit WAV), both stamped from the same sample counter. The PDF writer (`Source/Music/Song`) draws letters as outlines, so any language prints as previewed.
- Lyrics: [whisper.cpp](https://github.com/ggml-org/whisper.cpp) (MIT) with word timing from its attention heads, word lengths measured from the voice, and `Source/Music/Lyrics` (no JUCE) placing chords on syllables. Video: AVFoundation / Media Foundation. `.github/workflows/test.yml` runs all of it on real Macs and Windows PCs, including the speech model and a written-and-read-back video.
- The plugin logic has one too: `cmake --build build --target canopy_test`, then run it with an `.sf2`.
- Installers: `packaging/make-mac-installer.sh 1.0.0` (DMG with a .pkg) and `packaging/windows-installer.iss` (Inno Setup).
- Android: JUCE's CMake API has no Android target, so `android/make_jucer.py` writes a Projucer project from the same sources, Projucer `--resave` generates the Gradle project, and `.github/workflows/android.yml` builds the APK (arm64-v8a, minSdk 26, Oboe, 16 KB-page aligned). Signing uses the `ANDROID_KEYSTORE_B64` / `ANDROID_KEYSTORE_PASS` / `ANDROID_KEY_ALIAS` repository secrets; without them each build gets a throwaway key (updates then need an uninstall first).
- The editor adapts to its size (`compactLayout()` / `narrowLayout()` in `PluginEditor`): desktop and landscape tablets get the full layout, phones and portrait tablets a compact one. `canopy_ui_preview font.sf2 <tab> 3 <width> <height> out.png` renders any tab at any size for checking layouts.

Made by **John Carl Tagbor** · Tagbor Audio · MIT License. If it helps your Sunday, tell another keys player.
