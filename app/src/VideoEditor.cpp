#include "VideoEditor.h"

#include "ynot/visual_scenes.hpp"

#include "AiVideoPanel.h"
#include "LyricsRecognizer.h"
#include "MovieReader.h"
#include "VideoRenderer.h"
#include "VideoWriter.h"
#include "ynot/library_folder.hpp"

#include <cmath>

namespace ynotapp {

namespace {

juce::String timecode(double t, int fps) {
    const int total = static_cast<int>(std::floor(t * fps + 1e-6));
    const int f = total % fps, s = (total / fps) % 60, m = total / fps / 60;
    return juce::String::formatted("%02d:%02d:%02d", m, s, f);
}

struct FormatChoice {
    const char* name;
    int w, h;
};
const FormatChoice kFormats[] = {
    {"Vertical 9:16 (TikTok, Reels, Shorts) 1080x1920", 1080, 1920},
    {"Square 1:1 (Instagram feed) 1080x1080", 1080, 1080},
    {"Portrait 4:5 (Instagram) 1080x1350", 1080, 1350},
    {"Wide 16:9 (YouTube) 1920x1080", 1920, 1080},
    {"Wide 4K 16:9 (YouTube) 3840x2160", 3840, 2160},
    {"Vertical 4K 9:16 2160x3840", 2160, 3840},
    {"Wide 5K 16:9 5120x2880 (HEVC or ProRes)", 5120, 2880},
    {"Vertical 5K 9:16 2880x5120 (HEVC or ProRes)", 2880, 5120},
    {"Wide 6K 16:9 6144x3456 (HEVC or ProRes)", 6144, 3456},
    {"Vertical 6K 9:16 3456x6144 (HEVC or ProRes)", 3456, 6144},
};

juce::String clipLabel(const ynot::VideoClip& c) {
    switch (c.kind) {
        case ynot::VideoClipKind::Photo: return juce::File(juce::String(c.media)).getFileNameWithoutExtension();
        case ynot::VideoClipKind::Movie:
            return juce::File(juce::String(c.media)).getFileNameWithoutExtension() + (c.synced ? "  (synced)" : "");
        case ynot::VideoClipKind::Visualizer:
            if (c.style >= 3) return juce::String("Visualizer: ") + ynot::visualSceneName(static_cast<ynot::VisualScene>(std::min(c.style - 3, ynot::kVisualSceneCount - 1)));
            return juce::String("Visualizer: ") + (c.style == 1 ? "Wave" : c.style == 2 ? "Ring" : "Bars");
        case ynot::VideoClipKind::Gradient: return "Gradient";
        case ynot::VideoClipKind::Title: return "Title: " + juce::String(c.text);
    }
    return {};
}

}  // namespace

// ================================================================== colour wheel

// A hue/amount puck in a colour circle plus a brightness slider, like a grading panel.
class VideoEditor::ColorWheelControl : public juce::Component {
public:
    ColorWheelControl(const Theme& t, juce::String name) : theme_(t), name_(std::move(name)) {
        bright_.setSliderStyle(juce::Slider::LinearVertical);
        bright_.setRange(-1, 1, 0.01);
        bright_.setDoubleClickReturnValue(true, 0);
        bright_.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        bright_.setTooltip(name_ + " brightness (double-click to reset)");
        bright_.onValueChange = [this] {
            if (updating_) return;
            wheel_.brightness = static_cast<float>(bright_.getValue());
            if (onChange) onChange(wheel_, false);
        };
        bright_.onDragEnd = [this] { if (onChange) onChange(wheel_, true); };
        addAndMakeVisible(bright_);
    }
    std::function<void(const ynot::ColorWheel&, bool done)> onChange;
    void set(const ynot::ColorWheel& w) {
        wheel_ = w;
        updating_ = true;
        bright_.setValue(w.brightness, juce::dontSendNotification);
        updating_ = false;
        repaint();
    }
    void resized() override {
        auto r = getLocalBounds();
        r.removeFromTop(16);
        bright_.setBounds(r.removeFromRight(18));
        circle_ = r.toFloat().withSizeKeepingCentre(std::min(r.getWidth(), r.getHeight()) * 1.f,
                                                    std::min(r.getWidth(), r.getHeight()) * 1.f).reduced(3);
    }
    void paint(juce::Graphics& g) override {
        g.setColour(theme_.text);
        g.setFont(juce::FontOptions(theme_.bodySize - 2.f, juce::Font::bold));
        g.drawText(name_, getLocalBounds().removeFromTop(16), juce::Justification::centred);
        const auto c = circle_.getCentre();
        const float r = circle_.getWidth() / 2;
        // Hue ring as wedges, fading to grey at the centre.
        for (int i = 0; i < 72; ++i) {
            const float a0 = i / 72.f * juce::MathConstants<float>::twoPi, a1 = (i + 1.1f) / 72.f * juce::MathConstants<float>::twoPi;
            juce::Path p;
            p.startNewSubPath(c);
            // Arc angles start at 12 o'clock and run clockwise, like the puck: red at the top.
            p.addCentredArc(c.x, c.y, r, r, 0, a0, a1, false);
            p.closeSubPath();
            g.setColour(juce::Colour::fromHSV(i / 72.f, 0.55f, 0.75f, 1.f));
            g.fillPath(p);
        }
        g.setGradientFill(juce::ColourGradient(juce::Colour(0xff808080), c.x, c.y, juce::Colour(0x00808080), c.x + r, c.y, true));
        g.fillEllipse(circle_);
        g.setColour(theme_.border);
        g.drawEllipse(circle_, 1.f);
        const auto puck = puckPos();
        g.setColour(juce::Colours::white);
        g.drawEllipse(puck.x - 5, puck.y - 5, 10, 10, 2.f);
    }
    void mouseDown(const juce::MouseEvent& e) override { drag(e); }
    void mouseDrag(const juce::MouseEvent& e) override { drag(e); }
    void mouseUp(const juce::MouseEvent&) override { if (onChange) onChange(wheel_, true); }
    void mouseDoubleClick(const juce::MouseEvent&) override {
        wheel_.amount = 0;
        wheel_.hue = 0;
        repaint();
        if (onChange) onChange(wheel_, true);
    }

private:
    juce::Point<float> puckPos() const {
        const auto c = circle_.getCentre();
        const float r = circle_.getWidth() / 2;
        // Hue 0 (red) at the top, going clockwise.
        const float a = wheel_.hue / 360.f * juce::MathConstants<float>::twoPi;
        return {c.x + std::sin(a) * r * wheel_.amount, c.y - std::cos(a) * r * wheel_.amount};
    }
    void drag(const juce::MouseEvent& e) {
        if (!circle_.contains(e.position) && !e.mouseWasDraggedSinceMouseDown()) return;
        const auto c = circle_.getCentre();
        const float r = circle_.getWidth() / 2;
        const auto d = e.position - c;
        wheel_.amount = std::clamp(d.getDistanceFromOrigin() / r, 0.f, 1.f);
        float hue = std::atan2(d.x, -d.y) / juce::MathConstants<float>::twoPi * 360.f;
        if (hue < 0) hue += 360.f;
        wheel_.hue = hue;
        repaint();
        if (onChange) onChange(wheel_, false);
    }

    const Theme& theme_;
    juce::String name_;
    ynot::ColorWheel wheel_;
    juce::Slider bright_;
    juce::Rectangle<float> circle_;
    bool updating_ = false;
};

// ================================================================== curves

class VideoEditor::CurveEditor : public juce::Component {
public:
    explicit CurveEditor(const Theme& t) : theme_(t) {
        setTooltip("Luma curve: click to add a point, drag to shape, double-click a point to remove it");
    }
    std::function<void(const std::vector<std::pair<float, float>>&, bool done)> onChange;
    void set(std::vector<std::pair<float, float>> pts) {
        pts_ = std::move(pts);
        repaint();
    }
    void setTooltip(const juce::String&) {}
    void paint(juce::Graphics& g) override {
        const auto r = area();
        g.setColour(theme_.background);
        g.fillRect(r);
        g.setColour(theme_.border);
        for (int i = 1; i < 4; ++i) {
            g.drawVerticalLine(static_cast<int>(r.getX() + r.getWidth() * i / 4), r.getY(), r.getBottom());
            g.drawHorizontalLine(static_cast<int>(r.getY() + r.getHeight() * i / 4), r.getX(), r.getRight());
        }
        g.drawRect(r);
        ynot::ColorCorrection cc;
        cc.curve = pts_;
        juce::Path p;
        for (int i = 0; i <= 64; ++i) {
            const float x = i / 64.f;
            // The curve itself (evaluated through the corrector on a grey value).
            const auto out = ynot::applyCorrection(cc, {x, x, x});
            const auto pt = juce::Point<float>(r.getX() + x * r.getWidth(), r.getBottom() - out.g * r.getHeight());
            if (i == 0) p.startNewSubPath(pt);
            else p.lineTo(pt);
        }
        g.setColour(theme_.text);
        g.strokePath(p, juce::PathStrokeType(1.5f));
        for (const auto& [x, y] : pts_) {
            g.setColour(theme_.accent);
            g.fillEllipse(r.getX() + x * r.getWidth() - 4, r.getBottom() - y * r.getHeight() - 4, 8, 8);
        }
    }
    void mouseDown(const juce::MouseEvent& e) override {
        dragging_ = hit(e.position);
        if (dragging_ < 0) {
            pts_.push_back(toCurve(e.position));
            dragging_ = static_cast<int>(pts_.size()) - 1;
        }
        changed(false);
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        if (dragging_ < 0 || dragging_ >= static_cast<int>(pts_.size())) return;
        pts_[static_cast<size_t>(dragging_)] = toCurve(e.position);
        changed(false);
    }
    void mouseUp(const juce::MouseEvent&) override {
        dragging_ = -1;
        changed(true);
    }
    void mouseDoubleClick(const juce::MouseEvent& e) override {
        const int i = hit(e.position);
        if (i >= 0) pts_.erase(pts_.begin() + i);
        changed(true);
    }

private:
    juce::Rectangle<float> area() const { return getLocalBounds().toFloat().reduced(4); }
    std::pair<float, float> toCurve(juce::Point<float> p) const {
        const auto r = area();
        return {std::clamp((p.x - r.getX()) / r.getWidth(), 0.f, 1.f), std::clamp((r.getBottom() - p.y) / r.getHeight(), 0.f, 1.f)};
    }
    int hit(juce::Point<float> p) const {
        const auto r = area();
        for (size_t i = 0; i < pts_.size(); ++i)
            if (p.getDistanceFrom({r.getX() + pts_[i].first * r.getWidth(), r.getBottom() - pts_[i].second * r.getHeight()}) < 8)
                return static_cast<int>(i);
        return -1;
    }
    void changed(bool done) {
        repaint();
        if (onChange) onChange(pts_, done);
    }
    const Theme& theme_;
    std::vector<std::pair<float, float>> pts_;
    int dragging_ = -1;
};

// ================================================================== browser

class VideoEditor::Browser : public juce::Component, private juce::ListBoxModel {
public:
    explicit Browser(VideoEditor& o) : owner_(o) {
        list_.setModel(this);
        list_.setRowHeight(44);
        list_.setColour(juce::ListBox::backgroundColourId, o.theme_.background);
        addAndMakeVisible(list_);
        for (auto* b : {&append_, &insert_, &connect_}) {
            b->setWantsKeyboardFocus(false);
            addAndMakeVisible(*b);
        }
        append_.setTooltip("Add to the end of the storyline (E)");
        insert_.setTooltip("Insert into the storyline at the playhead (W)");
        connect_.setTooltip("Connect above the storyline at the playhead (Q)");
        append_.onClick = [this] { owner_.keyPressed(juce::KeyPress('e', 0, 'e')); };
        insert_.onClick = [this] { owner_.keyPressed(juce::KeyPress('w', 0, 'w')); };
        connect_.onClick = [this] { owner_.keyPressed(juce::KeyPress('q', 0, 'q')); };
        refresh();
    }
    void refresh() {
        photos_.clear();
        for (const auto& f : videoMediaDir(owner_.session_).findChildFiles(juce::File::findFiles, false))
            if (isVideoMediaFile(f)) photos_.push_back(f);
        std::sort(photos_.begin(), photos_.end(), [](auto& a, auto& b) { return a.getFileName() < b.getFileName(); });
        thumbs_.clear();
        list_.updateContent();
        if (list_.getSelectedRow() < 0) list_.selectRow(0);
        repaint();
    }
    // Rows: generators first, then photos.
    static constexpr int kGenerators = 6;
    int selectedRow() const { return list_.getSelectedRow(); }
    std::vector<juce::File> photos_;

    int getNumRows() override { return kGenerators + static_cast<int>(photos_.size()); }
    void paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool sel) override {
        const auto& th = owner_.theme_;
        if (sel) g.fillAll(th.surfaceRaised);
        auto r = juce::Rectangle<int>(0, 0, w, h).reduced(4);
        auto thumb = r.removeFromLeft(static_cast<int>(h * 1.4f));
        g.setColour(th.surface);
        g.fillRect(thumb);
        juce::String name, info;
        if (row < kGenerators) {
            const char* names[] = {"Visualizer: Bars", "Visualizer: Wave", "Visualizer: Ring", "Gradient", "Title",
                                   "Visualizer overlay"};
            name = names[row];
            info = row == 4 ? "Song title and artist" : row == 5 ? "Connected over the shots" : "Generator";
            g.setColour(th.primary.withAlpha(0.7f));
            g.fillRect(thumb.reduced(thumb.getWidth() / 4, thumb.getHeight() / 4));
        } else {
            const auto& f = photos_[static_cast<size_t>(row - kGenerators)];
            name = f.getFileNameWithoutExtension();
            const bool movie = isVideoFile(f);
            info = movie ? "Video  " + juce::String(durationOf(f), 1) + " s" : juce::String("Photo");
            auto it = thumbs_.find(f.getFullPathName());
            if (it == thumbs_.end()) {
                juce::Image img;
                if (movie) {
                    juce::String err;
                    if (auto r = openMovie(f, err)) r->frameAt(0.5, img);
                } else {
                    img = juce::ImageFileFormat::loadFrom(f);
                }
                if (img.isValid()) img = img.rescaled(thumb.getWidth(), thumb.getHeight(), juce::Graphics::mediumResamplingQuality);
                it = thumbs_.emplace(f.getFullPathName(), img).first;
            }
            if (it->second.isValid()) g.drawImage(it->second, thumb.toFloat(), juce::RectanglePlacement::fillDestination);
        }
        r.removeFromLeft(8);
        g.setColour(th.text);
        g.setFont(juce::FontOptions(th.bodySize - 1.f, juce::Font::bold));
        g.drawText(name, r.removeFromTop(h / 2 - 2), juce::Justification::bottomLeft, true);
        g.setColour(th.textMuted);
        g.setFont(juce::FontOptions(th.bodySize - 3.f));
        g.drawText(info, r, juce::Justification::topLeft, true);
    }
    void listBoxItemDoubleClicked(int, const juce::MouseEvent&) override { owner_.keyPressed(juce::KeyPress('e', 0, 'e')); }
    void resized() override {
        auto r = getLocalBounds();
        auto b = r.removeFromBottom(28);
        const int w = b.getWidth() / 3;
        append_.setBounds(b.removeFromLeft(w).reduced(2, 0));
        insert_.setBounds(b.removeFromLeft(w).reduced(2, 0));
        connect_.setBounds(b.reduced(2, 0));
        r.removeFromBottom(4);
        list_.setBounds(r);
    }

private:
    VideoEditor& owner_;
    juce::ListBox list_;
    juce::TextButton append_{"Append E"}, insert_{"Insert W"}, connect_{"Connect Q"};
    std::map<juce::String, juce::Image> thumbs_;
    std::map<juce::String, double> durations_;

public:
    double durationOf(const juce::File& f) {
        auto it = durations_.find(f.getFullPathName());
        if (it == durations_.end()) {
            juce::String err;
            auto r = openMovie(f, err);
            it = durations_.emplace(f.getFullPathName(), r ? r->duration : 0.0).first;
        }
        return it->second;
    }
};

// ================================================================== viewer

class VideoEditor::Viewer : public juce::Component {
public:
    explicit Viewer(VideoEditor& o) : owner_(o) {
        play_.setWantsKeyboardFocus(false);
        play_.onClick = [this] { owner_.togglePlay(); };
        addAndMakeVisible(play_);
    }
    void paint(juce::Graphics& g) override {
        g.fillAll(juce::Colours::black);
        const auto area = getLocalBounds().withTrimmedBottom(34).reduced(6).toFloat();
        if (owner_.preview_.isValid()) {
            const float s = std::min(area.getWidth() / owner_.edit_.width, area.getHeight() / owner_.edit_.height);
            const auto r = juce::Rectangle<float>(owner_.edit_.width * s, owner_.edit_.height * s).withCentre(area.getCentre());
            g.setImageResamplingQuality(juce::Graphics::mediumResamplingQuality);
            g.drawImage(owner_.preview_, r);
        } else {
            g.setColour(owner_.theme_.textMuted);
            g.drawText(owner_.section_ ? "Add a clip to start" : "Getting the song ready...", area, juce::Justification::centred);
        }
        auto bar = getLocalBounds().removeFromBottom(34).reduced(6, 4);
        g.setColour(owner_.theme_.text);
        g.setFont(juce::FontOptions(owner_.theme_.bodySize, juce::Font::bold));
        g.drawText(timecode(owner_.playhead_, owner_.edit_.fps) + "  /  " + timecode(owner_.edit_.duration, owner_.edit_.fps),
                   bar.withTrimmedLeft(90), juce::Justification::centredLeft);
    }
    void resized() override { play_.setBounds(getLocalBounds().removeFromBottom(34).reduced(6, 4).removeFromLeft(80)); }
    void update() {
        play_.setButtonText(owner_.playing_ ? "Pause" : "Play");
        repaint();
    }

private:
    VideoEditor& owner_;
    juce::TextButton play_{"Play"};
};

// ================================================================== inspector

class VideoEditor::Inspector : public juce::Component {
public:
    explicit Inspector(VideoEditor& o)
        : owner_(o), shadows_(o.theme_, "Shadows"), mids_(o.theme_, "Midtones"), highs_(o.theme_, "Highlights"),
          master_(o.theme_, "Global"), curve_(o.theme_) {
        auto& th = o.theme_;
        title_.setFont(juce::FontOptions(th.bodySize + 1.f, juce::Font::bold));
        title_.setColour(juce::Label::textColourId, th.text);
        content_.addAndMakeVisible(title_);
        transition_.addItemList({"Cut", "Cross dissolve", "Flash", "Zoom", "Dip to black"}, 1);
        transition_.onChange = [this] {
            const char* ids[] = {"cut", "cross", "flash", "zoom", "dip"};
            const int i = transition_.getSelectedItemIndex();
            if (i >= 0 && !updating_)
                edit([&](ynot::VideoClip& c) {
                    c.transition = ids[i];
                    if (c.transitionSec <= 0) c.transitionSec = 0.3;
                });
        };
        content_.addAndMakeVisible(transition_);
        setupSlider(duration_, "Duration", 0.1, 60, 0.01, [](ynot::VideoClip& c, double v) { c.duration = v; }, " s");
        setupSlider(startZoom_, "Zoom start", 1, 2, 0.01, [](ynot::VideoClip& c, double v) { c.move.startZoom = static_cast<float>(v); });
        setupSlider(endZoom_, "Zoom end", 1, 2, 0.01, [](ynot::VideoClip& c, double v) { c.move.endZoom = static_cast<float>(v); });
        setupSlider(pan_, "Pan", -0.15, 0.15, 0.005, [](ynot::VideoClip& c, double v) {
            c.move.startX = static_cast<float>(-v);
            c.move.endX = static_cast<float>(v);
        });
        sync_.setWantsKeyboardFocus(false);
        sync_.setTooltip("Lip sync: matches this video's own sound to the song, so the performance lines up "
                         "frame-accurately and stays locked when you move or trim the clip.");
        sync_.onClick = [this] { owner_.syncSelectedToSong(); };
        content_.addAndMakeVisible(sync_);
        setupSlider(sourceIn_, "Source start", 0, 600, 0.01, [](ynot::VideoClip& c, double v) {
            c.sourceIn = v;
            c.synced = false;  // set by hand: no longer locked to the song
        }, " s");
        for (auto* t : {&text_, &subtext_}) {
            t->onTextChange = [this] {
                if (updating_) return;
                edit([&](ynot::VideoClip& c) {
                    c.text = text_.getText().toStdString();
                    c.subtext = subtext_.getText().toStdString();
                }, false);
            };
            t->onFocusLost = [this] { owner_.change([](ynot::VideoEdit&) {}, false); };
            content_.addAndMakeVisible(*t);
        }
        text_.setTextToShowWhenEmpty("Title", th.textMuted);
        subtext_.setTextToShowWhenEmpty("Subtitle", th.textMuted);
        colorHeader_.setText("Color", juce::dontSendNotification);
        colorHeader_.setFont(juce::FontOptions(th.bodySize + 1.f, juce::Font::bold));
        colorHeader_.setColour(juce::Label::textColourId, th.text);
        content_.addAndMakeVisible(colorHeader_);
        auto wheel = [this](ColorWheelControl& w, ynot::ColorWheel ynot::ColorCorrection::*m) {
            w.onChange = [this, m](const ynot::ColorWheel& v, bool done) {
                edit([&](ynot::VideoClip& c) { c.color.*m = v; }, done);
            };
            content_.addAndMakeVisible(w);
        };
        wheel(master_, &ynot::ColorCorrection::master);
        wheel(shadows_, &ynot::ColorCorrection::shadowsWheel);
        wheel(mids_, &ynot::ColorCorrection::midtonesWheel);
        wheel(highs_, &ynot::ColorCorrection::highlightsWheel);
        setupSlider(exposure_, "Exposure", -3, 3, 0.01, [](ynot::VideoClip& c, double v) { c.color.exposure = static_cast<float>(v); });
        setupSlider(contrast_, "Contrast", -1, 1, 0.01, [](ynot::VideoClip& c, double v) { c.color.contrast = static_cast<float>(v); });
        setupSlider(saturation_, "Saturation", 0, 2, 0.01, [](ynot::VideoClip& c, double v) { c.color.saturation = static_cast<float>(v); }, "", 1.0);
        setupSlider(temperature_, "Temperature", -1, 1, 0.01, [](ynot::VideoClip& c, double v) { c.color.temperature = static_cast<float>(v); });
        setupSlider(tint_, "Tint", -1, 1, 0.01, [](ynot::VideoClip& c, double v) { c.color.tint = static_cast<float>(v); });
        setupSlider(highlights_, "Highlights", -1, 1, 0.01, [](ynot::VideoClip& c, double v) { c.color.highlights = static_cast<float>(v); });
        setupSlider(shadowsS_, "Shadows", -1, 1, 0.01, [](ynot::VideoClip& c, double v) { c.color.shadows = static_cast<float>(v); });
        curve_.onChange = [this](const std::vector<std::pair<float, float>>& pts, bool done) {
            edit([&](ynot::VideoClip& c) { c.color.curve = pts; }, done);
        };
        content_.addAndMakeVisible(curve_);
        resetColor_.onClick = [this] { edit([](ynot::VideoClip& c) { c.color = {}; }); };
        copyColor_.onClick = [this] {
            if (auto* c = owner_.selected()) clipboard_ = c->color;
        };
        pasteColor_.onClick = [this] {
            if (clipboard_) edit([this](ynot::VideoClip& c) { c.color = *clipboard_; });
        };
        for (auto* b : {&resetColor_, &copyColor_, &pasteColor_}) {
            b->setWantsKeyboardFocus(false);
            content_.addAndMakeVisible(*b);
        }
        empty_.setText("Select a clip in the timeline to adjust it.", juce::dontSendNotification);
        empty_.setColour(juce::Label::textColourId, th.textMuted);
        content_.addAndMakeVisible(empty_);
        viewport_.setViewedComponent(&content_, false);
        viewport_.setScrollBarsShown(true, false);
        addAndMakeVisible(viewport_);
    }

    void refresh() {
        const auto* c = owner_.selected();
        updating_ = true;
        const bool has = c != nullptr;
        for (auto* comp : content_.getChildren()) comp->setVisible(has);
        empty_.setVisible(!has);
        if (c) {
            title_.setText(clipLabel(*c), juce::dontSendNotification);
            const char* ids[] = {"cut", "cross", "flash", "zoom", "dip"};
            for (int i = 0; i < 5; ++i)
                if (c->transition == ids[i]) transition_.setSelectedItemIndex(i, juce::dontSendNotification);
            duration_.setValue(c->duration, juce::dontSendNotification);
            startZoom_.setValue(c->move.startZoom, juce::dontSendNotification);
            endZoom_.setValue(c->move.endZoom, juce::dontSendNotification);
            pan_.setValue(c->move.endX, juce::dontSendNotification);
            const bool movie = c->kind == ynot::VideoClipKind::Movie;
            sync_.setVisible(movie);
            sourceIn_.setVisible(movie);
            if (auto it = labelFor_.find(&sourceIn_); it != labelFor_.end()) it->second->setVisible(movie);
            sync_.setButtonText(c->synced ? juce::String("Synced to the song - Sync again") : juce::String("Sync to Song (lip sync)"));
            sourceIn_.setValue(c->sourceIn, juce::dontSendNotification);
            const bool title = c->kind == ynot::VideoClipKind::Title;
            text_.setVisible(title);
            subtext_.setVisible(title);
            if (!text_.hasKeyboardFocus(false)) text_.setText(c->text, false);
            if (!subtext_.hasKeyboardFocus(false)) subtext_.setText(c->subtext, false);
            master_.set(c->color.master);
            shadows_.set(c->color.shadowsWheel);
            mids_.set(c->color.midtonesWheel);
            highs_.set(c->color.highlightsWheel);
            exposure_.setValue(c->color.exposure, juce::dontSendNotification);
            contrast_.setValue(c->color.contrast, juce::dontSendNotification);
            saturation_.setValue(c->color.saturation, juce::dontSendNotification);
            temperature_.setValue(c->color.temperature, juce::dontSendNotification);
            tint_.setValue(c->color.tint, juce::dontSendNotification);
            highlights_.setValue(c->color.highlights, juce::dontSendNotification);
            shadowsS_.setValue(c->color.shadows, juce::dontSendNotification);
            curve_.set(c->color.curve);
        }
        updating_ = false;
        resized();
    }

    void resized() override {
        viewport_.setBounds(getLocalBounds());
        const int w = std::max(200, getWidth() - viewport_.getScrollBarThickness() - 4);
        int y = 4;
        auto row = [&](juce::Component& c, int h) {
            if (auto it = labelFor_.find(&c); it != labelFor_.end()) {  // name on the left, control on the right
                it->second->setBounds(6, y, 84, h);
                c.setBounds(92, y, w - 98, h);
            } else {
                c.setBounds(6, y, w - 12, h);
            }
            y += h + 4;
        };
        row(empty_, 40);
        y = 4;
        row(title_, 24);
        row(transition_, 24);
        for (auto* s : {&duration_, &startZoom_, &endZoom_, &pan_}) row(*s, 24);
        if (text_.isVisible()) {
            row(text_, 26);
            row(subtext_, 26);
        }
        if (sync_.isVisible()) {
            row(sync_, 28);
            row(sourceIn_, 24);
        }
        y += 6;
        row(colorHeader_, 24);
        const int ww = (w - 12) / 2;
        master_.setBounds(6, y, ww - 4, ww - 10);
        shadows_.setBounds(6 + ww, y, ww - 4, ww - 10);
        y += ww - 6;
        mids_.setBounds(6, y, ww - 4, ww - 10);
        highs_.setBounds(6 + ww, y, ww - 4, ww - 10);
        y += ww - 6;
        for (auto* s : {&exposure_, &contrast_, &saturation_, &temperature_, &tint_, &highlights_, &shadowsS_}) row(*s, 24);
        row(curve_, 130);
        auto buttons = juce::Rectangle<int>(6, y, w - 12, 26);
        const int bw = buttons.getWidth() / 3;
        resetColor_.setBounds(buttons.removeFromLeft(bw).reduced(2, 0));
        copyColor_.setBounds(buttons.removeFromLeft(bw).reduced(2, 0));
        pasteColor_.setBounds(buttons.reduced(2, 0));
        y += 32;
        content_.setSize(w, y);
    }
    void paint(juce::Graphics& g) override { g.fillAll(owner_.theme_.surface); }

private:
    void edit(const std::function<void(ynot::VideoClip&)>& fn, bool undoStep = true) {
        if (updating_) return;
        const auto id = owner_.selectedId_;
        owner_.change([&](ynot::VideoEdit& e) {
            if (auto* c = e.find(id)) {
                const double before = c->duration;
                fn(*c);
                if (std::abs(c->duration - before) > 1e-12 && c->lane == 0) ynot::closeUpStoryline(e);
            }
        }, undoStep);
    }
    void setupSlider(juce::Slider& s, const juce::String& name, double lo, double hi, double step,
                     std::function<void(ynot::VideoClip&, double)> set, const juce::String& suffix = {}, double def = 0) {
        s.setRange(lo, hi, step);
        s.setTextBoxStyle(juce::Slider::TextBoxRight, false, 56, 20);
        s.setTextValueSuffix(suffix);
        s.setDoubleClickReturnValue(true, def);
        s.setName(name);
        s.setTooltip(name + " (double-click to reset)");
        s.onValueChange = [this, &s, set] {
            if (!updating_) edit([&](ynot::VideoClip& c) { set(c, s.getValue()); }, false);
        };
        s.onDragEnd = [this] { owner_.change([](ynot::VideoEdit&) {}, false); };
        content_.addAndMakeVisible(s);
        auto label = std::make_unique<juce::Label>(name, name);
        label->setColour(juce::Label::textColourId, owner_.theme_.textMuted);
        label->setFont(juce::FontOptions(owner_.theme_.bodySize - 2.f));
        content_.addAndMakeVisible(*label);
        s.setTextBoxIsEditable(true);
        labelFor_[&s] = label.get();
        labels_.push_back(std::move(label));
    }

    VideoEditor& owner_;
    juce::Viewport viewport_;
    juce::Component content_;
    juce::Label title_, colorHeader_, empty_;
    juce::ComboBox transition_;
    juce::Slider duration_, startZoom_, endZoom_, pan_;
    juce::TextEditor text_, subtext_;
    juce::TextButton sync_{"Sync to Song (lip sync)"};
    juce::Slider sourceIn_;
    ColorWheelControl shadows_, mids_, highs_, master_;
    juce::Slider exposure_, contrast_, saturation_, temperature_, tint_, highlights_, shadowsS_;
    CurveEditor curve_;
    juce::TextButton resetColor_{"Reset color"}, copyColor_{"Copy"}, pasteColor_{"Paste"};
    std::vector<std::unique_ptr<juce::Label>> labels_;
    std::map<juce::Component*, juce::Label*> labelFor_;
    std::optional<ynot::ColorCorrection> clipboard_;
    bool updating_ = false;
};

// ================================================================== timeline

class VideoEditor::Timeline : public juce::Component {
public:
    explicit Timeline(VideoEditor& o) : owner_(o) { setWantsKeyboardFocus(false); }

    static constexpr int kRuler = 22, kLane = 30, kLanes = 2, kStory = 64, kAudio = 44;

    double pps() const { return std::max(4.0, (getWidth() - 20) / std::max(1.0, owner_.edit_.duration) * zoom_); }
    float tToX(double t) const { return static_cast<float>(10 + (t - scroll_) * pps()); }
    double xToT(float x) const { return std::max(0.0, scroll_ + (x - 10) / pps()); }
    int storyY() const { return kRuler + kLanes * kLane + 4; }
    int laneY(int lane) const { return storyY() - 4 - lane * kLane; }  // lane 1 just above the storyline
    juce::Rectangle<float> clipRect(const ynot::VideoClip& c) const {
        const float x0 = tToX(c.start), x1 = tToX(c.start + c.duration);
        if (c.lane == 0) return {x0, static_cast<float>(storyY()), std::max(2.f, x1 - x0), static_cast<float>(kStory)};
        return {x0, static_cast<float>(laneY(std::min(c.lane, kLanes))), std::max(2.f, x1 - x0), static_cast<float>(kLane - 4)};
    }

    void paint(juce::Graphics& g) override {
        const auto& th = owner_.theme_;
        const auto& e = owner_.edit_;
        g.fillAll(th.background);
        // Ruler.
        g.setColour(th.surface);
        g.fillRect(0, 0, getWidth(), kRuler);
        g.setFont(juce::FontOptions(th.bodySize - 3.f));
        const double step = pps() > 80 ? 1 : pps() > 30 ? 2 : 5;
        for (double t = 0; t <= e.duration + 1e-9; t += step) {
            const float x = tToX(t);
            g.setColour(th.border);
            g.drawVerticalLine(static_cast<int>(x), kRuler - 8.f, static_cast<float>(kRuler));
            g.setColour(th.textMuted);
            g.drawText(juce::String(static_cast<int>(t)) + "s", static_cast<int>(x) + 2, 2, 40, kRuler - 6,
                       juce::Justification::left);
        }
        // Beat ticks from the analysis.
        if (owner_.section_) {
            g.setColour(th.accent.withAlpha(0.5f));
            for (int f : owner_.section_->analysis.beatFrames) {
                const float x = tToX(f / owner_.section_->analysis.fps);
                g.drawVerticalLine(static_cast<int>(x), kRuler - 5.f, static_cast<float>(kRuler));
            }
        }
        // Past the end of the video.
        g.setColour(juce::Colours::black.withAlpha(0.35f));
        g.fillRect(juce::Rectangle<float>(tToX(e.duration), kRuler, static_cast<float>(getWidth()), static_cast<float>(getHeight())));
        // Clips.
        for (const auto& c : e.clips) {
            const auto r = clipRect(c);
            const bool sel = c.id == owner_.selectedId_;
            const auto base = c.kind == ynot::VideoClipKind::Title ? th.secondary
                              : c.kind == ynot::VideoClipKind::Photo ? th.primary : th.accent;
            g.setColour(base.withAlpha(c.lane == 0 ? 0.45f : 0.6f));
            g.fillRoundedRectangle(r.reduced(1), 4.f);
            if (c.kind == ynot::VideoClipKind::Photo && c.lane == 0) drawFilmstrip(g, c, r.reduced(2, 16));
            g.setColour(sel ? juce::Colours::yellow : base.brighter(0.3f));
            g.drawRoundedRectangle(r.reduced(1), 4.f, sel ? 2.5f : 1.f);
            g.setColour(th.text);
            g.setFont(juce::FontOptions(th.bodySize - 3.f, juce::Font::bold));
            g.drawText(clipLabel(c), r.reduced(5, 1).removeFromTop(14), juce::Justification::topLeft, true);
            if (!c.color.isNeutral()) {  // graded badge
                g.setColour(th.accent);
                g.fillEllipse(r.getRight() - 11, r.getY() + 4, 6, 6);
            }
            if (c.lane == 0 && c.transition != "cut") {  // transition marker at the start
                g.setColour(juce::Colours::white.withAlpha(0.7f));
                const float w = static_cast<float>(c.transitionSec * pps());
                g.fillRect(juce::Rectangle<float>(r.getX(), r.getBottom() - 6, std::max(4.f, w), 4.f));
            }
        }
        // Captions strip (under the ruler).
        for (const auto& l : e.captions) {
            const float x0 = tToX(l.start()), x1 = tToX(l.end());
            g.setColour(th.secondary.withAlpha(0.5f));
            g.fillRoundedRectangle(juce::Rectangle<float>(x0, kRuler + 1.f, std::max(2.f, x1 - x0), 9.f), 2.f);
        }
        // The song's waveform.
        const int ay = storyY() + kStory + 6;
        g.setColour(th.surface);
        g.fillRect(0, ay, getWidth(), kAudio);
        if (owner_.section_) {
            const auto& a = owner_.section_->audio;
            const int64_t n = a.frames();
            g.setColour(th.secondary.withAlpha(0.8f));
            for (int px = static_cast<int>(tToX(0)); px < std::min(getWidth(), static_cast<int>(tToX(e.duration))); ++px) {
                const auto f0 = static_cast<int64_t>(xToT(static_cast<float>(px)) * a.sampleRate);
                const auto f1 = static_cast<int64_t>(xToT(static_cast<float>(px + 1)) * a.sampleRate);
                float pk = 0;
                for (int64_t f = std::max<int64_t>(0, f0); f < std::min(n, f1); f += 8)
                    pk = std::max(pk, std::abs(a.samples[static_cast<size_t>(f * 2)]));
                const float h = pk * (kAudio - 6);
                g.drawVerticalLine(px, ay + kAudio / 2.f - h / 2, ay + kAudio / 2.f + h / 2);
            }
        }
        // Playhead.
        g.setColour(juce::Colours::red);
        const float px = tToX(owner_.playhead_);
        g.drawVerticalLine(static_cast<int>(px), 0.f, static_cast<float>(getHeight()));
        juce::Path tri;
        tri.addTriangle(px - 6, 0, px + 6, 0, px, 8);
        g.fillPath(tri);
        // Skimmer.
        if (skim_ >= 0) {
            g.setColour(th.accent.withAlpha(0.6f));
            g.drawVerticalLine(static_cast<int>(tToX(skim_)), 0.f, static_cast<float>(getHeight()));
        }
    }

    void mouseMove(const juce::MouseEvent& e) override {
        skim_ = xToT(e.position.x);
        auto hit = hitClip(e.position);
        setMouseCursor(owner_.tool_ == Tool::Blade ? juce::MouseCursor::CrosshairCursor
                       : hit && edgeHit(*hit, e.position) ? juce::MouseCursor::LeftRightResizeCursor
                                                          : juce::MouseCursor::NormalCursor);
        repaint();
    }
    void mouseExit(const juce::MouseEvent&) override {
        skim_ = -1;
        repaint();
    }
    void mouseDown(const juce::MouseEvent& e) override {
        owner_.grabKeyboardFocus();
        drag_ = {};
        const auto* hit = hitClip(e.position);
        if (e.position.y < kRuler || !hit) {
            owner_.setPlayhead(xToT(e.position.x));
            if (!hit) owner_.selectClip({});
            drag_.scrub = e.position.y < kRuler;
            return;
        }
        if (owner_.tool_ == Tool::Blade && hit->lane == 0) {
            const double t = xToT(e.position.x);
            owner_.change([t](ynot::VideoEdit& ed) { ynot::bladeAt(ed, t); });
            return;
        }
        owner_.selectClip(hit->id);
        drag_.id = hit->id;
        drag_.trim = edgeHit(*hit, e.position);
        drag_.origStart = hit->start;
        drag_.origDuration = hit->duration;
        drag_.lane = hit->lane;
        if (e.mods.isPopupMenu()) showMenu(*hit);
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        if (drag_.scrub) {
            owner_.setPlayhead(xToT(e.position.x));
            return;
        }
        if (drag_.id.empty() || e.getDistanceFromDragStart() < 3) return;
        const double dt = e.getDistanceFromDragStartX() / pps();
        if (!drag_.started) {
            owner_.change([](ynot::VideoEdit&) {});  // one undo step for the whole drag
            drag_.started = true;
        }
        const auto id = drag_.id;
        if (drag_.trim) {
            const double d = std::max(owner_.frameDuration(), drag_.origDuration + dt);
            owner_.change([&](ynot::VideoEdit& ed) { ynot::setClipDuration(ed, id, d); }, false);
        } else if (drag_.lane == 0) {
            // Reorder: drop index from the pointer's time.
            const double t = xToT(e.position.x);
            int index = 0;
            for (const auto* c : owner_.edit_.storyline())
                if (c->id != id && c->start + c->duration / 2 < t) ++index;
            owner_.change([&](ynot::VideoEdit& ed) { ynot::moveStorylineClip(ed, id, index); }, false);
        } else {
            const double start = std::max(0.0, drag_.origStart + dt);
            const int lane = std::clamp((storyY() - static_cast<int>(e.position.y)) / kLane + 1, 1, kLanes);
            owner_.change([&](ynot::VideoEdit& ed) {
                if (auto* c = ed.find(id)) {
                    c->start = start;
                    c->lane = lane;
                }
            }, false);
        }
    }
    void mouseUp(const juce::MouseEvent&) override { drag_ = {}; }
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override {
        if (e.mods.isCommandDown()) {
            const double t = xToT(e.position.x);
            zoom_ = std::clamp(zoom_ * std::pow(1.15, w.deltaY * 8.0), 1.0, 40.0);
            scroll_ = std::max(0.0, t - (e.position.x - 10) / pps());
        } else {
            scroll_ = std::max(0.0, scroll_ - (std::abs(w.deltaX) > 0 ? w.deltaX : w.deltaY) * 200.0 / pps());
        }
        repaint();
    }
    void zoomBy(double f) {
        zoom_ = std::clamp(zoom_ * f, 1.0, 40.0);
        followPlayhead();
        repaint();
    }
    void zoomToFit() {
        zoom_ = 1;
        scroll_ = 0;
        repaint();
    }
    void followPlayhead() {
        const float x = tToX(owner_.playhead_);
        if (x < 10 || x > getWidth() - 20) scroll_ = std::max(0.0, owner_.playhead_ - (getWidth() * 0.2) / pps());
    }

private:
    struct Drag {
        std::string id;
        bool trim = false, started = false, scrub = false;
        double origStart = 0, origDuration = 0;
        int lane = 0;
    };
    const ynot::VideoClip* hitClip(juce::Point<float> p) const {
        for (auto it = owner_.edit_.clips.rbegin(); it != owner_.edit_.clips.rend(); ++it)
            if (clipRect(*it).contains(p)) return &*it;
        return nullptr;
    }
    bool edgeHit(const ynot::VideoClip& c, juce::Point<float> p) const { return p.x > clipRect(c).getRight() - 7; }
    void drawFilmstrip(juce::Graphics& g, const ynot::VideoClip& c, juce::Rectangle<float> r) {
        auto it = strips_.find(c.media);
        if (it == strips_.end()) {
            auto img = juce::ImageFileFormat::loadFrom(videoMediaDir(owner_.session_).getChildFile(c.media));
            if (img.isValid()) img = img.rescaled(std::max(1, img.getWidth() * 60 / std::max(1, img.getHeight())), 60,
                                                  juce::Graphics::mediumResamplingQuality);
            it = strips_.emplace(c.media, img).first;
        }
        if (!it->second.isValid()) return;
        juce::Graphics::ScopedSaveState s(g);
        g.reduceClipRegion(r.toNearestInt());
        const float tw = it->second.getWidth() * r.getHeight() / it->second.getHeight();
        for (float x = r.getX(); x < r.getRight(); x += tw)
            g.drawImage(it->second, juce::Rectangle<float>(x, r.getY(), tw, r.getHeight()));
    }
    void showMenu(const ynot::VideoClip& c) {
        juce::PopupMenu m;
        const auto id = c.id;
        juce::Component::SafePointer<VideoEditor> safe(&owner_);
        m.addItem("Blade at Playhead (Cmd+B)", c.lane == 0, false, [safe] {
            if (safe) safe->keyPressed(juce::KeyPress('b', juce::ModifierKeys::commandModifier, 0));
        });
        m.addItem("Delete (ripple)", [safe, id] {
            if (safe) safe->change([&](ynot::VideoEdit& e) { ynot::rippleDelete(e, id); });
        });
        m.addItem("Reset Color", !c.color.isNeutral(), false, [safe, id] {
            if (safe) safe->change([&](ynot::VideoEdit& e) { if (auto* x = e.find(id)) x->color = {}; });
        });
        m.showMenuAsync(juce::PopupMenu::Options());
    }

    VideoEditor& owner_;
    double zoom_ = 1, scroll_ = 0, skim_ = -1;
    Drag drag_;
    std::map<std::string, juce::Image> strips_;
};

// ================================================================== captions

namespace {
const uint32_t kCaptionColors[6][2] = {{0xFFFFFFFF, 0xFFFFD23F}, {0xFFFFFFFF, 0xFFFF4FA3}, {0xFFFFFFFF, 0xFF3FE0FF},
                                       {0xFFFFFFFF, 0xFF55FF7A}, {0xFFFFE14D, 0xFFFFFFFF}, {0xFF111111, 0xFFFF3B3B}};
}  // namespace

class VideoEditor::CaptionPanel : public juce::Component, private juce::ListBoxModel {
public:
    explicit CaptionPanel(VideoEditor& o) : owner_(o) {
        auto& th = o.theme_;
        lyrics_.setMultiLine(true, true);
        lyrics_.setReturnKeyStartsNewLine(true);
        lyrics_.setTextToShowWhenEmpty("Paste or type your lyrics here, one line per line.", th.textMuted);
        lyrics_.setText(juce::String(linesText()), false);
        addAndMakeVisible(lyrics_);
        make_.onClick = [this] {
            const auto text = lyrics_.getText().toStdString();
            owner_.change([&](ynot::VideoEdit& e) {
                e.captions = ynot::captionsFromLyrics(text);
                const double bar = owner_.section_ ? owner_.section_->barSeconds : 2.0;
                ynot::spreadLinesOverBars(e.captions, 0.0, bar, e.duration);  // rough timing to start from
            });
            owner_.status_.setText(juce::String(static_cast<int>(owner_.edit_.captions.size())) +
                                       " caption lines made, roughly timed one per bar. Now Tap Sync them to the song.",
                                   juce::dontSendNotification);
            refresh();
        };
        for (const auto& m : whisperModels()) model_.addItem(m.name, model_.getNumItems() + 1);
        model_.setSelectedItemIndex(0, juce::dontSendNotification);
        model_.setTooltip("The speech model that listens to the vocal. Downloads once and stays on this computer.");
        listen_.setTooltip("Which tracks Whisper listens to: the lead vocal works best (a Suno vocal stem, or your "
                           "recorded vocal track). The whole mix works too, less precisely.");
        autoSync_.setTooltip("AI timing: Whisper listens to the vocal and your lyrics are timed word by word to it. "
                             "Free, on this computer.");
        autoSync_.onClick = [this] {
            std::vector<std::string> ids;
            const int sel = listen_.getSelectedItemIndex();
            if (sel == 0) {  // automatic: vocal-named tracks, else everything
                for (const auto& t : owner_.session_.project().tracks) {
                    const auto n = juce::String(t.name).toLowerCase();
                    if (n.contains("vocal") || n.contains("vox") || n.contains("voice") || n.contains("lead") ||
                        n.contains("sing") || n.contains("acapella"))
                        ids.push_back(t.id);
                }
            } else if (sel > 1 && sel - 2 < static_cast<int>(owner_.session_.project().tracks.size())) {
                ids.push_back(owner_.session_.project().tracks[static_cast<size_t>(sel - 2)].id);
            }
            owner_.autoSyncCaptions(ids, model_.getSelectedItemIndex(), lyrics_.getText().toStdString());
        };
        autoSync_.setEnabled(whisperBuiltIn());
        tapLines_.onClick = [this] { owner_.startTapSync(false); };
        tapWords_.onClick = [this] { owner_.startTapSync(true); };
        tap_.onClick = [this] { owner_.tap(); };
        tap_.setColour(juce::TextButton::buttonColourId, th.accent.withAlpha(0.6f));
        tapLines_.setTooltip("Plays the video from the start: tap T (or Return) as each line begins. Esc stops.");
        tapWords_.setTooltip("Plays the video from the start: tap T on every word. Esc stops.");
        list_.setModel(this);
        list_.setRowHeight(24);
        list_.setColour(juce::ListBox::backgroundColourId, th.background);
        addAndMakeVisible(list_);
        earlier_.onClick = [this] { nudge(-0.05); };
        later_.onClick = [this] { nudge(0.05); };
        toPlayhead_.onClick = [this] {
            const int r = list_.getSelectedRow();
            if (r < 0) return;
            const double dt = owner_.playhead_ - owner_.edit_.captions[static_cast<size_t>(r)].start();
            nudge(dt);
        };
        earlier_.setTooltip("Move the selected line 50 ms earlier");
        later_.setTooltip("Move the selected line 50 ms later");
        // Style
        const char* preferred[] = {"Avenir Next", "Futura", "Helvetica Neue", "Montserrat", "Gill Sans", "Didot",
                                   "Bodoni 72", "Impact", "Arial Black", "Georgia", "American Typewriter", "Marker Felt",
                                   "Chalkboard SE", "Rockwell", "Copperplate", "Segoe UI", "Bahnschrift", "Arial",
                                   "DejaVu Sans", "Liberation Sans"};
        const auto installed = juce::Font::findAllTypefaceNames();
        for (const auto* f : preferred)
            if (installed.contains(f)) fonts_.add(f);
        for (const auto& f : installed)  // then everything else on the computer
            if (!fonts_.contains(f)) fonts_.add(f);
        if (fonts_.isEmpty()) fonts_.add(juce::Font::getDefaultSansSerifFontName());
        font_.addItemList(fonts_, 1);
        font_.onChange = [this] { style([this](ynot::CaptionStyle& s) { s.font = font_.getText().toStdString(); }); };
        for (int a = 0; a < 5; ++a) anim_.addItem(ynot::captionAnimationName(static_cast<ynot::CaptionAnimation>(a)), a + 1);
        anim_.onChange = [this] {
            style([this](ynot::CaptionStyle& s) { s.animation = static_cast<ynot::CaptionAnimation>(anim_.getSelectedItemIndex()); });
        };
        colors_.addItemList({"White, yellow highlight", "White, pink highlight", "White, cyan highlight", "White, green highlight",
                             "Yellow, white highlight", "Black, red highlight"}, 1);
        colors_.onChange = [this] {
            const int i = colors_.getSelectedItemIndex();
            if (i >= 0) style([&](ynot::CaptionStyle& s) {
                s.color = kCaptionColors[i][0];
                s.highlight = kCaptionColors[i][1];
            });
        };
        position_.addItemList({"Lower third", "Middle", "Top"}, 1);
        position_.onChange = [this] { style([this](ynot::CaptionStyle& s) { s.position = position_.getSelectedItemIndex(); }); };
        size_.setRange(0.03, 0.14, 0.005);
        size_.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        size_.onValueChange = [this] { style([this](ynot::CaptionStyle& s) { s.size = static_cast<float>(size_.getValue()); }, false); };
        size_.onDragEnd = [this] { owner_.change([](ynot::VideoEdit&) {}, false); };
        for (auto* t : {&uppercase_, &box_, &outline_, &bold_, &show_}) {
            t->setColour(juce::ToggleButton::textColourId, th.text);
            addAndMakeVisible(*t);
        }
        uppercase_.onClick = [this] { style([this](ynot::CaptionStyle& s) { s.uppercase = uppercase_.getToggleState(); }); };
        box_.onClick = [this] { style([this](ynot::CaptionStyle& s) { s.box = box_.getToggleState(); }); };
        outline_.onClick = [this] { style([this](ynot::CaptionStyle& s) { s.outline = outline_.getToggleState(); }); };
        bold_.onClick = [this] { style([this](ynot::CaptionStyle& s) { s.bold = bold_.getToggleState(); }); };
        show_.onClick = [this] { owner_.change([this](ynot::VideoEdit& e) { e.showCaptions = show_.getToggleState(); }); };
        for (juce::Component* c : std::initializer_list<juce::Component*>{&make_, &listen_, &model_, &autoSync_, &tapLines_,
                                                                          &tapWords_, &tap_, &earlier_, &later_,
                                                                          &toPlayhead_, &font_, &anim_, &colors_, &position_, &size_}) {
            c->setWantsKeyboardFocus(false);
            addAndMakeVisible(*c);
        }
        refresh();
    }

    void refresh() {
        const auto& st = owner_.edit_.captionStyle;
        font_.setText(juce::String(st.font), juce::dontSendNotification);
        anim_.setSelectedItemIndex(static_cast<int>(st.animation), juce::dontSendNotification);
        position_.setSelectedItemIndex(st.position, juce::dontSendNotification);
        size_.setValue(st.size, juce::dontSendNotification);
        uppercase_.setToggleState(st.uppercase, juce::dontSendNotification);
        box_.setToggleState(st.box, juce::dontSendNotification);
        outline_.setToggleState(st.outline, juce::dontSendNotification);
        bold_.setToggleState(st.bold, juce::dontSendNotification);
        show_.setToggleState(owner_.edit_.showCaptions, juce::dontSendNotification);
        colors_.setSelectedItemIndex(-1, juce::dontSendNotification);
        for (int i = 0; i < 6; ++i)
            if (kCaptionColors[i][0] == st.color && kCaptionColors[i][1] == st.highlight)
                colors_.setSelectedItemIndex(i, juce::dontSendNotification);
        if (colors_.getSelectedItemIndex() < 0) colors_.setText("Custom colours", juce::dontSendNotification);
        if (lyrics_.isEmpty() && !owner_.edit_.captions.empty()) lyrics_.setText(juce::String(linesText()), false);
        {
            const int keep = listen_.getSelectedItemIndex();
            listen_.clear(juce::dontSendNotification);
            listen_.addItem("Listen to: vocal tracks (automatic)", 1);
            listen_.addItem("Listen to: the whole mix", 2);
            for (const auto& t : owner_.session_.project().tracks)
                if (t.kind != ynot::TrackKind::Bus) listen_.addItem("Listen to: " + juce::String(t.name), listen_.getNumItems() + 1);
            listen_.setSelectedItemIndex(std::max(0, keep), juce::dontSendNotification);
        }
        tap_.setEnabled(owner_.tapMode_);
        tap_.setButtonText(owner_.tapMode_ ? (owner_.tapWords_ ? "TAP each word (T)" : "TAP each line (T)") : "Tap (T)");
        list_.updateContent();
        list_.repaint();
    }

    void resized() override {
        auto r = getLocalBounds().reduced(6);
        lyrics_.setBounds(r.removeFromTop(100));
        r.removeFromTop(4);
        make_.setBounds(r.removeFromTop(26));
        r.removeFromTop(4);
        listen_.setBounds(r.removeFromTop(24));
        r.removeFromTop(3);
        {
            auto row2 = r.removeFromTop(26);
            model_.setBounds(row2.removeFromLeft(row2.getWidth() / 2).reduced(1, 0));
            autoSync_.setBounds(row2.reduced(1, 0));
        }
        r.removeFromTop(4);
        auto row = r.removeFromTop(26);
        tapLines_.setBounds(row.removeFromLeft(row.getWidth() / 2).reduced(1, 0));
        tapWords_.setBounds(row.reduced(1, 0));
        r.removeFromTop(4);
        tap_.setBounds(r.removeFromTop(34));
        r.removeFromTop(4);
        auto styleArea = r.removeFromBottom(230);
        auto nudgeRow = r.removeFromBottom(26);
        earlier_.setBounds(nudgeRow.removeFromLeft(70).reduced(1, 0));
        later_.setBounds(nudgeRow.removeFromLeft(70).reduced(1, 0));
        toPlayhead_.setBounds(nudgeRow.reduced(1, 0));
        r.removeFromBottom(4);
        list_.setBounds(r);
        styleArea.removeFromTop(6);
        for (auto* c : std::initializer_list<juce::Component*>{&font_, &anim_, &colors_, &position_}) {
            c->setBounds(styleArea.removeFromTop(26));
            styleArea.removeFromTop(3);
        }
        size_.setBounds(styleArea.removeFromTop(22));
        auto toggles = styleArea.removeFromTop(24);
        uppercase_.setBounds(toggles.removeFromLeft(toggles.getWidth() / 2));
        box_.setBounds(toggles);
        toggles = styleArea.removeFromTop(24);
        outline_.setBounds(toggles.removeFromLeft(toggles.getWidth() / 3));
        bold_.setBounds(toggles.removeFromLeft(toggles.getWidth() / 2));
        show_.setBounds(toggles);
    }
    void paint(juce::Graphics& g) override { g.fillAll(owner_.theme_.surface); }

    int getNumRows() override { return static_cast<int>(owner_.edit_.captions.size()); }
    void paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool sel) override {
        if (row < 0 || row >= getNumRows()) return;
        const auto& l = owner_.edit_.captions[static_cast<size_t>(row)];
        const auto [active, word] = ynot::activeCaption(owner_.edit_.captions, owner_.playhead_);
        juce::ignoreUnused(word);
        if (sel) g.fillAll(owner_.theme_.surfaceRaised);
        if (row == active) g.fillAll(owner_.theme_.accent.withAlpha(0.18f));
        g.setColour(owner_.theme_.textMuted);
        g.setFont(juce::FontOptions(owner_.theme_.bodySize - 3.f));
        g.drawText(timecode(l.start(), owner_.edit_.fps), 4, 0, 74, h, juce::Justification::centredLeft);
        g.setColour(owner_.theme_.text);
        g.setFont(juce::FontOptions(owner_.theme_.bodySize - 2.f));
        g.drawText(juce::String(l.text()), 80, 0, w - 84, h, juce::Justification::centredLeft, true);
    }
    void listBoxItemClicked(int row, const juce::MouseEvent&) override {
        if (row >= 0 && row < getNumRows()) owner_.setPlayhead(owner_.edit_.captions[static_cast<size_t>(row)].start());
    }

private:
    std::string linesText() const {
        std::string s;
        for (const auto& l : owner_.edit_.captions) s += l.text() + "\n";
        return s;
    }
    void style(const std::function<void(ynot::CaptionStyle&)>& fn, bool undoStep = true) {
        owner_.change([&](ynot::VideoEdit& e) { fn(e.captionStyle); }, undoStep);
    }
    void nudge(double dt) {
        const int r = list_.getSelectedRow();
        if (r < 0 || r >= getNumRows()) return;
        owner_.change([&](ynot::VideoEdit& e) { ynot::nudgeLine(e.captions[static_cast<size_t>(r)], dt); });
        refresh();
    }

    VideoEditor& owner_;
    juce::TextEditor lyrics_;
    juce::ComboBox listen_, model_;
    juce::TextButton autoSync_{"Auto-Sync from the Vocal (AI)"};
    juce::TextButton make_{"Make Captions from Lyrics"}, tapLines_{"Tap Sync: Lines"}, tapWords_{"Tap Sync: Words"},
        tap_{"Tap (T)"}, earlier_{"-50 ms"}, later_{"+50 ms"}, toPlayhead_{"Start at playhead"};
    juce::ListBox list_;
    juce::StringArray fonts_;
    juce::ComboBox font_, anim_, colors_, position_;
    juce::Slider size_;
    juce::ToggleButton uppercase_{"UPPERCASE"}, box_{"Box behind"}, outline_{"Outline"}, bold_{"Bold"}, show_{"Show captions"};
};

// ================================================================== editor

VideoEditor::VideoEditor(Session& session, const Theme& theme) : session_(session), theme_(theme) {
    edit_ = loadVideoEdit(session_);
    setWantsKeyboardFocus(true);
    for (const auto& l : ynot::videoLooks()) look_.addItem(juce::String(l.name) + "  -  " + juce::String(l.genres), look_.getNumItems() + 1);
    for (size_t i = 0; i < ynot::videoLooks().size(); ++i)
        if (ynot::videoLooks()[i].id == edit_.lookId) look_.setSelectedItemIndex(static_cast<int>(i), juce::dontSendNotification);
    look_.setTooltip("The look: colour grade, film and lens character, and camera style");
    look_.onChange = [this] {
        const int i = look_.getSelectedItemIndex();
        if (i >= 0) change([&](ynot::VideoEdit& e) { e.lookId = ynot::videoLooks()[static_cast<size_t>(i)].id; });
    };
    for (const auto& f : kFormats) format_.addItem(f.name, format_.getNumItems() + 1);
    for (int i = 0; i < static_cast<int>(std::size(kFormats)); ++i)
        if (kFormats[i].w == edit_.width && kFormats[i].h == edit_.height) format_.setSelectedItemIndex(i, juce::dontSendNotification);
    if (format_.getSelectedItemIndex() < 0)
        format_.setText("Custom " + juce::String(edit_.width) + "x" + juce::String(edit_.height), juce::dontSendNotification);
    format_.onChange = [this] {
        const int i = format_.getSelectedItemIndex();
        if (i >= 0) change([&](ynot::VideoEdit& e) {
            e.width = kFormats[i].w;
            e.height = kFormats[i].h;
        });
        if (!codecSupportsSize(codec(), edit_.width, edit_.height)) {  // 5K: H.264 can't, switch to HEVC
            codec_.setSelectedId(static_cast<int>(VideoCodec::HEVC) + 1, juce::dontSendNotification);
            status_.setText("5K and 6K use HEVC (H.264 stops at 4K). Big frames take a while to render.", juce::dontSendNotification);
        }
    };
    for (auto c : availableVideoCodecs()) codec_.addItem(videoCodecName(c), static_cast<int>(c) + 1);
    codec_.setSelectedId(static_cast<int>(VideoCodec::H264) + 1, juce::dontSendNotification);
    codec_.setTooltip("H.264 plays everywhere (up to 4K). HEVC makes smaller files and does 5K. ProRes is for "
                      "editing further in a pro video app.");
    codec_.onChange = [this] {
        if (!codecSupportsSize(codec(), edit_.width, edit_.height))
            status_.setText(videoCodecName(codec()) + " can't do this size: choose HEVC or ProRes for 5K.", juce::dontSendNotification);
    };
    cutSync_.addItemList({"Cuts: the look's pace", "Cut on every beat", "Cut every 2 beats", "Cut every bar",
                          "Cut every 2 bars", "Cut every 4 bars"}, 1);
    {
        const int b = edit_.beatsPerCut;
        cutSync_.setSelectedItemIndex(b == 1 ? 1 : b == 2 ? 2 : b == 4 ? 3 : b == 8 ? 4 : b == 16 ? 5 : 0, juce::dontSendNotification);
    }
    cutSync_.setTooltip("Cut sync: how often shots change. Cuts snap to the beats found in your song "
                        "(sound and picture are locked frame-accurately).");
    cutSync_.onChange = [this] {
        const int beats[] = {0, 1, 2, 4, 8, 16};
        const int i = cutSync_.getSelectedItemIndex();
        if (i < 0) return;
        change([&](ynot::VideoEdit& e) { e.beatsPerCut = beats[i]; });
        autoEditToBeat();
    };
    fps_.addItemList({"24 fps (film)", "30 fps", "60 fps (smooth)"}, 1);
    fps_.setSelectedItemIndex(edit_.fps == 24 ? 0 : edit_.fps == 60 ? 2 : 1, juce::dontSendNotification);
    fps_.onChange = [this] {
        const int f = fps_.getSelectedItemIndex() == 0 ? 24 : fps_.getSelectedItemIndex() == 2 ? 60 : 30;
        change([&](ynot::VideoEdit& e) { e.fps = f; });
        if (section_) {  // re-analyse at the new frame rate (the audio stays)
            auto s = std::make_shared<VideoSection>(*section_);
            s->analysis = ynot::analyzeForVideo(s->audio, f);
            section_ = s;
            rebuildRenderer();
        }
    };
    length_.setRange(5, ynot::kMaxVideoSeconds, 1);
    length_.setValue(edit_.duration, juce::dontSendNotification);
    length_.setTextBoxStyle(juce::Slider::TextBoxRight, false, 50, 20);
    length_.setTextValueSuffix(" s");
    length_.onDragEnd = [this] {
        change([&](ynot::VideoEdit& e) { e.duration = length_.getValue(); });
        renderSection();
    };
    lengthLabel_.setText("Length", juce::dontSendNotification);
    lengthLabel_.setColour(juce::Label::textColourId, theme.textMuted);
    start_.onClick = [this] { chooseStart(); };
    autoEdit_.onClick = [this] { autoEditToBeat(); };
    autoEdit_.setTooltip("Builds a first cut: shots change on the bar, cuts land on the beat, a title opens it");
    import_.onClick = [this] { importPhotos(); };
    selectTool_.setClickingTogglesState(true);
    bladeTool_.setClickingTogglesState(true);
    selectTool_.setRadioGroupId(77);
    bladeTool_.setRadioGroupId(77);
    selectTool_.setToggleState(true, juce::dontSendNotification);
    selectTool_.onClick = [this] { tool_ = Tool::Select; };
    bladeTool_.onClick = [this] { tool_ = Tool::Blade; };
    share_.onClick = [this] { exportVideo(); };
    aiVideo_.setTooltip("Generate clips with AI on this Mac (Wan 2.2): free and private");
    aiVideo_.onClick = [this] {
        juce::File photo;
        const int row = browser_->selectedRow();
        if (row >= Browser::kGenerators && row - Browser::kGenerators < static_cast<int>(browser_->photos_.size())) {
            const auto f = browser_->photos_[static_cast<size_t>(row - Browser::kGenerators)];
            if (isVideoPhotoFile(f)) photo = f;
        }
        const int aspect = edit_.height > edit_.width ? 0 : edit_.width > edit_.height ? 1 : 2;
        juce::Component::SafePointer<VideoEditor> safe(this);
        AiVideoPanel::show(theme_, videoMediaDir(session_), aspect, photo, [safe](const juce::File&) {
            if (safe) safe->browser_->refresh();
        });
    };
    share_.setTooltip("Export the video (Cmd+E). Made on this computer, free, nothing uploaded.");
    status_.setColour(juce::Label::textColourId, theme.textMuted);
    for (juce::Component* c : std::initializer_list<juce::Component*>{&aiVideo_, &look_, &format_, &fps_, &codec_, &cutSync_, &start_, &autoEdit_, &import_,
                                                                      &selectTool_, &bladeTool_, &share_, &length_,
                                                                      &lengthLabel_, &status_}) {
        c->setWantsKeyboardFocus(false);
        addAndMakeVisible(*c);
    }
    browser_ = std::make_unique<Browser>(*this);
    viewer_ = std::make_unique<Viewer>(*this);
    inspector_ = std::make_unique<Inspector>(*this);
    timeline_ = std::make_unique<Timeline>(*this);
    for (juce::Component* c : std::initializer_list<juce::Component*>{browser_.get(), viewer_.get(), inspector_.get(), timeline_.get()})
        addAndMakeVisible(*c);
    captionPanel_ = std::make_unique<CaptionPanel>(*this);
    addChildComponent(*captionPanel_);
    for (auto* b : {&inspectorTab_, &captionsTab_}) {
        b->setClickingTogglesState(true);
        b->setRadioGroupId(78);
        b->setWantsKeyboardFocus(false);
        addAndMakeVisible(*b);
    }
    inspectorTab_.setToggleState(true, juce::dontSendNotification);
    inspectorTab_.onClick = [this] { showCaptionsTab(false); };
    captionsTab_.onClick = [this] { showCaptionsTab(true); };
    captionsTab_.setTooltip("Caption Sync Creator: lyrics on screen, timed to the song word by word");
    inspector_->refresh();
    setSize(1400, 900);
    renderSection();
    startTimerHz(30);
}

VideoEditor::~VideoEditor() {
    *alive_ = false;
    cancel_->store(true);
    stopTimer();
    if (playing_) session_.stopPreview();
    saveVideoEdit(session_, edit_);
}

namespace {
class VideoWindow : public juce::DocumentWindow {
public:
    VideoWindow(const juce::String& name, juce::Colour bg) : juce::DocumentWindow(name, bg, juce::DocumentWindow::allButtons) {}
    void closeButtonPressed() override { delete this; }  // the editor saves the edit as it goes away
};
juce::Component::SafePointer<VideoWindow> openWindow;
}  // namespace

void VideoEditor::show(Session& session, const Theme& theme) {
    if (!session.hasProject()) return;
    if (openWindow) {  // one editor at a time
        openWindow->toFront(true);
        return;
    }
    auto* w = new VideoWindow("Ynot Video - " + juce::String(session.project().name), theme.background);
    w->setUsingNativeTitleBar(true);
    w->setContentOwned(new VideoEditor(session, theme), true);
    w->setResizable(true, true);
    w->setResizeLimits(1100, 700, 10000, 10000);
    w->centreWithSize(1500, 940);
    w->setVisible(true);
    w->getContentComponent()->grabKeyboardFocus();
    openWindow = w;
}

void VideoEditor::paint(juce::Graphics& g) { g.fillAll(theme_.background); }

VideoCodec VideoEditor::codec() const {
    const int id = codec_.getSelectedId();
    return id > 0 ? static_cast<VideoCodec>(id - 1) : VideoCodec::H264;
}

void VideoEditor::resized() {
    auto r = getLocalBounds().reduced(8);
    auto bar = r.removeFromTop(30);
    auto place = [&bar](juce::Component& c, int w) {
        c.setBounds(bar.removeFromLeft(w));
        bar.removeFromLeft(6);
    };
    place(import_, 120);
    place(autoEdit_, 170);
    place(look_, 300);
    place(cutSync_, 170);
    place(start_, 140);
    place(lengthLabel_, 50);
    place(length_, 170);
    r.removeFromTop(6);
    bar = r.removeFromTop(30);
    place(format_, 330);
    place(fps_, 120);
    place(codec_, 260);
    share_.setBounds(bar.removeFromRight(100));
    bar.removeFromRight(10);
    aiVideo_.setBounds(bar.removeFromRight(110));
    bar.removeFromRight(10);
    bladeTool_.setBounds(bar.removeFromRight(90));
    bar.removeFromRight(4);
    selectTool_.setBounds(bar.removeFromRight(90));
    r.removeFromTop(6);
    status_.setBounds(r.removeFromBottom(20));
    timeline_->setBounds(r.removeFromBottom(Timeline::kRuler + Timeline::kLanes * Timeline::kLane + Timeline::kStory +
                                            Timeline::kAudio + 16));
    r.removeFromBottom(6);
    browser_->setBounds(r.removeFromLeft(260));
    r.removeFromLeft(6);
    {
        auto right = r.removeFromRight(330);
        auto tabs = right.removeFromTop(26);
        inspectorTab_.setBounds(tabs.removeFromLeft(tabs.getWidth() / 2).reduced(1, 0));
        captionsTab_.setBounds(tabs.reduced(1, 0));
        right.removeFromTop(4);
        inspector_->setBounds(right);
        captionPanel_->setBounds(right);
    }
    r.removeFromRight(6);
    viewer_->setBounds(r);
    previewDirty_ = true;
}

void VideoEditor::chooseStart() {
    const auto& p = session_.project();
    const double playheadSec = session_.positionSeconds();
    const ynot::TempoMap tm(p);
    juce::PopupMenu m;
    juce::Component::SafePointer<VideoEditor> safe(this);
    auto set = [safe](double start, double len) {
        if (!safe) return;
        safe->change([&](ynot::VideoEdit& e) {
            e.songStart = std::max(0.0, start);
            if (len > 0) e.duration = std::clamp(len, 5.0, ynot::kMaxVideoSeconds);
        });
        safe->length_.setValue(safe->edit_.duration, juce::dontSendNotification);
        safe->renderSection();
    };
    m.addItem("From the start of the song", [set] { set(0, 0); });
    m.addItem("From the song's playhead (" + juce::String(playheadSec, 1) + " s)", [set, playheadSec] { set(playheadSec, 0); });
    if (p.loop.valid()) {
        const double a = tm.tickToSeconds(static_cast<double>(p.loop.startTick)), b = tm.tickToSeconds(static_cast<double>(p.loop.endTick));
        m.addItem("The cycle range (" + juce::String(a, 1) + " - " + juce::String(b, 1) + " s, up to 3 min)", [set, a, b] { set(a, b - a); });
    }
    m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(start_));
}

void VideoEditor::renderSection() {
    if (!session_.hasProject()) return;
    cancel_->store(true);
    cancel_ = std::make_shared<std::atomic<bool>>(false);
    section_.reset();
    renderer_.reset();
    preview_ = {};
    start_.setButtonText("Start: " + juce::String(edit_.songStart, 1) + " s");
    status_.setText("Getting " + juce::String(edit_.duration, 0) + " s of the song ready...", juce::dontSendNotification);
    auto job = std::make_shared<ExportJob>(prepareVideoSection(session_, edit_.songStart, edit_.duration));
    const ynot::Project project = session_.project();
    const double start = edit_.songStart, dur = edit_.duration;
    const int fps = edit_.fps;
    auto cancel = cancel_;
    std::weak_ptr<bool> alive = alive_;
    juce::Component::SafePointer<VideoEditor> safe(this);
    juce::Thread::launch([job, project, start, dur, fps, cancel, alive, safe] {
        auto s = std::make_shared<VideoSection>(renderVideoSection(*job, project, start, dur, fps, [cancel](double) {
            return !cancel->load();
        }));
        if (cancel->load()) return;
        juce::MessageManager::callAsync([s, alive, safe, cancel] {
            if (alive.expired() || !safe || cancel->load()) return;
            safe->section_ = s;
            safe->status_.setText("Ready. Key " + juce::String(s->analysis.key.name()) +
                                      (s->analysis.bpm > 0 ? ", " + juce::String(std::lround(s->analysis.bpm)) + " BPM" : juce::String()) +
                                      ", " + juce::String(static_cast<int>(s->analysis.beatFrames.size())) + " beats found.",
                                  juce::dontSendNotification);
            if (safe->edit_.clips.empty()) safe->autoEditToBeat();
            safe->rebuildRenderer();
        });
    });
}

void VideoEditor::setSectionForTesting(std::shared_ptr<VideoSection> s) {
    cancel_->store(true);
    section_ = std::move(s);
    status_.setText("Ready.", juce::dontSendNotification);
    if (edit_.clips.empty()) autoEditToBeat();
    rebuildRenderer();
}

void VideoEditor::rebuildRenderer() {
    if (!section_) return;
    // The viewer renders a small copy with the same framing (fast enough to play live).
    const double scale = std::min(1.0, 480.0 / std::max(edit_.width, edit_.height));
    const int w = std::max(2, static_cast<int>(edit_.width * scale) / 2 * 2), h = std::max(2, static_cast<int>(edit_.height * scale) / 2 * 2);
    renderer_ = std::make_unique<VideoRenderer>(edit_, section_->analysis, videoMediaDir(session_), section_->barSeconds, w, h);
    preview_ = juce::Image(juce::Image::ARGB, w, h, false, juce::SoftwareImageType());
    previewDirty_ = true;
    refreshPreview();
}

void VideoEditor::refreshPreview() {
    if (!renderer_) return;
    const int frame = static_cast<int>(std::floor(playhead_ * edit_.fps + 1e-6));
    renderer_->render(frame, preview_);
    previewDirty_ = false;
    viewer_->update();
}

void VideoEditor::timerCallback() {
    if (playing_) {
        const double t = playStartAt_ + (juce::Time::getMillisecondCounterHiRes() - playStartWall_) / 1000.0;
        if (t >= edit_.duration) {
            if (tapMode_) finishTapSync();
            stop();
            setPlayhead(0);
        } else {
            playhead_ = t;
            timeline_->followPlayhead();
            timeline_->repaint();
            previewDirty_ = true;
        }
    }
    if (previewDirty_) refreshPreview();
}

void VideoEditor::change(const std::function<void(ynot::VideoEdit&)>& fn, bool undoStep) {
    if (undoStep) {
        undo_.push_back(edit_);
        if (undo_.size() > 200) undo_.erase(undo_.begin());
        redo_.clear();
    }
    fn(edit_);
    edit_.duration = std::clamp(edit_.duration, 1.0, ynot::kMaxVideoSeconds);
    if (!edit_.find(selectedId_)) selectedId_.clear();
    saveVideoEdit(session_, edit_);
    rebuildRenderer();
    inspector_->refresh();
    if (captionPanel_) captionPanel_->refresh();
    timeline_->repaint();
}

void VideoEditor::undo() {
    if (undo_.empty()) return;
    redo_.push_back(edit_);
    edit_ = undo_.back();
    undo_.pop_back();
    change([](ynot::VideoEdit&) {}, false);
}

void VideoEditor::redo() {
    if (redo_.empty()) return;
    undo_.push_back(edit_);
    edit_ = redo_.back();
    redo_.pop_back();
    change([](ynot::VideoEdit&) {}, false);
}

void VideoEditor::selectClip(const std::string& id) {
    selectedId_ = id;
    inspector_->refresh();
    timeline_->repaint();
}

ynot::VideoClip* VideoEditor::selected() { return edit_.find(selectedId_); }

void VideoEditor::setPlayhead(double t) {
    playhead_ = std::clamp(t, 0.0, edit_.duration);
    if (playing_) {
        stop();
        togglePlay();
    }
    previewDirty_ = true;
    timeline_->repaint();
    viewer_->update();
}

void VideoEditor::togglePlay() {
    if (playing_) {
        stop();
        return;
    }
    if (!section_) return;
    // Plays the song section from the playhead through the preview player.
    ynot::AudioBuffer from;
    from.sampleRate = section_->audio.sampleRate;
    from.channels = 2;
    const auto at = static_cast<size_t>(playhead_ * from.sampleRate) * 2;
    if (at < section_->audio.samples.size())
        from.samples.assign(section_->audio.samples.begin() + static_cast<std::ptrdiff_t>(at), section_->audio.samples.end());
    session_.previewAudio(std::move(from));
    playing_ = true;
    playStartWall_ = juce::Time::getMillisecondCounterHiRes();
    playStartAt_ = playhead_;
    viewer_->update();
}

void VideoEditor::stop() {
    if (!playing_) return;
    playing_ = false;
    session_.stopPreview();
    viewer_->update();
}

ynot::VideoClip VideoEditor::browserItemClip() const {
    ynot::VideoClip c;
    const int row = browser_->selectedRow();
    const double bar = section_ ? section_->barSeconds : 2.0;
    c.duration = bar * 2;
    if (row < 0) return c;
    if (row < 3) {
        c.kind = ynot::VideoClipKind::Visualizer;
        c.style = row;
    } else if (row == 3) {
        c.kind = ynot::VideoClipKind::Gradient;
    } else if (row == 4) {
        c.kind = ynot::VideoClipKind::Title;
        c.text = edit_.title.empty() ? session_.project().name : edit_.title;
        c.subtext = edit_.artist;
        c.duration = std::min(4.0, edit_.duration);
    } else if (row == 5) {
        c.kind = ynot::VideoClipKind::Visualizer;
        c.style = 1;
        c.opacity = 0.8f;
    } else {
        const auto& f = browser_->photos_[static_cast<size_t>(row - Browser::kGenerators)];
        c.media = f.getFileName().toStdString();
        if (isVideoFile(f)) {
            c.kind = ynot::VideoClipKind::Movie;
            const double d = browser_->durationOf(f);
            c.duration = d > 0 ? std::min(d, edit_.duration) : c.duration;
            c.move.startZoom = c.move.endZoom = 1.0f;  // footage keeps its framing
        } else {
            c.kind = ynot::VideoClipKind::Photo;
        }
    }
    return c;
}

void VideoEditor::autoEditToBeat() {
    if (!section_) return;
    std::vector<std::string> photos;
    for (const auto& f : browser_->photos_) photos.push_back(f.getFileName().toStdString());
    const auto* look = ynot::findVideoLook(edit_.lookId);
    change([&](ynot::VideoEdit& e) {
        e = ynot::autoEdit(photos, section_->analysis, section_->barSeconds, look ? *look : ynot::videoLooks().front(), e);
    });
    status_.setText(photos.empty() ? "First cut made with visualizers. Import photos and Auto Edit again to cut your photos to the beat."
                                   : "First cut made: " + juce::String(static_cast<int>(edit_.storyline().size())) +
                                         " shots, cut on the beat. Fine-tune it in the timeline.",
                    juce::dontSendNotification);
}

void VideoEditor::importPhotos() {
    chooser_ = std::make_unique<juce::FileChooser>("Photos and videos for the music video (performance footage, cover art...)",
                                                   juce::File::getSpecialLocation(juce::File::userMoviesDirectory),
                                                   "*.jpg;*.jpeg;*.png;*.gif;" + videoImportPatterns());
    juce::Component::SafePointer<VideoEditor> safe(this);
    chooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles |
                              juce::FileBrowserComponent::canSelectMultipleItems,
                          [safe](const juce::FileChooser& fc) {
                              if (!safe) return;
                              int n = 0;
                              for (const auto& f : fc.getResults()) n += addVideoPhoto(safe->session_, f).empty() ? 0 : 1;
                              safe->browser_->refresh();
                              if (n > 0)
                                  safe->status_.setText("Added " + juce::String(n) + " file(s). Select one and press E to append it "
                                                        "(for performance footage, then click Sync to Song in the inspector).",
                                                        juce::dontSendNotification);
                          });
}

void VideoEditor::exportVideo() {
    if (!section_ || busy_) return;
    stop();
    const auto* look = ynot::findVideoLook(edit_.lookId);
    const auto name = juce::File::createLegalFileName(juce::String(session_.project().name) + " - " +
                                                      (look ? juce::String(look->name) : juce::String("Video")));
    chooser_ = std::make_unique<juce::FileChooser>(
        "Export the music video", juce::File::getSpecialLocation(juce::File::userMoviesDirectory).getChildFile(name + videoFileExtension(codec())),
        "*" + videoFileExtension(codec()));
    juce::Component::SafePointer<VideoEditor> safe(this);
    chooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe](const juce::FileChooser& fc) {
                              if (!safe || fc.getResult() == juce::File()) return;
                              const auto codec = safe->codec();
                              auto out = fc.getResult().withFileExtension(videoFileExtension(codec).substring(1));
                              safe->busy_ = true;
                              safe->share_.setEnabled(false);
                              const auto edit = safe->edit_;
                              const auto section = safe->section_;
                              const auto dir = videoMediaDir(safe->session_);
                              auto cancel = safe->cancel_;
                              std::weak_ptr<bool> alive = safe->alive_;
                              juce::Thread::launch([safe, edit, section, dir, out, cancel, alive, codec] {
                                  const auto t0 = juce::Time::getMillisecondCounterHiRes();
                                  const auto err = exportMusicVideo(edit, *section, dir, out, [safe, alive, cancel](double p) {
                                      juce::MessageManager::callAsync([safe, alive, p] {
                                          if (!alive.expired() && safe)
                                              safe->status_.setText("Exporting... " + juce::String(static_cast<int>(p * 100)) + "%",
                                                                    juce::dontSendNotification);
                                      });
                                      return !cancel->load();
                                  }, codec);
                                  const double secs = (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;
                                  juce::MessageManager::callAsync([safe, alive, err, out, secs] {
                                      if (alive.expired() || !safe) return;
                                      safe->busy_ = false;
                                      safe->share_.setEnabled(true);
                                      safe->status_.setText(err.isEmpty() ? "Saved " + out.getFileName() + " (" +
                                                                                juce::String(out.getSize() / (1024.0 * 1024.0), 1) +
                                                                                " MB, made in " + juce::String(secs, 0) + " s)."
                                                                          : "Export failed: " + err,
                                                            juce::dontSendNotification);
                                      if (err.isEmpty()) out.revealToUser();
                                  });
                              });
                          });
}

void VideoEditor::showCaptionsTab(bool captions) {
    inspector_->setVisible(!captions);
    captionPanel_->setVisible(captions);
    inspectorTab_.setToggleState(!captions, juce::dontSendNotification);
    captionsTab_.setToggleState(captions, juce::dontSendNotification);
    captionPanel_->refresh();
}

void VideoEditor::startTapSync(bool words) {
    if (edit_.captions.empty()) {
        status_.setText("Paste your lyrics and click Make Captions from Lyrics first.", juce::dontSendNotification);
        return;
    }
    if (!section_) return;
    stop();
    taps_.clear();
    tapMode_ = true;
    tapWords_ = words;
    setPlayhead(0);
    togglePlay();
    grabKeyboardFocus();
    status_.setText(words ? "Tap T (or Return) on every word as it's sung. Esc to stop."
                          : "Tap T (or Return) as each line starts. Esc to stop.",
                    juce::dontSendNotification);
    captionPanel_->refresh();
}

void VideoEditor::tap() {
    if (!tapMode_) return;
    taps_.push_back(playhead_);
    size_t total = 0;
    for (const auto& l : edit_.captions) total += tapWords_ ? l.words.size() : 1;
    status_.setText("Tapped " + juce::String(static_cast<int>(taps_.size())) + " of " + juce::String(static_cast<int>(total)) +
                        (tapWords_ ? " words" : " lines") + ".  Esc to stop.",
                    juce::dontSendNotification);
    if (taps_.size() >= total) finishTapSync();
}

void VideoEditor::finishTapSync() {
    if (!tapMode_) return;
    tapMode_ = false;
    stop();
    if (!taps_.empty()) {
        const auto taps = taps_;
        const bool words = tapWords_;
        change([&](ynot::VideoEdit& e) {
            if (words) ynot::applyWordTaps(e.captions, taps);
            else ynot::applyLineTaps(e.captions, taps);
        });
        status_.setText("Captions synced (" + juce::String(static_cast<int>(taps.size())) +
                            " taps). Select a line to nudge it by 50 ms if needed.",
                        juce::dontSendNotification);
    }
    captionPanel_->refresh();
}

namespace {
class DownloadListener : public juce::URL::DownloadTaskListener {
public:
    std::function<void(double)> onProgress;
    std::function<void(bool)> onDone;
    void finished(juce::URL::DownloadTask*, bool success) override {
        auto f = onDone;
        juce::MessageManager::callAsync([f, success] { if (f) f(success); });
    }
    void progress(juce::URL::DownloadTask*, juce::int64 done, juce::int64 total) override {
        if (total <= 0) return;
        auto f = onProgress;
        const double p = static_cast<double>(done) / static_cast<double>(total);
        juce::MessageManager::callAsync([f, p] { if (f) f(p); });
    }
};
}  // namespace

void VideoEditor::downloadWhisperModel(int modelIndex, std::function<void()> then) {
    const auto& m = whisperModels()[static_cast<size_t>(std::clamp(modelIndex, 0, static_cast<int>(whisperModels().size()) - 1))];
    const auto file = whisperModelFile(m);
    file.getParentDirectory().createDirectory();
    const auto part = file.withFileExtension("download");
    auto listener = std::make_unique<DownloadListener>();
    juce::Component::SafePointer<VideoEditor> safe(this);
    const juce::String name = m.name;
    listener->onProgress = [safe, name](double p) {
        if (safe) safe->status_.setText("Downloading " + name + "... " + juce::String(static_cast<int>(p * 100)) + "%",
                                        juce::dontSendNotification);
    };
    listener->onDone = [safe, part, file, then](bool ok) {
        if (!safe) return;
        safe->download_.reset();
        if (!ok || !part.existsAsFile() || part.getSize() < 1000000) {
            part.deleteFile();
            safe->status_.setText("The speech model didn't download. Check the internet connection and try again.",
                                  juce::dontSendNotification);
            return;
        }
        file.deleteFile();
        part.moveFileTo(file);
        if (then) then();
    };
    download_ = whisperModelUrl(m).downloadToFile(part, juce::URL::DownloadTaskOptions().withListener(listener.get()));
    downloadListener_ = std::move(listener);
    if (!download_) status_.setText("Couldn't start the download.", juce::dontSendNotification);
}

void VideoEditor::autoSyncCaptions(const std::vector<std::string>& trackIds, int modelIndex, const std::string& lyrics) {
    if (!whisperBuiltIn() || !section_) return;
    if (lyrics.find_first_not_of(" \t\r\n") == std::string::npos) {
        status_.setText("Paste your lyrics first: Whisper times them, it doesn't write them.", juce::dontSendNotification);
        return;
    }
    const auto& m = whisperModels()[static_cast<size_t>(std::clamp(modelIndex, 0, static_cast<int>(whisperModels().size()) - 1))];
    juce::Component::SafePointer<VideoEditor> safe(this);
    if (!whisperModelFile(m).existsAsFile()) {
        const auto ids = trackIds;
        juce::AlertWindow::showOkCancelBox(
            juce::MessageBoxIconType::QuestionIcon, "Download the speech model?",
            juce::String(m.name) + " is about " + juce::String(m.sizeMB) + " MB. It downloads once and stays on this "
            "computer; your music never leaves it.",
            "Download", "Cancel", nullptr,
            juce::ModalCallbackFunction::create([safe, ids, modelIndex, lyrics](int r) {
                if (r == 1 && safe)
                    safe->downloadWhisperModel(modelIndex, [safe, ids, modelIndex, lyrics] {
                        if (safe) safe->autoSyncCaptions(ids, modelIndex, lyrics);
                    });
            }));
        return;
    }
    // The captions to time: from the lyrics box.
    auto lines = ynot::captionsFromLyrics(lyrics);
    if (lines.empty()) return;
    // Render just the chosen tracks for the video's part of the song (plugins load here, on the
    // message thread; the render and recognition run in the background).
    ynot::Project solo = session_.project();
    if (!trackIds.empty())
        for (auto& t : solo.tracks)
            t.mute = std::find(trackIds.begin(), trackIds.end(), t.id) == trackIds.end() && t.kind != ynot::TrackKind::Bus;
    ExportSettings es;
    es.sampleRate = 48000;
    auto* media = session_.mediaProvider();
    if (!media) return;
    auto job = std::make_shared<ExportJob>(prepareExport(solo, *media, session_.pluginHost(), es));
    job->startFrame = static_cast<int64_t>(edit_.songStart * job->rate);
    job->endFrame = job->startFrame + static_cast<int64_t>(edit_.duration * job->rate);
    job->autoTail = false;
    if (job->engine) job->engine->seek(job->startFrame);
    const auto model = whisperModelFile(m);
    status_.setText("Listening to the vocal with Whisper...", juce::dontSendNotification);
    std::weak_ptr<bool> alive = alive_;
    juce::Thread::launch([job, model, lyrics, lines, safe, alive]() mutable {
        bool cancelled = false;
        const auto audio = renderExportAudio(*job, {}, cancelled);
        juce::String err;
        const auto heard = recognizeWords(model, audio, lyrics, err, [safe, alive](double p) {
            juce::MessageManager::callAsync([safe, alive, p] {
                if (!alive.expired() && safe)
                    safe->status_.setText("Listening to the vocal with Whisper... " + juce::String(static_cast<int>(p * 100)) + "%",
                                          juce::dontSendNotification);
            });
            return !alive.expired();
        });
        const auto stats = ynot::alignLyrics(lines, heard, 0.0);
        juce::MessageManager::callAsync([safe, alive, lines, stats, err, heard] {
            if (alive.expired() || !safe) return;
            if (heard.empty()) {
                safe->status_.setText(err, juce::dontSendNotification);
                return;
            }
            safe->change([&](ynot::VideoEdit& e) { e.captions = lines; });
            const int pct = static_cast<int>(stats.coverage() * 100);
            safe->status_.setText("Timed by AI: " + juce::String(stats.matched) + " of " + juce::String(stats.lyricWords) +
                                      " words heard (" + juce::String(pct) + "%); the rest placed between them." +
                                      (pct < 60 ? "  Low match: pick the vocal track under Listen to, or use Tap Sync."
                                                : "  Nudge any line by 50 ms if needed."),
                                  juce::dontSendNotification);
        });
    });
}

void VideoEditor::syncSelectedToSong() {
    const auto* c = selected();
    if (!c || c->kind != ynot::VideoClipKind::Movie || !section_) return;
    const auto file = videoMediaDir(session_).getChildFile(c->media);
    const auto id = c->id;
    const auto section = section_;
    status_.setText("Listening to the video to line it up with the song...", juce::dontSendNotification);
    juce::Component::SafePointer<VideoEditor> safe(this);
    std::weak_ptr<bool> alive = alive_;
    juce::Thread::launch([file, id, section, safe, alive] {
        juce::String err;
        auto reader = openMovie(file, err);
        ynot::AudioSyncResult r;
        bool hasSound = false;
        if (reader) {
            const auto clipAudio = reader->readAudio(60.0);
            hasSound = clipAudio.frames() > 48000;
            if (hasSound) r = ynot::findAudioSync(clipAudio, section->audio, section->duration + 60.0);
        }
        juce::MessageManager::callAsync([safe, alive, id, r, hasSound, err, section] {
            if (alive.expired() || !safe) return;
            if (!hasSound) {
                safe->status_.setText(err.isNotEmpty() ? err : juce::String("This video has no sound to sync with."),
                                      juce::dontSendNotification);
                return;
            }
            if (r.confidence < 0.08) {
                safe->status_.setText("Couldn't find this performance in the part of the song the video uses. Check the "
                                      "video's Start/Length covers it, or set Source start by hand.",
                                      juce::dontSendNotification);
                return;
            }
            safe->change([&](ynot::VideoEdit& e) {
                if (auto* x = e.find(id)) {
                    x->synced = true;
                    x->syncSongTime = section->start + r.songTime;
                }
            });
            safe->status_.setText("Synced: the video lines up with the song at " + juce::String(section->start + r.songTime, 2) +
                                      " s (match " + juce::String(static_cast<int>(r.confidence * 100)) + "%). It stays locked "
                                      "when you move or trim it.",
                                  juce::dontSendNotification);
        });
    });
}

bool VideoEditor::keyPressed(const juce::KeyPress& key) {
    if (tapMode_) {
        if (key == juce::KeyPress::escapeKey) return finishTapSync(), true;
        if (key == juce::KeyPress::returnKey || key.getTextCharacter() == 't' || key.getTextCharacter() == 'T')
            return tap(), true;
    }
    const auto cmd = juce::ModifierKeys::commandModifier;
    const auto mods = key.getModifiers();
    const int code = key.getKeyCode();
    if (key == juce::KeyPress('z', cmd, 0)) return undo(), true;
    if (key == juce::KeyPress('z', cmd | juce::ModifierKeys::shiftModifier, 0)) return redo(), true;
    if (key == juce::KeyPress('e', cmd, 0)) return exportVideo(), true;
    if (key == juce::KeyPress('b', cmd, 0)) {
        const double t = playhead_;
        change([t](ynot::VideoEdit& e) { ynot::bladeAt(e, t); });
        return true;
    }
    if (key == juce::KeyPress('=', cmd, 0)) return timeline_->zoomBy(1.4), true;
    if (key == juce::KeyPress('-', cmd, 0)) return timeline_->zoomBy(1 / 1.4), true;
    if (key == juce::KeyPress::spaceKey) return togglePlay(), true;
    if (key == juce::KeyPress::homeKey) return setPlayhead(0), true;
    if (key == juce::KeyPress::endKey) return setPlayhead(edit_.duration - frameDuration()), true;
    if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey) {
        if (selectedId_.empty()) return false;
        const auto id = selectedId_;
        change([id](ynot::VideoEdit& e) { ynot::rippleDelete(e, id); });
        return true;
    }
    if (code == juce::KeyPress::leftKey || code == juce::KeyPress::rightKey) {
        const double step = frameDuration() * (mods.isShiftDown() ? 10 : 1) * (code == juce::KeyPress::leftKey ? -1 : 1);
        return setPlayhead(playhead_ + step), true;
    }
    if (code == juce::KeyPress::upKey || code == juce::KeyPress::downKey) {  // previous / next edit point
        std::vector<double> edits{0, edit_.duration};
        for (const auto* c : edit_.storyline()) edits.push_back(c->start);
        std::sort(edits.begin(), edits.end());
        double to = playhead_;
        if (code == juce::KeyPress::upKey) {
            for (double t : edits)
                if (t < playhead_ - 1e-6) to = t;
        } else {
            for (auto it = edits.rbegin(); it != edits.rend(); ++it)
                if (*it > playhead_ + 1e-6) to = *it;
        }
        return setPlayhead(to), true;
    }
    if (mods.isCommandDown() || mods.isCtrlDown() || mods.isAltDown()) return false;
    switch (juce::CharacterFunctions::toLowerCase(key.getTextCharacter())) {
        case 'a': tool_ = Tool::Select; selectTool_.setToggleState(true, juce::dontSendNotification); return true;
        case 'b': tool_ = Tool::Blade; bladeTool_.setToggleState(true, juce::dontSendNotification); return true;
        case 'k': stop(); return true;
        case 'l': if (!playing_) togglePlay(); return true;
        case 'j': stop(); setPlayhead(playhead_ - 2.0); return true;
        case 'e': {
            const auto c = browserItemClip();
            std::string id;
            change([&](ynot::VideoEdit& e) {
                id = c.kind == ynot::VideoClipKind::Title || (c.kind == ynot::VideoClipKind::Visualizer && c.opacity < 1)
                         ? ynot::connectClip(e, c, playhead_)
                         : ynot::appendClip(e, c);
            });
            selectClip(id);
            return true;
        }
        case 'w': {
            const auto c = browserItemClip();
            std::string id;
            change([&](ynot::VideoEdit& e) { id = ynot::insertClip(e, c, playhead_); });
            selectClip(id);
            return true;
        }
        case 'q': {
            const auto c = browserItemClip();
            std::string id;
            change([&](ynot::VideoEdit& e) { id = ynot::connectClip(e, c, playhead_); });
            selectClip(id);
            return true;
        }
        case 'z':
            if (mods.isShiftDown()) return timeline_->zoomToFit(), true;
            break;
        default: break;
    }
    return false;
}

}  // namespace ynotapp
