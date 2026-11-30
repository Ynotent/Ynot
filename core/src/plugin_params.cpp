#include "ynot/plugin_params.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

#include "ynot/drums.hpp"
#include "ynot/effects.hpp"
#include "ynot/engine.hpp"
#include "ynot/factory.hpp"
#include "ynot/master_suite.hpp"
#include "ynot/pitch_correct.hpp"
#include "ynot/sampler.hpp"

namespace ynot {

namespace {
ParamSpec P(const char* id, const char* label, double mn, double mx, double def, const char* unit = "",
            const char* group = "") {
    ParamSpec s;
    s.id = id;
    s.label = label;
    s.min = mn;
    s.max = mx;
    s.def = def;
    s.unit = unit;
    s.group = group;
    return s;
}
ParamSpec Log(ParamSpec s) {
    s.logScale = true;
    return s;
}
ParamSpec Menu(const char* id, const char* label, std::vector<std::string> choices, int def, const char* group = "") {
    ParamSpec s = P(id, label, 0, static_cast<double>(choices.size() - 1), def, "", group);
    s.choices = std::move(choices);
    return s;
}
ParamSpec Toggle(const char* id, const char* label, bool def, const char* group = "") {
    ParamSpec s = P(id, label, 0, 1, def ? 1 : 0, "", group);
    s.toggle = true;
    return s;
}
// 0..1 amounts are shown as percentages.
ParamSpec Pct(const char* id, const char* label, double def, const char* group = "") { return P(id, label, 0, 1, def, "%", group); }

std::map<std::string, std::vector<ParamSpec>> makeSpecs() {
    std::map<std::string, std::vector<ParamSpec>> m;
    m[kBuiltinSynth] = {Menu("wave", "Wave", {"Square", "Saw"}, 1), Log(P("attack", "Attack", 0.001, 2, 0.005, "s")),
                        Log(P("release", "Release", 0.01, 4, 0.15, "s")), Pct("level", "Level", 0.25)};
    m[kBuiltinGain] = {P("gainDb", "Gain", -60, 24, 0, "dB")};
    m[kBuiltinFilter] = {Log(P("cutoffHz", "Cutoff", 20, 20000, 8000, "Hz"))};
    m[kBuiltinReverb] = {Pct("size", "Size", 0.6), Pct("damping", "Damping", 0.4), P("width", "Width", 0, 1, 1.0, "%"),
                         P("predelayMs", "Pre-delay", 0, 200, 10, "ms"), Pct("mix", "Mix", 1.0)};
    m[kBuiltinDelay] = {Log(P("timeMs", "Time", 10, 2000, 375, "ms")), P("feedback", "Feedback", 0, 0.95, 0.35, "%"),
                        Pct("tone", "Tone", 0.6), Toggle("pingPong", "Ping-pong", false), Pct("mix", "Mix", 1.0)};
    m[kBuiltinEq] = {
        Log(P("hpHz", "Low cut", 0, 1000, 0, "Hz", "Cut")),
        Log(P("lpHz", "High cut", 0, 20000, 0, "Hz", "Cut")),
        P("lowShelfDb", "Gain", -18, 18, 0, "dB", "Low shelf"),
        Log(P("lowShelfHz", "Freq", 20, 1000, 120, "Hz", "Low shelf")),
        P("peak1Db", "Gain", -18, 18, 0, "dB", "Low mid"),
        Log(P("peak1Hz", "Freq", 40, 8000, 400, "Hz", "Low mid")),
        Log(P("peak1Q", "Q", 0.1, 10, 1.0, "", "Low mid")),
        P("peak2Db", "Gain", -18, 18, 0, "dB", "High mid"),
        Log(P("peak2Hz", "Freq", 200, 16000, 3000, "Hz", "High mid")),
        Log(P("peak2Q", "Q", 0.1, 10, 1.0, "", "High mid")),
        P("highShelfDb", "Gain", -18, 18, 0, "dB", "High shelf"),
        Log(P("highShelfHz", "Freq", 1000, 18000, 8000, "Hz", "High shelf")),
    };
    m[kBuiltinCompressor] = {P("thresholdDb", "Threshold", -60, 0, -18, "dB"), Log(P("ratio", "Ratio", 1, 20, 3, ":1")),
                             P("kneeDb", "Knee", 0, 24, 6, "dB"), Log(P("attackMs", "Attack", 0.1, 200, 10, "ms")),
                             Log(P("releaseMs", "Release", 5, 2000, 120, "ms")), P("makeupDb", "Make-up", 0, 30, 0, "dB"),
                             Pct("mix", "Mix", 1.0)};
    m[kBuiltinLimiter] = {P("inputDb", "Gain", 0, 24, 0, "dB"), P("ceilingDb", "Ceiling", -12, 0, -1, "dB"),
                          Log(P("releaseMs", "Release", 1, 1000, 80, "ms"))};
    {
        std::vector<std::string> keys, scales;
        for (int k = 0; k < 12; ++k) keys.emplace_back(keyName(k));
        for (const auto& s : tuneScales()) scales.push_back(s.name);
        m[kBuiltinTune] = {Menu("key", "Key", keys, 0), Menu("scale", "Scale", scales, 1),
                           P("speed", "Speed", 0, 200, 20, "ms"), Pct("humanize", "Humanize", 0), Pct("flex", "Flex", 0),
                           Pct("mix", "Mix", 1), P("reference", "Reference", 415, 466, 440, "Hz")};
    }
    m[kBuiltinDrums] = {Menu("kit", "Kit", {"Ynot Analog", "'80s Machine"}, 0), P("tune", "Tune", -12, 12, 0, "st"),
                        Pct("level", "Level", 0.8)};
    m[kBuiltinSampler] = {P("tune", "Tune", -24, 24, 0, "st", "Pitch"), P("gainDb", "Gain", -36, 12, 0, "dB", "Pitch"),
                          Log(P("glideMs", "Glide", 1, 2000, 60, "ms", "Pitch")),
                          Log(P("attackMs", "Attack", 0.1, 2000, 1, "ms", "Envelope")), Log(P("decayMs", "Decay", 1, 5000, 300, "ms", "Envelope")),
                          Pct("sustain", "Sustain", 1.0, "Envelope"), Log(P("releaseMs", "Release", 1, 5000, 15, "ms", "Envelope")),
                          Menu("voiceMode", "Mode", {"Poly", "Mono", "Legato"}, 0, "Voices"), P("voices", "Voices", 1, 32, 32, "", "Voices")};
    // Factory effects.
    m[kBuiltinChorus] = {Log(P("rate", "Rate", 0.05, 10, 0.8, "Hz")), Pct("depth", "Depth", 0.5), Pct("mix", "Mix", 0.5)};
    m[kBuiltinFlanger] = {Log(P("rate", "Rate", 0.02, 10, 0.25, "Hz")), Pct("depth", "Depth", 0.7),
                          P("feedback", "Feedback", -0.9, 0.9, 0.5, "%"), Pct("mix", "Mix", 0.5)};
    m[kBuiltinPhaser] = {Log(P("rate", "Rate", 0.02, 10, 0.4, "Hz")), Pct("depth", "Depth", 0.8),
                         P("feedback", "Feedback", 0, 0.9, 0.4, "%"), Menu("stages", "Stages", {"4", "8"}, 0),
                         Pct("mix", "Mix", 0.5)};
    m[kBuiltinTremolo] = {Log(P("rate", "Rate", 0.1, 20, 5, "Hz")), Pct("depth", "Depth", 0.5), Pct("pan", "Auto-pan", 0)};
    m[kBuiltinDistortion] = {Pct("drive", "Drive", 0.4), Menu("mode", "Character", {"Tape", "Tube", "Fuzz"}, 0),
                             Pct("tone", "Tone", 0.5), Pct("mix", "Mix", 1), P("outputDb", "Output", -24, 12, 0, "dB")};
    m[kBuiltinBitcrusher] = {P("bits", "Bits", 1, 16, 8), P("downsample", "Downsample", 1, 32, 4, "x"), Pct("mix", "Mix", 1)};
    m[kBuiltinGate] = {P("thresholdDb", "Threshold", -90, 0, -45, "dB"), Log(P("attackMs", "Attack", 0.05, 50, 0.5, "ms")),
                       P("holdMs", "Hold", 0, 500, 20, "ms"), Log(P("releaseMs", "Release", 1, 2000, 80, "ms")),
                       P("rangeDb", "Range", 0, 90, 80, "dB")};
    m[kBuiltinDeEsser] = {Log(P("frequencyHz", "Frequency", 2000, 12000, 6500, "Hz")),
                          P("thresholdDb", "Threshold", -60, 0, -28, "dB"), P("rangeDb", "Range", 0, 24, 10, "dB")};
    // The suite has its own window; these cover automation and the generic view.
    m[kBuiltinMasterSuite] = {P("push", "Maximizer push", 0, 18, 4, "dB"), P("ceiling", "Ceiling", -6, 0, -1, "dB"),
                              P("output", "Output", -12, 12, 0, "dB"), P("width2", "Width (mids)", 0, 2, 1.05),
                              P("width3", "Width (highs)", 0, 2, 1.2)};
    m[kBuiltinPiano] = {Pct("tone", "Tone", 0.5), Pct("decay", "Sustain", 0.5), Pct("width", "Stereo width", 0.5), Pct("level", "Level", 0.35)};
    m[kBuiltinMallets] = {Menu("type", "Instrument", {"Marimba", "Vibraphone", "Bells", "Kalimba"}, 0), Pct("decay", "Ring", 0.5),
                          Pct("level", "Level", 0.4)};
    m[kBuiltinBrass] = {Pct("brightness", "Brightness", 0.6), Pct("attack", "Attack (stab - swell)", 0.3), Pct("level", "Level", 0.3)};
    m[kBuiltinLead] = {Menu("wave", "Wave", {"Saw", "Square"}, 0), Pct("detune", "Detune", 0.3), Pct("cutoff", "Cutoff", 0.6),
                       Pct("resonance", "Resonance", 0.3), Pct("glide", "Glide", 0.2), Pct("level", "Level", 0.3)};
    m[kBuiltinPitchShift] = {P("semitones", "Semitones", -24, 24, 12, "st"), P("cents", "Fine", -50, 50, 0, "ct"), Pct("mix", "Mix", 1)};
    m[kBuiltinTapeEcho] = {Log(P("timeMs", "Time", 20, 1500, 350, "ms")), P("feedback", "Feedback", 0, 0.95, 0.45, "%"),
                           Pct("wow", "Wow & flutter", 0.3), Pct("tone", "Tone", 0.5), Pct("drive", "Drive", 0.3), Pct("mix", "Mix", 0.35)};
    m[kBuiltinTransient] = {P("attack", "Attack", -1, 1, 0.5, "%"), P("sustain", "Sustain", -1, 1, 0, "%"),
                            P("outputDb", "Output", -24, 12, 0, "dB")};
    m[kBuiltinRoom] = {Pct("size", "Size", 0.4), Pct("decay", "Decay", 0.4), Pct("tone", "Tone", 0.5), Pct("mix", "Mix", 0.3)};
    m[kBuiltinTiltEq] = {P("tiltDb", "Tilt (warm - bright)", -12, 12, 3, "dB"), P("lowCutHz", "Low cut", 0, 300, 0, "Hz"),
                         P("outputDb", "Output", -24, 12, 0, "dB")};
    m[kBuiltinUtility] = {P("gainDb", "Gain", -60, 24, 0, "dB"), P("pan", "Pan", -1, 1, 0), Toggle("mono", "Mono", false),
                          Toggle("swap", "Swap L/R", false), Toggle("invertL", "Flip left", false),
                          Toggle("invertR", "Flip right", false)};
    m[kBuiltinWidth] = {P("width", "Width", 0, 2, 1.4, "%"), P("monoBassHz", "Mono bass", 0, 300, 120, "Hz")};
    m[kBuiltinAutoFilter] = {Log(P("cutoffHz", "Cutoff", 20, 18000, 1200, "Hz")), Pct("resonance", "Resonance", 0.3),
                             Menu("type", "Type", {"Low-pass", "Band-pass", "High-pass"}, 0),
                             Log(P("lfoRate", "LFO rate", 0.02, 20, 0.5, "Hz", "Movement")),
                             Pct("lfoDepth", "LFO depth", 0.5, "Movement"), Pct("envDepth", "Envelope", 0, "Movement"),
                             Pct("mix", "Mix", 1)};
    // Factory instruments.
    m[kBuiltinKeys] = {Pct("tone", "Tone", 0.5), Pct("decay", "Decay", 0.6), Pct("tremolo", "Tremolo", 0.3), Pct("level", "Level", 0.3)};
    {
        auto& o = m[kBuiltinOrgan];
        const char* feet[9] = {"16'", "5 1/3'", "8'", "4'", "2 2/3'", "2'", "1 3/5'", "1 1/3'", "1'"};
        const double def[9] = {0.8, 0.8, 0.8, 0, 0, 0, 0, 0, 0};
        for (int i = 0; i < 9; ++i) {
            ParamSpec s = P("", "", 0, 1, def[i], "%", "Drawbars");
            s.id = "d" + std::to_string(i + 1);
            s.label = feet[i];
            o.push_back(s);
        }
        o.push_back(Pct("percussion", "Percussion", 0.4));
        o.push_back(Pct("vibrato", "Vibrato", 0.3));
        o.push_back(Pct("level", "Level", 0.12));
    }
    m[kBuiltinBass] = {Menu("wave", "Wave", {"Saw", "Square"}, 0), Pct("sub", "Sub", 0.5), Pct("cutoff", "Cutoff", 0.3),
                       Pct("envAmount", "Env amount", 0.5), Pct("decay", "Decay", 0.3), Pct("glide", "Glide", 0),
                       Pct("level", "Level", 0.35)};
    m[kBuiltinPad] = {Pct("detune", "Detune", 0.4), Pct("brightness", "Brightness", 0.5), Pct("attack", "Attack", 0.4),
                      Pct("release", "Release", 0.5), Pct("level", "Level", 0.12)};
    m[kBuiltinPluck] = {Pct("brightness", "Brightness", 0.6), Pct("decay", "Decay", 0.6), Pct("level", "Level", 0.4)};
    return m;
}
}  // namespace

const std::vector<ParamSpec>& builtinParamSpecs(const std::string& uid) {
    static const auto specs = makeSpecs();
    static const std::vector<ParamSpec> none;
    auto it = specs.find(uid);
    return it == specs.end() ? none : it->second;
}

double paramValue(const PluginInstance& p, const ParamSpec& s) {
    double v = s.def;
    if (p.params.isObject() && p.params.contains(s.id)) {
        const Json& j = p.params.at(s.id);
        if (j.isBool()) v = j.asBool() ? 1 : 0;
        else if (j.isNumber()) v = j.asNumber();
    }
    return std::clamp(v, s.min, s.max);
}

bool setParamValue(PluginInstance& p, const std::string& id, double value) {
    for (const auto& s : builtinParamSpecs(p.uid)) {
        if (s.id != id) continue;
        double v = std::clamp(value, s.min, s.max);
        if (!p.params.isObject()) p.params = Json::object();
        if (s.toggle) p.params[id] = v >= 0.5;
        else if (!s.choices.empty()) p.params[id] = static_cast<int64_t>(std::lround(v));
        else p.params[id] = v;
        return true;
    }
    return false;
}

void resetParams(PluginInstance& p) {
    for (const auto& s : builtinParamSpecs(p.uid))
        if (p.params.isObject() && p.params.contains(s.id)) p.params.erase(s.id);
}

std::string formatParam(const ParamSpec& s, double v) {
    if (s.toggle) return v >= 0.5 ? "On" : "Off";
    if (!s.choices.empty()) return s.choices[static_cast<size_t>(std::clamp<long>(std::lround(v), 0, static_cast<long>(s.choices.size()) - 1))];
    char buf[48];
    if (s.unit == "%") std::snprintf(buf, sizeof buf, "%.0f %%", v * 100.0);
    else if (s.unit == "Hz" && v >= 1000) std::snprintf(buf, sizeof buf, "%.1f kHz", v / 1000.0);
    else if ((s.id == "hpHz" || s.id == "lpHz") && v <= 0) std::snprintf(buf, sizeof buf, "Off");
    else if (s.unit == "dB") std::snprintf(buf, sizeof buf, "%.1f dB", v);
    else if (s.unit == ":1") std::snprintf(buf, sizeof buf, "%.1f:1", v);
    else if (s.unit == "s") std::snprintf(buf, sizeof buf, v < 1 ? "%.0f ms" : "%.2f s", v < 1 ? v * 1000 : v);
    else if (s.unit == "ms" && v < 10) std::snprintf(buf, sizeof buf, "%.1f ms", v);
    else if (s.max - s.min > 20 || s.unit == "Hz" || s.unit == "ms") std::snprintf(buf, sizeof buf, "%.0f %s", v, s.unit.c_str());
    else std::snprintf(buf, sizeof buf, "%.2f %s", v, s.unit.c_str());
    std::string out = buf;
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

}  // namespace ynot
