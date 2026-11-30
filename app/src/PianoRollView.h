// Piano Roll: the MIDI note editor (like Logic's). Open by double-clicking a MIDI region or
// pressing P with one selected.
//
//   Pointer: click to select (Shift adds), drag to move (Option/Alt-drag copies), drag a
//            note's ends to resize, drag on empty space to select with a box, double-click
//            empty space to add a note.
//   Pencil:  click to add a note (drag right to set its length); notes still move and resize.
//   Eraser:  click notes to delete them.
//   Velocity lane at the bottom: drag a bar (or a selected one, for all selected).
//   Keys: arrows / Option+arrows move by a semitone (Shift: octave) or by the grid;
//         Q quantize; Cmd+A/C/X/V/D; Delete; Esc deselects.
// Original Ynot design.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <set>

#include "ScoreView.h"
#include "Session.h"
#include "Theme.h"

namespace ynotapp {

class PianoRollView : public juce::Component, private juce::Timer {
public:
    PianoRollView(Session& session, const Theme& theme);
    ~PianoRollView() override;

    void open(const std::string& trackId, const std::string& clipId);
    void refresh();
    bool hasClip() const;
    const std::string& trackId() const { return trackId_; }

    enum class Tool { Pointer, Pencil, Eraser };
    void setTool(Tool t);
    Tool tool() const { return tool_; }

    void resized() override;
    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override;
    bool keyPressed(const juce::KeyPress& key) override;
    void visibilityChanged() override;
    // Score mode (N): the same region in standard notation.
    void setScoreMode(bool on);
    bool scoreMode() const { return scoreMode_; }

private:
    const ynot::MidiClip* clip() const;
    int64_t grid() const;
    int64_t snap(int64_t tick) const;
    float tickToX(int64_t tick) const;
    int64_t xToTick(float x) const;
    float pitchToY(int pitch) const;
    int yToPitch(float y) const;
    int noteAt(juce::Point<float> p, bool& nearEnd, bool& nearStart) const;
    juce::Rectangle<float> noteRect(const ynot::MidiNote& n) const;
    void timerCallback() override;
    void edit(const std::function<std::vector<int>(ynot::Project&)>& fn, bool undo = true);
    void audition(int pitch, int velocity = 100);

    Session& session_;
    const Theme& theme_;
    std::string trackId_, clipId_;
    Tool tool_ = Tool::Pointer;
    std::set<int> selection_;
    std::vector<ynot::MidiNote> clipboard_;
    juce::Label title_;
    juce::TextButton pointer_{"Pointer"}, pencil_{"Pencil"}, eraser_{"Eraser"}, quantize_{"Q  Quantize"}, legato_{"Legato"};
    juce::ComboBox snap_;
    juce::TextButton scoreButton_{"Score"};
    // Page arrows: earlier / later bars, higher / lower notes (always there).
    juce::ArrowButton left_{"Earlier", 0.5f, juce::Colour(0xffb8b8c8)}, right_{"Later", 0.0f, juce::Colour(0xffb8b8c8)},
        up_{"Higher notes", 0.75f, juce::Colour(0xffb8b8c8)}, down_{"Lower notes", 0.25f, juce::Colour(0xffb8b8c8)};
public:
    double scrollTickForTesting() const { return scrollTick_; }
    void pageForTesting(int dir) { auto& b = dir > 0 ? right_ : left_; if (b.onClick) b.onClick(); }
private:
    ScoreView score_;
    bool scoreMode_ = false;
    juce::Rectangle<int> keysArea_, gridArea_, velArea_;
    double pixelsPerBeat_ = 60;
    double scrollTick_ = 0;
    float rowHeight_ = 12.f;
    double topPitch_ = 84;  // pitch at the top of the grid (scrolls)
    int64_t newLength_ = 0; // length of the last note drawn or touched
    // Dragging (previewed, committed on release as one undo step).
    enum class Drag { None, Move, ResizeEnd, ResizeStart, Box, Draw, Velocity, Erase };
    Drag drag_ = Drag::None;
    juce::Point<float> dragStart_, dragNow_;
    int dragNote_ = -1;
    bool copyDrag_ = false;
    int64_t drawTick_ = 0;
    int drawPitch_ = 60;
    int lastAudition_ = -1;
    int playX_ = -1;
};

}  // namespace ynotapp
