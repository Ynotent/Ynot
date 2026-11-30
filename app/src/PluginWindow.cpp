#include "PluginWindow.h"

#include "MasterSuitePanel.h"

#include <cmath>

#include "TunePanel.h"
#include "ynot/pitch_correct.hpp"
#include "ynot/plugin_params.hpp"

namespace ynotapp {

namespace {
// The plugin in the song with this instance id, and the track it's on ("" = master).
ynot::PluginInstance* findPlugin(ynot::Project& p, const std::string& pid, std::string* trackId = nullptr) {
    for (auto& fx : p.masterInserts)
        if (fx.id == pid) {
            if (trackId) trackId->clear();
            return &fx;
        }
    for (auto& t : p.tracks) {
        if (t.instrument && t.instrument->id == pid) {
            if (trackId) *trackId = t.id;
            return &*t.instrument;
        }
        for (auto& fx : t.inserts)
            if (fx.id == pid) {
                if (trackId) *trackId = t.id;
                return &fx;
            }
    }
    return nullptr;
}
const ynot::PluginInstance* findPlugin(const ynot::Project& p, const std::string& pid, std::string* trackId = nullptr) {
    return findPlugin(const_cast<ynot::Project&>(p), pid, trackId);
}

class BuiltinWindow : public juce::DocumentWindow {
public:
    BuiltinWindow(Session& s, const Theme& theme, const std::string& pid, const juce::String& title)
        : juce::DocumentWindow(title, theme.surface, juce::DocumentWindow::closeButton), pid_(pid) {
        setUsingNativeTitleBar(true);
        auto* panel = new BuiltinPluginPanel(s, theme, pid);
        panel->onGone = [this] { juce::MessageManager::callAsync([sp = juce::Component::SafePointer<BuiltinWindow>(this)] { if (sp) sp->closeButtonPressed(); }); };
        const auto size = panel->preferredSize();
        panel->setSize(size.x, size.y);
        setContentOwned(panel, true);
        setResizable(true, false);
        setResizeLimits(260, 160, 2400, 1600);
        centreWithSize(getWidth(), getHeight());
        setVisible(true);
        toFront(true);
    }
    void closeButtonPressed() override;
    const std::string& pid() const { return pid_; }

private:
    std::string pid_;
};

std::vector<std::unique_ptr<BuiltinWindow>>& windows() {
    static std::vector<std::unique_ptr<BuiltinWindow>> w;
    return w;
}

void BuiltinWindow::closeButtonPressed() {
    auto& w = windows();
    for (auto it = w.begin(); it != w.end(); ++it)
        if (it->get() == this) {
            auto keep = std::move(*it);
            w.erase(it);
            juce::MessageManager::callAsync([k = std::shared_ptr<BuiltinWindow>(std::move(keep))] {});  // delete after this call
            return;
        }
}
}  // namespace

bool openPluginWindow(Session& session, const Theme& theme, const std::string& pid) {
    if (!session.hasProject()) return false;
    std::string trackId;
    const auto* pl = findPlugin(session.project(), pid, &trackId);
    if (!pl) return false;
    if (pl->format != ynot::PluginFormat::Builtin) return session.pluginHost().openEditor(pid);
    if (pl->uid == ynot::kBuiltinMasterSuite) {  // its own full window
        MasterSuitePanel::show(session, theme, pid);
        return true;
    }
    if (pl->uid == ynot::kBuiltinTune && !trackId.empty()) {  // has its own panel with the pitch display
        TunePanel::show(session, theme, trackId, pid);
        return true;
    }
    if (ynot::builtinParamSpecs(pl->uid).empty()) return false;
    for (auto& w : windows())
        if (w->pid() == pid) {
            w->setVisible(true);
            w->toFront(true);
            return true;
        }
    juce::String title = pl->name;
    if (const auto* t = session.project().findTrack(trackId)) title << " - " << juce::String(t->name);
    else if (trackId.empty()) title << " - Stereo Out";
    windows().push_back(std::make_unique<BuiltinWindow>(session, theme, pid, title));
    return true;
}

void openPluginWindowSoon(Session& session, const Theme& theme, const std::string& pid) {
    juce::MessageManager::callAsync([&session, &theme, pid] { openPluginWindow(session, theme, pid); });
}

juce::PopupMenu pluginChannelsMenu(Session& session, const std::string& pid) {
    juce::PopupMenu m;
    const auto* pl = session.hasProject() ? findPlugin(session.project(), pid) : nullptr;
    const int now = pl ? pl->channels : 0;
    const char* names[] = {"Stereo", "Mono (mono in and out)", "Mono -> Stereo (mono in, stereo out)"};
    for (int i = 0; i < 3; ++i)
        m.addItem(juce::String(juce::CharPointer_UTF8(i == 2 ? "Mono \xe2\x86\x92 Stereo (mono in, stereo out)" : names[i])), true, now == i,
                  [&session, pid, i] {
                      session.edit([&](ynot::Project& p) {
                          if (auto* x = findPlugin(p, pid)) x->channels = i;
                      });
                  });
    return m;
}

int openBuiltinPluginWindows() { return static_cast<int>(windows().size()); }
void closeAllPluginWindows() { windows().clear(); }

// ------------------------------------------------------------------ panel

struct BuiltinPluginPanel::Control : public juce::Component {
    ynot::ParamSpec spec;
    juce::Slider knob;
    juce::ComboBox menu;
    juce::ToggleButton toggle;
    juce::Label label, value;
    bool dragging = false;

    Control(const ynot::ParamSpec& s, const Theme& theme) : spec(s) {
        label.setText(s.label, juce::dontSendNotification);
        label.setJustificationType(juce::Justification::centred);
        label.setColour(juce::Label::textColourId, theme.textMuted);
        value.setJustificationType(juce::Justification::centred);
        value.setColour(juce::Label::textColourId, theme.text);
        addAndMakeVisible(label);
        addAndMakeVisible(value);
        if (s.toggle) {
            toggle.setButtonText(s.label);
            label.setVisible(false);
            addAndMakeVisible(toggle);
        } else if (!s.choices.empty()) {
            for (size_t i = 0; i < s.choices.size(); ++i) menu.addItem(s.choices[i], static_cast<int>(i) + 1);
            value.setVisible(false);
            addAndMakeVisible(menu);
        } else {
            knob.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            knob.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
            const bool integer = !s.logScale && (s.unit.empty() || s.unit == "x" || s.unit == "st") && s.max - s.min >= 4;
            knob.setRange(s.min, s.max, integer ? 1.0 : 0.0);
            if (s.logScale) knob.setSkewFactorFromMidPoint(s.min > 0 ? std::sqrt(s.min * s.max) : s.max / 10.0);
            knob.setDoubleClickReturnValue(true, s.def);
            knob.setColour(juce::Slider::rotarySliderFillColourId, theme.primary);
            knob.setColour(juce::Slider::rotarySliderOutlineColourId, theme.background);
            knob.setColour(juce::Slider::thumbColourId, theme.text);
            knob.setTooltip(juce::String(s.label) + ". Drag up/down; double-click for the default; Shift-drag for fine.");
            knob.setVelocityModeParameters(1.0, 1, 0.0, true, juce::ModifierKeys::shiftModifier);
            addAndMakeVisible(knob);
        }
    }
    void show(double v) {
        if (spec.toggle) toggle.setToggleState(v >= 0.5, juce::dontSendNotification);
        else if (!spec.choices.empty()) menu.setSelectedId(static_cast<int>(std::lround(v)) + 1, juce::dontSendNotification);
        else if (!dragging) knob.setValue(v, juce::dontSendNotification);
        value.setText(ynot::formatParam(spec, v), juce::dontSendNotification);
    }
    void resized() override {
        auto r = getLocalBounds().reduced(4);
        const float fs = std::clamp(static_cast<float>(getHeight()) * 0.11f, 11.f, 16.f);
        label.setFont(juce::FontOptions(fs));
        value.setFont(juce::FontOptions(fs, juce::Font::bold));
        label.setBounds(r.removeFromTop(static_cast<int>(fs) + 6));
        if (spec.toggle) {
            toggle.setBounds(r.withSizeKeepingCentre(std::min(r.getWidth(), 120), 28));
            value.setBounds({});
        } else if (!spec.choices.empty()) {
            menu.setBounds(r.withSizeKeepingCentre(r.getWidth(), 28));
        } else {
            value.setBounds(r.removeFromBottom(static_cast<int>(fs) + 6));
            knob.setBounds(r);
        }
    }
};

BuiltinPluginPanel::BuiltinPluginPanel(Session& session, const Theme& theme, std::string pluginId)
    : session_(session), theme_(theme), pid_(std::move(pluginId)) {
    title_.setFont(juce::FontOptions(theme.titleSize, juce::Font::bold));
    title_.setColour(juce::Label::textColourId, theme.text);
    subtitle_.setColour(juce::Label::textColourId, theme.textMuted);
    addAndMakeVisible(title_);
    addAndMakeVisible(subtitle_);
    for (auto* b : {&bypass_, &reset_, &expand_}) {
        b->setMouseClickGrabsKeyboardFocus(false);
        addAndMakeVisible(*b);
    }
    bypass_.setClickingTogglesState(false);
    bypass_.setColour(juce::TextButton::buttonOnColourId, theme.accent);
    bypass_.setTooltip("Switch the plugin off and on to hear the difference");
    bypass_.onClick = [this] {
        session_.edit([&](ynot::Project& p) {
            if (auto* pl = findPlugin(p, pid_)) pl->bypassed = !pl->bypassed;
        });
        sync();
    };
    reset_.setTooltip("Every control back to its default");
    reset_.onClick = [this] {
        session_.edit([&](ynot::Project& p) {
            if (auto* pl = findPlugin(p, pid_)) ynot::resetParams(*pl);
        });
        sync();
    };
    expand_.setTooltip("Bigger controls for fine adjustment");
    expand_.onClick = [this] { setExpanded(!expanded_); };

    const auto* pl = session_.hasProject() ? findPlugin(session_.project(), pid_) : nullptr;
    if (pl) {
        std::string lastGroup;
        for (const auto& s : ynot::builtinParamSpecs(pl->uid)) {
            if (s.group != lastGroup) {
                groupStarts_.push_back({static_cast<int>(controls_.size()), s.group});
                lastGroup = s.group;
            }
            auto c = std::make_unique<Control>(s, theme_);
            auto* raw = c.get();
            const std::string id = s.id;
            raw->knob.onDragStart = [this, raw] {
                raw->dragging = true;
                session_.recordUndoStep();
            };
            raw->knob.onDragEnd = [raw] { raw->dragging = false; };
            raw->knob.onValueChange = [this, raw, id] {
                apply(id, raw->knob.getValue(), !raw->dragging);
                raw->value.setText(ynot::formatParam(raw->spec, raw->knob.getValue()), juce::dontSendNotification);
            };
            raw->menu.onChange = [this, raw, id] {
                if (raw->menu.getSelectedId() > 0) apply(id, raw->menu.getSelectedId() - 1, true);
            };
            raw->toggle.onClick = [this, raw, id] { apply(id, raw->toggle.getToggleState() ? 1 : 0, true); };
            addAndMakeVisible(*c);
            controls_.push_back(std::move(c));
        }
    }
    sync();
    startTimerHz(8);
}

BuiltinPluginPanel::~BuiltinPluginPanel() { stopTimer(); }

void BuiltinPluginPanel::apply(const std::string& id, double v, bool undoStep) {
    session_.edit([&](ynot::Project& p) {
        if (auto* pl = findPlugin(p, pid_)) ynot::setParamValue(*pl, id, v);
    }, undoStep);
}

void BuiltinPluginPanel::setControlForTesting(const std::string& id, double value) { apply(id, value, true), sync(); }

void BuiltinPluginPanel::sync() {
    std::string trackId;
    const auto* pl = session_.hasProject() ? findPlugin(session_.project(), pid_, &trackId) : nullptr;
    if (!pl) {
        if (onGone) onGone();
        return;
    }
    title_.setText(pl->name, juce::dontSendNotification);
    const auto* t = session_.project().findTrack(trackId);
    subtitle_.setText(trackId.empty() ? juce::String("Stereo Out (master)") : t ? juce::String(t->name) : juce::String(),
                      juce::dontSendNotification);
    bypass_.setToggleState(pl->bypassed, juce::dontSendNotification);
    bypass_.setButtonText(pl->bypassed ? "Bypassed" : "Bypass");
    for (auto& c : controls_) c->show(ynot::paramValue(*pl, c->spec));
}

void BuiltinPluginPanel::timerCallback() { sync(); }

void BuiltinPluginPanel::setExpanded(bool on) {
    expanded_ = on;
    expand_.setButtonText(on ? "Compact" : "Expand");
    const auto s = preferredSize();
    if (auto* w = findParentComponentOfClass<juce::DocumentWindow>()) w->setSize(s.x + w->getWidth() - getWidth(), s.y + w->getHeight() - getHeight());
    else setSize(s.x, s.y);
}

namespace {
// Every control is in a named section (an EQ's bands): sections side by side as columns.
bool columnLayout(const std::vector<std::pair<int, juce::String>>& groups, int n) {
    if (groups.size() < 2 || groups.size() > 6) return false;
    for (const auto& g : groups)
        if (g.second.isEmpty()) return false;
    return n > 0;
}
}  // namespace

juce::Point<int> BuiltinPluginPanel::preferredSize() const {
    const int cell = expanded_ ? 150 : 92, cellH = expanded_ ? 170 : 108;
    if (columnLayout(groupStarts_, static_cast<int>(controls_.size()))) {
        int tallest = 0;
        for (size_t g = 0; g < groupStarts_.size(); ++g) {
            const int end = g + 1 < groupStarts_.size() ? groupStarts_[g + 1].first : static_cast<int>(controls_.size());
            tallest = std::max(tallest, end - groupStarts_[g].first);
        }
        return {std::max(340, static_cast<int>(groupStarts_.size()) * cell + 24), 64 + 22 + tallest * cellH + 16};
    }
    const int n = static_cast<int>(controls_.size());
    const int cols = std::clamp(n <= 4 ? n : n <= 8 ? 4 : 6, 1, 6);
    // Rows: groups each start a new row.
    int rows = 0, inRow = cols;
    size_t g = 0;
    for (int i = 0; i < n; ++i) {
        const bool newGroup = g < groupStarts_.size() && groupStarts_[g].first == i;
        if (newGroup) ++g;
        if (inRow >= cols || (newGroup && i > 0)) {
            ++rows;
            inRow = 0;
        }
        ++inRow;
    }
    const int headings = static_cast<int>(std::count_if(groupStarts_.begin(), groupStarts_.end(),
                                                        [](const auto& x) { return x.second.isNotEmpty(); }));
    return {std::max(340, cols * cell + 24), 64 + rows * cellH + headings * 22 + 16};
}

void BuiltinPluginPanel::paint(juce::Graphics& g) {
    g.fillAll(theme_.surface);
    g.setColour(theme_.border);
    g.drawHorizontalLine(56, 8.f, static_cast<float>(getWidth() - 8));
    g.setFont(juce::FontOptions(theme_.bodySize, juce::Font::bold));
    for (size_t i = 0; i < headingRects_.size() && i < groupStarts_.size(); ++i) {
        g.setColour(theme_.textMuted);
        g.drawText(groupStarts_[i].second.toUpperCase(), headingRects_[i], juce::Justification::centredLeft);
    }
    if (controls_.empty()) {
        g.setColour(theme_.textMuted);
        g.drawText("This plugin has no controls.", getLocalBounds().withTrimmedTop(60), juce::Justification::centred);
    }
}

void BuiltinPluginPanel::resized() {
    auto r = getLocalBounds().reduced(12, 8);
    auto top = r.removeFromTop(44);
    expand_.setBounds(top.removeFromRight(80).reduced(0, 8));
    top.removeFromRight(6);
    reset_.setBounds(top.removeFromRight(64).reduced(0, 8));
    top.removeFromRight(6);
    bypass_.setBounds(top.removeFromRight(84).reduced(0, 8));
    title_.setBounds(top.removeFromTop(24));
    subtitle_.setBounds(top);
    r.removeFromTop(12);
    // Grid: the cells grow with the window, so resizing it (or Expand) makes the knobs bigger.
    const int n = static_cast<int>(controls_.size());
    if (n == 0) return;
    const auto pref = preferredSize();
    const float scale = std::max(0.6f, std::min(static_cast<float>(getWidth()) / static_cast<float>(pref.x),
                                                static_cast<float>(getHeight()) / static_cast<float>(pref.y)));
    headingRects_.clear();
    if (columnLayout(groupStarts_, n)) {
        const int colW = r.getWidth() / static_cast<int>(groupStarts_.size());
        const int cellH = static_cast<int>((expanded_ ? 170 : 108) * scale);
        for (size_t g = 0; g < groupStarts_.size(); ++g) {
            const int x = r.getX() + static_cast<int>(g) * colW;
            headingRects_.push_back(juce::Rectangle<int>(x, r.getY(), colW, 20).withTrimmedLeft(8));
            const int end = g + 1 < groupStarts_.size() ? groupStarts_[g + 1].first : n;
            int y = r.getY() + 22;
            for (int i = groupStarts_[g].first; i < end; ++i, y += cellH)
                controls_[static_cast<size_t>(i)]->setBounds(x, y, colW, cellH);
        }
        repaint();
        return;
    }
    const int cols = std::clamp(n <= 4 ? n : n <= 8 ? 4 : 6, 1, 6);
    const int cellW = r.getWidth() / cols;
    const int cellH = static_cast<int>((expanded_ ? 170 : 108) * scale);
    int x = 0, y = r.getY(), inRow = cols;
    size_t g = 0;
    for (int i = 0; i < n; ++i) {
        const bool newGroup = g < groupStarts_.size() && groupStarts_[g].first == i;
        if (inRow >= cols || (newGroup && i > 0)) {
            if (i > 0) y += cellH;
            inRow = 0;
            x = r.getX();
        }
        if (newGroup) {
            if (groupStarts_[g].second.isNotEmpty()) {
                headingRects_.push_back({r.getX(), y, r.getWidth(), 20});
                y += 22;
            } else {
                headingRects_.push_back({});
            }
            ++g;
        }
        controls_[static_cast<size_t>(i)]->setBounds(x, y, cellW, cellH);
        x += cellW;
        ++inRow;
    }
    repaint();
}

}  // namespace ynotapp
