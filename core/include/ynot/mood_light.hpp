// Mood light: colour and light that move with the music, shown behind the tracks or full
// screen. Pure functions of the beat position, the music's level and the time, so the look is
// the same on every device and can be tested.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace ynot {

enum class MoodStyle { Chill, Warm, Club, Sunset, Ocean, Forest, Neon, Ultraviolet };
enum class MoodMotion {
    Beat,    // pulses on every beat (stronger on the downbeat), colours change each bar
    Steady,  // slow drifting colours, ignores the beat
};

struct MoodRgb {
    float r = 0, g = 0, b = 0;  // 0..1
};

struct MoodFrame {
    std::array<MoodRgb, 3> colours;  // main, second, accent
    float brightness = 0.5f;         // 0..1 overall light
    float pulse = 0;                 // 0..1 beat flash (0 in Steady)
    float swirl = 0;                 // radians: slow rotation of the light
    float drift = 0;                 // seconds-based phase for moving blobs
};

const std::vector<std::pair<MoodStyle, std::string>>& moodStyles();  // with display names
std::string moodStyleId(MoodStyle s);                                // "chill"...
MoodStyle moodStyleFromId(const std::string& id);                    // unknown: Chill

// `seconds`: wall-clock time (for drifting); `beats`: song position in beats (fractional);
// `level`: the music's loudness 0..1 (smoothed by the caller); `playing`: transport running.
MoodFrame moodFrame(MoodStyle style, MoodMotion motion, double seconds, double beats, int beatsPerBar, double level,
                    bool playing);

}  // namespace ynot
