// A button you can also drag: drag up/down to change its value (like the tempo display in
// pro DAWs); a plain click still does the button's normal thing, and (when onDoubleClick is
// set) a double-click types a value instead.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>

namespace ynotapp {

// A small text box over a component (double-click a value to type it). Return commits, Esc or
// clicking elsewhere cancels.
class InlineValueEditor : public juce::TextEditor {
public:
    static void show(juce::Component& over, const juce::String& text, std::function<void(const juce::String&)> onCommit) {
        auto* parent = over.getParentComponent();
        if (!parent) return;
        auto* ed = new InlineValueEditor(std::move(onCommit));
        ed->setBounds(over.getBounds());
        ed->setText(text, false);
        ed->setJustification(juce::Justification::centred);
        ed->setFont(juce::FontOptions(static_cast<float>(over.getHeight()) * 0.5f, juce::Font::bold));
        ed->setInputRestrictions(7, "0123456789.");
        parent->addAndMakeVisible(ed);
        ed->selectAll();
        ed->grabKeyboardFocus();
    }

private:
    explicit InlineValueEditor(std::function<void(const juce::String&)> f) : onCommit_(std::move(f)) {
        onReturnKey = [this] { finish(true); };
        onEscapeKey = [this] { finish(false); };
        onFocusLost = [this] { finish(false); };
    }
    void finish(bool commit) {
        if (done_) return;
        done_ = true;
        const auto text = getText();
        auto f = onCommit_;
        setVisible(false);
        juce::MessageManager::callAsync([sp = juce::Component::SafePointer<juce::Component>(this)] {
            if (sp) {
                if (auto* p = sp->getParentComponent()) p->removeChildComponent(sp.getComponent());
                delete sp.getComponent();
            }
        });
        if (commit && f) f(text);
    }
    std::function<void(const juce::String&)> onCommit_;
    bool done_ = false;
};

class DragValueButton : public juce::TextButton, private juce::Timer {
public:
    using juce::TextButton::TextButton;
    ~DragValueButton() override { stopTimer(); }
    std::function<void()> onDragStart;
    // `steps` since the drag began: + up, - down (one step per 4 px, whole steps unless `fine`
    // = Shift held, then tenths).
    std::function<void(double steps, bool fine)> onDrag;
    std::function<void()> onDragEnd;
    std::function<void()> onDoubleClick;  // set: a click waits a moment in case a second follows

    void mouseDown(const juce::MouseEvent& e) override {
        dragging_ = false;
        juce::TextButton::mouseDown(e);
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        const int dy = e.getDistanceFromDragStartY();
        if (!dragging_ && std::abs(dy) < 4) return;
        if (!dragging_) {
            dragging_ = true;
            stopTimer();
            setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
            if (onDragStart) onDragStart();
        }
        const double steps = e.mods.isShiftDown() ? -dy / 4.0 : std::trunc(-dy / 4.0);
        if (onDrag) onDrag(steps, e.mods.isShiftDown());
    }
    void mouseUp(const juce::MouseEvent& e) override {
        if (dragging_) {
            dragging_ = false;
            setMouseCursor(juce::MouseCursor::NormalCursor);
            setState(juce::Button::buttonNormal);
            if (onDragEnd) onDragEnd();
            return;  // a drag isn't a click
        }
        if (onDoubleClick && getLocalBounds().contains(e.getPosition())) {
            setState(juce::Button::buttonNormal);
            if (e.getNumberOfClicks() >= 2) {
                stopTimer();
                onDoubleClick();
            } else {
                startTimer(juce::MouseEvent::getDoubleClickTimeout() + 20);  // then it's a single click
            }
            return;
        }
        juce::TextButton::mouseUp(e);
    }

private:
    void timerCallback() override {
        stopTimer();
        if (onClick) onClick();
    }
    bool dragging_ = false;
};

}  // namespace ynotapp
