#include <cmath>

#include "helpers.hpp"
#include "test.hpp"

using namespace ynot;

namespace {
// 4 s at 120 BPM: a kick-like thump on every beat plus a quiet A minor-ish pad.
AudioBuffer beatAudio() {
    AudioBuffer b;
    b.sampleRate = 48000;
    b.channels = 2;
    const int n = 4 * 48000;
    for (int i = 0; i < n; ++i) {
        const double t = i / 48000.0;
        const double sinceBeat = std::fmod(t, 0.5);
        const double kick = std::exp(-sinceBeat * 30) * std::sin(2 * 3.14159265358979 * 55 * sinceBeat) * 0.8;
        const double pad = 0.05 * (std::sin(2 * 3.14159265358979 * 220 * t) + std::sin(2 * 3.14159265358979 * 261.63 * t) + std::sin(2 * 3.14159265358979 * 329.63 * t));
        const auto s = static_cast<float>(kick + pad);
        b.samples.push_back(s);
        b.samples.push_back(s);
    }
    return b;
}
}  // namespace

TEST("visualizer: one frame per 1/30 s, beats found on the beat, bass pulses with the kick") {
    const auto a = analyzeForVideo(beatAudio(), 30);
    CHECK_EQ(a.frames.size(), size_t(120));
    // 8 beats in 4 s; allow the first to be missed at the very start.
    CHECK(a.beatFrames.size() >= 7 && a.beatFrames.size() <= 9);
    for (int f : a.beatFrames) {
        const int phase = f % 15;  // 15 frames per beat
        CHECK(phase <= 2 || phase >= 14);
    }
    // Bass is stronger on the beat than halfway between beats.
    CHECK(a.frames[30].bass > a.frames[37].bass);
    CHECK(a.frames[30].beat > 0.5f);
    for (const auto& f : a.frames) {
        CHECK(f.level >= 0 && f.level <= 1);
        for (float b : f.bands) CHECK(b >= 0 && b <= 1);
    }
}

TEST("visualizer: silence stays still; palette follows the key") {
    AudioBuffer quiet;
    quiet.channels = 2;
    quiet.samples.assign(48000 * 2, 0.f);
    const auto a = analyzeForVideo(quiet, 30);
    CHECK(a.beatFrames.empty());
    CHECK(a.frames.back().level < 0.01f);
    KeyEstimate minor{9, true, 1}, major{0, false, 1};
    CHECK(paletteForSong(minor, 0.5).primary != paletteForSong(major, 0.5).primary);
    CHECK((paletteForSong(minor, 0.5).background & 0xFF000000u) == 0xFF000000u);
}

TEST("video looks: every genre look grades a frame without clipping everything, bars and grain behave") {
    CHECK(videoLooks().size() >= 10);
    const int w = 160, h = 90;  // wide (bars apply)
    for (const auto& look : videoLooks()) {
        std::vector<uint32_t> img(static_cast<size_t>(w * h));
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {  // a ramp with colour
                const auto v = static_cast<uint32_t>(255 * x / (w - 1));
                img[static_cast<size_t>(y * w + x)] = 0xFF000000u | (v << 16) | ((255 - v) << 8) | static_cast<uint32_t>(y * 255 / (h - 1));
            }
        FrameGrader g(look, w, h);
        VisualFrame vf;
        g.apply(reinterpret_cast<uint8_t*>(img.data()), w * 4, 0, vf, 2);
        int black = 0, white = 0;
        for (auto p : img) {
            const int l = static_cast<int>(((p >> 16) & 255) + ((p >> 8) & 255) + (p & 255));
            black += l < 6;
            white += l > 760;
            CHECK((p >> 24) == 255u);
        }
        const int barRows = look.letterbox > 0 ? static_cast<int>((h - w / look.letterbox) / 2.f) : 0;
        CHECK(black - barRows * 2 * w < w * h / 4);  // the picture survives the grade
        CHECK(white < w * h / 4);
        if (barRows > 0) CHECK(img[0] == 0xFF000000u);
        if (look.saturation == 0) {  // monochrome really is grey
            const uint32_t p = img[static_cast<size_t>(h / 2 * w + w / 2)];
            CHECK(std::abs(static_cast<int>((p >> 16) & 255) - static_cast<int>(p & 255)) < 25);
        }
    }
}

TEST("video looks: the camera moves smoothly, cuts on bars, and punches on beats") {
    VisualAnalysis a;
    a.fps = 30;
    a.frames.resize(300);
    a.frames[60].beat = 1;
    const auto& look = *findVideoLook("trap");
    const double bar = 2.0;  // 120 BPM 4/4
    float maxStep = 0;
    for (int f = 1; f < 300; ++f) {
        const auto c0 = cameraAt(look, a, f - 1, bar, 5), c1 = cameraAt(look, a, f, bar, 5);
        if (c0.shot == c1.shot) maxStep = std::max(maxStep, std::abs(c1.x - c0.x) + std::abs(c1.y - c0.y));
    }
    CHECK(maxStep < 0.01f);  // no jumps inside a shot
    CHECK_EQ(cameraAt(look, a, 0, bar, 5).shot, 0);
    CHECK_EQ(cameraAt(look, a, 125, bar, 5).shot, 1);  // trap cuts every 2 bars = 4 s
    CHECK(cameraAt(look, a, 60, bar, 5).zoom > cameraAt(look, a, 59, bar, 5).zoom + 0.02f);
}
