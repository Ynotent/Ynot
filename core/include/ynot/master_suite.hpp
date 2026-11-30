// Ynot Master Suite: a mastering chain on the Stereo Out with five modules (EQ, multiband
// Dynamics, multiband Imager, Exciter, Maximizer), genre presets, level-matched compare, and a
// live link to its window (settings in, spectrum / meters out) so everything changes while the
// song plays, without rebuilding.
#pragma once

#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "ynot/engine.hpp"
#include "ynot/json.hpp"

namespace ynot {

inline constexpr const char* kBuiltinMasterSuite = "ynot.fx.mastersuite";

enum class SuiteModule { Eq = 0, Dynamics = 1, Imager = 2, Exciter = 3 };  // the Maximizer is always last

struct MasterSuiteSettings {
    std::array<int, 4> order{0, 1, 2, 3};  // processing order of the four modules before the Maximizer
    // EQ: low shelf, three bells, high shelf.
    bool eqOn = true;
    struct Band { double freq, gainDb, q; };
    std::array<Band, 5> eq{{{80, 0, 0.7}, {250, 0, 1.0}, {1500, 0, 1.0}, {5000, 0, 1.0}, {10000, 0, 0.7}}};
    // Dynamics: three bands split at xLow / xHigh.
    bool dynOn = true;
    double xLow = 120, xHigh = 2500;
    struct Comp { double thresholdDb, ratio, attackMs, releaseMs, makeupDb; };
    std::array<Comp, 3> dyn{{{-18, 2.0, 15, 140, 0}, {-18, 1.8, 10, 110, 0}, {-20, 1.8, 5, 80, 0}}};
    // Imager: stereo width per band (0 mono, 1 as is, 2 wide).
    bool imgOn = true;
    std::array<double, 3> width{0.8, 1.05, 1.2};
    // Exciter: harmonics on the top (drive, mix, from `exciterHz` up) plus low-mid warmth.
    bool excOn = false;
    double drive = 0.3, mix = 0.3, exciterHz = 3000, warmth = 0.0;
    // Maximizer: push into a look-ahead limiter with a ceiling.
    bool maxOn = true;
    double pushDb = 4, ceilingDb = -1, releaseMs = 80;
    double outputDb = 0;

    Json toJson() const;  // flat keys ("eq2Gain", "dyn1Ratio"...), stored as the plugin's params
    static MasterSuiteSettings fromJson(const Json& j);
    bool operator==(const MasterSuiteSettings& o) const { return toJson().dump() == o.toJson().dump(); }
};

struct MasterSuitePreset {
    std::string id, name, description;
    MasterSuiteSettings settings;
};
const std::vector<MasterSuitePreset>& masterSuitePresets();
const char* suiteModuleName(int module);  // "EQ", "Dynamics", "Imager", "Exciter"

// The EQ's response in dB at `hz` (for drawing the curve).
double masterSuiteEqResponseDb(const MasterSuiteSettings& s, double hz, double sampleRate);

// Live link between a running suite and its window, by plugin instance id.
struct MasterSuiteLive {
    // Settings: the window writes, the audio thread picks them up at the next block.
    void setSettings(const MasterSuiteSettings& s);
    bool takeSettings(MasterSuiteSettings& out);  // audio thread: true if new ones arrived
    std::atomic<bool> compare{false};             // level-matched before/after

    // Analysis: the last kRing samples before and after the suite, and meters.
    static constexpr int kRing = 8192;
    std::array<float, kRing> preL{}, preR{}, postL{}, postR{};
    std::atomic<uint32_t> written{0};
    std::atomic<float> grLow{0}, grMid{0}, grHigh{0}, grMax{0};  // dB (<= 0), most recent block
    std::atomic<float> inPeak{0}, outPeak{0};                     // linear, decaying
    std::atomic<float> lufsIn{-70}, lufsOut{-70};                 // momentary (400 ms) loudness
    std::atomic<float> correlation{1};
    std::atomic<int> active{0};  // processing right now (blocks seen recently)

private:
    std::mutex mutex_;
    MasterSuiteSettings pending_;
    bool fresh_ = false;
};
std::shared_ptr<MasterSuiteLive> masterSuiteLive(const std::string& pluginId);

std::unique_ptr<PluginProcessor> makeMasterSuite(const Json& params, const std::string& pluginId, double sampleRate);

}  // namespace ynot
