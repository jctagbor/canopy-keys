// Canopy Keys - tries the real speech model and the real network, on the machines that have them.
//   canopy_lyrics_test quick|best voice.wav word [word...]   downloads the model like the app does, checks the words come back
#include "Transcriber.h"
#include "Updater.h"
#include <cstdio>
using namespace canopy;

int main (int argc, char** argv)
{
    if (argc < 3) { printf ("usage: canopy_lyrics_test quick|best voice.wav [expected words]\n"); return 2; }
    juce::ScopedJuceInitialiser_GUI init;
    int failures = 0;
    auto check = [&] (bool ok, const juce::String& what) { printf ("  %s %s\n", ok ? "ok  " : "FAIL", what.toRawUTF8()); if (! ok) ++failures; };
    const SpeechModel* model = &speechModels().front();
    for (auto& m : speechModels()) if (juce::String (m.id) == argv[1]) model = &m;
    const auto wav = juce::File::getCurrentWorkingDirectory().getChildFile (argv[2]);

    Transcriber t;
    bool finished = false, good = false;
    Transcriber::Result result;
    const auto began = juce::Time::getMillisecondCounterHiRes();
    check (t.start (wav, wav.getParentDirectory(), *model, "en", [&] (bool ok, Transcriber::Result r) { finished = true; good = ok; result = r; }), "started");
    while (! finished && juce::Time::getMillisecondCounterHiRes() - began < 1500000) juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
    check (finished && good, "transcribed: " + t.error());
    printf ("  took %.1f s including any download\n", (juce::Time::getMillisecondCounterHiRes() - began) / 1000.0);
    if (Transcriber::hasModel (*model))
    {
        std::vector<SungWord> again; juce::String e;
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        Transcriber::transcribe (wav, Transcriber::modelFile (*model), model->alignmentPreset, "en", again, e, nullptr, {});
        printf ("  listening alone took %.1f s\n", (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0);
    }
    juce::String all;
    double last = -1.0; bool ordered = true;
    for (auto& w : result.words) { printf ("  %6.2f - %6.2f  %s\n", w.start, w.end, w.text.c_str()); all << juce::String (w.text).toLowerCase() << " "; ordered = ordered && w.start >= last; last = w.start; }
    check (ordered, "times in order");
    for (int i = 3; i < argc; ++i) check (all.contains (argv[i]), "heard \"" + juce::String (argv[i]) + "\"");

    Updater u;
    bool answered = false, reached = false;
    u.check ([&] (bool r, Release) { answered = true; reached = r; });
    for (int i = 0; i < 200 && ! answered; ++i) juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
    check (answered && reached, "GitHub answers the update check");
    printf ("%s\n", failures ? "FAILED" : "ALL PASSED");
    return failures ? 1 : 0;
}
