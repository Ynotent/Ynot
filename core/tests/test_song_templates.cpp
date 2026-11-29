#include "helpers.hpp"
#include "test.hpp"
#include "ynot/drums.hpp"
#include "ynot/factory.hpp"
#include "ynot/project_format.hpp"
#include "ynot/song_templates.hpp"

using namespace ynot;

TEST("song templates: each sets up its tracks; empty has none") {
    for (const auto& t : songTemplates()) {
        Project p;
        p.id = "p";
        applySongTemplate(p, t.id);
        if (t.id == "empty") CHECK(p.tracks.empty());
        else CHECK(!p.tracks.empty());
        // Round-trips through the file format.
        const auto dir = th::tempDir("tmpl");
        saveProjectPackage(p, dir);
        CHECK_EQ(loadProjectPackage(dir).tracks.size(), p.tracks.size());
    }
    Project beat;
    applySongTemplate(beat, "beat");
    CHECK_EQ(beat.tempoBpm, 90.0);
    bool drumsWithPattern = false;
    for (const auto& t : beat.tracks)
        if (t.instrument && t.instrument->uid == kBuiltinDrums) drumsWithPattern = !t.midiClips.empty();
    CHECK(drumsWithPattern);
    Project sw;
    applySongTemplate(sw, "songwriter");
    bool vocalSend = false;
    for (const auto& t : sw.tracks)
        if (t.name == "Vocal") vocalSend = t.sends.size() == 1;
    CHECK(vocalSend);
}

TEST("song templates: New Tracks adds several at once with the chosen instrument, below a track") {
    Project p;
    p.id = "p";
    applySongTemplate(p, "basic");
    const auto first = p.orderedTracks()[0]->id;
    const auto ids = addNewTracks(p, TrackKind::Instrument, 3, kBuiltinPad, first);
    CHECK_EQ(ids.size(), size_t(3));
    const auto ordered = p.orderedTracks();
    CHECK(ordered[1]->id == ids[0] && ordered[3]->id == ids[2]);
    CHECK(p.findTrack(ids[0])->instrument->uid == std::string(kBuiltinPad));
    CHECK(p.findTrack(ids[0])->instrument->id != p.findTrack(ids[1])->instrument->id);
    CHECK_EQ(p.findTrack(ids[0])->name, std::string("Pad"));
    CHECK_EQ(p.findTrack(ids[1])->name, std::string("Pad 2"));
    const auto audio = addNewTracks(p, TrackKind::Audio, 2);
    CHECK_EQ(p.orderedTracks().back()->id, audio[1]);
    CHECK(addNewTracks(p, TrackKind::Audio, 0).empty());
    CHECK(newTrackInstruments().size() >= 8);
}
