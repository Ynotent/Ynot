// Ynot AI Studio: generate, reconstruct and separate music on this computer.
//   Generate: prompt + lyrics boxes, mode (song, instrumental, vocals only, one instrument,
//             reconstruct, remix, regenerate a section, extend), influence/creativity sliders,
//             melody/chord/rhythm/vocal preservation, tempo & key lock, exclusions.
//   Stems:    exact 6 stems (they add back up to the mix) or detailed 12 stems (AI-rebuilt);
//             preview, mute, solo, regenerate, replace, drag to the timeline, 24-bit WAV export.
//   Analyze:  tempo, key, chords, melody, rhythm, structure, instrumentation and vocals of the
//             source, then use it as the reference for Generate.
// A live display at the top moves with whatever is playing.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "Session.h"
#include "Theme.h"

namespace ynotapp {

class AiStudioPanel;

struct AiStudio {
    static void open(Session& session, const Theme& theme);
    // Opens with a file as the source (e.g. the Original Idea window's "AI generated" sounds).
    static void openWithSource(Session& session, const Theme& theme, const juce::File& audioFile, int task);
    static AiStudioPanel* panelForTesting();
    static void closeAll();  // at quit, before the session goes
};
// The arrangement's selected region (track id, clip id), for "Selected region" as the source.
void setAiStudioSelectionProvider(std::function<std::pair<std::string, std::string>()> f);

class AiStudioPanel : public juce::Component, private juce::Timer {
public:
    AiStudioPanel(Session& session, const Theme& theme);
    ~AiStudioPanel() override;
    void paint(juce::Graphics& g) override;
    void resized() override;

    void showPage(int page);  // 0 Generate, 1 Stems, 2 Analyze, 3 My AI Tracks
    void useFileAsSource(const juce::File& f);
    void setTask(int task);
    void focusFirstTextBox() {  // the box typed in last, else the prompt
        auto* t = lastText_ != nullptr && lastText_->isShowing() ? lastText_ : (prompt_.isShowing() ? &prompt_ : nullptr);
        if (t) t->grabKeyboardFocus();
        else grabKeyboardFocus();
    }
    juce::TextEditor* lastText_ = nullptr;

    // ---- self tests
    void setSourceForTesting(ynot::AudioBuffer audio, const juce::String& name);
    void setPromptForTesting(const juce::String& prompt, const juce::String& lyrics);
    void generateForTesting() { generate(); }
    void separateForTesting(bool exact) { separate(exact); }
    void analyzeForTesting() { analyze(); }
    void regenerateStemForTesting(int i) { regenerateStem(i); }
    void loopStemForTesting(int i, int from, int to, double bpm) {
        loopFrom_.setSelectedId(from, juce::sendNotificationSync);
        loopTo_.setSelectedId(to, juce::sendNotificationSync);
        loopBpm_.setValue(bpm);
        loopStem(i);
    }
    void restoreStemForTesting(int i) { restoreStem(i); }
    const ynot::AudioBuffer& stemAudioForTesting(int i) const { return stems_[static_cast<size_t>(i)].audio; }
    bool busyForTesting() const { return running_; }
    int resultCountForTesting() const { return static_cast<int>(results_.size()); }
    int stemCountForTesting() const { return static_cast<int>(stems_.size()); }
    int libraryCountForTesting() const { return static_cast<int>(library_.size()); }
    static juce::File libraryDir();  // ~/Music/Ynot AI Tracks: every finished AI track is saved here
    juce::String statusForTesting() const { return status_.getText(); }
    juce::String promptTextForTesting() const { return prompt_.getText(); }
    juce::Point<int> promptScreenCentreForTesting() const { return prompt_.getScreenBounds().getCentre(); }
    juce::String analysisForTesting() const;
    std::vector<std::string> addStemsToTimelineForTesting() { return addStemsToTimeline(); }
    bool exportStemsForTesting(const juce::File& dir) { return exportStems(dir); }
    void addResultToTimelineForTesting(int i) { addResultToTimeline(i); }
    void playResultForTesting(int i) { playResult(i); }
    void toggleStemForTesting(int i, bool mute, bool solo);
    ynot::AudioBuffer stemMixForTesting() const { return stemMix(); }
    float visualLevelForTesting() const;

    struct Source {
        juce::String name;
        std::shared_ptr<const ynot::AudioBuffer> audio;
        int64_t startTick = -1;  // where it sits on the timeline (a region), -1 if not on it
    };
    struct Result {
        juce::String name;
        ynot::AudioBuffer audio;
    };
    struct LibItem {
        juce::File file;
        juce::String name, info;
        std::vector<float> peaks;
    };
    struct Stem {
        std::string id;
        juce::String label;
        juce::Colour colour;
        ynot::AudioBuffer audio;
        bool mute = false, solo = false;
        ynot::AudioBuffer original;  // before "Loop bars" (empty when not looped)
    };

private:
    friend class AiStudioRows;
    void timerCallback() override;
    void refreshEngine();
    void generate();
    void separate(bool exact);
    void analyze();
    void regenerateStem(int i);
    void loopStem(int i);
    void restoreStem(int i);
    void replaceStem(int i);
    void dragStem(int i);
    void playStem(int i);
    void playResult(int i);
    void play(std::shared_ptr<const ynot::AudioBuffer> audio, const juce::String& what);
    void addResultToTimeline(int i);
    std::vector<std::string> addStemsToTimeline();
    bool exportStems(const juce::File& dir);
    ynot::AudioBuffer stemMix() const;
    void chooseSource();
    void sourceFromSelection();
    void rebuildRows();
    void setRunning(bool on, const juce::String& what);
    void runJob(std::function<void(const std::atomic<bool>& cancel, std::function<void(const juce::String&)> progress)> work);
    juce::File writeSourceWav(const ynot::AudioBuffer& a, const juce::String& tag) const;
    ynot::AiMusicRequest buildRequest() const;

    Session& session_;
    const Theme& theme_;
    int page_ = 0;
    Source source_;
    std::vector<Result> results_;
    std::vector<LibItem> library_;
    bool pendingGenerate_ = false;
    void loadLibrary();
    void saveToLibrary(const juce::String& name, const ynot::AudioBuffer& audio, const juce::String& info);
    std::shared_ptr<const ynot::AudioBuffer> libraryAudio(int i);
    std::vector<Stem> stems_;
    juce::String stemsOf_;
    struct Analysis {
        bool done = false;
        juce::StringArray titles, lines;
        double bpm = 0;
        std::string key;
    } analysis_;

    // header
    juce::Label title_, subtitle_, enginePill_;
    juce::TextButton engineButton_{"Set Up AI Engine"}, logButton_{"Log"};
    juce::ComboBox pageBox_, memoryBox_;
    juce::TextButton tabs_[4] = {juce::TextButton("Generate"), juce::TextButton("Stems"), juce::TextButton("Analyze"),
                                 juce::TextButton(juce::CharPointer_UTF8("\xe2\x99\xab My AI Tracks"))};
    juce::TextButton openFolder_{"Show folder"}, refreshLibrary_{"Refresh"};
    // live display
    class LiveVisual;
    std::unique_ptr<LiveVisual> visual_;
    // source row
    juce::Label sourceLabel_;
    juce::ComboBox sourceBox_;
    // generate
    juce::ComboBox mode_, instrument_, variations_;
    juce::TextEditor prompt_, lyrics_, exclude_;
    juce::ComboBox insertSection_;
    juce::Label promptLabel_, lyricsLabel_;
    struct Knob {
        juce::Slider slider;
        juce::Label label;
    };
    Knob refInf_, promptInf_, creativity_, duration_;
    juce::ToggleButton keepMelody_{"Melody"}, keepChords_{"Chords"}, keepRhythm_{"Rhythm"}, keepVocals_{"Vocals"},
        lockTempoKey_{"Lock original tempo & key"}, quality_{"Best quality (slower)"};
    juce::Label keepLabel_, excludeLabel_, regionLabel_;
    juce::Slider regionStart_, regionEnd_;
    juce::TextButton generate_{"Generate"};
    // stems
    juce::ComboBox stemMode_;
    juce::Label loopLabel_, loopToLabel_;
    juce::ComboBox loopFrom_, loopTo_;  // bars 1-32
    juce::Slider loopBpm_;
    juce::TextButton separate_{"Separate"}, playMix_{"Play mix"}, stopButton_{"Stop"}, addAll_{"Add all to timeline"},
        exportStems_{"Export 24-bit WAV..."};
    // analyze
    juce::TextButton analyze_{"Analyze"}, useAsReference_{"Use as reference in Generate"};
    // shared
    juce::Viewport rowsView_;
    std::unique_ptr<juce::Component> rows_;
    juce::Label status_;
    double progress_ = -1;
    juce::ProgressBar progressBar_{progress_};
    juce::TextButton cancel_{"Cancel"};
    bool running_ = false;
    int ticks_ = 0;
    std::shared_ptr<std::atomic<bool>> cancelFlag_ = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<const ynot::AudioBuffer> playing_;
    juce::String playingName_;
    std::unique_ptr<juce::FileChooser> chooser_;
    juce::Rectangle<int> controlsArea_;
};

}  // namespace ynotapp
