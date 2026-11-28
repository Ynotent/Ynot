// Built-in time effects for effects returns (buses): Ynot Reverb and Ynot Delay.
// Original Ynot implementations; identical on every platform.
#pragma once

#include <memory>

#include "ynot/engine.hpp"

namespace ynot {

inline constexpr const char* kBuiltinReverb = "ynot.fx.reverb";
inline constexpr const char* kBuiltinDelay = "ynot.fx.delay";

// Reverb params: size 0..1 (room to hall), damping 0..1 (bright..dark), predelayMs 0..200,
// width 0..1, mix 0..1 (1 = wet only, for a return bus).
std::unique_ptr<PluginProcessor> makeReverb(const Json& params, double sampleRate);
// Delay params: timeMs 1..2000, feedback 0..0.95, tone 0..1 (dark..bright repeats),
// pingPong (bool), mix 0..1.
std::unique_ptr<PluginProcessor> makeDelay(const Json& params, double sampleRate);

}  // namespace ynot
