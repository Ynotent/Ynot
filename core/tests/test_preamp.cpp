#include <cmath>
#include <vector>

#include "test.hpp"
#include "ynot/preamp.hpp"

using namespace ynot;

namespace {
std::vector<float> sine(double hz, double sr, int n, float amp) {
    std::vector<float> v(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) v[static_cast<size_t>(i)] = amp * static_cast<float>(std::sin(2 * 3.141592653589793 * hz * i / sr));
    return v;
}
float rmsTail(const std::vector<float>& v) {
    double s = 0;
    const size_t from = v.size() / 2;
    for (size_t i = from; i < v.size(); ++i) s += v[i] * v[i];
    return static_cast<float>(std::sqrt(s / static_cast<double>(v.size() - from)));
}
}  // namespace

TEST("preamp: off does nothing; gain, pad and polarity set the level and sign") {
    Preamp p;
    p.prepare(48000);
    auto x = sine(1000, 48000, 4800, 0.01f);
    auto y = x;
    p.process(y.data(), static_cast<int>(y.size()));
    CHECK(y == x);
    PreampSettings s;
    s.on = true;
    s.gainDb = 20.f;
    p.setSettings(s);
    y = x;
    p.process(y.data(), static_cast<int>(y.size()));
    CHECK(std::abs(rmsTail(y) / rmsTail(x) - 10.f) < 0.05f);
    s.pad = true;  // -20 dB pad cancels +20 dB
    s.invert = true;
    p.setSettings(s);
    y = x;
    p.process(y.data(), static_cast<int>(y.size()));
    CHECK(std::abs(y[100] + x[100]) < 1e-6f);
}

TEST("preamp: low cut removes rumble and keeps the voice; sheen lifts the top") {
    PreampSettings s;
    s.on = true;
    s.lowCutHz = 100;
    Preamp p;
    p.prepare(48000);
    p.setSettings(s);
    auto lo = sine(30, 48000, 48000, 0.5f), mid = sine(1000, 48000, 48000, 0.5f);
    p.process(lo.data(), static_cast<int>(lo.size()));
    Preamp q;
    q.prepare(48000);
    q.setSettings(s);
    q.process(mid.data(), static_cast<int>(mid.size()));
    CHECK(rmsTail(lo) < 0.05f);                       // 30 Hz: down more than 20 dB
    CHECK(std::abs(rmsTail(mid) / 0.35355f - 1.f) < 0.02f);  // 1 kHz untouched

    PreampSettings sh;
    sh.on = true;
    sh.sheen = 1.f;
    Preamp a, b;
    a.prepare(48000);
    b.prepare(48000);
    a.setSettings(sh);
    b.setSettings(sh);
    auto top = sine(12000, 48000, 48000, 0.1f), low = sine(200, 48000, 48000, 0.1f);
    a.process(top.data(), static_cast<int>(top.size()));
    b.process(low.data(), static_cast<int>(low.size()));
    CHECK(rmsTail(top) / 0.07071f > 1.7f);              // ~ +6 dB up top
    CHECK(std::abs(rmsTail(low) / 0.07071f - 1.f) < 0.1f);
}

TEST("preamp: drive saturates loud peaks, stays level for quiet input; the clip light catches overs") {
    PreampSettings s;
    s.on = true;
    s.drive = 0.8f;
    Preamp p;
    p.prepare(48000);
    p.setSettings(s);
    auto quiet = sine(500, 48000, 4800, 0.001f);
    auto q = quiet;
    p.process(q.data(), static_cast<int>(q.size()));
    CHECK(std::abs(rmsTail(q) / rmsTail(quiet) - 1.f) < 0.05f);
    auto loud = sine(500, 48000, 4800, 1.0f);
    p.process(loud.data(), static_cast<int>(loud.size()));
    float mx = 0;
    for (float v : loud) mx = std::max(mx, std::abs(v));
    CHECK(mx < 1.0f);  // rounded off, never a hard clip
    CHECK(p.takePeak() > 0.f);

    PreampSettings hot;
    hot.on = true;
    hot.gainDb = 40.f;
    Preamp c;
    c.prepare(48000);
    c.setSettings(hot);
    auto x = sine(500, 48000, 480, 0.1f);
    c.process(x.data(), static_cast<int>(x.size()));
    CHECK(c.takeClipped());
    CHECK(!c.takeClipped());
    CHECK(preampPresets().size() >= 8);
    CHECK(preampLowCutChoices().front() == 0);
}
