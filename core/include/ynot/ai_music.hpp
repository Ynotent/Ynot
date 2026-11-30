// Ynot AI Studio: music generation, reconstruction and stem separation on the user's own
// computer, free. Two open engines run locally:
//   * ACE-Step 1.5 (MIT): text + lyrics to songs, covers (reconstruction), repaint (regenerate a
//     section), lego (add one instrument), complete, and extract (12 stem types, AI-rebuilt).
//     Ynot talks to its local REST server (127.0.0.1).
//   * Demucs htdemucs_6s (MIT): exact 6-stem separation whose stems add back up to the mix.
// This header builds requests, commands and parses results; the app runs them.
#pragma once

#include <string>
#include <utility>
#include <vector>

#include "ynot/json.hpp"
#include "ynot/media.hpp"
#include "ynot/model.hpp"

namespace ynot {

enum class AiTask {
    Song,          // full song with vocals from the prompt + lyrics
    Instrumental,  // no vocals
    VocalsOnly,    // a song, then only its vocals are kept (extracted)
    Instrument,    // one instrument over the source (lego)
    Reconstruct,   // re-perform the source with new instruments (cover)
    Regenerate,    // regenerate a section of the source, the rest untouched (repaint)
    Extend,        // continue the source past its end (repaint of added time)
    Remix,         // a looser cover: the prompt's style over the source's structure
};
const char* aiTaskName(AiTask t);

struct AiMusicRequest {
    AiTask task = AiTask::Song;
    std::string prompt;  // genre, tempo, instruments, drums, vocal delivery, mood, arrangement...
    std::string lyrics;  // [Verse] [Pre-Chorus] [Chorus]/[Hook] [Bridge] [Outro], (ad-libs)
    double seconds = 60;
    double referenceInfluence = 50;  // 0..100: how much the source/reference audio steers it
    double promptInfluence = 60;     // 0..100: how strictly the prompt and style are followed
    double creativity = 50;          // 0..100: variation
    bool keepMelody = false, keepChords = false, keepRhythm = false, keepVocals = false;
    bool lockTempoKey = false;
    double bpm = 0;       // used when lockTempoKey (from the analysis)
    std::string key;      // "C Major", "A minor"
    std::string exclude;  // instruments / styles to keep out
    std::string instrument = "guitar";  // for Instrument: one of aiTrackTypes()
    std::string sourcePath;             // audio file on this computer (source or reference)
    double regionStart = 0, regionEnd = -1;  // seconds in the source (Regenerate, Extend)
    int seed = -1;
    int variations = 1;  // 1..4
    bool quality = true;  // more steps
    std::string lmBackend = "pt";  // the engine's language model runtime: "mlx" on Apple silicon
};

// The 12 kinds of track the engine knows (for Instrument and 12-stem extraction), with labels.
struct AiTrackType {
    const char* id;
    const char* label;
};
const std::vector<AiTrackType>& aiTrackTypes();
// Demucs' six stems, with labels.
const std::vector<AiTrackType>& exactStemTypes();

inline constexpr const char* kAiTurboModel = "acestep-v15-turbo";
inline constexpr const char* kAiBaseModel = "acestep-v15-base";  // needed for lego/extract/complete
std::string aiModelFor(AiTask t);

// Tidies lyrics into the engine's section tags: "Verse 1:" -> "[Verse 1]", "Hook" -> "[Chorus]",
// "Pre chorus" -> "[Pre-Chorus]"; ad-libs in (brackets) stay as sung lines.
std::string aiFormatLyrics(const std::string& lyrics);

// The JSON body for POST /release_task.
Json aiTaskBody(const AiMusicRequest& r);
// Extract one stem (task "extract") from `sourcePath` with the base model.
Json aiExtractBody(const std::string& trackId, const std::string& sourcePath, const std::string& lmBackend = "pt");
// Vocals kept: generate the accompaniment for a vocal stem (task "complete").
Json aiAccompanimentBody(const AiMusicRequest& r, const std::string& vocalsPath);

struct AiTaskStatus {
    int status = 0;  // 0 running, 1 done, 2 failed
    std::vector<std::string> files;  // "/v1/audio?path=..." to download
    std::string error;
    double bpm = 0;
    std::string key;
};
AiTaskStatus aiParseQueryResult(const std::string& responseBody, const std::string& taskId);
std::string aiParseTaskId(const std::string& responseBody);  // "" when refused
// Why the engine refused a request (FastAPI's "detail", or the reply's "error"); "" if unknown.
std::string aiRefusalReason(const std::string& responseBody);
// The same request without the optional language-model planning (a fallback when it fails).
Json aiWithoutPlanning(Json body);

struct ToolCommand {
    std::string label;
    std::vector<std::string> argv;  // program + arguments, no shell
    std::vector<std::pair<std::string, std::string>> env;
    std::string cwd;
};
// One-time setup in `engineDir` (Application Support/Ynot/ai-music): the ACE-Step 1.5 code (from
// GitHub's zip), its Python environment (uv sync), Demucs into the same environment. Model
// weights download on first use.
std::vector<ToolCommand> aiSetupCommands(const std::string& uv, const std::string& engineDir);
std::string aiEngineCodeDir(const std::string& engineDir);
std::string aiEnginePython(const std::string& engineDir);
bool aiEngineInstalledAt(const std::string& engineDir);  // the code and its environment exist
// The local server (127.0.0.1:port). `appleSilicon` uses the MLX backend.
// `memorySaver` (for 16 GB computers): the engine's save-memory mode, smaller decode chunks
// and a memory cap, so it picks a lighter setup and leaves room for the other apps.
ToolCommand aiServerCommand(const std::string& uv, const std::string& engineDir, int port, bool appleSilicon,
                            bool memorySaver = false);
// Exact 6-stem separation of a WAV into `outDir`/<stem>.wav (32-bit float), same length.
ToolCommand exactStemsCommand(const std::string& engineDir, const std::string& inputWav, const std::string& outDir);
std::string exactStemsScript();

// Stems onto the timeline: one audio track per stem, all starting at `atTick` (sample aligned,
// so they play back exactly like the source). Tracks are named "<stem> (<groupName>)" and the
// stems are stored as project media. Returns the track ids in order.
std::vector<std::string> addStemTracks(Project& p, const std::string& packageDir,
                                       const std::vector<std::pair<std::string, AudioBuffer>>& stems, int64_t atTick,
                                       const std::string& groupName);
// 24-bit PCM WAV (for stem export), with TPDF dither.
std::vector<uint8_t> encodeWavPcm24(const AudioBuffer& audio);

// Keeps everything up to the end of the section [startSec, startSec + lengthSec), then repeats
// the section to the end of `a` (same length as `a`). Each repeat starts exactly one section
// length after the last; a short crossfade from the audio that originally followed the
// section hides the joins. Used to carry e.g. the first 4 bars of drums through a whole song.
AudioBuffer loopSection(const AudioBuffer& a, double startSec, double lengthSec, double fadeSec = 0.004);

// Mixes buffers (same rate) into one, longest length (e.g. kept vocals + new accompaniment).
AudioBuffer mixBuffers(const std::vector<const AudioBuffer*>& parts);

}  // namespace ynot
