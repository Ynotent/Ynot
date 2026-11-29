#include "ynot/video_look.hpp"

#include <algorithm>
#include <cmath>
#include <random>
#include <thread>

namespace ynot {
namespace {

constexpr float kPi = 3.14159265358979f;

VideoLook make(std::string id, std::string name, std::string genres, std::string desc) {
    VideoLook l;
    l.id = std::move(id);
    l.name = std::move(name);
    l.genres = std::move(genres);
    l.description = std::move(desc);
    return l;
}

// Smooth value noise for camera drift (deterministic, no jitter).
float smoothNoise(float t, int seed) {
    auto h = [seed](int i) {
        uint32_t x = static_cast<uint32_t>(i) * 374761393u + static_cast<uint32_t>(seed) * 668265263u;
        x = (x ^ (x >> 13)) * 1274126177u;
        return static_cast<float>(x & 0xFFFF) / 32767.5f - 1.f;
    };
    const int i = static_cast<int>(std::floor(t));
    const float f = t - static_cast<float>(i);
    const float s = f * f * (3 - 2 * f);
    return h(i) + (h(i + 1) - h(i)) * s;
}

// Filmic tone curve: toe and shoulder (soft highlight roll-off), strength = contrast.
float filmic(float x, float contrast) {
    x = std::max(0.f, x);
    const float k = 0.6f + 0.8f * contrast;  // slope at mid grey
    const float s = x / (x + 0.18f * std::pow(0.18f / std::max(x, 1e-4f), k - 1.f));
    // Mix with a plain S around mid grey for punch, normalise so 1 stays near 1.
    const float shoulder = 1.f - std::exp(-2.2f * x);
    return std::clamp(0.55f * s + 0.45f * shoulder / (1.f - std::exp(-2.2f)), 0.f, 1.f);
}

inline float toLinear(float v) { return v * v; }   // cheap gamma 2.0 approximation
inline float toDisplay(float v) { return std::sqrt(std::max(0.f, v)); }

}  // namespace

const std::vector<VideoLook>& videoLooks() {
    static const std::vector<VideoLook> looks = [] {
        std::vector<VideoLook> v;
        {
            auto l = make("cinematic", "Cinematic", "Any genre, film scores, ballads",
                          "Teal shadows, warm skin and highlights, widescreen bars, fine grain, slow push-ins.");
            l.contrast = 1.15f; l.saturation = 1.05f; l.warmth = 0.1f;
            l.shadows = {-0.02f, 0.03f, 0.05f}; l.highlights = {0.05f, 0.02f, -0.03f};
            l.bloom = 0.25f; l.halation = 0.2f; l.vignette = 0.35f; l.grain = 0.18f; l.letterbox = 2.39f;
            l.push = 0.08f; l.shake = 0.15f; l.beatZoom = 0.01f; l.barsPerCut = 4;
            v.push_back(l);
        }
        {
            auto l = make("trap", "Night Drive", "Hip-hop, trap, drill",
                          "Deep blacks, cold shadows, hard contrast, flash and zoom punch on every hit.");
            l.exposure = -0.1f; l.contrast = 1.45f; l.saturation = 0.95f; l.warmth = -0.15f;
            l.shadows = {-0.02f, 0.0f, 0.05f}; l.highlights = {0.03f, 0.0f, 0.04f};
            l.bloom = 0.3f; l.chroma = 0.35f; l.vignette = 0.5f; l.grain = 0.12f;
            l.push = 0.04f; l.shake = 0.35f; l.beatZoom = 0.035f; l.beatFlash = 0.35f; l.barsPerCut = 2;
            v.push_back(l);
        }
        {
            auto l = make("rnb", "Velvet", "R&B, soul, neo-soul, slow jams",
                          "Warm and soft: glowing highlights, gentle halation, creamy colour, calm camera.");
            l.exposure = 0.05f; l.contrast = 0.9f; l.saturation = 0.95f; l.warmth = 0.35f; l.tint = 0.08f;
            l.shadows = {0.03f, 0.0f, 0.03f}; l.highlights = {0.06f, 0.03f, 0.0f}; l.fade = 0.04f;
            l.bloom = 0.45f; l.halation = 0.35f; l.vignette = 0.3f; l.grain = 0.1f;
            l.push = 0.07f; l.shake = 0.1f; l.beatZoom = 0.008f; l.barsPerCut = 4;
            v.push_back(l);
        }
        {
            auto l = make("pop", "Bright Pop", "Pop, K-pop, dance-pop",
                          "Clean, bright and colourful, crisp contrast, quick cuts and bounce on the beat.");
            l.exposure = 0.15f; l.contrast = 1.1f; l.saturation = 1.3f; l.warmth = 0.05f;
            l.highlights = {0.02f, 0.02f, 0.03f};
            l.bloom = 0.3f; l.vignette = 0.15f; l.grain = 0.04f;
            l.push = 0.06f; l.shake = 0.08f; l.beatZoom = 0.02f; l.beatFlash = 0.12f; l.barsPerCut = 2;
            v.push_back(l);
        }
        {
            auto l = make("rock", "Grit", "Rock, punk, metal, grunge",
                          "Desaturated and gritty: heavy grain, crushed contrast, handheld shake.");
            l.contrast = 1.35f; l.saturation = 0.7f; l.warmth = 0.05f;
            l.shadows = {0.0f, 0.02f, 0.01f}; l.highlights = {0.03f, 0.02f, 0.0f};
            l.vignette = 0.55f; l.grain = 0.45f; l.chroma = 0.2f;
            l.push = 0.05f; l.shake = 0.6f; l.beatZoom = 0.025f; l.beatFlash = 0.2f; l.barsPerCut = 2;
            v.push_back(l);
        }
        {
            auto l = make("lofi", "Faded Film", "Lo-fi, indie, bedroom pop, alternative",
                          "Old film stock: faded blacks, warm light leaks, soft focus glow, gentle weave.");
            l.contrast = 0.85f; l.saturation = 0.85f; l.warmth = 0.25f; l.fade = 0.12f;
            l.shadows = {0.02f, 0.03f, 0.04f}; l.highlights = {0.06f, 0.03f, -0.02f};
            l.bloom = 0.35f; l.halation = 0.3f; l.vignette = 0.45f; l.grain = 0.35f; l.lightLeak = 0.6f;
            l.push = 0.05f; l.shake = 0.25f; l.barsPerCut = 4;
            v.push_back(l);
        }
        {
            auto l = make("edm", "Neon Rave", "EDM, house, techno, dubstep",
                          "Neon colour, strobing flashes, RGB fringing and hard zoom punches on the drops.");
            l.contrast = 1.3f; l.saturation = 1.45f; l.tint = 0.15f; l.exposure = -0.05f;
            l.shadows = {0.02f, -0.02f, 0.06f}; l.highlights = {0.04f, -0.02f, 0.05f};
            l.bloom = 0.55f; l.chroma = 0.6f; l.vignette = 0.4f; l.grain = 0.08f;
            l.push = 0.05f; l.shake = 0.2f; l.beatZoom = 0.045f; l.beatFlash = 0.5f; l.barsPerCut = 1;
            v.push_back(l);
        }
        {
            auto l = make("golden", "Golden Hour", "Country, folk, Americana, acoustic",
                          "Late-sun warmth, soft contrast, honeyed highlights, slow steady moves.");
            l.exposure = 0.05f; l.contrast = 0.95f; l.saturation = 1.05f; l.warmth = 0.45f;
            l.highlights = {0.06f, 0.035f, -0.03f}; l.shadows = {0.01f, 0.0f, -0.01f}; l.fade = 0.03f;
            l.bloom = 0.35f; l.halation = 0.25f; l.vignette = 0.3f; l.grain = 0.15f; l.lightLeak = 0.25f;
            l.push = 0.07f; l.shake = 0.12f; l.barsPerCut = 4;
            v.push_back(l);
        }
        {
            auto l = make("tropical", "Vivid Heat", "Afrobeats, reggaeton, Latin, dancehall, amapiano",
                          "Rich warm colour and saturated greens and blues, lively camera on the groove.");
            l.exposure = 0.08f; l.contrast = 1.15f; l.saturation = 1.35f; l.warmth = 0.25f;
            l.shadows = {0.0f, 0.02f, 0.03f}; l.highlights = {0.05f, 0.03f, 0.0f};
            l.bloom = 0.3f; l.vignette = 0.25f; l.grain = 0.08f;
            l.push = 0.06f; l.shake = 0.18f; l.beatZoom = 0.02f; l.beatFlash = 0.1f; l.barsPerCut = 2;
            v.push_back(l);
        }
        {
            auto l = make("mono", "Monochrome", "Jazz, blues, classical, gospel, spoken word",
                          "Rich black and white with silver highlights and fine grain.");
            l.contrast = 1.2f; l.saturation = 0.0f; l.vignette = 0.45f; l.grain = 0.25f; l.bloom = 0.2f;
            l.letterbox = 0; l.push = 0.06f; l.shake = 0.1f; l.barsPerCut = 4;
            v.push_back(l);
        }
        {
            auto l = make("vhs", "Tape", "Retro, synthwave, 80s/90s, phonk",
                          "Camcorder tape: colour bleed, soft detail, scan-line grain, tracking wobble.");
            l.contrast = 1.05f; l.saturation = 1.15f; l.tint = 0.1f; l.fade = 0.06f;
            l.shadows = {0.02f, 0.0f, 0.05f}; l.highlights = {0.04f, 0.0f, 0.03f};
            l.bloom = 0.3f; l.chroma = 0.8f; l.vignette = 0.35f; l.grain = 0.3f;
            l.push = 0.03f; l.shake = 0.4f; l.beatZoom = 0.015f; l.barsPerCut = 2;
            v.push_back(l);
        }
        return v;
    }();
    return looks;
}

const VideoLook* findVideoLook(const std::string& id) {
    for (const auto& l : videoLooks())
        if (l.id == id) return &l;
    return nullptr;
}

CameraState cameraAt(const VideoLook& look, const VisualAnalysis& a, int frame, double barSeconds, int shots) {
    CameraState c;
    const double fps = a.fps > 0 ? a.fps : 30;
    const double t = frame / fps;
    const double shotLen = std::max(0.5, barSeconds * std::max(1, look.barsPerCut));
    const int shot = static_cast<int>(t / shotLen);
    c.shot = shots > 0 ? shot % shots : 0;
    c.shotProgress = static_cast<float>(std::fmod(t, shotLen) / shotLen);
    // Slow push-in through each shot (alternating direction keeps it from feeling mechanical),
    // eased so the cut lands on a moving camera.
    const float ease = c.shotProgress * c.shotProgress * (3 - 2 * c.shotProgress);
    const bool out = shot % 3 == 2;
    c.zoom = 1.08f + look.push * (out ? 1.f - ease : ease);
    // Slow pan direction per shot.
    const float dir = (shot % 2 == 0 ? 1.f : -1.f);
    c.x = dir * 0.025f * (ease - 0.5f);
    c.y = 0.012f * smoothNoise(static_cast<float>(shot) * 3.1f, 7);
    const auto hh = handheld(look, t);
    c.x += hh.x;
    c.y += hh.y;
    c.rotation = hh.rotation;
    c.zoom += beatPunch(look, a, frame);
    return c;
}

CameraState handheld(const VideoLook& look, double t) {
    // Handheld drift: two octaves of smooth noise, plus a whisper of roll.
    CameraState c;
    const float s = look.shake;
    const auto tf = static_cast<float>(t);
    c.x = s * 0.008f * (smoothNoise(tf * 0.9f, 1) + 0.5f * smoothNoise(tf * 2.3f, 2));
    c.y = s * 0.008f * (smoothNoise(tf * 0.8f, 3) + 0.5f * smoothNoise(tf * 2.1f, 4));
    c.rotation = s * 0.004f * smoothNoise(tf * 0.6f, 5);
    return c;
}

float beatPunch(const VideoLook& look, const VisualAnalysis& a, int frame) {
    // Zoom punch on beats (the eased decay comes from the analysis' beat envelope).
    if (frame < 0 || frame >= static_cast<int>(a.frames.size())) return 0.f;
    const float b = a.frames[static_cast<size_t>(frame)].beat;
    return look.beatZoom * b * b;
}

FrameGrader::FrameGrader(const VideoLook& look, int width, int height) : look_(look), w_(width), h_(height) {
    // Per-channel LUT: exposure, white balance, tone curve, split tone, fade (saturation is
    // applied per pixel, after, since it mixes channels).
    const float wb[3] = {1.f + 0.12f * look.warmth + 0.04f * look.tint, 1.f - 0.06f * look.tint,
                         1.f - 0.14f * look.warmth + 0.04f * look.tint};
    const float sh[3] = {look.shadows.r, look.shadows.g, look.shadows.b};
    const float hi[3] = {look.highlights.r, look.highlights.g, look.highlights.b};
    const float gain = std::pow(2.f, look.exposure);
    for (int c = 0; c < 3; ++c)
        for (int i = 0; i < 1024; ++i) {
            float v = toLinear(static_cast<float>(i) / 1023.f) * gain * wb[c];
            v = filmic(v * 1.25f, look.contrast);  // display-referred 0..1
            const float shadowW = (1.f - v) * (1.f - v), highW = v * v;
            v += sh[c] * shadowW + hi[c] * highW;
            v = look.fade + v * (1.f - look.fade);
            lut_[c][i] = std::clamp(v, 0.f, 1.f);
        }
    // Vignette: smooth falloff, aspect-aware. Stored per row and column (not per pixel), so
    // 6K frames don't need a frame-sized table.
    vignetteX_.resize(static_cast<size_t>(w_));
    vignetteY_.resize(static_cast<size_t>(h_));
    {
        const float cx = w_ * 0.5f, cy = h_ * 0.5f, rr2 = cx * cx + cy * cy;
        for (int x = 0; x < w_; ++x) vignetteX_[static_cast<size_t>(x)] = (x - cx) * (x - cx) / rr2;
        for (int y = 0; y < h_; ++y) vignetteY_[static_cast<size_t>(y)] = (y - cy) * (y - cy) / rr2;
    }
    // Grain: gaussian-ish noise tile, slightly blurred so it reads as film, not digital noise.
    std::mt19937 rng(1234);
    std::normal_distribution<float> nd(0.f, 1.f);
    std::vector<float> raw(256 * 256);
    for (auto& g : raw) g = nd(rng);
    grainTile_.resize(raw.size());
    for (int y = 0; y < 256; ++y)
        for (int x = 0; x < 256; ++x) {
            float s = 0;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) s += raw[static_cast<size_t>(((y + dy) & 255) * 256 + ((x + dx) & 255))];
            grainTile_[static_cast<size_t>(y * 256 + x)] = s / 3.f;
        }
    gw_ = std::max(1, w_ / 4);
    gh_ = std::max(1, h_ / 4);
    for (auto& g : glow_) g.assign(static_cast<size_t>(gw_) * static_cast<size_t>(gh_), 0.f);
}

void FrameGrader::apply(uint8_t* pixels, int stride, int frame, const VisualFrame& f, int threads) {
    if (threads <= 0) threads = std::max(1, static_cast<int>(std::thread::hardware_concurrency()));
    auto parallel = [threads](int rows, const auto& fn) {
        const int n = std::min(threads, std::max(1, rows / 16));
        std::vector<std::thread> pool;
        for (int k = 0; k < n; ++k)
            pool.emplace_back([&, k] {
                for (int y = rows * k / n; y < rows * (k + 1) / n; ++y) fn(y);
            });
        for (auto& t : pool) t.join();
    };
    auto px = [&](int x, int y) -> uint32_t& {
        return *reinterpret_cast<uint32_t*>(pixels + static_cast<size_t>(y) * static_cast<size_t>(stride) + static_cast<size_t>(x) * 4);
    };
    const bool glow = look_.bloom > 0 || look_.halation > 0;
    // 1) Highlights at quarter resolution, then blurred (bloom and halation source).
    if (glow) {
        for (int c = 0; c < 3; ++c) std::fill(glow_[c].begin(), glow_[c].end(), 0.f);
        parallel(gh_, [&](int gy) {
            for (int gx = 0; gx < gw_; ++gx) {
                float acc[3] = {0, 0, 0};
                for (int dy = 0; dy < 4; ++dy)
                    for (int dx = 0; dx < 4; ++dx) {
                        const int x = std::min(w_ - 1, gx * 4 + dx), y = std::min(h_ - 1, gy * 4 + dy);
                        const uint32_t p = px(x, y);
                        const float rgb[3] = {((p >> 16) & 255) / 255.f, ((p >> 8) & 255) / 255.f, (p & 255) / 255.f};
                        const float luma = 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
                        const float k = std::max(0.f, luma - 0.62f) / 0.38f;  // only the bright parts glow
                        for (int c = 0; c < 3; ++c) acc[c] += rgb[c] * k;
                    }
                for (int c = 0; c < 3; ++c) glow_[c][static_cast<size_t>(gy * gw_ + gx)] = acc[c] / 16.f;
            }
        });
        // Separable box blur, 3 passes (~gaussian), radius ~ 2% of the frame.
        const int r = std::max(1, std::min(gw_, gh_) / 40);
        std::vector<float> tmp(glow_[0].size());
        for (int c = 0; c < 3; ++c)
            for (int pass = 0; pass < 3; ++pass) {
                auto& g = glow_[c];
                for (int y = 0; y < gh_; ++y) {
                    float s = 0;
                    for (int x = -r; x <= r; ++x) s += g[static_cast<size_t>(y * gw_ + std::clamp(x, 0, gw_ - 1))];
                    for (int x = 0; x < gw_; ++x) {
                        tmp[static_cast<size_t>(y * gw_ + x)] = s / static_cast<float>(2 * r + 1);
                        s += g[static_cast<size_t>(y * gw_ + std::min(gw_ - 1, x + r + 1))] -
                             g[static_cast<size_t>(y * gw_ + std::max(0, x - r))];
                    }
                }
                for (int x = 0; x < gw_; ++x) {
                    float s = 0;
                    for (int y = -r; y <= r; ++y) s += tmp[static_cast<size_t>(std::clamp(y, 0, gh_ - 1) * gw_ + x)];
                    for (int y = 0; y < gh_; ++y) {
                        g[static_cast<size_t>(y * gw_ + x)] = s / static_cast<float>(2 * r + 1);
                        s += tmp[static_cast<size_t>(std::min(gh_ - 1, y + r + 1) * gw_ + x)] -
                             tmp[static_cast<size_t>(std::max(0, y - r) * gw_ + x)];
                    }
                }
            }
    }
    // 2) Chromatic fringing needs the ungraded neighbours: keep a copy of the rows.
    std::vector<uint32_t> src;
    if (look_.chroma > 0) {
        src.resize(static_cast<size_t>(w_) * static_cast<size_t>(h_));
        for (int y = 0; y < h_; ++y)
            std::copy_n(reinterpret_cast<uint32_t*>(pixels + static_cast<size_t>(y) * static_cast<size_t>(stride)), w_,
                        src.begin() + static_cast<std::ptrdiff_t>(y) * w_);
    }
    const float flash = 1.f + look_.beatFlash * f.beat * f.beat * 0.6f;
    const int gox = (frame * 73) & 255, goy = (frame * 151) & 255;  // grain moves every frame
    const float grainAmt = look_.grain * 0.09f;
    const float sat = look_.saturation;
    const float bloomAmt = look_.bloom * 0.9f, halAmt = look_.halation * 0.8f;
    const float cxp = w_ * 0.5f, cyp = h_ * 0.5f;
    const float chromaPx = look_.chroma * static_cast<float>(std::max(w_, h_)) * 0.0025f;
    // Letterbox rows.
    int barH = 0;
    if (look_.letterbox > 0) {
        const float frameAspect = static_cast<float>(w_) / static_cast<float>(h_);
        // Only on wide frames: bars on a phone-shaped video would hide the picture.
        if (frameAspect >= 1.3f && frameAspect < look_.letterbox) barH = static_cast<int>((h_ - w_ / look_.letterbox) / 2.f);
    }
    // Light leak: a warm glow drifting across the frame over time.
    const float leakX = (0.5f + 0.6f * smoothNoise(frame / 90.f, 11)) * w_;
    const float leakY = (0.3f + 0.4f * smoothNoise(frame / 120.f, 12)) * h_;
    const float leakR2 = 0.25f * static_cast<float>(w_ * w_ + h_ * h_) / 4.f;
    const float leakAmt = look_.lightLeak * (0.5f + 0.5f * smoothNoise(frame / 45.f, 13)) * 0.35f;
    parallel(h_, [&](int y) {
        auto* row = reinterpret_cast<uint32_t*>(pixels + static_cast<size_t>(y) * static_cast<size_t>(stride));
        if (y < barH || y >= h_ - barH) {
            std::fill(row, row + w_, 0xFF000000u);
            return;
        }
        const int gy = std::min(gh_ - 1, y / 4);
        for (int x = 0; x < w_; ++x) {
            uint32_t p = row[x];
            float rgb[3] = {((p >> 16) & 255) / 255.f, ((p >> 8) & 255) / 255.f, (p & 255) / 255.f};
            if (chromaPx > 0) {  // red out, blue in, growing toward the edges
                const float dx = (x - cxp) / cxp, dy = (y - cyp) / cyp;
                const float d = std::min(1.f, std::sqrt(dx * dx + dy * dy));
                const float off = chromaPx * d * d;
                const int xr = std::clamp(static_cast<int>(x + dx * off), 0, w_ - 1);
                const int yr = std::clamp(static_cast<int>(y + dy * off), 0, h_ - 1);
                const int xb = std::clamp(static_cast<int>(x - dx * off), 0, w_ - 1);
                const int yb = std::clamp(static_cast<int>(y - dy * off), 0, h_ - 1);
                rgb[0] = ((src[static_cast<size_t>(yr * w_ + xr)] >> 16) & 255) / 255.f;
                rgb[2] = (src[static_cast<size_t>(yb * w_ + xb)] & 255) / 255.f;
            }
            // Grade via the LUTs.
            for (int c = 0; c < 3; ++c) {
                const float v = std::min(1.f, rgb[c] * flash);
                rgb[c] = lut_[c][static_cast<int>(v * 1023.f)];
            }
            // Saturation around luma.
            const float luma = 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
            for (float& c : rgb) c = luma + (c - luma) * sat;
            // Glow: bloom keeps the highlight's colour; halation is the red-orange film glow.
            if (glow) {
                const int gx = std::min(gw_ - 1, x / 4);
                const size_t gi = static_cast<size_t>(gy * gw_ + gx);
                const float gr = glow_[0][gi], gg = glow_[1][gi], gb = glow_[2][gi];
                rgb[0] += bloomAmt * gr + halAmt * (gr + gg + gb) * 0.5f;
                rgb[1] += bloomAmt * gg + halAmt * (gr + gg + gb) * 0.12f;
                rgb[2] += bloomAmt * gb;
            }
            if (leakAmt > 0) {
                const float d2 = (x - leakX) * (x - leakX) + (y - leakY) * (y - leakY);
                const float k = leakAmt * std::exp(-d2 / leakR2);
                rgb[0] += k;
                rgb[1] += k * 0.55f;
                rgb[2] += k * 0.15f;
            }
            float v = 1.f;
            if (look_.vignette > 0) {
                const float d = std::sqrt(vignetteX_[static_cast<size_t>(x)] + vignetteY_[static_cast<size_t>(y)]);
                const float k = std::clamp((d - 0.35f) / 0.65f, 0.f, 1.f);
                v = 1.f - look_.vignette * k * k * 0.85f;
            }
            // Film grain: strongest in the midtones, like real stock.
            const float lum = std::clamp(0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2], 0.f, 1.f);
            const float g = grainAmt * grainTile_[static_cast<size_t>(((y + goy) & 255) * 256 + ((x + gox) & 255))] *
                            (0.35f + 2.6f * lum * (1.f - lum));
            uint32_t out = 0xFF000000u;
            for (int c = 0; c < 3; ++c) {
                const float o = std::clamp((rgb[c] + g) * v, 0.f, 1.f);
                out |= static_cast<uint32_t>(o * 255.f + 0.5f) << (16 - 8 * c);
            }
            row[x] = out;
        }
    });
    (void)toDisplay;
    (void)kPi;
}

}  // namespace ynot
