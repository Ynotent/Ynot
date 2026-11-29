// Loop Browser (O): Ynot's factory loops plus the loops in your own folders (Music/Ynot/Loops
// and any folders you add), with tempo, key and kind. Click to preview (in the song's tempo),
// double-click or "Add to song" to put it at the playhead, or drag it onto a track. Loops follow
// the song's tempo when they're added.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <atomic>
#include <memory>

#include "Session.h"
#include "Theme.h"
#include "ynot/loop_library.hpp"

namespace ynotapp {

class LoopBrowser : public juce::Component, public juce::DragAndDropContainer, private juce::ListBoxModel {
public:
    LoopBrowser(Session& session, const Theme& theme);
    ~LoopBrowser() override;
    // Opens (or brings forward) the Loop Browser window; toggles it closed if `toggle` and open.
    static void show(Session& session, const Theme& theme, bool toggle = false);
    static void closeWindow();  // at shutdown

    void resized() override;
    void paint(juce::Graphics& g) override;
    bool shouldDropFilesWhenDraggedExternally(const juce::DragAndDropTarget::SourceDetails& d, juce::StringArray& files,
                                              bool& canMoveFiles) override;

    // For tests and screenshots.
    void rescan();
    void setLoopsForTesting(std::vector<ynot::LoopInfo> loops);
    int visibleCount() const { return static_cast<int>(shown_.size()); }
    void setQuery(const juce::String& q);
    void setCategory(const juce::String& c);
    juce::File fileFor(const ynot::LoopInfo& l);  // factory loops are written out on first use
    void addToSong(int row);

    static juce::File loopsFolder();  // Music/Ynot/Loops
    static juce::StringArray extraFolders();
    static void addExtraFolder(const juce::File& dir);

private:
    int getNumRows() override;
    void paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool selected) override;
    void listBoxItemClicked(int row, const juce::MouseEvent&) override;
    void listBoxItemDoubleClicked(int row, const juce::MouseEvent&) override;
    juce::var getDragSourceDescription(const juce::SparseSet<int>& rows) override;
    void refilter();
    void preview(int row);
    void scanDone(std::vector<ynot::LoopInfo> found);

    Session& session_;
    const Theme& theme_;
    std::vector<ynot::LoopInfo> all_, shown_;
    juce::String category_ = "All";
    juce::ComboBox source_;
    juce::TextEditor search_;
    juce::ComboBox kind_, key_, tempo_;  // drop-down filters
    juce::ListBox list_;
    juce::ToggleButton previewTempo_{"Preview in song tempo"}, follow_{"Follow song tempo"};
    juce::TextButton stop_{"Stop"}, add_{"Add to song"}, addFolder_{"Add folder..."}, rescan_{"Rescan"},
        openFolder_{"Show Loops folder"};
    juce::Label status_;
    std::unique_ptr<juce::FileChooser> chooser_;
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);
    int previewToken_ = 0;
};

}  // namespace ynotapp
