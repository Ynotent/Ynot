#include <filesystem>

#include "helpers.hpp"
#include "test.hpp"

using namespace ynot;

namespace {
constexpr double kSr = 48000;
constexpr double kTau = 6.283185307179586;

// A song: kick on 1 and 3, noisy snare on 2 and 4, a bright hat on every off-beat, a held
// 220 Hz (A3) organ-like tone and a 55 Hz (A1) bass.
AudioBuffer song() {
    AudioBuffer a;
    a.sampleRate = kSr;
    a.channels = 2;
    const double beat = 0.5;
    const size_t n = static_cast<size_t>(8 * beat * kSr);
    a.samples.assign(n * 2, 0.f);
    uint32_t r = 1;
    auto noise = [&] {
        r = r * 1664525u + 1013904223u;
        return static_cast<double>(r >> 8) / 8388608.0 - 1.0;
    };
    double hp = 0, prev = 0;
    for (size_t i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / kSr;
        const int b = static_cast<int>(t / beat);
        const double tb = t - b * beat;
        const double toff = std::fmod(t + beat / 2, beat);
        double v = 0.08 * (std::sin(kTau * 220 * t) + 0.5 * std::sin(kTau * 440 * t)) + 0.1 * std::sin(kTau * 55 * t);
        const double nz = noise();
        hp = 0.9 * (hp + nz - prev);
        prev = nz;
        if (b % 2 == 0) v += 0.8 * std::exp(-tb * 20) * std::sin(kTau * 55 * tb * (1 + 2 * std::exp(-tb * 30)));
        else v += 0.5 * std::exp(-tb * 18) * (0.6 * nz + 0.4 * std::sin(kTau * 200 * tb));
        v += 0.25 * std::exp(-toff * 60) * hp;
        a.samples[i * 2] = a.samples[i * 2 + 1] = static_cast<float>(v);
    }
    return a;
}

bool finite(const AudioBuffer& b) {
    for (float v : b.samples)
        if (!std::isfinite(v)) return false;
    return true;
}
double rms(const AudioBuffer& b) {
    double s = 0;
    for (float v : b.samples) s += static_cast<double>(v) * v;
    return b.samples.empty() ? 0 : std::sqrt(s / static_cast<double>(b.samples.size()));
}
}  // namespace

TEST("reference kit: drum hits and tones are cut from the original") {
    const auto k = extractReferenceKit(song());
    CHECK(k.valid());
    CHECK(k.kick.frames() > 0);
    CHECK(k.snare.frames() > 0);
    CHECK(k.hat.frames() > 0);
    CHECK(k.tone.frames() > 0);
    CHECK(k.bass.frames() > 0);
    CHECK(std::abs(k.toneRoot - 57) <= 1);   // A3
    CHECK(std::abs(k.bassRoot - 33) <= 1);   // A1
    CHECK(finite(k.kick) && finite(k.tone));
}

TEST("reference kit: the idea plays with the original's sounds") {
    const auto ref = song();
    const auto k = extractReferenceKit(ref);
    auto prof = analyzeReference(ref);
    const auto idea = generateOriginalIdea(prof, 7, 2);
    const auto audio = renderIdeaWithKit(idea, k, kSr);
    CHECK(audio.frames() == static_cast<int64_t>(std::llround(2 * 4 * 60.0 / idea.bpm * kSr)));
    CHECK(finite(audio));
    CHECK(rms(audio) > 0.005);
    // As tracks: four samplers holding the original's sounds as media.
    const auto dir = (std::filesystem::temp_directory_path() / "ynot-kit-test").string();
    Project p;
    const auto ids = addIdeaTracksWithKit(p, dir, idea, k, 0, false);
    CHECK_EQ(ids.size(), size_t(4));
    for (const auto& id : ids) CHECK(samplerOf(p, id) != nullptr);
    CHECK(p.media.size() >= 5);
    std::filesystem::remove_all(dir);
}
