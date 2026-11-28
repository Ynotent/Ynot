// "Suno folder": Suno has no public way for other apps to sign in and sync a library, so Ynot
// watches the folder your Suno downloads go into. New songs and stems appear in File > Suno
// Folder once they've finished downloading; add them to the song, as stems on their own
// tracks, or to the Sampler. Each import is logged in Sample Clearance as made with Suno.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <set>

#include "Session.h"
#include "Theme.h"
#include "ynot/library_folder.hpp"

namespace ynotapp {

struct SunoSettings {
    juce::File folder;      // empty = not set up yet
    bool paidPlan = false;  // songs made on Pro/Premier (commercial use allowed)
    static SunoSettings load();
    void save() const;
    static juce::File defaultFolder();  // ~/Music/Suno Downloads
};

// Files already shown in the panel (so "new" badges and notifications happen once).
std::set<std::string> sunoKnownFiles();
void markSunoFilesKnown(const std::vector<ynot::LibraryFile>& files);

// Unpacks .zip downloads (Suno stems can come zipped) into a folder next to the zip, once.
int unzipNewArchives(const juce::File& folder);

class SunoFolderPanel : public juce::Component, private juce::ListBoxModel, private juce::Timer {
public:
    SunoFolderPanel(Session& session, const Theme& theme);
    ~SunoFolderPanel() override;
    void resized() override;
    void paint(juce::Graphics& g) override;
    static void show(Session& session, const Theme& theme, std::function<void(const std::string&)> onSampler = {});
    std::function<void(const std::string&)> onSampler;

private:
    int getNumRows() override;
    void paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool selected) override;
    void listBoxItemDoubleClicked(int row, const juce::MouseEvent&) override;
    void timerCallback() override;
    void rescan();
    void chooseFolder();
    const ynot::LibraryFile* selected() const;
    void addFiles(std::vector<ynot::LibraryFile> files, bool asStems);
    void creditNewMedia(const std::set<std::string>& mediaBefore, const std::string& fileName);

    Session& session_;
    const Theme& theme_;
    SunoSettings settings_;
    std::vector<ynot::LibraryFile> files_;
    std::set<std::string> newOnes_;
    juce::ListBox list_;
    juce::Label folderLabel_, hint_, status_;
    juce::ToggleButton paid_{"My Suno songs were made on a paid plan (Pro or Premier)"};
    juce::TextButton choose_{"Choose folder..."}, reveal_{"Show folder"}, openSuno_{"Open suno.com"},
        preview_{"Preview"}, stop_{"Stop"}, add_{"Add to song"}, stems_{"Add all stems"}, sampler_{"Add to Sampler"},
        close_{"Close"};
    std::unique_ptr<juce::FileChooser> chooser_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace ynotapp
