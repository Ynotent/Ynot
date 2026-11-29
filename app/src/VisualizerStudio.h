// Visualizer Studio: a music visualizer video of your song, ready to post. Pick a template
// (Aurora Night, Trap Tunnel, Silk Dream...), how it syncs to the music (beat, bass, energy,
// bars), the scene, the format and the length; watch the preview with the song; export an
// MP4 (or ProRes). Made on this device by Ynot's own generative code: no watermark, no stock
// footage, nothing licensed from anyone else, so the video is yours to use commercially.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <atomic>
#include <memory>

#include "Session.h"
#include "Theme.h"
#include "VideoMaker.h"
#include "ynot/visual_scenes.hpp"

namespace ynotapp {

class VisualizerStudio : public juce::Component, private juce::Timer {
public:
    VisualizerStudio(Session& session, const Theme& theme);
    ~VisualizerStudio() override;
    static void show(Session& session, const Theme& theme);

    void resized() override;
    void paint(juce::Graphics& g) override;

    // The edit that would be exported (tests, screenshots).
    ynot::VideoEdit makeEdit() const;
    void setSectionForTesting(std::shared_ptr<VideoSection> s);
    void selectTemplate(const std::string& id);
    void setPreviewFrameForTesting(int f) { frame_ = f; }

private:
    void timerCallback() override;
    void renderSection();
    void exportVideo();
    void togglePreviewPlay();
    juce::Rectangle<int> previewArea() const;
    VideoCodec codec() const;

    Session& session_;
    const Theme& theme_;
    std::string templateId_ = "aurora";
    juce::OwnedArray<juce::TextButton> templates_;
    juce::ComboBox sync_, scene_, format_, length_, codec_;
    juce::Label syncLabel_{{}, "Sync to the music"}, sceneLabel_{{}, "Scene"}, formatLabel_{{}, "Format"},
        lengthLabel_{{}, "Length"}, codecLabel_{{}, "File"}, description_, status_, rights_;
    juce::TextButton play_{"Play preview"}, export_{"Export Video..."};
    juce::ProgressBar* progressBar_ = nullptr;
    double progress_ = 0;

    std::shared_ptr<VideoSection> section_;
    std::vector<ynot::SceneDrive> drives_;
    int frame_ = 0;
    bool playing_ = false;
    double playStart_ = 0;
    std::atomic<bool> busy_{false};
    std::shared_ptr<std::atomic<bool>> cancel_ = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    std::unique_ptr<juce::FileChooser> chooser_;
};

}  // namespace ynotapp
