#include "ynot/loop_library.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <regex>

namespace ynot {

namespace {
std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string stem(const std::string& fileName) {
    auto s = fileName;
    const auto slash = s.find_last_of("/\\");
    if (slash != std::string::npos) s = s.substr(slash + 1);
    const auto dot = s.find_last_of('.');
    if (dot != std::string::npos && dot > 0) s = s.substr(0, dot);
    return s;
}
}  // namespace

bool isLoopFileName(const std::string& fileName) {
    const auto l = lower(fileName);
    for (const char* ext : {".wav", ".aif", ".aiff", ".flac", ".mp3", ".m4a", ".caf", ".ogg"}) {
        const std::string e(ext);
        if (l.size() > e.size() && l.compare(l.size() - e.size(), e.size(), e) == 0) return true;
    }
    return false;
}

const std::vector<std::string>& loopCategories() {
    static const std::vector<std::string> c{"All", "Drums", "Bass", "Keys", "Synth", "Guitar", "Vocals", "Strings", "FX", "Other"};
    return c;
}

LoopInfo parseLoopName(const std::string& fileName) {
    LoopInfo info;
    info.name = stem(fileName);
    const auto l = lower(info.name);
    // Tempo: "92bpm", "92 bpm", "bpm92", or a lone number 60..200 between separators.
    std::smatch m;
    static const std::regex bpmTagged(R"((\d{2,3}(?:\.\d+)?)\s*-?\s*bpm|bpm\s*-?\s*(\d{2,3}(?:\.\d+)?))");
    static const std::regex bpmBare(R"((?:^|[\s_\-\.\(\[])(\d{2,3})(?=$|[\s_\-\.\)\]]))");
    if (std::regex_search(l, m, bpmTagged)) {
        info.bpm = std::stod(m[1].matched ? m[1].str() : m[2].str());
    } else {
        for (auto it = std::sregex_iterator(l.begin(), l.end(), bpmBare); it != std::sregex_iterator(); ++it) {
            const double v = std::stod((*it)[1].str());
            if (v >= 60 && v <= 200) {
                info.bpm = v;
                break;
            }
        }
    }
    if (info.bpm < 40 || info.bpm > 300) info.bpm = 0;
    // Key: a note name (with #/b/sharp/flat) then an optional quality, between separators.
    static const std::regex keyRe(
        R"((?:^|[\s_\-\(\[])([a-g])(#|b|sharp|flat)?\s*(minor|major|min|maj|m)?(?=$|[\s_\-\.\)\]]))", std::regex::icase);
    // Search the original-case name so "Am" vs "AM" can't be confused with words; skip lone
    // "a" used as a word ("a loop") unless it has a quality or accidental.
    for (auto it = std::sregex_iterator(info.name.begin(), info.name.end(), keyRe); it != std::sregex_iterator(); ++it) {
        const auto& k = *it;
        const std::string acc = lower(k[2].str()), qual = lower(k[3].str());
        const char note = static_cast<char>(std::toupper(static_cast<unsigned char>(k[1].str()[0])));
        const bool lowerCaseNote = std::islower(static_cast<unsigned char>(k[1].str()[0])) != 0;
        if (lowerCaseNote && acc.empty() && qual.empty()) continue;  // "a", "b" as words
        if (lowerCaseNote && qual.empty()) continue;
        std::string name(1, note);
        if (acc == "#" || acc == "sharp") name += "#";
        else if (acc == "b" || acc == "flat") name += "b";
        const bool minor = qual == "m" || qual == "min" || qual == "minor";
        info.key = name + (minor ? " minor" : " major");
        break;
    }
    // Kind of loop from its words.
    struct Cat {
        const char* cat;
        std::vector<const char*> words;
    };
    static const std::vector<Cat> cats{
        {"Drums", {"drum", "beat", "break", "kick", "snare", "hat", "perc", "groove", "top", "clap", "shaker", "cymbal", "tom", "conga", "bongo"}},
        {"Bass", {"bass", "808", "sub"}},
        {"Vocals", {"vocal", "vox", "voice", "chant", "choir", "adlib", "hook"}},
        {"Guitar", {"guitar", "gtr", "strum", "riff"}},
        {"Keys", {"keys", "piano", "rhodes", "organ", "epiano", "ep ", "chord", "wurli"}},
        {"Strings", {"string", "violin", "cello", "orchestra", "brass", "horn", "flute", "sax"}},
        {"Synth", {"synth", "pad", "lead", "pluck", "arp", "bell", "saw", "stab"}},
        {"FX", {"fx", "riser", "sweep", "impact", "noise", "texture", "vinyl", "ambience", "atmos", "transition", "downlifter"}},
    };
    info.category = "Other";
    for (const auto& c : cats) {
        bool hit = false;
        for (const char* w : c.words) hit = hit || l.find(w) != std::string::npos;
        if (hit) {
            info.category = c.cat;
            break;
        }
    }
    return info;
}

double bpmFromLength(double seconds) {
    if (seconds <= 0.2) return 0;
    double best = 0, bestErr = 1e9;
    for (int bars : {1, 2, 4, 8, 16}) {
        const double bpm = 60.0 * 4.0 * bars / seconds;
        if (bpm < 70 || bpm > 180) continue;
        const double err = std::abs(bpm - std::round(bpm)) + (bars == 4 ? 0 : 0.01);  // prefer 4 bars on ties
        if (err < bestErr) {
            bestErr = err;
            best = bpm;
        }
    }
    return best > 0 ? std::round(best * 100) / 100 : 0;
}

void completeLoopInfo(LoopInfo& info) {
    if (info.bpm <= 0 && info.category != "FX") info.bpm = bpmFromLength(info.seconds);
    info.bars = 0;
    if (info.bpm > 0 && info.seconds > 0) {
        const double bars = info.seconds * info.bpm / 240.0;
        const int r = static_cast<int>(std::lround(bars));
        if (r >= 1 && std::abs(bars - r) < 0.08) info.bars = r;
    }
}

std::vector<LoopInfo> filterLoops(const std::vector<LoopInfo>& loops, const std::string& query, const std::string& category) {
    std::vector<std::string> words;
    {
        std::string w;
        for (char c : lower(query) + " ") {
            if (std::isspace(static_cast<unsigned char>(c))) {
                if (!w.empty()) words.push_back(w);
                w.clear();
            } else {
                w += c;
            }
        }
    }
    std::vector<LoopInfo> out;
    for (const auto& x : loops) {
        if (!category.empty() && category != "All" && x.category != category) continue;
        const auto hay = lower(x.name + " " + x.category + " " + x.key + " " +
                               (x.bpm > 0 ? std::to_string(static_cast<int>(std::lround(x.bpm))) : std::string()));
        bool ok = true;
        for (const auto& w : words) ok = ok && hay.find(w) != std::string::npos;
        if (ok) out.push_back(x);
    }
    return out;
}

double loopStretchRatio(double loopBpm, double songBpm) {
    if (loopBpm <= 0 || songBpm <= 0) return 1.0;
    return loopBpm / songBpm;
}

}  // namespace ynot
