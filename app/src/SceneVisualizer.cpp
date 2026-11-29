#include "SceneVisualizer.h"

#include <cmath>

namespace ynotapp {

namespace {
constexpr float kTwoPi = juce::MathConstants<float>::twoPi;

// Deterministic 0..1 random from an index and a salt.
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

float band(const ynot::VisualFrame& f, float pos) {  // 0..1 across the spectrum
    const int i = std::clamp(static_cast<int>(pos * (ynot::kVisualizerBands - 1)), 0, ynot::kVisualizerBands - 1);
    return f.bands[static_cast<size_t>(i)];
}

// Fine grain over the soft gradients so they don't show steps (banding).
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
    juce::ColourGradient bg(base.darker(3.2f).withAlpha(alpha), a.getCentre(), juce::Colours::black.withAlpha(alpha), a.getTopLeft(), true);
    g.setGradientFill(bg);
    g.fillRect(a);
    // A soft glow in the middle that breathes with the music.
    const float r = std::max(a.getWidth(), a.getHeight()) * (0.35f + 0.15f * d.swell);
    juce::ColourGradient glow(c[1].withRotatedHue(d.hue).withAlpha(alpha * (0.18f + 0.18f * d.swell)), a.getCentre(),
                              juce::Colours::transparentBlack, a.getCentre().translated(r, 0), true);
    g.setGradientFill(glow);
    g.fillRect(a);
    g.setTiledImageFill(grain(), 0, 0, 1.f);
    g.fillRect(a);
}

void particles(juce::Graphics& g, juce::Rectangle<float> a, const ynot::VisualFrame& f, const ynot::SceneDrive& d,
               const SceneColours& c, float alpha) {
    const float unit = std::min(a.getWidth(), a.getHeight());
    const int n = juce::jlimit(900, 3200, static_cast<int>(a.getWidth() * a.getHeight() / 650.f));
    const auto centre = a.getCentre();
    const float aspect = a.getWidth() / std::max(1.f, a.getHeight());
    for (int i = 0; i < n; ++i) {
        const auto u = static_cast<uint32_t>(i);
        const float s1 = rnd(u, 1), s2 = rnd(u, 2), s3 = rnd(u, 3);
        const float e = band(f, s3);
        // Streams swirling round the centre, rippling, breathing with their band.
        auto pos = [&](double ph) {
            const float ang = s1 * kTwoPi + static_cast<float>(ph) * (0.25f + 0.45f * s2) * (s2 > 0.5f ? 1.f : -1.f);
            const float ripple = 1.f + 0.18f * std::sin(static_cast<float>(ph) * 0.9f + s1 * 11.f);
            const float r = unit * (0.08f + 0.5f * s3) * ripple * (1.f + 0.35f * e + 0.12f * d.pulse);
            return juce::Point<float>(centre.x + std::cos(ang) * r * std::max(1.f, aspect * 0.8f),
                                      centre.y + std::sin(ang) * r * 0.75f + std::sin(ang * 3.f + static_cast<float>(ph)) * unit * 0.04f);
        };
        const auto p0 = pos(d.phase - 0.06 * (0.5 + d.speed)), p1 = pos(d.phase);
        const auto col = pick(c, s3 + 0.15f * s1, d.hue).brighter(0.4f * e + 0.5f * d.pulse);
        const float size = unit * (0.0016f + 0.0035f * s2) * (1.f + 1.5f * e + d.pulse);
        g.setColour(col.withAlpha(alpha * (0.06f + 0.1f * e)));  // glow
        g.fillEllipse(juce::Rectangle<float>(size * 6.f, size * 6.f).withCentre(p1));
        g.setColour(col.withAlpha(alpha * (0.3f + 0.6f * e)));
        g.drawLine({p0, p1}, size);
        g.setColour(col.brighter(0.7f).withAlpha(alpha * (0.5f + 0.5f * e)));
        g.fillEllipse(juce::Rectangle<float>(size * 1.6f, size * 1.6f).withCentre(p1));
    }
}

void ribbons(juce::Graphics& g, juce::Rectangle<float> a, const ynot::VisualFrame& f, const ynot::SceneDrive& d,
             const SceneColours& c, float alpha) {
    const int count = 6;
    for (int k = 0; k < count; ++k) {
        const float kk = static_cast<float>(k);
        const float e = band(f, (kk + 0.5f) / count);
        const float amp = a.getHeight() * (0.08f + 0.22f * e + 0.05f * d.swell);
        const float yc = a.getY() + a.getHeight() * (0.3f + 0.4f * (kk + 0.5f) / count);
        juce::Path top, bottom;
        const int steps = 90;
        for (int s = 0; s <= steps; ++s) {
            const float x01 = static_cast<float>(s) / steps;
            const float ph = static_cast<float>(d.phase);
            const float w = std::sin(x01 * kTwoPi * (0.8f + 0.25f * kk) + ph * (0.7f + 0.13f * kk) + kk) +
                            0.5f * std::sin(x01 * kTwoPi * 2.3f - ph * 0.9f + kk * 2.f);
            const float y = yc + w * amp;
            const float thick = a.getHeight() * (0.004f + 0.02f * e) * (1.f + 0.6f * std::sin(x01 * 3.14159f));
            const float x = a.getX() + a.getWidth() * x01;
            if (s == 0) top.startNewSubPath(x, y - thick), bottom.startNewSubPath(x, y + thick);
            else top.lineTo(x, y - thick), bottom.lineTo(x, y + thick);
        }
        juce::Path ribbon(top);
        for (int s = steps; s >= 0; --s) {
            const auto pt = bottom.getPointAlongPath(bottom.getLength() * static_cast<float>(s) / steps);
            ribbon.lineTo(pt);
        }
        ribbon.closeSubPath();
        const auto col = pick(c, kk / count + 0.1f, d.hue);
        g.setColour(col.withAlpha(alpha * 0.12f));
        g.strokePath(top, juce::PathStrokeType(a.getHeight() * 0.03f * (1 + e), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(col.withAlpha(alpha * (0.35f + 0.4f * e)));
        g.fillPath(ribbon);
        g.setColour(col.brighter(0.8f).withAlpha(alpha * (0.5f + 0.4f * d.pulse)));
        g.strokePath(top, juce::PathStrokeType(std::max(1.f, a.getHeight() * 0.0015f)));
    }
}

void tunnel(juce::Graphics& g, juce::Rectangle<float> a, const ynot::VisualFrame& f, const ynot::SceneDrive& d,
            const SceneColours& c, float alpha) {
    const auto centre = a.getCentre();
    const float maxR = std::hypot(a.getWidth(), a.getHeight()) * 0.6f;
    const int rings = 28, sides = 8;
    for (int k = rings - 1; k >= 0; --k) {
        float t = static_cast<float>(k) / rings + static_cast<float>(d.phase) * 0.35f;
        t -= std::floor(t);
        const float r = maxR * std::pow(t, 2.2f) * (1.f + 0.06f * d.pulse);
        if (r < 2.f) continue;
        const float e = band(f, t);
        juce::Path p;
        const float rot = static_cast<float>(d.phase) * 0.2f + t * 1.5f;
        for (int s = 0; s <= sides; ++s) {
            const float ang = rot + kTwoPi * static_cast<float>(s) / sides;
            const float rr = r * (1.f + 0.08f * e * std::sin(ang * 3.f + static_cast<float>(d.phase)));
            const juce::Point<float> pt(centre.x + std::cos(ang) * rr, centre.y + std::sin(ang) * rr);
            if (s == 0) p.startNewSubPath(pt);
            else p.lineTo(pt);
        }
        const auto col = pick(c, static_cast<float>(k) / rings * 2.f, d.hue).brighter(0.6f * d.pulse);
        const float w = std::max(1.f, r * (0.012f + 0.03f * e));
        g.setColour(col.withAlpha(alpha * t * (0.25f)));
        g.strokePath(p, juce::PathStrokeType(w * 4.f));
        g.setColour(col.withAlpha(alpha * std::min(1.f, t * 1.4f) * (0.6f + 0.4f * e)));
        g.strokePath(p, juce::PathStrokeType(w));
    }
}

void hyperspace(juce::Graphics& g, juce::Rectangle<float> a, const ynot::VisualFrame& f, const ynot::SceneDrive& d,
                const SceneColours& c, float alpha) {
    const auto centre = a.getCentre();
    const float maxR = std::hypot(a.getWidth(), a.getHeight()) * 0.55f;
    const int n = 600;
    for (int i = 0; i < n; ++i) {
        const auto u = static_cast<uint32_t>(i);
        const float ang = rnd(u, 7) * kTwoPi, sp = 0.4f + rnd(u, 8);
        float t = rnd(u, 9) + static_cast<float>(d.phase) * 0.3f * sp;
        t -= std::floor(t);
        const float r1 = maxR * t * t;
        const float streak = maxR * 0.02f * sp * d.speed * (1.f + 2.f * d.pulse) * (0.3f + t);
        const float r0 = std::max(0.f, r1 - streak);
        const juce::Point<float> dir(std::cos(ang), std::sin(ang));
        const auto col = pick(c, rnd(u, 10), d.hue).brighter(0.8f);
        const float e = band(f, rnd(u, 11));
        g.setColour(col.withAlpha(alpha * std::min(1.f, t * 2.f) * (0.5f + 0.5f * e)));
        g.drawLine({centre + dir * r0, centre + dir * r1}, std::max(1.f, maxR * 0.0025f * (0.5f + t * 2.f)));
    }
}

void halo(juce::Graphics& g, juce::Rectangle<float> a, const ynot::VisualFrame& f, const ynot::SceneDrive& d,
          const SceneColours& c, float alpha) {
    const auto centre = a.getCentre();
    const float unit = std::min(a.getWidth(), a.getHeight());
    const float r0 = unit * (0.2f + 0.05f * d.swell + 0.02f * d.pulse);
    // Inner glow disc.
    juce::ColourGradient disc(c[0].withRotatedHue(d.hue).withAlpha(alpha * (0.35f + 0.4f * d.swell)), centre,
                              juce::Colours::transparentBlack, centre.translated(r0 * 1.2f, 0), true);
    g.setGradientFill(disc);
    g.fillEllipse(juce::Rectangle<float>(r0 * 2.4f, r0 * 2.4f).withCentre(centre));
    const int spokes = 120;
    for (int i = 0; i < spokes; ++i) {
        const float pos = static_cast<float>(i < spokes / 2 ? i : spokes - 1 - i) / (spokes / 2);
        const float v = band(f, pos);
        const float ang = kTwoPi * static_cast<float>(i) / spokes + static_cast<float>(d.phase) * 0.1f;
        const float len = r0 * (0.08f + 0.9f * v * v);
        const juce::Point<float> dir(std::cos(ang), std::sin(ang));
        const auto col = pick(c, static_cast<float>(i) / spokes, d.hue);
        g.setColour(col.withAlpha(alpha * 0.25f));
        g.drawLine({centre + dir * r0, centre + dir * (r0 + len * 1.15f)}, unit * 0.012f);
        g.setColour(col.brighter(0.3f).withAlpha(alpha));
        g.drawLine({centre + dir * r0, centre + dir * (r0 + len)}, unit * 0.0045f);
    }
    // The pulse: a ring expanding from the halo on each hit.
    if (d.pulse > 0.02f) {
        const float rr = r0 * (1.f + (1.f - d.pulse) * 1.4f);
        g.setColour(c[2].withRotatedHue(d.hue).brighter(0.5f).withAlpha(alpha * d.pulse * 0.8f));
        g.drawEllipse(juce::Rectangle<float>(rr * 2, rr * 2).withCentre(centre), unit * 0.006f);
    }
    g.setColour(c[1].withRotatedHue(d.hue).brighter(0.5f).withAlpha(alpha * 0.9f));
    g.drawEllipse(juce::Rectangle<float>(r0 * 2, r0 * 2).withCentre(centre), unit * 0.004f);
}

void waves(juce::Graphics& g, juce::Rectangle<float> a, const ynot::VisualFrame& f, const ynot::SceneDrive& d,
           const SceneColours& c, float alpha) {
    const int layers = 5;
    for (int k = 0; k < layers; ++k) {
        const float kk = static_cast<float>(k);
        const float e = band(f, (kk + 0.5f) / layers);
        const float base = a.getY() + a.getHeight() * (0.45f + 0.1f * kk);
        const float amp = a.getHeight() * (0.03f + 0.1f * e + 0.03f * d.pulse);
        juce::Path p;
        p.startNewSubPath(a.getX(), a.getBottom());
        const int steps = 80;
        for (int s = 0; s <= steps; ++s) {
            const float x01 = static_cast<float>(s) / steps;
            const float ph = static_cast<float>(d.phase) * (0.6f + 0.25f * kk);
            const float y = base + amp * (std::sin(x01 * kTwoPi * (1.f + 0.4f * kk) + ph) + 0.4f * std::sin(x01 * kTwoPi * 3.1f - ph * 1.3f));
            p.lineTo(a.getX() + a.getWidth() * x01, y);
        }
        p.lineTo(a.getRight(), a.getBottom());
        p.closeSubPath();
        const auto col = pick(c, kk / layers, d.hue);
        g.setGradientFill(juce::ColourGradient(col.brighter(0.3f).withAlpha(alpha * 0.75f), a.getX(), base - amp,
                                               col.darker(1.5f).withAlpha(alpha * 0.9f), a.getX(), a.getBottom(), false));
        g.fillPath(p);
    }
}
}  // namespace

SceneColours sceneColours(const std::array<uint32_t, 3>& rgb) {
    return {juce::Colour(0xff000000 | rgb[0]), juce::Colour(0xff000000 | rgb[1]), juce::Colour(0xff000000 | rgb[2])};
}

void drawScene(juce::Graphics& g, juce::Rectangle<float> area, ynot::VisualScene scene, const ynot::VisualFrame& f,
               const ynot::SceneDrive& d, const SceneColours& c, float alpha) {
    juce::Graphics::ScopedSaveState save(g);
    g.reduceClipRegion(area.toNearestInt());
    background(g, area, c, d, alpha);
    switch (scene) {
        case ynot::VisualScene::Particles: particles(g, area, f, d, c, alpha); break;
        case ynot::VisualScene::Ribbons: ribbons(g, area, f, d, c, alpha); break;
        case ynot::VisualScene::Tunnel: tunnel(g, area, f, d, c, alpha); break;
        case ynot::VisualScene::Hyperspace: hyperspace(g, area, f, d, c, alpha); break;
        case ynot::VisualScene::Halo: halo(g, area, f, d, c, alpha); break;
        case ynot::VisualScene::Waves: waves(g, area, f, d, c, alpha); break;
    }
    if (d.pulse > 0.01f) {  // the hit: a quick flash of light
        g.setColour(c[2].withRotatedHue(d.hue).brighter(1.f).withAlpha(alpha * 0.1f * d.pulse));
        g.fillRect(area);
    }
}

}  // namespace ynotapp
