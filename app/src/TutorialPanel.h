// "Your first song": a step-by-step tutorial. Each step explains one thing and has a
// "Do it for me" button that opens the right window or sets things up.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <vector>

#include "Theme.h"

namespace ynotapp {

class TutorialPanel : public juce::Component {
public:
    struct Step {
        juce::String title, text, actionLabel;
        std::function<void()> action;  // empty = nothing to do for this step
    };
    TutorialPanel(const Theme& theme, std::vector<Step> steps);
    void resized() override;
    void paint(juce::Graphics& g) override;
    static void show(const Theme& theme, std::vector<Step> steps);
    void goTo(int step);

private:
    const Theme& theme_;
    std::vector<Step> steps_;
    int index_ = 0;
    juce::TextButton back_{"Back"}, next_{"Next"}, doIt_, close_{"Close"};
};

}  // namespace ynotapp
