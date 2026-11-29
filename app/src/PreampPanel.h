// Input Pre: a studio mic preamp on each interface input (gain, -20 dB pad, polarity, low cut,
// sheen, drive, presets, meter with a clip light). It sits before monitoring and recording.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "Session.h"
#include "Theme.h"

namespace ynotapp {

class PreampPanel : public juce::Component, private juce::Timer {
public:
    PreampPanel(Session& session, const Theme& theme, int input);
    ~PreampPanel() override;
    static void show(Session& session, const Theme& theme, int input);

    void resized() override;
    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;  // click the meter: clear the clip light
    int input() const { return input_; }

private:
    void timerCallback() override;
    void load();   // settings -> controls
    void apply();  // controls -> settings
    Session& session_;
    const Theme& theme_;
    int input_ = 0;
    bool loading_ = false;
    juce::ComboBox inputBox_, presetBox_, lowCut_;
    juce::ToggleButton on_{"Preamp on"}, pad_{"-20 dB pad"}, invert_{juce::String(juce::CharPointer_UTF8("\xc3\x98 Polarity"))};
    juce::Slider gain_, sheen_, drive_;
    juce::Label gainLabel_, sheenLabel_, driveLabel_, lowCutLabel_, hint_;
    juce::Rectangle<int> meter_;
    float level_ = 0.f;
    int clipHold_ = 0;
};

}  // namespace ynotapp
