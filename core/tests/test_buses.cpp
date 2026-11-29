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
    // Sends go only to buses, and never to themselves.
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
    CHECK(!setTrackOutput(p, group, group));  // not into itself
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

TEST("buses: a bus can route and send into another bus (like a pro DAW), never in a loop") {
    Project p = song();
    const auto synth = p.tracks[0].id;
    const auto group = addBus(p, "Group");
    const auto master2 = addBus(p, "Sub Mix");
    const auto rev = addEffectReturn(p, kBuiltinReverb);
    CHECK(setTrackOutput(p, synth, group));
    CHECK(setTrackOutput(p, group, master2));  // bus -> bus
    CHECK(routesTo(p, synth, master2));
    // The note still arrives, through both buses.
    CHECK(rmsBetween(render(p), 0, 0.2) > 1e-3);
    p.findTrack(master2)->mute = true;
    CHECK(rmsBetween(render(p), 0, 1) < 1e-6);  // muting the last bus silences the chain
    p.findTrack(master2)->mute = false;
    // A bus sends to the reverb: the tail appears.
    CHECK(setSend(p, group, rev, -6));
    CHECK(rmsBetween(render(p), 0.6, 1.2) > 1e-3);
    // Loops are refused: Sub Mix can't go back into Group, nor send to it, nor to itself.
    CHECK(wouldLoop(p, master2, group));
    CHECK(!setTrackOutput(p, master2, group));
    CHECK(!setSend(p, master2, group, 0));
    CHECK(!setSend(p, rev, rev, 0));
    // Solo the synth: every bus on its way stays audible.
    p.findTrack(synth)->solo = true;
    CHECK(isAudible(p, *p.findTrack(group)) && isAudible(p, *p.findTrack(master2)) && isAudible(p, *p.findTrack(rev)));
    // A loop written by hand in a file (not through edits) doesn't hang or silence the song.
    p.findTrack(synth)->solo = false;
    p.findTrack(master2)->outputBusId = group;
    CHECK(rmsBetween(render(p), 0, 0.2) > 1e-3);
}

TEST("buses: a channel can go straight to an interface output pair (direct out), not the master") {
    Project p = song();
    const auto synth = p.tracks[0].id;
    CHECK(hardwareOutputPair(hardwareOutputId(2)) == 2 && hardwareOutputPair("bus1") == -1 && hardwareOutputPair("out:x") == -1);
    CHECK(setTrackOutput(p, synth, hardwareOutputId(1)));  // outputs 3-4
    PackageMediaProvider media(th::tempDir("hw-media"));
    BuiltinPluginHost host;
    Engine e;
    EngineOptions o;
    o.sampleRate = kSr;
    o.maxBlock = 512;
    e.prepare(p, media, host, o);
    CHECK(e.hardwareOutputPairs() == 2);
    std::vector<float> l(512), r(512);
    double master = 0, direct = 0;
    for (int b = 0; b < 10; ++b) {
        e.process(l.data(), r.data(), 512);
        for (int i = 0; i < 512; ++i) {
            master += std::abs(l[static_cast<size_t>(i)]);
            direct += std::abs(e.hardwareOutput(1, 0)[i]);
        }
    }
    CHECK(master < 1e-6);
    CHECK(direct > 1.0);
}

TEST("plugins: Mono / Mono -> Stereo channels fold a stereo signal before the plugin (and after, for Mono)") {
    // A hard-panned synth through a 0 dB Gain insert: Stereo keeps it in the left channel, Mono
    // centres it, and the setting is saved.
    Project p = song();
    const auto synth = p.tracks[0].id;
    p.findTrack(synth)->pan = -1.0;
    auto gain = makeBuiltin(kBuiltinGain, "Gain");
    gain.id = "g";
    addInsert(p, synth, gain);
    auto leftRight = [&](const Project& q) {
        const auto a = render(q);
        double l = 0, r = 0;
        for (int64_t f = 0; f < static_cast<int64_t>(0.2 * kSr); ++f) {
            l += std::abs(a.samples[static_cast<size_t>(f * 2)]);
            r += std::abs(a.samples[static_cast<size_t>(f * 2 + 1)]);
        }
        return std::pair<double, double>{l, r};
    };
    // Pan applies after inserts, so put the panning on the source: use a second track panned
    // left into a bus with the plugin.
    Project q = song();
    const auto s2 = q.tracks[0].id;
    q.findTrack(s2)->pan = -1.0;
    const auto bus = addBus(q, "FX");
    setTrackOutput(q, s2, bus);
    auto g2 = makeBuiltin(kBuiltinGain, "Gain");
    g2.id = "g2";
    addInsert(q, bus, g2);
    const auto st = leftRight(q);
    CHECK(st.first > 10 * st.second + 1e-9);  // stereo: still on the left
    for (auto& fx : q.findTrack(bus)->inserts) fx.channels = 1;
    const auto mono = leftRight(q);
    CHECK(std::abs(mono.first - mono.second) < 0.01 * (mono.first + 1e-9));  // centred
    const auto dir = th::tempDir("chmode");
    saveProjectPackage(q, dir);
    CHECK(loadProjectPackage(dir).findTrack(bus)->inserts[0].channels == 1);
    (void)leftRight(p);
}
