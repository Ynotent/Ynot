#include "ynot/effects.hpp"

#include <algorithm>
#include <cmath>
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
