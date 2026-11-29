#include "helpers.hpp"
#include "test.hpp"

using namespace ynot;

namespace {
constexpr int64_t kQ = kTicksPerQuarter;

// One audio track with a 1 s ramp (0 -> 1) at 48 kHz, as a clip at tick 0 (2 beats @120).
struct Fixture {
    std::string dir = th::tempDir("regions");
    Project p;
    std::string track, clip;
    Fixture() {
        p.id = "p";
        p.tempoBpm = 120;
        track = addTrack(p, TrackKind::Audio, "Gtr");
        AudioBuffer b;
        b.sampleRate = 48000;
        b.channels = 1;
        for (int i = 0; i < 48000; ++i) b.samples.push_back(static_cast<float>(i) / 48000.f * 0.5f);
        const auto& m = addMedia(p, dir, b, "import");
        AudioClip c;
        c.id = clip = "a";
        c.mediaId = m.id;
        c.lengthTick = 2 * kQ;
        p.findTrack(track)->audioClips.push_back(c);
    }
};
float sampleAt(const AudioBuffer& b, int64_t f) { return b.samples[static_cast<size_t>(f * b.channels)]; }
}  // namespace

TEST("regions: a muted region is silent, the rest of the track still plays; split keeps the mute") {
    Fixture f;
    PackageMediaProvider media(f.dir);
    BuiltinPluginHost host;
    CHECK(th::rms(renderProject(f.p, media, host, 48000, 0.0)) > 0.05);
    CHECK(setRegionMuted(f.p, f.track, f.clip, true));
    CHECK(th::rms(renderProject(f.p, media, host, 48000, 0.0)) < 1e-6);
    auto right = splitClip(f.p, f.track, f.clip, kQ);
    CHECK(right.has_value());
    CHECK(isRegionMuted(*f.p.findTrack(f.track), *right));
    // Toggle: both muted -> both unmuted.
    CHECK(toggleRegionsMuted(f.p, {{f.track, f.clip}, {f.track, *right}}));
    CHECK(f.p.findTrack(f.track)->mutedClips.empty());
    // Survives save and load.
    setRegionMuted(f.p, f.track, *right, true);
    Project back = projectFromJson(projectToJson(f.p));
    CHECK(isRegionMuted(*back.findTrack(f.track), *right));
}

TEST("regions: fades ramp in and out, are clamped, and are saved") {
    Fixture f;
    CHECK(setClipFades(f.p, f.track, f.clip, 100, 5000));  // out is clamped to what's left
    const auto& c = f.p.findTrack(f.track)->audioClips[0];
    CHECK_NEAR(c.fadeInMs, 100.0, 1e-9);
    CHECK_NEAR(c.fadeOutMs, 900.0, 1e-6);
    PackageMediaProvider media(f.dir);
    BuiltinPluginHost host;
    setClipFades(f.p, f.track, f.clip, 100, 100);
    AudioBuffer out = renderProject(f.p, media, host, 48000, 0.0);
    // Halfway through the fade-in the ramp is at half gain.
    const float raw = 2400.f / 48000.f * 0.5f;
    CHECK_NEAR(sampleAt(out, 2400) / raw, 0.5f, 0.02f);
    CHECK(std::abs(sampleAt(out, 47999)) < 0.001f);                 // faded out at the end
    CHECK(std::abs(sampleAt(out, 24000)) > 0.1f);                   // untouched in the middle
    Project back = projectFromJson(projectToJson(f.p));
    CHECK_NEAR(back.findTrack(f.track)->audioClips[0].fadeOutMs, 100.0, 1e-9);
}

TEST("regions: reverse plays backwards; normalize sets the gain from the peak") {
    Fixture f;
    PackageMediaProvider media(f.dir);
    BuiltinPluginHost host;
    auto g = normalizeClip(f.p, media, f.track, f.clip);
    CHECK(g.has_value());
    CHECK_NEAR(*g, 20.0 * std::log10(1.0 / (47999.0 / 48000.0 * 0.5)), 1e-3);
    f.p.findTrack(f.track)->audioClips[0].gainDb = 0;
    CHECK(reverseClip(f.p, f.dir, media, f.track, f.clip));
    PackageMediaProvider media2(f.dir);
    AudioBuffer out = renderProject(f.p, media2, host, 48000, 0.0);
    CHECK(sampleAt(out, 10) > sampleAt(out, 40000));  // loud first now
    CHECK(sampleAt(out, 10) > 0.3f);
}

TEST("regions: join glues MIDI regions and mixes audio regions into one") {
    Project p;
    p.id = "p";
    const auto keys = addTrack(p, TrackKind::Instrument, "Keys");
    p.findTrack(keys)->midiClips.push_back({"m1", 0, 4 * kQ, {{0, kQ, 60, 100}}, std::nullopt, {}});
    p.findTrack(keys)->midiClips.push_back({"m2", 8 * kQ, 4 * kQ, {{kQ, kQ, 64, 90}}, std::nullopt, {}});
    PackageMediaProvider none("");
    auto joined = joinClips(p, "", none, {{keys, "m1"}, {keys, "m2"}});
    CHECK_EQ(joined.size(), size_t(1));
    const auto& t = *p.findTrack(keys);
    CHECK_EQ(t.midiClips.size(), size_t(1));
    CHECK_EQ(t.midiClips[0].lengthTick, 12 * kQ);
    CHECK_EQ(t.midiClips[0].notes.size(), size_t(2));
    CHECK_EQ(t.midiClips[0].notes[1].tick, 9 * kQ);

    Fixture f;
    auto right = splitClip(f.p, f.track, f.clip, kQ);
    CHECK(right.has_value());
    PackageMediaProvider media(f.dir);
    BuiltinPluginHost host;
    AudioBuffer before = renderProject(f.p, media, host, 48000, 0.0);
    std::string err;
    auto j = joinClips(f.p, f.dir, media, {{f.track, f.clip}, {f.track, *right}}, &err);
    CHECK_EQ(j.size(), size_t(1));
    CHECK_EQ(f.p.findTrack(f.track)->audioClips.size(), size_t(1));
    PackageMediaProvider media2(f.dir);
    AudioBuffer after = renderProject(f.p, media2, host, 48000, 0.0);
    CHECK_EQ(after.frames(), before.frames());
    double diff = 0;
    for (size_t i = 0; i < before.samples.size(); ++i) diff = std::max(diff, double(std::abs(before.samples[i] - after.samples[i])));
    CHECK(diff < 1e-4);  // sounds the same as before the join
    // One region alone can't be joined.
    CHECK(joinClips(f.p, f.dir, media2, {{f.track, j[0].clipId}}, &err).empty());
    CHECK(!err.empty());
}

TEST("regions: automation points are added in order, can't pass neighbours, and the lane goes when empty") {
    Fixture f;
    CHECK_EQ(addAutomationPoint(f.p, f.track, "track.gainDb", 4 * kQ, -6), 0);
    CHECK_EQ(addAutomationPoint(f.p, f.track, "track.gainDb", 0, 0), 0);
    CHECK_EQ(addAutomationPoint(f.p, f.track, "track.gainDb", 8 * kQ, -100), 2);  // clamped to -60
    const auto* lane = f.p.findTrack(f.track)->lane("track.gainDb");
    CHECK(lane != nullptr);
    CHECK_NEAR(lane->points[2].value, -60.0, 1e-9);
    CHECK_NEAR(lane->valueAt(2 * kQ, 0), -3.0, 1e-9);
    CHECK(moveAutomationPoint(f.p, f.track, "track.gainDb", 1, 100 * kQ, -12));
    CHECK_EQ(lane->points[1].tick, 8 * kQ);  // stopped at the next point
    // Volume automation drives the track: halfway through a fade to -60 dB is much quieter.
    for (int i = 2; i >= 0; --i) removeAutomationPoint(f.p, f.track, "track.gainDb", i);
    CHECK(f.p.findTrack(f.track)->lane("track.gainDb") == nullptr);
    addAutomationPoint(f.p, f.track, "track.gainDb", 0, -60);
    PackageMediaProvider media(f.dir);
    BuiltinPluginHost host;
    CHECK(th::rms(renderProject(f.p, media, host, 48000, 0.0)) < 0.002);
}

TEST("regions: bounce in place renders the track's regions with effects to a new audio track and mutes them") {
    const auto dir = th::tempDir("bounce");
    Project p;
    p.id = "p";
    p.tempoBpm = 120;
    const auto keys = addTrack(p, TrackKind::Instrument, "Keys");
    PluginInstance synth = makeBuiltin(kBuiltinSynth, "Ynot Synth");
    setInstrument(p, keys, synth);
    p.findTrack(keys)->midiClips.push_back({"m1", 0, 4 * kQ, {{0, 2 * kQ, 60, 100}}, std::nullopt, {}});
    p.findTrack(keys)->midiClips.push_back({"m2", 8 * kQ, 4 * kQ, {{0, kQ, 64, 100}}, std::nullopt, {}});
    PackageMediaProvider media(dir);
    BuiltinPluginHost host;
    std::string err;
    const auto bt = bounceInPlace(p, dir, media, host, keys, 0, 4 * kQ, 48000, 1.0, &err);
    CHECK(!bt.empty());
    const Track* b = p.findTrack(bt);
    CHECK(b && b->kind == TrackKind::Audio && b->audioClips.size() == 1);
    {
        const auto ordered = p.orderedTracks();
        CHECK(ordered.size() == 2 && ordered[0]->id == keys && ordered[1]->id == bt);
    }
    CHECK(isRegionMuted(*p.findTrack(keys), "m1"));
    CHECK(!isRegionMuted(*p.findTrack(keys), "m2"));  // outside the range
    // The song sounds the same in that range: the bounce replaces the muted region.
    PackageMediaProvider media2(dir);
    const auto out = renderProject(p, media2, host, 48000, 0.0);
    CHECK(th::rms(out, 0, 48000) > 0.01);
    // Nothing to bounce: an empty range.
    CHECK(bounceInPlace(p, dir, media2, host, keys, 20 * kQ, 24 * kQ, 48000, 0.5, &err).empty());
    CHECK(!err.empty());
}
