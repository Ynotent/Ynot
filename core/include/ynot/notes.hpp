// Note editing for the Piano Roll (MIDI programming).
//
// Notes are addressed by their index in clip.notes. The list is kept sorted (by start, then
// pitch) after every edit; each function returns the indices the edited notes have now, so a
// selection survives the edit. Ticks are relative to the clip start, as in MidiClip.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "ynot/model.hpp"
#include "ynot/quantize.hpp"

namespace ynot {

MidiClip* findMidiClip(Project& p, const std::string& trackId, const std::string& clipId);
const MidiClip* findMidiClip(const Project& p, const std::string& trackId, const std::string& clipId);

// New notes (the clip grows to the next bar line if they reach past its end).
std::vector<int> addNotes(Project& p, const std::string& trackId, const std::string& clipId, const std::vector<MidiNote>& notes);
bool deleteNotes(Project& p, const std::string& trackId, const std::string& clipId, const std::vector<int>& indices);
// Move in time and/or pitch (clamped to the clip start and 0..127 together, so chords keep shape).
std::vector<int> moveNotes(Project& p, const std::string& trackId, const std::string& clipId,
                           const std::vector<int>& indices, int64_t deltaTicks, int deltaPitch);
// Change the end (or the start, keeping the end) by delta; notes never get shorter than minTicks.
std::vector<int> resizeNotes(Project& p, const std::string& trackId, const std::string& clipId,
                             const std::vector<int>& indices, int64_t deltaTicks, bool fromStart = false,
                             int64_t minTicks = kTicksPerQuarter / 32);
std::vector<int> setNoteVelocity(Project& p, const std::string& trackId, const std::string& clipId,
                                 const std::vector<int>& indices, int velocity);
std::vector<int> offsetNoteVelocity(Project& p, const std::string& trackId, const std::string& clipId,
                                    const std::vector<int>& indices, int delta);
std::vector<int> quantizeNotes(Project& p, const std::string& trackId, const std::string& clipId,
                               const std::vector<int>& indices, const QuantizeSettings& q);
// Copies of the notes right after them (or `spanTicks` later), like Cmd+D.
std::vector<int> duplicateNotes(Project& p, const std::string& trackId, const std::string& clipId,
                                const std::vector<int>& indices, int64_t spanTicks = 0);
// Clipboard: notes relative to the earliest one; paste at a clip-relative tick.
std::vector<MidiNote> copyNotes(const Project& p, const std::string& trackId, const std::string& clipId,
                                const std::vector<int>& indices);
std::vector<int> pasteNotes(Project& p, const std::string& trackId, const std::string& clipId,
                            const std::vector<MidiNote>& clipboard, int64_t atTick);
// Every note that starts inside [fromTick, toTick) with pitch in [lowPitch, highPitch].
std::vector<int> notesInRect(const MidiClip& c, int64_t fromTick, int64_t toTick, int lowPitch, int highPitch);
// Notes are made to reach the next note (Logic's "legato"); the last keeps its length.
std::vector<int> legatoNotes(Project& p, const std::string& trackId, const std::string& clipId,
                             const std::vector<int>& indices);

}  // namespace ynot
