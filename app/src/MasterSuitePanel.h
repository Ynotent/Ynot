// Ynot Master Suite window: a colourful real-time spectrum (before and after), meters, the five
// modules (EQ, Dynamics, Imager, Exciter, Maximizer) with on/off and order, presets, and a
// level-matched compare. Every change is heard immediately while the song plays.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "Session.h"
#include "Theme.h"
#include "ynot/master_suite.hpp"

namespace ynotapp {

class MasterSuitePanel : public juce::Component, private juce::Timer {
public:
    MasterSuitePanel(Session& session, const Theme& theme, const std::string& pluginId);
    ~MasterSuitePanel() override;
    // Adds the suite to the Stereo Out if it isn't there, then opens its window.
    static void open(Session& session, const Theme& theme);
    static void show(Session& session, const Theme& theme, const std::string& pluginId);
    static std::string ensureOnMaster(Session& session);

    void resized() override;
    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override;
    bool keyPressed(const juce::KeyPress& key) override;  // Space plays / stops from here too

    // Tests and screenshots.
    void applyPreset(int index);
    void selectModule(int m);
    const ynot::MasterSuiteSettings& settings() const { return settings_; }
    void feedForTesting();  // fills the spectrum from the live link now

private:
    void timerCallback() override;
    void changed(bool commitNow = false);  // settings_ edited: heard now, saved shortly
    void commit();
    void buildControls();
    void updateSpectrum();
    float freqToX(double hz) const;
    double xToFreq(float x) const;
    float dbToY(double db) const;       // spectrum level
    float eqDbToY(double db) const;     // EQ curve
    double yToEqDb(float y) const;
    juce::Point<float> eqNode(int band) const;

    Session& session_;
    const Theme& theme_;
    std::string pid_;
    std::shared_ptr<ynot::MasterSuiteLive> live_;
    ynot::MasterSuiteSettings settings_;
    bool dirty_ = false;
    int quietTicks_ = 0;
    int module_ = 4;  // 0..3 modules, 4 Maximizer
    juce::Label title_;
    juce::ComboBox preset_;
    juce::TextButton compare_{"Compare (same loudness)"}, bypass_{"Suite on"};
    struct ModuleTile {
        juce::TextButton name, power{"On"}, left{"<"}, right{">"};
    };
    std::array<ModuleTile, 5> tiles_;
    struct Knob {
        juce::Slider slider;
        juce::Label label;
        std::function<double()> get;
        std::function<void(double)> set;
    };
    std::vector<std::unique_ptr<Knob>> knobs_;
    juce::Rectangle<int> spectrum_, meters_, tilesArea_, controlsArea_;
    static constexpr int kBins = 256;
    std::array<float, kBins> pre_{}, post_{};
    uint32_t lastWritten_ = 0, seenWritten_ = 0;
    int silentTicks_ = 0;
    int dragBand_ = -1;
    float inPeak_ = 0, outPeak_ = 0;
};

}  // namespace ynotapp
