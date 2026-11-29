#include "MovieReader.h"

#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>

#include <algorithm>

namespace ynotapp {
namespace {

class AppleMovieReader : public MovieReader {
public:
    bool open(const juce::File& f, juce::String& err) {
        @autoreleasepool {
            NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:f.getFullPathName().toRawUTF8()]];
            asset_ = [AVURLAsset URLAssetWithURL:url options:@{AVURLAssetPreferPreciseDurationAndTimingKey : @YES}];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            NSArray* tracks = [asset_ tracksWithMediaType:AVMediaTypeVideo];
#pragma clang diagnostic pop
            if (tracks.count == 0) {
                err = "This file has no video this Mac can read.";
                return false;
            }
            track_ = tracks[0];
            const CGSize sz = CGSizeApplyAffineTransform(track_.naturalSize, track_.preferredTransform);
            width = static_cast<int>(std::abs(sz.width));
            height = static_cast<int>(std::abs(sz.height));
            fps = track_.nominalFrameRate > 0 ? track_.nominalFrameRate : 30;
            duration = CMTimeGetSeconds(asset_.duration);
            if (width <= 0 || height <= 0 || !(duration > 0)) {
                err = "This video's format isn't supported on this Mac.";
                return false;
            }
            return startAt(0, err);
        }
    }

    bool frameAt(double t, juce::Image& out) override {
        @autoreleasepool {
            t = std::clamp(t, 0.0, std::max(0.0, duration - 0.001));
            // Seek when going backwards or jumping far ahead; otherwise decode forward.
            if (!reader_ || t + 1e-4 < currentTime_ - 1.0 / fps || t > currentTime_ + 2.0) {
                juce::String e;
                if (!startAt(std::max(0.0, t - 0.05), e)) return false;
            }
            while (reader_.status == AVAssetReaderStatusReading) {
                if (havePending_ && pendingTime_ > t + 1e-4) break;  // the next frame is in the future
                if (havePending_) {
                    current_ = pending_;
                    currentTime_ = pendingTime_;
                    hasCurrent_ = true;
                    havePending_ = false;
                }
                CMSampleBufferRef sb = [output_ copyNextSampleBuffer];
                if (!sb) break;
                pendingTime_ = CMTimeGetSeconds(CMSampleBufferGetPresentationTimeStamp(sb));
                copyFrame(sb, pending_);
                CFRelease(sb);
                havePending_ = true;
            }
            if (havePending_ && pendingTime_ <= t + 1e-4) {
                current_ = pending_;
                currentTime_ = pendingTime_;
                hasCurrent_ = true;
                havePending_ = false;
            }
            if (!hasCurrent_ && havePending_) {  // asked before the first frame: show it
                current_ = pending_;
                hasCurrent_ = true;
            }
            if (!hasCurrent_) return false;
            out = current_;
            return true;
        }
    }

    ynot::AudioBuffer readAudio(double maxSeconds) override {
        ynot::AudioBuffer a;
        a.sampleRate = 48000;
        a.channels = 2;
        @autoreleasepool {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            NSArray* tracks = [asset_ tracksWithMediaType:AVMediaTypeAudio];
#pragma clang diagnostic pop
            if (tracks.count == 0) return a;
            NSError* e = nil;
            AVAssetReader* reader = [[AVAssetReader alloc] initWithAsset:asset_ error:&e];
            if (!reader) return a;
            NSDictionary* settings = @{
                AVFormatIDKey : @(kAudioFormatLinearPCM),
                AVSampleRateKey : @48000,
                AVNumberOfChannelsKey : @2,
                AVLinearPCMBitDepthKey : @32,
                AVLinearPCMIsFloatKey : @YES,
                AVLinearPCMIsNonInterleaved : @NO,
                AVLinearPCMIsBigEndianKey : @NO,
            };
            AVAssetReaderTrackOutput* out = [AVAssetReaderTrackOutput assetReaderTrackOutputWithTrack:tracks[0] outputSettings:settings];
            [reader addOutput:out];
            [reader startReading];
            const auto maxFrames = static_cast<size_t>(maxSeconds * 48000);
            while (a.samples.size() / 2 < maxFrames) {
                CMSampleBufferRef sb = [out copyNextSampleBuffer];
                if (!sb) break;
                CMBlockBufferRef bb = CMSampleBufferGetDataBuffer(sb);
                const size_t len = CMBlockBufferGetDataLength(bb);
                const size_t old = a.samples.size();
                a.samples.resize(old + len / sizeof(float));
                CMBlockBufferCopyDataBytes(bb, 0, len, a.samples.data() + old);
                CFRelease(sb);
            }
            [reader cancelReading];
            if (a.samples.size() / 2 > maxFrames) a.samples.resize(maxFrames * 2);
        }
        return a;
    }

private:
    bool startAt(double t, juce::String& err) {
        if (reader_) [reader_ cancelReading];
        NSError* e = nil;
        reader_ = [[AVAssetReader alloc] initWithAsset:asset_ error:&e];
        if (!reader_) {
            err = "This Mac can't decode this video.";
            return false;
        }
        reader_.timeRange = CMTimeRangeMake(CMTimeMakeWithSeconds(t, 600), kCMTimePositiveInfinity);
        output_ = [AVAssetReaderTrackOutput assetReaderTrackOutputWithTrack:track_
                                                             outputSettings:@{(id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA)}];
        output_.alwaysCopiesSampleData = NO;
        [reader_ addOutput:output_];
        if (![reader_ startReading]) {
            err = "This Mac can't decode this video's codec.";
            return false;
        }
        hasCurrent_ = havePending_ = false;
        currentTime_ = t;
        return true;
    }

    void copyFrame(CMSampleBufferRef sb, juce::Image& dst) {
        CVImageBufferRef px = CMSampleBufferGetImageBuffer(sb);
        if (!px) return;
        CVPixelBufferLockBaseAddress(px, kCVPixelBufferLock_ReadOnly);
        const int w = static_cast<int>(CVPixelBufferGetWidth(px)), h = static_cast<int>(CVPixelBufferGetHeight(px));
        const auto* src = static_cast<const uint8_t*>(CVPixelBufferGetBaseAddress(px));
        const size_t stride = CVPixelBufferGetBytesPerRow(px);
        juce::Image raw(juce::Image::ARGB, w, h, false, juce::SoftwareImageType());
        {
            juce::Image::BitmapData bd(raw, juce::Image::BitmapData::writeOnly);
            for (int y = 0; y < h; ++y) {
                auto* row = bd.getLinePointer(y);
                std::memcpy(row, src + static_cast<size_t>(y) * stride, static_cast<size_t>(w) * 4);
                for (int x = 0; x < w; ++x) row[x * 4 + 3] = 255;  // opaque
            }
        }
        CVPixelBufferUnlockBaseAddress(px, kCVPixelBufferLock_ReadOnly);
        // Phone videos are often stored sideways with a rotation flag: apply it.
        const CGAffineTransform t = track_.preferredTransform;
        if (t.b != 0 || t.c != 0 || t.a < 0 || t.d < 0) {
            juce::Image rot(juce::Image::ARGB, width, height, false, juce::SoftwareImageType());
            juce::Graphics g(rot);
            const auto at = juce::AffineTransform(static_cast<float>(t.a), static_cast<float>(t.c), 0,
                                                  static_cast<float>(t.b), static_cast<float>(t.d), 0);
            // Map the rotated frame back into view.
            const auto bounds = raw.getBounds().toFloat().transformedBy(at);
            g.drawImageTransformed(raw, at.translated(-bounds.getX(), -bounds.getY()));
            dst = rot;
        } else {
            dst = raw;
        }
    }

    AVURLAsset* asset_ = nil;
    AVAssetTrack* track_ = nil;
    AVAssetReader* reader_ = nil;
    AVAssetReaderTrackOutput* output_ = nil;
    juce::Image current_, pending_;
    double currentTime_ = 0, pendingTime_ = 0;
    bool hasCurrent_ = false, havePending_ = false;
};

}  // namespace

std::unique_ptr<MovieReader> openAppleMovie(const juce::File& file, juce::String& error) {
    auto r = std::make_unique<AppleMovieReader>();
    if (!r->open(file, error)) return nullptr;
    return r;
}

}  // namespace ynotapp
