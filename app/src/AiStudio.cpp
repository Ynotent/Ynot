#include "AiStudio.h"

#include <complex>

#include "AiEngine.h"
#include "AudioImporter.h"
#include "MidiFileIO.h"

namespace ynotapp {

namespace {

// Vivid colours for the studio (stems, knobs, bars).
const juce::Colour kPalette[] = {juce::Colour(0xffff4d8d), juce::Colour(0xffffa62b), juce::Colour(0xfff9e45b), juce::Colour(0xff5ee38a),
                                 juce::Colour(0xff36d6e7), juce::Colour(0xff4d8dff), juce::Colour(0xff9b6bff), juce::Colour(0xffe05cff),
                                 juce::Colour(0xffff7a59), juce::Colour(0xff7ee0c3), juce::Colour(0xffc6f05b), juce::Colour(0xff8fa3ff)};
const juce::Colour kBg1(0xff0c0e1a), kBg2(0xff17112b), kCard(0xff1b1d2e), kCardHi(0xff24273d), kInk(0xffeef0ff), kMuted(0xff9aa0bf);

std::function<std::pair<std::string, std::string>()>& selectionProvider() {
    static std::function<std::pair<std::string, std::string>()> f;
    return f;
}

juce::String timeText(double secs) {
    const int s = static_cast<int>(std::max(0.0, secs));
    return juce::String(s / 60) + ":" + juce::String(s % 60).paddedLeft('0', 2);
}

float rmsOf(const ynot::AudioBuffer& a) {
    double s = 0;
    for (float v : a.samples) s += static_cast<double>(v) * v;
    return a.samples.empty() ? 0.f : static_cast<float>(std::sqrt(s / static_cast<double>(a.samples.size())));
}

// The same length as `len` frames (trims or pads with silence), stereo.
ynot::AudioBuffer fitTo(const ynot::AudioBuffer& a, int64_t len, double rate) {
    ynot::AudioBuffer out;
    out.sampleRate = rate;
    out.channels = 2;
    out.samples.assign(static_cast<size_t>(len * 2), 0.f);
    const int ch = std::max(1, a.channels);
    const double step = a.sampleRate / rate;  // linear resample if the engine used another rate
    for (int64_t f = 0; f < len; ++f) {
        const double src = static_cast<double>(f) * step;
        const auto i = static_cast<int64_t>(src);
        if (i + 1 >= a.frames()) break;
        const auto frac = static_cast<float>(src - static_cast<double>(i));
        for (int c = 0; c < 2; ++c) {
            const float x0 = a.samples[static_cast<size_t>(i * ch + std::min(c, ch - 1))];
            const float x1 = a.samples[static_cast<size_t>((i + 1) * ch + std::min(c, ch - 1))];
            out.samples[static_cast<size_t>(f * 2 + c)] = x0 + (x1 - x0) * frac;
        }
    }
    return out;
}

void fft(std::vector<std::complex<float>>& a) {
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const float ang = -6.2831853f / static_cast<float>(len);
        const std::complex<float> w(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < n; i += len) {
            std::complex<float> wk(1, 0);
            for (size_t k = 0; k < len / 2; ++k) {
                const auto u = a[i + k], v = a[i + k + len / 2] * wk;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                wk *= w;
            }
        }
    }
}

void styleButton(juce::TextButton& b, juce::Colour c) {
    b.setColour(juce::TextButton::buttonColourId, c);
    b.setColour(juce::TextButton::buttonOnColourId, c.brighter(0.3f));
    b.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
    b.setColour(juce::TextButton::textColourOnId, juce::Colours::white);
}

void styleCombo(juce::ComboBox& b) {
    b.setColour(juce::ComboBox::backgroundColourId, kCardHi);
    b.setColour(juce::ComboBox::textColourId, kInk);
    b.setColour(juce::ComboBox::outlineColourId, juce::Colour(0xff3a3f63));
    b.setColour(juce::ComboBox::arrowColourId, kInk);
}

void styleEditor(juce::TextEditor& e) {
    e.setColour(juce::TextEditor::backgroundColourId, juce::Colour(0xff111325));
    e.setColour(juce::TextEditor::textColourId, kInk);
    e.setColour(juce::TextEditor::outlineColourId, juce::Colour(0xff3a3f63));
    e.setColour(juce::TextEditor::focusedOutlineColourId, juce::Colour(0xff9b6bff));
    e.setColour(juce::CaretComponent::caretColourId, kInk);
}

void styleToggle(juce::ToggleButton& t) {
    t.setColour(juce::ToggleButton::textColourId, kInk);
    t.setColour(juce::ToggleButton::tickColourId, juce::Colour(0xff5ee38a));
    t.setColour(juce::ToggleButton::tickDisabledColourId, kMuted);
}

ynot::AudioBuffer midiFileAudio(const juce::File& f, juce::String& error) {
    double bpm = 0;
    const auto parts = readMidiFile(f, bpm, error);
    if (parts.empty()) return {};
    ynot::Project q;
    q.id = "midi";
    if (bpm > 0) q.tempoBpm = bpm;
    ynot::placeMidiParts(q, parts, 0);
    ynot::PackageMediaProvider media("");
    ynot::BuiltinPluginHost host;
    return ynot::renderProject(q, media, host, 48000, 2.0);
}

}  // namespace

// ============================================================ live display

class AiStudioPanel::LiveVisual : public juce::Component {
public:
    explicit LiveVisual(AiStudioPanel& p) : p_(p) { bands_.fill(0.f); }
    float level() const { return level_; }

    void update() {
        phase_ += 0.05f;
        const auto audio = p_.playing_;
        const bool on = audio && p_.session_.isPreviewing();
        if (audio != peaksOf_) buildPeaks(audio);
        std::array<float, kBands> target{};
        level_ = 0;
        if (on && audio->frames() > 0) {
            const double ratio = std::max(1e-6, p_.session_.previewRateRatio());
            pos_ = static_cast<int64_t>(static_cast<double>(p_.session_.previewPosition()) / ratio);
            const int n = 2048, ch = std::max(1, audio->channels);
            std::vector<std::complex<float>> buf(static_cast<size_t>(n));
            double e = 0;
            for (int i = 0; i < n; ++i) {
                const int64_t f = pos_ - n / 2 + i;
                float v = 0;
                if (f >= 0 && f < audio->frames())
                    for (int c = 0; c < ch; ++c) v += audio->samples[static_cast<size_t>(f * ch + c)];
                v /= static_cast<float>(ch);
                e += static_cast<double>(v) * v;
                buf[static_cast<size_t>(i)] = v * (0.5f - 0.5f * std::cos(6.2831853f * static_cast<float>(i) / static_cast<float>(n)));
            }
            level_ = static_cast<float>(std::sqrt(e / n));
            fft(buf);
            const double sr = audio->sampleRate;
            for (int b = 0; b < kBands; ++b) {
                const double f0 = 35.0 * std::pow(16000.0 / 35.0, static_cast<double>(b) / kBands);
                const double f1 = 35.0 * std::pow(16000.0 / 35.0, static_cast<double>(b + 1) / kBands);
                const int k0 = std::max(1, static_cast<int>(f0 / sr * n)), k1 = std::max(k0 + 1, static_cast<int>(f1 / sr * n));
                float m = 0;
                for (int k = k0; k < k1 && k < n / 2; ++k) m = std::max(m, std::abs(buf[static_cast<size_t>(k)]));
                const float db = 20.f * std::log10(m / (n * 0.25f) + 1e-9f) + 4.5f * std::log2(static_cast<float>(f0) / 1000.f + 1.f);
                target[static_cast<size_t>(b)] = juce::jlimit(0.f, 1.f, (db + 72.f) / 66.f);
            }
        }
        for (size_t b = 0; b < bands_.size(); ++b)
            bands_[b] = target[b] > bands_[b] ? target[b] : std::max(target[b], bands_[b] - 0.035f);
        repaint();
    }

    void paint(juce::Graphics& g) override {
        auto r = getLocalBounds().toFloat();
        juce::ColourGradient bg(juce::Colour(0xff120c2a), r.getX(), r.getY(), juce::Colour(0xff06202a), r.getRight(), r.getBottom(), false);
        g.setGradientFill(bg);
        g.fillRoundedRectangle(r, 12.f);
        auto inner = r.reduced(14.f, 10.f);
        auto wave = inner.removeFromBottom(34.f);
        inner.removeFromBottom(6.f);
        const auto audio = p_.playing_;
        const bool on = audio && p_.session_.isPreviewing();
        // Spectrum bars with a glow, coloured across the rainbow.
        const float bw = inner.getWidth() / kBands;
        for (int b = 0; b < kBands; ++b) {
            float v = bands_[static_cast<size_t>(b)];
            if (!on) v = 0.06f + 0.05f * (1.f + std::sin(phase_ * 1.7f + static_cast<float>(b) * 0.35f));
            const auto col = juce::Colour::fromHSV(0.83f - 0.75f * static_cast<float>(b) / kBands, 0.75f, 1.f, 1.f);
            const float h = std::max(3.f, v * inner.getHeight());
            juce::Rectangle<float> bar(inner.getX() + static_cast<float>(b) * bw + 1.5f, inner.getBottom() - h, bw - 3.f, h);
            g.setColour(col.withAlpha(0.18f));
            g.fillRoundedRectangle(bar.expanded(2.f, 4.f), 4.f);
            juce::ColourGradient grad(col.brighter(0.4f), bar.getX(), bar.getY(), col.withAlpha(0.55f), bar.getX(), bar.getBottom(), false);
            g.setGradientFill(grad);
            g.fillRoundedRectangle(bar, 3.f);
        }
        // Overview of what's playing, with the played part lit.
        g.setColour(juce::Colours::white.withAlpha(0.05f));
        g.fillRoundedRectangle(wave, 6.f);
        if (audio && !peaks_.empty()) {
            const float mid = wave.getCentreY(), half = wave.getHeight() / 2.f - 2.f;
            const double played = audio->frames() > 0 ? static_cast<double>(pos_) / static_cast<double>(audio->frames()) : 0.0;
            for (size_t i = 0; i < peaks_.size(); ++i) {
                const float x = wave.getX() + wave.getWidth() * static_cast<float>(i) / static_cast<float>(peaks_.size());
                const bool lit = on && static_cast<double>(i) / static_cast<double>(peaks_.size()) <= played;
                g.setColour(lit ? juce::Colour::fromHSV(0.5f + 0.3f * static_cast<float>(i) / static_cast<float>(peaks_.size()), 0.7f, 1.f, 1.f)
                                : juce::Colour(0xff5a5f86));
                g.drawVerticalLine(static_cast<int>(x), mid - peaks_[i] * half, mid + peaks_[i] * half + 1.f);
            }
            if (on) {
                const float px = wave.getX() + wave.getWidth() * static_cast<float>(played);
                g.setColour(juce::Colours::white);
                g.fillRect(px - 1.f, wave.getY(), 2.f, wave.getHeight());
            }
        }
        // Caption.
        g.setFont(juce::FontOptions(13.f, juce::Font::bold));
        g.setColour(kInk);
        juce::String text = on ? "Now playing: " + p_.playingName_ + "   " + timeText(static_cast<double>(pos_) / audio->sampleRate) + " / " +
                                     timeText(static_cast<double>(audio->frames()) / audio->sampleRate)
                               : juce::String("Press Play on a result or a stem: it shows here, live");
        g.drawText(text, r.reduced(16.f, 8.f).toNearestInt(), juce::Justification::topLeft);
        if (on) {  // level glow
            g.setColour(juce::Colour(0xff5ee38a).withAlpha(juce::jlimit(0.f, 0.9f, level_ * 4.f)));
            g.fillEllipse(r.getRight() - 26.f, r.getY() + 10.f, 12.f, 12.f);
        }
    }

private:
    static constexpr int kBands = 56;
    void buildPeaks(std::shared_ptr<const ynot::AudioBuffer> a) {
        peaksOf_ = a;
        peaks_.clear();
        if (!a || a->frames() == 0) return;
        const int cols = 480, ch = std::max(1, a->channels);
        const int64_t per = std::max<int64_t>(1, a->frames() / cols);
        float top = 1e-6f;
        for (int i = 0; i < cols; ++i) {
            float m = 0;
            for (int64_t f = i * per; f < std::min(a->frames(), (i + 1) * per); f += 4)
                m = std::max(m, std::abs(a->samples[static_cast<size_t>(f * ch)]));
            peaks_.push_back(m);
            top = std::max(top, m);
        }
        for (auto& v : peaks_) v /= top;
    }
    AiStudioPanel& p_;
    std::array<float, kBands> bands_{};
    std::vector<float> peaks_;
    std::shared_ptr<const ynot::AudioBuffer> peaksOf_;
    int64_t pos_ = 0;
    float level_ = 0, phase_ = 0;
};

// ============================================================ result / stem / analysis rows

class AiStudioRows : public juce::Component {
public:
    explicit AiStudioRows(AiStudioPanel& p) : p_(p) {}

    void rebuild() {
        rows_.clear();
        removeAllChildren();
        if (p_.page_ == 0) {
            for (int i = 0; i < static_cast<int>(p_.results_.size()); ++i) {
                auto row = std::make_unique<Row>(kPalette[i % 12], p_.results_[static_cast<size_t>(i)].name, &p_.results_[static_cast<size_t>(i)].audio);
                row->addButton("Play", [this, i] { p_.playResult(i); });
                row->addButton("Add to timeline", [this, i] { p_.addResultToTimeline(i); });
                row->addButton("Make stems", [this, i] {
                    p_.source_ = {p_.results_[static_cast<size_t>(i)].name,
                                  std::make_shared<ynot::AudioBuffer>(p_.results_[static_cast<size_t>(i)].audio), -1};
                    p_.sourceBox_.setText("Source: " + p_.source_.name, juce::dontSendNotification);
                    p_.showPage(1);
                });
                row->addButton("Use as source", [this, i] {
                    p_.source_ = {p_.results_[static_cast<size_t>(i)].name,
                                  std::make_shared<ynot::AudioBuffer>(p_.results_[static_cast<size_t>(i)].audio), -1};
                    p_.sourceBox_.setText("Source: " + p_.source_.name, juce::dontSendNotification);
                });
                rows_.push_back(std::move(row));
            }
        } else if (p_.page_ == 3) {
            for (int i = 0; i < static_cast<int>(p_.library_.size()); ++i) {
                const auto& it = p_.library_[static_cast<size_t>(i)];
                auto row = std::make_unique<Row>(kPalette[(i * 5) % 12], it.name, it.peaks, it.info);
                row->addButton("Play", [this, i] { p_.play(p_.libraryAudio(i), p_.library_[static_cast<size_t>(i)].name); });
                row->addButton("Add to timeline", [this, i] {
                    if (auto a = p_.libraryAudio(i)) {
                        p_.results_.push_back({p_.library_[static_cast<size_t>(i)].name, *a});
                        p_.addResultToTimeline(static_cast<int>(p_.results_.size()) - 1);
                        p_.results_.pop_back();
                    }
                });
                row->addButton("Make stems", [this, i] {
                    if (auto a = p_.libraryAudio(i)) {
                        p_.source_ = {p_.library_[static_cast<size_t>(i)].name, a, -1};
                        p_.sourceBox_.setText("Source: " + p_.source_.name, juce::dontSendNotification);
                        p_.showPage(1);
                    }
                });
                row->addButton("Show file", [this, i] { p_.library_[static_cast<size_t>(i)].file.revealToUser(); });
                row->addButton("Delete", [this, i] {
                    const auto f = p_.library_[static_cast<size_t>(i)].file;
                    f.withFileExtension("json").moveToTrash();
                    f.moveToTrash();
                    p_.loadLibrary();
                    p_.rebuildRows();
                });
                rows_.push_back(std::move(row));
            }
        } else if (p_.page_ == 1) {
            for (int i = 0; i < static_cast<int>(p_.stems_.size()); ++i) {
                auto& s = p_.stems_[static_cast<size_t>(i)];
                auto row = std::make_unique<Row>(s.colour, s.label, &s.audio);
                row->addButton("Play", [this, i] { p_.playStem(i); });
                row->addToggle("M", s.mute, [this, i](bool on) { p_.toggleStemForTesting(i, on, p_.stems_[static_cast<size_t>(i)].solo); });
                row->addToggle("S", s.solo, [this, i](bool on) { p_.toggleStemForTesting(i, p_.stems_[static_cast<size_t>(i)].mute, on); });
                if (s.original.frames() > 0) row->addButton("Restore", [this, i] { p_.restoreStem(i); });
                else row->addButton("Loop bars", [this, i] { p_.loopStem(i); });
                row->addButton("Regenerate", [this, i] { p_.regenerateStem(i); });
                row->addButton("Replace...", [this, i] { p_.replaceStem(i); });
                row->onDrag = [this, i] { p_.dragStem(i); };
                rows_.push_back(std::move(row));
            }
        }
        for (auto& r : rows_) addAndMakeVisible(*r);
        layout();
    }

    void layout() {
        int y = 0;
        const int w = getParentWidth() > 0 ? getParentWidth() - 12 : getWidth();
        for (auto& r : rows_) {
            r->setBounds(0, y, w, 54);
            y += 60;
        }
        if (p_.page_ == 2) y = std::max(y, cardsHeight(w));
        setSize(w, std::max(y, 10));
    }

    void paint(juce::Graphics& g) override {
        if (p_.page_ == 0 && rows_.empty()) hint(g, "Your generations appear here. Describe the music above and press Generate.");
        if (p_.page_ == 1 && rows_.empty()) hint(g, "Pick a source above and press Separate. Each stem gets its own row here.");
        if (p_.page_ == 3 && rows_.empty()) hint(g, "Every finished AI track is kept here (and in Music > Ynot AI Tracks).");
        if (p_.page_ != 2) return;
        const auto& a = p_.analysis_;
        if (!a.done) {
            hint(g, "Pick a source above and press Analyze.");
            return;
        }
        const int w = getWidth(), cols = 2, cw = (w - 12) / cols;
        int x = 0, y = 0, col = 0;
        for (int i = 0; i < a.titles.size(); ++i) {
            const int h = cardHeight(a.lines[i], cw);
            juce::Rectangle<float> card(static_cast<float>(x), static_cast<float>(y), static_cast<float>(cw - 6), static_cast<float>(h));
            g.setColour(kCard);
            g.fillRoundedRectangle(card, 10.f);
            g.setColour(kPalette[i % 12]);
            g.fillRoundedRectangle(card.removeFromLeft(5.f), 2.f);
            g.setFont(juce::FontOptions(14.f, juce::Font::bold));
            g.drawText(a.titles[i], card.reduced(12.f, 8.f).removeFromTop(18.f).toNearestInt(), juce::Justification::left);
            g.setColour(kInk);
            g.setFont(juce::FontOptions(13.f));
            g.drawFittedText(a.lines[i], card.reduced(12.f, 8.f).withTrimmedTop(22.f).toNearestInt(), juce::Justification::topLeft, 8);
            if (++col == cols) {
                col = 0;
                x = 0;
                y += h + 8;
            } else {
                x += cw;
            }
        }
    }

private:
    static int cardHeight(const juce::String& text, int w) {
        const int lines = juce::jmax(1, text.length() * 7 / juce::jmax(80, w - 30) + text.removeCharacters("^\n").length() * 0 + 1 +
                                            juce::StringArray::fromLines(text).size() - 1);
        return 40 + lines * 17;
    }
    int cardsHeight(int w) const {
        const auto& a = p_.analysis_;
        int y = 0, rowMax = 0;
        for (int i = 0; i < a.titles.size(); ++i) {
            rowMax = std::max(rowMax, cardHeight(a.lines[i], (w - 12) / 2));
            if (i % 2 == 1 || i == a.titles.size() - 1) {
                y += rowMax + 8;
                rowMax = 0;
            }
        }
        return y + 8;
    }
    void hint(juce::Graphics& g, const juce::String& t) {
        g.setColour(kMuted);
        g.setFont(juce::FontOptions(14.f));
        g.drawText(t, getLocalBounds().withHeight(40), juce::Justification::centred);
    }

    class Row : public juce::Component {
    public:
        Row(juce::Colour c, juce::String name, const ynot::AudioBuffer* audio) : colour_(c), name_(std::move(name)), audio_(audio) {
            buildPeaks();
        }
        Row(juce::Colour c, juce::String name, std::vector<float> peaks, juce::String info)
            : colour_(c), name_(std::move(name)), audio_(nullptr), peaks_(std::move(peaks)), info_(std::move(info)) {}
        std::function<void()> onDrag;
        void addButton(const juce::String& text, std::function<void()> fn) {
            auto b = std::make_unique<juce::TextButton>(text);
            styleButton(*b, text == "Play" ? colour_.darker(0.3f) : kCardHi);
            b->onClick = std::move(fn);
            addAndMakeVisible(*b);
            buttons_.push_back(std::move(b));
        }
        void addToggle(const juce::String& text, bool on, std::function<void(bool)> fn) {
            auto b = std::make_unique<juce::TextButton>(text);
            b->setClickingTogglesState(true);
            b->setToggleState(on, juce::dontSendNotification);
            styleButton(*b, kCardHi);
            b->setColour(juce::TextButton::buttonOnColourId, text == "M" ? juce::Colour(0xffff7a59) : juce::Colour(0xfff9e45b));
            b->setColour(juce::TextButton::textColourOnId, juce::Colours::black);
            auto* raw = b.get();
            b->onClick = [raw, fn = std::move(fn)] { fn(raw->getToggleState()); };
            addAndMakeVisible(*b);
            buttons_.push_back(std::move(b));
        }
        void resized() override {
            auto r = getLocalBounds().reduced(8, 10);
            for (auto it = buttons_.rbegin(); it != buttons_.rend(); ++it) {
                const auto t = (*it)->getButtonText();
                (*it)->setBounds(r.removeFromRight(t.length() <= 1 ? 34 : t.length() * 8 + 22).reduced(3, 0));
            }
            if (onDrag) dragArea_ = r.removeFromRight(70).reduced(4, 0);
            wave_ = r.withTrimmedLeft(std::min(220, r.getWidth() / 3));
        }
        void paint(juce::Graphics& g) override {
            auto r = getLocalBounds().toFloat();
            g.setColour(kCard);
            g.fillRoundedRectangle(r, 10.f);
            g.setColour(colour_);
            g.fillRoundedRectangle(r.withWidth(6.f), 3.f);
            g.setColour(kInk);
            g.setFont(juce::FontOptions(14.f, juce::Font::bold));
            auto nameArea = getLocalBounds().reduced(16, 0).withWidth(std::min(220, getWidth() / 3) + 4);
            if (info_.isNotEmpty()) {
                g.drawText(name_, nameArea.withTrimmedBottom(getHeight() / 2 - 2), juce::Justification::bottomLeft, true);
                g.setColour(kMuted);
                g.setFont(juce::FontOptions(11.f));
                g.drawText(info_, nameArea.withTrimmedTop(getHeight() / 2 + 2), juce::Justification::topLeft, true);
            } else {
                g.drawText(name_, nameArea, juce::Justification::centredLeft, true);
            }
            if (!wave_.isEmpty() && !peaks_.empty()) {
                const float mid = static_cast<float>(wave_.getCentreY()), half = wave_.getHeight() / 2.f;
                g.setColour(colour_.withAlpha(0.85f));
                for (int x = 0; x < wave_.getWidth(); ++x) {
                    const float v = peaks_[static_cast<size_t>(x * static_cast<int>(peaks_.size()) / std::max(1, wave_.getWidth()))];
                    g.drawVerticalLine(wave_.getX() + x, mid - v * half, mid + v * half + 1.f);
                }
            }
            if (onDrag) {
                g.setColour(juce::Colour(0xff3a3f63));
                g.fillRoundedRectangle(dragArea_.toFloat(), 6.f);
                g.setColour(kInk);
                g.setFont(juce::FontOptions(12.f));
                g.drawText("Drag", dragArea_, juce::Justification::centred);
            }
        }
        void mouseDrag(const juce::MouseEvent& e) override {
            if (onDrag && dragArea_.contains(e.getMouseDownPosition()) && e.getDistanceFromDragStart() > 6 && !dragging_) {
                dragging_ = true;
                onDrag();
            }
        }
        void mouseUp(const juce::MouseEvent&) override { dragging_ = false; }
        void mouseMove(const juce::MouseEvent& e) override {
            setMouseCursor(onDrag && dragArea_.contains(e.getPosition()) ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
        }

    private:
        void buildPeaks() {
            if (!audio_ || audio_->frames() == 0) return;
            const int cols = 300, ch = std::max(1, audio_->channels);
            const int64_t per = std::max<int64_t>(1, audio_->frames() / cols);
            float top = 1e-6f;
            for (int i = 0; i < cols; ++i) {
                float m = 0;
                for (int64_t f = i * per; f < std::min(audio_->frames(), (i + 1) * per); f += 8)
                    m = std::max(m, std::abs(audio_->samples[static_cast<size_t>(f * ch)]));
                peaks_.push_back(m);
                top = std::max(top, m);
            }
            for (auto& v : peaks_) v /= std::max(top, 0.05f);
        }
        juce::Colour colour_;
        juce::String name_;
        const ynot::AudioBuffer* audio_;
        std::vector<float> peaks_;
        std::vector<std::unique_ptr<juce::TextButton>> buttons_;
        juce::String info_;
        juce::Rectangle<int> wave_, dragArea_;
        bool dragging_ = false;
    };

    AiStudioPanel& p_;
    std::vector<std::unique_ptr<Row>> rows_;
};

// ============================================================ window

namespace {
class StudioWindow : public juce::DocumentWindow {
public:
    StudioWindow(Session& s, const Theme& t)
        : juce::DocumentWindow("Ynot AI Studio", kBg1, juce::DocumentWindow::allButtons) {
        setUsingNativeTitleBar(true);
        panel_ = new AiStudioPanel(s, t);
        setContentOwned(panel_, true);
        setResizable(true, false);
        setResizeLimits(980, 720, 3000, 2200);
        centreWithSize(1220, 900);
        setVisible(true);
        toFront(true);
        panel_->addMouseListener(this, true);  // any click inside makes this the window that gets the keys
    }
    void closeButtonPressed() override { setVisible(false); }
    // macOS sends typing to the key window. The main window can keep that role after a menu
    // closes, so its musical typing would eat the letters typed into the prompt and lyrics
    // boxes: a click anywhere in AI Studio makes it the key window again.
    void mouseDown(const juce::MouseEvent&) override { takeKeys(); }
    void activeWindowStatusChanged() override {
        DocumentWindow::activeWindowStatusChanged();
        if (isActiveWindow() && panel_ && !panel_->hasKeyboardFocus(true)) panel_->focusFirstTextBox();
    }
    // The window itself got the keys (after being activated): hand them to the text box.
    void focusGained(FocusChangeType) override {
        juce::Component::SafePointer<StudioWindow> safe(this);
        juce::MessageManager::callAsync([safe] {
            if (safe && safe->panel_ && safe->hasKeyboardFocus(false)) safe->panel_->focusFirstTextBox();
        });
    }
    void takeKeys() {
        if (isActiveWindow()) return;
        toFront(true);
        if (auto* peer = getPeer()) peer->grabFocus();
    }
    AiStudioPanel* panel_;
};
std::unique_ptr<StudioWindow>& studioWindow() {
    static std::unique_ptr<StudioWindow> w;
    return w;
}
}  // namespace

void AiStudio::open(Session& session, const Theme& theme) {
    auto& w = studioWindow();
    if (!w) w = std::make_unique<StudioWindow>(session, theme);
    w->setVisible(true);
    w->toFront(true);
}

void AiStudio::openWithSource(Session& session, const Theme& theme, const juce::File& audioFile, int task) {
    open(session, theme);
    auto* p = studioWindow()->panel_;
    p->showPage(0);
    p->setTask(task);
    p->useFileAsSource(audioFile);
}

void AiStudio::closeAll() { studioWindow().reset(); }

AiStudioPanel* AiStudio::panelForTesting() { return studioWindow() ? studioWindow()->panel_ : nullptr; }

void setAiStudioSelectionProvider(std::function<std::pair<std::string, std::string>()> f) { selectionProvider() = std::move(f); }

// ============================================================ panel

AiStudioPanel::AiStudioPanel(Session& session, const Theme& theme) : session_(session), theme_(theme) {
    title_.setText("Ynot AI Studio", juce::dontSendNotification);
    title_.setFont(juce::FontOptions(24.f, juce::Font::bold));
    title_.setColour(juce::Label::textColourId, juce::Colours::white);
    subtitle_.setText("Generate, reconstruct and separate music, free and on this computer", juce::dontSendNotification);
    subtitle_.setColour(juce::Label::textColourId, juce::Colours::white.withAlpha(0.8f));
    enginePill_.setJustificationType(juce::Justification::centred);
    enginePill_.setColour(juce::Label::textColourId, juce::Colours::black);
    for (auto* c : {&title_, &subtitle_, &enginePill_}) addAndMakeVisible(*c);
    styleButton(engineButton_, juce::Colour(0xff5b3cc4));
    styleButton(logButton_, juce::Colour(0xff2a2d48));
    engineButton_.onClick = [this] {
        auto& e = AiEngine::get();
        if (e.state() == AiEngine::State::NotInstalled) {
            juce::String why;
            if (!e.supportedHere(&why)) {
                status_.setText(why, juce::dontSendNotification);
                return;
            }
            juce::Component::SafePointer<AiStudioPanel> safe(this);
            juce::AlertWindow::showOkCancelBox(
                juce::MessageBoxIconType::QuestionIcon, "Set up the AI engine",
                "Ynot downloads the free, open-source ACE-Step 1.5 music engine (MIT licence) and the Demucs stem separator "
                "(MIT) into its own folder. Needs the internet once and about 15 GB of free space (the engine plus models). "
                "After that everything runs offline on this computer.",
                "Set Up", "Not now", nullptr, juce::ModalCallbackFunction::create([safe](int ok) {
                    if (!ok || !safe) return;
                    safe->setRunning(true, "Setting up the AI engine (this takes a while the first time)...");
                    AiEngine::get().setUp([safe](bool good, juce::String tail) {
                        if (!safe) return;
                        safe->setRunning(false, good ? "AI engine set up. Starting it..." : "Setup stopped: " + tail.getLastCharacters(300));
                        if (good) AiEngine::get().start();
                    });
                }));
            return;
        }
        if (e.state() == AiEngine::State::Ready) e.stop();
        else juce::Thread::launch([] { AiEngine::get().start(); });
    };
    logButton_.onClick = [this] {
        auto text = AiEngine::get().recentLog(400).joinIntoString("\n");
        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::NoIcon, "AI engine log",
                                               text.isEmpty() ? juce::String("Nothing yet.") : text.getLastCharacters(6000));
    };
    addAndMakeVisible(engineButton_);
    addAndMakeVisible(logButton_);
    memoryBox_.addItem("Memory: Saver (16 GB Macs)", 1);
    memoryBox_.addItem("Memory: Full (more RAM, faster)", 2);
    memoryBox_.setSelectedId(AiEngine::get().memorySaver() ? 1 : 2, juce::dontSendNotification);
    memoryBox_.setTooltip("Saver loads a lighter AI engine so it fits next to your other apps on a 16 GB Mac. "
                          "Changing it restarts the engine.");
    memoryBox_.onChange = [this] {
        AiEngine::get().setMemorySaver(memoryBox_.getSelectedId() == 1);
        status_.setText(memoryBox_.getSelectedId() == 1 ? "Memory saver on: the engine restarts lighter."
                                                        : "Full memory: the engine restarts with its full setup.",
                        juce::dontSendNotification);
    };
    styleCombo(memoryBox_);
    addAndMakeVisible(memoryBox_);

    pageBox_.addItem("Generate", 1);
    pageBox_.addItem("Stems", 2);
    pageBox_.addItem("Analyze", 3);
    pageBox_.addItem("My AI Tracks", 4);
    pageBox_.onChange = [this] { showPage(pageBox_.getSelectedId() - 1); };
    styleCombo(pageBox_);
    addAndMakeVisible(pageBox_);
    for (int i = 0; i < 4; ++i) {
        tabs_[i].setRadioGroupId(77);
        tabs_[i].setClickingTogglesState(true);
        styleButton(tabs_[i], kCardHi);
        tabs_[i].setColour(juce::TextButton::buttonOnColourId, kPalette[i == 0 ? 6 : i == 1 ? 4 : i == 2 ? 1 : 7]);
        tabs_[i].onClick = [this, i] { showPage(i); };
        addAndMakeVisible(tabs_[i]);
    }

    visual_ = std::make_unique<LiveVisual>(*this);
    addAndMakeVisible(*visual_);

    sourceLabel_.setText("Source", juce::dontSendNotification);
    sourceLabel_.setColour(juce::Label::textColourId, kMuted);
    sourceBox_.addItem("Prompt only (no source audio)", 1);
    sourceBox_.addItem("Selected region on the timeline", 2);
    sourceBox_.addItem("Import a file (WAV, MP3, AIFF, FLAC, MIDI)...", 3);
    sourceBox_.addItem("Latest generated result", 4);
    sourceBox_.setSelectedId(1, juce::dontSendNotification);
    sourceBox_.onChange = [this] {
        const int id = sourceBox_.getSelectedId();
        if (id == 1) source_ = {};
        else if (id == 2) sourceFromSelection();
        else if (id == 3) chooseSource();
        else if (id == 4 && !results_.empty())
            source_ = {results_.back().name, std::make_shared<ynot::AudioBuffer>(results_.back().audio), -1};
        if (source_.audio) sourceBox_.setText("Source: " + source_.name, juce::dontSendNotification);
    };
    styleCombo(sourceBox_);
    addAndMakeVisible(sourceLabel_);
    addAndMakeVisible(sourceBox_);

    // ---- generate
    const ynot::AiTask tasks[] = {ynot::AiTask::Song,        ynot::AiTask::Instrumental, ynot::AiTask::VocalsOnly, ynot::AiTask::Instrument,
                                  ynot::AiTask::Reconstruct, ynot::AiTask::Remix,        ynot::AiTask::Regenerate, ynot::AiTask::Extend};
    for (auto t : tasks) mode_.addItem(juce::String("Make: ") + ynot::aiTaskName(t), static_cast<int>(t) + 1);
    mode_.setSelectedId(1, juce::dontSendNotification);
    mode_.onChange = [this] { resized(); };
    for (const auto& t : ynot::aiTrackTypes()) instrument_.addItem(juce::String("Instrument: ") + t.label, instrument_.getNumItems() + 1);
    instrument_.setSelectedId(8, juce::dontSendNotification);
    for (int v = 1; v <= 4; ++v) variations_.addItem(juce::String(v) + (v == 1 ? " version" : " versions"), v);
    variations_.setSelectedId(1, juce::dontSendNotification);
    for (auto* c : {&mode_, &instrument_, &variations_}) {
        styleCombo(*c);
        addAndMakeVisible(*c);
    }
    promptLabel_.setText("Describe the music: genre, tempo, instruments, drums, vocal delivery, harmonies, production, mood, arrangement",
                         juce::dontSendNotification);
    lyricsLabel_.setText("Lyrics", juce::dontSendNotification);
    for (auto* l : {&promptLabel_, &lyricsLabel_}) {
        l->setColour(juce::Label::textColourId, kMuted);
        addAndMakeVisible(*l);
    }
    prompt_.setMultiLine(true, true);
    prompt_.setReturnKeyStartsNewLine(true);
    prompt_.setTextToShowWhenEmpty("e.g. Dark melodic trap at 140 BPM, hard 808s, rolling hi-hats, airy female vocals with harmonies, "
                                   "piano and strings, wide polished mix, 2:30 long",
                                   kMuted);
    lyrics_.setMultiLine(true, true);
    lyrics_.setReturnKeyStartsNewLine(true);
    lyrics_.setTextToShowWhenEmpty("[Verse]\nyour lines...\n\n[Pre-Chorus]\n...\n\n[Chorus]\n... (ad-libs in brackets)\n\n[Bridge]\n...\n\n[Outro]\n...\n\n"
                                   "Leave empty and the engine writes lyrics from your description.",
                                   kMuted);
    exclude_.setTextToShowWhenEmpty("Leave out: e.g. guitar, autotune, lo-fi", kMuted);
    for (auto* e : {&prompt_, &lyrics_, &exclude_}) {
        styleEditor(*e);
        addAndMakeVisible(*e);
        e->onFocusLost = [this, e] { lastText_ = e; };
    }
    insertSection_.setTextWhenNothingSelected("+ Insert section");
    int sid = 1;
    for (auto s : {"Intro", "Verse", "Pre-Chorus", "Chorus", "Hook", "Bridge", "Outro", "Ad-lib (in brackets)"})
        insertSection_.addItem(s, sid++);
    insertSection_.onChange = [this] {
        const auto t = insertSection_.getText();
        if (t.isEmpty()) return;
        lyrics_.moveCaretToEnd();
        lyrics_.insertTextAtCaret(t.startsWith("Ad-lib") ? juce::String("(yeah)\n")
                                                         : (lyrics_.isEmpty() ? "" : "\n") + juce::String("[") + t + "]\n");
        insertSection_.setSelectedId(0, juce::dontSendNotification);
        lyrics_.grabKeyboardFocus();
    };
    styleCombo(insertSection_);
    addAndMakeVisible(insertSection_);
    auto knob = [this](Knob& k, const juce::String& name, double lo, double hi, double v, const juce::String& suffix, int colour) {
        k.slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        k.slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 70, 18);
        k.slider.setRange(lo, hi, 1);
        k.slider.setValue(v, juce::dontSendNotification);
        k.slider.setTextValueSuffix(suffix);
        k.slider.setColour(juce::Slider::rotarySliderFillColourId, kPalette[colour]);
        k.slider.setColour(juce::Slider::rotarySliderOutlineColourId, juce::Colour(0xff2a2d48));
        k.slider.setColour(juce::Slider::thumbColourId, juce::Colours::white);
        k.slider.setColour(juce::Slider::textBoxTextColourId, kInk);
        k.slider.setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        k.label.setText(name, juce::dontSendNotification);
        k.label.setJustificationType(juce::Justification::centred);
        k.label.setColour(juce::Label::textColourId, kInk);
        k.label.setFont(juce::FontOptions(12.f, juce::Font::bold));
        addAndMakeVisible(k.slider);
        addAndMakeVisible(k.label);
    };
    knob(refInf_, "Audio reference", 0, 100, 50, "%", 0);
    knob(promptInf_, "Prompt & style", 0, 100, 60, "%", 6);
    knob(creativity_, "Creativity", 0, 100, 50, "%", 3);
    knob(duration_, "Length", 10, 600, 90, "", 4);
    duration_.slider.textFromValueFunction = [](double v) { return timeText(v); };
    duration_.slider.updateText();
    keepLabel_.setText("Keep from the source:", juce::dontSendNotification);
    excludeLabel_.setText("Exclude:", juce::dontSendNotification);
    regionLabel_.setText("Section (seconds):", juce::dontSendNotification);
    for (auto* l : {&keepLabel_, &excludeLabel_, &regionLabel_}) {
        l->setColour(juce::Label::textColourId, kMuted);
        addAndMakeVisible(*l);
    }
    for (auto* t : {&keepMelody_, &keepChords_, &keepRhythm_, &keepVocals_, &lockTempoKey_, &quality_}) {
        styleToggle(*t);
        addAndMakeVisible(*t);
    }
    quality_.setToggleState(true, juce::dontSendNotification);
    for (auto* s : {&regionStart_, &regionEnd_}) {
        s->setSliderStyle(juce::Slider::IncDecButtons);
        s->setRange(0, 600, 0.5);
        s->setTextBoxStyle(juce::Slider::TextBoxLeft, false, 60, 22);
        s->setColour(juce::Slider::textBoxTextColourId, kInk);
        addAndMakeVisible(*s);
    }
    regionEnd_.setValue(15, juce::dontSendNotification);
    styleButton(generate_, juce::Colour(0xff7b4dff));
    generate_.onClick = [this] { generate(); };
    addAndMakeVisible(generate_);

    // ---- stems
    stemMode_.addItem("Exact: 6 stems that add back up to the mix (vocals, drums, bass, guitar, piano, other)", 1);
    stemMode_.addItem("Detailed: up to 12 stems, rebuilt by the AI (slower; close to, not identical to the mix)", 2);
    stemMode_.setSelectedId(1, juce::dontSendNotification);
    styleCombo(stemMode_);
    addAndMakeVisible(stemMode_);
    styleButton(separate_, juce::Colour(0xff1fa6b8));
    separate_.onClick = [this] { separate(stemMode_.getSelectedId() == 1); };
    styleButton(playMix_, juce::Colour(0xff2f7d4f));
    playMix_.onClick = [this] {
        if (!stems_.empty()) play(std::make_shared<ynot::AudioBuffer>(stemMix()), "Stem mix (mute/solo applied)");
    };
    styleButton(stopButton_, juce::Colour(0xff3a3f63));
    stopButton_.onClick = [this] { session_.stopPreview(); };
    styleButton(addAll_, juce::Colour(0xff5b3cc4));
    addAll_.onClick = [this] {
        const auto ids = addStemsToTimeline();
        status_.setText(ids.empty() ? juce::String("No stems yet.")
                                    : "Added " + juce::String(static_cast<int>(ids.size())) + " stem tracks, lined up sample for sample.",
                        juce::dontSendNotification);
    };
    styleButton(exportStems_, juce::Colour(0xff2a2d48));
    exportStems_.onClick = [this] {
        chooser_ = std::make_unique<juce::FileChooser>("Choose a folder for the stems (24-bit WAV)", juce::File());
        juce::Component::SafePointer<AiStudioPanel> safe(this);
        chooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [safe](const juce::FileChooser& fc) {
                                  if (!safe || fc.getResult() == juce::File()) return;
                                  safe->status_.setText(safe->exportStems(fc.getResult()) ? "Stems saved as 24-bit WAV in " + fc.getResult().getFullPathName()
                                                                                          : juce::String("Couldn't save the stems."),
                                                        juce::dontSendNotification);
                              });
    };
    for (auto* b : {&separate_, &playMix_, &stopButton_, &addAll_, &exportStems_}) addAndMakeVisible(*b);
    loopLabel_.setText("Loop bars", juce::dontSendNotification);
    loopToLabel_.setText("to", juce::dontSendNotification);
    for (auto* l : {&loopLabel_, &loopToLabel_}) {
        l->setColour(juce::Label::textColourId, kMuted);
        l->setJustificationType(juce::Justification::centredRight);
        addChildComponent(*l);
    }
    for (auto* cb : {&loopFrom_, &loopTo_}) {
        for (int b = 1; b <= 32; ++b) cb->addItem("Bar " + juce::String(b), b);
        styleCombo(*cb);
        addChildComponent(*cb);
    }
    loopFrom_.setSelectedId(1, juce::dontSendNotification);
    loopTo_.setSelectedId(32, juce::dontSendNotification);
    loopFrom_.onChange = [this] {
        if (loopTo_.getSelectedId() < loopFrom_.getSelectedId()) loopTo_.setSelectedId(loopFrom_.getSelectedId(), juce::dontSendNotification);
    };
    loopTo_.onChange = [this] {
        if (loopFrom_.getSelectedId() > loopTo_.getSelectedId()) loopFrom_.setSelectedId(loopTo_.getSelectedId(), juce::dontSendNotification);
    };
    loopBpm_.setSliderStyle(juce::Slider::IncDecButtons);
    loopBpm_.setColour(juce::Slider::textBoxTextColourId, kInk);
    loopBpm_.setColour(juce::Slider::textBoxBackgroundColourId, kCardHi);
    addChildComponent(loopBpm_);
    loopBpm_.setRange(0, 300, 0.1);
    loopBpm_.setValue(0, juce::dontSendNotification);
    loopBpm_.textFromValueFunction = [](double v) { return v <= 0 ? juce::String("auto BPM") : juce::String(v, 1) + " BPM"; };
    loopBpm_.valueFromTextFunction = [](const juce::String& t) { return t.retainCharacters("0123456789.").getDoubleValue(); };
    loopBpm_.setTextBoxStyle(juce::Slider::TextBoxLeft, false, 80, 24);
    loopBpm_.updateText();
    loopBpm_.setTooltip("The song's tempo for the bars (auto: from the song, or the timeline's tempo for a region)");

    // ---- analyze
    styleButton(analyze_, juce::Colour(0xffd9822b));
    analyze_.onClick = [this] { analyze(); };
    styleButton(useAsReference_, juce::Colour(0xff5b3cc4));
    useAsReference_.onClick = [this] {
        if (!analysis_.done) return;
        lockTempoKey_.setToggleState(true, juce::dontSendNotification);
        if (refInf_.slider.getValue() < 60) refInf_.slider.setValue(70);
        showPage(0);
        status_.setText("Using the analysis: tempo " + juce::String(juce::roundToInt(analysis_.bpm)) + " BPM, key " + juce::String(analysis_.key) +
                            " locked; the source steers the generation.",
                        juce::dontSendNotification);
    };
    addAndMakeVisible(analyze_);
    addAndMakeVisible(useAsReference_);
    styleButton(openFolder_, juce::Colour(0xff2a2d48));
    openFolder_.onClick = [] {
        libraryDir().createDirectory();
        libraryDir().revealToUser();
    };
    styleButton(refreshLibrary_, juce::Colour(0xff2a2d48));
    refreshLibrary_.onClick = [this] {
        loadLibrary();
        rebuildRows();
    };
    addChildComponent(openFolder_);
    addChildComponent(refreshLibrary_);

    // ---- shared
    rows_ = std::make_unique<AiStudioRows>(*this);
    rowsView_.setViewedComponent(rows_.get(), false);
    rowsView_.setScrollBarsShown(true, false);
    addAndMakeVisible(rowsView_);
    status_.setColour(juce::Label::textColourId, kInk);
    addAndMakeVisible(status_);
    progressBar_.setColour(juce::ProgressBar::foregroundColourId, juce::Colour(0xff9b6bff));
    progressBar_.setColour(juce::ProgressBar::backgroundColourId, juce::Colour(0xff1b1d2e));
    addChildComponent(progressBar_);
    styleButton(cancel_, juce::Colour(0xffb23a48));
    cancel_.onClick = [this] { cancelFlag_->store(true); };
    addChildComponent(cancel_);

    showPage(0);
    refreshEngine();
    if (AiEngine::get().installed() && AiEngine::get().state() == AiEngine::State::Stopped)
        juce::Thread::launch([] { AiEngine::get().start(); });
    startTimerHz(30);
    setSize(1220, 900);
}

AiStudioPanel::~AiStudioPanel() {
    cancelFlag_->store(true);
    stopTimer();
}

void AiStudioPanel::showPage(int page) {
    page_ = juce::jlimit(0, 3, page);
    if (page_ == 3) loadLibrary();
    pageBox_.setSelectedId(page_ + 1, juce::dontSendNotification);
    tabs_[page_].setToggleState(true, juce::dontSendNotification);
    const bool g = page_ == 0, s = page_ == 1, a = page_ == 2;
    for (juce::Component* c : std::initializer_list<juce::Component*>{
             &mode_, &instrument_, &variations_, &prompt_, &lyrics_, &exclude_, &insertSection_, &promptLabel_, &lyricsLabel_, &refInf_.slider,
             &refInf_.label, &promptInf_.slider, &promptInf_.label, &creativity_.slider, &creativity_.label, &duration_.slider, &duration_.label,
             &keepMelody_, &keepChords_, &keepRhythm_, &keepVocals_, &lockTempoKey_, &quality_, &keepLabel_, &excludeLabel_, &regionLabel_,
             &regionStart_, &regionEnd_, &generate_})
        c->setVisible(g);
    for (juce::Component* c : std::initializer_list<juce::Component*>{&stemMode_, &separate_, &playMix_, &stopButton_, &addAll_, &exportStems_,
                                                                      &loopLabel_, &loopToLabel_, &loopFrom_, &loopTo_, &loopBpm_})
        c->setVisible(s);
    openFolder_.setVisible(page_ == 3);
    refreshLibrary_.setVisible(page_ == 3);
    analyze_.setVisible(a);
    useAsReference_.setVisible(a);
    resized();
    rebuildRows();
    repaint();
}

void AiStudioPanel::setTask(int task) { mode_.setSelectedId(task + 1, juce::sendNotificationSync); }

void AiStudioPanel::rebuildRows() {
    static_cast<AiStudioRows*>(rows_.get())->rebuild();
    rows_->repaint();
}

void AiStudioPanel::paint(juce::Graphics& g) {
    juce::ColourGradient bg(kBg1, 0, 0, kBg2, 0, static_cast<float>(getHeight()), false);
    g.setGradientFill(bg);
    g.fillAll();
    // Header band.
    auto head = getLocalBounds().removeFromTop(72).toFloat();
    juce::ColourGradient hg(juce::Colour(0xff7b4dff), head.getX(), 0, juce::Colour(0xff17c3b2), head.getRight(), 0, false);
    hg.addColour(0.55, juce::Colour(0xffe0458f));
    g.setGradientFill(hg);
    g.fillRect(head);
    // Engine pill.
    const auto st = AiEngine::get().state();
    const auto pillCol = st == AiEngine::State::Ready      ? juce::Colour(0xff5ee38a)
                         : st == AiEngine::State::Starting ? juce::Colour(0xfff9e45b)
                         : st == AiEngine::State::Failed   ? juce::Colour(0xffff7a59)
                                                           : juce::Colour(0xffd0d4ea);
    g.setColour(pillCol);
    g.fillRoundedRectangle(enginePill_.getBounds().toFloat(), 12.f);
    // Page panel behind the controls.
    if (!controlsArea_.isEmpty()) {
        g.setColour(juce::Colours::white.withAlpha(0.035f));
        g.fillRoundedRectangle(controlsArea_.toFloat(), 12.f);
    }
}

void AiStudioPanel::resized() {
    auto r = getLocalBounds();
    auto head = r.removeFromTop(72).reduced(18, 10);
    auto right = head.removeFromRight(670);
    logButton_.setBounds(right.removeFromRight(60).withSizeKeepingCentre(60, 30));
    right.removeFromRight(8);
    engineButton_.setBounds(right.removeFromRight(170).withSizeKeepingCentre(170, 30));
    right.removeFromRight(10);
    enginePill_.setBounds(right.removeFromRight(160).withSizeKeepingCentre(160, 26));
    right.removeFromRight(10);
    memoryBox_.setBounds(right.removeFromRight(230).withSizeKeepingCentre(230, 28));
    title_.setBounds(head.removeFromTop(30));
    subtitle_.setBounds(head);
    r.reduce(16, 10);
    auto tabs = r.removeFromTop(34);
    pageBox_.setBounds(tabs.removeFromLeft(150).reduced(0, 2));
    tabs.removeFromLeft(12);
    for (auto& t : tabs_) t.setBounds(tabs.removeFromLeft(&t == &tabs_[3] ? 160 : 120).reduced(3, 1));
    r.removeFromTop(8);
    visual_->setBounds(r.removeFromTop(150));
    r.removeFromTop(8);
    auto foot = r.removeFromBottom(30);
    cancel_.setBounds(foot.removeFromRight(90).reduced(2));
    progressBar_.setBounds(foot.removeFromRight(220).reduced(4, 6));
    status_.setBounds(foot);
    r.removeFromBottom(6);
    auto src = r.removeFromTop(30);
    sourceLabel_.setBounds(src.removeFromLeft(60));
    sourceBox_.setBounds(src.removeFromLeft(520));
    r.removeFromTop(8);
    controlsArea_ = {};
    if (page_ == 0) {
        auto area = r.removeFromTop(std::min(r.getHeight() - 120, 360));
        controlsArea_ = area;
        area.reduce(12, 10);
        auto left = area.removeFromLeft(area.getWidth() * 52 / 100);
        promptLabel_.setBounds(left.removeFromTop(20));
        prompt_.setBounds(left.removeFromTop(78));
        left.removeFromTop(6);
        auto lyHead = left.removeFromTop(26);
        lyricsLabel_.setBounds(lyHead.removeFromLeft(60));
        insertSection_.setBounds(lyHead.removeFromRight(170));
        lyrics_.setBounds(left.reduced(0, 2));
        area.removeFromLeft(14);
        auto row1 = area.removeFromTop(28);
        mode_.setBounds(row1.removeFromLeft(row1.getWidth() / 2).reduced(2, 0));
        const auto task = static_cast<ynot::AiTask>(mode_.getSelectedId() - 1);
        instrument_.setVisible(task == ynot::AiTask::Instrument);
        const bool region = task == ynot::AiTask::Regenerate;
        if (task == ynot::AiTask::Instrument) instrument_.setBounds(row1.reduced(2, 0));
        else variations_.setBounds(row1.removeFromLeft(140).reduced(2, 0));
        variations_.setVisible(task != ynot::AiTask::Instrument && page_ == 0);
        area.removeFromTop(6);
        auto knobs = area.removeFromTop(112);
        const int kw = knobs.getWidth() / 4;
        for (auto* k : {&refInf_, &promptInf_, &creativity_, &duration_}) {
            auto c = knobs.removeFromLeft(kw);
            k->label.setBounds(c.removeFromTop(16));
            k->slider.setBounds(c);
        }
        area.removeFromTop(4);
        auto keep = area.removeFromTop(24);
        keepLabel_.setBounds(keep.removeFromLeft(140));
        for (auto* t : {&keepMelody_, &keepChords_, &keepRhythm_, &keepVocals_}) t->setBounds(keep.removeFromLeft(78));
        auto lock = area.removeFromTop(24);
        lockTempoKey_.setBounds(lock.removeFromLeft(210));
        quality_.setBounds(lock.removeFromLeft(180));
        area.removeFromTop(4);
        auto ex = area.removeFromTop(26);
        excludeLabel_.setBounds(ex.removeFromLeft(64));
        exclude_.setBounds(ex.reduced(0, 1));
        area.removeFromTop(4);
        auto reg = area.removeFromTop(26);
        regionLabel_.setVisible(region);
        regionStart_.setVisible(region);
        regionEnd_.setVisible(region);
        if (region) {
            regionLabel_.setBounds(reg.removeFromLeft(130));
            regionStart_.setBounds(reg.removeFromLeft(140));
            reg.removeFromLeft(6);
            regionEnd_.setBounds(reg.removeFromLeft(140));
        }
        generate_.setBounds(area.removeFromBottom(40).withTrimmedTop(2));
    } else if (page_ == 1) {
        auto row = r.removeFromTop(32);
        stemMode_.setBounds(row.removeFromLeft(std::min(560, row.getWidth() - 520)).reduced(0, 1));
        row.removeFromLeft(8);
        for (auto* b : {&separate_, &playMix_, &stopButton_, &addAll_, &exportStems_})
            b->setBounds(row.removeFromLeft(b == &addAll_ ? 150 : b == &exportStems_ ? 160 : 92).reduced(3, 0));
        r.removeFromTop(6);
        auto loop = r.removeFromTop(28);
        loopLabel_.setBounds(loop.removeFromLeft(80));
        loopFrom_.setBounds(loop.removeFromLeft(100).reduced(2, 1));
        loopToLabel_.setBounds(loop.removeFromLeft(28));
        loopTo_.setBounds(loop.removeFromLeft(100).reduced(2, 1));
        loop.removeFromLeft(10);
        loopBpm_.setBounds(loop.removeFromLeft(150).reduced(2, 1));
    } else if (page_ == 3) {
        auto row = r.removeFromTop(32);
        openFolder_.setBounds(row.removeFromLeft(130).reduced(2, 0));
        refreshLibrary_.setBounds(row.removeFromLeft(100).reduced(2, 0));
    } else {
        auto row = r.removeFromTop(32);
        analyze_.setBounds(row.removeFromLeft(120).reduced(2, 0));
        useAsReference_.setBounds(row.removeFromLeft(230).reduced(2, 0));
    }
    r.removeFromTop(8);
    rowsView_.setBounds(r);
    static_cast<AiStudioRows*>(rows_.get())->layout();
}

void AiStudioPanel::timerCallback() {
    visual_->update();
    if (++ticks_ % 10 != 0) return;
    refreshEngine();
    auto& e = AiEngine::get();
    if (e.state() == AiEngine::State::Starting && !running_) {
        auto line = e.lastLogLine();
        status_.setText((pendingGenerate_ ? "Generate is queued: it starts as soon as the engine is ready.  " : juce::String()) +
                            "AI engine starting (the first start downloads the models, about 10 GB): " + line.substring(0, 110),
                        juce::dontSendNotification);
    }
    if (pendingGenerate_ && e.state() == AiEngine::State::Ready && !running_) {
        pendingGenerate_ = false;
        generate();
    }
    if (pendingGenerate_ && e.state() == AiEngine::State::Failed) {
        pendingGenerate_ = false;
        status_.setText("The AI engine stopped before it was ready. Press Log to see why.", juce::dontSendNotification);
    }
}

void AiStudioPanel::refreshEngine() {
    auto& e = AiEngine::get();
    const auto st = e.state();
    enginePill_.setText("AI engine: " + e.stateText(), juce::dontSendNotification);
    engineButton_.setButtonText(st == AiEngine::State::NotInstalled ? "Set Up AI Engine"
                                : st == AiEngine::State::Ready      ? "Stop AI Engine"
                                : st == AiEngine::State::Starting   ? "Starting..."
                                                                    : "Start AI Engine");
    engineButton_.setEnabled(st != AiEngine::State::Starting && !e.busy());
    repaint(enginePill_.getBounds().expanded(2));
}

float AiStudioPanel::visualLevelForTesting() const {
    visual_->update();
    return visual_->level();
}

juce::String AiStudioPanel::analysisForTesting() const {
    juce::String s;
    for (int i = 0; i < analysis_.titles.size(); ++i) s << analysis_.titles[i] << ": " << analysis_.lines[i] << "\n";
    return s;
}

void AiStudioPanel::setSourceForTesting(ynot::AudioBuffer audio, const juce::String& name) {
    source_ = {name, std::make_shared<ynot::AudioBuffer>(std::move(audio)), -1};
    sourceBox_.setText("Source: " + name, juce::dontSendNotification);
}

void AiStudioPanel::setPromptForTesting(const juce::String& prompt, const juce::String& lyrics) {
    prompt_.setText(prompt, false);
    lyrics_.setText(lyrics, false);
}

void AiStudioPanel::toggleStemForTesting(int i, bool mute, bool solo) {
    if (i < 0 || i >= static_cast<int>(stems_.size())) return;
    stems_[static_cast<size_t>(i)].mute = mute;
    stems_[static_cast<size_t>(i)].solo = solo;
    if (playing_ && playingName_.startsWith("Stem mix") && session_.isPreviewing())
        play(std::make_shared<ynot::AudioBuffer>(stemMix()), "Stem mix (mute/solo applied)");
}

void AiStudioPanel::setRunning(bool on, const juce::String& what) {
    running_ = on;
    progress_ = -1;
    progressBar_.setVisible(on);
    cancel_.setVisible(on);
    for (auto* b : {&generate_, &separate_, &analyze_}) b->setEnabled(!on);
    status_.setText(what, juce::dontSendNotification);
}

void AiStudioPanel::runJob(std::function<void(const std::atomic<bool>&, std::function<void(const juce::String&)>)> work) {
    cancelFlag_ = std::make_shared<std::atomic<bool>>(false);
    auto cancel = cancelFlag_;
    juce::Component::SafePointer<AiStudioPanel> safe(this);
    juce::Thread::launch([work, cancel, safe] {
        work(*cancel, [safe](const juce::String& msg) {
            juce::MessageManager::callAsync([safe, msg] {
                if (safe) safe->status_.setText(msg, juce::dontSendNotification);
            });
        });
    });
}

juce::File AiStudioPanel::writeSourceWav(const ynot::AudioBuffer& a, const juce::String& tag) const {
    const auto f = AiEngine::get().workDir().getChildFile(tag + "-" + juce::String(juce::Time::currentTimeMillis()) + ".wav");
    const auto bytes = ynot::encodeWavFloat32(a);
    f.replaceWithData(bytes.data(), bytes.size());
    return f;
}

ynot::AiMusicRequest AiStudioPanel::buildRequest() const {
    ynot::AiMusicRequest r;
    r.task = static_cast<ynot::AiTask>(mode_.getSelectedId() - 1);
    r.prompt = prompt_.getText().toStdString();
    r.lyrics = lyrics_.getText().toStdString();
    r.seconds = duration_.slider.getValue();
    r.referenceInfluence = refInf_.slider.getValue();
    r.promptInfluence = promptInf_.slider.getValue();
    r.creativity = creativity_.slider.getValue();
    r.keepMelody = keepMelody_.getToggleState();
    r.keepChords = keepChords_.getToggleState();
    r.keepRhythm = keepRhythm_.getToggleState();
    r.keepVocals = keepVocals_.getToggleState();
    r.lockTempoKey = lockTempoKey_.getToggleState();
    r.bpm = analysis_.bpm;
    r.key = analysis_.key;
    r.exclude = exclude_.getText().toStdString();
    const int inst = instrument_.getSelectedId() - 1;
    if (inst >= 0 && inst < static_cast<int>(ynot::aiTrackTypes().size())) r.instrument = ynot::aiTrackTypes()[static_cast<size_t>(inst)].id;
    r.regionStart = regionStart_.getValue();
    r.regionEnd = std::max(regionStart_.getValue() + 1, regionEnd_.getValue());
    r.variations = variations_.getSelectedId();
    r.quality = quality_.getToggleState();
    r.lmBackend = AiEngine::lmBackend();
    return r;
}

void AiStudioPanel::generate() {
    if (running_) return;
    auto& e = AiEngine::get();
    if (e.state() != AiEngine::State::Ready) {
        if (e.state() == AiEngine::State::NotInstalled) {
            status_.setText("Set up the AI engine first (button at the top right).", juce::dontSendNotification);
            return;
        }
        if (e.state() == AiEngine::State::Stopped || e.state() == AiEngine::State::Failed) juce::Thread::launch([] { AiEngine::get().start(); });
        pendingGenerate_ = true;  // runs by itself once the engine is ready
        status_.setText("Generate is queued: it starts as soon as the AI engine is ready.", juce::dontSendNotification);
        return;
    }
    auto req = buildRequest();
    const bool needsSource = req.task == ynot::AiTask::Instrument || req.task == ynot::AiTask::Reconstruct || req.task == ynot::AiTask::Remix ||
                             req.task == ynot::AiTask::Regenerate || req.task == ynot::AiTask::Extend;
    if (needsSource && !source_.audio) {
        status_.setText(juce::String(ynot::aiTaskName(req.task)) + " needs source audio: pick one under Source.", juce::dontSendNotification);
        return;
    }
    if (req.prompt.empty() && req.lyrics.empty() && !needsSource) {
        status_.setText("Describe the music (or add lyrics) first.", juce::dontSendNotification);
        return;
    }
    setRunning(true, "Starting...");
    auto src = (needsSource || (refInf_.slider.getValue() > 0)) ? source_.audio : nullptr;
    const juce::String baseName = juce::String(ynot::aiTaskName(req.task)).upToFirstOccurrenceOf(" (", false, false) + ": " +
                                  (req.prompt.empty() ? juce::String("from lyrics") : juce::String(req.prompt).substring(0, 40));
    juce::Component::SafePointer<AiStudioPanel> safe(this);
    const auto engineDir = e.dir().getFullPathName().toStdString();
    runJob([safe, req, src, baseName, engineDir, this](const std::atomic<bool>& cancel, std::function<void(const juce::String&)> progress) mutable {
        auto& eng = AiEngine::get();
        AiEngine::Outcome out;
        ynot::AudioBuffer keptVocals;
        const juce::String info = juce::Time::getCurrentTime().formatted("%b %d, %I:%M %p") + "  |  " + juce::String(req.prompt).substring(0, 90);
        auto finish = [safe, baseName, info](AiEngine::Outcome o, std::vector<ynot::AudioBuffer> audio) {
            juce::MessageManager::callAsync([safe, o, audio, baseName, info] {
                if (!safe) return;
                safe->setRunning(false, o.ok ? "Done: " + juce::String(static_cast<int>(audio.size())) + " new version(s). Press Play to hear it."
                                             : "Couldn't make it: " + o.error);
                if (!o.ok && !o.error.startsWith("Cancelled"))
                    juce::AlertWindow::showMessageBoxAsync(
                        juce::MessageBoxIconType::WarningIcon, "AI Studio couldn't make it",
                        o.error + "\n\nLast lines from the engine:\n" + AiEngine::get().recentLog(12).joinIntoString("\n").getLastCharacters(1500));
                int n = 1;
                for (const auto& a : audio) {
                    safe->results_.push_back({baseName + (audio.size() > 1 ? " #" + juce::String(n++) : juce::String()), a});
                    safe->saveToLibrary(safe->results_.back().name, a, info);
                }
                if (o.ok && !audio.empty())
                    safe->status_.setText("Done: " + juce::String(static_cast<int>(audio.size())) +
                                              " new version(s), playing now. Saved in My AI Tracks (and Music > Ynot AI Tracks).",
                                          juce::dontSendNotification);
                safe->rebuildRows();
                if (o.ok && !audio.empty()) safe->playResult(static_cast<int>(safe->results_.size()) - static_cast<int>(audio.size()));
            });
        };
        // Tempo and key to lock: from the analysis, or measured now.
        if (req.lockTempoKey && (req.bpm <= 0 || req.key.empty()) && src) {
            progress("Reading the source's tempo and key...");
            const auto prof = ynot::analyzeReference(*src);
            req.bpm = prof.bpm;
            req.key = prof.key.name();
        }
        if (src) {
            ynot::AudioBuffer a = *src;
            if (req.task == ynot::AiTask::Extend) {  // room to continue into
                req.regionStart = static_cast<double>(a.frames()) / a.sampleRate;
                a.samples.resize(a.samples.size() + static_cast<size_t>(req.seconds * a.sampleRate) * static_cast<size_t>(a.channels), 0.f);
            }
            req.sourcePath = writeSourceWav(a, "source").getFullPathName().toStdString();
        }
        if (req.keepVocals && src && (req.task == ynot::AiTask::Reconstruct || req.task == ynot::AiTask::Remix)) {
            // Vocals kept: split them off exactly, have the engine play new music around them, then put them back.
            progress("Separating the vocals to keep them...");
            const auto outDir = eng.workDir().getChildFile("keep-" + juce::String(juce::Time::currentTimeMillis()));
            juce::String tail;
            if (!eng.runCommand(ynot::exactStemsCommand(engineDir, req.sourcePath, outDir.getFullPathName().toStdString()), cancel, tail)) {
                out.error = "The stem separator stopped: " + tail.getLastCharacters(300);
                return finish(out, {});
            }
            auto d = decodeAudioFile(outDir.getChildFile("vocals.wav"));
            outDir.deleteRecursively();
            if (!d.ok) {
                out.error = "No vocals came out of the separator.";
                return finish(out, {});
            }
            keptVocals = d.audio;
            const auto vocalsFile = writeSourceWav(keptVocals, "vocals");
            out = eng.runTask(ynot::aiAccompanimentBody(req, vocalsFile.getFullPathName().toStdString()), cancel, progress);
            vocalsFile.deleteFile();
        } else {
            out = eng.runTask(ynot::aiTaskBody(req), cancel, progress);
        }
        if (!req.sourcePath.empty()) juce::File(req.sourcePath).deleteFile();
        std::vector<ynot::AudioBuffer> audio;
        if (out.ok) {
            for (auto& a : out.audio) {
                if (keptVocals.frames() > 0) {
                    const auto v = fitTo(keptVocals, static_cast<int64_t>(static_cast<double>(keptVocals.frames()) * a.sampleRate / keptVocals.sampleRate),
                                         a.sampleRate);
                    a = ynot::mixBuffers({&a, &v});
                }
                if (req.task == ynot::AiTask::VocalsOnly) {
                    progress("Keeping only the vocals...");
                    const auto f = writeSourceWav(a, "song");
                    auto v = eng.runTask(ynot::aiExtractBody("vocals", f.getFullPathName().toStdString(), AiEngine::lmBackend()), cancel, progress);
                    f.deleteFile();
                    if (!v.ok || v.audio.empty()) {
                        out.ok = false;
                        out.error = v.error;
                        break;
                    }
                    a = v.audio.front();
                }
                audio.push_back(std::move(a));
            }
        }
        finish(out, audio);
    });
}

void AiStudioPanel::separate(bool exact) {
    if (running_) return;
    if (!source_.audio) {
        status_.setText("Pick a source first (a region, a file or a result).", juce::dontSendNotification);
        return;
    }
    auto& e = AiEngine::get();
    if (!e.installed()) {
        status_.setText("Set up the AI engine first (button at the top right).", juce::dontSendNotification);
        return;
    }
    if (!exact && e.state() != AiEngine::State::Ready) {
        status_.setText("Detailed stems need the AI engine running: " + e.stateText(), juce::dontSendNotification);
        return;
    }
    setRunning(true, exact ? "Separating 6 stems..." : "Rebuilding up to 12 stems (each one is a separate AI pass)...");
    auto src = source_.audio;
    const auto name = source_.name;
    const auto engineDir = e.dir().getFullPathName().toStdString();
    juce::Component::SafePointer<AiStudioPanel> safe(this);
    runJob([safe, src, name, exact, engineDir, this](const std::atomic<bool>& cancel, std::function<void(const juce::String&)> progress) {
        auto& eng = AiEngine::get();
        std::vector<Stem> stems;
        juce::String error;
        const auto input = writeSourceWav(*src, "stems-in");
        if (exact) {
            const auto outDir = eng.workDir().getChildFile("stems-" + juce::String(juce::Time::currentTimeMillis()));
            juce::String tail;
            if (!eng.runCommand(ynot::exactStemsCommand(engineDir, input.getFullPathName().toStdString(), outDir.getFullPathName().toStdString()),
                                cancel, tail)) {
                error = cancel.load() ? juce::String("Cancelled.") : "The stem separator stopped: " + tail.getLastCharacters(300);
            } else {
                int i = 0;
                for (const auto& t : ynot::exactStemTypes()) {
                    auto d = decodeAudioFile(outDir.getChildFile(juce::String(t.id) + ".wav"));
                    if (d.ok) stems.push_back({t.id, t.label, kPalette[(i * 2) % 12], std::move(d.audio)});
                    ++i;
                }
                if (stems.empty()) error = "The separator made no stems.";
            }
            outDir.deleteRecursively();
        } else {
            int i = 0;
            for (const auto& t : ynot::aiTrackTypes()) {
                if (cancel.load()) {
                    error = "Cancelled.";
                    break;
                }
                progress("Stem " + juce::String(i + 1) + " of 12: " + t.label + "...");
                auto o = eng.runTask(ynot::aiExtractBody(t.id, input.getFullPathName().toStdString(), AiEngine::lmBackend()), cancel, progress);
                if (!o.ok || o.audio.empty()) {
                    error = o.error;
                    break;
                }
                auto a = fitTo(o.audio.front(), static_cast<int64_t>(static_cast<double>(src->frames()) * o.audio.front().sampleRate / src->sampleRate),
                               o.audio.front().sampleRate);
                if (rmsOf(a) > 0.001f)  // instruments the song doesn't have come back silent
                    stems.push_back({t.id, t.label, kPalette[i % 12], std::move(a)});
                ++i;
            }
        }
        input.deleteFile();
        juce::MessageManager::callAsync([safe, stems, error, name] {
            if (!safe) return;
            if (!stems.empty()) {
                safe->stems_ = stems;
                safe->stemsOf_ = name;
            }
            safe->setRunning(false, error.isNotEmpty() ? "Stems: " + error
                                                       : "Separated " + juce::String(static_cast<int>(stems.size())) + " stems of " + name +
                                                             ". Play, mute, solo, regenerate or drag them onto the timeline.");
            safe->rebuildRows();
        });
    });
}

void AiStudioPanel::regenerateStem(int i) {
    if (running_ || i < 0 || i >= static_cast<int>(stems_.size())) return;
    if (AiEngine::get().state() != AiEngine::State::Ready) {
        status_.setText("Regenerating a stem needs the AI engine running: " + AiEngine::get().stateText(), juce::dontSendNotification);
        return;
    }
    // The engine plays a new part for this instrument over the other stems.
    std::vector<const ynot::AudioBuffer*> others;
    for (int k = 0; k < static_cast<int>(stems_.size()); ++k)
        if (k != i && !stems_[static_cast<size_t>(k)].mute) others.push_back(&stems_[static_cast<size_t>(k)].audio);
    const auto context = ynot::mixBuffers(others);
    auto req = buildRequest();
    req.task = ynot::AiTask::Instrument;
    const std::string id = stems_[static_cast<size_t>(i)].id;
    req.instrument = id == "piano" ? "keyboard" : id == "other" ? "synth" : id;
    const auto len = stems_[static_cast<size_t>(i)].audio.frames();
    const auto rate = stems_[static_cast<size_t>(i)].audio.sampleRate;
    setRunning(true, "Regenerating " + stems_[static_cast<size_t>(i)].label + "...");
    juce::Component::SafePointer<AiStudioPanel> safe(this);
    runJob([safe, req, context, i, len, rate, this](const std::atomic<bool>& cancel, std::function<void(const juce::String&)> progress) mutable {
        const auto f = writeSourceWav(context, "context");
        req.sourcePath = f.getFullPathName().toStdString();
        auto o = AiEngine::get().runTask(ynot::aiTaskBody(req), cancel, progress);
        f.deleteFile();
        juce::MessageManager::callAsync([safe, o, i, len, rate] {
            if (!safe) return;
            if (o.ok && !o.audio.empty() && i < static_cast<int>(safe->stems_.size())) {
                safe->stems_[static_cast<size_t>(i)].audio = fitTo(o.audio.front(), len, rate);
                safe->stems_[static_cast<size_t>(i)].label = safe->stems_[static_cast<size_t>(i)].label.upToFirstOccurrenceOf(" (new)", false, false) + " (new)";
                safe->rebuildRows();
                safe->playStem(i);
            }
            safe->setRunning(false, o.ok ? juce::String("New part made; the other stems are untouched.") : "Couldn't regenerate: " + o.error);
        });
    });
}

void AiStudioPanel::loopStem(int i) {
    if (running_ || i < 0 || i >= static_cast<int>(stems_.size()) || !source_.audio) return;
    const int from = std::max(1, loopFrom_.getSelectedId()), to = std::max(from, loopTo_.getSelectedId());
    double startSec = 0, lenSec = 0;
    juce::String how;
    if (source_.startTick >= 0 && session_.hasProject() && loopBpm_.getValue() <= 0) {
        // A region on the timeline: bars from the region's start, on the song's tempo map.
        const auto& p = session_.project();
        const double t0 = p.tickToSeconds(static_cast<double>(source_.startTick));
        startSec = p.tickToSeconds(static_cast<double>(source_.startTick + (from - 1) * p.barTicks())) - t0;
        lenSec = p.tickToSeconds(static_cast<double>(source_.startTick + to * p.barTicks())) - t0 - startSec;
        how = "on the song's tempo";
    } else {
        double bpm = loopBpm_.getValue();
        if (bpm <= 0) bpm = analysis_.done && analysis_.bpm > 0 ? analysis_.bpm : ynot::analyzeReference(*source_.audio).bpm;
        const int beats = session_.hasProject() ? std::max(1, session_.project().timeSigNumerator) : 4;
        const double bar = 60.0 / std::max(20.0, bpm) * beats * (session_.hasProject() ? 4.0 / std::max(1, session_.project().timeSigDenominator) : 1.0);
        // Bar 1 starts where the music starts (any silence before it is skipped).
        const auto& a = *source_.audio;
        const int ch = std::max(1, a.channels);
        float peak = 0;
        for (size_t k = 0; k < a.samples.size(); k += 4) peak = std::max(peak, std::abs(a.samples[k]));
        double first = 0;
        for (int64_t f = 0; f < a.frames(); ++f)
            if (std::abs(a.samples[static_cast<size_t>(f * ch)]) > 0.1f * peak) {
                first = static_cast<double>(f) / a.sampleRate;
                break;
            }
        if (first > bar) first = 0;
        startSec = first + (from - 1) * bar;
        lenSec = (to - from + 1) * bar;
        loopBpm_.setValue(bpm, juce::dontSendNotification);
        how = "at " + juce::String(bpm, 1) + " BPM";
    }
    auto& s = stems_[static_cast<size_t>(i)];
    const double total = static_cast<double>(s.audio.frames()) / s.audio.sampleRate;
    if (startSec + lenSec > total || lenSec <= 0.05) {
        status_.setText("Bars " + juce::String(from) + "-" + juce::String(to) + " are past the end of this stem.", juce::dontSendNotification);
        return;
    }
    if (s.original.frames() == 0) s.original = s.audio;
    s.audio = ynot::loopSection(s.original, startSec, lenSec);
    s.label = s.label.upToFirstOccurrenceOf(" (bars", false, false) + " (bars " + juce::String(from) + "-" + juce::String(to) + " looped)";
    rebuildRows();
    status_.setText(s.label.upToFirstOccurrenceOf(" (", false, false) + ": bars " + juce::String(from) + "-" + juce::String(to) + " (" +
                        juce::String(lenSec, 2) + " s, " + how + ") now repeat to the end. Play mix to hear it with the rest; Restore undoes it.",
                    juce::dontSendNotification);
    if (playing_ && session_.isPreviewing()) play(std::make_shared<ynot::AudioBuffer>(stemMix()), "Stem mix (mute/solo applied)");
}

void AiStudioPanel::restoreStem(int i) {
    if (i < 0 || i >= static_cast<int>(stems_.size())) return;
    auto& s = stems_[static_cast<size_t>(i)];
    if (s.original.frames() == 0) return;
    s.audio = std::move(s.original);
    s.original = {};
    s.label = s.label.upToFirstOccurrenceOf(" (bars", false, false);
    rebuildRows();
    status_.setText(s.label + " is back to the original.", juce::dontSendNotification);
}

void AiStudioPanel::replaceStem(int i) {
    if (i < 0 || i >= static_cast<int>(stems_.size())) return;
    chooser_ = std::make_unique<juce::FileChooser>("Replace " + stems_[static_cast<size_t>(i)].label + " with...", juce::File(), importFilePatterns());
    juce::Component::SafePointer<AiStudioPanel> safe(this);
    chooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [safe, i](const juce::FileChooser& fc) {
        if (!safe || fc.getResult() == juce::File() || i >= static_cast<int>(safe->stems_.size())) return;
        auto d = decodeAudioFile(fc.getResult());
        if (!d.ok) {
            safe->status_.setText("Can't read that file: " + d.error, juce::dontSendNotification);
            return;
        }
        auto& s = safe->stems_[static_cast<size_t>(i)];
        s.audio = fitTo(d.audio, s.audio.frames(), s.audio.sampleRate);
        s.label = s.label.upToFirstOccurrenceOf(" (", false, false) + " (" + fc.getResult().getFileNameWithoutExtension() + ")";
        safe->rebuildRows();
    });
}

void AiStudioPanel::dragStem(int i) {
    if (i < 0 || i >= static_cast<int>(stems_.size())) return;
    const auto& s = stems_[static_cast<size_t>(i)];
    const auto f = AiEngine::get().workDir().getChildFile(juce::File::createLegalFileName(s.label + " - " + stemsOf_) + ".wav");
    const auto bytes = ynot::encodeWavPcm24(s.audio);
    f.replaceWithData(bytes.data(), bytes.size());
    juce::DragAndDropContainer::performExternalDragDropOfFiles({f.getFullPathName()}, false, this);
}

void AiStudioPanel::play(std::shared_ptr<const ynot::AudioBuffer> audio, const juce::String& what) {
    if (!audio) return;
    playing_ = audio;
    playingName_ = what;
    session_.previewAudio(*audio);
}

void AiStudioPanel::playStem(int i) {
    if (i < 0 || i >= static_cast<int>(stems_.size())) return;
    play(std::make_shared<ynot::AudioBuffer>(stems_[static_cast<size_t>(i)].audio), stems_[static_cast<size_t>(i)].label);
}

void AiStudioPanel::playResult(int i) {
    if (i < 0 || i >= static_cast<int>(results_.size())) return;
    play(std::make_shared<ynot::AudioBuffer>(results_[static_cast<size_t>(i)].audio), results_[static_cast<size_t>(i)].name);
}

ynot::AudioBuffer AiStudioPanel::stemMix() const {
    bool anySolo = false;
    for (const auto& s : stems_) anySolo = anySolo || s.solo;
    std::vector<const ynot::AudioBuffer*> parts;
    for (const auto& s : stems_)
        if (!s.mute && (!anySolo || s.solo)) parts.push_back(&s.audio);
    auto m = ynot::mixBuffers(parts);
    if (parts.empty() && !stems_.empty()) {
        m.sampleRate = stems_.front().audio.sampleRate;
        m.samples.assign(stems_.front().audio.samples.size(), 0.f);
    }
    return m;
}

void AiStudioPanel::addResultToTimeline(int i) {
    if (i < 0 || i >= static_cast<int>(results_.size()) || !session_.hasProject()) return;
    const auto& res = results_[static_cast<size_t>(i)];
    const int64_t bar = std::max<int64_t>(1, session_.project().barTicks());
    const int64_t at = source_.startTick >= 0 ? source_.startTick : session_.positionTick() / bar * bar;
    session_.edit([&](ynot::Project& p) {
        ynot::addStemTracks(p, session_.packageDir().getFullPathName().toStdString(), {{("AI: " + res.name).toStdString(), res.audio}}, at, {});
    });
    status_.setText("Added \"" + res.name + "\" as a new track.", juce::dontSendNotification);
}

std::vector<std::string> AiStudioPanel::addStemsToTimeline() {
    std::vector<std::string> ids;
    if (stems_.empty() || !session_.hasProject()) return ids;
    const int64_t bar = std::max<int64_t>(1, session_.project().barTicks());
    const int64_t at = source_.startTick >= 0 ? source_.startTick : session_.positionTick() / bar * bar;
    std::vector<std::pair<std::string, ynot::AudioBuffer>> list;
    for (const auto& s : stems_) list.emplace_back(s.label.toStdString(), s.audio);
    bool anySolo = false;
    for (const auto& s : stems_) anySolo = anySolo || s.solo;
    session_.edit([&](ynot::Project& p) {
        ids = ynot::addStemTracks(p, session_.packageDir().getFullPathName().toStdString(), list, at, stemsOf_.toStdString());
        for (size_t k = 0; k < ids.size() && k < stems_.size(); ++k)
            if (auto* t = p.findTrack(ids[k])) {
                t->mute = stems_[k].mute;
                t->solo = anySolo && stems_[k].solo;
            }
    });
    return ids;
}

bool AiStudioPanel::exportStems(const juce::File& dir) {
    if (stems_.empty() || !dir.createDirectory()) return false;
    for (const auto& s : stems_) {
        const auto bytes = ynot::encodeWavPcm24(s.audio);
        if (!dir.getChildFile(juce::File::createLegalFileName(s.label + " - " + stemsOf_) + ".wav").replaceWithData(bytes.data(), bytes.size()))
            return false;
    }
    return true;
}

juce::File AiStudioPanel::libraryDir() {
    const auto over = juce::SystemStats::getEnvironmentVariable("YNOT_AI_LIBRARY", {});
    if (over.isNotEmpty()) return juce::File(over);
    return juce::File::getSpecialLocation(juce::File::userMusicDirectory).getChildFile("Ynot AI Tracks");
}

void AiStudioPanel::saveToLibrary(const juce::String& name, const ynot::AudioBuffer& audio, const juce::String& info) {
    const auto dir = libraryDir();
    dir.createDirectory();
    const auto stamp = juce::Time::getCurrentTime().formatted("%Y-%m-%d %H-%M-%S");
    auto f = dir.getNonexistentChildFile(stamp + " " + juce::File::createLegalFileName(name.substring(0, 60)), ".wav", false);
    const auto bytes = ynot::encodeWavPcm24(audio);
    if (!f.replaceWithData(bytes.data(), bytes.size())) return;
    ynot::Json j = ynot::Json::object();
    j["name"] = name.toStdString();
    j["info"] = info.toStdString();
    ynot::Json peaks = ynot::Json::array();
    const int cols = 300, ch = std::max(1, audio.channels);
    const int64_t per = std::max<int64_t>(1, audio.frames() / cols);
    float top = 1e-6f;
    std::vector<float> p;
    for (int i = 0; i < cols; ++i) {
        float m = 0;
        for (int64_t k = i * per; k < std::min(audio.frames(), (i + 1) * per); k += 8) m = std::max(m, std::abs(audio.samples[static_cast<size_t>(k * ch)]));
        p.push_back(m);
        top = std::max(top, m);
    }
    for (float v : p) peaks.push(static_cast<double>(std::round(v / std::max(top, 0.05f) * 1000.f) / 1000.f));
    j["peaks"] = peaks;
    f.withFileExtension("json").replaceWithText(j.dump());
    if (page_ == 3) {
        loadLibrary();
        rebuildRows();
    }
}

void AiStudioPanel::loadLibrary() {
    library_.clear();
    auto files = libraryDir().findChildFiles(juce::File::findFiles, false, "*.wav");
    std::sort(files.begin(), files.end(), [](const juce::File& a, const juce::File& b) {
        return a.getLastModificationTime() > b.getLastModificationTime();
    });
    for (const auto& f : files) {
        LibItem it{f, f.getFileNameWithoutExtension(), {}, {}};
        const auto side = f.withFileExtension("json");
        if (side.existsAsFile()) {
            try {
                const auto j = ynot::Json::parse(side.loadFileAsString().toStdString());
                it.name = juce::String(j.getString("name", it.name.toStdString()));
                it.info = juce::String(j.getString("info", ""));
                if (const auto* pk = j.find("peaks"); pk && pk->isArray())
                    for (const auto& v : pk->asArray()) it.peaks.push_back(static_cast<float>(v.asNumber()));
            } catch (...) {
            }
        }
        if (it.info.isEmpty()) it.info = f.getLastModificationTime().formatted("%b %d, %I:%M %p");
        library_.push_back(std::move(it));
    }
}

std::shared_ptr<const ynot::AudioBuffer> AiStudioPanel::libraryAudio(int i) {
    if (i < 0 || i >= static_cast<int>(library_.size())) return nullptr;
    auto d = decodeAudioFile(library_[static_cast<size_t>(i)].file);
    if (!d.ok) {
        status_.setText("Can't read " + library_[static_cast<size_t>(i)].file.getFileName() + ": " + d.error, juce::dontSendNotification);
        return nullptr;
    }
    return std::make_shared<ynot::AudioBuffer>(std::move(d.audio));
}

void AiStudioPanel::useFileAsSource(const juce::File& f) {
    juce::String err;
    ynot::AudioBuffer audio;
    if (isMidiFile(f)) audio = midiFileAudio(f, err);
    else {
        auto d = decodeAudioFile(f);
        if (d.ok) audio = std::move(d.audio);
        else err = d.error;
    }
    if (audio.frames() == 0) {
        status_.setText("Can't use " + f.getFileName() + ": " + err, juce::dontSendNotification);
        return;
    }
    source_ = {f.getFileNameWithoutExtension(), std::make_shared<ynot::AudioBuffer>(std::move(audio)), -1};
    sourceBox_.setText("Source: " + source_.name, juce::dontSendNotification);
    status_.setText("Source: " + f.getFileName() + (isMidiFile(f) ? " (MIDI, played with Ynot's instruments)" : ""), juce::dontSendNotification);
}

void AiStudioPanel::chooseSource() {
    chooser_ = std::make_unique<juce::FileChooser>("Choose audio or MIDI", juce::File(), importFilePatterns() + ";*.mid;*.midi");
    juce::Component::SafePointer<AiStudioPanel> safe(this);
    chooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [safe](const juce::FileChooser& fc) {
        if (!safe) return;
        if (fc.getResult() == juce::File()) {
            safe->sourceBox_.setSelectedId(safe->source_.audio ? 0 : 1, juce::dontSendNotification);
            if (safe->source_.audio) safe->sourceBox_.setText("Source: " + safe->source_.name, juce::dontSendNotification);
            return;
        }
        safe->useFileAsSource(fc.getResult());
    });
}

void AiStudioPanel::sourceFromSelection() {
    const auto sel = selectionProvider() ? selectionProvider()() : std::pair<std::string, std::string>{};
    auto* media = session_.mediaProvider();
    if (sel.second.empty() || !media || !session_.hasProject()) {
        status_.setText("Select an audio region on the timeline first, then choose it here.", juce::dontSendNotification);
        source_ = {};
        sourceBox_.setSelectedId(1, juce::dontSendNotification);
        return;
    }
    auto a = ynot::regionAudio(session_.project(), *media, sel.first, sel.second);
    if (!a) {
        status_.setText("That region isn't audio (MIDI regions: bounce them first).", juce::dontSendNotification);
        source_ = {};
        sourceBox_.setSelectedId(1, juce::dontSendNotification);
        return;
    }
    int64_t start = -1;
    juce::String name = "Region";
    if (const auto* t = session_.project().findTrack(sel.first)) {
        name = juce::String(t->name) + " region";
        for (const auto& c : t->audioClips)
            if (c.id == sel.second) start = c.startTick;
    }
    source_ = {name, std::make_shared<ynot::AudioBuffer>(std::move(*a)), start};
}

void AiStudioPanel::analyze() {
    if (running_) return;
    if (!source_.audio) {
        status_.setText("Pick a source first.", juce::dontSendNotification);
        return;
    }
    setRunning(true, "Listening...");
    auto src = source_.audio;
    std::vector<std::pair<juce::String, float>> stemShares;
    if (!stems_.empty() && stemsOf_ == source_.name) {
        float total = 0;
        for (const auto& s : stems_) total += rmsOf(s.audio);
        for (const auto& s : stems_) stemShares.emplace_back(s.label, total > 0 ? rmsOf(s.audio) / total : 0.f);
    }
    juce::Component::SafePointer<AiStudioPanel> safe(this);
    runJob([safe, src, stemShares](const std::atomic<bool>&, std::function<void(const juce::String&)>) {
        Analysis a;
        a.done = true;
        const auto prof = ynot::analyzeReference(*src);
        const double secs = static_cast<double>(src->frames()) / src->sampleRate;
        a.bpm = prof.bpm;
        a.key = prof.key.name();
        auto add = [&](const juce::String& t, const juce::String& l) {
            a.titles.add(t);
            a.lines.add(l);
        };
        add("Tempo", juce::String(prof.bpm, 1) + " BPM, " + timeText(secs) + " long (" + juce::String(juce::roundToInt(secs * prof.bpm / 240.0)) + " bars of 4/4)");
        add("Key", juce::String(prof.key.name()));
        juce::String chords;
        for (const auto& c : prof.chords) chords << (chords.isEmpty() ? "" : "  -  ") << c;
        add("Chord progression", chords.isEmpty() ? juce::String("No clear chords (drums or a single line?)") : chords + "  (one per bar, repeating)");
        static const char* names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
        auto noteName = [](int m) { return juce::String(names[m % 12]) + juce::String(m / 12 - 1); };
        if (prof.melody.size() >= 3) {
            int lo = 127, hi = 0;
            for (const auto& n : prof.melody) {
                lo = std::min(lo, n.pitch);
                hi = std::max(hi, n.pitch);
            }
            add("Melody", juce::String(static_cast<int>(prof.melody.size())) + " notes on top, from " + noteName(lo) + " to " + noteName(hi) +
                              " (" + juce::String(hi - lo) + " semitones)");
        } else {
            add("Melody", "No clear top line found.");
        }
        const auto onsets = ynot::detectSlices(*src, ynot::kMaxSlices);
        const double perBeat = static_cast<double>(onsets.size()) / std::max(1.0, secs * prof.bpm / 60.0);
        add("Rhythm", juce::String(perBeat < 0.6 ? "Sparse, laid back" : perBeat < 1.5 ? "Steady, on the beat" : "Busy, lots of hits") +
                          " (energy " + juce::String(juce::roundToInt(prof.energy * 100)) + "%, busyness " +
                          juce::String(juce::roundToInt(prof.busyness * 100)) + "%)");
        // Song structure from the loudness of each bar.
        const int ch = std::max(1, src->channels);
        const double barSec = 240.0 / std::max(40.0, prof.bpm);
        std::vector<float> barRms;
        for (double t = 0; t + barSec * 0.5 < secs; t += barSec) {
            double s = 0;
            int64_t n = 0;
            for (auto f = static_cast<int64_t>(t * src->sampleRate); f < std::min(src->frames(), static_cast<int64_t>((t + barSec) * src->sampleRate)); f += 16, ++n)
                s += static_cast<double>(src->samples[static_cast<size_t>(f * ch)]) * src->samples[static_cast<size_t>(f * ch)];
            barRms.push_back(static_cast<float>(std::sqrt(s / static_cast<double>(std::max<int64_t>(1, n)))));
        }
        const float top = barRms.empty() ? 1.f : *std::max_element(barRms.begin(), barRms.end());
        juce::String sections, last;
        int sectionCount = 0;
        for (size_t b = 0; b < barRms.size(); b += 4) {  // 4-bar phrases
            float m = 0;
            for (size_t k = b; k < std::min(barRms.size(), b + 4); ++k) m = std::max(m, barRms[k] / std::max(1e-6f, top));
            const juce::String label = m > 0.8f ? "Chorus / hook" : m > 0.5f ? "Verse" : (b == 0 ? "Intro" : "Break");
            if (label != last) {
                sections << (sections.isEmpty() ? "" : ",  ") << timeText(static_cast<double>(b) * barSec) << " " << label;
                last = label;
                ++sectionCount;
            }
        }
        add("Song structure (by energy)", sections.isEmpty() ? juce::String("Too short to tell.") : sections);
        juce::String inst;
        if (!stemShares.empty()) {
            for (const auto& [n, s] : stemShares)
                if (s > 0.03f) inst << (inst.isEmpty() ? "" : ",  ") << n << " " << juce::String(juce::roundToInt(s * 100)) << "%";
            inst << "  (from the separated stems)";
        } else {
            inst = juce::String(prof.brightness > 0.6 ? "Bright, airy top end" : prof.brightness < 0.35 ? "Dark, warm sound" : "Balanced tone") +
                   (perBeat > 0.8 ? ", drums driving it" : ", little percussion") + (prof.chords.empty() ? "" : ", chordal instruments (keys/guitar/pads)") +
                   ".  Separate stems for the exact instrument mix.";
        }
        add("Instrumentation", inst);
        if (prof.melody.size() >= 3) {
            int lo = 127, hi = 0;
            int64_t sung = 0;
            for (const auto& n : prof.melody) {
                lo = std::min(lo, n.pitch);
                hi = std::max(hi, n.pitch);
                sung += n.lengthTick;
            }
            const double share = static_cast<double>(sung) / std::max(1.0, secs * prof.bpm / 60.0 * static_cast<double>(ynot::kTicksPerQuarter));
            add("Vocals / lead", juce::String(share > 0.3 ? "A lead voice runs through most of it" : "A lead appears in parts") + ", range " +
                                     noteName(lo) + " to " + noteName(hi) + (hi > 76 ? ", reaches high (bright delivery)" : lo < 52 ? ", sits low" : ""));
        } else {
            add("Vocals / lead", "No lead voice found (instrumental?).");
        }
        juce::ignoreUnused(sectionCount);
        juce::MessageManager::callAsync([safe, a] {
            if (!safe) return;
            safe->analysis_ = a;
            safe->setRunning(false, "Analysis done. Use it as the reference for Generate, or separate the stems.");
            safe->rebuildRows();
        });
    });
}

}  // namespace ynotapp
