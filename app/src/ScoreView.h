// Score view: the MIDI region in standard notation (grand staff: treble and bass), drawn on
// paper like a pro DAW's score editor. Click a note to hear it; the playhead follows.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "Session.h"
#include "Theme.h"
#include "ynot/score.hpp"

namespace ynotapp {

class ScoreView : public juce::Component, private juce::Timer {
public:
    ScoreView(Session& session, const Theme& theme);
    ~ScoreView() override;
    void setClip(const std::string& trackId, const std::string& clipId);
    void refresh();
    void paint(juce::Graphics& g) override;
    void resized() override { layoutSystems(); }
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override;
    int barCount() const { return static_cast<int>(bars_.size()); }
    bool usesFlats() const { return flats_; }

private:
    void timerCallback() override;
    struct Placed {
        juce::Rectangle<float> head;
        int pitch;
    };
    void layoutSystems();
    float stepY(int step, bool treble, float systemTop) const;
    Session& session_;
    const Theme& theme_;
    std::string trackId_, clipId_;
    std::vector<ynot::ScoreBar> bars_;
    bool flats_ = false;
    struct System {
        int firstBar = 0, lastBar = 0;
        float top = 0;
        std::vector<float> barX, barW;
    };
    std::vector<System> systems_;
    std::vector<Placed> heads_;
    float scrollY_ = 0;
    int held_ = -1;
    int64_t lastTick_ = -1;
};

}  // namespace ynotapp
