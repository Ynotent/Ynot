#include "MixAssistantPanel.h"

namespace ynotapp {

namespace {
const char* kindLabel(ynot::MixAction::Kind k) {
    switch (k) {
        case ynot::MixAction::Kind::Gain: return "LEVEL";
        case ynot::MixAction::Kind::Pan: return "PAN";
        case ynot::MixAction::Kind::Eq: return "EQ";
        case ynot::MixAction::Kind::Compressor: return "COMP";
        case ynot::MixAction::Kind::Send: return "REVERB";
    }
    return "";
}
}  // namespace

MixAssistantPanel::MixAssistantPanel(Session& session, const Theme& theme) : session_(session), theme_(theme) {
    for (auto st : {ynot::MixStyle::Balanced, ynot::MixStyle::VocalForward, ynot::MixStyle::Punchy, ynot::MixStyle::Warm})
        style_.addItem(ynot::mixStyleName(st), static_cast<int>(st) + 1);
    style_.setSelectedId(1, juce::dontSendNotification);
    for (auto t : {ynot::MasterTarget::Streaming, ynot::MasterTarget::Loud, ynot::MasterTarget::Dynamic}) {
        const auto info = ynot::masterTargetInfo(t);
        target_.addItem(juce::String(info.name) + "  " + juce::String(juce::roundToInt(info.lufs)) + " LUFS",
                        static_cast<int>(t) + 1);
    }
    target_.setSelectedId(1, juce::dontSendNotification);
    list_.setModel(this);
    list_.setRowHeight(44);
    list_.setColour(juce::ListBox::backgroundColourId, theme.background);
    for (auto* l : {&mixHeader_, &masterHeader_}) {
        l->setFont(juce::FontOptions(theme.titleSize, juce::Font::bold));
        addAndMakeVisible(*l);
    }
    status_.setColour(juce::Label::textColourId, theme.textMuted);
    masterStatus_.setColour(juce::Label::textColourId, theme.textMuted);
    masterStatus_.setJustificationType(juce::Justification::topLeft);
    status_.setText(juce::String("Ynot listens to each track, works out what it is, and suggests levels, panning, EQ, "
                                 "compression and reverb. Nothing changes until you apply.") +
                        (session_.usesThirdPartyPlugins() ? "\nThird-party plugins aren't heard by the assistant." : ""),
                    juce::dontSendNotification);
    status_.setJustificationType(juce::Justification::topLeft);
    listen_.onClick = [this] { listen(); };
    apply_.onClick = [this] {
        std::vector<ynot::MixAction> chosen;
        for (size_t i = 0; i < plan_.actions.size(); ++i)
            if (ticked_[i]) chosen.push_back(plan_.actions[i]);
        session_.applyMixActions(chosen);
        status_.setText("Applied " + juce::String(static_cast<int>(chosen.size())) +
                            " changes. Undo (Cmd/Ctrl+Z) puts them all back.",
                        juce::dontSendNotification);
    };
    all_.onClick = [this] { std::fill(ticked_.begin(), ticked_.end(), true); list_.repaint(); };
    none_.onClick = [this] { std::fill(ticked_.begin(), ticked_.end(), false); list_.repaint(); };
    master_.onClick = [this] { master(); };
    unmaster_.onClick = [this] {
        session_.removeAssistantMastering();
        masterStatus_.setText("Mastering removed.", juce::dontSendNotification);
    };
    close_.onClick = [this] {
        if (auto* w = findParentComponentOfClass<juce::DialogWindow>()) w->exitModalState(0);
    };
    for (juce::Component* c : std::initializer_list<juce::Component*>{&style_, &target_, &listen_, &apply_, &all_, &none_, &master_,
                                                                        &unmaster_, &close_, &list_, &status_, &masterStatus_})
        addAndMakeVisible(c);
    setPlan({});
    setSize(780, 640);
}

void MixAssistantPanel::setPlan(ynot::MixPlan plan) {
    plan_ = std::move(plan);
    ticked_.assign(plan_.actions.size(), true);
    apply_.setEnabled(!plan_.actions.empty());
    all_.setEnabled(!plan_.actions.empty());
    none_.setEnabled(!plan_.actions.empty());
    if (!plan_.summary.empty()) {
        juce::String roles;
        for (const auto& t : plan_.tracks)
            if (!t.silent) roles << (roles.isEmpty() ? "" : ", ") << t.name << " = " << ynot::roleName(t.role);
        status_.setText(juce::String(plan_.summary) + "\nHeard as: " + roles, juce::dontSendNotification);
    }
    list_.updateContent();
    list_.repaint();
}

void MixAssistantPanel::setMasterResult(const ynot::MasterResult& r) {
    juce::String text;
    text << "Before: " << juce::String(r.before.integratedLufs, 1) << " LUFS, peak " << juce::String(r.before.truePeakDb, 1)
         << " dBTP\nAfter:  " << juce::String(r.after.integratedLufs, 1) << " LUFS, peak " << juce::String(r.after.truePeakDb, 1)
         << " dBTP" << (r.reachedTarget ? "  (on target)" : "") << "\n";
    for (const auto& n : r.notes) text << "- " << juce::String(n) << "\n";
    masterStatus_.setText(text, juce::dontSendNotification);
}

void MixAssistantPanel::listen() {
    if (busy_) return;
    busy_ = true;
    listen_.setEnabled(false);
    status_.setText("Listening to every track...", juce::dontSendNotification);
    juce::Component::SafePointer<MixAssistantPanel> safe(this);
    session_.suggestMixAsync(static_cast<ynot::MixStyle>(style_.getSelectedId() - 1), [safe](const ynot::MixPlan& plan) {
        if (!safe) return;
        safe->busy_ = false;
        safe->listen_.setEnabled(true);
        safe->listen_.setButtonText("Listen again");
        safe->setPlan(plan);
    });
}

void MixAssistantPanel::master() {
    if (busy_) return;
    busy_ = true;
    master_.setEnabled(false);
    masterStatus_.setText("Mastering: measuring, then rendering until it hits the target...", juce::dontSendNotification);
    juce::Component::SafePointer<MixAssistantPanel> safe(this);
    session_.masterAsync(static_cast<ynot::MasterTarget>(target_.getSelectedId() - 1), [safe](const ynot::MasterResult& r) {
        if (!safe) return;
        safe->busy_ = false;
        safe->master_.setEnabled(true);
        safe->setMasterResult(r);
    });
}

int MixAssistantPanel::getNumRows() { return static_cast<int>(plan_.actions.size()); }

void MixAssistantPanel::paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool) {
    if (row < 0 || row >= getNumRows()) return;
    const auto& a = plan_.actions[static_cast<size_t>(row)];
    const bool on = ticked_[static_cast<size_t>(row)];
    auto box = juce::Rectangle<float>(10.f, h / 2.f - 9.f, 18.f, 18.f);
    g.setColour(on ? theme_.primary : theme_.surfaceRaised);
    g.fillRoundedRectangle(box, 4.f);
    if (on) {
        g.setColour(juce::Colours::white);
        juce::Path tick;
        tick.startNewSubPath(box.getX() + 4, box.getCentreY());
        tick.lineTo(box.getX() + 8, box.getBottom() - 5);
        tick.lineTo(box.getRight() - 4, box.getY() + 5);
        g.strokePath(tick, juce::PathStrokeType(2.f));
    }
    g.setColour(theme_.accent);
    g.setFont(juce::FontOptions(theme_.bodySize - 3.f, juce::Font::bold));
    g.drawText(kindLabel(a.kind), 36, 4, 60, 16, juce::Justification::left);
    g.setColour(on ? theme_.text : theme_.textMuted);
    g.setFont(juce::FontOptions(theme_.bodySize, juce::Font::bold));
    g.drawText(juce::String(a.title), 96, 4, w - 104, 18, juce::Justification::left, true);
    g.setColour(theme_.textMuted);
    g.setFont(juce::FontOptions(theme_.bodySize - 2.f));
    g.drawText(juce::String(a.reason), 96, 22, w - 104, 18, juce::Justification::left, true);
}

void MixAssistantPanel::listBoxItemClicked(int row, const juce::MouseEvent&) {
    if (row < 0 || row >= getNumRows()) return;
    ticked_[static_cast<size_t>(row)] = !ticked_[static_cast<size_t>(row)];
    list_.repaintRow(row);
}

void MixAssistantPanel::resized() {
    auto r = getLocalBounds().reduced(16);
    auto bottom = r.removeFromBottom(30);
    close_.setBounds(bottom.removeFromRight(80));
    r.removeFromBottom(10);
    // Master section at the bottom.
    auto masterArea = r.removeFromBottom(150);
    masterHeader_.setBounds(masterArea.removeFromTop(24));
    auto mrow = masterArea.removeFromTop(30);
    target_.setBounds(mrow.removeFromLeft(380));
    mrow.removeFromLeft(8);
    master_.setBounds(mrow.removeFromLeft(110));
    mrow.removeFromLeft(8);
    unmaster_.setBounds(mrow.removeFromLeft(150));
    masterArea.removeFromTop(6);
    masterStatus_.setBounds(masterArea);
    r.removeFromBottom(10);
    // Mix section.
    mixHeader_.setBounds(r.removeFromTop(24));
    auto row = r.removeFromTop(30);
    style_.setBounds(row.removeFromLeft(170));
    row.removeFromLeft(8);
    listen_.setBounds(row.removeFromLeft(160));
    apply_.setBounds(row.removeFromRight(130));
    row.removeFromRight(8);
    none_.setBounds(row.removeFromRight(60));
    row.removeFromRight(4);
    all_.setBounds(row.removeFromRight(50));
    r.removeFromTop(6);
    status_.setBounds(r.removeFromTop(40));
    r.removeFromTop(4);
    list_.setBounds(r);
}

void MixAssistantPanel::paint(juce::Graphics& g) { g.fillAll(theme_.surface); }

void MixAssistantPanel::show(Session& session, const Theme& theme) {
    if (!session.hasProject()) return;
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned(new MixAssistantPanel(session, theme));
    o.dialogTitle = "Ynot AI - Mix Assistant";
    o.dialogBackgroundColour = theme.surface;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = true;
    o.launchAsync();
}

}  // namespace ynotapp
