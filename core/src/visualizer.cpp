#include "ynot/visualizer.hpp"

#include <algorithm>
#include <cmath>
#include <complex>

#include "fft_internal.hpp"

namespace ynot {
namespace {

uint32_t hsv(double h, double s, double v) {
    h = std::fmod(h < 0 ? h + 360.0 : h, 360.0) / 60.0;
    const double c = v * s, x = c * (1 - std::abs(std::fmod(h, 2.0) - 1)), m = v - c;
    double r = 0, g = 0, b = 0;
    switch (static_cast<int>(h)) {
        case 0: r = c, g = x; break;
        case 1: r = x, g = c; break;
        case 2: g = c, b = x; break;
        case 3: g = x, b = c; break;
        case 4: r = x, b = c; break;
        default: r = c, b = x; break;
    }
    auto to8 = [](double u) { return static_cast<uint32_t>(std::clamp(std::lround(u * 255.0), 0L, 255L)); };
    return 0xFF000000u | (to8(r + m) << 16) | (to8(g + m) << 8) | to8(b + m);
}

}  // namespace

VisualAnalysis analyzeForVideo(const AudioBuffer& audio, double fps) {
    VisualAnalysis out;
    out.fps = fps;
    const int ch = std::max(1, audio.channels);
    const int64_t n = audio.frames();
    if (n <= 0 || fps <= 0) return out;
    const double sr = audio.sampleRate;
    // Mono mix.
    std::vector<float> mono(static_cast<size_t>(n));
    for (int64_t i = 0; i < n; ++i) {
        float s = 0;
        for (int c = 0; c < ch; ++c) s += audio.samples[static_cast<size_t>(i * ch + c)];
        mono[static_cast<size_t>(i)] = s / static_cast<float>(ch);
    }
    const int64_t hop = static_cast<int64_t>(std::llround(sr / fps));
    const auto count = static_cast<size_t>((n + hop - 1) / hop);
    constexpr int kFft = 2048;
    detail::Fft fft(kFft);
    std::vector<std::complex<double>> buf(kFft);
    std::vector<double> window(kFft);
    for (int i = 0; i < kFft; ++i) window[static_cast<size_t>(i)] = 0.5 - 0.5 * std::cos(2 * 3.14159265358979 * i / (kFft - 1));
    // Band edges (log-spaced bins).
    std::array<int, kVisualizerBands + 1> edges{};
    for (int b = 0; b <= kVisualizerBands; ++b) {
        const double f = 40.0 * std::pow(16000.0 / 40.0, static_cast<double>(b) / kVisualizerBands);
        edges[static_cast<size_t>(b)] = std::clamp(static_cast<int>(f / sr * kFft), 1, kFft / 2 - 1);
        if (b > 0) edges[static_cast<size_t>(b)] = std::max(edges[static_cast<size_t>(b)], edges[static_cast<size_t>(b - 1)] + 1);
    }
    std::vector<double> flux(count, 0.0), bassRaw(count, 0.0);
    std::vector<double> prevMag(kFft / 2, 0.0);
    out.frames.resize(count);
    VisualFrame smooth;
    for (size_t f = 0; f < count; ++f) {
        const int64_t centre = static_cast<int64_t>(f) * hop + hop / 2;
        auto& vf = out.frames[f];
        // Level and peak over this frame's samples.
        double sum = 0;
        float pk = 0;
        const int64_t a = static_cast<int64_t>(f) * hop, b = std::min(n, a + hop);
        for (int64_t i = a; i < b; ++i) {
            const float s = mono[static_cast<size_t>(i)];
            sum += static_cast<double>(s) * s;
            pk = std::max(pk, std::abs(s));
        }
        const double rms = std::sqrt(sum / static_cast<double>(std::max<int64_t>(1, b - a)));
        // dB scale: -48 dBFS..0 -> 0..1.
        const auto lvl = static_cast<float>(std::clamp((20 * std::log10(rms + 1e-9) + 48.0) / 48.0, 0.0, 1.0));
        vf.peak = std::min(1.f, pk);
        // Waveform snapshot.
        for (size_t k = 0; k < vf.wave.size(); ++k) {
            const int64_t i = a + static_cast<int64_t>(k) * (b - a) / static_cast<int64_t>(vf.wave.size());
            vf.wave[k] = i < n ? std::clamp(mono[static_cast<size_t>(i)], -1.f, 1.f) : 0.f;
        }
        // Spectrum around the frame centre.
        for (int i = 0; i < kFft; ++i) {
            const int64_t idx = centre - kFft / 2 + i;
            const double s = idx >= 0 && idx < n ? mono[static_cast<size_t>(idx)] : 0.0;
            buf[static_cast<size_t>(i)] = {s * window[static_cast<size_t>(i)], 0.0};
        }
        fft.run(buf, false);
        double fl = 0;
        for (int k = 1; k < kFft / 2; ++k) {
            const double m = std::abs(buf[static_cast<size_t>(k)]);
            fl += std::max(0.0, m - prevMag[static_cast<size_t>(k)]);
            prevMag[static_cast<size_t>(k)] = m;
        }
        flux[f] = fl;
        std::array<float, kVisualizerBands> bands{};
        for (int bnd = 0; bnd < kVisualizerBands; ++bnd) {
            double e = 0;
            for (int k = edges[static_cast<size_t>(bnd)]; k < edges[static_cast<size_t>(bnd + 1)]; ++k)
                e = std::max(e, std::abs(buf[static_cast<size_t>(k)]));
            const double db = 20 * std::log10(e / (kFft / 4.0) + 1e-9);  // ~0 dB for a full-scale sine
            bands[static_cast<size_t>(bnd)] = static_cast<float>(std::clamp((db + 60.0) / 60.0, 0.0, 1.0));
        }
        bassRaw[f] = (bands[0] + bands[1] + bands[2] + bands[3]) / 4.0;
        // Smoothing: fast attack, slower release (reads as motion, not flicker).
        auto follow = [](float cur, float target) { return target > cur ? cur + (target - cur) * 0.7f : cur + (target - cur) * 0.25f; };
        smooth.level = follow(smooth.level, lvl);
        for (size_t k = 0; k < bands.size(); ++k) smooth.bands[k] = follow(smooth.bands[k], bands[k]);
        vf.level = smooth.level;
        vf.bands = smooth.bands;
        vf.bass = static_cast<float>(bassRaw[f]);
    }
    // Beats: spectral-flux peaks above a moving average, at least 250 ms apart.
    const int span = std::max(3, static_cast<int>(fps * 0.5));
    const int minGap = std::max(1, static_cast<int>(fps * 0.25));
    int last = -minGap;
    for (size_t f = 1; f + 1 < count; ++f) {
        double avg = 0;
        int cnt = 0;
        for (int k = -span; k <= span; ++k) {
            const auto j = static_cast<int64_t>(f) + k;
            if (j < 0 || j >= static_cast<int64_t>(count)) continue;
            avg += flux[static_cast<size_t>(j)];
            ++cnt;
        }
        avg /= std::max(1, cnt);
        const bool peak = flux[f] > flux[f - 1] && flux[f] >= flux[f + 1] && flux[f] > avg * 1.5 && flux[f] > 1e-3;
        if (peak && static_cast<int>(f) - last >= minGap) {
            out.beatFrames.push_back(static_cast<int>(f));
            last = static_cast<int>(f);
        }
    }
    const double decayFrames = fps * 0.2;
    size_t bi = 0;
    for (size_t f = 0; f < count; ++f) {
        while (bi + 1 < out.beatFrames.size() && out.beatFrames[bi + 1] <= static_cast<int>(f)) ++bi;
        if (!out.beatFrames.empty() && out.beatFrames[bi] <= static_cast<int>(f)) {
            const double since = static_cast<double>(static_cast<int>(f) - out.beatFrames[bi]);
            out.frames[f].beat = static_cast<float>(std::max(0.0, 1.0 - since / decayFrames));
        }
    }
    out.key = detectKey(chromaFromAudio(audio));
    out.bpm = detectTempo(audio).bpm;
    return out;
}

VideoPalette paletteForSong(const KeyEstimate& key, double averageLevel) {
    // Base hue: minor keys in blue/purple, major in orange/magenta; each tonic shifts it.
    const double base = key.minor ? 220.0 : 20.0;
    const double hue = base + key.tonic * (key.minor ? 7.0 : 9.0);
    const double energy = std::clamp(averageLevel, 0.0, 1.0);
    VideoPalette p;
    p.background = hsv(hue + 10, 0.55, 0.08 + 0.06 * energy);
    p.primary = hsv(hue, 0.65 + 0.25 * energy, 0.85 + 0.15 * energy);
    p.secondary = hsv(hue + (key.minor ? 60 : -40), 0.6, 0.95);
    p.text = 0xFFF4F4F8u;
    return p;
}

}  // namespace ynot
