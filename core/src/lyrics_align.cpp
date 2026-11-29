#include "ynot/lyrics_align.hpp"

#include <algorithm>
#include <cctype>

namespace ynot {

std::string normalizeWord(const std::string& w) {
    std::string out;
    for (unsigned char c : w)
        if (std::isalnum(c)) out += static_cast<char>(std::tolower(c));
        else if (c >= 0x80) out += static_cast<char>(c);  // keep non-ASCII letters (accents, other scripts)
    return out;
}

double wordSimilarity(const std::string& a, const std::string& b) {
    if (a.empty() || b.empty()) return 0;
    if (a == b) return 1;
    std::vector<size_t> prev(b.size() + 1), cur(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) prev[j] = j;
    for (size_t i = 1; i <= a.size(); ++i) {
        cur[0] = i;
        for (size_t j = 1; j <= b.size(); ++j)
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1)});
        std::swap(prev, cur);
    }
    return 1.0 - static_cast<double>(prev[b.size()]) / static_cast<double>(std::max(a.size(), b.size()));
}

AlignStats alignLyrics(std::vector<CaptionLine>& lines, const std::vector<HeardWord>& heard, double offset) {
    AlignStats stats;
    std::vector<CaptionWord*> words;
    for (auto& l : lines)
        for (auto& w : l.words) words.push_back(&w);
    stats.lyricWords = static_cast<int>(words.size());
    const size_t n = words.size(), m = heard.size();
    if (n == 0 || m == 0) return stats;
    std::vector<std::string> a(n), b(m);
    for (size_t i = 0; i < n; ++i) a[i] = normalizeWord(words[i]->text);
    for (size_t j = 0; j < m; ++j) b[j] = normalizeWord(heard[j].text);
    // Needleman-Wunsch style alignment: match score from similarity, skips cost a little, so
    // the lyrics follow the performance in order even through mistakes.
    const double gap = -0.4;
    std::vector<std::vector<double>> score(n + 1, std::vector<double>(m + 1, 0));
    std::vector<std::vector<char>> from(n + 1, std::vector<char>(m + 1, 0));
    for (size_t i = 1; i <= n; ++i) {
        score[i][0] = score[i - 1][0] + gap;
        from[i][0] = 'u';
    }
    for (size_t j = 1; j <= m; ++j) {
        score[0][j] = score[0][j - 1] + gap * 0.5;  // unmatched heard words (ad-libs, noise) are cheap
        from[0][j] = 'l';
    }
    for (size_t i = 1; i <= n; ++i)
        for (size_t j = 1; j <= m; ++j) {
            const double sim = wordSimilarity(a[i - 1], b[j - 1]);
            const double diag = score[i - 1][j - 1] + (sim >= 0.6 ? sim * 2.0 : -1.0);
            const double up = score[i - 1][j] + gap;
            const double left = score[i][j - 1] + gap * 0.5;
            if (diag >= up && diag >= left) {
                score[i][j] = diag;
                from[i][j] = 'd';
            } else if (up >= left) {
                score[i][j] = up;
                from[i][j] = 'u';
            } else {
                score[i][j] = left;
                from[i][j] = 'l';
            }
        }
    std::vector<int> match(n, -1);
    for (size_t i = n, j = m; i > 0 || j > 0;) {
        const char f = from[i][j];
        if (f == 'd') {
            if (wordSimilarity(a[i - 1], b[j - 1]) >= 0.6) match[i - 1] = static_cast<int>(j - 1);
            --i;
            --j;
        } else if (f == 'u') {
            --i;
        } else {
            --j;
        }
    }
    // Matched words take the heard times.
    for (size_t i = 0; i < n; ++i)
        if (match[i] >= 0) {
            const auto& h = heard[static_cast<size_t>(match[i])];
            words[i]->start = h.start + offset;
            words[i]->end = std::max(h.end, h.start + 0.05) + offset;
            ++stats.matched;
        }
    // The rest are spread between the matched neighbours (or extrapolated at the ends).
    for (size_t i = 0; i < n;) {
        if (match[i] >= 0) {
            ++i;
            continue;
        }
        size_t j = i;
        while (j < n && match[j] < 0) ++j;
        const double from_t = i > 0 ? words[i - 1]->end : (j < n ? std::max(0.0, words[j]->start - 0.35 * static_cast<double>(j - i)) : offset);
        const double to_t = j < n ? words[j]->start : from_t + 0.35 * static_cast<double>(j - i);
        const double step = std::max(0.05, (to_t - from_t) / static_cast<double>(j - i));
        for (size_t k = i; k < j; ++k) {
            words[k]->start = from_t + step * static_cast<double>(k - i);
            words[k]->end = words[k]->start + step * 0.9;
        }
        i = j;
    }
    return stats;
}

}  // namespace ynot
