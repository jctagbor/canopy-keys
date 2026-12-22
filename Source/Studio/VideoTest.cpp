// Canopy Keys - makes a short video the way the Studio tab does, from drawn "cameras" and a real-time
// recording, and leaves it for ffprobe.   canopy_video_test out.mp4 [still.png]
#include "Studio.h"
#include <cstdio>
#include <thread>
using namespace canopy;

static juce::Image card (juce::Colour c, const juce::String& t)
{
    juce::Image i (juce::Image::ARGB, 1280, 720, true, juce::SoftwareImageType());
    juce::Graphics g (i);
    g.setGradientFill (juce::ColourGradient (c, 0, 0, c.darker (1.5f), 1280, 720, false));
    g.fillAll();
    g.setColour (juce::Colours::white);
    g.setFont (juce::Font (juce::FontOptions (120.0f)));
    g.drawText (t, i.getBounds(), juce::Justification::centred);
    return i;
}

int main (int argc, char** argv)
{
    if (argc < 2) { printf ("usage: canopy_video_test out.mp4 [still.png]\n"); return 2; }
    juce::ScopedJuceInitialiser_GUI init;
    int failures = 0;
    auto check = [&] (bool ok, const juce::String& what) { printf ("  %s %s\n", ok ? "ok  " : "FAIL", what.toRawUTF8()); if (! ok) ++failures; };
    const auto cwd = juce::File::getCurrentWorkingDirectory();

    StudioScene s;
    for (int n : { 54, 58, 61, 64 }) s.notes.set ((size_t) n);
    s.chord = "F#7"; s.lyric = "Morning light is breaking through";
    if (argc > 2)
    {
        juce::Image still (juce::Image::ARGB, kStudioW, kStudioH * 2, true, juce::SoftwareImageType());
        const auto face = card (juce::Colours::steelblue, "FACE"), hands = card (juce::Colours::sienna, "HANDS");
        juce::Image one (juce::Image::ARGB, kStudioW, kStudioH, true, juce::SoftwareImageType());
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        for (int i = 0; i < 30; ++i) { juce::Graphics g (one); drawStudio (g, face, hands, s, StudioLayout::HandsBig, false); }
        printf ("  one frame takes %.1f ms to draw\n", (juce::Time::getMillisecondCounterHiRes() - t0) / 30.0);
        juce::Graphics g (still);
        g.drawImageAt (one, 0, 0);
        { juce::Graphics g2 (one); auto s2 = s; s2.lyric = {}; drawStudio (g2, face, hands, s2, StudioLayout::SideBySide, false); }
        g.drawImageAt (one, 0, kStudioH);
        auto f = cwd.getChildFile (argv[2]); f.deleteFile();
        juce::FileOutputStream os (f);
        juce::PNGImageFormat().writeImageToStream (still, os);
    }

    printf ("  cameras on this machine: %d\n", Camera::supported() ? Camera::list().size() : -1);
    if (Camera::supported())
    {
        // Four seconds in real time: keys are a 440 Hz tone in 256-sample blocks, as from an audio device.
        Recorder rec; MicRecorder mic;
        StudioEngine studio (rec, mic);
        rec.prepare (48000.0, 256);
        juce::String err;
        rec.setTap (true);
        check (rec.start (err), "recording " + err);
        const auto out = cwd.getChildFile (argv[1]);
        check (studio.startVideo (out, 48000.0), "video started");
        std::vector<float> b (256);
        double phase = 0;
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        for (int k = 0; k < 750; ++k)
        {
            for (auto& v : b) { v = 0.3f * (float) std::sin (phase); phase += juce::MathConstants<double>::twoPi * 440.0 / 48000.0; }
            rec.capture (b.data(), b.data(), 256);
            studio.setScene (s);
            while (juce::Time::getMillisecondCounterHiRes() - t0 < (k + 1) * 256.0 / 48.0) std::this_thread::sleep_for (std::chrono::milliseconds (1));
        }
        Song song;
        rec.stop (song);
        studio.finishVideo();
        for (int i = 0; i < 3000 && ! studio.hasResult(); ++i) juce::Thread::sleep (10);
        juce::File made;
        const auto why = studio.takeResult (made);
        check (made.existsAsFile() && made.getSize() > 20000, "video written: " + why + " " + juce::String (made.getSize()) + " bytes");
        song.folder.deleteRecursively();
    }
    printf ("%s\n", failures ? "FAILED" : "ALL PASSED");
    return failures ? 1 : 0;
}
