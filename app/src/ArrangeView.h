// Arrangement view: ruler, track headers and clip lanes, shared by all platforms.
//
// Input is unified across mouse, keyboard and touch:
//   drag clip body ............ move (snaps to grid; can move to another track of the same kind)
//   drag clip edge ............ trim (touch gets wider edge zones)
//   double-click / double-tap . split at that point
//   right-click / long-press .. clip menu (split, delete)
//   click ruler / empty lane .. move the playhead
//   Ctrl/Cmd+wheel, trackpad pinch, two-finger pinch .. zoom; Shift+wheel / two-finger drag .. scroll
// Every edit goes through ynot_core's edit functions via Session::edit(), so it
// behaves identically on every platform and is undoable.
#pragma once

#include <optional>

#include "ynot/mood_light.hpp"

#include <juce_gui_basics/juce_gui_basics.h>

#include <map>

#include "Session.h"
#include "Theme.h"
#include "ynot/edit.hpp"
#include "ynot/ui_layout.hpp"

namespace ynotapp {

class ArrangeView : public juce::Component, private juce::Timer {
public:
    ArrangeView(Session& session, JucePluginHost& host, const Theme& theme);
    ~ArrangeView() override;

    void setLayout(const ynot::LayoutDecision& layout);
    void refresh();  // project changed

    // Commands also reachable from keyboard / menus / toolbar.
    bool splitSelectedAtPlayhead();
    bool deleteSelected();
    // Selected clip (empty ids if none) and whether it's MIDI, for toolbar/menu commands.
    std::string selectedTrackId() const { return selected_.trackId; }
    std::string selectedClipId() const { return selected_.clipId; }
    bool selectedIsMidi() const;
    // Track menu: instrument, effects (add/open/bypass/reorder/remove), freeze, rename, delete.
    void showTrackMenu(const std::string& trackId, juce::Component* target);
    void renameTrackDialog(const std::string& trackId, const std::string& current);
    // Time stretch (ratio relative to the clip's original length); errors are shown in a dialog.
    void stretchClip(const std::string& trackId, const std::string& clipId, double ratio, ynot::StretchMode mode);
    int64_t clipStartTick(const std::string& trackId, const std::string& clipId) const;
    // Change Tempo: the clip's own tempo (detected, editable) -> the tempo you want; the audio is
    // time-stretched to it (pitch kept, or Varispeed like tape).
    void changeTempoDialog(const std::string& trackId, const std::string& clipId);
    void matchTempoDialog(const std::string& trackId, const std::string& clipId, ynot::StretchMode mode);
    void customStretchDialog(const std::string& trackId, const std::string& clipId, ynot::StretchMode mode,
                             double currentRatio);

    // Audio import hooks (set by the main window).
    std::function<void(const juce::Array<juce::File>&, const std::string& trackId, int64_t startTick)> onImportFiles;
    std::function<void(const std::string& trackId)> onImportRequest;
    // A .mid file: its parts become regions at `tick` (on `ontoTrackId` if it's one part
    // dropped on an instrument track, else new instrument tracks).
    bool importMidiFile(const juce::File& f, const std::string& ontoTrackId, int64_t tick);
    // A region as a file to drag out (audio: 24-bit WAV, MIDI: .mid); invalid on failure.
    juce::File regionToFile(const std::string& trackId, const std::string& clipId);
    // The track shown in the inspector: the last clicked track or clip (else the first track).
    std::string focusedTrackId() const;
    void focusTrack(const std::string& trackId);
    // Track selection: click a track name to select it, Cmd-click to add or remove one,
    // Shift-click to select a range. Drag selected track names up or down to reorder them
    // together; Option+Cmd+Up/Down moves them one row.
    const std::vector<std::string>& selectedTracks() const { return selectedTracks_; }
    bool isTrackSelected(const std::string& id) const;
    void selectTrackClick(const std::string& id, bool toggle, bool range);
    void setSelectedTracks(std::vector<std::string> ids);
    bool moveSelectedTracks(int rows);
    bool moveSelectedTracksTo(int toIndex);
    // Option+Up/Down: the selected regions move to the track above/below, keeping their layout.
    bool moveSelectionAcrossTracks(int rows);
    std::function<void(const std::string& trackId)> onFocusTrackChanged;
    // Open a MIDI clip in the step sequencer (set by the main window).
    std::function<void(const std::string& trackId, const std::string& clipId)> onOpenPattern;
    std::function<void(const std::string& trackId)> onOpenSampler;
    std::function<void(const std::string& trackId, const std::string& clipId)> onOpenPianoRoll;  // show the sampler panel for a track
    bool hasSelection() const { return !selected_.clipId.empty(); }
    // Mouse selection: drag a box, Shift/Cmd-click to add or remove; edits act on all of them.
    int selectionCount() const { return static_cast<int>(selection_.size()); }
    bool isSelected(const std::string& trackId, const std::string& clipId) const;
    void selectAll();
    void clearSelection();
    bool copySelection();
    bool cutSelection();
    bool paste();  // at the playhead
    bool duplicateSelection();
    // Logic-style region commands (act on the selection). Each returns false if nothing to do.
    bool joinSelection();          // Cmd+J / Glue tool
    // Bounce in Place (Ctrl+Cmd+B): the selected regions (or, with none, the selected tracks'
    // regions) are rendered with their instrument and effects onto a new audio track below,
    // and the originals are muted.
    bool bounceInPlace();
    bool toggleRegionMute();       // Ctrl+M / Mute tool
    bool nudgeSelection(int dir);  // Left/Right (and Option+Left/Right), by the nudge value
    // Nudge value: musical steps follow the time signature; time steps go down to one sample.
    enum class NudgeUnit { Grid, Bar, Beat, Eighth, Sixteenth, ThirtySecond, SixtyFourth, Tick, Ms10, Ms1, Sample };
    void setNudgeUnit(NudgeUnit u) { nudgeUnit_ = u; }
    NudgeUnit nudgeUnit() const { return nudgeUnit_; }
    static juce::String nudgeName(NudgeUnit u);
    // Arrow keys with regions selected: nudge them (default) or select the next region.
    void setArrowsNudge(bool on) { arrowsNudge_ = on; }
    bool arrowsNudge() const { return arrowsNudge_; }
    // After a click on the ruler or empty space, Left/Right move the playhead (Shift: a bar).
    void setPlayheadFocus(bool on);
    bool playheadFocused() const { return playheadFocus_; }
    bool movePlayheadBy(int dir, bool bar);
    // Screen position of a region's loop handle (top of its right edge), for the mouse test.
    std::optional<juce::Point<int>> loopHandleScreenPos(const std::string& trackId, const std::string& clipId) const;
    double tickToXForTesting(int64_t tick) const { return tickToX(tick); }
    bool quantizeSelection();      // Q
    bool reverseSelection();
    bool normalizeSelection();
    bool setFadesOnSelection(double inMs, double outMs);
    void fadeDialog();
    void zoomToSelection();        // Z (whole song when nothing is selected)
    bool setLocatorsBySelection(); // U: cycle range = selection
    void selectAdjacentTrack(int dir);   // Up/Down
    void selectAdjacentRegion(int dir);  // Left/Right on the focused track
    // Logic's selection commands (Shift+F, Shift+I, Shift+E, Shift+M, Shift+T).
    void selectAllFollowing();
    void selectInsideCycle();
    void selectEqualRegions();
    void selectSameTracks();
    void selectMutedRegions();
    void invertSelectionCmd();
    void selectRegionsUsingMedia(const std::string& mediaId);
    std::function<void(const std::string& trackId, const std::string& clipId)> onOpenAudioEditor;
    // Snap / grid, like a pro DAW's Snap menu: 0 = Smart (follows the zoom), -1 = Off, else
    // a fixed value in ticks (a bar, a beat, 1/8, 1/16, triplets...). Hold Shift while dragging
    // to place anything off the grid.
    void setSnap(int64_t ticks);
    int64_t snap() const;  // Bar and Beat follow the time signature
    static juce::String snapName(int64_t ticks, const ynot::Project& p);
    static juce::String noteValueName(int64_t ticks);
    // Smart, Bar, Beat, every straight / dotted / triplet note value (no repeats), Off.
    static std::vector<int64_t> snapChoices(const ynot::Project& p);
    // Waveform colour: 0 track colour, 1 white, 2 black, 3 contrast (complementary colour).
    void setWaveformColour(int mode) { waveColour_ = mode; repaint(); }
    int waveformColour() const { return waveColour_; }

    // Tools (T opens the tool menu, Esc goes back to the Pointer).
    enum class Tool { Pointer, Pencil, Eraser, Scissors, Glue, Mute, Fade };
    static const char* toolName(Tool t);
    Tool tool() const { return tool_; }
    void setTool(Tool t);
    void showToolMenu(juce::Component* target = nullptr);
    std::function<void()> onToolChanged;
    // Every tool and region function in one menu (the toolbar's Tools button).
    juce::PopupMenu toolsAndFunctionsMenu();
    // Right-click on empty space in the tracks: like a pro DAW's workspace menu (paste here,
    // new region, add tracks, import, loop, select, snap, tools) and a View submenu to change
    // how the arrangement looks (track size presets, zoom, automation, follow, waveforms).
    void showWorkspaceMenu(juce::Point<int> screenPos, const std::string& trackId, int64_t tick);
    juce::PopupMenu viewMenu(bool withWindowItems = true);
    // Marker track (top of the ruler): markers and arrangement sections.
    void setMarkerTrackVisible(bool on);
    bool markerTrackVisible() const { return markerRowHeight() > 0; }
    int markerRowHeight() const;
    void addMarkerAtPlayhead();                // Option+'
    void gotoMarker(int dir);                  // Option+. / Option+,  (next / previous)
    juce::PopupMenu addSectionMenu(int64_t tick);
    void renameMarkerDialog(const std::string& id);
    // Window-level view items (Inspector, Mixer, Keys, Mood light...) added by the main window.
    std::function<void(juce::PopupMenu&)> addWindowViewItems;
    std::function<void()> onOpenLoopBrowser;
    std::function<void(ynot::TrackKind)> onNewTrack;
    // Automation (A): each track's lane shows one parameter's curve over its regions.
    // Click to add a point, drag to move, Option/Alt-click to delete, right-click to choose
    // the parameter (Volume, Pan, or a plugin's).
    void setAutomationVisible(bool on);
    bool automationVisible() const { return showAutomation_; }
    std::string automationTarget(const std::string& trackId) const;
    void setAutomationTarget(const std::string& trackId, const std::string& target);
    juce::String automationTargetName(const std::string& trackId, const std::string& target) const;
    void showAutomationMenu(const std::string& trackId);
    std::function<void(const juce::String&)> onMessage;
    std::function<void()> onLoopChanged;
    // S: slice on the fly. onSliceKey gets first go (the Sampler, while its sample plays);
    // while the song plays, S cuts the selected region (or the selected track's region under
    // the playhead) at the playhead; stopped, S solos the track.
    std::function<bool()> onSliceKey;
    // Track heights: drag a track's bottom edge (Option/Alt: every track).
    static constexpr int kMinTrackHeight = 44, kMaxTrackHeight = 360;
    int trackHeight(const std::string& id) const;
    void setTrackHeight(const std::string& id, int h);
    void setAllTrackHeights(int h);
    double pixelsPerBeat() const { return pixelsPerBeat_; }
    juce::Slider& zoomSliderForTesting(bool vertical) { return vertical ? zoomV_ : zoomH_; }
    void scrollTracks(int dir);  // the up/down arrows: one track's worth
    bool sliceAtPlayheadOnTheFly();
    // A region dragged onto another panel (e.g. the Sampler) instead of the tracks.
    std::function<bool(juce::Point<int> screen)> canDropRegionAt;
    std::function<void(juce::Point<int> screen, const std::string& trackId, const std::string& clipId)> onRegionDroppedAt;
    // While playing: Continuous keeps the playhead still and scrolls the song past it (like
    // watching the music go by), Page jumps a page at a time, Off leaves the view alone.
    enum class FollowMode { Continuous, Page, Off };
    void setFollowMode(FollowMode m) { follow_ = m; }
    FollowMode followMode() const { return follow_; }
    void userScrolled() { userScrolledAt_ = juce::Time::getMillisecondCounterHiRes(); }  // pauses following briefly
    // Mood light behind the tracks (nullopt: off).
    void setMood(const std::optional<ynot::MoodFrame>& frame);
    std::function<void(juce::Graphics&, juce::Rectangle<float>, float)> moodPainter;  // set: draws the mood  // the loop was drawn, moved or switched in the ruler  // short status note for the user

    // While the on-screen keyboard is open, letter keys play notes instead of editing.
    void setMusicalTyping(bool on) { musicalTyping_ = on; }

    bool keyPressed(const juce::KeyPress& key) override;
    void resized() override;
    void paint(juce::Graphics&) override;

private:
    class Ruler;
    class Lanes;
    class TrackHeader;
    struct ClipKey {
        std::string trackId, clipId;
        bool operator==(const ClipKey& o) const { return trackId == o.trackId && clipId == o.clipId; }
    };
    void selectOnly(const ClipKey& k);
    void toggleSelected(const ClipKey& k);
    void setSelection(const std::vector<ynot::ClipRef>& refs);
    std::vector<ynot::ClipRef> selectionRefs() const;

    void timerCallback() override;

    // Geometry shared by ruler and lanes.
    int laneX0() const { return stacked_ ? 0 : headerWidth_; }
    double tickToX(int64_t tick) const;
    int64_t xToTick(double x) const;
    int64_t gridTicks() const;
    void zoomAround(double x, double factor);
    void scrollByPixels(double dx);

    Session& session_;
    JucePluginHost& host_;
    const Theme& theme_;
    ynot::LayoutDecision layout_{};
    bool stacked_ = false;
    int headerWidth_ = 420;
    int rowHeight_ = 64;
    int laneHeight_ = 64;
    double pixelsPerBeat_ = 60;
    double scrollBeat_ = 0;
    NudgeUnit nudgeUnit_ = NudgeUnit::Grid;
    bool arrowsNudge_ = true, playheadFocus_ = false;
    ClipKey selected_;               // the primary (last clicked) clip
    std::vector<ClipKey> selection_; // every selected clip, including the primary
    std::vector<ynot::ClipboardItem> clipboard_;
    bool musicalTyping_ = false;
    Tool tool_ = Tool::Pointer;
    int64_t snap_ = 0;
    int snapUnit_ = 0;  // 1 = Bar, 2 = Beat (kept when the time signature changes)
    int waveColour_ = 0;
    bool showAutomation_ = false;
    std::map<std::string, std::string> autoTarget_;
    std::string focusTrack_;
    std::vector<std::string> selectedTracks_;
    std::optional<ynot::MoodFrame> mood_;
    std::map<std::string, int> trackHeights_;
    // Zoom sliders (top right, like a pro DAW): horizontal = time zoom, vertical = track height.
    bool showMarkerTrack_ = false, hideMarkerTrack_ = false;
    juce::Slider zoomH_, zoomV_;
    juce::Label zoomHIcon_, zoomVIcon_;
    void syncZoomSliders();
    juce::ArrowButton scrollUp_{"Scroll up", 0.75f, juce::Colour(0xffb8b8c8)}, scrollDown_{"Scroll down", 0.25f, juce::Colour(0xffb8b8c8)};
    FollowMode follow_ = FollowMode::Continuous;
    double userScrolledAt_ = -1e9;
    float trackDropY_ = -1;  // while dragging track names: where they'd land (Lanes coordinates)
    int trackDropIndex() const;
    void finishTrackDrag();

    std::unique_ptr<Ruler> ruler_;
    std::unique_ptr<Lanes> lanes_;
    juce::Viewport viewport_;

    // Waveform overview per media id: min/max per 256 source frames.
    std::map<std::string, std::vector<std::pair<float, float>>> peaks_;
    const std::vector<std::pair<float, float>>* peaksFor(const std::string& mediaId);

    friend class Ruler;
    friend class Lanes;
};

}  // namespace ynotapp
