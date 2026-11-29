#include "test.hpp"
#include "ynot/edit.hpp"
#include "ynot/markers.hpp"
#include "ynot/project_format.hpp"

using namespace ynot;

namespace {
constexpr int64_t kBar = kTicksPerQuarter * 4;

// Two tracks; "Verse" bars 0-2 (a MIDI region), "Chorus" bars 2-4 (a MIDI region + a note).
Project song() {
    Project p;
    for (const char* id : {"a", "b"}) {
        Track t;
        t.id = id;
        t.kind = TrackKind::Instrument;
        p.tracks.push_back(t);
    }
    MidiClip v;
    v.id = "v";
    v.startTick = 0;
    v.lengthTick = 2 * kBar;
    v.notes.push_back({0, 480, 60, 100});
    MidiClip c;
    c.id = "c";
    c.startTick = 2 * kBar;
    c.lengthTick = 2 * kBar;
    c.notes.push_back({0, 480, 72, 100});
    p.tracks[0].midiClips = {v, c};
    MidiClip long_;
    long_.id = "pad";  // crosses the Verse/Chorus line on track b
    long_.startTick = kBar;
    long_.lengthTick = 2 * kBar;
    p.tracks[1].midiClips = {long_};
    AutomationLane lane;
    lane.target = "track.gainDb";
    lane.points = {{kBar / 2, -6}, {2 * kBar + kBar / 2, -3}};
    p.tracks[0].automation.push_back(lane);
    addMarker(p, 0, "Verse", 2 * kBar);
    addMarker(p, 2 * kBar, "Chorus", 2 * kBar);
    return p;
}
const Marker* byName(const Project& p, const std::string& n) {
    for (const auto& m : p.markers)
        if (m.name == n) return &m;
    return nullptr;
}
int notesAtPitch(const Project& p, int pitch) {
    int n = 0;
    for (const auto& t : p.tracks)
        for (const auto& c : t.midiClips)
            for (const auto& x : c.notes) n += x.pitch == pitch;
    return n;
}
}  // namespace

TEST("markers: add, rename, move, navigate, saved with the song") {
    Project p;
    const auto a = addMarker(p, 4 * kBar, "Hook");
    const auto b = addMarker(p, kBar);
    CHECK_EQ(p.markers.front().id, b);  // kept in time order
    CHECK(renameMarker(p, b, "Start"));
    CHECK(moveMarker(p, b, 8 * kBar));
    CHECK_EQ(p.markers.front().id, a);
    CHECK_EQ(*nextMarkerTick(p, 0), 4 * kBar);
    CHECK_EQ(*previousMarkerTick(p, 8 * kBar), 4 * kBar);
    CHECK(!previousMarkerTick(p, 4 * kBar - 1));
    CHECK_EQ(markerAt(p, 5 * kBar)->name, std::string("Hook"));
    const auto s = addSection(p, "Chorus", 16 * kBar);
    const auto back = projectFromJson(projectToJson(p));
    CHECK_EQ(back.markers.size(), size_t(3));
    CHECK_EQ(findMarker(back, s)->lengthTick, 8 * kBar);
    CHECK_EQ(findMarker(back, b)->name, std::string("Start"));
    CHECK(removeMarker(p, a));
    CHECK_EQ(p.markers.size(), size_t(2));
}

TEST("sections: duplicate copies the music, automation and markers in it, and pushes the rest later") {
    Project p = song();
    const auto chorus = byName(p, "Chorus")->id;
    auto copy = duplicateSection(p, chorus);
    CHECK(copy.has_value());
    CHECK_EQ(findMarker(p, *copy)->tick, 4 * kBar);
    CHECK_EQ(notesAtPitch(p, 72), 2);  // the chorus note twice
    CHECK_EQ(p.tracks[0].automation[0].points.size(), size_t(3));
    // The pad crossing into the chorus was split; its chorus half was copied too.
    int64_t padTotal = 0;
    for (const auto& c : p.tracks[1].midiClips) padTotal += c.lengthTick;
    CHECK_EQ(padTotal, 3 * kBar);
}

TEST("sections: move a chorus before the verse; delete closes the gap; insert/remove time") {
    Project p = song();
    const auto chorus = byName(p, "Chorus")->id;
    CHECK(moveSection(p, chorus, 0));
    CHECK_EQ(byName(p, "Chorus")->tick, int64_t(0));
    CHECK_EQ(byName(p, "Verse")->tick, 2 * kBar);
    // The chorus note is now in bar 1, the verse note in bar 3.
    int64_t chorusNote = -1, verseNote = -1;
    for (const auto& c : p.tracks[0].midiClips)
        for (const auto& n : c.notes) (n.pitch == 72 ? chorusNote : verseNote) = c.startTick + n.tick;
    CHECK_EQ(chorusNote, int64_t(0));
    CHECK_EQ(verseNote, 2 * kBar);
    CHECK_EQ(notesAtPitch(p, 72), 1);  // moved, not copied
    // Delete the verse: the song is 2 bars long again, the chorus stays at the start.
    CHECK(deleteSection(p, byName(p, "Verse")->id));
    CHECK(byName(p, "Verse") == nullptr);
    CHECK_EQ(notesAtPitch(p, 60), 0);
    int64_t end = 0;
    for (const auto& t : p.tracks)
        for (const auto& c : t.midiClips) end = std::max(end, c.startTick + c.lengthTick);
    CHECK_EQ(end, 2 * kBar);
    // Insert two bars at the start: everything moves later.
    CHECK(insertTime(p, 0, 2 * kBar));
    CHECK_EQ(byName(p, "Chorus")->tick, 2 * kBar);
    CHECK(removeTime(p, 0, 2 * kBar));
    CHECK_EQ(byName(p, "Chorus")->tick, int64_t(0));
}

TEST("sections: auto sections cover the song in 8-bar parts") {
    Project p;
    Track t;
    t.id = "a";
    t.kind = TrackKind::Instrument;
    MidiClip c;
    c.id = "x";
    c.lengthTick = 30 * kBar;
    t.midiClips.push_back(c);
    p.tracks.push_back(t);
    CHECK_EQ(autoSections(p, 8), 4);
    CHECK_EQ(p.markers.front().name, std::string("Intro"));
    CHECK_EQ(p.markers.back().name, std::string("Outro"));
    CHECK_EQ(p.markers[1].tick, 8 * kBar);
}
