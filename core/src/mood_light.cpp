#include "ynot/mood_light.hpp"

#include <algorithm>
#include <cmath>

namespace ynot {

namespace {
MoodRgb hex(uint32_t v) {
    return {static_cast<float>((v >> 16) & 0xff) / 255.f, static_cast<float>((v >> 8) & 0xff) / 255.f,
            static_cast<float>(v & 0xff) / 255.f};
}
// Four colours per mood; frames pick a rotating window of three.
const std::array<MoodRgb, 4>& palette(MoodStyle s) {
    static const std::array<MoodRgb, 4> chill{hex(0x3a3aff), hex(0x7c5cff), hex(0x2bd9c8), hex(0x1b6dd1)};
    static const std::array<MoodRgb, 4> warm{hex(0xff7a1a), hex(0xff3d5a), hex(0xffc247), hex(0xd1345b)};
    static const std::array<MoodRgb, 4> club{hex(0xff1fd1), hex(0x00e5ff), hex(0x7a00ff), hex(0x00ff88)};
    static const std::array<MoodRgb, 4> sunset{hex(0xff5e62), hex(0xff9966), hex(0x8e44ad), hex(0xffd36e)};
    static const std::array<MoodRgb, 4> ocean{hex(0x0077b6), hex(0x00b4d8), hex(0x90e0ef), hex(0x023e8a)};
    static const std::array<MoodRgb, 4> forest{hex(0x2d6a4f), hex(0x95d5b2), hex(0xb7e4c7), hex(0x40916c)};
    static const std::array<MoodRgb, 4> neon{hex(0x39ff14), hex(0xff073a), hex(0xfffb00), hex(0x0ff0fc)};
    // Blacklight: deep violet with fluorescent pink, UV blue and glow-green accents.
    static const std::array<MoodRgb, 4> uv{hex(0x9d00ff), hex(0xff00c8), hex(0x3d5afe), hex(0x39ff14)};
    switch (s) {
        case MoodStyle::Chill: return chill;
        case MoodStyle::Warm: return warm;
        case MoodStyle::Club: return club;
        case MoodStyle::Sunset: return sunset;
        case MoodStyle::Ocean: return ocean;
        case MoodStyle::Forest: return forest;
        case MoodStyle::Neon: return neon;
        case MoodStyle::Ultraviolet: return uv;
    }
    return chill;
}
MoodRgb mix(const MoodRgb& a, const MoodRgb& b, float t) {
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}
float smooth(float t) { return t * t * (3.f - 2.f * t); }
}  // namespace

const std::vector<std::pair<MoodStyle, std::string>>& moodStyles() {
    static const std::vector<std::pair<MoodStyle, std::string>> v = {
        {MoodStyle::Chill, "Chill (blue and violet)"}, {MoodStyle::Warm, "Warm (orange and red)"},
        {MoodStyle::Club, "Club (neon pink and cyan)"}, {MoodStyle::Sunset, "Sunset"},
        {MoodStyle::Ocean, "Ocean"}, {MoodStyle::Forest, "Forest"}, {MoodStyle::Neon, "Neon (bright, high energy)"},
        {MoodStyle::Ultraviolet, "Ultraviolet (blacklight and fluorescent neon)"}};
    return v;
}

std::string moodStyleId(MoodStyle s) {
    switch (s) {
        case MoodStyle::Chill: return "chill";
        case MoodStyle::Warm: return "warm";
        case MoodStyle::Club: return "club";
        case MoodStyle::Sunset: return "sunset";
        case MoodStyle::Ocean: return "ocean";
        case MoodStyle::Forest: return "forest";
        case MoodStyle::Neon: return "neon";
        case MoodStyle::Ultraviolet: return "ultraviolet";
    }
    return "chill";
}

MoodStyle moodStyleFromId(const std::string& id) {
    for (const auto& [s, name] : moodStyles())
        if (moodStyleId(s) == id) return s;
    return MoodStyle::Chill;
}

MoodFrame moodFrame(MoodStyle style, MoodMotion motion, double seconds, double beats, int beatsPerBar, double level,
                    bool playing) {
    const auto& pal = palette(style);
    beatsPerBar = std::max(1, beatsPerBar);
    level = std::clamp(level, 0.0, 1.0);
    MoodFrame f;
    f.drift = static_cast<float>(seconds);
    const bool beat = motion == MoodMotion::Beat && playing;
    // Which colours: Beat moves one step per bar (cross-fading over the first beat), Steady
    // drifts one step every 8 seconds.
    double step;
    if (beat) {
        const double bar = std::floor(std::max(0.0, beats) / beatsPerBar);
        const double intoBar = std::max(0.0, beats) - bar * beatsPerBar;
        step = bar + std::min(1.0, intoBar);  // fade during the first beat of the bar
    } else {
        step = seconds / 8.0;
    }
    const int base = static_cast<int>(std::floor(step));
    const float t = smooth(static_cast<float>(step - std::floor(step)));
    for (int i = 0; i < 3; ++i) {
        const auto& a = pal[static_cast<size_t>((base + i) % 4)];
        const auto& b = pal[static_cast<size_t>((base + i + 1) % 4)];
        f.colours[static_cast<size_t>(i)] = mix(a, b, t);
    }
    if (beat) {
        const double b = std::max(0.0, beats);
        const double frac = b - std::floor(b);
        const bool downbeat = static_cast<int64_t>(std::floor(b)) % beatsPerBar == 0;
        const double decay = style == MoodStyle::Club || style == MoodStyle::Neon || style == MoodStyle::Ultraviolet ? 9.0 : 5.0;  // club: snappier
        f.pulse = static_cast<float>(std::exp(-frac * decay) * (downbeat ? 1.0 : 0.65));
        f.brightness = static_cast<float>(0.4 + 0.45 * level + 0.2 * f.pulse);
        f.swirl = static_cast<float>(b * 0.25);
    } else {
        // Steady (or stopped): a slow breath, brighter when music is playing.
        const double breath = 0.5 + 0.5 * std::sin(seconds * 0.8);
        f.pulse = 0;
        f.brightness = static_cast<float>(playing ? 0.5 + 0.3 * level + 0.08 * breath : 0.5 + 0.12 * breath);
        f.swirl = static_cast<float>(seconds * 0.05);
    }
    f.brightness = std::clamp(f.brightness, 0.f, 1.f);
    return f;
}

}  // namespace ynot
