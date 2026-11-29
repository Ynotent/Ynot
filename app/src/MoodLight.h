// Mood light: colour and light that move with your music. On/off with the toolbar's Mood
// button; the ▾ next to it picks the motion (follow the beat, or steady), the colours, and
// where it shows: behind the tracks, or full screen on its own (Esc to leave).
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <optional>

#include "Session.h"
#include "ynot/mood_light.hpp"
#include "ynot/visual_scenes.hpp"

namespace ynotapp {

struct MoodSettings {
    bool on = false;
    ynot::MoodStyle style = ynot::MoodStyle::Chill;
    ynot::MoodMotion motion = ynot::MoodMotion::Beat;
    bool fullScreen = false;  // else behind the tracks
    int scene = 0;            // -1 = Glow (soft colour wash); else a visualizer scene (ynot::VisualScene)
    static MoodSettings load();
    void save() const;
};

// Paints a frame into `area`: a two-colour wash, three soft lights drifting around, and the
// beat flash. `strength` 0..1 (behind the tracks it's subtle; full screen it's 1).
void paintMood(juce::Graphics& g, juce::Rectangle<float> area, const ynot::MoodFrame& f, float strength);

// Computes a frame ~30 times a second from the song position and the music's level.
class MoodController : private juce::Timer {
public:
    explicit MoodController(Session& session);
    ~MoodController() override;
    MoodSettings settings;
    void apply();  // after changing settings: start/stop, open/close the full-screen view
    std::function<void(const std::optional<ynot::MoodFrame>&)> onBackgroundFrame;  // nullopt: off
    std::function<void()> onSettingsChanged;  // e.g. the full-screen view was closed with Esc
    std::function<void()> onTogglePlay;       // Space in the full-screen view
    std::function<void()> onOpenStudio;       // "Export a visualizer video..."
    juce::PopupMenu menu();                   // the ▾ menu
    const std::optional<ynot::MoodFrame>& frame() const { return frame_; }
    // Draws the current look (the glow, or the scene following the live music).
    void paint(juce::Graphics& g, juce::Rectangle<float> area, float strength) const;
    void tickForTesting() { timerCallback(); }
    bool fullScreenOpen() const { return window_ != nullptr; }

private:
    void timerCallback() override;
    void openWindow();
    void closeWindow();
    Session& session_;
    std::optional<ynot::MoodFrame> frame_;
    double level_ = 0;
    ynot::LiveVisualState live_;
    ynot::SceneDrive drive_;
    std::vector<float> samples_;
    int64_t lastBeat_ = -1;
    std::unique_ptr<juce::DocumentWindow> window_;
};

}  // namespace ynotapp
