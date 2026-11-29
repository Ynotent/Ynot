// What each built-in plugin's controls are: name, range, default and unit. The plugin window
// draws its knobs from this, automation menus list it, and tests check that every value a
// built-in reads is described here.
#pragma once

#include <string>
#include <vector>

#include "ynot/model.hpp"

namespace ynot {

struct ParamSpec {
    std::string id;     // key in PluginInstance::params
    std::string label;  // shown under the knob
    double min = 0, max = 1, def = 0;
    std::string unit;                  // "dB", "Hz", "ms", "%", "" ...
    std::vector<std::string> choices;  // non-empty: a menu (value = index)
    bool logScale = false;             // frequencies and times feel right on a log knob
    bool toggle = false;               // on/off button
    std::string group;                 // section heading in the window ("Low", "Envelope"...)
};

// Empty for plugins without editable controls (or unknown ids).
const std::vector<ParamSpec>& builtinParamSpecs(const std::string& uid);
// The plugin's current value for a control (its saved value, else the default), clamped.
double paramValue(const PluginInstance& p, const ParamSpec& s);
// Sets one control (clamped to its range; menus and toggles rounded). Returns false if unknown.
bool setParamValue(PluginInstance& p, const std::string& id, double value);
// All controls back to their defaults.
void resetParams(PluginInstance& p);
// "120 Hz", "-6.0 dB", "35 %", "Tube"...
std::string formatParam(const ParamSpec& s, double v);

}  // namespace ynot
