#include <cmath>
#include <vector>

#include "test.hpp"
#include "ynot/master_suite.hpp"

using namespace ynot;

namespace {
constexpr double kSr = 48000;
void runSuite(PluginProcessor& p, std::vector<float>& l, std::vector<float>& r) {
    for (size_t i = 0; i < l.size(); i += 512)
        p.process(l.data() + i, r.data() + i, static_cast<int>(std::min<size_t>(512, l.size() - i)), nullptr, 0);
}
std::vector<float> tone(double hz, double amp, int n) {
    std::vector<float> v(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) v[static_cast<size_t>(i)] = static_cast<float>(amp * std::sin(2 * 3.141592653589793 * hz * i / kSr));
    return v;
}
double rms(const std::vector<float>& v, size_t from) {
    double s = 0;
    for (size_t i = from; i < v.size(); ++i) s += double(v[i]) * v[i];
    return std::sqrt(s / static_cast<double>(v.size() - from));
}
}  // namespace

TEST("master suite: settings round-trip, presets are valid") {
    MasterSuiteSettings s;
    s.order = {3, 0, 2, 1};
    s.eq[2].gainDb = 4.5;
    s.dyn[0].ratio = 3;
    s.width[2] = 1.6;
    s.excOn = true;
    s.pushDb = 7;
    const auto back = MasterSuiteSettings::fromJson(Json::parse(s.toJson().dump()));
    CHECK(back == s);
    CHECK(masterSuitePresets().size() >= 12);
    for (const auto& pr : masterSuitePresets()) {
        auto proc = makeMasterSuite(pr.settings.toJson(), "t-" + pr.id, kSr);
        auto l = tone(220, 0.5, 24000), r = tone(330, 0.5, 24000);
        runSuite(*proc, l, r);
        for (float v : l) CHECK(std::isfinite(v));
    }
}

TEST("master suite: the maximizer never passes the ceiling (true peak) and makes it louder") {
    MasterSuiteSettings s;
    s.pushDb = 12;
    s.ceilingDb = -1;
    auto proc = makeMasterSuite(s.toJson(), "t-ceiling", kSr);
    auto l = tone(997, 0.6, 48000), r = tone(1499, 0.6, 48000);
    const double before = rms(l, 0);
    runSuite(*proc, l, r);
    float peak = 0;
    for (size_t i = 0; i < l.size(); ++i) peak = std::max({peak, std::abs(l[i]), std::abs(r[i])});
    CHECK(peak <= std::pow(10.0, -1.0 / 20) + 1e-6);
    CHECK(rms(l, 4800) > before * 1.2);  // louder
    CHECK(proc->latencySamples() > 0);
}

TEST("master suite: with everything flat it is transparent (bands sum back), EQ matches its curve") {
    MasterSuiteSettings s;
    s.eqOn = s.excOn = s.maxOn = false;
    s.dynOn = s.imgOn = true;
    for (auto& d : s.dyn) d.ratio = 1, d.makeupDb = 0;
    s.width = {1, 1, 1};
    auto proc = makeMasterSuite(s.toJson(), "t-flat", kSr);
    for (double hz : {60.0, 500.0, 2500.0, 9000.0}) {
        auto l = tone(hz, 0.3, 48000), r = l;
        const double in = rms(l, 24000);
        runSuite(*proc, l, r);
        CHECK(std::abs(rms(l, 24000) / in - 1.0) < 0.03);  // level unchanged at every frequency
    }
    MasterSuiteSettings e;
    e.dynOn = e.imgOn = e.excOn = e.maxOn = false;
    e.eq[2] = {1000, 6.0, 1.0};
    CHECK(std::abs(masterSuiteEqResponseDb(e, 1000, kSr) - 6.0) < 0.2);
    auto eqp = makeMasterSuite(e.toJson(), "t-eq", kSr);
    auto l = tone(1000, 0.1, 48000), r = l;
    runSuite(*eqp, l, r);
    CHECK(std::abs(20 * std::log10(rms(l, 24000) / (0.1 / std::sqrt(2.0))) - 6.0) < 0.3);
}

TEST("master suite: live link: new settings apply without a rebuild; meters and spectrum feed fill") {
    MasterSuiteSettings s;
    s.dynOn = s.imgOn = s.excOn = s.eqOn = false;
    s.maxOn = false;
    auto proc = makeMasterSuite(s.toJson(), "t-live", kSr);
    auto live = masterSuiteLive("t-live");
    auto l = tone(1000, 0.2, 4800), r = l;
    runSuite(*proc, l, r);
    const double flat = rms(l, 2400);
    auto louder = s;
    louder.outputDb = 6;
    live->setSettings(louder);
    l = tone(1000, 0.2, 4800), r = l;
    runSuite(*proc, l, r);
    CHECK(std::abs(rms(l, 2400) / flat - 2.0) < 0.05);  // +6 dB, live
    CHECK(live->written.load() > 4000u);
    CHECK(live->lufsOut.load() > -40.f);
    // Compare: the original, at the processed loudness.
    live->compare = true;
    l = tone(1000, 0.2, 48000), r = l;
    runSuite(*proc, l, r);
    CHECK(std::abs(rms(l, 24000) / (0.2 / std::sqrt(2.0)) - 2.0) < 0.15);
}
