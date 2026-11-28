#include "helpers.hpp"
#include "test.hpp"

using namespace ynot;

namespace {
constexpr double kSr = 48000;
constexpr double kTau = 6.283185307179586;

AudioBuffer sine(double hz, double amp, double seconds, int channels = 2, double phase = 0) {
    AudioBuffer a;
    a.sampleRate = kSr;
    a.channels = channels;
    for (int i = 0; i < static_cast<int>(seconds * kSr); ++i)
        for (int c = 0; c < channels; ++c) a.samples.push_back(static_cast<float>(amp * std::sin(kTau * hz * i / kSr + phase)));
    return a;
}

// Runs a stereo buffer through an effect and returns the RMS level (dB) of the last half.
double levelThrough(PluginProcessor& fx, AudioBuffer a) {
    std::vector<float> l, r;
    for (int64_t f = 0; f < a.frames(); ++f) l.push_back(a.samples[static_cast<size_t>(f * 2)]), r.push_back(a.samples[static_cast<size_t>(f * 2 + 1)]);
    for (size_t d = 0; d < l.size(); d += 512) {
        const int n = static_cast<int>(std::min<size_t>(512, l.size() - d));
        fx.process(l.data() + d, r.data() + d, n, nullptr, 0);
    }
    double e = 0;
    for (size_t i = l.size() / 2; i < l.size(); ++i) e += static_cast<double>(l[i]) * l[i];
    return 10 * std::log10(e / static_cast<double>(l.size() / 2) + 1e-20);
}

double sineRmsDb(double amp) { return 20 * std::log10(amp / std::sqrt(2.0)); }
}  // namespace

TEST("loudness: BS.1770 reference levels, gating, and true peak") {
    // A 997 Hz sine at -20 dBFS peak in both channels measures -20.0 LUFS (BS.1770's
    // calibration: a stereo sine at X dBFS peak reads X LUFS).
    auto r = measureLoudness(sine(997, 0.1, 5));
    CHECK_NEAR(r.integratedLufs, -20.0, 0.1);
    CHECK_NEAR(measureLoudness(sine(997, std::pow(10.0, -23.0 / 20), 5)).integratedLufs, -23.0, 0.1);
    CHECK_NEAR(r.samplePeakDb, -20.0, 0.01);
    // Silence doesn't pull the measurement down (gating).
    auto withSilence = sine(997, 0.1, 5);
    withSilence.samples.insert(withSilence.samples.begin(), static_cast<size_t>(10 * kSr * 2), 0.f);
    CHECK_NEAR(measureLoudness(withSilence).integratedLufs, -20.0, 0.15);
    // A sine at a quarter of the sample rate, sampled 45 degrees off its peaks: the samples
    // only reach -3 dB, but the waveform between them reaches 0 dB.
    auto tp = measureLoudness(sine(kSr / 4, 1.0, 1, 2, kTau / 8));
    CHECK(tp.samplePeakDb < -2.9);
    CHECK_NEAR(tp.truePeakDb, 0.0, 0.3);
    CHECK_EQ(measureLoudness(AudioBuffer{}).integratedLufs, -70.0);
}

TEST("dynamics: EQ high-pass, peak and shelf do what they say") {
    Json hp = Json::object();
    hp["hpHz"] = 100.0;
    auto eq = makeEq(hp, kSr);
    CHECK(levelThrough(*eq, sine(30, 0.5, 1)) < sineRmsDb(0.5) - 15);
    eq = makeEq(hp, kSr);
    CHECK_NEAR(levelThrough(*eq, sine(1000, 0.5, 1)), sineRmsDb(0.5), 0.2);
    Json pk = Json::object();
    pk["peak1Hz"] = 1000.0;
    pk["peak1Db"] = 6.0;
    eq = makeEq(pk, kSr);
    CHECK_NEAR(levelThrough(*eq, sine(1000, 0.1, 1)), sineRmsDb(0.1) + 6, 0.2);
    Json sh = Json::object();
    sh["highShelfHz"] = 4000.0;
    sh["highShelfDb"] = -6.0;
    eq = makeEq(sh, kSr);
    CHECK_NEAR(levelThrough(*eq, sine(15000, 0.1, 1)), sineRmsDb(0.1) - 6, 0.5);
    eq = makeEq(sh, kSr);
    CHECK_NEAR(levelThrough(*eq, sine(200, 0.1, 1)), sineRmsDb(0.1), 0.3);
}

TEST("dynamics: compressor reduces above the threshold by the ratio; limiter holds the ceiling") {
    Json c = Json::object();
    c["thresholdDb"] = -20.0;
    c["ratio"] = 4.0;
    c["kneeDb"] = 0.0;
    c["attackMs"] = 1.0;
    c["releaseMs"] = 50.0;
    // Peak -6 dBFS: 14 dB over, so 10.5 dB less gain (the detector follows the peaks).
    auto comp = makeCompressor(c, kSr);
    CHECK_NEAR(levelThrough(*comp, sine(200, 0.5, 2)), sineRmsDb(0.5) - 10.5, 1.0);
    comp = makeCompressor(c, kSr);
    CHECK_NEAR(levelThrough(*comp, sine(200, 0.05, 2)), sineRmsDb(0.05), 0.2);  // under the threshold: untouched

    Json l = Json::object();
    l["ceilingDb"] = -1.0;
    l["inputDb"] = 6.0;
    auto lim = makeLimiter(l, kSr);
    CHECK(lim->latencySamples() > 0);
    AudioBuffer loud = sine(997, 0.9, 2);
    std::vector<float> L, R;
    for (int64_t f = 0; f < loud.frames(); ++f) L.push_back(loud.samples[static_cast<size_t>(f * 2)]), R.push_back(loud.samples[static_cast<size_t>(f * 2 + 1)]);
    for (size_t d = 0; d < L.size(); d += 512) lim->process(L.data() + d, R.data() + d, static_cast<int>(std::min<size_t>(512, L.size() - d)), nullptr, 0);
    AudioBuffer out;
    out.sampleRate = kSr;
    out.channels = 2;
    for (size_t i = 0; i < L.size(); ++i) out.samples.push_back(L[i]), out.samples.push_back(R[i]);
    const auto m = measureLoudness(out);
    CHECK(m.samplePeakDb <= -1.0 + 1e-3);
    CHECK(m.truePeakDb <= -0.7);
}

TEST("dynamics: a master limiter's look-ahead is compensated: the song stays in time") {
    auto dir = th::tempDir("master-pdc");
    Project p;
    p.id = "p";
    p.tempoBpm = 120;
    const auto id = addTrack(p, TrackKind::Instrument, "Synth");
    p.findTrack(id)->midiClips.push_back({"m", 0, 8 * kTicksPerQuarter, {{2 * kTicksPerQuarter, kTicksPerQuarter, 69, 100}}, std::nullopt, {}});
    PackageMediaProvider media(dir);
    BuiltinPluginHost host;
    const auto plain = renderProject(p, media, host, kSr, 0.5);
    auto firstSound = [](const AudioBuffer& b) {
        for (int64_t f = 0; f < b.frames(); ++f)
            if (std::abs(b.samples[static_cast<size_t>(f * 2)]) > 1e-4f) return f;
        return int64_t(-1);
    };
    PluginInstance lim = makeBuiltin(kBuiltinLimiter, "Ynot Limiter");
    lim.params["ceilingDb"] = -1.0;
    p.masterInserts.push_back(lim);
    const auto limited = renderProject(p, media, host, kSr, 0.5);
    CHECK_EQ(firstSound(limited), firstSound(plain));
    CHECK(std::llabs(firstSound(plain) - 48000) <= 1);  // beat 3 at 120 BPM (a saw starts at zero)
    saveProjectPackage(p, dir);
    CHECK(projectToJson(loadProjectPackage(dir)) == projectToJson(p));
}
