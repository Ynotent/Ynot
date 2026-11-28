// Windowed-sinc interpolation for playing audio at another sample rate (internal).
// A table of Blackman-windowed sinc kernels at 256 sub-sample phases; when slowing down the
// cutoff stays at Nyquist, when speeding up (ratio > 1) it drops to the new Nyquist so
// nothing aliases.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace ynot::detail {

class SincTable {
public:
    static constexpr int kPhases = 256;

    explicit SincTable(double ratio) {
        const double cutoff = ratio > 1.0 ? 0.95 / ratio : 0.95;  // relative to the source Nyquist
        half_ = std::clamp(static_cast<int>(std::ceil(16.0 / cutoff)), 16, 96);
        taps_ = 2 * half_;
        table_.assign(static_cast<size_t>((kPhases + 1) * taps_), 0.f);
        constexpr double pi = 3.14159265358979323846;
        for (int ph = 0; ph <= kPhases; ++ph) {
            const double frac = static_cast<double>(ph) / kPhases;
            double sum = 0;
            for (int k = 0; k < taps_; ++k) {
                const double x = static_cast<double>(k - half_ + 1) - frac;  // tap position relative to the read point
                const double s = x == 0 ? cutoff : std::sin(pi * cutoff * x) / (pi * x);
                const double w = 0.42 + 0.5 * std::cos(pi * x / half_) + 0.08 * std::cos(2 * pi * x / half_);
                const double v = std::abs(x) >= half_ ? 0.0 : s * w;
                table_[static_cast<size_t>(ph * taps_ + k)] = static_cast<float>(v);
                sum += v;
            }
            // Unity gain at DC for every phase.
            for (int k = 0; k < taps_; ++k) table_[static_cast<size_t>(ph * taps_ + k)] /= static_cast<float>(sum);
        }
    }

    // Value of channel `ch` of interleaved `data` (frames, channels) at fractional position `pos`.
    float at(const float* data, int64_t frames, int channels, int ch, double pos) const {
        const auto i0 = static_cast<int64_t>(std::floor(pos));
        const double frac = pos - static_cast<double>(i0);
        // Between two stored phases: blend their kernels (keeps timing exact).
        const double phf = frac * kPhases;
        const int ph = std::min(kPhases - 1, static_cast<int>(phf));
        const auto w = static_cast<float>(phf - ph);
        const float* k0 = table_.data() + static_cast<size_t>(ph * taps_);
        const float* k1 = k0 + taps_;
        const int64_t first = i0 - half_ + 1;
        float acc = 0;
        if (first >= 0 && first + taps_ <= frames) {
            const float* p = data + first * channels + ch;
            for (int t = 0; t < taps_; ++t) acc += p[static_cast<int64_t>(t) * channels] * (k0[t] + (k1[t] - k0[t]) * w);
        } else {
            for (int t = 0; t < taps_; ++t) {
                const int64_t idx = first + t;
                if (idx >= 0 && idx < frames) acc += data[idx * channels + ch] * (k0[t] + (k1[t] - k0[t]) * w);
            }
        }
        return acc;
    }

private:
    int half_ = 16, taps_ = 32;
    std::vector<float> table_;
};

}  // namespace ynot::detail
