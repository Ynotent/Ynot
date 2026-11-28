// "Collaborate" window: start a live session or join one, on this network or anywhere.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "CollabSession.h"
#include "Session.h"
#include "Theme.h"

namespace ynotapp {

class CollabPanel : public juce::Component, private juce::Timer {
public:
    CollabPanel(Session& session, CollabSession& collab, const Theme& theme);
    ~CollabPanel() override;
    void resized() override;
    void paint(juce::Graphics& g) override;
    static void show(Session& session, CollabSession& collab, const Theme& theme);

    // Settings kept on this computer.
    static juce::String savedName();
    static juce::String savedRelay();
    static juce::File sharedSongsFolder();

private:
    void timerCallback() override;
    void refresh();
    void save();
    juce::String myAddresses() const;

    Session& session_;
    CollabSession& collab_;
    const Theme& theme_;
    juce::Label nameLabel_{{}, "Your name"}, relayLabel_{{}, "Relay (optional)"}, status_, info_, joinHeader_{{}, "Join someone"},
        startHeader_{{}, "Invite someone"};
    juce::TextEditor name_, relay_, address_, code_;
    juce::TextButton start_{"Start live session"}, startCode_{"Start with a code (relay)"}, joinAddress_{"Join"},
        joinCode_{"Join with code"}, leave_{"Leave session"}, close_{"Close"};
    juce::OwnedArray<juce::TextButton> found_;
    std::vector<CollabSession::Found> foundList_;
};

}  // namespace ynotapp
