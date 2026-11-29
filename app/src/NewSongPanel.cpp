#include "NewSongPanel.h"

#include "ynot/song_templates.hpp"

namespace ynotapp {

NewSongPanel::NewSongPanel(const Theme& theme, bool newSong, std::function<void(const NewSongChoice&)> onCreate)
    : theme_(theme), newSong_(newSong), onCreate_(std::move(onCreate)) {
    heading_.setText(newSong ? "Choose a starting point" : "New Tracks", juce::dontSendNotification);
    heading_.setFont(juce::FontOptions(theme.titleSize, juce::Font::bold));
    addAndMakeVisible(heading_);
    description_.setColour(juce::Label::textColourId, theme.textMuted);
    description_.setJustificationType(juce::Justification::topLeft);
    addAndMakeVisible(description_);
    if (newSong) {
        const auto& list = ynot::songTemplates();
        for (int i = 0; i < static_cast<int>(list.size()); ++i) {
            auto* b = templates_.add(new juce::TextButton(list[static_cast<size_t>(i)].name));
            b->setClickingTogglesState(true);
            b->setRadioGroupId(4711);
            b->setColour(juce::TextButton::buttonOnColourId, theme.primary);
            b->setTooltip(list[static_cast<size_t>(i)].description);
            b->onClick = [this, i] { selectTemplate(i); };
            addAndMakeVisible(b);
        }
    }
    addHeading_.setText(newSong ? "Add tracks" : "How many of each?", juce::dontSendNotification);
    addHeading_.setFont(juce::FontOptions(theme.bodySize + 1.f, juce::Font::bold));
    addAndMakeVisible(addHeading_);
    for (auto* s : {&audio_, &inst_}) {
        s->setSliderStyle(juce::Slider::IncDecButtons);
        s->setRange(0, 32, 1);
        s->setTextBoxStyle(juce::Slider::TextBoxLeft, false, 48, 24);
        addAndMakeVisible(*s);
    }
    audio_.setValue(newSong ? 0 : 1, juce::dontSendNotification);
    inst_.setValue(0, juce::dontSendNotification);
    for (const auto& [uid, name] : ynot::newTrackInstruments()) {
        instrumentUids_.push_back(uid);
        instrument_.addItem(name, static_cast<int>(instrumentUids_.size()));
    }
    instrument_.setSelectedId(1, juce::dontSendNotification);
    tempo_.setInputRestrictions(6, "0123456789.");
    tempo_.setTextToShowWhenEmpty("template's", theme.textMuted);
    for (juce::Component* c : std::initializer_list<juce::Component*>{&audioLabel_, &instLabel_, &instrumentLabel_, &instrument_})
        addAndMakeVisible(*c);
    if (newSong) {
        addAndMakeVisible(tempoLabel_);
        addAndMakeVisible(tempo_);
    }
    create_.setButtonText(newSong ? "Create" : "Add Tracks");
    create_.setColour(juce::TextButton::buttonColourId, theme.primary);
    create_.onClick = [this] {
        const auto c = choice();
        auto cb = onCreate_;
        if (auto* w = findParentComponentOfClass<juce::DialogWindow>()) w->exitModalState(1);
        if (cb) cb(c);
    };
    cancel_.onClick = [this] {
        if (auto* w = findParentComponentOfClass<juce::DialogWindow>()) w->exitModalState(0);
    };
    addAndMakeVisible(create_);
    addAndMakeVisible(cancel_);
    if (newSong) {
        selectTemplate(1);  // Basic
        templates_[1]->setToggleState(true, juce::dontSendNotification);
    } else {
        description_.setText("Add several audio or software instrument tracks at once, below the selected track.",
                             juce::dontSendNotification);
    }
    setSize(560, newSong ? 460 : 300);
}

void NewSongPanel::selectTemplate(int index) {
    selected_ = index;
    const auto& t = ynot::songTemplates()[static_cast<size_t>(index)];
    description_.setText(t.description, juce::dontSendNotification);
}

NewSongChoice NewSongPanel::choice() const {
    NewSongChoice c;
    if (newSong_) c.templateId = ynot::songTemplates()[static_cast<size_t>(selected_)].id;
    c.audioTracks = static_cast<int>(audio_.getValue());
    c.instrumentTracks = static_cast<int>(inst_.getValue());
    const int sel = instrument_.getSelectedId();
    if (sel > 0) c.instrumentUid = instrumentUids_[static_cast<size_t>(sel - 1)];
    const double bpm = tempo_.getText().getDoubleValue();
    if (bpm >= 20 && bpm <= 400) c.tempoBpm = bpm;
    return c;
}

void NewSongPanel::paint(juce::Graphics& g) { g.fillAll(theme_.surface); }

void NewSongPanel::resized() {
    auto r = getLocalBounds().reduced(18);
    heading_.setBounds(r.removeFromTop(30));
    if (newSong_) {
        r.removeFromTop(6);
        const int cols = 3, rows = (templates_.size() + cols - 1) / cols;
        auto grid = r.removeFromTop(rows * 46);
        const int w = grid.getWidth() / cols;
        for (int i = 0; i < templates_.size(); ++i)
            templates_[i]->setBounds(grid.getX() + (i % cols) * w, grid.getY() + (i / cols) * 46, w - 8, 40);
    }
    r.removeFromTop(4);
    description_.setBounds(r.removeFromTop(40));
    r.removeFromTop(6);
    addHeading_.setBounds(r.removeFromTop(24));
    auto row = [&](juce::Label& l, juce::Component& c, int cw) {
        auto line = r.removeFromTop(30);
        l.setBounds(line.removeFromLeft(220));
        c.setBounds(line.removeFromLeft(cw));
        r.removeFromTop(6);
    };
    row(audioLabel_, audio_, 140);
    row(instLabel_, inst_, 140);
    row(instrumentLabel_, instrument_, 260);
    if (newSong_) row(tempoLabel_, tempo_, 100);
    auto buttons = r.removeFromBottom(34);
    create_.setBounds(buttons.removeFromRight(120));
    buttons.removeFromRight(8);
    cancel_.setBounds(buttons.removeFromRight(100));
}

void NewSongPanel::show(const Theme& theme, bool newSong, std::function<void(const NewSongChoice&)> onCreate) {
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned(new NewSongPanel(theme, newSong, std::move(onCreate)));
    o.dialogTitle = newSong ? "New Song" : "New Tracks";
    o.dialogBackgroundColour = theme.surface;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.launchAsync();
}

}  // namespace ynotapp
