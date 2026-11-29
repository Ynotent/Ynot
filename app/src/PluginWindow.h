// Plugin windows. Third-party plugins show their own interface; Ynot's built-in and factory
// plugins get a window of knobs, menus and switches drawn from their control list
// (ynot/plugin_params.hpp). The window can be resized, and Expand makes it bigger for fine
// adjustment. Every change can be undone (one step per knob move).
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <string>

#include "Session.h"
#include "Theme.h"

namespace ynotapp {

// Opens (or brings forward) the window for a plugin in the song (a track's instrument or
// insert, or a master effect). Returns false if it has no window to show.
bool openPluginWindow(Session& session, const Theme& theme, const std::string& pluginInstanceId);
// Same, once the current edit has been applied (use right after adding a plugin).
void openPluginWindowSoon(Session& session, const Theme& theme, const std::string& pluginInstanceId);
// How many built-in plugin windows are open (tests).
int openBuiltinPluginWindows();
// "Channels" for any plugin in the song: Stereo, Mono, Mono -> Stereo (like a pro DAW's plugin formats).
juce::PopupMenu pluginChannelsMenu(Session& session, const std::string& pluginInstanceId);
void closeAllPluginWindows();

// The built-in plugin panel (public for tests and screenshots).
class BuiltinPluginPanel : public juce::Component, private juce::Timer {
public:
    BuiltinPluginPanel(Session& session, const Theme& theme, std::string pluginId);
    ~BuiltinPluginPanel() override;
    void resized() override;
    void paint(juce::Graphics& g) override;
    bool expanded() const { return expanded_; }
    void setExpanded(bool on);
    juce::Point<int> preferredSize() const;
    // Tests: turn a control as if the knob were dragged.
    void setControlForTesting(const std::string& id, double value);
    std::function<void()> onGone;  // the plugin was removed from the song

private:
    struct Control;
    void timerCallback() override;
    void sync();  // controls follow the song (undo, automation of the saved value...)
    void apply(const std::string& id, double v, bool undoStep);

    Session& session_;
    const Theme& theme_;
    std::string pid_;
    juce::Label title_, subtitle_;
    juce::TextButton bypass_{"Bypass"}, reset_{"Reset"}, expand_{"Expand"};
    std::vector<std::unique_ptr<Control>> controls_;
    std::vector<std::pair<int, juce::String>> groupStarts_;  // control index -> heading
    std::vector<juce::Rectangle<int>> headingRects_;
    bool expanded_ = false;
};

}  // namespace ynotapp
