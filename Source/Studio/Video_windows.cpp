// Canopy Keys - cameras and video files on Windows (Media Foundation).
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#include "Video.h"
#if JUCE_WINDOWS
#ifndef NOMINMAX
 #define NOMINMAX
#endif
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <codecapi.h>
#include <wrl/client.h>
#pragma comment (lib, "mfplat.lib")
#pragma comment (lib, "mfreadwrite.lib")
#pragma comment (lib, "mfuuid.lib")
#pragma comment (lib, "mf.lib")
#pragma comment (lib, "ole32.lib")

namespace canopy
{
using Microsoft::WRL::ComPtr;

struct MfSession   // COM + Media Foundation for the current thread
{
    MfSession()  { com = SUCCEEDED (CoInitializeEx (nullptr, COINIT_MULTITHREADED)); ok = Camera::supported() && SUCCEEDED (MFStartup (MF_VERSION, MFSTARTUP_LITE)); }
    ~MfSession() { if (ok) MFShutdown(); if (com) CoUninitialize(); }
    bool com = false, ok = false;
};
static juce::String describe (const char* what, HRESULT hr) { return juce::String (what) + " (0x" + juce::String::toHexString ((int) hr) + ")"; }

static bool enumerate (std::vector<ComPtr<IMFActivate>>& out)
{
    ComPtr<IMFAttributes> a;
    if (FAILED (MFCreateAttributes (&a, 1))) return false;
    a->SetGUID (MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    IMFActivate** devices = nullptr;
    UINT32 n = 0;
    if (FAILED (MFEnumDeviceSources (a.Get(), &devices, &n))) return false;
    for (UINT32 i = 0; i < n; ++i) { ComPtr<IMFActivate> d; d.Attach (devices[i]); out.push_back (d); }
    CoTaskMemFree (devices);
    return true;
}
static juce::String attribute (IMFActivate* d, const GUID& key)
{
    WCHAR* s = nullptr; UINT32 len = 0;
    if (FAILED (d->GetAllocatedString (key, &s, &len))) return {};
    juce::String out (s);
    CoTaskMemFree (s);
    return out;
}

// The media DLLs are loaded on first use (see /DELAYLOAD in CMakeLists.txt): "N" editions of Windows
// don't have them, and Canopy Keys must still start there.
bool Camera::supported()
{
    static const bool ok = LoadLibraryW (L"mfplat.dll") != nullptr && LoadLibraryW (L"mfreadwrite.dll") != nullptr && LoadLibraryW (L"mf.dll") != nullptr;
    return ok;
}
juce::Array<CameraInfo> Camera::list()
{
    MfSession mf;
    juce::Array<CameraInfo> out;
    std::vector<ComPtr<IMFActivate>> ds;
    if (mf.ok && enumerate (ds))
        for (auto& d : ds) out.add ({ attribute (d.Get(), MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK), attribute (d.Get(), MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME) });
    return out;
}
void Camera::askPermission (std::function<void (bool)> done) { done (true); }   // Windows asks (or refuses) when the camera opens

class WinCamera : public Camera, private juce::Thread
{
public:
    WinCamera (juce::String cameraId, FrameFn fn) : juce::Thread ("Canopy camera"), id (std::move (cameraId)), onFrame (std::move (fn)) {}
    ~WinCamera() override { signalThreadShouldExit(); stopThread (5000); }
    bool start (juce::String& error)
    {
        startThread (juce::Thread::Priority::low);
        opened.wait (10000);
        const juce::ScopedLock sl (lock);
        error = problem;
        return ready;
    }
private:
    void fail (const juce::String& why) { { const juce::ScopedLock sl (lock); problem = why; } opened.signal(); }

    void run() override
    {
        MfSession mf;
        if (! mf.ok) { fail ("Windows' media features aren't installed on this PC."); return; }
        std::vector<ComPtr<IMFActivate>> ds;
        enumerate (ds);
        ComPtr<IMFMediaSource> source;
        HRESULT hr = E_FAIL;
        for (auto& d : ds)
            if (attribute (d.Get(), MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK) == id) hr = d->ActivateObject (IID_PPV_ARGS (&source));
        if (source == nullptr)
        {
            fail (hr == E_ACCESSDENIED ? juce::String ("Windows is blocking the camera. Allow it in Settings, Privacy, Camera, for desktop apps.")
                                       : hr == E_FAIL ? juce::String ("That camera isn't connected.") : describe ("The camera is busy or can't be opened", hr));
            return;
        }
        ComPtr<IMFAttributes> a;
        MFCreateAttributes (&a, 1);
        a->SetUINT32 (MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);   // converts to RGB for us
        ComPtr<IMFSourceReader> reader;
        hr = MFCreateSourceReaderFromMediaSource (source.Get(), a.Get(), &reader);
        if (FAILED (hr)) { source->Shutdown(); fail (describe ("The camera can't be read", hr)); return; }
        pickFormat (reader.Get());
        ComPtr<IMFMediaType> rgb;
        MFCreateMediaType (&rgb);
        rgb->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Video);
        rgb->SetGUID (MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        const DWORD stream = (DWORD) MF_SOURCE_READER_FIRST_VIDEO_STREAM;
        hr = reader->SetCurrentMediaType (stream, nullptr, rgb.Get());
        if (FAILED (hr)) { source->Shutdown(); fail (describe ("The camera's picture format isn't supported", hr)); return; }
        UINT32 w = 0, h = 0; LONG stride = 0;
        auto refresh = [&]
        {
            ComPtr<IMFMediaType> t;
            reader->GetCurrentMediaType (stream, &t);
            MFGetAttributeSize (t.Get(), MF_MT_FRAME_SIZE, &w, &h);
            UINT32 s = 0;
            if (SUCCEEDED (t->GetUINT32 (MF_MT_DEFAULT_STRIDE, &s))) stride = (LONG) s;
            else MFGetStrideForBitmapInfoHeader (MFVideoFormat_RGB32.Data1, w, &stride);
        };
        refresh();
        { const juce::ScopedLock sl (lock); ready = true; }
        opened.signal();

        while (! threadShouldExit())
        {
            DWORD index = 0, flags = 0; LONGLONG ts = 0;
            ComPtr<IMFSample> sample;
            hr = reader->ReadSample (stream, 0, &index, &flags, &ts, &sample);
            if (FAILED (hr) || (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM))) break;   // unplugged
            if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) refresh();
            if (sample == nullptr) continue;
            ComPtr<IMFMediaBuffer> buf;
            if (FAILED (sample->ConvertToContiguousBuffer (&buf))) continue;
            BYTE* p = nullptr; DWORD len = 0;
            if (FAILED (buf->Lock (&p, nullptr, &len))) continue;
            const LONG s = std::abs (stride);
            if (s >= (LONG) w * 4 && len >= (DWORD) s * h)
            {
                if (stride >= 0) onFrame (p, (int) w, (int) h, (int) s);
                else
                {
                    // Bottom row first: turn it the right way up.
                    flipped.resize ((size_t) s * h);
                    for (UINT32 y = 0; y < h; ++y) memcpy (flipped.data() + (size_t) y * (size_t) s, p + (size_t) (h - 1 - y) * (size_t) s, (size_t) s);
                    onFrame (flipped.data(), (int) w, (int) h, (int) s);
                }
            }
            buf->Unlock();
        }
        reader.Reset();
        source->Shutdown();
    }

    // The mode closest to 1280x720 at 24-30 fps or better.
    static void pickFormat (IMFSourceReader* reader)
    {
        const DWORD stream = (DWORD) MF_SOURCE_READER_FIRST_VIDEO_STREAM;
        ComPtr<IMFMediaType> best;
        double bestScore = -1.0e9;
        for (DWORD i = 0;; ++i)
        {
            ComPtr<IMFMediaType> t;
            if (FAILED (reader->GetNativeMediaType (stream, i, &t))) break;
            UINT32 w = 0, h = 0, num = 0, den = 1;
            MFGetAttributeSize (t.Get(), MF_MT_FRAME_SIZE, &w, &h);
            MFGetAttributeRatio (t.Get(), MF_MT_FRAME_RATE, &num, &den);
            const double fps = den ? (double) num / den : 0.0;
            const double score = -std::abs ((double) w - 1280.0) - (h == 720 ? 0.0 : 80.0) - (fps < 24.0 ? (24.0 - fps) * 100.0 : 0.0) - (fps > 31.0 ? 50.0 : 0.0);
            if (score > bestScore) { bestScore = score; best = t; }
        }
        if (best != nullptr) reader->SetCurrentMediaType (stream, nullptr, best.Get());
    }

    juce::String id;
    FrameFn onFrame;
    juce::WaitableEvent opened;
    juce::CriticalSection lock;
    juce::String problem;
    bool ready = false;
    std::vector<juce::uint8> flipped;
};

std::unique_ptr<Camera> Camera::open (const juce::String& id, FrameFn fn, juce::String& error)
{
    auto c = std::make_unique<WinCamera> (id, std::move (fn));
    if (! c->start (error)) return {};
    return c;
}

// ---------------------------------------------------------------- writing
class WinWriter : public VideoWriter
{
public:
    bool start (const juce::File& file, int w, int h, int framesPerSecond, int rate, juce::String& error)
    {
        if (! Camera::supported() || ! mf.ok) { error = "Windows' media features aren't installed on this PC (on \"N\" editions, add the Media Feature Pack)."; return false; }
        width = w; height = h; fps = framesPerSecond; inRate = rate;
        outRate = rate == 44100 ? 44100 : 48000;   // what Windows' AAC encoder accepts
        file.deleteFile();
        // Graphics-card encoders can open happily and then refuse pictures. Try one on a scrap file first,
        // once per run; Windows' own encoder is the fallback.
        static const bool hardwareWorks = probe (file.getSiblingFile ("canopy-video-check.mp4"));
        HRESULT hr = E_FAIL;
        for (const bool hardware : { true, false })
        {
            if (hardware && ! hardwareWorks) continue;
            sink.Reset();
            hr = open (file, hardware);
            if (SUCCEEDED (hr)) return true;
        }
        error = describe ("The video file can't be created", hr);
        return false;
    }

    bool addFrame (const juce::uint8* px, double seconds) override
    {
        const auto at = (LONGLONG) (seconds * 1.0e7);
        if (at <= last) return true;
        last = at;
        const DWORD bytes = (DWORD) width * (DWORD) height * 4;
        ComPtr<IMFMediaBuffer> buf;
        BYTE* p = nullptr;
        if (FAILED (MFCreateMemoryBuffer (bytes, &buf)) || FAILED (buf->Lock (&p, nullptr, nullptr))) return false;
        memcpy (p, px, bytes);
        buf->Unlock();
        buf->SetCurrentLength (bytes);
        return write (videoStream, buf.Get(), at, (LONGLONG) (1.0e7 / fps));
    }

    bool addAudio (const float* data, int frames, juce::int64) override
    {
        // Linear interpolation is enough here: only odd interface rates (88.2k, 96k) are converted.
        std::vector<juce::int16> out;
        const double step = (double) inRate / outRate;
        auto put = [&] (float l, float r) { for (float v : { l, r }) out.push_back ((juce::int16) juce::roundToInt (juce::jlimit (-1.0f, 1.0f, v) * 32767.0f)); };
        if (inRate == outRate) for (int i = 0; i < frames; ++i) put (data[i * 2], data[i * 2 + 1]);
        else
            for (; phase < frames; phase += step)
            {
                const int i = (int) std::floor (phase);
                const float f = (float) (phase - i);
                const float* a = i <= 0 ? held : data + (i - 1) * 2;
                const float* b = data + juce::jmin (i, frames - 1) * 2;
                put (a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f);
            }
        if (inRate != outRate) phase -= frames;
        if (frames > 0) { held[0] = data[(frames - 1) * 2]; held[1] = data[(frames - 1) * 2 + 1]; }
        if (out.empty()) return true;
        const DWORD bytes = (DWORD) (out.size() * 2);
        ComPtr<IMFMediaBuffer> buf;
        BYTE* p = nullptr;
        if (FAILED (MFCreateMemoryBuffer (bytes, &buf)) || FAILED (buf->Lock (&p, nullptr, nullptr))) return false;
        memcpy (p, out.data(), bytes);
        buf->Unlock();
        buf->SetCurrentLength (bytes);
        const auto n = (juce::int64) out.size() / 2;
        const bool ok = write (audioStream, buf.Get(), written * 10000000 / outRate, n * 10000000 / outRate);
        written += n;
        return ok;
    }

    bool finish (juce::String& error) override
    {
        const auto hr = sink != nullptr ? sink->Finalize() : E_FAIL;
        sink.Reset();
        if (FAILED (hr)) error = describe ("The video could not be finished", hr);
        return SUCCEEDED (hr);
    }

private:
    bool probe (const juce::File& scrap)
    {
        const std::vector<juce::uint8> grey ((size_t) width * (size_t) height * 4, 128);
        const std::vector<float> silence (3200, 0.0f);
        juce::String ignored;
        bool ok = SUCCEEDED (open (scrap, true));
        for (int i = 0; ok && i < 5; ++i) ok = addFrame (grey.data(), i / 30.0) && addAudio (silence.data(), 1600, 0);
        ok = ok && finish (ignored);
        sink.Reset();
        scrap.deleteFile();
        last = -1; written = 0; phase = 0.0; held[0] = held[1] = 0.0f; problem = {};
        return ok;
    }
    bool write (DWORD stream, IMFMediaBuffer* b, LONGLONG at, LONGLONG length)
    {
        ComPtr<IMFSample> s;
        if (FAILED (MFCreateSample (&s))) return false;
        s->AddBuffer (b); s->SetSampleTime (at); s->SetSampleDuration (length);
        const auto hr = sink->WriteSample (stream, s.Get());
        if (FAILED (hr) && problem.isEmpty()) problem = describe (stream == videoStream ? "picture refused" : "sound refused", hr) + " at " + juce::String ((double) at / 1.0e7, 2) + " s";
        return SUCCEEDED (hr);
    }
    HRESULT open (const juce::File& file, bool hardware)
    {
        ComPtr<IMFAttributes> a;
        HRESULT hr = MFCreateAttributes (&a, 3);
        a->SetUINT32 (MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, hardware ? TRUE : FALSE);
        a->SetUINT32 (MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
        a->SetGUID (MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);
        if (FAILED (hr = MFCreateSinkWriterFromURL (file.getFullPathName().toWideCharPointer(), nullptr, a.Get(), &sink))) return hr;

        auto videoType = [&] (const GUID& sub, ComPtr<IMFMediaType>& t)
        {
            MFCreateMediaType (&t);
            t->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Video);
            t->SetGUID (MF_MT_SUBTYPE, sub);
            t->SetUINT32 (MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            MFSetAttributeSize (t.Get(), MF_MT_FRAME_SIZE, (UINT32) width, (UINT32) height);
            MFSetAttributeRatio (t.Get(), MF_MT_FRAME_RATE, (UINT32) fps, 1);
            MFSetAttributeRatio (t.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        };
        ComPtr<IMFMediaType> vo, vi, ao, ai;
        videoType (MFVideoFormat_H264, vo);
        vo->SetUINT32 (MF_MT_AVG_BITRATE, (UINT32) (width * height * fps / 5));
        vo->SetUINT32 (MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_Main);
        if (FAILED (hr = sink->AddStream (vo.Get(), &videoStream))) return hr;
        videoType (MFVideoFormat_RGB32, vi);
        vi->SetUINT32 (MF_MT_DEFAULT_STRIDE, (UINT32) (width * 4));   // top row first
        if (FAILED (hr = sink->SetInputMediaType (videoStream, vi.Get(), nullptr))) return hr;

        MFCreateMediaType (&ao);
        ao->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        ao->SetGUID (MF_MT_SUBTYPE, MFAudioFormat_AAC);
        ao->SetUINT32 (MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        ao->SetUINT32 (MF_MT_AUDIO_SAMPLES_PER_SECOND, (UINT32) outRate);
        ao->SetUINT32 (MF_MT_AUDIO_NUM_CHANNELS, 2);
        ao->SetUINT32 (MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 24000);   // 192 kbit/s
        if (FAILED (hr = sink->AddStream (ao.Get(), &audioStream))) return hr;
        MFCreateMediaType (&ai);
        ai->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        ai->SetGUID (MF_MT_SUBTYPE, MFAudioFormat_PCM);
        ai->SetUINT32 (MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        ai->SetUINT32 (MF_MT_AUDIO_SAMPLES_PER_SECOND, (UINT32) outRate);
        ai->SetUINT32 (MF_MT_AUDIO_NUM_CHANNELS, 2);
        ai->SetUINT32 (MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
        ai->SetUINT32 (MF_MT_AUDIO_AVG_BYTES_PER_SECOND, (UINT32) outRate * 4);
        if (FAILED (hr = sink->SetInputMediaType (audioStream, ai.Get(), nullptr))) return hr;
        return sink->BeginWriting();
    }

    MfSession mf;
    ComPtr<IMFSinkWriter> sink;
    DWORD videoStream = 0, audioStream = 0;
    int width = 0, height = 0, fps = 30, inRate = 48000, outRate = 48000;
    LONGLONG last = -1;
    juce::int64 written = 0;
    double phase = 0.0;
    float held[2] = { 0.0f, 0.0f };
};

std::unique_ptr<VideoWriter> VideoWriter::create (const juce::File& f, int w, int h, int fps, int rate, juce::String& error)
{
    auto v = std::make_unique<WinWriter>();
    if (! v->start (f, w, h, fps, rate, error)) return {};
    return v;
}
} // namespace canopy
#endif
