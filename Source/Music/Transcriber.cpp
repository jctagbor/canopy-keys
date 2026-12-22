// Canopy Keys - turns a recorded voice into words with times, on this computer (whisper.cpp).
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#include "Transcriber.h"
#include "AppSettings.h"
#include <thread>
#if CANOPY_WHISPER
 #include <whisper.h>
#endif

namespace canopy
{
#if CANOPY_WHISPER
 #define CANOPY_AHEADS(x) (int) WHISPER_AHEADS_##x
#else
 #define CANOPY_AHEADS(x) 0
#endif

const std::vector<SpeechModel>& speechModels()
{
    static const std::vector<SpeechModel> m {
        { "best",  "Best for singing (574 MB, slower)", "ggml-large-v3-turbo-q5_0.bin", 574041195, CANOPY_AHEADS (LARGE_V3_TURBO) },
        { "quick", "Quick (148 MB, more mistakes)",     "ggml-base.bin",                147951465, CANOPY_AHEADS (BASE) },
    };
    return m;
}
static juce::String modelSha1 (const SpeechModel& m)   // published in whisper.cpp's models/README.md
{
    return juce::String (m.id) == "best" ? "e050f7970618a659205450ad97eb95a18d69c9ee" : "465707469ff3a37a2b9b8d8f89f2f99de7299dac";
}

bool Transcriber::available()
{
   #if CANOPY_WHISPER
    return true;
   #else
    return false;
   #endif
}

juce::File Transcriber::modelFile (const SpeechModel& m) { return appDataFolder().getChildFile ("Speech models").getChildFile (m.file); }
bool Transcriber::hasModel (const SpeechModel& m) { return modelFile (m).existsAsFile(); }   // only ever appears there complete and checked

// ---------------------------------------------------------------- SHA-1, to check downloads
struct Sha1
{
    juce::uint32 h[5] { 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0 };
    juce::uint8 block[64]; size_t used = 0; juce::uint64 total = 0;
    static juce::uint32 rol (juce::uint32 v, int n) { return (v << n) | (v >> (32 - n)); }
    void chunk (const juce::uint8* p)
    {
        juce::uint32 w[80];
        for (int i = 0; i < 16; ++i) w[i] = juce::ByteOrder::bigEndianInt (p + i * 4);
        for (int i = 16; i < 80; ++i) w[i] = rol (w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        auto a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; ++i)
        {
            const auto f = i < 20 ? ((b & c) | (~b & d)) : i < 40 ? (b ^ c ^ d) : i < 60 ? ((b & c) | (b & d) | (c & d)) : (b ^ c ^ d);
            const juce::uint32 k = i < 20 ? 0x5a827999 : i < 40 ? 0x6ed9eba1 : i < 60 ? 0x8f1bbcdc : 0xca62c1d6;
            const auto t = rol (a, 5) + f + e + k + w[i];
            e = d; d = c; c = rol (b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    void add (const void* data, size_t n)
    {
        auto* p = static_cast<const juce::uint8*> (data);
        total += n;
        while (n > 0)
        {
            const size_t take = juce::jmin (n, 64 - used);
            memcpy (block + used, p, take); used += take; p += take; n -= take;
            if (used == 64) { chunk (block); used = 0; }
        }
    }
    juce::String finish()
    {
        const auto bits = total * 8;
        const juce::uint8 one = 0x80, zero = 0;
        add (&one, 1);
        while (used != 56) add (&zero, 1);
        juce::uint8 len[8];
        for (int i = 0; i < 8; ++i) len[i] = (juce::uint8) (bits >> (56 - 8 * i));
        add (len, 8);
        juce::String s;
        for (auto v : h) s << juce::String::toHexString ((juce::int64) v).paddedLeft ('0', 8);
        return s;
    }
};
juce::String sha1Of (const void* data, size_t n) { Sha1 s; s.add (data, n); return s.finish(); }

// ---------------------------------------------------------------- job
bool Transcriber::start (const juce::File& audio, const juce::File& songFolder, const SpeechModel& model, const juce::String& language,
                         std::function<void (bool, Result)> done)
{
    if (busy() || ! available()) return false;
    job = { audio, songFolder, &model, language, std::move (done) };
    { const juce::ScopedLock sl (lock); problem = {}; }
    fraction = 0.0f;
    now = hasModel (model) ? State::Listening : State::Downloading;
    return startThread (juce::Thread::Priority::low);   // never competes with the instrument
}

void Transcriber::cancel()
{
    signalThreadShouldExit();
    stopThread (20000);
    now = State::Idle;
}

bool Transcriber::download (juce::String& error)
{
    const auto& m = *job.model;
    const auto dest = modelFile (m);
    dest.getParentDirectory().createDirectory();
    if (dest.getParentDirectory().getBytesFreeOnVolume() < m.bytes + (juce::int64) 200000000) { error = "There isn't enough free disk space for the speech model."; return false; }
    const auto part = dest.getSiblingFile (dest.getFileName() + ".part");
    part.deleteFile();

    int status = 0;
    auto in = juce::URL ("https://huggingface.co/ggerganov/whisper.cpp/resolve/main/" + juce::String (m.file))
                  .createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                          .withConnectionTimeoutMs (20000).withNumRedirectsToFollow (8).withStatusCode (&status));
    if (in == nullptr || status != 200) { error = "The speech model couldn't be downloaded. Check your internet connection and try again."; return false; }
    Sha1 sha;
    bool ok = true;
    {
        juce::FileOutputStream out (part);
        ok = out.openedOk();
        juce::HeapBlock<char> buf (1 << 18);
        juce::int64 got = 0;
        while (ok && ! threadShouldExit())
        {
            const int n = in->read (buf.get(), 1 << 18);
            if (n <= 0) break;
            sha.add (buf.get(), (size_t) n);
            ok = out.write (buf.get(), (size_t) n);
            got += n;
            fraction = (float) juce::jlimit (0.0, 1.0, (double) got / (double) m.bytes);
        }
        out.flush();
        ok = ok && out.getStatus().wasOk();
    }
    if (threadShouldExit()) { part.deleteFile(); return false; }
    if (! ok || sha.finish() != modelSha1 (m) || ! part.moveFileTo (dest))
    {
        part.deleteFile();
        error = ok ? "The download was interrupted. Please try again." : "The speech model couldn't be saved. Is the disk full?";
        return false;
    }
    return true;
}

void Transcriber::run()
{
    juce::String error;
    Result r;
    r.song = job.song;
    bool ok = hasModel (*job.model) || download (error);
    if (ok && ! threadShouldExit())
    {
        fraction = 0.0f;
        now = State::Listening;
        ok = transcribe (job.audio, modelFile (*job.model), job.model->alignmentPreset, job.language, r.words, error, &fraction, [this] { return threadShouldExit(); });
    }
    if (threadShouldExit()) return;
    { const juce::ScopedLock sl (lock); problem = error; }
    now = ok ? State::Done : State::Failed;
    juce::MessageManager::callAsync ([done = job.done, ok, r] { if (done) done (ok, r); });
}

// ---------------------------------------------------------------- the listening itself
bool Transcriber::transcribe (const juce::File& audio, const juce::File& model, int aheads, const juce::String& language,
                              std::vector<SungWord>& out, juce::String& error, std::atomic<float>* progress, std::function<bool()> shouldStop)
{
   #if ! CANOPY_WHISPER
    juce::ignoreUnused (audio, model, aheads, language, out, progress, shouldStop);
    error = "Lyrics from singing aren't available on this device yet.";
    return false;
   #else
    // 16 kHz mono, as the model expects.
    std::vector<float> pcm;
    {
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> rd (fm.createReaderFor (audio));
        if (rd == nullptr || rd->lengthInSamples <= 0) { error = "The voice recording can't be opened."; return false; }
        const double ratio = rd->sampleRate / 16000.0;
        const auto total = (juce::int64) ((double) rd->lengthInSamples / ratio);
        juce::AudioFormatReaderSource src (rd.get(), false);
        juce::ResamplingAudioSource rs (&src, false, (int) rd->numChannels);
        rs.setResamplingRatio (ratio);
        rs.prepareToPlay (4096, 16000.0);
        juce::AudioBuffer<float> b ((int) rd->numChannels, 4096);
        pcm.reserve ((size_t) total + 16000);
        float peak = 0.0f;
        while ((juce::int64) pcm.size() < total)
        {
            const int n = (int) juce::jmin ((juce::int64) 4096, total - (juce::int64) pcm.size());
            juce::AudioSourceChannelInfo info (&b, 0, n);
            rs.getNextAudioBlock (info);
            for (int i = 0; i < n; ++i)
            {
                float v = 0.0f;
                for (int c = 0; c < b.getNumChannels(); ++c) v += b.getSample (c, i);
                v /= (float) b.getNumChannels();
                peak = juce::jmax (peak, std::abs (v));
                pcm.push_back (v);
            }
        }
        if (peak < 0.002f) { error = "The voice recording is silent. Check that the right microphone is chosen."; return false; }
        const float g = 0.9f / peak;
        for (auto& v : pcm) v *= g;
        if (pcm.size() < 17600) pcm.resize (17600, 0.0f);
    }

    whisper_log_set ([] (ggml_log_level, const char*, void*) {}, nullptr);
    auto cp = whisper_context_default_params();
   #if JUCE_MAC && JUCE_ARM
    // Falls back to the processor by itself if the graphics chip can't be used - and if a run ever
    // took the app down with it, the marker is still there next time and we stay on the processor.
    cp.use_gpu = ! appSettings().getBoolValue ("graphicsListening", false);
    struct Marker
    {
        bool on;
        explicit Marker (bool b) : on (b) { if (on) { appSettings().setValue ("graphicsListening", true); appSettings().saveIfNeeded(); } }
        ~Marker() { if (on) { appSettings().setValue ("graphicsListening", false); appSettings().saveIfNeeded(); } }
    } marker (cp.use_gpu);
   #else
    cp.use_gpu = false;
   #endif
    cp.flash_attn = false;
    cp.dtw_token_timestamps = true;
    cp.dtw_aheads_preset = (whisper_alignment_heads_preset) aheads;
    std::unique_ptr<whisper_context, void (*) (whisper_context*)> ctx (whisper_init_from_file_with_params (model.getFullPathName().toRawUTF8(), cp), whisper_free);
    if (ctx == nullptr) { error = "The speech model couldn't be loaded."; return false; }

    struct Hooks { std::atomic<float>* progress; std::function<bool()> stop; } hooks { progress, std::move (shouldStop) };
    auto wp = whisper_full_default_params (WHISPER_SAMPLING_BEAM_SEARCH);
    wp.beam_search.beam_size = 5;
    // Leave cores for the instrument: a take can be played while the last one is being written down.
    wp.n_threads = juce::jlimit (1, 8, (int) std::thread::hardware_concurrency() / 2);
    const auto lang = language.toStdString();
    wp.language = lang.empty() ? "auto" : lang.c_str();
    wp.translate = false;
    wp.print_progress = wp.print_realtime = wp.print_timestamps = wp.print_special = false;
    wp.token_timestamps = true;
    wp.suppress_nst = true;
    wp.no_context = true;   // choruses repeat; carrying text over makes the model loop
    wp.progress_callback = [] (whisper_context*, whisper_state*, int pct, void* u) { if (auto* p = static_cast<Hooks*> (u)->progress) *p = (float) pct / 100.0f; };
    wp.progress_callback_user_data = &hooks;
    wp.abort_callback = [] (void* u) { auto& h = *static_cast<Hooks*> (u); return h.stop != nullptr && h.stop(); };
    wp.abort_callback_user_data = &hooks;
    if (whisper_full (ctx.get(), wp, pcm.data(), (int) pcm.size()) != 0)
    {
        error = hooks.stop != nullptr && hooks.stop() ? juce::String() : juce::String ("Something went wrong while listening to the recording.");
        return false;
    }

    // Tokens are pieces of words; one that starts with a space starts a word.
    std::vector<SungWord> words;
    const auto eot = whisper_token_eot (ctx.get());
    for (int s = 0; s < whisper_full_n_segments (ctx.get()); ++s)
        for (int t = 0; t < whisper_full_n_tokens (ctx.get(), s); ++t)
        {
            const auto d = whisper_full_get_token_data (ctx.get(), s, t);
            if (d.id >= eot) continue;
            const std::string text = whisper_full_get_token_text (ctx.get(), s, t);
            if (text.empty()) continue;
            // t_dtw marks where the token is heard; t0/t1 are the rougher estimate.
            const double at = d.t_dtw >= 0 ? (double) d.t_dtw / 100.0 : (double) d.t0 / 100.0;
            const double end = juce::jmax ((double) d.t1 / 100.0, at + 0.05);
            if (words.empty() || text[0] == ' ' || t == 0) words.push_back ({ at, end, text });
            else { words.back().text += text; words.back().end = juce::jmax (words.back().end, end); }
        }
    out = tidyWords (std::move (words));
    std::vector<float> loud;
    for (size_t i = 0; i + 320 <= pcm.size(); i += 320)   // 20 ms steps
    {
        double sum = 0.0;
        for (size_t k = i; k < i + 320; ++k) sum += (double) pcm[k] * pcm[k];
        loud.push_back ((float) std::sqrt (sum / 320.0));
    }
    fitToVoice (out, loud, 0.02);
    if (out.empty()) { error = "No words were heard in this recording."; return false; }
    if (progress != nullptr) *progress = 1.0f;
    return true;
   #endif
}
} // namespace canopy
