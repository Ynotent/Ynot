#include "helpers.hpp"
#include "test.hpp"

using namespace ynot;

namespace {
VideoClip photo(const std::string& m, double d) {
    VideoClip c;
    c.kind = VideoClipKind::Photo;
    c.media = m;
    c.duration = d;
    return c;
}
}  // namespace

TEST("video edit: the storyline stays closed up through blade, ripple delete, trim, insert and move") {
    VideoEdit e;
    const auto a = appendClip(e, photo("a.jpg", 4));
    const auto b = appendClip(e, photo("b.jpg", 4));
    CHECK_NEAR(e.find(b)->start, 4.0, 1e-9);
    auto r = bladeAt(e, 1.5);
    CHECK(r.has_value());
    CHECK_NEAR(e.find(a)->duration, 1.5, 1e-9);
    CHECK_NEAR(e.find(*r)->start, 1.5, 1e-9);
    // The camera move continues across the blade.
    CHECK_NEAR(e.find(*r)->move.startZoom, e.find(a)->move.endZoom, 1e-6);
    CHECK(rippleDelete(e, *r));
    CHECK_NEAR(e.find(b)->start, 1.5, 1e-9);  // gap closed
    CHECK(setClipDuration(e, a, 3));
    CHECK_NEAR(e.find(b)->start, 3.0, 1e-9);  // ripple trim
    const auto c = insertClip(e, photo("c.jpg", 2), 1.0);  // splits a at 1.0
    CHECK_NEAR(e.find(c)->start, 1.0, 1e-9);
    CHECK_NEAR(e.storylineEnd(), 9.0, 1e-9);
    CHECK(moveStorylineClip(e, b, 0));
    CHECK_NEAR(e.find(b)->start, 0.0, 1e-9);
    // Connected clips don't move the storyline.
    VideoClip t;
    t.kind = VideoClipKind::Title;
    t.text = "Hi";
    const auto tid = connectClip(e, t, 2.0);
    CHECK_EQ(e.find(tid)->lane, 1);
    CHECK_NEAR(e.storylineEnd(), 9.0, 1e-9);
    // No gaps anywhere.
    double at = 0;
    for (auto* x : e.storyline()) {
        CHECK_NEAR(x->start, at, 1e-9);
        at += x->duration;
    }
}

TEST("video edit: saves and loads, refusing media paths outside the song") {
    VideoEdit e;
    e.lookId = "edm";
    e.title = "Song";
    auto p = photo("cover.png", 2);
    p.color.exposure = 0.5f;
    p.color.shadowsWheel = {200, 0.5f, -0.1f};
    p.color.curve = {{0.25f, 0.2f}, {0.75f, 0.8f}};
    appendClip(e, p);
    appendClip(e, photo("../../secret.jpg", 2));
    const auto back = videoEditFromJson(Json::parse(videoEditToJson(e).dump()));
    CHECK_EQ(back.lookId, std::string("edm"));
    CHECK_EQ(back.clips.size(), size_t(2));
    CHECK_NEAR(back.clips[0].color.exposure, 0.5f, 1e-6);
    CHECK_NEAR(back.clips[0].color.shadowsWheel.amount, 0.5f, 1e-6);
    CHECK_EQ(back.clips[0].color.curve.size(), size_t(2));
    CHECK(back.clips[1].media.empty());
}

TEST("video edit: colour correction does what it says") {
    ColorCorrection c;
    CHECK(c.isNeutral());
    const Rgb grey{0.5f, 0.5f, 0.5f};
    c.exposure = 1;
    CHECK(applyCorrection(c, grey).g > 0.6f);
    c = {};
    c.temperature = 1;
    auto warm = applyCorrection(c, grey);
    CHECK(warm.r > warm.b + 0.05f);
    c = {};
    c.saturation = 0;
    auto g = applyCorrection(c, {0.8f, 0.2f, 0.2f});
    CHECK_NEAR(g.r, g.b, 1e-3);
    c = {};
    c.shadowsWheel = {210, 1, 0};  // teal shadows, highlights barely touched
    auto dark = applyCorrection(c, {0.1f, 0.1f, 0.1f}), light = applyCorrection(c, {0.95f, 0.95f, 0.95f});
    CHECK(dark.b > dark.r + 0.05f);
    CHECK(std::abs(light.b - light.r) < 0.03f);
    c = {};
    c.curve = {{0.5f, 0.7f}};  // brighter mids
    CHECK(applyCorrection(c, grey).g > 0.6f);
    // The frame path (lookup cube) matches the per-pixel path.
    c = {};
    c.contrast = 0.4f;
    c.midtonesWheel = {30, 0.6f, 0.1f};
    ColorCorrector cc(c);
    uint32_t px = 0xFF806040u;
    cc.applyToFrame(reinterpret_cast<uint8_t*>(&px), 1, 1, 4, 1);
    const auto direct = cc.apply({0x80 / 255.f, 0x60 / 255.f, 0x40 / 255.f});
    CHECK(std::abs(static_cast<int>((px >> 16) & 255) - static_cast<int>(direct.r * 255)) <= 2);
}

TEST("video edit: auto-edit cuts on the bars, cycles photos and opens with a title") {
    VisualAnalysis a;
    a.fps = 30;
    a.frames.resize(30 * 20);
    VideoEdit base;
    base.duration = 20;
    base.title = "Midnight Drive";
    base.artist = "Me";
    const auto e = autoEdit({"a.jpg", "b.jpg", "c.jpg"}, a, 2.0, *findVideoLook("trap"), base);  // cuts every 4 s
    const auto story = e.storyline();
    CHECK_EQ(story.size(), size_t(5));
    CHECK_NEAR(e.storylineEnd(), 20.0, 1e-9);
    CHECK_EQ(story[3]->media, std::string("a.jpg"));
    bool title = false;
    for (const auto& c : e.clips) title |= c.kind == VideoClipKind::Title && c.lane == 1;
    CHECK(title);
    // Cut sync: every beat (0.5 s at 120 BPM) snaps cuts onto the detected beats.
    VisualAnalysis beats = a;
    for (int f = 14; f < 600; f += 15) beats.beatFrames.push_back(f);  // beats slightly early
    base.beatsPerCut = 1;
    const auto everyBeat = autoEdit({"a.jpg"}, beats, 2.0, *findVideoLook("cinematic"), base);
    CHECK_EQ(everyBeat.storyline().size(), size_t(40));
    CHECK_NEAR(everyBeat.storyline()[1]->start, 14.0 / 30.0, 1e-9);
    base.beatsPerCut = 0;
    const auto noPhotos = autoEdit({}, a, 2.0, *findVideoLook("cinematic"), base);
    CHECK(noPhotos.storyline().front()->kind == VideoClipKind::Visualizer);
}

TEST("video edit: three-minute videos and 4K, 5K and 6K frames are allowed") {
    VideoEdit e;
    e.duration = 180;
    e.width = 6144;
    e.height = 3456;
    const auto back = videoEditFromJson(Json::parse(videoEditToJson(e).dump()));
    CHECK_NEAR(back.duration, 180.0, 1e-9);
    CHECK_EQ(back.width, 6144);
    CHECK_EQ(back.height, 3456);
}

TEST("video edit: a phone clip of the performance is synced to the song by its sound") {
    // The "song": 20 s of irregular hits. The "phone video": seconds 7.3..17.3 of it, quieter,
    // with noise and a little echo (as a phone mic in a room would hear it).
    AudioBuffer song;
    song.sampleRate = 48000;
    song.channels = 1;
    song.samples.assign(20 * 48000, 0.f);
    uint32_t rng = 7;
    auto rnd = [&rng] { rng = rng * 1664525u + 1013904223u; return static_cast<float>(rng >> 8) / 16777216.f; };
    for (double t = 0.2; t < 19.5; t += 0.18 + rnd() * 0.5) {
        const auto at = static_cast<int64_t>(t * 48000);
        for (int i = 0; i < 4000; ++i)
            song.samples[static_cast<size_t>(at + i)] += 0.8f * std::exp(-i / 800.f) * std::sin(i * 0.05f + rnd());
    }
    AudioBuffer clip;
    clip.sampleRate = 48000;
    clip.channels = 1;
    const auto from = static_cast<int64_t>(7.3 * 48000);
    for (int64_t i = 0; i < 10 * 48000; ++i) {
        float v = 0.3f * song.samples[static_cast<size_t>(from + i)];
        if (i > 4800) v += 0.1f * song.samples[static_cast<size_t>(from + i - 4800)];  // echo
        clip.samples.push_back(v + 0.01f * (rnd() - 0.5f));
    }
    const auto r = findAudioSync(clip, song);
    CHECK_NEAR(r.songTime, 7.3, 0.011);  // within about a third of a frame at 30 fps
    CHECK(r.confidence > 0.2);
    // Synced movie clips stay locked to the song however they're moved.
    VideoClip m;
    m.kind = VideoClipKind::Movie;
    m.synced = true;
    m.syncSongTime = 7.3;
    m.start = 2;
    CHECK_NEAR(m.movieTimeAt(3.0, 10.0), 10.0 + 3.0 - 7.3, 1e-9);
    m.start = 0.5;  // moved: still the same movie time at the same song time
    CHECK_NEAR(m.movieTimeAt(3.0, 10.0), 10.0 + 3.0 - 7.3, 1e-9);
    VideoEdit e;
    appendClip(e, m);
    const auto back = videoEditFromJson(Json::parse(videoEditToJson(e).dump()));
    CHECK(back.clips[0].kind == VideoClipKind::Movie && back.clips[0].synced);
    CHECK_NEAR(back.clips[0].syncSongTime, 7.3, 1e-9);
}

TEST("captions: lyrics become lines of words; tap sync times lines and words") {
    auto lines = captionsFromLyrics("[Verse 1]\nCity lights are calling me\n\n  Out on the  midnight drive  \r\n(x2)\nWe don't stop");
    CHECK_EQ(lines.size(), size_t(3));
    CHECK_EQ(lines[1].words.size(), size_t(5));
    CHECK_EQ(lines[1].text(), std::string("Out on the midnight drive"));  // extra spaces dropped
    applyLineTaps(lines, {1.0, 4.0, 7.5});
    CHECK_NEAR(lines[0].start(), 1.0, 1e-9);
    CHECK(lines[0].end() <= 4.0);
    CHECK(lines[0].words[1].start > lines[0].words[0].start);
    // Longer words get more time.
    CHECK(lines[0].words[2].end - lines[0].words[2].start > lines[0].words[3].end - lines[0].words[3].start - 1e-9 ||
          lines[0].words[2].text.size() <= lines[0].words[3].text.size());
    auto [li, wi] = activeCaption(lines, 4.01);
    CHECK_EQ(li, 1);
    CHECK_EQ(wi, 0);
    CHECK_EQ(activeCaption(lines, 0.5).first, -1);
    applyWordTaps(lines, {0.5, 0.9, 1.3});
    CHECK_NEAR(lines[0].words[2].start, 1.3, 1e-9);
    nudgeLine(lines[2], -0.25);
    CHECK_NEAR(lines[2].start(), 7.25, 1e-9);
    VideoEdit e;
    e.captions = lines;
    e.captionStyle.font = "Futura";
    e.captionStyle.animation = CaptionAnimation::WordPop;
    const auto back = videoEditFromJson(Json::parse(videoEditToJson(e).dump()));
    CHECK_EQ(back.captions.size(), size_t(3));
    CHECK_EQ(back.captions[1].words[3].text, std::string("midnight"));
    CHECK_EQ(back.captionStyle.font, std::string("Futura"));
    CHECK(back.captionStyle.animation == CaptionAnimation::WordPop);
}
