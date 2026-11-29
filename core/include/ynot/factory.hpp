// Ynot's factory plugins: effects and instruments that come with the app, like a DAW's own
// set. Original Ynot DSP, identical on every platform, no installs. (Reverb, delay, EQ,
// compressor, limiter, pitch correction, sampler, drums and the basic synth live in their own
// files; this adds the rest of a studio's everyday kit.)
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "ynot/engine.hpp"

namespace ynot {

// ---- effects (params in brackets)
inline constexpr const char* kBuiltinChorus = "ynot.fx.chorus";        // rate Hz, depth 0..1, mix 0..1
inline constexpr const char* kBuiltinFlanger = "ynot.fx.flanger";      // rate Hz, depth 0..1, feedback -0.9..0.9, mix
inline constexpr const char* kBuiltinPhaser = "ynot.fx.phaser";        // rate Hz, depth 0..1, feedback 0..0.9, stages 4|8, mix
inline constexpr const char* kBuiltinTremolo = "ynot.fx.tremolo";      // rate Hz, depth 0..1, pan 0..1 (0 tremolo, 1 auto-pan)
inline constexpr const char* kBuiltinDistortion = "ynot.fx.drive";     // drive 0..1, mode 0 tape|1 tube|2 fuzz, tone 0..1, mix, outputDb
inline constexpr const char* kBuiltinBitcrusher = "ynot.fx.bitcrush";  // bits 1..16, downsample 1..32, mix
inline constexpr const char* kBuiltinGate = "ynot.fx.gate";            // thresholdDb, attackMs, holdMs, releaseMs, rangeDb
inline constexpr const char* kBuiltinDeEsser = "ynot.fx.deesser";      // frequencyHz, thresholdDb, rangeDb
inline constexpr const char* kBuiltinWidth = "ynot.fx.width";          // width 0..2 (0 mono, 1 as is), monoBassHz 0..300
inline constexpr const char* kBuiltinAutoFilter = "ynot.fx.autofilter";// cutoffHz, resonance 0..1, type 0 lp|1 bp|2 hp, lfoRate Hz, lfoDepth 0..1, envDepth 0..1, mix
inline constexpr const char* kBuiltinPitchShift = "ynot.fx.pitchshift";  // semitones -24..24, cents -50..50, mix 0..1
inline constexpr const char* kBuiltinTapeEcho = "ynot.fx.tapeecho";      // timeMs, feedback 0..0.95, wow 0..1, tone 0..1, drive 0..1, mix
inline constexpr const char* kBuiltinTransient = "ynot.fx.transient";    // attack -1..1, sustain -1..1, outputDb
inline constexpr const char* kBuiltinRoom = "ynot.fx.room";              // size 0..1, decay 0..1, tone 0..1, mix 0..1
inline constexpr const char* kBuiltinTiltEq = "ynot.fx.tilteq";          // tiltDb -12..12 (+ = brighter), lowCutHz 0..300, outputDb
inline constexpr const char* kBuiltinUtility = "ynot.fx.utility";        // gainDb, pan -1..1, mono 0|1, swap 0|1, invertL/invertR 0|1

// ---- instruments
inline constexpr const char* kBuiltinKeys = "ynot.inst.keys";    // electric piano: tone 0..1, decay 0..1, tremolo 0..1, level
inline constexpr const char* kBuiltinOrgan = "ynot.inst.organ";  // drawbars "d1".."d9" 0..1, percussion 0..1, vibrato 0..1, level
inline constexpr const char* kBuiltinBass = "ynot.inst.bass";    // wave 0 saw|1 square, sub 0..1, cutoff 0..1, envAmount 0..1, decay 0..1, glide 0..1, level
inline constexpr const char* kBuiltinPad = "ynot.inst.pad";      // detune 0..1, brightness 0..1, attack 0..1, release 0..1, level
inline constexpr const char* kBuiltinPluck = "ynot.inst.pluck";  // brightness 0..1, decay 0..1, level
inline constexpr const char* kBuiltinPiano = "ynot.inst.piano";      // tone 0..1, decay 0..1, width 0..1, level
inline constexpr const char* kBuiltinMallets = "ynot.inst.mallets";  // type 0 marimba|1 vibraphone|2 bells|3 kalimba, decay 0..1, level
inline constexpr const char* kBuiltinBrass = "ynot.inst.brass";      // brightness 0..1, attack 0..1, level
inline constexpr const char* kBuiltinLead = "ynot.inst.lead";        // wave 0 saw|1 square, detune 0..1, cutoff 0..1, resonance 0..1, glide 0..1, level

struct FactoryPlugin {
    const char* uid;
    const char* name;      // "Ynot Chorus"
    const char* category;  // "Modulation", "Distortion", "Dynamics", "Filter", "Imaging"; instruments: "Keyboards"...
    bool instrument;
    const char* description;
};
const std::vector<FactoryPlugin>& factoryPlugins();  // just the ones in this file
std::unique_ptr<PluginProcessor> makeFactoryPlugin(const std::string& uid, const Json& params, double sampleRate);

}  // namespace ynot
