#include "MasterSuitePanel.h"

#include <cmath>
#include <complex>
#include <iostream>

#include "ynot/demo.hpp"

namespace ynotapp {

namespace {
constexpr int kFft = 4096;
const juce::Colour kModuleColours[5] = {juce::Colour(0xff35d0ff), juce::Colour(0xffff9a3c), juce::Colour(0xffa070ff),
                                        juce::Colour(0xffff5fa8), juce::Colour(0xff4be08a)};

void fft(std::vector<std::complex<float>>& a) {
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const float ang = -2.f * juce::MathConstants<float>::pi / static_cast<float>(len);
        const std::complex<float> wl(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < n; i += len) {
            std::complex<float> w(1.f, 0.f);
            for (size_t k = 0; k < len / 2; ++k) {
                const auto u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

const ynot::PluginInstance* findSuite(const ynot::Project& p, const std::string& pid) {
    for (const auto& x : p.masterInserts)
        if (x.id == pid) return &x;
    return nullptr;
}

class SuiteWindow : public juce::DocumentWindow {
public:
    SuiteWindow(Session& s, const Theme& theme, const std::string& pid)
        : juce::DocumentWindow("Ynot Master Suite", juce::Colour(0xff0b0d14), juce::DocumentWindow::allButtons), pid_(pid) {
        setUsingNativeTitleBar(true);
        setContentOwned(new MasterSuitePanel(s, theme, pid), true);
        setResizable(true, false);
        setResizeLimits(900, 620, 3000, 2000);
        centreWithSize(1200, 780);
        setVisible(true);
        toFront(true);
    }
    void closeButtonPressed() override { setVisible(false); }
    const std::string& pid() const { return pid_; }

private:
    std::string pid_;
};

std::vector<std::unique_ptr<SuiteWindow>>& windows() {
    static std::vector<std::unique_ptr<SuiteWindow>> w;
    return w;
}
}  // namespace

std::string MasterSuitePanel::ensureOnMaster(Session& session) {
    if (!session.hasProject()) return {};
    for (const auto& x : session.project().masterInserts)
        if (x.uid == ynot::kBuiltinMasterSuite) return x.id;
    std::string id;
    session.edit([&](ynot::Project& p) {
        auto inst = ynot::makeBuiltin(ynot::kBuiltinMasterSuite, "Ynot Master Suite");
        inst.params = ynot::masterSuitePresets().front().settings.toJson();
        id = inst.id;
        p.masterInserts.push_back(inst);
    });
    return id;
}

void MasterSuitePanel::open(Session& session, const Theme& theme) {
    const auto id = ensureOnMaster(session);
    if (!id.empty()) show(session, theme, id);
}

void MasterSuitePanel::show(Session& session, const Theme& theme, const std::string& pluginId) {
    auto& ws = windows();
    ws.erase(std::remove_if(ws.begin(), ws.end(), [](const auto& w) { return !w->isVisible(); }), ws.end());
    for (auto& w : ws)
        if (w->pid() == pluginId) {
            w->setVisible(true);
            w->toFront(true);
            return;
        }
    ws.push_back(std::make_unique<SuiteWindow>(session, theme, pluginId));
}

MasterSuitePanel::MasterSuitePanel(Session& session, const Theme& theme, const std::string& pluginId)
    : session_(session), theme_(theme), pid_(pluginId), live_(ynot::masterSuiteLive(pluginId)) {
    pre_.fill(-120.f);
    post_.fill(-120.f);
    if (const auto* pl = findSuite(session_.project(), pid_)) settings_ = ynot::MasterSuiteSettings::fromJson(pl->params);
    title_.setText("Ynot Master Suite", juce::dontSendNotification);
    title_.setFont(juce::FontOptions(20.f, juce::Font::bold));
    title_.setColour(juce::Label::textColourId, juce::Colours::white);
    addAndMakeVisible(title_);
    preset_.setTextWhenNothingSelected("Presets...");
    int id = 1;
    for (const auto& p : ynot::masterSuitePresets()) preset_.addItem(p.name, id++);
    preset_.onChange = [this] {
        if (preset_.getSelectedId() > 0) applyPreset(preset_.getSelectedId() - 1);
    };
    preset_.setTooltip("Starting points by style; everything stays adjustable");
    addAndMakeVisible(preset_);
    compare_.setClickingTogglesState(true);
    compare_.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xffff9a3c));
    compare_.setTooltip("Hear the song without the suite, at the same loudness, for a fair before/after");
    compare_.onClick = [this] { live_->compare = compare_.getToggleState(); };
    addAndMakeVisible(compare_);
    bypass_.setClickingTogglesState(true);
    bypass_.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff4be08a));
    bypass_.onClick = [this] {
        const bool on = bypass_.getToggleState();
        session_.edit([&](ynot::Project& p) {
            for (auto& x : p.masterInserts)
                if (x.id == pid_) x.bypassed = !on;
        });
        bypass_.setButtonText(on ? "Suite on" : "Suite off");
    };
    addAndMakeVisible(bypass_);
    for (int m = 0; m < 5; ++m) {
        auto& t = tiles_[static_cast<size_t>(m)];
        t.name.setButtonText(ynot::suiteModuleName(m));
        t.name.setColour(juce::TextButton::buttonColourId, kModuleColours[m].withAlpha(0.25f));
        t.name.setColour(juce::TextButton::buttonOnColourId, kModuleColours[m].withAlpha(0.75f));
        t.name.setClickingTogglesState(false);
        t.name.onClick = [this, m] { selectModule(m); };
        t.power.setClickingTogglesState(true);
        t.power.setColour(juce::TextButton::buttonOnColourId, kModuleColours[m]);
        t.power.onClick = [this, m] {
            const bool on = tiles_[static_cast<size_t>(m)].power.getToggleState();
            switch (m) {
                case 0: settings_.eqOn = on; break;
                case 1: settings_.dynOn = on; break;
                case 2: settings_.imgOn = on; break;
                case 3: settings_.excOn = on; break;
                default: settings_.maxOn = on; break;
            }
            tiles_[static_cast<size_t>(m)].power.setButtonText(on ? "On" : "Off");
            changed(true);
        };
        auto move = [this, m](int dir) {
            auto& o = settings_.order;
            for (int i = 0; i < 4; ++i)
                if (o[static_cast<size_t>(i)] == m) {
                    const int j = i + dir;
                    if (j >= 0 && j < 4) std::swap(o[static_cast<size_t>(i)], o[static_cast<size_t>(j)]);
                    break;
                }
            resized();
            changed(true);
        };
        t.left.onClick = [move] { move(-1); };
        t.right.onClick = [move] { move(1); };
        t.left.setTooltip("Earlier in the chain");
        t.right.setTooltip("Later in the chain");
        for (juce::Component* c : std::initializer_list<juce::Component*>{&t.name, &t.power, &t.left, &t.right}) addAndMakeVisible(c);
        if (m == 4) t.left.setVisible(false), t.right.setVisible(false);  // the Maximizer is always last
    }
    if (const auto* pl = findSuite(session_.project(), pid_)) {
        bypass_.setToggleState(!pl->bypassed, juce::dontSendNotification);
        bypass_.setButtonText(pl->bypassed ? "Suite off" : "Suite on");
    }
    live_->setSettings(settings_);
    selectModule(4);
    setWantsKeyboardFocus(true);
    startTimerHz(30);
}

MasterSuitePanel::~MasterSuitePanel() {
    stopTimer();
    if (dirty_) commit();
    live_->compare = false;
}

void MasterSuitePanel::applyPreset(int index) {
    if (index < 0 || index >= static_cast<int>(ynot::masterSuitePresets().size())) return;
    settings_ = ynot::masterSuitePresets()[static_cast<size_t>(index)].settings;
    preset_.setSelectedId(index + 1, juce::dontSendNotification);
    selectModule(module_);
    changed(true);
}

void MasterSuitePanel::changed(bool commitNow) {
    live_->setSettings(settings_);  // heard on the next audio block
    dirty_ = true;
    quietTicks_ = 0;
    if (commitNow) commit();
    repaint();
}

void MasterSuitePanel::commit() {
    dirty_ = false;
    session_.edit([&](ynot::Project& p) {
        for (auto& x : p.masterInserts)
            if (x.id == pid_) x.params = settings_.toJson();
    });
}

void MasterSuitePanel::selectModule(int m) {
    module_ = std::clamp(m, 0, 4);
    for (int i = 0; i < 5; ++i) {
        auto& t = tiles_[static_cast<size_t>(i)];
        t.name.setToggleState(i == module_, juce::dontSendNotification);
        const bool on = i == 0 ? settings_.eqOn : i == 1 ? settings_.dynOn : i == 2 ? settings_.imgOn : i == 3 ? settings_.excOn : settings_.maxOn;
        t.power.setToggleState(on, juce::dontSendNotification);
        t.power.setButtonText(on ? "On" : "Off");
    }
    buildControls();
    resized();
    repaint();
}

void MasterSuitePanel::buildControls() {
    knobs_.clear();
    auto add = [this](const juce::String& name, double lo, double hi, double step, const juce::String& unit, std::function<double()> get,
                      std::function<void(double)> set, bool log = false) {
        auto k = std::make_unique<Knob>();
        k->get = std::move(get);
        k->set = std::move(set);
        k->slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        k->slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 70, 16);
        k->slider.setRange(lo, hi, step);
        if (log) k->slider.setSkewFactorFromMidPoint(std::sqrt(lo * hi));
        k->slider.setTextValueSuffix(unit);
        k->slider.setColour(juce::Slider::rotarySliderFillColourId, kModuleColours[module_]);
        k->slider.setColour(juce::Slider::rotarySliderOutlineColourId, juce::Colour(0xff2a2f3d));
        k->slider.setColour(juce::Slider::thumbColourId, juce::Colours::white);
        k->slider.setColour(juce::Slider::textBoxTextColourId, juce::Colours::white);
        k->slider.setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        k->slider.setValue(k->get(), juce::dontSendNotification);
        auto* raw = k.get();
        k->slider.onValueChange = [this, raw] {
            raw->set(raw->slider.getValue());
            changed();
        };
        k->slider.onDragEnd = [this] { commit(); };
        k->label.setText(name, juce::dontSendNotification);
        k->label.setJustificationType(juce::Justification::centred);
        k->label.setColour(juce::Label::textColourId, juce::Colour(0xffaab2c8));
        k->label.setFont(juce::FontOptions(11.f));
        addAndMakeVisible(k->slider);
        addAndMakeVisible(k->label);
        knobs_.push_back(std::move(k));
    };
    auto& s = settings_;
    switch (module_) {
        case 0: {
            const char* names[5] = {"Low shelf", "Low mids", "Mids", "Presence", "Air (high shelf)"};
            for (int b = 0; b < 5; ++b) {
                auto* band = &s.eq[static_cast<size_t>(b)];
                add(juce::String(names[b]) + " freq", 20, 20000, 1, " Hz", [band] { return band->freq; }, [band](double v) { band->freq = v; }, true);
                add(juce::String(names[b]) + " gain", -18, 18, 0.1, " dB", [band] { return band->gainDb; }, [band](double v) { band->gainDb = v; });
                add(juce::String(names[b]) + " Q", 0.2, 8, 0.01, "", [band] { return band->q; }, [band](double v) { band->q = v; }, true);
            }
            break;
        }
        case 1: {
            add("Low / mid split", 40, 600, 1, " Hz", [&s] { return s.xLow; }, [&s](double v) { s.xLow = v; }, true);
            add("Mid / high split", 800, 10000, 1, " Hz", [&s] { return s.xHigh; }, [&s](double v) { s.xHigh = v; }, true);
            const char* bands[3] = {"Low", "Mid", "High"};
            for (int b = 0; b < 3; ++b) {
                auto* c = &s.dyn[static_cast<size_t>(b)];
                const juce::String n(bands[b]);
                add(n + " threshold", -60, 0, 0.1, " dB", [c] { return c->thresholdDb; }, [c](double v) { c->thresholdDb = v; });
                add(n + " ratio", 1, 20, 0.1, ":1", [c] { return c->ratio; }, [c](double v) { c->ratio = v; }, true);
                add(n + " attack", 0.1, 200, 0.1, " ms", [c] { return c->attackMs; }, [c](double v) { c->attackMs = v; }, true);
                add(n + " release", 10, 2000, 1, " ms", [c] { return c->releaseMs; }, [c](double v) { c->releaseMs = v; }, true);
                add(n + " makeup", -12, 12, 0.1, " dB", [c] { return c->makeupDb; }, [c](double v) { c->makeupDb = v; });
            }
            break;
        }
        case 2: {
            add("Low / mid split", 40, 600, 1, " Hz", [&s] { return s.xLow; }, [&s](double v) { s.xLow = v; }, true);
            add("Mid / high split", 800, 10000, 1, " Hz", [&s] { return s.xHigh; }, [&s](double v) { s.xHigh = v; }, true);
            const char* bands[3] = {"Low width", "Mid width", "High width"};
            for (int b = 0; b < 3; ++b) {
                auto* w = &s.width[static_cast<size_t>(b)];
                add(bands[b], 0, 2, 0.01, "", [w] { return *w; }, [w](double v) { *w = v; });
            }
            break;
        }
        case 3:
            add("Drive", 0, 1, 0.01, "", [&s] { return s.drive; }, [&s](double v) { s.drive = v; });
            add("Mix", 0, 1, 0.01, "", [&s] { return s.mix; }, [&s](double v) { s.mix = v; });
            add("From", 800, 12000, 1, " Hz", [&s] { return s.exciterHz; }, [&s](double v) { s.exciterHz = v; }, true);
            add("Warmth", 0, 1, 0.01, "", [&s] { return s.warmth; }, [&s](double v) { s.warmth = v; });
            break;
        default:
            add("Push", 0, 18, 0.1, " dB", [&s] { return s.pushDb; }, [&s](double v) { s.pushDb = v; });
            add("Ceiling", -6, 0, 0.1, " dB", [&s] { return s.ceilingDb; }, [&s](double v) { s.ceilingDb = v; });
            add("Release", 5, 1000, 1, " ms", [&s] { return s.releaseMs; }, [&s](double v) { s.releaseMs = v; }, true);
            add("Output", -12, 12, 0.1, " dB", [&s] { return s.outputDb; }, [&s](double v) { s.outputDb = v; });
            break;
    }
}

void MasterSuitePanel::resized() {
    auto r = getLocalBounds().reduced(14);
    auto top = r.removeFromTop(34);
    title_.setBounds(top.removeFromLeft(260));
    bypass_.setBounds(top.removeFromRight(110));
    top.removeFromRight(8);
    compare_.setBounds(top.removeFromRight(210));
    top.removeFromRight(8);
    preset_.setBounds(top.removeFromRight(260));
    r.removeFromTop(10);
    // Controls along the bottom, module tiles above them, spectrum and meters on top.
    controlsArea_ = r.removeFromBottom(std::max(150, r.getHeight() / 4));
    r.removeFromBottom(8);
    tilesArea_ = r.removeFromBottom(40);
    r.removeFromBottom(8);
    meters_ = r.removeFromRight(230);
    r.removeFromRight(10);
    spectrum_ = r;
    // Tiles in processing order: the four modules, then the Maximizer.
    std::array<int, 5> order{settings_.order[0], settings_.order[1], settings_.order[2], settings_.order[3], 4};
    auto ta = tilesArea_;
    const int tw = ta.getWidth() / 5;
    for (int slot = 0; slot < 5; ++slot) {
        auto cell = ta.removeFromLeft(tw).reduced(3, 0);
        auto& t = tiles_[static_cast<size_t>(order[static_cast<size_t>(slot)])];
        t.power.setBounds(cell.removeFromRight(44));
        if (order[static_cast<size_t>(slot)] != 4) {
            t.right.setBounds(cell.removeFromRight(24));
            t.left.setBounds(cell.removeFromRight(24));
        }
        t.name.setBounds(cell);
    }
    // Knobs: up to 10 per row.
    if (!knobs_.empty()) {
        const int perRow = std::min(10, static_cast<int>(knobs_.size()));
        const int rows = (static_cast<int>(knobs_.size()) + perRow - 1) / perRow;
        const int kw = controlsArea_.getWidth() / perRow, kh = controlsArea_.getHeight() / rows;
        for (size_t i = 0; i < knobs_.size(); ++i) {
            const int col = static_cast<int>(i) % perRow, row = static_cast<int>(i) / perRow;
            auto cell = juce::Rectangle<int>(controlsArea_.getX() + col * kw, controlsArea_.getY() + row * kh, kw, kh).reduced(3);
            knobs_[i]->label.setBounds(cell.removeFromTop(14));
            knobs_[i]->slider.setBounds(cell);
        }
    }
}

float MasterSuitePanel::freqToX(double hz) const {
    const double t = std::log(std::clamp(hz, 20.0, 20000.0) / 20.0) / std::log(1000.0);
    return static_cast<float>(spectrum_.getX() + t * spectrum_.getWidth());
}
double MasterSuitePanel::xToFreq(float x) const {
    const double t = std::clamp((x - spectrum_.getX()) / static_cast<double>(std::max(1, spectrum_.getWidth())), 0.0, 1.0);
    return 20.0 * std::pow(1000.0, t);
}
float MasterSuitePanel::dbToY(double db) const {  // spectrum: 0 dB at the top, -96 at the bottom
    const double t = std::clamp(-db / 96.0, 0.0, 1.0);
    return static_cast<float>(spectrum_.getY() + t * spectrum_.getHeight());
}
float MasterSuitePanel::eqDbToY(double db) const {  // EQ: +/-18 dB around the middle
    return static_cast<float>(spectrum_.getCentreY() - db / 18.0 * spectrum_.getHeight() * 0.42);
}
double MasterSuitePanel::yToEqDb(float y) const {
    return std::clamp((spectrum_.getCentreY() - y) / (spectrum_.getHeight() * 0.42) * 18.0, -18.0, 18.0);
}
juce::Point<float> MasterSuitePanel::eqNode(int band) const {
    const auto& b = settings_.eq[static_cast<size_t>(band)];
    return {freqToX(b.freq), eqDbToY(b.gainDb)};
}

void MasterSuitePanel::updateSpectrum() {
    const uint32_t w = live_->written.load(std::memory_order_acquire);
    const bool moving = w != lastWritten_;
    lastWritten_ = w;
    if (!moving) {  // stopped: fall away gently
        for (auto& v : pre_) v = std::max(-120.f, v - 2.f);
        for (auto& v : post_) v = std::max(-120.f, v - 2.f);
        return;
    }
    std::vector<std::complex<float>> a(kFft), b(kFft);
    for (int i = 0; i < kFft; ++i) {
        const auto k = static_cast<size_t>((w - kFft + static_cast<uint32_t>(i)) % ynot::MasterSuiteLive::kRing);
        const float win = 0.5f - 0.5f * std::cos(2 * juce::MathConstants<float>::pi * i / (kFft - 1));
        a[static_cast<size_t>(i)] = {0.5f * (live_->preL[k] + live_->preR[k]) * win, 0.f};
        b[static_cast<size_t>(i)] = {0.5f * (live_->postL[k] + live_->postR[k]) * win, 0.f};
    }
    fft(a);
    fft(b);
    const double sr = std::max(8000.0, session_.sampleRate());
    for (int i = 0; i < kBins; ++i) {
        const double f0 = 20.0 * std::pow(1000.0, i / static_cast<double>(kBins)), f1 = 20.0 * std::pow(1000.0, (i + 1) / static_cast<double>(kBins));
        const int k0 = std::max(1, static_cast<int>(f0 / sr * kFft)), k1 = std::max(k0, std::min(kFft / 2 - 1, static_cast<int>(f1 / sr * kFft)));
        float ma = 0, mb = 0;
        if (k1 - k0 < 2) {  // narrower than an FFT bin (the lows): interpolate, no stair steps
            const double kc = std::sqrt(f0 * f1) / sr * kFft;
            const int ki = std::clamp(static_cast<int>(kc), 1, kFft / 2 - 2);
            const float t = static_cast<float>(kc - ki);
            ma = std::abs(a[static_cast<size_t>(ki)]) * (1 - t) + std::abs(a[static_cast<size_t>(ki + 1)]) * t;
            mb = std::abs(b[static_cast<size_t>(ki)]) * (1 - t) + std::abs(b[static_cast<size_t>(ki + 1)]) * t;
        } else {
            for (int k = k0; k <= k1; ++k) {
                ma = std::max(ma, std::abs(a[static_cast<size_t>(k)]));
                mb = std::max(mb, std::abs(b[static_cast<size_t>(k)]));
            }
        }
        // dB relative to a full-scale sine through the window, with a gentle tilt (+3 dB/oct
        // from 1 kHz) so music looks level, the way engineers read spectra.
        const float tilt = static_cast<float>(3.0 * std::log2(std::sqrt(f0 * f1) / 1000.0));
        const float da = 20.f * std::log10(ma / (kFft / 4.f) + 1e-9f) + tilt, db = 20.f * std::log10(mb / (kFft / 4.f) + 1e-9f) + tilt;
        auto& pa = pre_[static_cast<size_t>(i)];
        auto& pb = post_[static_cast<size_t>(i)];
        pa = da > pa ? da : std::max(da, pa - 1.5f);  // fast up, slow fall
        pb = db > pb ? db : std::max(db, pb - 1.5f);
    }
}

void MasterSuitePanel::feedForTesting() {
    lastWritten_ = live_->written.load() - 1;
    for (int i = 0; i < 4; ++i) updateSpectrum(), lastWritten_ = live_->written.load() - 1;
    repaint();
}

void MasterSuitePanel::timerCallback() {
    const uint32_t before = live_->written.load();
    updateSpectrum();
    silentTicks_ = session_.isPlaying() && before == seenWritten_ ? silentTicks_ + 1 : 0;
    seenWritten_ = before;
    inPeak_ = std::max(live_->inPeak.load(), inPeak_ * 0.92f);
    outPeak_ = std::max(live_->outPeak.load(), outPeak_ * 0.92f);
    if (dirty_ && !isMouseButtonDownAnywhere() && ++quietTicks_ > 15) commit();  // saved half a second after a change
    // Keep the knobs in step (undo, presets).
    for (auto& k : knobs_)
        if (!k->slider.isMouseButtonDown()) k->slider.setValue(k->get(), juce::dontSendNotification);
    repaint();
}

void MasterSuitePanel::paint(juce::Graphics& g) {
    g.fillAll(juce::Colour(0xff0b0d14));
    // ---- spectrum
    const auto sp = spectrum_.toFloat();
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xff141a2e), sp.getX(), sp.getY(), juce::Colour(0xff07080d), sp.getX(), sp.getBottom(), false));
    g.fillRoundedRectangle(sp, 8.f);
    g.saveState();
    g.reduceClipRegion(spectrum_);
    g.setFont(juce::FontOptions(10.f));
    for (double f : {50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0}) {
        const float x = freqToX(f);
        g.setColour(juce::Colours::white.withAlpha(0.06f));
        g.drawVerticalLine(static_cast<int>(x), sp.getY(), sp.getBottom());
        g.setColour(juce::Colours::white.withAlpha(0.35f));
        g.drawText(f >= 1000 ? juce::String(f / 1000, 0) + "k" : juce::String(f, 0), static_cast<int>(x) + 3,
                   static_cast<int>(sp.getBottom()) - 16, 40, 12, juce::Justification::left);
    }
    for (double db : {-12.0, -24.0, -36.0, -48.0, -60.0, -72.0, -84.0}) {
        const float y = dbToY(db);
        g.setColour(juce::Colours::white.withAlpha(0.05f));
        g.drawHorizontalLine(static_cast<int>(y), sp.getX(), sp.getRight());
    }
    auto path = [&](const std::array<float, kBins>& v, bool closed) {
        juce::Path p;
        for (int i = 0; i < kBins; ++i) {
            const float x = sp.getX() + (i + 0.5f) / kBins * sp.getWidth();
            const float vv = (v[static_cast<size_t>(std::max(0, i - 1))] + 2 * v[static_cast<size_t>(i)] +
                              v[static_cast<size_t>(std::min(kBins - 1, i + 1))]) * 0.25f;
            const float y = dbToY(vv);
            if (i == 0) {
                if (closed) {
                    p.startNewSubPath(sp.getX(), sp.getBottom());
                    p.lineTo(x, y);
                } else {
                    p.startNewSubPath(x, y);
                }
            } else {
                p.lineTo(x, y);
            }
        }
        if (closed) {
            p.lineTo(sp.getRight(), sp.getBottom());
            p.closeSubPath();
        }
        return p;
    };
    // Before: a soft blue fill. After: a glowing magenta-to-gold line.
    g.setGradientFill(juce::ColourGradient(juce::Colour(0x5535d0ff), sp.getX(), sp.getY(), juce::Colour(0x0d1e3cff), sp.getX(), sp.getBottom(), false));
    g.fillPath(path(pre_, true));
    g.setColour(juce::Colour(0x9935d0ff));
    g.strokePath(path(pre_, false), juce::PathStrokeType(1.2f));
    const auto post = path(post_, false);
    juce::ColourGradient glow(juce::Colour(0xffff4fd8), sp.getX(), 0, juce::Colour(0xffffc23c), sp.getRight(), 0, false);
    glow.addColour(0.5, juce::Colour(0xffff7a59));
    for (auto [width, alpha] : {std::pair<float, float>{9.f, 0.08f}, {5.f, 0.18f}, {2.2f, 1.0f}}) {
        auto gg = glow;
        gg.multiplyOpacity(alpha);
        g.setGradientFill(gg);
        g.strokePath(post, juce::PathStrokeType(width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    // EQ curve and its five handles.
    if (settings_.eqOn || module_ == 0) {
        juce::Path eq;
        const double sr = std::max(8000.0, session_.sampleRate());
        for (int i = 0; i <= 300; ++i) {
            const double f = 20.0 * std::pow(1000.0, i / 300.0);
            const float x = freqToX(f), y = eqDbToY(ynot::masterSuiteEqResponseDb(settings_, f, sr));
            if (i == 0) eq.startNewSubPath(x, y);
            else eq.lineTo(x, y);
        }
        g.setColour(juce::Colours::white.withAlpha(0.15f));
        g.drawHorizontalLine(static_cast<int>(eqDbToY(0)), sp.getX(), sp.getRight());
        g.setColour(kModuleColours[0].withAlpha(settings_.eqOn ? 0.95f : 0.35f));
        g.strokePath(eq, juce::PathStrokeType(2.f));
        if (module_ == 0)
            for (int b = 0; b < 5; ++b) {
                const auto n = eqNode(b);
                const auto c = juce::Colour::fromHSV(0.52f + b * 0.09f, 0.75f, 1.f, 1.f);
                g.setColour(c.withAlpha(0.25f));
                g.fillEllipse(n.x - 13, n.y - 13, 26, 26);
                g.setColour(c);
                g.fillEllipse(n.x - 7, n.y - 7, 14, 14);
                g.setColour(juce::Colours::black);
                g.setFont(juce::FontOptions(10.f, juce::Font::bold));
                g.drawText(juce::String(b + 1), static_cast<int>(n.x) - 7, static_cast<int>(n.y) - 7, 14, 14, juce::Justification::centred);
            }
    }
    g.restoreState();
    g.setColour(juce::Colours::white.withAlpha(0.7f));
    g.setFont(juce::FontOptions(12.f));
    g.drawText(live_->compare ? "COMPARE: the original, at the same loudness" : "Before (blue)   After (glow)", spectrum_.reduced(12, 8),
               juce::Justification::topLeft);
    if (silentTicks_ > 30) {  // playing, but no audio is reaching the suite: say why
        const auto* pl = findSuite(session_.project(), pid_);
        const juce::String why = !pl ? "The suite isn't on the Stereo Out any more."
                                 : pl->bypassed ? "The suite is switched off (Suite on/off, top right)."
                                                : "No audio is reaching the suite. Check the Stereo Out and that the song is playing.";
        g.setColour(juce::Colour(0xffff9a3c));
        g.setFont(juce::FontOptions(15.f, juce::Font::bold));
        g.drawText(why, spectrum_.reduced(20), juce::Justification::centred);
    }
    // ---- meters
    const auto m = meters_.toFloat();
    g.setColour(juce::Colour(0xff10131d));
    g.fillRoundedRectangle(m, 8.f);
    auto mr = meters_.reduced(10);
    g.setFont(juce::FontOptions(11.f));
    auto bar = [&](juce::Rectangle<int> area, float frac, juce::Colour lo, juce::Colour hi, const juce::String& label) {
        g.setColour(juce::Colour(0xff1d2230));
        g.fillRoundedRectangle(area.toFloat(), 3.f);
        auto fill = area.toFloat().withTop(area.getBottom() - area.getHeight() * std::clamp(frac, 0.f, 1.f));
        g.setGradientFill(juce::ColourGradient(lo, 0, static_cast<float>(area.getBottom()), hi, 0, static_cast<float>(area.getY()), false));
        g.fillRoundedRectangle(fill, 3.f);
        g.setColour(juce::Colour(0xffaab2c8));
        g.drawText(label, area.getX() - 6, area.getBottom() + 2, area.getWidth() + 12, 14, juce::Justification::centred);
    };
    auto levels = mr.removeFromTop(mr.getHeight() / 2);
    auto toFrac = [](float lin) { return lin > 1e-6f ? (20.f * std::log10(lin) + 60.f) / 60.f : 0.f; };
    const int bw = 26;
    auto lv = levels.withTrimmedBottom(18);
    bar(lv.removeFromLeft(bw), toFrac(inPeak_), juce::Colour(0xff2bd96b), juce::Colour(0xffff3b30), "In");
    lv.removeFromLeft(10);
    bar(lv.removeFromLeft(bw), toFrac(outPeak_), juce::Colour(0xff2bd96b), juce::Colour(0xffff3b30), "Out");
    lv.removeFromLeft(14);
    // Loudness numbers.
    g.setColour(juce::Colours::white);
    g.setFont(juce::FontOptions(26.f, juce::Font::bold));
    const float lo = live_->lufsOut.load(), li = live_->lufsIn.load();
    g.drawText(lo > -69 ? juce::String(lo, 1) : juce::String("-"), lv.removeFromTop(34), juce::Justification::centredLeft);
    g.setFont(juce::FontOptions(11.f));
    g.setColour(juce::Colour(0xffaab2c8));
    g.drawText("LUFS out (momentary)", lv.removeFromTop(14), juce::Justification::centredLeft);
    g.drawText("in: " + (li > -69 ? juce::String(li, 1) : juce::String("-")), lv.removeFromTop(16), juce::Justification::centredLeft);
    g.drawText("peak out: " + juce::String(outPeak_ > 1e-6f ? 20 * std::log10(outPeak_) : -90.f, 1) + " dB", lv.removeFromTop(16),
               juce::Justification::centredLeft);
    // Gain reduction per band and the Maximizer.
    mr.removeFromTop(8);
    auto grArea = mr.removeFromTop(mr.getHeight() / 2).withTrimmedBottom(18);
    const float grs[4] = {live_->grLow.load(), live_->grMid.load(), live_->grHigh.load(), live_->grMax.load()};
    const char* grNames[4] = {"Low", "Mid", "High", "Max"};
    const int gw = grArea.getWidth() / 4;
    for (int i = 0; i < 4; ++i) {
        auto a = grArea.removeFromLeft(gw).reduced(5, 0);
        g.setColour(juce::Colour(0xff1d2230));
        g.fillRoundedRectangle(a.toFloat(), 3.f);
        const float frac = std::clamp(-grs[i] / 12.f, 0.f, 1.f);  // reduction hangs from the top
        g.setColour((i == 3 ? kModuleColours[4] : kModuleColours[1]).withAlpha(0.9f));
        g.fillRoundedRectangle(a.toFloat().withHeight(a.getHeight() * frac), 3.f);
        g.setColour(juce::Colour(0xffaab2c8));
        g.drawText(grNames[i], a.getX() - 6, a.getBottom() + 2, a.getWidth() + 12, 14, juce::Justification::centred);
    }
    // Stereo picture: a goniometer and correlation.
    mr.removeFromTop(6);
    auto gon = mr.removeFromTop(mr.getHeight() - 20).toFloat();
    const float side = std::min(gon.getWidth(), gon.getHeight());
    gon = gon.withSizeKeepingCentre(side, side);
    g.setColour(juce::Colour(0xff0a0c12));
    g.fillEllipse(gon);
    g.setColour(juce::Colours::white.withAlpha(0.08f));
    g.drawLine(gon.getCentreX(), gon.getY(), gon.getCentreX(), gon.getBottom());
    const uint32_t w = live_->written.load();
    g.setColour(kModuleColours[2].withAlpha(0.6f));
    for (int i = 0; i < 1024; i += 2) {
        const auto k = static_cast<size_t>((w - 1024 + static_cast<uint32_t>(i)) % ynot::MasterSuiteLive::kRing);
        const float L = live_->postL[k], R = live_->postR[k];
        const float x = gon.getCentreX() + (L - R) * 0.5f * side * 0.7f, y = gon.getCentreY() - (L + R) * 0.5f * side * 0.7f;
        if (gon.contains(x, y)) g.fillRect(x, y, 1.6f, 1.6f);
    }
    const float corr = live_->correlation.load();
    auto cb = mr.toFloat().withTrimmedTop(4).withHeight(8);
    g.setColour(juce::Colour(0xff1d2230));
    g.fillRoundedRectangle(cb, 3.f);
    const float cx = cb.getCentreX() + corr * cb.getWidth() * 0.5f;
    g.setColour(corr < 0 ? juce::Colour(0xffff3b30) : juce::Colour(0xff2bd96b));
    g.fillEllipse(cx - 5, cb.getCentreY() - 5, 10, 10);
    // Controls background.
    g.setColour(juce::Colour(0xff10131d));
    g.fillRoundedRectangle(controlsArea_.toFloat().expanded(4), 8.f);
    g.setColour(kModuleColours[module_].withAlpha(0.6f));
    g.drawRoundedRectangle(controlsArea_.toFloat().expanded(4), 8.f, 1.5f);
}

void MasterSuitePanel::mouseDown(const juce::MouseEvent& e) {
    dragBand_ = -1;
    if (!spectrum_.contains(e.getPosition())) return;
    if (module_ != 0) {
        selectModule(0);  // clicking the spectrum goes to the EQ
        return;
    }
    float best = 20.f;
    for (int b = 0; b < 5; ++b) {
        const float d = eqNode(b).getDistanceFrom(e.position);
        if (d < best) best = d, dragBand_ = b;
    }
}

void MasterSuitePanel::mouseDrag(const juce::MouseEvent& e) {
    if (dragBand_ < 0) return;
    auto& b = settings_.eq[static_cast<size_t>(dragBand_)];
    b.freq = std::round(xToFreq(e.position.x));
    b.gainDb = std::round(yToEqDb(e.position.y) * 10) / 10;
    if (!settings_.eqOn) settings_.eqOn = true, selectModule(0);
    changed();
}

void MasterSuitePanel::mouseUp(const juce::MouseEvent&) {
    if (dragBand_ >= 0) commit();
    dragBand_ = -1;
}

void MasterSuitePanel::mouseDoubleClick(const juce::MouseEvent& e) {
    if (module_ != 0) return;
    for (int b = 0; b < 5; ++b)
        if (eqNode(b).getDistanceFrom(e.position) < 14.f) {
            settings_.eq[static_cast<size_t>(b)].gainDb = 0;  // back to flat
            changed(true);
            return;
        }
}

bool MasterSuitePanel::keyPressed(const juce::KeyPress& key) {
    if (key == juce::KeyPress::spaceKey) {
        if (session_.isPlaying()) session_.stop();
        else session_.play();
        return true;
    }
    return false;
}

void MasterSuitePanel::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w) {
    if (module_ != 0) return;
    for (int b = 0; b < 5; ++b)
        if (eqNode(b).getDistanceFrom(e.position) < 20.f) {
            auto& q = settings_.eq[static_cast<size_t>(b)].q;
            q = std::clamp(q * (w.deltaY > 0 ? 1.12 : 1 / 1.12), 0.2, 8.0);  // wheel: wider or narrower
            changed();
            return;
        }
}

}  // namespace ynotapp
