#include "helpers.hpp"
#include "test.hpp"

using namespace ynot;

namespace {
constexpr double kTau = 6.283185307179586;

// One audio clip of a sine at `hz`, recorded at `fileRate`, played at 48 kHz.
AudioBuffer playSine(double hz, double fileRate, double seconds = 1.0) {
    auto dir = th::tempDir("resample");
    Project p;
    p.id = "p";
    p.tempoBpm = 120;
    Track t;
    t.id = "a";
    t.kind = TrackKind::Audio;
    p.tracks = {t};
    AudioBuffer a;
    a.sampleRate = fileRate;
    a.channels = 1;
    for (int i = 0; i < static_cast<int>(seconds * fileRate); ++i)
        a.samples.push_back(static_cast<float>(0.5 * std::sin(kTau * hz * i / fileRate)));
    importAudioClip(p, dir, "a", a, 0);
    PackageMediaProvider media(dir);
    BuiltinPluginHost host;
    return renderProject(p, media, host, 48000, 0.0);
}
}  // namespace

TEST("resampling: a 44.1 kHz recording plays at 48 kHz cleanly, even near the top") {
    for (double hz : {1000.0, 12000.0, 17000.0}) {
        const auto out = playSine(hz, 44100);
        // Compare with the ideal sine (ignoring the edges): error at least 60 dB down.
        double err = 0, sig = 0;
        for (int64_t f = 4800; f < 40000; ++f) {
            const double ideal = 0.5 * std::sin(kTau * hz * static_cast<double>(f) / 48000.0);
            const double v = out.samples[static_cast<size_t>(f * out.channels)];
            err += (v - ideal) * (v - ideal);
            sig += ideal * ideal;
        }
        const double db = 10 * std::log10(err / sig);
        if (db >= -60) std::printf("  %g Hz: %.1f dB\n", hz, db);
        CHECK(db < -60);
    }
}

TEST("resampling: higher-rate audio is filtered, so tones above 24 kHz don't fold back") {
    // A 30 kHz tone in a 96 kHz file can't be played at 48 kHz: it must vanish, not alias to 18 kHz.
    const auto out = playSine(30000, 96000);
    CHECK(th::rms(out, 4800, 40000) < 0.005);
    // A 10 kHz tone in the same file comes through at its level.
    CHECK_NEAR(th::rms(playSine(10000, 96000), 4800, 40000), 0.5 / std::sqrt(2.0), 0.01);
}
