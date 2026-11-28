#include "helpers.hpp"
#include "test.hpp"

using namespace ynot;

namespace {
constexpr double kSr = 48000;
constexpr double kTau = 6.283185307179586;
constexpr int64_t kQ = kTicksPerQuarter;

// A rough multitrack: a voice-like lead vocal, a very loud bass, quiet keys, drums.
Project roughMix(const std::string& dir) {
    Project p;
    p.id = "p";
    p.tempoBpm = 120;
    auto audio = [&](const std::string& name, auto gen, double seconds) {
        const auto id = addTrack(p, TrackKind::Audio, name);
        AudioBuffer a;
        a.sampleRate = kSr;
        a.channels = 1;
        for (int i = 0; i < static_cast<int>(seconds * kSr); ++i) a.samples.push_back(static_cast<float>(gen(i / kSr)));
        importAudioClip(p, dir, id, a, 0);
        return id;
    };
    audio("Lead Vocal", [](double t) {
        const double f = 220 * (1 + 0.01 * std::sin(kTau * 5 * t));
        return 0.05 * (std::sin(kTau * f * t) + 0.5 * std::sin(kTau * 2 * f * t) + 0.3 * std::sin(kTau * 3 * f * t)) *
               (0.6 + 0.4 * std::sin(kTau * 0.5 * t));
    }, 8);
    audio("Bass", [](double t) { return 0.8 * std::sin(kTau * 55 * t); }, 8);
    const auto keys = addTrack(p, TrackKind::Instrument, "Keys");
    std::vector<MidiNote> chord;
    for (int b = 0; b < 4; ++b)
        for (int n : {60, 64, 67}) chord.push_back({b * 4 * kQ, 4 * kQ, n, 40});
    p.findTrack(keys)->midiClips.push_back({"k", 0, 16 * kQ, chord, std::nullopt, {}});
    const auto drums = addDrumTrack(p, 0, 4);
    const auto clip = p.findTrack(drums)->midiClips[0].id;
    for (int s = 0; s < 64; s += 4) setStep(p, drums, clip, s % 8 == 0 ? 36 : 38, s, 110);
    return p;
}

const TrackAnalysis* find(const std::vector<TrackAnalysis>& v, const std::string& name) {
    for (const auto& a : v)
        if (a.name == name) return &a;
    return nullptr;
}
}  // namespace

TEST("mix assistant: recognises what each track is") {
    auto dir = th::tempDir("mix-roles");
    Project p = roughMix(dir);
    PackageMediaProvider media(dir);
    BuiltinPluginHost host;
    const auto a = analyzeTracks(p, media, host, kSr);
    CHECK(find(a, "Lead Vocal") && find(a, "Lead Vocal")->role == TrackRole::LeadVocal);
    CHECK(find(a, "Bass") && find(a, "Bass")->role == TrackRole::Bass);
    CHECK(find(a, "Keys") && find(a, "Keys")->role == TrackRole::Keys);
    CHECK(find(a, "Drums") && find(a, "Drums")->role == TrackRole::Drums);
    CHECK(find(a, "Bass")->bandsDb[0] > -1);  // its energy is all in the sub (55 Hz)
    CHECK_NEAR(find(a, "Bass")->lowPeakHz, 55, 4);
}

TEST("mix assistant: suggestions balance the mix; applying twice doesn't stack effects") {
    auto dir = th::tempDir("mix-apply");
    Project p = roughMix(dir);
    PackageMediaProvider media(dir);
    BuiltinPluginHost host;
    auto plan = suggestMix(p, analyzeTracks(p, media, host, kSr), MixStyle::Balanced);
    CHECK(!plan.actions.empty());
    bool vocalComp = false, keysPan = false, sends = false;
    for (const auto& a : plan.actions) {
        const auto* t = p.findTrack(a.trackId);
        vocalComp |= a.kind == MixAction::Kind::Compressor && t->name == "Lead Vocal";
        keysPan |= a.kind == MixAction::Kind::Pan && t->name == "Keys";
        sends |= a.kind == MixAction::Kind::Send;
        CHECK(!a.title.empty() && !a.reason.empty());
    }
    CHECK(vocalComp && keysPan && sends);
    applyMixActions(p, plan.actions);
    // After: the bass is no longer louder than the vocal; levels sit near their targets.
    const auto after = analyzeTracks(p, media, host, kSr);
    auto heard = [&](const std::string& name) {
        const auto* a = find(after, name);
        return a->loudnessLufs + p.findTrack(a->trackId)->gainDb;
    };
    CHECK(heard("Lead Vocal") > heard("Bass") + 2);
    CHECK_NEAR(heard("Bass") - heard("Lead Vocal"), -4, 1.5);
    CHECK_NEAR(heard("Keys") - heard("Lead Vocal"), -7, 1.5);
    // One reverb return made, shared by the sends.
    int buses = 0;
    for (const auto& t : p.tracks) buses += t.kind == TrackKind::Bus;
    CHECK_EQ(buses, 1);
    // Running it again replaces its own EQ/compressor instead of adding more.
    const auto vocal = find(after, "Lead Vocal")->trackId;
    const size_t inserts = p.findTrack(vocal)->inserts.size();
    applyMixActions(p, suggestMix(p, after, MixStyle::VocalForward).actions);
    CHECK_EQ(p.findTrack(vocal)->inserts.size(), inserts);
    buses = 0;
    for (const auto& t : p.tracks) buses += t.kind == TrackKind::Bus;
    CHECK_EQ(buses, 1);
}

TEST("mastering assistant: reaches the loudness target with true peaks under the ceiling") {
    auto dir = th::tempDir("master");
    Project p = roughMix(dir);
    PackageMediaProvider media(dir);
    BuiltinPluginHost host;
    applyMixActions(p, suggestMix(p, analyzeTracks(p, media, host, kSr), MixStyle::Balanced).actions);
    for (auto target : {MasterTarget::Streaming, MasterTarget::Loud}) {
        const auto info = masterTargetInfo(target);
        auto r = masterSong(p, media, host, kSr, target);
        CHECK(r.reachedTarget);
        CHECK_NEAR(r.after.integratedLufs, info.lufs, 0.5);
        if (r.after.truePeakDb > info.ceilingDb + 0.3) std::printf("  %s: true peak %.2f sample %.2f lufs %.2f\n", info.name, r.after.truePeakDb, r.after.samplePeakDb, r.after.integratedLufs);
        CHECK(r.after.truePeakDb <= info.ceilingDb + 0.3);
        CHECK(!r.notes.empty());
        CHECK_EQ(p.masterInserts.size(), size_t(3));  // replaced, not stacked
    }
}
