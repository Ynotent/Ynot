// Matching the lyrics you pasted to what speech recognition heard in the vocal, to time captions
// word by word. Recognition of singing makes mistakes (wrong words, missed words, extras), so
// your lyrics are the truth and the recognised words only supply timing: words that match
// (exactly or nearly) take the heard times, the rest are placed between their neighbours.
#pragma once

#include <string>
#include <vector>

#include "ynot/video_edit.hpp"

namespace ynot {

struct HeardWord {
    std::string text;
    double start = 0, end = 0;  // seconds
};

struct AlignStats {
    int lyricWords = 0, matched = 0;
    double coverage() const { return lyricWords ? static_cast<double>(matched) / lyricWords : 0; }
};

// "Don't!" -> "dont"; lower case, letters and digits only.
std::string normalizeWord(const std::string& w);
// 0..1 similarity (1 = same), from edit distance; tolerant of sung/misheard spellings.
double wordSimilarity(const std::string& a, const std::string& b);

// Times every word of `lines` from `heard` (sorted by time). `offset` is added to heard times
// (e.g. where the analysed audio starts on the video timeline).
AlignStats alignLyrics(std::vector<CaptionLine>& lines, const std::vector<HeardWord>& heard, double offset = 0);

}  // namespace ynot
