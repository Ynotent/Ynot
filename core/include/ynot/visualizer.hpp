// Music video maker (on-device, free): turns up to three minutes of the song into per-frame
// features that drive a visualizer — loudness, a 32-band spectrum, beats — and picks colours
// from the song's key and energy. No generative AI and nothing leaves the device; the app
// draws the frames and the platform's own encoder makes the MP4.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "ynot/analysis.hpp"
#include "ynot/media.hpp"

namespace ynot {

inline constexpr double kMaxVideoSeconds = 180.0;  // 3 minutes: a whole song
inline constexpr int kVisualizerBands = 32;

struct VisualFrame {
    float level = 0;   // smoothed loudness, 0..1
    float peak = 0;    // instant peak, 0..1
    float bass = 0;    // low-end energy, 0..1 (drives pulses)
    float beat = 0;    // 1 on a detected beat, decaying to 0 over ~200 ms
    std::array<float, kVisualizerBands> bands{};  // log-spaced 40 Hz..16 kHz, 0..1, smoothed
    std::array<float, 64> wave{};                 // the waveform under this frame, -1..1
};

struct VisualAnalysis {
    double fps = 30;
    std::vector<VisualFrame> frames;
    std::vector<int> beatFrames;  // frames where a beat starts
    KeyEstimate key;
    double bpm = 0;
};

// `audio` is the rendered section (stereo or mono). One frame per 1/fps second.
VisualAnalysis analyzeForVideo(const AudioBuffer& audio, double fps = 30);

struct VideoPalette {
    uint32_t background, primary, secondary, text;  // 0xAARRGGBB
};
// Minor keys get cooler colours, major keys warmer; the tonic turns the hue so songs in
// different keys look different. Busier songs get brighter colours.
VideoPalette paletteForSong(const KeyEstimate& key, double averageLevel);

}  // namespace ynot
