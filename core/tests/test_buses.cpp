#include "helpers.hpp"
#include "test.hpp"

using namespace ynot;

namespace {
constexpr double kSr = 48000;
constexpr int64_t kQ = kTicksPerQuarter;  // 0.5 s at 120 BPM

// A song with one synth track playing a short note at the start.
Project song() {
    Project p;
    p.id = "p";
    p.tempoBpm = 120;
    const auto id = addTrack(p, TrackKind::Instrument, "Synth");
    p.findTrack(id)->midiClips.push_back({"m", 0, 4 * kQ, {{0, kQ / 4, 69, 110}}, std::nullopt, {}});
    return p;
}

AudioBuffer render(const Project& p) {
    PackageMediaProvider media(th::tempDir("bus-media"));
    BuiltinPluginHost host;
    return renderProject(p, media, host, kSr, 2.0);
}

double rmsBetween(const AudioBuffer& a, double from, double to) {
    return th::rms(a, static_cast<int64_t>(from * kSr), static_cast<int64_t>(to * kSr));
}
}  // namespace

TEST("buses: a reverb send adds a tail; post-fader follows the fader, pre-fader doesn't") {
    Project p = song();
    const auto synth = p.tracks[0].id;
    // Dry: the note (0.125 s + release) is long gone by 0.6 s.
    CHECK(rmsBetween(render(p), 0.6, 1.2) < 1e-5);
    const auto rev = addEffectReturn(p, kBuiltinReverb);
    CHECK(p.findTrack(rev)->kind == TrackKind::Bus);
    CHECK(setSend(p, synth, rev, -6));
    const auto wet = render(p);
    CHECK(rmsBetween(wet, 0.6, 1.2) > 1e-3);  // the reverb rings on
    // Fader all the way down: a post-fader send goes quiet too; a pre-fader send doesn't.
    p.findTrack(synth)->gainDb = -96;
    CHECK(rmsBetween(render(p), 0.0, 1.2) < 1e-4);
    CHECK(setSend(p, synth, rev, -6, true));
    CHECK(p.findTrack(synth)->sends.size() == 1);  // changed, not added
    CHECK(rmsBetween(render(p), 0.6, 1.2) > 1e-3);
    // Buses don't send; sends go only to buses.
    CHECK(!setSend(p, rev, rev, 0));
    CHECK(!setSend(p, synth, synth, 0));
}

TEST("buses: a group bus carries its tracks; its fader and mute act on all of them") {
    Project p = song();
    const auto a = p.tracks[0].id;
    const auto b = addTrack(p, TrackKind::Instrument, "Synth 2");
    p.findTrack(b)->midiClips.push_back({"m2", 0, 4 * kQ, {{0, kQ / 4, 64, 110}}, std::nullopt, {}});
    const auto direct = render(p);
    const auto group = addBus(p, "Group");
    CHECK(setTrackOutput(p, a, group));
    CHECK(setTrackOutput(p, b, group));
    const auto viaBus = render(p);
    double maxErr = 0;
    for (size_t i = 0; i < direct.samples.size(); ++i)
        maxErr = std::max(maxErr, static_cast<double>(std::abs(direct.samples[i] - viaBus.samples[i])));
    CHECK(maxErr < 1e-6);  // a bus at 0 dB changes nothing
    p.findTrack(group)->gainDb = -6.0206;
    CHECK_NEAR(rmsBetween(render(p), 0, 0.2) / rmsBetween(direct, 0, 0.2), 0.5, 0.01);
    p.findTrack(group)->mute = true;
    CHECK(rmsBetween(render(p), 0, 1) < 1e-6);
    CHECK(!setTrackOutput(p, group, group));  // buses go to the master
}

TEST("buses: solo keeps the soloed track's effect return; removing a bus cleans up; saved") {
    auto dir = th::tempDir("bus-save");
    Project p = song();
    const auto synth = p.tracks[0].id;
    const auto other = addTrack(p, TrackKind::Audio, "Other");
    const auto rev = addEffectReturn(p, kBuiltinReverb);
    const auto delay = addEffectReturn(p, kBuiltinDelay);
    setSend(p, synth, rev, -10);
    p.findTrack(synth)->solo = true;
    CHECK(isAudible(p, *p.findTrack(synth)));
    CHECK(isAudible(p, *p.findTrack(rev)));     // carries the soloed track
    CHECK(!isAudible(p, *p.findTrack(delay)));  // doesn't
    CHECK(!isAudible(p, *p.findTrack(other)));
    CHECK(rmsBetween(render(p), 0.6, 1.2) > 1e-3);  // the soloed track's reverb is heard
    p.findTrack(synth)->solo = false;

    setTrackOutput(p, other, delay);
    saveProjectPackage(p, dir);
    Project q = loadProjectPackage(dir);
    CHECK(projectToJson(q) == projectToJson(p));
    CHECK(q.findTrack(rev)->kind == TrackKind::Bus);
    CHECK_EQ(q.findTrack(synth)->sends.at(0).busId, rev);
    CHECK_EQ(q.findTrack(other)->outputBusId, delay);

    CHECK(removeTrack(p, rev));
    CHECK(removeTrack(p, delay));
    CHECK(p.findTrack(synth)->sends.empty());
    CHECK(p.findTrack(other)->outputBusId.empty());
}

TEST("buses: delay repeats at its time; a latent effect on a group stays in time") {
    Project p = song();
    const auto synth = p.tracks[0].id;
    const auto d = addEffectReturn(p, kBuiltinDelay);
    p.findTrack(d)->inserts[0].params["timeMs"] = 500.0;
    p.findTrack(d)->inserts[0].params["feedback"] = 0.0;
    setSend(p, synth, d, 0);
    const auto out = render(p);
    // The note again, 500 ms later (and nothing in between once the note has faded).
    CHECK(rmsBetween(out, 0.30, 0.48) < 1e-4);
    CHECK(rmsBetween(out, 0.50, 0.60) > 1e-2);

    // (A note at 0:00 can't be compensated: there's nothing before it to read ahead into.)
    Project g = song();
    g.tracks[0].midiClips[0].notes[0].tick = kQ;
    const auto direct = render(g);
    const auto group = addBus(g, "Group");
    auto tune = makeBuiltin(kBuiltinTune, "Ynot Tune");
    tune.params["mix"] = 0.0;  // pure delay inside the plugin
    addInsert(g, group, tune);
    setTrackOutput(g, g.tracks[0].id, group);
    const auto viaLatentBus = render(g);
    double maxErr = 0;
    for (size_t i = 0; i < direct.samples.size(); ++i)
        maxErr = std::max(maxErr, static_cast<double>(std::abs(direct.samples[i] - viaLatentBus.samples[i])));
    CHECK(maxErr < 1e-4);
}
