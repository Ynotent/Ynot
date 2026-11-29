#include <cmath>

#include "test.hpp"
#include "ynot/mood_light.hpp"

using namespace ynot;

namespace {
float dist(const MoodRgb& a, const MoodRgb& b) { return std::abs(a.r - b.r) + std::abs(a.g - b.g) + std::abs(a.b - b.b); }
}  // namespace

TEST("mood light: follows the beat: flashes on each beat, strongest on the downbeat, fades between") {
    const auto onDown = moodFrame(MoodStyle::Club, MoodMotion::Beat, 0, 4.0, 4, 0.5, true);
    const auto onBeat2 = moodFrame(MoodStyle::Club, MoodMotion::Beat, 0, 5.0, 4, 0.5, true);
    const auto between = moodFrame(MoodStyle::Club, MoodMotion::Beat, 0, 5.5, 4, 0.5, true);
    CHECK(onDown.pulse > 0.95f);
    CHECK(onBeat2.pulse > 0.5f && onBeat2.pulse < onDown.pulse);
    CHECK(between.pulse < 0.1f);
    CHECK(onDown.brightness > between.brightness);
}

TEST("mood light: colours change from bar to bar; louder music is brighter") {
    const auto bar1 = moodFrame(MoodStyle::Warm, MoodMotion::Beat, 0, 2.5, 4, 0.5, true);
    const auto bar2 = moodFrame(MoodStyle::Warm, MoodMotion::Beat, 0, 6.5, 4, 0.5, true);
    CHECK(dist(bar1.colours[0], bar2.colours[0]) > 0.1f);
    const auto quiet = moodFrame(MoodStyle::Warm, MoodMotion::Beat, 0, 2.5, 4, 0.05, true);
    const auto loud = moodFrame(MoodStyle::Warm, MoodMotion::Beat, 0, 2.5, 4, 0.9, true);
    CHECK(loud.brightness > quiet.brightness + 0.2f);
}

TEST("mood light: steady ignores the beat, drifts slowly, every colour stays in range") {
    const auto a = moodFrame(MoodStyle::Ocean, MoodMotion::Steady, 10.0, 4.0, 4, 0.5, true);
    const auto b = moodFrame(MoodStyle::Ocean, MoodMotion::Steady, 10.0, 5.37, 4, 0.5, true);
    CHECK(a.pulse == 0.f && b.pulse == 0.f);
    CHECK(dist(a.colours[0], b.colours[0]) < 1e-6f);
    const auto later = moodFrame(MoodStyle::Ocean, MoodMotion::Steady, 10.2, 4.0, 4, 0.5, true);
    CHECK(dist(a.colours[0], later.colours[0]) < 0.1f);  // a fifth of a second: a small change
    for (const auto& [style, name] : moodStyles())
        for (double s = 0; s < 40; s += 0.7) {
            for (auto m : {MoodMotion::Beat, MoodMotion::Steady}) {
                const auto f = moodFrame(style, m, s, s * 2.1, 3, std::fmod(s, 1.0), s > 5);
                CHECK(f.brightness >= 0.f && f.brightness <= 1.f && f.pulse >= 0.f && f.pulse <= 1.f);
                for (const auto& c : f.colours) CHECK(c.r >= 0 && c.r <= 1 && c.g >= 0 && c.g <= 1 && c.b >= 0 && c.b <= 1);
            }
        }
    CHECK(moodStyleFromId(moodStyleId(MoodStyle::Neon)) == MoodStyle::Neon);
    CHECK(moodStyleFromId("nope") == MoodStyle::Chill);
}
