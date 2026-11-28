// Ynot Mix Assistant window: listens to the song, lists suggestions (tick the ones you want,
// apply them as one undo step), and masters the song to a loudness target.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "Session.h"
#include "Theme.h"

namespace ynotapp {

class MixAssistantPanel : public juce::Component, private juce::ListBoxModel {
public:
    MixAssistantPanel(Session& session, const Theme& theme);
    void resized() override;
    void paint(juce::Graphics& g) override;
    static void show(Session& session, const Theme& theme);

    // For tests and screenshots: show a ready-made plan / mastering result.
    void setPlan(ynot::MixPlan plan);
    void setMasterResult(const ynot::MasterResult& r);

private:
    int getNumRows() override;
    void paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool selected) override;
    void listBoxItemClicked(int row, const juce::MouseEvent&) override;
    void listen();
    void master();

    Session& session_;
    const Theme& theme_;
    ynot::MixPlan plan_;
    std::vector<bool> ticked_;
    juce::ComboBox style_, target_;
    juce::TextButton listen_{"Listen to my mix"}, apply_{"Apply selected"}, all_{"All"}, none_{"None"},
        master_{"Master it"}, unmaster_{"Remove mastering"}, close_{"Close"};
    juce::ListBox list_;
    juce::Label status_, masterStatus_, mixHeader_{{}, "Mix"}, masterHeader_{{}, "Master"};
    bool busy_ = false;
};

}  // namespace ynotapp
