#include "MoodLight.h"

#include <cmath>

#include "SceneVisualizer.h"

namespace ynotapp {

namespace {
juce::File settingsFile() {
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("Ynot").getChildFile("mood.json");
}
juce::Colour col(const ynot::MoodRgb& c, float brightness) {
    return juce::Colour::fromFloatRGBA(c.r * brightness, c.g * brightness, c.b * brightness, 1.f);
}

// The full-screen view.
class MoodView : public juce::Component {
public:
    explicit MoodView(MoodController& c) : c_(c) { setWantsKeyboardFocus(true); }
    std::function<void()> onExit, onSpace;
    void paint(juce::Graphics& g) override {
        g.fillAll(juce::Colours::black);
        if (c_.frame()) c_.paint(g, getLocalBounds().toFloat(), 1.f);
        if (juce::Time::getMillisecondCounter() - shownAt_ < 4000) {  // a hint for a few seconds
            g.setColour(juce::Colours::white.withAlpha(0.6f));
            g.setFont(juce::FontOptions(16.f));
            g.drawText("Ynot Mood  -  Space: play / stop   Esc: back to the tracks", getLocalBounds().reduced(24).removeFromBottom(24),
                       juce::Justification::centredLeft);
        }
    }
    bool keyPressed(const juce::KeyPress& k) override {
        if (k == juce::KeyPress::escapeKey) return onExit && (onExit(), true);
        if (k == juce::KeyPress::spaceKey) return onSpace && (onSpace(), true);
        return false;
    }
    void mouseDoubleClick(const juce::MouseEvent&) override {
        if (onExit) onExit();
    }

private:
    MoodController& c_;
    juce::uint32 shownAt_ = juce::Time::getMillisecondCounter();
};

class MoodWindow : public juce::DocumentWindow {
public:
    MoodWindow(MoodController& c, std::function<void()> onClose)
        : juce::DocumentWindow("Ynot Mood", juce::Colours::black, juce::DocumentWindow::closeButton), onClose_(std::move(onClose)) {
        auto* v = new MoodView(c);
        view_ = v;
        v->onExit = [this] { closeButtonPressed(); };
        setUsingNativeTitleBar(true);
        setContentOwned(v, false);
        setResizable(true, false);
        const auto area = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()->totalArea;
        setBounds(area);
        setVisible(true);
#if !(JUCE_IOS || JUCE_ANDROID)
        setFullScreen(true);
#endif
        toFront(true);
        v->grabKeyboardFocus();
    }
    void closeButtonPressed() override {
        auto f = onClose_;
        juce::MessageManager::callAsync([f] { if (f) f(); });
    }
    MoodView* view_ = nullptr;

private:
    std::function<void()> onClose_;
};
}  // namespace

MoodSettings MoodSettings::load() {
    MoodSettings s;
    if (auto j = juce::JSON::parse(settingsFile()); j.isObject()) {
        s.on = static_cast<bool>(j.getProperty("on", false));
        s.style = ynot::moodStyleFromId(j.getProperty("style", "chill").toString().toStdString());
        s.motion = j.getProperty("motion", "beat").toString() == "steady" ? ynot::MoodMotion::Steady : ynot::MoodMotion::Beat;
        s.fullScreen = false;  // always starts behind the tracks
        s.scene = static_cast<int>(j.getProperty("scene", 0));
    }
    return s;
}

void MoodSettings::save() const {
    auto* o = new juce::DynamicObject();
    o->setProperty("on", on);
    o->setProperty("style", juce::String(ynot::moodStyleId(style)));
    o->setProperty("motion", motion == ynot::MoodMotion::Steady ? "steady" : "beat");
    o->setProperty("scene", scene);
    settingsFile().getParentDirectory().createDirectory();
    settingsFile().replaceWithText(juce::JSON::toString(juce::var(o)));
}

void paintMood(juce::Graphics& g, juce::Rectangle<float> area, const ynot::MoodFrame& f, float strength) {
    const float b = f.brightness * strength;
    // The wash: a gradient between the first two colours, slowly turning.
    const auto c = area.getCentre();
    const float rad = std::hypot(area.getWidth(), area.getHeight()) * 0.5f;
    const juce::Point<float> dir(std::cos(f.swirl) * rad, std::sin(f.swirl) * rad);
    juce::ColourGradient wash(col(f.colours[0], b * 0.55f), c - dir, col(f.colours[1], b * 0.55f), c + dir, false);
    g.setGradientFill(wash);
    g.setOpacity(strength);
    g.fillRect(area);
    g.setOpacity(1.f);
    // Three soft lights drifting (and swelling on the beat).
    for (int i = 0; i < 3; ++i) {
        const float t = f.drift * (0.11f + 0.05f * static_cast<float>(i)) + static_cast<float>(i) * 2.1f;
        const juce::Point<float> p(area.getX() + area.getWidth() * (0.5f + 0.38f * std::sin(t * 1.3f + static_cast<float>(i))),
                                   area.getY() + area.getHeight() * (0.5f + 0.35f * std::cos(t * 0.9f + static_cast<float>(i) * 1.7f)));
        const float r = std::min(area.getWidth(), area.getHeight()) * (0.35f + 0.12f * f.pulse + 0.05f * static_cast<float>(i));
        const auto colour = col(f.colours[static_cast<size_t>((i + 2) % 3)], std::min(1.f, b * 1.3f));
        juce::ColourGradient light(colour.withAlpha(0.55f * strength), p, colour.withAlpha(0.f), p.translated(r, 0), true);
        g.setGradientFill(light);
        g.fillEllipse(juce::Rectangle<float>(r * 2, r * 2).withCentre(p));
    }
    // The beat flash.
    if (f.pulse > 0.01f) {
        g.setColour(col(f.colours[2], 1.f).brighter(0.5f).withAlpha(0.22f * f.pulse * strength));
        g.fillRect(area);
    }
}

MoodController::MoodController(Session& session) : session_(session) { settings = MoodSettings::load(); }

MoodController::~MoodController() {
    stopTimer();
    window_.reset();
}

void MoodController::apply() {
    settings.save();
    if (settings.on) {
        if (!isTimerRunning()) startTimerHz(30);
        if (settings.fullScreen && !window_) openWindow();
        if (!settings.fullScreen && window_) closeWindow();
    } else {
        stopTimer();
        closeWindow();
        frame_.reset();
        if (onBackgroundFrame) onBackgroundFrame(std::nullopt);
    }
    if (settings.on) timerCallback();
}

void MoodController::paint(juce::Graphics& g, juce::Rectangle<float> area, float strength) const {
    if (!frame_) return;
    if (settings.scene < 0) {
        paintMood(g, area, *frame_, strength);
        return;
    }
    // The mood's colours (they move with the beat or drift), made bright for the scene.
    SceneColours c;
    for (size_t i = 0; i < 3; ++i) {
        const auto& m = frame_->colours[i];
        c[i] = juce::Colour::fromFloatRGBA(m.r, m.g, m.b, 1.f);
    }
    drawScene(g, area, static_cast<ynot::VisualScene>(std::min(settings.scene, ynot::kVisualSceneCount - 1)), live_.frame, drive_, c, strength);
}

void MoodController::openWindow() {
    window_ = std::make_unique<MoodWindow>(*this, [this] {
        settings.fullScreen = false;  // Esc / close: back to the tracks
        closeWindow();
        settings.save();
        if (onSettingsChanged) onSettingsChanged();
    });
    if (auto* w = dynamic_cast<MoodWindow*>(window_.get()))
        w->view_->onSpace = [this] { if (onTogglePlay) onTogglePlay(); };
}

void MoodController::closeWindow() { window_.reset(); }

void MoodController::timerCallback() {
    double beats = 0;
    int perBar = 4;
    if (session_.hasProject()) {
        const auto& p = session_.project();
        beats = static_cast<double>(session_.positionTick()) / static_cast<double>(std::max<int64_t>(1, p.beatTicks()));
        perBar = std::max(1, p.timeSigNumerator);
    }
    // Level: quick to rise, slow to fall, scaled so a normal mix sits around the middle.
    const double target = std::clamp(static_cast<double>(session_.outputLevel()) * 3.5, 0.0, 1.0);
    level_ += (target - level_) * (target > level_ ? 0.5 : 0.08);
    frame_ = ynot::moodFrame(settings.style, settings.motion, juce::Time::getMillisecondCounterHiRes() / 1000.0, beats, perBar,
                             level_, session_.isPlaying());
    // The scene follows the live music: spectrum, bass and beats from what's playing; the beat
    // and bar hits come from the song's own grid while it plays.
    if (settings.scene >= 0) {
        const double dt = 1.0 / 30.0;
        session_.recentOutput(samples_, 2048);
        const auto& vf = ynot::analyzeLive(live_, samples_.data(), static_cast<int>(samples_.size()), std::max(8000.0, session_.sampleRate()), dt);
        const auto beatNow = static_cast<int64_t>(std::floor(beats));
        const bool beatStart = session_.isPlaying() && beatNow != lastBeat_ && lastBeat_ >= 0;
        const bool barStart = beatStart && beatNow % perBar == 0;
        lastBeat_ = session_.isPlaying() ? beatNow : -1;
        ynot::VisualFrame f = vf;
        auto sync = ynot::VisualSync::Beat;
        if (settings.motion == ynot::MoodMotion::Steady) {  // steady: ignores the beat, gentle flow
            sync = ynot::VisualSync::Energy;
            f.level = 0.35f;
        } else if (settings.style == ynot::MoodStyle::Chill || settings.style == ynot::MoodStyle::Ocean ||
                   settings.style == ynot::MoodStyle::Forest) {
            sync = ynot::VisualSync::Energy;  // calmer moods flow with the energy instead of hitting
        }
        drive_ = ynot::stepDrive(drive_, f, dt, sync, beatStart, barStart);
        live_.frame = vf;
    }
    if (window_) {
        if (auto* c = window_->getContentComponent()) c->repaint();
        if (onBackgroundFrame) onBackgroundFrame(std::nullopt);  // full screen: the tracks stay plain
    } else if (onBackgroundFrame) {
        onBackgroundFrame(frame_);
    }
}

juce::PopupMenu MoodController::menu() {
    juce::PopupMenu m;
    m.addItem("Mood light on", true, settings.on, [this] {
        settings.on = !settings.on;
        apply();
        if (onSettingsChanged) onSettingsChanged();
    });
    m.addSectionHeader("Motion");
    m.addItem("Follow the beat (pulses, colours change each bar)", true, settings.motion == ynot::MoodMotion::Beat, [this] {
        settings.motion = ynot::MoodMotion::Beat;
        settings.on = true;
        apply();
        if (onSettingsChanged) onSettingsChanged();
    });
    m.addItem("Steady (slow drifting colours)", true, settings.motion == ynot::MoodMotion::Steady, [this] {
        settings.motion = ynot::MoodMotion::Steady;
        settings.on = true;
        apply();
        if (onSettingsChanged) onSettingsChanged();
    });
    m.addSectionHeader("Visual");
    m.addItem("Glow (soft colour wash)", true, settings.scene < 0, [this] {
        settings.scene = -1;
        settings.on = true;
        apply();
        if (onSettingsChanged) onSettingsChanged();
    });
    for (int i = 0; i < ynot::kVisualSceneCount; ++i)
        m.addItem(ynot::visualSceneName(static_cast<ynot::VisualScene>(i)), true, settings.scene == i, [this, i] {
            settings.scene = i;
            settings.on = true;
            apply();
            if (onSettingsChanged) onSettingsChanged();
        });
    m.addSectionHeader("Colours");
    for (const auto& [style, name] : ynot::moodStyles())
        m.addItem(name, true, settings.style == style, [this, s = style] {
            settings.style = s;
            settings.on = true;
            apply();
            if (onSettingsChanged) onSettingsChanged();
        });
    m.addSectionHeader("Show");
    m.addItem("Behind the tracks", true, settings.on && !settings.fullScreen, [this] {
        settings.on = true;
        settings.fullScreen = false;
        apply();
        if (onSettingsChanged) onSettingsChanged();
    });
    m.addItem("Full screen (Esc to come back)", true, settings.on && settings.fullScreen, [this] {
        settings.on = true;
        settings.fullScreen = true;
        apply();
        if (onSettingsChanged) onSettingsChanged();
    });
    m.addSeparator();
    m.addItem("Export a visualizer video (Visualizer Studio)...", onOpenStudio != nullptr, false, [this] {
        if (onOpenStudio) onOpenStudio();
    });
    return m;
}

}  // namespace ynotapp
