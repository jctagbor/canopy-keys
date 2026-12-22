// Canopy Keys - cameras and video files on the Mac (AVFoundation).
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

// Apple's headers have their own Point and Component: read them first, and keep JUCE's names prefixed.
#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#define DONT_SET_USING_JUCE_NAMESPACE 1
#include "Video.h"
#if JUCE_MAC

@interface CanopyFrameSink : NSObject <AVCaptureVideoDataOutputSampleBufferDelegate>
{
@public
    canopy::Camera::FrameFn onFrame;
}
@end

@implementation CanopyFrameSink
- (void) captureOutput: (AVCaptureOutput*) output didOutputSampleBuffer: (CMSampleBufferRef) sample fromConnection: (AVCaptureConnection*) connection
{
    juce::ignoreUnused (output, connection);
    CVImageBufferRef image = CMSampleBufferGetImageBuffer (sample);
    if (image == nullptr || CVPixelBufferLockBaseAddress (image, kCVPixelBufferLock_ReadOnly) != kCVReturnSuccess) return;
    if (onFrame) onFrame ((const juce::uint8*) CVPixelBufferGetBaseAddress (image), (int) CVPixelBufferGetWidth (image), (int) CVPixelBufferGetHeight (image), (int) CVPixelBufferGetBytesPerRow (image));
    CVPixelBufferUnlockBaseAddress (image, kCVPixelBufferLock_ReadOnly);
}
@end

namespace canopy
{
static juce::String text (NSString* s) { return s == nil ? juce::String() : juce::String::fromUTF8 ([s UTF8String]); }
static NSString* ns (const juce::String& s) { return [NSString stringWithUTF8String: s.toRawUTF8()]; }

static NSArray<AVCaptureDevice*>* cameras()
{
    NSMutableArray<AVCaptureDeviceType>* types = [NSMutableArray arrayWithObject: AVCaptureDeviceTypeBuiltInWideAngleCamera];
   #if __MAC_OS_X_VERSION_MAX_ALLOWED >= 140000
    if (@available (macOS 14.0, *)) { [types addObject: AVCaptureDeviceTypeExternal]; [types addObject: AVCaptureDeviceTypeContinuityCamera]; }
    else
   #endif
    {
        JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE ("-Wdeprecated-declarations")
        [types addObject: AVCaptureDeviceTypeExternalUnknown];
        JUCE_END_IGNORE_WARNINGS_GCC_LIKE
    }
    return [AVCaptureDeviceDiscoverySession discoverySessionWithDeviceTypes: types mediaType: AVMediaTypeVideo position: AVCaptureDevicePositionUnspecified].devices;
}

bool Camera::supported() { return true; }

juce::Array<CameraInfo> Camera::list()
{
    juce::Array<CameraInfo> out;
    @autoreleasepool { for (AVCaptureDevice* d in cameras()) out.add ({ text (d.uniqueID), text (d.localizedName) }); }
    return out;
}

void Camera::askPermission (std::function<void (bool)> done)
{
    [AVCaptureDevice requestAccessForMediaType: AVMediaTypeVideo completionHandler: ^(BOOL ok) { juce::MessageManager::callAsync ([done, ok] { done (ok == YES); }); }];
}

class MacCamera : public Camera
{
public:
    ~MacCamera() override
    {
        if (output != nil) [output setSampleBufferDelegate: nil queue: nil];
        [session stopRunning];
        if (queue != nullptr) dispatch_sync (queue, ^{});   // let a frame in flight finish before the callback goes
        [sink release]; [output release]; [session release];
        if (queue != nullptr) dispatch_release (queue);
    }
    bool start (const juce::String& id, FrameFn fn, juce::String& error)
    {
        @autoreleasepool
        {
            AVCaptureDevice* device = [AVCaptureDevice deviceWithUniqueID: ns (id)];
            if (device == nil) { error = "That camera isn't connected."; return false; }
            NSError* err = nil;
            AVCaptureDeviceInput* input = [AVCaptureDeviceInput deviceInputWithDevice: device error: &err];
            session = [[AVCaptureSession alloc] init];
            if (input == nil || ! [session canAddInput: input]) { error = err != nil ? text (err.localizedDescription) : juce::String ("The camera is busy."); return false; }
            [session beginConfiguration];
            [session addInput: input];
            if ([session canSetSessionPreset: AVCaptureSessionPreset1280x720]) session.sessionPreset = AVCaptureSessionPreset1280x720;
            output = [[AVCaptureVideoDataOutput alloc] init];
            output.videoSettings = @{ (NSString*) kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA) };
            output.alwaysDiscardsLateVideoFrames = YES;
            sink = [[CanopyFrameSink alloc] init];
            sink->onFrame = std::move (fn);
            queue = dispatch_queue_create ("canopy.camera", dispatch_queue_attr_make_with_qos_class (DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
            [output setSampleBufferDelegate: sink queue: queue];
            if (! [session canAddOutput: output]) { [session commitConfiguration]; error = "The camera can't be used for video."; return false; }
            [session addOutput: output];
            [session commitConfiguration];
            [session startRunning];
            return true;
        }
    }
private:
    AVCaptureSession* session = nil;
    AVCaptureVideoDataOutput* output = nil;
    CanopyFrameSink* sink = nil;
    dispatch_queue_t queue = nullptr;
};

std::unique_ptr<Camera> Camera::open (const juce::String& id, FrameFn fn, juce::String& error)
{
    auto c = std::make_unique<MacCamera>();
    if (! c->start (id, std::move (fn), error)) return {};
    return c;
}

// ---------------------------------------------------------------- writing
class MacWriter : public VideoWriter
{
public:
    ~MacWriter() override
    {
        if (writer != nil && writer.status == AVAssetWriterStatusWriting) [writer cancelWriting];
        if (format != nullptr) CFRelease (format);
        [adaptor release]; [video release]; [audio release]; [writer release];
    }
    bool start (const juce::File& file, int w, int h, int fps, int rate, juce::String& error)
    {
        @autoreleasepool
        {
            width = w; height = h; sampleRate = rate;
            file.deleteFile();
            NSError* err = nil;
            writer = [[AVAssetWriter alloc] initWithURL: [NSURL fileURLWithPath: ns (file.getFullPathName())] fileType: AVFileTypeMPEG4 error: &err];
            if (writer == nil) { error = text (err.localizedDescription); return false; }
            video = [[AVAssetWriterInput alloc] initWithMediaType: AVMediaTypeVideo outputSettings: @{
                AVVideoCodecKey: AVVideoCodecTypeH264, AVVideoWidthKey: @(w), AVVideoHeightKey: @(h),
                AVVideoCompressionPropertiesKey: @{ AVVideoAverageBitRateKey: @(w * h * fps / 5), AVVideoMaxKeyFrameIntervalKey: @(fps * 2), AVVideoProfileLevelKey: AVVideoProfileLevelH264HighAutoLevel } }];
            video.expectsMediaDataInRealTime = YES;
            adaptor = [[AVAssetWriterInputPixelBufferAdaptor alloc] initWithAssetWriterInput: video sourcePixelBufferAttributes: @{
                (NSString*) kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA), (NSString*) kCVPixelBufferWidthKey: @(w), (NSString*) kCVPixelBufferHeightKey: @(h) }];
            audio = [[AVAssetWriterInput alloc] initWithMediaType: AVMediaTypeAudio outputSettings: @{
                AVFormatIDKey: @(kAudioFormatMPEG4AAC), AVSampleRateKey: @(rate > 48000 ? 48000 : rate), AVNumberOfChannelsKey: @2, AVEncoderBitRateKey: @192000 }];
            audio.expectsMediaDataInRealTime = YES;
            [writer addInput: video];
            [writer addInput: audio];
            AudioStreamBasicDescription d = {};
            d.mSampleRate = rate; d.mFormatID = kAudioFormatLinearPCM; d.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
            d.mChannelsPerFrame = 2; d.mBitsPerChannel = 32; d.mFramesPerPacket = 1; d.mBytesPerFrame = d.mBytesPerPacket = 8;
            if (CMAudioFormatDescriptionCreate (kCFAllocatorDefault, &d, 0, nullptr, 0, nullptr, nullptr, &format) != noErr) { error = "Audio format"; return false; }
            if (! [writer startWriting]) { error = text (writer.error.localizedDescription); return false; }
            [writer startSessionAtSourceTime: kCMTimeZero];
            return true;
        }
    }
    static bool waitFor (AVAssetWriterInput* in) { for (int i = 0; i < 400 && ! in.readyForMoreMediaData; ++i) juce::Thread::sleep (2); return in.readyForMoreMediaData; }

    bool addFrame (const juce::uint8* px, double seconds) override
    {
        @autoreleasepool
        {
            const CMTime at = CMTimeMakeWithSeconds (seconds, 90000);
            if (CMTIME_IS_VALID (last) && CMTimeCompare (at, last) <= 0) return true;
            if (writer.status != AVAssetWriterStatusWriting || ! waitFor (video)) return false;
            CVPixelBufferRef pb = nullptr;
            if (CVPixelBufferPoolCreatePixelBuffer (kCFAllocatorDefault, adaptor.pixelBufferPool, &pb) != kCVReturnSuccess) return false;
            CVPixelBufferLockBaseAddress (pb, 0);
            auto* dst = (juce::uint8*) CVPixelBufferGetBaseAddress (pb);
            const auto stride = CVPixelBufferGetBytesPerRow (pb);
            for (int y = 0; y < height; ++y) memcpy (dst + (size_t) y * stride, px + (size_t) y * (size_t) width * 4, (size_t) width * 4);
            CVPixelBufferUnlockBaseAddress (pb, 0);
            const bool ok = [adaptor appendPixelBuffer: pb withPresentationTime: at];
            CVPixelBufferRelease (pb);
            last = at;
            return ok;
        }
    }
    bool addAudio (const float* data, int frames, juce::int64 first) override
    {
        @autoreleasepool
        {
            if (frames <= 0) return true;
            if (writer.status != AVAssetWriterStatusWriting || ! waitFor (audio)) return false;
            const size_t bytes = (size_t) frames * 8;
            CMBlockBufferRef block = nullptr;
            if (CMBlockBufferCreateWithMemoryBlock (kCFAllocatorDefault, nullptr, bytes, kCFAllocatorDefault, nullptr, 0, bytes, kCMBlockBufferAssureMemoryNowFlag, &block) != noErr) return false;
            CMBlockBufferReplaceDataBytes (data, block, 0, bytes);
            CMSampleBufferRef sample = nullptr;
            const auto st = CMAudioSampleBufferCreateReadyWithPacketDescriptions (kCFAllocatorDefault, block, format, frames, CMTimeMake (first, sampleRate), nullptr, &sample);
            CFRelease (block);
            if (st != noErr) return false;
            const bool ok = [audio appendSampleBuffer: sample];
            CFRelease (sample);
            return ok;
        }
    }
    bool finish (juce::String& error) override
    {
        @autoreleasepool
        {
            if (writer.status == AVAssetWriterStatusWriting)
            {
                [video markAsFinished];
                [audio markAsFinished];
                dispatch_semaphore_t sem = dispatch_semaphore_create (0);
                [writer finishWritingWithCompletionHandler: ^{ dispatch_semaphore_signal (sem); }];
                dispatch_semaphore_wait (sem, dispatch_time (DISPATCH_TIME_NOW, 60ll * NSEC_PER_SEC));
                dispatch_release (sem);
            }
            if (writer.status != AVAssetWriterStatusCompleted) { error = writer.error != nil ? text (writer.error.localizedDescription) : juce::String ("The video could not be finished."); return false; }
            return true;
        }
    }
private:
    AVAssetWriter* writer = nil;
    AVAssetWriterInput* video = nil;
    AVAssetWriterInput* audio = nil;
    AVAssetWriterInputPixelBufferAdaptor* adaptor = nil;
    CMAudioFormatDescriptionRef format = nullptr;
    CMTime last = kCMTimeInvalid;
    int width = 0, height = 0, sampleRate = 48000;
};

std::unique_ptr<VideoWriter> VideoWriter::create (const juce::File& f, int w, int h, int fps, int rate, juce::String& error)
{
    auto v = std::make_unique<MacWriter>();
    if (! v->start (f, w, h, fps, rate, error)) return {};
    return v;
}
} // namespace canopy
#endif
