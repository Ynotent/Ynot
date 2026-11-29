// New Song chooser (a pro DAW's project chooser): pick a template (Empty Project, Basic,
// Beat Making, Songwriter, Band Recording, Voice), then add as many audio and software
// instrument tracks as you like, with the instrument for them. The same window in "New
// Tracks" mode adds tracks to the open song (Option+Cmd+N).
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

#include "Theme.h"

namespace ynotapp {

struct NewSongChoice {
    std::string templateId = "empty";  // ignored in New Tracks mode
    int audioTracks = 0, instrumentTracks = 0;
    std::string instrumentUid;
    double tempoBpm = 0;  // 0 = the template's
};

class NewSongPanel : public juce::Component {
public:
    NewSongPanel(const Theme& theme, bool newSong, std::function<void(const NewSongChoice&)> onCreate);
    static void show(const Theme& theme, bool newSong, std::function<void(const NewSongChoice&)> onCreate);
    void resized() override;
    void paint(juce::Graphics& g) override;
    NewSongChoice choice() const;

private:
    void selectTemplate(int index);
    const Theme& theme_;
    bool newSong_;
    std::function<void(const NewSongChoice&)> onCreate_;
    juce::Label heading_, description_, addHeading_, audioLabel_{{}, "Audio tracks"}, instLabel_{{}, "Software instrument tracks"},
        instrumentLabel_{{}, "Instrument"}, tempoLabel_{{}, "Tempo (BPM)"};
    juce::OwnedArray<juce::TextButton> templates_;
    juce::Slider audio_, inst_;
    juce::ComboBox instrument_;
    juce::TextEditor tempo_;
    juce::TextButton create_, cancel_{"Cancel"};
    int selected_ = 0;
    std::vector<std::string> instrumentUids_;
};

}  // namespace ynotapp
