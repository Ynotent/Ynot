#include "ynot/factory.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace ynot {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 2 * kPi;

double num(const Json& p, const char* k, double def) { return p.isObject() ? p.getNumber(k, def) : def; }
double dbToLin(double db) { return std::pow(10.0, db / 20.0); }

// Fractional delay line (linear interpolation; modulation depths here are small).
struct DelayLine {
    std::vector<float> buf;
    size_t w = 0;
    void init(size_t n) { buf.assign(std::max<size_t>(n, 4), 0.f); w = 0; }
    void push(float v) {
        buf[w] = v;
        w = (w + 1) % buf.size();
    }
    float read(double delay) const {  // samples ago (>= 1)
        const double pos = static_cast<double>(w) - delay;
        const double wrapped = pos < 0 ? pos + static_cast<double>(buf.size()) * std::ceil(-pos / static_cast<double>(buf.size())) : pos;
        const auto i0 = static_cast<size_t>(wrapped) % buf.size();
        const auto i1 = (i0 + 1) % buf.size();
        const float f = static_cast<float>(wrapped - std::floor(wrapped));
        return buf[i0] * (1 - f) + buf[i1] * f;
    }
    void clear() { std::fill(buf.begin(), buf.end(), 0.f); }
};

// Topology-preserving state-variable filter (stable when modulated fast).
struct Svf {
    double ic1 = 0, ic2 = 0;
    // Returns {low, band, high}.
    std::array<double, 3> run(double x, double g, double k) {
        const double a1 = 1 / (1 + g * (g + k)), a2 = g * a1, a3 = g * a2;
        const double v3 = x - ic2;
        const double v1 = a1 * ic1 + a2 * v3;
        const double v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2 * v1 - ic1;
        ic2 = 2 * v2 - ic2;
        return {v2, v1, x - k * v1 - v2};
    }
    void reset() { ic1 = ic2 = 0; }
};
double svfG(double hz, double sr) { return std::tan(kPi * std::clamp(hz, 10.0, sr * 0.45) / sr); }

// ================================================================== effects

class Chorus : public PluginProcessor {
public:
    Chorus(const Json& p, double sr) : sr_(sr) {
        rate_ = num(p, "rate", 0.8);
        depth_ = std::clamp(num(p, "depth", 0.5), 0.0, 1.0);
        mix_ = std::clamp(num(p, "mix", 0.5), 0.0, 1.0);
        for (auto& d : dl_) d.init(static_cast<size_t>(sr * 0.05));
    }
    void process(float* l, float* r, int n, const MidiEvent*, int) override {
        const double base = 0.012 * sr_, swing = 0.006 * sr_ * depth_;
        for (int i = 0; i < n; ++i) {
            phase_ += rate_ / sr_;
            if (phase_ >= 1) phase_ -= 1;
            dl_[0].push(l[i]);
            dl_[1].push(r[i]);
            // Two voices per side, a quarter cycle apart, opposite sides opposite phase: wide and even.
            const double a = std::sin(kTwoPi * phase_), b = std::sin(kTwoPi * (phase_ + 0.25));
            const float wl = 0.5f * (dl_[0].read(base + swing * a) + dl_[0].read(base * 1.3 + swing * b));
            const float wr = 0.5f * (dl_[1].read(base - swing * a + 1) + dl_[1].read(base * 1.3 - swing * b + 1));
            l[i] = static_cast<float>(l[i] * (1 - mix_ * 0.5) + wl * mix_);
            r[i] = static_cast<float>(r[i] * (1 - mix_ * 0.5) + wr * mix_);
        }
    }
    void setParameter(const std::string& id, double v) override {
        if (id == "mix") mix_ = std::clamp(v, 0.0, 1.0);
        else if (id == "depth") depth_ = std::clamp(v, 0.0, 1.0);
        else if (id == "rate") rate_ = 0.05 + v * 5.0;
    }
    void reset() override {
        for (auto& d : dl_) d.clear();
    }

private:
    double sr_, rate_, depth_, mix_, phase_ = 0;
    DelayLine dl_[2];
};

class Flanger : public PluginProcessor {
public:
    Flanger(const Json& p, double sr) : sr_(sr) {
        rate_ = num(p, "rate", 0.25);
        depth_ = std::clamp(num(p, "depth", 0.7), 0.0, 1.0);
        fb_ = std::clamp(num(p, "feedback", 0.5), -0.9, 0.9);
        mix_ = std::clamp(num(p, "mix", 0.5), 0.0, 1.0);
        for (auto& d : dl_) d.init(static_cast<size_t>(sr * 0.02));
    }
    void process(float* l, float* r, int n, const MidiEvent*, int) override {
        const double minD = 0.0005 * sr_, range = 0.006 * sr_ * depth_;
        for (int i = 0; i < n; ++i) {
            phase_ += rate_ / sr_;
            if (phase_ >= 1) phase_ -= 1;
            float* io[2] = {&l[i], &r[i]};
            for (int c = 0; c < 2; ++c) {
                const double lfo = 0.5 + 0.5 * std::sin(kTwoPi * (phase_ + c * 0.25));
                const float wet = dl_[c].read(minD + range * lfo + 1);
                dl_[c].push(static_cast<float>(std::tanh(*io[c] + wet * fb_)));
                *io[c] = static_cast<float>(*io[c] * (1 - mix_ * 0.5) + wet * mix_);
            }
        }
    }
    void setParameter(const std::string& id, double v) override {
        if (id == "mix") mix_ = std::clamp(v, 0.0, 1.0);
        else if (id == "depth") depth_ = std::clamp(v, 0.0, 1.0);
        else if (id == "feedback") fb_ = std::clamp(v * 1.8 - 0.9, -0.9, 0.9);
    }
    void reset() override {
        for (auto& d : dl_) d.clear();
    }

private:
    double sr_, rate_, depth_, fb_, mix_, phase_ = 0;
    DelayLine dl_[2];
};

class Phaser : public PluginProcessor {
public:
    Phaser(const Json& p, double sr) : sr_(sr) {
        rate_ = num(p, "rate", 0.4);
        depth_ = std::clamp(num(p, "depth", 0.8), 0.0, 1.0);
        fb_ = std::clamp(num(p, "feedback", 0.4), 0.0, 0.9);
        stages_ = num(p, "stages", 4) >= 6 ? 8 : 4;
        mix_ = std::clamp(num(p, "mix", 0.5), 0.0, 1.0);
    }
    void process(float* l, float* r, int n, const MidiEvent*, int) override {
        for (int i = 0; i < n; ++i) {
            phase_ += rate_ / sr_;
            if (phase_ >= 1) phase_ -= 1;
            float* io[2] = {&l[i], &r[i]};
            for (int c = 0; c < 2; ++c) {
                const double lfo = 0.5 + 0.5 * std::sin(kTwoPi * (phase_ + c * 0.25));
                // Sweep the allpass corner 200 Hz..(200 + 3800*depth) Hz, exponentially.
                const double hz = 200.0 * std::pow(1.0 + 19.0 * depth_, lfo);
                const double t = std::tan(kPi * std::min(hz, sr_ * 0.45) / sr_);
                const double a = (t - 1) / (t + 1);
                double x = *io[c] + last_[c] * fb_;
                for (int s = 0; s < stages_; ++s) {
                    const double y = a * x + z_[c][s];
                    z_[c][s] = x - a * y;
                    x = y;
                }
                last_[c] = x;
                *io[c] = static_cast<float>(*io[c] * (1 - mix_ * 0.5) + x * mix_);
            }
        }
    }
    void setParameter(const std::string& id, double v) override {
        if (id == "mix") mix_ = std::clamp(v, 0.0, 1.0);
        else if (id == "depth") depth_ = std::clamp(v, 0.0, 1.0);
        else if (id == "feedback") fb_ = std::clamp(v, 0.0, 0.9);
    }
    void reset() override {
        for (auto& c : z_) std::fill(std::begin(c), std::end(c), 0.0);
        last_[0] = last_[1] = 0;
    }

private:
    double sr_, rate_, depth_, fb_, mix_, phase_ = 0;
    int stages_;
    double z_[2][8] = {}, last_[2] = {0, 0};
};

class Tremolo : public PluginProcessor {
public:
    Tremolo(const Json& p, double sr) : sr_(sr) {
        rate_ = num(p, "rate", 5.0);
        depth_ = std::clamp(num(p, "depth", 0.5), 0.0, 1.0);
        pan_ = std::clamp(num(p, "pan", 0.0), 0.0, 1.0);
    }
    void process(float* l, float* r, int n, const MidiEvent*, int) override {
        for (int i = 0; i < n; ++i) {
            phase_ += rate_ / sr_;
            if (phase_ >= 1) phase_ -= 1;
            const double s = std::sin(kTwoPi * phase_);
            // Tremolo: both sides together. Auto-pan: opposite sides.
            const double gl = 1 - depth_ * (0.5 + 0.5 * s), gr = 1 - depth_ * (0.5 + 0.5 * (pan_ > 0.5 ? -s : s));
            const double gL = gl * (1 - pan_) + (1 - depth_ * (0.5 + 0.5 * s)) * pan_;
            const double gR = gr * (1 - pan_) + (1 - depth_ * (0.5 - 0.5 * s)) * pan_;
            l[i] = static_cast<float>(l[i] * gL);
            r[i] = static_cast<float>(r[i] * gR);
        }
    }
    void setParameter(const std::string& id, double v) override {
        if (id == "depth") depth_ = std::clamp(v, 0.0, 1.0);
        else if (id == "rate") rate_ = 0.1 + v * 15.0;
        else if (id == "pan") pan_ = std::clamp(v, 0.0, 1.0);
    }
    void reset() override { phase_ = 0; }

private:
    double sr_, rate_, depth_, pan_, phase_ = 0;
};

class Drive : public PluginProcessor {
public:
    Drive(const Json& p, double sr) : sr_(sr) {
        drive_ = std::clamp(num(p, "drive", 0.4), 0.0, 1.0);
        mode_ = static_cast<int>(std::clamp(num(p, "mode", 0), 0.0, 2.0));
        tone_ = std::clamp(num(p, "tone", 0.5), 0.0, 1.0);
        mix_ = std::clamp(num(p, "mix", 1.0), 0.0, 1.0);
        out_ = dbToLin(num(p, "outputDb", 0));
    }
    // 2x oversampled waveshaping (simple halfband-ish interpolation) to keep fizz down.
    void process(float* l, float* r, int n, const MidiEvent*, int) override {
        const double gain = std::pow(10.0, drive_ * 2.0);  // up to +40 dB into the shaper
        const double comp = 1.0 / (0.6 + 0.4 * std::sqrt(gain));  // keep loudness roughly even
        const double g = svfG(1500.0 * std::pow(10.0, tone_ * 1.0), sr_);
        float* io[2] = {l, r};
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < n; ++i) {
                const double x = io[c][i];
                const double mid = 0.5 * (x + prev_[c]);
                prev_[c] = x;
                const double y = 0.5 * (shape(mid * gain) + shape(x * gain)) * comp;
                // Tone: low-pass the drive's fizz (dark..open).
                const double toned = tone_ > 0.98 ? y : svf_[c].run(y, g, 1.4)[0];
                io[c][i] = static_cast<float>((x * (1 - mix_) + toned * mix_) * out_);
            }
    }
    void setParameter(const std::string& id, double v) override {
        if (id == "drive") drive_ = std::clamp(v, 0.0, 1.0);
        else if (id == "mix") mix_ = std::clamp(v, 0.0, 1.0);
        else if (id == "tone") tone_ = std::clamp(v, 0.0, 1.0);
    }
    void reset() override {
        prev_[0] = prev_[1] = 0;
        svf_[0].reset();
        svf_[1].reset();
    }

private:
    double shape(double x) const {
        switch (mode_) {
            case 1: return x >= 0 ? std::tanh(x) : std::tanh(x * 0.8) * 1.1;  // tube: asymmetric, even harmonics
            case 2: return std::clamp(x * 1.5, -1.0, 1.0) * 0.9;               // fuzz: hard clip
            default: return std::tanh(x);                                       // tape: soft saturation
        }
    }
    double sr_, drive_, tone_, mix_, out_, prev_[2] = {0, 0};
    int mode_;
    Svf svf_[2];
};

class Bitcrusher : public PluginProcessor {
public:
    explicit Bitcrusher(const Json& p) {
        bits_ = std::clamp(num(p, "bits", 8), 1.0, 16.0);
        down_ = std::clamp(num(p, "downsample", 4), 1.0, 32.0);
        mix_ = std::clamp(num(p, "mix", 1.0), 0.0, 1.0);
    }
    void process(float* l, float* r, int n, const MidiEvent*, int) override {
        const double steps = std::pow(2.0, bits_ - 1);
        for (int i = 0; i < n; ++i) {
            if (++count_ >= down_) {
                count_ = 0;
                hold_[0] = std::round(l[i] * steps) / steps;
                hold_[1] = std::round(r[i] * steps) / steps;
            }
            l[i] = static_cast<float>(l[i] * (1 - mix_) + hold_[0] * mix_);
            r[i] = static_cast<float>(r[i] * (1 - mix_) + hold_[1] * mix_);
        }
    }
    void setParameter(const std::string& id, double v) override {
        if (id == "bits") bits_ = 1 + v * 15;
        else if (id == "downsample") down_ = 1 + v * 31;
        else if (id == "mix") mix_ = std::clamp(v, 0.0, 1.0);
    }
    void reset() override { count_ = 0; hold_[0] = hold_[1] = 0; }

private:
    double bits_, down_, mix_, count_ = 1e9, hold_[2] = {0, 0};
};

class Gate : public PluginProcessor {
public:
    Gate(const Json& p, double sr) {
        thresh_ = dbToLin(num(p, "thresholdDb", -45));
        attack_ = 1 - std::exp(-1.0 / (std::max(0.05, num(p, "attackMs", 0.5)) * 0.001 * sr));
        release_ = 1 - std::exp(-1.0 / (std::max(1.0, num(p, "releaseMs", 80)) * 0.001 * sr));
        hold_ = static_cast<int>(std::max(0.0, num(p, "holdMs", 20)) * 0.001 * sr);
        floor_ = dbToLin(-std::abs(num(p, "rangeDb", 80)));
    }
    void process(float* l, float* r, int n, const MidiEvent*, int) override {
        for (int i = 0; i < n; ++i) {
            const double peak = std::max(std::abs(l[i]), std::abs(r[i]));
            if (peak > thresh_) holdLeft_ = hold_;
            const bool open = peak > thresh_ || holdLeft_-- > 0;
            const double target = open ? 1.0 : floor_;
            gain_ += (target - gain_) * (target > gain_ ? attack_ : release_);
            l[i] = static_cast<float>(l[i] * gain_);
            r[i] = static_cast<float>(r[i] * gain_);
        }
    }
    void setParameter(const std::string& id, double v) override {
        if (id == "thresholdDb") thresh_ = dbToLin(-80 + v * 80);
    }
    void reset() override { gain_ = floor_; holdLeft_ = 0; }

private:
    double thresh_, attack_, release_, floor_, gain_ = 0;
    int hold_, holdLeft_ = 0;
};

class DeEsser : public PluginProcessor {
public:
    DeEsser(const Json& p, double sr) : sr_(sr) {
        g_ = svfG(std::clamp(num(p, "frequencyHz", 6500), 2000.0, 12000.0), sr);
        thresh_ = dbToLin(num(p, "thresholdDb", -28));
        range_ = dbToLin(-std::abs(num(p, "rangeDb", 10)));
    }
    // Split each side at the frequency; turn down only the highs when they're too loud.
    void process(float* l, float* r, int n, const MidiEvent*, int) override {
        const double att = 1 - std::exp(-1.0 / (0.0008 * sr_)), rel = 1 - std::exp(-1.0 / (0.06 * sr_));
        for (int i = 0; i < n; ++i) {
            // Exact split: everything above the low-pass (x - low) is the "ess" band, so turning
            // it down never shifts the phase of what's left.
            const auto a = svf_[0].run(l[i], g_, 1.0), b = svf_[1].run(r[i], g_, 1.0);
            const double hiL = l[i] - a[0], hiR = r[i] - b[0];
            const double level = std::max(std::abs(hiL), std::abs(hiR));
            env_ += (level - env_) * (level > env_ ? att : rel);
            const double reduce = env_ > thresh_ ? std::max(range_, thresh_ / env_) : 1.0;
            l[i] = static_cast<float>(l[i] - hiL * (1 - reduce));
            r[i] = static_cast<float>(r[i] - hiR * (1 - reduce));
            lastGr_ = reduce;
        }
    }
    void setParameter(const std::string& id, double v) override {
        if (id == "thresholdDb") thresh_ = dbToLin(-60 + v * 60);
    }
    void reset() override {
        svf_[0].reset();
        svf_[1].reset();
        env_ = 0;
    }

private:
    double sr_, g_, thresh_, range_, env_ = 0, lastGr_ = 1;
    Svf svf_[2];
};

class Width : public PluginProcessor {
public:
    Width(const Json& p, double sr) {
        width_ = std::clamp(num(p, "width", 1.4), 0.0, 2.0);
        const double bassHz = std::clamp(num(p, "monoBassHz", 120), 0.0, 300.0);
        g_ = bassHz > 0 ? svfG(bassHz, sr) : 0;
    }
    void process(float* l, float* r, int n, const MidiEvent*, int) override {
        for (int i = 0; i < n; ++i) {
            const double m = 0.5 * (l[i] + r[i]);
            double s = 0.5 * (l[i] - r[i]);
            // Widen the sides, but keep the low end mono (tight, and safe on club systems).
            if (g_ > 0) s = svf_.run(s, g_, 1.4)[2];
            s *= width_;
            l[i] = static_cast<float>(m + s);
            r[i] = static_cast<float>(m - s);
        }
    }
    void setParameter(const std::string& id, double v) override {
        if (id == "width") width_ = std::clamp(v * 2, 0.0, 2.0);
    }
    void reset() override { svf_.reset(); }

private:
    double width_, g_;
    Svf svf_;
};

class AutoFilter : public PluginProcessor {
public:
    AutoFilter(const Json& p, double sr) : sr_(sr) {
        cutoff_ = std::clamp(num(p, "cutoffHz", 1200), 20.0, 18000.0);
        res_ = std::clamp(num(p, "resonance", 0.3), 0.0, 1.0);
        type_ = static_cast<int>(std::clamp(num(p, "type", 0), 0.0, 2.0));
        rate_ = std::max(0.0, num(p, "lfoRate", 0.5));
        lfoDepth_ = std::clamp(num(p, "lfoDepth", 0.5), 0.0, 1.0);
        envDepth_ = std::clamp(num(p, "envDepth", 0.0), 0.0, 1.0);
        mix_ = std::clamp(num(p, "mix", 1.0), 0.0, 1.0);
    }
    void process(float* l, float* r, int n, const MidiEvent*, int) override {
        const double k = 2.0 - 1.9 * res_;
        const double envRel = 1 - std::exp(-1.0 / (0.15 * sr_));
        for (int i = 0; i < n; ++i) {
            phase_ += rate_ / sr_;
            if (phase_ >= 1) phase_ -= 1;
            const double level = std::max(std::abs(l[i]), std::abs(r[i]));
            env_ = level > env_ ? level : env_ + (level - env_) * envRel;
            // Up to +-3 octaves from the LFO, up to +4 octaves from the envelope (touch-wah).
            const double oct = lfoDepth_ * 3.0 * std::sin(kTwoPi * phase_) + envDepth_ * 4.0 * std::min(1.0, env_ * 2);
            const double g = svfG(cutoff_ * std::pow(2.0, oct), sr_);
            float* io[2] = {&l[i], &r[i]};
            for (int c = 0; c < 2; ++c) {
                const auto o = svf_[c].run(*io[c], g, k);
                const double y = type_ == 0 ? o[0] : type_ == 1 ? o[1] * k : o[2];
                *io[c] = static_cast<float>(*io[c] * (1 - mix_) + y * mix_);
            }
        }
    }
    void setParameter(const std::string& id, double v) override {
        if (id == "cutoffHz") cutoff_ = 20.0 * std::pow(900.0, std::clamp(v, 0.0, 1.0));
        else if (id == "resonance") res_ = std::clamp(v, 0.0, 1.0);
        else if (id == "lfoDepth") lfoDepth_ = std::clamp(v, 0.0, 1.0);
        else if (id == "mix") mix_ = std::clamp(v, 0.0, 1.0);
    }
    void reset() override {
        svf_[0].reset();
        svf_[1].reset();
        env_ = 0;
    }

private:
    double sr_, cutoff_, res_, rate_, lfoDepth_, envDepth_, mix_, phase_ = 0, env_ = 0;
    int type_;
    Svf svf_[2];
};

// ================================================================== instruments

// Shared note handling: voices, sustain pedal, pitch bend, mod wheel.
class Instrument : public PluginProcessor {
public:
    explicit Instrument(double sr, int maxVoices = 16) : sr_(sr), voices_(static_cast<size_t>(maxVoices)) {}
    void process(float* l, float* r, int n, const MidiEvent* ev, int nev) override {
        int e = 0;
        for (int i = 0; i < n; ++i) {
            while (e < nev && ev[e].frameOffset <= i) handle(ev[e++]);
            double outL = 0, outR = 0;
            for (auto& v : voices_)
                if (v.active) render(v, outL, outR);
            post(outL, outR);
            tick();
            l[i] += static_cast<float>(outL * level_);
            r[i] += static_cast<float>(outR * level_);
        }
        while (e < nev) handle(ev[e++]);
    }
    void setParameter(const std::string& id, double v) override {
        if (id == "level") level_ = std::clamp(v, 0.0, 1.0);
    }
    void reset() override {
        for (auto& v : voices_) v = Voice{};
        sustain_ = false;
        bend_ = 1;
        mod_ = 0;
    }

protected:
    struct Voice {
        bool active = false, on = false, sustained = false;
        int note = 0;
        double vel = 0, freq = 0, age = 0, env = 0, env2 = 0, released = 0;
        double ph[16] = {};
        double state[8] = {};
        std::vector<float> line;  // pluck string
        size_t pos = 0;
    };
    virtual void start(Voice& v) = 0;
    virtual void render(Voice& v, double& l, double& r) = 0;
    virtual void tick() {}
    virtual void post(double&, double&) {}  // on the sum of all voices (shared effects)
    bool held(const Voice& v) const { return v.on || v.sustained; }
    double pitchMul() const { return bend_; }

    double sr_, level_ = 0.3, mod_ = 0;
    std::vector<Voice> voices_;

private:
    void handle(const MidiEvent& e) {
        if (e.kind == MidiEvent::Kind::PitchBend) {
            bend_ = std::pow(2.0, (e.velocity - kPitchBendCentre) / 8192.0 * 2.0 / 12.0);
            return;
        }
        if (e.kind == MidiEvent::Kind::Control) {
            if (e.pitch == kCcSustain) {
                sustain_ = e.velocity >= 64;
                if (!sustain_)
                    for (auto& v : voices_) v.sustained = false;
            } else if (e.pitch == kCcModWheel) {
                mod_ = e.velocity / 127.0;
            } else if (e.pitch == 123) {
                for (auto& v : voices_) v.on = v.sustained = false;
            }
            return;
        }
        if (e.noteOn && e.velocity > 0) {
            Voice* slot = nullptr;
            for (auto& v : voices_)
                if (!v.active) {
                    slot = &v;
                    break;
                }
            if (!slot) {  // steal the oldest released voice, else the oldest
                double oldest = -1;
                for (auto& v : voices_)
                    if (v.age > oldest && !held(v)) oldest = v.age, slot = &v;
                if (!slot)
                    for (auto& v : voices_)
                        if (v.age > oldest) oldest = v.age, slot = &v;
            }
            *slot = Voice{};
            slot->active = slot->on = true;
            slot->note = e.pitch;
            slot->vel = e.velocity / 127.0;
            slot->freq = 440.0 * std::pow(2.0, (e.pitch - 69) / 12.0);
            start(*slot);
        } else {
            for (auto& v : voices_)
                if (v.active && v.on && v.note == e.pitch) {
                    v.on = false;
                    v.sustained = sustain_;
                }
        }
    }
    bool sustain_ = false;
    double bend_ = 1;
};

// Electric piano: two-operator FM (a tine's bright attack mellowing as it decays), with
// velocity brightening the tone, a gentle bell and stereo tremolo.
class Keys : public Instrument {
public:
    Keys(const Json& p, double sr) : Instrument(sr) {
        tone_ = std::clamp(num(p, "tone", 0.5), 0.0, 1.0);
        decay_ = std::clamp(num(p, "decay", 0.6), 0.0, 1.0);
        trem_ = std::clamp(num(p, "tremolo", 0.3), 0.0, 1.0);
        level_ = num(p, "level", 0.3);
    }
    void start(Voice& v) override { v.env = 1; }
    void render(Voice& v, double& l, double& r) override {
        const double t = v.age / sr_;
        const double decayS = 0.6 + decay_ * 4.0 + 80.0 / std::max(40.0, v.freq);  // low notes ring longer
        double amp = std::exp(-t / decayS) * (0.4 + 0.6 * v.vel);
        if (!held(v)) {
            v.released += 1.0 / sr_;
            amp *= std::exp(-v.released / 0.08);
            if (v.released > 0.6) v.active = false;
        }
        const double index = (0.6 + 2.4 * tone_ * v.vel) * std::exp(-t / 0.35);  // brightness fades
        const double f = v.freq * pitchMul();
        v.ph[1] += f / sr_;
        v.ph[0] += f / sr_;
        v.ph[2] += f * 14.0 / sr_;  // a faint high "tine" partial on the attack
        const double mod = std::sin(kTwoPi * v.ph[1]) * index;
        const double s = std::sin(kTwoPi * v.ph[0] + mod) * amp + 0.04 * std::sin(kTwoPi * v.ph[2]) * std::exp(-t / 0.05) * v.vel;
        const double pan = 0.5 + 0.5 * trem_ * std::sin(kTwoPi * lfo_);
        l += s * (1 - pan) * 1.4;
        r += s * pan * 1.4;
        v.age += 1;
    }
    void tick() override {
        lfo_ += 4.5 / sr_;
        if (lfo_ >= 1) lfo_ -= 1;
    }

private:
    double tone_, decay_, trem_, lfo_ = 0;
};

// Tonewheel-style organ: nine drawbars (16' to 1'), key click, percussion and a vibrato/chorus.
class Organ : public Instrument {
public:
    Organ(const Json& p, double sr) : Instrument(sr) {
        const double def[9] = {0.8, 0.8, 0.8, 0, 0, 0, 0, 0, 0};  // the classic 888000000
        for (int i = 0; i < 9; ++i) bars_[i] = std::clamp(num(p, ("d" + std::to_string(i + 1)).c_str(), def[i]), 0.0, 1.0);
        perc_ = std::clamp(num(p, "percussion", 0.4), 0.0, 1.0);
        vib_ = std::clamp(num(p, "vibrato", 0.3), 0.0, 1.0);
        level_ = num(p, "level", 0.12);
        delay_.init(static_cast<size_t>(sr * 0.01));
    }
    void start(Voice& v) override { v.env = 0; }
    void render(Voice& v, double& l, double& r) override {
        static const double ratios[9] = {0.5, 1.5, 1, 2, 3, 4, 5, 6, 8};
        v.env = held(v) ? std::min(1.0, v.env + 1.0 / (0.005 * sr_)) : v.env - 1.0 / (0.03 * sr_);
        if (v.env <= 0 && !held(v)) {
            v.active = false;
            return;
        }
        double s = 0;
        const double f = v.freq * pitchMul();
        for (int h = 0; h < 9; ++h) {
            if (bars_[h] <= 0) continue;
            const double hf = f * ratios[h];
            if (hf > sr_ * 0.45) continue;
            v.ph[h] += hf / sr_;
            s += std::sin(kTwoPi * v.ph[h]) * bars_[h];
        }
        // Percussion: a decaying 2nd harmonic on the attack; key click: a tiny burst.
        const double t = v.age / sr_;
        v.ph[9] += f * 2 / sr_;
        s += perc_ * std::sin(kTwoPi * v.ph[9]) * std::exp(-t / 0.2) * 1.5;
        if (t < 0.004) s += 0.3 * std::sin(kTwoPi * f * 7 * t) * (1 - t / 0.004);
        l += s * v.env;
        r += s * v.env;
        v.age += 1;
    }
    void post(double& l, double& r) override {
        // Vibrato/chorus on the summed organ: a modulated delay mixed with the dry sound.
        lfo_ += 6.8 / sr_;
        if (lfo_ >= 1) lfo_ -= 1;
        delay_.push(static_cast<float>(l));
        const double wet = delay_.read(1 + 0.0012 * sr_ * vib_ * (0.5 + 0.5 * std::sin(kTwoPi * lfo_)));
        const double out = l * (1 - vib_ * 0.5) + wet * vib_ * 0.5;
        l = out;
        r = out;
    }

private:
    double bars_[9], perc_, vib_, lfo_ = 0;
    DelayLine delay_;
};

// Bass synth: saw or square plus a sub octave, a resonant 24 dB/oct filter with its own
// envelope, and glide. One voice (monophonic, last note wins), as basses are played.
class Bass : public Instrument {
public:
    Bass(const Json& p, double sr) : Instrument(sr, 1) {
        square_ = num(p, "wave", 0) >= 0.5;
        sub_ = std::clamp(num(p, "sub", 0.5), 0.0, 1.0);
        cutoff_ = std::clamp(num(p, "cutoff", 0.3), 0.0, 1.0);
        envAmt_ = std::clamp(num(p, "envAmount", 0.5), 0.0, 1.0);
        decay_ = std::clamp(num(p, "decay", 0.3), 0.0, 1.0);
        glide_ = std::clamp(num(p, "glide", 0.0), 0.0, 1.0);
        level_ = num(p, "level", 0.35);
    }
    void start(Voice& v) override {
        v.env = 0;
        v.state[4] = lastFreq_ > 0 && glide_ > 0 ? lastFreq_ : v.freq;  // glide from the last note
        lastFreq_ = v.freq;
    }
    void render(Voice& v, double& l, double& r) override {
        const double t = v.age / sr_;
        v.env = held(v) ? std::min(1.0, v.env + 1.0 / (0.003 * sr_)) : v.env - 1.0 / (0.06 * sr_);
        if (v.env <= 0 && !held(v)) {
            v.active = false;
            return;
        }
        const double glideCoef = glide_ > 0 ? 1 - std::exp(-1.0 / (glide_ * 0.25 * sr_)) : 1.0;
        v.state[4] += (v.freq - v.state[4]) * glideCoef;
        const double f = v.state[4] * pitchMul();
        const double dt = f / sr_;
        v.ph[0] += dt;
        if (v.ph[0] >= 1) v.ph[0] -= 1;
        v.ph[1] += dt * 0.5;
        if (v.ph[1] >= 1) v.ph[1] -= 1;
        auto blep = [](double t2, double d) {
            if (t2 < d) {
                const double x = t2 / d;
                return x + x - x * x - 1.0;
            }
            if (t2 > 1 - d) {
                const double x = (t2 - 1) / d;
                return x * x + x + x + 1.0;
            }
            return 0.0;
        };
        double osc = 2 * v.ph[0] - 1 - blep(v.ph[0], dt);
        if (square_) {
            double p2 = v.ph[0] + 0.5;
            if (p2 >= 1) p2 -= 1;
            osc = osc - (2 * p2 - 1 - blep(p2, dt));
        }
        osc += sub_ * std::sin(kTwoPi * v.ph[1]) * 1.2;
        // Filter: cutoff from 40 Hz up, plus an envelope sweep that decays.
        const double fenv = std::exp(-t / (0.05 + decay_ * 0.8));
        const double hz = 40.0 * std::pow(200.0, std::clamp(cutoff_ + envAmt_ * fenv * (0.5 + 0.5 * v.vel), 0.0, 1.0));
        const double g = svfG(hz, sr_);
        auto a = svfA_.run(osc, g, 1.2), b = svfB_.run(a[0], g, 1.2);
        const double s = b[0] * v.env * (0.5 + 0.5 * v.vel) * 0.9;
        l += s;
        r += s;
        v.age += 1;
    }

private:
    bool square_;
    double sub_, cutoff_, envAmt_, decay_, glide_, lastFreq_ = 0;
    Svf svfA_, svfB_;
};

// Pad / strings: seven detuned saws per note (a "supersaw" ensemble), slow attack, a
// low-pass for warmth, spread across the stereo field.
class Pad : public Instrument {
public:
    Pad(const Json& p, double sr) : Instrument(sr, 12) {
        detune_ = std::clamp(num(p, "detune", 0.4), 0.0, 1.0);
        bright_ = std::clamp(num(p, "brightness", 0.5), 0.0, 1.0);
        attack_ = 0.02 + std::clamp(num(p, "attack", 0.4), 0.0, 1.0) * 2.0;
        release_ = 0.1 + std::clamp(num(p, "release", 0.5), 0.0, 1.0) * 3.0;
        level_ = num(p, "level", 0.12);
    }
    void start(Voice& v) override {
        // Random-ish start phases so the voices don't line up into a click.
        for (int k = 0; k < 7; ++k) v.ph[k] = std::fmod(0.137 * (k + 1) * (v.note + 3), 1.0);
    }
    void render(Voice& v, double& l, double& r) override {
        v.env = held(v) ? std::min(1.0, v.env + 1.0 / (attack_ * sr_)) : v.env - 1.0 / (release_ * sr_);
        if (v.env <= 0 && !held(v)) {
            v.active = false;
            return;
        }
        static const double offs[7] = {-1, -0.66, -0.33, 0, 0.33, 0.66, 1};
        double sl = 0, sr = 0;
        const double f = v.freq * pitchMul();
        for (int k = 0; k < 7; ++k) {
            const double fk = f * std::pow(2.0, offs[k] * detune_ * 0.25 / 12.0 * (1 + 0.3 * mod_));
            const double dt = fk / sr_;
            v.ph[k] += dt;
            if (v.ph[k] >= 1) v.ph[k] -= 1;
            double s = 2 * v.ph[k] - 1;
            if (v.ph[k] < dt) {
                const double x = v.ph[k] / dt;
                s -= x + x - x * x - 1.0;
            } else if (v.ph[k] > 1 - dt) {
                const double x = (v.ph[k] - 1) / dt;
                s -= x * x + x + x + 1.0;
            }
            const double pan = (offs[k] + 1) / 2;
            sl += s * (1 - pan);
            sr += s * pan;
        }
        l += sl * v.env * (0.5 + 0.5 * v.vel) * 0.35;
        r += sr * v.env * (0.5 + 0.5 * v.vel) * 0.35;
        v.age += 1;
    }
    void post(double& l, double& r) override {  // warmth: one low-pass per side on the whole pad
        const double g = svfG(600.0 * std::pow(20.0, bright_), sr_);
        l = flt_[0].run(l, g, 1.0)[0];
        r = flt_[1].run(r, g, 1.0)[0];
    }

private:
    double detune_, bright_, attack_, release_;
    Svf flt_[2];
};

// Plucked string (Karplus-Strong): a burst of noise through a tuned, damped delay loop.
class Pluck : public Instrument {
public:
    Pluck(const Json& p, double sr) : Instrument(sr, 12) {
        bright_ = std::clamp(num(p, "brightness", 0.6), 0.0, 1.0);
        decay_ = std::clamp(num(p, "decay", 0.6), 0.0, 1.0);
        level_ = num(p, "level", 0.4);
    }
    void start(Voice& v) override {
        const auto len = static_cast<size_t>(std::max(2.0, sr_ / v.freq));
        v.line.assign(len, 0.f);
        uint32_t seed = 2463534242u ^ static_cast<uint32_t>(v.note * 7919);
        double lp = 0;
        for (auto& s : v.line) {
            seed ^= seed << 13;
            seed ^= seed >> 17;
            seed ^= seed << 5;
            const double noise = (seed & 0xFFFF) / 32767.5 - 1.0;
            lp += (noise - lp) * (0.2 + 0.8 * bright_ * v.vel);  // softer pick = darker
            s = static_cast<float>(lp * v.vel);
        }
        v.pos = 0;
        v.state[0] = 0;
    }
    void render(Voice& v, double& l, double& r) override {
        if (v.line.empty()) {
            v.active = false;
            return;
        }
        const size_t n = v.line.size();
        const float cur = v.line[v.pos], next = v.line[(v.pos + 1) % n];
        // Loop filter: average (low-pass) and a decay factor set by the note length.
        double loss = 0.990 + 0.0098 * decay_;
        if (!held(v)) loss *= 0.985;  // let go: damp quickly
        const double y = 0.5 * (cur + next) * loss;
        v.line[v.pos] = static_cast<float>(y);
        v.pos = (v.pos + 1) % n;
        l += cur * 0.9;
        r += cur * 0.9;
        if (std::abs(cur) < 1e-4) {
            if (++v.state[1] > n * 4) v.active = false;
        } else {
            v.state[1] = 0;
        }
        v.age += 1;
    }

private:
    double bright_, decay_;
};

// Band-limited sawtooth (PolyBLEP): bright without aliasing fizz.
double blepSaw(double& ph, double dt) {
    double y = 2 * ph - 1;
    if (ph < dt) {
        const double x = ph / dt;
        y -= x + x - x * x - 1;
    } else if (ph > 1 - dt) {
        const double x = (ph - 1) / dt;
        y -= x * x + x + x + 1;
    }
    ph += dt;
    if (ph >= 1) ph -= 1;
    return y;
}

// Acoustic-style piano: eight slightly stretched (inharmonic) string partials, the upper ones
// dying first; a fast then slow decay; two detuned strings beating on the fundamental; a soft
// hammer thump; harder playing = brighter. Low notes ring longer; the damper stops a note.
class Piano : public Instrument {
public:
    Piano(const Json& p, double sr) : Instrument(sr, 24) {
        tone_ = std::clamp(num(p, "tone", 0.5), 0.0, 1.0);
        decay_ = std::clamp(num(p, "decay", 0.5), 0.0, 1.0);
        width_ = std::clamp(num(p, "width", 0.5), 0.0, 1.0);
        level_ = num(p, "level", 0.35);
    }
    void start(Voice& v) override {
        v.env = 1;
        v.state[0] = 0;  // hammer noise filter
        v.state[1] = 0.5 + width_ * 0.5 * std::clamp((v.note - 60) / 30.0, -1.0, 1.0);  // pan: low left, high right
    }
    void render(Voice& v, double& l, double& r) override {
        const double t = v.age / sr_;
        const double base = (2.0 + decay_ * 9.0) * std::pow(2.0, -(v.note - 60) / 24.0);
        const double bright = 1.25 - 0.75 * std::clamp(tone_ * 0.6 + v.vel * 0.6, 0.0, 1.0);
        const double B = 0.00012 * std::pow(2.0, (v.note - 60) / 18.0);  // string stiffness
        const double f = v.freq * pitchMul();
        double s = 0;
        for (int k = 1; k <= 8; ++k) {
            const double fk = f * k * std::sqrt(1 + B * k * k);
            if (fk > sr_ * 0.45) break;
            const double ak = 1.0 / std::pow(static_cast<double>(k), bright + 0.4);
            const double dk = base / (1 + 0.55 * (k - 1));
            const double env = 0.65 * std::exp(-t / (dk * 0.22)) + 0.35 * std::exp(-t / dk);
            v.ph[k] += fk / sr_;
            if (v.ph[k] >= 1) v.ph[k] -= 1;
            s += ak * env * std::sin(kTwoPi * v.ph[k]);
        }
        // Second string, a hair sharp: the gentle beating of a real unison.
        v.ph[9] += f * 1.0009 / sr_;
        if (v.ph[9] >= 1) v.ph[9] -= 1;
        s += 0.45 * (0.65 * std::exp(-t / (base * 0.22)) + 0.35 * std::exp(-t / base)) * std::sin(kTwoPi * v.ph[9]);
        // Hammer: a short, dull thump.
        if (t < 0.02) {
            noise_ ^= noise_ << 13;
            noise_ ^= noise_ >> 17;
            noise_ ^= noise_ << 5;
            const double nz = (noise_ & 0xFFFF) / 32767.5 - 1.0;
            v.state[0] += (nz - v.state[0]) * 0.08;
            s += v.state[0] * 0.5 * v.vel * (1 - t / 0.02);
        }
        double amp = (0.25 + 0.75 * v.vel) * 0.6;
        if (!held(v)) {
            v.released += 1.0 / sr_;
            amp *= std::exp(-v.released / 0.09);  // the damper
            if (v.released > 0.8) v.active = false;
        }
        if (t > base * 4) v.active = false;
        const double pan = v.state[1];
        l += s * amp * (1.2 - pan * 0.4);
        r += s * amp * (0.8 + pan * 0.4);
        v.age += 1;
    }

private:
    double tone_, decay_, width_;
    uint32_t noise_ = 0x9E3779B9u;
};

// Mallets: modal synthesis of struck bars and tines (each type's own overtone ratios), with a
// mallet click. Vibraphone has its motor tremolo; let go (pedal up) and it's damped.
class Mallets : public Instrument {
public:
    Mallets(const Json& p, double sr) : Instrument(sr, 16) {
        type_ = static_cast<int>(std::clamp(num(p, "type", 0), 0.0, 3.0));
        decay_ = std::clamp(num(p, "decay", 0.5), 0.0, 1.0);
        level_ = num(p, "level", 0.4);
    }
    void start(Voice& v) override { v.env = 1; }
    void render(Voice& v, double& l, double& r) override {
        struct Mode { double ratio, amp, decay; };
        static const Mode marimba[] = {{1, 1, 1.1}, {3.93, 0.35, 0.22}, {9.24, 0.12, 0.07}};
        static const Mode vibes[] = {{1, 1, 3.5}, {3.99, 0.4, 1.0}, {9.9, 0.15, 0.3}};
        static const Mode bells[] = {{1, 1, 2.4}, {2.76, 0.55, 1.4}, {5.40, 0.35, 0.8}, {8.93, 0.2, 0.45}};
        static const Mode kalimba[] = {{1, 1, 1.6}, {5.93, 0.25, 0.3}, {13.0, 0.07, 0.1}};
        const Mode* modes = type_ == 1 ? vibes : type_ == 2 ? bells : type_ == 3 ? kalimba : marimba;
        const int count = type_ == 2 ? 4 : 3;
        const double t = v.age / sr_;
        const double scale = (0.5 + decay_) * std::pow(2.0, -(v.note - 60) / 36.0);
        const double f = v.freq * pitchMul();
        double s = 0;
        for (int k = 0; k < count; ++k) {
            const double fk = f * modes[k].ratio;
            if (fk > sr_ * 0.45) continue;
            v.ph[k] += fk / sr_;
            if (v.ph[k] >= 1) v.ph[k] -= 1;
            const double brightAmp = k == 0 ? 1.0 : (0.4 + 0.8 * v.vel);
            s += modes[k].amp * brightAmp * std::exp(-t / (modes[k].decay * scale)) * std::sin(kTwoPi * v.ph[k]);
        }
        if (t < 0.004) {  // the mallet's click
            noise_ ^= noise_ << 13;
            noise_ ^= noise_ >> 17;
            noise_ ^= noise_ << 5;
            s += ((noise_ & 0xFFFF) / 32767.5 - 1.0) * 0.25 * v.vel * (1 - t / 0.004);
        }
        double amp = (0.3 + 0.7 * v.vel) * 0.7;
        if (type_ == 1) amp *= 1.0 - 0.3 * (0.5 + 0.5 * std::sin(kTwoPi * motor_));  // vibraphone motor
        if (!held(v)) {
            v.released += 1.0 / sr_;
            amp *= std::exp(-v.released / (type_ == 1 ? 0.15 : 0.4));
            if (v.released > 1.6) v.active = false;
        }
        if (t > 8.0 * scale) v.active = false;
        l += s * amp;
        r += s * amp;
        v.age += 1;
    }
    void tick() override {
        motor_ += 5.5 / sr_;
        if (motor_ >= 1) motor_ -= 1;
    }

private:
    int type_;
    double decay_, motor_ = 0;
    uint32_t noise_ = 0x2545F491u;
};

// Brass section: detuned saws through a filter that opens on the attack ("blat") and settles,
// a breathy swell in, and vibrato on the mod wheel.
class Brass : public Instrument {
public:
    Brass(const Json& p, double sr) : Instrument(sr, 12) {
        bright_ = std::clamp(num(p, "brightness", 0.6), 0.0, 1.0);
        attack_ = std::clamp(num(p, "attack", 0.3), 0.0, 1.0);
        level_ = num(p, "level", 0.3);
    }
    void start(Voice& v) override { v.env = 0; }
    void render(Voice& v, double& l, double& r) override {
        const double t = v.age / sr_;
        const double atk = 0.015 + attack_ * 0.2;
        double amp = std::min(1.0, t / atk);
        // Filter: jumps open on the attack, settles to a sustain level.
        const double fenv = 0.55 + 0.45 * std::exp(-t / 0.18) * std::min(1.0, t / (atk * 0.7));
        const double vib = 1 + (0.006 * mod_ + 0.002 * std::min(1.0, t / 0.8)) * std::sin(kTwoPi * 5.2 * t);
        const double f = v.freq * pitchMul() * vib;
        double s = 0;
        const double det[3] = {1.0, 1.0035, 0.9968};
        for (int k = 0; k < 3; ++k) s += blepSaw(v.ph[k], f * det[k] / sr_);
        s /= 3;
        const double cutoff = std::min(sr_ * 0.42, f * (1.2 + (3 + 9 * bright_) * v.vel * fenv));
        const double g = std::tan(kPi * cutoff / sr_);
        // Two-pole low-pass (state-variable, stored in the voice).
        const double k2 = 1.2;
        const double a1 = 1 / (1 + g * (g + k2)), a2 = g * a1, a3 = g * a2;
        const double v3 = s - v.state[3];
        const double v1 = a1 * v.state[2] + a2 * v3;
        const double v2 = v.state[3] + a2 * v.state[2] + a3 * v3;
        v.state[2] = 2 * v1 - v.state[2];
        v.state[3] = 2 * v2 - v.state[3];
        s = v2;
        if (!held(v)) {
            v.released += 1.0 / sr_;
            amp *= std::exp(-v.released / 0.12);
            if (v.released > 0.8) v.active = false;
        }
        amp *= 0.5 + 0.5 * v.vel;
        l += s * amp;
        r += s * amp;
        v.age += 1;
    }

private:
    double bright_, attack_;
};

// Mono lead: three detuned saws (or squares), a resonant low-pass, glide between notes, vibrato
// on the mod wheel. One voice, like a classic lead synth.
class Lead : public Instrument {
public:
    Lead(const Json& p, double sr) : Instrument(sr, 1) {
        square_ = num(p, "wave", 0) > 0.5;
        detune_ = std::clamp(num(p, "detune", 0.3), 0.0, 1.0);
        cutoff_ = std::clamp(num(p, "cutoff", 0.6), 0.0, 1.0);
        res_ = std::clamp(num(p, "resonance", 0.3), 0.0, 1.0);
        glide_ = std::clamp(num(p, "glide", 0.2), 0.0, 1.0);
        level_ = num(p, "level", 0.3);
    }
    void start(Voice& v) override {
        v.state[0] = last_ > 0 ? last_ : v.freq;  // glide from the last note
        v.env = 0;
    }
    void render(Voice& v, double& l, double& r) override {
        const double t = v.age / sr_;
        const double coef = glide_ <= 0.001 ? 1.0 : 1.0 - std::exp(-1.0 / (sr_ * (0.005 + glide_ * 0.25)));
        v.state[0] += (v.freq - v.state[0]) * coef;
        last_ = v.state[0];
        const double vib = 1 + 0.008 * mod_ * std::sin(kTwoPi * 5.5 * t);
        const double f = v.state[0] * pitchMul() * vib;
        const double spread = 0.002 + detune_ * 0.012;
        const double det[3] = {1.0, 1 + spread, 1 - spread};
        double s = 0;
        for (int k = 0; k < 3; ++k) {
            const double dt = f * det[k] / sr_;
            if (square_) {
                double ph2 = v.ph[k] + 0.5;
                if (ph2 >= 1) ph2 -= 1;
                double a = v.ph[k];
                s += 0.5 * (blepSaw(a, dt) - blepSaw(ph2, dt));
                v.ph[k] = a;
            } else {
                s += blepSaw(v.ph[k], dt);
            }
        }
        s /= 3;
        const double cutoff = std::min(sr_ * 0.42, 80.0 * std::pow(200.0, cutoff_) * (0.7 + 0.6 * v.vel));
        const double g = std::tan(kPi * cutoff / sr_);
        const double k2 = 2.0 - 1.85 * res_;
        const double a1 = 1 / (1 + g * (g + k2)), a2 = g * a1, a3 = g * a2;
        const double v3 = s - v.state[3];
        const double v1 = a1 * v.state[2] + a2 * v3;
        const double v2 = v.state[3] + a2 * v.state[2] + a3 * v3;
        v.state[2] = 2 * v1 - v.state[2];
        v.state[3] = 2 * v2 - v.state[3];
        s = std::tanh(v2 * 1.2);
        double amp = std::min(1.0, t / 0.004);
        if (!held(v)) {
            v.released += 1.0 / sr_;
            amp *= std::exp(-v.released / 0.08);
            if (v.released > 0.6) v.active = false;
        }
        amp *= 0.6 + 0.4 * v.vel;
        l += s * amp;
        r += s * amp;
        v.age += 1;
    }

private:
    bool square_;
    double detune_, cutoff_, res_, glide_, last_ = 0;
};

// ------------------------------------------------------------------ newer built-ins

// Pitch shifter: two read heads sweep through a short delay line at the pitch ratio, each faded
// in and out with a raised-cosine window half a cycle apart (smooth, low-latency).
class PitchShift : public PluginProcessor {
public:
    PitchShift(const Json& p, double sr) {
        semis_ = std::clamp(num(p, "semitones", 12), -24.0, 24.0);
        cents_ = std::clamp(num(p, "cents", 0), -50.0, 50.0);
        mix_ = std::clamp(num(p, "mix", 1.0), 0.0, 1.0);
        window_ = 0.05 * sr;  // 50 ms grains
        for (auto& d : dl_) d.init(static_cast<size_t>(window_ * 2 + 8));
    }
    void process(float* l, float* r, int n, const MidiEvent*, int) override {
        const double ratio = std::pow(2.0, (semis_ + cents_ / 100.0) / 12.0);
        const double step = (1.0 - ratio) / window_;  // phase advance per sample
        float* io[2] = {l, r};
        for (int i = 0; i < n; ++i) {
            phase_ += step;
            phase_ -= std::floor(phase_);
            const double p2 = phase_ + 0.5 - std::floor(phase_ + 0.5);
            const double g1 = 0.5 - 0.5 * std::cos(kTwoPi * phase_), g2 = 0.5 - 0.5 * std::cos(kTwoPi * p2);
            for (int c = 0; c < 2; ++c) {
                dl_[c].push(io[c][i]);
                const float wet = static_cast<float>(dl_[c].read(1 + phase_ * window_) * g1 + dl_[c].read(1 + p2 * window_) * g2);
                io[c][i] = static_cast<float>(io[c][i] * (1 - mix_) + wet * mix_);
            }
        }
    }
    void setParameter(const std::string& id, double v) override {
        if (id == "semitones") semis_ = -24 + 48 * std::clamp(v, 0.0, 1.0);
        else if (id == "cents") cents_ = -50 + 100 * std::clamp(v, 0.0, 1.0);
        else if (id == "mix") mix_ = std::clamp(v, 0.0, 1.0);
    }
    void reset() override {
        for (auto& d : dl_) d.clear();
        phase_ = 0;
    }

private:
    double semis_, cents_, mix_, window_, phase_ = 0;
    std::array<DelayLine, 2> dl_;
};

// Tape echo: a delay whose time wobbles (wow and flutter), with a darkening, saturating
// feedback path, so repeats get warmer and softer as they fade.
class TapeEcho : public PluginProcessor {
public:
    TapeEcho(const Json& p, double sr) : sr_(sr) {
        timeMs_ = std::clamp(num(p, "timeMs", 350), 20.0, 1500.0);
        feedback_ = std::clamp(num(p, "feedback", 0.45), 0.0, 0.95);
        wow_ = std::clamp(num(p, "wow", 0.3), 0.0, 1.0);
        tone_ = std::clamp(num(p, "tone", 0.5), 0.0, 1.0);
        drive_ = std::clamp(num(p, "drive", 0.3), 0.0, 1.0);
        mix_ = std::clamp(num(p, "mix", 0.35), 0.0, 1.0);
        for (auto& d : dl_) d.init(static_cast<size_t>(sr * 1.6));
    }
    void process(float* l, float* r, int n, const MidiEvent*, int) override {
        const double base = timeMs_ * 0.001 * sr_;
        const double g = svfG(1200.0 * std::pow(10.0, tone_ * 1.0), sr_);
        const double hp = svfG(80.0, sr_);
        const double k = 1.0 + drive_ * 4.0;
        float* io[2] = {l, r};
        for (int i = 0; i < n; ++i) {
            wowPh_ += 0.6 / sr_;
            flutPh_ += 7.1 / sr_;
            wowPh_ -= std::floor(wowPh_);
            flutPh_ -= std::floor(flutPh_);
            const double mod = wow_ * (0.004 * std::sin(kTwoPi * wowPh_) + 0.0008 * std::sin(kTwoPi * flutPh_)) * sr_;
            for (int c = 0; c < 2; ++c) {
                const double d = std::max(2.0, base + mod + (c ? 0.003 * sr_ * wow_ : 0.0));
                double e = dl_[c].read(d);
                e = lp_[c].run(e, g, 1.4)[0];          // darker each pass
                e = e - hpf_[c].run(e, hp, 1.4)[0];    // and thinner at the bottom
                const double fb = std::tanh(k * (io[c][i] + feedback_ * e)) / k;
                dl_[c].push(static_cast<float>(fb));
                io[c][i] = static_cast<float>(io[c][i] * (1 - mix_ * 0.5) + e * mix_);
            }
        }
    }
    void setParameter(const std::string& id, double v) override {
        v = std::clamp(v, 0.0, 1.0);
        if (id == "feedback") feedback_ = v * 0.95;
        else if (id == "wow") wow_ = v;
        else if (id == "tone") tone_ = v;
        else if (id == "drive") drive_ = v;
        else if (id == "mix") mix_ = v;
        else if (id == "timeMs") timeMs_ = 20 + v * 1480;
    }
    void reset() override {
        for (auto& d : dl_) d.clear();
        for (auto& f : lp_) f.reset();
        for (auto& f : hpf_) f.reset();
    }

private:
    double sr_, timeMs_, feedback_, wow_, tone_, drive_, mix_, wowPh_ = 0, flutPh_ = 0;
    std::array<DelayLine, 2> dl_;
    std::array<Svf, 2> lp_, hpf_;
};

// Transient shaper: a fast and a slow envelope follower; where the fast one is above the slow
// one is the attack (punch), where it's below is the sustain (body and room).
class TransientShaper : public PluginProcessor {
public:
    TransientShaper(const Json& p, double sr) {
        attack_ = std::clamp(num(p, "attack", 0.5), -1.0, 1.0);
        sustain_ = std::clamp(num(p, "sustain", 0.0), -1.0, 1.0);
        out_ = dbToLin(num(p, "outputDb", 0));
        auto c = [sr](double s) { return std::exp(-1.0 / (s * sr)); };
        a1_ = c(0.001), a30_ = c(0.03), r30_ = c(0.03), r150_ = c(0.15), r400_ = c(0.4), sm_ = c(0.002), r20_ = c(0.02);
    }
    void process(float* l, float* r, int n, const MidiEvent*, int) override {
        auto follow = [](double& e, double x, double att, double rel) { e = x > e ? att * e + (1 - att) * x : rel * e + (1 - rel) * x; };
        for (int i = 0; i < n; ++i) {
            // Level: instant attack, 20 ms release, so a steady note reads as a steady level.
            const double in = std::max(std::abs(l[i]), std::abs(r[i]));
            level_ = in > level_ ? in : r20_ * level_ + (1 - r20_) * in;
            const double x = level_;
            // Attack: a fast-attack follower runs ahead of a slow-attack one at the start of a hit.
            follow(aFast_, x, a1_, r150_);
            follow(aSlow_, x, a30_, r150_);
            // Sustain: a slow-release follower stays above a fast-release one while a sound decays.
            follow(sFast_, x, a1_, r30_);
            follow(sSlow_, x, a1_, r400_);
            const double att = std::clamp(std::log2((aFast_ + 1e-5) / (aSlow_ + 1e-5)), 0.0, 1.0);
            const double sus = std::clamp(std::log2((sSlow_ + 1e-5) / (sFast_ + 1e-5)), 0.0, 1.0);
            const double target = 12.0 * (attack_ * att + sustain_ * sus);  // up to +/-12 dB
            db_ = sm_ * db_ + (1 - sm_) * target;
            const double g = std::pow(10.0, db_ / 20.0) * out_;
            l[i] = static_cast<float>(l[i] * g);
            r[i] = static_cast<float>(r[i] * g);
        }
    }
    void setParameter(const std::string& id, double v) override {
        v = std::clamp(v, 0.0, 1.0);
        if (id == "attack") attack_ = v * 2 - 1;
        else if (id == "sustain") sustain_ = v * 2 - 1;
    }
    void reset() override { level_ = aFast_ = aSlow_ = sFast_ = sSlow_ = db_ = 0; }

private:
    double attack_, sustain_, out_, a1_, a30_, r30_, r150_, r400_, sm_, r20_;
    double level_ = 0, aFast_ = 0, aSlow_ = 0, sFast_ = 0, sSlow_ = 0, db_ = 0;
};

// Room: a small space. Early reflections (tapped delays, different per side) into a short
// diffuse tail (allpass diffusers into a damped feedback comb network).
class Room : public PluginProcessor {
public:
    Room(const Json& p, double sr) : sr_(sr) {
        size_ = std::clamp(num(p, "size", 0.4), 0.0, 1.0);
        decay_ = std::clamp(num(p, "decay", 0.4), 0.0, 1.0);
        tone_ = std::clamp(num(p, "tone", 0.5), 0.0, 1.0);
        mix_ = std::clamp(num(p, "mix", 0.3), 0.0, 1.0);
        er_.init(static_cast<size_t>(sr * 0.12));
        for (auto& a : ap_) a.init(static_cast<size_t>(sr * 0.02));
        for (auto& c : comb_) c.init(static_cast<size_t>(sr * 0.1));
    }
    void process(float* l, float* r, int n, const MidiEvent*, int) override {
        static constexpr double kTaps[6] = {0.0043, 0.0089, 0.0127, 0.0191, 0.0241, 0.0317};
        static constexpr double kComb[4] = {0.0297, 0.0371, 0.0411, 0.0437};
        static constexpr double kAp[2] = {0.0050, 0.0017};
        const double scale = 0.5 + size_ * 1.5;
        const double fb = 0.55 + decay_ * 0.4;
        const double damp = 0.2 + (1 - tone_) * 0.6;
        for (int i = 0; i < n; ++i) {
            const double in = 0.5 * (l[i] + r[i]);
            er_.push(static_cast<float>(in));
            double el = 0, erR = 0;
            for (int t = 0; t < 6; ++t) {
                const double v = er_.read(kTaps[t] * scale * sr_) * (1.0 - t * 0.12);
                (t % 2 ? erR : el) += v;
            }
            // Diffuse tail from the early reflections.
            double x = 0.5 * (el + erR) * 0.6;
            for (int a = 0; a < 2; ++a) {
                const double d = ap_[static_cast<size_t>(a)].read(kAp[a] * scale * sr_);
                const double y = -0.6 * x + d;
                ap_[static_cast<size_t>(a)].push(static_cast<float>(x + 0.6 * y));
                x = y;
            }
            double tl = 0, tr = 0;
            for (int c = 0; c < 4; ++c) {
                const auto ci = static_cast<size_t>(c);
                const double y = comb_[ci].read(kComb[c] * scale * sr_);
                lpState_[ci] = y * (1 - damp) + lpState_[ci] * damp;
                comb_[ci].push(static_cast<float>(x + lpState_[ci] * fb));
                (c % 2 ? tr : tl) += y;
            }
            const double wl = 0.5 * el + 0.35 * tl, wr = 0.5 * erR + 0.35 * tr;
            l[i] = static_cast<float>(l[i] * (1 - mix_ * 0.5) + wl * mix_);
            r[i] = static_cast<float>(r[i] * (1 - mix_ * 0.5) + wr * mix_);
        }
    }
    void setParameter(const std::string& id, double v) override {
        v = std::clamp(v, 0.0, 1.0);
        if (id == "size") size_ = v;
        else if (id == "decay") decay_ = v;
        else if (id == "tone") tone_ = v;
        else if (id == "mix") mix_ = v;
    }
    void reset() override {
        er_.clear();
        for (auto& a : ap_) a.clear();
        for (auto& c : comb_) c.clear();
        lpState_.fill(0);
    }

private:
    double sr_, size_, decay_, tone_, mix_;
    DelayLine er_;
    std::array<DelayLine, 2> ap_;
    std::array<DelayLine, 4> comb_;
    std::array<double, 4> lpState_{};
};

// Tilt EQ: one knob from warm (lows up, highs down) to bright, around 1 kHz, plus a low cut.
class TiltEq : public PluginProcessor {
public:
    TiltEq(const Json& p, double sr) : sr_(sr) {
        tilt_ = std::clamp(num(p, "tiltDb", 3), -12.0, 12.0);
        lowCut_ = std::clamp(num(p, "lowCutHz", 0), 0.0, 300.0);
        out_ = dbToLin(num(p, "outputDb", 0));
    }
    void process(float* l, float* r, int n, const MidiEvent*, int) override {
        const double g = svfG(1000.0, sr_), hg = svfG(std::max(lowCut_, 10.0), sr_);
        const double up = dbToLin(tilt_ / 2), down = dbToLin(-tilt_ / 2);
        float* io[2] = {l, r};
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < n; ++i) {
                double x = io[c][i];
                if (lowCut_ > 0) x = hp_[c].run(x, hg, 1.414)[2];
                const auto b = split_[c].run(x, g, 1.414);
                const double low = b[0], high = x - low;
                io[c][i] = static_cast<float>((low * down + high * up) * out_);
            }
    }
    void setParameter(const std::string& id, double v) override {
        v = std::clamp(v, 0.0, 1.0);
        if (id == "tiltDb") tilt_ = -12 + 24 * v;
        else if (id == "lowCutHz") lowCut_ = 300 * v;
    }
    void reset() override {
        for (auto& f : split_) f.reset();
        for (auto& f : hp_) f.reset();
    }

private:
    double sr_, tilt_, lowCut_, out_;
    std::array<Svf, 2> split_, hp_;
};

// Utility: gain, pan (balance), mono, swap sides, flip either side's polarity.
class Utility : public PluginProcessor {
public:
    explicit Utility(const Json& p) {
        gain_ = num(p, "gainDb", 0);
        pan_ = std::clamp(num(p, "pan", 0), -1.0, 1.0);
        mono_ = num(p, "mono", 0) > 0.5;
        swap_ = num(p, "swap", 0) > 0.5;
        invL_ = num(p, "invertL", 0) > 0.5;
        invR_ = num(p, "invertR", 0) > 0.5;
    }
    void process(float* l, float* r, int n, const MidiEvent*, int) override {
        const double g = dbToLin(gain_);
        const double gl = g * (invL_ ? -1 : 1) * std::min(1.0, 1 - pan_), gr = g * (invR_ ? -1 : 1) * std::min(1.0, 1 + pan_);
        for (int i = 0; i < n; ++i) {
            double a = l[i], b = r[i];
            if (swap_) std::swap(a, b);
            if (mono_) a = b = 0.5 * (a + b);
            l[i] = static_cast<float>(a * gl);
            r[i] = static_cast<float>(b * gr);
        }
    }
    void setParameter(const std::string& id, double v) override {
        v = std::clamp(v, 0.0, 1.0);
        if (id == "gainDb") gain_ = -60 + 84 * v;
        else if (id == "pan") pan_ = v * 2 - 1;
    }
    void reset() override {}

private:
    double gain_, pan_;
    bool mono_, swap_, invL_, invR_;
};

}  // namespace

const std::vector<FactoryPlugin>& factoryPlugins() {
    static const std::vector<FactoryPlugin> v = {
        {kBuiltinChorus, "Ynot Chorus", "Modulation", false, "Thickens and widens: two swirling voices per side."},
        {kBuiltinFlanger, "Ynot Flanger", "Modulation", false, "Jet-plane sweep from a short modulated delay with feedback."},
        {kBuiltinPhaser, "Ynot Phaser", "Modulation", false, "Swooshing notches: 4 or 8 sweeping all-pass stages."},
        {kBuiltinTremolo, "Ynot Tremolo", "Modulation", false, "Volume pulsing, or auto-pan side to side."},
        {kBuiltinDistortion, "Ynot Drive", "Distortion", false, "Tape, tube or fuzz saturation with tone and blend."},
        {kBuiltinBitcrusher, "Ynot Bitcrusher", "Distortion", false, "Lo-fi grit: fewer bits and a lower sample rate."},
        {kBuiltinGate, "Ynot Gate", "Dynamics", false, "Silences noise and bleed between notes and hits."},
        {kBuiltinDeEsser, "Ynot De-Esser", "Dynamics", false, "Tames harsh S and T sounds on vocals."},
        {kBuiltinWidth, "Ynot Stereo Width", "Imaging", false, "Wider or narrower stereo, with the bass kept mono."},
        {kBuiltinAutoFilter, "Ynot Auto Filter", "Filter", false, "Resonant filter swept by an LFO or by your playing (auto-wah)."},
        {kBuiltinPitchShift, "Ynot Pitch Shifter", "Pitch", false, "Shifts pitch up or down (octaves, fifths, detune) in real time."},
        {kBuiltinTapeEcho, "Ynot Tape Echo", "Delay", false, "Warm echoes that wobble and darken as they repeat."},
        {kBuiltinTransient, "Ynot Transient Shaper", "Dynamics", false, "More or less punch on hits, more or less body and room after them."},
        {kBuiltinRoom, "Ynot Room", "Reverb", false, "A small room: early reflections and a short, natural tail."},
        {kBuiltinTiltEq, "Ynot Tilt EQ", "EQ", false, "One knob from warm to bright, with a low cut."},
        {kBuiltinUtility, "Ynot Utility", "Utility", false, "Gain, pan, mono, swap sides and polarity flips."},
        {kBuiltinKeys, "Ynot Keys", "Keyboards", true, "Electric piano: bell-like tines, velocity-sensitive, stereo tremolo."},
        {kBuiltinOrgan, "Ynot Organ", "Keyboards", true, "Tonewheel-style organ: drawbars, percussion, vibrato."},
        {kBuiltinBass, "Ynot Bass", "Bass", true, "Mono synth bass: saw or square, sub, filter envelope, glide."},
        {kBuiltinPad, "Ynot Pad", "Synthesizer", true, "Lush detuned-saw pad and string ensemble with slow attack."},
        {kBuiltinPluck, "Ynot Pluck", "Synthesizer", true, "Plucked string: guitar, harp and koto-like plucks."},
        {kBuiltinPiano, "Ynot Piano", "Keyboards", true, "Acoustic-style piano: rich, velocity-bright, long ringing lows, sustain pedal."},
        {kBuiltinMallets, "Ynot Mallets", "Mallets", true, "Marimba, vibraphone, bells and kalimba."},
        {kBuiltinBrass, "Ynot Brass", "Orchestral", true, "Brass section: bright stabs or soft swells, vibrato on the mod wheel."},
        {kBuiltinLead, "Ynot Lead", "Synthesizer", true, "Mono lead synth: detuned saws or squares, resonant filter, glide."},
    };
    return v;
}

std::unique_ptr<PluginProcessor> makeFactoryPlugin(const std::string& uid, const Json& p, double sr) {
    if (uid == kBuiltinChorus) return std::make_unique<Chorus>(p, sr);
    if (uid == kBuiltinFlanger) return std::make_unique<Flanger>(p, sr);
    if (uid == kBuiltinPhaser) return std::make_unique<Phaser>(p, sr);
    if (uid == kBuiltinTremolo) return std::make_unique<Tremolo>(p, sr);
    if (uid == kBuiltinDistortion) return std::make_unique<Drive>(p, sr);
    if (uid == kBuiltinBitcrusher) return std::make_unique<Bitcrusher>(p);
    if (uid == kBuiltinGate) return std::make_unique<Gate>(p, sr);
    if (uid == kBuiltinDeEsser) return std::make_unique<DeEsser>(p, sr);
    if (uid == kBuiltinWidth) return std::make_unique<Width>(p, sr);
    if (uid == kBuiltinPiano) return std::make_unique<Piano>(p, sr);
    if (uid == kBuiltinMallets) return std::make_unique<Mallets>(p, sr);
    if (uid == kBuiltinBrass) return std::make_unique<Brass>(p, sr);
    if (uid == kBuiltinLead) return std::make_unique<Lead>(p, sr);
    if (uid == kBuiltinPitchShift) return std::make_unique<PitchShift>(p, sr);
    if (uid == kBuiltinTapeEcho) return std::make_unique<TapeEcho>(p, sr);
    if (uid == kBuiltinTransient) return std::make_unique<TransientShaper>(p, sr);
    if (uid == kBuiltinRoom) return std::make_unique<Room>(p, sr);
    if (uid == kBuiltinTiltEq) return std::make_unique<TiltEq>(p, sr);
    if (uid == kBuiltinUtility) return std::make_unique<Utility>(p);
    if (uid == kBuiltinAutoFilter) return std::make_unique<AutoFilter>(p, sr);
    if (uid == kBuiltinKeys) return std::make_unique<Keys>(p, sr);
    if (uid == kBuiltinOrgan) return std::make_unique<Organ>(p, sr);
    if (uid == kBuiltinBass) return std::make_unique<Bass>(p, sr);
    if (uid == kBuiltinPad) return std::make_unique<Pad>(p, sr);
    if (uid == kBuiltinPluck) return std::make_unique<Pluck>(p, sr);
    return nullptr;
}

}  // namespace ynot
