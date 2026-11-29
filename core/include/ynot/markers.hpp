// Marker track and arrangement sections, like a pro DAW's marker and arrangement tracks.
// Markers name points in the song; sections ("Intro", "Verse", "Chorus"...) span a range, and
// moving, copying or deleting a section moves, copies or deletes all the music in it (every
// track's regions, automation and the markers inside), opening or closing the gap.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "ynot/model.hpp"

namespace ynot {

// ---- markers
std::string addMarker(Project& p, int64_t tick, const std::string& name = {}, int64_t lengthTick = 0);
bool removeMarker(Project& p, const std::string& id);
bool renameMarker(Project& p, const std::string& id, const std::string& name);
bool moveMarker(Project& p, const std::string& id, int64_t tick);
bool setMarkerLength(Project& p, const std::string& id, int64_t lengthTick);
const Marker* findMarker(const Project& p, const std::string& id);
// The marker in effect at `tick` (the last one at or before it), if any.
const Marker* markerAt(const Project& p, int64_t tick);
std::optional<int64_t> nextMarkerTick(const Project& p, int64_t tick);      // strictly after
std::optional<int64_t> previousMarkerTick(const Project& p, int64_t tick);  // strictly before

// ---- arrangement sections
const std::vector<std::string>& sectionNames();  // Intro, Verse, Pre-Chorus, Chorus, Bridge, ...
bool isSection(const Marker& m);
// A new section: at `tick`, or (tick < 0) right after the last section / at the start.
// Length defaults to 8 bars.
std::string addSection(Project& p, const std::string& name, int64_t tick = -1, int64_t lengthTick = 0);
// Sections laid end to end from the song's regions, every `barsEach` bars (first pass at an
// arrangement): Intro, Verse, Chorus, Verse, Chorus, Bridge, Chorus, Outro... Returns how many.
int autoSections(Project& p, int barsEach = 8);

// ---- time editing (everything: regions on every track, automation, markers, tempo, loop)
// Regions crossing `tick` are split there.
void splitAllAt(Project& p, int64_t tick);
// Opens a gap of `length` at `at` (everything at or after it moves later).
bool insertTime(Project& p, int64_t at, int64_t length);
// Removes [from, to): what's inside goes, everything after moves earlier.
bool removeTime(Project& p, int64_t from, int64_t to);
// Copies the section (its music, automation, markers) so it starts at `toTick`, moving what's
// there and after later. Returns the new section's id.
std::optional<std::string> copySection(Project& p, const std::string& sectionId, int64_t toTick);
// Moves the section to `toTick` (a position in the song as it is now); the gap it leaves closes.
bool moveSection(Project& p, const std::string& sectionId, int64_t toTick);
// Deletes the section and its music; later music moves up to close the gap.
bool deleteSection(Project& p, const std::string& sectionId);
// Copy right after itself (Chorus, Chorus).
std::optional<std::string> duplicateSection(Project& p, const std::string& sectionId);

}  // namespace ynot
