#include "PianoRollView.h"

#include "ynot/project_tools.hpp"

#include <limits>

namespace ynotapp {

namespace {
constexpr int kKeysWidth = 52;
constexpr int kVelHeight = 64;
constexpr float kEdge = 6.f;  // pixels at a note's ends that resize instead of move
bool isBlack(int pitch) {
    const int pc = pitch % 12;
    return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
}
}  // namespace

PianoRollView::PianoRollView(Session& session, const Theme& theme) : session_(session), theme_(theme), score_(session, theme) {
    title_.setFont(juce::FontOptions(theme.bodySize + 1.f, juce::Font::bold));
    addAndMakeVisible(title_);
    auto toolButton = [this](juce::TextButton& b, Tool t, const char* tip) {
        b.setClickingTogglesState(false);
        b.setColour(juce::TextButton::buttonOnColourId, theme_.primary);
        b.setTooltip(tip);
        b.onClick = [this, t] { setTool(t); };
        b.setWantsKeyboardFocus(false);
        addAndMakeVisible(b);
    };
    toolButton(pointer_, Tool::Pointer, "Pointer: select, move, resize (drag ends), box-select");
    toolButton(pencil_, Tool::Pencil, "Pencil: click to draw notes, drag right for longer ones");
    toolButton(eraser_, Tool::Eraser, "Eraser: click notes to delete them");
    const std::pair<int, const char*> grids[] = {{static_cast<int>(ynot::kTicksPerQuarter * 4), "Bar"},
                                                 {static_cast<int>(ynot::kGrid1_4), "1/4"},
                                                 {static_cast<int>(ynot::kGrid1_8), "1/8"},
                                                 {static_cast<int>(ynot::kGrid1_16), "1/16"},
                                                 {static_cast<int>(ynot::kGrid1_32), "1/32"},
                                                 {static_cast<int>(ynot::kGrid1_8T), "1/8T"},
                                                 {static_cast<int>(ynot::kGrid1_16T), "1/16T"},
                                                 {1, "Snap off"}};
    for (auto [t, name] : grids) snap_.addItem(name, t);
    snap_.setSelectedId(static_cast<int>(ynot::kGrid1_16), juce::dontSendNotification);
    snap_.setTooltip("Grid: where notes snap and what Q quantizes to");
    snap_.setWantsKeyboardFocus(false);
    addAndMakeVisible(snap_);
    quantize_.setTooltip("Quantize the selected notes (or all) to the grid (Q)");
    quantize_.onClick = [this] { keyPressed(juce::KeyPress('q')); };
    legato_.setTooltip("Each selected note lasts until the next");
    legato_.onClick = [this] {
        if (selection_.empty()) return;
        edit([&](ynot::Project& p) {
            return ynot::legatoNotes(p, trackId_, clipId_, std::vector<int>(selection_.begin(), selection_.end()));
        });
    };
    for (auto* b : {&quantize_, &legato_}) {
        b->setWantsKeyboardFocus(false);
        addAndMakeVisible(*b);
    }
    scoreButton_.setClickingTogglesState(false);
    scoreButton_.setColour(juce::TextButton::buttonOnColourId, theme_.primary);
    scoreButton_.setTooltip("Score: this region in standard notation (N)");
    scoreButton_.setWantsKeyboardFocus(false);
    scoreButton_.onClick = [this] { setScoreMode(!scoreMode_); };
    addAndMakeVisible(scoreButton_);
    auto pageTime = [this](int dir) {
        const double visibleTicks = gridArea_.getWidth() / pixelsPerBeat_ * ynot::kTicksPerQuarter;
        scrollTick_ = std::max(0.0, scrollTick_ + dir * visibleTicks * 0.9);
        repaint();
    };
    auto pagePitch = [this](int dir) {
        const double rows = gridArea_.getHeight() / rowHeight_;
        topPitch_ = std::clamp(topPitch_ + dir * rows * 0.75, rows, 127.0);
        repaint();
    };
    left_.onClick = [pageTime] { pageTime(-1); };
    right_.onClick = [pageTime] { pageTime(1); };
    up_.onClick = [pagePitch] { pagePitch(1); };
    down_.onClick = [pagePitch] { pagePitch(-1); };
    for (auto* b : {&left_, &right_, &up_, &down_}) {
        b->setWantsKeyboardFocus(false);
        addAndMakeVisible(b);
    }
    addChildComponent(score_);
    setWantsKeyboardFocus(true);
    setTool(Tool::Pointer);
}

PianoRollView::~PianoRollView() = default;

const ynot::MidiClip* PianoRollView::clip() const { return ynot::findMidiClip(session_.project(), trackId_, clipId_); }
bool PianoRollView::hasClip() const { return clip() != nullptr; }

void PianoRollView::open(const std::string& trackId, const std::string& clipId) {
    trackId_ = trackId;
    clipId_ = clipId;
    score_.setClip(trackId, clipId);
    selection_.clear();
    scrollTick_ = 0;
    if (const auto* c = clip(); c && !c->notes.empty()) {  // centre the notes vertically
        int lo = 127, hi = 0;
        for (const auto& n : c->notes) lo = std::min(lo, n.pitch), hi = std::max(hi, n.pitch);
        topPitch_ = std::clamp((lo + hi) / 2.0 + 14, 20.0, 127.0);
    }
    session_.setAuditionTrack(trackId_);
    refresh();
}

void PianoRollView::setScoreMode(bool on) {
    scoreMode_ = on;
    scoreButton_.setToggleState(on, juce::dontSendNotification);
    score_.setVisible(on);
    if (on) score_.setClip(trackId_, clipId_);
    resized();
    repaint();
}

void PianoRollView::refresh() {
    if (scoreMode_) score_.refresh();
    const auto* c = clip();
    const auto* t = session_.project().findTrack(trackId_);
    title_.setText(c && t ? "Piano Roll - " + juce::String(t->name) : juce::String("Piano Roll: double-click a MIDI region"),
                   juce::dontSendNotification);
    if (c)  // drop selections that no longer exist
        for (auto it = selection_.begin(); it != selection_.end();)
            it = *it < static_cast<int>(c->notes.size()) ? std::next(it) : selection_.erase(it);
    repaint();
}

void PianoRollView::visibilityChanged() {
    if (isVisible()) {
        startTimerHz(30);
        if (!trackId_.empty()) session_.setAuditionTrack(trackId_);
    } else {
        stopTimer();
    }
}

void PianoRollView::setTool(Tool t) {
    tool_ = t;
    pointer_.setToggleState(t == Tool::Pointer, juce::dontSendNotification);
    pencil_.setToggleState(t == Tool::Pencil, juce::dontSendNotification);
    eraser_.setToggleState(t == Tool::Eraser, juce::dontSendNotification);
    setMouseCursor(t == Tool::Pencil ? juce::MouseCursor::CrosshairCursor : juce::MouseCursor::NormalCursor);
}

int64_t PianoRollView::grid() const { return std::max(1, snap_.getSelectedId()); }

int64_t PianoRollView::snap(int64_t tick) const {
    const int64_t g = grid();
    if (g <= 1) return tick;
    // Snap on the song's grid, whatever the region's start.
    const auto* c = clip();
    const int64_t start = c ? c->startTick : 0;
    const int64_t song = tick + start;
    return (song + g / 2) / g * g - start;
}

float PianoRollView::tickToX(int64_t tick) const {
    return static_cast<float>(gridArea_.getX() + (static_cast<double>(tick) - scrollTick_) / ynot::kTicksPerQuarter * pixelsPerBeat_);
}
int64_t PianoRollView::xToTick(float x) const {
    return static_cast<int64_t>(std::llround((x - gridArea_.getX()) / pixelsPerBeat_ * ynot::kTicksPerQuarter + scrollTick_));
}
float PianoRollView::pitchToY(int pitch) const {
    return static_cast<float>(gridArea_.getY() + (topPitch_ - pitch) * rowHeight_);
}
int PianoRollView::yToPitch(float y) const {
    return std::clamp(static_cast<int>(std::ceil(topPitch_ - (y - gridArea_.getY()) / rowHeight_)), 0, 127);
}

juce::Rectangle<float> PianoRollView::noteRect(const ynot::MidiNote& n) const {
    const float x0 = tickToX(n.tick), x1 = tickToX(n.tick + n.lengthTick);
    return {x0, pitchToY(n.pitch), std::max(3.f, x1 - x0), rowHeight_};
}

int PianoRollView::noteAt(juce::Point<float> p, bool& nearEnd, bool& nearStart) const {
    nearEnd = nearStart = false;
    const auto* c = clip();
    if (!c) return -1;
    for (int i = static_cast<int>(c->notes.size()) - 1; i >= 0; --i) {
        const auto r = noteRect(c->notes[static_cast<size_t>(i)]);
        if (r.expanded(0.f, 0.f).contains(p)) {
            nearEnd = p.x > r.getRight() - kEdge && r.getWidth() > 2 * kEdge;
            nearStart = !nearEnd && p.x < r.getX() + kEdge && r.getWidth() > 2 * kEdge;
            return i;
        }
    }
    return -1;
}

void PianoRollView::edit(const std::function<std::vector<int>(ynot::Project&)>& fn, bool undo) {
    std::vector<int> sel;
    session_.edit([&](ynot::Project& p) { sel = fn(p); }, undo);
    selection_ = std::set<int>(sel.begin(), sel.end());
    refresh();
}

void PianoRollView::audition(int pitch, int velocity) {
    if (pitch == lastAudition_) return;
    lastAudition_ = pitch;
    session_.auditionNote(pitch, velocity);
}

void PianoRollView::resized() {
    auto r = getLocalBounds().reduced(8, 6);
    auto top = r.removeFromTop(28);
    title_.setBounds(top.removeFromLeft(std::min(320, top.getWidth() / 3)));
    for (auto* b : {&pointer_, &pencil_, &eraser_}) {
        b->setBounds(top.removeFromLeft(72));
        top.removeFromLeft(4);
    }
    top.removeFromLeft(10);
    snap_.setBounds(top.removeFromLeft(100));
    top.removeFromLeft(6);
    quantize_.setBounds(top.removeFromLeft(110));
    top.removeFromLeft(6);
    legato_.setBounds(top.removeFromLeft(80));
    top.removeFromLeft(6);
    scoreButton_.setBounds(top.removeFromLeft(70));
    r.removeFromTop(6);
    score_.setBounds(r);
    velArea_ = r.removeFromBottom(kVelHeight).withTrimmedLeft(kKeysWidth);
    r.removeFromBottom(4);
    keysArea_ = r.removeFromLeft(kKeysWidth);
    // Arrows: left / right on the bottom edge, up / down on the right edge.
    auto side = r.removeFromRight(22);
    up_.setBounds(side.removeFromTop(22).reduced(2));
    down_.setBounds(side.removeFromBottom(22).reduced(2));
    auto bottom = r.removeFromBottom(20);
    left_.setBounds(bottom.removeFromLeft(26).reduced(3, 1));
    right_.setBounds(bottom.removeFromRight(26).reduced(3, 1));
    gridArea_ = r;
}

void PianoRollView::paint(juce::Graphics& g) {
    g.fillAll(theme_.surface);
    const auto* c = clip();
    g.setColour(theme_.background);
    g.fillRect(gridArea_);
    g.fillRect(velArea_);
    if (!c) {
        g.setColour(theme_.textMuted);
        g.drawText("Double-click a MIDI region (or select one and press P) to edit its notes here.", gridArea_,
                   juce::Justification::centred);
        return;
    }
    // Rows: black-key rows darker; C rows labelled.
    {
        juce::Graphics::ScopedSaveState s(g);
        g.reduceClipRegion(gridArea_.getUnion(keysArea_));
        for (int pitch = 127; pitch >= 0; --pitch) {
            const float y = pitchToY(pitch);
            if (y > gridArea_.getBottom() || y + rowHeight_ < gridArea_.getY()) continue;
            if (isBlack(pitch)) {
                g.setColour(theme_.surface.withAlpha(0.6f));
                g.fillRect(juce::Rectangle<float>(static_cast<float>(gridArea_.getX()), y, static_cast<float>(gridArea_.getWidth()), rowHeight_));
            }
            // Keyboard.
            const auto key = juce::Rectangle<float>(static_cast<float>(keysArea_.getX()), y,
                                                    static_cast<float>(keysArea_.getWidth()), rowHeight_);
            // White keys full width; black keys shorter on top, like a real keyboard.
            g.setColour(juce::Colour(0xffe8e8e8));
            g.fillRect(key.reduced(0.f, 0.5f));
            if (isBlack(pitch)) {
                g.setColour(juce::Colour(0xff1c1c1c));
                g.fillRect(key.withWidth(key.getWidth() * 0.62f));
            }
            if (pitch % 12 == 0) {
                g.setColour(juce::Colours::black);
                g.setFont(juce::FontOptions(9.f));
                g.drawText(juce::MidiMessage::getMidiNoteName(pitch, true, true, 3), key.withTrimmedRight(3.f),
                           juce::Justification::centredRight);
                g.setColour(theme_.border.withAlpha(0.6f));
                g.drawHorizontalLine(static_cast<int>(y + rowHeight_), static_cast<float>(gridArea_.getX()),
                                     static_cast<float>(gridArea_.getRight()));
            }
        }
        // Beat and bar lines.
        const int64_t beat = session_.project().beatTicks(), bar = session_.project().barTicks();
        const int64_t g0 = grid() > 1 ? grid() : beat;
        for (int64_t t = (static_cast<int64_t>(scrollTick_) / g0) * g0; tickToX(t) < gridArea_.getRight(); t += g0) {
            const float x = tickToX(t);
            if (x < gridArea_.getX()) continue;
            const int64_t song = t + c->startTick;
            g.setColour(song % bar == 0 ? theme_.textMuted.withAlpha(0.5f)
                                        : song % beat == 0 ? theme_.border : theme_.border.withAlpha(0.35f));
            g.drawVerticalLine(static_cast<int>(x), static_cast<float>(gridArea_.getY()), static_cast<float>(velArea_.getBottom()));
        }
        // Region end.
        const float endX = tickToX(c->lengthTick);
        if (endX < gridArea_.getRight()) {
            g.setColour(juce::Colours::black.withAlpha(0.35f));
            g.fillRect(juce::Rectangle<float>(endX, static_cast<float>(gridArea_.getY()), gridArea_.getRight() - endX,
                                              static_cast<float>(gridArea_.getHeight())));
        }
        // Notes (dragged ones drawn where they're going).
        const int64_t dt = (drag_ == Drag::Move) ? snap(xToTick(dragNow_.x)) - snap(xToTick(dragStart_.x)) : 0;
        const int dp = (drag_ == Drag::Move) ? yToPitch(dragNow_.y) - yToPitch(dragStart_.y) : 0;
        const int64_t dl = (drag_ == Drag::ResizeEnd || drag_ == Drag::ResizeStart)
                               ? snap(xToTick(dragNow_.x)) - snap(xToTick(dragStart_.x)) : 0;
        for (size_t i = 0; i < c->notes.size(); ++i) {
            auto n = c->notes[i];
            const bool sel = selection_.count(static_cast<int>(i)) > 0;
            if (sel && drag_ == Drag::Move) {
                if (copyDrag_) {  // the original stays
                    g.setColour(theme_.primary.withAlpha(0.35f));
                    g.fillRoundedRectangle(noteRect(n).reduced(0.5f), 2.f);
                }
                n.tick = std::max<int64_t>(0, n.tick + dt);
                n.pitch = std::clamp(n.pitch + dp, 0, 127);
            }
            if (sel && drag_ == Drag::ResizeEnd) n.lengthTick = std::max<int64_t>(ynot::kTicksPerQuarter / 32, n.lengthTick + dl);
            if (sel && drag_ == Drag::ResizeStart) {
                const int64_t end = n.tick + n.lengthTick;
                n.tick = std::clamp<int64_t>(n.tick + dl, 0, end - ynot::kTicksPerQuarter / 32);
                n.lengthTick = end - n.tick;
            }
            const auto r = noteRect(n).reduced(0.5f);
            const float v = static_cast<float>(n.velocity) / 127.f;
            g.setColour((sel ? theme_.accent : theme_.secondary).withMultipliedBrightness(0.55f + 0.45f * v));
            g.fillRoundedRectangle(r, 2.f);
            g.setColour(sel ? juce::Colours::white : juce::Colours::black.withAlpha(0.4f));
            g.drawRoundedRectangle(r, 2.f, sel ? 1.5f : 1.f);
        }
        if (drag_ == Drag::Draw) {
            const int64_t len = std::max(grid() > 1 ? grid() : ynot::kTicksPerQuarter / 4, snap(xToTick(dragNow_.x)) - drawTick_);
            g.setColour(theme_.accent.withAlpha(0.8f));
            g.fillRoundedRectangle(noteRect({drawTick_, len, drawPitch_, 100}).reduced(0.5f), 2.f);
        }
        if (drag_ == Drag::Box) {
            g.setColour(theme_.primary.withAlpha(0.2f));
            const auto box = juce::Rectangle<float>(dragStart_, dragNow_);
            g.fillRect(box);
            g.setColour(theme_.primary);
            g.drawRect(box, 1.f);
        }
        // Playhead.
        if (playX_ >= gridArea_.getX()) {
            g.setColour(theme_.accent);
            g.drawVerticalLine(playX_, static_cast<float>(gridArea_.getY()), static_cast<float>(velArea_.getBottom()));
        }
    }
    // Velocity lane.
    {
        juce::Graphics::ScopedSaveState s(g);
        g.reduceClipRegion(velArea_);
        for (size_t i = 0; i < c->notes.size(); ++i) {
            const auto& n = c->notes[i];
            const float x = tickToX(n.tick);
            const float h = (velArea_.getHeight() - 6) * n.velocity / 127.f;
            const bool sel = selection_.count(static_cast<int>(i)) > 0;
            g.setColour(sel ? theme_.accent : theme_.secondary);
            g.fillRect(juce::Rectangle<float>(x, velArea_.getBottom() - h, 3.f, h));
            g.fillEllipse(x - 2.f, velArea_.getBottom() - h - 3.f, 7.f, 7.f);
        }
        g.setColour(theme_.textMuted);
        g.setFont(juce::FontOptions(theme_.bodySize - 3.f));
        g.drawText("Velocity", velArea_.reduced(4).removeFromTop(12), juce::Justification::topLeft);
    }
}

void PianoRollView::timerCallback() {
    const auto* c = clip();
    int x = -1;
    if (c && session_.isPlaying()) {
        const int64_t t = session_.positionTick() - c->startTick;
        if (t >= 0 && t <= c->lengthTick) x = static_cast<int>(tickToX(t));
    }
    if (x != playX_) {
        playX_ = x;
        repaint(gridArea_.getUnion(velArea_));
    }
}

void PianoRollView::mouseDown(const juce::MouseEvent& e) {
    grabKeyboardFocus();
    const auto* c = clip();
    if (!c) return;
    dragStart_ = dragNow_ = e.position;
    lastAudition_ = -1;
    if (keysArea_.contains(e.getPosition())) {  // play the key
        audition(yToPitch(e.position.y));
        return;
    }
    if (velArea_.contains(e.getPosition())) {
        // The velocity bar nearest the mouse.
        int best = -1;
        float dist = 8.f;
        for (size_t i = 0; i < c->notes.size(); ++i)
            if (const float d = std::abs(tickToX(c->notes[i].tick) - e.position.x); d < dist) dist = d, best = static_cast<int>(i);
        if (best >= 0) {
            if (!selection_.count(best)) selection_ = {best};
            drag_ = Drag::Velocity;
            session_.recordUndoStep();
            mouseDrag(e);
        }
        return;
    }
    if (!gridArea_.contains(e.getPosition())) return;
    bool nearEnd = false, nearStart = false;
    const int hit = noteAt(e.position, nearEnd, nearStart);
    if (tool_ == Tool::Eraser || e.mods.isPopupMenu()) {
        if (hit >= 0) {
            edit([&](ynot::Project& p) {
                ynot::deleteNotes(p, trackId_, clipId_, {hit});
                return std::vector<int>{};
            });
        }
        drag_ = Drag::Erase;
        return;
    }
    if (hit >= 0) {
        if (e.mods.isShiftDown()) {
            if (!selection_.erase(hit)) selection_.insert(hit);
        } else if (!selection_.count(hit)) {
            selection_ = {hit};
        }
        dragNote_ = hit;
        copyDrag_ = e.mods.isAltDown();
        drag_ = nearEnd ? Drag::ResizeEnd : nearStart ? Drag::ResizeStart : Drag::Move;
        const auto& n = c->notes[static_cast<size_t>(hit)];
        newLength_ = n.lengthTick;
        audition(n.pitch, n.velocity);
        repaint();
        return;
    }
    if (tool_ == Tool::Pencil) {
        drawTick_ = std::max<int64_t>(0, grid() > 1 ? (snap(xToTick(e.position.x)) > xToTick(e.position.x)
                                                           ? snap(xToTick(e.position.x)) - grid()
                                                           : snap(xToTick(e.position.x)))
                                                    : xToTick(e.position.x));
        drawPitch_ = yToPitch(e.position.y);
        drag_ = Drag::Draw;
        audition(drawPitch_);
        repaint();
        return;
    }
    if (!e.mods.isShiftDown()) selection_.clear();
    drag_ = Drag::Box;
    repaint();
}

void PianoRollView::mouseDrag(const juce::MouseEvent& e) {
    dragNow_ = e.position;
    if (drag_ == Drag::Move && copyDrag_ != e.mods.isAltDown()) {  // Option pressed or let go mid-drag
        copyDrag_ = e.mods.isAltDown();
        setMouseCursor(copyDrag_ ? juce::MouseCursor::CopyingCursor : juce::MouseCursor::NormalCursor);
    }
    const auto* c = clip();
    if (!c) return;
    if (keysArea_.contains(e.getPosition()) && drag_ == Drag::None) {
        audition(yToPitch(e.position.y));
        return;
    }
    if (drag_ == Drag::Velocity) {
        const int v = std::clamp(static_cast<int>(std::lround((velArea_.getBottom() - e.position.y) / (velArea_.getHeight() - 6) * 127)), 1, 127);
        std::vector<int> sel(selection_.begin(), selection_.end());
        edit([&](ynot::Project& p) { return ynot::setNoteVelocity(p, trackId_, clipId_, sel, v); }, false);
        return;
    }
    if (drag_ == Drag::Erase) {
        bool a, b;
        const int hit = noteAt(e.position, a, b);
        if (hit >= 0)
            edit([&](ynot::Project& p) {
                ynot::deleteNotes(p, trackId_, clipId_, {hit});
                return std::vector<int>{};
            });
        return;
    }
    if (drag_ == Drag::Move) audition(std::clamp(c->notes[static_cast<size_t>(dragNote_)].pitch + yToPitch(e.position.y) - yToPitch(dragStart_.y), 0, 127));
    repaint();
}

void PianoRollView::mouseUp(const juce::MouseEvent& e) {
    dragNow_ = e.position;
    if (drag_ == Drag::Move) copyDrag_ = e.mods.isAltDown();  // like Logic: Option held at release = copy
    const auto* c = clip();
    const auto d = drag_;
    drag_ = Drag::None;
    if (!c) return;
    std::vector<int> sel(selection_.begin(), selection_.end());
    switch (d) {
        case Drag::Move: {
            const int64_t dt = snap(xToTick(dragNow_.x)) - snap(xToTick(dragStart_.x));
            const int dp = yToPitch(dragNow_.y) - yToPitch(dragStart_.y);
            if (dt == 0 && dp == 0) break;
            if (copyDrag_)
                edit([&](ynot::Project& p) {
                    auto copies = ynot::copyNotes(p, trackId_, clipId_, sel);
                    int64_t first = std::numeric_limits<int64_t>::max();
                    for (int i : sel) first = std::min(first, c->notes[static_cast<size_t>(i)].tick);
                    auto added = ynot::pasteNotes(p, trackId_, clipId_, copies, std::max<int64_t>(0, first + dt));
                    return ynot::moveNotes(p, trackId_, clipId_, added, 0, dp);
                });
            else
                edit([&](ynot::Project& p) { return ynot::moveNotes(p, trackId_, clipId_, sel, dt, dp); });
            break;
        }
        case Drag::ResizeEnd:
        case Drag::ResizeStart: {
            const int64_t dl = snap(xToTick(dragNow_.x)) - snap(xToTick(dragStart_.x));
            if (dl != 0)
                edit([&](ynot::Project& p) { return ynot::resizeNotes(p, trackId_, clipId_, sel, dl, d == Drag::ResizeStart); });
            if (!selection_.empty()) newLength_ = c->notes[static_cast<size_t>(*selection_.begin())].lengthTick;
            break;
        }
        case Drag::Draw: {
            const int64_t base = grid() > 1 ? grid() : ynot::kTicksPerQuarter / 4;
            int64_t len = snap(xToTick(dragNow_.x)) - drawTick_;
            if (len < base) len = newLength_ > 0 ? newLength_ : base;
            newLength_ = len;
            edit([&](ynot::Project& p) { return ynot::addNotes(p, trackId_, clipId_, {{drawTick_, len, drawPitch_, 100}}); });
            break;
        }
        case Drag::Box: {
            const auto found = ynot::notesInRect(*c, xToTick(std::min(dragStart_.x, dragNow_.x)), xToTick(std::max(dragStart_.x, dragNow_.x)),
                                                 yToPitch(std::max(dragStart_.y, dragNow_.y)), yToPitch(std::min(dragStart_.y, dragNow_.y)));
            for (int i : found) selection_.insert(i);
            break;
        }
        default: break;
    }
    copyDrag_ = false;
    repaint();
}

void PianoRollView::mouseDoubleClick(const juce::MouseEvent& e) {
    if (tool_ != Tool::Pointer || !gridArea_.contains(e.getPosition())) return;
    bool a, b;
    if (noteAt(e.position, a, b) >= 0) return;
    const int64_t len = newLength_ > 0 ? newLength_ : std::max<int64_t>(grid(), ynot::kTicksPerQuarter / 4);
    const int64_t t = std::max<int64_t>(0, snap(xToTick(e.position.x)) > xToTick(e.position.x) ? snap(xToTick(e.position.x)) - grid()
                                                                                                : snap(xToTick(e.position.x)));
    const int pitch = yToPitch(e.position.y);
    edit([&](ynot::Project& p) { return ynot::addNotes(p, trackId_, clipId_, {{t, len, pitch, 100}}); });
    audition(pitch);
}

void PianoRollView::mouseMove(const juce::MouseEvent& e) {
    if (tool_ != Tool::Pointer) return;
    bool nearEnd = false, nearStart = false;
    const int hit = gridArea_.contains(e.getPosition()) ? noteAt(e.position, nearEnd, nearStart) : -1;
    setMouseCursor(hit >= 0 && (nearEnd || nearStart) ? juce::MouseCursor::LeftRightResizeCursor
                   : hit >= 0                         ? juce::MouseCursor::DraggingHandCursor
                                                      : juce::MouseCursor::NormalCursor);
}

void PianoRollView::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w) {
    if (e.mods.isCommandDown() || e.mods.isCtrlDown()) {  // zoom around the mouse
        const int64_t anchor = xToTick(e.position.x);
        pixelsPerBeat_ = std::clamp(pixelsPerBeat_ * (w.deltaY > 0 ? 1.15 : 1 / 1.15), 8.0, 600.0);
        scrollTick_ = std::max(0.0, static_cast<double>(anchor) - (e.position.x - gridArea_.getX()) / pixelsPerBeat_ * ynot::kTicksPerQuarter);
    } else if (e.mods.isShiftDown() || std::abs(w.deltaX) > std::abs(w.deltaY)) {
        const float d = std::abs(w.deltaX) > 0 ? w.deltaX : w.deltaY;
        scrollTick_ = std::max(0.0, scrollTick_ - d * 400.0 / pixelsPerBeat_ * ynot::kTicksPerQuarter / 8);
    } else {
        topPitch_ = std::clamp(topPitch_ + w.deltaY * 24, 12.0, 127.0);
    }
    repaint();
}

bool PianoRollView::keyPressed(const juce::KeyPress& key) {
    const auto* c = clip();
    if (!c) return false;
    std::vector<int> sel(selection_.begin(), selection_.end());
    const auto mods = key.getModifiers();
    const bool cmd = mods.isCommandDown();
    const auto k = key.getKeyCode();
    if (k == juce::KeyPress::escapeKey) {
        selection_.clear();
        repaint();
        return true;
    }
    if (!cmd && mods.isShiftDown() && (k == 'E' || k == 'e')) {  // Logic: select equal (same pitch)
        for (int i : ynot::selectSamePitch(*c, sel)) selection_.insert(i);
        repaint();
        return true;
    }
    if (!cmd && mods.isShiftDown() && (k == 'V' || k == 'v')) {  // select notes at or above the selection's velocity
        int minVel = 127;
        for (int i : sel) minVel = std::min(minVel, c->notes[static_cast<size_t>(i)].velocity);
        if (sel.empty()) minVel = 100;
        selection_.clear();
        for (int i : ynot::selectVelocityAtLeast(*c, minVel)) selection_.insert(i);
        repaint();
        return true;
    }
    if (cmd && (k == 'A' || k == 'a')) {
        selection_.clear();
        for (int i = 0; i < static_cast<int>(c->notes.size()); ++i) selection_.insert(i);
        repaint();
        return true;
    }
    if (cmd && (k == 'C' || k == 'c' || k == 'X' || k == 'x')) {
        clipboard_ = ynot::copyNotes(session_.project(), trackId_, clipId_, sel);
        if (k == 'X' || k == 'x')
            edit([&](ynot::Project& p) {
                ynot::deleteNotes(p, trackId_, clipId_, sel);
                return std::vector<int>{};
            });
        return true;
    }
    if (cmd && (k == 'V' || k == 'v') && !clipboard_.empty()) {
        const int64_t at = std::max<int64_t>(0, snap(session_.positionTick() - c->startTick));
        edit([&](ynot::Project& p) { return ynot::pasteNotes(p, trackId_, clipId_, clipboard_, at); });
        return true;
    }
    if (cmd && (k == 'D' || k == 'd') && !sel.empty()) {
        edit([&](ynot::Project& p) { return ynot::duplicateNotes(p, trackId_, clipId_, sel); });
        return true;
    }
    if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey) {
        if (sel.empty()) return true;
        edit([&](ynot::Project& p) {
            ynot::deleteNotes(p, trackId_, clipId_, sel);
            return std::vector<int>{};
        });
        return true;
    }
    if (!cmd && (k == 'Q' || k == 'q')) {
        std::vector<int> target = sel;
        if (target.empty())
            for (int i = 0; i < static_cast<int>(c->notes.size()); ++i) target.push_back(i);
        ynot::QuantizeSettings q;
        q.gridTicks = std::max<int64_t>(ynot::kGrid1_32 / 2, grid() > 1 ? grid() : ynot::kGrid1_16);
        const bool keep = !sel.empty();
        edit([&](ynot::Project& p) {
            auto r = ynot::quantizeNotes(p, trackId_, clipId_, target, q);
            return keep ? r : std::vector<int>{};
        });
        return true;
    }
    if ((k == juce::KeyPress::upKey || k == juce::KeyPress::downKey) && !sel.empty()) {
        const int step = (mods.isShiftDown() ? 12 : 1) * (k == juce::KeyPress::upKey ? 1 : -1);
        edit([&](ynot::Project& p) { return ynot::moveNotes(p, trackId_, clipId_, sel, 0, step); });
        if (!selection_.empty()) {
            lastAudition_ = -1;
            audition(clip()->notes[static_cast<size_t>(*selection_.begin())].pitch);
        }
        return true;
    }
    if ((k == juce::KeyPress::leftKey || k == juce::KeyPress::rightKey) && !sel.empty()) {
        const int64_t step = (grid() > 1 ? grid() : ynot::kTicksPerQuarter / 16) * (k == juce::KeyPress::rightKey ? 1 : -1);
        edit([&](ynot::Project& p) { return ynot::moveNotes(p, trackId_, clipId_, sel, step, 0); });
        return true;
    }
    return false;
}

}  // namespace ynotapp
