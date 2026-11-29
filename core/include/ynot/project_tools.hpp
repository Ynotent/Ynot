// Logic-style "database" tools: selection commands, the MIDI Event List, the Project Audio
// browser (every recording, where it's used, delete unused), and sample-accurate audio file
// edits on part of a region.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "ynot/edit.hpp"
#include "ynot/engine.hpp"
#include "ynot/model.hpp"

namespace ynot {

// ---------------------------------------------------------------- selection commands
std::vector<ClipRef> allRegions(const Project& p);
// Regions starting at or after `tick` (on `trackIds`, or every track when empty).
std::vector<ClipRef> selectAllFollowing(const Project& p, int64_t tick, const std::vector<std::string>& trackIds = {});
// Regions wholly inside the cycle range.
std::vector<ClipRef> selectInsideCycle(const Project& p);
// Regions like `ref`: audio from the same recording with the same length; MIDI with the same
// notes and length.
std::vector<ClipRef> selectEqualRegions(const Project& p, const ClipRef& ref);
// Every region on the tracks the selection touches.
std::vector<ClipRef> selectSameTracks(const Project& p, const std::vector<ClipRef>& sel);
std::vector<ClipRef> selectMuted(const Project& p);
std::vector<ClipRef> invertSelection(const Project& p, const std::vector<ClipRef>& sel);

// Piano Roll: notes with the same pitch(es) as the selected notes; notes at or above a velocity.
std::vector<int> selectSamePitch(const MidiClip& c, const std::vector<int>& sel);
std::vector<int> selectVelocityAtLeast(const MidiClip& c, int velocity);

// ---------------------------------------------------------------- event list
enum class EventKind { Note, Control, PitchBend };
struct EventRow {
    EventKind kind = EventKind::Note;
    int index = 0;        // into the clip's notes or controls
    int64_t tick = 0;     // song position
    int64_t length = 0;   // notes only
    int number = 0;       // pitch (notes) or CC number
    int value = 0;        // velocity, CC value, or bend (0..16383, 8192 = centre)
};
// Every event of a MIDI region in time order (hidden-by-trim events left out).
std::vector<EventRow> listEvents(const MidiClip& c);
// Changes one event (same kind). Positions are song ticks; values are clamped to their ranges.
bool editEvent(Project& p, const std::string& trackId, const std::string& clipId, const EventRow& changed);
bool deleteEvents(Project& p, const std::string& trackId, const std::string& clipId, const std::vector<EventRow>& rows);
// Adds a controller (CC) or bend event at a song position.
bool addControlEvent(Project& p, const std::string& trackId, const std::string& clipId, EventKind kind, int64_t tick,
                     int number, int value);
std::string describeTick(const Project& p, int64_t tick);  // "3 2 1 120" (bar beat division tick)

// ---------------------------------------------------------------- project audio
struct MediaUse {
    std::string trackId, clipId;  // clipId empty for sampler instruments and freezes
    std::string what;             // "region", "sampler", "freeze", "stretch source"
};
struct MediaInfo {
    const MediaRef* media = nullptr;
    double seconds = 0;
    int64_t bytes = 0;            // on disk
    std::vector<MediaUse> uses;
    bool unused() const { return uses.empty(); }
};
std::vector<MediaInfo> projectAudio(const Project& p, const std::string& packageDir);
// Removes recordings nothing uses (and their files). Returns how many and the bytes freed.
std::pair<int, int64_t> deleteUnusedMedia(Project& p, const std::string& packageDir);

// ---------------------------------------------------------------- audio file editor
enum class AudioEdit { Silence, Gain, FadeIn, FadeOut, Normalize, Reverse, Invert };
const char* audioEditName(AudioEdit e);
// Edits frames [from, to) of the region's audio (frames counted from the region's first
// sample, at the recording's own rate). Writes the result as new media for this region; the
// original recording stays (so undo restores it, and other regions using it are untouched).
bool editAudioRange(Project& p, const std::string& packageDir, MediaProvider& media, const std::string& trackId,
                    const std::string& clipId, int64_t from, int64_t to, AudioEdit op, double gainDb = 0,
                    std::string* error = nullptr);
// The region's audio (the part of the recording it plays), for drawing and previews.
std::optional<AudioBuffer> regionAudio(const Project& p, MediaProvider& media, const std::string& trackId,
                                       const std::string& clipId);

}  // namespace ynot
