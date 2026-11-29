#include "helpers.hpp"
#include "test.hpp"

#include <complex>

using namespace ynot;

namespace {
constexpr double kSr = 48000;
constexpr double kTau = 6.283185307179586;

// Energy that isn't at a harmonic of f0 (aliasing), relative to the total, in dB.
double offHarmonicDb(const std::vector<float>& x, double f0) {
    const int N = 1 << 15;
    // Goertzel-free approach: DFT magnitudes via a direct FFT would need the internal header;
    // use a windowed DFT on a grid of frequencies instead (cheap enough for a test).
    double total = 0, off = 0;
    const int n = std::min<int>(N, static_cast<int>(x.size()));
    for (int b = 1; b < 2400; ++b) {  // 10 Hz bins up to 24 kHz
        const double f = b * 10.0;
        double re = 0, im = 0;
        for (int i = 0; i < n; i += 1) {
            const double w = 0.5 - 0.5 * std::cos(kTau * i / n);
            re += x[static_cast<size_t>(i)] * w * std::cos(kTau * f * i / kSr);
            im -= x[static_cast<size_t>(i)] * w * std::sin(kTau * f * i / kSr);
        }
        const double p = re * re + im * im;
        total += p;
        const double h = f / f0;
        if (std::abs(h - std::round(h)) * f0 > 40) off += p;  // more than 40 Hz from any harmonic
    }
    return 10 * std::log10(off / total + 1e-30);
}

std::vector<float> playSynth(int note, double seconds) {
    auto synth = BuiltinPluginHost().load(makeBuiltin(kBuiltinSynth, "Ynot Synth"), kSr, 512);
    const int n = static_cast<int>(seconds * kSr);
    std::vector<float> l(static_cast<size_t>(n), 0.f), r(static_cast<size_t>(n), 0.f);
    const MidiEvent on(0, true, note, 100);
    for (int d = 0; d < n; d += 512) synth->process(l.data() + d, r.data() + d, std::min(512, n - d), d == 0 ? &on : nullptr, d == 0 ? 1 : 0);
    return std::vector<float>(l.begin() + 4800, l.end());
}
}  // namespace

TEST("quality: the synth's saw doesn't alias on high notes") {
    // C7 (2093 Hz): a naive saw folds its harmonics back as loud inharmonic tones (about -20 dB);
    // the band-limited one keeps them far down.
    const auto x = playSynth(96, 0.8);
    const double db = offHarmonicDb(x, 2093.0);
    std::printf("  saw C7 off-harmonic: %.1f dB\n", db);
    CHECK(db < -35);
}

TEST("quality: pitched sampler playback stays clean") {
    auto dir = th::tempDir("sampler-quality");
    Project p;
    p.id = "p";
    p.tempoBpm = 120;
    AudioBuffer a;
    a.sampleRate = kSr;
    a.channels = 1;
    for (int i = 0; i < static_cast<int>(kSr); ++i) a.samples.push_back(static_cast<float>(0.5 * std::sin(kTau * 3000.0 * i / kSr)));
    const auto id = addSamplerTrack(p, dir, a, "Tone");
    samplerOf(p, id)->params["mode"] = "keys";
    samplerOf(p, id)->params["rootNote"] = 60;
    p.findTrack(id)->midiClips.push_back({"m", 0, 2 * kTicksPerQuarter, {{0, kTicksPerQuarter, 67, 127}}, std::nullopt, {}});
    PackageMediaProvider media(dir);
    BuiltinPluginHost host;
    const auto out = renderProject(p, media, host, kSr, 0.0);
    std::vector<float> x;
    for (int64_t f = 2400; f < 20000; ++f) x.push_back(out.samples[static_cast<size_t>(f * 2)]);
    // 3 kHz up a fifth = 4495 Hz: everything else (interpolation images) at least 45 dB down.
    CHECK(offHarmonicDb(x, 3000.0 * std::pow(2.0, 7.0 / 12)) < -45);
}

TEST("quality: Low Latency Mode skips effects that add delay, and only them") {
    Project p;
    p.id = "p";
    p.tempoBpm = 120;
    const auto id = addTrack(p, TrackKind::Instrument, "Synth");
    addInsert(p, id, makeBuiltin(kBuiltinTune, "Ynot Tune"));  // look-ahead: adds delay
    addInsert(p, id, makeBuiltin(kBuiltinEq, "Ynot EQ"));      // no delay
    p.masterInserts.push_back(makeBuiltin(kBuiltinLimiter, "Ynot Limiter"));
    PackageMediaProvider media(th::tempDir("lowlat"));
    BuiltinPluginHost host;
    Engine normal, low;
    EngineOptions o;
    normal.prepare(p, media, host, o);
    o.lowLatency = true;
    low.prepare(p, media, host, o);
    CHECK_EQ(normal.lowLatencyBypassed(), 0);
    CHECK_EQ(low.lowLatencyBypassed(), 2);  // Ynot Tune and the limiter; the EQ stays
    // Low Latency on one track only: just that track's delaying effects; the master keeps its limiter.
    const auto other = addTrack(p, TrackKind::Instrument, "Pad");
    addInsert(p, other, makeBuiltin(kBuiltinTune, "Ynot Tune"));
    Engine perTrack;
    EngineOptions o2;
    o2.lowLatencyTracks.insert(id);
    perTrack.prepare(p, media, host, o2);
    CHECK_EQ(perTrack.lowLatencyBypassed(), 1);
    // The flag is saved with the song, and exports ignore it (they use every effect).
    p.findTrack(id)->lowLatency = true;
    const Project back = projectFromJson(projectToJson(p));
    CHECK(back.findTrack(id)->lowLatency);
    CHECK(!back.findTrack(other)->lowLatency);
}
