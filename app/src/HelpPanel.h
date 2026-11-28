// Help: a getting-started guide, the keyboard shortcuts, and About Ynot.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

#include "Theme.h"

namespace ynotapp {

struct HelpPanel {
    static void showGettingStarted(const Theme& theme);
    static void showShortcuts(const Theme& theme);
    static void showAbout(const Theme& theme);
    // First launch on this computer: the guide opens once.
    static void showWelcomeIfFirstRun(const Theme& theme);
    static juce::Component* makeGuideForTesting(const Theme& theme);
    static std::function<void()> onFirstRun;  // the main window shows its tutorial
};

}  // namespace ynotapp
