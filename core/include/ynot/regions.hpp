// Region (clip) operations used by the arrangement's tools and key commands:
// mute a region, fades, join (glue), reverse and normalize.
//
// Mute, fades and normalize are non-destructive: they change how a clip plays, not its
// recording. Join and reverse write a new media file (the original stays in the package,
// so undo brings it back).
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "ynot/edit.hpp"
#include "ynot/engine.hpp"
#include "ynot/model.hpp"

namespace ynot {

bool isRegionMuted(const Track& t, const std::string& clipId);
bool setRegionMuted(Project& p, const std::string& trackId, const std::string& clipId, bool muted);
// Mutes every listed region, or unmutes them all if they are all muted already.
bool toggleRegionsMuted(Project& p, const std::vector<ClipRef>& clips);

// Audio clip fades in milliseconds; each is clamped so the two never overlap.
bool setClipFades(Project& p, const std::string& trackId, const std::string& clipId, double fadeInMs,
                  double fadeOutMs);

// Glues the clips on one track into a single region spanning them all.
// MIDI: the notes and controllers are merged into one clip.
// Audio: the clips are mixed (with their gain and fades) into a new recording at the first
// clip's sample rate; clips at other rates are rejected.
// Clips on several tracks are joined per track. Returns the new regions.
std::vector<ClipRef> joinClips(Project& p, const std::string& packageDir, MediaProvider& media,
                               const std::vector<ClipRef>& clips, std::string* error = nullptr);

// Plays the audio clip backwards (writes the reversed audio as new media).
bool reverseClip(Project& p, const std::string& packageDir, MediaProvider& media, const std::string& trackId,
                 const std::string& clipId, std::string* error = nullptr);

// Bounce in Place: renders `trackId` (its regions in [fromTick, toTick) through its instrument
// and effects, before the fader) onto a new audio track just below it, starting at fromTick,
// with `tailSeconds` extra so reverb and delay tails aren't cut. The original regions in the
// range are muted (not deleted), like a pro DAW. Returns the new track's id ("" on failure).
std::string bounceInPlace(Project& p, const std::string& packageDir, MediaProvider& media, PluginHost& host,
                          const std::string& trackId, int64_t fromTick, int64_t toTick, double sampleRate,
                          double tailSeconds = 2.0, std::string* error = nullptr);

// Sets the clip gain so its loudest sample is at `targetDb` dBFS. Returns the new gain in
// dB, or nothing for a silent or missing clip.
std::optional<double> normalizeClip(Project& p, MediaProvider& media, const std::string& trackId,
                                    const std::string& clipId, double targetDb = 0.0);

// ---- Automation points (the A key's lanes). Targets: "track.gainDb" (dB), "track.pan"
// (-1..1) or "plugin:<pluginId>:<paramId>" (0..1). Points stay sorted by time.

// Adds a point (replacing one at the same tick). Returns its index.
int addAutomationPoint(Project& p, const std::string& trackId, const std::string& target, int64_t tick, double value);
// Moves point `index`; it can't pass its neighbours, so the order never changes.
bool moveAutomationPoint(Project& p, const std::string& trackId, const std::string& target, int index, int64_t tick,
                         double value);
// Removes a point; a lane left with no points is removed, so the fader works again.
bool removeAutomationPoint(Project& p, const std::string& trackId, const std::string& target, int index);
bool clearAutomation(Project& p, const std::string& trackId, const std::string& target);
// The range a target's values are drawn and edited in.
std::pair<double, double> automationRange(const std::string& target);

}  // namespace ynot
