#include "ynot/effects.hpp"
#include "sinc_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace ynot {

namespace {

// Feedback comb with a one-pole lowpass in the loop (air absorbs highs as sound bounces).
class Comb {
public:
    void init(int len) { buf_.assign(static_cast<size_t>(std::max(1, len)), 0.f); idx_ = 0; store_ = 0; }
    float process(float in, float feedback, float damp) {
        float out = buf_[idx_];
        store_ = out * (1 - damp) + store_ * damp;
        buf_[idx_] = in + store_ * feedback;
        if (++idx_ >= buf_.size()) idx_ = 0;
        return out;
    }
    void clear() { std::fill(buf_.begin(), buf_.end(), 0.f); store_ = 0; }

private:
    std::vector<float> buf_;
    size_t idx_ = 0;
    float store_ = 0;
};

class Allpass {
public:
    void init(int len) { buf_.assign(static_cast<size_t>(std::max(1, len)), 0.f); idx_ = 0; }
    float process(float in) {
        const float b = buf_[idx_];
        const float out = b - in;
        buf_[idx_] = in + b * 0.5f;
        if (++idx_ >= buf_.size()) idx_ = 0;
        return out;
    }
    void clear() { std::fill(buf_.begin(), buf_.end(), 0.f); }

private:
    std::vector<float> buf_;
    size_t idx_ = 0;
};

class Reverb : public PluginProcessor {
public:
    Reverb(const Json& p, double sr) {
        size_ = p.getNumber("size", 0.6);
        damping_ = p.getNumber("damping", 0.4);
        width_ = p.getNumber("width", 1.0);
        mix_ = p.getNumber("mix", 1.0);
        const double scale = sr / 44100.0;
        // Mutually prime-ish delay lengths (in 44.1 kHz samples); the right side is offset for width.
        static const int combs[kCombs] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
        static const int allpasses[kAllpasses] = {556, 441, 341, 225};
        for (int c = 0; c < 2; ++c) {
            for (int i = 0; i < kCombs; ++i) comb_[c][i].init(static_cast<int>((combs[i] + c * 23) * scale));
            for (int i = 0; i < kAllpasses; ++i) ap_[c][i].init(static_cast<int>((allpasses[i] + c * 23) * scale));
        }
        pre_.assign(static_cast<size_t>(std::max(1.0, std::clamp(p.getNumber("predelayMs", 10), 0.0, 200.0) * 0.001 * sr)), 0.f);
    }
    void process(float* l, float* r, int frames, const MidiEvent*, int) override {
        const auto fb = static_cast<float>(0.7 + 0.28 * std::clamp(size_, 0.0, 1.0));
        const auto damp = static_cast<float>(0.05 + 0.9 * std::clamp(damping_, 0.0, 1.0));
        const auto wet = static_cast<float>(std::clamp(mix_, 0.0, 1.0)), dry = 1.f - wet;
        const auto w = static_cast<float>(std::clamp(width_, 0.0, 1.0));
        for (int i = 0; i < frames; ++i) {
            const float in = (l[i] + r[i]) * 0.015f;  // fixed input gain keeps the tank stable
            const float delayed = pre_[preIdx_];
            pre_[preIdx_] = in;
            if (++preIdx_ >= pre_.size()) preIdx_ = 0;
            float out[2] = {0, 0};
            for (int c = 0; c < 2; ++c) {
                for (auto& cb : comb_[c]) out[c] += cb.process(delayed, fb, damp);
                for (auto& ap : ap_[c]) out[c] = ap.process(out[c]);
            }
            const float wl = out[0] * (0.5f + 0.5f * w) + out[1] * (0.5f - 0.5f * w);
            const float wr = out[1] * (0.5f + 0.5f * w) + out[0] * (0.5f - 0.5f * w);
            l[i] = l[i] * dry + wl * wet;
            r[i] = r[i] * dry + wr * wet;
        }
    }
    void setParameter(const std::string& id, double v) override {
        if (id == "size") size_ = v;
        else if (id == "damping") damping_ = v;
        else if (id == "mix") mix_ = v;
        else if (id == "width") width_ = v;
    }
    void reset() override {
        for (auto& side : comb_)
            for (auto& c : side) c.clear();
        for (auto& side : ap_)
            for (auto& a : side) a.clear();
        std::fill(pre_.begin(), pre_.end(), 0.f);
    }

private:
    static constexpr int kCombs = 8, kAllpasses = 4;
    double size_, damping_, width_, mix_;
    Comb comb_[2][kCombs];
    Allpass ap_[2][kAllpasses];
    std::vector<float> pre_;
    size_t preIdx_ = 0;
};

class Delay : public PluginProcessor {
public:
    Delay(const Json& p, double sr) : sr_(sr) {
        timeMs_ = std::clamp(p.getNumber("timeMs", 375), 1.0, 2000.0);
        feedback_ = std::clamp(p.getNumber("feedback", 0.35), 0.0, 0.95);
        tone_ = std::clamp(p.getNumber("tone", 0.6), 0.0, 1.0);
        mix_ = std::clamp(p.getNumber("mix", 1.0), 0.0, 1.0);
        pingPong_ = p.getBool("pingPong", false);
        for (auto& b : buf_) b.assign(static_cast<size_t>(2.0 * sr) + 2, 0.f);
    }
    void process(float* l, float* r, int frames, const MidiEvent*, int) override {
        const auto d = static_cast<size_t>(std::clamp(timeMs_ * 0.001 * sr_, 1.0, static_cast<double>(buf_[0].size() - 1)));
        const auto fb = static_cast<float>(feedback_), wet = static_cast<float>(mix_), dry = 1.f - wet;
        const auto lp = static_cast<float>(0.15 + 0.85 * tone_);
        const size_t n = buf_[0].size();
        for (int i = 0; i < frames; ++i) {
            const size_t rd = (idx_ + n - d) % n;
            float ol = buf_[0][rd], orr = buf_[1][rd];
            lpState_[0] += (ol - lpState_[0]) * lp;
            lpState_[1] += (orr - lpState_[1]) * lp;
            const float in = pingPong_ ? (l[i] + r[i]) * 0.5f : 0.f;
            if (pingPong_) {  // repeats alternate left and right
                buf_[0][idx_] = in + lpState_[1] * fb;
                buf_[1][idx_] = lpState_[0] * fb;
            } else {
                buf_[0][idx_] = l[i] + lpState_[0] * fb;
                buf_[1][idx_] = r[i] + lpState_[1] * fb;
            }
            idx_ = (idx_ + 1) % n;
            l[i] = l[i] * dry + ol * wet;
            r[i] = r[i] * dry + orr * wet;
        }
    }
    void setParameter(const std::string& id, double v) override {
        if (id == "feedback") feedback_ = std::clamp(v, 0.0, 0.95);
        else if (id == "mix") mix_ = std::clamp(v, 0.0, 1.0);
        else if (id == "timeMs") timeMs_ = std::clamp(v, 1.0, 2000.0);
        else if (id == "tone") tone_ = std::clamp(v, 0.0, 1.0);
    }
    void reset() override {
        for (auto& b : buf_) std::fill(b.begin(), b.end(), 0.f);
        lpState_[0] = lpState_[1] = 0;
    }

private:
    double sr_, timeMs_, feedback_, tone_, mix_;
    bool pingPong_;
    std::vector<float> buf_[2];
    size_t idx_ = 0;
    float lpState_[2] = {0, 0};
};

}  // namespace

std::unique_ptr<PluginProcessor> makeReverb(const Json& params, double sampleRate) {
    return std::make_unique<Reverb>(params, sampleRate);
}

std::unique_ptr<PluginProcessor> makeDelay(const Json& params, double sampleRate) {
    return std::make_unique<Delay>(params, sampleRate);
}

}  // namespace ynot

namespace ynot {

namespace {

constexpr double kPiD = 3.14159265358979323846;

// RBJ biquad (Audio EQ Cookbook), transposed direct form II, per channel.
struct Biquad {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double z1[2] = {0, 0}, z2[2] = {0, 0};
    bool on = false;
    float run(float x, int ch) {
        const double y = b0 * x + z1[ch];
        z1[ch] = b1 * x - a1 * y + z2[ch];
        z2[ch] = b2 * x - a2 * y;
        return static_cast<float>(y);
    }
    void clear() { z1[0] = z1[1] = z2[0] = z2[1] = 0; }
    void set(double nb0, double nb1, double nb2, double na0, double na1, double na2) {
        b0 = nb0 / na0, b1 = nb1 / na0, b2 = nb2 / na0, a1 = na1 / na0, a2 = na2 / na0;
        on = true;
    }
    void highpass(double f, double q, double sr) {
        const double w = 2 * kPiD * f / sr, c = std::cos(w), al = std::sin(w) / (2 * q);
        set((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al);
    }
    void lowpass(double f, double q, double sr) {
        const double w = 2 * kPiD * f / sr, c = std::cos(w), al = std::sin(w) / (2 * q);
        set((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + al, -2 * c, 1 - al);
    }
    void peak(double f, double db, double q, double sr) {
        const double A = std::pow(10.0, db / 40), w = 2 * kPiD * f / sr, c = std::cos(w), al = std::sin(w) / (2 * q);
        set(1 + al * A, -2 * c, 1 - al * A, 1 + al / A, -2 * c, 1 - al / A);
    }
    void shelf(double f, double db, double sr, bool high) {
        const double A = std::pow(10.0, db / 40), w = 2 * kPiD * f / sr, c = std::cos(w), s = std::sin(w);
        const double al = s / 2 * std::sqrt(2.0), sq = 2 * std::sqrt(A) * al;
        if (high)
            set(A * ((A + 1) + (A - 1) * c + sq), -2 * A * ((A - 1) + (A + 1) * c), A * ((A + 1) + (A - 1) * c - sq),
                (A + 1) - (A - 1) * c + sq, 2 * ((A - 1) - (A + 1) * c), (A + 1) - (A - 1) * c - sq);
        else
            set(A * ((A + 1) - (A - 1) * c + sq), 2 * A * ((A - 1) - (A + 1) * c), A * ((A + 1) - (A - 1) * c - sq),
                (A + 1) + (A - 1) * c + sq, -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - sq);
    }
};

class Eq : public PluginProcessor {
public:
    Eq(const Json& p, double sr) : sr_(sr), params_(p) { build(); }
    void process(float* l, float* r, int frames, const MidiEvent*, int) override {
        for (auto& b : bands_) {
            if (!b.on) continue;
            for (int i = 0; i < frames; ++i) {
                l[i] = b.run(l[i], 0);
                r[i] = b.run(r[i], 1);
            }
        }
    }
    void setParameter(const std::string& id, double v) override {
        params_[id] = v;
        build();
    }
    void reset() override {
        for (auto& b : bands_) b.clear();
    }

private:
    void build() {
        const double nyq = sr_ * 0.49;
        auto num = [&](const char* k, double d) { return params_.getNumber(k, d); };
        for (auto& b : bands_) b.on = false;
        if (const double f = num("hpHz", 0); f > 0) bands_[0].highpass(std::min(f, nyq), 0.7071, sr_);
        if (const double db = num("lowShelfDb", 0); std::abs(db) > 0.01)
            bands_[1].shelf(std::min(num("lowShelfHz", 120), nyq), db, sr_, false);
        if (const double db = num("peak1Db", 0); std::abs(db) > 0.01)
            bands_[2].peak(std::min(num("peak1Hz", 400), nyq), db, std::max(0.1, num("peak1Q", 1.0)), sr_);
        if (const double db = num("peak2Db", 0); std::abs(db) > 0.01)
            bands_[3].peak(std::min(num("peak2Hz", 3000), nyq), db, std::max(0.1, num("peak2Q", 1.0)), sr_);
        if (const double db = num("highShelfDb", 0); std::abs(db) > 0.01)
            bands_[4].shelf(std::min(num("highShelfHz", 8000), nyq), db, sr_, true);
        if (const double f = num("lpHz", 0); f > 0) bands_[5].lowpass(std::min(f, nyq), 0.7071, sr_);
    }
    double sr_;
    Json params_;
    Biquad bands_[6];
};

class Compressor : public PluginProcessor {
public:
    Compressor(const Json& p, double sr) : sr_(sr) {
        threshold_ = p.getNumber("thresholdDb", -18);
        ratio_ = std::clamp(p.getNumber("ratio", 3.0), 1.0, 20.0);
        knee_ = std::max(0.0, p.getNumber("kneeDb", 6));
        makeup_ = p.getNumber("makeupDb", 0);
        mix_ = std::clamp(p.getNumber("mix", 1.0), 0.0, 1.0);
        setTimes(p.getNumber("attackMs", 10), p.getNumber("releaseMs", 120));
    }
    void process(float* l, float* r, int frames, const MidiEvent*, int) override {
        const double makeup = std::pow(10.0, makeup_ / 20);
        for (int i = 0; i < frames; ++i) {
            const double peak = std::max(std::abs(l[i]), std::abs(r[i]));
            const double inDb = 20 * std::log10(peak + 1e-9);
            const double gr = gainReductionDb(inDb);  // <= 0
            // Smooth the gain (attack when reducing more, release when letting go).
            env_ = gr < env_ ? attack_ * env_ + (1 - attack_) * gr : release_ * env_ + (1 - release_) * gr;
            const double g = std::pow(10.0, env_ / 20) * makeup;
            const auto wet = static_cast<float>(mix_ * g), dry = static_cast<float>(1 - mix_);
            l[i] = l[i] * (dry + wet);
            r[i] = r[i] * (dry + wet);
            lastGr_ = env_;
        }
    }
    void setParameter(const std::string& id, double v) override {
        if (id == "thresholdDb") threshold_ = v;
        else if (id == "ratio") ratio_ = std::clamp(v, 1.0, 20.0);
        else if (id == "makeupDb") makeup_ = v;
        else if (id == "mix") mix_ = std::clamp(v, 0.0, 1.0);
    }
    void reset() override { env_ = 0; }

private:
    double gainReductionDb(double x) const {
        const double over = x - threshold_;
        if (2 * over < -knee_) return 0;
        if (knee_ > 0 && 2 * std::abs(over) <= knee_) {
            const double t = over + knee_ / 2;
            return (1 / ratio_ - 1) * t * t / (2 * knee_);
        }
        return (1 / ratio_ - 1) * over;
    }
    void setTimes(double attackMs, double releaseMs) {
        attack_ = std::exp(-1.0 / (std::max(0.05, attackMs) * 0.001 * sr_));
        release_ = std::exp(-1.0 / (std::max(1.0, releaseMs) * 0.001 * sr_));
    }
    double sr_, threshold_, ratio_, knee_, makeup_, mix_, attack_ = 0, release_ = 0, env_ = 0, lastGr_ = 0;
};

class Limiter : public PluginProcessor {
public:
    // Look-ahead true-peak limiter. Each sample's peak (including the waveform between samples,
    // found by 4x windowed-sinc oversampling) gives the gain it needs; that goes through a
    // moving minimum and a moving average over the look-ahead window while the audio waits in
    // a delay line. Every peak is fully reduced when it comes out, with a smooth gain curve.
    Limiter(const Json& p, double sr) : sinc_(1.0) {
        input_ = std::pow(10.0, p.getNumber("inputDb", 0) / 20);
        ceiling_ = std::pow(10.0, (std::min(0.0, p.getNumber("ceilingDb", -1.0)) - 0.1) / 20);
        release_ = std::exp(-1.0 / (std::max(1.0, p.getNumber("releaseMs", 80)) * 0.001 * sr));
        window_ = std::max(2, static_cast<int>(0.0015 * sr) + 1);
        delayLen_ = window_ - 1 + kDetect;
        for (auto& d : delay_) d.assign(static_cast<size_t>(delayLen_), 0.f);
        need_.assign(static_cast<size_t>(window_), 1.0);
        mins_.assign(static_cast<size_t>(window_), 1.0);
        minSum_ = window_;
    }
    int latencySamples() const override { return delayLen_; }
    void process(float* l, float* r, int frames, const MidiEvent*, int) override {
        const size_t W = static_cast<size_t>(window_);
        for (int i = 0; i < frames; ++i) {
            const float x[2] = {static_cast<float>(l[i] * input_), static_cast<float>(r[i] * input_)};
            // Detect the sample kDetect back (the sinc needs that many newer samples).
            double pk = 0;
            for (int c = 0; c < 2; ++c) {
                float* h = hist_[c];
                std::memmove(h, h + 1, sizeof(float) * (kHist - 1));
                h[kHist - 1] = x[c];
                pk = std::max(pk, static_cast<double>(std::abs(h[kDetect - 1])));
                for (int k = 1; k < 4; ++k)
                    pk = std::max(pk, static_cast<double>(std::abs(sinc_.at(h, kHist, 1, 0, (kDetect - 1) + k / 4.0))));
            }
            need_[pos_] = pk > ceiling_ ? ceiling_ / pk : 1.0;
            double m = 1.0;
            for (double v : need_) m = std::min(m, v);
            minSum_ += m - mins_[pos_];
            mins_[pos_] = m;
            pos_ = (pos_ + 1) % W;
            const double avg = minSum_ / static_cast<double>(W);
            gain_ = avg < gain_ ? avg : release_ * gain_ + (1 - release_) * avg;
            const float o0 = delay_[0][dpos_], o1 = delay_[1][dpos_];
            delay_[0][dpos_] = x[0];
            delay_[1][dpos_] = x[1];
            dpos_ = (dpos_ + 1) % static_cast<size_t>(delayLen_);
            l[i] = static_cast<float>(o0 * gain_);
            r[i] = static_cast<float>(o1 * gain_);
        }
    }
    void setParameter(const std::string& id, double v) override {
        if (id == "inputDb") input_ = std::pow(10.0, v / 20);
        else if (id == "ceilingDb") ceiling_ = std::pow(10.0, (std::min(0.0, v) - 0.1) / 20);
    }
    void reset() override {
        for (auto& d : delay_) std::fill(d.begin(), d.end(), 0.f);
        std::fill(need_.begin(), need_.end(), 1.0);
        std::fill(mins_.begin(), mins_.end(), 1.0);
        minSum_ = window_;
        for (auto& h : hist_) std::fill(std::begin(h), std::end(h), 0.f);
        gain_ = 1;
    }

private:
    static constexpr int kHist = 34, kDetect = 17;  // sinc taps around the detected sample
    detail::SincTable sinc_;
    double input_, ceiling_, release_, gain_ = 1, minSum_ = 0;
    int window_, delayLen_;
    std::vector<float> delay_[2];
    std::vector<double> need_, mins_;
    size_t pos_ = 0, dpos_ = 0;
    float hist_[2][kHist] = {};
};

}  // namespace

std::unique_ptr<PluginProcessor> makeEq(const Json& params, double sampleRate) { return std::make_unique<Eq>(params, sampleRate); }
std::unique_ptr<PluginProcessor> makeCompressor(const Json& params, double sampleRate) {
    return std::make_unique<Compressor>(params, sampleRate);
}
std::unique_ptr<PluginProcessor> makeLimiter(const Json& params, double sampleRate) {
    return std::make_unique<Limiter>(params, sampleRate);
}

}  // namespace ynot
