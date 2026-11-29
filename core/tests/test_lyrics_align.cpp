#include "helpers.hpp"
#include "test.hpp"

using namespace ynot;

TEST("lyrics align: your lyrics take the heard times, through misheard, missed and extra words") {
    auto lines = captionsFromLyrics("City lights are calling me\nOut on the midnight drive");
    // What recognition heard: "lights" misheard as "light", "are" missed, an ad-lib "yeah" added,
    // and "midnight" split oddly.
    std::vector<HeardWord> heard = {
        {"City", 1.0, 1.3}, {"light", 1.35, 1.7}, {"calling", 2.0, 2.5}, {"me", 2.55, 2.9},
        {"yeah", 3.0, 3.3}, {"Out", 4.0, 4.2}, {"on", 4.25, 4.4}, {"the", 4.45, 4.55},
        {"midnite", 4.6, 5.1}, {"drive!", 5.15, 5.8},
    };
    const auto st = alignLyrics(lines, heard, 10.0);
    CHECK_EQ(st.lyricWords, 10);
    CHECK_EQ(st.matched, 9);
    CHECK_NEAR(lines[0].words[0].start, 11.0, 1e-9);  // + offset
    CHECK_NEAR(lines[0].words[1].start, 11.35, 1e-9);  // "lights" ~ "light"
    // "are" wasn't heard: it's placed between "lights" and "calling".
    CHECK(lines[0].words[2].start >= lines[0].words[1].end - 1e-9);
    CHECK(lines[0].words[2].end <= lines[0].words[3].start + 1e-9);
    CHECK_NEAR(lines[1].words[3].start, 14.6, 1e-9);  // "midnight" ~ "midnite"
    CHECK_NEAR(lines[1].words[4].end, 15.8, 1e-9);
    // Words stay in order.
    double t = 0;
    for (const auto& l : lines)
        for (const auto& w : l.words) {
            CHECK(w.start >= t - 1e-9);
            t = w.start;
        }
    CHECK(normalizeWord("Don't!") == "dont");
    CHECK(wordSimilarity("calling", "callin") > 0.8);
}
