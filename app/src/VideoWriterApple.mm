// MP4 (H.264 + AAC) with AVFoundation: Apple's own encoders, hardware-accelerated on Apple
// silicon, free, and nothing leaves the device.
#include "VideoWriter.h"

#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace ynotapp {
namespace {

class AppleVideoWriter : public VideoWriter {
public:
    AppleVideoWriter(const juce::File& f, const VideoSpec& s) : file_(f), spec_(s) {}

    ~AppleVideoWriter() override {
        {
            std::lock_guard<std::mutex> lock(m_);
            noMoreFrames_ = true;
            for (auto& f : frames_) CVPixelBufferRelease(f.px);
            frames_.clear();
        }
        cv_.notify_all();
        if (writer_ && writer_.status == AVAssetWriterStatusWriting) [writer_ cancelWriting];
        // Let the pull blocks see the end before this object goes away.
        if (videoQueue_) dispatch_sync(videoQueue_, ^{});
        if (audioQueue_) dispatch_sync(audioQueue_, ^{});
        if (audioFormat_) CFRelease(audioFormat_);
    }

    bool open(juce::String& err) {
        @autoreleasepool {
            NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:file_.getFullPathName().toRawUTF8()]];
            NSError* e = nil;
            const bool prores = spec_.codec == VideoCodec::ProRes422 || spec_.codec == VideoCodec::ProRes4444;
            writer_ = [[AVAssetWriter alloc] initWithURL:url fileType:(prores ? AVFileTypeQuickTimeMovie : AVFileTypeMPEG4)
                                                   error:&e];
            if (!writer_) {
                err = "Couldn't create the video file.";
                return false;
            }
            writer_.shouldOptimizeForNetworkUse = YES;  // "fast start": plays while uploading/streaming
            NSMutableDictionary* video = [@{
                AVVideoWidthKey : @(spec_.width),
                AVVideoHeightKey : @(spec_.height),
                // Standard HD colour (Rec. 709), so phones and players show the grade as made.
                AVVideoColorPropertiesKey : @{
                    AVVideoColorPrimariesKey : AVVideoColorPrimaries_ITU_R_709_2,
                    AVVideoTransferFunctionKey : AVVideoTransferFunction_ITU_R_709_2,
                    AVVideoYCbCrMatrixKey : AVVideoYCbCrMatrix_ITU_R_709_2,
                },
            } mutableCopy];
            switch (spec_.codec) {
                case VideoCodec::H264:
                    video[AVVideoCodecKey] = AVVideoCodecTypeH264;
                    video[AVVideoCompressionPropertiesKey] = @{
                        AVVideoAverageBitRateKey : @(spec_.videoKbps * 1000),
                        AVVideoProfileLevelKey : AVVideoProfileLevelH264HighAutoLevel,
                        AVVideoMaxKeyFrameIntervalKey : @(spec_.fps * 2),
                        AVVideoExpectedSourceFrameRateKey : @(spec_.fps),
                    };
                    break;
                case VideoCodec::HEVC:
                    video[AVVideoCodecKey] = AVVideoCodecTypeHEVC;
                    video[AVVideoCompressionPropertiesKey] = @{
                        AVVideoAverageBitRateKey : @(spec_.videoKbps * 1000),
                        AVVideoMaxKeyFrameIntervalKey : @(spec_.fps * 2),
                        AVVideoExpectedSourceFrameRateKey : @(spec_.fps),
                    };
                    break;
                case VideoCodec::ProRes422: video[AVVideoCodecKey] = AVVideoCodecTypeAppleProRes422; break;
                case VideoCodec::ProRes4444: video[AVVideoCodecKey] = AVVideoCodecTypeAppleProRes4444; break;
            }
            videoIn_ = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo outputSettings:video];
            videoIn_.expectsMediaDataInRealTime = NO;
            NSDictionary* pb = @{
                (id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA),
                (id)kCVPixelBufferWidthKey : @(spec_.width),
                (id)kCVPixelBufferHeightKey : @(spec_.height),
            };
            adaptor_ = [AVAssetWriterInputPixelBufferAdaptor assetWriterInputPixelBufferAdaptorWithAssetWriterInput:videoIn_
                                                                                        sourcePixelBufferAttributes:pb];
            if (![writer_ canAddInput:videoIn_]) {
                err = "This Mac can't encode H.264 at this size.";
                return false;
            }
            [writer_ addInput:videoIn_];
            const auto* a = spec_.audio;
            if (a && a->frames() > 0) {
                const double rate = a->sampleRate >= 47999 ? 48000.0 : 44100.0;
                NSDictionary* aac = @{
                    AVFormatIDKey : @(kAudioFormatMPEG4AAC),
                    AVSampleRateKey : @(rate),
                    AVNumberOfChannelsKey : @2,
                    AVEncoderBitRateKey : @256000,
                };
                audioIn_ = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeAudio outputSettings:aac];
                audioIn_.expectsMediaDataInRealTime = NO;
                AudioStreamBasicDescription asbd{};
                asbd.mSampleRate = a->sampleRate;
                asbd.mFormatID = kAudioFormatLinearPCM;
                asbd.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
                asbd.mChannelsPerFrame = 2;
                asbd.mBitsPerChannel = 32;
                asbd.mBytesPerFrame = 8;
                asbd.mFramesPerPacket = 1;
                asbd.mBytesPerPacket = 8;
                if (CMAudioFormatDescriptionCreate(kCFAllocatorDefault, &asbd, 0, nullptr, 0, nullptr, nullptr,
                                                   &audioFormat_) != noErr ||
                    ![writer_ canAddInput:audioIn_]) {
                    err = "This Mac's AAC encoder refused the audio.";
                    return false;
                }
                [writer_ addInput:audioIn_];
            }
            if (![writer_ startWriting]) {
                err = "Couldn't start writing the video.";
                return false;
            }
            [writer_ startSessionAtSourceTime:kCMTimeZero];
            startPulling();
            return true;
        }
    }

    // Apple's pull model: each input asks for data on its own queue when it's ready, so sound
    // and picture never wait on each other (feeding both from one thread can deadlock,
    // especially with a software encoder). writeFrame queues frames for the video input.
    void startPulling() {
        videoQueue_ = dispatch_queue_create("ynot.video.frames", DISPATCH_QUEUE_SERIAL);
        audioQueue_ = dispatch_queue_create("ynot.video.audio", DISPATCH_QUEUE_SERIAL);
        AppleVideoWriter* self = this;
        [videoIn_ requestMediaDataWhenReadyOnQueue:videoQueue_
                                        usingBlock:^{
                                            self->pullVideo();
                                        }];
        if (audioIn_) {
            [audioIn_ requestMediaDataWhenReadyOnQueue:audioQueue_
                                            usingBlock:^{
                                                self->pullAudio();
                                            }];
        } else {
            audioDone_ = true;
        }
    }

    bool writeFrame(const juce::Image& frame) override {
        @autoreleasepool {
            if (failed()) return fail("The video encoder failed.");
            CVPixelBufferRef px = nullptr;
            if (CVPixelBufferCreate(kCFAllocatorDefault, static_cast<size_t>(spec_.width), static_cast<size_t>(spec_.height),
                                    kCVPixelFormatType_32BGRA, (__bridge CFDictionaryRef) @{(id)kCVPixelBufferIOSurfacePropertiesKey : @{}},
                                    &px) != kCVReturnSuccess || !px)
                return fail("Out of memory while making the video.");
            CVPixelBufferLockBaseAddress(px, 0);
            auto* dst = static_cast<uint8_t*>(CVPixelBufferGetBaseAddress(px));
            const size_t dstStride = CVPixelBufferGetBytesPerRow(px);
            {
                const juce::Image::BitmapData src(frame, juce::Image::BitmapData::readOnly);
                // JUCE's ARGB is BGRA in memory on Apple CPUs: rows copy straight across.
                for (int y = 0; y < spec_.height && y < src.height; ++y)
                    std::memcpy(dst + static_cast<size_t>(y) * dstStride, src.getLinePointer(y),
                                static_cast<size_t>(std::min(spec_.width, src.width)) * 4);
            }
            CVPixelBufferUnlockBaseAddress(px, 0);
            std::unique_lock<std::mutex> lock(m_);
            // Back-pressure: a few frames may wait for the encoder, no more.
            while (!cv_.wait_for(lock, std::chrono::milliseconds(100), [this] { return frames_.size() < 4 || failed(); })) {
            }
            if (failed()) {
                CVPixelBufferRelease(px);
                return fail("The video encoder failed.");
            }
            frames_.push_back({px, queued_++});
            cv_.notify_all();
            return true;
        }
    }

    bool finish() override {
        {
            std::lock_guard<std::mutex> lock(m_);
            noMoreFrames_ = true;
        }
        cv_.notify_all();
        {
            std::unique_lock<std::mutex> lock(m_);
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(10);
            while (!cv_.wait_for(lock, std::chrono::milliseconds(100), [this] { return (videoDone_ && audioDone_) || failed(); }))
                if (std::chrono::steady_clock::now() > deadline) return fail("The video encoder stopped responding.");
        }
        if (failed()) return fail("The video couldn't be finished.");
        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        [writer_ finishWritingWithCompletionHandler:^{ dispatch_semaphore_signal(done); }];
        dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 300 * NSEC_PER_SEC));
        if (writer_.status != AVAssetWriterStatusCompleted) return fail("The video couldn't be finished.");
        return true;
    }

private:
    struct QueuedFrame {
        CVPixelBufferRef px;
        int64_t index;
    };

    bool failed() const { return writer_.status == AVAssetWriterStatusFailed || writer_.status == AVAssetWriterStatusCancelled; }

    bool fail(const juce::String& e) {
        error = e;
        if (writer_.error) error << " (" << juce::String(writer_.error.localizedDescription.UTF8String) << ")";
        return false;
    }

    void pullVideo() {
        while (videoIn_.readyForMoreMediaData && !videoDone_) {
            QueuedFrame f{nullptr, 0};
            {
                std::unique_lock<std::mutex> lock(m_);
                while (!cv_.wait_for(lock, std::chrono::milliseconds(100),
                                     [this] { return !frames_.empty() || noMoreFrames_ || failed(); })) {
                }
                if (frames_.empty()) {
                    if (!failed()) [videoIn_ markAsFinished];
                    videoDone_ = true;
                    cv_.notify_all();
                    return;
                }
                f = frames_.front();
                frames_.pop_front();
            }
            cv_.notify_all();
            const BOOL ok = [adaptor_ appendPixelBuffer:f.px withPresentationTime:CMTimeMake(f.index, spec_.fps)];
            CVPixelBufferRelease(f.px);
            if (!ok) {
                std::lock_guard<std::mutex> lock(m_);
                videoDone_ = true;
                cv_.notify_all();
                return;
            }
        }
    }

    void audioFinished() {
        std::lock_guard<std::mutex> lock(m_);
        audioDone_ = true;
        cv_.notify_all();
    }

    void pullAudio() {
        const auto* a = spec_.audio;
        const int ch = std::max(1, a->channels);
        const int64_t total = a->frames();
        while (audioIn_.readyForMoreMediaData && !audioDone_) {
            if (audioPos_ >= total || failed()) {
                if (!failed()) [audioIn_ markAsFinished];
                std::lock_guard<std::mutex> lock(m_);
                audioDone_ = true;
                cv_.notify_all();
                return;
            }
            const int64_t n = std::min<int64_t>(4096, total - audioPos_);
            CMBlockBufferRef block = nullptr;
            const size_t bytes = static_cast<size_t>(n) * 8;
            if (CMBlockBufferCreateWithMemoryBlock(kCFAllocatorDefault, nullptr, bytes, kCFAllocatorDefault, nullptr, 0,
                                                   bytes, kCMBlockBufferAssureMemoryNowFlag, &block) != noErr)
                return audioFinished();
            std::vector<float> tmp(static_cast<size_t>(n) * 2);
            for (int64_t i = 0; i < n; ++i)
                for (int c = 0; c < 2; ++c)
                    tmp[static_cast<size_t>(i * 2 + c)] = a->samples[static_cast<size_t>((audioPos_ + i) * ch + std::min(c, ch - 1))];
            CMBlockBufferReplaceDataBytes(tmp.data(), block, 0, bytes);
            CMSampleBufferRef sample = nullptr;
            const OSStatus st = CMAudioSampleBufferCreateReadyWithPacketDescriptions(
                kCFAllocatorDefault, block, audioFormat_, static_cast<CMItemCount>(n),
                CMTimeMake(audioPos_, static_cast<int32_t>(a->sampleRate)), nullptr, &sample);
            CFRelease(block);
            if (st != noErr || !sample) return audioFinished();
            const BOOL ok = [audioIn_ appendSampleBuffer:sample];
            CFRelease(sample);
            if (!ok) return audioFinished();
            audioPos_ += n;
        }
        if (failed()) {
            std::lock_guard<std::mutex> lock(m_);
            audioDone_ = true;
            cv_.notify_all();
        }
    }

    juce::File file_;
    VideoSpec spec_;
    AVAssetWriter* writer_ = nil;
    AVAssetWriterInput* videoIn_ = nil;
    AVAssetWriterInput* audioIn_ = nil;
    AVAssetWriterInputPixelBufferAdaptor* adaptor_ = nil;
    CMAudioFormatDescriptionRef audioFormat_ = nullptr;
    int64_t audioPos_ = 0;
    int64_t queued_ = 0;
    std::mutex m_;
    std::condition_variable cv_;
    std::deque<QueuedFrame> frames_;
    bool noMoreFrames_ = false;
    std::atomic<bool> videoDone_{false}, audioDone_{false};
    dispatch_queue_t videoQueue_ = nil, audioQueue_ = nil;
};

}  // namespace

VideoProbe probeAppleVideoFile(const juce::File& file) {
    VideoProbe p;
    @autoreleasepool {
        NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:file.getFullPathName().toRawUTF8()]];
        AVURLAsset* asset = [AVURLAsset URLAssetWithURL:url options:nil];
        p.seconds = CMTimeGetSeconds(asset.duration);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        NSArray* video = [asset tracksWithMediaType:AVMediaTypeVideo];
        NSArray* audio = [asset tracksWithMediaType:AVMediaTypeAudio];
#pragma clang diagnostic pop
        if (video.count > 0) {
            const CGSize sz = [(AVAssetTrack*)video[0] naturalSize];
            p.width = static_cast<int>(sz.width);
            p.height = static_cast<int>(sz.height);
        }
        p.hasAudio = audio.count > 0;
        p.ok = video.count > 0 && p.seconds > 0;
    }
    return p;
}

std::unique_ptr<VideoWriter> openAppleVideoWriter(const juce::File& file, const VideoSpec& spec, juce::String& error) {
    auto w = std::make_unique<AppleVideoWriter>(file, spec);
    if (!w->open(error)) return nullptr;
    return w;
}

}  // namespace ynotapp
