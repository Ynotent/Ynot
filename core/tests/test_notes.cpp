#include "helpers.hpp"
#include "test.hpp"

using namespace ynot;

namespace {
constexpr int64_t kQ = kTicksPerQuarter;
Project withClip() {
    Project p;
    p.id = "p";
    p.tempoBpm = 120;
    const auto id = addTrack(p, TrackKind::Instrument, "Keys");
    p.findTrack(id)->midiClips.push_back({"c", 4 * kQ, 4 * kQ, {}, std::nullopt, {}});
    return p;
}
const std::string& tid(const Project& p) { return p.tracks[0].id; }
}  // namespace

TEST("notes: draw, move, resize; the selection follows the notes") {
    Project p = withClip();
    auto sel = addNotes(p, tid(p), "c", {{kQ, kQ, 64, 100}, {0, kQ, 60, 90}});
    CHECK(sel == std::vector<int>({0, 1}));  // sorted by time: C first now
    const auto* c = findMidiClip(p, tid(p), "c");
    CHECK_EQ(c->notes[0].pitch, 60);
    // Move just the E up a third and later: it is now the last note.
    sel = moveNotes(p, tid(p), "c", {1}, 2 * kQ, 3);
    CHECK(sel == std::vector<int>({1}));
    CHECK_EQ(c->notes[1].pitch, 67);
    CHECK_EQ(c->notes[1].tick, 3 * kQ);
    // Moving a chord below 0 or above 127 keeps its shape (stops at the edge).
    sel = moveNotes(p, tid(p), "c", {0, 1}, -10 * kQ, 200);
    CHECK_EQ(c->notes[0].tick, 0);
    CHECK_EQ(c->notes[1].pitch - c->notes[0].pitch, 7);
    CHECK_EQ(c->notes[1].pitch, 127);
    // Resize the end, and the start (end stays).
    resizeNotes(p, tid(p), "c", {0}, kQ / 2);
    CHECK_EQ(c->notes[0].lengthTick, kQ + kQ / 2);
    resizeNotes(p, tid(p), "c", {1}, kQ / 2, true);
    CHECK_EQ(c->notes[1].tick, 3 * kQ + kQ / 2);
    CHECK_EQ(c->notes[1].tick + c->notes[1].lengthTick, 4 * kQ);
    resizeNotes(p, tid(p), "c", {0}, -100 * kQ);
    CHECK(c->notes[0].lengthTick >= 1);
    // Drawing past the end grows the region to the next bar.
    addNotes(p, tid(p), "c", {{5 * kQ, kQ, 72, 100}});
    CHECK_EQ(c->lengthTick, 8 * kQ);
}

TEST("notes: velocity, quantize on the song grid, duplicate, copy/paste, rubber band, legato, delete") {
    Project p = withClip();
    auto all = addNotes(p, tid(p), "c", {{10, kQ / 2, 60, 80}, {kQ + 30, kQ / 2, 62, 80}, {2 * kQ - 20, kQ / 2, 64, 80}});
    const auto* c = findMidiClip(p, tid(p), "c");
    setNoteVelocity(p, tid(p), "c", {0}, 127);
    offsetNoteVelocity(p, tid(p), "c", {1, 2}, -100);
    CHECK_EQ(c->notes[0].velocity, 127);
    CHECK_EQ(c->notes[1].velocity, 1);
    QuantizeSettings q;
    q.gridTicks = kQ;
    all = quantizeNotes(p, tid(p), "c", all, q);
    CHECK_EQ(c->notes[0].tick, 0);
    CHECK_EQ(c->notes[1].tick, kQ);
    CHECK_EQ(c->notes[2].tick, 2 * kQ);
    // Duplicate the first two beats' notes: they land one bar... two beats later.
    auto dup = duplicateNotes(p, tid(p), "c", {0, 1});
    CHECK_EQ(dup.size(), size_t(2));
    CHECK_EQ(c->notes[static_cast<size_t>(dup[0])].tick, 2 * kQ);
    // Copy and paste at beat 4.
    const auto clip = copyNotes(p, tid(p), "c", {0});
    auto pasted = pasteNotes(p, tid(p), "c", clip, 3 * kQ);
    CHECK_EQ(c->notes[static_cast<size_t>(pasted[0])].tick, 3 * kQ);
    // Rubber band: beats 1-2, pitches 60-62.
    CHECK(notesInRect(*c, 0, 2 * kQ - 1, 60, 62) == std::vector<int>({0, 1}));
    // Legato: each reaches the next.
    legatoNotes(p, tid(p), "c", {0, 1});
    CHECK_EQ(c->notes[0].lengthTick, kQ);
    const size_t before = c->notes.size();
    CHECK(deleteNotes(p, tid(p), "c", {0, 1}));
    CHECK_EQ(c->notes.size(), before - 2);
    CHECK(!deleteNotes(p, tid(p), "c", {999}));
}
