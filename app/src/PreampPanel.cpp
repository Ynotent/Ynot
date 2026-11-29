#include "PreampPanel.h"

#include <cmath>

namespace ynotapp {

namespace {
void knob(juce::Slider& s, double lo, double hi, double step) {
    s.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    s.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 70, 18);
    s.setRange(lo, hi, step);
}
}  // namespace

PreampPanel::PreampPanel(Session& session, const Theme& theme, int input) : session_(session), theme_(theme), input_(input) {
    const int n = std::max(1, session_.numInputChannels());
    for (int c = 0; c < std::min(n, Session::kMaxPreampInputs); ++c)
    {
        auto name = juce::String(session_.inputChannelName(c)).trim();
        if (name.isEmpty()) name = "Input " + juce::String(c + 1);
        inputBox_.addItem(name, c + 1);
    }
    input_ = std::clamp(input_, 0, std::min(n, Session::kMaxPreampInputs) - 1);
    inputBox_.setSelectedId(input_ + 1, juce::dontSendNotification);
    inputBox_.onChange = [this] {
        input_ = inputBox_.getSelectedId() - 1;
        load();
    };
    addAndMakeVisible(inputBox_);

    presetBox_.setTextWhenNothingSelected("Presets...");
    int id = 1;
    for (const auto& p : ynot::preampPresets()) presetBox_.addItem(p.name, id++);
    presetBox_.onChange = [this] {
        const int i = presetBox_.getSelectedId() - 1;
        if (i < 0 || i >= static_cast<int>(ynot::preampPresets().size())) return;
        session_.setPreamp(input_, ynot::preampPresets()[static_cast<size_t>(i)].settings);
        load();
    };
    addAndMakeVisible(presetBox_);

    for (auto* b : {&on_, &pad_, &invert_}) {
        b->onClick = [this] { apply(); };
        addAndMakeVisible(*b);
    }
    knob(gain_, 0, 60, 0.5);
    gain_.setTextValueSuffix(" dB");
    knob(sheen_, 0, 100, 1);
    sheen_.setTextValueSuffix(" %");
    knob(drive_, 0, 100, 1);
    drive_.setTextValueSuffix(" %");
    gain_.setDoubleClickReturnValue(true, 0);
    sheen_.setDoubleClickReturnValue(true, 0);
    drive_.setDoubleClickReturnValue(true, 0);
    for (auto* s : {&gain_, &sheen_, &drive_}) {
        s->setColour(juce::Slider::rotarySliderFillColourId, theme_.primary);
        s->setColour(juce::Slider::rotarySliderOutlineColourId, theme_.border);
        s->setColour(juce::Slider::thumbColourId, theme_.text);
        s->onValueChange = [this] { apply(); };
        addAndMakeVisible(*s);
    }
    id = 1;
    for (int hz : ynot::preampLowCutChoices()) lowCut_.addItem(hz == 0 ? juce::String("Off") : juce::String(hz) + " Hz", id++);
    lowCut_.onChange = [this] { apply(); };
    addAndMakeVisible(lowCut_);
    auto label = [this](juce::Label& l, const juce::String& t) {
        l.setText(t, juce::dontSendNotification);
        l.setJustificationType(juce::Justification::centred);
        l.setColour(juce::Label::textColourId, theme_.textMuted);
        addAndMakeVisible(l);
    };
    label(gainLabel_, "GAIN");
    label(sheenLabel_, "SHEEN (top-end lift)");
    label(driveLabel_, "DRIVE (warmth)");
    label(lowCutLabel_, "LOW CUT");
    hint_.setText("Set Gain so loud parts peak in the yellow, never red. The preamp is on the input itself, "
                  "so it's recorded into the take (like an interface's preamp).",
                  juce::dontSendNotification);
    hint_.setColour(juce::Label::textColourId, theme_.textMuted);
    hint_.setFont(juce::FontOptions(12.f));
    addAndMakeVisible(hint_);
    load();
    setSize(520, 330);
    startTimerHz(30);
}

PreampPanel::~PreampPanel() { stopTimer(); }

void PreampPanel::show(Session& session, const Theme& theme, int input) {
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned(new PreampPanel(session, theme, input));
    o.dialogTitle = "Input Pre";
    o.dialogBackgroundColour = theme.surface;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.launchAsync();
}

void PreampPanel::load() {
    loading_ = true;
    const auto s = session_.preamp(input_);
    on_.setToggleState(s.on, juce::dontSendNotification);
    pad_.setToggleState(s.pad, juce::dontSendNotification);
    invert_.setToggleState(s.invert, juce::dontSendNotification);
    gain_.setValue(s.gainDb, juce::dontSendNotification);
    sheen_.setValue(std::round(s.sheen * 100), juce::dontSendNotification);
    drive_.setValue(std::round(s.drive * 100), juce::dontSendNotification);
    const auto& cuts = ynot::preampLowCutChoices();
    int sel = 1;
    for (size_t i = 0; i < cuts.size(); ++i)
        if (cuts[i] == s.lowCutHz) sel = static_cast<int>(i) + 1;
    lowCut_.setSelectedId(sel, juce::dontSendNotification);
    loading_ = false;
    repaint();
}

void PreampPanel::apply() {
    if (loading_) return;
    ynot::PreampSettings s;
    s.on = on_.getToggleState();
    s.pad = pad_.getToggleState();
    s.invert = invert_.getToggleState();
    s.gainDb = static_cast<float>(gain_.getValue());
    s.sheen = static_cast<float>(sheen_.getValue() / 100.0);
    s.drive = static_cast<float>(drive_.getValue() / 100.0);
    const int i = lowCut_.getSelectedId() - 1;
    const auto& cuts = ynot::preampLowCutChoices();
    s.lowCutHz = i >= 0 && i < static_cast<int>(cuts.size()) ? cuts[static_cast<size_t>(i)] : 0;
    // Touching any control turns the preamp on (like reaching for a preamp's knob).
    if (!s.on && !(s == ynot::PreampSettings{}) && session_.preamp(input_) == ynot::PreampSettings{}) {
        s.on = true;
        on_.setToggleState(true, juce::dontSendNotification);
    }
    session_.setPreamp(input_, s);
    presetBox_.setSelectedId(0, juce::dontSendNotification);
}

void PreampPanel::timerCallback() {
    const float pk = session_.preampOn(input_) ? session_.takePreampPeak(input_) : session_.takeInputPeak(input_);
    level_ = std::max(pk, level_ * 0.85f);
    if (session_.takePreampClip(input_)) clipHold_ = 60;  // 2 s
    else if (clipHold_ > 0) --clipHold_;
    repaint(meter_.expanded(4));
}

void PreampPanel::mouseDown(const juce::MouseEvent& e) {
    if (meter_.expanded(4).contains(e.getPosition())) {
        clipHold_ = 0;
        repaint();
    }
}

void PreampPanel::resized() {
    auto r = getLocalBounds().reduced(14);
    auto top = r.removeFromTop(28);
    inputBox_.setBounds(top.removeFromLeft(190));
    top.removeFromLeft(10);
    on_.setBounds(top.removeFromLeft(110));
    presetBox_.setBounds(top.removeFromRight(170));
    r.removeFromTop(10);
    meter_ = r.removeFromRight(22).withTrimmedBottom(40);
    r.removeFromRight(12);
    hint_.setBounds(r.removeFromBottom(40));
    auto labels = r.removeFromTop(18);
    auto knobs = r.removeFromTop(120);
    const int w = knobs.getWidth() / 3;
    gainLabel_.setBounds(labels.removeFromLeft(w));
    sheenLabel_.setBounds(labels.removeFromLeft(w));
    driveLabel_.setBounds(labels);
    gain_.setBounds(knobs.removeFromLeft(w).reduced(6, 0));
    sheen_.setBounds(knobs.removeFromLeft(w).reduced(6, 0));
    drive_.setBounds(knobs.reduced(6, 0));
    r.removeFromTop(10);
    auto row = r.removeFromTop(28);
    pad_.setBounds(row.removeFromLeft(120));
    invert_.setBounds(row.removeFromLeft(120));
    lowCutLabel_.setBounds(row.removeFromLeft(70));
    lowCut_.setBounds(row.removeFromLeft(110));
}

void PreampPanel::paint(juce::Graphics& g) {
    g.fillAll(theme_.surface);
    const auto m = meter_.toFloat();
    g.setColour(theme_.background);
    g.fillRoundedRectangle(m, 3.f);
    const float db = level_ > 1e-6f ? 20.f * std::log10(level_) : -90.f;
    const float frac = std::clamp((db + 60.f) / 60.f, 0.f, 1.f);
    auto fill = m.reduced(3.f);
    const float clipH = 10.f;
    auto clip = fill.removeFromTop(clipH);
    fill.removeFromTop(3.f);
    auto bar = fill.withTop(fill.getBottom() - fill.getHeight() * frac);
    juce::ColourGradient grad(juce::Colour(0xff2bd96b), 0, fill.getBottom(), juce::Colour(0xffff3b30), 0, fill.getY(), false);
    grad.addColour(0.75, juce::Colour(0xffffd23f));  // -15 dBFS and up: yellow
    g.setGradientFill(grad);
    g.fillRect(bar);
    g.setColour(clipHold_ > 0 ? juce::Colour(0xffff3b30) : theme_.border);
    g.fillRoundedRectangle(clip, 2.f);
}

}  // namespace ynotapp
