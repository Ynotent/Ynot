#include "ynot/visual_scenes.hpp"

#include <algorithm>
#include <cmath>
#include <complex>

#include "fft_internal.hpp"

namespace ynot {

const char* visualSceneName(VisualScene s) {
    switch (s) {
        case VisualScene::Particles: return "Aurora Particles 3D";
        case VisualScene::Ribbons: return "Silk Ribbons 3D";
        case VisualScene::Tunnel: return "Neon Tunnel 3D";
        case VisualScene::Hyperspace: return "Hyperspace 3D";
        case VisualScene::Halo: return "Halo 3D";
        case VisualScene::Horizon: return "Neon Horizon 3D";
    }
    return "Aurora Particles";
}

const char* visualSyncName(VisualSync s) {
    switch (s) {
        case VisualSync::Beat: return "Beat: a hit on every beat";
        case VisualSync::Bass: return "Bass: swells with the kick and bass";
        case VisualSync::Energy: return "Energy: flows with how loud the music is";
        case VisualSync::Bars: return "Bars: colours turn on every bar";
    }
    return "Beat";
}

SceneDrive stepDrive(const SceneDrive& prev, const VisualFrame& f, double dt, VisualSync sync, bool beatStart, bool barStart) {
    SceneDrive d = prev;
    dt = std::clamp(dt, 0.0, 0.25);
    const double level = std::clamp<double>(f.level, 0, 1), bass = std::clamp<double>(f.bass, 0, 1);
    // Pulse: a hit that decays over ~250 ms.
    d.pulse = static_cast<float>(prev.pulse * std::exp(-dt * 6.0));
    // Swell: follows bass or energy, quick up, slower down.
    double target = 0;
    switch (sync) {
        case VisualSync::Beat:
            if (beatStart) d.pulse = 1.f;
            target = 0.35 + 0.4 * level;
            d.speed = static_cast<float>(0.8 + 0.6 * level);
            break;
        case VisualSync::Bass:
            target = bass;
            if (beatStart && bass > 0.35) d.pulse = std::max(d.pulse, static_cast<float>(bass));
            d.speed = static_cast<float>(0.6 + 1.4 * bass);
            break;
        case VisualSync::Energy:
            target = level;
            d.speed = static_cast<float>(0.3 + 2.2 * level * level);
            break;
        case VisualSync::Bars:
            if (barStart) d.pulse = 1.f;
            target = 0.3 + 0.5 * level;
            d.speed = static_cast<float>(0.7 + 0.8 * level);
            break;
    }
    const double k = target > prev.swell ? 1 - std::exp(-dt * 18.0) : 1 - std::exp(-dt * 3.0);
    d.swell = static_cast<float>(prev.swell + (target - prev.swell) * k);
    d.phase = prev.phase + dt * d.speed;
    // Colour: drifts slowly; Bars turns a step per bar, Beat nudges on every beat.
    double hue = prev.hue + dt * 0.01;
    if (sync == VisualSync::Bars && barStart) hue += 0.12;
    if (sync == VisualSync::Beat && beatStart) hue += 0.015;
    d.hue = static_cast<float>(hue - std::floor(hue));
    return d;
}

std::vector<SceneDrive> driveForSection(const VisualAnalysis& a, VisualSync sync, int beatsPerBar) {
    std::vector<SceneDrive> out;
    out.reserve(a.frames.size());
    std::vector<char> beat(a.frames.size(), 0), bar(a.frames.size(), 0);
    beatsPerBar = std::max(1, beatsPerBar);
    for (size_t i = 0; i < a.beatFrames.size(); ++i) {
        const int f = a.beatFrames[i];
        if (f < 0 || f >= static_cast<int>(a.frames.size())) continue;
        beat[static_cast<size_t>(f)] = 1;
        if (i % static_cast<size_t>(beatsPerBar) == 0) bar[static_cast<size_t>(f)] = 1;
    }
    SceneDrive d;
    const double dt = 1.0 / std::max(1.0, a.fps);
    for (size_t i = 0; i < a.frames.size(); ++i) {
        d = stepDrive(d, a.frames[i], dt, sync, beat[i] != 0, bar[i] != 0);
        out.push_back(d);
    }
    return out;
}

const std::vector<VisualTemplate>& visualTemplates() {
    static const std::vector<VisualTemplate> t = {
        {"aurora", "Aurora Night", "Thousands of glowing particles flowing like the northern lights.", VisualScene::Particles,
         VisualSync::Energy, {0x2bd9a8, 0x5b8cff, 0xb16cff}, "cinematic"},
        {"silk", "Silk Dream", "Soft ribbons of light weaving with the melody. R&B, ballads, ambient.", VisualScene::Ribbons,
         VisualSync::Energy, {0xff7ab6, 0xffc3a0, 0x8a7dff}, "rnb"},
        {"tunnel", "Trap Tunnel", "Neon rings rushing at you, hitting on every beat. Trap, drill, EDM.", VisualScene::Tunnel,
         VisualSync::Beat, {0xff2e63, 0x08d9d6, 0x9d00ff}, "trap"},
        {"hyper", "Hyperdrive", "Stars streaking faster as the track builds. Drops and builds.", VisualScene::Hyperspace,
         VisualSync::Energy, {0xffffff, 0x7fdbff, 0xff6ec7}, "edm"},
        {"halo", "Pop Halo", "A glowing spectrum ring that swells with the bass. Pop, dance.", VisualScene::Halo,
         VisualSync::Bass, {0xffd166, 0xef476f, 0x118ab2}, "pop"},
        {"horizon", "Neon Horizon", "A neon grid landscape racing toward a striped sun. Synthwave, EDM, trap.", VisualScene::Horizon,
         VisualSync::Bars, {0xff2bd6, 0x7b2cff, 0x00e5ff}, "edm"},
        {"ultraviolet", "Ultraviolet", "Blacklight purple and fluorescent neon on field lines, hitting on the beat.", VisualScene::Particles,
         VisualSync::Beat, {0x9d00ff, 0xff00c8, 0x39ff14}, "edm"},
        {"club", "Club Strobe", "Particles that flash on the beat in neon. House, techno.", VisualScene::Particles,
         VisualSync::Beat, {0xff00e0, 0x00f0ff, 0x7a00ff}, "edm"},
        {"sunset", "Sunset Drive", "Warm ribbons turning colour every bar. Synthwave, R&B.", VisualScene::Ribbons,
         VisualSync::Bars, {0xff6b35, 0xf7c59f, 0xd1495b}, "golden"},
    };
    return t;
}

const VisualTemplate* findVisualTemplate(const std::string& id) {
    for (const auto& t : visualTemplates())
        if (t.id == id) return &t;
    return nullptr;
}

const VisualFrame& analyzeLive(LiveVisualState& st, const float* mono, int n, double sr, double dt) {
    constexpr int kFft = 2048;
    auto& vf = st.frame;
    if (!mono || n <= 0 || sr <= 0) {
        vf.level *= 0.9f, vf.bass *= 0.9f, vf.beat *= 0.8f;
        for (auto& b : vf.bands) b *= 0.9f;
        return vf;
    }
    const int len = std::min(n, kFft);
    const float* x = mono + (n - len);
    double sum = 0;
    float pk = 0;
    for (int i = 0; i < len; ++i) {
        sum += static_cast<double>(x[i]) * x[i];
        pk = std::max(pk, std::abs(x[i]));
    }
    const double rms = std::sqrt(sum / len);
    const auto lvl = static_cast<float>(std::clamp((20 * std::log10(rms + 1e-9) + 48.0) / 48.0, 0.0, 1.0));
    std::vector<std::complex<double>> buf(kFft);
    for (int i = 0; i < kFft; ++i) {
        const double w = 0.5 - 0.5 * std::cos(2 * 3.14159265358979 * i / (kFft - 1));
        const int j = i - (kFft - len);
        buf[static_cast<size_t>(i)] = {j >= 0 ? x[j] * w : 0.0, 0.0};
    }
    detail::Fft fft(kFft);
    fft.run(buf, false);
    if (st.prevMag.size() != kFft / 2) st.prevMag.assign(kFft / 2, 0.0);
    double flux = 0, bassE = 0;
    std::array<double, kVisualizerBands> raw{};
    for (int b = 0; b < kVisualizerBands; ++b) {
        const double f0 = 40.0 * std::pow(16000.0 / 40.0, static_cast<double>(b) / kVisualizerBands);
        const double f1 = 40.0 * std::pow(16000.0 / 40.0, static_cast<double>(b + 1) / kVisualizerBands);
        const int k0 = std::clamp(static_cast<int>(f0 / sr * kFft), 1, kFft / 2 - 1);
        const int k1 = std::clamp(std::max(k0 + 1, static_cast<int>(f1 / sr * kFft)), 2, kFft / 2);
        double e = 0;
        for (int k = k0; k < k1; ++k) {
            const double m = std::abs(buf[static_cast<size_t>(k)]);
            e = std::max(e, m);
            flux += std::max(0.0, m - st.prevMag[static_cast<size_t>(k)]);
            st.prevMag[static_cast<size_t>(k)] = m;
            if (f0 < 150) bassE += m;
        }
        raw[static_cast<size_t>(b)] = std::clamp((20 * std::log10(e / (kFft / 4.0) + 1e-9) + 60.0) / 60.0, 0.0, 1.0);
    }
    const float a = static_cast<float>(1 - std::exp(-dt * 14.0));
    for (int b = 0; b < kVisualizerBands; ++b) {
        auto& v = vf.bands[static_cast<size_t>(b)];
        const float r = static_cast<float>(raw[static_cast<size_t>(b)]);
        v = r > v ? r : v + (r - v) * a;
    }
    vf.level += (lvl - vf.level) * (lvl > vf.level ? 0.6f : a);
    vf.peak = std::min(1.f, pk);
    const auto bassLvl = static_cast<float>(std::clamp((20 * std::log10(bassE / (kFft / 4.0) + 1e-9) + 50.0) / 50.0, 0.0, 1.0));
    vf.bass += (bassLvl - vf.bass) * (bassLvl > vf.bass ? 0.7f : a);
    // Beat: flux well above its running average, at most every ~0.25 s.
    st.sinceBeat += dt;
    const bool hit = flux > st.fluxAverage * 1.6 && st.sinceBeat > 0.25 && lvl > 0.2f;
    st.fluxAverage += (flux - st.fluxAverage) * 0.1;
    vf.beat = hit ? 1.f : vf.beat * static_cast<float>(std::exp(-dt * 8.0));
    if (hit) st.sinceBeat = 0;
    for (size_t k = 0; k < vf.wave.size(); ++k) vf.wave[k] = x[static_cast<size_t>(k) * static_cast<size_t>(len) / vf.wave.size()];
    return vf;
}

}  // namespace ynot
