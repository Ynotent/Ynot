#include "ynot/reference_kit.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>

#include "ynot/drums.hpp"
#include "ynot/edit.hpp"
#include "ynot/engine.hpp"
#include "ynot/demo.hpp"
#include "ynot/project_format.hpp"
#include "ynot/sampler.hpp"

namespace ynot {
namespace {

std::vector<float> mono(const AudioBuffer& a) {
    std::vector<float> m(static_cast<size_t>(a.frames()));
    const int ch = std::max(1, a.channels);
    for (int64_t f = 0; f < a.frames(); ++f) {
        float s = 0;
        for (int c = 0; c < ch; ++c) s += a.samples[static_cast<size_t>(f * ch + c)];
        m[static_cast<size_t>(f)] = s / static_cast<float>(ch);
    }
    return m;
}

// A piece of the original with a short fade in and a fade out, as stereo.
AudioBuffer cut(const AudioBuffer& a, int64_t from, int64_t n, double fadeInSec, double fadeOutSec) {
    AudioBuffer out;
    out.sampleRate = a.sampleRate;
    out.channels = 2;
    from = std::clamp<int64_t>(from, 0, a.frames());
    n = std::clamp<int64_t>(n, 0, a.frames() - from);
    out.samples.resize(static_cast<size_t>(n * 2));
    const int ch = std::max(1, a.channels);
    const auto fi = std::max<int64_t>(1, static_cast<int64_t>(fadeInSec * a.sampleRate));
    const auto fo = std::max<int64_t>(1, static_cast<int64_t>(fadeOutSec * a.sampleRate));
    float peak = 0;
    for (int64_t f = 0; f < n; ++f) {
        double g = 1;
        if (f < fi) g *= static_cast<double>(f) / static_cast<double>(fi);
        if (n - f < fo) g *= static_cast<double>(n - f) / static_cast<double>(fo);
        for (int c = 0; c < 2; ++c) {
            const float v = a.samples[static_cast<size_t>((from + f) * ch + std::min(c, ch - 1))] * static_cast<float>(g);
            out.samples[static_cast<size_t>(f * 2 + c)] = v;
            peak = std::max(peak, std::abs(v));
        }
    }
    if (peak > 1e-6f)  // even level: each sound peaks at -3 dBFS
        for (auto& v : out.samples) v *= 0.707f / peak;
    return out;
}

// One-pole filters for band energies.
struct Bands {
    double low = 0, mid = 0, high = 0, total = 0;
};
Bands bandsOf(const std::vector<float>& x, int64_t from, int64_t n, double sr) {
    Bands b;
    const double aLow = 1.0 - std::exp(-2.0 * 3.141592653589793 * 150.0 / sr);
    const double aHigh = 1.0 - std::exp(-2.0 * 3.141592653589793 * 5000.0 / sr);
    double lp = 0, lp2 = 0;
    for (int64_t i = from; i < std::min<int64_t>(from + n, static_cast<int64_t>(x.size())); ++i) {
        const double v = x[static_cast<size_t>(i)];
        lp += aLow * (v - lp);
        lp2 += aHigh * (v - lp2);
        const double hi = v - lp2;
        b.low += lp * lp;
        b.high += hi * hi;
        b.mid += (lp2 - lp) * (lp2 - lp);
        b.total += v * v;
    }
    return b;
}

// Normalised autocorrelation pitch of a window; clarity 0..1.
double pitchOf(const std::vector<float>& x, int64_t from, int64_t n, double sr, double minHz, double maxHz, double& clarity) {
    clarity = 0;
    const auto minLag = static_cast<int64_t>(sr / maxHz), maxLag = static_cast<int64_t>(sr / minHz);
    if (from + n + maxLag > static_cast<int64_t>(x.size()) || n < maxLag) return 0;
    double e0 = 0;
    for (int64_t i = 0; i < n; ++i) e0 += static_cast<double>(x[static_cast<size_t>(from + i)]) * x[static_cast<size_t>(from + i)];
    if (e0 < 1e-6) return 0;
    double best = 0;
    int64_t bestLag = 0;
    for (int64_t lag = minLag; lag <= maxLag; ++lag) {
        double num = 0, e1 = 0;
        for (int64_t i = 0; i < n; i += 2) {
            const double a = x[static_cast<size_t>(from + i)], b = x[static_cast<size_t>(from + i + lag)];
            num += a * b;
            e1 += b * b;
        }
        const double r = num / std::sqrt(std::max(1e-12, e0 / 2 * e1));
        if (r > best) {
            best = r;
            bestLag = lag;
        }
    }
    clarity = best;
    return bestLag > 0 ? sr / static_cast<double>(bestLag) : 0;
}

std::vector<float> lowpass(const std::vector<float>& x, double hz, double sr) {
    std::vector<float> y(x.size());
    const double a = 1.0 - std::exp(-2.0 * 3.141592653589793 * hz / sr);
    double s1 = 0, s2 = 0;
    for (size_t i = 0; i < x.size(); ++i) {
        s1 += a * (x[i] - s1);
        s2 += a * (s1 - s2);
        y[i] = static_cast<float>(s2);
    }
    return y;
}

int noteOf(double hz) { return std::clamp(static_cast<int>(std::lround(69.0 + 12.0 * std::log2(hz / 440.0))), 0, 127); }

// The clearest steady pitch in [minHz, maxHz]: start frame, length and note.
bool bestTone(const std::vector<float>& x, double sr, double minHz, double maxHz, double lenSec, int64_t& start, int& note) {
    const auto win = static_cast<int64_t>(0.05 * sr), len = static_cast<int64_t>(lenSec * sr);
    const auto hop = static_cast<int64_t>(0.1 * sr);
    double bestScore = 0;
    for (int64_t s = 0; s + len + win < static_cast<int64_t>(x.size()); s += hop) {
        // Pitch at five points across the window: most of them clear and on the same note wins
        // (a drum hit over one point is fine).
        std::vector<double> fs;
        double sum = 0;
        for (int k = 0; k < 5; ++k) {
            double c = 0;
            const double f = pitchOf(x, s + k * (len - win) / 4, win, sr, minHz, maxHz, c);
            if (f > 0 && c > 0.5) {
                fs.push_back(f);
                sum += c;
            }
        }
        if (fs.size() < 3) continue;
        auto sorted = fs;
        std::sort(sorted.begin(), sorted.end());
        const double f0 = sorted[sorted.size() / 2];
        int agree = 0;
        for (double f : fs)
            if (std::abs(12.0 * std::log2(f / f0)) < 0.6) ++agree;
        if (agree < 3) continue;
        sum *= static_cast<double>(agree) / static_cast<double>(fs.size());
        double e = 0;
        for (int64_t i = s; i < s + len; i += 8) e += static_cast<double>(x[static_cast<size_t>(i)]) * x[static_cast<size_t>(i)];
        const double score = sum * std::sqrt(e);
        if (score > bestScore) {
            bestScore = score;
            start = s;
            note = noteOf(f0);
        }
    }
    return bestScore > 0;
}

std::atomic<int> tempCounter{0};

}  // namespace

ReferenceKit extractReferenceKit(const AudioBuffer& a) {
    ReferenceKit kit;
    if (a.frames() < static_cast<int64_t>(a.sampleRate * 0.5)) return kit;
    const double sr = a.sampleRate;
    const auto x = mono(a);
    // Drum hits: onsets scored by where their energy sits (first 60 ms).
    const auto onsets = detectSlices(a, kMaxSlices);
    const auto probe = static_cast<int64_t>(0.06 * sr);
    struct Hit {
        int64_t at;
        Bands b;
    };
    std::vector<Hit> hits;
    double loudest = 0;
    for (auto o : onsets) {
        hits.push_back({o, bandsOf(x, o, probe, sr)});
        loudest = std::max(loudest, hits.back().b.total);
    }
    auto pick = [&](auto score, int64_t avoidA, int64_t avoidB) -> int64_t {
        double best = -1;
        int64_t at = -1;
        for (const auto& h : hits) {
            if (h.b.total < 0.05 * loudest || h.at == avoidA || h.at == avoidB) continue;
            const double s = score(h.b);
            if (s > best) {
                best = s;
                at = h.at;
            }
        }
        return at;
    };
    const auto kickAt = pick([&](const Bands& b) { return b.low / (b.total + 1e-12) * std::sqrt(b.total / loudest); }, -1, -1);
    const auto snareAt = pick([&](const Bands& b) { return (b.mid + 0.5 * b.high) / (b.total + 1e-12) * (1.0 - b.low / (b.total + 1e-12)) * std::sqrt(b.total / loudest); },
                              kickAt, -1);
    const auto hatAt = pick([&](const Bands& b) { return b.high / (b.total + 1e-12); }, kickAt, snareAt);
    if (kickAt >= 0) kit.kick = cut(a, kickAt, static_cast<int64_t>(0.32 * sr), 0.001, 0.08);
    if (snareAt >= 0) kit.snare = cut(a, snareAt, static_cast<int64_t>(0.26 * sr), 0.001, 0.07);
    if (hatAt >= 0) {
        kit.hat = cut(a, hatAt, static_cast<int64_t>(0.09 * sr), 0.0005, 0.04);
        kit.openHat = cut(a, hatAt, static_cast<int64_t>(0.32 * sr), 0.0005, 0.2);
    }
    // Instrument tone (100 Hz - 1 kHz) and bass tone (low-passed, 40 - 220 Hz).
    int64_t s = 0;
    int note = 60;
    auto hp = lowpass(x, 90, sr);
    for (size_t i = 0; i < hp.size(); ++i) hp[i] = x[i] - hp[i];
    if (bestTone(hp, sr, 100, 1000, 0.8, s, note)) {
        kit.tone = cut(a, s, static_cast<int64_t>(0.8 * sr), 0.005, 0.25);
        kit.toneRoot = note;
    }
    const auto low = lowpass(x, 250, sr);
    if (bestTone(low, sr, 40, 220, 0.6, s, note)) {
        AudioBuffer lowBuf;
        lowBuf.sampleRate = sr;
        lowBuf.channels = 1;
        lowBuf.samples = low;
        kit.bass = cut(lowBuf, s, static_cast<int64_t>(0.6 * sr), 0.005, 0.2);
        kit.bassRoot = note;
    } else if (kit.tone.frames() > 0) {
        kit.bass = kit.tone;
        kit.bassRoot = kit.toneRoot;
    }
    return kit;
}

std::vector<std::string> addIdeaTracksWithKit(Project& p, const std::string& packageDir, const InspiredIdea& idea,
                                              const ReferenceKit& kit, int64_t atTick, bool setTempo) {
    // Start from Ynot's own parts, then swap each instrument for a sampler of your sounds.
    auto ids = addIdeaTracks(p, idea, atTick, setTempo);
    auto toneSampler = [&](const std::string& trackId, const AudioBuffer& sound, int root, const std::string& name,
                           double releaseMs, double gainDb) {
        if (sound.frames() == 0) return;
        auto inst = makeBuiltin(kBuiltinSampler, "Ynot Sampler");
        inst.id = newId();
        inst.params = Json::object();
        inst.params["releaseMs"] = releaseMs;
        SampleZone z;
        z.mediaId = addMedia(p, packageDir, sound, "original").id;
        z.name = name;
        z.lo = 0;
        z.hi = 127;
        z.root = root;
        z.gainDb = gainDb;
        setSamplerZones(inst, {z});
        setInstrument(p, trackId, inst);
        renameTrack(p, trackId, p.findTrack(trackId)->name + " (your sound)");
    };
    if (ids.size() >= 3) {
        toneSampler(ids[0], kit.tone, kit.toneRoot, "Original tone", 250, -9);
        toneSampler(ids[1], kit.bass, kit.bassRoot, "Original bass", 120, -3);
        toneSampler(ids[2], kit.tone, kit.toneRoot, "Original tone", 200, -4);
    }
    if (ids.size() >= 4 && (kit.kick.frames() > 0 || kit.snare.frames() > 0 || kit.hat.frames() > 0)) {
        auto inst = makeBuiltin(kBuiltinSampler, "Ynot Sampler");
        inst.id = newId();
        inst.params = Json::object();
        inst.params["releaseMs"] = 300.0;
        std::vector<SampleZone> zones;
        auto zone = [&](const AudioBuffer& sound, const std::string& name, int lo, int hi, int root) {
            if (sound.frames() == 0) return;
            SampleZone z;
            z.mediaId = addMedia(p, packageDir, sound, "original").id;
            z.name = name;
            z.lo = lo;
            z.hi = hi;
            z.root = root;
            zones.push_back(z);
        };
        zone(kit.kick, "Kick", 35, 36, 36);
        zone(kit.snare, "Snare", 37, 38, 38);
        zone(kit.snare, "Clap", 39, 41, 39);
        zone(kit.hat, "Hi-hat", 42, 44, 42);
        zone(kit.openHat.frames() ? kit.openHat : kit.hat, "Open hat", 45, 51, 46);
        setSamplerZones(inst, zones);
        setInstrument(p, ids[3], inst);
        renameTrack(p, ids[3], "Idea drums (your sounds)");
    }
    return ids;
}

AudioBuffer renderIdeaWithKit(const InspiredIdea& idea, const ReferenceKit& kit, double sampleRate) {
    namespace fs = std::filesystem;
    const auto dir = fs::temp_directory_path() /
                     ("ynot-kit-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
                      std::to_string(tempCounter++));
    Project q;
    q.id = "idea";
    q.tempoBpm = idea.bpm;
    addIdeaTracksWithKit(q, dir.string(), idea, kit, 0, false);
    AudioBuffer out;
    {
        PackageMediaProvider media(dir.string());
        BuiltinPluginHost host;
        out = renderProject(q, media, host, sampleRate, 1.0);
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    const auto loopFrames = static_cast<int64_t>(std::llround(idea.bars * 4 * 60.0 / idea.bpm * sampleRate));
    if (out.frames() > loopFrames) {
        const int ch = out.channels;
        for (int64_t f = loopFrames; f < out.frames() && f - loopFrames < loopFrames; ++f)
            for (int c = 0; c < ch; ++c)
                out.samples[static_cast<size_t>((f - loopFrames) * ch + c)] += out.samples[static_cast<size_t>(f * ch + c)];
        out.samples.resize(static_cast<size_t>(loopFrames * ch));
    }
    return out;
}

}  // namespace ynot
