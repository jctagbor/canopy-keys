// Canopy Keys - tutorial videos: cameras, the on-screen keyboard and the chord names in one picture.
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#include "Studio.h"
#include "../LookAndFeel.h"

namespace canopy
{
// A webcam's picture is a little behind the sound. The keyboard is drawn that much late and the frame
// stamped that much early, so hands, lit keys and notes line up.
static constexpr double kCameraDelay = 0.066;

// ---------------------------------------------------------------- the picture
static void fillWith (juce::Graphics& g, const juce::Image& img, juce::Rectangle<int> area, bool mirror, const juce::String& placeholder)
{
    juce::Graphics::ScopedSaveState ss (g);
    g.reduceClipRegion (area);
    if (! img.isValid())
    {
        g.setColour (col::panel);
        g.fillRect (area);
        g.setColour (col::muted);
        g.setFont (juce::Font (juce::FontOptions (24.0f)));
        g.drawFittedText (placeholder, area.reduced (10), juce::Justification::centred, 2);
        return;
    }
    const float s = juce::jmax ((float) area.getWidth() / (float) img.getWidth(), (float) area.getHeight() / (float) img.getHeight());
    auto t = juce::AffineTransform::translation (-(float) img.getWidth() / 2.0f, -(float) img.getHeight() / 2.0f)
                 .scaled (mirror ? -s : s, s).translated (area.toFloat().getCentreX(), area.toFloat().getCentreY());
    g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
    g.drawImageTransformed (img, t);
}

static void drawKeys (juce::Graphics& g, juce::Rectangle<float> r, const NoteSet& on)
{
    const float kw = r.getWidth() / 52.0f;
    auto black = [] (int n) { const int p = n % 12; return p == 1 || p == 3 || p == 6 || p == 8 || p == 10; };
    float x = r.getX();
    for (int n = 21; n <= 108; ++n)
    {
        if (black (n)) continue;
        juce::Rectangle<float> k (x, r.getY(), kw, r.getHeight());
        g.setColour (on[(size_t) n] ? col::accent : juce::Colour (0xffe9e3d6));
        g.fillRect (k.reduced (0.7f, 0.0f));
        if (n % 12 == 0)
        {
            g.setColour (col::bg.withAlpha (0.7f));
            g.setFont (juce::Font (juce::FontOptions (13.0f)));
            g.drawText ("C" + juce::String (n / 12 - 1), k.removeFromBottom (18.0f), juce::Justification::centred, false);
        }
        x += kw;
    }
    x = r.getX();
    for (int n = 21; n <= 108; ++n)
    {
        if (! black (n)) { x += kw; continue; }
        g.setColour (on[(size_t) n] ? col::accent.darker (0.25f) : juce::Colour (0xff20262f));
        g.fillRect (juce::Rectangle<float> (x - kw * 0.31f, r.getY(), kw * 0.62f, r.getHeight() * 0.62f));
    }
}

void drawStudio (juce::Graphics& g, const juce::Image& face, const juce::Image& hands, const StudioScene& scene, StudioLayout layout, bool mirrorFace)
{
    juce::Rectangle<int> all (0, 0, kStudioW, kStudioH);
    g.fillAll (col::bg);
    const auto keyboard = all.removeFromBottom (120);
    const auto bar = all.removeFromBottom (92);
    const bool two = face.isValid() && hands.isValid();

    if (! two && (face.isValid() || hands.isValid()))
        fillWith (g, face.isValid() ? face : hands, all, face.isValid() && mirrorFace, {});
    else if (layout == StudioLayout::SideBySide)
    {
        auto left = all.removeFromLeft (all.getWidth() / 2 - 2);
        all.removeFromLeft (4);
        fillWith (g, face, left, mirrorFace, "Face camera");
        fillWith (g, hands, all, false, "Hands camera");
    }
    else if (layout == StudioLayout::Stacked)
    {
        auto top = all.removeFromTop (all.getHeight() / 2 - 2);
        all.removeFromTop (4);
        fillWith (g, face, top, mirrorFace, "Face camera");
        fillWith (g, hands, all, false, "Hands camera");
    }
    else
    {
        const bool handsBig = layout == StudioLayout::HandsBig;
        fillWith (g, handsBig ? hands : face, all, ! handsBig && mirrorFace, handsBig ? "Hands camera" : "Face camera");
        const auto inset = juce::Rectangle<int> (320, 180).withPosition (all.getRight() - 320 - 20, all.getY() + 20);
        g.setColour (col::bg);
        g.fillRect (inset.expanded (3));
        fillWith (g, handsBig ? face : hands, inset, handsBig && mirrorFace, handsBig ? "Face camera" : "Hands camera");
    }

    // Chord name on the left, the line being sung next to it.
    g.setColour (col::bg);
    g.fillRect (bar);
    auto b = bar.reduced (24, 6);
    g.setColour (col::text);
    g.setFont (juce::Font (juce::FontOptions (68.0f, juce::Font::bold)));
    if (scene.lyric.isEmpty()) g.drawFittedText (scene.chord, b, juce::Justification::centred, 1, 0.4f);
    else
    {
        g.drawFittedText (scene.chord, b.removeFromLeft (330), juce::Justification::centredLeft, 1, 0.4f);
        g.setColour (col::gold);
        g.setFont (juce::Font (juce::FontOptions (34.0f, juce::Font::bold)));
        g.drawFittedText (scene.lyric, b, juce::Justification::centredLeft, 2, 0.6f);
    }
    drawKeys (g, keyboard.toFloat(), scene.notes);
}

// ---------------------------------------------------------------- engine
StudioEngine::~StudioEngine()
{
    finishVideo();
    for (int i = 0; i < 2000 && makingVideo() && isThreadRunning(); ++i) juce::Thread::sleep (10);
    signalThreadShouldExit();
    stopThread (5000);
    for (auto& c : cameras) c = nullptr;
}

juce::String StudioEngine::useCamera (int slot, const juce::String& id)
{
    const auto s = (size_t) slot;
    if (cameras[s] != nullptr && ids[s] == id) return {};
    cameras[s] = nullptr;   // closes it first, in case the other slot wants the same one
    ids[s] = id;
    { const juce::ScopedLock sl (frameLock); latest[s] = {}; }
    if (id.isEmpty()) return {};
    const auto other = 1 - s;
    if (cameras[other] != nullptr && ids[other] == id) { ids[s] = {}; return "That camera is already used for the other picture."; }
    juce::String error;
    cameras[s] = Camera::open (id, [this, slot] (const juce::uint8* px, int w, int h, int stride) { frameFrom (slot, px, w, h, stride); }, error);
    if (cameras[s] == nullptr) ids[s] = {};
    return error;
}

void StudioEngine::frameFrom (int slot, const juce::uint8* px, int w, int h, int stride)
{
    if (px == nullptr || w <= 0 || h <= 0) return;
    juce::Image img (juce::Image::ARGB, w, h, false, juce::SoftwareImageType());
    {
        juce::Image::BitmapData d (img, juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < h; ++y)
        {
            auto* src = reinterpret_cast<const juce::uint32*> (px + (size_t) y * (size_t) stride);
            auto* dst = reinterpret_cast<juce::uint32*> (d.getLinePointer (y));
            for (int x = 0; x < w; ++x) dst[x] = src[x] | 0xff000000u;
        }
    }
    const juce::ScopedLock sl (frameLock);
    latest[(size_t) slot] = img;
}

void StudioEngine::setWatching (bool on)
{
    watching = on;
    if (on && ! isThreadRunning()) startThread (juce::Thread::Priority::low);
}

void StudioEngine::setScene (StudioScene s)
{
    if (! watching.load() && state.load() == 0) return;
    const double now = juce::Time::getMillisecondCounterHiRes() / 1000.0;
    const juce::ScopedLock sl (sceneLock);
    scenes.emplace_back (now, std::move (s));
    while (scenes.size() > 2 && scenes[1].first < now - 1.0) scenes.pop_front();
}

void StudioEngine::compose (juce::Image& target)
{
    juce::Image f, h;
    { const juce::ScopedLock sl (frameLock); f = latest[0]; h = latest[1]; }
    StudioScene scene;
    {
        const double at = juce::Time::getMillisecondCounterHiRes() / 1000.0 - kCameraDelay;
        const juce::ScopedLock sl (sceneLock);
        for (const auto& s : scenes) if (s.first <= at) scene = s.second;
    }
    juce::Graphics g (target);
    drawStudio (g, f, h, scene, (StudioLayout) layout.load(), mirror.load());
}

bool StudioEngine::startVideo (const juce::File& file, double keysRate)
{
    if (state.load() != 0) return false;
    signalThreadShouldExit();
    stopThread (5000);
    videoFile = file;
    rate = keysRate;
    keys.clear(); voice.clear();
    framesOut = voiceBase = 0;
    audioTrouble = {};
    resultReady = false;
    state = 1;
    startThread (juce::Thread::Priority::low);   // the instrument always comes first
    return true;
}

void StudioEngine::finishVideo() { int one = 1; state.compare_exchange_strong (one, 2); }

juce::String StudioEngine::takeResult (juce::File& file)
{
    resultReady = false;
    const juce::ScopedLock sl (sceneLock);
    file = result.isEmpty() ? videoFile : juce::File();
    return result;
}

void StudioEngine::finished (const juce::String& error)
{
    { const juce::ScopedLock sl (sceneLock); result = error; }
    if (error.isNotEmpty() && ! error.startsWith ("The video was saved")) videoFile.deleteFile();
    recorder.setTap (false);
    mic.setTap (false);
    state = 0;
    resultReady = true;
}

void StudioEngine::pullAudio (VideoWriter& w, bool last)
{
    recorder.readTap (keys);
    mic.readTap (voice);
    const auto pending = (int) (keys.size() / 2);
    if (pending == 0) return;
    int n = pending;
    const double offset = mic.startedMs() >= 0.0 ? (mic.startedMs() - recorder.startedMs()) / 1000.0 : 0.0;
    const double micRate = mic.sampleRate();
    if (mic.isRecording() && ! last)
    {
        // Wait for the voice that belongs to these notes - but not for ever, if the mic has gone.
        const double have = ((double) voiceBase + (double) voice.size()) / micRate + offset;
        n = juce::jlimit (0, n, (int) (have * rate - (double) framesOut) - 2);
        if (pending > rate * 0.75) n = juce::jmax (n, pending - (int) (rate * 0.5));
        if (n <= 0) return;
    }
    mixed.assign (keys.begin(), keys.begin() + n * 2);
    if (mic.startedMs() >= 0.0)
        for (int i = 0; i < n; ++i)
        {
            const double at = ((double) (framesOut + i) / rate - offset) * micRate - (double) voiceBase;
            const auto k = (juce::int64) std::floor (at);
            if (k < 0 || k + 1 >= (juce::int64) voice.size()) continue;
            const float f = (float) (at - (double) k), v = voice[(size_t) k] + (voice[(size_t) k + 1] - voice[(size_t) k]) * f;
            mixed[(size_t) i * 2] += v;
            mixed[(size_t) i * 2 + 1] += v;
        }
    for (auto& v : mixed) v = juce::jlimit (-1.0f, 1.0f, v);
    if (! w.addAudio (mixed.data(), n, framesOut)) audioTrouble = w.problem;
    framesOut += n;
    keys.erase (keys.begin(), keys.begin() + n * 2);
    const auto used = (juce::int64) (((double) framesOut / rate - offset) * micRate) - 4 - voiceBase;
    if (used > 0) { const auto drop = juce::jmin (used, (juce::int64) voice.size()); voice.erase (voice.begin(), voice.begin() + (long) drop); voiceBase += drop; }
}

void StudioEngine::run()
{
    juce::Image canvas (juce::Image::ARGB, kStudioW, kStudioH, true, juce::SoftwareImageType());
    std::unique_ptr<VideoWriter> writer;
    std::vector<juce::uint8> packed ((size_t) kStudioW * kStudioH * 4);
    double next = juce::Time::getMillisecondCounterHiRes();
    double lastStamp = -1.0;
    bool broken = false;

    if (state.load() != 0)
    {
        juce::String error;
        writer = VideoWriter::create (videoFile, kStudioW, kStudioH, kStudioFps, juce::roundToInt (rate), error);
        if (writer == nullptr) { finished (error); }
    }

    while (! threadShouldExit() && (watching.load() || state.load() != 0))
    {
        compose (canvas);
        {
            const juce::ScopedLock sl (previewLock);
            if (watching.load()) shown = canvas.createCopy();
        }
        ++frameCount;

        if (writer != nullptr)
        {
            const bool stopping = state.load() == 2;
            const double zero = recorder.startedMs();
            const double t = (juce::Time::getMillisecondCounterHiRes() - zero) / 1000.0 - kCameraDelay;
            if (zero >= 0.0 && ! stopping && t > lastStamp)
            {
                juce::Image::BitmapData d (canvas, juce::Image::BitmapData::readOnly);
                for (int y = 0; y < kStudioH; ++y) memcpy (packed.data() + (size_t) y * kStudioW * 4, d.getLinePointer (y), (size_t) kStudioW * 4);
                // The very first frame is stamped 0 so the video doesn't open on black.
                if (! writer->addFrame (packed.data(), lastStamp < 0.0 ? 0.0 : t)) broken = true;
                lastStamp = juce::jmax (0.0, t);
            }
            pullAudio (*writer, stopping);
            if (stopping || broken)
            {
                juce::String error;
                if (broken) error = "The video stopped because it couldn't be written (" + writer->problem + "). The song itself was still recorded.";
                const bool ok = lastStamp >= 0.0 && ! broken && writer->finish (error);
                writer = nullptr;
                if (ok && audioTrouble.isNotEmpty()) error = "The video was saved, but part of its sound is missing (" + audioTrouble + ").";
                finished (ok && error.isEmpty() ? juce::String() : error.isNotEmpty() ? error : juce::String ("The video stopped because it couldn't be written. The song itself was still recorded."));
            }
        }

        next += 1000.0 / kStudioFps;
        const double wait = next - juce::Time::getMillisecondCounterHiRes();
        if (wait > 1.0) juce::Thread::sleep ((int) wait);
        else if (wait < -200.0) next = juce::Time::getMillisecondCounterHiRes();   // fell behind: skip, don't chase
    }
}
} // namespace canopy
