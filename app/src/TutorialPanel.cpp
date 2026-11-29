#include "TutorialPanel.h"

namespace ynotapp {

TutorialPanel::TutorialPanel(const Theme& theme, std::vector<Step> steps) : theme_(theme), steps_(std::move(steps)) {
    back_.onClick = [this] { goTo(index_ - 1); };
    next_.onClick = [this] {
        if (index_ + 1 < static_cast<int>(steps_.size())) goTo(index_ + 1);
        else if (auto* w = findParentComponentOfClass<juce::DocumentWindow>()) w->closeButtonPressed();
    };
    doIt_.onClick = [this] {
        if (steps_[static_cast<size_t>(index_)].action) steps_[static_cast<size_t>(index_)].action();
    };
    close_.onClick = [this] {
        if (auto* w = findParentComponentOfClass<juce::DocumentWindow>()) w->closeButtonPressed();
    };
    doIt_.setColour(juce::TextButton::buttonColourId, theme.primary);
    for (auto* b : {&back_, &next_, &doIt_, &close_}) addAndMakeVisible(*b);
    setSize(560, 380);
    goTo(0);
}

void TutorialPanel::goTo(int step) {
    index_ = std::clamp(step, 0, static_cast<int>(steps_.size()) - 1);
    const auto& s = steps_[static_cast<size_t>(index_)];
    back_.setEnabled(index_ > 0);
    next_.setButtonText(index_ + 1 < static_cast<int>(steps_.size()) ? "Next" : "Finish");
    doIt_.setVisible(static_cast<bool>(s.action));
    doIt_.setButtonText(s.actionLabel.isNotEmpty() ? s.actionLabel : juce::String("Do it for me"));
    repaint();
}

void TutorialPanel::paint(juce::Graphics& g) {
    g.fillAll(theme_.surface);
    auto r = getLocalBounds().reduced(22);
    const auto& s = steps_[static_cast<size_t>(index_)];
    g.setColour(theme_.textMuted);
    g.setFont(juce::FontOptions(theme_.bodySize - 1.f));
    g.drawText("Step " + juce::String(index_ + 1) + " of " + juce::String(static_cast<int>(steps_.size())), r.removeFromTop(18),
               juce::Justification::left);
    // Progress dots.
    auto dots = r.removeFromTop(14);
    for (int i = 0; i < static_cast<int>(steps_.size()); ++i) {
        g.setColour(i <= index_ ? theme_.primary : theme_.surfaceRaised);
        g.fillEllipse(static_cast<float>(dots.getX() + i * 14), static_cast<float>(dots.getY() + 3), 8.f, 8.f);
    }
    r.removeFromTop(8);
    g.setColour(theme_.text);
    g.setFont(juce::FontOptions(theme_.titleSize + 4.f, juce::Font::bold));
    g.drawText(s.title, r.removeFromTop(34), juce::Justification::left);
    r.removeFromTop(6);
    juce::AttributedString text;
    text.append(s.text, juce::FontOptions(theme_.bodySize + 1.f), theme_.text.withAlpha(0.9f));
    text.setLineSpacing(4.f);
    juce::TextLayout tl;
    tl.createLayout(text, static_cast<float>(r.getWidth()));
    tl.draw(g, r.removeFromTop(220).toFloat());
}

void TutorialPanel::resized() {
    auto r = getLocalBounds().reduced(22).removeFromBottom(32);
    close_.setBounds(r.removeFromLeft(80));
    next_.setBounds(r.removeFromRight(100));
    r.removeFromRight(8);
    back_.setBounds(r.removeFromRight(80));
    r.removeFromRight(16);
    doIt_.setBounds(r.removeFromRight(std::min(200, r.getWidth())));
}

namespace {
// A normal window (not modal), so the tutorial stays open beside Ynot while you try things.
class TutorialWindow : public juce::DocumentWindow {
public:
    TutorialWindow(const Theme& theme, std::vector<TutorialPanel::Step> steps)
        : juce::DocumentWindow("Tutorial: Your First Song", theme.surface, juce::DocumentWindow::closeButton) {
        setUsingNativeTitleBar(true);
        setContentOwned(new TutorialPanel(theme, std::move(steps)), true);
        setAlwaysOnTop(true);
        setResizable(true, false);
        // Top-right of the screen, so it stays out of the way of the editors at the bottom.
        if (auto* d = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()) {
            const auto area = d->userArea;
            setTopLeftPosition(area.getRight() - getWidth() - 20, area.getY() + 40);
        } else {
            centreWithSize(getWidth(), getHeight());
        }
        setVisible(true);
    }
    void closeButtonPressed() override {
        juce::MessageManager::callAsync([this] { delete this; });
    }
};
}  // namespace

void TutorialPanel::show(const Theme& theme, std::vector<Step> steps) { new TutorialWindow(theme, std::move(steps)); }

}  // namespace ynotapp
