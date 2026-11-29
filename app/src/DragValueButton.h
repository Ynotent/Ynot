// A button you can also drag: drag up/down to change its value (like the tempo display in
// pro DAWs); a plain click still does the button's normal thing.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>

namespace ynotapp {

class DragValueButton : public juce::TextButton {
public:
    using juce::TextButton::TextButton;
    std::function<void()> onDragStart;
    // `steps` since the drag began: + up, - down (one step per 4 px); `fine` = Shift held.
    std::function<void(double steps, bool fine)> onDrag;
    std::function<void()> onDragEnd;

    void mouseDown(const juce::MouseEvent& e) override {
        dragging_ = false;
        juce::TextButton::mouseDown(e);
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        const int dy = e.getDistanceFromDragStartY();
        if (!dragging_ && std::abs(dy) < 4) return;
        if (!dragging_) {
            dragging_ = true;
            setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
            if (onDragStart) onDragStart();
        }
        if (onDrag) onDrag(-dy / 4.0, e.mods.isShiftDown());
    }
    void mouseUp(const juce::MouseEvent& e) override {
        if (dragging_) {
            dragging_ = false;
            setMouseCursor(juce::MouseCursor::NormalCursor);
            setState(juce::Button::buttonNormal);
            if (onDragEnd) onDragEnd();
            return;  // a drag isn't a click
        }
        juce::TextButton::mouseUp(e);
    }

private:
    bool dragging_ = false;
};

}  // namespace ynotapp
