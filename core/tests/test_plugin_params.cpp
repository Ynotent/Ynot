#include <cmath>

#include "helpers.hpp"
#include "test.hpp"
#include "ynot/demo.hpp"
#include "ynot/engine.hpp"
#include "ynot/plugin_params.hpp"
#include "ynot/sampler.hpp"

using namespace ynot;

TEST("plugin params: every built-in plugin has a control panel, and every control's extremes play safely") {
    BuiltinPluginHost host;
    for (const auto& uid : BuiltinPluginHost::builtinIds()) {
        const auto& specs = builtinParamSpecs(uid);
        CHECK(!specs.empty());
        for (const auto& s : specs) {
            CHECK(s.min < s.max);
            CHECK(s.def >= s.min && s.def <= s.max);
            CHECK(!s.label.empty());
        }
        if (uid == kBuiltinSampler) continue;  // needs a sample to make sound
        for (int corner = 0; corner < 3; ++corner) {
            PluginInstance pl = makeBuiltin(uid, uid);
            for (const auto& s : specs) CHECK(setParamValue(pl, s.id, corner == 0 ? s.min : corner == 1 ? s.max : s.def));
            auto proc = host.load(pl, 48000, 512);
            CHECK(proc != nullptr);
            if (!proc) continue;
            std::vector<float> l(512), r(512);
            MidiEvent on;
            on.noteOn = true;
            on.pitch = 60;
            on.velocity = 100;
            bool ok = true;
            for (int b = 0; b < 40; ++b) {
                for (int i = 0; i < 512; ++i) l[size_t(i)] = r[size_t(i)] = 0.3f * static_cast<float>(std::sin((b * 512 + i) * 0.03));
                proc->process(l.data(), r.data(), 512, b == 0 ? &on : nullptr, b == 0 ? 1 : 0);
                for (int i = 0; i < 512; ++i) ok = ok && std::isfinite(l[size_t(i)]) && std::abs(l[size_t(i)]) < 50.f;
            }
            if (!ok) std::printf("    unstable: %s corner %d\n", uid.c_str(), corner);
            CHECK(ok);
        }
    }
}

TEST("plugin params: values are clamped, menus rounded, and reset goes back to the defaults") {
    PluginInstance comp = makeBuiltin(kBuiltinCompressor, "Comp");
    const auto& specs = builtinParamSpecs(kBuiltinCompressor);
    const ParamSpec* thr = nullptr;
    for (const auto& s : specs)
        if (s.id == "thresholdDb") thr = &s;
    CHECK(thr != nullptr);
    CHECK(setParamValue(comp, "thresholdDb", -200));
    CHECK_EQ(paramValue(comp, *thr), thr->min);
    CHECK(!setParamValue(comp, "nope", 1));
    CHECK_EQ(formatParam(*thr, -18), std::string("-18.0 dB"));
    resetParams(comp);
    CHECK_EQ(paramValue(comp, *thr), -18.0);
    PluginInstance drive = makeBuiltin(kBuiltinDistortion, "Drive");
    CHECK(setParamValue(drive, "mode", 1.4));
    CHECK_EQ(drive.params.getInt("mode", -1), int64_t(1));
    for (const auto& s : builtinParamSpecs(kBuiltinDistortion))
        if (s.id == "mode") CHECK_EQ(formatParam(s, 1), std::string("Tube"));
}
