// Starting points for a new song (like a pro DAW's project chooser) and the "New Tracks"
// helper: add several audio or software-instrument tracks at once, with a chosen instrument.
#pragma once

#include <string>
#include <vector>

#include "ynot/model.hpp"

namespace ynot {

struct SongTemplate {
    std::string id, name, description;
};
// "empty", "basic", "beat", "songwriter", "band", "podcast".
const std::vector<SongTemplate>& songTemplates();
// Sets up the tracks (and tempo) of a fresh project. Unknown id: like "basic".
void applySongTemplate(Project& p, const std::string& templateId);

// Instruments offered for new software-instrument tracks: {uid, name}.
std::vector<std::pair<std::string, std::string>> newTrackInstruments();
// Adds `count` tracks (1..64) of `kind` at the bottom (or just below `afterTrackId`). Instrument
// tracks get `instrumentUid` (empty = Ynot Synth; the drum kit also gets a one-bar pattern).
// Returns the new ids, top to bottom.
std::vector<std::string> addNewTracks(Project& p, TrackKind kind, int count, const std::string& instrumentUid = {},
                                      const std::string& afterTrackId = {});

}  // namespace ynot
