// Loop library: what a loop file is (tempo, key, kind, bars) from its name and length, so the
// Loop Browser can sort, filter and play loops in the song's tempo.
#pragma once

#include <string>
#include <vector>

namespace ynot {

struct LoopInfo {
    std::string path;      // file path (empty for factory loops)
    std::string id;        // factory pack sound id, or the path
    std::string name;      // display name (file name without extension)
    std::string category;  // "Drums", "Bass", "Keys", "Synth", "Guitar", "Vocals", "FX", "Strings", "Other"
    double bpm = 0;        // 0 = unknown (one-shot or untagged)
    std::string key;       // "A minor", "C major", "" if none
    double seconds = 0;
    int bars = 0;          // 4/4 bars at bpm, 0 if unknown
    bool factory = false;
};

// Reads "Dusty Keys 92bpm Am.wav", "trap_hat_140_F#m.wav", "Bass Loop - 120 BPM - C.aif", ...
LoopInfo parseLoopName(const std::string& fileName);
// Tempo from a loop's length when its name has none: the 1/2/4/8/16-bar length in 4/4 that
// lands between 70 and 180 BPM, nearest a whole number (0 if nothing fits).
double bpmFromLength(double seconds);
// Fills bpm (from the name, else the length) and bars.
void completeLoopInfo(LoopInfo& info);
const std::vector<std::string>& loopCategories();  // "All" first
// Search words match name, category or key; category "All" or "" matches every loop.
std::vector<LoopInfo> filterLoops(const std::vector<LoopInfo>& loops, const std::string& query, const std::string& category);
// Length ratio to play a loop recorded at loopBpm in songBpm (1 if either is unknown).
double loopStretchRatio(double loopBpm, double songBpm);
bool isLoopFileName(const std::string& fileName);  // wav, aif(f), flac, mp3, m4a, caf, ogg

}  // namespace ynot
