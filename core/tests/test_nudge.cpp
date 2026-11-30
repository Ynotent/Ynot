#include <filesystem>

#include "helpers.hpp"
#include "test.hpp"

using namespace ynot;

TEST("nudge: audio regions move sample-exactly, finer than a tick") {
    const auto dir = (std::filesystem::temp_directory_path() / "ynot-nudge-test").string();
    Project p;
    p.tempoBpm = 120;
    AudioBuffer a;
    a.sampleRate = 48000;
    a.channels = 1;
    a.samples.assign(48000, 0.1f);
    const auto tid = addTrack(p, TrackKind::Audio, "Audio");
    importAudioClip(p, dir, tid, a, kTicksPerQuarter * 4);
    auto clip = [&] { return p.findTrack(tid)->audioClips.at(0); };
    const auto id = clip().id;
    const double s0 = audioClipSoundStart(p, clip());
    for (int i = 0; i < 7; ++i) CHECK(nudgeClipsBySeconds(p, {{tid, id}}, 1.0 / 48000));  // +1 sample each
    CHECK(std::abs((audioClipSoundStart(p, clip()) - s0) * 48000 - 7) < 0.01);
    CHECK(nudgeClipsBySeconds(p, {{tid, id}}, -3.0 / 48000));
    CHECK(std::abs((audioClipSoundStart(p, clip()) - s0) * 48000 - 4) < 0.01);
    // Back to where it was: the offset is gone again.
    CHECK(nudgeClipsBySeconds(p, {{tid, id}}, -4.0 / 48000));
    CHECK(std::abs(audioClipSoundStart(p, clip()) - s0) < 1e-6);
    CHECK_EQ(clip().startTick, kTicksPerQuarter * 4);
    CHECK_EQ(clip().sourceOffsetFrames, int64_t(0));
    // Never before the song start.
    CHECK(nudgeClipsBySeconds(p, {{tid, id}}, -100.0));
    CHECK(audioClipSoundStart(p, clip()) >= -1e-9);
    std::filesystem::remove_all(dir);
}

TEST("nudge: playback follows a sample nudge exactly") {
    const auto dir = (std::filesystem::temp_directory_path() / "ynot-nudge-test2").string();
    Project p;
    p.tempoBpm = 120;
    AudioBuffer a;
    a.sampleRate = 48000;
    a.channels = 1;
    a.samples.assign(4800, 0.f);
    a.samples[0] = 1.f;  // a click on the first sample
    const auto tid = addTrack(p, TrackKind::Audio, "Audio");
    importAudioClip(p, dir, tid, a, kTicksPerQuarter);  // beat 2 = 0.5 s = frame 24000
    const auto cid = p.findTrack(tid)->audioClips.at(0).id;
    auto clickAt = [&] {
        PackageMediaProvider media(dir);
        BuiltinPluginHost host;
        const auto out = renderProject(p, media, host, 48000, 0.0);
        for (int64_t f = 0; f < out.frames(); ++f)
            if (std::abs(out.samples[static_cast<size_t>(f * out.channels)]) > 0.1f) return f;
        return int64_t(-1);
    };
    const auto f0 = clickAt();
    CHECK_EQ(f0, int64_t(24000));
    for (int i = 0; i < 5; ++i) nudgeClipsBySamples(p, {{tid, cid}}, 1);
    CHECK_EQ(clickAt(), f0 + 5);
    nudgeClipsBySamples(p, {{tid, cid}}, -7);
    CHECK_EQ(clickAt(), f0 - 2);
    std::filesystem::remove_all(dir);
}

TEST("region loop: a region repeats to where its loop is dragged, and saves") {
    const auto dir = (std::filesystem::temp_directory_path() / "ynot-loop-test").string();
    std::filesystem::remove_all(dir);
    Project p;
    p.tempoBpm = 120;  // a bar = 2 s = 96000 frames at 48 kHz
    AudioBuffer a;
    a.sampleRate = 48000;
    a.channels = 1;
    a.samples.assign(96000, 0.f);
    a.samples[0] = 1.f;  // a click at the start of the bar
    const auto tid = addTrack(p, TrackKind::Audio, "Audio");
    importAudioClip(p, dir, tid, a, 0);
    auto& clip = p.findTrack(tid)->audioClips.at(0);
    clip.lengthTick = p.barTicks();
    CHECK(setClipLoop(p, tid, clip.id, p.barTicks() * 3 + p.barTicks() / 2));  // 3.5 bars
    CHECK_EQ(p.endTick(), p.barTicks() * 3 + p.barTicks() / 2);
    PackageMediaProvider media(dir);
    BuiltinPluginHost host;
    const auto out = renderProject(p, media, host, 48000, 0.0);
    std::vector<int64_t> clicks;
    for (int64_t f = 0; f < out.frames(); ++f)
        if (std::abs(out.samples[static_cast<size_t>(f * out.channels)]) > 0.5f) clicks.push_back(f);
    CHECK_EQ(clicks.size(), size_t(4));
    for (size_t i = 0; i < clicks.size(); ++i) CHECK_EQ(clicks[i], static_cast<int64_t>(i) * 96000);
    // A MIDI region: one note per repeat.
    const auto mid = addTrack(p, TrackKind::Instrument, "Keys");
    MidiClip m;
    m.id = "m1";
    m.startTick = 0;
    m.lengthTick = p.barTicks();
    m.notes.push_back({0, 480, 60, 100});
    p.findTrack(mid)->midiClips.push_back(m);
    CHECK(setClipLoop(p, mid, "m1", p.barTicks() * 2));
    CHECK_EQ(p.findTrack(mid)->midiClips[0].loopTick, p.barTicks() * 2);
    // Saved and read back.
    const auto j = projectToJson(p);
    const auto q = projectFromJson(j);
    CHECK_EQ(q.findTrack(tid)->audioClips.at(0).loopTick, p.barTicks() * 3 + p.barTicks() / 2);
    CHECK_EQ(q.findTrack(mid)->midiClips.at(0).loopTick, p.barTicks() * 2);
    // Dragging back to the region's end turns the loop off.
    CHECK(setClipLoop(p, mid, "m1", p.barTicks()));
    CHECK_EQ(p.findTrack(mid)->midiClips[0].loopTick, int64_t(0));
    std::filesystem::remove_all(dir);
}
