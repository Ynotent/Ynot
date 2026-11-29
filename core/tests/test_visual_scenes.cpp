#include <cmath>

#include "test.hpp"
#include "ynot/video_look.hpp"
#include "ynot/visual_scenes.hpp"

using namespace ynot;

namespace {
// 8 s at 30 fps, a beat every 0.5 s (120 BPM); loud in the second half, kick on the beats.
VisualAnalysis fakeSection() {
    VisualAnalysis a;
    a.fps = 30;
    a.frames.resize(240);
    for (int i = 0; i < 240; ++i) {
        auto& f = a.frames[static_cast<size_t>(i)];
        f.level = i < 120 ? 0.2f : 0.9f;
        f.bass = (i % 15) < 3 ? 0.9f : 0.1f;
    }
    for (int i = 0; i < 240; i += 15) a.beatFrames.push_back(i);
    return a;
}
}  // namespace

TEST("visual sync: Beat hits on every beat and fades between") {
    const auto d = driveForSection(fakeSection(), VisualSync::Beat);
    CHECK(d[15].pulse > 0.99f && d[30].pulse > 0.99f);
    CHECK(d[25].pulse < 0.4f);
}

TEST("visual sync: Energy flows faster when the music is louder; Bass swells with the kick") {
    const auto e = driveForSection(fakeSection(), VisualSync::Energy);
    const double quiet = e[110].phase - e[20].phase, loud = e[230].phase - e[140].phase;
    CHECK(loud > quiet * 2.0);
    const auto b = driveForSection(fakeSection(), VisualSync::Bass);
    CHECK(b[31].swell > b[42].swell);  // just after a kick vs. late in the beat
}

TEST("visual sync: Bars turns the colours once a bar; every drive value stays in range; templates are complete") {
    const auto d = driveForSection(fakeSection(), VisualSync::Bars, 4);
    const auto hueStep = [&](int i) { return std::fmod(d[static_cast<size_t>(i)].hue - d[static_cast<size_t>(i - 1)].hue + 1.0, 1.0); };
    CHECK(hueStep(60) > 0.1);   // frame 60 = beat 4 = a new bar
    CHECK(hueStep(45) < 0.01);  // a beat inside the bar
    for (auto sync : {VisualSync::Beat, VisualSync::Bass, VisualSync::Energy, VisualSync::Bars})
        for (const auto& x : driveForSection(fakeSection(), sync)) {
            CHECK(x.pulse >= 0 && x.pulse <= 1 && x.swell >= 0 && x.swell <= 1 && x.hue >= 0 && x.hue < 1);
            CHECK(std::isfinite(x.phase));
        }
    CHECK(visualTemplates().size() >= 6);
    for (const auto& t : visualTemplates()) {
        CHECK(findVideoLook(t.lookId) != nullptr);
        CHECK(findVisualTemplate(t.id) == &t);
    }
}

TEST("visual live analysis: a loud low tone is loud and bassy; silence fades out") {
    LiveVisualState st;
    std::vector<float> tone(2048);
    for (size_t i = 0; i < tone.size(); ++i) tone[i] = 0.5f * static_cast<float>(std::sin(2 * 3.14159265 * 60 * static_cast<double>(i) / 48000));
    for (int k = 0; k < 10; ++k) analyzeLive(st, tone.data(), 2048, 48000, 1.0 / 30);
    CHECK(st.frame.level > 0.6f);
    CHECK(st.frame.bass > 0.5f);
    CHECK(st.frame.bands[1] > st.frame.bands[28]);
    std::vector<float> silence(2048, 0.f);
    for (int k = 0; k < 60; ++k) analyzeLive(st, silence.data(), 2048, 48000, 1.0 / 30);
    CHECK(st.frame.level < 0.1f);
}
