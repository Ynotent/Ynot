#include "InspectorView.h"

namespace ynotapp {

InspectorView::InspectorView(Session& session, ArrangeView& arrange, const Theme& theme)
    : session_(session), arrange_(arrange), theme_(theme), trackStrip_(session, theme), destStrip_(session, theme) {
    name_.setFont(juce::FontOptions(theme.titleSize, juce::Font::bold));
    name_.setEditable(false, true);  // double-click to rename
    name_.setTooltip("Double-click to rename the track");
    name_.onTextChange = [this] {
        const auto text = name_.getText().trim().toStdString();
        if (!text.empty()) session_.edit([&](ynot::Project& p) { ynot::renameTrack(p, trackId_, text); });
    };
    kind_.setColour(juce::Label::textColourId, theme.textMuted);
    kind_.setFont(juce::FontOptions(theme.bodySize - 1.f));
    input_.setTooltip("Input: which audio interface input this track records");
    input_.onClick = [this] {
        juce::PopupMenu m;
        const auto current = session_.inputFor(trackId_);
        for (const auto& c : session_.inputChoices())
            m.addItem(c.label, !session_.isRecording(), c.channels == current,
                      [this, ch = c.channels] { session_.setInput(trackId_, ch); });
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(input_));
    };
    arm_.setColour(juce::TextButton::buttonOnColourId, theme.record);
    arm_.setTooltip("Record enable");
    arm_.onClick = [this] {
        if (session_.isRecording()) return;
        session_.edit([this](ynot::Project& p) {
            if (auto* t = p.findTrack(trackId_)) t->armed = !t->armed;
        });
    };
    trackStrip_.onSendClicked = [this](const std::string& bus) {
        shownSend_ = bus;
        refresh();
    };
    destStrip_.onOpenAssistant = [this] { if (onOpenAssistant) onOpenAssistant(); };
    for (juce::Component* c : std::initializer_list<juce::Component*>{&name_, &kind_, &input_, &arm_, &trackStrip_, &destStrip_}) {
        c->setMouseClickGrabsKeyboardFocus(false);
        addAndMakeVisible(*c);
    }
}

const ynot::Track* InspectorView::track() const {
    return session_.hasProject() ? session_.project().findTrack(trackId_) : nullptr;
}

std::string InspectorView::destination() const {
    const auto* t = track();
    if (!t) return {};
    if (!shownSend_.empty())
        for (const auto& s : t->sends)
            if (s.busId == shownSend_ && session_.project().findTrack(s.busId)) return s.busId;
    if (!t->outputBusId.empty() && session_.project().findTrack(t->outputBusId)) return t->outputBusId;
    return {};  // Stereo Out
}

void InspectorView::refresh() {
    const auto focused = arrange_.focusedTrackId();
    if (focused != trackId_) shownSend_.clear();  // a new track: show where it goes
    trackId_ = focused;
    const auto* t = track();
    updating_ = true;
    for (juce::Component* c : std::initializer_list<juce::Component*>{&name_, &kind_, &input_, &arm_, &trackStrip_, &destStrip_})
        c->setVisible(t != nullptr);
    if (t) {
        name_.setText(t->name, juce::dontSendNotification);
        const bool audio = t->kind == ynot::TrackKind::Audio;
        const bool bus = t->kind == ynot::TrackKind::Bus;
        kind_.setText(audio ? "Audio track" : bus ? "Aux / bus" : "Instrument track", juce::dontSendNotification);
        arm_.setVisible(!bus);
        arm_.setToggleState(t->armed, juce::dontSendNotification);
        input_.setVisible(false);  // the strip's Input slot (top of the channel) chooses it
        input_.setButtonText(juce::String(session_.inputLabel(t->id)) + "  \xe2\x96\xbe");
        trackStrip_.setTrack(t->id);
        destStrip_.setTrack(bus ? std::string() : destination());
    }
    updating_ = false;
    resized();
    repaint();
}

void InspectorView::paint(juce::Graphics& g) {
    g.setColour(theme_.surface.darker(0.15f));
    g.fillRoundedRectangle(getLocalBounds().toFloat(), 8.f);
    if (const auto* t = track()) {
        g.setColour(Theme::hex(t->color));
        g.fillRoundedRectangle(getLocalBounds().toFloat().removeFromTop(5.f), 2.f);
    } else {
        g.setColour(theme_.textMuted);
        g.drawText("Add a track to see it here.", getLocalBounds().reduced(12), juce::Justification::centredTop);
    }
}

void InspectorView::resized() {
    auto r = getLocalBounds().reduced(6);
    r.removeFromTop(4);
    auto head = r.removeFromTop(26);
    if (arm_.isVisible()) arm_.setBounds(head.removeFromRight(26).reduced(1));
    name_.setBounds(head);
    auto sub = r.removeFromTop(22);
    if (input_.isVisible()) input_.setBounds(sub.removeFromRight(std::min(110, sub.getWidth() / 2)).reduced(0, 1));
    kind_.setBounds(sub);
    r.removeFromTop(4);
    const int w = r.getWidth() / 2;
    trackStrip_.setBounds(r.removeFromLeft(w));
    destStrip_.setBounds(r);
}

}  // namespace ynotapp
