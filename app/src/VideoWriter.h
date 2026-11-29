// Video files for the music video maker, made with each platform's own (free) encoders:
//   macOS / iOS: MP4, H.264 video + AAC audio (AVFoundation)
//   Windows:     MP4, H.264 video + AAC audio (Media Foundation)
//   elsewhere:   AVI, Motion-JPEG video + PCM audio (built in; plays in VLC and most editors)
#pragma once

#include <juce_graphics/juce_graphics.h>

#include <memory>

#include "ynot/media.hpp"

namespace ynotapp {

enum class VideoCodec { H264, HEVC, ProRes422, ProRes4444 };
juce::String videoCodecName(VideoCodec c);   // "H.264", "HEVC (H.265)", "Apple ProRes 422"...
std::vector<VideoCodec> availableVideoCodecs();  // what this computer can encode
// H.264 tops out around 4K; bigger frames need HEVC or ProRes.
bool codecSupportsSize(VideoCodec c, int width, int height);
juce::String videoFileExtension(VideoCodec c);  // ".mp4" (H.264/HEVC) or ".mov" (ProRes)

struct VideoSpec {
    VideoCodec codec = VideoCodec::H264;
    int width = 1080, height = 1920;
    int fps = 30;
    int videoKbps = 16000;                 // H.264 bit rate (social platforms re-encode; keep it generous)
    const ynot::AudioBuffer* audio = nullptr;  // the soundtrack (stereo), written alongside the frames
};

class VideoWriter {
public:
    virtual ~VideoWriter() = default;
    // Frames in order; each is width x height (ARGB). Audio is interleaved automatically.
    virtual bool writeFrame(const juce::Image& frame) = 0;
    // Writes the rest of the audio and closes the file.
    virtual bool finish() = 0;
    juce::String error;
};

// Reads a finished file back (tests): duration, picture size, whether it has sound.
struct VideoProbe {
    bool ok = false;
    double seconds = 0;
    int width = 0, height = 0;
    bool hasAudio = false;
};
VideoProbe probeVideoFile(const juce::File& file);
VideoProbe probeAviFile(const juce::File& file);
#if JUCE_MAC || JUCE_IOS
VideoProbe probeAppleVideoFile(const juce::File& file);
#endif
#if JUCE_WINDOWS
VideoProbe probeWindowsVideoFile(const juce::File& file);
#endif

juce::String videoFileExtension();  // for H.264: ".mp4" where the platform encodes it, else ".avi"
juce::String videoFormatName();     // "MP4 (H.264 + AAC)" ...
std::unique_ptr<VideoWriter> openVideoWriter(const juce::File& file, const VideoSpec& spec, juce::String& error);

// Platform writers (VideoWriterApple.mm, VideoWriterWindows.cpp); the AVI writer is everywhere.
std::unique_ptr<VideoWriter> openAviWriter(const juce::File& file, const VideoSpec& spec, juce::String& error);
#if JUCE_MAC || JUCE_IOS
std::unique_ptr<VideoWriter> openAppleVideoWriter(const juce::File& file, const VideoSpec& spec, juce::String& error);
#endif
#if JUCE_WINDOWS
std::unique_ptr<VideoWriter> openWindowsVideoWriter(const juce::File& file, const VideoSpec& spec, juce::String& error);
#endif

}  // namespace ynotapp
