#include "MainComponent.h"

#include "LoopBrowser.h"
#include "MasterSuitePanel.h"
#include "AiStudio.h"

#include "YnotFolders.h"

#include "NewSongPanel.h"
#include "MoodLight.h"
#include "VisualizerStudio.h"
#include "PluginManager.h"
#include "ynot/song_templates.hpp"

#include "AiPanel.h"
#include "CreatorPanels.h"
#include "SunoFolder.h"
#include "ProjectEditors.h"
#include "VideoEditor.h"
#include "MixAssistantPanel.h"
#include "CollabPanel.h"
#include "HelpPanel.h"
#include "TutorialPanel.h"

#include "AudioImporter.h"
#include "AudioIOPanel.h"
#include "ExportPanel.h"
#include "QuantizeMenus.h"

namespace ynotapp {

std::optional<ynot::Platform> MainComponent::layoutPlatformOverride;

namespace {
const ynot::Platform kTargets[] = {ynot::Platform::MacOS, ynot::Platform::Windows, ynot::Platform::IOS,
                                   ynot::Platform::Android};
const char* kTargetNames[] = {"macOS", "Windows", "iPhone / iPad", "Android"};

bool hasPrecisePointer() {
    if (auto p = MainComponent::layoutPlatformOverride; p && (*p == ynot::Platform::IOS || *p == ynot::Platform::Android))
        return false;
#if JUCE_IOS || JUCE_ANDROID
    return false;  // updated when a pointer device is attached (M4/M5)
#else
    return true;
#endif
}

bool canScanPlugins() {
#if JUCE_IOS || JUCE_ANDROID
    return false;  // mobile: AUv3 discovery is system-managed (M4); Android has no plugin scan
#else
    return true;
#endif
}
}  // namespace

MainComponent::MainComponent(Session& session, JucePluginHost& host)
    : session_(session),
      host_(host),
      theme_(Theme::load(true)),
      arrange_(session, host, theme_),
      counter_(session, theme_),
      inspector_(session, arrange_, theme_),
      mixer_(session, theme_),
      steps_(session, theme_),
      sampler_(session, theme_),
      pianoRoll_(session, theme_),
      keyboard_(session.keyboardState(), juce::KeyboardComponentBase::horizontalKeyboard),
      playControls_(session, theme_),
      controllerView_(session, theme_) {
    setAiStudioSelectionProvider([this] { return std::make_pair(arrange_.selectedTrackId(), arrange_.selectedClipId()); });
    theme_.apply(lnf_);
    setLookAndFeel(&lnf_);
    setWantsKeyboardFocus(true);

    for (juce::TextButton* b : std::initializer_list<juce::TextButton*>{
             &startButton_, &playButton_, &recordButton_, &clickButton_, &countInButton_, &monitorButton_, &keysButton_,
                    &undoButton_, &redoButton_, &newButton_, &openButton_, &saveButton_, &audioButton_, &scanButton_,
                    &moreButton_, &quantizeButton_, &punchButton_, &timeSigButton_, &tempoButton_, &rateButton_, &addTrackButton_, &loopButton_,
                    &mixerButton_, &exportButton_, &stepsButton_, &samplerButton_, &aiButton_, &liveButton_, &lowLatButton_})
        addAndMakeVisible(*b);
    lowLatButton_.setColour(juce::TextButton::buttonOnColourId, theme_.secondary.darker(0.3f));
    lowLatButton_.onClick = [this] {
        const auto err = session_.setLowLatency(!session_.lowLatency());
        if (err.isNotEmpty())
            juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::InfoIcon, "Low Latency", err);
        refresh();
    };
    collab_ = std::make_unique<CollabSession>(session_);
    collab_->onStatusChanged = [this] { refresh(); };
    liveButton_.setTooltip("Work on this song live with other people, here or anywhere");
    liveButton_.setColour(juce::TextButton::buttonOnColourId, theme_.secondary.darker(0.3f));
    liveButton_.onClick = [this] { openCollaborate(); };
    addChildComponent(steps_);
    addChildComponent(sampler_);
    addChildComponent(pianoRoll_);
    arrange_.onOpenPianoRoll = [this](const std::string& t, const std::string& c) { openPianoRoll(t, c); };
    samplerButton_.setTooltip("Ynot Sampler: chop a sample onto pads (Shift+P)");
    samplerButton_.onClick = [this] { toggleSampler(); };
    sampler_.onRequestNewSampler = [this] { newSamplerTrack(); };
    sampler_.onRequestPacks = [this] {
        SoundPacksPanel::show(session_, theme_, [this](const std::string& id) { openSampler(id); });
    };
    arrange_.onOpenSampler = [this](const std::string& t) { openSampler(t); };
    aiButton_.setTooltip("Ynot AI: key & chords, audio to MIDI, tempo");
    aiButton_.onClick = [this] {
        juce::PopupMenu m;
        addAiItems(m);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(aiButton_));
    };
    stepsButton_.setTooltip("Step sequencer for drum patterns (B)");
    stepsButton_.onClick = [this] { toggleSteps(); };
    arrange_.onOpenPattern = [this](const std::string& t, const std::string& c) { openPattern(t, c); };
    exportButton_.setTooltip("Export the song as WAV, FLAC, M4A... (Cmd/Ctrl+E)");
    exportButton_.onClick = [this] { ExportPanel::show(session_, theme_); };
    addChildComponent(mixer_);
    mixer_.onOpenAssistant = [this] { MasterSuitePanel::open(session_, theme_); };
    inspector_.onOpenAssistant = [this] { MasterSuitePanel::open(session_, theme_); };
    mixerButton_.setTooltip("Show the mixer (X)");
    mixerButton_.onClick = [this] { toggleMixer(); };
    addTrackButton_.onClick = [this] {
        juce::PopupMenu m;
        addTrackItems(m);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(addTrackButton_));
    };
    punchButton_.setColour(juce::TextButton::buttonOnColourId, theme_.record);
    quantizeButton_.onClick = [this] {
        juce::PopupMenu m;
        addQuantizeItems(m);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(quantizeButton_));
    };
    punchButton_.onClick = [this] {
        juce::PopupMenu m;
        addPunchItems(m);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(punchButton_));
    };
    timeSigButton_.onClick = [this] {
        juce::PopupMenu m;
        addTimeSignatureItems(m);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(timeSigButton_));
    };
    loopButton_.setTooltip("Loop on/off (C). Drag in the top strip of the ruler to highlight what to loop; right-click "
                           "for loop lengths. Recording with the loop on records a take on every pass.");
    loopButton_.setColour(juce::TextButton::buttonOnColourId, theme_.secondary);
    // Click: loop on/off (C or L). Right-click: loop lengths and ranges. Drag in the top strip of
    // the ruler to highlight what to loop.
    loopButton_.onClick = [this] {
        if (!session_.hasProject() || session_.isRecording()) return;
        if (juce::ModifierKeys::currentModifiers.isPopupMenu()) {
            juce::PopupMenu m;
            addLoopItems(m);
            m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(loopButton_));
            return;
        }
        if (!session_.project().loop.valid()) {  // nothing highlighted yet: the 4 bars from the playhead's bar
            const auto& p = session_.project();
            const int64_t bar = session_.positionTick() / p.barTicks() * p.barTicks();
            session_.setLoopRange(bar, bar + 4 * p.barTicks());
        }
        session_.setLoopEnabled(!session_.loopEnabled());
        refresh();
    };
    arrange_.onSliceKey = [this] { return sampler_.isVisible() && sampler_.sliceAtPlayPosition(); };
    arrange_.canDropRegionAt = [this](juce::Point<int> screen) {
        return sampler_.isVisible() && sampler_.getScreenBounds().contains(screen);
    };
    arrange_.onRegionDroppedAt = [this](juce::Point<int> screen, const std::string& tid, const std::string& cid) {
        if (!sampler_.isVisible() || !sampler_.getScreenBounds().contains(screen)) return;
        const auto* t = session_.project().findTrack(tid);
        if (t && !t->audioClips.empty()) sampler_.addRegionAsZone(tid, cid);
    };
    arrange_.onLoopChanged = [this] { loopButton_.setToggleState(session_.loopEnabled(), juce::dontSendNotification); };
    helpButton_.setClickingTogglesState(true);
    helpButton_.setTooltip("Quick Help: point at anything to see what it does. Click again to hide.");
    helpButton_.setColour(juce::TextButton::buttonOnColourId, theme_.accent);
    helpButton_.onClick = [this] {
        quickHelp_.setVisible(helpButton_.getToggleState());
        lastHelpTarget_ = nullptr;
        updateQuickHelp();
        resized();
    };
    addAndMakeVisible(helpButton_);
    snapButton_.setTooltip("Snap: what regions, notes and the playhead lock to (Smart follows the zoom). "
                           "Hold Shift while dragging to place anything off the grid.");
    snapButton_.onClick = [this] {
        if (!session_.hasProject()) return;
        const auto& p = session_.project();
        juce::PopupMenu m;
        m.addSectionHeader("Snap to  (" + juce::String(p.timeSigNumerator) + "/" + juce::String(p.timeSigDenominator) + ")");
        const int64_t q = ynot::kTicksPerQuarter;
        auto item = [&](juce::PopupMenu& menu, int64_t t, const juce::String& label) {
            menu.addItem(label, true, arrange_.snap() == t, [this, t] {
                arrange_.setSnap(t);
                snapButton_.setButtonText("Snap: " + ArrangeView::snapName(t, session_.project()));
            });
        };
        const auto choices = ArrangeView::snapChoices(p);
        item(m, 0, "Smart (follows the zoom)");
        item(m, p.barTicks(), "Bar  (" + juce::String(p.timeSigNumerator) + "/" + juce::String(p.timeSigDenominator) + ")");
        item(m, p.beatTicks(), "Beat  (" + ArrangeView::noteValueName(p.beatTicks()) + ")");
        juce::PopupMenu straight, dotted, triplet;
        for (const auto t : choices) {
            if (t <= 0 || t == p.barTicks() || t == p.beatTicks()) continue;
            const auto name = ArrangeView::noteValueName(t);
            if (name.endsWith("T")) item(triplet, t, name + "  (triplet)");
            else if (name.endsWith(".")) item(dotted, t, name + "  (dotted)");
            else item(straight, t, name);
        }
        // The common ones right in the menu, all of them in the submenus.
        for (int n : {4, 8, 16, 32}) {
            const int64_t t = q * 4 / n;
            if (t != p.barTicks() && t != p.beatTicks()) item(m, t, "1/" + juce::String(n));
        }
        m.addSubMenu("Notes", straight);
        m.addSubMenu("Dotted notes", dotted);
        m.addSubMenu("Triplets", triplet);
        item(m, -1, "Off (free placement)");
        m.addSeparator();
        juce::PopupMenu ts;
        addTimeSignatureItems(ts);
        m.addSubMenu("Time Signature: " + juce::String(p.timeSigNumerator) + "/" + juce::String(p.timeSigDenominator), ts);
        m.addSeparator();
        juce::PopupMenu wave;
        const char* names[] = {"Track colour", "White", "Black", "Contrasting colour"};
        for (int i = 0; i < 4; ++i)
            wave.addItem(names[i], true, arrange_.waveformColour() == i, [this, i] { arrange_.setWaveformColour(i); });
        m.addSubMenu("Waveform colour", wave);
        m.addItem("Track colours: click a track's name > Colour", false, false, [] {});
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(snapButton_));
    };
    addAndMakeVisible(snapButton_);
    nudgeButton_.setTooltip("Nudge: how far the Left/Right arrow keys move the selected regions, from a bar down to one sample. "
                            "Click the ruler first and the arrows move the playhead instead.");
    nudgeButton_.onClick = [this] {
        juce::PopupMenu m;
        m.addSectionHeader("Arrow keys move the selected regions by");
        using U = ArrangeView::NudgeUnit;
        auto item = [&](U u, const juce::String& extra = {}) {
            m.addItem(ArrangeView::nudgeName(u) + extra, true, arrange_.nudgeUnit() == u, [this, u] {
                arrange_.setNudgeUnit(u);
                nudgeButton_.setButtonText("Nudge: " + (u == U::Grid ? juce::String("Snap") : ArrangeView::nudgeName(u)) +
                                           juce::String(juce::CharPointer_UTF8(" \xe2\x96\xbe")));
            });
        };
        item(U::Grid, "  (follows Snap)");
        const auto& p = session_.project();
        item(U::Bar, "  (" + juce::String(p.timeSigNumerator) + "/" + juce::String(p.timeSigDenominator) + ")");
        item(U::Beat);
        for (auto u : {U::Eighth, U::Sixteenth, U::ThirtySecond, U::SixtyFourth, U::Tick}) item(u);
        m.addSeparator();
        for (auto u : {U::Ms10, U::Ms1}) item(u);
        item(U::Sample, "  (finest)");
        m.addSeparator();
        m.addSectionHeader("Left / Right arrow keys");
        m.addItem("Nudge the selected regions", true, arrange_.arrowsNudge(), [this] { arrange_.setArrowsNudge(true); });
        m.addItem("Select the next region (Option+arrows nudge)", true, !arrange_.arrowsNudge(), [this] { arrange_.setArrowsNudge(false); });
        m.addItem("Click the ruler: the arrows move the playhead (Shift: a bar)", false, false, [] {});
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(nudgeButton_));
    };
    addAndMakeVisible(nudgeButton_);
    // Tools: every editing tool and region function in one dropdown (also T in the tracks).
    toolsButton_.setTooltip("Tools and region functions: Pointer, Pencil, Scissors, Glue, Fade... plus split, join, "
                            "reverse, change tempo, bounce in place. T opens it at the mouse.");
    toolsButton_.onClick = [this] { arrange_.showToolMenu(&toolsButton_); };
    arrange_.onToolChanged = [this] {
        toolsButton_.setTooltip("Tools and region functions (now: " + juce::String(ArrangeView::toolName(arrange_.tool())) + " tool)");
    };
    addAndMakeVisible(toolsButton_);
    quickHelp_.setColour(juce::Label::backgroundColourId, theme_.surfaceRaised.withAlpha(0.97f));
    quickHelp_.setColour(juce::Label::outlineColourId, theme_.accent);
    quickHelp_.setColour(juce::Label::textColourId, theme_.text);
    quickHelp_.setJustificationType(juce::Justification::topLeft);
    quickHelp_.setInterceptsMouseClicks(false, false);
    quickHelp_.setBorderSize(juce::BorderSize<int>(8));
    addChildComponent(quickHelp_);
    tempoButton_.setTooltip("Tempo at the playhead. Drag up or down to change it (Shift: fine, 0.1 BPM); "
                            "double-click to type it; click for tempo changes.");
    // Drag the tempo: changes the tempo in effect at the playhead (the song's tempo, or the
    // tempo change it's under). One undo step per drag. The clock display's tempo does the same.
    auto dragStart = [this] {
        if (!session_.hasProject()) return;
        tempoDragStart_ = session_.project().tempoAt(session_.positionTick());
        session_.recordUndoStep();
    };
    auto drag = [this](double steps, bool fine) {
        if (!session_.hasProject()) return;
        setTempoAtPlayhead(std::round((tempoDragStart_ + steps * (fine ? 0.1 : 1.0)) * 10.0) / 10.0, false);
    };
    auto typeTempo = [this](juce::Component& over) {
        if (!session_.hasProject()) return;
        juce::Component::SafePointer<MainComponent> safe(this);
        InlineValueEditor::show(over, bpmText(session_.project().tempoAt(session_.positionTick())), [safe](const juce::String& t) {
            const double bpm = t.getDoubleValue();
            if (safe && bpm >= 20 && bpm <= 300) safe->setTempoAtPlayhead(bpm, true);
        });
    };
    tempoButton_.onDragStart = dragStart;
    tempoButton_.onDrag = drag;
    tempoButton_.onDoubleClick = [this, typeTempo] { typeTempo(tempoButton_); };
    counter_.onTempoDragStart = dragStart;
    counter_.onTempoDrag = drag;
    counter_.onTempoDoubleClick = [this, typeTempo] { typeTempo(tempoButton_); };
    tempoButton_.onClick = [this] {
        juce::PopupMenu m;
        addTempoItems(m);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(tempoButton_));
    };
    rateButton_.setTooltip("Sample rate");
    rateButton_.onClick = [this] {
        juce::PopupMenu m;
        addSampleRateItems(m);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(rateButton_));
    };
    addChildComponent(keyboard_);
    addChildComponent(playControls_);
    addChildComponent(controllerView_);
    playControls_.onViewChanged = [this](bool on) {
        controllerView_.setVisible(on && keyboard_.isVisible());
        resized();
        if (keyboard_.isVisible()) keyboard_.grabKeyboardFocus();
    };
    // Clicking a button must not steal keyboard focus, or musical typing stops after pressing R/Record.
    for (juce::TextButton* b : std::initializer_list<juce::TextButton*>{
             &startButton_, &playButton_, &recordButton_, &clickButton_, &countInButton_, &monitorButton_, &keysButton_,
                    &undoButton_, &redoButton_, &newButton_, &openButton_, &saveButton_, &audioButton_, &scanButton_,
                    &moreButton_, &prepareButton_, &compatSummary_, &quantizeButton_, &punchButton_, &timeSigButton_,
                    &tempoButton_, &rateButton_, &addTrackButton_, &loopButton_, &mixerButton_, &exportButton_, &stepsButton_,
                    &samplerButton_, &aiButton_, &liveButton_, &lowLatButton_})
        b->setMouseClickGrabsKeyboardFocus(false);
    // Musical typing: A W S E D F T G Y H U J K = one octave from middle C. Cmd shortcuts, Space
    // (play/stop) and Return (to start) still work while the keyboard has focus.
    keyboard_.setWantsKeyboardFocus(true);
    keyboard_.setKeyPressBaseOctave(5);
    keyboard_.setAvailableRange(24, 108);
    keyboard_.setLowestVisibleKey(48);
    keysButton_.setClickingTogglesState(true);
    keysButton_.onClick = [this] { showKeyboard(keysButton_.getToggleState()); };
    arrange_.onOpenAudioEditor = [this](const std::string& trackId, const std::string& clipId) {
        openAudioEditor(trackId, clipId);  // docked at the bottom, where the Piano Roll goes
    };
    arrange_.onMessage = [this](const juce::String& text) {
        note_ = text;
        noteUntil_ = juce::Time::getMillisecondCounter() + 4000;
        timerCallback();
    };
    for (auto* c : std::initializer_list<juce::Component*>{&status_, &arrange_, &compatTitle_, &target_,
                                                           &prepareButton_, &compatSummary_, &compat_})
        addAndMakeVisible(*c);

    recordButton_.setColour(juce::TextButton::buttonOnColourId, theme_.record);
    for (auto* b : {&clickButton_, &monitorButton_}) b->setClickingTogglesState(true);
    keyboard_.setColour(juce::MidiKeyboardComponent::keyDownOverlayColourId, theme_.primary);
    keyboard_.setColour(juce::MidiKeyboardComponent::mouseOverKeyOverlayColourId, theme_.primary.withAlpha(0.3f));

    playButton_.onClick = [this] { togglePlay(); };
    startButton_.setTooltip("Go to the start (Return)");
    startButton_.onClick = [this] {
        if (!session_.isRecording()) session_.seekToTick(0);
        arrange_.repaint();
    };
    // Mood light.
    mood_ = std::make_unique<MoodController>(session_);
    moodButton_.setTooltip("Mood light: colour and light that move with your music (the arrow next to it: beat or "
                           "steady, colours, behind the tracks or full screen)");
    moodButton_.setColour(juce::TextButton::buttonOnColourId, theme_.accent);
    moodButton_.onClick = [this] {
        mood_->settings.on = !mood_->settings.on;
        mood_->apply();
        updateMoodButton();
    };
    moodMenuButton_.setTooltip("Mood light options");
    moodMenuButton_.onClick = [this] { mood_->menu().showMenuAsync(juce::PopupMenu::Options().withTargetComponent(moodMenuButton_)); };
    mood_->onBackgroundFrame = [this](const std::optional<ynot::MoodFrame>& f) { arrange_.setMood(f); };
    arrange_.moodPainter = [this](juce::Graphics& g, juce::Rectangle<float> a, float s) { if (mood_) mood_->paint(g, a, s); };
    mood_->onSettingsChanged = [this] { updateMoodButton(); };
    mood_->onTogglePlay = [this] { togglePlay(); };
    mood_->onOpenStudio = [this] { if (session_.hasProject()) VisualizerStudio::show(session_, theme_); };
    for (auto* b : {&moodButton_, &moodMenuButton_}) {
        b->setMouseClickGrabsKeyboardFocus(false);
        addChildComponent(*b);
    }
    if (mood_->settings.on) mood_->apply();
    updateMoodButton();
    rewindButton_.setTooltip("Rewind one bar (,)");
    rewindButton_.onClick = [this] { handleTransport(TransportCommand::Rewind); };
    forwardButton_.setTooltip("Forward one bar (.)");
    forwardButton_.onClick = [this] { handleTransport(TransportCommand::FastForward); };
    stopButton_.setTooltip("Stop (press again to go back to the start)");
    stopButton_.onClick = [this] { handleTransport(TransportCommand::Stop); arrange_.repaint(); };
    masterVolume_.setSliderStyle(juce::Slider::LinearHorizontal);
    masterVolume_.setRange(-60.0, 6.0, 0.1);
    masterVolume_.setSkewFactorFromMidPoint(-12.0);
    masterVolume_.setDoubleClickReturnValue(true, 0.0);
    masterVolume_.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 70, 16);
    masterVolume_.textFromValueFunction = [](double v) { return v <= -59.95 ? juce::String("-inf dB") : juce::String(v, 1) + " dB"; };
    masterVolume_.setColour(juce::Slider::trackColourId, theme_.primary);
    masterVolume_.updateText();
    masterVolume_.setTooltip("Master volume (Stereo Out). Double-click for 0 dB.");
    masterVolume_.onDragStart = [this] { masterDragging_ = true; session_.beginMixChange(); };
    masterVolume_.onDragEnd = [this] { masterDragging_ = false; };
    masterVolume_.onValueChange = [this] {
        if (!session_.hasProject()) return;
        if (!masterDragging_) session_.beginMixChange();
        session_.setMasterGain(masterVolume_.getValue() <= -59.95 ? -96.0 : masterVolume_.getValue());
    };
    masterVolume_.setMouseClickGrabsKeyboardFocus(false);
    masterLabel_.setFont(juce::FontOptions(theme_.bodySize - 3.f, juce::Font::bold));
    masterLabel_.setColour(juce::Label::textColourId, theme_.textMuted);
    masterLabel_.setJustificationType(juce::Justification::centred);
    cpuLabel_.setFont(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), theme_.bodySize - 2.f, juce::Font::plain));
    cpuLabel_.setColour(juce::Label::textColourId, theme_.textMuted);
    cpuLabel_.setJustificationType(juce::Justification::centred);
    cpuLabel_.setTooltip("How busy the audio engine is. Near 100%: raise the buffer size (Audio) or freeze tracks.");
    for (juce::Component* c : std::initializer_list<juce::Component*>{&rewindButton_, &forwardButton_, &stopButton_,
                                                                      &masterVolume_, &masterLabel_, &cpuLabel_})
        addChildComponent(*c);
    for (auto* b : {&rewindButton_, &forwardButton_, &stopButton_}) b->setMouseClickGrabsKeyboardFocus(false);
    playButton_.setTooltip("Play / Stop (Space)");
    recordButton_.setTooltip("Record armed tracks");
    addAndMakeVisible(counter_);
    addAndMakeVisible(inspector_);
    arrange_.onFocusTrackChanged = [this](const std::string& id) {
        inspector_.refresh();
        session_.setSelectedTrack(id);  // its instrument plays from the MIDI keyboard
    };
#if JUCE_MAC
    juce::MenuBarModel::setMacMainMenu(this);
#elif !(JUCE_IOS || JUCE_ANDROID)
    addAndMakeVisible(menuBar_);
#endif
    recordButton_.onClick = [this] { toggleRecording(true); };  // while playing: punch in / out on the fly
    clickButton_.onClick = [this] { session_.setMetronome(clickButton_.getToggleState()); };
    countInButton_.setTooltip("Count-in before recording: how many bars of click (Off, 1, 2, 3 or 4)");
    countInButton_.onClick = [this] {
        juce::PopupMenu m;
        addCountInItems(m);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(countInButton_));
    };
    monitorButton_.onClick = [this] { session_.setMonitoring(monitorButton_.getToggleState()); };
    undoButton_.onClick = [this] { session_.undo(); };
    redoButton_.onClick = [this] { session_.redo(); };
    newButton_.onClick = [this] { newDemo(); };
    openButton_.onClick = [this] { openProject(); };
    saveButton_.onClick = [this] { session_.save(); };
    audioButton_.onClick = [this] { showAudioSettings(); };
    scanButton_.setButtonText("Plugins");
    scanButton_.onClick = [this] {
        juce::PopupMenu m;
        addPluginItems(m);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(scanButton_));
    };
    moreButton_.onClick = [this] { showMoreMenu(); };
    prepareButton_.onClick = [this] { prepareForMobile(); };
    compatSummary_.onClick = [this] { showCompatibilityDialog(); };

    compatTitle_.setText("Open this project on", juce::dontSendNotification);
    for (int i = 0; i < 4; ++i) target_.addItem(kTargetNames[i], i + 1);
    target_.setSelectedId(3, juce::dontSendNotification);  // iPhone/iPad: the most common handoff
    target_.onChange = [this] { refreshCompatibility(); };
    compat_.setMultiLine(true);
    compat_.setReadOnly(true);
    compat_.setScrollbarsShown(true);

    // Drag & drop and the track menu route imports through the same path as the file chooser.
    arrange_.onImportFiles = [this](const juce::Array<juce::File>& files, const std::string& trackId, int64_t tick) {
        importFiles(files, trackId, tick);
    };
    arrange_.onImportRequest = [this](const std::string& trackId) { importAudio(trackId); };
    arrange_.onOpenLoopBrowser = [this] { LoopBrowser::show(session_, theme_); };
    arrange_.onNewTrack = [this](ynot::TrackKind kind) {
        std::string id;
        session_.edit([&](ynot::Project& p) { id = ynot::addTrack(p, kind); });
        arrange_.focusTrack(id);
    };
    arrange_.addWindowViewItems = [this](juce::PopupMenu& v) {
        v.addItem("Inspector (I)", true, inspectorVisible_, [this] { inspectorVisible_ = !inspectorVisible_; resized(); });
        v.addItem("Mixer (X)", true, mixer_.isVisible(), [this] { toggleMixer(); });
        v.addItem("Step sequencer (B)", true, steps_.isVisible(), [this] { toggleSteps(); });
        v.addItem("Piano Roll (P)", true, pianoRoll_.isVisible(), [this] { togglePianoRoll(); });
        v.addItem("Keyboard (Cmd+K)", true, keyboard_.isVisible(), [this] { showKeyboard(!keyboard_.isVisible()); });
        v.addItem("Controller view", keyboard_.isVisible(), playControls_.controllerView(),
                  [this] { playControls_.setControllerView(!playControls_.controllerView()); });
        if (mood_) {
            v.addItem("Mood light", true, mood_->settings.on, [this] {
                mood_->settings.on = !mood_->settings.on;
                mood_->apply();
            });
        }
    };
    session_.onChange = [this] { refresh(); };
    // Crash recovery: a song with unsaved changes from a session that didn't end normally.
    session_.onAutosaveFound = [this] { offerRecovery(); };
    // Songs in a shared/synced folder: someone else saved a new version.
    session_.onChangedOnDisk = [this](bool localChanges) {
        if (!localChanges) {
            refresh();
            return;
        }
        juce::AlertWindow::showYesNoCancelBox(
            juce::MessageBoxIconType::QuestionIcon, "This song changed on another device",
            "Someone saved a new version of \"" + juce::String(session_.project().name) +
                "\" (through your shared folder), and you have unsaved changes too.",
            "Keep both", "Use theirs", "Keep mine", nullptr, juce::ModalCallbackFunction::create([this](int r) {
                if (r == 1) {
                    const auto err = session_.saveMineAsCopy();
                    if (err.isNotEmpty())
                        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Keep both", err);
                } else if (r == 2) {
                    session_.reloadFromDisk();
                } else {
                    session_.keepMineOverDisk();
                }
                refresh();
            }));
    };
    if (session_.hasRecoverableAutosave()) offerRecovery();
    // First launch on this computer: the getting-started guide, once.
    if (!juce::JUCEApplicationBase::getCommandLineParameters().contains("--screenshot"))
        juce::MessageManager::callAsync([safe = juce::Component::SafePointer<MainComponent>(this)] {
            if (!safe) return;
            HelpPanel::onFirstRun = [safe] { if (safe) safe->showTutorial(); };
            HelpPanel::showWelcomeIfFirstRun(safe->theme_);
        });
    // Controller transport buttons (MMC from an Akai MPK and similar, or learned CC buttons).
    session_.onTransportCommand = [this](TransportCommand c) { handleTransport(c); };
    setSize(1280, 800);
    refresh();
    startTimerHz(10);
}

MainComponent::~MainComponent() {
    LoopBrowser::closeWindow();
    arrange_.moodPainter = nullptr;
    if (mood_) mood_->onBackgroundFrame = nullptr, mood_->onSettingsChanged = nullptr, mood_->onTogglePlay = nullptr;
    mood_.reset();  // its timer and full-screen view go before the tracks it paints into
#if JUCE_MAC
    juce::MenuBarModel::setMacMainMenu(nullptr);
#endif
    session_.onChange = nullptr;
    if (collab_) {
        collab_->onStatusChanged = nullptr;
        collab_.reset();  // leaves a live session cleanly while everything still exists
    }
    setLookAndFeel(nullptr);
}

void MainComponent::paint(juce::Graphics& g) { g.fillAll(theme_.background); }

// Desktop and tablet layout, like a studio DAW: transport bar with a big position counter,
// a tool row, the inspector on the left, tracks in the middle, editors docked underneath.
void MainComponent::layoutDesktop() {
    auto r = getLocalBounds();
#if !(JUCE_MAC || JUCE_IOS || JUCE_ANDROID)
    menuBar_.setBounds(r.removeFromTop(24));
#endif
    r = r.reduced(12, 8);
    auto place = [](juce::Rectangle<int>& row, juce::Component& c, int w, bool fromRight = false) {
        c.setVisible(true);
        c.setBounds(fromRight ? row.removeFromRight(w) : row.removeFromLeft(w));
        if (fromRight) row.removeFromRight(6);
        else row.removeFromLeft(6);
    };
    for (juce::Component* c : std::initializer_list<juce::Component*>{&moreButton_, &newButton_, &openButton_})
        c->setVisible(false);

    // Row 1: transport, counter, recording modes; save state and device check on the right.
    // The control bar: transport (To Start, Rewind, Forward, Stop, Play, Record), the clock,
    // the modes (Loop, Click, Count-in, Punch, Monitor, Low Latency), master volume and CPU.
    auto row1 = r.removeFromTop(52);
    const bool roomy = row1.getWidth() >= 1380;
    place(row1, startButton_, 48);
    for (auto* b : {&rewindButton_, &forwardButton_}) {
        b->setVisible(roomy);
        if (roomy) place(row1, *b, 48);
    }
    place(row1, stopButton_, 52);
    place(row1, playButton_, 62);
    place(row1, recordButton_, 62);
    row1.removeFromLeft(4);
    place(row1, counter_, roomy ? 250 : 220);
    row1.removeFromLeft(4);
    for (auto* b : {&loopButton_, &clickButton_, &countInButton_, &punchButton_, &monitorButton_}) place(row1, *b, roomy ? 68 : 64);
    place(row1, lowLatButton_, roomy ? 96 : 92);
    place(row1, saveButton_, 76, true);
    place(row1, helpButton_, 40, true);
    // Compatibility issues are a warning: they keep their place; master volume and CPU fill
    // the rest when there's room (CPU goes first).
    const bool issues = !compatPanelVisible_ && !compatSummary_.getButtonText().startsWith("Compatible") &&
                        !compatSummary_.getButtonText().startsWith("No project");
    compatSummary_.setVisible(false);
    if (!compatPanelVisible_ && (issues || row1.getWidth() > 400) && row1.getWidth() > 110)
        place(row1, compatSummary_, issues && row1.getWidth() < 400 ? 110 : std::min(220, row1.getWidth() - 200), true);
    const bool showCpu = row1.getWidth() >= 200, showMaster = row1.getWidth() >= 120;
    masterVolume_.setVisible(showMaster);
    masterLabel_.setVisible(showMaster);
    cpuLabel_.setVisible(showCpu);
    if (showCpu) {
        cpuLabel_.setBounds(row1.removeFromRight(56));
        row1.removeFromRight(4);
    }
    if (showMaster) {
        auto vol = row1.removeFromRight(std::min(150, row1.getWidth()));
        masterLabel_.setBounds(vol.removeFromTop(12));
        masterVolume_.setBounds(vol);
    }

    // Row 2: song settings and editing on the left, windows and panels on the right.
    r.removeFromTop(6);
    auto row2 = r.removeFromTop(30);
    place(row2, addTrackButton_, 90);
    place(row2, tempoButton_, 96);
    place(row2, toolsButton_, 104);
    place(row2, snapButton_, 110);
    place(row2, nudgeButton_, 116);
    place(row2, timeSigButton_, 60);
    place(row2, rateButton_, 82);
    place(row2, quantizeButton_, 112);
    place(row2, undoButton_, 64);
    place(row2, redoButton_, 64);
    place(row2, keysButton_, 64, true);
    place(row2, moodMenuButton_, 26, true);
    row2.setRight(row2.getRight() + 5);  // the arrow sits right against the Mood button
    place(row2, moodButton_, 62, true);
    place(row2, liveButton_, 110, true);
    place(row2, aiButton_, 50, true);
    place(row2, samplerButton_, 80, true);
    place(row2, stepsButton_, 70, true);
    place(row2, mixerButton_, 70, true);
    place(row2, exportButton_, 80, true);
    if (canScanPlugins()) place(row2, scanButton_, 80, true);
    else scanButton_.setVisible(false);
    place(row2, audioButton_, 80, true);
    status_.setBounds(row2.reduced(4, 0));
    r.removeFromTop(8);

    // Device compatibility (Stage 17): side panel when shown, else the summary chip above.
    for (auto* c : std::initializer_list<juce::Component*>{&compatTitle_, &target_, &prepareButton_, &compat_})
        c->setVisible(compatPanelVisible_);
    if (compatPanelVisible_) {
        auto side = r.removeFromRight(std::min(340, r.getWidth() / 4 + 40));
        r.removeFromRight(10);
        compatTitle_.setBounds(side.removeFromTop(24));
        target_.setBounds(side.removeFromTop(32));
        side.removeFromTop(6);
        prepareButton_.setBounds(side.removeFromTop(32));
        side.removeFromTop(6);
        compat_.setBounds(side);
    }
    inspector_.setVisible(inspectorVisible_ && r.getWidth() >= 900);
    if (inspector_.isVisible()) {
        inspector_.setBounds(r.removeFromLeft(240));
        r.removeFromLeft(8);
    }
    if (keyboard_.isVisible()) {
        keyboard_.setKeyWidth(22.f);
        layoutKeys(r.removeFromBottom(playControls_.controllerView() ? 230 : 90));
        r.removeFromBottom(8);
    }
    juce::Component* panel = mixer_.isVisible()       ? static_cast<juce::Component*>(&mixer_)
                             : steps_.isVisible()     ? static_cast<juce::Component*>(&steps_)
                             : sampler_.isVisible()   ? static_cast<juce::Component*>(&sampler_)
                             : pianoRoll_.isVisible() ? static_cast<juce::Component*>(&pianoRoll_)
                             : audioEditorShown()     ? audioEditor_.get()
                                                      : nullptr;
    if (panel) {
        const int want = panel == &steps_ ? 60 + 26 * 11 + 60 : panel == &sampler_ ? 330 : panel == &pianoRoll_ || panel == audioEditor_.get() ? 420 : 340;
        panel->setBounds(r.removeFromBottom(std::min(want, r.getHeight() / 2)));
        r.removeFromBottom(8);
    }
    arrange_.setVisible(true);
    arrange_.setBounds(r);
    arrange_.setLayout(layout_);
}

void MainComponent::resized() {
    // Quick Help floats at the bottom right, over whatever is there.
    quickHelp_.setBounds(getLocalBounds().removeFromBottom(140).removeFromRight(420).reduced(12));
    quickHelp_.toFront(false);
    layout_ = ynot::decideLayout({layoutPlatformOverride.value_or(ynot::currentPlatform()),
                                  static_cast<double>(getWidth()), static_cast<double>(getHeight()),
                                  hasPrecisePointer(), hasPrecisePointer()});
    const int target = static_cast<int>(std::max(layout_.minTouchTargetDp, 32.0));
    if (!compact()) {
        layoutDesktop();
        return;
    }
    counter_.setVisible(false);
    inspector_.setVisible(false);
    startButton_.setVisible(false);
    for (juce::Component* c : std::initializer_list<juce::Component*>{&rewindButton_, &forwardButton_, &stopButton_, &masterVolume_, &masterLabel_, &cpuLabel_,
                                                                      &moodButton_, &moodMenuButton_})
        c->setVisible(false);
    target_.setVisible(true);
    auto r = getLocalBounds().reduced(12);
#if !(JUCE_MAC || JUCE_IOS || JUCE_ANDROID)
    // Narrow desktop windows: the menu bar stays, above the phone-style toolbar.
    menuBar_.setBounds(getLocalBounds().removeFromTop(24));
    r.removeFromTop(24);
#endif

    // Toolbar. Phones keep transport + editing and move file/device actions into "More".
    // Phones: Count-in and Monitor live in "More" as tick items to keep the toolbar to two rows.
    std::vector<juce::TextButton*> toolbar{&playButton_, &recordButton_, &clickButton_};
    countInButton_.setVisible(!compact());
    monitorButton_.setVisible(!compact());
    for (auto* b : {&quantizeButton_, &punchButton_, &timeSigButton_, static_cast<juce::TextButton*>(&tempoButton_), &rateButton_, &addTrackButton_})
        b->setVisible(!compact());
    toolbar.push_back(&loopButton_);  // phones too: looping is part of playing
    toolbar.push_back(&mixerButton_);
    toolbar.push_back(&stepsButton_);
    toolbar.push_back(&samplerButton_);
    toolbar.push_back(&aiButton_);
    toolbar.push_back(&liveButton_);
    if (!compact()) {
        for (auto* b : {&countInButton_, &monitorButton_, &punchButton_, &quantizeButton_, &timeSigButton_,
                        static_cast<juce::TextButton*>(&tempoButton_), &rateButton_, &addTrackButton_})
            toolbar.push_back(b);
    }
    for (auto* b : {&keysButton_, &undoButton_, &redoButton_}) toolbar.push_back(b);
    for (auto* b : {&newButton_, &openButton_, &saveButton_, &exportButton_, &audioButton_, &scanButton_}) {
        const bool show = !compact() && (b != &scanButton_ || canScanPlugins());
        b->setVisible(show);
        if (show) toolbar.push_back(b);
    }
    moreButton_.setVisible(compact());
    if (compact()) toolbar.push_back(&moreButton_);

    const int buttonWidth = compact() ? std::max(target * 2 - 8, 80) : 96;
    auto bar = r.removeFromTop(target);
    for (auto* b : toolbar) {
        if (bar.getWidth() < buttonWidth) {
            r.removeFromTop(6);
            bar = r.removeFromTop(target);
        }
        b->setBounds(bar.removeFromLeft(buttonWidth));
        bar.removeFromLeft(6);
    }
    if (bar.getWidth() < 160) {  // status gets its own row if there's no room beside the buttons
        r.removeFromTop(4);
        bar = r.removeFromTop(24);
    }
    status_.setBounds(bar);
    r.removeFromTop(10);

    if (layout_.showPerTrackInspector) {
        auto side = r.removeFromRight(std::min(380, r.getWidth() / 4 + 60));
        r.removeFromRight(12);
        compatTitle_.setBounds(side.removeFromTop(24));
        target_.setBounds(side.removeFromTop(target));
        side.removeFromTop(6);
        prepareButton_.setBounds(side.removeFromTop(target));
        side.removeFromTop(6);
        compat_.setBounds(side);
        compatSummary_.setVisible(false);
        for (auto* c : std::initializer_list<juce::Component*>{&compatTitle_, &prepareButton_, &compat_}) c->setVisible(true);
    } else {
        // Phones / narrow windows: one compact row; the full report opens on demand.
        auto row = r.removeFromBottom(target);
        r.removeFromBottom(8);
        target_.setBounds(row.removeFromLeft(row.getWidth() / 2));
        row.removeFromLeft(6);
        compatSummary_.setBounds(row);
        compatSummary_.setVisible(true);
        for (auto* c : std::initializer_list<juce::Component*>{&compatTitle_, &prepareButton_, &compat_}) c->setVisible(false);
    }
    if (keyboard_.isVisible()) {
        // Bigger keys for fingers than for a mouse.
        const bool touch = layout_.minTouchTargetDp >= 44;
        keyboard_.setKeyWidth(touch ? 40.f : 22.f);
        layoutKeys(r.removeFromBottom(playControls_.controllerView() ? 230 : touch ? 140 : 90));
        r.removeFromBottom(8);
    }
    // Bottom panel (mixer or step sequencer): docks under the arrangement when there's room,
    // otherwise (phones) takes over the view.
    juce::Component* panel = mixer_.isVisible()       ? static_cast<juce::Component*>(&mixer_)
                             : steps_.isVisible()     ? static_cast<juce::Component*>(&steps_)
                             : sampler_.isVisible()   ? static_cast<juce::Component*>(&sampler_)
                             : pianoRoll_.isVisible() ? static_cast<juce::Component*>(&pianoRoll_)
                             : audioEditorShown()     ? audioEditor_.get()
                                                      : nullptr;
    if (panel) {
        if (r.getHeight() >= 620 && !compact()) {
            const int want = panel == &steps_ ? 60 + 26 * 11 + 60 : panel == &sampler_ ? 330 : panel == &pianoRoll_ || panel == audioEditor_.get() ? 420 : 340;
            panel->setBounds(r.removeFromBottom(std::min(want, r.getHeight() / 2)));
            r.removeFromBottom(8);
        } else {
            panel->setBounds(r);
            r = r.withHeight(0);
        }
    }
    arrange_.setVisible(r.getHeight() > 0);
    arrange_.setBounds(r);
    arrange_.setLayout(layout_);
}

namespace {
bool isMusicalTypingKey(const juce::KeyPress& key) {
    if (key.getModifiers().isCommandDown() || key.getModifiers().isCtrlDown()) return false;
    const auto c = juce::CharacterFunctions::toLowerCase(key.getTextCharacter());
    return c != 0 && juce::String("awsedftgyhujkolp;").containsChar(c);
}
}  // namespace

bool MainComponent::keyStateChanged(bool isKeyDown) {
    // Note on/off from the computer keyboard, whichever part of the window has focus.
    if (keyboard_.isVisible() && !keyboard_.hasKeyboardFocus(false)) return keyboard_.keyStateChanged(isKeyDown);
    return false;
}

void MainComponent::layoutKeys(juce::Rectangle<int> area) {
    playControls_.setBounds(area.removeFromLeft(std::min(190, area.getWidth() / 3)));
    area.removeFromLeft(6);
    if (playControls_.controllerView()) {
        controllerView_.setBounds(area);
        keyboard_.setBounds(area.removeFromBottom(1).withWidth(1));  // tiny: it keeps musical typing
    } else {
        keyboard_.setBounds(area);
    }
}

bool MainComponent::keyPressed(const juce::KeyPress& key) {
    if (keyboard_.isVisible() && !key.getModifiers().isAnyModifierKeyDown()) {  // musical typing: Z / X octave
        const auto ch = key.getTextCharacter();
        if (ch == 'z' || ch == 'Z') return playControls_.octave(-1), true;
        if (ch == 'x' || ch == 'X') return playControls_.octave(1), true;
    }
    if (keyboard_.isVisible() && isMusicalTypingKey(key)) return true;  // handled as a note
    const auto cmd = juce::ModifierKeys::commandModifier;
    if (key == juce::KeyPress('z', cmd, 0)) return session_.undo(), true;
    if (key == juce::KeyPress('z', cmd | juce::ModifierKeys::shiftModifier, 0) ||
        key == juce::KeyPress('y', cmd, 0))
        return session_.redo(), true;
    if (key == juce::KeyPress('s', cmd, 0)) return session_.save(), true;
    if (key == juce::KeyPress('e', cmd, 0)) return ExportPanel::show(session_, theme_), true;
    if (key == juce::KeyPress('s', cmd | juce::ModifierKeys::shiftModifier, 0)) return saveAs(), true;
    if (key == juce::KeyPress('n', cmd, 0)) return newSongDialog(), true;
    if (key == juce::KeyPress('n', cmd | juce::ModifierKeys::altModifier, 0)) return newTracksDialog(), true;
    if (key == juce::KeyPress('o', cmd, 0)) return openProject(), true;
    if (key == juce::KeyPress('i', cmd, 0)) return importAudio({}), true;
    // Markers (like a pro DAW): Option+' adds one at the playhead; Option+. / Option+, go to the next / previous.
    if (session_.hasProject() && key.getModifiers().isAltDown() && !key.getModifiers().isCommandDown()) {
        const int kc = key.getKeyCode();
        if (kc == '\'' ) return arrange_.addMarkerAtPlayhead(), true;
        if (kc == '.') return arrange_.gotoMarker(1), true;
        if (kc == ',') return arrange_.gotoMarker(-1), true;
    }
    if (key.getTextCharacter() == '?') return helpButton_.triggerClick(), true;  // Quick Help
    // Logic-style key commands.
    {  // Bounce in Place: Ctrl+Cmd+B on a Mac, Ctrl+Alt+B elsewhere
        const auto m = key.getModifiers();
#if JUCE_MAC
        const bool bip = m.isCtrlDown() && m.isCommandDown();
#else
        const bool bip = m.isCtrlDown() && m.isAltDown();
#endif
        if (bip && (key.getKeyCode() == 'B' || key.getKeyCode() == 'b')) return arrange_.bounceInPlace(), true;
    }
    if (key == juce::KeyPress('b', cmd, 0)) return ExportPanel::show(session_, theme_), true;  // bounce
    if (key == juce::KeyPress('k', cmd, 0)) {  // musical typing
        showKeyboard(!keyboard_.isVisible());
        return true;
    }
    const auto alt = juce::ModifierKeys::altModifier;
    if (session_.hasProject() && (key == juce::KeyPress('a', cmd | alt, 0) || key == juce::KeyPress('s', cmd | alt, 0))) {
        const auto kind = key.getKeyCode() == 'A' || key.getKeyCode() == 'a' ? ynot::TrackKind::Audio : ynot::TrackKind::Instrument;
        std::string id;
        session_.edit([&](ynot::Project& p) { id = ynot::addTrack(p, kind); });
        arrange_.focusTrack(id);
        return true;
    }
    if (!key.getModifiers().isCommandDown() && !key.getModifiers().isCtrlDown() && !key.getModifiers().isAltDown()) {
        const auto ch = key.getTextCharacter();
        if ((ch == 'o' || ch == 'O') && session_.hasProject()) return LoopBrowser::show(session_, theme_, true), true;
        if (ch == 'r' || ch == '*') return session_.hasProject() ? (toggleRecording(true), true) : false;  // punch in/out on the fly
        if (ch == 'c' || ch == 'C' || ch == '/') {
            session_.setLoopEnabled(!session_.loopEnabled());
            refresh();
            return true;
        }
        if (ch == 'k' || ch == 'K') {
            session_.setMetronome(!session_.metronome());
            clickButton_.setToggleState(session_.metronome(), juce::dontSendNotification);
            return true;
        }
        if (ch == ',') return handleTransport(TransportCommand::Rewind), true;
        if (ch == '.') return handleTransport(TransportCommand::FastForward), true;
        if (ch == 'e') {  // the editor for the selected region: Piano Roll (MIDI) or Audio File Editor
            if (audioEditorShown()) return closeAudioEditor(), resized(), true;  // E again closes it
            if (arrange_.hasSelection() && !arrange_.selectedIsMidi())
                return openAudioEditor(arrange_.selectedTrackId(), arrange_.selectedClipId()), true;
            return togglePianoRoll(), true;
        }
        if (ch == 'd') {  // Event List for the selected MIDI region
            if (arrange_.hasSelection() && arrange_.selectedIsMidi())
                ProjectEditors::showEventList(session_, theme_, arrange_.selectedTrackId(), arrange_.selectedClipId());
            return true;
        }
        if (ch == 'f') return openProjectAudio(), true;
    }
    if (!keyboard_.isVisible() && !key.getModifiers().isAnyModifierKeyDown() &&
        (key.getTextCharacter() == 'i' || key.getTextCharacter() == 'I')) {
        inspectorVisible_ = !inspectorVisible_;
        resized();
        return true;
    }
    if (!key.getModifiers().isAnyModifierKeyDown() && (key.getTextCharacter() == 'x' || key.getTextCharacter() == 'X'))
        return toggleMixer(), true;
    if (!key.getModifiers().isAnyModifierKeyDown() && (key.getTextCharacter() == 'b' || key.getTextCharacter() == 'B'))
        return toggleSteps(), true;
    if (!key.getModifiers().isAnyModifierKeyDown() && key.getTextCharacter() == 'p') return togglePianoRoll(), true;
    if (!key.getModifiers().isAnyModifierKeyDown() && key.getTextCharacter() == 'n') {  // Score
        if (!pianoRoll_.isVisible() || !pianoRoll_.scoreMode()) {
            if (!pianoRoll_.isVisible()) togglePianoRoll();
            pianoRoll_.setScoreMode(true);
        } else {
            pianoRoll_.setScoreMode(false);
            togglePianoRoll();
        }
        return true;
    }
    if (key.getModifiers().isShiftDown() && !key.getModifiers().isCommandDown() && key.getTextCharacter() == 'P')
        return toggleSampler(), true;
    if (!key.getModifiers().isAnyModifierKeyDown() && (key.getTextCharacter() == 'l' || key.getTextCharacter() == 'L')) {
        session_.setLoopEnabled(!session_.loopEnabled());
        refresh();
        return true;
    }
    if (key == juce::KeyPress::spaceKey) return togglePlay(), true;
    // Return/Enter or Home: back to the start (keeps playing if the transport is running).
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::homeKey) {
        if (!session_.isRecording()) session_.seekToTick(0);
        arrange_.repaint();
        return true;
    }
    return arrange_.keyPressed(key);
}

namespace {
// Plain-language names for short labels, for Quick Help when a control has no tooltip.
juce::String quickHelpFallback(const juce::String& text) {
    if (text == "M") return "Mute: silence this track (or channel).";
    if (text == "S") return "Solo: hear only this track (and other soloed ones).";
    if (text == "R") return "Record arm: this track records (audio) or plays live (instruments) when you press Record.";
    if (text == "L") return "Low Latency for this track while you play or record it.";
    if (text == "+") return "Add an effect (plugin selector).";
    if (text.startsWith("In ")) return "The audio input this track records from.";
    if (text == "Freeze" || text == "Unfreeze") return "Freeze: render the track to audio to save CPU (Unfreeze to edit it again).";
    return {};
}
}  // namespace

void MainComponent::updateQuickHelp() {
    if (!quickHelp_.isVisible()) return;
    auto* c = juce::Desktop::getInstance().getMainMouseSource().getComponentUnderMouse();
    if (c == lastHelpTarget_ || c == &quickHelp_) return;
    lastHelpTarget_ = c;
    juce::String title, text;
    for (auto* p = c; p != nullptr && text.isEmpty(); p = p->getParentComponent()) {
        if (auto* tc = dynamic_cast<juce::TooltipClient*>(p)) text = tc->getTooltip();
        if (auto* b = dynamic_cast<juce::Button*>(p)) {
            if (title.isEmpty()) title = b->getButtonText();
            if (text.isEmpty()) text = quickHelpFallback(b->getButtonText());
        }
        if (title.isEmpty() && p->getName().isNotEmpty()) title = p->getName();
    }
    if (text.isEmpty())
        text = "Point at a button, slider or region to see what it does. Right-click most things for more options; "
               "Help > Keyboard Shortcuts lists every key.";
    quickHelp_.setText((title.isNotEmpty() ? title + "\n" : juce::String()) + text, juce::dontSendNotification);
}

void MainComponent::timerCallback() {
    updateQuickHelp();
    // Every 5 s: remember each plugin's state, so a plugin that has to restart keeps its sound.
    if (++stateTicks_ % 50 == 0) host_.snapshotStates();
    if (cpuLabel_.isVisible()) {
        const double cpu = session_.device().manager().getCpuUsage() * 100.0;
        cpuLabel_.setText("CPU\n" + juce::String(juce::roundToInt(cpu)) + "%", juce::dontSendNotification);
        cpuLabel_.setColour(juce::Label::textColourId, cpu > 80 ? theme_.record : cpu > 60 ? theme_.accent : theme_.textMuted);
    }
    if (session_.hasProject() && !masterDragging_ && !masterVolume_.isMouseButtonDown())
        masterVolume_.setValue(std::max(-60.0, session_.project().masterGainDb), juce::dontSendNotification);
    // Save state: the Save button lights up when there are unsaved changes.
    if (session_.hasProject()) {
        const bool modified = session_.isModified();
        saveButton_.setButtonText(modified ? "Save" : "Saved");
        saveButton_.setToggleState(modified, juce::dontSendNotification);
        if (auto* w = findParentComponentOfClass<juce::DocumentWindow>()) {
            const auto title = juce::String(session_.project().name) + (modified ? " (edited)" : "") + " - Ynot";
            if (w->getName() != title) w->setName(title);
        }
    }
    // A sandboxed plugin crashed: tell the user (once) — playback carries on without it.
    for (const auto& report : host_.takeCrashReports())
        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Plugin problem",
                                               report + "\n\nUse Plugins > Restart crashed plugins to try again.");
    if (!session_.hasProject()) return;
    auto* dev = session_.device().manager().getCurrentAudioDevice();
    juce::String s;
    s << juce::String(session_.project().name) << "   ";
    s << juce::String(session_.positionSeconds(), 1) << " s   ";
    if (session_.isRecording()) s << "REC " << juce::String(session_.recordingSeconds(), 1) << " s   ";
    if (session_.monitoring() && dev) s << "monitor " << juce::String(session_.monitoringLatencyMs(), 1) << " ms   ";
    s << (dev ? dev->getTypeName() + ": " + dev->getName() : juce::String("no audio device"));
    juce::String armedInstrument;
    for (auto& t : session_.project().tracks)
        if (t.armed && t.kind == ynot::TrackKind::Instrument && armedInstrument.isEmpty()) armedInstrument = t.name;
    if (keyboard_.isVisible() && armedInstrument.isEmpty()) s << "   Arm an instrument track (its R button) to play";
    else if (armedInstrument.isNotEmpty() && !session_.isRecording())
        s << "   " << armedInstrument << " armed: playing live. Press Record to capture.";
    if (keyboard_.isVisible() && armedInstrument.isNotEmpty())
        s << (keyboard_.hasKeyboardFocus(false) ? "   Type A-K to play notes"
                                                : "   Click the piano to play notes with A-K");
    if (session_.isStretching()) s << "   Stretching clip...";
    const auto virtualOut = session_.device().virtualDeviceWarning();
    if (!virtualOut.empty()) {
        // The most common "I hear nothing": the Mac's default output is a loopback driver.
        status_.setColour(juce::Label::textColourId, theme_.accent);
        s = "Output is \"" + juce::String(virtualOut) + "\", a virtual device, so you may hear nothing. "
            "Click Audio and choose your speakers or headphones.   " + s;
    } else {
        status_.setColour(juce::Label::textColourId, theme_.text);
    }
    // New Suno downloads (checked every few seconds once the Suno folder is set up).
    if (++sunoTick_ % 40 == 0) {  // every 4 s (timer runs at 10 Hz)
        const auto suno = SunoSettings::load();
        if (suno.folder.isDirectory()) {
            unzipNewArchives(suno.folder);
            sunoWatcher_.setFolder(suno.folder.getFullPathName().toStdString());
            const auto ready = sunoWatcher_.poll(sunoKnownFiles());
            if (!ready.empty()) {
                note_ = ready.size() == 1 ? "New in your Suno folder: " + juce::String(ready[0].name) + " (File > Suno Folder)"
                                          : juce::String(static_cast<int>(ready.size())) + " new files in your Suno folder (File > Suno Folder)";
                noteUntil_ = juce::Time::getMillisecondCounter() + 8000;
            }
        }
    }
    if (note_.isNotEmpty() && juce::Time::getMillisecondCounter() < noteUntil_) s = note_ + "   " + s;
    status_.setText(s, juce::dontSendNotification);
    playButton_.setButtonText(session_.isPlaying() ? "Stop" : "Play");
}

void MainComponent::refresh() {
    playButton_.setButtonText(session_.isPlaying() ? "Stop" : "Play");
    playButton_.setToggleState(session_.isPlaying(), juce::dontSendNotification);
    inspector_.refresh();
    menuItemsChanged();
    recordButton_.setToggleState(session_.isRecording(), juce::dontSendNotification);
    recordButton_.setButtonText(session_.isRecording() ? "Stop Rec" : "Record");
    undoButton_.setEnabled(session_.canUndo() && !session_.isRecording());
    punchButton_.setToggleState(session_.punchEnabled(), juce::dontSendNotification);
    loopButton_.setToggleState(session_.loopEnabled(), juce::dontSendNotification);
    updateCountInButton();
    mixerButton_.setToggleState(mixer_.isVisible(), juce::dontSendNotification);
    stepsButton_.setToggleState(steps_.isVisible(), juce::dontSendNotification);
    samplerButton_.setToggleState(sampler_.isVisible(), juce::dontSendNotification);
    lowLatButton_.setToggleState(session_.lowLatency(), juce::dontSendNotification);
    {
        juce::String tip = "Low Latency Mode: the smallest buffer your interface offers, and effects that add delay "
                           "are skipped while you play and record (exports are unaffected).\nRound trip now: " +
                           juce::String(session_.monitoringLatencyMs(), 1) + " ms (buffer " +
                           juce::String(session_.bufferSize()) + ")";
        if (session_.lowLatency() && session_.lowLatencyBypassed() > 0)
            tip << "\nSkipping " << session_.lowLatencyBypassed() << " effect(s) that add delay.";
        lowLatButton_.setTooltip(tip);
    }
    if (collab_) {
        liveButton_.setToggleState(collab_->active(), juce::dontSendNotification);
        liveButton_.setButtonText(collab_->active() ? "Live (" + juce::String(collab_->participants().size()) + ")"
                                                    : juce::String("Collaborate"));
        liveButton_.setTooltip(collab_->active() ? collab_->statusText()
                                                 : juce::String("Work on this song live with other people, here or anywhere"));
    }
    mixer_.refresh();
    if (steps_.isVisible()) steps_.refresh();
    if (sampler_.isVisible()) sampler_.refresh();
    if (pianoRoll_.isVisible()) pianoRoll_.refresh();
    if (session_.hasProject())
        timeSigButton_.setButtonText(juce::String(session_.project().timeSigNumerator) + "/" +
                                     juce::String(session_.project().timeSigDenominator));
    rateButton_.setButtonText(JuceAudioDevice::rateLabel(session_.sampleRate()));
    if (session_.hasProject())
        tempoButton_.setButtonText(bpmText(session_.project().tempoAt(session_.positionTick())) + " BPM");
    rateButton_.setEnabled(!session_.isRecording());
    {
        const auto* preset = ynot::findQuantizePreset(session_.recordQuantizeId());
        quantizeButton_.setButtonText(preset ? "Q: " + juce::String(ynot::gridName(preset->settings.gridTicks)) +
                                                   (preset->settings.swingPercent > 50.0
                                                        ? " " + juce::String(static_cast<int>(preset->settings.swingPercent)) + "%"
                                                        : juce::String())
                                             : juce::String("Quantize"));
    }
    redoButton_.setEnabled(session_.canRedo() && !session_.isRecording());
    arrange_.refresh();
    refreshCompatibility();
}

ynot::Platform MainComponent::selectedTarget() const {
    int idx = std::clamp(target_.getSelectedId() - 1, 0, 3);
    return kTargets[idx];
}

void MainComponent::refreshCompatibility() {
    if (!session_.hasProject()) {
        compatText_ = "Create or open a project to check it against other devices.";
        compat_.setText(compatText_);
        compatSummary_.setButtonText("No project");
        return;
    }
    juce::String out;
    for (auto& i : session_.engineIssues()) out << "On this device: " << i.message << "\n\n";
    auto report = session_.compatibilityFor(selectedTarget());
    if (report.fullyCompatible())
        out << "This project will open and play on " << kTargetNames[target_.getSelectedId() - 1] << ".\n\n";
    for (auto& i : report.issues) {
        out << (i.severity == ynot::Severity::Blocking ? "[!] " : i.severity == ynot::Severity::Warning ? "[~] " : "[i] ");
        out << i.message << "\n";
        for (auto o : i.options) out << "      - " << ynot::toString(o) << "\n";
        out << "\n";
    }
    compatText_ = out;
    compat_.setText(out);
    prepareButton_.setEnabled(!session_.tracksToPrepareForMobile().empty());
    const int problems = report.count(ynot::Severity::Blocking) + report.count(ynot::Severity::Warning);
    compatSummary_.setButtonText(problems == 0 ? juce::String("Compatible") : juce::String(problems) + " issue" +
                                                                                  (problems == 1 ? "" : "s"));
    compatSummary_.setColour(juce::TextButton::textColourOffId,
                             report.count(ynot::Severity::Blocking) > 0 ? theme_.record : theme_.text);
}

void MainComponent::offerRecovery() {
    juce::Component::SafePointer<MainComponent> safe(this);
    juce::MessageManager::callAsync([safe] {
        if (!safe || !safe->session_.hasRecoverableAutosave()) return;
        juce::AlertWindow::showOkCancelBox(
            juce::MessageBoxIconType::QuestionIcon, "Recover unsaved changes?",
            "Ynot closed before \"" + juce::String(safe->session_.project().name) +
                "\" was saved. Recover the changes from the last autosave (up to a minute old)?",
            "Recover", "Discard", nullptr, juce::ModalCallbackFunction::create([safe](int ok) {
                if (!safe) return;
                if (ok) safe->session_.recoverAutosave();
                else safe->session_.discardAutosave();
                safe->refresh();
            }));
    });
}

void MainComponent::openProjectAudio() {
    if (!session_.hasProject()) return;
    juce::Component::SafePointer<MainComponent> safe(this);
    ProjectEditors::showProjectAudio(session_, theme_, [safe](const std::string& mediaId) {
        if (safe) safe->arrange_.selectRegionsUsingMedia(mediaId);
    });
}

void MainComponent::togglePlay() {
    if (session_.isRecording()) toggleRecording();
    else if (session_.isPlaying()) session_.stop();
    else session_.play();
    refresh();
}

void MainComponent::handleTransport(TransportCommand c) {
    if (!session_.hasProject()) return;
    const int64_t bar = session_.project().barTicks();
    switch (c) {
        case TransportCommand::Play:
            if (!session_.isPlaying() && !session_.isRecording()) session_.play();
            break;
        case TransportCommand::Stop:
        case TransportCommand::Pause:
            if (session_.isRecording()) toggleRecording();
            else if (session_.isPlaying()) session_.stop();
            else session_.seekToTick(0);  // Stop while stopped: back to the start
            break;
        case TransportCommand::Record:
            if (!session_.isRecording()) toggleRecording();
            break;
        case TransportCommand::RecordExit:
            if (session_.isRecording()) toggleRecording();
            break;
        case TransportCommand::Rewind:
        case TransportCommand::FastForward:
            if (session_.isRecording()) break;
            {
                // Move one bar, landing on bar lines.
                const int64_t at = session_.positionTick();
                int64_t to = (at / bar) * bar;
                if (c == TransportCommand::FastForward) to += bar;
                else if (to == at || at - to < bar / 8) to -= bar;
                session_.seekToTick(std::max<int64_t>(0, to));
            }
            break;
    }
    arrange_.repaint();
    refresh();
}

void MainComponent::addMidiControllerItems(juce::PopupMenu& m) {
    auto& mc = session_.midiControls();
    m.addSectionHeader(juce::String(session_.numMidiInputs()) + " MIDI input" +
                       (session_.numMidiInputs() == 1 ? "" : "s") + " connected");
    m.addItem("Send MIDI Clock (sync arpeggiators and note repeat)", true, session_.midiClockOut(),
              [this] { session_.setMidiClockOut(!session_.midiClockOut()); });
    m.addSeparator();
    m.addSectionHeader("Transport buttons (MMC works automatically)");
    const std::pair<MidiTarget, const char*> buttons[] = {{MidiTarget::Play, "Play"},
                                                          {MidiTarget::Stop, "Stop"},
                                                          {MidiTarget::Record, "Record"},
                                                          {MidiTarget::Rewind, "Rewind"},
                                                          {MidiTarget::FastForward, "Fast Forward"}};
    for (const auto& [target, name] : buttons) {
        const auto mapped = mc.mappingFor(target, 0);
        juce::String text = juce::String("Learn ") + name + " Button";
        if (mapped) text << "   (CC " << mapped->cc << ")";
        m.addItem(text, true, mc.isLearning(target, 0), [this, t = target] { session_.midiControls().startLearning(t, 0); });
    }
    m.addSeparator();
    m.addItem("Learn Master Volume", true, mc.isLearning(MidiTarget::MasterVolume, 0),
              [this] { session_.midiControls().startLearning(MidiTarget::MasterVolume, 0); });
    m.addItem("Cancel MIDI Learn", mc.isLearning(), false, [this] { session_.midiControls().cancelLearning(); refresh(); });
    m.addItem("Clear All MIDI Assignments", !mc.mappings().empty(), false, [this] {
        session_.midiControls().clear();
        refresh();
    });
}

void MainComponent::newDemo() {
    auto dir = ynotFolder().getNonexistentChildFile("Demo Song", ".ynot");
    session_.newDemo(dir);
}

void MainComponent::addCountInItems(juce::PopupMenu& m) {
    for (int bars = 0; bars <= 4; ++bars)
        m.addItem(bars == 0 ? juce::String("Off") : juce::String(bars) + (bars == 1 ? " bar" : " bars"), true, session_.countInBars() == bars,
                  [this, bars] {
                      session_.setCountInBars(bars);
                      updateCountInButton();
                  });
}

void MainComponent::updateCountInButton() {
    const int n = session_.countInBars();
    countInButton_.setToggleState(n > 0, juce::dontSendNotification);
    countInButton_.setButtonText(n == 0 ? juce::String("Count-in") : "Count-in " + juce::String(n));
}

void MainComponent::updateMoodButton() {
    moodButton_.setToggleState(mood_ && mood_->settings.on, juce::dontSendNotification);
}

void MainComponent::setTempoAtPlayhead(double bpm, bool undoStep) {
    if (!session_.hasProject()) return;
    bpm = std::clamp(bpm, 20.0, 300.0);
    const int64_t pos = session_.positionTick();
    session_.edit([&](ynot::Project& p) {
        int64_t changeAt = -1;
        for (const auto& c : p.tempoChanges)
            if (c.tick <= pos && c.tick > changeAt) changeAt = c.tick;
        if (changeAt > 0) ynot::setTempoChange(p, changeAt, bpm);
        else ynot::setTempo(p, bpm);
    }, undoStep);
    tempoButton_.setButtonText(bpmText(bpm) + " BPM");
    counter_.repaint();
}

void MainComponent::newSongDialog() {
    juce::Component::SafePointer<MainComponent> safe(this);
    NewSongPanel::show(theme_, true, [safe](const NewSongChoice& c) {
        if (!safe) return;
        safe->newSong([c](ynot::Project& p) {
            ynot::applySongTemplate(p, c.templateId);
            if (c.tempoBpm > 0) p.tempoBpm = c.tempoBpm;
            ynot::addNewTracks(p, ynot::TrackKind::Audio, c.audioTracks);
            ynot::addNewTracks(p, ynot::TrackKind::Instrument, c.instrumentTracks, c.instrumentUid);
        });
    });
}

void MainComponent::newTracksDialog() {
    if (!ensureSong()) return;
    juce::Component::SafePointer<MainComponent> safe(this);
    NewSongPanel::show(theme_, false, [safe](const NewSongChoice& c) {
        if (!safe || !safe->session_.hasProject()) return;
        const auto after = safe->arrange_.focusedTrackId();
        safe->session_.edit([&](ynot::Project& p) {
            auto ids = ynot::addNewTracks(p, ynot::TrackKind::Audio, c.audioTracks, {}, after);
            const auto below = ids.empty() ? after : ids.back();
            ynot::addNewTracks(p, ynot::TrackKind::Instrument, c.instrumentTracks, c.instrumentUid, below);
        });
        safe->refresh();
    });
}

void MainComponent::newSong(const std::function<void(ynot::Project&)>& setup) {
    // Documents/Ynot, or (if macOS doesn't allow access to Documents) Ynot's own folder.
    const juce::File places[] = {ynotFolder(),
                                 juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                                     .getChildFile("Ynot").getChildFile("Songs")};
    juce::String lastError;
    for (const auto& place : places) {
        try {
            place.createDirectory();
            const auto dir = place.getNonexistentChildFile("Untitled", ".ynot");
            session_.newSong(dir, setup);
            if (session_.hasProject() && dir.getChildFile("project.json").existsAsFile()) {
                if (place != places[0])
                    juce::AlertWindow::showMessageBoxAsync(
                        juce::MessageBoxIconType::InfoIcon, "New song",
                        "Ynot couldn't save in your Documents folder (macOS may be asking for permission: System "
                        "Settings > Privacy & Security > Files and Folders). This song is saved in:\n" + dir.getFullPathName() +
                        "\n\nUse File > Save As to keep it somewhere else.");
                refresh();
                return;
            }
        } catch (const std::exception& e) {
            lastError = e.what();
        }
    }
    juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Can't create a song",
                                           "Ynot couldn't create a new song folder. " + lastError);
}

bool MainComponent::ensureSong() {
    if (!session_.hasProject()) newSong();
    return session_.hasProject();
}

void MainComponent::saveAs() {
    if (!session_.hasProject()) return;
    // Like a pro DAW: a package (one item) or a folder (the song plus its Bounces folder).
    auto* w = new juce::AlertWindow("Save As", "How should this song be saved?", juce::MessageBoxIconType::NoIcon);
    w->addComboBox("kind", {"Package: one item, with its recordings inside (opens with a double-click)",
                            "Folder: a song folder with the song and its own Bounces folder inside"},
                   "Save as");
    w->getComboBoxComponent("kind")->setSelectedItemIndex(0);
    w->addButton("Choose where...", 1, juce::KeyPress(juce::KeyPress::returnKey));
    w->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    juce::Component::SafePointer<MainComponent> safe(this);
    w->enterModalState(true, juce::ModalCallbackFunction::create([safe, w](int r) {
        if (r != 1 || !safe) return;
        const bool folder = w->getComboBoxComponent("kind")->getSelectedItemIndex() == 1;
        safe->saveAsChoose(folder);
    }), true);
}

void MainComponent::saveAsChoose(bool folder) {
    const auto name = juce::File::createLegalFileName(juce::String(session_.project().name) + " copy");
    chooser_ = std::make_unique<juce::FileChooser>(folder ? "Save the song folder as" : "Save the song as",
                                                   ynotFolder().getNonexistentChildFile(name, folder ? "" : ".ynot"),
                                                   folder ? "*" : "*.ynot");
    chooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                          [this, folder](const juce::FileChooser& fc) {
                              auto dir = fc.getResult();
                              if (dir == juce::File()) return;
                              if (folder) {
                                  // <Name>/<Name>.ynot and <Name>/Bounces
                                  const auto base = dir.withFileExtension("");
                                  base.createDirectory();
                                  base.getChildFile("Bounces").createDirectory();
                                  dir = base.getChildFile(base.getFileName() + ".ynot");
                              } else if (dir.getFileExtension() != ".ynot") {
                                  dir = dir.withFileExtension(".ynot");
                              }
                              const auto err = session_.saveAs(dir);
                              if (err.isNotEmpty())
                                  juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Save As", err);
                              refresh();
                          });
}

void MainComponent::openRecent(const juce::File& dir) {
    try {
        session_.open(dir);
    } catch (const std::exception& e) {
        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Can't open project", e.what());
    }
}

juce::StringArray MainComponent::getMenuBarNames() { return {"File", "Edit", "Track", "Transport", "AI", "View", "Help"}; }

juce::PopupMenu MainComponent::getMenuForIndex(int index, const juce::String&) {
    juce::PopupMenu m;
    const bool hasSong = session_.hasProject();
    auto add = [&m](const juce::String& text, const juce::String& keys, bool enabled, bool ticked,
                    std::function<void()> action) {
        juce::PopupMenu::Item item(text);
        item.shortcutKeyDescription = keys;
        item.isEnabled = enabled;
        item.isTicked = ticked;
        item.action = std::move(action);
        m.addItem(std::move(item));
    };
#if JUCE_MAC
    const juce::String cmd = juce::CharPointer_UTF8("\xe2\x8c\x98"), shift = juce::CharPointer_UTF8("\xe2\x87\xa7"),
                       alt = juce::CharPointer_UTF8("\xe2\x8c\xa5"), ctrl = juce::CharPointer_UTF8("\xe2\x8c\x83");
#else
    const juce::String cmd = "Ctrl+", shift = "Shift+", alt = "Alt+", ctrl = "Ctrl+Shift+";
#endif
    switch (index) {
        case 0: {  // File
            add("New Song...", cmd + "N", true, false, [this] { newSongDialog(); });
            add("New Demo Song", {}, true, false, [this] { newDemo(); });
            add("Open...", cmd + "O", true, false, [this] { openProject(); });
            juce::PopupMenu recent;
            for (const auto& path : Session::recentProjects()) {
                const juce::File f(path);
                recent.addItem(f.getFileNameWithoutExtension() + "   (" + f.getParentDirectory().getFullPathName() + ")",
                               [this, f] { openRecent(f); });
            }
            if (recent.getNumItems() == 0) recent.addItem("No recent songs", false, false, [] {});
            m.addSubMenu("Open Recent", recent);
            m.addSeparator();
            add("Save", cmd + "S", hasSong, false, [this] { session_.save(); refresh(); });
            add("Save As...", shift + cmd + "S", hasSong, false, [this] { saveAs(); });
            add("Export...", cmd + "E", hasSong, false, [this] { ExportPanel::show(session_, theme_); });
            add("Export Visualizer Video (Visualizer Studio)...", {}, hasSong, false, [this] { VisualizerStudio::show(session_, theme_); });
            {
                const int open = hasSong ? ynot::unclearedCount(session_.project()) : 0;
                add(open > 0 ? "Sample Clearance... (" + juce::String(open) + " not cleared)" : juce::String("Sample Clearance..."), {},
                    hasSong, false, [this] { ClearancePanel::show(session_, theme_); });
            }
            m.addSeparator();
            add("Collaborate Live...", {}, hasSong || true, collab_ && collab_->active(),
                [this] { openCollaborate(); });
            add("Send Song as a File (.ynotsong)...", {}, hasSong, false, [this] { shareSongFile(); });
            add("Make a Music Video...", {}, hasSong, false, [this] { VideoEditor::show(session_, theme_); });
            add("Suno Folder (your Suno downloads)...", {}, true, false, [this] {
                SunoFolderPanel::show(session_, theme_, [this](const std::string& id) { openSampler(id); });
            });
            add("Ynot Sound Packs...", {}, hasSong, false, [this] {
                SoundPacksPanel::show(session_, theme_, [this](const std::string& id) { openSampler(id); });
            });
            m.addSeparator();
            add("Import Audio...", cmd + "I", hasSong, false, [this] { importAudio({}); });
            add("Audio Interface...", {}, true, false, [this] { showAudioSettings(); });
            if (canScanPlugins()) {
                juce::PopupMenu pm;
                addPluginItems(pm);
                m.addSubMenu("Plugins", pm);
            }
            break;
        }
        case 1: {  // Edit
            add("Undo", cmd + "Z", session_.canUndo(), false, [this] { session_.undo(); });
            add("Redo", shift + cmd + "Z", session_.canRedo(), false, [this] { session_.redo(); });
            m.addSeparator();
            const bool sel = arrange_.hasSelection();
            const bool sel_ = sel;
            add("Cut", cmd + "X", sel, false, [this] { arrange_.cutSelection(); });
            add("Copy", cmd + "C", sel, false, [this] { arrange_.copySelection(); });
            add("Paste at Playhead", cmd + "V", hasSong, false, [this] { arrange_.paste(); });
            add("Duplicate", cmd + "D", sel, false, [this] { arrange_.duplicateSelection(); });
            add("Delete", "Delete", sel, false, [this] { arrange_.deleteSelected(); });
            m.addSeparator();
            add("Select All", cmd + "A", hasSong, false, [this] { arrange_.selectAll(); });
            m.addSeparator();
            add("Split Regions at Playhead", cmd + "T", sel, false, [this] { arrange_.splitSelectedAtPlayhead(); });
            add("Join Regions", cmd + "J", arrange_.selectionCount() >= 2, false, [this] { arrange_.joinSelection(); });
            add("Repeat Regions", cmd + "R", sel, false, [this] { arrange_.duplicateSelection(); });
#if JUCE_MAC
            const juce::String bipKey = ctrl + cmd + "B";
#else
            const juce::String bipKey = "Ctrl+Alt+B";
#endif
            add("Bounce in Place", bipKey, hasSong, false, [this] { arrange_.bounceInPlace(); });
            add("Mute / Unmute Regions", ctrl + "M", sel, false, [this] { arrange_.toggleRegionMute(); });
            add("Nudge Left", alt + juce::String(juce::CharPointer_UTF8("\xe2\x86\x90")), sel, false, [this] { arrange_.nudgeSelection(-1); });
            add("Nudge Right", alt + juce::String(juce::CharPointer_UTF8("\xe2\x86\x92")), sel, false, [this] { arrange_.nudgeSelection(1); });
            add("Quantize Regions (1/16)", "Q", sel, false, [this] { arrange_.quantizeSelection(); });
            m.addSeparator();
            add("Fades...", {}, sel, false, [this] { arrange_.fadeDialog(); });
            add("Reverse Audio", {}, sel, false, [this] { arrange_.reverseSelection(); });
            add("Normalize Audio (region gain)", {}, sel, false, [this] { arrange_.normalizeSelection(); });
            m.addSeparator();
            {
                juce::PopupMenu tools;
                for (int i = 0; i <= static_cast<int>(ArrangeView::Tool::Fade); ++i) {
                    const auto t = static_cast<ArrangeView::Tool>(i);
                    juce::PopupMenu::Item item(ArrangeView::toolName(t));
                    item.shortcutKeyDescription = juce::String(i + 1);
                    item.isTicked = arrange_.tool() == t;
                    item.action = [this, t] { arrange_.setTool(t); };
                    tools.addItem(std::move(item));
                }
                m.addSubMenu("Tool (T)", tools);
            }
            {
                juce::PopupMenu selectMenu;
                auto sel = [&selectMenu](const juce::String& text, const juce::String& keys, bool enabled, std::function<void()> fn) {
                    juce::PopupMenu::Item item(text);
                    item.shortcutKeyDescription = keys;
                    item.isEnabled = enabled;
                    item.action = std::move(fn);
                    selectMenu.addItem(std::move(item));
                };
                sel("All Following", shift + "F", hasSong, [this] { arrange_.selectAllFollowing(); });
                sel("Inside Cycle", shift + "I", hasSong && session_.project().loop.valid(), [this] { arrange_.selectInsideCycle(); });
                sel("Equal Regions", shift + "E", sel_, [this] { arrange_.selectEqualRegions(); });
                sel("All on the Same Track(s)", {}, hasSong, [this] { arrange_.selectSameTracks(); });
                sel("Muted Regions", shift + "M", hasSong, [this] { arrange_.selectMutedRegions(); });
                sel("Invert Selection", shift + "T", hasSong, [this] { arrange_.invertSelectionCmd(); });
                m.addSubMenu("Select", selectMenu);
            }
            add("Zoom to Selection / Whole Song", "Z", hasSong, false, [this] { arrange_.zoomToSelection(); });
            add("Set Cycle to Selection", "U", sel, false, [this] { arrange_.setLocatorsBySelection(); refresh(); });
            break;
        }
        case 2: {  // Track
            addTrackItems(m);
            m.addSeparator();
            const auto focus = arrange_.focusedTrackId();
            add("Instrument & Effects for the Selected Track...", {}, !focus.empty(), false,
                [this, focus] { arrange_.showTrackMenu(focus, &inspector_); });
            juce::PopupMenu q;
            addQuantizeItems(q);
            m.addSubMenu("Quantize", q);
            break;
        }
        case 3: {  // Transport
            add(session_.isPlaying() ? "Stop" : "Play", "Space", hasSong, false, [this] { togglePlay(); });
            add(session_.isRecording() ? "Stop Recording" : "Record", "R", hasSong, false, [this] { toggleRecording(); });
            add("Go to Start", "Return", hasSong, false, [this] { session_.seekToTick(0); arrange_.repaint(); });
            m.addSeparator();
            add("Cycle (Loop)", "C", hasSong, session_.loopEnabled(), [this] { session_.setLoopEnabled(!session_.loopEnabled()); refresh(); });
            add("Rewind One Bar", ",", hasSong, false, [this] { handleTransport(TransportCommand::Rewind); });
            add("Forward One Bar", ".", hasSong, false, [this] { handleTransport(TransportCommand::FastForward); });
            add("Metronome Click", "K", true, session_.metronome(), [this] {
                session_.setMetronome(!session_.metronome());
                clickButton_.setToggleState(session_.metronome(), juce::dontSendNotification);
            });
            add("Low Latency Mode (" + juce::String(session_.monitoringLatencyMs(), 1) + " ms round trip)", {}, true,
                session_.lowLatency(), [this] {
                    session_.setLowLatency(!session_.lowLatency());
                    refresh();
                });
            {
                juce::PopupMenu ci;
                addCountInItems(ci);
                m.addSubMenu("Count-in", ci);
            }
            juce::PopupMenu punch, tempo, ts, rate;
            addPunchItems(punch);
            addTempoItems(tempo);
            addTimeSignatureItems(ts);
            addSampleRateItems(rate);
            m.addSubMenu("Punch Recording", punch);
            m.addSubMenu("Tempo", tempo, hasSong);
            m.addSubMenu("Time Signature", ts, hasSong);
            m.addSubMenu("Sample Rate", rate);
            juce::PopupMenu midi;
            addMidiControllerItems(midi);
            m.addSubMenu("MIDI Controller", midi);
            break;
        }
        case 4:  // AI
            addAiItems(m);
            break;
        case 5: {  // View
            m.addSubMenu("Arrangement view (also: right-click empty space)", arrange_.viewMenu(false), session_.hasProject());
            m.addSeparator();
            add("Mixer", "X", true, mixer_.isVisible(), [this] { toggleMixer(); });
            m.addSubMenu("Mood Light", mood_->menu());
            {
                juce::PopupMenu follow;
                const auto fm = arrange_.followMode();
                follow.addItem("Scroll with the music (playhead stays, the song moves)", true, fm == ArrangeView::FollowMode::Continuous,
                               [this] { arrange_.setFollowMode(ArrangeView::FollowMode::Continuous); });
                follow.addItem("Page by page", true, fm == ArrangeView::FollowMode::Page,
                               [this] { arrange_.setFollowMode(ArrangeView::FollowMode::Page); });
                follow.addItem("Off (the view stays put)", true, fm == ArrangeView::FollowMode::Off,
                               [this] { arrange_.setFollowMode(ArrangeView::FollowMode::Off); });
                m.addSubMenu("Follow Playhead", follow);
            }
            add("Step Sequencer", "B", true, steps_.isVisible(), [this] { toggleSteps(); });
            add("Piano Roll", "P", true, pianoRoll_.isVisible(), [this] { togglePianoRoll(); });
            add("Event List (selected MIDI region)", "D", arrange_.hasSelection() && arrange_.selectedIsMidi(), false, [this] {
                ProjectEditors::showEventList(session_, theme_, arrange_.selectedTrackId(), arrange_.selectedClipId());
            });
            add("Audio File Editor (selected audio region)", "E", arrange_.hasSelection() && !arrange_.selectedIsMidi(), false, [this] {
                openAudioEditor(arrange_.selectedTrackId(), arrange_.selectedClipId());
            });
            add("Project Audio (every recording)", "F", session_.hasProject(), false, [this] { openProjectAudio(); });
            add("Sampler", "Shift+P", true, sampler_.isVisible(), [this] { toggleSampler(); });
            add("On-screen Keyboard", {}, true, keyboard_.isVisible(), [this] { showKeyboard(!keyboard_.isVisible()); });
            add("Inspector", "I", true, inspectorVisible_, [this] {
                inspectorVisible_ = !inspectorVisible_;
                resized();
            });
            add("Device Compatibility Panel", {}, true, compatPanelVisible_, [this] {
                compatPanelVisible_ = !compatPanelVisible_;
                resized();
            });
            break;
        }
        case 6:  // Help
            add("Tutorial: Your First Song", {}, true, false, [this] { showTutorial(); });
            add("Getting Started", {}, true, false, [this] { HelpPanel::showGettingStarted(theme_); });
            add("Keyboard Shortcuts", {}, true, false, [this] { HelpPanel::showShortcuts(theme_); });
            m.addSeparator();
            add("About Ynot", {}, true, false, [this] { HelpPanel::showAbout(theme_); });
            break;
        default: break;
    }
    return m;
}

void MainComponent::openProject() {
    chooser_ = std::make_unique<juce::FileChooser>(
        "Open a Ynot song (a .ynot folder, or a .ynotsong file someone sent you)",
        ynotFolder(), "*.ynotsong;*.ynot");
    chooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories |
                              juce::FileBrowserComponent::canSelectFiles,
                          [this](const juce::FileChooser& fc) {
                              const auto f = fc.getResult();
                              if (f != juce::File()) openFile(f);
                          });
}

void MainComponent::openFile(const juce::File& f) {
    if (f.hasFileExtension("ynotsong")) {
        juce::File dir;
        const auto err = session_.importSongFile(f, dir);
        if (err.isNotEmpty())
            juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Can't open the song", err);
        refresh();
        return;
    }
    auto dir = f.isDirectory() ? f : f.getParentDirectory();  // project.json inside a .ynot folder
    try {
        session_.open(dir);
    } catch (const std::exception& e) {
        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Can't open project", e.what());
    }
    refresh();
}

void MainComponent::showTutorial() { TutorialPanel::show(theme_, tutorialSteps()); }

std::vector<TutorialPanel::Step> MainComponent::tutorialSteps() {
    juce::Component::SafePointer<MainComponent> safe(this);
    // Every step's button works even if the earlier steps were skipped: a song is made first.
    auto run = [safe](std::function<void(MainComponent&)> f) {
        return [safe, f] {
            if (!safe || !safe->ensureSong()) return;
            f(*safe);
            safe->refresh();
        };
    };
#if JUCE_MAC
    const juce::String cmd = "Cmd";
#else
    const juce::String cmd = "Ctrl";
#endif
    std::vector<TutorialPanel::Step> steps = {
        {"Welcome to Ynot",
         "In ten short steps you'll make a song: connect your gear, make a beat, play and record, mix it with the "
         "AI assistant, and export or share it.\n\nEach step has a button that does it for you. Keep this window "
         "open next to Ynot and try each thing yourself.",
         "Start a new song", [safe] { if (safe) safe->newSongDialog(); }},
        {"1. Connect your audio interface",
         "Choose your interface (or the built-in speakers and mic), the inputs you record from and the outputs "
         "you listen on. The window shows your round-trip latency.\n\nNo interface yet? The computer's own "
         "audio works fine to start.",
         "Open Audio settings", run([](MainComponent& m) { m.showAudioSettings(); })},
        {"2. Low latency for playing and recording",
         "Low Latency Mode (top bar) uses the smallest buffer your interface allows and skips effects that add "
         "delay while you play, so what you hear follows your hands. Turn it off when you mix big songs.",
         "Turn on Low Latency Mode", run([](MainComponent& m) {
             m.session_.setLowLatency(true);
             m.refresh();
         })},
        {"3. Make a beat",
         "The step sequencer: each row is a drum sound, each column a 16th note. Click squares to turn hits on, "
         "drag to paint, Shift-click for accents. Press Space to hear it loop.",
         "Add a drum track", run([](MainComponent& m) {
             const int64_t bar = m.session_.project().barTicks();
             std::string id;
             m.session_.edit([&](ynot::Project& p) { id = ynot::addDrumTrack(p, 0, 1); });
             if (const auto* t = m.session_.project().findTrack(id); t && !t->midiClips.empty()) m.openPattern(id, t->midiClips[0].id);
             m.arrange_.focusTrack(id);
             juce::ignoreUnused(bar);
         })},
        {"4. Play an instrument",
         "Plug in a MIDI keyboard (like an MPK25), or use the on-screen keys: A W S E D F T G Y H U J K on your "
         "computer keyboard play an octave. Press R on the instrument track to arm it so it plays what you play.",
         "Show the keyboard", run([](MainComponent& m) { m.showKeyboard(true); })},
        {"5. Record",
         "Arm a track (its R button), then press Record (or the R key). Turn on Count-in for a bar of clicks first. With Loop on, every "
         "pass is kept as a take: right-click the clip > Takes to pick the best. Space stops.",
         {}, {}},
        {"6. Add samples and sounds",
         "Ynot Sound Packs has royalty-free drum hits, breaks and loops. Add one to the Sampler: it's chopped "
         "onto pads you can play from your controller. Or right-click any recording > Send to Sampler.",
         "Open Sound Packs", run([](MainComponent& m) {
             SoundPacksPanel::show(m.session_, m.theme_, [safe = juce::Component::SafePointer<MainComponent>(&m)](const std::string& id) {
                 if (safe) safe->openSampler(id);
             });
         })},
        {"7. Mix",
         "The mixer: volume faders, pan knobs, mute (M), solo (S) and meters. The button under each name sends "
         "the track to a reverb or delay, or into a group. Add effects from a track's name menu.",
         "Open the mixer", run([](MainComponent& m) { m.toggleMixer(); })},
        {"8. Let the AI mix and master",
         "The Mix Assistant listens to every track and suggests levels, panning, EQ, compression and reverb, "
         "each with the reason. Tick what you like and apply (Undo takes it all back). Then Master it makes the "
         "song as loud as streaming services expect, without clipping.",
         "Open the Mix Assistant", run([](MainComponent& m) { MixAssistantPanel::show(m.session_, m.theme_); })},
        {"9. Export",
         "Save the song as WAV, MP3, M4A, FLAC and more, for streaming, SoundCloud or your phone. Normalize "
         "makes the loudest peak sit just under the top.",
         "Open Export", run([](MainComponent& m) { ExportPanel::show(m.session_, m.theme_); })},
        {"10. Share and collaborate",
         "Send the whole song as one file (File > Send Song as a File), or work on it live with someone, here or "
         "in another city: click Collaborate.\n\nThat's it! Help > Keyboard Shortcuts lists every shortcut; " +
             cmd + "+Z undoes almost anything.",
         "Open Collaborate", run([](MainComponent& m) { m.openCollaborate(); })},
    };
    return steps;
}

void MainComponent::confirmSunoSharing(const juce::String& action, std::function<void()> proceed) {
    const int n = session_.hasProject() ? ynot::aiServiceMediaCount(session_.project(), "Suno") : 0;
    if (n == 0 || (collab_ && collab_->active())) {  // nothing from Suno, or already agreed for this session
        proceed();
        return;
    }
    juce::AlertWindow::showOkCancelBox(
        juce::MessageBoxIconType::QuestionIcon, "This song has your Suno audio",
        "This song uses " + juce::String(n) + " file(s) from your Suno folder. " + action +
            " sends the song's audio, Suno files included, to the people you share with.\n\n"
            "Ynot never uploads your Suno folder on its own: it stays on this computer, private to your account. "
            "To share without them, delete or mute those tracks first, or work on a copy (File > Save As).",
        "Continue", "Cancel", nullptr,
        juce::ModalCallbackFunction::create([proceed](int r) { if (r == 1) proceed(); }));
}

void MainComponent::openCollaborate() {
    confirmSunoSharing("Collaborating live", [this] { CollabPanel::show(session_, *collab_, theme_); });
}

void MainComponent::shareSongFile() {
    if (!session_.hasProject()) return;
    confirmSunoSharing("Sending the song as a file", [this] { shareSongFileNow(); });
}

void MainComponent::shareSongFileNow() {
    if (!session_.hasProject()) return;
    chooser_ = std::make_unique<juce::FileChooser>(
        "Save the song as one file to send (AirDrop, email, messages, a USB stick...)",
        juce::File::getSpecialLocation(juce::File::userDesktopDirectory).getChildFile(juce::String(session_.project().name) + ".ynotsong"),
        "*.ynotsong");
    chooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                          [this](const juce::FileChooser& fc) {
                              auto f = fc.getResult();
                              if (f == juce::File()) return;
                              if (!f.hasFileExtension("ynotsong")) f = f.withFileExtension("ynotsong");
                              const auto err = session_.exportSongFile(f);
                              if (err.isNotEmpty()) {
                                  juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Send Song", err);
                                  return;
                              }
                              f.revealToUser();  // so it can be dragged into AirDrop, email, messages...
                              juce::AlertWindow::showMessageBoxAsync(
                                  juce::MessageBoxIconType::InfoIcon, "Song ready to send",
                                  "Saved " + f.getFileName() + " (" + juce::File::descriptionOfSizeInBytes(f.getSize()) +
                                      ") with all its recordings. Send it any way you like; whoever has Ynot opens it "
                                      "with File > Open.");
                          });
}

void MainComponent::showMoreMenu() {
    juce::PopupMenu m;
    m.addItem("New Demo", [this] { newDemo(); });
    m.addItem("Open...", [this] { openProject(); });
    m.addItem("Save", [this] { session_.save(); });
    m.addItem("Save As...", [this] { saveAs(); });
    m.addItem("Export song...", [this] { ExportPanel::show(session_, theme_); });
    m.addSeparator();
    {
        juce::PopupMenu ci;
        addCountInItems(ci);
        m.addSubMenu("Count-in", ci);
    }
    m.addItem("Monitor input", true, session_.monitoring(), [this] {
        session_.setMonitoring(!session_.monitoring());
        monitorButton_.setToggleState(session_.monitoring(), juce::dontSendNotification);
    });
    {
        juce::PopupMenu tracks;
        addTrackItems(tracks);
        m.addSubMenu("Add track", tracks);
    }
    {
        juce::PopupMenu q, punch, ts;
        addQuantizeItems(q);
        addPunchItems(punch);
        addTimeSignatureItems(ts);
        m.addSubMenu("Quantize", q);
        m.addSubMenu("Punch recording", punch);
        m.addSubMenu("Time signature", ts);
        juce::PopupMenu tempo;
        addTempoItems(tempo);
        m.addSubMenu("Tempo", tempo, session_.hasProject());
        juce::PopupMenu rate;
        addSampleRateItems(rate);
        m.addSubMenu("Sample rate (" + JuceAudioDevice::rateLabel(session_.sampleRate()) + ")", rate,
                     !session_.isRecording());
    }
    m.addSeparator();
    m.addItem("Split clip at playhead", arrange_.hasSelection(), false, [this] { arrange_.splitSelectedAtPlayhead(); });
    m.addItem("Delete clip", arrange_.hasSelection(), false, [this] { arrange_.deleteSelected(); });
    m.addSeparator();
    m.addItem("Prepare for iPhone & Android", !session_.tracksToPrepareForMobile().empty(), false,
              [this] { prepareForMobile(); });
    m.addItem("Audio interface...", [this] { showAudioSettings(); });
    if (canScanPlugins()) {
        juce::PopupMenu pm;
        addPluginItems(pm);
        m.addSubMenu("Plugins", pm);
    }
    m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(moreButton_));
}

void MainComponent::importAudio(const std::string& trackId) {
    chooser_ = std::make_unique<juce::FileChooser>(
        "Import audio (WAV, MP3, M4A/MP4, FLAC, Ogg, AIFF, WMA/WMV on Windows)",
        juce::File::getSpecialLocation(juce::File::userMusicDirectory), importFilePatterns());
    const int chooserFlags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles |
                             juce::FileBrowserComponent::canSelectMultipleItems;
    chooser_->launchAsync(chooserFlags, [this, trackId](const juce::FileChooser& fc) {
        const auto files = fc.getResults();
        for (const auto& f : files) importFiles({f}, trackId, session_.positionTick());
    });
}

void MainComponent::importFiles(const juce::Array<juce::File>& files, const std::string& trackId, int64_t startTick) {
    juce::Component::SafePointer<MainComponent> safe(this);
    for (const auto& f : files) {
        status_.setText("Importing " + f.getFileName() + "...", juce::dontSendNotification);
        session_.importAudioFile(f, trackId, startTick, [safe, name = f.getFileName()](const juce::String& error) {
            if (!safe) return;
            if (error.isNotEmpty())
                juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                                                       "Couldn't import " + name, error);
        });
    }
}

void MainComponent::addTrackItems(juce::PopupMenu& m) {
    m.addItem("New Tracks... (several audio or instrument tracks at once)", true, false, [this] { newTracksDialog(); });
    m.addItem("Import audio file... (WAV, MP3, M4A/MP4, FLAC, WMA/WMV...)", session_.hasProject(), false,
              [this] { importAudio({}); });
    m.addSeparator();
    m.addItem("Audio track (record a mic or instrument)", session_.hasProject(), false, [this] {
        session_.edit([](ynot::Project& p) { ynot::addTrack(p, ynot::TrackKind::Audio); });
    });
    m.addItem("Instrument track (MIDI, starts with Ynot Synth)", session_.hasProject(), false, [this] {
        session_.edit([](ynot::Project& p) { ynot::addTrack(p, ynot::TrackKind::Instrument); });
    });
    m.addItem("Reverb return (bus with Ynot Reverb; send tracks to it)", session_.hasProject(), false, [this] {
        session_.edit([](ynot::Project& p) { ynot::addEffectReturn(p, ynot::kBuiltinReverb); });
    });
    m.addItem("Delay return (bus with Ynot Delay)", session_.hasProject(), false, [this] {
        session_.edit([](ynot::Project& p) { ynot::addEffectReturn(p, ynot::kBuiltinDelay); });
    });
    m.addItem("Group bus (route tracks into it to mix them together)", session_.hasProject(), false, [this] {
        session_.edit([](ynot::Project& p) { ynot::addBus(p, "Group"); });
    });
    m.addItem("Drum track (Ynot Drums + step sequencer)", session_.hasProject(), false, [this] {
        const int64_t bar = session_.positionTick() / session_.project().barTicks() * session_.project().barTicks();
        std::string id;
        session_.edit([&](ynot::Project& p) { id = ynot::addDrumTrack(p, bar, 1); });
        if (const auto* t = session_.project().findTrack(id); t && !t->midiClips.empty()) openPattern(id, t->midiClips[0].id);
    });
    m.addItem("Sampler track (Ynot Sampler: chop a sample onto pads)...", session_.hasProject(), false,
              [this] { newSamplerTrack(); });
    m.addItem("Loop Browser (O): factory loops and your own, in the song's tempo...", session_.hasProject(), false,
              [this] { LoopBrowser::show(session_, theme_); });
    m.addItem("Sound from Ynot Packs (royalty-free)...", session_.hasProject(), false, [this] {
        SoundPacksPanel::show(session_, theme_, [this](const std::string& id) { openSampler(id); });
    });
}

void MainComponent::addPluginItems(juce::PopupMenu& m) {
    m.addItem("Plugin Manager (install, scan, every developer)...", [this] { showPluginManager(); });
    m.addItem(scanning_ ? "Scanning..." : "Scan for plugins", !scanning_, false, [this] { scanPlugins(); });
    m.addItem("Run plugins safely (separate processes)", true, host_.sandboxEnabled(), [this] {
        host_.setSandboxEnabled(!host_.sandboxEnabled());
        session_.reload();  // reload plugins in the chosen mode
    });
    m.addItem("Restart crashed plugins", [this] { session_.reload(); });
}

void MainComponent::addQuantizeItems(juce::PopupMenu& m) {
    m.addSubMenu("While recording MIDI", quantizePresetMenu(session_.recordQuantizeId(), [this](const std::string& id) {
        session_.setRecordQuantize(id);
        refresh();
    }, true));
    const bool midiSelected = arrange_.hasSelection() && arrange_.selectedIsMidi();
    m.addSubMenu("Quantize selected clip", quantizePresetMenu({}, [this](const std::string& id) {
        session_.quantizeClip(arrange_.selectedTrackId(), arrange_.selectedClipId(), id);
    }, false), midiSelected);
    m.addSubMenu("Strength", strengthMenu(session_.quantizeStrength(), [this](double s) {
        session_.setQuantizeStrength(s);
    }));
}

void MainComponent::addPunchItems(juce::PopupMenu& m) {
    m.addItem("Punch recording", true, session_.punchEnabled(), [this] {
        session_.setPunchEnabled(!session_.punchEnabled());
        refresh();
    });
    m.addSeparator();
    m.addSectionHeader("MIDI recording onto existing notes");
    const auto mode = session_.midiRecordMode();
    m.addItem("Merge (overdub into the region)", true, mode == ynot::MidiRecordMode::Merge,
              [this] { session_.setMidiRecordMode(ynot::MidiRecordMode::Merge); });
    m.addItem("Replace (old notes in the take's span go)", true, mode == ynot::MidiRecordMode::Replace,
              [this] { session_.setMidiRecordMode(ynot::MidiRecordMode::Replace); });
    m.addItem("New region (layered on top)", true, mode == ynot::MidiRecordMode::NewRegion,
              [this] { session_.setMidiRecordMode(ynot::MidiRecordMode::NewRegion); });
    m.addSeparator();
    m.addItem("Set punch in at playhead", [this] {
        session_.setPunchRange(session_.positionTick(), std::max(session_.punchOut(), session_.positionTick() + 1));
        refresh();
    });
    m.addItem("Set punch out at playhead", [this] {
        session_.setPunchRange(std::min(session_.punchIn(), session_.positionTick()), session_.positionTick());
        refresh();
    });
    m.addItem("Punch range = selected clip", arrange_.hasSelection(), false, [this] {
        if (auto span = ynot::findClip(session_.project(), arrange_.selectedTrackId(), arrange_.selectedClipId())) {
            session_.setPunchRange(span->startTick, span->startTick + span->lengthTick);
            session_.setPunchEnabled(true);
            refresh();
        }
    });
    m.addSeparator();
    m.addItem("Tip: Shift+drag in the ruler to set the range", false, false, [] {});
}

void MainComponent::addTimeSignatureItems(juce::PopupMenu& m) {
    if (!session_.hasProject()) return;
    m = timeSignatureMenu(session_.project().timeSigNumerator, session_.project().timeSigDenominator,
                          [this](int n, int d) {
                              session_.setTimeSignature(n, d);
                              snapButton_.setButtonText("Snap: " + ArrangeView::snapName(arrange_.snap(), session_.project()));
                              refresh();
                          });
}

void MainComponent::openAudioEditor(const std::string& trackId, const std::string& clipId) {
    pianoRoll_.setVisible(false);
    mixer_.setVisible(false);
    steps_.setVisible(false);
    sampler_.setVisible(false);
    if (audioEditor_) removeChildComponent(audioEditor_.get());
    audioEditor_.reset(ProjectEditors::makeAudioEditor(session_, theme_, trackId, clipId));
    addAndMakeVisible(*audioEditor_);
    resized();
    refresh();
    audioEditor_->grabKeyboardFocus();
}

void MainComponent::closeAudioEditor() {
    if (audioEditor_) audioEditor_->setVisible(false);
}

void MainComponent::toggleMixer() {
    pianoRoll_.setVisible(false);
    steps_.setVisible(false);
    closeAudioEditor();
    sampler_.setVisible(false);
    mixer_.setVisible(!mixer_.isVisible());
    resized();
    refresh();
}

void MainComponent::toggleSteps() {
    closeAudioEditor();
    pianoRoll_.setVisible(false);
    mixer_.setVisible(false);
    sampler_.setVisible(false);
    steps_.setVisible(!steps_.isVisible());
    if (!steps_.isVisible()) session_.setAuditionTrack({});
    resized();
    refresh();
}

void MainComponent::togglePianoRoll() {
    // The selected MIDI region, if any (like Logic's P).
    const auto tid = arrange_.selectedTrackId(), cid = arrange_.selectedClipId();
    if (!pianoRoll_.isVisible() && !cid.empty() && arrange_.selectedIsMidi()) {
        openPianoRoll(tid, cid);
        return;
    }
    mixer_.setVisible(false);
    steps_.setVisible(false);
    closeAudioEditor();
    sampler_.setVisible(false);
    pianoRoll_.setVisible(!pianoRoll_.isVisible());
    if (!pianoRoll_.isVisible()) session_.setAuditionTrack({});
    resized();
    refresh();
}

void MainComponent::openPianoRoll(const std::string& trackId, const std::string& clipId) {
    mixer_.setVisible(false);
    steps_.setVisible(false);
    closeAudioEditor();
    sampler_.setVisible(false);
    pianoRoll_.open(trackId, clipId);
    pianoRoll_.setVisible(true);
    resized();
    refresh();
    pianoRoll_.grabKeyboardFocus();
}

void MainComponent::toggleSampler() {
    pianoRoll_.setVisible(false);
    mixer_.setVisible(false);
    steps_.setVisible(false);
    closeAudioEditor();
    if (!sampler_.isVisible()) {
        // The focused track's sampler if it has one.
        const auto focus = arrange_.focusedTrackId();
        if (ynot::samplerOf(session_.project(), focus)) sampler_.open(focus);
    }
    sampler_.setVisible(!sampler_.isVisible());
    resized();
    refresh();
}

void MainComponent::openSampler(const std::string& trackId) {
    pianoRoll_.setVisible(false);
    mixer_.setVisible(false);
    steps_.setVisible(false);
    closeAudioEditor();
    sampler_.open(trackId);
    sampler_.setVisible(true);
    resized();
    refresh();
}

void MainComponent::newSamplerTrack() {
    if (!session_.hasProject()) return;
    chooser_ = std::make_unique<juce::FileChooser>("Choose a sample (loop, break, one-shot, vocal...)", juce::File(),
                                                   importFilePatterns());
    chooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this](const juce::FileChooser& fc) {
                              const auto f = fc.getResult();
                              if (f == juce::File()) return;
                              juce::Component::SafePointer<MainComponent> safe(this);
                              session_.newSamplerFromFile(f, [safe](const juce::String& err, const std::string& id) {
                                  if (!safe) return;
                                  if (err.isNotEmpty())
                                      juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                                                                             "Can't load the sample", err);
                                  else
                                      safe->openSampler(id);
                              });
                          });
}

void MainComponent::addAiItems(juce::PopupMenu& m) {
    const bool hasSong = session_.hasProject();
    m.addSectionHeader("Ynot AI (runs on this device)");
    m.addItem("AI Studio: generate songs, reconstruct, stems...", hasSong, false, [this] { AiStudio::open(session_, theme_); });
    m.addItem("Master Suite (master my song, live)...", hasSong, false, [this] { MasterSuitePanel::open(session_, theme_); });
    m.addItem("Mix Assistant (suggestions for each track)...", hasSong, false, [this] { MixAssistantPanel::show(session_, theme_); });
    m.addItem("Make an Original Idea from a Reference Song...", hasSong, false,
              [this] { InspirePanel::chooseReferenceAndShow(session_, theme_); });
    m.addItem("Detect Key & Chords...", hasSong, false, [this] { AiResultsPanel::detectKeyAndChords(session_, theme_); });
    m.addItem("Show Chords on the Timeline", !session_.shownChords().empty(), !session_.shownChords().empty(),
              [this] { session_.setShownChords({}); });
    m.addSeparator();
    const auto tid = arrange_.selectedTrackId(), cid = arrange_.selectedClipId();
    const bool audioClip = hasSong && !cid.empty() && !arrange_.selectedIsMidi();
    const auto toMidi = Session::aiAvailable(ynot::AiFeature::TranscribeAudioToMidi);
    m.addItem(audioClip ? juce::String("Audio to MIDI (selected clip)") : juce::String("Audio to MIDI (select an audio clip first)"),
              audioClip && toMidi.available, false, [this, tid, cid] { aiAudioToMidi(session_, tid, cid); });
    m.addItem("Audio to MIDI: chords (polyphonic, selected clip)", audioClip && toMidi.available, false,
              [this, tid, cid] { aiAudioToMidi(session_, tid, cid, true); });
    m.addItem(audioClip ? juce::String("Detect Tempo (selected clip)") : juce::String("Detect Tempo (select an audio clip first)"),
              audioClip, false, [this, tid, cid] { aiDetectTempo(session_, tid, cid); });
    m.addItem("Send Selected Clip to Sampler", audioClip, false, [this, tid, cid] {
        const auto id = session_.sendClipToSampler(tid, cid);
        if (!id.empty()) openSampler(id);
    });
    m.addItem("Separate Stems (AI Studio)...", hasSong, false, [this] {
        AiStudio::open(session_, theme_);
        if (auto* p = AiStudio::panelForTesting()) p->showPage(1);
    });
}

void MainComponent::openPattern(const std::string& trackId, const std::string& clipId) {
    pianoRoll_.setVisible(false);
    mixer_.setVisible(false);
    sampler_.setVisible(false);
    steps_.open(trackId, clipId);
    steps_.setVisible(true);
    resized();
    refresh();
}

void MainComponent::addLoopItems(juce::PopupMenu& m) {
    if (!session_.hasProject()) return;
    const bool rec = session_.isRecording();
    m.addItem("Loop  (L)", !rec, session_.loopEnabled(), [this] {
        session_.setLoopEnabled(!session_.loopEnabled());
        refresh();
    });
    m.addSeparator();
    const auto& p = session_.project();
    const int64_t bar = session_.positionTick() / p.barTicks() * p.barTicks();
    for (int bars : {1, 2, 4, 8})
        m.addItem("Loop " + juce::String(bars) + (bars == 1 ? " bar" : " bars") + " from the playhead's bar", !rec, false,
                  [this, bar, bars] {
                      session_.setLoopRange(bar, bar + bars * session_.project().barTicks());
                      session_.setLoopEnabled(true);
                      refresh();
                  });
    m.addItem("Loop the selected clip", !rec && arrange_.hasSelection(), false, [this] {
        if (auto span = ynot::findClip(session_.project(), arrange_.selectedTrackId(), arrange_.selectedClipId())) {
            session_.setLoopRange(span->startTick, span->startTick + span->lengthTick);
            session_.setLoopEnabled(true);
            refresh();
        }
    });
    m.addItem("Loop the punch range", !rec, false, [this] {
        session_.setLoopRange(session_.punchIn(), session_.punchOut());
        session_.setLoopEnabled(true);
        refresh();
    });
    m.addSeparator();
    m.addItem("Tip: Option/Alt-drag in the ruler to draw the loop", false, false, [] {});
    m.addItem("Recording with the loop on records a take on every pass", false, false, [] {});
}

void MainComponent::askNumber(const juce::String& title, const juce::String& message, double initial, double lo,
                              double hi, std::function<void(double)> onOk) {
    auto* w = new juce::AlertWindow(title, message, juce::MessageBoxIconType::NoIcon);
    w->addTextEditor("value", bpmText(initial));
    w->addButton("OK", 1, juce::KeyPress(juce::KeyPress::returnKey));
    w->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    juce::Component::SafePointer<MainComponent> safe(this);
    w->enterModalState(true, juce::ModalCallbackFunction::create([safe, w, title, lo, hi, onOk](int result) {
        if (result != 1 || !safe) return;
        const auto text = w->getTextEditorContents("value").retainCharacters("0123456789.");
        const double v = text.getDoubleValue();
        if (text.isEmpty() || v < lo || v > hi) {
            juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, title,
                                                   "Enter a number from " + bpmText(lo) + " to " + bpmText(hi) + ".");
            return;
        }
        onOk(v);
        safe->focusSoon();
    }), true);
}

void MainComponent::addTempoItems(juce::PopupMenu& m) {
    if (!session_.hasProject()) return;
    const auto& p = session_.project();
    auto where = [&p](int64_t tick) {
        const int64_t bar = tick / p.barTicks() + 1, beat = (tick % p.barTicks()) / p.beatTicks() + 1;
        return "bar " + juce::String(bar) + (beat > 1 ? " beat " + juce::String(beat) : juce::String());
    };
    m.addItem("Song tempo: " + bpmText(p.tempoBpm) + " BPM...", [this] {
        askNumber("Song tempo", "Tempo at the start of the song, in BPM (20 to 400).", session_.project().tempoBpm,
                  ynot::kMinBpm, ynot::kMaxBpm, [this](double bpm) {
                      session_.edit([bpm](ynot::Project& pr) { ynot::setTempo(pr, bpm); });
                  });
    });
    // A change lands on the playhead's beat.
    const int64_t at = ynot::snapTick(session_.positionTick(), p.beatTicks());
    m.addItem("Change tempo at " + where(at) + " (playhead)...", at > 0, false, [this, at] {
        askNumber("Tempo change", "New tempo from this point on, in BPM (20 to 400).",
                  session_.project().tempoAt(at), ynot::kMinBpm, ynot::kMaxBpm, [this, at](double bpm) {
                      session_.edit([at, bpm](ynot::Project& pr) { ynot::setTempoChange(pr, at, bpm); });
                  });
    });
    if (!p.tempoChanges.empty()) {
        m.addSeparator();
        m.addSectionHeader("Tempo changes");
        for (const auto& c : p.tempoChanges) {
            juce::PopupMenu sub;
            const int64_t tick = c.tick;
            sub.addItem("Go there", [this, tick] { session_.seekToTick(tick); refresh(); });
            sub.addItem("Change...", [this, tick, bpm = c.bpm] {
                askNumber("Tempo change", "Tempo from this point on, in BPM (20 to 400).", bpm, ynot::kMinBpm,
                          ynot::kMaxBpm, [this, tick](double v) {
                              session_.edit([tick, v](ynot::Project& pr) { ynot::setTempoChange(pr, tick, v); });
                          });
            });
            sub.addItem("Remove", [this, tick] {
                session_.edit([tick](ynot::Project& pr) { ynot::removeTempoChange(pr, tick); });
            });
            m.addSubMenu(where(c.tick).replaceSection(0, 1, "B") + ": " + bpmText(c.bpm) + " BPM", sub);
        }
    }
    m.addSeparator();
    m.addItem("Audio keeps its length when the tempo changes; use Time stretch to fit it.", false, false, [] {});
}

void MainComponent::addSampleRateItems(juce::PopupMenu& m) {
    const auto available = session_.availableSampleRates();
    const double current = session_.sampleRate();
    auto has = [&](double r) { return std::find(available.begin(), available.end(), r) != available.end(); };
    auto addRate = [&](double r) {
        const bool ok = has(r);
        m.addItem(JuceAudioDevice::rateLabel(r) + (ok ? juce::String() : "  (not on this device)"), ok,
                  std::abs(r - current) < 0.5, [this, r] {
                      const auto err = session_.setSampleRate(r);
                      if (err.isNotEmpty())
                          juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                                                                 "Sample rate", err);
                      refresh();
                  });
    };
    for (double r : Session::standardSampleRates()) addRate(r);
    for (double r : available)  // anything else the interface offers (e.g. 32 or 176.4 kHz)
        if (r >= 32000 && std::find(Session::standardSampleRates().begin(), Session::standardSampleRates().end(), r) ==
                              Session::standardSampleRates().end())
            addRate(r);
    m.addSeparator();
    m.addItem("Saved with the project. Audio at other rates is converted on playback.", false, false, [] {});
    juce::PopupMenu buffers;
    for (int n : session_.availableBufferSizes())
        buffers.addItem(AudioIOPanel::bufferLabel(n, session_.sampleRate()), !session_.isRecording(),
                        n == session_.bufferSize(), [this, n] {
                            const auto err = session_.setBufferSize(n);
                            if (err.isNotEmpty())
                                juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                                                                       "Buffer size", err);
                            refresh();
                        });
    m.addSubMenu("Buffer size (" + juce::String(session_.bufferSize()) + ")", buffers);
    m.addItem("Audio interface...", [this] { showAudioSettings(); });
}

void MainComponent::showCompatibilityDialog() {
    auto* editor = new juce::TextEditor();
    editor->setMultiLine(true);
    editor->setReadOnly(true);
    editor->setScrollbarsShown(true);
    editor->setText(compatText_);
    editor->setSize(std::max(300, getWidth() - 24), std::max(300, getHeight() * 2 / 3));
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned(editor);
    o.dialogTitle = "Open this project on " + juce::String(kTargetNames[target_.getSelectedId() - 1]);
    o.dialogBackgroundColour = theme_.surface;
    o.useNativeTitleBar = true;
    o.resizable = true;
    o.launchAsync();
}

void MainComponent::toggleRecording(bool keepPlaying) {
    if (session_.isRecording()) {
        auto result = session_.stopRecording(keepPlaying && session_.isPlaying());
        if (!autoArmed_.empty()) {  // armed only for this take: back to normal playback
            const auto id = autoArmed_;
            autoArmed_.clear();
            session_.edit([&](ynot::Project& p) { if (auto* t = p.findTrack(id)) t->armed = false; }, false);
        }
        juce::String msg;
        if (result.droppedMidiEvents > 0)
            msg << juce::String(result.droppedMidiEvents) << " MIDI events were lost (take too dense).\n";
        if (result.droppedFrames > 0)
            msg << "The disk couldn't keep up: " << juce::String(result.droppedFrames)
                << " samples were lost. Try a larger audio buffer or a faster drive.\n";
        if (!result.error.empty()) msg << juce::String(result.error);
        if (msg.isNotEmpty())
            juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Recording", msg);
    } else {
        // Nothing armed: record on the selected track (like a pro DAW), arming it first.
        bool anyArmed = false;
        for (const auto& t : session_.project().tracks) anyArmed = anyArmed || t.armed;
        if (!anyArmed) {
            const auto id = arrange_.focusedTrackId();
            if (const auto* t = session_.project().findTrack(id); t && t->kind != ynot::TrackKind::Bus && !t->frozen) {
                session_.edit([&](ynot::Project& p) { p.findTrack(id)->armed = true; }, false);
                autoArmed_ = id;  // disarmed again when this recording stops
            }
        }
        std::string error;
        const bool started = session_.startRecording(error);
        if (!started && !autoArmed_.empty()) {
            const auto id = autoArmed_;
            autoArmed_.clear();
            session_.edit([&](ynot::Project& p) { if (auto* t = p.findTrack(id)) t->armed = false; }, false);
        }
        if (!started)
            juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::InfoIcon, "Can't record yet", error);
    }
    refresh();
}

void MainComponent::showAudioSettings() { AudioIOPanel::show(session_, theme_); }

void MainComponent::showPluginManager() {
    juce::Component::SafePointer<MainComponent> safe(this);
    PluginManager::show(
        host_, theme_,
        [safe](std::function<void()> done) {
            if (safe) safe->scanPlugins(std::move(done), true);
            else if (done) done();
        },
        [safe] { if (safe) safe->host_.saveCache(pluginCacheFile()); });
}

void MainComponent::scanPlugins(std::function<void()> done, bool quiet) {
    if (scanning_) {
        if (done) done();
        return;
    }
    scanning_ = true;
    scanButton_.setEnabled(false);
    scanButton_.setButtonText("Scanning...");
    // Each plugin is inspected in a helper process (see JucePluginHost::scanOutOfProcess), on a
    // background thread so the window stays responsive.
    juce::Component::SafePointer<MainComponent> safe(this);
    const auto exe = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
    juce::Thread::launch([safe, exe, host = &host_, done, quiet] {
        auto report = host->scanOutOfProcess(exe, [safe](int done, int total, const juce::String& name) {
            juce::MessageManager::callAsync([safe, done, total, name] {
                if (safe) safe->scanButton_.setButtonText("Scanning " + juce::String(done + 1 > total ? total : done + 1) +
                                                          "/" + juce::String(total));
                juce::ignoreUnused(name);
            });
        });
        juce::MessageManager::callAsync([safe, report, done, quiet] {
            if (!safe) return;
            safe->scanning_ = false;
            if (done) done();
            safe->host_.saveCache(pluginCacheFile());
            safe->scanButton_.setButtonText("Plugins");
            safe->scanButton_.setEnabled(true);
            safe->session_.reload();  // newly found plugins become live (not an undoable edit)
            juce::String msg;
            msg << "Found " << report.found << " new plugin" << (report.found == 1 ? "" : "s");
            if (report.alreadyKnown > 0) msg << " (" << report.alreadyKnown << " already known)";
            msg << ".";
            if (!report.failed.empty()) {
                msg << "\n\n" << static_cast<int>(report.failed.size())
                    << " couldn't be scanned and will be skipped (Ynot kept running):\n";
                for (size_t i = 0; i < report.failed.size() && i < 12; ++i) msg << "  - " << report.failed[i] << "\n";
                if (report.failed.size() > 12) msg << "  ...and " << static_cast<int>(report.failed.size() - 12) << " more\n";
            }
            if (!quiet)
                juce::AlertWindow::showMessageBoxAsync(report.failed.empty() ? juce::MessageBoxIconType::InfoIcon
                                                                              : juce::MessageBoxIconType::WarningIcon,
                                                       "Plugin scan", msg);
        });
    });
}

void MainComponent::prepareForMobile() {
    auto ids = session_.tracksToPrepareForMobile();
    for (auto& id : ids) {
        try {
            session_.freeze(id);
        } catch (const std::exception& e) {
            juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Can't freeze", e.what());
            return;
        }
    }
    refresh();
}

}  // namespace ynotapp
