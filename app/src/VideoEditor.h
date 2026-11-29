// Ynot Video: the music video editor, laid out like a pro video editor.
//   top left:  Browser  (your photos, plus generators: Visualizer, Gradient, Title)
//   top middle: Viewer   (live preview with the look applied; plays with the song)
//   top right: Inspector (clip settings, colour wheels, curves, exposure/temperature/...)
//   bottom:    Timeline (connected clips above the primary storyline, the song's waveform below)
// Keys follow the common video-editor set: Space/J/K/L play, arrows step frames, Up/Down jump
// between edits, A select, B blade, Cmd+B blade at the playhead, E append, W insert, Q connect,
// Delete ripple-delete, Cmd+Z undo, Cmd+E share (export). Everything is rendered on this
// computer for free; nothing is uploaded.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <atomic>

#include "Session.h"
#include "Theme.h"
#include "VideoMaker.h"

namespace ynotapp {

class VideoEditor : public juce::Component, private juce::Timer {
public:
    VideoEditor(Session& session, const Theme& theme);
    ~VideoEditor() override;
    static void show(Session& session, const Theme& theme);

    void resized() override;
    void paint(juce::Graphics& g) override;
    bool keyPressed(const juce::KeyPress& key) override;

    // For tests and screenshots.
    const ynot::VideoEdit& edit() const { return edit_; }
    void setSectionForTesting(std::shared_ptr<VideoSection> s);
    void selectClipForTesting(const std::string& id) { selectClip(id); }
    double playhead() const { return playhead_; }
    void editForTesting(const std::function<void(ynot::VideoEdit&)>& fn) { change(fn); }
    void setPlayheadForTesting(double t) { setPlayhead(t); }
    void showCaptionsTabForTesting() { showCaptionsTab(true); }

    class Timeline;
    class Viewer;
    class Inspector;
    class Browser;
    class ColorWheelControl;
    class CaptionPanel;
    class CurveEditor;

private:
    friend class Timeline;
    friend class Viewer;
    friend class Inspector;
    friend class Browser;
    friend class CaptionPanel;

    enum class Tool { Select, Blade };

    void timerCallback() override;
    // Edits go through here: undo snapshot, save, refresh.
    void change(const std::function<void(ynot::VideoEdit&)>& fn, bool undoStep = true);
    void undo();
    void redo();
    void selectClip(const std::string& id);
    ynot::VideoClip* selected();
    void setPlayhead(double t);
    void togglePlay();
    void stop();
    void refreshPreview();
    void rebuildRenderer();
    void renderSection();  // the song section the video uses (background)
    void autoEditToBeat();
    void importPhotos();
    void exportVideo();
    void syncSelectedToSong();  // lip sync: line the clip's sound up with the song
    // Caption tap sync: plays from the start; each tap (T or Return) marks a line (or word).
    void startTapSync(bool words);
    void tap();
    void finishTapSync();
    void showCaptionsTab(bool captions);
    // AI caption timing: Whisper listens to the chosen vocal tracks, your lyrics take its timing.
    void autoSyncCaptions(const std::vector<std::string>& trackIds, int modelIndex, const std::string& lyrics);
    void downloadWhisperModel(int modelIndex, std::function<void()> then);
    void chooseStart();
    ynot::VideoClip browserItemClip() const;  // what the Browser's selection would add
    double frameDuration() const { return 1.0 / std::max(1, edit_.fps); }

    Session& session_;
    const Theme& theme_;
    ynot::VideoEdit edit_;
    std::vector<ynot::VideoEdit> undo_, redo_;
    VideoCodec codec() const;
    std::string selectedId_;
    Tool tool_ = Tool::Select;
    double playhead_ = 0;
    bool playing_ = false;
    double playStartWall_ = 0, playStartAt_ = 0;

    std::shared_ptr<VideoSection> section_;  // null while rendering
    std::atomic<bool> busy_{false};
    std::shared_ptr<std::atomic<bool>> cancel_ = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    std::unique_ptr<class VideoRenderer> renderer_;
    juce::Image preview_;
    bool previewDirty_ = true;

    juce::ComboBox look_, format_, fps_, codec_, cutSync_;
    juce::TextButton start_, autoEdit_{"Auto Edit to the Beat"}, import_{"Import Media..."}, selectTool_{"Select (A)"},
        bladeTool_{"Blade (B)"}, share_{"Share..."}, aiVideo_{"AI Video..."};
    juce::Slider length_;
    juce::Label lengthLabel_, status_;
    std::unique_ptr<Browser> browser_;
    std::unique_ptr<Viewer> viewer_;
    std::unique_ptr<Inspector> inspector_;
    std::unique_ptr<Timeline> timeline_;
    std::unique_ptr<CaptionPanel> captionPanel_;
    juce::TextButton inspectorTab_{"Inspector"}, captionsTab_{"Captions"};
    bool tapMode_ = false, tapWords_ = false;
    std::vector<double> taps_;
    std::unique_ptr<juce::URL::DownloadTask> download_;
    std::unique_ptr<juce::URL::DownloadTaskListener> downloadListener_;
    std::unique_ptr<juce::FileChooser> chooser_;
};

}  // namespace ynotapp
