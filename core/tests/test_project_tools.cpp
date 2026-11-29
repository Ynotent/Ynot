#include "helpers.hpp"
#include "test.hpp"

using namespace ynot;

namespace {
constexpr int64_t kQ = kTicksPerQuarter;
}

TEST("project tools: Logic-style selection commands") {
    Project p;
    p.id = "p";
    const auto a = addTrack(p, TrackKind::Instrument, "Keys");
    const auto b = addTrack(p, TrackKind::Instrument, "Bass");
    p.findTrack(a)->midiClips.push_back({"a1", 0, 4 * kQ, {{0, kQ, 60, 100}}, std::nullopt, {}});
    p.findTrack(a)->midiClips.push_back({"a2", 8 * kQ, 4 * kQ, {{0, kQ, 60, 100}}, std::nullopt, {}});
    p.findTrack(b)->midiClips.push_back({"b1", 4 * kQ, 4 * kQ, {{0, kQ, 40, 90}}, std::nullopt, {}});
    CHECK_EQ(selectAllFollowing(p, 4 * kQ).size(), size_t(2));
    CHECK_EQ(selectAllFollowing(p, 4 * kQ, {a}).size(), size_t(1));
    p.loop.startTick = 2 * kQ;
    p.loop.endTick = 12 * kQ;
    p.loop.enabled = true;
    CHECK_EQ(selectInsideCycle(p).size(), size_t(2));  // a1 starts before the cycle
    CHECK_EQ(selectEqualRegions(p, {a, "a1"}).size(), size_t(2));  // a2 has the same notes
    CHECK_EQ(selectSameTracks(p, {{b, "b1"}}).size(), size_t(1));
    setRegionMuted(p, b, "b1", true);
    CHECK_EQ(selectMuted(p).size(), size_t(1));
    CHECK_EQ(invertSelection(p, {{a, "a1"}}).size(), size_t(2));
    MidiClip c{"c", 0, 8 * kQ, {{0, kQ, 60, 50}, {kQ, kQ, 64, 110}, {2 * kQ, kQ, 60, 120}}, std::nullopt, {}};
    CHECK(selectSamePitch(c, {0}) == std::vector<int>({0, 2}));
    CHECK(selectVelocityAtLeast(c, 100) == std::vector<int>({1, 2}));
}

TEST("project tools: the event list shows and edits notes, controllers and bends") {
    Project p;
    p.id = "p";
    p.tempoBpm = 120;
    const auto t = addTrack(p, TrackKind::Instrument, "Keys");
    MidiClip c{"m", 4 * kQ, 4 * kQ, {{kQ, kQ, 64, 100}, {0, kQ / 2, 60, 90}}, std::nullopt, {}};
    c.controls.push_back({kQ / 2, MidiControl::Kind::Control, 1, 70});
    c.controls.push_back({2 * kQ, MidiControl::Kind::PitchBend, 0, 10000});
    p.findTrack(t)->midiClips.push_back(c);
    auto rows = listEvents(p.findTrack(t)->midiClips[0]);
    CHECK_EQ(rows.size(), size_t(4));
    CHECK(rows[0].kind == EventKind::Note && rows[0].number == 60 && rows[0].tick == 4 * kQ);
    CHECK(rows[1].kind == EventKind::Control && rows[1].number == 1);
    CHECK_EQ(describeTick(p, 4 * kQ + kQ / 2), std::string("2 1 3 1"));
    // Edit: move the E later and change its velocity; it stays sorted.
    auto e = rows[2];
    CHECK(e.kind == EventKind::Note && e.number == 64);
    e.tick = 4 * kQ + 3 * kQ;
    e.value = 127;
    e.number = 200;  // clamped
    CHECK(editEvent(p, t, "m", e));
    const auto& clip = p.findTrack(t)->midiClips[0];
    CHECK_EQ(clip.notes.back().tick, 3 * kQ);
    CHECK_EQ(clip.notes.back().velocity, 127);
    CHECK_EQ(clip.notes.back().pitch, 127);
    CHECK(addControlEvent(p, t, "m", EventKind::Control, 5 * kQ, 64, 127));
    rows = listEvents(p.findTrack(t)->midiClips[0]);
    CHECK_EQ(rows.size(), size_t(5));
    std::vector<EventRow> del;
    for (const auto& r : rows)
        if (r.kind != EventKind::Note) del.push_back(r);
    CHECK(deleteEvents(p, t, "m", del));
    CHECK(p.findTrack(t)->midiClips[0].controls.empty());
}

TEST("project tools: project audio lists uses and deletes only unused recordings") {
    const auto dir = th::tempDir("paudio");
    Project p;
    p.id = "p";
    AudioBuffer b;
    b.channels = 1;
    b.samples.assign(48000, 0.1f);
    const std::string used = addMedia(p, dir, b, "import").id;
    b.samples[0] = 0.5f;
    const std::string unused = addMedia(p, dir, b, "import").id;
    b.samples[1] = 0.5f;
    const std::string sampler = addMedia(p, dir, b, "import").id;
    const auto t = addTrack(p, TrackKind::Audio, "Gtr");
    AudioClip c;
    c.id = "c";
    c.mediaId = used;
    c.lengthTick = kQ;
    p.findTrack(t)->audioClips.push_back(c);
    const auto s = addTrack(p, TrackKind::Instrument, "Smp");
    PluginInstance smp;
    smp.params["mediaId"] = sampler;
    p.findTrack(s)->instrument = smp;
    const auto info = projectAudio(p, dir);
    CHECK_EQ(info.size(), size_t(3));
    int unusedCount = 0;
    for (const auto& i : info) {
        CHECK(i.bytes > 0);
        CHECK_NEAR(i.seconds, 1.0, 1e-9);
        unusedCount += i.unused();
    }
    CHECK_EQ(unusedCount, 1);
    const std::string unusedFile = p.findMedia(unused)->fileName;
    const auto [n, bytes] = deleteUnusedMedia(p, dir);
    CHECK_EQ(n, 1);
    CHECK(bytes > 0);
    CHECK(p.findMedia(unused) == nullptr);
    CHECK(p.findMedia(used) != nullptr && p.findMedia(sampler) != nullptr);
    CHECK(!std::filesystem::exists(std::filesystem::path(dir) / unusedFile));
}

TEST("project tools: audio file edits change just the selection, click-free, as new media") {
    const auto dir = th::tempDir("aedit");
    Project p;
    p.id = "p";
    p.tempoBpm = 120;
    AudioBuffer b;
    b.sampleRate = 48000;
    b.channels = 1;
    b.samples.assign(48000, 0.5f);
    const std::string orig = addMedia(p, dir, b, "import").id;
    const auto t = addTrack(p, TrackKind::Audio, "Gtr");
    AudioClip c;
    c.id = "c";
    c.mediaId = orig;
    c.lengthTick = 2 * kQ;  // 1 s
    p.findTrack(t)->audioClips.push_back(c);
    PackageMediaProvider media(dir);
    std::string err;
    CHECK(editAudioRange(p, dir, media, t, "c", 12000, 24000, AudioEdit::Silence, 0, &err));
    CHECK(p.findTrack(t)->audioClips[0].mediaId != orig);  // the original stays for undo
    CHECK(p.findMedia(orig) != nullptr);
    PackageMediaProvider media2(dir);
    auto a = regionAudio(p, media2, t, "c");
    CHECK(a.has_value());
    CHECK_NEAR(a->samples[6000], 0.5f, 1e-6);
    CHECK_NEAR(a->samples[18000], 0.f, 1e-6);
    // Crossfaded edge: no jump from 0.5 to 0 in one sample.
    CHECK(std::abs(a->samples[12001] - a->samples[12000]) < 0.01f);
    CHECK(editAudioRange(p, dir, media2, t, "c", 30000, 36000, AudioEdit::Gain, -6.0206, &err));
    PackageMediaProvider media3(dir);
    a = regionAudio(p, media3, t, "c");
    CHECK_NEAR(a->samples[33000], 0.25f, 1e-3);
    CHECK(editAudioRange(p, dir, media3, t, "c", 0, 6000, AudioEdit::FadeIn, 0, &err));
    PackageMediaProvider media4(dir);
    a = regionAudio(p, media4, t, "c");
    CHECK(a->samples[10] < 0.01f);
    CHECK(!editAudioRange(p, dir, media4, t, "c", 5, 5, AudioEdit::Normalize, 0, &err));
    CHECK(!err.empty());
}
