// Draws frames of a music video edit (ynot::VideoEdit): storyline shots with their camera
// moves and colour correction, transitions, titles and overlays, the song's visualizer, then
// the Look's grade and camera emulation. Used by the editor's viewer (small, live) and by
// export (full size, every frame). Safe to use from a background thread.
#pragma once

#include <juce_graphics/juce_graphics.h>

#include <array>
#include <map>
#include <memory>

#include "ynot/video_edit.hpp"
#include "ynot/visual_scenes.hpp"
#include "ynot/visualizer.hpp"

namespace ynotapp {

class VideoRenderer {
public:
    // `mediaDir` holds the edit's photos (the song's video/ folder). `width`/`height` is the
    // output size (the viewer renders smaller with the same framing).
    ~VideoRenderer();
    VideoRenderer(const ynot::VideoEdit& edit, const ynot::VisualAnalysis& analysis, const juce::File& mediaDir,
                  double barSeconds, int width, int height);
    // Frame `frame` (at the edit's fps) into `out` (width x height ARGB).
    void render(int frame, juce::Image& out);
    juce::Image render(int frame);
    int width() const { return w_; }
    // Worker threads for the per-frame grade (0 = all cores). Export renders several frames
    // at once, so each renderer then uses one.
    void setThreads(int n) { threads_ = n; }
    int height() const { return h_; }

private:
    void drawClip(juce::Graphics& g, const ynot::VideoClip& c, double local, double t, int frame, float alpha,
                  float extraZoom);
    void drawPhoto(juce::Graphics& g, const ynot::VideoClip& c, double local, int frame, float extraZoom);
    void drawCover(juce::Graphics& g, const juce::Image& img, const ynot::VideoClip& c, double local, int frame,
                   float extraZoom);
    void drawMovie(juce::Graphics& g, const ynot::VideoClip& c, double local, double t, int frame, float extraZoom);
    void drawVisualizer(juce::Graphics& g, juce::Rectangle<float> area, int style, int frame, float alpha);
    void drawGradient(juce::Graphics& g, const ynot::VideoClip& c, int frame);
    void drawTitle(juce::Graphics& g, const ynot::VideoClip& c, double local, float alpha);
    void drawCaptions(juce::Graphics& g, double t);
    const juce::Image* photo(const std::string& name);
    const ynot::VisualFrame& vf(int frame) const;

    ynot::VideoEdit edit_;
    const ynot::VisualAnalysis& a_;
    juce::File mediaDir_;
    int w_, h_;
    ynot::VideoLook look_;
    ynot::VideoPalette pal_;
    ynot::FrameGrader grader_;
    std::map<std::string, juce::Image> photos_;
    std::map<std::string, std::unique_ptr<class MovieReader>> movies_;
    juce::Image movieFrame_;
    std::map<std::string, std::unique_ptr<ynot::ColorCorrector>> correctors_;
    juce::Image layer_;
    ynot::VisualFrame empty_;
    int threads_ = 0;
    std::vector<ynot::SceneDrive> drives_;  // scene motion per frame (the edit's visual sync)
    std::array<juce::Colour, 3> sceneColours_;
};

// Photo formats the browser accepts.
bool isVideoPhotoFile(const juce::File& f);
bool isVideoMediaFile(const juce::File& f);  // photo or video

}  // namespace ynotapp
