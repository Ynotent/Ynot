// The big position counter in the transport bar: bars | beats | ticks above minutes:seconds,
// with the tempo and time signature at the playhead. Click it to switch which is large.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>

#include "QuantizeMenus.h"
#include "Session.h"
#include "Theme.h"

namespace ynotapp {

class CounterDisplay : public juce::Component, private juce::Timer {
public:
    CounterDisplay(Session& session, const Theme& theme) : session_(session), theme_(theme) { startTimerHz(30); }
    ~CounterDisplay() override { stopTimer(); }

    // The tempo (top right) works like the tempo button: drag up/down to change it (Shift:
    // fine), double-click to type it. Clicking anywhere else swaps bars/beats and time.
    std::function<void()> onTempoDragStart, onTempoDoubleClick;
    std::function<void(double steps, bool fine)> onTempoDrag;
    juce::Rectangle<int> tempoArea() const {
        auto inner = getLocalBounds().reduced(10, 4);
        auto right = inner.removeFromRight(70);
        return right.removeFromTop(right.getHeight() / 2).expanded(4, 4);
    }
    void mouseMove(const juce::MouseEvent& e) override {
        setMouseCursor(tempoArea().contains(e.getPosition()) ? juce::MouseCursor::UpDownResizeCursor
                                                             : juce::MouseCursor::NormalCursor);
    }
    void mouseDown(const juce::MouseEvent& e) override {
        onTempo_ = tempoArea().contains(e.getPosition());
        dragging_ = false;
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        if (!onTempo_) return;
        const int dy = e.getDistanceFromDragStartY();
        if (!dragging_ && std::abs(dy) < 4) return;
        if (!dragging_) {
            dragging_ = true;
            if (onTempoDragStart) onTempoDragStart();
        }
        if (onTempoDrag) onTempoDrag(e.mods.isShiftDown() ? -dy / 4.0 : std::trunc(-dy / 4.0), e.mods.isShiftDown());
        repaint();
    }
    void mouseUp(const juce::MouseEvent&) override {
        if (dragging_ || onTempo_) {
            dragging_ = false;
            return;
        }
        barsFirst_ = !barsFirst_;
        repaint();
    }
    void mouseDoubleClick(const juce::MouseEvent& e) override {
        if (tempoArea().contains(e.getPosition()) && onTempoDoubleClick) onTempoDoubleClick();
    }

    void paint(juce::Graphics& g) override {
        auto r = getLocalBounds().toFloat();
        g.setColour(theme_.background);
        g.fillRoundedRectangle(r, 6.f);
        g.setColour(session_.isRecording() ? theme_.record : theme_.border);
        g.drawRoundedRectangle(r.reduced(0.5f), 6.f, 1.f);
        if (!session_.hasProject()) return;
        const auto& p = session_.project();
        const int64_t tick = std::max<int64_t>(0, session_.positionTick());
        const int64_t bar = tick / p.barTicks() + 1, beat = (tick % p.barTicks()) / p.beatTicks() + 1,
                      sub = tick % p.beatTicks();
        const juce::String bars = juce::String(bar).paddedLeft(' ', 3) + " | " + juce::String(beat) + " | " +
                                  juce::String(sub).paddedLeft('0', 3);
        const double secs = std::max(0.0, session_.positionSeconds());
        const int mins = static_cast<int>(secs / 60.0);
        const juce::String time = juce::String(mins) + ":" + juce::String(secs - mins * 60.0, 3).paddedLeft('0', 6);
        auto inner = getLocalBounds().reduced(10, 4);
        auto right = inner.removeFromRight(70);
        g.setColour(theme_.text);
        // As large as fits: the height, and the width (the bars line is about 13 characters).
        const float big = std::min(static_cast<float>(inner.getHeight()) * 0.52f, static_cast<float>(inner.getWidth()) / 7.6f);
        g.setFont(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), big, juce::Font::bold));
        g.drawText(barsFirst_ ? bars : time, inner.removeFromTop(inner.getHeight() * 3 / 5), juce::Justification::centredLeft);
        g.setColour(theme_.textMuted);
        g.setFont(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), static_cast<float>(inner.getHeight()) * 0.75f,
                                    juce::Font::plain));
        g.drawText(barsFirst_ ? time : bars, inner, juce::Justification::centredLeft);
        g.setFont(juce::FontOptions(theme_.bodySize - 1.f));
        g.drawText(bpmText(p.tempoAt(tick)) + " BPM", right.removeFromTop(right.getHeight() / 2), juce::Justification::centredRight);
        g.drawText(juce::String(p.timeSigNumerator) + "/" + juce::String(p.timeSigDenominator), right,
                   juce::Justification::centredRight);
    }

private:
    void timerCallback() override {
        const int64_t t = session_.positionTick();
        const double bpm = session_.hasProject() ? session_.project().tempoAt(std::max<int64_t>(0, t)) : 0;
        const int sig = session_.hasProject() ? session_.project().timeSigNumerator * 100 + session_.project().timeSigDenominator : 0;
        if (t != lastTick_ || session_.isRecording() != lastRec_ || bpm != lastBpm_ || sig != lastSig_) {
            lastTick_ = t;
            lastBpm_ = bpm;
            lastSig_ = sig;
            lastRec_ = session_.isRecording();
            repaint();
        }
    }
    Session& session_;
    const Theme& theme_;
    bool barsFirst_ = true, lastRec_ = false, onTempo_ = false, dragging_ = false;
    double lastBpm_ = 0;
    int lastSig_ = 0;
    int64_t lastTick_ = -1;
};

}  // namespace ynotapp
