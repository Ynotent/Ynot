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
