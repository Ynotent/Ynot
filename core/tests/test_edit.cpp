#include "helpers.hpp"
#include "test.hpp"

using namespace ynot;

namespace {
constexpr int64_t kBeat = kTicksPerQuarter;  // 0.5 s at 120 BPM

// Two audio tracks sharing a 4 s, 48 kHz take, plus an instrument track.
Project editProject() {
    Project p;
    p.id = "p";
    p.tempoBpm = 120;
    MediaRef m;
    m.id = "m";
    m.sampleRate = 48000;
    m.channels = 1;
    m.frames = 4 * 48000;  // 8 beats
    p.media.push_back(m);
    Track a;
    a.id = "a";
    a.kind = TrackKind::Audio;
    a.audioClips = {{"c1", "m", 0, 4 * kBeat, 0, 0.0, {}, 0, 1.0, {}, {}, 0, 0, 0}};
    Track b;
    b.id = "b";
    b.kind = TrackKind::Audio;
    Track k;
    k.id = "k";
    k.kind = TrackKind::Instrument;
    k.midiClips = {{"mc", 0, 4 * kBeat, {{0, kBeat, 60, 100}, {2 * kBeat, kBeat, 64, 100}}, std::nullopt, {}}};
    p.tracks = {a, b, k};
    return p;
}
}  // namespace

TEST("edit: snap to grid") {
    CHECK_EQ(snapTick(1000, kBeat), kBeat);
    CHECK_EQ(snapTick(1500, kBeat), 2 * kBeat);
    CHECK_EQ(snapTick(1234, 0), int64_t(1234));
}

TEST("edit: move a clip in time and onto another track of the same kind") {
    Project p = editProject();
    CHECK(moveClip(p, "a", "c1", 2 * kBeat));
    CHECK_EQ(p.findTrack("a")->audioClips[0].startTick, 2 * kBeat);
    CHECK(moveClip(p, "a", "c1", kBeat, "b"));
    CHECK(p.findTrack("a")->audioClips.empty());
    CHECK_EQ(p.findTrack("b")->audioClips[0].startTick, kBeat);
    CHECK(!moveClip(p, "b", "c1", 0, "k"));  // audio can't go on an instrument track
    CHECK(!moveClip(p, "k", "mc", 0, "a"));  // MIDI can't go on an audio track
    CHECK(moveClip(p, "b", "c1", -500));      // clamps at the song start
    CHECK_EQ(p.findTrack("b")->audioClips[0].startTick, int64_t(0));
}

TEST("edit: moving an audio clip onto another replaces the overlapped part") {
    Project p = editProject();
    p.findTrack("b")->audioClips = {{"c2", "m", 0, 4 * kBeat, 0, 0.0, {}, 0, 1.0, {}, {}, 0, 0, 0}};
    CHECK(moveClip(p, "a", "c1", 2 * kBeat, "b"));
    auto& clips = p.findTrack("b")->audioClips;
    CHECK_EQ(clips.size(), size_t(2));
    CHECK_EQ(clips[0].id, std::string("c2"));
    CHECK_EQ(clips[0].lengthTick, 2 * kBeat);
}

TEST("edit: trimming audio moves the source offset and respects the recording's length") {
    Project p = editProject();
    CHECK(trimClipStart(p, "a", "c1", kBeat));
    auto* c = &p.findTrack("a")->audioClips[0];
    CHECK_EQ(c->startTick, kBeat);
    CHECK_EQ(c->lengthTick, 3 * kBeat);
    CHECK_EQ(c->sourceOffsetFrames, int64_t(24000));
    CHECK(trimClipStart(p, "a", "c1", -10 * kBeat));  // can't reveal audio before the take began
    c = &p.findTrack("a")->audioClips[0];
    CHECK_EQ(c->startTick, int64_t(0));
    CHECK_EQ(c->sourceOffsetFrames, int64_t(0));
    CHECK(trimClipEnd(p, "a", "c1", 100 * kBeat));    // can't extend past the end of the take
    CHECK_EQ(p.findTrack("a")->audioClips[0].lengthTick, 8 * kBeat);
    CHECK(trimClipEnd(p, "a", "c1", 0));              // never shorter than the minimum
    CHECK_EQ(p.findTrack("a")->audioClips[0].lengthTick, kMinClipTicks);
}

TEST("edit: MIDI trims hide notes without deleting them") {
    Project p = editProject();
    CHECK(trimClipStart(p, "k", "mc", 2 * kBeat));  // hides the first note
    PackageMediaProvider media(th::tempDir("edit-midi"));
    BuiltinPluginHost host;
    p.findTrack("k")->instrument = makeBuiltin(kBuiltinSynth, "Synth");
    p.findTrack("a")->mute = true;
    // Only the second note (beat 2..3) sounds: silence in the first second.
    AudioBuffer out = renderProject(p, media, host, 48000, 0.0);
    CHECK(th::rms(out, 0, 47000) < 1e-6);
    CHECK(th::rms(out, 49000, 70000) > 0.01);
    CHECK(trimClipStart(p, "k", "mc", 0));  // extend back: the note returns
    CHECK_EQ(p.findTrack("k")->midiClips[0].notes[0].tick, int64_t(0));
    CHECK_EQ(p.findTrack("k")->midiClips[0].notes.size(), size_t(2));
}

TEST("edit: split audio and MIDI clips") {
    Project p = editProject();
    auto right = splitClip(p, "a", "c1", kBeat);
    CHECK(right.has_value());
    auto& clips = p.findTrack("a")->audioClips;
    CHECK_EQ(clips.size(), size_t(2));
    CHECK_EQ(clips[0].lengthTick, kBeat);
    CHECK_EQ(clips[1].startTick, kBeat);
    CHECK_EQ(clips[1].sourceOffsetFrames, int64_t(24000));
    CHECK(!splitClip(p, "a", "c1", 0).has_value());  // at the very edge: no-op

    auto midiRight = splitClip(p, "k", "mc", 2 * kBeat);
    CHECK(midiRight.has_value());
    auto& mclips = p.findTrack("k")->midiClips;
    CHECK_EQ(mclips[1].notes[1].tick, int64_t(0));  // second note now starts the right clip
}

TEST("edit: split playback sounds identical to the unsplit clip") {
    auto dir = th::tempDir("split-same");
    Project p = makeDemoProject(dir);
    p.tracks[1].mute = p.tracks[2].mute = true;
    PackageMediaProvider media(dir);
    BuiltinPluginHost host;
    AudioBuffer before = renderProject(p, media, host, 48000, 0.0);
    auto maxDiffAfterSplit = [&](int64_t atTick) {
        Project q = p;
        CHECK(splitClip(q, q.tracks[0].id, q.tracks[0].audioClips[0].id, atTick).has_value());
        AudioBuffer after = renderProject(q, media, host, 48000, 0.0);
        CHECK_EQ(before.samples.size(), after.samples.size());
        // Compare the clip body; the final 2 samples where the 2 s take runs out can differ by
        // one interpolated sample (end-of-media edge, not a discontinuity at the split).
        double d = 0;
        for (size_t i = 0; i < static_cast<size_t>(95990 * 2); ++i)
            d = std::max(d, static_cast<double>(std::fabs(before.samples[i] - after.samples[i])));
        return d;
    };
    // The demo take is 44.1 kHz; at 120 BPM every 32 ticks is a whole number of its samples.
    CHECK(maxDiffAfterSplit(kBeat + 128) < 1e-5);
    // Elsewhere the stored source offset rounds to the nearest source sample (at most half a
    // sample, ~11 microseconds at 44.1 kHz): bounded and inaudible. For this 220 Hz take at
    // peak level 0.3 * -3 dB, half a sample of shift changes a sample by at most
    // 0.212 * 2*pi*220/44100 * 0.5 = 0.0033. Sample-exact offsets are planned for format v2.
    CHECK(maxDiffAfterSplit(kBeat + 123) < 0.0034);
}

TEST("edit: delete and undo/redo through snapshots") {
    Project p = editProject();
    History h;
    h.record(p);
    CHECK(deleteClip(p, "a", "c1"));
    CHECK(p.findTrack("a")->audioClips.empty());
    h.record(p);
    CHECK(moveClip(p, "k", "mc", 4 * kBeat));
    CHECK(h.undo(p));
    CHECK_EQ(p.findTrack("k")->midiClips[0].startTick, int64_t(0));
    CHECK(h.undo(p));
    CHECK_EQ(p.findTrack("a")->audioClips.size(), size_t(1));
    CHECK(!h.canUndo());
    CHECK(h.redo(p));
    CHECK(p.findTrack("a")->audioClips.empty());
    h.record(p);  // a new edit clears the redo stack
    CHECK(!h.canRedo());
    CHECK(!deleteClip(p, "a", "nope"));
}

TEST("tracks: add, rename, remove; instrument tracks start with a working synth") {
    Project p = editProject();
    const auto before = p.tracks.size();
    std::string inst = addTrack(p, TrackKind::Instrument);
    std::string aud = addTrack(p, TrackKind::Audio, "Guitar");
    CHECK_EQ(p.tracks.size(), before + 2);
    CHECK(inst != aud && !inst.empty());
    CHECK_EQ(p.findTrack(aud)->name, std::string("Guitar"));
    CHECK_EQ(p.findTrack(inst)->name, std::string("Instrument 2"));  // one instrument track existed
    CHECK(p.findTrack(inst)->instrument && p.findTrack(inst)->instrument->uid == kBuiltinSynth);
    CHECK(!p.findTrack(aud)->instrument);
    CHECK(p.orderedTracks().back()->id == aud);  // appended at the end
    CHECK(p.findTrack(inst)->color != p.findTrack(aud)->color);

    // The new instrument track plays notes straight away.
    p.findTrack(inst)->midiClips = {{"m", 0, kBeat, {{0, kBeat / 2, 60, 100}}, std::nullopt, {}}};
    for (auto& t : p.tracks) t.mute = t.id != inst;
    PackageMediaProvider media(th::tempDir("addtrack"));
    BuiltinPluginHost host;
    CHECK(th::rms(renderProject(p, media, host, 48000, 0.0)) > 0.01);

    CHECK(renameTrack(p, inst, "Bass"));
    CHECK(!renameTrack(p, inst, ""));
    CHECK(removeTrack(p, inst));
    CHECK(p.findTrack(inst) == nullptr);
    CHECK(!removeTrack(p, inst));
}

TEST("plugins: add, reorder, bypass and remove effects; swap instruments") {
    Project p = editProject();
    auto gain = makeBuiltin(kBuiltinGain, "Gain");
    gain.params["gainDb"] = -60.0;  // nearly silent: easy to hear whether it's active
    auto lp = makeBuiltin(kBuiltinFilter, "Lowpass");
    const std::string g = addInsert(p, "a", gain);
    const std::string f = addInsert(p, "a", lp, 0);  // at the front
    CHECK_EQ(p.findTrack("a")->inserts.size(), size_t(2));
    CHECK_EQ(p.findTrack("a")->inserts[0].id, f);
    CHECK(moveInsert(p, "a", f, 5));                 // clamps to the end
    CHECK_EQ(p.findTrack("a")->inserts[1].id, f);

    auto dir = th::tempDir("plugins");
    AudioBuffer take;
    take.sampleRate = 48000;
    take.channels = 1;
    take.samples.assign(48000, 0.5f);
    std::string mid = addMedia(p, dir, take, "recording").id;
    p.findTrack("a")->audioClips = {{"c1", mid, 0, 2 * kBeat, 0, 0.0, {}, 0, 1.0, {}, {}, 0, 0, 0}};
    p.findTrack("k")->mute = true;
    PackageMediaProvider media(dir);
    BuiltinPluginHost host;
    const double quiet = th::rms(renderProject(p, media, host, 48000, 0.0), 1000, 20000);
    CHECK(setPluginBypassed(p, "a", g, true));
    const double loud = th::rms(renderProject(p, media, host, 48000, 0.0), 1000, 20000);
    CHECK(loud > quiet * 100);
    CHECK(setPluginBypassed(p, "a", g, false));
    CHECK(removePlugin(p, "a", g));
    CHECK_EQ(p.findTrack("a")->inserts.size(), size_t(1));
    CHECK(!removePlugin(p, "a", g));

    // Instruments: only on instrument tracks; swapping unfreezes; removing silences.
    auto other = makeBuiltin(kBuiltinSynth, "Synth 2");
    CHECK(!setInstrument(p, "a", other));
    p.findTrack("k")->frozen = true;
    CHECK(setInstrument(p, "k", other));
    CHECK(!p.findTrack("k")->frozen);
    CHECK_EQ(p.findTrack("k")->instrument->name, std::string("Synth 2"));
    CHECK(removePlugin(p, "k", p.findTrack("k")->instrument->id));
    CHECK(!p.findTrack("k")->instrument);
}

TEST("import: decoded audio becomes a clip that plays at its own sample rate") {
    Project p = editProject();
    auto dir = th::tempDir("import");
    AudioBuffer a;  // 0.5 s stereo at 44.1 kHz (like a typical MP3)
    a.sampleRate = 44100;
    a.channels = 2;
    for (int i = 0; i < 22050; ++i) {
        const float v = static_cast<float>(0.4 * std::sin(2 * 3.14159265358979 * 440.0 * i / 44100.0));
        a.samples.push_back(v);
        a.samples.push_back(v);
    }
    const std::string clip = importAudioClip(p, dir, "b", a, 2 * kBeat);
    CHECK(!clip.empty());
    auto& c = p.findTrack("b")->audioClips.at(0);
    CHECK_EQ(c.startTick, 2 * kBeat);
    CHECK_EQ(c.lengthTick, kBeat);  // 0.5 s at 120 BPM
    const MediaRef* m = p.findMedia(c.mediaId);
    CHECK(m && m->origin == "import" && m->sampleRate == 44100.0);
    CHECK(importAudioClip(p, dir, "k", a, 0).empty());  // not an audio track
    CHECK(importAudioClip(p, dir, "b", AudioBuffer{}, 0).empty());

    for (auto& t : p.tracks) t.mute = t.id != "b";
    PackageMediaProvider media(dir);
    BuiltinPluginHost host;
    AudioBuffer out = renderProject(p, media, host, 48000, 0.0);
    CHECK(th::rms(out, 0, 47000) < 1e-6);         // silent before the clip
    CHECK(th::rms(out, 49000, 70000) > 0.2);      // the imported tone
    // And it survives a save/load round trip with its media.
    saveProjectPackage(p, dir);
    Project q = loadProjectPackage(dir);
    CHECK(loadMedia(*q.findMedia(c.mediaId), dir).frames() == 22050);
}

TEST("selection: move, copy/paste, duplicate and delete several clips together") {
    Project p = editProject();  // a: audio c1 [0, 4 beats); k: MIDI mc [0, 4 beats)
    p.findTrack("b")->audioClips = {{"c2", "m", 4 * kBeat, 2 * kBeat, 0, 0.0, {}, 0, 1.0, {}, {}, 0, 0, 0}};
    const std::vector<ClipRef> sel = {{"a", "c1"}, {"k", "mc"}, {"b", "c2"}};

    // Move all by 2 beats: spacing kept.
    CHECK(moveClips(p, sel, 2 * kBeat));
    CHECK_EQ(p.findTrack("a")->audioClips.at(0).startTick, 2 * kBeat);
    CHECK_EQ(p.findTrack("k")->midiClips.at(0).startTick, 2 * kBeat);
    CHECK_EQ(p.findTrack("b")->audioClips.at(0).startTick, 6 * kBeat);
    // A move past the song start stops with the earliest clip at 0.
    CHECK(moveClips(p, sel, -10 * kBeat));
    CHECK_EQ(p.findTrack("a")->audioClips.at(0).startTick, int64_t(0));
    CHECK_EQ(p.findTrack("b")->audioClips.at(0).startTick, 4 * kBeat);

    // Copy + paste at beat 8: new clips, same tracks, same spacing.
    auto clip = copyClips(p, sel);
    CHECK_EQ(clip.size(), size_t(3));
    auto pasted = pasteClips(p, clip, 8 * kBeat);
    CHECK_EQ(pasted.size(), size_t(3));
    CHECK_EQ(p.findTrack("a")->audioClips.size(), size_t(2));
    CHECK_EQ(p.findTrack("a")->audioClips.at(1).startTick, 8 * kBeat);
    CHECK_EQ(p.findTrack("b")->audioClips.at(1).startTick, 12 * kBeat);
    CHECK(p.findTrack("a")->audioClips.at(1).id != "c1");
    CHECK_EQ(p.findTrack("k")->midiClips.at(1).notes.size(), size_t(2));

    // Duplicate: right after the selection's end (beat 6 -> copies start at beat 6).
    auto dup = duplicateClips(p, {{"a", "c1"}, {"b", "c2"}});
    CHECK_EQ(dup.size(), size_t(2));
    bool found = false;
    for (auto& c : p.findTrack("a")->audioClips) found |= c.startTick == 6 * kBeat;
    CHECK(found);

    // Range query (the box you drag) and deleting a selection.
    auto inBox = clipsInRange(p, {"a", "k"}, 0, kBeat);
    CHECK_EQ(inBox.size(), size_t(2));
    CHECK(deleteClips(p, inBox));
    CHECK(clipsInRange(p, {"a", "k"}, 0, kBeat).empty());
    CHECK(pasteClips(p, {}, 0).empty());
}

TEST("edit: a selection moves across tracks together, keeping its layout") {
    Project p;
    p.id = "p";
    const auto a = addTrack(p, TrackKind::Audio, "A");
    const auto b = addTrack(p, TrackKind::Audio, "B");
    const auto c = addTrack(p, TrackKind::Audio, "C");
    const auto keys = addTrack(p, TrackKind::Instrument, "Keys");
    auto clip = [](const char* id, int64_t start) {
        AudioClip c;
        c.id = id;
        c.mediaId = "m";
        c.startTick = start;
        c.lengthTick = 960;
        return c;
    };
    p.findTrack(a)->audioClips.push_back(clip("x", 0));
    p.findTrack(b)->audioClips.push_back(clip("y", 1920));
    std::vector<ClipRef> sel{{a, "x"}, {b, "y"}};
    CHECK(moveClipsAcross(p, sel, 960, 1));  // one track down, a beat later
    CHECK(p.findTrack(a)->audioClips.empty());
    CHECK_EQ(p.findTrack(b)->audioClips.size(), size_t(1));
    CHECK_EQ(p.findTrack(b)->audioClips[0].id, std::string("x"));
    CHECK_EQ(p.findTrack(b)->audioClips[0].startTick, int64_t(960));
    CHECK_EQ(p.findTrack(c)->audioClips[0].startTick, int64_t(2880));
    CHECK(sel[0].trackId == b || sel[1].trackId == b);
    // Down again would put audio on the instrument track: stays put vertically.
    CHECK(moveClipsAcross(p, sel, 0, 1));
    CHECK_EQ(p.findTrack(c)->audioClips.size(), size_t(1));
    CHECK(p.findTrack(keys)->audioClips.empty());
    // Up past the top is limited.
    CHECK(moveClipsAcross(p, sel, 0, -9));
    CHECK_EQ(p.findTrack(a)->audioClips.size(), size_t(1));
}

TEST("edit: several tracks move up or down as a block") {
    Project p;
    p.id = "p";
    const auto a = addTrack(p, TrackKind::Audio, "A");
    const auto b = addTrack(p, TrackKind::Audio, "B");
    const auto c = addTrack(p, TrackKind::Audio, "C");
    const auto d = addTrack(p, TrackKind::Audio, "D");
    auto names = [&] {
        std::string s;
        for (const auto* t : p.orderedTracks()) s += t->name;
        return s;
    };
    CHECK(moveTracks(p, {c, a}, 2));  // A and C after B and D
    CHECK_EQ(names(), std::string("BDAC"));
    CHECK(nudgeTracks(p, {a, c}, -1));
    CHECK_EQ(names(), std::string("BACD"));
    CHECK(nudgeTracks(p, {b}, 3));
    CHECK_EQ(names(), std::string("ACDB"));
    CHECK(!nudgeTracks(p, {b}, 1));  // already at the bottom
    (void)d;
}

TEST("edit: MIDI file parts become regions: new instrument tracks, or onto the track they were dropped on") {
    Project p;
    p.id = "p";
    const auto keys = addTrack(p, TrackKind::Instrument, "Keys");
    MidiPart bass{"Bass", {{0, 480, 36, 100}, {1920, 480, 38, 90}}, {}};
    MidiPart drums{"Drums", {{0, 120, 36, 120}}, {}};
    MidiPart empty{"Empty", {}, {}};
    const auto made = placeMidiParts(p, {bass, drums, empty}, 3840);
    CHECK_EQ(made.size(), size_t(2));
    CHECK_EQ(p.findTrack(made[0])->name, std::string("Bass"));
    const auto& clip = p.findTrack(made[0])->midiClips.at(0);
    CHECK_EQ(clip.startTick, int64_t(3840));
    CHECK_EQ(clip.lengthTick, p.barTicks());  // rounded up to whole bars
    CHECK_EQ(clip.notes.size(), size_t(2));
    const auto onto = placeMidiParts(p, {bass}, 0, keys);
    CHECK(onto.size() == 1 && onto[0] == keys);
    CHECK_EQ(p.findTrack(keys)->midiClips.size(), size_t(1));
}

TEST("edit: MIDI recording modes: merge into the region, replace the span, or a new region") {
    auto track = [] {
        Track t;
        t.id = "t";
        t.kind = TrackKind::Instrument;
        t.midiClips.push_back({"old", 0, 4 * 960, {{0, 480, 60, 100}, {960, 480, 62, 100}, {2880, 480, 64, 100}}, std::nullopt, {}});
        return t;
    };
    const MidiClip rec{"", 960, 1920, {{0, 240, 67, 110}}, std::nullopt, {}};  // a take from beat 2 to beat 4
    Track merge = track();
    CHECK_EQ(placeRecordedMidi(merge, rec, MidiRecordMode::Merge), std::string("old"));
    CHECK(merge.midiClips.size() == 1 && merge.midiClips[0].notes.size() == 4);
    Track replace = track();
    placeRecordedMidi(replace, rec, MidiRecordMode::Replace);
    CHECK_EQ(replace.midiClips.size(), size_t(2));
    CHECK_EQ(replace.midiClips[0].notes.size(), size_t(2));  // beat 2's note (in the span) is gone
    Track layered = track();
    placeRecordedMidi(layered, rec, MidiRecordMode::NewRegion);
    CHECK(layered.midiClips.size() == 2 && layered.midiClips[0].notes.size() == 3);
}

TEST("edit: Option-drag copies regions (originals stay; the copies move by the drag, across tracks)") {
    Project p;
    for (const char* id : {"a", "b"}) {
        Track t;
        t.id = id;
        t.kind = TrackKind::Instrument;
        t.order = id[0] == 'a' ? 0 : 1;
        p.tracks.push_back(t);
    }
    MidiClip c;
    c.id = "c1";
    c.startTick = 0;
    c.lengthTick = 960 * 4;
    c.notes.push_back({0, 480, 60, 100});
    p.tracks[0].midiClips.push_back(c);
    std::vector<ClipRef> refs{{"a", "c1"}};
    CHECK(copyClipsAcross(p, refs, 960 * 4, 1));
    CHECK_EQ(p.tracks[0].midiClips.size(), size_t(1));           // the original stays
    CHECK_EQ(p.tracks[0].midiClips[0].startTick, int64_t(0));
    CHECK_EQ(p.tracks[1].midiClips.size(), size_t(1));           // the copy is on track b, a bar later
    CHECK_EQ(p.tracks[1].midiClips[0].startTick, int64_t(960 * 4));
    CHECK(p.tracks[1].midiClips[0].id != "c1");
    CHECK(refs.size() == 1 && refs[0].trackId == "b" && refs[0].clipId == p.tracks[1].midiClips[0].id);
    CHECK_EQ(p.tracks[1].midiClips[0].notes.size(), size_t(1));
    // Copy in place (no move) still makes a copy.
    std::vector<ClipRef> again{{"a", "c1"}};
    CHECK(copyClipsAcross(p, again, 0, 0));
    CHECK_EQ(p.tracks[0].midiClips.size(), size_t(2));
}
