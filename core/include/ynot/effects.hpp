// Built-in time effects for effects returns (buses): Ynot Reverb and Ynot Delay.
// Original Ynot implementations; identical on every platform.
#pragma once

#include <memory>

#include "ynot/engine.hpp"

namespace ynot {

inline constexpr const char* kBuiltinReverb = "ynot.fx.reverb";
inline constexpr const char* kBuiltinDelay = "ynot.fx.delay";
inline constexpr const char* kBuiltinEq = "ynot.fx.eq";
inline constexpr const char* kBuiltinCompressor = "ynot.fx.compressor";
inline constexpr const char* kBuiltinLimiter = "ynot.fx.limiter";

// Reverb params: size 0..1 (room to hall), damping 0..1 (bright..dark), predelayMs 0..200,
// width 0..1, mix 0..1 (1 = wet only, for a return bus).
std::unique_ptr<PluginProcessor> makeReverb(const Json& params, double sampleRate);
// Delay params: timeMs 1..2000, feedback 0..0.95, tone 0..1 (dark..bright repeats),
// pingPong (bool), mix 0..1.
std::unique_ptr<PluginProcessor> makeDelay(const Json& params, double sampleRate);

// EQ params (0 dB / 0 Hz = band off): hpHz (high-pass, 12 dB/oct), lowShelfHz + lowShelfDb,
// peak1Hz + peak1Db + peak1Q, peak2Hz + peak2Db + peak2Q, highShelfHz + highShelfDb,
// lpHz (low-pass, 12 dB/oct).
std::unique_ptr<PluginProcessor> makeEq(const Json& params, double sampleRate);
// Compressor params: thresholdDb, ratio (1..20), attackMs, releaseMs, kneeDb, makeupDb, mix (0..1).
// Stereo-linked.
std::unique_ptr<PluginProcessor> makeCompressor(const Json& params, double sampleRate);
// Limiter params: inputDb (drive), ceilingDb (e.g. -1), releaseMs. Look-ahead (1.5 ms,
// reported as latency) so peaks never pass the ceiling; 4x oversampled peak detection keeps
// inter-sample peaks under it too.
std::unique_ptr<PluginProcessor> makeLimiter(const Json& params, double sampleRate);

}  // namespace ynot
