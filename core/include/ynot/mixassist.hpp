// Ynot Mix Assistant and Mastering Assistant (on-device AI).
//
// The mix assistant listens to every track on its own (pre-fader), works out what it is
// (lead vocal, drums, bass, keys...) from its name, instrument and sound, and suggests:
// level balance, panning, clean-up EQ (rumble, mud, harshness, presence), compression,
// reverb sends, and a fix where bass and kick fight. Each suggestion is a separate action the
// user can accept or skip; applying is undoable, and running it again replaces its own EQ and
// compressor rather than stacking more.
//
// The mastering assistant measures the mix (BS.1770 loudness, true peak, tonal balance) and
// builds a master chain (tone EQ, glue compression, limiter), then renders and re-measures
// until it hits the chosen loudness target with true peaks under -1 dBTP.
#pragma once

#include <array>
#include <string>
#include <vector>

#include "ynot/engine.hpp"
#include "ynot/loudness.hpp"
#include "ynot/model.hpp"

namespace ynot {

enum class TrackRole { LeadVocal, Vocal, Drums, Kick, Snare, Percussion, Bass, Keys, Guitar, Pad, Lead, Fx, Other };
const char* roleName(TrackRole r);

struct TrackAnalysis {
    std::string trackId, name;
    TrackRole role = TrackRole::Other;
    bool silent = true;
    double loudnessLufs = -70;  // pre-fader, gated (the parts where it plays)
    double peakDb = -100;
    double crestDb = 0;         // peak vs loudness: how punchy/dynamic
    // Share of energy per band, in dB relative to the track's total:
    // sub < 60 Hz, low 60-250, low-mid 250-800, mid 800-3k, high > 3k.
    std::array<double, 5> bandsDb{-60, -60, -60, -60, -60};
    double lowPeakHz = 0;       // strongest frequency 40-150 Hz (kick or bass fundamental)
};

std::vector<TrackAnalysis> analyzeTracks(const Project& p, MediaProvider& media, PluginHost& host, double sampleRate);

enum class MixStyle { Balanced, VocalForward, Punchy, Warm };
const char* mixStyleName(MixStyle s);

struct MixAction {
    enum class Kind { Gain, Pan, Eq, Compressor, Send };
    Kind kind = Kind::Gain;
    std::string trackId;
    std::string title;   // "Lead Vocal: -3.5 dB"
    std::string reason;  // why, in plain words
    Json payload = Json::object();
};

struct MixPlan {
    std::vector<TrackAnalysis> tracks;
    std::vector<MixAction> actions;
    std::string summary;
};

MixPlan suggestMix(const Project& p, const std::vector<TrackAnalysis>& tracks, MixStyle style);
// Applies the given actions (any subset of a plan). Assistant EQ/compressors are tagged and
// replaced on later runs; "new reverb" sends share one new return bus.
void applyMixActions(Project& p, const std::vector<MixAction>& actions);

enum class MasterTarget { Streaming, Loud, Dynamic };
struct MasterTargetInfo {
    const char* name;
    double lufs;
    double ceilingDb;
};
MasterTargetInfo masterTargetInfo(MasterTarget t);  // Streaming -14 LUFS, Loud -9, Dynamic -18; -1 dBTP

struct MasterResult {
    LoudnessReport before, after;
    std::vector<std::string> notes;  // what was done and why
    bool reachedTarget = false;
};
// Replaces any earlier assistant master chain (the user's own master effects stay, first).
MasterResult masterSong(Project& p, MediaProvider& media, PluginHost& host, double sampleRate, MasterTarget target);

}  // namespace ynot
