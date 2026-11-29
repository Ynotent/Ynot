#include "VideoRenderer.h"

#include "SceneVisualizer.h"

#include "MovieReader.h"

#include <cmath>
#include <mutex>

namespace ynotapp {

namespace {
juce::Colour col(uint32_t argb) { return juce::Colour(argb); }
float ease(float x) { return x * x * (3 - 2 * x); }
}  // namespace

bool isVideoMediaFile(const juce::File& f) { return isVideoPhotoFile(f) || isVideoFile(f); }

bool isVideoPhotoFile(const juce::File& f) {
    return f.hasFileExtension("jpg;jpeg;png;gif") && f.existsAsFile();
}

VideoRenderer::VideoRenderer(const ynot::VideoEdit& edit, const ynot::VisualAnalysis& analysis,
                             const juce::File& mediaDir, double /*barSeconds*/, int width, int height)
    : edit_(edit), a_(analysis), mediaDir_(mediaDir), w_(width), h_(height),
      look_(ynot::findVideoLook(edit.lookId) ? *ynot::findVideoLook(edit.lookId) : ynot::videoLooks().front()),
      grader_(look_, width, height) {
    double level = 0;
    for (const auto& f : a_.frames) level += f.level;
    level /= std::max<size_t>(1, a_.frames.size());
    pal_ = ynot::paletteForSong(a_.key, level);
    for (const auto& c : edit_.clips)
        if (!c.color.isNeutral()) correctors_[c.id] = std::make_unique<ynot::ColorCorrector>(c.color);
    layer_ = juce::Image(juce::Image::ARGB, w_, h_, true, juce::SoftwareImageType());
    bool scenes = false;
    for (const auto& c : edit_.clips) scenes = scenes || (c.kind == ynot::VideoClipKind::Visualizer && c.style >= 3);
    if (scenes) drives_ = ynot::driveForSection(a_, static_cast<ynot::VisualSync>(std::clamp(edit_.visualSync, 0, ynot::kVisualSyncCount - 1)));
    if (edit_.visualColours[0] || edit_.visualColours[1] || edit_.visualColours[2]) {
        sceneColours_ = sceneColours(edit_.visualColours);
    } else {
        sceneColours_ = {col(pal_.primary), col(pal_.secondary), col(pal_.primary).withRotatedHue(0.5f)};
    }
}

const ynot::VisualFrame& VideoRenderer::vf(int frame) const {
    // Analysis runs at the edit's fps; clamp at the ends.
    if (a_.frames.empty()) return empty_;
    return a_.frames[static_cast<size_t>(std::clamp(frame, 0, static_cast<int>(a_.frames.size()) - 1))];
}

namespace {
// Decoded photos shared by every renderer (the editor rebuilds its renderer on each edit),
// keyed by file and size, bounded so a long session doesn't grow without limit.
std::mutex cacheLock;
std::map<juce::String, juce::Image> photoCache;
}  // namespace

const juce::Image* VideoRenderer::photo(const std::string& name) {
    if (name.empty()) return nullptr;
    auto it = photos_.find(name);
    if (it == photos_.end()) {
        const auto file = mediaDir_.getChildFile(name);
        const juce::String key = file.getFullPathName() + "|" + juce::String(file.getLastModificationTime().toMilliseconds()) +
                                 "|" + juce::String(std::max(w_, h_));
        {
            std::lock_guard<std::mutex> lock(cacheLock);
            if (auto c = photoCache.find(key); c != photoCache.end()) {
                it = photos_.emplace(name, c->second).first;
                return it->second.isValid() ? &it->second : nullptr;
            }
        }
        juce::Image img = juce::ImageFileFormat::loadFrom(file);
        if (img.isValid()) {
            // Keep enough detail for a 1.4x push-in at the output size, no more.
            const float maxSide = 1.5f * static_cast<float>(std::max(w_, h_));
            const float s = std::min(1.f, maxSide / static_cast<float>(std::max(img.getWidth(), img.getHeight())));
            if (s < 1.f)
                img = img.rescaled(std::max(1, static_cast<int>(img.getWidth() * s)),
                                   std::max(1, static_cast<int>(img.getHeight() * s)), juce::Graphics::highResamplingQuality);
            img = img.convertedToFormat(juce::Image::ARGB);
        }
        {
            std::lock_guard<std::mutex> lock(cacheLock);
            if (photoCache.size() > 64) photoCache.clear();
            photoCache[key] = img;
        }
        it = photos_.emplace(name, img).first;
    }
    return it->second.isValid() ? &it->second : nullptr;
}

VideoRenderer::~VideoRenderer() = default;

void VideoRenderer::drawMovie(juce::Graphics& g, const ynot::VideoClip& c, double local, double t, int frame,
                              float extraZoom) {
    auto it = movies_.find(c.media);
    if (it == movies_.end()) {
        juce::String err;
        it = movies_.emplace(c.media, openMovie(mediaDir_.getChildFile(c.media), err)).first;
    }
    if (!it->second || !it->second->frameAt(c.movieTimeAt(t, edit_.songStart), movieFrame_)) {
        drawGradient(g, c, frame);
        return;
    }
    drawCover(g, movieFrame_, c, local, frame, extraZoom);
}

void VideoRenderer::drawPhoto(juce::Graphics& g, const ynot::VideoClip& c, double local, int frame, float extraZoom) {
    const auto* img = photo(c.media);
    if (!img) {
        drawGradient(g, c, frame);
        return;
    }
    drawCover(g, *img, c, local, frame, extraZoom);
}

void VideoRenderer::drawCover(juce::Graphics& g, const juce::Image& image, const ynot::VideoClip& c, double local,
                              int frame, float extraZoom) {
    const auto* img = &image;
    const float p = ease(static_cast<float>(std::clamp(local / std::max(1e-3, c.duration), 0.0, 1.0)));
    const auto& m = c.move;
    float zoom = m.startZoom + (m.endZoom - m.startZoom) * p;
    float ox = m.startX + (m.endX - m.startX) * p, oy = m.startY + (m.endY - m.startY) * p;
    // The look's handheld drift and beat punch on top of the clip's own move.
    const auto cam = ynot::handheld(look_, static_cast<double>(frame) / edit_.fps);
    zoom *= (1.f + ynot::beatPunch(look_, a_, frame)) * extraZoom;
    ox += cam.x;
    oy += cam.y;
    const float iw = static_cast<float>(img->getWidth()), ih = static_cast<float>(img->getHeight());
    const float scale = std::max(w_ / iw, h_ / ih) * zoom;
    const auto t = juce::AffineTransform::translation(-iw / 2, -ih / 2)
                       .scaled(scale)
                       .rotated(cam.rotation)
                       .translated(w_ / 2.f + ox * w_, h_ / 2.f + oy * h_);
    g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
    g.drawImageTransformed(*img, t);
}

void VideoRenderer::drawGradient(juce::Graphics& g, const ynot::VideoClip& c, int frame) {
    const auto& f = vf(frame);
    const float tt = static_cast<float>(frame) / static_cast<float>(edit_.fps);
    const auto bg = col(pal_.background), a = col(pal_.primary), b = col(pal_.secondary);
    g.fillAll(bg);
    // Slow-moving light blobs that swell with the music.
    for (int i = 0; i < 3; ++i) {
        const float ph = tt * (0.07f + 0.03f * i) + i * 2.1f + static_cast<float>(c.style);
        const float x = w_ * (0.5f + 0.35f * std::sin(ph)), y = h_ * (0.5f + 0.3f * std::cos(ph * 1.3f));
        const float r = std::max(w_, h_) * (0.35f + 0.15f * f.level + 0.08f * f.beat);
        juce::ColourGradient grad((i % 2 ? b : a).withAlpha(0.55f), x, y, bg.withAlpha(0.f), x + r, y, true);
        g.setGradientFill(grad);
        g.fillEllipse(x - r, y - r, 2 * r, 2 * r);
    }
}

void VideoRenderer::drawVisualizer(juce::Graphics& g, juce::Rectangle<float> area, int style, int frame, float alpha) {
    const auto& f = vf(frame);
    if (style >= 3) {  // a full-frame scene (Visualizer Studio)
        const auto scene = static_cast<ynot::VisualScene>(std::clamp(style - 3, 0, ynot::kVisualSceneCount - 1));
        const ynot::SceneDrive d = drives_.empty() ? ynot::SceneDrive{}
                                                   : drives_[static_cast<size_t>(std::clamp(frame, 0, static_cast<int>(drives_.size()) - 1))];
        drawScene(g, juce::Rectangle<float>(0, 0, static_cast<float>(w_), static_cast<float>(h_)), scene, f, d, sceneColours_, alpha);
        return;
    }
    const auto a = col(pal_.primary).withMultipliedAlpha(alpha), b = col(pal_.secondary).withMultipliedAlpha(alpha);
    if (style == 1) {  // waveform line, glowing
        juce::Path p;
        const auto n = f.wave.size();
        for (size_t i = 0; i < n; ++i) {
            const float x = area.getX() + area.getWidth() * static_cast<float>(i) / static_cast<float>(n - 1);
            const float y = area.getCentreY() - f.wave[i] * area.getHeight() * 0.45f * (0.6f + f.level);
            if (i == 0) p.startNewSubPath(x, y);
            else p.lineTo(x, y);
        }
        const float thick = std::max(2.f, area.getHeight() * 0.012f);
        g.setColour(a.withMultipliedAlpha(0.25f));
        g.strokePath(p, juce::PathStrokeType(thick * 5, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(b);
        g.strokePath(p, juce::PathStrokeType(thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        return;
    }
    if (style == 2) {  // radial ring pulsing on the beat
        const float cx = area.getCentreX(), cy = area.getCentreY();
        const float r0 = std::min(area.getWidth(), area.getHeight()) * (0.22f + 0.04f * f.beat);
        const int n = ynot::kVisualizerBands * 2;
        for (int i = 0; i < n; ++i) {
            const float v = f.bands[static_cast<size_t>(i < ynot::kVisualizerBands ? i : n - 1 - i)];
            const float ang = static_cast<float>(i) / n * juce::MathConstants<float>::twoPi;
            const float len = r0 * (0.15f + 0.9f * v * v);
            const float x0 = cx + std::cos(ang) * r0, y0 = cy + std::sin(ang) * r0;
            const float x1 = cx + std::cos(ang) * (r0 + len), y1 = cy + std::sin(ang) * (r0 + len);
            g.setColour(a.interpolatedWith(b, static_cast<float>(i) / n));
            g.drawLine(x0, y0, x1, y1, std::max(2.f, r0 * 0.05f));
        }
        g.setColour(b.withMultipliedAlpha(0.8f));
        g.drawEllipse(cx - r0, cy - r0, 2 * r0, 2 * r0, std::max(1.5f, r0 * 0.015f));
        return;
    }
    // Bars (mirrored around the centre for a balanced, modern look).
    const int n = ynot::kVisualizerBands;
    const float gap = area.getWidth() / (n * 2) * 0.25f;
    const float bw = area.getWidth() / (n * 2) - gap;
    for (int i = 0; i < n * 2; ++i) {
        const int band = i < n ? n - 1 - i : i - n;
        const float v = f.bands[static_cast<size_t>(band)];
        const float hgt = area.getHeight() * (0.04f + 0.96f * v * v);
        const float x = area.getX() + i * (bw + gap);
        g.setGradientFill(juce::ColourGradient(b, x, area.getBottom(), a, x, area.getBottom() - hgt, false));
        g.fillRoundedRectangle(x, area.getBottom() - hgt, bw, hgt, bw * 0.4f);
    }
}

void VideoRenderer::drawTitle(juce::Graphics& g, const ynot::VideoClip& c, double local, float alpha) {
    // Lower-left title, kinetic: slides up and fades in, holds, fades out.
    const float inP = ease(static_cast<float>(std::clamp(local / 0.6, 0.0, 1.0)));
    const float outP = ease(static_cast<float>(std::clamp((c.duration - local) / 0.5, 0.0, 1.0)));
    const float a = alpha * std::min(inP, outP);
    if (a <= 0.01f) return;
    const float unit = static_cast<float>(std::min(w_, h_));
    const float x = w_ * 0.07f;
    // With captions in the lower third, the title moves to the top so they never collide.
    const bool captionsLow = edit_.showCaptions && !edit_.captions.empty() && edit_.captionStyle.position == 0;
    float y = h_ * (captionsLow ? 0.08f : h_ > w_ ? 0.72f : 0.70f) + (1 - inP) * unit * 0.03f;
    const float big = unit * 0.085f, small = unit * 0.042f;
    g.setColour(col(pal_.primary).withAlpha(a));
    g.fillRect(x, y - big * 0.15f, unit * 0.012f, big * 1.25f + (c.subtext.empty() ? 0 : small * 1.2f));
    const float tx = x + unit * 0.035f;
    g.setColour(juce::Colours::black.withAlpha(0.35f * a));  // soft shadow for legibility on any shot
    g.setFont(juce::FontOptions(big, juce::Font::bold));
    g.drawText(juce::String(c.text).toUpperCase(), juce::Rectangle<float>(tx + 3, y + 3, w_ * 0.86f, big * 1.2f),
               juce::Justification::centredLeft, true);
    g.setColour(col(pal_.text).withAlpha(a));
    g.drawText(juce::String(c.text).toUpperCase(), juce::Rectangle<float>(tx, y, w_ * 0.86f, big * 1.2f),
               juce::Justification::centredLeft, true);
    if (!c.subtext.empty()) {
        y += big * 1.2f;
        g.setFont(juce::FontOptions(small));
        g.setColour(col(pal_.text).withAlpha(0.85f * a));
        g.drawText(c.subtext, juce::Rectangle<float>(tx, y, w_ * 0.86f, small * 1.3f), juce::Justification::centredLeft, true);
    }
}

// Captions: the line being sung, laid out in rows, animated per the style.
void VideoRenderer::drawCaptions(juce::Graphics& g, double t) {
    const auto [li, wi] = ynot::activeCaption(edit_.captions, t);
    if (li < 0) return;
    const auto& line = edit_.captions[static_cast<size_t>(li)];
    const auto& st = edit_.captionStyle;
    const float unit = static_cast<float>(std::min(w_, h_));
    const bool pop = st.animation == ynot::CaptionAnimation::WordPop;
    float size = unit * st.size * (pop ? 1.6f : 1.f);
    juce::Font font(juce::FontOptions(juce::String(st.font), size, st.bold ? juce::Font::bold : juce::Font::plain));
    // Fade the whole line in and out.
    const double fadeIn = std::clamp((t - (line.start() - 0.15)) / 0.15, 0.0, 1.0);
    const double fadeOut = std::clamp((line.end() + 0.25 - t) / 0.25, 0.0, 1.0);
    const float lineAlpha = static_cast<float>(std::min(fadeIn, fadeOut));
    struct Placed {
        juce::String text;
        float x, y, w;
        int index;
    };
    std::vector<Placed> placed;
    const float maxW = w_ * 0.86f, space = juce::GlyphArrangement::getStringWidth(font, " ");
    std::vector<std::vector<Placed>> rows(1);
    float rowW = 0;
    for (size_t i = 0; i < line.words.size(); ++i) {
        if (pop && static_cast<int>(i) != std::max(0, wi)) continue;
        juce::String word(line.words[i].text);
        if (st.uppercase) word = word.toUpperCase();
        const float ww = juce::GlyphArrangement::getStringWidth(font, word);
        if (rowW > 0 && rowW + space + ww > maxW) {
            rows.emplace_back();
            rowW = 0;
        }
        rows.back().push_back({word, rowW + (rowW > 0 ? space : 0), 0, ww, static_cast<int>(i)});
        rowW += (rowW > 0 ? space : 0) + ww;
    }
    const float lineH = size * 1.2f;
    const float blockH = lineH * static_cast<float>(rows.size());
    const float centreY = st.position == 2 ? h_ * 0.16f : st.position == 1 ? h_ * 0.5f : h_ * (h_ > w_ ? 0.74f : 0.8f);
    float y = centreY - blockH / 2;
    for (auto& row : rows) {
        const float rw = row.empty() ? 0 : row.back().x + row.back().w;
        const float x0 = (w_ - rw) / 2;
        for (auto& p : row) {
            p.x += x0;
            p.y = y;
            placed.push_back(p);
        }
        y += lineH;
    }
    if (placed.empty()) return;
    if (st.box) {
        float l = 1e9f, r = -1e9f;
        for (const auto& p : placed) {
            l = std::min(l, p.x);
            r = std::max(r, p.x + p.w);
        }
        g.setColour(juce::Colours::black.withAlpha(0.55f * lineAlpha));
        g.fillRoundedRectangle(l - size * 0.4f, centreY - blockH / 2 - size * 0.15f, r - l + size * 0.8f, blockH + size * 0.3f, size * 0.3f);
    }
    const auto base = col(st.color), hi = col(st.highlight);
    for (const auto& p : placed) {
        const auto& word = line.words[static_cast<size_t>(p.index)];
        const bool sung = t >= word.end, current = p.index == wi;
        if (st.animation == ynot::CaptionAnimation::Typewriter && t < word.start) continue;
        juce::Colour c = base;
        float scale = 1.f, dy = 0;
        const float wordP = static_cast<float>(std::clamp((t - word.start) / std::max(0.05, word.end - word.start), 0.0, 1.0));
        switch (st.animation) {
            case ynot::CaptionAnimation::Karaoke: c = (sung || current) ? hi : base; break;
            case ynot::CaptionAnimation::WordPop: c = hi; scale = 0.85f + 0.15f * ease(std::min(1.f, wordP * 4.f)); break;
            case ynot::CaptionAnimation::LineFade: c = current ? base.interpolatedWith(hi, 0.6f) : base; break;
            case ynot::CaptionAnimation::Typewriter: c = current ? hi : base; break;
            case ynot::CaptionAnimation::Bounce:
                c = (sung || current) ? hi : base;
                if (current) dy = -size * 0.18f * std::sin(std::min(1.f, wordP * 2.f) * juce::MathConstants<float>::pi);
                break;
        }
        juce::GlyphArrangement ga;
        ga.addLineOfText(font, p.text, 0, 0);
        juce::Path path;
        ga.createPath(path);
        const auto at = juce::AffineTransform::scale(scale, scale, p.w / 2, -size * 0.35f).translated(p.x, p.y + size + dy);
        path.applyTransform(at);
        if (st.outline) {
            g.setColour(juce::Colours::black.withAlpha(0.35f * lineAlpha));
            g.fillPath(path, juce::AffineTransform::translation(size * 0.04f, size * 0.06f));  // soft drop shadow
            g.setColour(juce::Colours::black.withAlpha(0.8f * lineAlpha));
            g.strokePath(path, juce::PathStrokeType(std::max(1.f, size * 0.07f), juce::PathStrokeType::curved,
                                                    juce::PathStrokeType::rounded));
        }
        g.setColour(c.withMultipliedAlpha(lineAlpha));
        g.fillPath(path);
    }
}

void VideoRenderer::drawClip(juce::Graphics& g, const ynot::VideoClip& c, double local, double t, int frame,
                             float alpha, float extraZoom) {
    if (alpha <= 0.001f) return;
    // Each clip draws into its own layer so its colour correction only touches it.
    auto it = correctors_.find(c.id);
    const bool layered = it != correctors_.end() || alpha < 0.999f;
    juce::Image* target = nullptr;
    std::unique_ptr<juce::Graphics> lg;
    if (layered) {
        layer_.clear(layer_.getBounds());
        lg = std::make_unique<juce::Graphics>(layer_);
        target = &layer_;
    }
    juce::Graphics& dg = layered ? *lg : g;
    switch (c.kind) {
        case ynot::VideoClipKind::Photo: drawPhoto(dg, c, local, frame, extraZoom); break;
        case ynot::VideoClipKind::Movie: drawMovie(dg, c, local, t, frame, extraZoom); break;
        case ynot::VideoClipKind::Gradient: drawGradient(dg, c, frame); break;
        case ynot::VideoClipKind::Visualizer:
            if (c.lane == 0 && c.style < 3) drawGradient(dg, c, frame);
            drawVisualizer(dg, juce::Rectangle<float>(0, 0, static_cast<float>(w_), static_cast<float>(h_)).reduced(w_ * 0.08f, h_ * 0.25f),
                           c.style, frame, 1.f);
            break;
        case ynot::VideoClipKind::Title: drawTitle(dg, c, local, 1.f); break;
    }
    if (layered) {
        lg.reset();
        if (it != correctors_.end()) {
            juce::Image::BitmapData bd(*target, juce::Image::BitmapData::readWrite);
            it->second->applyToFrame(bd.data, w_, h_, bd.lineStride, threads_);
        }
        g.setOpacity(alpha * c.opacity);
        g.drawImageAt(*target, 0, 0);
        g.setOpacity(1.f);
    }
}

void VideoRenderer::render(int frame, juce::Image& out) {
    const double t = static_cast<double>(frame) / edit_.fps;
    {
        juce::Graphics g(out);
        g.fillAll(juce::Colours::black);
        const auto story = edit_.storyline();
        const ynot::VideoClip* cur = nullptr;
        const ynot::VideoClip* prev = nullptr;
        for (size_t i = 0; i < story.size(); ++i)
            if (t >= story[i]->start && t < story[i]->start + story[i]->duration) {
                cur = story[i];
                prev = i > 0 ? story[i - 1] : nullptr;
            }
        if (!cur && !story.empty() && t >= story.back()->start) cur = story.back();
        if (cur) {
            const double local = t - cur->start;
            const double tr = std::min(cur->transitionSec, cur->duration * 0.5);
            const float p = tr > 0 ? static_cast<float>(std::clamp(local / tr, 0.0, 1.0)) : 1.f;
            const std::string& kind = cur->transition;
            if (prev && p < 1.f && kind == "cross") {
                drawClip(g, *prev, t - prev->start, t, frame, 1.f, 1.f);
                drawClip(g, *cur, local, t, frame, ease(p), 1.f);
            } else if (prev && p < 1.f && kind == "dip") {
                if (p < 0.5f) drawClip(g, *prev, t - prev->start, t, frame, 1.f - p * 2.f, 1.f);
                else drawClip(g, *cur, local, t, frame, (p - 0.5f) * 2.f, 1.f);
            } else if (p < 1.f && kind == "zoom") {
                drawClip(g, *cur, local, t, frame, 1.f, 1.f + 0.25f * (1.f - ease(p)));
            } else {
                drawClip(g, *cur, local, t, frame, 1.f, 1.f);
            }
            if (p < 1.f && kind == "flash") {
                g.setColour(juce::Colours::white.withAlpha(0.85f * (1.f - ease(p))));
                g.fillAll();
            }
        }
        // Connected clips, lowest lane first.
        std::vector<const ynot::VideoClip*> above;
        for (const auto& c : edit_.clips)
            if (c.lane > 0 && t >= c.start && t < c.start + c.duration) above.push_back(&c);
        std::stable_sort(above.begin(), above.end(), [](auto* x, auto* y) { return x->lane < y->lane; });
        for (const auto* c : above) {
            const double local = t - c->start;
            const float fade = c->kind == ynot::VideoClipKind::Title ? 1.f
                               : static_cast<float>(std::clamp(std::min(local, c->duration - local) / 0.25, 0.0, 1.0));
            if (c->kind == ynot::VideoClipKind::Photo || c->kind == ynot::VideoClipKind::Movie) {  // picture-in-picture
                juce::Graphics::ScopedSaveState s(g);
                g.reduceClipRegion(juce::Rectangle<int>(w_ / 5, h_ / 5, w_ * 3 / 5, h_ * 3 / 5));
                g.addTransform(juce::AffineTransform::scale(0.6f, 0.6f, w_ / 2.f, h_ / 2.f));
                drawClip(g, *c, local, t, frame, fade, 1.f);
            } else if (c->kind == ynot::VideoClipKind::Visualizer) {
                drawVisualizer(g, juce::Rectangle<float>(0, 0, static_cast<float>(w_), static_cast<float>(h_)).reduced(w_ * 0.08f, h_ * 0.25f),
                               c->style, frame, fade * c->opacity);
            } else {
                drawClip(g, *c, local, t, frame, fade, 1.f);
            }
        }
        // Spectrum along the bottom, over everything.
        if (edit_.visualizerOverlay) {
            const float hh = h_ * (h_ > w_ ? 0.09f : 0.12f);
            drawVisualizer(g, juce::Rectangle<float>(w_ * 0.06f, h_ * 0.9f - hh, w_ * 0.88f, hh), 0, frame, 0.85f);
        }
    }
    // The look: grade, lens and film.
    {
        juce::Image::BitmapData bd(out, juce::Image::BitmapData::readWrite);
        grader_.apply(bd.data, bd.lineStride, frame, vf(frame), threads_);
    }
    // Captions go on top of the look, so text stays crisp and its colours exact.
    if (edit_.showCaptions && !edit_.captions.empty()) {
        juce::Graphics g(out);
        drawCaptions(g, t);
    }
}

juce::Image VideoRenderer::render(int frame) {
    juce::Image img(juce::Image::ARGB, w_, h_, false, juce::SoftwareImageType());
    render(frame, img);
    return img;
}

}  // namespace ynotapp
