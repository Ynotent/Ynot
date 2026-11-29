// Plugin Manager (the toolbar's Plugins button): every plugin on this computer from every
// developer, by name, developer, format and kind; install a plugin (drag it in, or choose a
// .vst3 / .component file, or run a developer's installer), add folders some developers
// install into, scan for new plugins, retry ones that failed, rescan everything.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

#include "JucePluginHost.h"
#include "Theme.h"

namespace ynotapp {

class PluginManager : public juce::Component, public juce::FileDragAndDropTarget, private juce::ListBoxModel, private juce::Timer {
public:
    // `scan` runs a scan in the background and calls back when it's done.
    PluginManager(JucePluginHost& host, const Theme& theme, std::function<void(std::function<void()>)> scan,
                  std::function<void()> saveCache);
    ~PluginManager() override;
    static void show(JucePluginHost& host, const Theme& theme, std::function<void(std::function<void()>)> scan,
                     std::function<void()> saveCache);

    void resized() override;
    void paint(juce::Graphics& g) override;
    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;
    void install(const juce::Array<juce::File>& files);  // plugins or installers
    int rowCount() const { return static_cast<int>(rows_.size()); }
    void refreshList();

private:
    int getNumRows() override { return static_cast<int>(rows_.size()); }
    void paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool selected) override;
    void timerCallback() override;
    void runScan();

    JucePluginHost& host_;
    const Theme& theme_;
    std::function<void(std::function<void()>)> scan_;
    std::function<void()> saveCache_;
    juce::TextEditor search_;
    juce::TextButton scanButton_{"Scan for New Plugins"}, installButton_{"Install Plugin..."}, folderButton_{"Add Folder..."},
        retryButton_{"Retry Failed"}, rescanButton_{"Rescan All"};
    juce::ListBox list_;
    juce::Label summary_, status_, formats_;
    std::vector<juce::PluginDescription> rows_;
    std::unique_ptr<juce::FileChooser> chooser_;
    bool dragging_ = false, scanning_ = false;
    std::vector<juce::File> waitingInstallers_;  // re-scan once these developer installers finish
    int pollCount_ = 0;
};

}  // namespace ynotapp
