#include "SamplerView.h"

#include "AudioImporter.h"
#include "PluginWindow.h"

namespace ynotapp {

namespace {
juce::String noteName(int n) { return juce::MidiMessage::getMidiNoteName(n, true, true, 3); }
}  // namespace

// The keymap editor (multi mode): a keyboard strip with each zone's keys, and a row per zone.
class SamplerView::ZoneEditor : public juce::Component {
public:
    ZoneEditor(SamplerView& owner) : o_(owner) {}
    void refresh() {
        rows_.clear();
        const auto* s = o_.sampler();
        if (!s) return;
        const auto zones = ynot::samplerZones(*s);
        for (int i = 0; i < static_cast<int>(zones.size()); ++i) {
            auto row = std::make_unique<Row>();
            row->name.setText(zones[static_cast<size_t>(i)].name.empty() ? "Zone " + juce::String(i + 1) : juce::String(zones[static_cast<size_t>(i)].name),
                              juce::dontSendNotification);
            row->name.setColour(juce::Label::textColourId, o_.theme_.text);
            for (auto* c : {&row->lo, &row->hi, &row->root})
                for (int n = 0; n <= 127; ++n) c->addItem(noteName(n), n + 1);
            row->lo.setSelectedId(zones[static_cast<size_t>(i)].lo + 1, juce::dontSendNotification);
            row->hi.setSelectedId(zones[static_cast<size_t>(i)].hi + 1, juce::dontSendNotification);
            row->root.setSelectedId(zones[static_cast<size_t>(i)].root + 1, juce::dontSendNotification);
            auto apply = [this, i] {
                auto* sp = o_.sampler();
                if (!sp) return;
                auto zs = ynot::samplerZones(*sp);
                if (i >= static_cast<int>(zs.size())) return;
                auto z = zs[static_cast<size_t>(i)];
                z.lo = rows_[static_cast<size_t>(i)]->lo.getSelectedId() - 1;
                z.hi = std::max(z.lo, rows_[static_cast<size_t>(i)]->hi.getSelectedId() - 1);
                z.root = rows_[static_cast<size_t>(i)]->root.getSelectedId() - 1;
                const auto tid = o_.trackId_;
                o_.session_.edit([&](ynot::Project& p) { ynot::setSamplerZone(p, tid, i, z); });
            };
            row->lo.onChange = apply;
            row->hi.onChange = apply;
            row->root.onChange = apply;
            row->remove.onClick = [this, i] {
                const auto tid = o_.trackId_;
                o_.session_.edit([&](ynot::Project& p) { ynot::removeSamplerZone(p, tid, i); });
            };
            for (juce::Component* c : std::initializer_list<juce::Component*>{&row->name, &row->lo, &row->hi, &row->root, &row->remove})
                addAndMakeVisible(c);
            rows_.push_back(std::move(row));
        }
        resized();
        repaint();
    }
    void resized() override {
        auto r = getLocalBounds();
        keys_ = r.removeFromTop(64);
        r.removeFromTop(8);
        header_ = r.removeFromTop(18);
        for (auto& row : rows_) {
            auto line = r.removeFromTop(28);
            r.removeFromTop(3);
            row->remove.setBounds(line.removeFromRight(28));
            line.removeFromRight(6);
            row->root.setBounds(line.removeFromRight(90));
            line.removeFromRight(4);
            row->hi.setBounds(line.removeFromRight(90));
            line.removeFromRight(4);
            row->lo.setBounds(line.removeFromRight(90));
            line.removeFromRight(8);
            row->name.setBounds(line);
        }
    }
    void paint(juce::Graphics& g) override {
        const auto& th = o_.theme_;
        // Keyboard strip, C1..C8, with the zones drawn as bars above it.
        const int lo = 24, hi = 108;
        const float kw = static_cast<float>(keys_.getWidth()) / static_cast<float>(hi - lo + 1);
        const auto* s = o_.sampler();
        const auto zones = s ? ynot::samplerZones(*s) : std::vector<ynot::SampleZone>{};
        auto keyRect = keys_.withTrimmedTop(26).toFloat();
        for (int n = lo; n <= hi; ++n) {
            const bool black = juce::MidiMessage::isMidiNoteBlack(n);
            const juce::Rectangle<float> k(keyRect.getX() + kw * static_cast<float>(n - lo), keyRect.getY(), kw - 1.f, keyRect.getHeight());
            g.setColour(black ? juce::Colour(0xff202028) : juce::Colour(0xffe8e8ee));
            g.fillRect(black ? k.withTrimmedBottom(k.getHeight() * 0.35f) : k);
            if (n % 12 == 0) {
                g.setColour(juce::Colours::black.withAlpha(0.6f));
                g.setFont(juce::FontOptions(9.f));
                g.drawText(noteName(n), k.withTrimmedTop(k.getHeight() - 12).expanded(8, 0), juce::Justification::centred);
            }
        }
        for (size_t i = 0; i < zones.size(); ++i) {
            const auto& z = zones[i];
            const float x0 = keyRect.getX() + kw * static_cast<float>(std::max(z.lo, lo) - lo);
            const float x1 = keyRect.getX() + kw * static_cast<float>(std::min(z.hi, hi) - lo + 1);
            if (x1 <= x0) continue;
            const auto c = juce::Colour::fromHSV(static_cast<float>(i) * 0.17f, 0.6f, 0.9f, 1.f);
            const auto bar = juce::Rectangle<float>(x0, static_cast<float>(keys_.getY()) + 2.f + static_cast<float>(i % 2) * 11.f, x1 - x0 - 1.f, 10.f);
            g.setColour(c.withAlpha(0.85f));
            g.fillRoundedRectangle(bar, 3.f);
            const float rx = keyRect.getX() + kw * (static_cast<float>(z.root - lo) + 0.5f);
            g.setColour(c);
            g.fillEllipse(rx - 3.f, keyRect.getY() + keyRect.getHeight() - 9.f, 6.f, 6.f);  // the root key
        }
        g.setColour(th.textMuted);
        g.setFont(juce::FontOptions(th.bodySize - 2.f));
        if (zones.empty()) {
            g.drawText("Drop audio files or regions here (or Add sample...): each lands on its own keys, pitched from its root, "
                       "like a classic hardware sampler.",
                       getLocalBounds().withTrimmedTop(80), juce::Justification::centredTop, true);
            return;
        }
        auto h = header_;
        h.removeFromRight(34);
        g.drawText("Root", h.removeFromRight(94), juce::Justification::centredLeft);
        g.drawText("Highest key", h.removeFromRight(94), juce::Justification::centredLeft);
        g.drawText("Lowest key", h.removeFromRight(94), juce::Justification::centredLeft);
        g.drawText("Sample", h, juce::Justification::centredLeft);
    }
    void mouseDown(const juce::MouseEvent& e) override {
        if (!keys_.contains(e.getPosition())) return;
        const int lo = 24, hi = 108;
        const float kw = static_cast<float>(keys_.getWidth()) / static_cast<float>(hi - lo + 1);
        o_.play(lo + static_cast<int>(static_cast<float>(e.x - keys_.getX()) / kw));
    }

private:
    struct Row {
        juce::Label name;
        juce::ComboBox lo, hi, root;
        juce::TextButton remove{"x"};
    };
    SamplerView& o_;
    std::vector<std::unique_ptr<Row>> rows_;
    juce::Rectangle<int> keys_, header_;
};

SamplerView::SamplerView(Session& session, const Theme& theme) : session_(session), theme_(theme) {
    title_.setFont(juce::FontOptions(theme.titleSize, juce::Font::bold));
    addAndMakeVisible(title_);
    hint_.setColour(juce::Label::textColourId, theme.textMuted);
    hint_.setFont(juce::FontOptions(theme.bodySize - 1.f));
    addAndMakeVisible(hint_);
    for (auto* b : {&load_, &autoChop_, &newTrack_, &packs_}) addAndMakeVisible(*b);
    packs_.setTooltip("Ynot's own royalty-free hits, breaks and loops");
    packs_.onClick = [this] { if (onRequestPacks) onRequestPacks(); };
    load_.onClick = [this] {
        if (multiMode()) addZoneFiles();
        else loadSample();
    };
    playSample_.setTooltip("Play the whole sample; tap S while it plays to drop a chop there");
    playSample_.onClick = [this] {
        if (session_.isPreviewing()) {
            session_.stopPreview();
            return;
        }
        if (const auto* a = sample()) session_.previewAudio(*a);
    };
    addAndMakeVisible(playSample_);
    envelope_.setTooltip("Voices (Poly up to 32, Mono, Legato with glide) and the envelope (attack, decay, sustain, release)");
    envelope_.onClick = [this] {
        if (const auto* sp = sampler()) openPluginWindow(session_, theme_, sp->id);
    };
    addAndMakeVisible(envelope_);
    zoneEditor_ = std::make_unique<ZoneEditor>(*this);
    addChildComponent(*zoneEditor_);
    startTimerHz(15);
    newTrack_.onClick = [this] { if (onRequestNewSampler) onRequestNewSampler(); };
    autoChop_.setTooltip("Find each hit or note and put it on its own pad");
    autoChop_.onClick = [this] {
        const auto* a = sample();
        if (!a) return;
        const auto s = ynot::detectSlices(*a, kPads);
        session_.edit([&](ynot::Project& p) { ynot::setSlices(p, trackId_, s); });
    };
    mode_.addItem("Chop: slices on pads", 1);
    mode_.addItem("Keys: play it across the keyboard", 2);
    mode_.addItem("Multi: samples on key ranges (keymap)", 3);
    mode_.onChange = [this] {
        if (updating_) return;
        const int id = mode_.getSelectedId();
        if (id == 3 && sampler() && ynot::samplerZones(*sampler()).empty() && sampler()->params.getString("mediaId", "") != "") {
            // Switching to Multi: the current sample becomes the first zone.
            const auto mid = sampler()->params.getString("mediaId", "");
            const auto tid = trackId_;
            session_.edit([&](ynot::Project& p) { ynot::addSamplerZoneFromMedia(p, tid, mid, 0, -1, "Sample"); });
            return;
        }
        setParam("mode", id == 3 ? "multi" : id == 2 ? "keys" : "chop");
    };
    equal_.setTextWhenNothingSelected("Equal slices");
    for (int n : {2, 4, 8, 16, 32}) equal_.addItem(juce::String(n) + " equal slices", n);
    equal_.onChange = [this] {
        if (updating_ || equal_.getSelectedId() == 0) return;
        const auto* a = sample();
        if (a) {
            const auto s = ynot::equalSlices(a->frames(), equal_.getSelectedId());
            session_.edit([&](ynot::Project& p) { ynot::setSlices(p, trackId_, s); });
        }
        equal_.setSelectedId(0, juce::dontSendNotification);
    };
    for (int n = 36; n <= 84; ++n) root_.addItem("Root " + noteName(n), n);
    root_.onChange = [this] {
        if (!updating_) setParam("rootNote", static_cast<int64_t>(root_.getSelectedId()));
    };
    for (auto* c : {&mode_, &equal_, &root_}) addAndMakeVisible(*c);
    auto knob = [this](juce::Slider& s, juce::Label& l, double lo, double hi, double step, const char* key,
                       const juce::String& suffix) {
        s.setSliderStyle(juce::Slider::LinearHorizontal);
        s.setRange(lo, hi, step);
        s.setTextBoxStyle(juce::Slider::TextBoxRight, false, 58, 20);
        s.setTextValueSuffix(suffix);
        s.setColour(juce::Slider::trackColourId, theme_.primary);
        s.onDragStart = [this] { session_.recordUndoStep(); };
        s.onValueChange = [this, &s, key] {
            if (updating_) return;
            const double v = s.getValue();
            session_.edit([&](ynot::Project& p) {
                if (auto* pl = ynot::samplerOf(p, trackId_)) pl->params[key] = v;
            }, !s.isMouseButtonDown());
        };
        l.setFont(juce::FontOptions(theme_.bodySize - 1.f));
        l.setColour(juce::Label::textColourId, theme_.textMuted);
        addAndMakeVisible(s);
        addAndMakeVisible(l);
    };
    knob(attack_, attackLabel_, 0, 500, 1, "attackMs", " ms");
    knob(release_, releaseLabel_, 1, 3000, 1, "releaseMs", " ms");
    knob(tune_, tuneLabel_, -24, 24, 0.1, "tune", " st");
    attack_.setSkewFactorFromMidPoint(40);
    release_.setSkewFactorFromMidPoint(300);
    setWantsKeyboardFocus(false);
}

SamplerView::~SamplerView() = default;

const ynot::PluginInstance* SamplerView::sampler() const { return ynot::samplerOf(session_.project(), trackId_); }

const ynot::AudioBuffer* SamplerView::sample() const {
    const auto* s = sampler();
    return s ? session_.mediaAudio(s->params.getString("mediaId", "")) : nullptr;
}

std::vector<int64_t> SamplerView::slices() const {
    const auto* s = sampler();
    return s ? ynot::samplerSlices(*s) : std::vector<int64_t>{};
}

bool SamplerView::keysMode() const {
    const auto* s = sampler();
    return s && s->params.getString("mode", "chop") == "keys";
}

bool SamplerView::multiMode() const {
    const auto* s = sampler();
    return s && s->params.getString("mode", "chop") == "multi";
}

int SamplerView::baseNote() const { return static_cast<int>(param("baseNote", 36)); }

double SamplerView::param(const char* key, double def) const {
    const auto* s = sampler();
    return s ? s->params.getNumber(key, def) : def;
}

void SamplerView::setParam(const char* key, ynot::Json value) {
    session_.edit([&](ynot::Project& p) {
        if (auto* pl = ynot::samplerOf(p, trackId_)) pl->params[key] = value;
    });
}

void SamplerView::open(const std::string& trackId) {
    trackId_ = trackId;
    session_.setAuditionTrack(trackId_);
    refresh();
}

void SamplerView::openOrCreate() {
    if (sampler()) {
        session_.setAuditionTrack(trackId_);
        refresh();
        return;
    }
    for (const auto* t : session_.project().orderedTracks())
        if (ynot::samplerOf(session_.project(), t->id)) {
            open(t->id);
            return;
        }
    trackId_.clear();
    refresh();
}

void SamplerView::visibilityChanged() {
    if (isVisible()) openOrCreate();
    else session_.setAuditionTrack({});
}

void SamplerView::refresh() {
    updating_ = true;
    const auto* s = sampler();
    const auto* t = session_.project().findTrack(trackId_);
    title_.setText(s && t ? "Ynot Sampler - " + juce::String(t->name) : juce::String("Ynot Sampler"),
                   juce::dontSendNotification);
    for (auto* c : std::initializer_list<juce::Component*>{&load_, &autoChop_, &mode_, &equal_, &root_, &attack_,
                                                           &release_, &tune_})
        c->setEnabled(s != nullptr);
    if (s) {
        const bool keys = keysMode() || multiMode();
        mode_.setSelectedId(multiMode() ? 3 : keys ? 2 : 1, juce::dontSendNotification);
        load_.setButtonText(multiMode() ? "Add sample..." : "Load sample...");
        root_.setSelectedId(static_cast<int>(param("rootNote", 60)), juce::dontSendNotification);
        root_.setVisible(keys && !multiMode());
        autoChop_.setVisible(!keys);
        equal_.setVisible(!keys);
        playSample_.setVisible(!multiMode());
        zoneEditor_->setVisible(multiMode());
        zoneEditor_->refresh();
        attack_.setValue(param("attackMs", 1), juce::dontSendNotification);
        release_.setValue(param("releaseMs", keys ? 120 : 15), juce::dontSendNotification);
        tune_.setValue(param("tune", 0), juce::dontSendNotification);
        const auto n = static_cast<int>(slices().size());
        if (multiMode())
            hint_.setText("Keymap: each sample plays from its lowest to highest key, at its own pitch on its root key. "
                          "Drop more audio files or regions to add them.", juce::dontSendNotification);
        else hint_.setText(keys ? "Play it on your keyboard. Root " + noteName(static_cast<int>(param("rootNote", 60))) +
                                 " plays the sample as recorded."
                           : juce::String(n) + " slice" + (n == 1 ? "" : "s") + " on pads " + noteName(baseNote()) +
                                 " and up. Drag a line to move it, double-click to add, right-click to remove; Play sample + S chops on the fly.",
                      juce::dontSendNotification);
    } else {
        hint_.setText(trackId_.empty() ? "No sampler track yet: press \"+ Sampler track\" and pick a sound."
                                       : "This track has no sampler.",
                      juce::dontSendNotification);
    }
    updating_ = false;
    resized();
    repaint();
}

void SamplerView::resized() {
    auto r = getLocalBounds().reduced(10, 8);
    auto top = r.removeFromTop(28);
    newTrack_.setBounds(top.removeFromRight(130));
    top.removeFromRight(6);
    envelope_.setBounds(top.removeFromRight(150));
    top.removeFromRight(6);
    packs_.setBounds(top.removeFromRight(120));
    top.removeFromRight(6);
    load_.setBounds(top.removeFromRight(120));
    top.removeFromRight(6);
    title_.setBounds(top);
    r.removeFromTop(6);
    auto row = r.removeFromTop(26);
    mode_.setBounds(row.removeFromLeft(240));
    row.removeFromLeft(8);
    if (multiMode()) {
    } else if (keysMode()) {
        root_.setBounds(row.removeFromLeft(110));
        row.removeFromLeft(6);
        playSample_.setBounds(row.removeFromLeft(100));
    } else {
        playSample_.setBounds(row.removeFromLeft(100));
        row.removeFromLeft(6);
        autoChop_.setBounds(row.removeFromLeft(90));
        row.removeFromLeft(6);
        equal_.setBounds(row.removeFromLeft(140));
    }
    row.removeFromLeft(12);
    for (auto [s, l] : {std::pair{&attack_, &attackLabel_}, {&release_, &releaseLabel_}, {&tune_, &tuneLabel_}}) {
        if (row.getWidth() < 120) {
            s->setBounds({});
            l->setBounds({});
            continue;
        }
        l->setBounds(row.removeFromLeft(50));
        s->setBounds(row.removeFromLeft(std::min(170, row.getWidth())));
        row.removeFromLeft(6);
    }
    r.removeFromTop(4);
    hint_.setBounds(r.removeFromBottom(18));
    r.removeFromBottom(4);
    const int padSize = std::clamp((r.getHeight() - 3 * 4) / 4, 24, 60);
    if (multiMode()) {
        zoneEditor_->setBounds(r);
        padArea_ = waveArea_ = {};
        return;
    }
    padArea_ = r.removeFromRight(padSize * 4 + 3 * 4);
    r.removeFromRight(10);
    waveArea_ = r;
}

float SamplerView::frameToX(int64_t frame) const {
    const auto* a = sample();
    const double n = a ? static_cast<double>(std::max<int64_t>(1, a->frames())) : 1.0;
    return static_cast<float>(waveArea_.getX() + waveArea_.getWidth() * static_cast<double>(frame) / n);
}

int64_t SamplerView::xToFrame(float x) const {
    const auto* a = sample();
    if (!a || waveArea_.getWidth() <= 0) return 0;
    const double t = std::clamp((x - static_cast<float>(waveArea_.getX())) / static_cast<float>(waveArea_.getWidth()), 0.f, 1.f);
    return static_cast<int64_t>(t * static_cast<double>(a->frames()));
}

int SamplerView::markerAt(float x) const {
    if (keysMode()) return -1;
    const auto s = slices();
    for (int i = 1; i < static_cast<int>(s.size()); ++i)
        if (std::abs(frameToX(s[static_cast<size_t>(i)]) - x) <= 5.f) return i;
    return -1;
}

int SamplerView::sliceAt(float x) const {
    const auto s = slices();
    const int64_t f = xToFrame(x);
    int idx = 0;
    for (int i = 0; i < static_cast<int>(s.size()); ++i)
        if (s[static_cast<size_t>(i)] <= f) idx = i;
    return idx;
}

juce::Rectangle<int> SamplerView::padBounds(int pad) const {
    const int size = (padArea_.getWidth() - 3 * 4) / 4;
    const int col = pad % 4, rowFromBottom = pad / 4;  // pad 1 bottom-left, like the hardware
    return {padArea_.getX() + col * (size + 4), padArea_.getBottom() - (rowFromBottom + 1) * (size + 4) + 4, size, size};
}

void SamplerView::paint(juce::Graphics& g) {
    g.fillAll(theme_.surface);
    g.setColour(theme_.background);
    g.fillRoundedRectangle(waveArea_.toFloat(), 6.f);
    const auto* a = sample();
    const auto sl = slices();
    const bool keys = keysMode();
    if (a && a->frames() > 0 && waveArea_.getWidth() > 0) {
        const auto* s = sampler();
        const std::string id = s ? s->params.getString("mediaId", "") : "";
        if (id != peaksFor_ || peaksWidth_ != waveArea_.getWidth()) {
            peaksFor_ = id;
            peaksWidth_ = waveArea_.getWidth();
            peaks_.assign(static_cast<size_t>(peaksWidth_), {0.f, 0.f});
            const int64_t n = a->frames();
            for (int x = 0; x < peaksWidth_; ++x) {
                const int64_t from = n * x / peaksWidth_, to = std::max(from + 1, n * (x + 1) / peaksWidth_);
                float lo = 0, hi = 0;
                for (int64_t f = from; f < to && f < n; ++f) {
                    const float v = a->samples[static_cast<size_t>(f * a->channels)];
                    lo = std::min(lo, v);
                    hi = std::max(hi, v);
                }
                peaks_[static_cast<size_t>(x)] = {lo, hi};
            }
        }
        // Alternate shading per slice so the chops are easy to see.
        if (!keys)
            for (size_t i = 0; i < sl.size(); ++i) {
                const float x0 = frameToX(sl[i]), x1 = i + 1 < sl.size() ? frameToX(sl[i + 1]) : static_cast<float>(waveArea_.getRight());
                g.setColour((i % 2 ? theme_.primary : theme_.secondary).withAlpha(0.08f));
                g.fillRect(juce::Rectangle<float>(x0, static_cast<float>(waveArea_.getY()), x1 - x0, static_cast<float>(waveArea_.getHeight())));
            }
        const float mid = static_cast<float>(waveArea_.getCentreY()), half = waveArea_.getHeight() * 0.45f;
        g.setColour(theme_.secondary);
        for (int x = 0; x < peaksWidth_; ++x) {
            const auto [lo, hi] = peaks_[static_cast<size_t>(x)];
            g.drawVerticalLine(waveArea_.getX() + x, mid - hi * half, mid - lo * half + 1.f);
        }
        if (!keys) {
            g.setFont(juce::FontOptions(theme_.bodySize - 2.f, juce::Font::bold));
            for (size_t i = 0; i < sl.size(); ++i) {
                const float x = frameToX(sl[i]);
                g.setColour(static_cast<int>(i) == dragMarker_ ? theme_.accent : theme_.text.withAlpha(0.8f));
                g.drawVerticalLine(static_cast<int>(x), static_cast<float>(waveArea_.getY()), static_cast<float>(waveArea_.getBottom()));
                g.drawText(juce::String(static_cast<int>(i) + 1), juce::Rectangle<float>(x + 3, static_cast<float>(waveArea_.getY() + 2), 24, 14),
                           juce::Justification::topLeft);
            }
        }
    } else {
        g.setColour(theme_.textMuted);
        g.drawText(sampler() ? "Load a sample (any audio file), or right-click an audio clip > Send to Sampler"
                             : "Ynot Sampler: chop a sample onto pads, or play it across the keyboard",
                   waveArea_, juce::Justification::centred);
    }
    // Pads.
    for (int p = 0; p < kPads; ++p) {
        const auto b = padBounds(p).toFloat();
        const bool used = keys || p < static_cast<int>(sl.size());
        g.setColour(p == flashPad_ ? theme_.accent : used ? theme_.surfaceRaised : theme_.background);
        g.fillRoundedRectangle(b, 5.f);
        g.setColour(used ? theme_.text : theme_.textMuted.withAlpha(0.5f));
        g.setFont(juce::FontOptions(theme_.bodySize - 1.f, juce::Font::bold));
        g.drawText(keys ? noteName(baseNote() + p) : juce::String(p + 1), b.reduced(4), juce::Justification::topLeft);
        g.setFont(juce::FontOptions(theme_.bodySize - 3.f));
        if (!keys) g.drawText(noteName(baseNote() + p), b.reduced(4), juce::Justification::bottomRight);
    }
}

void SamplerView::play(int note) {
    session_.auditionNote(note, 110);
    flashPad_ = note - baseNote();
    repaint();
    juce::Component::SafePointer<SamplerView> safe(this);
    juce::Timer::callAfterDelay(150, [safe] {
        if (safe) {
            safe->flashPad_ = -1;
            safe->repaint();
        }
    });
}

void SamplerView::loadSample() {
    if (!sampler()) return;
    chooser_ = std::make_unique<juce::FileChooser>("Load a sample", juce::File(), importFilePatterns());
    chooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this](const juce::FileChooser& fc) {
                              const auto f = fc.getResult();
                              if (f == juce::File()) return;
                              session_.loadSampleFile(trackId_, f, [](const juce::String& err) {
                                  if (err.isNotEmpty())
                                      juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                                                                             "Can't load the sample", err);
                              });
                          });
}

void SamplerView::mouseMove(const juce::MouseEvent& e) {
    setMouseCursor(waveArea_.contains(e.getPosition()) && markerAt(e.position.x) > 0
                       ? juce::MouseCursor::LeftRightResizeCursor
                       : juce::MouseCursor::NormalCursor);
}

void SamplerView::mouseDown(const juce::MouseEvent& e) {
    if (!sampler()) return;
    for (int p = 0; p < kPads; ++p)
        if (padBounds(p).contains(e.getPosition())) {
            play(baseNote() + p);
            return;
        }
    if (!waveArea_.contains(e.getPosition()) || !sample()) return;
    const int marker = markerAt(e.position.x);
    if (e.mods.isPopupMenu()) {
        if (marker > 0) {
            juce::PopupMenu m;
            m.addItem("Remove slice " + juce::String(marker + 1), [this, marker] {
                session_.edit([&](ynot::Project& p) { ynot::removeSlice(p, trackId_, marker); });
            });
            m.showMenuAsync({});
        }
        return;
    }
    if (marker > 0) {
        dragMarker_ = marker;
        session_.recordUndoStep();
        return;
    }
    play(keysMode() ? static_cast<int>(param("rootNote", 60)) : baseNote() + sliceAt(e.position.x));
}

void SamplerView::mouseDrag(const juce::MouseEvent& e) {
    if (dragMarker_ <= 0) return;
    const int64_t f = xToFrame(e.position.x);
    session_.edit([&](ynot::Project& p) { ynot::moveSlice(p, trackId_, dragMarker_, f); }, false);
}

void SamplerView::mouseUp(const juce::MouseEvent&) {
    if (dragMarker_ > 0) {
        dragMarker_ = -1;
        repaint();
    }
}

void SamplerView::mouseDoubleClick(const juce::MouseEvent& e) {
    if (!sampler() || keysMode() || !waveArea_.contains(e.getPosition()) || markerAt(e.position.x) > 0) return;
    const int64_t f = xToFrame(e.position.x);
    session_.edit([&](ynot::Project& p) { ynot::addSlice(p, trackId_, f); });
}

void SamplerView::addZoneFiles() {
    chooser_ = std::make_unique<juce::FileChooser>("Add samples to the keymap", juce::File(), importFilePatterns());
    chooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles |
                              juce::FileBrowserComponent::canSelectMultipleItems,
                          [this](const juce::FileChooser& fc) {
                              juce::StringArray paths;
                              for (const auto& f : fc.getResults()) paths.add(f.getFullPathName());
                              if (!paths.isEmpty()) filesDropped(paths, 0, 0);
                          });
}

bool SamplerView::isInterestedInFileDrag(const juce::StringArray& files) {
    for (const auto& f : files)
        if (looksLikeImportableFile(juce::File(f))) return true;
    return false;
}

void SamplerView::filesDropped(const juce::StringArray& files, int, int) {
    juce::Component::SafePointer<SamplerView> safe(this);
    for (const auto& f : files) {
        if (!looksLikeImportableFile(juce::File(f))) continue;
        session_.addFileAsZone(trackId_, juce::File(f), [safe](const std::string& tid, const juce::String& err) {
            if (!safe) return;
            if (err.isNotEmpty()) {
                juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Can't add the sample", err);
                return;
            }
            if (tid != safe->trackId_) safe->open(tid);
            else safe->refresh();
        });
    }
}

void SamplerView::addRegionAsZone(const std::string& trackId, const std::string& clipId) {
    const auto tid = session_.addClipAsZone(trackId_, trackId, clipId);
    if (tid.empty()) return;
    if (tid != trackId_) open(tid);
    else refresh();
}

bool SamplerView::sliceAtPlayPosition() {
    if (!isVisible() || multiMode() || keysMode() || !session_.isPreviewing() || !sample()) return false;
    const auto frame = static_cast<int64_t>(static_cast<double>(session_.previewPosition()) / std::max(1e-9, session_.previewRateRatio()));
    const auto tid = trackId_;
    session_.edit([&](ynot::Project& p) { ynot::addSlice(p, tid, frame); });
    return true;
}

void SamplerView::timerCallback() {
    playSample_.setButtonText(session_.isPreviewing() ? "Stop" : "Play sample");
    if (session_.isPreviewing() && !waveArea_.isEmpty()) repaint(waveArea_);
}

}  // namespace ynotapp
