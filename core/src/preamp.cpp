#include "ynot/preamp.hpp"

#include <algorithm>
#include <cmath>

namespace ynot {

namespace {
constexpr double kPi = 3.14159265358979323846;
}

const std::vector<int>& preampLowCutChoices() {
    static const std::vector<int> c{0, 40, 60, 80, 100, 120, 160, 200};
    return c;
}

const std::vector<PreampPreset>& preampPresets() {
    static const std::vector<PreampPreset> p{
        {"clean", "Clean (flat)", {true, 0.f, false, false, 0, 0.f, 0.f}},
        {"vocal", "Vocal", {true, 30.f, false, false, 80, 0.45f, 0.15f}},
        {"rap", "Rap vocal (up front)", {true, 32.f, false, false, 100, 0.6f, 0.3f}},
        {"acoustic", "Acoustic guitar", {true, 28.f, false, false, 60, 0.35f, 0.05f}},
        {"guitar-amp", "Guitar amp", {true, 20.f, false, false, 80, 0.15f, 0.25f}},
        {"kick", "Kick / bass amp", {true, 12.f, true, false, 0, 0.f, 0.2f}},
        {"overheads", "Drum overheads", {true, 24.f, false, false, 120, 0.5f, 0.f}},
        {"loud", "Loud source (pad on)", {true, 10.f, true, false, 40, 0.f, 0.f}},
        {"podcast", "Voice / podcast", {true, 34.f, false, false, 100, 0.3f, 0.1f}},
        {"warm", "Warm and thick", {true, 26.f, false, false, 60, 0.1f, 0.6f}},
    };
    return p;
}

void Preamp::prepare(double sampleRate) {
    sr_ = sampleRate > 0 ? sampleRate : 48000.0;
    update();
}

void Preamp::setSettings(const PreampSettings& s) {
    if (s == s_) return;
    s_ = s;
    s_.gainDb = std::clamp(s_.gainDb, 0.f, 60.f);
    s_.sheen = std::clamp(s_.sheen, 0.f, 1.f);
    s_.drive = std::clamp(s_.drive, 0.f, 1.f);
    update();
}

void Preamp::update() {
    float db = s_.gainDb - (s_.pad ? 20.f : 0.f);
    gain_ = std::pow(10.f, db / 20.f) * (s_.invert ? -1.f : 1.f);
    // Low cut: 2nd-order Butterworth high-pass (RBJ cookbook).
    lowCutOn_ = s_.lowCutHz > 0;
    if (lowCutOn_) {
        const double w = 2 * kPi * std::min<double>(s_.lowCutHz, sr_ * 0.45) / sr_;
        const double cw = std::cos(w), alpha = std::sin(w) / (2 * 0.7071067811865476);
        const double a0 = 1 + alpha;
        lowCut_.b0 = static_cast<float>((1 + cw) / 2 / a0);
        lowCut_.b1 = static_cast<float>(-(1 + cw) / a0);
        lowCut_.b2 = lowCut_.b0;
        lowCut_.a1 = static_cast<float>(-2 * cw / a0);
        lowCut_.a2 = static_cast<float>((1 - alpha) / a0);
    }
    // Sheen: a broad high shelf from ~5 kHz, up to +6 dB.
    shelfOn_ = s_.sheen > 0.001f;
    if (shelfOn_) {
        const double A = std::pow(10.0, (6.0 * s_.sheen) / 40.0);
        const double w = 2 * kPi * std::min(5000.0, sr_ * 0.4) / sr_;
        const double cw = std::cos(w), sw = std::sin(w);
        const double alpha = sw / 2 * std::sqrt((A + 1 / A) * (1 / 0.6 - 1) + 2);
        const double sq = 2 * std::sqrt(A) * alpha;
        const double a0 = (A + 1) - (A - 1) * cw + sq;
        shelf_.b0 = static_cast<float>(A * ((A + 1) + (A - 1) * cw + sq) / a0);
        shelf_.b1 = static_cast<float>(-2 * A * ((A - 1) + (A + 1) * cw) / a0);
        shelf_.b2 = static_cast<float>(A * ((A + 1) + (A - 1) * cw - sq) / a0);
        shelf_.a1 = static_cast<float>(2 * ((A - 1) - (A + 1) * cw) / a0);
        shelf_.a2 = static_cast<float>(((A + 1) - (A - 1) * cw - sq) / a0);
    }
}

void Preamp::process(float* io, int frames) {
    if (!s_.on || !io) return;
    const float drive = s_.drive;
    // Drive: an asymmetric soft curve (mostly even harmonics: warm), level-matched for small signals.
    const float k = 1.f + drive * 7.f;
    const float bias = 0.15f * drive;
    const float off = std::tanh(k * bias);
    const float norm = 1.f / (k * (1.f - off * off));  // slope at 0 -> 1
    float pk = peak_;
    for (int i = 0; i < frames; ++i) {
        float x = io[i] * gain_;
        if (lowCutOn_) x = lowCut_.run(x);
        if (shelfOn_) x = shelf_.run(x);
        if (drive > 0.001f) x = (std::tanh(k * (x + bias)) - off) * norm;
        const float a = std::abs(x);
        if (a > pk) pk = a;
        io[i] = x;
    }
    if (std::abs(lowCut_.z1) < 1e-20f) lowCut_.z1 = lowCut_.z2 = 0;  // no denormals
    if (std::abs(shelf_.z1) < 1e-20f) shelf_.z1 = shelf_.z2 = 0;
    peak_ = pk;
    if (pk >= 1.f) clipped_ = true;
}

float Preamp::takePeak() {
    const float p = peak_;
    peak_ = 0.f;
    return p;
}

bool Preamp::takeClipped() {
    const bool c = clipped_;
    clipped_ = false;
    return c;
}

}  // namespace ynot
