// The mixer: one channel strip per track plus the master. Faders, pan, mute and solo change
// the sound immediately (Session's live mix path); meters show post-fader peak levels.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <vector>

#include "Session.h"
#include "Theme.h"

namespace ynotapp {

class MixerView : public juce::Component, private juce::Timer {
public:
    MixerView(Session& session, const Theme& theme);
    ~MixerView() override;

    void refresh();  // tracks or their settings changed
    std::function<void()> onOpenAssistant;  // master FX menu > Mix Assistant
    void resized() override;
    void paint(juce::Graphics& g) override;

    // Meter scale shared by strips (and tests): -60 dB..+6 dB mapped to 0..1.
    static float meterPosition(float linearPeak);

    class Meter;
    class Strip;

private:
    friend class ChannelStrip;
    void timerCallback() override;

    Session& session_;
    const Theme& theme_;
    juce::Viewport viewport_;
    // Arrows to page through the channels (always there, whatever fits).
    juce::ArrowButton left_{"Scroll left", 0.5f, juce::Colour(0xffb8b8c8)}, right_{"Scroll right", 0.0f, juce::Colour(0xffb8b8c8)};
    juce::Component content_;
    std::vector<std::unique_ptr<Strip>> strips_;
    std::unique_ptr<Strip> master_;
};

// One channel strip on its own, exactly like the mixer's (the Inspector shows two side by side:
// the selected track and where it goes). trackId "" = Stereo Out.
class ChannelStrip : public juce::Component, private juce::Timer {
public:
    ChannelStrip(Session& session, const Theme& theme);
    ~ChannelStrip() override;
    void setTrack(const std::string& trackId);  // also refreshes
    const std::string& trackId() const { return id_; }
    bool hasStrip() const { return strip_ != nullptr; }
    void update();
    // A send's name was clicked: the Inspector shows that aux in its second strip.
    std::function<void(const std::string& busId)> onSendClicked;
    std::function<void()> onOpenAssistant;
    void resized() override;

private:
    void timerCallback() override;
    Session& session_;
    const Theme& theme_;
    std::string id_ = "\x01";  // nothing yet
    std::unique_ptr<MixerView::Strip> strip_;
};

}  // namespace ynotapp
