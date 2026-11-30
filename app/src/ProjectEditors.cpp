#include "ProjectEditors.h"

#include "ynot/project_tools.hpp"

#include <cmath>

namespace ynotapp {

namespace {

class EditorWindow : public juce::DocumentWindow {
public:
    EditorWindow(const juce::String& name, const Theme& t, juce::Component* content, int w, int h)
        : juce::DocumentWindow(name, t.background, juce::DocumentWindow::allButtons) {
        setUsingNativeTitleBar(true);
        setContentOwned(content, true);
        setResizable(true, true);
        centreWithSize(w, h);
        setVisible(true);
    }
    void closeButtonPressed() override { delete this; }
};

const char* noteName(int pitch) {
    static const char* names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    return names[((pitch % 12) + 12) % 12];
}

// ================================================================== event list

class EventListPanel : public juce::Component, private juce::TableListBoxModel, private juce::Timer {
public:
    EventListPanel(Session& s, const Theme& t, std::string trackId, std::string clipId)
        : session_(s), theme_(t), trackId_(std::move(trackId)), clipId_(std::move(clipId)) {
        auto& h = table_.getHeader();
        h.addColumn("Position", 1, 110);
        h.addColumn("Status", 2, 80);
        h.addColumn("Num / Pitch", 3, 100);
        h.addColumn("Value / Velocity", 4, 120);
        h.addColumn("Length", 5, 110);
        table_.setModel(this);
        table_.setMultipleSelectionEnabled(true);
        table_.setColour(juce::ListBox::backgroundColourId, t.background);
        table_.setRowHeight(22);
        addAndMakeVisible(table_);
        for (auto* b : {&showNotes_, &showCC_, &showBend_}) {
            b->setClickingTogglesState(true);
            b->setToggleState(true, juce::dontSendNotification);
            b->onClick = [this] { reload(); };
            addAndMakeVisible(*b);
        }
        addCC_.onClick = [this] { add(ynot::EventKind::Control); };
        addBend_.onClick = [this] { add(ynot::EventKind::PitchBend); };
        delete_.onClick = [this] { deleteSelected(); };
        for (auto* b : {&addCC_, &addBend_, &delete_}) addAndMakeVisible(*b);
        hint_.setText("Double-click a value to type a new one. Delete removes the selected events.", juce::dontSendNotification);
        hint_.setColour(juce::Label::textColourId, t.textMuted);
        addAndMakeVisible(hint_);
        title_.setFont(juce::FontOptions(t.bodySize + 1.f, juce::Font::bold));
        title_.setColour(juce::Label::textColourId, t.text);
        addAndMakeVisible(title_);
        setWantsKeyboardFocus(true);
        reload();
        startTimerHz(5);
        setSize(620, 520);
    }

    void reload() {
        rows_.clear();
        const ynot::MidiClip* c = clip();
        juce::String name = "No MIDI region selected";
        if (c) {
            for (const auto& r : ynot::listEvents(*c)) {
                if (r.kind == ynot::EventKind::Note && !showNotes_.getToggleState()) continue;
                if (r.kind == ynot::EventKind::Control && !showCC_.getToggleState()) continue;
                if (r.kind == ynot::EventKind::PitchBend && !showBend_.getToggleState()) continue;
                rows_.push_back(r);
            }
            if (const auto* t = session_.project().findTrack(trackId_)) name = juce::String(t->name) + " - Event List";
        }
        title_.setText(name, juce::dontSendNotification);
        signature_ = sig();
        table_.updateContent();
        table_.repaint();
    }

    void resized() override {
        auto r = getLocalBounds().reduced(8);
        title_.setBounds(r.removeFromTop(24));
        auto bar = r.removeFromTop(28);
        for (auto* b : {&showNotes_, &showCC_, &showBend_}) {
            b->setBounds(bar.removeFromLeft(80).reduced(2, 0));
        }
        delete_.setBounds(bar.removeFromRight(80).reduced(2, 0));
        addBend_.setBounds(bar.removeFromRight(90).reduced(2, 0));
        addCC_.setBounds(bar.removeFromRight(80).reduced(2, 0));
        hint_.setBounds(r.removeFromBottom(20));
        r.removeFromTop(4);
        table_.setBounds(r);
    }
    void paint(juce::Graphics& g) override { g.fillAll(theme_.surface); }
    bool keyPressed(const juce::KeyPress& k) override {
        if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey) return deleteSelected(), true;
        if (k == juce::KeyPress('z', juce::ModifierKeys::commandModifier, 0)) return session_.undo(), true;
        return false;
    }

private:
    const ynot::MidiClip* clip() const {
        if (const auto* t = session_.project().findTrack(trackId_))
            for (const auto& c : t->midiClips)
                if (c.id == clipId_) return &c;
        return nullptr;
    }
    std::string sig() const {
        const auto* c = clip();
        if (!c) return {};
        std::string s;
        for (const auto& r : ynot::listEvents(*c))
            s += std::to_string(r.tick) + "," + std::to_string(r.number) + "," + std::to_string(r.value) + "," +
                 std::to_string(r.length) + ";";
        return s;
    }
    void timerCallback() override {
        if (sig() != signature_ && !editing_) reload();  // edited elsewhere (Piano Roll, recording...)
    }
    int getNumRows() override { return static_cast<int>(rows_.size()); }
    void paintRowBackground(juce::Graphics& g, int row, int, int, bool selected) override {
        g.fillAll(selected ? theme_.primary.withAlpha(0.35f) : row % 2 ? theme_.background : theme_.surface);
    }
    juce::String cellText(const ynot::EventRow& r, int col) const {
        switch (col) {
            case 1: return ynot::describeTick(session_.project(), r.tick);
            case 2: return r.kind == ynot::EventKind::Note ? "Note" : r.kind == ynot::EventKind::Control ? "Control" : "Pitch Bend";
            case 3:
                if (r.kind == ynot::EventKind::Note) return juce::String(noteName(r.number)) + juce::String(r.number / 12 - 2);
                if (r.kind == ynot::EventKind::Control) return "CC " + juce::String(r.number);
                return "-";
            case 4: return r.kind == ynot::EventKind::PitchBend ? juce::String(r.value - 8192) : juce::String(r.value);
            case 5: {
                if (r.kind != ynot::EventKind::Note) return {};
                const int64_t beat = session_.project().beatTicks(), div = std::max<int64_t>(1, beat / 4);
                return juce::String(r.length / session_.project().barTicks()) + " " +
                       juce::String(r.length % session_.project().barTicks() / beat) + " " + juce::String(r.length % beat / div) +
                       " " + juce::String(r.length % div);
            }
            default: return {};
        }
    }
    void paintCell(juce::Graphics& g, int row, int col, int w, int h, bool) override {
        if (row < 0 || row >= getNumRows()) return;
        g.setColour(theme_.text);
        g.setFont(juce::FontOptions(theme_.bodySize - 1.f));
        g.drawText(cellText(rows_[static_cast<size_t>(row)], col), 6, 0, w - 8, h, juce::Justification::centredLeft, true);
    }
    void cellDoubleClicked(int row, int col, const juce::MouseEvent&) override {
        if (row < 0 || row >= getNumRows() || col == 2) return;
        const auto r = rows_[static_cast<size_t>(row)];
        auto* w = new juce::AlertWindow("Edit event", table_.getHeader().getColumnName(col), juce::MessageBoxIconType::NoIcon);
        juce::String current = col == 1 ? ynot::describeTick(session_.project(), r.tick)
                               : col == 3 ? juce::String(r.number)
                               : col == 4 ? juce::String(r.kind == ynot::EventKind::PitchBend ? r.value - 8192 : r.value)
                                          : juce::String(r.length);
        w->addTextEditor("v", current);
        if (col == 1) w->addTextBlock("Bar Beat Division Tick, e.g. 3 2 1 1");
        if (col == 5) w->addTextBlock("Length in ticks (" + juce::String(ynot::kTicksPerQuarter) + " = one quarter note)");
        w->addButton("OK", 1, juce::KeyPress(juce::KeyPress::returnKey));
        w->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
        juce::Component::SafePointer<EventListPanel> safe(this);
        editing_ = true;
        w->enterModalState(true, juce::ModalCallbackFunction::create([safe, w, r, col](int ok) {
                               if (!safe) return;
                               safe->editing_ = false;
                               if (ok != 1) return;
                               auto e = r;
                               const auto text = w->getTextEditorContents("v").trim();
                               if (col == 1) {
                                   juce::StringArray parts;
                                   parts.addTokens(text, " .:", {});
                                   const auto& p = safe->session_.project();
                                   const int64_t beat = p.beatTicks(), div = std::max<int64_t>(1, beat / 4);
                                   const int64_t v[4] = {parts.size() > 0 ? parts[0].getLargeIntValue() : 1,
                                                         parts.size() > 1 ? parts[1].getLargeIntValue() : 1,
                                                         parts.size() > 2 ? parts[2].getLargeIntValue() : 1,
                                                         parts.size() > 3 ? parts[3].getLargeIntValue() : 1};
                                   e.tick = (std::max<int64_t>(1, v[0]) - 1) * p.barTicks() + (std::max<int64_t>(1, v[1]) - 1) * beat +
                                            (std::max<int64_t>(1, v[2]) - 1) * div + std::max<int64_t>(1, v[3]) - 1;
                               } else if (col == 3) {
                                   e.number = text.getIntValue();
                               } else if (col == 4) {
                                   e.value = text.getIntValue() + (r.kind == ynot::EventKind::PitchBend ? 8192 : 0);
                               } else if (col == 5) {
                                   e.length = std::max<int64_t>(1, text.getLargeIntValue());
                               }
                               const auto tid = safe->trackId_, cid = safe->clipId_;
                               safe->session_.edit([&](ynot::Project& p) { ynot::editEvent(p, tid, cid, e); });
                               safe->reload();
                           }),
                           true);
    }
    void deleteSelected() {
        std::vector<ynot::EventRow> sel;
        for (int i = 0; i < table_.getNumSelectedRows(); ++i) {
            const int r = table_.getSelectedRow(i);
            if (r >= 0 && r < getNumRows()) sel.push_back(rows_[static_cast<size_t>(r)]);
        }
        if (sel.empty()) return;
        session_.edit([&](ynot::Project& p) { ynot::deleteEvents(p, trackId_, clipId_, sel); });
        table_.deselectAllRows();
        reload();
    }
    void add(ynot::EventKind kind) {
        const auto* c = clip();
        if (!c) return;
        const int64_t at = std::clamp<int64_t>(session_.positionTick(), c->startTick, c->startTick + c->lengthTick - 1);
        session_.edit([&](ynot::Project& p) {
            ynot::addControlEvent(p, trackId_, clipId_, kind, at, kind == ynot::EventKind::Control ? 1 : 0,
                                  kind == ynot::EventKind::Control ? 64 : 8192);
        });
        reload();
    }

    Session& session_;
    const Theme& theme_;
    std::string trackId_, clipId_;
    juce::TableListBox table_;
    std::vector<ynot::EventRow> rows_;
    std::string signature_;
    bool editing_ = false;
    juce::Label title_, hint_;
    juce::TextButton showNotes_{"Notes"}, showCC_{"Control"}, showBend_{"Bend"}, addCC_{"+ CC"}, addBend_{"+ Bend"},
        delete_{"Delete"};
};

// ================================================================== project audio

class ProjectAudioPanel : public juce::Component, private juce::TableListBoxModel {
public:
    ProjectAudioPanel(Session& s, const Theme& t) : session_(s), theme_(t) {
        auto& h = table_.getHeader();
        h.addColumn("Recording", 1, 230);
        h.addColumn("Length", 2, 70);
        h.addColumn("Format", 3, 110);
        h.addColumn("Size", 4, 80);
        h.addColumn("Used by", 5, 220);
        table_.setModel(this);
        table_.setColour(juce::ListBox::backgroundColourId, t.background);
        table_.setRowHeight(24);
        addAndMakeVisible(table_);
        preview_.onClick = [this] { preview(); };
        stop_.onClick = [this] { session_.stopPreview(); };
        select_.onClick = [this] {
            const int r = table_.getSelectedRow();
            if (r >= 0 && r < getNumRows() && onSelectUsers) onSelectUsers(info_[static_cast<size_t>(r)].media->id);
        };
        deleteUnused_.onClick = [this] { deleteUnused(); };
        for (auto* b : {&preview_, &stop_, &select_, &deleteUnused_}) addAndMakeVisible(*b);
        summary_.setColour(juce::Label::textColourId, t.textMuted);
        addAndMakeVisible(summary_);
        reload();
        setSize(760, 480);
    }
    ~ProjectAudioPanel() override { session_.stopPreview(); }
    std::function<void(const std::string&)> onSelectUsers;

    void reload() {
        info_ = ynot::projectAudio(session_.project(), session_.packageDir().getFullPathName().toStdString());
        int64_t total = 0;
        int unused = 0;
        for (const auto& i : info_) {
            total += i.bytes;
            unused += i.unused();
        }
        summary_.setText(juce::String(static_cast<int>(info_.size())) + " recordings, " +
                             juce::String(static_cast<double>(total) / (1024.0 * 1024.0), 1) + " MB" +
                             (unused ? ", " + juce::String(unused) + " not used" : juce::String()),
                         juce::dontSendNotification);
        deleteUnused_.setEnabled(unused > 0);
        table_.updateContent();
        table_.repaint();
    }
    void resized() override {
        auto r = getLocalBounds().reduced(8);
        auto bar = r.removeFromBottom(30);
        preview_.setBounds(bar.removeFromLeft(90).reduced(2, 0));
        stop_.setBounds(bar.removeFromLeft(70).reduced(2, 0));
        select_.setBounds(bar.removeFromLeft(170).reduced(2, 0));
        deleteUnused_.setBounds(bar.removeFromRight(150).reduced(2, 0));
        summary_.setBounds(bar);
        r.removeFromBottom(6);
        table_.setBounds(r);
    }
    void paint(juce::Graphics& g) override { g.fillAll(theme_.surface); }

private:
    juce::String name(const ynot::MediaInfo& i) const {
        // The imported file's name when known (from Sample Clearance), else where it came from.
        for (const auto& c : session_.project().credits)
            if (c.mediaId == i.media->id && !c.fileName.empty()) return juce::String(c.fileName);
        return juce::String(i.media->origin.empty() ? "audio" : i.media->origin) + " " + juce::String(i.media->id.substr(0, 6));
    }
    int getNumRows() override { return static_cast<int>(info_.size()); }
    void paintRowBackground(juce::Graphics& g, int row, int, int, bool selected) override {
        g.fillAll(selected ? theme_.primary.withAlpha(0.35f) : row % 2 ? theme_.background : theme_.surface);
    }
    void paintCell(juce::Graphics& g, int row, int col, int w, int h, bool) override {
        if (row < 0 || row >= getNumRows()) return;
        const auto& i = info_[static_cast<size_t>(row)];
        juce::String text;
        switch (col) {
            case 1: text = name(i); break;
            case 2: text = juce::String(i.seconds, 1) + " s"; break;
            case 3: text = juce::String(i.media->sampleRate / 1000.0, 1) + " kHz " + (i.media->channels == 1 ? "mono" : "stereo"); break;
            case 4: text = juce::String(static_cast<double>(i.bytes) / (1024.0 * 1024.0), 1) + " MB"; break;
            case 5: {
                if (i.unused()) {
                    text = "not used";
                    break;
                }
                std::map<std::string, int> count;
                for (const auto& u : i.uses) {
                    const auto* t = session_.project().findTrack(u.trackId);
                    count[(t ? t->name : std::string("?")) + (u.what == "region" ? "" : " (" + u.what + ")")]++;
                }
                for (const auto& [k, n] : count) text << (text.isEmpty() ? "" : ", ") << juce::String(k) << (n > 1 ? " x" + juce::String(n) : "");
                break;
            }
            default: break;
        }
        g.setColour(col == 5 && i.unused() ? theme_.accent : theme_.text);
        g.setFont(juce::FontOptions(theme_.bodySize - 1.f));
        g.drawText(text, 6, 0, w - 8, h, juce::Justification::centredLeft, true);
    }
    void cellDoubleClicked(int, int, const juce::MouseEvent&) override { preview(); }
    void preview() {
        const int r = table_.getSelectedRow();
        if (r < 0 || r >= getNumRows()) return;
        if (auto* media = session_.mediaProvider())
            if (const auto* b = media->get(*info_[static_cast<size_t>(r)].media)) session_.previewAudio(*b);
    }
    void deleteUnused() {
        juce::Component::SafePointer<ProjectAudioPanel> safe(this);
        juce::AlertWindow::showOkCancelBox(
            juce::MessageBoxIconType::WarningIcon, "Delete unused recordings?",
            "Recordings that no region, sampler or freeze uses will be deleted from the song folder. This can't be undone.",
            "Delete", "Cancel", nullptr, juce::ModalCallbackFunction::create([safe](int ok) {
                if (ok != 1 || !safe) return;
                std::pair<int, int64_t> res{0, 0};
                const auto dir = safe->session_.packageDir().getFullPathName().toStdString();
                safe->session_.edit([&](ynot::Project& p) { res = ynot::deleteUnusedMedia(p, dir); });
                safe->session_.save();
                safe->reload();
                safe->summary_.setText("Deleted " + juce::String(res.first) + " unused recording(s), freed " +
                                           juce::String(static_cast<double>(res.second) / (1024.0 * 1024.0), 1) + " MB.",
                                       juce::dontSendNotification);
            }));
    }

    Session& session_;
    const Theme& theme_;
    juce::TableListBox table_;
    std::vector<ynot::MediaInfo> info_;
    juce::TextButton preview_{"Preview"}, stop_{"Stop"}, select_{"Select regions using it"}, deleteUnused_{"Delete Unused..."};
    juce::Label summary_;
};

// ================================================================== audio file editor

class AudioEditorPanel : public juce::Component {
public:
    AudioEditorPanel(Session& s, const Theme& t, std::string trackId, std::string clipId)
        : session_(s), theme_(t), trackId_(std::move(trackId)), clipId_(std::move(clipId)) {
        const std::pair<ynot::AudioEdit, juce::TextButton*> ops[] = {
            {ynot::AudioEdit::Silence, &silence_}, {ynot::AudioEdit::FadeIn, &fadeIn_}, {ynot::AudioEdit::FadeOut, &fadeOut_},
            {ynot::AudioEdit::Normalize, &normalize_}, {ynot::AudioEdit::Reverse, &reverse_}, {ynot::AudioEdit::Invert, &invert_}};
        for (const auto& [op, b] : ops) {
            const auto o = op;
            b->onClick = [this, o] { apply(o, 0); };
            addAndMakeVisible(*b);
        }
        gain_.onClick = [this] { gainDialog(); };
        play_.onClick = [this] { playSelection(); };
        stop_.onClick = [this] { session_.stopPreview(); };
        all_.onClick = [this] {
            selA_ = 0;
            selB_ = frames();
            repaint();
        };
        zoomIn_.onClick = [this] { zoom(2.0); };
        zoomOut_.onClick = [this] { zoom(0.5); };
        wider_.onClick = [this] { zoom(1.5); };
        narrower_.onClick = [this] { zoom(1.0 / 1.5); };
        taller_.onClick = [this] { setHeightZoom(vZoom_ * 1.5f); };
        shorter_.onClick = [this] { setHeightZoom(vZoom_ / 1.5f); };
        left_.onClick = [this] { scrollBy(-0.9); };
        right_.onClick = [this] { scrollBy(0.9); };
        for (auto* b : {&gain_, &play_, &stop_, &all_, &zoomIn_, &zoomOut_}) addAndMakeVisible(*b);
        for (auto* b : {&wider_, &narrower_, &taller_, &shorter_}) {
            b->setColour(juce::TextButton::buttonColourId, t.primary.withAlpha(0.35f));
            addAndMakeVisible(*b);
        }
        wider_.setTooltip("Stretch the wave out (wider)");
        narrower_.setTooltip("Squeeze the wave in (narrower)");
        taller_.setTooltip("Make the wave bigger (taller)");
        shorter_.setTooltip("Make the wave smaller (shorter)");
        addAndMakeVisible(left_);
        addAndMakeVisible(right_);
        // Colourful edit tabs.
        const juce::Colour tabCols[] = {juce::Colour(0xff6c7a89), juce::Colour(0xffe67e22), juce::Colour(0xff2ecc71), juce::Colour(0xffe74c3c),
                                        juce::Colour(0xff3498db), juce::Colour(0xff9b59b6), juce::Colour(0xff1abc9c)};
        int ci = 0;
        for (auto* b : {&silence_, &gain_, &fadeIn_, &fadeOut_, &normalize_, &reverse_, &invert_}) {
            b->setColour(juce::TextButton::buttonColourId, tabCols[ci++].withAlpha(0.8f));
            b->setColour(juce::TextButton::textColourOffId, juce::Colours::white);
        }
        info_.setColour(juce::Label::textColourId, t.textMuted);
        addAndMakeVisible(info_);
        setWantsKeyboardFocus(true);
        reload();
        setSize(980, 460);
    }
    ~AudioEditorPanel() override { session_.stopPreview(); }

    void reload() {
        audio_.reset();
        if (auto* media = session_.mediaProvider())
            if (auto a = ynot::regionAudio(session_.project(), *media, trackId_, clipId_)) audio_ = std::move(*a);
        // Peaks per 64 frames for fast drawing at any zoom.
        peaks_.clear();
        if (audio_) {
            const int ch = audio_->channels;
            for (int64_t f = 0; f < frames(); f += 64) {
                float lo = 0, hi = 0;
                for (int64_t k = f; k < std::min(frames(), f + 64); ++k)
                    for (int c = 0; c < ch; ++c) {
                        const float v = audio_->samples[static_cast<size_t>(k * ch + c)];
                        lo = std::min(lo, v);
                        hi = std::max(hi, v);
                    }
                peaks_.emplace_back(lo, hi);
            }
        }
        if (viewLen_ <= 0) viewLen_ = std::max<int64_t>(1, frames());
        updateInfo();
        repaint();
    }

    void resized() override {
        auto r = getLocalBounds().reduced(8);
        auto bar = r.removeFromTop(30);
        for (auto* b : {&play_, &stop_, &all_}) b->setBounds(bar.removeFromLeft(78).reduced(2, 0));
        bar.removeFromLeft(10);
        for (auto* b : {&silence_, &gain_, &fadeIn_, &fadeOut_, &normalize_, &reverse_, &invert_})
            b->setBounds(bar.removeFromLeft(86).reduced(2, 0));
        zoomIn_.setBounds(bar.removeFromRight(40).reduced(2, 0));
        zoomOut_.setBounds(bar.removeFromRight(40).reduced(2, 0));
        auto bar2 = r.removeFromTop(28);
        bar2.removeFromTop(2);
        for (auto* b : {&narrower_, &wider_}) b->setBounds(bar2.removeFromLeft(56).reduced(2, 0));
        bar2.removeFromLeft(8);
        for (auto* b : {&shorter_, &taller_}) b->setBounds(bar2.removeFromLeft(56).reduced(2, 0));
        info_.setBounds(r.removeFromBottom(22));
        auto w = r.reduced(0, 6);
        left_.setBounds(w.removeFromLeft(22).withSizeKeepingCentre(22, 40));
        right_.setBounds(w.removeFromRight(22).withSizeKeepingCentre(22, 40));
        wave_ = w.reduced(4, 0);
        updateArrows();
    }

    void paint(juce::Graphics& g) override {
        g.fillAll(theme_.surface);
        g.setColour(theme_.background);
        g.fillRect(wave_);
        if (!audio_) {
            g.setColour(theme_.textMuted);
            g.drawText("This region's recording isn't available.", wave_, juce::Justification::centred);
            return;
        }
        // Selection.
        if (selB_ > selA_) {
            g.setColour(theme_.primary.withAlpha(0.3f));
            const float x0 = frameToX(selA_), x1 = frameToX(selB_);
            g.fillRect(juce::Rectangle<float>(x0, static_cast<float>(wave_.getY()), std::max(1.f, x1 - x0), static_cast<float>(wave_.getHeight())));
        }
        juce::Graphics::ScopedSaveState clip(g);
        g.reduceClipRegion(wave_);
        const float mid = static_cast<float>(wave_.getCentreY()), half = (wave_.getHeight() / 2.f - 4) * vZoom_;
        g.setColour(theme_.border);
        g.drawHorizontalLine(static_cast<int>(mid), static_cast<float>(wave_.getX()), static_cast<float>(wave_.getRight()));
        g.setColour(theme_.secondary);
        const double fpp = static_cast<double>(viewLen_) / wave_.getWidth();
        if (fpp < 2.0) {  // sample level: draw the samples as a line with dots
            juce::Path p;
            const int ch = audio_->channels;
            for (int64_t f = std::max<int64_t>(0, viewStart_); f < std::min(frames(), viewStart_ + viewLen_ + 1); ++f) {
                const float v = audio_->samples[static_cast<size_t>(f * ch)];
                const float x = frameToX(f), y = mid - v * half;
                if (p.isEmpty()) p.startNewSubPath(x, y);
                else p.lineTo(x, y);
                if (fpp < 0.25) g.fillEllipse(x - 2, y - 2, 4, 4);
            }
            g.strokePath(p, juce::PathStrokeType(1.2f));
        } else {
            for (int px = 0; px < wave_.getWidth(); ++px) {
                const int64_t f0 = viewStart_ + static_cast<int64_t>(px * fpp), f1 = viewStart_ + static_cast<int64_t>((px + 1) * fpp);
                float lo = 0, hi = 0;
                if (fpp >= 64) {
                    for (int64_t b = f0 / 64; b <= f1 / 64 && b < static_cast<int64_t>(peaks_.size()); ++b) {
                        lo = std::min(lo, peaks_[static_cast<size_t>(b)].first);
                        hi = std::max(hi, peaks_[static_cast<size_t>(b)].second);
                    }
                } else {
                    for (int64_t f = f0; f <= f1 && f < frames(); ++f)
                        for (int c = 0; c < audio_->channels; ++c) {
                            const float v = audio_->samples[static_cast<size_t>(f * audio_->channels + c)];
                            lo = std::min(lo, v);
                            hi = std::max(hi, v);
                        }
                }
                g.drawVerticalLine(wave_.getX() + px, mid - hi * half, mid - lo * half + 1);
            }
        }
    }

    void mouseDown(const juce::MouseEvent& e) override {
        grabKeyboardFocus();
        if (!wave_.contains(e.getPosition())) return;
        anchor_ = xToFrame(e.position.x);
        if (e.mods.isShiftDown() && selB_ > selA_) {  // extend
            if (anchor_ < selA_) selA_ = anchor_;
            else selB_ = anchor_;
            anchor_ = anchor_ < selA_ + (selB_ - selA_) / 2 ? selB_ : selA_;
        } else {
            selA_ = selB_ = anchor_;
        }
        updateInfo();
        repaint();
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        const int64_t f = xToFrame(e.position.x);
        selA_ = std::min(anchor_, f);
        selB_ = std::max(anchor_, f);
        updateInfo();
        repaint();
    }
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override {
        if (e.mods.isCommandDown()) zoom(w.deltaY > 0 ? 1.25 : 0.8, e.position.x);
        else {
            if (e.mods.isAltDown()) return setHeightZoom(vZoom_ * (w.deltaY > 0 ? 1.15f : 1.f / 1.15f));
            viewStart_ = std::clamp<int64_t>(viewStart_ - static_cast<int64_t>((std::abs(w.deltaX) > 0 ? w.deltaX : w.deltaY) * viewLen_ * 0.3),
                                             0, std::max<int64_t>(0, frames() - viewLen_));
            updateArrows();
            repaint();
        }
    }
    bool keyPressed(const juce::KeyPress& k) override {
        const auto cmd = juce::ModifierKeys::commandModifier;
        if (k == juce::KeyPress::spaceKey) return playSelection(), true;
        if (k == juce::KeyPress('a', cmd, 0)) return all_.triggerClick(), true;
        if (k == juce::KeyPress('z', cmd, 0)) {
            session_.undo();
            reload();
            return true;
        }
        if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey) return apply(ynot::AudioEdit::Silence, 0), true;
        if (k == juce::KeyPress('=', cmd, 0)) return zoom(2.0), true;
        if (k == juce::KeyPress('-', cmd, 0)) return zoom(0.5), true;
        if (k == juce::KeyPress::leftKey) return scrollBy(-0.9), true;
        if (k == juce::KeyPress::rightKey) return scrollBy(0.9), true;
        if (k == juce::KeyPress::upKey) return setHeightZoom(vZoom_ * 1.5f), true;
        if (k == juce::KeyPress::downKey) return setHeightZoom(vZoom_ / 1.5f), true;
        return false;
    }

private:
    int64_t frames() const { return audio_ ? audio_->frames() : 0; }
    float frameToX(int64_t f) const {
        return static_cast<float>(wave_.getX() + static_cast<double>(f - viewStart_) / static_cast<double>(viewLen_) * wave_.getWidth());
    }
    int64_t xToFrame(float x) const {
        const double f = static_cast<double>(viewStart_) + (x - wave_.getX()) / wave_.getWidth() * static_cast<double>(viewLen_);
        return std::clamp<int64_t>(static_cast<int64_t>(std::llround(f)), 0, frames());
    }
    void zoom(double factor, float atX = -1) {
        if (!audio_) return;
        const float x = atX >= 0 ? atX : (selB_ > selA_ ? frameToX((selA_ + selB_) / 2) : wave_.getCentreX());
        const int64_t centre = xToFrame(x);
        viewLen_ = std::clamp<int64_t>(static_cast<int64_t>(static_cast<double>(viewLen_) / factor), 16, std::max<int64_t>(16, frames()));
        viewStart_ = std::clamp<int64_t>(centre - viewLen_ / 2, 0, std::max<int64_t>(0, frames() - viewLen_));
        updateArrows();
        repaint();
    }
    void scrollBy(double pages) {
        viewStart_ = std::clamp<int64_t>(viewStart_ + static_cast<int64_t>(pages * static_cast<double>(viewLen_)), 0,
                                         std::max<int64_t>(0, frames() - viewLen_));
        updateArrows();
        repaint();
    }
    void setHeightZoom(float z) {
        vZoom_ = std::clamp(z, 0.25f, 32.f);
        updateInfo();
        repaint();
    }
    void updateArrows() {
        left_.setEnabled(viewStart_ > 0);
        right_.setEnabled(viewStart_ + viewLen_ < frames());
    }
public:
    // Self-test hooks.
    void stretchForTesting(int dir) { (dir > 0 ? wider_ : narrower_).onClick(); }
    void heightForTesting(int dir) { (dir > 0 ? taller_ : shorter_).onClick(); }
    void pageForTesting(int dir) { (dir > 0 ? right_ : left_).onClick(); }
    int64_t viewStartForTesting() const { return viewStart_; }
    int64_t viewLenForTesting() const { return viewLen_; }
    float heightZoomForTesting() const { return vZoom_; }
    bool hasAudioForTesting() const { return audio_.has_value(); }
private:
    void updateInfo() {
        if (!audio_) return;
        const double sr = audio_->sampleRate;
        juce::String s = juce::String(frames()) + " samples (" + juce::String(static_cast<double>(frames()) / sr, 3) + " s) at " +
                         juce::String(sr / 1000.0, 1) + " kHz";
        if (selB_ > selA_)
            s << "   |   Selected: sample " << selA_ << " to " << selB_ << " (" << juce::String(static_cast<double>(selB_ - selA_) / sr, 4) << " s)";
        s << "   |   Wave size x" << juce::String(vZoom_, 1) << "   |   Drag to select, arrows to stretch / page, Cmd+wheel zooms to single samples";
        info_.setText(s, juce::dontSendNotification);
    }
    void apply(ynot::AudioEdit op, double gainDb) {
        if (!(selB_ > selA_)) {
            info_.setText("Select part of the waveform first (drag across it, or click All).", juce::dontSendNotification);
            return;
        }
        auto* media = session_.mediaProvider();
        if (!media) return;
        std::string err;
        bool ok = false;
        const auto dir = session_.packageDir().getFullPathName().toStdString();
        const auto a = selA_, b = selB_;
        session_.edit([&](ynot::Project& p) { ok = ynot::editAudioRange(p, dir, *media, trackId_, clipId_, a, b, op, gainDb, &err); });
        if (!ok) {
            info_.setText(err, juce::dontSendNotification);
            return;
        }
        reload();
        info_.setText(juce::String(ynot::audioEditName(op)) + " applied (Cmd+Z undoes it).", juce::dontSendNotification);
    }
    void gainDialog() {
        auto* w = new juce::AlertWindow("Change Gain", "Gain for the selection, in dB (e.g. -6 or 3)", juce::MessageBoxIconType::NoIcon);
        w->addTextEditor("db", "-3");
        w->addButton("Apply", 1, juce::KeyPress(juce::KeyPress::returnKey));
        w->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
        juce::Component::SafePointer<AudioEditorPanel> safe(this);
        w->enterModalState(true, juce::ModalCallbackFunction::create([safe, w](int ok) {
                               if (ok == 1 && safe)
                                   safe->apply(ynot::AudioEdit::Gain, std::clamp(w->getTextEditorContents("db").getDoubleValue(), -60.0, 24.0));
                           }),
                           true);
    }
    void playSelection() {
        if (!audio_) return;
        const int64_t a = selB_ > selA_ ? selA_ : 0, b = selB_ > selA_ ? selB_ : frames();
        ynot::AudioBuffer part;
        part.sampleRate = audio_->sampleRate;
        part.channels = audio_->channels;
        part.samples.assign(audio_->samples.begin() + static_cast<std::ptrdiff_t>(a * audio_->channels),
                            audio_->samples.begin() + static_cast<std::ptrdiff_t>(b * audio_->channels));
        session_.previewAudio(std::move(part));
    }

    Session& session_;
    const Theme& theme_;
    std::string trackId_, clipId_;
    std::optional<ynot::AudioBuffer> audio_;
    std::vector<std::pair<float, float>> peaks_;
    juce::Rectangle<int> wave_;
    int64_t viewStart_ = 0, viewLen_ = 0, selA_ = 0, selB_ = 0, anchor_ = 0;
    float vZoom_ = 1.f;
    juce::TextButton narrower_{juce::CharPointer_UTF8("\xe2\x96\xb6\xe2\x97\x80")}, wider_{juce::CharPointer_UTF8("\xe2\x97\x80\xe2\x96\xb6")},
        shorter_{juce::CharPointer_UTF8("\xe2\x96\xbc\xe2\x96\xb2")}, taller_{juce::CharPointer_UTF8("\xe2\x96\xb2\xe2\x96\xbc")};
    juce::ArrowButton left_{"Earlier", 0.5f, juce::Colour(0xffb8b8c8)}, right_{"Later", 0.0f, juce::Colour(0xffb8b8c8)};
    juce::TextButton play_{"Play"}, stop_{"Stop"}, all_{"All"}, silence_{"Silence"}, gain_{"Gain..."}, fadeIn_{"Fade In"},
        fadeOut_{"Fade Out"}, normalize_{"Normalize"}, reverse_{"Reverse"}, invert_{"Invert"}, zoomIn_{"+"}, zoomOut_{"-"};
    juce::Label info_;
};

}  // namespace

juce::Component* ProjectEditors::makeEventList(Session& s, const Theme& t, const std::string& trackId, const std::string& clipId) {
    return new EventListPanel(s, t, trackId, clipId);
}
juce::Component* ProjectEditors::makeProjectAudio(Session& s, const Theme& t) { return new ProjectAudioPanel(s, t); }
juce::Component* ProjectEditors::makeAudioEditor(Session& s, const Theme& t, const std::string& trackId, const std::string& clipId) {
    return new AudioEditorPanel(s, t, trackId, clipId);
}

std::string ProjectEditors::audioEditorArrowTest(juce::Component* c) {
    auto* e = dynamic_cast<AudioEditorPanel*>(c);
    if (!e) return "not an audio editor";
    if (!e->hasAudioForTesting()) return "region audio missing";
    const auto len0 = e->viewLenForTesting();
    e->stretchForTesting(1);
    if (!(e->viewLenForTesting() < len0)) return "stretch arrow did not widen the wave";
    const auto st0 = e->viewStartForTesting();
    e->pageForTesting(1);
    if (!(e->viewStartForTesting() > st0)) return "right arrow did not page";
    const auto st1 = e->viewStartForTesting();
    e->pageForTesting(-1);
    if (!(e->viewStartForTesting() < st1)) return "left arrow did not page back";
    const float h0 = e->heightZoomForTesting();
    e->heightForTesting(1);
    if (!(e->heightZoomForTesting() > h0)) return "height arrow did not make the wave bigger";
    e->heightForTesting(-1);
    e->stretchForTesting(-1);
    return {};
}

void ProjectEditors::showEventList(Session& s, const Theme& t, const std::string& trackId, const std::string& clipId) {
    new EditorWindow("Event List", t, makeEventList(s, t, trackId, clipId), 640, 540);
}
void ProjectEditors::showProjectAudio(Session& s, const Theme& t, std::function<void(const std::string&)> selectUsers) {
    auto* p = new ProjectAudioPanel(s, t);
    p->onSelectUsers = std::move(selectUsers);
    new EditorWindow("Project Audio", t, p, 780, 500);
}
void ProjectEditors::showAudioEditor(Session& s, const Theme& t, const std::string& trackId, const std::string& clipId) {
    new EditorWindow("Audio File Editor", t, makeAudioEditor(s, t, trackId, clipId), 1000, 480);
}

}  // namespace ynotapp
