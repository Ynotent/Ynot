// Reads imported video files frame by frame, using the computer's own decoders:
//   macOS / iOS: AVFoundation (MP4, MOV, M4V... with H.264, HEVC, ProRes, MPEG-4 and others)
//   Windows:     Media Foundation (MP4, MOV, M4V, WMV, AVI... with the codecs Windows has)
// Other platforms can't import video yet.
#pragma once

#include <juce_graphics/juce_graphics.h>

#include <memory>

#include "ynot/media.hpp"

namespace ynotapp {

class MovieReader {
public:
    virtual ~MovieReader() = default;
    double duration = 0, fps = 30;
    int width = 0, height = 0;
    // The frame showing at `seconds` (the last frame at or before it) into `out` (resized to
    // the movie's size, ARGB). Fast when called with increasing times; seeks otherwise.
    virtual bool frameAt(double seconds, juce::Image& out) = 0;
    // The movie's sound (stereo, 48 kHz), up to maxSeconds, for syncing it to the song.
    virtual ynot::AudioBuffer readAudio(double maxSeconds) = 0;
};

std::unique_ptr<MovieReader> openMovie(const juce::File& file, juce::String& error);
bool isVideoFile(const juce::File& f);
juce::String videoImportPatterns();  // "*.mp4;*.mov;..."

#if JUCE_MAC || JUCE_IOS
std::unique_ptr<MovieReader> openAppleMovie(const juce::File& file, juce::String& error);
#endif
#if JUCE_WINDOWS
std::unique_ptr<MovieReader> openWindowsMovie(const juce::File& file, juce::String& error);
#endif

}  // namespace ynotapp
