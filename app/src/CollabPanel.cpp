#include "CollabPanel.h"

namespace ynotapp {

namespace {
juce::File settingsFile() {
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("Ynot").getChildFile("collab.json");
}
juce::var settings() { return juce::JSON::parse(settingsFile()); }
}  // namespace

juce::String CollabPanel::savedName() {
    const auto n = settings().getProperty("name", "").toString();
    return n.isNotEmpty() ? n : juce::SystemStats::getFullUserName().upToFirstOccurrenceOf(" ", false, false);
}

juce::String CollabPanel::savedRelay() { return settings().getProperty("relay", "").toString(); }

juce::File CollabPanel::sharedSongsFolder() {
    return juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("Ynot").getChildFile("Shared with me");
}

CollabPanel::CollabPanel(Session& session, CollabSession& collab, const Theme& theme)
    : session_(session), collab_(collab), theme_(theme) {
    for (auto* l : {&startHeader_, &joinHeader_}) {
        l->setFont(juce::FontOptions(theme.titleSize, juce::Font::bold));
        addAndMakeVisible(*l);
    }
    for (auto* l : {&nameLabel_, &relayLabel_}) {
        l->setColour(juce::Label::textColourId, theme.textMuted);
        addAndMakeVisible(*l);
    }
    name_.setText(savedName(), false);
    relay_.setText(savedRelay(), false);
    relay_.setTextToShowWhenEmpty("relay.example.com:47820", theme.textMuted);
    address_.setTextToShowWhenEmpty("Their address, e.g. 100.101.102.103 or their-mac", theme.textMuted);
    code_.setTextToShowWhenEmpty("Code, e.g. K7PX2M", theme.textMuted);
    for (auto* e : {&name_, &relay_, &address_, &code_}) addAndMakeVisible(*e);
    status_.setFont(juce::FontOptions(theme.bodySize + 1.f, juce::Font::bold));
    status_.setColour(juce::Label::textColourId, theme.secondary);
    info_.setColour(juce::Label::textColourId, theme.textMuted);
    info_.setJustificationType(juce::Justification::topLeft);
    addAndMakeVisible(status_);
    addAndMakeVisible(info_);
    auto fail = [](const juce::String& e) {
        if (e.isNotEmpty()) juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Collaborate", e);
    };
    start_.onClick = [this, fail] {
        save();
        fail(collab_.host(name_.getText()));
        refresh();
    };
    startCode_.onClick = [this, fail] {
        save();
        const auto r = relay_.getText().trim();
        if (r.isEmpty()) return fail("Enter your relay server first (host:port). Without one, use Start live session.");
        juce::String err;
        collab_.hostViaRelay(name_.getText(), r.upToFirstOccurrenceOf(":", false, false),
                             r.contains(":") ? r.fromFirstOccurrenceOf(":", false, false).getIntValue() : 47820, err);
        fail(err);
        refresh();
    };
    joinAddress_.onClick = [this, fail] {
        save();
        auto a = address_.getText().trim();
        const int port = a.contains(":") ? a.fromLastOccurrenceOf(":", false, false).getIntValue() : CollabSession::kDefaultPort;
        if (a.contains(":")) a = a.upToLastOccurrenceOf(":", false, false);
        fail(collab_.join(name_.getText(), a, port, sharedSongsFolder()));
        refresh();
    };
    joinCode_.onClick = [this, fail] {
        save();
        const auto r = relay_.getText().trim();
        if (r.isEmpty()) return fail("Enter the relay server (host:port) the host is using.");
        fail(collab_.joinViaRelay(name_.getText(), r.upToFirstOccurrenceOf(":", false, false),
                                  r.contains(":") ? r.fromFirstOccurrenceOf(":", false, false).getIntValue() : 47820,
                                  code_.getText(), sharedSongsFolder()));
        refresh();
    };
    leave_.onClick = [this] {
        collab_.leave();
        refresh();
    };
    close_.onClick = [this] {
        if (auto* w = findParentComponentOfClass<juce::DialogWindow>()) w->exitModalState(0);
    };
    for (auto* b : {&start_, &startCode_, &joinAddress_, &joinCode_, &leave_, &close_}) addAndMakeVisible(*b);
    collab_.startDiscovery();
    refresh();
    startTimer(1000);
    setSize(640, 600);
}

CollabPanel::~CollabPanel() { save(); }

void CollabPanel::save() {
    auto* o = new juce::DynamicObject();
    o->setProperty("name", name_.getText().trim());
    o->setProperty("relay", relay_.getText().trim());
    settingsFile().getParentDirectory().createDirectory();
    settingsFile().replaceWithText(juce::JSON::toString(juce::var(o)));
}

juce::String CollabPanel::myAddresses() const {
    juce::StringArray lines;
    for (const auto& ip : juce::IPAddress::getAllAddresses()) {
        if (ip.isIPv6 || ip.toString().startsWith("127.")) continue;
        const auto s = ip.toString();
        const int a = s.upToFirstOccurrenceOf(".", false, false).getIntValue();
        const int b = s.fromFirstOccurrenceOf(".", false, false).upToFirstOccurrenceOf(".", false, false).getIntValue();
        const bool tailscale = a == 100 && b >= 64 && b <= 127;
        lines.add(s + (tailscale ? "   (Tailscale: works from anywhere)" : "   (this network)"));
    }
    return lines.joinIntoString("\n");
}

void CollabPanel::refresh() {
    const bool on = collab_.active();
    for (auto* c : std::initializer_list<juce::Component*>{&start_, &startCode_, &joinAddress_, &joinCode_, &address_, &code_})
        c->setEnabled(!on);
    leave_.setVisible(on);
    juce::String info;
    if (!on) {
        status_.setText("Not collaborating", juce::dontSendNotification);
        info << "Start a live session to invite people, or join someone else's.\n"
             << "Same network: they choose your song under \"On this network\".\n"
             << "Another place: install Tailscale (free) on both computers, sign in to the same account, "
             << "and they join with your Tailscale address. Or use a Ynot relay and a code.\n";
        if (collab_.lastError().isNotEmpty()) info << "\nLast problem: " << collab_.lastError();
    } else {
        status_.setText(collab_.statusText(), juce::dontSendNotification);
        if (collab_.role() == CollabSession::Role::Host) {
            if (collab_.roomCode().isNotEmpty())
                info << "Code for others: " << collab_.roomCode() << "  (relay " << relay_.getText() << ")\n";
            else
                info << "Others can join on this network, or with one of these addresses:\n" << myAddresses() << "\n";
        }
        info << "\nEveryone's changes appear for everyone. Each person plays and records on their own computer; "
                "recordings are sent to the others automatically.";
    }
    info_.setText(info, juce::dontSendNotification);
    // Songs on this network.
    found_.clear();
    foundList_ = on ? std::vector<CollabSession::Found>{} : collab_.discovered();
    for (const auto& f : foundList_) {
        auto* b = found_.add(new juce::TextButton("Join \"" + f.song + "\" from " + f.hostName));
        b->onClick = [this, f] {
            save();
            const auto e = collab_.join(name_.getText(), f.address, f.port, sharedSongsFolder());
            if (e.isNotEmpty()) juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Collaborate", e);
            refresh();
        };
        addAndMakeVisible(b);
    }
    resized();
    repaint();
}

void CollabPanel::timerCallback() { refresh(); }

void CollabPanel::resized() {
    auto r = getLocalBounds().reduced(16);
    auto row = [&](int h) {
        auto x = r.removeFromTop(h);
        r.removeFromTop(6);
        return x;
    };
    auto line = row(28);
    nameLabel_.setBounds(line.removeFromLeft(120));
    name_.setBounds(line);
    line = row(28);
    relayLabel_.setBounds(line.removeFromLeft(120));
    relay_.setBounds(line);
    status_.setBounds(row(24));
    info_.setBounds(row(collab_.active() ? 120 : 84));
    startHeader_.setBounds(row(24));
    line = row(30);
    start_.setBounds(line.removeFromLeft(200));
    line.removeFromLeft(8);
    startCode_.setBounds(line.removeFromLeft(230));
    joinHeader_.setBounds(row(24));
    for (auto* b : found_) b->setBounds(row(28));
    line = row(28);
    joinAddress_.setBounds(line.removeFromRight(120));
    line.removeFromRight(8);
    address_.setBounds(line);
    line = row(28);
    joinCode_.setBounds(line.removeFromRight(120));
    line.removeFromRight(8);
    code_.setBounds(line);
    auto bottom = getLocalBounds().reduced(16).removeFromBottom(30);
    close_.setBounds(bottom.removeFromRight(80));
    bottom.removeFromRight(8);
    leave_.setBounds(bottom.removeFromRight(140));
}

void CollabPanel::paint(juce::Graphics& g) { g.fillAll(theme_.surface); }

void CollabPanel::show(Session& session, CollabSession& collab, const Theme& theme) {
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned(new CollabPanel(session, collab, theme));
    o.dialogTitle = "Collaborate";
    o.dialogBackgroundColour = theme.surface;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = true;
    o.launchAsync();
}

}  // namespace ynotapp
