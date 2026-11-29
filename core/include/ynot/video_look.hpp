// Looks for the music video maker: colour grading and camera emulation applied to every
// frame, with presets in the styles of today's music videos across genres. All original
// maths (no third-party LUTs or brand looks).
//
// Grading, in order: exposure -> white balance (warmth/tint) -> filmic tone curve (contrast,
// soft highlight roll-off) -> split toning (shadow / highlight colours) -> saturation ->
// fade (lifted blacks). Then the lens and film: halation (red glow around highlights), bloom,
// chromatic fringing toward the edges, vignette, film grain (luma-weighted, changes every
// frame), letterbox bars. Camera: slow push-in, handheld drift, zoom punch and flash on beats.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "ynot/visualizer.hpp"

namespace ynot {

struct Rgb {
    float r = 0, g = 0, b = 0;
};

struct VideoLook {
    std::string id, name, genres, description;
    // Grade
    float exposure = 0;      // stops
    float warmth = 0;        // -1 cool .. +1 warm
    float tint = 0;          // -1 green .. +1 magenta
    float contrast = 1;      // tone-curve strength (1 = neutral filmic)
    float saturation = 1;
    float fade = 0;          // lifted blacks 0..0.2
    Rgb shadows{}, highlights{};  // split-tone colours (added, small values)
    // Lens and film
    float bloom = 0, halation = 0, chroma = 0, vignette = 0, grain = 0;
    float letterbox = 0;     // target aspect for bars (2.39 for widescreen), 0 = none
    float lightLeak = 0;     // warm leaks drifting across, 0..1
    // Camera
    float push = 0.06f;      // zoom added over a shot (slow push-in)
    float shake = 0;         // handheld drift amount
    float beatZoom = 0;      // zoom punch on beats
    float beatFlash = 0;     // exposure flash on beats
    int barsPerCut = 4;      // new shot every N bars (with photos)
};

const std::vector<VideoLook>& videoLooks();
const VideoLook* findVideoLook(const std::string& id);

// Where the virtual camera is for a frame: zoom (1 = framing), offset as a fraction of the
// frame, rotation in radians. Smooth (no jitter), and reproducible for a given frame.
struct CameraState {
    float zoom = 1, x = 0, y = 0, rotation = 0;
    int shot = 0;          // which shot (photo) is on screen
    float shotProgress = 0;  // 0..1 through the shot
};
CameraState cameraAt(const VideoLook& look, const VisualAnalysis& a, int frame, double barSeconds, int shots);
// Just the handheld part (x, y, rotation) at time t, and the beat punch (added zoom) for a frame.
CameraState handheld(const VideoLook& look, double t);
float beatPunch(const VideoLook& look, const VisualAnalysis& a, int frame);

// Applies the look to an opaque 32-bit frame (0xAARRGGBB words, rows `stride` bytes apart),
// in place. `frame` seeds the grain; `f` drives beat flashes. Uses `threads` worker threads.
class FrameGrader {
public:
    FrameGrader(const VideoLook& look, int width, int height);
    void apply(uint8_t* pixels, int stride, int frame, const VisualFrame& f, int threads = 0);

private:
    VideoLook look_;
    int w_, h_;
    float lut_[3][1024];             // per-channel tone curve on linear-ish input 0..1
    std::vector<float> vignetteX_, vignetteY_;  // squared distance from the centre, per column / row
    std::vector<float> grainTile_;   // 256x256 noise
    std::vector<float> glow_[3];     // quarter-res blurred highlights (bloom/halation)
    int gw_ = 0, gh_ = 0;
};

}  // namespace ynot
