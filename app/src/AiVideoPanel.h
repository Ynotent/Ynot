// Ynot AI Video: generate short clips on this Mac with Wan 2.2 TI2V-5B (open model, Apache 2.0)
// through Apple's MLX (mlx-video, MIT). Free and private; one-time setup downloads the engine
// and model (about 24 GB, converted to MLX), then clips are made offline. Mac with Apple silicon
// only. Clips land in the song's video folder, ready for the timeline.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <atomic>

#include "Theme.h"
#include "ynot/ai_video.hpp"

namespace ynotapp {

juce::File aiVideoEngineDir();
bool aiVideoEngineReady();
bool aiVideoSupportedHere(juce::String* why = nullptr);
// Screenshots/tests: preview the Mac screens elsewhere (0 = real, 1 = not set up, 2 = ready).
extern int aiVideoPreviewState;

class AiVideoPanel : public juce::Component, private juce::Timer {
public:
    AiVideoPanel(const Theme& theme, juce::File outputDir, int aspect, juce::File photo);
    ~AiVideoPanel() override;
    static void show(const Theme& theme, const juce::File& outputDir, int aspect, const juce::File& photo,
                     std::function<void(const juce::File&)> onClipMade);
    std::function<void(const juce::File&)> onClipMade;

    void resized() override;
    void paint(juce::Graphics& g) override;

private:
    void timerCallback() override;
    void refresh();
    void setUp();
    void generate();
    struct ChainState {
        ynot::AiVideoRequest request;
        std::vector<double> parts;
        std::vector<juce::File> files;
        juce::File out, work;
    };
    void generatePart(std::shared_ptr<ChainState> st, size_t index);
    void joinParts(std::shared_ptr<ChainState> st);
    void cancel();
    // Runs commands one after another in the background, streaming their output to the log.
    void runSteps(std::vector<ynot::Command> steps, std::function<void(bool ok, const juce::String& lastOutput)> done);
    void log(const juce::String& line);

    const Theme& theme_;
    juce::File outputDir_, photo_;
    juce::Label title_, info_, status_;
    juce::TextButton setup_{"Set Up AI Video (one time)"}, generate_{"Generate Clip"}, cancel_{"Cancel"}, close_{"Close"},
        copyLog_{"Copy log"};
    juce::ToggleButton deleteOriginal_{"Delete the original download after converting (saves about 24 GB)"};
    juce::ToggleButton usePhoto_;
    juce::ComboBox quality_, aspect_, precision_;
    juce::Slider seconds_;
    juce::TextEditor prompt_, negative_, log_;
    std::shared_ptr<std::atomic<bool>> cancelFlag_ = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    std::atomic<bool> running_{false};
    double started_ = 0;
    juce::String stepLabel_;
    struct LogBuffer {
        juce::CriticalSection lock;
        juce::StringArray lines;
    };
    std::shared_ptr<LogBuffer> logBuf_ = std::make_shared<LogBuffer>();
public:
    static juce::File logFile();  // every setup / generate run is also written here
    void startSetupForTesting() { setUp(); }
    juce::String logTextForTesting() const { return log_.getText(); }
    juce::String statusForTesting() const { return status_.getText(); }
};

}  // namespace ynotapp
