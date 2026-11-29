#include <cmath>

#include "helpers.hpp"
#include "test.hpp"

using namespace ynot;

namespace {
constexpr double kSr = 48000;
// Stereo test signal: a 220 Hz tone plus a little noise, n frames.
void signal(std::vector<float>& l, std::vector<float>& r, int n, float amp = 0.5f) {
    l.resize(static_cast<size_t>(n));
    r.resize(static_cast<size_t>(n));
    uint32_t s = 1;
    for (int i = 0; i < n; ++i) {
        s = s * 1664525u + 1013904223u;
        const float noise = (static_cast<float>(s >> 8) / 16777216.f - 0.5f) * 0.1f;
        l[static_cast<size_t>(i)] = amp * static_cast<float>(std::sin(2 * 3.14159265 * 220 * i / kSr)) + noise;
        r[static_cast<size_t>(i)] = amp * static_cast<float>(std::sin(2 * 3.14159265 * 220 * i / kSr + 0.3)) - noise;
    }
}
double rms(const std::vector<float>& v, size_t from = 0) {
    double s = 0;
    for (size_t i = from; i < v.size(); ++i) s += double(v[i]) * v[i];
    return std::sqrt(s / static_cast<double>(v.size() - from));
}
bool finiteAndBounded(const std::vector<float>& v, float lim = 4.f) {
    for (float x : v)
        if (!std::isfinite(x) || std::abs(x) > lim) return false;
    return true;
}
}  // namespace

TEST("factory: every effect is available, stable and changes the sound") {
    BuiltinPluginHost host;
    for (const auto& f : factoryPlugins()) {
        if (f.instrument) continue;
        PluginInstance pi = makeBuiltin(f.uid, f.name);
        CHECK(host.isAvailable(pi));
        auto proc = host.load(pi, kSr, 512);
        CHECK(proc != nullptr);
        std::vector<float> l, r, l0, r0;
        signal(l, r, 48000);
        l0 = l;
        r0 = r;
        for (int i = 0; i < 48000; i += 512) proc->process(l.data() + i, r.data() + i, std::min(512, 48000 - i), nullptr, 0);
        CHECK(finiteAndBounded(l) && finiteAndBounded(r));
        double diff = 0;
        for (size_t i = 0; i < l.size(); ++i) diff += std::abs(l[i] - l0[i]) + std::abs(r[i] - r0[i]);
        CHECK(diff > 1.0);  // it did something
    }
}

TEST("factory: effects do what they say") {
    BuiltinPluginHost host;
    auto run = [&](const char* uid, Json params, std::vector<float>& l, std::vector<float>& r) {
        PluginInstance pi = makeBuiltin(uid, uid);
        pi.params = params;
        auto proc = host.load(pi, kSr, 512);
        for (size_t i = 0; i < l.size(); i += 512)
            proc->process(l.data() + i, r.data() + i, static_cast<int>(std::min<size_t>(512, l.size() - i)), nullptr, 0);
    };
    std::vector<float> l, r;
    // Gate: a quiet signal is silenced.
    l.assign(24000, 0.f);
    for (size_t i = 0; i < l.size(); ++i) l[i] = 0.001f * static_cast<float>(std::sin(2 * 3.14159265 * 220 * i / kSr));  // -60 dB hum
    r = l;
    Json gate = Json::object();
    gate["thresholdDb"] = -40.0;
    run(kBuiltinGate, gate, l, r);
    CHECK(rms(l, 12000) < 1e-4);
    // Stereo width 0: mono.
    signal(l, r, 24000);
    Json w = Json::object();
    w["width"] = 0.0;
    run(kBuiltinWidth, w, l, r);
    double side = 0;
    for (size_t i = 0; i < l.size(); ++i) side += std::abs(l[i] - r[i]);
    CHECK(side / static_cast<double>(l.size()) < 1e-3);
    // Drive adds harmonics: a pure 220 Hz sine comes out with energy at 3x (660 Hz).
    l.assign(48000, 0.f);
    for (size_t i = 0; i < l.size(); ++i) l[i] = 0.5f * static_cast<float>(std::sin(2 * 3.14159265 * 220 * i / kSr));
    r = l;
    Json d = Json::object();
    d["drive"] = 0.8;
    d["tone"] = 1.0;
    run(kBuiltinDistortion, d, l, r);
    double re = 0, im = 0;
    for (size_t i = 24000; i < 48000; ++i) {
        re += l[i] * std::cos(2 * 3.14159265 * 660 * i / kSr);
        im += l[i] * std::sin(2 * 3.14159265 * 660 * i / kSr);
    }
    CHECK(std::sqrt(re * re + im * im) / 24000 > 0.02);
    // De-esser: a loud 8 kHz "ess" is turned down; a 200 Hz tone isn't.
    std::vector<float> ess(48000), low(48000);
    for (size_t i = 0; i < ess.size(); ++i) {
        ess[i] = 0.5f * static_cast<float>(std::sin(2 * 3.14159265 * 8000 * i / kSr));
        low[i] = 0.5f * static_cast<float>(std::sin(2 * 3.14159265 * 200 * i / kSr));
    }
    auto essR = ess, lowR = low;
    const double essBefore = rms(ess, 24000), lowBefore = rms(low, 24000);
    Json de = Json::object();
    run(kBuiltinDeEsser, de, ess, essR);
    run(kBuiltinDeEsser, de, low, lowR);
    CHECK(rms(ess, 24000) < essBefore * 0.6);
    CHECK(rms(low, 24000) > lowBefore * 0.9);
}

TEST("factory: instruments play in tune, respond to velocity and stop after release") {
    BuiltinPluginHost host;
    for (const auto& f : factoryPlugins()) {
        if (!f.instrument) continue;
        auto proc = host.load(makeBuiltin(f.uid, f.name), kSr, 512);
        CHECK(proc != nullptr);
        const int n = 48000;
        std::vector<float> l(static_cast<size_t>(n), 0.f), r(static_cast<size_t>(n), 0.f);
        MidiEvent on(0, true, 57, 110);  // A3 = 220 Hz
        proc->process(l.data(), r.data(), 512, &on, 1);
        for (int i = 512; i < n; i += 512) proc->process(l.data() + i, r.data() + i, std::min(512, n - i), nullptr, 0);
        CHECK(finiteAndBounded(l, 2.f));
        CHECK(rms(l, 2400) > 0.005);
        // Pitch: the strongest of 110/220/440 Hz is 220 Hz (the bass's sub can make 110 strong too).
        auto mag = [&](double hz) {
            double re = 0, im = 0;
            for (int i = 4800; i < 24000; ++i) {
                const double m = l[static_cast<size_t>(i)] + r[static_cast<size_t>(i)];
                re += m * std::cos(2 * 3.14159265 * hz * i / kSr);
                im += m * std::sin(2 * 3.14159265 * hz * i / kSr);
            }
            return std::sqrt(re * re + im * im);
        };
        const double m220 = mag(220), m330 = mag(330), m200 = mag(200), m240 = mag(240);
        CHECK(m220 > m330 && m220 > m200 && m220 > m240);
        // Release: a while after note-off it's (nearly) silent.
        MidiEvent off(0, false, 57, 0);
        std::vector<float> l2(static_cast<size_t>(n), 0.f), r2(static_cast<size_t>(n), 0.f);
        proc->process(l2.data(), r2.data(), 512, &off, 1);
        for (int i = 512; i < n; i += 512) proc->process(l2.data() + i, r2.data() + i, std::min(512, n - i), nullptr, 0);
        std::vector<float> l3(static_cast<size_t>(n * 3), 0.f), r3(static_cast<size_t>(n * 3), 0.f);
        for (int i = 0; i < n * 3; i += 512) proc->process(l3.data() + i, r3.data() + i, std::min(512, n * 3 - i), nullptr, 0);
        CHECK(rms(l3, static_cast<size_t>(n * 2)) < 0.002);
    }
}

TEST("factory: aux presets for parallel compression and saturation") {
    Project p;
    p.id = "p";
    const auto t = addTrack(p, TrackKind::Instrument, "Drums");
    const auto comp = addAux(p, AuxPreset::ParallelCompression);
    CHECK(setSend(p, t, comp, -6));
    const Track* aux = p.findTrack(comp);
    CHECK(aux && aux->kind == TrackKind::Bus);
    CHECK(aux->inserts.size() == 1 && aux->inserts[0].uid == kBuiltinCompressor);
    CHECK(aux->inserts[0].params.getNumber("ratio", 0) >= 6);
    const auto sat = addAux(p, AuxPreset::ParallelSaturation);
    CHECK(p.findTrack(sat)->inserts[0].uid == kBuiltinDistortion);
    BuiltinPluginHost host;
    CHECK(host.isAvailable(p.findTrack(sat)->inserts[0]));
    const auto empty = addAux(p, AuxPreset::Empty);
    CHECK(p.findTrack(empty)->inserts.empty());
}
