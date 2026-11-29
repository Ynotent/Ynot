// 3D scenes with neon glow. Each scene projects points from a 3D world through a moving camera
// (perspective, depth fog, nearer = bigger and brighter); the lit elements are drawn on their
// own layer, which is blurred and laid underneath them as bloom, so lines glow like neon.
#include "SceneVisualizer.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>

namespace ynotapp {

namespace {
constexpr float kTwoPi = juce::MathConstants<float>::twoPi;
constexpr float kPi = juce::MathConstants<float>::pi;

float rnd(uint32_t i, uint32_t salt) {
    uint32_t x = i * 0x9E3779B1u ^ (salt * 0x85EBCA77u + 0x165667B1u);
    x ^= x >> 15;
    x *= 0x2C1B3C6Du;
    x ^= x >> 12;
    x *= 0x297A2D39u;
    x ^= x >> 15;
    return static_cast<float>(x & 0xFFFFFF) / static_cast<float>(0x1000000);
}

juce::Colour pick(const SceneColours& c, float t, float hue) {
    t = t - std::floor(t);
    const float s = t * 3.f;
    const int i = static_cast<int>(s) % 3;
    return c[static_cast<size_t>(i)].interpolatedWith(c[static_cast<size_t>((i + 1) % 3)], s - std::floor(s)).withRotatedHue(hue);
}

float band(const ynot::VisualFrame& f, float pos) {
    const int i = std::clamp(static_cast<int>(pos * (ynot::kVisualizerBands - 1)), 0, ynot::kVisualizerBands - 1);
    return f.bands[static_cast<size_t>(i)];
}

// ---- 3D
struct V3 {
    float x = 0, y = 0, z = 0;
};
struct Camera {
    juce::Point<float> centre;
    float focal = 1, distance = 4, yaw = 0, pitch = 0, near = 0.05f, far = 12.f;
    // World -> camera space (camera looks down +z from z = -distance, after turning the world).
    V3 toCamera(V3 p) const {
        const float cy = std::cos(yaw), sy = std::sin(yaw);
        const float x = p.x * cy + p.z * sy, z1 = -p.x * sy + p.z * cy;
        const float cp = std::cos(pitch), sp = std::sin(pitch);
        const float y = p.y * cp - z1 * sp, z = p.y * sp + z1 * cp;
        return {x, y, z + distance};
    }
    bool project(V3 p, juce::Point<float>& out, float& scale, float& depth) const {
        const auto c = toCamera(p);
        if (c.z < near) return false;
        scale = focal / c.z;
        out = {centre.x + c.x * scale, centre.y + c.y * scale};
        depth = c.z;
        return true;
    }
    // 1 near, 0 at the far plane (fog).
    float fog(float depth) const { return std::clamp(1.f - (depth - near) / (far - near), 0.f, 1.f); }
};

Camera cameraFor(juce::Rectangle<float> a, float distance, float yaw, float pitch) {
    Camera cam;
    cam.centre = a.getCentre();
    cam.focal = std::min(a.getWidth(), a.getHeight()) * 0.9f;
    cam.distance = distance;
    cam.yaw = yaw;
    cam.pitch = pitch;
    return cam;
}

const juce::Image& grain() {
    static const juce::Image img = [] {
        juce::Image im(juce::Image::ARGB, 128, 128, true, juce::SoftwareImageType());
        juce::Image::BitmapData px(im, juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < 128; ++y)
            for (int x = 0; x < 128; ++x) {
                const float v = rnd(static_cast<uint32_t>(y * 128 + x), 99);
                px.setPixelColour(x, y, (v > 0.5f ? juce::Colours::white : juce::Colours::black).withAlpha(std::abs(v - 0.5f) * 0.09f));
            }
        return im;
    }();
    return img;
}

void background(juce::Graphics& g, juce::Rectangle<float> a, const SceneColours& c, const ynot::SceneDrive& d, float alpha) {
    const auto base = c[0].withRotatedHue(d.hue);
    juce::ColourGradient bg(base.darker(2.6f).withAlpha(alpha), a.getCentre(), juce::Colour(0xff05010a).withAlpha(alpha), a.getTopLeft(), true);
    g.setGradientFill(bg);
    g.fillRect(a);
    const float r = std::max(a.getWidth(), a.getHeight()) * (0.35f + 0.15f * d.swell);
    juce::ColourGradient glow(c[1].withRotatedHue(d.hue).withAlpha(alpha * (0.14f + 0.16f * d.swell)), a.getCentre(),
                              juce::Colours::transparentBlack, a.getCentre().translated(r, 0), true);
    g.setGradientFill(glow);
    g.fillRect(a);
}

// ---- scenes (drawn on a transparent layer; the bloom is added afterwards)

// Particles flowing along looping 3D field lines around a slowly turning centre.
void particles(juce::Graphics& g, juce::Rectangle<float> a, const ynot::VisualFrame& f, const ynot::SceneDrive& d,
               const SceneColours& c, float alpha) {
    const float ph = static_cast<float>(d.phase);
    const auto cam = cameraFor(a, 3.6f - 0.25f * d.swell, ph * 0.09f, 0.45f + 0.15f * std::sin(ph * 0.05f));
    const int n = juce::jlimit(1200, 3200, static_cast<int>(a.getWidth() * a.getHeight() / 700.f));
    struct P {
        juce::Point<float> p0, p1;
        float scale, depth, e, s;
    };
    std::vector<P> pts;
    pts.reserve(static_cast<size_t>(n));
    auto world = [&](float lon, float t, float shell) {  // a field line: r = L sin^2(theta)
        const float th = t * kPi;
        const float r = shell * std::pow(std::sin(th), 2.f);
        return V3{r * std::sin(th) * std::cos(lon), r * std::cos(th) * 0.9f, r * std::sin(th) * std::sin(lon)};
    };
    for (int i = 0; i < n; ++i) {
        const auto u = static_cast<uint32_t>(i);
        const float s1 = rnd(u, 1), s2 = rnd(u, 2), s3 = rnd(u, 3), s4 = rnd(u, 4);
        const float e = band(f, s3);
        const float lon = s1 * kTwoPi + ph * 0.06f * (s4 > 0.5f ? 1.f : -1.f);
        const float shell = (1.3f + 2.2f * s3) * (1.f + 0.25f * e + 0.08f * d.pulse);
        float t = s2 + ph * (0.05f + 0.08f * s4);
        t -= std::floor(t);
        t = 0.12f + 0.76f * t;  // keep away from the poles, where every line meets
        const float trail = 0.012f * (0.6f + d.speed);
        P q{};
        float sc0, dp0;
        if (!cam.project(world(lon, t, shell), q.p1, q.scale, q.depth)) continue;
        if (!cam.project(world(lon, std::max(0.f, t - trail), shell), q.p0, sc0, dp0)) q.p0 = q.p1;
        q.e = e;
        q.s = s3;
        pts.push_back(q);
    }
    std::sort(pts.begin(), pts.end(), [](const P& x, const P& y) { return x.depth > y.depth; });  // far first
    const float unit = std::min(a.getWidth(), a.getHeight());
    for (const auto& q : pts) {
        const float fogv = cam.fog(q.depth);
        const auto col = pick(c, q.s * 1.3f, d.hue).brighter(0.3f * q.e + 0.6f * d.pulse);
        const float size = std::clamp(unit * 0.0016f * q.scale / cam.focal * 4.f * (1.f + 1.2f * q.e), 0.7f, unit * 0.008f);
        const float al = alpha * (0.25f + 0.75f * fogv) * (0.55f + 0.45f * q.e);
        g.setColour(col.withAlpha(al * 0.8f));
        g.drawLine({q.p0, q.p1}, size);
        g.setColour(col.brighter(0.8f).withAlpha(al));
        g.fillEllipse(juce::Rectangle<float>(size * 1.8f, size * 1.8f).withCentre(q.p1));
    }
}

// Ribbons of light twisting through depth.
void ribbons(juce::Graphics& g, juce::Rectangle<float> a, const ynot::VisualFrame& f, const ynot::SceneDrive& d,
             const SceneColours& c, float alpha) {
    const float ph = static_cast<float>(d.phase);
    const auto cam = cameraFor(a, 3.6f, 0.25f * std::sin(ph * 0.11f), 0.2f * std::sin(ph * 0.07f));
    const int count = 6, steps = 120;
    for (int k = 0; k < count; ++k) {
        const float kk = static_cast<float>(k);
        const float e = band(f, (kk + 0.5f) / count);
        const float amp = 0.35f + 0.6f * e + 0.15f * d.swell;
        const auto col = pick(c, kk / count + 0.1f, d.hue);
        juce::Point<float> prev;
        float prevScale = 0, prevDepth = 0;
        bool have = false;
        for (int s = 0; s <= steps; ++s) {
            const float t = static_cast<float>(s) / steps;
            const V3 w{(t - 0.5f) * 5.f, amp * std::sin(t * kTwoPi * (0.7f + 0.2f * kk) + ph * (0.6f + 0.1f * kk) + kk),
                       amp * std::cos(t * kTwoPi * (0.9f + 0.15f * kk) + ph * 0.5f + kk * 1.7f) * 1.2f};
            juce::Point<float> p;
            float sc, dp;
            if (!cam.project(w, p, sc, dp)) {
                have = false;
                continue;
            }
            if (have) {
                const float fogv = cam.fog(0.5f * (dp + prevDepth));
                const float width = 0.5f * (sc + prevScale) * (0.012f + 0.03f * e);
                g.setColour(col.withAlpha(alpha * (0.25f + 0.7f * fogv)));
                g.drawLine({prev, p}, std::max(1.f, width));
                g.setColour(col.brighter(0.9f).withAlpha(alpha * fogv * (0.5f + 0.5f * d.pulse)));
                g.drawLine({prev, p}, std::max(0.7f, width * 0.25f));
            }
            prev = p, prevScale = sc, prevDepth = dp, have = true;
        }
    }
}

// Neon rings rushing at you.
void tunnel(juce::Graphics& g, juce::Rectangle<float> a, const ynot::VisualFrame& f, const ynot::SceneDrive& d,
            const SceneColours& c, float alpha) {
    const float ph = static_cast<float>(d.phase);
    Camera cam = cameraFor(a, 0.f, 0.f, 0.f);
    cam.centre += juce::Point<float>(std::sin(ph * 0.3f), std::cos(ph * 0.23f)) * std::min(a.getWidth(), a.getHeight()) * 0.05f;
    cam.near = 0.15f;
    cam.far = 14.f;
    const int rings = 30, sides = 10;
    const float spacing = cam.far / rings;
    for (int k = rings - 1; k >= 0; --k) {  // far first
        float z = static_cast<float>(k) * spacing - std::fmod(ph * 3.f, spacing);
        if (z < cam.near) z += cam.far;
        const float t = std::fmod(static_cast<float>(k) + std::floor(ph * 3.f / spacing), 64.f);
        const float e = band(f, std::clamp(1.f - z / cam.far, 0.f, 1.f));
        juce::Path p;
        bool ok = true;
        float sc = 1, dp = 1;
        for (int s = 0; s <= sides; ++s) {
            const float ang = ph * 0.15f + kTwoPi * static_cast<float>(s) / sides + z * 0.08f;
            const float r = 1.f + 0.12f * e * std::sin(ang * 3.f + ph);
            juce::Point<float> pt;
            ok = ok && cam.project({std::cos(ang) * r, std::sin(ang) * r, z}, pt, sc, dp);
            if (s == 0) p.startNewSubPath(pt);
            else p.lineTo(pt);
        }
        if (!ok) continue;
        const float fogv = cam.fog(dp);
        const auto col = pick(c, t / 6.f, d.hue).brighter(0.7f * d.pulse * fogv);
        const float w = std::max(1.f, sc * (0.012f + 0.03f * e));
        g.setColour(col.withAlpha(alpha * fogv * 0.9f));
        g.strokePath(p, juce::PathStrokeType(w, juce::PathStrokeType::mitered));
        g.setColour(col.brighter(1.f).withAlpha(alpha * fogv * 0.8f));
        g.strokePath(p, juce::PathStrokeType(std::max(0.6f, w * 0.3f)));
    }
}

// Stars streaking past in 3D.
void hyperspace(juce::Graphics& g, juce::Rectangle<float> a, const ynot::VisualFrame& f, const ynot::SceneDrive& d,
                const SceneColours& c, float alpha) {
    const float ph = static_cast<float>(d.phase);
    Camera cam = cameraFor(a, 0.f, 0.f, 0.f);
    cam.near = 0.05f;
    cam.far = 10.f;
    const int n = 900;
    for (int i = 0; i < n; ++i) {
        const auto u = static_cast<uint32_t>(i);
        const float x = (rnd(u, 7) - 0.5f) * 6.f, y = (rnd(u, 8) - 0.5f) * 4.f;
        if (std::abs(x) < 0.15f && std::abs(y) < 0.15f) continue;
        const float sp = 0.6f + rnd(u, 9);
        float z = rnd(u, 10) * cam.far - std::fmod(ph * 2.5f * sp, cam.far);
        if (z < cam.near) z += cam.far;
        const float len = 0.15f + 0.6f * d.speed * (1.f + 2.f * d.pulse);
        juce::Point<float> p0, p1;
        float s0, s1, d0, d1;
        if (!cam.project({x, y, z}, p1, s1, d1) || !cam.project({x, y, z + len}, p0, s0, d0)) continue;
        const float fogv = cam.fog(d1);
        const auto col = pick(c, rnd(u, 11), d.hue).brighter(1.f);
        const float e = band(f, rnd(u, 12));
        g.setColour(col.withAlpha(alpha * fogv * (0.4f + 0.6f * e)));
        g.drawLine({p0, p1}, std::clamp(s1 * 0.012f, 0.7f, cam.focal * 0.004f));
    }
}

// A circular equalizer standing in 3D, seen from above.
void halo(juce::Graphics& g, juce::Rectangle<float> a, const ynot::VisualFrame& f, const ynot::SceneDrive& d,
          const SceneColours& c, float alpha) {
    const float ph = static_cast<float>(d.phase);
    const auto cam = cameraFor(a, 4.4f, ph * 0.12f, 0.75f);
    const int bars = 72;
    struct B {
        juce::Point<float> base, top;
        float scale, depth, v;
        int i;
    };
    std::vector<B> list;
    const float r = 1.25f * (1.f + 0.05f * d.pulse);
    for (int i = 0; i < bars; ++i) {
        const float pos = static_cast<float>(i < bars / 2 ? i : bars - 1 - i) / (bars / 2);
        const float v = band(f, pos);
        const float ang = kTwoPi * static_cast<float>(i) / bars;
        const float h = 0.08f + 1.3f * v * v + 0.2f * d.pulse;
        B b{};
        float s2, d2;
        if (!cam.project({std::cos(ang) * r, 0.4f, std::sin(ang) * r}, b.base, b.scale, b.depth)) continue;
        if (!cam.project({std::cos(ang) * r, 0.4f - h, std::sin(ang) * r}, b.top, s2, d2)) continue;
        b.v = v;
        b.i = i;
        list.push_back(b);
    }
    // The floor ring.
    juce::Path ring;
    for (int s = 0; s <= 96; ++s) {
        const float ang = kTwoPi * static_cast<float>(s) / 96;
        juce::Point<float> p;
        float sc, dp;
        cam.project({std::cos(ang) * r, 0.4f, std::sin(ang) * r}, p, sc, dp);
        if (s == 0) ring.startNewSubPath(p);
        else ring.lineTo(p);
    }
    g.setColour(c[1].withRotatedHue(d.hue).withAlpha(alpha * 0.8f));
    g.strokePath(ring, juce::PathStrokeType(std::max(1.f, cam.focal * 0.004f)));
    std::sort(list.begin(), list.end(), [](const B& x, const B& y) { return x.depth > y.depth; });
    for (const auto& b : list) {
        const float fogv = cam.fog(b.depth);
        const auto col = pick(c, static_cast<float>(b.i) / bars, d.hue);
        const float w = std::max(1.5f, b.scale * 0.06f);
        g.setGradientFill(juce::ColourGradient(col.withAlpha(alpha * (0.3f + 0.7f * fogv)), b.base,
                                               col.brighter(1.f).withAlpha(alpha * (0.4f + 0.6f * fogv)), b.top, false));
        g.drawLine({b.base, b.top}, w);
    }
    // The pulse: a ring expanding along the floor on each hit.
    if (d.pulse > 0.02f) {
        juce::Path pr;
        const float rr = r * (1.f + (1.f - d.pulse) * 1.2f);
        for (int s = 0; s <= 96; ++s) {
            const float ang = kTwoPi * static_cast<float>(s) / 96;
            juce::Point<float> p;
            float sc, dp;
            cam.project({std::cos(ang) * rr, 0.4f, std::sin(ang) * rr}, p, sc, dp);
            if (s == 0) pr.startNewSubPath(p);
            else pr.lineTo(p);
        }
        g.setColour(c[2].withRotatedHue(d.hue).brighter(0.6f).withAlpha(alpha * d.pulse));
        g.strokePath(pr, juce::PathStrokeType(std::max(1.f, cam.focal * 0.005f)));
    }
}

// A neon grid landscape racing toward a striped sun (drawn behind the grid, before it).
void horizonSun(juce::Graphics& g, juce::Rectangle<float> a, const ynot::SceneDrive& d, const SceneColours& c, float alpha) {
    const float horizon = a.getY() + a.getHeight() * 0.46f;
    const float r = std::min(a.getWidth(), a.getHeight()) * (0.22f + 0.02f * d.pulse);
    const juce::Point<float> sun(a.getCentreX(), horizon - r * 0.35f);
    g.setGradientFill(juce::ColourGradient(c[2].withRotatedHue(d.hue).brighter(0.6f).withAlpha(alpha), sun.x, sun.y - r,
                                           c[0].withRotatedHue(d.hue).withAlpha(alpha), sun.x, sun.y + r, false));
    juce::Path disc;
    disc.addEllipse(juce::Rectangle<float>(r * 2, r * 2).withCentre(sun));
    // Stripes cut into the lower half, scrolling down.
    juce::Path stripes;
    for (int k = 0; k < 7; ++k) {
        const float t = (static_cast<float>(k) + std::fmod(static_cast<float>(d.phase) * 0.6f, 1.f)) / 7.f;
        const float y = sun.y + r * t;
        const float hgt = r * 0.03f * (1.f + 3.f * t);
        stripes.addRectangle(sun.x - r, y, r * 2, hgt);
    }
    g.fillPath(disc);
    g.setColour(juce::Colour(0xff05010a).withAlpha(alpha));
    g.fillPath(stripes);
    // Stars above.
    for (int i = 0; i < 120; ++i) {
        const auto u = static_cast<uint32_t>(i);
        const float x = a.getX() + rnd(u, 21) * a.getWidth(), y = a.getY() + rnd(u, 22) * (horizon - a.getY());
        g.setColour(juce::Colours::white.withAlpha(alpha * (0.2f + 0.6f * rnd(u, 23)) * (0.6f + 0.4f * std::sin(static_cast<float>(d.phase) * 2.f + rnd(u, 24) * 6.f))));
        g.fillEllipse(x, y, 1.6f, 1.6f);
    }
}

void horizon(juce::Graphics& g, juce::Rectangle<float> a, const ynot::VisualFrame& f, const ynot::SceneDrive& d,
             const SceneColours& c, float alpha) {
    const float ph = static_cast<float>(d.phase);
    Camera cam;
    cam.centre = {a.getCentreX(), a.getY() + a.getHeight() * 0.46f};
    cam.focal = std::min(a.getWidth(), a.getHeight()) * 0.9f;
    cam.distance = 0;
    cam.pitch = 0;
    cam.near = 0.2f;
    cam.far = 16.f;
    const float camHeight = 0.55f;
    const int cols = 34, rows = 40;
    const float spacing = cam.far / rows, scroll = std::fmod(ph * 2.2f, spacing);
    auto height = [&](float x, float z) {
        const float side = std::max(0.f, std::abs(x) - 0.9f);
        const float e = band(f, std::clamp(std::abs(x) / 5.f, 0.f, 1.f));
        return -side * side * (0.35f + 0.5f * e) * (0.7f + 0.3f * std::sin(z * 0.9f + x * 1.7f)) - 0.08f * d.pulse * (side > 0 ? 1.f : 0.f);
    };
    auto pt = [&](float x, float z, juce::Point<float>& out, float& depth) {
        float sc;
        return cam.project({x, camHeight + height(x, z + ph * 2.2f), z}, out, sc, depth);
    };
    const auto lineCol = c[0].withRotatedHue(d.hue);
    const auto accent = c[1].withRotatedHue(d.hue);
    // Lines across (constant depth), far first.
    for (int r = rows - 1; r >= 0; --r) {
        const float z = cam.near + static_cast<float>(r) * spacing - scroll + spacing;
        juce::Path p;
        float depth = 1;
        bool started = false;
        for (int k = 0; k <= cols; ++k) {
            const float x = -6.f + 12.f * static_cast<float>(k) / cols;
            juce::Point<float> q;
            if (!pt(x, z, q, depth)) continue;
            if (!started) p.startNewSubPath(q), started = true;
            else p.lineTo(q);
        }
        const float fogv = cam.fog(depth);
        g.setColour(lineCol.interpolatedWith(accent, 1.f - fogv).withAlpha(alpha * fogv));
        g.strokePath(p, juce::PathStrokeType(std::max(0.8f, cam.focal / depth * 0.006f)));
    }
    // Lines along (toward the horizon).
    for (int k = 0; k <= cols; ++k) {
        const float x = -6.f + 12.f * static_cast<float>(k) / cols;
        juce::Path p;
        bool started = false;
        for (int r = rows; r >= 0; --r) {
            const float z = cam.near + static_cast<float>(r) * spacing - scroll + spacing;
            juce::Point<float> q;
            float depth;
            if (!pt(x, z, q, depth)) continue;
            if (!started) p.startNewSubPath(q), started = true;
            else p.lineTo(q);
        }
        g.setColour(lineCol.withAlpha(alpha * 0.75f));
        g.strokePath(p, juce::PathStrokeType(std::max(0.8f, cam.focal * 0.0025f)));
    }
}

// Offscreen layers, reused per thread (export draws frames on several threads).
struct Layers {
    juce::Image sharp, small, tiny;
};
Layers& layersFor(int w, int h) {
    thread_local std::map<std::pair<int, int>, Layers> cache;
    auto& l = cache[{w, h}];
    if (!l.sharp.isValid()) {
        l.sharp = juce::Image(juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
        l.small = juce::Image(juce::Image::ARGB, std::max(1, w / 6), std::max(1, h / 6), true, juce::SoftwareImageType());
        l.tiny = juce::Image(juce::Image::ARGB, std::max(1, w / 18), std::max(1, h / 18), true, juce::SoftwareImageType());
    }
    if (cache.size() > 4) {  // window resized a lot: drop the others
        auto keep = std::move(cache[{w, h}]);
        cache.clear();
        cache[{w, h}] = std::move(keep);
        return cache[{w, h}];
    }
    return l;
}
}  // namespace

SceneColours sceneColours(const std::array<uint32_t, 3>& rgb) {
    return {juce::Colour(0xff000000 | rgb[0]), juce::Colour(0xff000000 | rgb[1]), juce::Colour(0xff000000 | rgb[2])};
}

void drawScene(juce::Graphics& g, juce::Rectangle<float> area, ynot::VisualScene scene, const ynot::VisualFrame& f,
               const ynot::SceneDrive& drive, const SceneColours& c, float alpha) {
    // Colour drift stays close to the template's own colours (a gentle sway, not a full turn).
    ynot::SceneDrive d = drive;
    d.hue = 0.06f * std::sin(drive.hue * kTwoPi);
    juce::Graphics::ScopedSaveState save(g);
    const auto ia = area.toNearestInt();
    if (ia.isEmpty()) return;
    g.reduceClipRegion(ia);
    background(g, area, c, d, alpha);
    if (scene == ynot::VisualScene::Horizon) horizonSun(g, area, d, c, alpha);
    // The lit elements on their own layer (local coordinates).
    auto& L = layersFor(ia.getWidth(), ia.getHeight());
    L.sharp.clear(L.sharp.getBounds());
    {
        juce::Graphics lg(L.sharp);
        const auto la = juce::Rectangle<float>(0, 0, static_cast<float>(ia.getWidth()), static_cast<float>(ia.getHeight()));
        switch (scene) {
            case ynot::VisualScene::Particles: particles(lg, la, f, d, c, 1.f); break;
            case ynot::VisualScene::Ribbons: ribbons(lg, la, f, d, c, 1.f); break;
            case ynot::VisualScene::Tunnel: tunnel(lg, la, f, d, c, 1.f); break;
            case ynot::VisualScene::Hyperspace: hyperspace(lg, la, f, d, c, 1.f); break;
            case ynot::VisualScene::Halo: halo(lg, la, f, d, c, 1.f); break;
            case ynot::VisualScene::Horizon: horizon(lg, la, f, d, c, 1.f); break;
        }
    }
    // Bloom: the layer shrunk (which blurs it) and laid underneath, twice, wide and tight.
    L.small.clear(L.small.getBounds());
    L.tiny.clear(L.tiny.getBounds());
    {
        juce::Graphics sg(L.small);
        sg.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
        sg.drawImage(L.sharp, L.small.getBounds().toFloat());
        juce::Graphics tg(L.tiny);
        tg.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
        tg.drawImage(L.small, L.tiny.getBounds().toFloat());
    }
    g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
    const float glow = 0.75f + 0.35f * d.pulse;
    g.setOpacity(std::min(1.f, alpha * glow));
    g.drawImage(L.tiny, area);
    g.drawImage(L.small, area);
    g.setOpacity(alpha);
    g.drawImageAt(L.sharp, ia.getX(), ia.getY());
    g.setOpacity(1.f);
    if (d.pulse > 0.01f) {  // the hit: a quick flash of light
        g.setColour(c[2].withRotatedHue(d.hue).brighter(1.f).withAlpha(alpha * 0.08f * d.pulse));
        g.fillRect(area);
    }
    g.setTiledImageFill(grain(), 0, 0, alpha);
    g.fillRect(area);
}

}  // namespace ynotapp
