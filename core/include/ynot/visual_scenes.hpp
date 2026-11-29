// Visualizer scenes and templates (Visualizer Studio, the Mood light): full-frame generative
// 3D visuals with neon glow (particles on field lines, silk ribbons, a tunnel, hyperspace, a
// halo of bars, a neon horizon) driven by the music. Everything is made on this device by Ynot's own code: no stock footage, no third-party
// imagery, no watermark, so a video you export is yours to use commercially.
//
// The "sync" turns the music's features into motion: how fast things flow, when they pulse,
// when the colours move. It's computed frame by frame from the start, so an export is the same
// every time and frames can be drawn in any order.
#pragma once

#include <array>
#include <string>
#include <vector>

#include "ynot/visualizer.hpp"

namespace ynot {

enum class VisualScene { Particles, Ribbons, Tunnel, Hyperspace, Halo, Horizon };
inline constexpr int kVisualSceneCount = 6;
const char* visualSceneName(VisualScene s);

enum class VisualSync {
    Beat,    // a hit on every beat; motion steady between
    Bass,    // swells with the low end (kick and bass)
    Energy,  // flows faster when the music is louder, calmer when it's quiet
    Bars,    // colours turn and the scene accents on every bar
};
inline constexpr int kVisualSyncCount = 4;
const char* visualSyncName(VisualSync s);

struct SceneDrive {
    double phase = 0;   // flow position: advances with time, faster with energy
    float pulse = 0;    // 0..1: the hit (beat or bar), decays
    float swell = 0;    // 0..1: slow envelope (bass or energy)
    float hue = 0;      // 0..1: colour rotation
    float speed = 1;    // current flow speed (for streaks)
};
// One step of `dt` seconds with this frame's features; `beatStart`/`barStart` mark the frame
// a beat/bar begins on.
SceneDrive stepDrive(const SceneDrive& prev, const VisualFrame& f, double dt, VisualSync sync, bool beatStart, bool barStart);
// Every frame of an analysed section (beats from the analysis; bars every `beatsPerBar` beats).
std::vector<SceneDrive> driveForSection(const VisualAnalysis& a, VisualSync sync, int beatsPerBar = 4);

// Ready-made looks: scene + colours + sync + the video grade.
struct VisualTemplate {
    std::string id, name, description;
    VisualScene scene;
    VisualSync sync;
    std::array<uint32_t, 3> colours;  // 0xRRGGBB
    std::string lookId;               // video_look (grade and camera emulation)
};
const std::vector<VisualTemplate>& visualTemplates();
const VisualTemplate* findVisualTemplate(const std::string& id);

// Live analysis (the Mood light): the newest `n` mono samples -> a frame, smoothed against the
// previous one; keeps a little history to find beats.
struct LiveVisualState {
    VisualFrame frame;
    double fluxAverage = 0;
    double sinceBeat = 1;
    std::vector<double> prevMag;
};
const VisualFrame& analyzeLive(LiveVisualState& state, const float* mono, int n, double sampleRate, double dt);

}  // namespace ynot
