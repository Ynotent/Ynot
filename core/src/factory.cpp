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
        {kBuiltinKeys, "Ynot Keys", "Keyboards", true, "Electric piano: bell-like tines, velocity-sensitive, stereo tremolo."},
        {kBuiltinOrgan, "Ynot Organ", "Keyboards", true, "Tonewheel-style organ: drawbars, percussion, vibrato."},
        {kBuiltinBass, "Ynot Bass", "Bass", true, "Mono synth bass: saw or square, sub, filter envelope, glide."},
        {kBuiltinPad, "Ynot Pad", "Synthesizer", true, "Lush detuned-saw pad and string ensemble with slow attack."},
        {kBuiltinPluck, "Ynot Pluck", "Synthesizer", true, "Plucked string: guitar, harp and koto-like plucks."},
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
    if (uid == kBuiltinAutoFilter) return std::make_unique<AutoFilter>(p, sr);
    if (uid == kBuiltinKeys) return std::make_unique<Keys>(p, sr);
    if (uid == kBuiltinOrgan) return std::make_unique<Organ>(p, sr);
    if (uid == kBuiltinBass) return std::make_unique<Bass>(p, sr);
    if (uid == kBuiltinPad) return std::make_unique<Pad>(p, sr);
    if (uid == kBuiltinPluck) return std::make_unique<Pluck>(p, sr);
    return nullptr;
}

}  // namespace ynot
