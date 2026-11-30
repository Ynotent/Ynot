// Main window content, shared by every platform. Arrangement and control sizes
// come from ynot::decideLayout(), so phones, tablets and desktops adapt the same
// way; the platform only changes chrome (menus, file pickers, store UI).
#pragma once

#include <juce_audio_utils/juce_audio_utils.h>

#include "ArrangeView.h"
#include "CounterDisplay.h"
#include "InspectorView.h"
#include "MixerView.h"
#include "StepSequencerView.h"
#include "SamplerView.h"
#include "PianoRollView.h"
#include "CollabSession.h"
#include "DragValueButton.h"
#include "PlayControls.h"
#include "Session.h"
#include "TutorialPanel.h"
#include "ynot/library_folder.hpp"
#include "Theme.h"
#include "ynot/ui_layout.hpp"

namespace ynotapp {

juce::File pluginCacheFile();  // device-local list of scanned plugins (Main.cpp)

// Transport button with a drawn icon (works the same in every font).
class IconButton : public juce::TextButton {
public:
    enum class Icon { ToStart, Play, Record, Rewind, FastForward, Stop };
    explicit IconButton(Icon icon) : juce::TextButton(juce::String()), icon_(icon) {}
    void paintButton(juce::Graphics& g, bool over, bool down) override {
        auto& lf = getLookAndFeel();
        lf.drawButtonBackground(g, *this, findColour(getToggleState() ? buttonOnColourId : buttonColourId), over, down);
        const float side = juce::jlimit(14.f, 22.f, static_cast<float>(getHeight()) * 0.42f);
        auto r = getLocalBounds().toFloat().withSizeKeepingCentre(side, side);
        g.setColour(findColour(getToggleState() ? textColourOnId : textColourOffId));
        juce::Path p;
        switch (icon_) {
            case Icon::ToStart:
                g.fillRect(r.removeFromLeft(3.f));
                p.addTriangle(r.getRight(), r.getY(), r.getRight(), r.getBottom(), r.getX() + 1.f, r.getCentreY());
                break;
            case Icon::Play:
                if (getToggleState()) p.addRectangle(r.reduced(1.f));  // playing: stop square
                else p.addTriangle(r.getX() + 2.f, r.getY(), r.getX() + 2.f, r.getBottom(), r.getRight(), r.getCentreY());
                break;
            case Icon::Record:
                g.setColour(getToggleState() ? juce::Colours::white : juce::Colour(0xffff4d5e));
                p.addEllipse(r.reduced(1.f));
                break;
            case Icon::Stop:
                p.addRectangle(r.reduced(1.5f));
                break;
            case Icon::Rewind:  // two triangles pointing left
                p.addTriangle(r.getCentreX(), r.getY(), r.getCentreX(), r.getBottom(), r.getX(), r.getCentreY());
                p.addTriangle(r.getRight(), r.getY(), r.getRight(), r.getBottom(), r.getCentreX(), r.getCentreY());
                break;
            case Icon::FastForward:
                p.addTriangle(r.getX(), r.getY(), r.getX(), r.getBottom(), r.getCentreX(), r.getCentreY());
                p.addTriangle(r.getCentreX(), r.getY(), r.getCentreX(), r.getBottom(), r.getRight(), r.getCentreY());
                break;
        }
        g.fillPath(p);
    }

private:
    Icon icon_;
};

class MainComponent : public juce::Component, public juce::MenuBarModel, private juce::Timer {
public:
    MainComponent(Session& session, JucePluginHost& host);
    ~MainComponent() override;

    // Lets the dev host preview another platform's layout (screenshots, design review).
    static std::optional<ynot::Platform> layoutPlatformOverride;

    void paint(juce::Graphics&) override;
    void resized() override;
    // Menu bar (macOS: the system menu bar; Windows/Linux: across the top of the window).
    juce::StringArray getMenuBarNames() override;
    juce::PopupMenu getMenuForIndex(int index, const juce::String& name) override;
    void menuItemSelected(int, int) override {}
    bool keyPressed(const juce::KeyPress& key) override;
    bool keyStateChanged(bool isKeyDown) override;
    // Take keyboard focus as soon as the window is on screen, so shortcuts (Space, Return,
    // Cmd+S, Cmd+Z...) work without clicking into the arrangement first.
    void parentHierarchyChanged() override { focusSoon(); }
    void visibilityChanged() override { focusSoon(); }
    void focusSoon() {
        juce::Component::SafePointer<MainComponent> safe(this);
        juce::MessageManager::callAsync([safe] {
            if (safe && safe->isShowing() && !safe->hasKeyboardFocus(true)) safe->grabKeyboardFocus();
        });
    }
    ArrangeView& arrange() { return arrange_; }
    PianoRollView& pianoRoll() { return pianoRoll_; }
    StepSequencerView& stepsView() { return steps_; }
    juce::TextButton& nudgeButtonForTesting() { return nudgeButton_; }
    juce::Component* openAudioEditorForTesting(const std::string& t, const std::string& c) {
        openAudioEditor(t, c);
        resized();
        return audioEditorShown() ? audioEditor_.get() : nullptr;
    }
    void openPatternForTesting(const std::string& t, const std::string& c) { openPattern(t, c); }  // for the key-command self test
    void showKeyboard(bool show) {
        keysButton_.setToggleState(show, juce::dontSendNotification);
        keyboard_.setVisible(show);  // stays "on" in Controller view too, so musical typing keeps working
        controllerView_.setVisible(show && playControls_.controllerView());
        playControls_.setVisible(show);
        arrange_.setMusicalTyping(show);
        resized();
        if (show && isShowing()) keyboard_.grabKeyboardFocus();  // type notes right away
    }

private:
    void timerCallback() override;

    void refresh();
    void refreshCompatibility();
    void layoutDesktop();
    void openProject();
    void newDemo();
    void newSong(const std::function<void(ynot::Project&)>& setup = {});  // right away (Basic, unless `setup`)
    void newSongDialog();
    void setTempoAtPlayhead(double bpm, bool undoStep);  // the song's tempo or the tempo change in effect    // Cmd+N: the template chooser
    void newTracksDialog();  // Option+Cmd+N: several tracks at once
    bool ensureSong();  // makes a new song when none is open; false if that failed
    void saveAs();
    void saveAsChoose(bool folder);
    void layoutKeys(juce::Rectangle<int> area);  // play controls + piano keys or Controller view  // after the Package / Folder choice
    void openRecent(const juce::File& dir);
    void showAudioSettings();
    void toggleRecording(bool keepPlaying = false);  // keepPlaying: R / Record punches out, the song plays on
    void togglePlay();
    void openProjectAudio();
    void shareSongFile();
    void shareSongFileNow();
    void confirmSunoSharing(const juce::String& action, std::function<void()> proceed);
    void openCollaborate();
public:
    void showTutorial();
    std::vector<TutorialPanel::Step> tutorialSteps();  // (public for the tutorial test)
private:
public:
    void openFile(const juce::File& f);
    void openPianoRoll(const std::string& trackId, const std::string& clipId);  // a .ynot song folder or a .ynotsong file
    CollabSession& collab() { return *collab_; }
private:
    void offerRecovery();
    void handleTransport(TransportCommand c);
    void addMidiControllerItems(juce::PopupMenu& m);
    void scanPlugins(std::function<void()> done = {}, bool quiet = false);
    void showPluginManager();
    void prepareForMobile();
    void showMoreMenu();
    void showCompatibilityDialog();
    void addQuantizeItems(juce::PopupMenu& m);
    void addPluginItems(juce::PopupMenu& m);
    void addTrackItems(juce::PopupMenu& m);
    void importAudio(const std::string& trackId);  // file chooser
    void importFiles(const juce::Array<juce::File>& files, const std::string& trackId, int64_t startTick);
    void addPunchItems(juce::PopupMenu& m);
    void addTimeSignatureItems(juce::PopupMenu& m);
    void addSampleRateItems(juce::PopupMenu& m);
    void addTempoItems(juce::PopupMenu& m);
    void addLoopItems(juce::PopupMenu& m);
    void toggleMixer();
    void toggleSteps();
public:
    void showPanel(const juce::String& which) { if (which == "sampler") toggleSampler(); if (which == "mixer") toggleMixer(); }
private:
    void toggleSampler();
    void togglePianoRoll();
    void openSampler(const std::string& trackId);
    void newSamplerTrack();
    void addAiItems(juce::PopupMenu& m);
    void openPattern(const std::string& trackId, const std::string& clipId);
    // Small dialog asking for a number; `onOk` gets the value if it's within [lo, hi].
    void askNumber(const juce::String& title, const juce::String& message, double initial, double lo, double hi,
                   std::function<void(double)> onOk);
    ynot::Platform selectedTarget() const;
    bool compact() const { return layout_.layout == ynot::LayoutClass::Compact; }

    Session& session_;
    JucePluginHost& host_;
    Theme theme_;
    juce::LookAndFeel_V4 lnf_;
    ynot::LayoutDecision layout_{};

    // Transport and editing (always visible).
    IconButton startButton_{IconButton::Icon::ToStart}, playButton_{IconButton::Icon::Play},
        recordButton_{IconButton::Icon::Record}, rewindButton_{IconButton::Icon::Rewind},
        forwardButton_{IconButton::Icon::FastForward}, stopButton_{IconButton::Icon::Stop};
    // Control bar extras: master volume and CPU load, like a pro DAW's.
    juce::Slider masterVolume_;
    juce::Label masterLabel_{{}, "Master"}, cpuLabel_;
    bool masterDragging_ = false;
    int stateTicks_ = 0;
    std::string autoArmed_;  // the track R armed for a take
    juce::TextButton clickButton_{"Click"};
    juce::TextButton countInButton_{"Count-in"}, monitorButton_{"Monitor"};
    DragValueButton tempoButton_{"120 BPM"};
    // Quick Help: "?" in the toolbar; while on, a panel explains whatever the mouse is over.
    juce::TextButton helpButton_{"?"}, snapButton_{"Snap: Smart"}, toolsButton_{juce::String(juce::CharPointer_UTF8("Tools  \xe2\x96\xbe"))};
    juce::Label quickHelp_;
    juce::Component* lastHelpTarget_ = nullptr;
    void updateQuickHelp();  // click: tempo menu; drag up/down: change the tempo
    double tempoDragStart_ = 120;
    juce::TextButton quantizeButton_{"Quantize"}, punchButton_{"Punch"}, timeSigButton_{"4/4"}, rateButton_{"48 kHz"}, loopButton_{"Loop"}, mixerButton_{"Mixer"}, exportButton_{"Export"}, stepsButton_{"Steps"}, samplerButton_{"Sampler"}, aiButton_{"AI"}, liveButton_{"Collaborate"}, lowLatButton_{"Low Latency"};
    juce::TextButton addTrackButton_{"+ Track"};
    juce::TextButton nudgeButton_{juce::String(juce::CharPointer_UTF8("Nudge: Snap \xe2\x96\xbe"))};
    juce::TextButton undoButton_{"Undo"}, redoButton_{"Redo"}, keysButton_{"Keys"};
    // Mood light: on/off, and its options (motion, colours, behind the tracks or full screen).
    juce::TextButton moodButton_{"Mood"}, moodMenuButton_{juce::String(juce::CharPointer_UTF8("\xe2\x96\xbe"))};
    std::unique_ptr<class MoodController> mood_;
    void updateMoodButton();
    // The audio region editor, docked at the bottom like the Piano Roll (double-click a region, or E).
    std::unique_ptr<juce::Component> audioEditor_;
    void openAudioEditor(const std::string& trackId, const std::string& clipId);
    void closeAudioEditor();
    bool audioEditorShown() const { return audioEditor_ && audioEditor_->isVisible(); }
    void addCountInItems(juce::PopupMenu& m);
    void updateCountInButton();
    // File/device actions: toolbar on larger screens, "More" menu on phones.
    juce::TextButton newButton_{"New Demo"}, openButton_{"Open"}, saveButton_{"Save"};
    juce::TextButton audioButton_{"Audio"}, scanButton_{"Scan Plugins"}, moreButton_{"More"};
    juce::Label status_;
    juce::String note_;          // a short message from an edit command, shown for a few seconds
    juce::uint32 noteUntil_ = 0;
    ynot::LibraryWatcher sunoWatcher_;
    int sunoTick_ = 0;
    ArrangeView arrange_;
    CounterDisplay counter_;
    InspectorView inspector_;
    bool inspectorVisible_ = true, compatPanelVisible_ = false;
#if !(JUCE_MAC || JUCE_IOS || JUCE_ANDROID)
    juce::MenuBarComponent menuBar_{this};
#endif
    MixerView mixer_;
    StepSequencerView steps_;
    SamplerView sampler_;
    PianoRollView pianoRoll_;
    std::unique_ptr<CollabSession> collab_;
    // On-screen keyboard: plays armed instrument tracks exactly like a MIDI controller.
    // While it's open, the computer keyboard plays notes too ("musical typing").
    class TypingKeyboard : public juce::MidiKeyboardComponent {
    public:
        using juce::MidiKeyboardComponent::MidiKeyboardComponent;
        // Cmd/Ctrl shortcuts (undo, save...) and unmapped keys (Space, Return) go to the window.
        bool keyPressed(const juce::KeyPress& k) override {
            if (k.getModifiers().isCommandDown() || k.getModifiers().isCtrlDown()) return false;
            return juce::MidiKeyboardComponent::keyPressed(k);
        }
        bool keyStateChanged(bool isKeyDown) override {
            if (juce::ModifierKeys::currentModifiers.isCommandDown() || juce::ModifierKeys::currentModifiers.isCtrlDown())
                return false;
            return juce::MidiKeyboardComponent::keyStateChanged(isKeyDown);
        }
    };
    TypingKeyboard keyboard_;
    PlayControls playControls_;      // Octave, Transpose, pitch and mod wheels, Piano/Controller switch
    ControllerView controllerView_;  // the 25-key controller picture, lit as you play

    // Compatibility: side panel on larger screens, summary button + dialog on phones.
    juce::Label compatTitle_;
    juce::ComboBox target_;
    juce::TextButton prepareButton_{"Prepare for iPhone & Android"};
    juce::TextButton compatSummary_;
    juce::TextEditor compat_;
    juce::String compatText_;
    std::unique_ptr<juce::FileChooser> chooser_;
    bool scanning_ = false;
};

}  // namespace ynotapp
