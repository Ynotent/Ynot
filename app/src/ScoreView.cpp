#include "ScoreView.h"

#include <cmath>

#include "ynot/analysis.hpp"

namespace ynotapp {

namespace {
constexpr float kGap = 9.f;          // staff line spacing
constexpr float kHalf = kGap / 2;    // one diatonic step
constexpr float kSystemH = 190.f;    // treble + bass + room
constexpr float kTrebleBottom = 70.f;   // y of the treble staff's bottom line, inside a system
constexpr float kBassBottom = 150.f;    // y of the bass staff's bottom line
constexpr int kTrebleLine0 = 37;     // E4
constexpr int kBassLine0 = 25;       // G2
constexpr float kLeft = 70.f;        // clef + time signature room
const juce::Colour kPaper(0xfff7f4ec), kInk(0xff1b1b1f);
}  // namespace

ScoreView::ScoreView(Session& session, const Theme& theme) : session_(session), theme_(theme) { startTimerHz(20); }
ScoreView::~ScoreView() { stopTimer(); }

void ScoreView::setClip(const std::string& trackId, const std::string& clipId) {
    trackId_ = trackId;
    clipId_ = clipId;
    scrollY_ = 0;
    refresh();
}

void ScoreView::refresh() {
    bars_.clear();
    if (const auto* c = ynot::findMidiClip(session_.project(), trackId_, clipId_)) {
        // Sharps or flats from the region's own key.
        if (!c->notes.empty()) {
            const auto key = ynot::detectKey(ynot::chromaFromNotes(c->notes, 0, c->lengthTick));
            flats_ = ynot::keyUsesFlats(key.tonic, key.minor);
        }
        bars_ = ynot::layoutScore(*c, session_.project(), flats_);
    }
    layoutSystems();
    repaint();
}

void ScoreView::layoutSystems() {
    systems_.clear();
    const float width = std::max(300.f, static_cast<float>(getWidth()) - 20.f);
    System sys;
    sys.top = 10.f;
    float x = kLeft;
    for (int b = 0; b < static_cast<int>(bars_.size()); ++b) {
        int events = 0;
        for (const auto* st : {&bars_[static_cast<size_t>(b)].treble, &bars_[static_cast<size_t>(b)].bass})
            events = std::max(events, static_cast<int>(st->size()));
        const float w = std::max(150.f, static_cast<float>(bars_[static_cast<size_t>(b)].sixteenths) * 11.f + events * 10.f);
        if (!sys.barX.empty() && x + w > width) {
            sys.lastBar = b - 1;
            systems_.push_back(sys);
            sys = {};
            sys.top = systems_.back().top + kSystemH;
            x = kLeft;
        }
        if (sys.barX.empty()) sys.firstBar = b;
        sys.barX.push_back(x);
        sys.barW.push_back(w);
        x += w;
    }
    if (!sys.barX.empty()) {
        sys.lastBar = static_cast<int>(bars_.size()) - 1;
        systems_.push_back(sys);
    }
}

float ScoreView::stepY(int step, bool treble, float systemTop) const {
    return systemTop - scrollY_ + (treble ? kTrebleBottom - (step - kTrebleLine0) * kHalf : kBassBottom - (step - kBassLine0) * kHalf);
}

void ScoreView::paint(juce::Graphics& g) {
    g.fillAll(kPaper);
    heads_.clear();
    if (bars_.empty()) {
        g.setColour(kInk.withAlpha(0.6f));
        g.drawText("Double-click a MIDI region (or select one and press N) to see it as a score.", getLocalBounds(),
                   juce::Justification::centred);
        return;
    }
    if (systems_.empty()) layoutSystems();
    const auto& p = session_.project();
    const auto* clip = ynot::findMidiClip(p, trackId_, clipId_);
    const int64_t play = clip ? session_.positionTick() - clip->startTick : -1;
    g.setColour(kInk);
    for (size_t si = 0; si < systems_.size(); ++si) {
        const auto& sys = systems_[si];
        const float top = sys.top - scrollY_;
        if (top > getHeight() || top + kSystemH < 0) continue;
        const float right = sys.barX.back() + sys.barW.back();
        // Staff lines.
        g.setColour(kInk.withAlpha(0.8f));
        for (int i = 0; i < 5; ++i) {
            g.drawHorizontalLine(static_cast<int>(top + kTrebleBottom - i * kGap), 12.f, right);
            g.drawHorizontalLine(static_cast<int>(top + kBassBottom - i * kGap), 12.f, right);
        }
        // System line and brace-ish bracket.
        g.fillRect(juce::Rectangle<float>(12.f, top + kTrebleBottom - 4 * kGap, 1.5f, kBassBottom - kTrebleBottom + 4 * kGap));
        g.fillRect(juce::Rectangle<float>(6.f, top + kTrebleBottom - 4 * kGap, 3.f, kBassBottom - kTrebleBottom + 4 * kGap));
        // Clefs (drawn).
        {
            // Treble clef: a curl around the G line, a tall stroke and a tail.
            juce::Path tc;
            const float gy = top + kTrebleBottom - kGap;  // G4 line
            const float cx = 30.f;
            tc.startNewSubPath(cx + 2.f, top + kTrebleBottom + 14.f);
            tc.quadraticTo(cx - 6.f, top + kTrebleBottom + 16.f, cx - 4.f, top + kTrebleBottom + 8.f);
            tc.startNewSubPath(cx, top + kTrebleBottom + 12.f);
            tc.lineTo(cx + 3.f, top + kTrebleBottom - 4 * kGap - 10.f);
            tc.quadraticTo(cx + 12.f, top + kTrebleBottom - 4 * kGap - 2.f, cx - 6.f, gy - 12.f);
            tc.quadraticTo(cx - 14.f, gy - 2.f, cx - 4.f, gy + 8.f);
            tc.quadraticTo(cx + 10.f, gy + 10.f, cx + 9.f, gy - 1.f);
            tc.quadraticTo(cx + 6.f, gy - 9.f, cx - 1.f, gy - 2.f);
            g.strokePath(tc, juce::PathStrokeType(2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            // Bass clef: a hook from the F line, and two dots either side of it.
            const float fy = top + kBassBottom - 3 * kGap;  // F3 line
            juce::Path bc;
            bc.startNewSubPath(cx - 6.f, fy);
            bc.quadraticTo(cx - 5.f, fy - 9.f, cx + 4.f, fy - 8.f);
            bc.quadraticTo(cx + 13.f, fy - 5.f, cx + 9.f, fy + 8.f);
            bc.quadraticTo(cx + 3.f, fy + 20.f, cx - 9.f, fy + 26.f);
            g.strokePath(bc, juce::PathStrokeType(2.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.fillEllipse(cx - 9.f, fy - 2.5f, 5.f, 5.f);
            g.fillEllipse(cx + 15.f, fy - kHalf - 2.f, 4.f, 4.f);
            g.fillEllipse(cx + 15.f, fy + kHalf - 2.f, 4.f, 4.f);
        }
        if (si == 0) {  // time signature
            g.setFont(juce::FontOptions(19.f, juce::Font::bold));
            for (float base : {kTrebleBottom, kBassBottom}) {
                g.drawText(juce::String(p.timeSigNumerator), 46, static_cast<int>(top + base - 4 * kGap), 18, static_cast<int>(2 * kGap),
                           juce::Justification::centred);
                g.drawText(juce::String(p.timeSigDenominator), 46, static_cast<int>(top + base - 2 * kGap), 18,
                           static_cast<int>(2 * kGap), juce::Justification::centred);
            }
        }
        for (int b = sys.firstBar; b <= sys.lastBar; ++b) {
            const auto& bar = bars_[static_cast<size_t>(b)];
            const float bx = sys.barX[static_cast<size_t>(b - sys.firstBar)], bw = sys.barW[static_cast<size_t>(b - sys.firstBar)];
            const float unit = (bw - 24.f) / static_cast<float>(bar.sixteenths);
            // Bar line at the end, and the bar number.
            g.setColour(kInk);
            g.fillRect(juce::Rectangle<float>(bx + bw - 1.f, top + kTrebleBottom - 4 * kGap, 1.2f, kBassBottom - kTrebleBottom + 4 * kGap));
            g.setFont(juce::FontOptions(10.f));
            g.setColour(kInk.withAlpha(0.5f));
            g.drawText(juce::String(b + 1), static_cast<int>(bx + 2), static_cast<int>(top + kTrebleBottom - 4 * kGap - 16), 30, 12,
                       juce::Justification::left);
            // Playhead.
            if (play >= bar.startTick && play < bar.startTick + bar.sixteenths * (ynot::kTicksPerQuarter / 4)) {
                const float px = bx + 14.f + static_cast<float>(play - bar.startTick) / static_cast<float>(ynot::kTicksPerQuarter / 4) * unit;
                g.setColour(theme_.accent.withAlpha(0.8f));
                g.fillRect(juce::Rectangle<float>(px, top + kTrebleBottom - 4 * kGap - 8, 2.f, kBassBottom - kTrebleBottom + 4 * kGap + 16));
            }
            for (int staff = 0; staff < 2; ++staff) {
                const bool treble = staff == 0;
                const auto& evs = treble ? bar.treble : bar.bass;
                const float lineTop = top + (treble ? kTrebleBottom : kBassBottom) - 4 * kGap;
                const float lineBottom = top + (treble ? kTrebleBottom : kBassBottom);
                const int middleStep = treble ? kTrebleLine0 + 4 : kBassLine0 + 4;
                for (size_t ei = 0; ei < evs.size(); ++ei) {
                    const auto& ev = evs[ei];
                    const float x = bx + 14.f + static_cast<float>((ev.tick - bar.startTick) / (ynot::kTicksPerQuarter / 4)) * unit;
                    g.setColour(kInk);
                    if (ev.rest) {
                        const float my = lineTop + 2 * kGap;
                        if (ev.value == 1) {
                            const float cx = ev.sixteenths == bar.sixteenths ? bx + bw / 2 - 6 : x;
                            g.fillRect(juce::Rectangle<float>(cx, lineTop + kGap, 12.f, kHalf));  // hangs from line 4
                        } else if (ev.value == 2) {
                            g.fillRect(juce::Rectangle<float>(x, my - kHalf, 12.f, kHalf));  // sits on the middle line
                        } else if (ev.value == 4) {
                            juce::Path z;
                            z.startNewSubPath(x + 2, my - 12);
                            z.lineTo(x + 8, my - 5);
                            z.lineTo(x + 2, my + 1);
                            z.lineTo(x + 8, my + 8);
                            z.quadraticTo(x, my + 6, x + 4, my + 13);
                            g.strokePath(z, juce::PathStrokeType(2.2f));
                        } else {
                            const int flags = ev.value == 16 ? 2 : 1;
                            for (int f = 0; f < flags; ++f) {
                                g.fillEllipse(x + 1, my - 6 + f * 7.f, 4.5f, 4.5f);
                                g.drawLine(x + 5, my - 4 + f * 7.f, x + 9, my - 6 + f * 7.f, 1.4f);
                            }
                            g.drawLine(x + 9, my - 6, x + 4, my + 10, 1.6f);
                        }
                        if (ev.dotted) g.fillEllipse(x + 14, my - 4, 3.5f, 3.5f);
                        continue;
                    }
                    // Notes: heads, ledger lines, accidentals, stem, flags, dots, ties.
                    double avg = 0;
                    for (const auto& n : ev.notes) avg += n.step;
                    avg /= static_cast<double>(ev.notes.size());
                    const bool stemUp = avg < middleStep;
                    float hiY = 1e9f, loY = -1e9f;
                    const bool playing = play >= ev.tick && play < ev.tick + ev.sixteenths * (ynot::kTicksPerQuarter / 4);
                    for (size_t ni = 0; ni < ev.notes.size(); ++ni) {
                        const auto& n = ev.notes[ni];
                        const float y = stepY(n.step, treble, sys.top);
                        hiY = std::min(hiY, y);
                        loY = std::max(loY, y);
                        // A second neighbour in a chord sits beside it.
                        const bool shift = ni > 0 && n.step - ev.notes[ni - 1].step == 1;
                        const float hx = x + (shift ? (stemUp ? 9.f : -9.f) : 0.f);
                        // Ledger lines.
                        g.setColour(kInk);
                        for (float ly = lineTop - kGap; ly >= y - 1; ly -= kGap) g.drawHorizontalLine(static_cast<int>(ly), hx - 4, hx + 14);
                        for (float ly = lineBottom + kGap; ly <= y + 1; ly += kGap) g.drawHorizontalLine(static_cast<int>(ly), hx - 4, hx + 14);
                        const auto head = juce::Rectangle<float>(hx, y - kHalf + 0.5f, 11.f, kGap - 1.f);
                        heads_.push_back({head.translated(0, 0), n.pitch});
                        g.setColour(playing ? theme_.primary : kInk);
                        juce::Path hp;
                        hp.addEllipse(head);
                        hp.applyTransform(juce::AffineTransform::rotation(-0.35f, head.getCentreX(), head.getCentreY()));
                        if (ev.value <= 2) g.strokePath(hp, juce::PathStrokeType(1.6f));
                        else g.fillPath(hp);
                        if (n.accidental != 0) {
                            g.setFont(juce::FontOptions(15.f, juce::Font::bold));
                            g.drawText(n.accidental > 0 ? "#" : "b", static_cast<int>(hx - 13), static_cast<int>(y - 9), 11, 18,
                                       juce::Justification::centred);
                        }
                        if (ev.dotted) g.fillEllipse(hx + 14, y - 2, 3.5f, 3.5f);
                        if (ev.tiedToNext) {
                            juce::Path tie;
                            const float dir = stemUp ? 1.f : -1.f;
                            const float tx0 = hx + 12, tx1 = hx + 12 + std::max(14.f, ev.sixteenths * unit - 8.f);
                            tie.startNewSubPath(tx0, y + dir * 6);
                            tie.quadraticTo((tx0 + tx1) / 2, y + dir * 13, tx1, y + dir * 6);
                            g.strokePath(tie, juce::PathStrokeType(1.3f));
                        }
                    }
                    if (ev.value >= 2) {  // stems (not on whole notes)
                        g.setColour(playing ? theme_.primary : kInk);
                        const float sx = stemUp ? x + 10.5f : x + 0.5f;
                        const float y0 = stemUp ? loY : hiY, y1 = stemUp ? hiY - 30.f : loY + 30.f;
                        g.drawLine(sx, y0, sx, y1, 1.3f);
                        const int flags = ev.value == 8 ? 1 : ev.value == 16 ? 2 : 0;
                        for (int f = 0; f < flags; ++f) {
                            juce::Path fl;
                            const float fy = y1 + (stemUp ? f * 7.f : -f * 7.f);
                            fl.startNewSubPath(sx, fy);
                            fl.quadraticTo(sx + 9, fy + (stemUp ? 8.f : -8.f), sx + 7, fy + (stemUp ? 18.f : -18.f));
                            g.strokePath(fl, juce::PathStrokeType(1.6f));
                        }
                    }
                }
            }
        }
    }
}

void ScoreView::mouseDown(const juce::MouseEvent& e) {
    for (const auto& h : heads_)
        if (h.head.expanded(3.f).contains(e.position)) {
            held_ = h.pitch;
            session_.keyboardState().noteOn(1, h.pitch, 0.8f);  // hear it
            return;
        }
    // Click a bar: move the playhead there.
    const auto* clip = ynot::findMidiClip(session_.project(), trackId_, clipId_);
    if (!clip) return;
    for (const auto& sys : systems_)
        for (int b = sys.firstBar; b <= sys.lastBar; ++b) {
            const float bx = sys.barX[static_cast<size_t>(b - sys.firstBar)], bw = sys.barW[static_cast<size_t>(b - sys.firstBar)];
            const float top = sys.top - scrollY_;
            if (e.position.x >= bx && e.position.x < bx + bw && e.position.y >= top && e.position.y < top + kSystemH) {
                const auto& bar = bars_[static_cast<size_t>(b)];
                const float unit = (bw - 24.f) / static_cast<float>(bar.sixteenths);
                const int s = std::clamp(static_cast<int>((e.position.x - bx - 14.f) / unit), 0, bar.sixteenths - 1);
                session_.seekToTick(clip->startTick + bar.startTick + s * (ynot::kTicksPerQuarter / 4));
                return;
            }
        }
}

void ScoreView::mouseUp(const juce::MouseEvent&) {
    if (held_ >= 0) session_.keyboardState().noteOff(1, held_, 0.f);
    held_ = -1;
}

void ScoreView::mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& w) {
    const float content = systems_.empty() ? 0.f : systems_.back().top + kSystemH;
    scrollY_ = std::clamp(scrollY_ - w.deltaY * 200.f, 0.f, std::max(0.f, content - static_cast<float>(getHeight())));
    repaint();
}

void ScoreView::timerCallback() {
    if (!isShowing()) return;
    const int64_t t = session_.positionTick();
    if (t != lastTick_) {
        lastTick_ = t;
        repaint();
    }
}

}  // namespace ynotapp
