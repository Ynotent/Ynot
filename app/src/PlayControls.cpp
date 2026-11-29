#include "PlayControls.h"

#include <cmath>

namespace ynotapp {

namespace {
bool isBlack(int note) {
    const int n = note % 12;
    return n == 1 || n == 3 || n == 6 || n == 8 || n == 10;
}
constexpr int kPadBase = 36;  // pads play C1 up (General MIDI drums: kick, rim, snare...)
}  // namespace

PlayControls::PlayControls(Session& session, const Theme& theme) : session_(session), theme_(theme) {
    for (auto* b : {&octDown_, &octUp_, &trDown_, &trUp_, &view_}) {
        b->setMouseClickGrabsKeyboardFocus(false);
        b->setWantsKeyboardFocus(false);
        addAndMakeVisible(*b);
    }
    octDown_.setTooltip("Octave down (Z)");
    octUp_.setTooltip("Octave up (X)");
    trDown_.setTooltip("Transpose down a semitone");
    trUp_.setTooltip("Transpose up a semitone");
    view_.setTooltip("Switch between the piano keys and the Controller view (lights up as you play your MIDI keyboard)");
    view_.setClickingTogglesState(true);
    view_.setColour(juce::TextButton::buttonOnColourId, theme.primary);
    octDown_.onClick = [this] { octave(-1); };
    octUp_.onClick = [this] { octave(1); };
    trDown_.onClick = [this] { transpose(-1); };
    trUp_.onClick = [this] { transpose(1); };
    view_.onClick = [this] { setControllerView(view_.getToggleState()); };
    for (auto* l : {&octLabel_, &trLabel_, &bendLabel_, &modLabel_}) {
        l->setJustificationType(juce::Justification::centred);
        l->setColour(juce::Label::textColourId, theme.textMuted);
        l->setFont(juce::FontOptions(11.f));
        l->setInterceptsMouseClicks(false, false);
        addAndMakeVisible(*l);
    }
    for (auto* s : {&bend_, &mod_}) {
        s->setSliderStyle(juce::Slider::LinearBarVertical);
        s->setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        s->setMouseClickGrabsKeyboardFocus(false);
        s->setWantsKeyboardFocus(false);
        s->setColour(juce::Slider::trackColourId, theme.primary.withAlpha(0.7f));
        s->setColour(juce::Slider::backgroundColourId, theme.background);
        addAndMakeVisible(*s);
    }
    bend_.setRange(0, 16383, 1);
    bend_.setValue(8192, juce::dontSendNotification);
    bend_.setTooltip("Pitch wheel: drag up or down; it springs back to the middle");
    bend_.onValueChange = [this] { session_.sendLivePitchBend(static_cast<int>(bend_.getValue())); };
    bend_.onDragEnd = [this] { bend_.setValue(8192); };  // springs back like a real wheel
    mod_.setRange(0, 127, 1);
    mod_.setTooltip("Mod wheel (vibrato on Ynot's instruments)");
    mod_.onValueChange = [this] { session_.sendLiveModWheel(static_cast<int>(mod_.getValue())); };
    updateLabel();
    startTimerHz(20);
}

PlayControls::~PlayControls() { stopTimer(); }

void PlayControls::octave(int delta) {
    const int t = session_.liveTranspose() + delta * 12;
    if (t < -48 || t > 48) return;
    session_.setLiveTranspose(t);
    updateLabel();
}

void PlayControls::transpose(int delta) {
    session_.setLiveTranspose(std::clamp(session_.liveTranspose() + delta, -48, 48));
    updateLabel();
}

void PlayControls::setControllerView(bool on) {
    controllerView_ = on;
    view_.setToggleState(on, juce::dontSendNotification);
    if (onViewChanged) onViewChanged(on);
}

void PlayControls::updateLabel() {
    const int t = session_.liveTranspose();
    const int o = static_cast<int>(std::floor(static_cast<double>(t) / 12.0));  // whole octaves, rounding down
    const int semi = t - o * 12;
    octLabel_.setText("Oct " + juce::String(o > 0 ? "+" : "") + juce::String(o), juce::dontSendNotification);
    trLabel_.setText("Tr " + juce::String(semi > 0 ? "+" : "") + juce::String(semi), juce::dontSendNotification);
    octLabel_.setColour(juce::Label::textColourId, o != 0 ? theme_.accent : theme_.textMuted);
    trLabel_.setColour(juce::Label::textColourId, semi != 0 ? theme_.accent : theme_.textMuted);
}

void PlayControls::timerCallback() {
    updateLabel();
    // Follow the hardware wheels when you're not dragging the on-screen ones.
    if (!bend_.isMouseButtonDown()) bend_.setValue(session_.shownBend(), juce::dontSendNotification);
    if (!mod_.isMouseButtonDown() && session_.shownMod() != static_cast<int>(mod_.getValue()))
        mod_.setValue(session_.shownMod(), juce::dontSendNotification);
}

void PlayControls::resized() {
    auto r = getLocalBounds().reduced(4);
    auto wheels = r.removeFromRight(52);
    auto wl = wheels.removeFromBottom(14);
    bendLabel_.setBounds(wl.removeFromLeft(26));
    modLabel_.setBounds(wl);
    bend_.setBounds(wheels.removeFromLeft(24).reduced(2, 0));
    wheels.removeFromLeft(4);
    mod_.setBounds(wheels.removeFromLeft(24).reduced(2, 0));
    r.removeFromRight(4);
    const int rowH = std::max(18, (r.getHeight() - 6) / 3);
    auto row1 = r.removeFromTop(rowH);
    octDown_.setBounds(row1.removeFromLeft(row1.getWidth() / 3).reduced(1));
    octLabel_.setBounds(row1.removeFromLeft(row1.getWidth() / 2));
    octUp_.setBounds(row1.reduced(1));
    r.removeFromTop(3);
    auto row2 = r.removeFromTop(rowH);
    trDown_.setBounds(row2.removeFromLeft(row2.getWidth() / 3).reduced(1));
    trLabel_.setBounds(row2.removeFromLeft(row2.getWidth() / 2));
    trUp_.setBounds(row2.reduced(1));
    r.removeFromTop(3);
    view_.setBounds(r.removeFromTop(rowH).reduced(1));
}

void PlayControls::paint(juce::Graphics& g) {
    g.setColour(theme_.surface);
    g.fillRoundedRectangle(getLocalBounds().toFloat(), 6.f);
}

// ------------------------------------------------------------------ Controller view

ControllerView::ControllerView(Session& session, const Theme& theme) : session_(session), theme_(theme) {
    startTimerHz(30);
}

ControllerView::~ControllerView() { stopTimer(); }

void ControllerView::resized() {
    auto r = getLocalBounds().toFloat().reduced(10.f);
    auto top = r.removeFromTop(r.getHeight() * 0.48f);
    r.removeFromTop(8.f);
    wheelsArea_ = r.removeFromLeft(70.f);
    r.removeFromLeft(8.f);
    keysArea_ = r;
    padsArea_ = top.removeFromLeft(std::min(top.getWidth() * 0.42f, top.getHeight() * 4.f / 3.f * 1.05f));
    top.removeFromLeft(14.f);
    display_ = top.removeFromLeft(std::min(150.f, top.getWidth() * 0.3f)).reduced(0.f, top.getHeight() * 0.18f);
    top.removeFromLeft(14.f);
    knobsArea_ = top;
}

bool ControllerView::keyLit(int note) const {
    if (note < 0 || note > 127) return false;
    return session_.keyVelocity(note) > 0 || session_.keyboardState().isNoteOnForChannels(0xffff & ~(1 << 9), note);
}

void ControllerView::timerCallback() {
    // Follow the controller's octave: if you play below or above the drawn keys, move them.
    for (int n = 0; n < 128; ++n)
        if (session_.keyVelocity(n) > 0 && (n < base_ || n > base_ + 24)) {
            base_ = std::clamp(n / 12 * 12, 0, 103);
            break;
        }
    const auto tick = session_.displayTick();
    if (tick != lastTick_ || isMouseButtonDown()) {
        lastTick_ = tick;
        repaint();
    } else {
        repaint();  // on-screen and typed notes don't bump the tick; cheap to redraw
    }
}

int ControllerView::keyAt(juce::Point<float> p) const {
    if (!keysArea_.contains(p)) return -1;
    const float ww = keysArea_.getWidth() / 15.f;  // 15 white keys in 25 notes (C..C)
    const float bh = keysArea_.getHeight() * 0.6f;
    int white = 0;
    for (int n = base_; n <= base_ + 24; ++n) {
        if (isBlack(n)) {
            const float x = keysArea_.getX() + white * ww - ww * 0.3f;
            if (p.y < keysArea_.getY() + bh && p.x >= x && p.x < x + ww * 0.6f) return n;
        } else {
            ++white;
        }
    }
    const int w = static_cast<int>((p.x - keysArea_.getX()) / ww);
    int count = 0;
    for (int n = base_; n <= base_ + 24; ++n)
        if (!isBlack(n)) {
            if (count == w) return n;
            ++count;
        }
    return -1;
}

int ControllerView::padAt(juce::Point<float> p) const {
    if (!padsArea_.contains(p)) return -1;
    const int col = static_cast<int>((p.x - padsArea_.getX()) / (padsArea_.getWidth() / 4.f));
    const int row = static_cast<int>((p.y - padsArea_.getY()) / (padsArea_.getHeight() / 3.f));
    return kPadBase + (2 - std::clamp(row, 0, 2)) * 4 + std::clamp(col, 0, 3);  // bottom-left is pad 1
}

void ControllerView::mouseDown(const juce::MouseEvent& e) {
    const auto p = e.position;
    if (const int k = keyAt(p); k >= 0) {
        heldKey_ = k;
        session_.keyboardState().noteOn(1, k, 0.8f);
    } else if (const int pd = padAt(p); pd >= 0) {
        heldPad_ = pd;
        session_.keyboardState().noteOn(10, pd, 0.9f);
    }
    repaint();
}

void ControllerView::mouseUp(const juce::MouseEvent&) {
    if (heldKey_ >= 0) session_.keyboardState().noteOff(1, heldKey_, 0.f);
    if (heldPad_ >= 0) session_.keyboardState().noteOff(10, heldPad_, 0.f);
    heldKey_ = heldPad_ = -1;
    repaint();
}

void ControllerView::paint(juce::Graphics& g) {
    g.fillAll(theme_.background);
    const auto body = getLocalBounds().toFloat().reduced(3.f);
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xff2a2d33), body.getX(), body.getY(), juce::Colour(0xff15171b), body.getX(),
                                           body.getBottom(), false));
    g.fillRoundedRectangle(body, 10.f);
    g.setColour(juce::Colours::white.withAlpha(0.06f));
    g.drawRoundedRectangle(body.reduced(0.5f), 10.f, 1.f);
    const auto lit = theme_.primary;

    // Pads: 3 x 4, velocity-coloured when hit.
    const float pw = padsArea_.getWidth() / 4.f, ph = padsArea_.getHeight() / 3.f;
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 4; ++col) {
            const int note = kPadBase + (2 - row) * 4 + col;
            const int v = std::max(session_.padVelocity(note), session_.keyboardState().isNoteOn(10, note) ? 110 : 0);
            auto pr = juce::Rectangle<float>(padsArea_.getX() + col * pw, padsArea_.getY() + row * ph, pw, ph).reduced(4.f);
            g.setColour(juce::Colour(0xff3a3d44));
            g.fillRoundedRectangle(pr, 5.f);
            if (v > 0) {
                g.setColour(theme_.accent.withAlpha(0.35f + 0.65f * static_cast<float>(v) / 127.f));
                g.fillRoundedRectangle(pr, 5.f);
            }
            g.setColour(juce::Colours::white.withAlpha(0.35f));
            g.setFont(juce::FontOptions(9.f));
            g.drawText(juce::String((2 - row) * 4 + col + 1), pr.reduced(4.f), juce::Justification::topLeft);
        }

    // Little screen: what was last touched.
    g.setColour(juce::Colour(0xff0b1a14));
    g.fillRoundedRectangle(display_, 4.f);
    g.setColour(juce::Colour(0xff5be3a8));
    g.setFont(juce::FontOptions(11.f));
    juce::String txt = "OCT " + juce::String(std::floor(session_.liveTranspose() / 12.0) >= 0 ? "+" : "") +
                       juce::String(static_cast<int>(std::floor(session_.liveTranspose() / 12.0)));
    const int tr = session_.liveTranspose() - static_cast<int>(std::floor(session_.liveTranspose() / 12.0)) * 12;
    txt << "  TR " << (tr >= 0 ? "+" : "") << tr;
    for (int n = 127; n >= 0; --n)
        if (keyLit(n)) {
            txt << "\n" << juce::MidiMessage::getMidiNoteName(n, true, true, 3);
            break;
        }
    g.drawFittedText(txt, display_.reduced(6.f).toNearestInt(), juce::Justification::centredLeft, 3);

    // Knobs: the 8 controllers moved most recently.
    const auto knobs = session_.recentKnobs();
    const float kw = knobsArea_.getWidth() / 4.f, kh = knobsArea_.getHeight() / 2.f;
    for (int i = 0; i < 8; ++i) {
        const int cc = knobs[static_cast<size_t>(i)];
        auto cell = juce::Rectangle<float>(knobsArea_.getX() + (i % 4) * kw, knobsArea_.getY() + (i / 4) * kh, kw, kh);
        const float d = std::min(cell.getWidth(), cell.getHeight() - 12.f) * 0.72f;
        auto k = juce::Rectangle<float>(d, d).withCentre(cell.getCentre().translated(0, -5.f));
        g.setColour(juce::Colour(0xff3a3d44));
        g.fillEllipse(k);
        const float v = cc >= 0 ? static_cast<float>(session_.ccValue(cc)) / 127.f : 0.f;
        const float a0 = juce::MathConstants<float>::pi * 1.25f, a1 = a0 + v * juce::MathConstants<float>::pi * 1.5f;
        juce::Path arc;
        arc.addCentredArc(k.getCentreX(), k.getCentreY(), d * 0.5f + 3.f, d * 0.5f + 3.f, 0, a0, a1, true);
        g.setColour(cc >= 0 ? lit : theme_.border);
        g.strokePath(arc, juce::PathStrokeType(2.5f));
        const float ang = a1;
        g.setColour(juce::Colours::white.withAlpha(0.85f));
        g.drawLine(k.getCentreX(), k.getCentreY(), k.getCentreX() + std::sin(ang) * d * 0.4f, k.getCentreY() - std::cos(ang) * d * 0.4f, 2.f);
        g.setColour(juce::Colours::white.withAlpha(0.4f));
        g.setFont(juce::FontOptions(9.f));
        g.drawText(cc >= 0 ? "CC " + juce::String(cc) : "K" + juce::String(i + 1), cell.removeFromBottom(12.f), juce::Justification::centred);
    }

    // Pitch and mod wheels.
    auto wheel = [&](juce::Rectangle<float> r, float pos, const juce::String& label) {
        g.setColour(juce::Colour(0xff0f1013));
        g.fillRoundedRectangle(r, 4.f);
        auto w = r.reduced(4.f);
        g.setColour(juce::Colour(0xff4a4e57));
        g.fillRoundedRectangle(w, 3.f);
        const float y = w.getBottom() - pos * w.getHeight();
        g.setColour(lit);
        g.fillRect(juce::Rectangle<float>(w.getX(), y - 3.f, w.getWidth(), 6.f));
        g.setColour(juce::Colours::white.withAlpha(0.4f));
        g.setFont(juce::FontOptions(9.f));
        g.drawText(label, r.withY(r.getBottom() - 12.f).withHeight(12.f).translated(0, 13.f), juce::Justification::centred);
    };
    auto wa = wheelsArea_.withTrimmedBottom(14.f);
    wheel(wa.removeFromLeft(wa.getWidth() / 2).reduced(3.f, 0), static_cast<float>(session_.shownBend()) / 16383.f, "PITCH");
    wheel(wa.reduced(3.f, 0), static_cast<float>(session_.shownMod()) / 127.f, "MOD");

    // 25 keys, C to C.
    const float ww = keysArea_.getWidth() / 15.f, bh = keysArea_.getHeight() * 0.6f;
    int white = 0;
    for (int n = base_; n <= base_ + 24; ++n)
        if (!isBlack(n)) {
            auto k = juce::Rectangle<float>(keysArea_.getX() + white * ww, keysArea_.getY(), ww, keysArea_.getHeight()).reduced(1.f, 0);
            g.setColour(keyLit(n) ? lit : juce::Colour(0xfff2f2f0));
            g.fillRoundedRectangle(k, 3.f);
            if (n % 12 == 0) {
                g.setColour(juce::Colours::black.withAlpha(0.45f));
                g.setFont(juce::FontOptions(9.f));
                g.drawText(juce::MidiMessage::getMidiNoteName(n, true, true, 3), k.removeFromBottom(14.f), juce::Justification::centred);
            }
            ++white;
        }
    white = 0;
    for (int n = base_; n <= base_ + 24; ++n) {
        if (isBlack(n)) {
            auto k = juce::Rectangle<float>(keysArea_.getX() + white * ww - ww * 0.3f, keysArea_.getY(), ww * 0.6f, bh);
            g.setColour(keyLit(n) ? lit.brighter(0.2f) : juce::Colour(0xff111214));
            g.fillRoundedRectangle(k, 2.f);
        } else {
            ++white;
        }
    }
}

}  // namespace ynotapp
