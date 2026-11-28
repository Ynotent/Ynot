// The plugin selector shown by insert slots, the instrument slot and "Add effect": built-in
// effects by category (EQ, Dynamics, Reverb, Delay, Pitch, Filter, Utility), every installed
// plugin by category and by manufacturer, and the plugins used most recently.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

#include "JucePluginHost.h"
#include "ynot/model.hpp"

namespace ynotapp {

struct PluginSelectorOptions {
    bool instruments = false;          // instrument slot (else effects)
    bool offerNone = false;            // a "No Plug-in" item (the slot already holds one)
    std::function<void()> onNone;
};

// `onPick` receives a new plugin instance (fresh id) ready to insert.
juce::PopupMenu pluginSelectorMenu(JucePluginHost& host, const PluginSelectorOptions& opts,
                                   std::function<void(const ynot::PluginInstance&)> onPick);

// The category a plugin is listed under ("Reverb", "Dynamics"...), from its own category tags.
juce::String pluginCategory(const juce::PluginDescription& d);

}  // namespace ynotapp
