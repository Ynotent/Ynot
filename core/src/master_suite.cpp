#include "ynot/master_suite.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

namespace ynot {

namespace {
constexpr double kPi = 3.14159265358979323846;
double dbToLin(double db) { return std::pow(10.0, db / 20.0); }

struct Biquad {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double z1[2] = {0, 0}, z2[2] = {0, 0};
    double run(double x, int ch) {
        const double y = b0 * x + z1[ch];
        z1[ch] = b1 * x - a1 * y + z2[ch];
        z2[ch] = b2 * x - a2 * y;
        return y;
    }
    void clear() { z1[0] = z1[1] = z2[0] = z2[1] = 0; }
    void setNorm(double nb0, double nb1, double nb2, double na0, double na1, double na2) {
        b0 = nb0 / na0, b1 = nb1 / na0, b2 = nb2 / na0, a1 = na1 / na0, a2 = na2 / na0;
    }
    // RBJ cookbook.
    void lowpass(double f, double q, double sr) {
        const double w = 2 * kPi * std::clamp(f, 10.0, sr * 0.45) / sr, c = std::cos(w), al = std::sin(w) / (2 * q);
        setNorm((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + al, -2 * c, 1 - al);
    }
    void highpass(double f, double q, double sr) {
        const double w = 2 * kPi * std::clamp(f, 10.0, sr * 0.45) / sr, c = std::cos(w), al = std::sin(w) / (2 * q);
        setNorm((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al);
    }
    void peak(double f, double db, double q, double sr) {
        const double A = std::pow(10.0, db / 40), w = 2 * kPi * std::clamp(f, 10.0, sr * 0.45) / sr, c = std::cos(w),
                     al = std::sin(w) / (2 * std::max(0.1, q));
        setNorm(1 + al * A, -2 * c, 1 - al * A, 1 + al / A, -2 * c, 1 - al / A);
    }
    void shelf(bool high, double f, double db, double q, double sr) {
        const double A = std::pow(10.0, db / 40), w = 2 * kPi * std::clamp(f, 10.0, sr * 0.45) / sr, c = std::cos(w),
                     s = std::sin(w), al = s / (2 * std::max(0.1, q)), sq = 2 * std::sqrt(A) * al;
        if (high)
            setNorm(A * ((A + 1) + (A - 1) * c + sq), -2 * A * ((A - 1) + (A + 1) * c), A * ((A + 1) + (A - 1) * c - sq),
                    (A + 1) - (A - 1) * c + sq, 2 * ((A - 1) - (A + 1) * c), (A + 1) - (A - 1) * c - sq);
        else
            setNorm(A * ((A + 1) - (A - 1) * c + sq), 2 * A * ((A - 1) - (A + 1) * c), A * ((A + 1) - (A - 1) * c - sq),
                    (A + 1) + (A - 1) * c + sq, -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - sq);
    }
    double magnitudeDb(double hz, double sr) const {
        const double w = 2 * kPi * hz / sr;
        const double cr = std::cos(w), ci = -std::sin(w), c2r = std::cos(2 * w), c2i = -std::sin(2 * w);
        const double nr = b0 + b1 * cr + b2 * c2r, ni = b1 * ci + b2 * c2i;
        const double dr = 1 + a1 * cr + a2 * c2r, di = a1 * ci + a2 * c2i;
        return 10 * std::log10((nr * nr + ni * ni) / std::max(1e-30, dr * dr + di * di));
    }
};

void setEqBand(Biquad& b, int i, const MasterSuiteSettings::Band& band, double sr) {
    if (i == 0) b.shelf(false, band.freq, band.gainDb, band.q, sr);
    else if (i == 4) b.shelf(true, band.freq, band.gainDb, band.q, sr);
    else b.peak(band.freq, band.gainDb, band.q, sr);
}

// Three-band Linkwitz-Riley (24 dB/oct) split that sums back flat.
struct Crossover {
    Biquad lp1[2], hp1[2], lp2[2], hp2[2], apLp[2], apHp[2];
    void set(double f1, double f2, double sr) {
        for (int k = 0; k < 2; ++k) {
            lp1[k].lowpass(f1, 0.70710678, sr);
            hp1[k].highpass(f1, 0.70710678, sr);
            lp2[k].lowpass(f2, 0.70710678, sr);
            hp2[k].highpass(f2, 0.70710678, sr);
            apLp[k].lowpass(f2, 0.70710678, sr);
            apHp[k].highpass(f2, 0.70710678, sr);
        }
    }
    void split(double x, int ch, double& lo, double& mid, double& hi) {
        double l = lp1[1].run(lp1[0].run(x, ch), ch);
        const double rest = hp1[1].run(hp1[0].run(x, ch), ch);
        mid = lp2[1].run(lp2[0].run(rest, ch), ch);
        hi = hp2[1].run(hp2[0].run(rest, ch), ch);
        // The low band gets the same phase turn the upper split gave the others.
        lo = apLp[1].run(apLp[0].run(l, ch), ch) + apHp[1].run(apHp[0].run(l, ch), ch);
    }
    void clear() {
        for (auto* a : {lp1, hp1, lp2, hp2, apLp, apHp})
            for (int k = 0; k < 2; ++k) a[k].clear();
    }
};

class MasterSuite : public PluginProcessor {
public:
    MasterSuite(const Json& params, std::string id, double sr) : sr_(sr), live_(masterSuiteLive(id)) {
        s_ = MasterSuiteSettings::fromJson(params);
        look_ = std::max(1, static_cast<int>(sr * 0.003));
        for (auto& d : delay_) d.assign(static_cast<size_t>(look_ + 1), 0.f);
        for (auto& d : cmpDelay_) d.assign(static_cast<size_t>(look_ + 1), 0.f);
        update();
        // K-weighting (approximate) for the loudness meters.
        for (auto* k : {&kIn_, &kOut_}) {
            (*k)[0].shelf(true, 1681.0, 4.0, 0.7071, sr);
            (*k)[1].highpass(38.0, 0.5, sr);
        }
        msA_ = std::exp(-1.0 / (0.4 * sr));
        matchA_ = std::exp(-1.0 / (0.05 * sr));
    }
    int latencySamples() const override { return s_.maxOn ? look_ : 0; }
    void setParameter(const std::string& id, double v) override {  // automation (normalized 0..1)
        v = std::clamp(v, 0.0, 1.0);
        if (id == "maxPush") s_.pushDb = v * 18;
        else if (id == "output") s_.outputDb = -12 + 24 * v;
        else if (id == "width") s_.width[1] = s_.width[2] = v * 2;
        update();
    }
    void reset() override {
        for (auto& b : eqf_) b.clear();
        dynX_.clear();
        imgX_.clear();
        for (auto& b : excHp_) b.clear();
        for (auto& e : env_) e = 0;
        limGain_ = 1;
        minQ_.clear();
        box_.clear();
        boxSum_ = 0;
        for (auto& h : hist_) std::fill(std::begin(h), std::end(h), 0.0);
        for (auto& d : delay_) std::fill(d.begin(), d.end(), 0.f);
        for (auto& d : cmpDelay_) std::fill(d.begin(), d.end(), 0.f);
    }

    void process(float* l, float* r, int n, const MidiEvent*, int) override {
        MasterSuiteSettings fresh;
        if (live_->takeSettings(fresh)) {
            const bool latencyChanged = fresh.maxOn != s_.maxOn;
            s_ = fresh;
            update();
            (void)latencyChanged;  // the engine keeps its compensation; the delay stays in place
        }
        const bool compare = live_->compare.load(std::memory_order_relaxed);
        float grL = 0, grM = 0, grH = 0, grX = 0, inPk = 0, outPk = 0;
        double sumLR = 0, sumLL = 0, sumRR = 0;
        uint32_t w = live_->written.load(std::memory_order_relaxed);
        for (int i = 0; i < n; ++i) {
            double x[2] = {l[i], r[i]};
            const double in[2] = {x[0], x[1]};
            inPk = std::max(inPk, static_cast<float>(std::max(std::abs(x[0]), std::abs(x[1]))));
            for (int m : s_.order) {
                switch (m) {
                    case 0: if (s_.eqOn) eq(x); break;
                    case 1: if (s_.dynOn) dynamics(x, grL, grM, grH); break;
                    case 2: if (s_.imgOn) imager(x); break;
                    case 3: if (s_.excOn) exciter(x); break;
                    default: break;
                }
            }
            double y[2] = {x[0], x[1]};
            if (s_.maxOn) maximize(y, grX);
            const double og = dbToLin(s_.outputDb);
            y[0] *= og;
            y[1] *= og;
            // Loudness of the input and the output (K-weighted, 400 ms).
            msIn_ = msA_ * msIn_ + (1 - msA_) * (sq(kIn_[1].run(kIn_[0].run(in[0], 0), 0)) + sq(kIn_[1].run(kIn_[0].run(in[1], 1), 1)));
            msOut_ = msA_ * msOut_ + (1 - msA_) * (sq(kOut_[1].run(kOut_[0].run(y[0], 0), 0)) + sq(kOut_[1].run(kOut_[0].run(y[1], 1), 1)));
            if (compare) {
                // Level-matched compare: the input, at the output's loudness, aligned in time.
                const double target = msIn_ > 1e-12 ? std::sqrt(msOut_ / msIn_) : 1.0;
                match_ = matchA_ * match_ + (1 - matchA_) * std::clamp(target, 0.05, 20.0);
                for (int c = 0; c < 2; ++c) {
                    auto& d = cmpDelay_[static_cast<size_t>(c)];
                    d[cmpPos_] = static_cast<float>(in[c]);
                    const size_t back = s_.maxOn ? (cmpPos_ + 1) % d.size() : cmpPos_;
                    y[c] = d[back] * match_;
                }
                cmpPos_ = (cmpPos_ + 1) % cmpDelay_[0].size();
            }
            outPk = std::max(outPk, static_cast<float>(std::max(std::abs(y[0]), std::abs(y[1]))));
            sumLR += y[0] * y[1];
            sumLL += y[0] * y[0];
            sumRR += y[1] * y[1];
            l[i] = static_cast<float>(y[0]);
            r[i] = static_cast<float>(y[1]);
            const size_t k = w % MasterSuiteLive::kRing;
            live_->preL[k] = static_cast<float>(in[0]);
            live_->preR[k] = static_cast<float>(in[1]);
            live_->postL[k] = l[i];
            live_->postR[k] = r[i];
            ++w;
        }
        live_->written.store(w, std::memory_order_release);
        live_->grLow = grL;
        live_->grMid = grM;
        live_->grHigh = grH;
        live_->grMax = grX;
        live_->inPeak = std::max(inPk, live_->inPeak.load() * 0.9f);
        live_->outPeak = std::max(outPk, live_->outPeak.load() * 0.9f);
        live_->lufsIn = static_cast<float>(-0.691 + 10 * std::log10(std::max(1e-12, msIn_)));
        live_->lufsOut = static_cast<float>(-0.691 + 10 * std::log10(std::max(1e-12, msOut_)));
        if (sumLL > 1e-12 && sumRR > 1e-12) live_->correlation = static_cast<float>(sumLR / std::sqrt(sumLL * sumRR));
        live_->active = 1;
    }

private:
    static double sq(double v) { return v * v; }
    void update() {
        for (int i = 0; i < 5; ++i) setEqBand(eqf_[static_cast<size_t>(i)], i, s_.eq[static_cast<size_t>(i)], sr_);
        dynX_.set(s_.xLow, s_.xHigh, sr_);
        imgX_.set(s_.xLow, s_.xHigh, sr_);
        for (auto& b : excHp_) b.highpass(s_.exciterHz, 0.7071, sr_);
        excAa_[0].lowpass(sr_ * 0.45, 0.54, sr_ * 2);  // at 2x: keep below the original Nyquist
        excAa_[1].lowpass(sr_ * 0.45, 1.31, sr_ * 2);
        for (int b = 0; b < 3; ++b) {
            const auto& c = s_.dyn[static_cast<size_t>(b)];
            att_[b] = std::exp(-1.0 / (std::max(0.1, c.attackMs) * 0.001 * sr_));
            rel_[b] = std::exp(-1.0 / (std::max(1.0, c.releaseMs) * 0.001 * sr_));
        }
        limRel_ = std::exp(-1.0 / (std::max(1.0, s_.releaseMs) * 0.001 * sr_));
    }
    void eq(double* x) {
        for (int c = 0; c < 2; ++c)
            for (auto& b : eqf_)
                x[c] = b.run(x[c], c);
    }
    void dynamics(double* x, float& gl, float& gm, float& gh) {
        double band[3][2];
        for (int c = 0; c < 2; ++c) dynX_.split(x[c], c, band[0][c], band[1][c], band[2][c]);
        for (int b = 0; b < 3; ++b) {
            const auto& cs = s_.dyn[static_cast<size_t>(b)];
            const double lvl = std::max(std::abs(band[b][0]), std::abs(band[b][1]));
            const double xdb = 20 * std::log10(lvl + 1e-9);
            const double over = xdb - cs.thresholdDb, knee = 6.0, slope = 1.0 / std::max(1.0, cs.ratio) - 1.0;
            double want = 0;
            if (over > knee / 2) want = slope * over;
            else if (over > -knee / 2) want = slope * sq(over + knee / 2) / (2 * knee);
            env_[b] = want < env_[b] ? att_[b] * env_[b] + (1 - att_[b]) * want : rel_[b] * env_[b] + (1 - rel_[b]) * want;
            const double g = dbToLin(env_[b] + cs.makeupDb);
            band[b][0] *= g;
            band[b][1] *= g;
        }
        gl = std::min(gl, static_cast<float>(env_[0]));
        gm = std::min(gm, static_cast<float>(env_[1]));
        gh = std::min(gh, static_cast<float>(env_[2]));
        for (int c = 0; c < 2; ++c) x[c] = band[0][c] + band[1][c] + band[2][c];
    }
    void imager(double* x) {
        double band[3][2];
        for (int c = 0; c < 2; ++c) imgX_.split(x[c], c, band[0][c], band[1][c], band[2][c]);
        x[0] = x[1] = 0;
        for (int b = 0; b < 3; ++b) {
            const double m = 0.5 * (band[b][0] + band[b][1]), s = 0.5 * (band[b][0] - band[b][1]) * s_.width[static_cast<size_t>(b)];
            x[0] += m + s;
            x[1] += m - s;
        }
    }
    // Exciter at twice the sample rate (the new harmonics stay below the top of the band, no
    // aliasing grit), plus low-mid warmth.
    void exciter(double* x) {
        const double k = 1 + s_.drive * 8;
        for (int c = 0; c < 2; ++c) {
            const double hp = excHp_[static_cast<size_t>(c)].run(x[c], c);
            // 2x: halfway sample, shape both, low-pass at the original Nyquist, keep one.
            const double mid = 0.5 * (hp + excPrev_[c]);
            excPrev_[c] = hp;
            double out = 0;
            for (int step = 0; step < 2; ++step) {
                const double v = step == 0 ? mid : hp;
                const double harm = std::tanh(k * v) / k - v;  // just the new harmonics
                out = excAa_[1].run(excAa_[0].run(harm, c), c);
            }
            x[c] += s_.mix * 2.0 * out * (1 + s_.drive * 2);
            if (s_.warmth > 0.001) {
                const double wk = 1 + s_.warmth * 2;
                x[c] = (1 - s_.warmth * 0.5) * x[c] + s_.warmth * 0.5 * std::tanh(x[c] * wk) / std::tanh(wk);
            }
        }
    }
    // True-peak look-ahead limiter: the peak between samples is estimated (cubic, 4x), the
    // needed gain is held for the look-ahead window and smoothed over it, so the output never
    // passes the ceiling and the gain never jumps (no clicks, no clipping distortion).
    void maximize(double* x, float& gr) {
        const double push = dbToLin(s_.pushDb), ceil = dbToLin(s_.ceilingDb);
        double pk = 0;
        for (int c = 0; c < 2; ++c) {
            auto& h = hist_[c];
            h[0] = h[1];
            h[1] = h[2];
            h[2] = h[3];
            h[3] = x[c] * push;
            pk = std::max(pk, std::abs(h[3]));
            for (double t : {0.25, 0.5, 0.75}) {  // between h[1] and h[2]
                const double a = -0.5 * h[0] + 1.5 * h[1] - 1.5 * h[2] + 0.5 * h[3];
                const double b = h[0] - 2.5 * h[1] + 2 * h[2] - 0.5 * h[3];
                const double cc = -0.5 * h[0] + 0.5 * h[2];
                pk = std::max(pk, std::abs(((a * t + b) * t + cc) * t + h[1]));
            }
        }
        const double need = pk > ceil * 0.999 ? ceil * 0.999 / pk : 1.0;
        // Running minimum over the window (monotonic queue).
        const int64_t now = tick_++;
        while (!minQ_.empty() && minQ_.back().second >= need) minQ_.pop_back();
        minQ_.emplace_back(now, need);
        while (minQ_.front().first <= now - (look_ + 1)) minQ_.erase(minQ_.begin());
        const double held = minQ_.front().second;
        // Box average of the held gain over the window: smooth, and still low enough in time.
        box_.push_back(held);
        boxSum_ += held;
        if (static_cast<int>(box_.size()) > look_) {
            boxSum_ -= box_.front();
            box_.erase(box_.begin());
        }
        const double smooth = std::min(held, boxSum_ / static_cast<double>(box_.size()));
        // Release: recover gently after the window.
        limGain_ = smooth < limGain_ ? smooth : limRel_ * limGain_ + (1 - limRel_) * smooth;
        for (int c = 0; c < 2; ++c) {
            auto& d = delay_[static_cast<size_t>(c)];
            d[pos_] = static_cast<float>(x[c] * push);
            const double delayed = d[(pos_ + 1) % d.size()];
            x[c] = std::clamp(delayed * limGain_, -ceil, ceil);  // a safety net; normally not reached
        }
        pos_ = (pos_ + 1) % delay_[0].size();
        gr = std::min(gr, static_cast<float>(20 * std::log10(std::max(1e-6, limGain_))));
    }

    double sr_;
    std::shared_ptr<MasterSuiteLive> live_;
    MasterSuiteSettings s_;
    std::array<Biquad, 5> eqf_;
    Crossover dynX_, imgX_;
    std::array<Biquad, 2> excHp_;
    double env_[3] = {0, 0, 0}, att_[3] = {0, 0, 0}, rel_[3] = {0, 0, 0};
    int look_ = 144;
    std::array<std::vector<float>, 2> delay_, cmpDelay_;
    size_t pos_ = 0, cmpPos_ = 0;
    double hist_[2][4] = {{0, 0, 0, 0}, {0, 0, 0, 0}};
    std::vector<std::pair<int64_t, double>> minQ_;
    std::vector<double> box_;
    double boxSum_ = 0;
    int64_t tick_ = 0;
    double limGain_ = 1, limRel_ = 0.999;
    double excPrev_[2] = {0, 0};
    std::array<Biquad, 2> excAa_;
    std::array<Biquad, 2> kIn_, kOut_;
    double msIn_ = 0, msOut_ = 0, msA_ = 0.999, match_ = 1, matchA_ = 0.999;
};

std::mutex& registryMutex() {
    static std::mutex m;
    return m;
}
std::map<std::string, std::weak_ptr<MasterSuiteLive>>& registry() {
    static std::map<std::string, std::weak_ptr<MasterSuiteLive>> r;
    return r;
}
}  // namespace

// ---- settings

Json MasterSuiteSettings::toJson() const {
    Json j = Json::object();
    std::string ord;
    for (int m : order) ord += static_cast<char>('0' + m);
    j["order"] = ord;
    j["eqOn"] = eqOn;
    for (int i = 0; i < 5; ++i) {
        const auto k = "eq" + std::to_string(i + 1);
        j[k + "Freq"] = eq[static_cast<size_t>(i)].freq;
        j[k + "Gain"] = eq[static_cast<size_t>(i)].gainDb;
        j[k + "Q"] = eq[static_cast<size_t>(i)].q;
    }
    j["dynOn"] = dynOn;
    j["xLow"] = xLow;
    j["xHigh"] = xHigh;
    for (int b = 0; b < 3; ++b) {
        const auto k = "dyn" + std::to_string(b + 1);
        const auto& c = dyn[static_cast<size_t>(b)];
        j[k + "Threshold"] = c.thresholdDb;
        j[k + "Ratio"] = c.ratio;
        j[k + "Attack"] = c.attackMs;
        j[k + "Release"] = c.releaseMs;
        j[k + "Makeup"] = c.makeupDb;
        j["width" + std::to_string(b + 1)] = width[static_cast<size_t>(b)];
    }
    j["imgOn"] = imgOn;
    j["excOn"] = excOn;
    j["drive"] = drive;
    j["mix"] = mix;
    j["exciterHz"] = exciterHz;
    j["warmth"] = warmth;
    j["maxOn"] = maxOn;
    j["push"] = pushDb;
    j["ceiling"] = ceilingDb;
    j["release"] = releaseMs;
    j["output"] = outputDb;
    return j;
}

MasterSuiteSettings MasterSuiteSettings::fromJson(const Json& j) {
    MasterSuiteSettings s;
    if (!j.isObject()) return s;
    const auto ord = j.getString("order", "0123");
    if (ord.size() == 4) {
        std::array<int, 4> o{};
        bool seen[4] = {false, false, false, false}, ok = true;
        for (int i = 0; i < 4; ++i) {
            const int m = ord[static_cast<size_t>(i)] - '0';
            if (m < 0 || m > 3 || seen[m]) ok = false;
            else seen[m] = true, o[static_cast<size_t>(i)] = m;
        }
        if (ok) s.order = o;
    }
    s.eqOn = j.getBool("eqOn", s.eqOn);
    for (int i = 0; i < 5; ++i) {
        const auto k = "eq" + std::to_string(i + 1);
        auto& b = s.eq[static_cast<size_t>(i)];
        b.freq = std::clamp(j.getNumber(k + "Freq", b.freq), 20.0, 20000.0);
        b.gainDb = std::clamp(j.getNumber(k + "Gain", b.gainDb), -18.0, 18.0);
        b.q = std::clamp(j.getNumber(k + "Q", b.q), 0.2, 8.0);
    }
    s.dynOn = j.getBool("dynOn", s.dynOn);
    s.xLow = std::clamp(j.getNumber("xLow", s.xLow), 40.0, 600.0);
    s.xHigh = std::clamp(j.getNumber("xHigh", s.xHigh), std::max(800.0, s.xLow * 2), 10000.0);
    for (int b = 0; b < 3; ++b) {
        const auto k = "dyn" + std::to_string(b + 1);
        auto& c = s.dyn[static_cast<size_t>(b)];
        c.thresholdDb = std::clamp(j.getNumber(k + "Threshold", c.thresholdDb), -60.0, 0.0);
        c.ratio = std::clamp(j.getNumber(k + "Ratio", c.ratio), 1.0, 20.0);
        c.attackMs = std::clamp(j.getNumber(k + "Attack", c.attackMs), 0.1, 200.0);
        c.releaseMs = std::clamp(j.getNumber(k + "Release", c.releaseMs), 10.0, 2000.0);
        c.makeupDb = std::clamp(j.getNumber(k + "Makeup", c.makeupDb), -12.0, 12.0);
        s.width[static_cast<size_t>(b)] = std::clamp(j.getNumber("width" + std::to_string(b + 1), s.width[static_cast<size_t>(b)]), 0.0, 2.0);
    }
    s.imgOn = j.getBool("imgOn", s.imgOn);
    s.excOn = j.getBool("excOn", s.excOn);
    s.drive = std::clamp(j.getNumber("drive", s.drive), 0.0, 1.0);
    s.mix = std::clamp(j.getNumber("mix", s.mix), 0.0, 1.0);
    s.exciterHz = std::clamp(j.getNumber("exciterHz", s.exciterHz), 800.0, 12000.0);
    s.warmth = std::clamp(j.getNumber("warmth", s.warmth), 0.0, 1.0);
    s.maxOn = j.getBool("maxOn", s.maxOn);
    s.pushDb = std::clamp(j.getNumber("push", s.pushDb), 0.0, 18.0);
    s.ceilingDb = std::clamp(j.getNumber("ceiling", s.ceilingDb), -6.0, 0.0);
    s.releaseMs = std::clamp(j.getNumber("release", s.releaseMs), 5.0, 1000.0);
    s.outputDb = std::clamp(j.getNumber("output", s.outputDb), -12.0, 12.0);
    return s;
}

const char* suiteModuleName(int module) {
    switch (module) {
        case 0: return "EQ";
        case 1: return "Dynamics";
        case 2: return "Imager";
        case 3: return "Exciter";
        default: return "Maximizer";
    }
}

const std::vector<MasterSuitePreset>& masterSuitePresets() {
    static const std::vector<MasterSuitePreset> v = [] {
        std::vector<MasterSuitePreset> p;
        auto add = [&](const char* id, const char* name, const char* desc, auto tweak) {
            MasterSuiteSettings s;
            tweak(s);
            p.push_back({id, name, desc, s});
        };
        add("clean", "Clean Master", "Gentle glue and a safe ceiling. Changes little; a good start.", [](MasterSuiteSettings& s) {
            s.pushDb = 3;
        });
        add("hiphop", "Hip-Hop: Punchy", "Weight in the low end, a forward middle, firm and loud.", [](MasterSuiteSettings& s) {
            s.eq[0] = {70, 2.5, 0.7};
            s.eq[2] = {1800, 1.0, 0.8};
            s.dyn[0] = {-20, 2.5, 25, 160, 1};
            s.width = {0.7, 1.0, 1.15};
            s.pushDb = 6;
        });
        add("trap", "Trap: Heavy 808", "Deep, controlled 808s, crisp hats, loud.", [](MasterSuiteSettings& s) {
            s.eq[0] = {55, 3.0, 0.7};
            s.eq[1] = {300, -1.5, 1.0};
            s.eq[4] = {11000, 2.0, 0.7};
            s.dyn[0] = {-22, 3.0, 30, 180, 1};
            s.dyn[2] = {-22, 2.0, 3, 60, 0.5};
            s.width = {0.6, 1.05, 1.3};
            s.excOn = true;
            s.drive = 0.3;
            s.mix = 0.25;
            s.pushDb = 7;
        });
        add("rnb", "R&B: Smooth", "Warm, wide and silky; vocals sit smooth.", [](MasterSuiteSettings& s) {
            s.eq[0] = {90, 1.5, 0.7};
            s.eq[3] = {4500, -1.0, 1.0};
            s.eq[4] = {12000, 1.5, 0.7};
            s.dyn[1] = {-20, 1.6, 20, 160, 0};
            s.width = {0.8, 1.15, 1.25};
            s.excOn = true;
            s.warmth = 0.35;
            s.mix = 0.15;
            s.pushDb = 4;
        });
        add("pop", "Pop: Bright", "Clear, bright and polished, radio-ready.", [](MasterSuiteSettings& s) {
            s.eq[2] = {2500, 1.0, 0.9};
            s.eq[4] = {10000, 2.5, 0.7};
            s.width = {0.8, 1.1, 1.3};
            s.excOn = true;
            s.drive = 0.25;
            s.mix = 0.3;
            s.pushDb = 6;
        });
        add("rock", "Rock: Energy", "Full mids, controlled cymbals, guitars up front.", [](MasterSuiteSettings& s) {
            s.eq[1] = {200, 1.0, 1.0};
            s.eq[2] = {1200, 1.5, 0.8};
            s.eq[4] = {9000, -1.0, 0.7};
            s.dyn[1] = {-18, 2.2, 12, 120, 1};
            s.excOn = true;
            s.warmth = 0.4;
            s.pushDb = 5;
        });
        add("edm", "EDM: Loud and Wide", "Huge width, hard limiting, bright top.", [](MasterSuiteSettings& s) {
            s.eq[0] = {60, 2.0, 0.7};
            s.eq[4] = {12000, 2.5, 0.7};
            s.dyn[0] = {-20, 3.0, 20, 140, 1};
            s.width = {0.6, 1.2, 1.5};
            s.excOn = true;
            s.drive = 0.4;
            s.mix = 0.35;
            s.pushDb = 9;
            s.ceilingDb = -0.5;
        });
        add("lofi", "Lo-fi: Warm and Dusty", "Rolled-off top, warm saturation, relaxed.", [](MasterSuiteSettings& s) {
            s.eq[0] = {100, 1.5, 0.7};
            s.eq[4] = {8000, -4.0, 0.7};
            s.width = {0.8, 0.95, 0.9};
            s.excOn = true;
            s.drive = 0.1;
            s.mix = 0.0;
            s.warmth = 0.6;
            s.pushDb = 3;
        });
        add("acoustic", "Acoustic: Natural", "Open and dynamic; light touch.", [](MasterSuiteSettings& s) {
            s.eq[4] = {11000, 1.0, 0.7};
            for (auto& d : s.dyn) d.ratio = 1.4;
            s.width = {0.9, 1.0, 1.1};
            s.pushDb = 2;
        });
        add("streaming", "Streaming (-14 LUFS)", "Balanced for Spotify / Apple Music loudness, -1 dB ceiling.", [](MasterSuiteSettings& s) {
            s.pushDb = 3;
            s.ceilingDb = -1;
        });
        add("club", "Loud Club", "As loud as it gets while staying clean.", [](MasterSuiteSettings& s) {
            s.eq[0] = {60, 2.0, 0.7};
            s.dyn[0] = {-22, 3.0, 20, 140, 1};
            s.dyn[1] = {-22, 2.5, 10, 100, 1};
            s.width = {0.5, 1.1, 1.3};
            s.pushDb = 11;
            s.ceilingDb = -0.3;
            s.releaseMs = 50;
        });
        add("vocal", "Vocal Forward", "Lifts the vocal range and air.", [](MasterSuiteSettings& s) {
            s.eq[1] = {250, -1.5, 1.0};
            s.eq[2] = {2800, 2.0, 0.9};
            s.eq[4] = {12000, 1.5, 0.7};
            s.dyn[1] = {-20, 2.0, 10, 120, 1};
            s.pushDb = 5;
        });
        return p;
    }();
    return v;
}

double masterSuiteEqResponseDb(const MasterSuiteSettings& s, double hz, double sr) {
    if (!s.eqOn) return 0;
    double db = 0;
    for (int i = 0; i < 5; ++i) {
        Biquad b;
        setEqBand(b, i, s.eq[static_cast<size_t>(i)], sr);
        db += b.magnitudeDb(hz, sr);
    }
    return db;
}

void MasterSuiteLive::setSettings(const MasterSuiteSettings& s) {
    std::lock_guard<std::mutex> l(mutex_);
    pending_ = s;
    fresh_ = true;
}

bool MasterSuiteLive::takeSettings(MasterSuiteSettings& out) {
    std::unique_lock<std::mutex> l(mutex_, std::try_to_lock);  // never wait on the audio thread
    if (!l.owns_lock() || !fresh_) return false;
    out = pending_;
    fresh_ = false;
    return true;
}

std::shared_ptr<MasterSuiteLive> masterSuiteLive(const std::string& pluginId) {
    std::lock_guard<std::mutex> l(registryMutex());
    auto& slot = registry()[pluginId];
    if (auto sp = slot.lock()) return sp;
    auto sp = std::make_shared<MasterSuiteLive>();
    slot = sp;
    return sp;
}

std::unique_ptr<PluginProcessor> makeMasterSuite(const Json& params, const std::string& pluginId, double sampleRate) {
    return std::make_unique<MasterSuite>(params, pluginId, sampleRate);
}

}  // namespace ynot
