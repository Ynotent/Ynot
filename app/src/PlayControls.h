// Beside the on-screen keyboard: Octave -/+, Transpose -/+, pitch and mod wheels, and the
// switch between the piano keys and the Controller view (a picture of a 25-key controller
// with pads, knobs and wheels that lights up as you play your MIDI keyboard).
#pragma once

#include <juce_audio_utils/juce_audio_utils.h>

#include <functional>

#include "Session.h"
#include "Theme.h"

namespace ynotapp {

class PlayControls : public juce::Component, private juce::Timer {
public:
    PlayControls(Session& session, const Theme& theme);
    ~PlayControls() override;
    void resized() override;
    void paint(juce::Graphics& g) override;
    void octave(int delta);     // Z / X in musical typing
    void transpose(int delta);
    void setControllerView(bool on);
    bool controllerView() const { return controllerView_; }
    std::function<void(bool)> onViewChanged;

private:
    void timerCallback() override;
    void updateLabel();
    Session& session_;
    const Theme& theme_;
    juce::TextButton octDown_{"Oct -"}, octUp_{"Oct +"}, trDown_{"-"}, trUp_{"+"}, view_{"Controller"};
    juce::Label octLabel_, trLabel_;
    juce::Slider bend_, mod_;
    juce::Label bendLabel_{{}, "Pitch"}, modLabel_{{}, "Mod"};
    bool controllerView_ = false;
};

// A drawing of a 25-key MIDI controller: 12 pads, 8 knobs, pitch and mod wheels, 25 keys.
// Keys, pads, knobs and wheels light up and move with your controller; click keys or pads
// to play them.
class ControllerView : public juce::Component, private juce::Timer {
public:
    ControllerView(Session& session, const Theme& theme);
    ~ControllerView() override;
    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    int lowestKey() const { return base_; }

private:
    void timerCallback() override;
    int keyAt(juce::Point<float> p) const;
    int padAt(juce::Point<float> p) const;
    bool keyLit(int note) const;
    Session& session_;
    const Theme& theme_;
    int base_ = 48;  // C3: the 25 keys run C to C
    juce::Rectangle<float> keysArea_, padsArea_, knobsArea_, wheelsArea_, display_;
    int heldKey_ = -1, heldPad_ = -1;
    uint32_t lastTick_ = 0;
};

}  // namespace ynotapp
