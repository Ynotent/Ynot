#include "test.hpp"
#include "ynot/score.hpp"

using namespace ynot;

namespace {
constexpr int64_t kQ = kTicksPerQuarter;
}

TEST("score: spelling, sharps or flats by key, middle C") {
    CHECK_EQ(spellPitch(60, false).step, 35);  // C4
    CHECK_EQ(spellPitch(61, false).accidental, 1);
    CHECK_EQ(spellPitch(61, false).step, 35);   // C#
    CHECK_EQ(spellPitch(61, true).step, 36);    // Db
    CHECK_EQ(spellPitch(61, true).accidental, -1);
    CHECK_EQ(spellPitch(48, false).step, 28);   // C3
    CHECK(keyUsesFlats(5, false) && keyUsesFlats(2, true) && !keyUsesFlats(7, false) && !keyUsesFlats(9, true));
}

TEST("score: a bar of quarter notes, a chord, rests, ties over the bar line, bass staff") {
    Project p;
    MidiClip c;
    c.lengthTick = 8 * kQ;  // two bars of 4/4
    c.notes = {{0, kQ, 60, 100},           // C quarter
               {kQ, kQ, 64, 100},          // E quarter
               {2 * kQ, kQ, 67, 100},      // G...
               {2 * kQ, kQ, 72, 100},      // ...with C5: a chord
               {3 * kQ, 2 * kQ, 65, 90},   // F, tied into bar 2
               {6 * kQ, 2 * kQ, 43, 80}};  // bass G2 half note in bar 2
    const auto bars = layoutScore(c, p);
    CHECK_EQ(bars.size(), size_t(2));
    const auto& t1 = bars[0].treble;
    CHECK_EQ(t1.size(), size_t(4));
    CHECK(!t1[0].rest && t1[0].value == 4 && t1[0].notes[0].pitch == 60);
    CHECK_EQ(t1[2].notes.size(), size_t(2));  // the chord
    CHECK(t1[3].tiedToNext && t1[3].notes[0].pitch == 65);
    const auto& t2 = bars[1].treble;
    CHECK(!t2[0].rest && t2[0].notes[0].pitch == 65 && t2[0].value == 4 && !t2[0].tiedToNext);
    CHECK(t2.back().rest);  // the rest of bar 2
    int sum = 0;
    for (const auto& e : t2) sum += e.sixteenths;
    CHECK_EQ(sum, 16);
    // Bass: bar 1 is a whole rest; bar 2 a half rest then the G2 half note.
    CHECK(bars[0].bass.size() == 1 && bars[0].bass[0].rest && bars[0].bass[0].value == 1);
    CHECK_EQ(bars[1].bass.size(), size_t(2));
    CHECK(bars[1].bass[0].rest && bars[1].bass[0].value == 2);
    CHECK(!bars[1].bass[1].rest && bars[1].bass[1].value == 2 && bars[1].bass[1].notes[0].pitch == 43);
}

TEST("score: dotted values and sixteenths; 3/4 bars") {
    Project p;
    p.timeSigNumerator = 3;
    MidiClip c;
    c.lengthTick = 3 * kQ;
    c.notes = {{0, kQ * 3 / 2, 62, 100}, {kQ * 3 / 2, kQ / 4, 64, 100}};
    const auto bars = layoutScore(c, p);
    CHECK_EQ(bars.size(), size_t(1));
    CHECK_EQ(bars[0].sixteenths, 12);
    const auto& t = bars[0].treble;
    CHECK(t[0].value == 4 && t[0].dotted);  // dotted quarter
    CHECK(t[1].value == 16);                // sixteenth
    int sum = 0;
    for (const auto& e : t) sum += e.sixteenths;
    CHECK_EQ(sum, 12);
}
