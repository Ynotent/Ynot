#include "ArrangeView.h"

#include "PluginWindow.h"
#include "MoodLight.h"
#include "MidiFileIO.h"

#include "PluginSelector.h"

#include <cmath>

#include "AiPanel.h"
#include "AudioImporter.h"
#include "QuantizeMenus.h"
#include "ynot/markers.hpp"
#include "RoutingMenu.h"
#include "TunePanel.h"
#include "ynot/edit.hpp"
#include "ynot/drums.hpp"
#include "ynot/stretch.hpp"
#include "ynot/sampler.hpp"
#include "ynot/effects.hpp"
#include "ynot/regions.hpp"
#include "ynot/project_tools.hpp"

namespace ynotapp {

namespace {
// Transpose choices (semitones): octaves, fifths, fourths, steps.
juce::PopupMenu transposeMenu(int current, std::function<void(int)> set) {
    juce::PopupMenu m;
    for (int v : {24, 12, 7, 5, 2, 1, 0, -1, -2, -5, -7, -12, -24}) {
        juce::String label = v == 0 ? juce::String("0 (as written)") : (v > 0 ? "+" : "") + juce::String(v);
        if (std::abs(v) == 12) label << "  (octave)";
        if (std::abs(v) == 24) label << "  (2 octaves)";
        m.addItem(label, true, v == current, [set, v] { set(v); });
    }
    return m;
}
}  // namespace

namespace {
constexpr int kRulerHeight = 42;
constexpr int kCycleStrip = 13;  // top of the ruler: drag here to set the loop
constexpr int kChordRowHeight = 18;  // detected chords, above the bar numbers
constexpr int kMarkerRowHeight = 20; // marker track: markers and arrangement sections
constexpr int kStackBelowWidth = 560;
constexpr double kMinPixelsPerBeat = 8, kMaxPixelsPerBeat = 1200;
double ticksToBeats(int64_t t) { return static_cast<double>(t) / ynot::kTicksPerQuarter; }
}  // namespace

// ============================================================== track header

class ArrangeView::TrackHeader : public juce::Component {
public:
    explicit TrackHeader(ArrangeView& owner) : owner_(owner) {
        for (auto* b : {&input_, &arm_, &mute_, &solo_, &lowLat_, &freeze_}) {
            addAndMakeVisible(*b);
            b->setMouseClickGrabsKeyboardFocus(false);  // keep musical typing working after clicking R/M/S
        }
        lowLat_.setColour(juce::TextButton::buttonOnColourId, owner_.theme_.accent);
        lowLat_.setTooltip("Low Latency for this track: while you play or record it, its effects that add delay "
                           "(look-ahead limiters, pitch correction...) are skipped so you hear yourself instantly. "
                           "Exports and freezes still use every effect.");
        arm_.setColour(juce::TextButton::buttonOnColourId, owner_.theme_.record);
        auto& session = owner_.session_;
        arm_.onClick = [this, &session] {
            if (session.isRecording()) return;  // arming changes are blocked mid-take
            session.edit([id = id_](ynot::Project& p) { if (auto* t = p.findTrack(id)) t->armed = !t->armed; });
        };
        input_.onClick = [this, &session] {
            // Choose from the interface's inputs by name (mono channels, then stereo pairs).
            juce::PopupMenu m;
            const auto current = session.inputFor(id_);
            for (const auto& c : session.inputChoices())
                m.addItem(c.label, !session.isRecording(), c.channels == current,
                          [&session, id = id_, ch = c.channels] { session.setInput(id, ch); });
            m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(input_));
        };
        mute_.onClick = [this, &session] {
            if (auto* t = session.project().findTrack(id_)) session.setTrackMute(id_, !t->mute);
        };
        solo_.onClick = [this, &session] {
            if (auto* t = session.project().findTrack(id_)) session.setTrackSolo(id_, !t->solo);
        };
        lowLat_.onClick = [this, &session] {
            session.edit([id = id_](ynot::Project& p) { if (auto* t = p.findTrack(id)) t->lowLatency = !t->lowLatency; });
        };
        freeze_.onClick = [this, &session] {
            const auto* t = session.project().findTrack(id_);
            if (!t) return;
            try {
                if (t->frozen) session.unfreeze(id_);
                else session.freeze(id_);
            } catch (const std::exception& e) {
                juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Can't freeze", e.what());
            }
        };
    }

    void update(const ynot::Track& t, bool stacked) {
        id_ = t.id;
        track_ = t;
        stacked_ = stacked;
        const bool audio = t.kind == ynot::TrackKind::Audio;
        const bool bus = t.kind == ynot::TrackKind::Bus;
        arm_.setVisible(!bus);   // audio: records input; instrument: plays live MIDI and records it
        input_.setVisible(audio);
        arm_.setToggleState(t.armed, juce::dontSendNotification);
        input_.setButtonText(owner_.session_.inputLabel(t.id));
        mute_.setToggleState(t.mute, juce::dontSendNotification);
        solo_.setToggleState(t.solo, juce::dontSendNotification);
        lowLat_.setVisible(!bus);
        lowLat_.setToggleState(t.lowLatency, juce::dontSendNotification);
        freeze_.setButtonText(t.frozen ? "Unfreeze" : "Freeze");
        bool canFreeze = true;
        auto check = [&](const ynot::PluginInstance& p) { canFreeze &= p.bypassed || owner_.host_.isAvailable(p); };
        if (t.instrument) check(*t.instrument);
        for (auto& p : t.inserts) check(p);
        freeze_.setEnabled(t.frozen || canFreeze);
        canFreeze_ = canFreeze;
        freeze_.setVisible(!stacked && !bus);  // phones: Freeze lives in the track menu (tap the name)
        resized();
        repaint();
    }

    void paint(juce::Graphics& g) override {
        auto& th = owner_.theme_;
        auto r = getLocalBounds().reduced(4, 2);
        const bool recordingHere = track_.armed && owner_.session_.isRecording();
        g.setColour(th.surfaceRaised);
        g.fillRoundedRectangle(r.toFloat(), 6.f);
        if (recordingHere) {  // this track is capturing right now
            g.setColour(th.record.withAlpha(0.22f));
            g.fillRoundedRectangle(r.toFloat(), 6.f);
        }
        if (owner_.focusedTrackId() == id_) {  // the track shown in the inspector
            g.setColour(th.text.withAlpha(0.08f));
            g.fillRoundedRectangle(r.toFloat(), 6.f);
        }
        if (owner_.isTrackSelected(id_)) {  // part of the track selection
            g.setColour(th.primary.withAlpha(0.16f));
            g.fillRoundedRectangle(r.toFloat(), 6.f);
            g.setColour(th.primary.withAlpha(0.7f));
            g.drawRoundedRectangle(r.toFloat().reduced(0.5f), 6.f, 1.f);
        }
        if (track_.armed) {   // armed: red outline so it's obvious which tracks will record
            g.setColour(th.record);
            g.drawRoundedRectangle(r.toFloat().reduced(1.f), 6.f, recordingHere ? 2.5f : 1.5f);
        }
        g.setColour(Theme::hex(track_.color));
        g.fillRoundedRectangle(r.removeFromLeft(6).toFloat(), 3.f);
        r.removeFromLeft(10);
        auto text = stacked_ ? r.removeFromLeft(r.getWidth() - controlsWidth()) : r.removeFromTop(r.getHeight() / 2);
        g.setColour(th.text);
        g.setFont(juce::FontOptions(th.bodySize + 1.f, juce::Font::bold));
        juce::String title = track_.name;
        if (track_.frozen) title << "  (frozen)";
        if (track_.kind == ynot::TrackKind::Bus) title << "  (bus)";
        title << "  \xe2\x96\xbe";  // ▾: click/tap for the track menu (instrument, effects...)
        const auto titleArea = stacked_ ? text : text.withTrimmedTop(4);
        g.drawText(title, titleArea, juce::Justification::centredLeft, true);
        {   // The name and its arrow open the track menu; elsewhere a click only selects.
            const juce::Font tf(juce::FontOptions(th.bodySize + 1.f, juce::Font::bold));
            const int w = static_cast<int>(juce::GlyphArrangement::getStringWidth(tf, title)) + 8;
            menuArea_ = titleArea.withWidth(std::min(w, titleArea.getWidth()));
        }
        // Plugin chain after the name, e.g. "Ynot Synth > Gain > ProVerb (off)".
        juce::String chain;
        auto add = [&](const ynot::PluginInstance& pl) {
            if (chain.isNotEmpty()) chain << " > ";
            chain << juce::String(pl.name) << (pl.bypassed ? " (off)" : "");
        };
        if (track_.instrument) add(*track_.instrument);
        for (auto& pl : track_.inserts) add(pl);
        {
            const juce::Font titleFont(juce::FontOptions(th.bodySize + 1.f, juce::Font::bold));
            const int used = static_cast<int>(juce::GlyphArrangement::getStringWidth(titleFont, title)) + 12;
            auto rest = titleArea.withTrimmedLeft(used);
            // Routing on the right of the name line: where it goes and its sends (click it for
            // the Sends / Output menu).
            const juce::String dot(juce::CharPointer_UTF8(" \xc2\xb7 "));
            juce::String out(juce::CharPointer_UTF8("\xe2\x86\x92 "));
            out << (track_.outputBusId.empty() ? juce::String("Stereo Out") : outputName(owner_.session_, track_));
            for (const auto& snd : track_.sends)
                if (const auto* b = owner_.session_.project().findTrack(snd.busId))
                    out << dot << juce::String(b->name) << " " << juce::String(snd.levelDb, 0);
            if (track_.sends.empty()) out << dot << "+ send";
            const juce::Font small(juce::FontOptions(th.bodySize - 2.f));
            const int want = static_cast<int>(juce::GlyphArrangement::getStringWidth(small, out)) + 8;
            routingArea_ = rest.removeFromRight(std::min(want, std::max(0, rest.getWidth() - 40) * 3 / 5));
            if (routingArea_.getWidth() > 30) {
                g.setColour(th.secondary);
                g.setFont(small);
                g.drawText(out, routingArea_, juce::Justification::centredRight, true);
            } else {
                routingArea_ = {};
            }
            if (chain.isNotEmpty()) {
                g.setColour(th.textMuted);
                g.setFont(juce::FontOptions(th.bodySize - 1.f));
                g.drawText(chain, rest, juce::Justification::centredLeft, true);
            }
        }
        if (recordingHere) {
            g.setColour(th.record);
            g.setFont(juce::FontOptions(th.bodySize, juce::Font::bold));
            g.drawText(juce::CharPointer_UTF8("\xe2\x97\x8f REC"), text.withTrimmedTop(stacked_ ? 0 : 4),
                       juce::Justification::centredRight, false);
        }
    }

    // Click the track name: instrument, effects, freeze, rename, delete. Any click also makes
    // it the track shown in the inspector.
    // Cmd-click adds/removes the track, Shift-click selects a range; drag up or down to move
    // the selected tracks.
    // The bottom edge: drag up or down to make this track (and its waveform) smaller or bigger;
    // Option/Alt-drag sizes every track.
    bool onResizeEdge(juce::Point<int> p) const { return !stacked_ && p.y >= getHeight() - 6; }
    void mouseMove(const juce::MouseEvent& e) override {
        setMouseCursor(onResizeEdge(e.getPosition()) ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
    }
    void mouseDown(const juce::MouseEvent& e) override {
        resizing_ = onResizeEdge(e.getPosition()) && !e.mods.isPopupMenu();
        if (resizing_) {
            resizeStart_ = owner_.trackHeight(id_);
            return;
        }
        const bool toggle = e.mods.isCommandDown() && !e.mods.isPopupMenu();
        const bool range = e.mods.isShiftDown() && !e.mods.isPopupMenu();
        modClick_ = toggle || range;
        reordering_ = false;
        owner_.selectTrackClick(id_, toggle, range);
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        if (resizing_) {
            const int h = resizeStart_ + e.getDistanceFromDragStartY();
            if (e.mods.isAltDown()) owner_.setAllTrackHeights(h);
            else owner_.setTrackHeight(id_, h);
            return;
        }
        if (modClick_ || std::abs(e.getDistanceFromDragStartY()) < 8) return;
        reordering_ = true;
        owner_.trackDropY_ = e.getEventRelativeTo(getParentComponent()).position.y;
        if (auto* p = getParentComponent()) p->repaint();
    }
    void mouseUp(const juce::MouseEvent& e) override {
        if (resizing_) {
            resizing_ = false;
            return;
        }
        if (reordering_) {
            reordering_ = false;
            owner_.finishTrackDrag();
            return;
        }
        if (e.mouseWasDraggedSinceMouseDown() || modClick_) return;
        if (routingArea_.contains(e.getPosition())) {  // the routing text: just sends and output
            juce::PopupMenu m;
            if (const auto* t = owner_.session_.project().findTrack(id_)) addRoutingItems(m, owner_.session_, *t);
            m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this));
            return;
        }
        owner_.setSelectedTracks({id_});  // a plain click ends a multi-track selection
        // The track menu opens from the name (with its arrow) or a right-click; clicking
        // anywhere else on the track only selects it.
        if (e.mods.isPopupMenu()) {
            owner_.showTrackMenu(id_, this);
        } else if (menuArea_.contains(e.getPosition()) && e.getNumberOfClicks() == 1) {
            // Wait a moment: a second click renames instead.
            const int token = ++clickToken_;
            juce::Component::SafePointer<TrackHeader> safe(this);
            juce::Timer::callAfterDelay(juce::MouseEvent::getDoubleClickTimeout() + 20, [safe, token] {
                if (safe && safe->clickToken_ == token) safe->owner_.showTrackMenu(safe->id_, safe.getComponent());
            });
        }
    }
    // Double-click the track to rename it, typed right on the track.
    void mouseDoubleClick(const juce::MouseEvent& e) override {
        if (e.mods.isPopupMenu()) return;
        ++clickToken_;  // cancel the pending menu
        auto* ed = new juce::TextEditor();
        ed->setText(track_.name, false);
        ed->setFont(juce::FontOptions(owner_.theme_.bodySize + 1.f, juce::Font::bold));
        ed->setBounds(menuArea_.isEmpty() ? getLocalBounds().reduced(16, 6).withHeight(26) : menuArea_.withWidth(std::max(160, menuArea_.getWidth())).expanded(0, 2));
        addAndMakeVisible(ed);
        ed->selectAll();
        ed->grabKeyboardFocus();
        juce::Component::SafePointer<TrackHeader> safe(this);
        auto finish = [safe, ed](bool commit) {
            if (!safe || !ed->isVisible()) return;
            ed->setVisible(false);
            const auto name = ed->getText().trim().toStdString();
            const auto id = safe->id_;
            if (commit && !name.empty())
                safe->owner_.session_.edit([&](ynot::Project& p) { ynot::renameTrack(p, id, name); });
            juce::MessageManager::callAsync([safe, ed] {
                if (safe) safe->removeChildComponent(ed);
                delete ed;
            });
        };
        ed->onReturnKey = [finish] { finish(true); };
        ed->onFocusLost = [finish] { finish(true); };
        ed->onEscapeKey = [finish] { finish(false); };
    }
    void triggerFreeze() { freeze_.triggerClick(); }
    bool canFreeze() const { return canFreeze_; }

    void resized() override {
        auto r = getLocalBounds().reduced(8, 5);
        // Controls under the name, a fixed size however tall the track is.
        if (!stacked_) r = r.removeFromBottom(std::min(r.getHeight() / 2 + 4, kControlRowH));
        const int unit = r.getHeight();
        if (freeze_.isVisible()) freeze_.setBounds(r.removeFromRight(unit * 2));
        for (auto* b : {&lowLat_, &solo_, &mute_, &arm_}) {
            if (!b->isVisible()) continue;
            r.removeFromRight(4);
            b->setBounds(r.removeFromRight(unit));
        }
        if (input_.isVisible()) {
            r.removeFromRight(4);
            input_.setBounds(r.removeFromRight(unit * 3 / 2));
        }
    }

private:
    static constexpr int kControlRowH = 34;
    int controlsWidth() const {
        const int unit = stacked_ ? getHeight() - 10 : std::min((getHeight() - 10) / 2 + 4, kControlRowH);
        int w = (freeze_.isVisible() ? unit * 4 : unit * 2) + 16;
        if (arm_.isVisible()) w += unit + 4;
        if (lowLat_.isVisible()) w += unit + 4;
        if (input_.isVisible()) w += unit * 3 / 2 + 4;
        return w;
    }

    ArrangeView& owner_;
    std::string id_;
    ynot::Track track_;
    bool stacked_ = false;
    bool canFreeze_ = true;
    juce::TextButton input_{"In 1"}, arm_{"R"}, mute_{"M"}, solo_{"S"}, lowLat_{"L"}, freeze_{"Freeze"};
    bool modClick_ = false, reordering_ = false;
    juce::Rectangle<int> routingArea_, menuArea_;
    int clickToken_ = 0;
    bool resizing_ = false;
    int resizeStart_ = 0;
};

// ============================================================== ruler

class ArrangeView::Ruler : public juce::Component {
public:
    explicit Ruler(ArrangeView& o) : owner_(o) {}

    void paint(juce::Graphics& g) override {
        auto& th = owner_.theme_;
        g.fillAll(th.surface);
        const auto& p = owner_.session_.project();
        auto& session = owner_.session_;
        int rh = getHeight();  // height of the ruler proper (under the chord row)
        if (const int mr = markerRow(); mr > 0) {
            paintMarkers(g, mr);
            g.setOrigin(0, mr);
            rh -= mr;
        }
        // Detected chords (Ynot AI), in a row of their own along the top.
        if (const auto& chords = session.shownChords(); !chords.empty()) {
            g.setFont(juce::FontOptions(th.bodySize - 1.f, juce::Font::bold));
            for (const auto& c : chords) {
                if (c.name == "N") continue;
                const float x0 = static_cast<float>(owner_.tickToX(c.tick));
                const float x1 = static_cast<float>(owner_.tickToX(c.tick + c.lengthTick));
                if (x1 < owner_.laneX0() || x0 > static_cast<float>(getWidth())) continue;
                const float l = std::max(x0, static_cast<float>(owner_.laneX0()));
                const juce::Rectangle<float> box(l + 1.f, 2.f, x1 - l - 2.f, static_cast<float>(kChordRowHeight - 4));
                g.setColour(th.primary.withAlpha(0.25f));
                g.fillRoundedRectangle(box, 3.f);
                g.setColour(th.text);
                g.drawText(juce::String(c.name), box.reduced(4.f, 0.f), juce::Justification::centredLeft, true);
            }
            g.setColour(th.textMuted);
            g.setFont(juce::FontOptions(th.bodySize - 2.f));
            g.drawText("Chords", owner_.laneX0() - 54, 2, 50, kChordRowHeight - 4, juce::Justification::right);
            g.setOrigin(0, kChordRowHeight);
            rh -= kChordRowHeight;
        }
        // Cycle strip along the top: the loop range, drawn like a pro DAW's cycle area.
        {
            g.setColour(th.background.withAlpha(0.6f));
            g.fillRect(juce::Rectangle<float>(static_cast<float>(owner_.laneX0()), 0.f,
                                              static_cast<float>(getWidth() - owner_.laneX0()), static_cast<float>(kCycleStrip)));
            if (p.loop.valid()) {
                const float x0 = std::max(static_cast<float>(owner_.tickToX(p.loop.startTick)), static_cast<float>(owner_.laneX0()));
                const float x1 = static_cast<float>(owner_.tickToX(p.loop.endTick));
                if (x1 > x0) {
                    const bool on = session.loopEnabled();
                    const auto box = juce::Rectangle<float>(x0, 1.f, x1 - x0, static_cast<float>(kCycleStrip - 2));
                    g.setColour(on ? th.accent.withAlpha(0.85f) : th.textMuted.withAlpha(0.3f));
                    g.fillRoundedRectangle(box, 3.f);
                    g.setColour(on ? th.accent.brighter(0.3f) : th.textMuted);
                    g.drawRoundedRectangle(box, 3.f, 1.f);
                }
            } else {
                g.setColour(th.textMuted.withAlpha(0.6f));
                g.setFont(juce::FontOptions(th.bodySize - 3.f));
                g.drawText("drag here to loop", owner_.laneX0() + 6, 0, 140, kCycleStrip, juce::Justification::centredLeft);
            }
            g.setOrigin(0, kCycleStrip);
            rh -= kCycleStrip;
        }
        // Punch range: red band along the bottom of the ruler, only while punch is on (or being set).
        if (session.punchEnabled() || punchDrag_) {
            const float x0 = static_cast<float>(owner_.tickToX(session.punchIn()));
            const float x1 = static_cast<float>(owner_.tickToX(session.punchOut()));
            if (x1 > owner_.laneX0()) {
                const float l = std::max(x0, static_cast<float>(owner_.laneX0()));
                g.setColour(th.record.withAlpha(0.85f));
                g.fillRect(juce::Rectangle<float>(l, static_cast<float>(rh - 7), x1 - l, 7.f));
            }
        }
        const int beatsPerBar = std::max(1, p.timeSigNumerator);
        const int64_t beatTicks = p.beatTicks();
        const double beatPx = owner_.pixelsPerBeat_ * static_cast<double>(beatTicks) / ynot::kTicksPerQuarter;
        const int barStep = beatPx * beatsPerBar < 40 ? 4 : 1;  // thin out labels when zoomed out
        const int64_t firstBeat = std::max<int64_t>(0, owner_.xToTick(owner_.laneX0()) / beatTicks);
        const int64_t lastBeat = owner_.xToTick(getWidth()) / beatTicks + 1;
        g.setFont(juce::FontOptions(th.bodySize - 1.f));
        for (int64_t b = firstBeat; b <= lastBeat; ++b) {
            const float x = static_cast<float>(owner_.tickToX(b * beatTicks));
            if (x < owner_.laneX0()) continue;
            const bool bar = b % beatsPerBar == 0;
            if (!bar && beatPx < 10) continue;
            g.setColour(bar ? th.textMuted : th.border);
            g.drawVerticalLine(static_cast<int>(x), bar ? 4.f : 16.f, static_cast<float>(rh - 8));
            if (bar && (b / beatsPerBar) % barStep == 0)
                g.drawText(juce::String(b / beatsPerBar + 1), static_cast<int>(x) + 4, 2, 40, 14,
                           juce::Justification::left);
        }
        // Tempo changes: a marker with the new tempo.
        g.setFont(juce::FontOptions(th.bodySize - 2.f));
        for (const auto& c : p.tempoChanges) {
            const float x = static_cast<float>(owner_.tickToX(c.tick));
            if (x < owner_.laneX0() || x > static_cast<float>(getWidth())) continue;
            g.setColour(th.secondary);
            g.fillRect(juce::Rectangle<float>(x - 1.f, 14.f, 2.f, 9.f));
            g.drawText(bpmText(c.bpm), static_cast<int>(x) + 3, 13, 48, 11,
                       juce::Justification::left);
        }
        g.setFont(juce::FontOptions(th.bodySize - 1.f));
        // Time signature at the left edge.
        g.setColour(th.textMuted);
        g.drawText(juce::String(p.timeSigNumerator) + "/" + juce::String(p.timeSigDenominator),
                   owner_.laneX0() - 44, 2, 40, 14, juce::Justification::right);
        const float px = static_cast<float>(owner_.tickToX(session.positionTick()));
        if (px >= owner_.laneX0()) {
            g.setColour(th.accent);
            juce::Path tri;
            tri.addTriangle(px - 6, 0, px + 6, 0, px, 10);
            g.fillPath(tri);
        }
    }

    // Cycle strip (top): drag to draw the loop (it turns on), drag inside it to move it, drag
    // its edges to resize, click it to turn the loop on or off. Below: click/drag moves the
    // playhead; Shift+drag sets the punch range; Option/Alt+drag also draws the loop.
    int cycleBottom() const { return markerRow() + kCycleStrip + (owner_.session_.shownChords().empty() ? 0 : kChordRowHeight); }
    int markerRow() const { return owner_.markerRowHeight(); }
    enum class CycleDrag { None, New, Move, Start, End };
    void mouseMove(const juce::MouseEvent& e) override {
        auto cursor = juce::MouseCursor::NormalCursor;
        if (e.y < cycleBottom() && e.x >= owner_.laneX0()) {
            const auto zone = cycleZone(e.x);
            cursor = zone == CycleDrag::Start || zone == CycleDrag::End ? juce::MouseCursor::LeftRightResizeCursor
                     : zone == CycleDrag::Move                         ? juce::MouseCursor::DraggingHandCursor
                                                                        : juce::MouseCursor::CrosshairCursor;
        }
        setMouseCursor(cursor);
    }
    CycleDrag cycleZone(int x) const {
        const auto& loop = owner_.session_.project().loop;
        if (!loop.valid()) return CycleDrag::New;
        const float x0 = static_cast<float>(owner_.tickToX(loop.startTick)), x1 = static_cast<float>(owner_.tickToX(loop.endTick));
        const float fx = static_cast<float>(x);
        if (std::abs(fx - x0) <= 6.f) return CycleDrag::Start;
        if (std::abs(fx - x1) <= 6.f) return CycleDrag::End;
        if (fx > x0 && fx < x1) return CycleDrag::Move;
        return CycleDrag::New;
    }
    // ---- marker track
    static juce::Colour sectionColour(const std::string& name) {
        static const juce::uint32 palette[] = {0xff5b8def, 0xffe0607e, 0xff3fbf8f, 0xffe7a23b, 0xff9b6bea, 0xff3fb7c9, 0xffd46cc0, 0xff8fbf3f};
        size_t h = 0;
        for (char c : name) {
            if (c == ' ' || (c >= '0' && c <= '9')) continue;  // "Chorus 2" matches "Chorus"
            h = h * 31 + static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(c)));
        }
        return juce::Colour(palette[h % 8]);
    }
    void paintMarkers(juce::Graphics& g, int h) {
        auto& th = owner_.theme_;
        const auto& p = owner_.session_.project();
        g.setColour(th.background.withAlpha(0.8f));
        g.fillRect(juce::Rectangle<int>(owner_.laneX0(), 0, getWidth() - owner_.laneX0(), h));
        g.setColour(th.textMuted);
        g.setFont(juce::FontOptions(th.bodySize - 2.f));
        g.drawText("Markers", owner_.laneX0() - 58, 0, 54, h, juce::Justification::right);
        g.saveState();
        g.reduceClipRegion(owner_.laneX0(), 0, getWidth() - owner_.laneX0(), h);
        for (const auto& m : p.markers) {
            const bool dragged = markerDrag_ && m.id == dragMarker_;
            const int64_t at = dragged && markerMoved_ ? markerDropTick_ : m.tick;
            const float x0 = static_cast<float>(owner_.tickToX(at));
            if (ynot::isSection(m)) {
                const float x1 = static_cast<float>(owner_.tickToX(at + m.lengthTick));
                auto box = juce::Rectangle<float>(x0 + 1.f, 2.f, std::max(4.f, x1 - x0 - 2.f), static_cast<float>(h - 4));
                const auto c = sectionColour(m.name);
                g.setColour(c.withAlpha(dragged ? 0.5f : 0.8f));
                g.fillRoundedRectangle(box, 3.f);
                if (dragged && markerMoved_) {
                    g.setColour(th.text);
                    g.drawRoundedRectangle(box, 3.f, 1.5f);
                }
                g.setColour(juce::Colours::white);
                g.setFont(juce::FontOptions(th.bodySize - 1.f, juce::Font::bold));
                juce::String label(m.name);
                if (dragged && markerMoved_ && juce::ModifierKeys::currentModifiers.isAltDown()) label = "+ Copy " + label;
                g.drawText(label, box.reduced(5.f, 0.f), juce::Justification::centredLeft, true);
            } else {
                g.setColour(th.accent);
                g.fillRect(juce::Rectangle<float>(x0, 2.f, 2.f, static_cast<float>(h - 4)));
                g.setFont(juce::FontOptions(th.bodySize - 1.f));
                g.drawText(juce::String(m.name), static_cast<int>(x0) + 5, 0, 160, h, juce::Justification::centredLeft);
            }
        }
        g.restoreState();
    }
    const ynot::Marker* markerHit(int x) const {
        const auto& p = owner_.session_.project();
        const ynot::Marker* hit = nullptr;
        for (const auto& m : p.markers) {
            const float x0 = static_cast<float>(owner_.tickToX(m.tick));
            if (ynot::isSection(m)) {
                const float x1 = static_cast<float>(owner_.tickToX(m.tick + m.lengthTick));
                if (x >= x0 && x < x1) hit = &m;
            } else if (std::abs(static_cast<float>(x) - x0) <= 6.f || (x >= x0 && x < x0 + 90.f && !hit)) {
                hit = &m;
            }
        }
        return hit;
    }
    void markerMenu(const ynot::Marker& m) {
        auto& o = owner_;
        juce::PopupMenu menu;
        const std::string id = m.id;
        menu.addItem("Go here", [&o, t = m.tick] { o.session_.seekToTick(t); });
        menu.addItem("Rename...", [&o, id] { o.renameMarkerDialog(id); });
        if (ynot::isSection(m)) {
            menu.addSeparator();
            menu.addItem("Duplicate section (copy right after it)", [&o, id] {
                o.session_.edit([&](ynot::Project& p) { ynot::duplicateSection(p, id); });
            });
            menu.addItem("Copy section to the end of the song", [&o, id] {
                o.session_.edit([&](ynot::Project& p) {
                    int64_t end = 0;
                    for (const auto& x : p.markers)
                        if (ynot::isSection(x)) end = std::max(end, x.tick + x.lengthTick);
                    ynot::copySection(p, id, end);
                });
            });
            menu.addItem("Move earlier (before the previous section)", [&o, id] {
                o.session_.edit([&](ynot::Project& p) {
                    const auto* me = ynot::findMarker(p, id);
                    const ynot::Marker* prev = nullptr;
                    for (const auto& x : p.markers)
                        if (ynot::isSection(x) && x.tick < me->tick) prev = &x;
                    if (prev) ynot::moveSection(p, id, prev->tick);
                });
            });
            menu.addItem("Move later (after the next section)", [&o, id] {
                o.session_.edit([&](ynot::Project& p) {
                    const auto* me = ynot::findMarker(p, id);
                    for (const auto& x : p.markers)
                        if (ynot::isSection(x) && x.tick > me->tick) {
                            ynot::moveSection(p, id, x.tick + x.lengthTick);
                            break;
                        }
                });
            });
            menu.addItem("Loop this section", [&o, t = m.tick, l = m.lengthTick] {
                o.session_.setLoopRange(t, t + l);
                o.session_.setLoopEnabled(true);
                if (o.onLoopChanged) o.onLoopChanged();
                o.repaint();
            });
            menu.addItem("Select its regions", [&o, t = m.tick, l = m.lengthTick] {
                std::vector<std::string> ids;
                for (const auto& tr : o.session_.project().tracks) ids.push_back(tr.id);
                o.setSelection(ynot::clipsInRange(o.session_.project(), ids, t, t + l));
                o.repaint();
            });
            juce::PopupMenu len;
            for (int bars : {1, 2, 4, 8, 12, 16, 24, 32})
                len.addItem(juce::String(bars) + (bars == 1 ? " bar" : " bars"), true,
                            m.lengthTick == bars * o.session_.project().barTicks(), [&o, id, bars] {
                                o.session_.edit([&](ynot::Project& p) { ynot::setMarkerLength(p, id, bars * p.barTicks()); });
                            });
            menu.addSubMenu("Length", len);
            menu.addSeparator();
            menu.addItem("Delete section and its music", [&o, id] {
                o.session_.edit([&](ynot::Project& p) { ynot::deleteSection(p, id); });
            });
            menu.addItem("Remove section marker only (keep the music)", [&o, id] {
                o.session_.edit([&](ynot::Project& p) { ynot::removeMarker(p, id); });
            });
        } else {
            menu.addSeparator();
            menu.addItem("Delete marker", [&o, id] { o.session_.edit([&](ynot::Project& p) { ynot::removeMarker(p, id); }); });
        }
        menu.showMenuAsync({});
    }
    void emptyMarkerMenu(int64_t tick) {
        auto& o = owner_;
        juce::PopupMenu menu;
        menu.addItem("Add marker here", [&o, tick] {
            std::string id;
            o.session_.edit([&](ynot::Project& p) { id = ynot::addMarker(p, tick); });
            o.renameMarkerDialog(id);
        });
        menu.addSubMenu("Add section here", o.addSectionMenu(tick));
        menu.addItem("Add sections for the whole song (every 8 bars)", [&o] {
            o.session_.edit([&](ynot::Project& p) { ynot::autoSections(p, 8); });
        });
        menu.showMenuAsync({});
    }
    void mouseDoubleClick(const juce::MouseEvent& e) override {
        if (e.y >= markerRow() || e.x < owner_.laneX0()) return;
        if (const auto* m = markerHit(e.x)) {
            owner_.renameMarkerDialog(m->id);
        } else {
            const int64_t tick = snapped(e.x);
            std::string id;
            owner_.session_.edit([&](ynot::Project& p) { id = ynot::addMarker(p, tick); });
            owner_.renameMarkerDialog(id);
        }
    }
    bool markerDrag_ = false, markerMoved_ = false;
    std::string dragMarker_;
    int64_t markerDropTick_ = 0, markerGrab_ = 0;

    void mouseDown(const juce::MouseEvent& e) override {
        cycle_ = CycleDrag::None;
        cycleMoved_ = false;
        markerDrag_ = markerMoved_ = false;
        if (owner_.session_.isRecording()) return;
        if (e.y < markerRow() && e.x >= owner_.laneX0()) {  // the marker track
            const auto* m = markerHit(e.x);
            if (e.mods.isPopupMenu()) {
                if (m) markerMenu(*m);
                else emptyMarkerMenu(snapped(e.x));
                return;
            }
            if (m) {
                markerDrag_ = true;
                dragMarker_ = m->id;
                markerGrab_ = owner_.xToTick(e.x) - m->tick;
                markerDropTick_ = m->tick;
            }
            return;
        }
        if (e.y < cycleBottom() && e.x >= owner_.laneX0() && !e.mods.isPopupMenu()) {
            cycle_ = cycleZone(e.x);
            punchAnchor_ = snapped(e.x);
            const auto& loop = owner_.session_.project().loop;
            loopStart_ = loop.startTick;
            loopEnd_ = loop.endTick;
            return;
        }
        loopDrag_ = e.mods.isAltDown();
        punchDrag_ = !loopDrag_ && e.mods.isShiftDown();
        if (punchDrag_ || loopDrag_) punchAnchor_ = snapped(e.x);
        else seek(e);
    }
    void mouseUp(const juce::MouseEvent& e) override {
        if (markerDrag_) {
            markerDrag_ = false;
            const auto* m = ynot::findMarker(owner_.session_.project(), dragMarker_);
            if (m && !markerMoved_) {
                owner_.session_.seekToTick(m->tick);  // click a marker: go there
            } else if (m && markerMoved_) {
                const std::string id = dragMarker_;
                const int64_t to = markerDropTick_;
                if (ynot::isSection(*m)) {
                    // Like a pro DAW's arrangement track: drag moves the section with its music;
                    // hold Option when you let go to copy it instead.
                    const bool copy = e.mods.isAltDown();
                    owner_.session_.edit([&](ynot::Project& p) {
                        if (copy) ynot::copySection(p, id, to);
                        else ynot::moveSection(p, id, to);
                    });
                } else {
                    owner_.session_.edit([&](ynot::Project& p) { ynot::moveMarker(p, id, to); });
                }
            }
            markerMoved_ = false;
            owner_.repaint();
            return;
        }
        if (cycle_ != CycleDrag::None && !cycleMoved_ && cycle_ != CycleDrag::New) {
            owner_.session_.setLoopEnabled(!owner_.session_.loopEnabled());  // click the cycle: on/off
            if (owner_.onLoopChanged) owner_.onLoopChanged();
        }
        cycle_ = CycleDrag::None;
        owner_.repaint();
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        if (markerDrag_) {
            if (!markerMoved_ && std::abs(e.getDistanceFromDragStartX()) < 4) return;
            markerMoved_ = true;
            const auto& p = owner_.session_.project();
            // Sections land on bar lines (and snap to other sections' edges); markers on the grid.
            const auto* m = ynot::findMarker(p, dragMarker_);
            int64_t t = std::max<int64_t>(0, owner_.xToTick(e.x) - markerGrab_);
            if (m && ynot::isSection(*m)) {
                const int64_t bar = p.barTicks();
                t = (t + bar / 2) / bar * bar;
                for (const auto& x : p.markers)
                    if (ynot::isSection(x) && x.id != m->id)
                        for (int64_t edge : {x.tick, x.tick + x.lengthTick})
                            if (std::abs(edge - t) < bar) t = edge;
            } else {
                t = ynot::snapTick(t, owner_.gridTicks());
            }
            markerDropTick_ = t;
            setMouseCursor(e.mods.isAltDown() ? juce::MouseCursor::CopyingCursor : juce::MouseCursor::DraggingHandCursor);
            repaint();
            return;
        }
        if (cycle_ != CycleDrag::None) {
            if (!cycleMoved_ && e.getDistanceFromDragStartX() == 0) return;
            cycleMoved_ = true;
            const int64_t at = snapped(e.x), grid = std::max<int64_t>(owner_.gridTicks(), ynot::kMinClipTicks);
            int64_t a = loopStart_, b = loopEnd_;
            switch (cycle_) {
                case CycleDrag::New: a = std::min(punchAnchor_, at), b = std::max(punchAnchor_, at); break;
                case CycleDrag::Move: {
                    const int64_t d = std::max<int64_t>(at - punchAnchor_, -loopStart_);
                    a = loopStart_ + d, b = loopEnd_ + d;
                    break;
                }
                case CycleDrag::Start: a = std::min(at, loopEnd_ - grid); break;
                case CycleDrag::End: b = std::max(at, loopStart_ + grid); break;
                case CycleDrag::None: break;
            }
            if (b > a) {
                owner_.session_.setLoopRange(std::max<int64_t>(0, a), b);
                owner_.session_.setLoopEnabled(true);
                if (owner_.onLoopChanged) owner_.onLoopChanged();
            }
            owner_.repaint();
            return;
        }
        if (loopDrag_) {
            const int64_t a = punchAnchor_, b = snapped(e.x);
            if (b != a) {
                owner_.session_.setLoopRange(std::min(a, b), std::max(a, b));
                owner_.session_.setLoopEnabled(true);
                if (owner_.onLoopChanged) owner_.onLoopChanged();
            }
            owner_.repaint();
            return;
        }
        if (!punchDrag_) { seek(e); return; }
        owner_.session_.setPunchRange(punchAnchor_, snapped(e.x));
        owner_.session_.setPunchEnabled(true);
        owner_.repaint();
    }

private:
    int64_t snapped(int x) const { return ynot::snapTick(owner_.xToTick(x), owner_.gridTicks()); }
    void seek(const juce::MouseEvent& e) {
        if (e.x < owner_.laneX0()) return;
        owner_.setPlayheadFocus(true);  // the arrow keys now move the playhead
        owner_.grabKeyboardFocus();
        owner_.session_.seekToTick(snapped(e.x));
        owner_.repaint();
    }
    ArrangeView& owner_;
    bool punchDrag_ = false, loopDrag_ = false, cycleMoved_ = false;
    CycleDrag cycle_ = CycleDrag::None;
    int64_t punchAnchor_ = 0, loopStart_ = 0, loopEnd_ = 0;
};

// ============================================================== lanes

class ArrangeView::Lanes : public juce::Component, public juce::FileDragAndDropTarget, private juce::Timer {
public:
    explicit Lanes(ArrangeView& o) : owner_(o) {
        setWantsKeyboardFocus(false);  // keys go to ArrangeView
    }

    struct Row {
        const ynot::Track* track;
        juce::Rectangle<int> header, lane;
    };

    std::vector<Row> rows() const {
        std::vector<Row> out;
        int y = 0;
        for (const auto* t : owner_.session_.project().orderedTracks()) {
            Row r{t, {}, {}};
            if (owner_.stacked_) {
                r.header = {0, y, getWidth(), owner_.rowHeight_};
                r.lane = {0, y + owner_.rowHeight_, getWidth(), owner_.laneHeight_};
                y += owner_.rowHeight_ + owner_.laneHeight_ + 6;
            } else {
                const int h = owner_.trackHeight(t->id);
                r.header = {0, y, owner_.headerWidth_, h};
                r.lane = {owner_.headerWidth_, y, getWidth() - owner_.headerWidth_, h};
                y += h + 2;
            }
            out.push_back(r);
        }
        return out;
    }

    int contentHeight() const {
        const auto n = static_cast<int>(owner_.session_.project().tracks.size());
        if (owner_.stacked_) return n * (owner_.rowHeight_ + owner_.laneHeight_ + 6);
        int h = 0;
        for (const auto& t : owner_.session_.project().tracks) h += owner_.trackHeight(t.id) + 2;
        return h;
    }

    void syncHeaders() {
        auto rs = rows();
        while (headers_.size() > rs.size()) headers_.pop_back();
        while (headers_.size() < rs.size()) {
            headers_.push_back(std::make_unique<TrackHeader>(owner_));
            addAndMakeVisible(*headers_.back());
        }
        for (size_t i = 0; i < rs.size(); ++i) {
            headers_[i]->setBounds(rs[i].header);
            headers_[i]->update(*rs[i].track, owner_.stacked_);
        }
    }

    void paint(juce::Graphics& g) override {
        auto& th = owner_.theme_;
        g.fillAll(th.background);
        if (owner_.mood_) {  // Mood light behind the tracks
            if (owner_.moodPainter) owner_.moodPainter(g, getLocalBounds().toFloat(), 0.95f);
            else paintMood(g, getLocalBounds().toFloat(), *owner_.mood_, 0.95f);
        }
        const auto& p = owner_.session_.project();
        const int beatsPerBar = std::max(1, p.timeSigNumerator);
        for (auto& row : rows()) {
            auto lane = row.lane;
            g.setColour(owner_.mood_ ? th.surface.withAlpha(0.4f) : th.surface);  // let the mood light through
            g.fillRect(lane);
            g.saveState();
            g.reduceClipRegion(lane);
            // Grid: beats and bars of the project's time signature.
            const int64_t beatTicks = p.beatTicks();
            const double beatPx = owner_.pixelsPerBeat_ * static_cast<double>(beatTicks) / ynot::kTicksPerQuarter;
            const int64_t firstBeat = std::max<int64_t>(0, owner_.xToTick(lane.getX()) / beatTicks);
            const int64_t lastBeat = owner_.xToTick(lane.getRight()) / beatTicks + 1;
            for (int64_t b = firstBeat; b <= lastBeat; ++b) {
                if (b % beatsPerBar != 0 && beatPx < 10) continue;
                g.setColour(b % beatsPerBar == 0 ? th.border : th.border.withAlpha(0.4f));
                g.drawVerticalLine(static_cast<int>(owner_.tickToX(b * beatTicks)),
                                   static_cast<float>(lane.getY()), static_cast<float>(lane.getBottom()));
            }
            // Loop range: a light wash over the tracks while the loop is on.
            if (owner_.session_.loopEnabled() && p.loop.valid()) {
                const float lx0 = static_cast<float>(owner_.tickToX(p.loop.startTick));
                const float lx1 = static_cast<float>(owner_.tickToX(p.loop.endTick));
                g.setColour(th.accent.withAlpha(0.07f));
                g.fillRect(juce::Rectangle<float>(lx0, static_cast<float>(lane.getY()), lx1 - lx0, static_cast<float>(lane.getHeight())));
            }
            // Punch range: faint red wash on armed tracks so you can see what will be replaced.
            if (owner_.session_.punchEnabled() && row.track->armed) {
                const float px0 = static_cast<float>(owner_.tickToX(owner_.session_.punchIn()));
                const float px1 = static_cast<float>(owner_.tickToX(owner_.session_.punchOut()));
                g.setColour(th.record.withAlpha(0.08f));
                g.fillRect(juce::Rectangle<float>(px0, static_cast<float>(lane.getY()), px1 - px0,
                                                  static_cast<float>(lane.getHeight())));
            }
            const auto color = Theme::hex(row.track->color);
            for (auto& c : row.track->audioClips) {
                drawClip(g, *row.track, c.id, c.startTick, c.lengthTick, lane, color, &c, nullptr);
                drawLoopRepeats(g, *row.track, c.id, c.startTick, c.lengthTick, c.loopTick, lane, color, &c, nullptr);
            }
            for (auto& c : row.track->midiClips) {
                drawClip(g, *row.track, c.id, c.startTick, c.lengthTick, lane, color, nullptr, &c);
                drawLoopRepeats(g, *row.track, c.id, c.startTick, c.lengthTick, c.loopTick, lane, color, nullptr, &c);
            }
            // Recording in progress: a red region grows from the record point to the playhead.
            if (row.track->armed && owner_.session_.isRecording()) {
                const float x0 = static_cast<float>(owner_.tickToX(owner_.session_.recordStartTick()));
                const float x1 = static_cast<float>(owner_.tickToX(
                    std::min(owner_.session_.positionTick(), owner_.session_.recordEndTick())));
                if (x1 > x0) {
                    juce::Rectangle<float> rr(x0, static_cast<float>(lane.getY() + 3), x1 - x0,
                                              static_cast<float>(lane.getHeight() - 6));
                    g.setColour(th.record.withAlpha(0.28f));
                    g.fillRoundedRectangle(rr, 4.f);
                    // The waveform being recorded, drawn as it comes in.
                    const auto wave = owner_.session_.liveWaveform(row.track->id);
                    if (wave.count > 0) {
                        const ynot::TempoMap tempo(owner_.session_.project());
                        const double sr = owner_.session_.sampleRate();
                        const float mid = rr.getCentreY(), half = rr.getHeight() / 2.f - 3.f;
                        g.setColour(th.text.withAlpha(0.85f));
                        // Peaks per pixel: find the frame range of each pixel column.
                        const int px0 = static_cast<int>(std::max(x0, static_cast<float>(lane.getX())));
                        const int px1 = static_cast<int>(std::min(x1, static_cast<float>(lane.getRight())));
                        for (int px = px0; px < px1; ++px) {
                            auto peakAt = [&](int x) {
                                const double frame = tempo.tickToSeconds(static_cast<double>(owner_.xToTick(x))) * sr;
                                return static_cast<int>((frame - static_cast<double>(wave.firstFrame)) /
                                                        Session::kLivePeakFrames);
                            };
                            const int a = std::max(0, peakAt(px)), b = std::min(wave.count, std::max(a + 1, peakAt(px + 1)));
                            float lo = 0, hi = 0;
                            for (int k = a; k < b; ++k) {
                                lo = std::min(lo, wave.lo[k]);
                                hi = std::max(hi, wave.hi[k]);
                            }
                            if (b > a)
                                g.drawVerticalLine(px, mid - std::min(hi, 1.f) * half, mid - std::max(lo, -1.f) * half + 1.f);
                        }
                    }
                    g.setColour(th.record);
                    g.drawRoundedRectangle(rr.reduced(0.5f), 4.f, 1.5f);
                }
            }
            if (owner_.showAutomation_) drawAutomation(g, *row.track, lane);
            g.restoreState();
        }
        // Drag ghost (every selected clip when several move together).
        if (drag_.mode == DragMode::Move && drag_.moved && groupMove()) {
            g.setColour(th.text.withAlpha(0.9f));
            const int64_t delta = groupDelta();
            const auto rs = rows();
            const int shift = groupRowShift();
            for (const auto& k : owner_.selection_)
                if (auto span = ynot::findClip(owner_.session_.project(), k.trackId, k.clipId))
                    for (size_t ri = 0; ri < rs.size(); ++ri)
                        if (rs[ri].track->id == k.trackId) {
                            const auto& r = rs[static_cast<size_t>(std::clamp<int>(static_cast<int>(ri) + shift, 0,
                                                                                   static_cast<int>(rs.size()) - 1))];
                            const int x0 = static_cast<int>(owner_.tickToX(std::max<int64_t>(0, span->startTick + delta)));
                            const int x1 = static_cast<int>(owner_.tickToX(span->startTick + delta + span->lengthTick));
                            g.drawRoundedRectangle(juce::Rectangle<int>(x0, r.lane.getY() + 3, std::max(2, x1 - x0),
                                                                        r.lane.getHeight() - 6)
                                                       .toFloat()
                                                       .reduced(1.f),
                                                   4.f, 2.f);
                        }
        } else if (drag_.mode != DragMode::None && drag_.mode != DragMode::Pinch && drag_.mode != DragMode::Marquee &&
                   drag_.mode != DragMode::Fade) {
            if (auto g2 = ghostRect()) {
                g.setColour((copying_ ? th.secondary : th.text).withAlpha(0.9f));
                g.drawRoundedRectangle(g2->toFloat().reduced(1.f), 4.f, 2.f);
                if (copying_) {
                    g.setFont(juce::FontOptions(12.f, juce::Font::bold));
                    g.drawText("+ Copy", g2->reduced(6, 4), juce::Justification::topLeft);
                }
            }
        }
        if (owner_.trackDropY_ >= 0) {  // where dragged track names will land
            const auto rs = rows();
            const int idx = owner_.trackDropIndex();
            int y = 0, n = 0;
            for (const auto& r : rs) {
                if (owner_.isTrackSelected(r.track->id)) continue;
                if (n++ == idx) break;
                y = r.header.getBottom() + 1;
            }
            if (n <= idx) y = rs.empty() ? 0 : rs.back().header.getBottom() + 1;
            g.setColour(th.primary);
            g.fillRect(0, y - 1, getWidth(), 3);
        }
        if (drag_.mode == DragMode::Marquee && drag_.moved) {  // the selection box
            const auto box = juce::Rectangle<float>(drag_.start, drag_.current);
            g.setColour(th.primary.withAlpha(0.15f));
            g.fillRect(box);
            g.setColour(th.primary.withAlpha(0.8f));
            g.drawRect(box, 1.f);
        }
        if (dropHint_) {  // where a dropped file will start
            const float dx = static_cast<float>(owner_.tickToX(
                ynot::snapTick(owner_.xToTick(dropHint_->x), owner_.gridTicks())));
            g.setColour(th.secondary);
            g.drawLine(dx, 0.f, dx, static_cast<float>(getHeight()), 2.f);
        }
        // Playhead.
        const float px = static_cast<float>(owner_.tickToX(owner_.session_.positionTick()));
        if (px >= owner_.laneX0()) {
            if (owner_.playheadFocus_) {  // the arrow keys move it: shown bolder, with a glow
                g.setColour(th.accent.withAlpha(0.25f));
                g.fillRect(px - 3.f, 0.f, 7.f, static_cast<float>(getHeight()));
                g.setColour(th.accent);
                g.fillRect(px - 1.f, 0.f, 2.f, static_cast<float>(getHeight()));
            } else {
                g.setColour(th.accent);
                g.drawVerticalLine(static_cast<int>(px), 0.f, static_cast<float>(getHeight()));
            }
        }
    }

    // ---------------------------------------------------------------- input

    void mouseDown(const juce::MouseEvent& e) override {
        touches_[e.source.getIndex()] = e.position;
        if (touches_.size() >= 2) {  // second finger: switch to pinch/pan
            startPinch();
            return;
        }
        auto hit = clipAt(e.position);
        if (hit) owner_.setPlayheadFocus(false);  // a region clicked: the arrows nudge it
        drag_ = {};
        drag_.start = drag_.current = e.position;
        const bool addKey = (e.mods.isShiftDown() || e.mods.isCommandDown()) && !e.mods.isPopupMenu();
        if (owner_.showAutomation_ && automationMouseDown(e)) return;
        if (!e.mods.isPopupMenu() && owner_.tool_ != Tool::Pointer && useTool(e, hit)) return;
        if (!hit) {
            // Empty space: a click moves the playhead; a drag draws a selection box.
            if (e.mods.isPopupMenu()) {  // the workspace menu, like a pro DAW
                auto row = laneAt(e.position);
                const int64_t at = std::max<int64_t>(0, ynot::snapTick(owner_.xToTick(e.x), owner_.gridTicks()));
                owner_.showWorkspaceMenu(e.getScreenPosition(), row ? row->track->id : std::string(), at);
                return;
            }
            if (e.source.isTouch()) {
                owner_.clearSelection();
                if (laneAt(e.position)) owner_.session_.seekToTick(ynot::snapTick(owner_.xToTick(e.x), owner_.gridTicks()));
                owner_.repaint();
                return;
            }
            drag_.mode = DragMode::Marquee;
            drag_.additive = addKey;
            if (addKey) drag_.before = owner_.selectionRefs();
            owner_.grabKeyboardFocus();
            return;
        }
        const ClipKey key{hit->trackId, hit->clipId};
        if (addKey) {  // Shift/Cmd-click: add to or remove from the selection
            owner_.toggleSelected(key);
            owner_.grabKeyboardFocus();
            owner_.repaint();
            return;
        }
        // Clicking a clip that's part of a bigger selection keeps it, so they can move together.
        if (owner_.isSelected(key.trackId, key.clipId)) owner_.selected_ = key;
        else owner_.selectOnly(key);
        drag_.clip = *hit;
        drag_.mode = hit->zone;
        // Option/Alt + drag the right edge = time stretch (audio clips).
        if (hit->zone == DragMode::TrimEnd && hit->audio && e.mods.isAltDown()) drag_.mode = DragMode::Stretch;
        if (e.mods.isPopupMenu()) {
            drag_.mode = DragMode::None;
            showMenu(e.position);
        } else if (e.source.isTouch()) {
            longPressAt_ = e.position;
            startTimer(500);
        }
        owner_.grabKeyboardFocus();
        owner_.repaint();
    }

    void mouseDrag(const juce::MouseEvent& e) override {
        touches_[e.source.getIndex()] = e.position;
        if (drag_.mode == DragMode::Pinch) {
            updatePinch();
            return;
        }
        if (e.getDistanceFromDragStart() > 8) stopTimer();  // not a long-press
        if (autoDrag_.index >= 0) {
            automationDrag(e);
            return;
        }
        if (drag_.mode == DragMode::None) return;
        if (drag_.mode == DragMode::Move) showCopyCursor(e.mods.isAltDown());
        // A region dragged out of the window: hand it to Finder / Explorer / another app as a
        // file (audio as WAV, MIDI as .mid), like a pro DAW.
        if (drag_.mode == DragMode::Move && !drag_.clip.clipId.empty()) {
            // Over another panel of the window (the Sampler): show it can take the region.
            regionOverPanel_ = owner_.canDropRegionAt && !getScreenBounds().contains(e.getScreenPosition()) &&
                               owner_.canDropRegionAt(e.getScreenPosition());
            if (auto* top = getTopLevelComponent(); top && !top->getScreenBounds().contains(e.getScreenPosition())) {
                const auto file = owner_.regionToFile(drag_.clip.trackId, drag_.clip.clipId);
                drag_ = {};
                repaint();
                if (file.existsAsFile())
                    juce::DragAndDropContainer::performExternalDragDropOfFiles({file.getFullPathName()}, false, this);
                return;
            }
        }
        drag_.current = e.position;
        drag_.moved = drag_.moved || e.getDistanceFromDragStart() > 3;
        if (drag_.mode == DragMode::Marquee && drag_.moved) updateMarquee();
        repaint();
    }

    void mouseUp(const juce::MouseEvent& e) override {
        touches_.erase(e.source.getIndex());
        stopTimer();
        if (autoDrag_.index >= 0) {
            autoDrag_ = {};
            repaint();
            return;
        }
        if (drag_.mode == DragMode::Pinch) {
            if (touches_.empty()) drag_ = {};
            return;
        }
        if (drag_.mode == DragMode::Marquee) {
            if (!drag_.moved) {  // a plain click on empty space
                if (!drag_.additive) owner_.clearSelection();
                if (laneAt(drag_.start)) {
                    owner_.session_.seekToTick(ynot::snapTick(owner_.xToTick(drag_.start.x), owner_.gridTicks()));
                    owner_.setPlayheadFocus(true);
                }
            }
        } else if (drag_.mode == DragMode::Fade) {
            commitFadeDrag();
        } else if (drag_.mode == DragMode::Stretch && drag_.moved) commitStretchDrag();
        else if (drag_.mode == DragMode::Move && regionOverPanel_ && owner_.onRegionDroppedAt) {
            regionOverPanel_ = false;
            owner_.onRegionDroppedAt(e.getScreenPosition(), drag_.clip.trackId, drag_.clip.clipId);  // e.g. into the Sampler
        } else if (drag_.mode != DragMode::None && drag_.moved) {
            // Like Logic: still holding Option when you let go = a copy; let go of Option
            // first = a move.
            commitDrag(drag_.mode == DragMode::Move && e.mods.isAltDown());
        }
        regionOverPanel_ = false;
        drag_ = {};
        if (copying_) {
            copying_ = false;
            setMouseCursor(juce::MouseCursor::NormalCursor);
        }
        repaint();
    }

    void mouseDoubleClick(const juce::MouseEvent& e) override {
        // Like Logic: double-click a MIDI region to edit its notes (drum patterns open in the
        // step sequencer); double-click empty space on an instrument track for a new region.
        if (auto hit = clipAt(e.position)) {
            if (hit->audio) {  // like Logic: the audio editor for this region
                if (owner_.onOpenAudioEditor) owner_.onOpenAudioEditor(hit->trackId, hit->clipId);
                return;
            }
            if (const auto* t = owner_.session_.project().findTrack(hit->trackId))
                for (const auto& c : t->midiClips)
                    if (c.id == hit->clipId) {
                        if (c.steps && owner_.onOpenPattern) owner_.onOpenPattern(hit->trackId, hit->clipId);
                        else if (owner_.onOpenPianoRoll) owner_.onOpenPianoRoll(hit->trackId, hit->clipId);
                        return;
                    }
            return;
        }
        if (auto row = laneAt(e.position); row && row->track->kind == ynot::TrackKind::Instrument) {
            const int64_t bar = owner_.session_.project().barTicks();
            const int64_t at = std::max<int64_t>(0, owner_.xToTick(e.x) / bar * bar);
            const std::string tid = row->track->id, cid = ynot::newId();
            owner_.session_.edit([&](ynot::Project& p) {
                if (auto* t = p.findTrack(tid)) t->midiClips.push_back({cid, at, bar, {}, std::nullopt, {}});
            });
            if (owner_.onOpenPianoRoll) owner_.onOpenPianoRoll(tid, cid);
        }
    }

    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override {
        if (e.mods.isCommandDown() || e.mods.isCtrlDown()) {
            owner_.zoomAround(e.x, std::pow(1.15, w.deltaY * 8.0));
        } else if (e.mods.isShiftDown() || std::abs(w.deltaX) > std::abs(w.deltaY)) {
            const float d = std::abs(w.deltaX) > 0 ? w.deltaX : w.deltaY;
            owner_.scrollByPixels(-d * 400.0);
            owner_.userScrolled();
        } else {
            Component::mouseWheelMove(e, w);  // vertical: passes up to the viewport
        }
    }

    void mouseMagnify(const juce::MouseEvent& e, float scale) override { owner_.zoomAround(e.x, scale); }

    // Drop audio files from Finder/Explorer: onto an audio track = that track at the drop
    // point; anywhere else = a new track per file.
    bool isInterestedInFileDrag(const juce::StringArray& files) override {
        for (auto& f : files)
            if (looksLikeImportableFile(juce::File(f)) || isMidiFile(juce::File(f))) return true;
        return false;
    }
    void fileDragMove(const juce::StringArray&, int x, int y) override {
        dropHint_ = {static_cast<float>(x), static_cast<float>(y)};
        repaint();
    }
    void fileDragExit(const juce::StringArray&) override {
        dropHint_.reset();
        repaint();
    }
    void filesDropped(const juce::StringArray& paths, int x, int y) override {
        dropHint_.reset();
        repaint();
        juce::Array<juce::File> files, midi;
        for (auto& p : paths) {
            const juce::File f(p);
            if (isMidiFile(f)) midi.add(f);
            else if (looksLikeImportableFile(f)) files.add(f);
        }
        std::string trackId, midiTrackId;
        if (auto row = laneAt({static_cast<float>(x), static_cast<float>(y)})) {
            if (row->track->kind == ynot::TrackKind::Audio && files.size() == 1) trackId = row->track->id;
            if (row->track->kind == ynot::TrackKind::Instrument && midi.size() == 1) midiTrackId = row->track->id;
        }
        const int64_t tick = ynot::snapTick(owner_.xToTick(std::max(x, owner_.laneX0())), owner_.gridTicks());
        if (!files.isEmpty() && owner_.onImportFiles) owner_.onImportFiles(files, trackId, tick);
        for (const auto& f : midi) owner_.importMidiFile(f, midiTrackId, tick);
    }

    void mouseMove(const juce::MouseEvent& e) override {
        if (owner_.tool_ != Tool::Pointer && owner_.tool_ != Tool::Pencil) return;  // the tool's own cursor
        auto hit = clipAt(e.position);
        setMouseCursor(!hit                          ? juce::MouseCursor(juce::MouseCursor::NormalCursor)
                       : hit->zone == DragMode::Loop ? loopCursor()
                       : hit->zone == DragMode::Move ? juce::MouseCursor(juce::MouseCursor::DraggingHandCursor)
                                                     : juce::MouseCursor(juce::MouseCursor::LeftRightResizeCursor));
    }

private:
    enum class DragMode { None, Move, TrimStart, TrimEnd, Stretch, Pinch, Marquee, Fade, Loop };
    struct Hit {
        std::string trackId, clipId;
        DragMode zone;
        int64_t startTick, lengthTick;
        bool audio;
        int64_t loopEnd = 0;  // where the region's loop repeats end (= its end when not looped)
    };
    // While the loop handle is dragged: where the repeats will end.
    int64_t loopDragEnd() const {
        const int64_t end = drag_.clip.startTick + drag_.clip.lengthTick;
        return std::max(end, ynot::snapTick(drag_.clip.loopEnd + dragDeltaTicks(), owner_.gridTicks()));
    }
    // A circular-arrow cursor, shown over a region's loop handle (top of its right edge).
    static juce::MouseCursor loopCursor() {
        static const juce::MouseCursor c = [] {
            juce::Image img(juce::Image::ARGB, 28, 28, true);
            juce::Graphics g(img);
            juce::Path arc;
            arc.addCentredArc(14.f, 14.f, 8.f, 8.f, 0.f, 0.6f, 5.6f, true);
            juce::Path head;
            head.addTriangle(19.5f, 5.5f, 23.5f, 12.5f, 15.5f, 12.f);
            for (auto [col, w] : {std::pair{juce::Colours::black, 4.5f}, std::pair{juce::Colours::white, 2.2f}}) {
                g.setColour(col);
                g.strokePath(arc, juce::PathStrokeType(w));
                g.fillPath(head);
            }
            return juce::MouseCursor(img, 14, 14);
        }();
        return c;
    }
    struct Drag {
        DragMode mode = DragMode::None;
        Hit clip;
        juce::Point<float> start, current;
        bool moved = false;
        bool additive = false;                           // marquee with Shift/Cmd: adds to the selection
        std::vector<ynot::ClipRef> before;               // selection when an additive marquee began
        double pinchStartDist = 0, pinchStartPpb = 0, pinchStartScroll = 0, pinchAnchorX = 0;
    };

    using Tool = ArrangeView::Tool;

    // ---------------------------------------------------------------- automation

    struct AutoDrag {
        std::string trackId, target;
        int index = -1;
        juce::Rectangle<int> lane;
    } autoDrag_;

    static juce::Rectangle<float> autoArea(juce::Rectangle<int> lane) { return lane.toFloat().reduced(0.f, 5.f); }

    double currentValue(const ynot::Track& t, const std::string& target) const {
        if (target == "track.gainDb") return t.gainDb;
        if (target == "track.pan") return t.pan;
        return 0.5;
    }
    float valueToY(const std::string& target, double v, juce::Rectangle<int> lane) const {
        const auto [lo, hi] = ynot::automationRange(target);
        const auto a = autoArea(lane);
        return a.getBottom() - static_cast<float>((v - lo) / (hi - lo)) * a.getHeight();
    }
    double yToValue(const std::string& target, float y, juce::Rectangle<int> lane) const {
        const auto [lo, hi] = ynot::automationRange(target);
        const auto a = autoArea(lane);
        return lo + (hi - lo) * std::clamp(static_cast<double>((a.getBottom() - y) / a.getHeight()), 0.0, 1.0);
    }

    void drawAutomation(juce::Graphics& g, const ynot::Track& t, juce::Rectangle<int> lane) {
        auto& th = owner_.theme_;
        const auto target = owner_.automationTarget(t.id);
        g.setColour(th.background.withAlpha(0.45f));
        g.fillRect(lane);
        const auto* l = t.lane(target);
        const auto line = th.accent;
        g.setColour(line.withAlpha(l ? 1.f : 0.5f));
        if (!l || l->points.empty()) {
            const float y = valueToY(target, currentValue(t, target), lane);
            const float dashes[] = {5.f, 4.f};
            g.drawDashedLine(juce::Line<float>(static_cast<float>(lane.getX()), y, static_cast<float>(lane.getRight()), y),
                             dashes, 2, 1.5f);
        } else {
            juce::Path p;
            const auto& pts = l->points;
            p.startNewSubPath(static_cast<float>(lane.getX()), valueToY(target, pts.front().value, lane));
            for (const auto& pt : pts) p.lineTo(static_cast<float>(owner_.tickToX(pt.tick)), valueToY(target, pt.value, lane));
            p.lineTo(static_cast<float>(lane.getRight()), valueToY(target, pts.back().value, lane));
            g.strokePath(p, juce::PathStrokeType(2.f));
            for (size_t i = 0; i < pts.size(); ++i) {
                const float x = static_cast<float>(owner_.tickToX(pts[i].tick)), y = valueToY(target, pts[i].value, lane);
                const bool active = autoDrag_.trackId == t.id && autoDrag_.index == static_cast<int>(i);
                g.setColour(active ? th.text : line);
                g.fillEllipse(x - 4.f, y - 4.f, 8.f, 8.f);
                if (active) {  // the value being set
                    g.setFont(juce::FontOptions(th.bodySize - 2.f));
                    g.drawText(valueText(target, pts[i].value), juce::Rectangle<float>(x + 6.f, y - 16.f, 80.f, 14.f),
                               juce::Justification::centredLeft);
                }
            }
        }
        g.setColour(th.text.withAlpha(0.9f));
        g.setFont(juce::FontOptions(th.bodySize - 2.f, juce::Font::bold));
        g.drawText(owner_.automationTargetName(t.id, target) + "  (right-click to change)",
                   lane.reduced(6, 2).removeFromTop(14), juce::Justification::topRight, true);
    }

    static juce::String valueText(const std::string& target, double v) {
        if (target == "track.gainDb") return juce::String(v, 1) + " dB";
        if (target == "track.pan")
            return std::abs(v) < 0.005 ? juce::String("C")
                                       : juce::String(std::lround(std::abs(v) * 100)) + (v < 0 ? " L" : " R");
        return juce::String(std::lround(v * 100)) + "%";
    }

    // Returns true when the click was an automation edit.
    bool automationMouseDown(const juce::MouseEvent& e) {
        auto row = laneAt(e.position);
        if (!row) return false;
        auto& o = owner_;
        const std::string tid = row->track->id, target = o.automationTarget(tid);
        if (e.mods.isPopupMenu()) {
            o.showAutomationMenu(tid);
            return true;
        }
        // Near an existing point?
        int hitIndex = -1;
        if (const auto* l = row->track->lane(target))
            for (size_t i = 0; i < l->points.size(); ++i) {
                const float x = static_cast<float>(o.tickToX(l->points[i].tick));
                const float y = valueToY(target, l->points[i].value, row->lane);
                if (e.position.getDistanceFrom({x, y}) <= 7.f) hitIndex = static_cast<int>(i);
            }
        if (hitIndex >= 0 && (e.mods.isAltDown() || o.tool_ == Tool::Eraser)) {
            o.session_.edit([&](ynot::Project& p) { ynot::removeAutomationPoint(p, tid, target, hitIndex); });
            return true;
        }
        if (o.tool_ == Tool::Eraser) return true;
        o.session_.recordUndoStep();
        if (hitIndex < 0) {
            const int64_t tick = ynot::snapTick(std::max<int64_t>(0, o.xToTick(e.x)), e.mods.isShiftDown() ? 0 : o.gridTicks());
            const double v = yToValue(target, e.position.y, row->lane);
            o.session_.edit([&](ynot::Project& p) { hitIndex = ynot::addAutomationPoint(p, tid, target, tick, v); }, false);
        }
        autoDrag_ = {tid, target, hitIndex, row->lane};
        o.grabKeyboardFocus();
        repaint();
        return true;
    }

    void automationDrag(const juce::MouseEvent& e) {
        auto& o = owner_;
        const int64_t tick = ynot::snapTick(std::max<int64_t>(0, o.xToTick(e.x)), e.mods.isShiftDown() ? 0 : o.gridTicks());
        const double v = yToValue(autoDrag_.target, e.position.y, autoDrag_.lane);
        const auto d = autoDrag_;
        o.session_.edit([&](ynot::Project& p) { ynot::moveAutomationPoint(p, d.trackId, d.target, d.index, tick, v); }, false);
        repaint();
    }

    // Click with a tool other than the Pointer. Returns true when the tool used the click.
    bool useTool(const juce::MouseEvent& e, const std::optional<Hit>& hit) {
        auto& o = owner_;
        const int64_t tick = std::max<int64_t>(0, o.xToTick(e.x));
        const int64_t snapped = ynot::snapTick(tick, o.gridTicks());
        switch (o.tool_) {
            case Tool::Pointer: return false;
            case Tool::Pencil: {
                if (hit) return false;  // on a region the pencil moves and trims like the pointer
                auto row = laneAt(e.position);
                if (!row || row->track->kind != ynot::TrackKind::Instrument) return true;
                const int64_t bar = o.session_.project().barTicks();
                const int64_t at = std::max<int64_t>(0, tick / bar * bar);
                const std::string tid = row->track->id, cid = ynot::newId();
                o.session_.edit([&](ynot::Project& p) {
                    if (auto* t = p.findTrack(tid)) t->midiClips.push_back({cid, at, bar, {}, std::nullopt, {}});
                });
                o.selectOnly({tid, cid});
                o.repaint();
                return true;
            }
            case Tool::Eraser: {
                if (!hit) return true;
                const ynot::ClipRef r{hit->trackId, hit->clipId};
                // Erasing a selected region erases the whole selection, as in Logic.
                const auto refs = o.isSelected(r.trackId, r.clipId) ? o.selectionRefs() : std::vector<ynot::ClipRef>{r};
                o.clearSelection();
                o.session_.edit([&](ynot::Project& p) { ynot::deleteClips(p, refs); });
                return true;
            }
            case Tool::Scissors: {
                if (!hit) return true;
                const std::string tid = hit->trackId, cid = hit->clipId;
                if (e.mods.isAltDown()) {  // Option: cut the rest of the region into equal parts
                    const int64_t part = snapped - hit->startTick;
                    if (part <= 0) return true;
                    o.session_.edit([&](ynot::Project& p) {
                        std::string cur = cid;
                        for (int64_t at = snapped; at < hit->startTick + hit->lengthTick; at += part) {
                            auto next = ynot::splitClip(p, tid, cur, at);
                            if (!next) break;
                            cur = *next;
                        }
                    });
                } else {
                    o.session_.edit([&](ynot::Project& p) { ynot::splitClip(p, tid, cid, snapped); });
                }
                return true;
            }
            case Tool::Glue: {
                if (!hit) return true;
                if (!o.isSelected(hit->trackId, hit->clipId)) o.toggleSelected({hit->trackId, hit->clipId});
                if (o.selection_.size() >= 2) o.joinSelection();
                else if (o.onMessage) o.onMessage("Glue: click another region on this track to join them.");
                o.repaint();
                return true;
            }
            case Tool::Mute: {
                if (!hit) return true;
                if (!o.isSelected(hit->trackId, hit->clipId)) o.selectOnly({hit->trackId, hit->clipId});
                o.toggleRegionMute();
                return true;
            }
            case Tool::Fade: {
                if (!hit || !hit->audio) return true;
                o.selectOnly({hit->trackId, hit->clipId});
                drag_.clip = *hit;
                drag_.mode = DragMode::Fade;
                // Start in the left half = fade in; right half = fade out.
                drag_.additive = e.x < o.tickToX(hit->startTick + hit->lengthTick / 2);
                o.repaint();
                return true;
            }
        }
        return false;
    }

    void commitFadeDrag() {
        auto& o = owner_;
        const auto& h = drag_.clip;
        const bool fadeIn = drag_.additive;
        const int64_t edge = fadeIn ? h.startTick : h.startTick + h.lengthTick;
        const int64_t at = std::clamp<int64_t>(o.xToTick(drag_.current.x), h.startTick, h.startTick + h.lengthTick);
        const ynot::TempoMap tm(o.session_.project());
        const double ms = std::abs(tm.tickToSeconds(static_cast<double>(at)) - tm.tickToSeconds(static_cast<double>(edge))) * 1000.0;
        const std::string tid = h.trackId, cid = h.clipId;
        o.session_.edit([&](ynot::Project& p) {
            for (const auto& c : p.findTrack(tid)->audioClips)
                if (c.id == cid) {
                    ynot::setClipFades(p, tid, cid, fadeIn ? (drag_.moved ? ms : 0) : c.fadeInMs,
                                       fadeIn ? c.fadeOutMs : (drag_.moved ? ms : 0));
                    break;
                }
        });
    }

    juce::Colour waveColourFor(juce::Colour region) const {
        switch (owner_.waveColour_) {
            case 1: return juce::Colours::white.withAlpha(0.9f);
            case 2: return juce::Colours::black.withAlpha(0.85f);
            case 3: return region.withRotatedHue(0.5f).withSaturation(0.8f).withBrightness(0.95f);
            default: return region.brighter(0.4f);
        }
    }

    // A looped region's repeats: lighter copies of it, each with a loop mark; the handle at the
    // top of the region's right edge shows the loop can be dragged.
    void drawLoopRepeats(juce::Graphics& g, const ynot::Track& t, const std::string& clipId, int64_t start, int64_t len, int64_t loop,
                         juce::Rectangle<int> lane, juce::Colour color, const ynot::AudioClip* audio, const ynot::MidiClip* midi) {
        if (len <= 0) return;
        int64_t end = start + std::max(len, loop);
        if (drag_.mode == DragMode::Loop && drag_.moved && drag_.clip.clipId == clipId) end = loopDragEnd();
        for (int64_t at = start + len; at < end; at += len) {
            const int64_t l = std::min(len, end - at);
            g.beginTransparencyLayer(0.45f);
            drawClip(g, t, clipId, at, l, lane, color, audio, midi);
            g.endTransparencyLayer();
            const float x = static_cast<float>(owner_.tickToX(at));
            if (x > lane.getRight()) break;
            g.setColour(color.brighter(0.6f));
            g.fillEllipse(x + 3.f, static_cast<float>(lane.getY() + 6), 6.f, 6.f);  // a repeat starts here
        }
        // The loop handle: a small notch at the top of the region's right edge.
        const float xe = static_cast<float>(owner_.tickToX(start + len));
        if (xe >= lane.getX() && xe <= lane.getRight() && owner_.isSelected(t.id, clipId)) {
            g.setColour(color.brighter(0.8f));
            juce::Path notch;
            notch.addTriangle(xe - 9.f, static_cast<float>(lane.getY() + 3), xe, static_cast<float>(lane.getY() + 3), xe,
                              static_cast<float>(lane.getY() + 12));
            g.fillPath(notch);
        }
    }

    void drawClip(juce::Graphics& g, const ynot::Track& t, const std::string& clipId, int64_t start, int64_t len,
                  juce::Rectangle<int> lane, juce::Colour color, const ynot::AudioClip* audio,
                  const ynot::MidiClip* midi) {
        auto& th = owner_.theme_;
        const float x0 = static_cast<float>(owner_.tickToX(start));
        const float x1 = static_cast<float>(owner_.tickToX(start + len));
        if (x1 < lane.getX() || x0 > lane.getRight()) return;
        juce::Rectangle<float> r(x0, static_cast<float>(lane.getY() + 3), std::max(2.f, x1 - x0),
                                 static_cast<float>(lane.getHeight() - 6));
        const bool selected = owner_.isSelected(t.id, clipId);
        const bool dragging = drag_.mode != DragMode::None && drag_.mode != DragMode::Fade && drag_.moved &&
                              drag_.clip.clipId == clipId;
        if (ynot::isRegionMuted(t, clipId)) color = th.textMuted.withAlpha(0.8f);  // muted regions are grey
        g.setColour(color.withAlpha(dragging ? 0.25f : 0.35f));
        g.fillRoundedRectangle(r, 4.f);
        g.setColour(selected ? th.text : color);
        g.drawRoundedRectangle(r.reduced(0.5f), 4.f, selected ? 2.f : 1.f);
        auto inner = r.reduced(2.f, 4.f);
        const juce::Colour waveCol = waveColourFor(color);
        g.setColour(waveCol);
        if (audio) {
            const auto* peaks = owner_.peaksFor(audio->mediaId);
            const auto* m = owner_.session_.project().findMedia(audio->mediaId);
            if (peaks && m && !peaks->empty()) {
                const ynot::TempoMap tempo(owner_.session_.project());
                const double startSeconds = tempo.tickToSeconds(static_cast<double>(start));
                const double gain = ynot::dbToGain(audio->gainDb);
                const float mid = inner.getCentreY(), half = inner.getHeight() / 2.f;
                const int px0 = std::max(static_cast<int>(inner.getX()), lane.getX());
                const int px1 = std::min(static_cast<int>(inner.getRight()), lane.getRight());
                for (int px = px0; px < px1; ++px) {
                    auto frameAt = [&](double x) {
                        const double seconds = tempo.tickToSeconds(static_cast<double>(owner_.xToTick(x))) - startSeconds;
                        return static_cast<double>(audio->sourceOffsetFrames) + seconds * m->sampleRate;
                    };
                    const auto b0 = static_cast<size_t>(std::max(0.0, frameAt(px) / 256.0));
                    const auto b1 = std::max(b0 + 1, static_cast<size_t>(std::max(0.0, frameAt(px + 1) / 256.0)));
                    float lo = 0, hi = 0;
                    for (size_t b = b0; b < b1 && b < peaks->size(); ++b) {
                        lo = std::min(lo, (*peaks)[b].first);
                        hi = std::max(hi, (*peaks)[b].second);
                    }
                    g.drawVerticalLine(px, mid - hi * half * static_cast<float>(gain),
                                       mid - lo * half * static_cast<float>(gain) + 1.f);
                }
            } else {
                g.setFont(juce::FontOptions(th.bodySize - 1.f));
                g.drawText("Audio not on this device yet", inner, juce::Justification::centredLeft, true);
            }
            // Fades: a shaded wedge at each edge (live while dragging with the Fade tool).
            {
                const ynot::TempoMap tm(owner_.session_.project());
                const double s0 = tm.tickToSeconds(static_cast<double>(start));
                double fin = audio->fadeInMs, fout = audio->fadeOutMs;
                if (drag_.mode == DragMode::Fade && drag_.clip.clipId == clipId && drag_.moved) {
                    const int64_t at = std::clamp<int64_t>(owner_.xToTick(drag_.current.x), start, start + len);
                    const double atS = tm.tickToSeconds(static_cast<double>(at));
                    if (drag_.additive) fin = (atS - s0) * 1000.0;
                    else fout = (tm.tickToSeconds(static_cast<double>(start + len)) - atS) * 1000.0;
                }
                auto xAtMs = [&](double ms) {
                    return static_cast<float>(owner_.tickToX(static_cast<int64_t>(tm.secondsToTick(s0 + ms / 1000.0))));
                };
                g.setColour(th.background.withAlpha(0.55f));
                if (fin > 0) {
                    juce::Path p;
                    p.startNewSubPath(r.getX(), r.getY());
                    p.lineTo(xAtMs(fin), r.getY());
                    p.lineTo(r.getX(), r.getBottom());
                    p.closeSubPath();
                    g.fillPath(p);
                }
                if (fout > 0) {
                    const double lenMs = (tm.tickToSeconds(static_cast<double>(start + len)) - s0) * 1000.0;
                    juce::Path p;
                    p.startNewSubPath(r.getRight(), r.getY());
                    p.lineTo(xAtMs(lenMs - fout), r.getY());
                    p.lineTo(r.getRight(), r.getBottom());
                    p.closeSubPath();
                    g.fillPath(p);
                }
                g.setColour(waveCol);
            }
            if (const auto mode = ynot::clipStretchMode(*audio)) {  // e.g. "150% Poly"
                const auto label = juce::String(static_cast<int>(std::lround(ynot::clipStretchRatio(*audio) * 100))) +
                                   "% " + ynot::stretchModeName(*mode);
                g.setFont(juce::FontOptions(th.bodySize - 2.f));
                auto tag = inner.withHeight(th.bodySize + 2.f).withTrimmedLeft(2.f);
                g.setColour(th.text.withAlpha(0.85f));
                g.drawText(label, tag, juce::Justification::topLeft, true);
            }
        } else if (midi && !midi->notes.empty()) {
            int lo = 127, hi = 0;
            for (auto& n : midi->notes) { lo = std::min(lo, n.pitch); hi = std::max(hi, n.pitch); }
            const float span = static_cast<float>(std::max(12, hi - lo + 1));
            for (auto& n : midi->notes) {
                if (n.tick < 0 || n.tick >= len) continue;  // hidden by a trim
                const float nx0 = static_cast<float>(owner_.tickToX(start + n.tick));
                const float nx1 = static_cast<float>(owner_.tickToX(start + std::min(n.tick + n.lengthTick, len)));
                const float ny = inner.getBottom() - (static_cast<float>(n.pitch - lo) + 1.f) / span * inner.getHeight();
                g.fillRect(juce::Rectangle<float>(nx0, ny, std::max(2.f, nx1 - nx0 - 1.f),
                                                  std::max(2.f, inner.getHeight() / span - 1.f)));
            }
        }
    }

    std::optional<Row> laneAt(juce::Point<float> pos) const {
        for (auto& r : rows())
            if (r.lane.toFloat().contains(pos)) return r;
        return std::nullopt;
    }

    std::optional<Hit> clipAt(juce::Point<float> pos) const {
        auto row = laneAt(pos);
        if (!row) return std::nullopt;
        const float edge = owner_.layout_.minTouchTargetDp >= 44 ? 16.f : 7.f;
        // Like Logic: the top part of a region's right edge is its loop handle (drag it right to
        // repeat the region); the lower part trims. Over the repeats, a drag moves the loop's end.
        const float topPart = static_cast<float>(row->lane.getY()) + static_cast<float>(row->lane.getHeight()) * 0.42f;
        auto test = [&](const std::string& id, int64_t s, int64_t l, int64_t loop, bool audio) -> std::optional<Hit> {
            const int64_t loopEnd = s + std::max(l, loop);
            const float x0 = static_cast<float>(owner_.tickToX(s)), x1 = static_cast<float>(owner_.tickToX(s + l));
            const float xl = static_cast<float>(owner_.tickToX(loopEnd));
            if (pos.x > x1 && pos.x <= xl) return Hit{row->track->id, id, DragMode::Loop, s, l, audio, loopEnd};
            if (pos.x < x0 || pos.x > x1) return std::nullopt;
            const float e = std::min(edge, (x1 - x0) / 3.f);  // short clips stay movable
            DragMode zone = pos.x < x0 + e ? DragMode::TrimStart : pos.x > x1 - e ? DragMode::TrimEnd : DragMode::Move;
            if (zone == DragMode::TrimEnd && pos.y < topPart) zone = DragMode::Loop;
            return Hit{row->track->id, id, zone, s, l, audio, loopEnd};
        };
        // Later clips draw on top, so test them first.
        for (auto it = row->track->midiClips.rbegin(); it != row->track->midiClips.rend(); ++it)
            if (auto h = test(it->id, it->startTick, it->lengthTick, it->loopTick, false)) return h;
        for (auto it = row->track->audioClips.rbegin(); it != row->track->audioClips.rend(); ++it)
            if (auto h = test(it->id, it->startTick, it->lengthTick, it->loopTick, true)) return h;
        return std::nullopt;
    }

    int64_t dragDeltaTicks() const {
        const double beats = (drag_.current.x - drag_.start.x) / owner_.pixelsPerBeat_;
        return static_cast<int64_t>(std::llround(beats * ynot::kTicksPerQuarter));
    }

    // Target track for a vertical move (same kind only), else the original track.
    std::string dropTrack() const {
        for (auto& r : rows())
            if (drag_.current.y >= static_cast<float>(r.lane.getY()) && drag_.current.y < static_cast<float>(r.lane.getBottom())) {
                auto from = owner_.session_.project().findTrack(drag_.clip.trackId);
                if (from && r.track->kind == from->kind) return r.track->id;
            }
        return drag_.clip.trackId;
    }

    // Option held while dragging a region: the copy cursor ("+"), and the ghost says Copy.
    void showCopyCursor(bool copy) {
        if (copy == copying_) return;
        copying_ = copy;
        setMouseCursor(copy ? juce::MouseCursor::CopyingCursor : juce::MouseCursor::DraggingHandCursor);
        repaint();
    }
    void modifierKeysChanged(const juce::ModifierKeys& m) override {
        if (drag_.mode == DragMode::Move && drag_.moved) showCopyCursor(m.isAltDown());
    }
    bool copying_ = false;

    std::optional<juce::Rectangle<int>> ghostRect() const {
        if (!drag_.moved) return std::nullopt;
        const int64_t grid = owner_.gridTicks();
        int64_t s = drag_.clip.startTick, e = drag_.clip.startTick + drag_.clip.lengthTick;
        std::string track = drag_.clip.trackId;
        switch (drag_.mode) {
            case DragMode::Move: {
                const int64_t ns = std::max<int64_t>(0, ynot::snapTick(s + dragDeltaTicks(), grid));
                e = ns + (e - s);
                s = ns;
                track = dropTrack();
                break;
            }
            case DragMode::TrimStart: s = std::min(ynot::snapTick(s + dragDeltaTicks(), grid), e - ynot::kMinClipTicks); break;
            case DragMode::TrimEnd: e = std::max(ynot::snapTick(e + dragDeltaTicks(), grid), s + ynot::kMinClipTicks); break;
            case DragMode::Stretch: e = s + stretchedLength(); break;
            case DragMode::Loop:  // drawn as the repeats themselves
            case DragMode::None:
            case DragMode::Pinch:
            case DragMode::Fade:
            case DragMode::Marquee: return std::nullopt;
        }
        for (auto& r : rows())
            if (r.track->id == track) {
                const int x0 = static_cast<int>(owner_.tickToX(std::max<int64_t>(0, s)));
                const int x1 = static_cast<int>(owner_.tickToX(e));
                return juce::Rectangle<int>(x0, r.lane.getY() + 3, std::max(2, x1 - x0), r.lane.getHeight() - 6);
            }
        return std::nullopt;
    }

    // Several clips selected and one of them dragged: they all move by the same amount.
    bool groupMove() const {
        return owner_.selection_.size() > 1 && owner_.isSelected(drag_.clip.trackId, drag_.clip.clipId);
    }
    // How many tracks up (-) or down (+) a group drag has moved.
    int groupRowShift() const {
        const auto rs = rows();
        int from = -1, to = -1;
        for (size_t i = 0; i < rs.size(); ++i) {
            if (rs[i].track->id == drag_.clip.trackId) from = static_cast<int>(i);
            if (drag_.current.y >= static_cast<float>(rs[i].lane.getY()) && drag_.current.y < static_cast<float>(rs[i].lane.getBottom()))
                to = static_cast<int>(i);
        }
        if (from < 0 || to < 0) return 0;
        return to - from;
    }
    int64_t groupDelta() const {
        const auto c = drag_.clip;
        return std::max<int64_t>(0, ynot::snapTick(c.startTick + dragDeltaTicks(), owner_.gridTicks())) - c.startTick;
    }
    // Selection box: every clip it touches, on the tracks it spans.
    void updateMarquee() {
        const auto box = juce::Rectangle<float>(drag_.start, drag_.current);
        std::vector<std::string> tracks;
        for (auto& r : rows())
            if (r.lane.toFloat().intersects(box)) tracks.push_back(r.track->id);
        auto refs = ynot::clipsInRange(owner_.session_.project(), tracks, owner_.xToTick(box.getX()),
                                       owner_.xToTick(box.getRight()));
        if (drag_.additive)
            for (const auto& b : drag_.before)
                if (std::find(refs.begin(), refs.end(), b) == refs.end()) refs.push_back(b);
        owner_.setSelection(refs);
    }

    void commitDrag(bool copy = false) {
        const auto c = drag_.clip;
        const int64_t grid = owner_.gridTicks();
        const int64_t delta = dragDeltaTicks();
        if (copy) {  // Option-drag: copies land there, the originals stay
            auto refs = groupMove() ? owner_.selectionRefs() : std::vector<ynot::ClipRef>{{c.trackId, c.clipId}};
            const int64_t d = groupDelta();
            const int shift = groupRowShift();
            owner_.session_.edit([&](ynot::Project& p) { ynot::copyClipsAcross(p, refs, d, shift); });
            owner_.setSelection(refs);  // the copies are selected, as in Logic
            if (owner_.onMessage) owner_.onMessage(refs.size() == 1 ? "Copied the region" : "Copied " + juce::String(static_cast<int>(refs.size())) + " regions");
            return;
        }
        if (drag_.mode == DragMode::Move && groupMove()) {
            const int64_t d = groupDelta();
            const int shift = groupRowShift();
            auto refs = owner_.selectionRefs();
            owner_.session_.edit([&](ynot::Project& p) { ynot::moveClipsAcross(p, refs, d, shift); });
            owner_.setSelection(refs);
            return;
        }
        const std::string target = dropTrack();
        owner_.session_.edit([&](ynot::Project& p) {
            switch (drag_.mode) {
                case DragMode::Move:
                    ynot::moveClip(p, c.trackId, c.clipId, ynot::snapTick(c.startTick + delta, grid), target);
                    break;
                case DragMode::TrimStart:
                    ynot::trimClipStart(p, c.trackId, c.clipId, ynot::snapTick(c.startTick + delta, grid));
                    break;
                case DragMode::TrimEnd:
                    ynot::trimClipEnd(p, c.trackId, c.clipId, ynot::snapTick(c.startTick + c.lengthTick + delta, grid));
                    break;
                case DragMode::Loop:
                    ynot::setClipLoop(p, c.trackId, c.clipId, loopDragEnd());
                    break;
                case DragMode::Stretch:
                case DragMode::None:
                case DragMode::Pinch:
                case DragMode::Marquee:
                case DragMode::Fade: break;
            }
        });
        if (drag_.mode == DragMode::Move) owner_.selected_.trackId = target;
    }

    // ---- time stretch
    const ynot::AudioClip* audioClip(const std::string& trackId, const std::string& clipId) const {
        if (const auto* t = owner_.session_.project().findTrack(trackId))
            for (auto& a : t->audioClips)
                if (a.id == clipId) return &a;
        return nullptr;
    }
    // New length while Option-dragging, kept inside the 25%..400% range of the original.
    int64_t stretchedLength() const {
        const auto c = drag_.clip;
        const auto* a = audioClip(c.trackId, c.clipId);
        const double cur = a ? ynot::clipStretchRatio(*a) : 1.0;
        const double original = static_cast<double>(c.lengthTick) / cur;
        const int64_t want = ynot::snapTick(c.startTick + c.lengthTick + dragDeltaTicks(), owner_.gridTicks()) - c.startTick;
        return std::clamp<int64_t>(want, static_cast<int64_t>(std::ceil(original * ynot::kMinStretchRatio)),
                                   static_cast<int64_t>(std::floor(original * ynot::kMaxStretchRatio)));
    }
    void commitStretchDrag() {
        const auto c = drag_.clip;
        const auto* a = audioClip(c.trackId, c.clipId);
        if (!a || c.lengthTick <= 0) return;
        const double ratio = ynot::clipStretchRatio(*a) * static_cast<double>(stretchedLength()) /
                             static_cast<double>(c.lengthTick);
        owner_.stretchClip(c.trackId, c.clipId, ratio, ynot::clipStretchMode(*a).value_or(owner_.session_.defaultStretchMode()));
    }

    void showMenu(juce::Point<float> at) {
        const auto c = drag_.clip;
        const int64_t tick = ynot::snapTick(owner_.xToTick(at.x), owner_.gridTicks());
        juce::PopupMenu m;
        m.addItem("Split here", [this, c, tick] {
            owner_.session_.edit([&](ynot::Project& p) { ynot::splitClip(p, c.trackId, c.clipId, tick); });
        });
        m.addItem("Split at playhead", [this] { owner_.splitSelectedAtPlayhead(); });
        m.addSeparator();
        if (!c.audio) {
            m.addItem("Edit steps (step sequencer)", owner_.onOpenPattern != nullptr, false, [this, c] {
                if (owner_.onOpenPattern) owner_.onOpenPattern(c.trackId, c.clipId);
            });
            m.addSubMenu("Quantize", quantizePresetMenu({}, [this, c](const std::string& id) {
                owner_.session_.quantizeClip(c.trackId, c.clipId, id);
            }, false));
            int now = 0;
            if (const auto* t = owner_.session_.project().findTrack(c.trackId))
                for (const auto& mc : t->midiClips)
                    if (mc.id == c.clipId) now = mc.transpose;
            m.addSubMenu("Transpose region (plays shifted, notes unchanged)" + juce::String(now ? " [" + juce::String(now > 0 ? "+" : "") + juce::String(now) + "]" : ""),
                         transposeMenu(now, [this, c](int v) {
                             owner_.session_.edit([&](ynot::Project& p) {
                                 if (auto* t = p.findTrack(c.trackId))
                                     for (auto& mc : t->midiClips)
                                         if (mc.id == c.clipId) mc.transpose = v;
                             });
                         }));
        }
        if (const auto* a = c.audio ? audioClip(c.trackId, c.clipId) : nullptr) {
            if (a->takeOffsets.size() > 1) {
                juce::PopupMenu takes;
                for (int i = 0; i < static_cast<int>(a->takeOffsets.size()); ++i)
                    takes.addItem("Take " + juce::String(i + 1), true, i == a->activeTake,
                                  [this, c, i] { owner_.session_.selectTake(c.trackId, c.clipId, i); });
                m.addSubMenu("Takes (" + juce::String(a->activeTake + 1) + " of " +
                                 juce::String(static_cast<int>(a->takeOffsets.size())) + ")",
                             takes);
            }
            m.addItem("Reverse", [this, c] {
                owner_.selectOnly({c.trackId, c.clipId});
                owner_.reverseSelection();
            });
            m.addItem("Change Tempo...", [this, c] { owner_.changeTempoDialog(c.trackId, c.clipId); });
            m.addSubMenu("Time stretch", stretchMenu(c, *a));
            m.addSeparator();
            m.addSectionHeader("Ynot AI");
            const auto toMidi = Session::aiAvailable(ynot::AiFeature::TranscribeAudioToMidi);
            m.addItem(toMidi.available ? juce::String("Audio to MIDI (melody, bass or voice)")
                                       : "Audio to MIDI (" + juce::String(toMidi.reason) + ")",
                      toMidi.available, false, [this, c] { aiAudioToMidi(owner_.session_, c.trackId, c.clipId); });
            m.addItem("Audio to MIDI: chords (piano, guitar, pads; polyphonic)", toMidi.available, false,
                      [this, c] { aiAudioToMidi(owner_.session_, c.trackId, c.clipId, true); });
            m.addItem("Detect tempo of this clip", [this, c] { aiDetectTempo(owner_.session_, c.trackId, c.clipId); });
            m.addItem("Send to Sampler (chop onto pads)", [this, c] {
                const auto id = owner_.session_.sendClipToSampler(c.trackId, c.clipId);
                if (!id.empty() && owner_.onOpenSampler) owner_.onOpenSampler(id);
            });
        }
        m.addItem("Loop this clip", [this, c] {
            owner_.session_.setLoopRange(c.startTick, c.startTick + c.lengthTick);
            owner_.session_.setLoopEnabled(true);
            owner_.repaint();
        });
        m.addItem("Set punch range to this clip", [this, c] {
            owner_.session_.setPunchRange(c.startTick, c.startTick + c.lengthTick);
            owner_.session_.setPunchEnabled(true);
            owner_.repaint();
        });
        m.addSeparator();
        const int n = owner_.selectionCount();
        const juce::String what = n > 1 ? juce::String(n) + " clips" : juce::String("clip");
        m.addItem("Copy " + what + "  (Cmd+C)", [this] { owner_.copySelection(); });
        m.addItem("Duplicate " + what + "  (Cmd+D)", [this] { owner_.duplicateSelection(); });
        m.addItem("Delete " + what, [this] { owner_.deleteSelected(); });
        m.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea(
            juce::Rectangle<int>(1, 1).withPosition(localPointToGlobal(at.toInt()))));
    }

    juce::PopupMenu stretchMenu(const Hit& c, const ynot::AudioClip& a) {
        auto& session = owner_.session_;
        const double cur = ynot::clipStretchRatio(a);
        const auto clipMode = ynot::clipStretchMode(a);
        const auto mode = clipMode.value_or(session.defaultStretchMode());
        juce::PopupMenu m;
        m.addSectionHeader("Mode");
        struct M { ynot::StretchMode mode; const char* label; };
        for (auto [md, label] : {M{ynot::StretchMode::Mono, "Monophonic: vocals, bass, solo instruments (one note at a time)"},
                                 M{ynot::StretchMode::Poly, "Polyphonic: chords, pads, keys, full mixes"},
                                 M{ynot::StretchMode::Slicing, "Slicing: drums and percussion (hits stay sharp)"},
                                 M{ynot::StretchMode::Rhythmic, "Rhythmic: rhythm guitar, keys and other loops"},
                                 M{ynot::StretchMode::Varispeed, "Speed (FX): speed and pitch together, like tape"},
                                 M{ynot::StretchMode::Granular, "Granular (FX): stuttery tape-chop texture, pitch kept"}})
            m.addItem(label, true, md == mode, [this, &session, c, cur, clipMode, md = md] {
                session.setDefaultStretchMode(md);
                if (clipMode && *clipMode != md) owner_.stretchClip(c.trackId, c.clipId, cur, md);  // re-render
            });
        m.addSectionHeader("Length (of the original)");
        for (double r : {0.5, 2.0 / 3.0, 0.75, 1.25, 1.5, 2.0}) {
            const auto pct = juce::String(static_cast<int>(std::lround(r * 100))) + "%";
            const char* hint = r < 0.51 ? "  (double speed)" : r > 1.99 ? "  (half speed)" : "";
            m.addItem(pct + hint, true, std::abs(r - cur) < 1e-3,
                      [this, c, r, mode] { owner_.stretchClip(c.trackId, c.clipId, r, mode); });
        }
        m.addItem("Fit to whole bars", [this, c, mode] {
            if (const auto* x = audioClip(c.trackId, c.clipId))
                owner_.stretchClip(c.trackId, c.clipId, ynot::ratioToFitBars(owner_.session_.project(), *x), mode);
        });
        m.addItem("Match tempo...", [this, c, mode] { owner_.matchTempoDialog(c.trackId, c.clipId, mode); });
        m.addItem("Custom...", [this, c, mode, cur] { owner_.customStretchDialog(c.trackId, c.clipId, mode, cur); });
        m.addSeparator();
        m.addItem("Reset to original length", clipMode.has_value(), false,
                  [this, c, mode] { owner_.stretchClip(c.trackId, c.clipId, 1.0, mode); });
        m.addItem("Tip: Option-drag (Alt on Windows) the clip's right edge", false, false, [] {});
        return m;
    }

    // Long-press = context menu on touch screens.
    void timerCallback() override {
        stopTimer();
        if (drag_.mode == DragMode::None || drag_.moved) return;
        drag_.mode = DragMode::None;
        showMenu(longPressAt_);
    }

    void startPinch() {
        stopTimer();
        auto it = touches_.begin();
        auto a = it->second, b = (++it)->second;
        drag_ = {};
        drag_.mode = DragMode::Pinch;
        drag_.pinchStartDist = std::max(1.0, static_cast<double>(a.getDistanceFrom(b)));
        drag_.pinchStartPpb = owner_.pixelsPerBeat_;
        drag_.pinchStartScroll = owner_.scrollBeat_;
        drag_.pinchAnchorX = (a.x + b.x) / 2.0;
        repaint();
    }

    void updatePinch() {
        if (touches_.size() < 2) return;
        auto it = touches_.begin();
        auto a = it->second, b = (++it)->second;
        const double dist = std::max(1.0, static_cast<double>(a.getDistanceFrom(b)));
        const double centre = (a.x + b.x) / 2.0;
        // Keep the beat under the fingers' starting midpoint under their current midpoint.
        const double anchorBeat = drag_.pinchStartScroll + (drag_.pinchAnchorX - owner_.laneX0()) / drag_.pinchStartPpb;
        owner_.pixelsPerBeat_ = std::clamp(drag_.pinchStartPpb * dist / drag_.pinchStartDist, kMinPixelsPerBeat, kMaxPixelsPerBeat);
        owner_.scrollBeat_ = std::max(0.0, anchorBeat - (centre - owner_.laneX0()) / owner_.pixelsPerBeat_);
        owner_.repaint();
    }

    ArrangeView& owner_;
    std::vector<std::unique_ptr<TrackHeader>> headers_;
    Drag drag_;
    std::map<int, juce::Point<float>> touches_;
    juce::Point<float> longPressAt_;
    std::optional<juce::Point<float>> dropHint_;
    bool regionOverPanel_ = false;
};

// ============================================================== ArrangeView

ArrangeView::ArrangeView(Session& session, JucePluginHost& host, const Theme& theme)
    : session_(session), host_(host), theme_(theme) {
    ruler_ = std::make_unique<Ruler>(*this);
    lanes_ = std::make_unique<Lanes>(*this);
    addAndMakeVisible(*ruler_);
    viewport_.setViewedComponent(lanes_.get(), false);
    viewport_.setScrollBarsShown(true, false);
    addAndMakeVisible(viewport_);
    // Up/down arrows on the right of the tracks: scroll a track at a time (hold to keep going).
    for (auto* b : {&scrollUp_, &scrollDown_}) {
        b->setRepeatSpeed(350, 90);
        b->setMouseClickGrabsKeyboardFocus(false);
        addAndMakeVisible(*b);
    }
    scrollUp_.setTooltip("Scroll up");
    scrollDown_.setTooltip("Scroll down");
    // Zoom sliders.
    for (auto* z : {&zoomH_, &zoomV_}) {
        z->setSliderStyle(juce::Slider::LinearHorizontal);
        z->setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        z->setMouseClickGrabsKeyboardFocus(false);
        z->setWantsKeyboardFocus(false);
        z->setColour(juce::Slider::trackColourId, theme_.primary.withAlpha(0.6f));
        z->setColour(juce::Slider::thumbColourId, theme_.text);
        z->setColour(juce::Slider::backgroundColourId, theme_.surfaceRaised);
        addAndMakeVisible(*z);
    }
    zoomH_.setRange(std::log(kMinPixelsPerBeat), std::log(kMaxPixelsPerBeat), 0.001);
    zoomH_.setTooltip("Horizontal zoom (time): drag right to zoom in. Also Cmd+scroll or pinch");
    zoomH_.onValueChange = [this] {
        const double want = std::exp(zoomH_.getValue());
        if (std::abs(want - pixelsPerBeat_) > 1e-6) zoomAround(laneX0(), want / pixelsPerBeat_);
    };
    zoomH_.setDoubleClickReturnValue(true, std::log(60.0));
    zoomV_.setRange(kMinTrackHeight, kMaxTrackHeight, 1);
    zoomV_.setTooltip("Vertical zoom: every track's height (bigger waveforms). Drag a track's bottom edge for just one");
    zoomV_.onValueChange = [this] { setAllTrackHeights(static_cast<int>(zoomV_.getValue())); };
    for (auto [l, t] : {std::pair<juce::Label*, const char*>{&zoomHIcon_, "Width"}, {&zoomVIcon_, "Height"}}) {
        l->setText(t, juce::dontSendNotification);
        l->setFont(juce::FontOptions(11.f));
        l->setJustificationType(juce::Justification::centred);
        l->setColour(juce::Label::textColourId, theme_.textMuted);
        l->setInterceptsMouseClicks(false, false);
        addAndMakeVisible(*l);
    }
    syncZoomSliders();
    scrollUp_.onClick = [this] { scrollTracks(-1); };
    scrollDown_.onClick = [this] { scrollTracks(1); };
    setWantsKeyboardFocus(true);
    startTimerHz(30);  // playhead
}

ArrangeView::~ArrangeView() { viewport_.setViewedComponent(nullptr, false); }

void ArrangeView::setLayout(const ynot::LayoutDecision& layout) {
    layout_ = layout;
    resized();
}

double ArrangeView::tickToX(int64_t tick) const {
    return laneX0() + (ticksToBeats(tick) - scrollBeat_) * pixelsPerBeat_;
}

int64_t ArrangeView::xToTick(double x) const {
    const double beat = scrollBeat_ + (x - laneX0()) / pixelsPerBeat_;
    return std::max<int64_t>(0, static_cast<int64_t>(std::llround(beat * ynot::kTicksPerQuarter)));
}

void ArrangeView::setSnap(int64_t ticks) {
    snap_ = ticks;
    snapUnit_ = 0;
    if (session_.hasProject() && ticks > 0)
        snapUnit_ = ticks == session_.project().barTicks() ? 1 : ticks == session_.project().beatTicks() ? 2 : 0;
    repaint();
}

int64_t ArrangeView::snap() const {
    if (snapUnit_ && session_.hasProject()) return snapUnit_ == 1 ? session_.project().barTicks() : session_.project().beatTicks();
    return snap_;
}

juce::String ArrangeView::snapName(int64_t t, const ynot::Project& p) {
    if (t == 0) return "Smart";
    if (t < 0) return "Off";
    if (t == p.barTicks()) return "Bar";
    if (t == p.beatTicks()) return "Beat";
    return noteValueName(t);
}

// "1/8", "1/8T" (triplet), "1/8." (dotted), else ticks.
juce::String ArrangeView::noteValueName(int64_t t) {
    const int64_t q = ynot::kTicksPerQuarter;
    for (int n : {1, 2, 4, 8, 16, 32, 64}) {
        const int64_t base = q * 4 / n;
        const juce::String name = "1/" + juce::String(n);
        if (t == base) return name;
        if (t * 3 == base * 2) return name + "T";
        if (t * 2 == base * 3) return name + ".";
    }
    return juce::String(t) + " ticks";
}

std::vector<int64_t> ArrangeView::snapChoices(const ynot::Project& p) {
    const int64_t q = ynot::kTicksPerQuarter;
    std::vector<int64_t> v = {0, p.barTicks(), p.beatTicks()};
    auto add = [&](int64_t t) {
        if (t > 0 && std::find(v.begin(), v.end(), t) == v.end()) v.push_back(t);
    };
    for (int n : {1, 2, 4, 8, 16, 32, 64}) add(q * 4 / n);              // straight
    for (int n : {2, 4, 8, 16}) add(q * 4 / n * 3 / 2);                  // dotted
    for (int n : {2, 4, 8, 16, 32}) add(q * 4 / n * 2 / 3);              // triplets
    v.push_back(-1);
    return v;
}

int64_t ArrangeView::gridTicks() const {
    if (snap_ < 0) return 0;  // Snap off
    if (snap_ > 0) return snap();
    // Smart: the finest grid that follows the time signature's own beat (in 6/8: eighths, then
    // the dotted-quarter pulse) whose lines stay at least ~12 px apart.
    const auto& p = session_.project();
    const int64_t beat = p.beatTicks(), bar = p.barTicks();
    const bool compound = p.timeSigDenominator >= 8 && p.timeSigNumerator % 3 == 0 && p.timeSigNumerator > 3;
    std::vector<int64_t> steps = {beat / 16, beat / 8, beat / 4, beat / 2, beat};
    if (compound) steps.push_back(beat * 3);
    steps.push_back(bar);
    for (const int64_t t : steps) {
        if (t <= 0) continue;
        const double px = pixelsPerBeat_ * static_cast<double>(t) / static_cast<double>(ynot::kTicksPerQuarter);
        if (px >= 12) return t;
    }
    return bar;
}

void ArrangeView::zoomAround(double x, double factor) {
    const double beatAtX = scrollBeat_ + (x - laneX0()) / pixelsPerBeat_;
    pixelsPerBeat_ = std::clamp(pixelsPerBeat_ * factor, kMinPixelsPerBeat, kMaxPixelsPerBeat);
    scrollBeat_ = std::max(0.0, beatAtX - (x - laneX0()) / pixelsPerBeat_);
    repaint();
}

void ArrangeView::scrollByPixels(double dx) {
    scrollBeat_ = std::max(0.0, scrollBeat_ + dx / pixelsPerBeat_);
    repaint();
}

void ArrangeView::refresh() {
    if (ruler_->getHeight() != kRulerHeight + markerRowHeight() + (session_.shownChords().empty() ? 0 : kChordRowHeight)) resized();
    // Drop waveform caches for media no longer in the project.
    for (auto it = peaks_.begin(); it != peaks_.end();)
        it = session_.project().findMedia(it->first) ? std::next(it) : peaks_.erase(it);
    selectedTracks_.erase(std::remove_if(selectedTracks_.begin(), selectedTracks_.end(),
                                         [this](const std::string& id) {
                                             return !session_.hasProject() || !session_.project().findTrack(id);
                                         }),
                          selectedTracks_.end());
    if (!session_.hasProject()) selected_ = {};
    else if (!ynot::findClip(session_.project(), selected_.trackId, selected_.clipId)) selected_ = {};
    selection_.erase(std::remove_if(selection_.begin(), selection_.end(),
                                    [this](const ClipKey& k) {
                                        return !session_.hasProject() ||
                                               !ynot::findClip(session_.project(), k.trackId, k.clipId);
                                    }),
                     selection_.end());
    if (selected_.clipId.empty() && !selection_.empty()) selected_ = selection_.back();
    resized();
    repaint();
}

void ArrangeView::resized() {
    const int target = static_cast<int>(std::max(layout_.minTouchTargetDp, 32.0));
    // Phones and narrow windows put the lane under the track header (full-width lanes).
    stacked_ = layout_.layout == ynot::LayoutClass::Compact || getWidth() < kStackBelowWidth;
    headerWidth_ = std::clamp(getWidth() / 3, 300, 440);
    rowHeight_ = stacked_ ? target + 12 : std::max(target * 2 + 12, 72);
    laneHeight_ = stacked_ ? std::max(target + 16, 56) : rowHeight_;
    auto r = getLocalBounds();
    ruler_->setBounds(r.removeFromTop(kRulerHeight + markerRowHeight() + (session_.shownChords().empty() ? 0 : kChordRowHeight)));
    viewport_.setBounds(r);
    // Set twice: the first call may toggle the vertical scrollbar, changing the visible width.
    lanes_->setSize(viewport_.getMaximumVisibleWidth(), std::max(lanes_->contentHeight(), r.getHeight()));
    lanes_->setSize(viewport_.getMaximumVisibleWidth(), std::max(lanes_->contentHeight(), r.getHeight()));
    if (session_.hasProject()) lanes_->syncHeaders();
    // The scroll arrows sit at the right edge of the tracks, at the top and the bottom.
    const int aw = 22;
    scrollUp_.setBounds(r.getRight() - aw - (viewport_.isVerticalScrollBarShown() ? viewport_.getScrollBarThickness() : 0) - 2,
                        r.getY() + 2, aw, aw);
    scrollDown_.setBounds(scrollUp_.getX(), r.getBottom() - aw - 2, aw, aw);
    scrollUp_.toFront(false);
    scrollDown_.toFront(false);
    // Zoom sliders: top right, over the ruler's empty end.
    auto z = ruler_->getBounds().removeFromRight(2 * (44 + 110) + 10).removeFromTop(22).translated(-8, 1 + markerRowHeight());
    zoomHIcon_.setBounds(z.removeFromLeft(44));
    zoomH_.setBounds(z.removeFromLeft(110));
    z.removeFromLeft(10);
    zoomVIcon_.setBounds(z.removeFromLeft(44));
    zoomV_.setBounds(z.removeFromLeft(110));
    for (juce::Component* c : std::initializer_list<juce::Component*>{&zoomHIcon_, &zoomH_, &zoomVIcon_, &zoomV_}) c->toFront(false);
    syncZoomSliders();
}

void ArrangeView::syncZoomSliders() {
    if (!zoomH_.isMouseButtonDown()) zoomH_.setValue(std::log(pixelsPerBeat_), juce::dontSendNotification);
    if (!zoomV_.isMouseButtonDown()) {
        int h = rowHeight_;
        if (session_.hasProject() && !session_.project().tracks.empty()) h = trackHeight(session_.project().tracks.front().id);
        zoomV_.setValue(h, juce::dontSendNotification);
    }
}

void ArrangeView::paint(juce::Graphics& g) { g.fillAll(theme_.background); }

void ArrangeView::timerCallback() {
    if (!session_.hasProject()) return;
    syncZoomSliders();  // pinch, Cmd+scroll and Z zoom move the sliders too
    // Follow the playhead while playing (paused for 3 s after the user scrolls by hand).
    const bool userRecently = juce::Time::getMillisecondCounterHiRes() - userScrolledAt_ < 3000;
    if (session_.isPlaying() && follow_ != FollowMode::Off && !userRecently) {
        const double laneW = getWidth() - laneX0();
        const double playBeat = static_cast<double>(session_.positionTick()) / ynot::kTicksPerQuarter;
        if (follow_ == FollowMode::Continuous) {
            // The playhead sits a quarter of the way in; the song slides past it.
            const double want = std::max(0.0, playBeat - laneW * 0.25 / pixelsPerBeat_);
            const double jump = std::abs(want - scrollBeat_) * pixelsPerBeat_;
            scrollBeat_ = jump > laneW * 0.5 ? want : scrollBeat_ + (want - scrollBeat_) * 0.5;  // loop jumps: at once
        } else {
            const double x = tickToX(session_.positionTick());
            if (x > getWidth() - 40 || x < laneX0())
                scrollBeat_ = std::max(0.0, playBeat - laneW * 0.05 / pixelsPerBeat_);
        }
    }
    ruler_->repaint();
    lanes_->repaint();
}

const std::vector<std::pair<float, float>>* ArrangeView::peaksFor(const std::string& mediaId) {
    auto it = peaks_.find(mediaId);
    if (it != peaks_.end()) return &it->second;
    const auto* audio = session_.mediaAudio(mediaId);
    if (!audio) return nullptr;
    std::vector<std::pair<float, float>> v;
    const int64_t frames = audio->frames();
    v.reserve(static_cast<size_t>(frames / 256 + 1));
    for (int64_t f = 0; f < frames; f += 256) {
        float lo = 0, hi = 0;
        for (int64_t i = f; i < std::min(frames, f + 256); ++i)
            for (int c = 0; c < audio->channels; ++c) {
                const float s = audio->samples[static_cast<size_t>(i * audio->channels + c)];
                lo = std::min(lo, s);
                hi = std::max(hi, s);
            }
        v.emplace_back(lo, hi);
    }
    return &(peaks_[mediaId] = std::move(v));
}

bool ArrangeView::splitSelectedAtPlayhead() {
    if (!hasSelection()) return false;
    auto sel = selected_;
    bool ok = false;
    const int64_t at = session_.positionTick();
    session_.edit([&](ynot::Project& p) { ok = ynot::splitClip(p, sel.trackId, sel.clipId, at).has_value(); });
    return ok;
}


bool ArrangeView::sliceAtPlayheadOnTheFly() {
    if (!session_.hasProject()) return false;
    if (hasSelection()) return splitSelectedAtPlayhead();
    // Nothing selected: the selected track's region under the playhead.
    const int64_t at = session_.positionTick();
    const auto* t = session_.project().findTrack(focusedTrackId());
    if (!t) return false;
    std::string clip;
    for (const auto& c : t->audioClips)
        if (at > c.startTick && at < c.startTick + c.lengthTick) clip = c.id;
    for (const auto& c : t->midiClips)
        if (at > c.startTick && at < c.startTick + c.lengthTick) clip = c.id;
    if (clip.empty()) return false;
    bool ok = false;
    const auto tid = t->id;
    session_.edit([&](ynot::Project& p) { ok = ynot::splitClip(p, tid, clip, at).has_value(); });
    return ok;
}

void ArrangeView::showTrackMenu(const std::string& trackId, juce::Component* target) {
    const auto* t = session_.project().findTrack(trackId);
    if (!t) return;
    const ynot::Track track = *t;  // snapshot: the menu outlives this call
    auto& session = session_;
    auto& host = host_;
    juce::PopupMenu m;
    m.addSectionHeader(track.name);

    auto pluginItems = [&](const ynot::PluginInstance& pl, bool isInstrument) {
        juce::PopupMenu sub;
        const bool builtin = pl.format == ynot::PluginFormat::Builtin;
        if (pl.uid == ynot::kBuiltinTune)
            sub.addItem("Open Ynot Tune...", [this, tid = track.id, pid = pl.id] {
                TunePanel::show(session_, theme_, tid, pid);
            });
        else
            sub.addItem("Open window (or double-click its slot)", [this, id = pl.id] { openPluginWindow(session_, theme_, id); });
        if (!isInstrument) sub.addSubMenu("Channels", pluginChannelsMenu(session_, pl.id));
        sub.addItem("Bypass", true, pl.bypassed, [&session, tid = track.id, pid = pl.id, b = pl.bypassed] {
            session.edit([&](ynot::Project& p) { ynot::setPluginBypassed(p, tid, pid, !b); });
        });
        if (!isInstrument) {
            int index = 0;
            for (size_t i = 0; i < track.inserts.size(); ++i)
                if (track.inserts[i].id == pl.id) index = static_cast<int>(i);
            sub.addItem("Move up", index > 0, false, [&session, tid = track.id, pid = pl.id, index] {
                session.edit([&](ynot::Project& p) { ynot::moveInsert(p, tid, pid, index - 1); });
            });
            sub.addItem("Move down", index + 1 < static_cast<int>(track.inserts.size()), false,
                        [&session, tid = track.id, pid = pl.id, index] {
                            session.edit([&](ynot::Project& p) { ynot::moveInsert(p, tid, pid, index + 1); });
                        });
        }
        sub.addSeparator();
        sub.addItem("Remove", [&session, tid = track.id, pid = pl.id] {
            session.edit([&](ynot::Project& p) { ynot::removePlugin(p, tid, pid); });
        });
        return sub;
    };

    if (track.kind == ynot::TrackKind::Instrument) {
        if (track.instrument && track.instrument->uid == ynot::kBuiltinSampler)
            m.addItem("Open Ynot Sampler...", [this, tid = track.id] { if (onOpenSampler) onOpenSampler(tid); });
        if (track.instrument)
            m.addSubMenu("Instrument: " + juce::String(track.instrument->name), pluginItems(*track.instrument, true));
        PluginSelectorOptions io;
        io.instruments = true;
        auto choose = pluginSelectorMenu(host, io, [this, &session, tid = track.id](const ynot::PluginInstance& pl) {
            session.edit([&](ynot::Project& p) { ynot::setInstrument(p, tid, pl); });
            if (pl.uid == ynot::kBuiltinSampler && onOpenSampler) onOpenSampler(tid);
            else openPluginWindowSoon(session_, theme_, pl.id);
        });
        m.addSubMenu(track.instrument ? "Change instrument" : "Choose instrument", choose);
        m.addSeparator();
    }

    if (!track.inserts.empty()) {
        m.addSectionHeader("Effects");
        for (const auto& pl : track.inserts)
            m.addSubMenu(juce::String(pl.name) + (pl.bypassed ? " (off)" : ""), pluginItems(pl, false));
    }
    if (track.kind == ynot::TrackKind::Audio)
        m.addItem("Import audio here (at the playhead)...", [this, tid = track.id] {
            if (onImportRequest) onImportRequest(tid);
        });
    auto addFx = pluginSelectorMenu(host, {}, [this, &session, tid = track.id](const ynot::PluginInstance& pl) {
        session.edit([&](ynot::Project& p) { ynot::addInsert(p, tid, pl); });
        openPluginWindowSoon(session_, theme_, pl.id);  // Tune opens its own panel
    });
    m.addSubMenu("Add effect", addFx);
    addRoutingItems(m, session, track);
    m.addSeparator();

    if (auto* header = dynamic_cast<TrackHeader*>(target))
        m.addItem(track.frozen ? "Unfreeze" : "Freeze", track.frozen || header->canFreeze(), false,
                  [safe = juce::Component::SafePointer<TrackHeader>(header)] {
                      if (safe) safe->triggerFreeze();
                  });
    {
        juce::PopupMenu colours;
        for (const auto& hex : ynot::trackPalette()) {
            const auto c = Theme::hex(hex);
            juce::PopupMenu::Item item("   ");
            item.colour = c;
            item.isTicked = track.color == hex;
            item.action = [&session, tid = track.id, hex] {
                session.edit([&](ynot::Project& p) { if (auto* t2 = p.findTrack(tid)) t2->color = hex; });
            };
            item.text = juce::String(juce::CharPointer_UTF8("\xe2\x96\xa0\xe2\x96\xa0\xe2\x96\xa0  ")) + juce::String(hex);
            colours.addItem(std::move(item));
        }
        m.addSubMenu("Colour", colours);
    }
    m.addItem("Rename...", [this, tid = track.id, name = track.name] { renameTrackDialog(tid, name); });
    if (track.kind == ynot::TrackKind::Instrument)
        m.addSubMenu("Transpose track" + juce::String(track.transpose ? " [" + juce::String(track.transpose > 0 ? "+" : "") + juce::String(track.transpose) + "]" : ""),
                     transposeMenu(track.transpose, [this, tid = track.id](int v) {
                         session_.edit([&](ynot::Project& p) {
                             if (auto* t = p.findTrack(tid)) t->transpose = v;
                         });
                     }));
    m.addItem("Delete track", [&session, tid = track.id] {
        session.edit([&](ynot::Project& p) { ynot::removeTrack(p, tid); });
    });
    m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(target));
}

void ArrangeView::renameTrackDialog(const std::string& trackId, const std::string& current) {
    auto* w = new juce::AlertWindow("Rename track", {}, juce::MessageBoxIconType::NoIcon);
    w->addTextEditor("name", current);
    w->addButton("Rename", 1, juce::KeyPress(juce::KeyPress::returnKey));
    w->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    juce::Component::SafePointer<ArrangeView> safe(this);
    w->enterModalState(true, juce::ModalCallbackFunction::create([safe, w, trackId](int result) {
        if (result == 1 && safe) {
            const auto name = w->getTextEditorContents("name").trim().toStdString();
            safe->session_.edit([&](ynot::Project& p) { ynot::renameTrack(p, trackId, name); });
        }
    }), true);
}

void ArrangeView::stretchClip(const std::string& trackId, const std::string& clipId, double ratio,
                              ynot::StretchMode mode) {
    session_.setDefaultStretchMode(mode);
    session_.stretchClip(trackId, clipId, ratio, mode, [](const juce::String& err) {
        if (err.isNotEmpty())
            juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Time stretch", err);
    });
}

bool ArrangeView::isTrackSelected(const std::string& id) const {
    return std::find(selectedTracks_.begin(), selectedTracks_.end(), id) != selectedTracks_.end();
}

void ArrangeView::setSelectedTracks(std::vector<std::string> ids) {
    selectedTracks_ = std::move(ids);
    lanes_->repaint();
    for (auto* c : lanes_->getChildren()) c->repaint();
}

void ArrangeView::selectTrackClick(const std::string& id, bool toggle, bool range) {
    if (!session_.hasProject()) return;
    auto sel = selectedTracks_;
    if (toggle) {
        auto it = std::find(sel.begin(), sel.end(), id);
        if (it != sel.end()) sel.erase(it);
        else sel.push_back(id);
    } else if (range) {
        const auto ordered = session_.project().orderedTracks();
        int a = -1, b = -1;
        for (size_t i = 0; i < ordered.size(); ++i) {
            if (ordered[i]->id == focusedTrackId()) a = static_cast<int>(i);
            if (ordered[i]->id == id) b = static_cast<int>(i);
        }
        if (a < 0) a = b;
        sel.clear();
        for (int i = std::min(a, b); i <= std::max(a, b) && i >= 0; ++i) sel.push_back(ordered[static_cast<size_t>(i)]->id);
    } else if (!isTrackSelected(id)) {
        sel = {id};  // clicking one of several selected keeps them, so they can be dragged together
    }
    setSelectedTracks(sel);
    if (!range || !isTrackSelected(focusedTrackId())) focusTrack(id);
}

bool ArrangeView::moveSelectedTracks(int rows) {
    if (!session_.hasProject()) return false;
    auto ids = selectedTracks_;
    if (ids.empty() && !focusedTrackId().empty()) ids = {focusedTrackId()};
    if (ids.empty()) return false;
    bool moved = false;
    session_.edit([&](ynot::Project& p) { moved = ynot::nudgeTracks(p, ids, rows); });
    refresh();
    return moved;
}

bool ArrangeView::moveSelectedTracksTo(int toIndex) {
    if (!session_.hasProject() || selectedTracks_.empty()) return false;
    bool moved = false;
    const auto ids = selectedTracks_;
    session_.edit([&](ynot::Project& p) { moved = ynot::moveTracks(p, ids, toIndex); });
    refresh();
    return moved;
}

int ArrangeView::trackDropIndex() const {
    // Among the tracks that aren't moving: how many sit above the drop point.
    int idx = 0;
    for (const auto& r : lanes_->rows()) {
        if (isTrackSelected(r.track->id)) continue;
        if (static_cast<float>(r.header.getCentreY()) < trackDropY_) ++idx;
    }
    return idx;
}

void ArrangeView::finishTrackDrag() {
    if (trackDropY_ < 0) return;
    const int idx = trackDropIndex();
    trackDropY_ = -1;
    if (selectedTracks_.empty()) setSelectedTracks({focusedTrackId()});
    if (moveSelectedTracksTo(idx) && onMessage)
        onMessage(juce::String(static_cast<int>(selectedTracks_.size())) + (selectedTracks_.size() == 1 ? " track moved" : " tracks moved"));
    lanes_->repaint();
}

bool ArrangeView::moveSelectionAcrossTracks(int rows) {
    if (!session_.hasProject() || selection_.empty()) return false;
    auto refs = selectionRefs();
    bool ok = false;
    session_.edit([&](ynot::Project& p) { ok = ynot::moveClipsAcross(p, refs, 0, rows); });
    setSelection(refs);
    return ok;
}

int ArrangeView::trackHeight(const std::string& id) const {
    if (auto it = trackHeights_.find(id); it != trackHeights_.end()) return it->second;
    return rowHeight_;
}

void ArrangeView::setTrackHeight(const std::string& id, int h) {
    trackHeights_[id] = std::clamp(h, kMinTrackHeight, kMaxTrackHeight);
    resized();
    repaint();
}

void ArrangeView::setAllTrackHeights(int h) {
    h = std::clamp(h, kMinTrackHeight, kMaxTrackHeight);
    if (session_.hasProject())
        for (const auto& t : session_.project().tracks) trackHeights_[t.id] = h;
    resized();
    repaint();
}

void ArrangeView::scrollTracks(int dir) {
    const int step = std::max(40, rowHeight_ + 2);
    const auto pos = viewport_.getViewPosition();
    viewport_.setViewPosition(pos.x, std::max(0, pos.y + dir * step));
}

void ArrangeView::setMood(const std::optional<ynot::MoodFrame>& frame) {
    const bool was = mood_.has_value();
    mood_ = frame;
    if (frame || was) lanes_->repaint();
}

juce::File ArrangeView::regionToFile(const std::string& trackId, const std::string& clipId) {
    const auto& p = session_.project();
    const auto* t = p.findTrack(trackId);
    if (!t) return {};
    const auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("Ynot Regions");
    dir.createDirectory();
    const auto base = juce::File::createLegalFileName(juce::String(t->name) + " " + juce::String(p.name));
    for (const auto& c : t->midiClips)
        if (c.id == clipId) {
            const auto out = dir.getNonexistentChildFile(base, ".mid");
            return writeMidiFile(c, p.tempoAt(c.startTick), out) ? out : juce::File();
        }
    auto* media = session_.mediaProvider();
    if (!media) return {};
    const auto audio = ynot::regionAudio(p, *media, trackId, clipId);
    if (!audio || audio->frames() <= 0) return {};
    const auto out = dir.getNonexistentChildFile(base, ".wav");
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> os(new juce::FileOutputStream(out));
    std::unique_ptr<juce::AudioFormatWriter> w(wav.createWriterFor(os.get(), audio->sampleRate, static_cast<unsigned>(audio->channels), 24, {}, 0));
    if (!w) return {};
    os.release();
    juce::AudioBuffer<float> buf(audio->channels, static_cast<int>(audio->frames()));
    for (int ch = 0; ch < audio->channels; ++ch)
        for (int64_t i = 0; i < audio->frames(); ++i)
            buf.setSample(ch, static_cast<int>(i), audio->samples[static_cast<size_t>(i * audio->channels + ch)]);
    w->writeFromAudioSampleBuffer(buf, 0, buf.getNumSamples());
    return out;
}

bool ArrangeView::importMidiFile(const juce::File& f, const std::string& ontoTrackId, int64_t tick) {
    double bpm = 0;
    juce::String err;
    const auto parts = readMidiFile(f, bpm, err);
    if (parts.empty()) {
        if (onMessage) onMessage(err);
        return false;
    }
    std::vector<std::string> made;
    session_.edit([&](ynot::Project& p) { made = ynot::placeMidiParts(p, parts, tick, ontoTrackId); });
    if (onMessage)
        onMessage("Imported " + f.getFileName() + ": " + juce::String(static_cast<int>(made.size())) +
                  (made.size() == 1 ? " region" : " regions") + (bpm > 0 ? " (the file is at " + juce::String(bpm, 1) + " BPM)" : juce::String()));
    if (!made.empty()) focusTrack(made.front());
    return !made.empty();
}

void ArrangeView::focusTrack(const std::string& trackId) {
    if (focusTrack_ == trackId) return;
    focusTrack_ = trackId;
    repaint();
    if (onFocusTrackChanged) onFocusTrackChanged(trackId);
}

std::string ArrangeView::focusedTrackId() const {
    if (session_.hasProject()) {
        if (session_.project().findTrack(focusTrack_)) return focusTrack_;
        const auto ordered = session_.project().orderedTracks();
        if (!ordered.empty()) return ordered.front()->id;
    }
    return {};
}

int64_t ArrangeView::clipStartTick(const std::string& trackId, const std::string& clipId) const {
    auto span = ynot::findClip(session_.project(), trackId, clipId);
    return span ? span->startTick : 0;
}

void ArrangeView::changeTempoDialog(const std::string& trackId, const std::string& clipId) {
    const ynot::AudioClip* a = nullptr;
    if (const auto* t = session_.project().findTrack(trackId))
        for (const auto& c : t->audioClips)
            if (c.id == clipId) a = &c;
    if (!a) return;
    // The original recording's tempo: detected from the unstretched audio.
    double detected = 0;
    const std::string src = a->stretchSourceMediaId.empty() ? a->mediaId : a->stretchSourceMediaId;
    if (const auto* audio = session_.mediaAudio(src)) detected = ynot::detectTempo(*audio).bpm;
    const double ratio = ynot::clipStretchRatio(*a);
    const double songBpm = session_.project().tempoAt(a->startTick);
    const double current = detected > 0 ? detected / ratio : 0;
    auto* w = new juce::AlertWindow(
        "Change Tempo",
        detected > 0 ? "This audio was recorded at about " + juce::String(detected, 1) + " BPM" +
                           (std::abs(ratio - 1) > 1e-3 ? " (now playing at " + juce::String(current, 1) + ")" : juce::String()) +
                           ". Correct it if you know better, then choose the new tempo."
                     : juce::String("Enter the tempo this audio was recorded at, and the tempo you want."),
        juce::MessageBoxIconType::NoIcon);
    w->addTextEditor("from", detected > 0 ? juce::String(detected, 1) : juce::String(), "Original BPM");
    w->addTextEditor("to", juce::String(songBpm, 1), "New BPM (the song is " + juce::String(songBpm, 1) + ")");
    w->addComboBox("mode", {"Keep pitch: vocals and solo instruments (Monophonic)", "Keep pitch: chords and full mixes (Polyphonic)",
                            "Keep pitch: drums (Slicing)", "Keep pitch: rhythm loops (Rhythmic)",
                            "Speed and pitch together, like tape (Speed FX)", "Grainy tape-chop effect (Granular FX)"},
                   "How");
    const auto mode = ynot::clipStretchMode(*a).value_or(session_.defaultStretchMode());
    const int modeIndex = mode == ynot::StretchMode::Mono ? 0 : mode == ynot::StretchMode::Poly ? 1
                        : mode == ynot::StretchMode::Slicing ? 2 : mode == ynot::StretchMode::Rhythmic ? 3
                        : mode == ynot::StretchMode::Granular ? 5 : 4;
    w->getComboBoxComponent("mode")->setSelectedItemIndex(modeIndex);
    w->addButton("Change", 1, juce::KeyPress(juce::KeyPress::returnKey));
    w->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    juce::Component::SafePointer<ArrangeView> safe(this);
    w->enterModalState(true, juce::ModalCallbackFunction::create([safe, w, trackId, clipId](int result) {
        if (result != 1 || !safe) return;
        const double from = w->getTextEditorContents("from").retainCharacters("0123456789.").getDoubleValue();
        const double to = w->getTextEditorContents("to").retainCharacters("0123456789.").getDoubleValue();
        if (from < 20 || from > 400 || to < 20 || to > 400) {
            juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Change Tempo",
                                                   "Enter tempos between 20 and 400 BPM.");
            return;
        }
        static const ynot::StretchMode modes[] = {ynot::StretchMode::Mono, ynot::StretchMode::Poly, ynot::StretchMode::Slicing,
                                                  ynot::StretchMode::Rhythmic, ynot::StretchMode::Varispeed, ynot::StretchMode::Granular};
        const int idx = std::clamp(w->getComboBoxComponent("mode")->getSelectedItemIndex(), 0, 5);
        safe->stretchClip(trackId, clipId, from / to, modes[idx]);  // faster tempo = shorter
    }), true);
}

void ArrangeView::matchTempoDialog(const std::string& trackId, const std::string& clipId, ynot::StretchMode mode) {
    auto* w = new juce::AlertWindow("Match tempo",
                                    "What tempo was this audio recorded at? It will be stretched to play at " +
                                        juce::String(session_.project().tempoAt(clipStartTick(trackId, clipId)), 1) +
                                        " BPM.",
                                    juce::MessageBoxIconType::NoIcon);
    w->addTextEditor("bpm", "", "Original BPM");
    w->addButton("Stretch", 1, juce::KeyPress(juce::KeyPress::returnKey));
    w->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    juce::Component::SafePointer<ArrangeView> safe(this);
    w->enterModalState(true, juce::ModalCallbackFunction::create([safe, w, trackId, clipId, mode](int result) {
        if (result != 1 || !safe) return;
        const double bpm = w->getTextEditorContents("bpm").trim().getDoubleValue();
        if (bpm < 20 || bpm > 400) {
            juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Match tempo",
                                                   "Enter a tempo between 20 and 400 BPM.");
            return;
        }
        safe->stretchClip(trackId, clipId,
                          ynot::ratioForTempo(safe->session_.project(), bpm, safe->clipStartTick(trackId, clipId)), mode);
    }), true);
}

void ArrangeView::customStretchDialog(const std::string& trackId, const std::string& clipId, ynot::StretchMode mode,
                                      double currentRatio) {
    auto* w = new juce::AlertWindow("Time stretch", "New length as a percentage of the original (25 to 400).",
                                    juce::MessageBoxIconType::NoIcon);
    w->addTextEditor("pct", juce::String(currentRatio * 100.0, 1), "Percent");
    w->addButton("Stretch", 1, juce::KeyPress(juce::KeyPress::returnKey));
    w->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    juce::Component::SafePointer<ArrangeView> safe(this);
    w->enterModalState(true, juce::ModalCallbackFunction::create([safe, w, trackId, clipId, mode](int result) {
        if (result != 1 || !safe) return;
        const double pct = w->getTextEditorContents("pct").retainCharacters("0123456789.").getDoubleValue();
        if (pct < 25 || pct > 400) {
            juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Time stretch",
                                                   "Enter a length between 25% and 400%.");
            return;
        }
        safe->stretchClip(trackId, clipId, pct / 100.0, mode);
    }), true);
}

bool ArrangeView::selectedIsMidi() const {
    auto span = ynot::findClip(session_.project(), selected_.trackId, selected_.clipId);
    return span && !span->audio;
}

bool ArrangeView::deleteSelected() {
    if (!hasSelection()) return false;
    const auto refs = selectionRefs();
    clearSelection();
    session_.edit([&](ynot::Project& p) { ynot::deleteClips(p, refs); });
    return true;
}

bool ArrangeView::isSelected(const std::string& trackId, const std::string& clipId) const {
    return std::find(selection_.begin(), selection_.end(), ClipKey{trackId, clipId}) != selection_.end();
}

void ArrangeView::selectOnly(const ClipKey& k) {
    selection_ = {k};
    selected_ = k;
    focusTrack(k.trackId);
    repaint();
}

void ArrangeView::toggleSelected(const ClipKey& k) {
    auto it = std::find(selection_.begin(), selection_.end(), k);
    if (it != selection_.end()) {
        selection_.erase(it);
        selected_ = selection_.empty() ? ClipKey{} : selection_.back();
    } else {
        selection_.push_back(k);
        selected_ = k;
    }
    repaint();
}

void ArrangeView::setSelection(const std::vector<ynot::ClipRef>& refs) {
    selection_.clear();
    for (const auto& r : refs) selection_.push_back({r.trackId, r.clipId});
    selected_ = selection_.empty() ? ClipKey{} : selection_.back();
    repaint();
}

std::vector<ynot::ClipRef> ArrangeView::selectionRefs() const {
    std::vector<ynot::ClipRef> out;
    for (const auto& k : selection_) out.push_back({k.trackId, k.clipId});
    return out;
}

void ArrangeView::selectAll() {
    std::vector<ynot::ClipRef> all;
    if (session_.hasProject())
        for (const auto& t : session_.project().tracks) {
            for (const auto& c : t.audioClips) all.push_back({t.id, c.id});
            for (const auto& c : t.midiClips) all.push_back({t.id, c.id});
        }
    setSelection(all);
}

void ArrangeView::clearSelection() {
    selection_.clear();
    selected_ = {};
    repaint();
}

bool ArrangeView::copySelection() {
    if (selection_.empty()) return false;
    clipboard_ = ynot::copyClips(session_.project(), selectionRefs());
    return !clipboard_.empty();
}

bool ArrangeView::cutSelection() {
    return copySelection() && deleteSelected();
}

bool ArrangeView::paste() {
    if (clipboard_.empty()) return false;
    std::vector<ynot::ClipRef> pasted;
    const int64_t at = session_.positionTick();
    session_.edit([&](ynot::Project& p) { pasted = ynot::pasteClips(p, clipboard_, at); });
    setSelection(pasted);
    return !pasted.empty();
}

bool ArrangeView::duplicateSelection() {
    if (selection_.empty()) return false;
    std::vector<ynot::ClipRef> copies;
    const auto refs = selectionRefs();
    session_.edit([&](ynot::Project& p) { copies = ynot::duplicateClips(p, refs); });
    setSelection(copies);
    return !copies.empty();
}

// ------------------------------------------------------------ automation

void ArrangeView::setAutomationVisible(bool on) {
    showAutomation_ = on;
    if (onMessage)
        onMessage(on ? "Automation: click a lane to add points, drag to move, Option-click to delete, "
                       "right-click to pick Volume, Pan or a plugin setting. A hides it."
                     : "Automation hidden");
    repaint();
}

std::string ArrangeView::automationTarget(const std::string& trackId) const {
    auto it = autoTarget_.find(trackId);
    if (it != autoTarget_.end()) return it->second;
    // Show what the track already automates, else its volume.
    if (const auto* t = session_.project().findTrack(trackId); t && !t->automation.empty())
        return t->automation.front().target;
    return "track.gainDb";
}

void ArrangeView::setAutomationTarget(const std::string& trackId, const std::string& target) {
    autoTarget_[trackId] = target;
    repaint();
}

juce::String ArrangeView::automationTargetName(const std::string& trackId, const std::string& target) const {
    if (target == "track.gainDb") return "Volume";
    if (target == "track.pan") return "Pan";
    if (target.rfind("plugin:", 0) == 0) {
        const auto rest = target.substr(7);
        const auto colon = rest.find(':');
        const auto pid = rest.substr(0, colon), param = colon == std::string::npos ? "" : rest.substr(colon + 1);
        if (const auto* t = session_.project().findTrack(trackId)) {
            auto named = [&](const ynot::PluginInstance& pl) { return juce::String(pl.name) + ": " + juce::String(param); };
            if (t->instrument && t->instrument->id == pid) return named(*t->instrument);
            for (const auto& fx : t->inserts)
                if (fx.id == pid) return named(fx);
        }
    }
    return juce::String(target);
}

namespace {
// Settings of the built-in effects that take a 0..1 value.
std::vector<std::pair<std::string, std::string>> builtinParams(const std::string& uid) {
    if (uid == ynot::kBuiltinReverb) return {{"mix", "Mix"}, {"size", "Size"}, {"damping", "Damping"}, {"width", "Width"}};
    if (uid == ynot::kBuiltinDelay) return {{"mix", "Mix"}, {"feedback", "Feedback"}, {"tone", "Tone"}};
    return {};
}
}  // namespace

void ArrangeView::showAutomationMenu(const std::string& trackId) {
    const auto* t = session_.project().findTrack(trackId);
    if (!t) return;
    juce::PopupMenu m;
    const auto current = automationTarget(trackId);
    juce::Component::SafePointer<ArrangeView> safe(this);
    auto item = [&](juce::PopupMenu& menu, const juce::String& label, const std::string& target) {
        const bool has = t->lane(target) != nullptr;
        menu.addItem(label + (has ? "  *" : ""), true, current == target, [safe, trackId, target] {
            if (safe) safe->setAutomationTarget(trackId, target);
        });
    };
    m.addSectionHeader("Show automation for " + juce::String(t->name));
    item(m, "Volume", "track.gainDb");
    item(m, "Pan", "track.pan");
    std::vector<const ynot::PluginInstance*> plugins;
    if (t->instrument) plugins.push_back(&*t->instrument);
    for (const auto& fx : t->inserts) plugins.push_back(&fx);
    for (const auto* pl : plugins) {
        auto params = pl->format == ynot::PluginFormat::Builtin ? builtinParams(pl->uid)
                                                                : host_.pluginParameters(pl->id);
        if (params.empty()) continue;
        juce::PopupMenu sub;
        for (const auto& [id, name] : params) item(sub, name, "plugin:" + pl->id + ":" + id);
        m.addSubMenu(pl->name, sub);
    }
    m.addSeparator();
    m.addItem("Delete all " + automationTargetName(trackId, current) + " points", t->lane(current) != nullptr, false,
              [safe, trackId, current] {
                  if (safe) safe->session_.edit([&](ynot::Project& p) { ynot::clearAutomation(p, trackId, current); });
              });
    m.addItem("Hide automation (A)", [safe] { if (safe) safe->setAutomationVisible(false); });
    m.showMenuAsync(juce::PopupMenu::Options().withMousePosition());
}

// ------------------------------------------------------------ Logic-style region commands

const char* ArrangeView::toolName(Tool t) {
    switch (t) {
        case Tool::Pointer: return "Pointer";
        case Tool::Pencil: return "Pencil";
        case Tool::Eraser: return "Eraser";
        case Tool::Scissors: return "Scissors";
        case Tool::Glue: return "Glue";
        case Tool::Mute: return "Mute";
        case Tool::Fade: return "Fade";
    }
    return "Pointer";
}

void ArrangeView::setTool(Tool t) {
    if (tool_ == t) return;
    tool_ = t;
    lanes_->setMouseCursor(t == Tool::Pointer ? juce::MouseCursor::NormalCursor
                           : t == Tool::Scissors || t == Tool::Pencil ? juce::MouseCursor::CrosshairCursor
                                                                      : juce::MouseCursor::PointingHandCursor);
    if (onToolChanged) onToolChanged();
    if (onMessage) onMessage(juce::String(toolName(t)) + " tool" + (t == Tool::Pointer ? "" : " (Esc for the Pointer)"));
    repaint();
}

int ArrangeView::markerRowHeight() const {
    if (hideMarkerTrack_) return 0;
    return showMarkerTrack_ || (session_.hasProject() && !session_.project().markers.empty()) ? kMarkerRowHeight : 0;
}

void ArrangeView::setMarkerTrackVisible(bool on) {
    showMarkerTrack_ = on;
    hideMarkerTrack_ = !on;
    resized();
    repaint();
}

void ArrangeView::addMarkerAtPlayhead() {
    if (!session_.hasProject()) return;
    hideMarkerTrack_ = false;
    const int64_t at = session_.positionTick();
    std::string id;
    session_.edit([&](ynot::Project& p) { id = ynot::addMarker(p, at); });
    resized();
    if (onMessage) onMessage("Marker added (double-click it to rename)");
}

void ArrangeView::gotoMarker(int dir) {
    if (!session_.hasProject()) return;
    const auto& p = session_.project();
    const int64_t now = session_.positionTick();
    const auto t = dir > 0 ? ynot::nextMarkerTick(p, now) : ynot::previousMarkerTick(p, now);
    if (t) session_.seekToTick(*t);
}

juce::PopupMenu ArrangeView::addSectionMenu(int64_t tick) {
    juce::PopupMenu m;
    const int64_t bar = session_.hasProject() ? session_.project().barTicks() : ynot::kTicksPerQuarter * 4;
    const int64_t at = tick / bar * bar;
    for (const auto& n : ynot::sectionNames())
        m.addItem(n, [this, n, at] {
            session_.edit([&](ynot::Project& p) { ynot::addSection(p, n, at, 4 * p.barTicks()); });
            resized();
        });
    return m;
}

void ArrangeView::renameMarkerDialog(const std::string& id) {
    const auto* mk = session_.hasProject() ? ynot::findMarker(session_.project(), id) : nullptr;
    if (!mk) return;
    auto* w = new juce::AlertWindow(ynot::isSection(*mk) ? "Rename section" : "Rename marker", {}, juce::MessageBoxIconType::NoIcon);
    w->addTextEditor("name", mk->name);
    w->addButton("OK", 1, juce::KeyPress(juce::KeyPress::returnKey));
    w->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    juce::Component::SafePointer<ArrangeView> safe(this);
    w->enterModalState(true, juce::ModalCallbackFunction::create([safe, w, id](int r) {
        if (r != 1 || !safe) return;
        const auto name = w->getTextEditorContents("name").trim().toStdString();
        if (!name.empty()) safe->session_.edit([&](ynot::Project& p) { ynot::renameMarker(p, id, name); });
    }), true);
}

juce::PopupMenu ArrangeView::viewMenu(bool withWindowItems) {
    juce::PopupMenu v;
    // Arrangement looks: track size and zoom together.
    juce::PopupMenu looks;
    struct Look { const char* name; int height; double ppb; };
    for (const auto& l : {Look{"Compact (many tracks at once)", kMinTrackHeight, 30}, Look{"Standard", 76, 60},
                          Look{"Large (big waveforms)", 160, 90}, Look{"Detail (editing up close)", 260, 220}})
        looks.addItem(l.name, [this, l] {
            setAllTrackHeights(l.height);
            zoomAround(laneX0(), l.ppb / pixelsPerBeat_);
            syncZoomSliders();
        });
    v.addSubMenu("Arrangement look", looks);
    juce::PopupMenu heights;
    for (auto [name, h] : {std::pair<const char*, int>{"Small", 50}, {"Medium", 76}, {"Large", 140}, {"Extra large", 240}})
        heights.addItem(name, [this, h = h] { setAllTrackHeights(h); syncZoomSliders(); });
    v.addSubMenu("Track height (all tracks)", heights);
    juce::PopupMenu zoom;
    zoom.addItem("Zoom in", [this] { zoomAround(laneX0(), 1.5); syncZoomSliders(); });
    zoom.addItem("Zoom out", [this] { zoomAround(laneX0(), 1 / 1.5); syncZoomSliders(); });
    zoom.addItem("Fit the song (Z)", [this] { clearSelection(); zoomToSelection(); syncZoomSliders(); });
    if (hasSelection()) zoom.addItem("Zoom to selection (Z)", [this] { zoomToSelection(); syncZoomSliders(); });
    v.addSubMenu("Zoom", zoom);
    v.addSeparator();
    v.addItem("Automation (A)", true, showAutomation_, [this] { setAutomationVisible(!showAutomation_); });
    v.addItem("Marker track (markers and sections)", true, markerRowHeight() > 0,
              [this] { setMarkerTrackVisible(!(markerRowHeight() > 0)); });
    juce::PopupMenu follow;
    follow.addItem("Scroll with the playhead", true, follow_ == FollowMode::Continuous, [this] { follow_ = FollowMode::Continuous; });
    follow.addItem("Page by page", true, follow_ == FollowMode::Page, [this] { follow_ = FollowMode::Page; });
    follow.addItem("Don't follow", true, follow_ == FollowMode::Off, [this] { follow_ = FollowMode::Off; });
    v.addSubMenu("Follow playhead", follow);
    juce::PopupMenu wave;
    const char* waves[] = {"Track colour", "White", "Black", "Contrast"};
    for (int i = 0; i < 4; ++i) wave.addItem(waves[i], true, waveColour_ == i, [this, i] { setWaveformColour(i); });
    v.addSubMenu("Waveform colour", wave);
    if (withWindowItems && addWindowViewItems) {
        v.addSeparator();
        addWindowViewItems(v);
    }
    return v;
}

void ArrangeView::showWorkspaceMenu(juce::Point<int> screenPos, const std::string& trackId, int64_t tick) {
    if (!session_.hasProject()) return;
    juce::PopupMenu m;
    const auto* t = session_.project().findTrack(trackId);
    const auto barLen = session_.project().barTicks();
    const int64_t bar = tick / barLen * barLen;
    m.addItem("Move playhead here", [this, tick] { session_.seekToTick(tick); });
    m.addItem("Paste here (Cmd+V)", [this, tick] { session_.seekToTick(tick); paste(); });
    if (t && t->kind == ynot::TrackKind::Instrument)
        m.addItem("Create MIDI region here (1 bar)", [this, trackId, bar, barLen] {
            const std::string cid = ynot::newId();
            session_.edit([&](ynot::Project& p) {
                if (auto* x = p.findTrack(trackId)) x->midiClips.push_back({cid, bar, barLen, {}, std::nullopt, {}});
            });
            selectOnly({trackId, cid});
            repaint();
        });
    if (t && t->kind == ynot::TrackKind::Audio && onImportFiles)
        m.addItem("Import audio file here...", [this, trackId, tick] {
            session_.seekToTick(tick);
            if (onImportRequest) onImportRequest(trackId);
        });
    if (onOpenLoopBrowser) m.addItem("Loop Browser (O)...", [this] { onOpenLoopBrowser(); });
    m.addSeparator();
    if (onNewTrack) {
        juce::PopupMenu nt;
        nt.addItem("Audio track", [this] { onNewTrack(ynot::TrackKind::Audio); });
        nt.addItem("Software instrument track", [this] { onNewTrack(ynot::TrackKind::Instrument); });
        nt.addItem("Aux (bus)", [this] { onNewTrack(ynot::TrackKind::Bus); });
        m.addSubMenu("New track", nt);
    }
    m.addItem("Add marker here", [this, tick] {
        std::string id;
        session_.edit([&](ynot::Project& p) { id = ynot::addMarker(p, tick); });
        resized();
        renameMarkerDialog(id);
    });
    m.addSubMenu("Add section here (Intro, Verse, Chorus...)", addSectionMenu(tick));
    m.addItem("Loop this bar", [this, bar, barLen] {
        session_.setLoopRange(bar, bar + barLen);
        session_.setLoopEnabled(true);
        if (onLoopChanged) onLoopChanged();
        repaint();
    });
    m.addSeparator();
    juce::PopupMenu sel;
    sel.addItem("Select all (Cmd+A)", [this] { selectAll(); repaint(); });
    sel.addItem("Select all following (Shift+F)", [this] { selectAllFollowing(); });
    sel.addItem("Select inside the loop (Shift+I)", [this] { selectInsideCycle(); });
    sel.addItem("Select muted regions (Shift+M)", [this] { selectMutedRegions(); });
    sel.addItem("Deselect all", [this] { clearSelection(); repaint(); });
    m.addSubMenu("Select", sel);
    juce::PopupMenu snapM;
    const auto now = snap();
    for (auto v : snapChoices(session_.project()))
        snapM.addItem(snapName(v, session_.project()), true, v == now, [this, v] { setSnap(v); });
    m.addSubMenu("Snap: " + snapName(now, session_.project()), snapM);
    m.addSubMenu("Tools", toolsAndFunctionsMenu());
    m.addSeparator();
    m.addSubMenu("View", viewMenu());
    m.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea({screenPos.x, screenPos.y, 1, 1}));
}

juce::PopupMenu ArrangeView::toolsAndFunctionsMenu() {
    juce::PopupMenu m;
    juce::Component::SafePointer<ArrangeView> safe(this);
    m.addSectionHeader("Tool (T, or 1-7)");
    const std::pair<Tool, const char*> tools[] = {
        {Tool::Pointer, "Pointer: select, move, trim"},
        {Tool::Pencil, "Pencil: click empty space for a new region"},
        {Tool::Eraser, "Eraser: click a region to delete it"},
        {Tool::Scissors, "Scissors: click to split (Option: split into equal parts)"},
        {Tool::Glue, "Glue: click to join the selected regions"},
        {Tool::Mute, "Mute: click to mute or unmute a region"},
        {Tool::Fade, "Fade: drag in from a region's edge"},
    };
    const char keys[] = {'1', '2', '3', '4', '5', '6', '7'};
    int i = 0;
    for (const auto& [t, label] : tools) {
        juce::PopupMenu::Item item(label);
        item.setTicked(tool_ == t);
        item.shortcutKeyDescription = juce::String::charToString(keys[i++]);
        const Tool tt = t;
        item.setAction([safe, tt] { if (safe) safe->setTool(tt); });
        m.addItem(std::move(item));
    }
    // Region functions: act on the selected regions.
    const bool sel = !selection_.empty();
    bool oneAudio = false;
    if (selection_.size() == 1)
        if (const auto* t = session_.project().findTrack(selection_[0].trackId))
            for (const auto& c : t->audioClips) oneAudio = oneAudio || c.id == selection_[0].clipId;
#if JUCE_MAC
    const juce::String cmd = "Cmd+", bip = "Ctrl+Cmd+B";
#else
    const juce::String cmd = "Ctrl+", bip = "Ctrl+Alt+B";
#endif
    auto fn = [&](juce::PopupMenu& menu, const juce::String& label, const juce::String& key, bool enabled, std::function<void(ArrangeView&)> f) {
        juce::PopupMenu::Item item(label);
        item.isEnabled = enabled;
        item.shortcutKeyDescription = key;
        item.setAction([safe, f] { if (safe) f(*safe); });
        menu.addItem(std::move(item));
    };
    m.addSeparator();
    m.addSectionHeader("Edit regions" + juce::String(sel ? " (" + juce::String(static_cast<int>(selection_.size())) + " selected)" : ""));
    fn(m, "Split at Playhead", cmd + "T", sel, [](ArrangeView& a) { a.splitSelectedAtPlayhead(); });
    fn(m, "Join", cmd + "J", selection_.size() >= 2, [](ArrangeView& a) { a.joinSelection(); });
    fn(m, "Repeat", cmd + "R", sel, [](ArrangeView& a) { a.duplicateSelection(); });
    fn(m, "Mute / Unmute", "Ctrl+M", sel, [](ArrangeView& a) { a.toggleRegionMute(); });
    fn(m, "Quantize (1/16)", "Q", sel, [](ArrangeView& a) { a.quantizeSelection(); });
    fn(m, "Nudge Left", "Option+Left", sel, [](ArrangeView& a) { a.nudgeSelection(-1); });
    fn(m, "Nudge Right", "Option+Right", sel, [](ArrangeView& a) { a.nudgeSelection(1); });
    fn(m, "Move to Track Above", "Option+Up", sel, [](ArrangeView& a) { a.moveSelectionAcrossTracks(-1); });
    fn(m, "Move to Track Below", "Option+Down", sel, [](ArrangeView& a) { a.moveSelectionAcrossTracks(1); });
    m.addSeparator();
    m.addSectionHeader("Audio");
    fn(m, "Reverse", {}, sel, [](ArrangeView& a) { a.reverseSelection(); });
    fn(m, "Change Tempo...", {}, oneAudio, [](ArrangeView& a) { a.changeTempoDialog(a.selection_[0].trackId, a.selection_[0].clipId); });
    fn(m, "Normalize", {}, sel, [](ArrangeView& a) { a.normalizeSelection(); });
    fn(m, "Fades...", {}, sel, [](ArrangeView& a) { a.fadeDialog(); });
    fn(m, "Open in Audio Editor", "E", oneAudio, [](ArrangeView& a) {
        if (a.onOpenAudioEditor) a.onOpenAudioEditor(a.selection_[0].trackId, a.selection_[0].clipId);
    });
    m.addSeparator();
    fn(m, "Bounce in Place", bip, true, [](ArrangeView& a) { a.bounceInPlace(); });
    juce::PopupMenu select;
    fn(select, "All", cmd + "A", true, [](ArrangeView& a) { a.selectAll(); });
    fn(select, "All Following", "Shift+F", true, [](ArrangeView& a) { a.selectAllFollowing(); });
    fn(select, "Inside Cycle", "Shift+I", true, [](ArrangeView& a) { a.selectInsideCycle(); });
    fn(select, "Equal Regions", "Shift+E", sel, [](ArrangeView& a) { a.selectEqualRegions(); });
    fn(select, "Muted Regions", "Shift+M", true, [](ArrangeView& a) { a.selectMutedRegions(); });
    fn(select, "Invert", "Shift+T", true, [](ArrangeView& a) { a.invertSelectionCmd(); });
    m.addSubMenu("Select", select);
    return m;
}

void ArrangeView::showToolMenu(juce::Component* target) {
    auto opts = juce::PopupMenu::Options();
    if (target) opts = opts.withTargetComponent(target);
    else opts = opts.withMousePosition();
    toolsAndFunctionsMenu().showMenuAsync(opts);
}

bool ArrangeView::joinSelection() {
    if (selection_.size() < 2) {
        if (onMessage) onMessage("Select two or more regions on a track to join them (Shift-click or drag a box).");
        return false;
    }
    auto* media = session_.mediaProvider();
    if (!media) return false;
    const auto refs = selectionRefs();
    std::vector<ynot::ClipRef> joined;
    std::string err;
    const std::string dir = session_.packageDir().getFullPathName().toStdString();
    session_.edit([&](ynot::Project& p) { joined = ynot::joinClips(p, dir, *media, refs, &err); });
    if (joined.empty()) {
        if (onMessage) onMessage(err);
        return false;
    }
    setSelection(joined);
    return true;
}

bool ArrangeView::bounceInPlace() {
    auto* media = session_.mediaProvider();
    if (!media || !session_.hasProject()) return false;
    // Per track: the range to bounce.
    std::map<std::string, std::pair<int64_t, int64_t>> ranges;
    auto widen = [&](const std::string& tid, int64_t a, int64_t b) {
        auto it = ranges.find(tid);
        if (it == ranges.end()) ranges[tid] = {a, b};
        else it->second = {std::min(it->second.first, a), std::max(it->second.second, b)};
    };
    if (!selection_.empty()) {
        for (const auto& k : selection_)
            if (auto span = ynot::findClip(session_.project(), k.trackId, k.clipId))
                widen(k.trackId, span->startTick, span->startTick + span->lengthTick);
    } else {
        auto ids = selectedTracks_;
        if (ids.empty() && !focusedTrackId().empty()) ids = {focusedTrackId()};
        for (const auto& id : ids)
            if (const auto* t = session_.project().findTrack(id)) {
                for (const auto& c : t->audioClips) widen(id, c.startTick, c.startTick + c.lengthTick);
                for (const auto& c : t->midiClips) widen(id, c.startTick, c.startTick + c.lengthTick);
            }
    }
    if (ranges.empty()) {
        if (onMessage) onMessage("Select regions or a track to bounce in place.");
        return false;
    }
    const std::string dir = session_.packageDir().getFullPathName().toStdString();
    std::string err;
    int made = 0;
    session_.edit([&](ynot::Project& p) {
        for (const auto& [tid, r] : ranges)
            if (!ynot::bounceInPlace(p, dir, *media, session_.pluginHost(), tid, r.first, r.second,
                                     session_.sampleRate() > 0 ? session_.sampleRate() : 48000.0, 2.0, &err).empty())
                ++made;
    });
    clearSelection();
    if (onMessage) onMessage(made > 0 ? juce::String(made) + (made == 1 ? " track bounced in place" : " tracks bounced in place")
                                      : juce::String(err));
    return made > 0;
}

bool ArrangeView::toggleRegionMute() {
    if (selection_.empty()) return false;
    const auto refs = selectionRefs();
    session_.edit([&](ynot::Project& p) { ynot::toggleRegionsMuted(p, refs); });
    return true;
}

std::optional<juce::Point<int>> ArrangeView::loopHandleScreenPos(const std::string& trackId, const std::string& clipId) const {
    const auto clip = ynot::findClip(session_.project(), trackId, clipId);
    if (!clip) return std::nullopt;
    for (const auto& r : lanes_->rows())
        if (r.track->id == trackId) {
            const int x = static_cast<int>(tickToX(clip->startTick + clip->lengthTick)) - 2;
            return lanes_->localPointToGlobal(juce::Point<int>(x, r.lane.getY() + 6));
        }
    return std::nullopt;
}

juce::String ArrangeView::nudgeName(NudgeUnit u) {
    switch (u) {
        case NudgeUnit::Grid: return "Snap value";
        case NudgeUnit::Bar: return "Bar";
        case NudgeUnit::Beat: return "Beat";
        case NudgeUnit::Eighth: return "1/8";
        case NudgeUnit::Sixteenth: return "1/16";
        case NudgeUnit::ThirtySecond: return "1/32";
        case NudgeUnit::SixtyFourth: return "1/64";
        case NudgeUnit::Tick: return "Tick";
        case NudgeUnit::Ms10: return "10 ms";
        case NudgeUnit::Ms1: return "1 ms";
        case NudgeUnit::Sample: return "Sample";
    }
    return {};
}

bool ArrangeView::nudgeSelection(int dir) {
    if (selection_.empty()) return false;
    const auto refs = selectionRefs();
    const auto& pr = session_.project();
    const int64_t q = ynot::kTicksPerQuarter;
    int64_t ticks = 0;
    double seconds = 0;
    switch (nudgeUnit_) {
        case NudgeUnit::Grid: ticks = gridTicks() > 0 ? gridTicks() : q / 4; break;
        case NudgeUnit::Bar: ticks = pr.barTicks(); break;
        case NudgeUnit::Beat: ticks = pr.beatTicks(); break;
        case NudgeUnit::Eighth: ticks = q / 2; break;
        case NudgeUnit::Sixteenth: ticks = q / 4; break;
        case NudgeUnit::ThirtySecond: ticks = q / 8; break;
        case NudgeUnit::SixtyFourth: ticks = q / 16; break;
        case NudgeUnit::Tick: ticks = 1; break;
        case NudgeUnit::Ms10: seconds = 0.010; break;
        case NudgeUnit::Ms1: seconds = 0.001; break;
        case NudgeUnit::Sample: break;  // one sample of each region's own recording
    }
    session_.edit([&](ynot::Project& p) {
        if (nudgeUnit_ == NudgeUnit::Sample) ynot::nudgeClipsBySamples(p, refs, dir);
        else if (ticks > 0) ynot::moveClips(p, refs, ticks * dir);
        else ynot::nudgeClipsBySeconds(p, refs, seconds * dir);
    });
    repaint();
    return true;
}

void ArrangeView::setPlayheadFocus(bool on) {
    if (playheadFocus_ == on) return;
    playheadFocus_ = on;
    repaint();
}

bool ArrangeView::movePlayheadBy(int dir, bool bar) {
    if (!session_.hasProject()) return false;
    const auto& p = session_.project();
    const int64_t step = bar ? p.barTicks() : (gridTicks() > 0 ? gridTicks() : p.beatTicks());
    const int64_t now = session_.positionTick();
    // From a spot between grid lines, the first press lands on the grid line in that direction.
    int64_t to = dir > 0 ? (now / step + 1) * step : ((now + step - 1) / step - 1) * step;
    to = std::max<int64_t>(0, to);
    session_.seekToTick(to);
    // Keep it in view.
    const double laneW = getWidth() - laneX0();
    const double x = tickToX(to);
    if (x < laneX0() + 20 || x > getWidth() - 40) {
        const double beat = static_cast<double>(to) / static_cast<double>(ynot::kTicksPerQuarter);
        scrollBeat_ = std::max(0.0, beat - laneW * (dir > 0 ? 0.25 : 0.75) / pixelsPerBeat_);
        userScrolled();
    }
    repaint();
    return true;
}

bool ArrangeView::quantizeSelection() {
    bool any = false;
    for (const auto& r : selectionRefs())
        if (auto span = ynot::findClip(session_.project(), r.trackId, r.clipId); span && !span->audio)
            any |= session_.quantizeClip(r.trackId, r.clipId, "straight-1-16");
    if (!any && onMessage) onMessage("Select a MIDI region to quantize (Q snaps notes to 1/16).");
    return any;
}

bool ArrangeView::reverseSelection() {
    auto* media = session_.mediaProvider();
    if (!media || selection_.empty()) return false;
    const auto refs = selectionRefs();
    const std::string dir = session_.packageDir().getFullPathName().toStdString();
    std::string err;
    bool any = false;
    session_.edit([&](ynot::Project& p) {
        for (const auto& r : refs) any |= ynot::reverseClip(p, dir, *media, r.trackId, r.clipId, &err);
    });
    if (!any && onMessage) onMessage(err.empty() ? juce::String("Reverse works on audio regions.") : juce::String(err));
    return any;
}

bool ArrangeView::normalizeSelection() {
    auto* media = session_.mediaProvider();
    if (!media || selection_.empty()) return false;
    const auto refs = selectionRefs();
    bool any = false;
    session_.edit([&](ynot::Project& p) {
        for (const auto& r : refs) any |= ynot::normalizeClip(p, *media, r.trackId, r.clipId).has_value();
    });
    if (onMessage) onMessage(any ? "Normalized: region gain set so the loudest peak is 0 dBFS."
                                 : "Normalize works on audio regions that aren't silent.");
    return any;
}

bool ArrangeView::setFadesOnSelection(double inMs, double outMs) {
    if (selection_.empty()) return false;
    const auto refs = selectionRefs();
    bool any = false;
    session_.edit([&](ynot::Project& p) {
        for (const auto& r : refs) any |= ynot::setClipFades(p, r.trackId, r.clipId, inMs, outMs);
    });
    return any;
}

void ArrangeView::fadeDialog() {
    if (selection_.empty()) return;
    double in = 0, out = 0;
    for (const auto& t : session_.project().tracks)
        for (const auto& c : t.audioClips)
            if (c.id == selected_.clipId) in = c.fadeInMs, out = c.fadeOutMs;
    auto* w = new juce::AlertWindow("Fades", "Fade lengths for the selected audio regions, in milliseconds.",
                                    juce::MessageBoxIconType::NoIcon);
    w->addTextEditor("in", juce::String(in, 0), "Fade in (ms)");
    w->addTextEditor("out", juce::String(out, 0), "Fade out (ms)");
    w->addButton("Set", 1, juce::KeyPress(juce::KeyPress::returnKey));
    w->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    w->enterModalState(true, juce::ModalCallbackFunction::create(
                                 [safe = juce::Component::SafePointer<ArrangeView>(this), w](int r) {
                                     if (r == 1 && safe)
                                         safe->setFadesOnSelection(
                                             std::max(0.0, w->getTextEditorContents("in").getDoubleValue()),
                                             std::max(0.0, w->getTextEditorContents("out").getDoubleValue()));
                                 }),
                       true);
}

void ArrangeView::zoomToSelection() {
    int64_t from = 0, to = 0;
    if (!selection_.empty()) {
        from = INT64_MAX;
        for (const auto& r : selectionRefs())
            if (auto s = ynot::findClip(session_.project(), r.trackId, r.clipId)) {
                from = std::min(from, s->startTick);
                to = std::max(to, s->startTick + s->lengthTick);
            }
    } else {
        to = std::max(session_.project().endTick(), session_.project().barTicks() * 4);
    }
    if (to <= from) return;
    const double beats = static_cast<double>(to - from) / ynot::kTicksPerQuarter;
    const double width = std::max(100, getWidth() - laneX0() - 40);
    pixelsPerBeat_ = std::clamp(width / beats, kMinPixelsPerBeat, kMaxPixelsPerBeat);
    scrollBeat_ = std::max(0.0, static_cast<double>(from) / ynot::kTicksPerQuarter - 20.0 / pixelsPerBeat_);
    repaint();
}

bool ArrangeView::setLocatorsBySelection() {
    if (selection_.empty()) return false;
    int64_t from = INT64_MAX, to = 0;
    for (const auto& r : selectionRefs())
        if (auto s = ynot::findClip(session_.project(), r.trackId, r.clipId)) {
            from = std::min(from, s->startTick);
            to = std::max(to, s->startTick + s->lengthTick);
        }
    if (to <= from) return false;
    session_.setLoopRange(from, to);
    session_.setLoopEnabled(true);
    repaint();
    return true;
}

void ArrangeView::selectAdjacentTrack(int dir) {
    const auto ordered = session_.project().orderedTracks();
    if (ordered.empty()) return;
    const auto cur = focusedTrackId();
    int i = 0;
    for (int k = 0; k < static_cast<int>(ordered.size()); ++k)
        if (ordered[static_cast<size_t>(k)]->id == cur) i = k;
    i = std::clamp(i + dir, 0, static_cast<int>(ordered.size()) - 1);
    focusTrack(ordered[static_cast<size_t>(i)]->id);
}

void ArrangeView::selectAdjacentRegion(int dir) {
    setPlayheadFocus(false);
    const auto* t = session_.project().findTrack(focusedTrackId());
    if (!t) return;
    std::vector<std::pair<int64_t, std::string>> regions;
    for (const auto& c : t->audioClips) regions.emplace_back(c.startTick, c.id);
    for (const auto& c : t->midiClips) regions.emplace_back(c.startTick, c.id);
    if (regions.empty()) return;
    std::sort(regions.begin(), regions.end());
    int i = -1;
    for (int k = 0; k < static_cast<int>(regions.size()); ++k)
        if (selected_.trackId == t->id && regions[static_cast<size_t>(k)].second == selected_.clipId) i = k;
    if (i < 0) {  // nothing selected here: start from the playhead
        const int64_t at = session_.positionTick();
        i = dir > 0 ? 0 : static_cast<int>(regions.size()) - 1;
        for (int k = 0; k < static_cast<int>(regions.size()); ++k)
            if (dir > 0 ? regions[static_cast<size_t>(k)].first >= at : regions[static_cast<size_t>(k)].first <= at) {
                i = k;
                if (dir > 0) break;
            }
    } else {
        i = std::clamp(i + dir, 0, static_cast<int>(regions.size()) - 1);
    }
    selectOnly({t->id, regions[static_cast<size_t>(i)].second});
    repaint();
}

void ArrangeView::selectAllFollowing() {
    const auto ref = selected_.clipId.empty() ? session_.positionTick()
                                               : clipStartTick(selected_.trackId, selected_.clipId);
    setSelection(ynot::selectAllFollowing(session_.project(), ref));
}
void ArrangeView::selectInsideCycle() { setSelection(ynot::selectInsideCycle(session_.project())); }
void ArrangeView::selectEqualRegions() {
    if (!selected_.clipId.empty())
        setSelection(ynot::selectEqualRegions(session_.project(), {selected_.trackId, selected_.clipId}));
}
void ArrangeView::selectSameTracks() {
    auto refs = selectionRefs();
    if (refs.empty() && !focusedTrackId().empty()) refs.push_back({focusedTrackId(), ""});
    setSelection(ynot::selectSameTracks(session_.project(), refs));
}
void ArrangeView::selectMutedRegions() { setSelection(ynot::selectMuted(session_.project())); }
void ArrangeView::invertSelectionCmd() { setSelection(ynot::invertSelection(session_.project(), selectionRefs())); }
void ArrangeView::selectRegionsUsingMedia(const std::string& mediaId) {
    std::vector<ynot::ClipRef> refs;
    for (const auto& t : session_.project().tracks)
        for (const auto& c : t.audioClips)
            if (c.mediaId == mediaId) refs.push_back({t.id, c.id});
    setSelection(refs);
}

bool ArrangeView::keyPressed(const juce::KeyPress& key) {
    // Logic-style key commands for the arrangement (the transport keys live in the main window).
    if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey) return deleteSelected();
    const auto cmd = juce::ModifierKeys::commandModifier;
    const auto alt = juce::ModifierKeys::altModifier;
    const auto mods = key.getModifiers();
    if (key == juce::KeyPress('a', cmd, 0)) return selectAll(), true;
    if (key == juce::KeyPress('c', cmd, 0)) return copySelection(), true;
    if (key == juce::KeyPress('x', cmd, 0)) return cutSelection(), true;
    if (key == juce::KeyPress('v', cmd, 0)) return paste(), true;
    if (key == juce::KeyPress('d', cmd, 0) || key == juce::KeyPress('r', cmd, 0)) return duplicateSelection(), true;  // repeat
    if (key == juce::KeyPress('t', cmd, 0)) return splitSelectedAtPlayhead();
    if (key == juce::KeyPress('j', cmd, 0)) return joinSelection();
    // Ctrl+M mutes regions (on a Mac Cmd and Ctrl are different keys; elsewhere use Ctrl+Shift+M).
    if (key.getKeyCode() == 'M' || key.getKeyCode() == 'm') {
        if (mods.isCtrlDown() && (!mods.isCommandDown() || mods.isShiftDown())) return toggleRegionMute();
    }
    if (key == juce::KeyPress::escapeKey) {
        if (tool_ != Tool::Pointer) return setTool(Tool::Pointer), true;
        return clearSelection(), true;
    }
    if (key == juce::KeyPress(juce::KeyPress::leftKey, alt, 0)) return nudgeSelection(-1);
    if (key == juce::KeyPress(juce::KeyPress::rightKey, alt, 0)) return nudgeSelection(1);
    if (key == juce::KeyPress(juce::KeyPress::leftKey, cmd, 0)) { zoomAround(laneX0(), 0.8); return true; }
    if (key == juce::KeyPress(juce::KeyPress::rightKey, cmd, 0)) { zoomAround(laneX0(), 1.25); return true; }
    if (key == juce::KeyPress('=', cmd, 0)) { zoomAround(laneX0(), 1.25); return true; }
    if (key == juce::KeyPress('-', cmd, 0)) { zoomAround(laneX0(), 0.8); return true; }
    // Option+Cmd+Up/Down: move the selected tracks; Option+Up/Down: move the selected regions to
    // the track above/below; Shift+Up/Down: add the track above/below to the track selection.
    if (key == juce::KeyPress(juce::KeyPress::upKey, cmd | alt, 0)) return moveSelectedTracks(-1), true;
    if (key == juce::KeyPress(juce::KeyPress::downKey, cmd | alt, 0)) return moveSelectedTracks(1), true;
    if (key == juce::KeyPress(juce::KeyPress::upKey, alt, 0)) return moveSelectionAcrossTracks(-1);
    if (key == juce::KeyPress(juce::KeyPress::downKey, alt, 0)) return moveSelectionAcrossTracks(1);
    if (key.getKeyCode() == juce::KeyPress::upKey || key.getKeyCode() == juce::KeyPress::downKey)
        if (mods.isShiftDown() && !mods.isCommandDown() && !mods.isAltDown()) {
            const int dir = key.getKeyCode() == juce::KeyPress::upKey ? -1 : 1;
            auto sel = selectedTracks_;
            if (sel.empty()) sel.push_back(focusedTrackId());
            selectAdjacentTrack(dir);
            if (!isTrackSelected(focusedTrackId())) sel.push_back(focusedTrackId());
            setSelectedTracks(sel);
            return true;
        }
    if (key == juce::KeyPress(juce::KeyPress::upKey, 0, 0)) return selectAdjacentTrack(-1), true;
    if (key == juce::KeyPress(juce::KeyPress::downKey, 0, 0)) return selectAdjacentTrack(1), true;
    if (key == juce::KeyPress(juce::KeyPress::leftKey, 0, 0) || key == juce::KeyPress(juce::KeyPress::rightKey, 0, 0)) {
        const int dir = key.getKeyCode() == juce::KeyPress::leftKey ? -1 : 1;
        if (playheadFocus_) return movePlayheadBy(dir, false);  // after a click on the ruler / empty space
        if (arrowsNudge_ && !selection_.empty()) return nudgeSelection(dir);
        return selectAdjacentRegion(dir), true;
    }
    if (playheadFocus_ && (key == juce::KeyPress(juce::KeyPress::leftKey, juce::ModifierKeys::shiftModifier, 0) ||
                           key == juce::KeyPress(juce::KeyPress::rightKey, juce::ModifierKeys::shiftModifier, 0)))
        return movePlayheadBy(key.getKeyCode() == juce::KeyPress::leftKey ? -1 : 1, true);
    if (musicalTyping_ || mods.isCommandDown() || mods.isCtrlDown() || mods.isAltDown()) return false;
    if (mods.isShiftDown()) {  // Logic's selection commands
        switch (juce::CharacterFunctions::toUpperCase(key.getTextCharacter())) {
            case 'F': return selectAllFollowing(), true;
            case 'I': return selectInsideCycle(), true;
            case 'E': return selectEqualRegions(), true;
            case 'M': return selectMutedRegions(), true;
            case 'T': return invertSelectionCmd(), true;
            default: break;
        }
    }
    switch (juce::CharacterFunctions::toLowerCase(key.getTextCharacter())) {
        case 'q': return quantizeSelection();
        case 'z': return zoomToSelection(), true;
        case 'u': return setLocatorsBySelection();
        case 't': return showToolMenu(), true;
        case 'a': return setAutomationVisible(!showAutomation_), true;
        case 'm': {  // mute the selected track
            if (const auto* t = session_.project().findTrack(focusedTrackId()))
                return session_.setTrackMute(t->id, !t->mute), true;
            return false;
        }
        case 's': {  // slice on the fly (sampler playing, or the song playing); stopped: solo
            if (onSliceKey && onSliceKey()) return true;
            if (session_.isPlaying() && sliceAtPlayheadOnTheFly()) return true;
            if (const auto* t = session_.project().findTrack(focusedTrackId()))
                return session_.setTrackSolo(t->id, !t->solo), true;
            return false;
        }
        default: break;
    }
    // While a tool menu is a click away, number keys pick tools directly.
    if (key.getTextCharacter() >= '1' && key.getTextCharacter() <= '7') {
        setTool(static_cast<Tool>(key.getTextCharacter() - '1'));
        return true;
    }
    return false;
}

}  // namespace ynotapp
