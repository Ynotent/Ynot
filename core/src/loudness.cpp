#include "ynot/loudness.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include "sinc_internal.hpp"

namespace ynot {

namespace {

struct Biquad {
    double b0, b1, b2, a1, a2;
    double z1 = 0, z2 = 0;
    double run(double x) {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

// The two K-weighting stages (high shelf for the head, then a high-pass), designed for any
// sample rate from BS.1770's analogue prototypes.
std::pair<Biquad, Biquad> kWeighting(double fs) {
    constexpr double pi = 3.14159265358979323846;
    Biquad shelf{}, hp{};
    {
        const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
        const double K = std::tan(pi * f0 / fs), Vh = std::pow(10.0, G / 20), Vb = std::pow(Vh, 0.4996667741545416);
        const double a0 = 1 + K / Q + K * K;
        shelf = {(Vh + Vb * K / Q + K * K) / a0, 2 * (K * K - Vh) / a0, (Vh - Vb * K / Q + K * K) / a0,
                 2 * (K * K - 1) / a0, (1 - K / Q + K * K) / a0};
    }
    {
        const double f0 = 38.13547087602444, Q = 0.5003270373238773;
        const double K = std::tan(pi * f0 / fs), a0 = 1 + K / Q + K * K;
        hp = {1, -2, 1, 2 * (K * K - 1) / a0, (1 - K / Q + K * K) / a0};
    }
    return {shelf, hp};
}

double toLufs(double meanSquare) { return meanSquare <= 0 ? -200 : -0.691 + 10 * std::log10(meanSquare); }

}  // namespace

LoudnessReport measureLoudness(const AudioBuffer& a) {
    LoudnessReport r;
    const int64_t n = a.frames();
    const int ch = std::max(1, a.channels);
    if (n <= 0 || a.sampleRate <= 0) return r;
    // K-weighted power per frame, summed over (up to two) channels; a mono file counts as the
    // same signal in both speakers.
    std::vector<double> power(static_cast<size_t>(n), 0.0);
    const int used = std::min(ch, 2);
    for (int c = 0; c < used; ++c) {
        auto [s, h] = kWeighting(a.sampleRate);
        for (int64_t f = 0; f < n; ++f) {
            const double y = h.run(s.run(a.samples[static_cast<size_t>(f * ch + c)]));
            power[static_cast<size_t>(f)] += y * y * (ch == 1 ? 2.0 : 1.0);
        }
    }
    // 400 ms blocks, 75% overlap (100 ms steps); prefix sums make every window cheap.
    std::vector<double> prefix(static_cast<size_t>(n + 1), 0.0);
    for (int64_t f = 0; f < n; ++f) prefix[static_cast<size_t>(f + 1)] = prefix[static_cast<size_t>(f)] + power[static_cast<size_t>(f)];
    auto meanOver = [&](int64_t from, int64_t len) {
        return (prefix[static_cast<size_t>(from + len)] - prefix[static_cast<size_t>(from)]) / static_cast<double>(len);
    };
    const auto step = static_cast<int64_t>(0.1 * a.sampleRate);
    const auto block = 4 * step;
    std::vector<double> blocks;
    for (int64_t s = 0; s + block <= n; s += step) blocks.push_back(meanOver(s, block));
    if (blocks.empty() && n > 0) blocks.push_back(meanOver(0, n));
    // Gating: absolute -70 LUFS, then relative -10 LU below the loudness of what's left.
    std::vector<double> loud;
    for (double b : blocks)
        if (toLufs(b) > -70) loud.push_back(b);
    if (!loud.empty()) {
        double mean = 0;
        for (double b : loud) mean += b;
        mean /= static_cast<double>(loud.size());
        const double gate = toLufs(mean) - 10;
        double sum = 0;
        int count = 0;
        for (double b : loud)
            if (toLufs(b) > gate) sum += b, ++count;
        r.integratedLufs = count ? std::max(-70.0, toLufs(sum / count)) : -70;
    }
    // Short-term: 3 s windows every 100 ms; loudness range from their gated distribution.
    const auto shortLen = static_cast<int64_t>(3.0 * a.sampleRate);
    std::vector<double> shortTerm;
    for (int64_t s = 0; s + shortLen <= n; s += step) shortTerm.push_back(toLufs(meanOver(s, shortLen)));
    if (shortTerm.empty()) shortTerm.push_back(toLufs(meanOver(0, n)));
    r.shortTermMaxLufs = std::max(-70.0, *std::max_element(shortTerm.begin(), shortTerm.end()));
    {
        std::vector<double> st;
        for (double v : shortTerm)
            if (v > -70) st.push_back(v);
        if (!st.empty()) {
            double lin = 0;
            for (double v : st) lin += std::pow(10.0, (v + 0.691) / 10);
            const double gate = toLufs(lin / static_cast<double>(st.size())) - 20;
            std::vector<double> kept;
            for (double v : st)
                if (v > gate) kept.push_back(v);
            std::sort(kept.begin(), kept.end());
            if (kept.size() > 1)
                r.loudnessRange = kept[static_cast<size_t>(0.95 * static_cast<double>(kept.size() - 1))] -
                                  kept[static_cast<size_t>(0.10 * static_cast<double>(kept.size() - 1))];
        }
    }
    // Peaks. True peak: 4x oversampled with a windowed sinc, only near loud samples (where
    // an inter-sample peak could exceed the sample peak).
    double sp = 0;
    for (float v : a.samples) sp = std::max(sp, static_cast<double>(std::abs(v)));
    r.samplePeakDb = sp > 0 ? 20 * std::log10(sp) : -100;
    double tp = sp;
    if (sp > 0) {
        const detail::SincTable sinc(1.0);
        for (int c = 0; c < ch; ++c)
            for (int64_t f = 0; f + 1 < n; ++f) {
                const float x0 = a.samples[static_cast<size_t>(f * ch + c)], x1 = a.samples[static_cast<size_t>((f + 1) * ch + c)];
                if (std::max(std::abs(x0), std::abs(x1)) < 0.5 * sp) continue;
                for (int k = 1; k < 4; ++k)
                    tp = std::max(tp, static_cast<double>(std::abs(sinc.at(a.samples.data(), n, ch, c, static_cast<double>(f) + k / 4.0))));
            }
    }
    r.truePeakDb = tp > 0 ? 20 * std::log10(tp) : -100;
    return r;
}

}  // namespace ynot
