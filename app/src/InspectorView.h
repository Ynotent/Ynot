// Track inspector (left of the tracks on larger screens), laid out like a pro DAW's: the
// selected track's name and input on top, then two channel strips side by side. The left
// one is the selected track (instrument, effect slots, sends, output, pan, fader, meter). The
// right one is where it goes: the aux of the send you last clicked, else its group bus, else
// Stereo Out. Click an effect slot (or double-click it) to open the plugin's window; adding
// an effect opens its window straight away.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "ArrangeView.h"
#include "MixerView.h"
#include "Session.h"
#include "Theme.h"

namespace ynotapp {

class InspectorView : public juce::Component {
public:
    InspectorView(Session& session, ArrangeView& arrange, const Theme& theme);
    void refresh();  // track or project changed
    void resized() override;
    void paint(juce::Graphics& g) override;
    std::function<void()> onOpenAssistant;

    // Tests.
    const std::string& trackStripId() const { return trackStrip_.trackId(); }
    const std::string& destinationStripId() const { return destStrip_.trackId(); }
    void showSendForTesting(const std::string& busId) { shownSend_ = busId, refresh(); }

private:
    const ynot::Track* track() const;
    std::string destination() const;

    Session& session_;
    ArrangeView& arrange_;
    const Theme& theme_;
    std::string trackId_, shownSend_;
    juce::Label name_, kind_;
    juce::TextButton input_, arm_{"R"};
    ChannelStrip trackStrip_, destStrip_;
    bool updating_ = false;
};

}  // namespace ynotapp
