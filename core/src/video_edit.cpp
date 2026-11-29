#include "ynot/video_edit.hpp"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <thread>

#include "ynot/model.hpp"

namespace ynot {
namespace {

constexpr double kMinClip = 1.0 / 30.0;

Rgb wheelColour(const ColorWheel& w) {
    // Hue as an RGB push that keeps luma: e.g. 30 deg = orange, 210 deg = teal.
    const float h = w.hue * 3.14159265f / 180.f;
    Rgb c{std::cos(h), std::cos(h - 2.0943951f), std::cos(h + 2.0943951f)};
    return {c.r * w.amount * 0.25f, c.g * w.amount * 0.25f, c.b * w.amount * 0.25f};
}

float evalCurve(const std::vector<std::pair<float, float>>& pts, float x) {
    if (pts.empty()) return x;
    auto p = pts;
    std::sort(p.begin(), p.end());
    if (p.front().first > 0) p.insert(p.begin(), {0.f, 0.f});
    if (p.back().first < 1) p.push_back({1.f, 1.f});
    for (size_t i = 1; i < p.size(); ++i)
        if (x <= p[i].first) {
            // Smooth (cosine) interpolation between points.
            const float span = std::max(1e-6f, p[i].first - p[i - 1].first);
            const float t = (x - p[i - 1].first) / span;
            const float s = (1 - std::cos(t * 3.14159265f)) * 0.5f;
            return p[i - 1].second + (p[i].second - p[i - 1].second) * s;
        }
    return p.back().second;
}

Json colorToJson(const ColorCorrection& c) {
    Json j = Json::object();
    if (!c.enabled) j["enabled"] = false;
    auto put = [&](const char* k, float v, float def) {
        if (v != def) j[k] = static_cast<double>(v);
    };
    put("exposure", c.exposure, 0);
    put("contrast", c.contrast, 0);
    put("saturation", c.saturation, 1);
    put("temperature", c.temperature, 0);
    put("tint", c.tint, 0);
    put("highlights", c.highlights, 0);
    put("shadows", c.shadows, 0);
    auto wheel = [&](const char* k, const ColorWheel& w) {
        if (w.amount == 0 && w.brightness == 0) return;
        Json o = Json::object();
        o["hue"] = static_cast<double>(w.hue);
        o["amount"] = static_cast<double>(w.amount);
        o["brightness"] = static_cast<double>(w.brightness);
        j[k] = o;
    };
    wheel("master", c.master);
    wheel("shadowsWheel", c.shadowsWheel);
    wheel("midtonesWheel", c.midtonesWheel);
    wheel("highlightsWheel", c.highlightsWheel);
    if (!c.curve.empty()) {
        Json a = Json::array();
        for (auto [x, y] : c.curve) {
            Json pt = Json::array();
            pt.push(static_cast<double>(x));
            pt.push(static_cast<double>(y));
            a.push(pt);
        }
        j["curve"] = a;
    }
    return j;
}

ColorCorrection colorFromJson(const Json& j) {
    ColorCorrection c;
    if (!j.isObject()) return c;
    c.enabled = j.getBool("enabled", true);
    auto f = [&](const char* k, float def) { return static_cast<float>(j.getNumber(k, def)); };
    c.exposure = std::clamp(f("exposure", 0), -3.f, 3.f);
    c.contrast = std::clamp(f("contrast", 0), -1.f, 1.f);
    c.saturation = std::clamp(f("saturation", 1), 0.f, 2.f);
    c.temperature = std::clamp(f("temperature", 0), -1.f, 1.f);
    c.tint = std::clamp(f("tint", 0), -1.f, 1.f);
    c.highlights = std::clamp(f("highlights", 0), -1.f, 1.f);
    c.shadows = std::clamp(f("shadows", 0), -1.f, 1.f);
    auto wheel = [&](const char* k, ColorWheel& w) {
        if (auto* o = j.find(k); o && o->isObject()) {
            w.hue = static_cast<float>(o->getNumber("hue", 0));
            w.amount = std::clamp(static_cast<float>(o->getNumber("amount", 0)), 0.f, 1.f);
            w.brightness = std::clamp(static_cast<float>(o->getNumber("brightness", 0)), -1.f, 1.f);
        }
    };
    wheel("master", c.master);
    wheel("shadowsWheel", c.shadowsWheel);
    wheel("midtonesWheel", c.midtonesWheel);
    wheel("highlightsWheel", c.highlightsWheel);
    if (auto* a = j.find("curve"); a && a->isArray())
        for (const auto& pt : a->asArray())
            if (pt.isArray() && pt.size() == 2)
                c.curve.emplace_back(std::clamp(static_cast<float>(pt.asArray()[0].asNumber()), 0.f, 1.f),
                                     std::clamp(static_cast<float>(pt.asArray()[1].asNumber()), 0.f, 1.f));
    return c;
}

VideoClipKind kindFromId(const std::string& s) {
    if (s == "visualizer") return VideoClipKind::Visualizer;
    if (s == "title") return VideoClipKind::Title;
    if (s == "gradient") return VideoClipKind::Gradient;
    if (s == "movie") return VideoClipKind::Movie;
    return VideoClipKind::Photo;
}

}  // namespace

const char* videoClipKindId(VideoClipKind k) {
    switch (k) {
        case VideoClipKind::Photo: return "photo";
        case VideoClipKind::Visualizer: return "visualizer";
        case VideoClipKind::Title: return "title";
        case VideoClipKind::Gradient: return "gradient";
        case VideoClipKind::Movie: return "movie";
    }
    return "photo";
}

bool ColorCorrection::isNeutral() const {
    auto zero = [](const ColorWheel& w) { return w.amount == 0 && w.brightness == 0; };
    return !enabled || (exposure == 0 && contrast == 0 && saturation == 1 && temperature == 0 && tint == 0 &&
                        highlights == 0 && shadows == 0 && zero(master) && zero(shadowsWheel) &&
                        zero(midtonesWheel) && zero(highlightsWheel) && curve.empty());
}

Rgb applyCorrection(const ColorCorrection& c, Rgb in) {
    ColorCorrector cc(c);
    return cc.apply(in);
}

ColorCorrector::ColorCorrector(const ColorCorrection& c) : c_(c), neutral_(c.isNeutral()) {
    for (int i = 0; i < 1024; ++i) curve_[i] = evalCurve(c.curve, static_cast<float>(i) / 1023.f);
}

Rgb ColorCorrector::apply(Rgb in) const {
    if (neutral_) return in;
    float rgb[3] = {in.r, in.g, in.b};
    // Exposure (in linear-ish light), then white balance.
    const float gain = std::pow(2.f, c_.exposure);
    const float wb[3] = {1.f + 0.15f * c_.temperature + 0.05f * c_.tint, 1.f - 0.08f * c_.tint,
                         1.f - 0.17f * c_.temperature + 0.05f * c_.tint};
    for (int k = 0; k < 3; ++k) {
        const float lin = rgb[k] * rgb[k] * gain * wb[k];
        rgb[k] = std::sqrt(std::max(0.f, lin));
    }
    // Zones by luma: shadows / midtones / highlights weights (smooth, sum to 1).
    float luma = 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
    const float l = std::clamp(luma, 0.f, 1.f);
    const float ws = (1 - l) * (1 - l), wh = l * l, wm = std::max(0.f, 1.f - ws - wh);
    // Highlights / shadows recovery.
    const float tone = c_.highlights * wh * 0.35f + c_.shadows * ws * 0.35f;
    // Colour wheels: hue pushes plus per-zone brightness.
    const Rgb m = wheelColour(c_.master), s = wheelColour(c_.shadowsWheel), md = wheelColour(c_.midtonesWheel),
              h = wheelColour(c_.highlightsWheel);
    const float push[3] = {m.r + s.r * ws + md.r * wm + h.r * wh, m.g + s.g * ws + md.g * wm + h.g * wh,
                           m.b + s.b * ws + md.b * wm + h.b * wh};
    const float bright = c_.master.brightness * 0.3f + c_.shadowsWheel.brightness * ws * 0.3f +
                         c_.midtonesWheel.brightness * wm * 0.3f + c_.highlightsWheel.brightness * wh * 0.3f;
    for (int k = 0; k < 3; ++k) rgb[k] += push[k] + bright + tone;
    // Contrast around mid grey.
    const float con = 1.f + c_.contrast;
    for (float& v : rgb) v = 0.5f + (v - 0.5f) * con;
    // Saturation.
    luma = 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
    for (float& v : rgb) v = luma + (v - luma) * c_.saturation;
    // Luma curve: scale colour by the curve's change in brightness.
    if (!c_.curve.empty()) {
        const float l0 = std::clamp(0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2], 0.f, 1.f);
        const float l1 = curve_[static_cast<int>(l0 * 1023.f)];
        for (float& v : rgb) v += l1 - l0;
    }
    return {std::clamp(rgb[0], 0.f, 1.f), std::clamp(rgb[1], 0.f, 1.f), std::clamp(rgb[2], 0.f, 1.f)};
}

void ColorCorrector::applyToFrame(uint8_t* pixels, int width, int height, int stride, int threads) const {
    if (neutral_) return;
    if (threads <= 0) threads = std::max(1, static_cast<int>(std::thread::hardware_concurrency()));
    // A 32^3 lookup cube makes whole frames fast (trilinear).
    constexpr int N = 33;
    std::vector<Rgb> cube(N * N * N);
    for (int b = 0; b < N; ++b)
        for (int g = 0; g < N; ++g)
            for (int r = 0; r < N; ++r)
                cube[static_cast<size_t>((b * N + g) * N + r)] =
                    apply({r / float(N - 1), g / float(N - 1), b / float(N - 1)});
    auto rowFn = [&](int y) {
        auto* row = reinterpret_cast<uint32_t*>(pixels + static_cast<size_t>(y) * static_cast<size_t>(stride));
        for (int x = 0; x < width; ++x) {
            const uint32_t p = row[x];
            const float fr = ((p >> 16) & 255) / 255.f * (N - 1), fg = ((p >> 8) & 255) / 255.f * (N - 1),
                        fb = (p & 255) / 255.f * (N - 1);
            const int r0 = std::min(N - 2, static_cast<int>(fr)), g0 = std::min(N - 2, static_cast<int>(fg)),
                      b0 = std::min(N - 2, static_cast<int>(fb));
            const float dr = fr - r0, dg = fg - g0, db = fb - b0;
            auto at = [&](int r, int g, int b) -> const Rgb& { return cube[static_cast<size_t>((b * N + g) * N + r)]; };
            float o[3];
            for (int k = 0; k < 3; ++k) {
                auto ch = [&](const Rgb& c) { return k == 0 ? c.r : k == 1 ? c.g : c.b; };
                const float c00 = ch(at(r0, g0, b0)) * (1 - dr) + ch(at(r0 + 1, g0, b0)) * dr;
                const float c10 = ch(at(r0, g0 + 1, b0)) * (1 - dr) + ch(at(r0 + 1, g0 + 1, b0)) * dr;
                const float c01 = ch(at(r0, g0, b0 + 1)) * (1 - dr) + ch(at(r0 + 1, g0, b0 + 1)) * dr;
                const float c11 = ch(at(r0, g0 + 1, b0 + 1)) * (1 - dr) + ch(at(r0 + 1, g0 + 1, b0 + 1)) * dr;
                o[k] = (c00 * (1 - dg) + c10 * dg) * (1 - db) + (c01 * (1 - dg) + c11 * dg) * db;
            }
            row[x] = (p & 0xFF000000u) | (static_cast<uint32_t>(o[0] * 255.f + 0.5f) << 16) |
                     (static_cast<uint32_t>(o[1] * 255.f + 0.5f) << 8) | static_cast<uint32_t>(o[2] * 255.f + 0.5f);
        }
    };
    const int n = std::min(threads, std::max(1, height / 16));
    std::vector<std::thread> pool;
    for (int k = 0; k < n; ++k)
        pool.emplace_back([&, k] {
            for (int y = height * k / n; y < height * (k + 1) / n; ++y) rowFn(y);
        });
    for (auto& t : pool) t.join();
}

// ------------------------------------------------------------------ edit

std::vector<const VideoClip*> VideoEdit::storyline() const {
    std::vector<const VideoClip*> v;
    for (const auto& c : clips)
        if (c.lane == 0) v.push_back(&c);
    std::stable_sort(v.begin(), v.end(), [](auto* a, auto* b) { return a->start < b->start; });
    return v;
}

double VideoEdit::storylineEnd() const {
    double e = 0;
    for (const auto& c : clips)
        if (c.lane == 0) e = std::max(e, c.start + c.duration);
    return e;
}

const VideoClip* VideoEdit::storylineClipAt(double t) const {
    for (const auto* c : storyline())
        if (t >= c->start && t < c->start + c->duration) return c;
    return nullptr;
}

VideoClip* VideoEdit::find(const std::string& id) {
    for (auto& c : clips)
        if (c.id == id) return &c;
    return nullptr;
}

void closeUpStoryline(VideoEdit& e) {
    std::vector<VideoClip*> v;
    for (auto& c : e.clips)
        if (c.lane == 0) v.push_back(&c);
    std::stable_sort(v.begin(), v.end(), [](auto* a, auto* b) { return a->start < b->start; });
    double t = 0;
    for (auto* c : v) {
        c->start = t;
        t += c->duration;
    }
}

std::optional<std::string> bladeAt(VideoEdit& e, double t) {
    const VideoClip* hit = e.storylineClipAt(t);
    if (!hit) return std::nullopt;
    VideoClip* c = e.find(hit->id);
    const double left = t - c->start;
    if (left < kMinClip || c->duration - left < kMinClip) return std::nullopt;
    VideoClip right = *c;
    right.id = newId();
    right.start = t;
    right.duration = c->duration - left;
    right.transition = "cut";
    // The camera move continues across the cut: split it at the same point.
    const float f = static_cast<float>(left / c->duration);
    auto mix = [f](float a, float b) { return a + (b - a) * f; };
    right.move.startZoom = mix(c->move.startZoom, c->move.endZoom);
    right.move.startX = mix(c->move.startX, c->move.endX);
    right.move.startY = mix(c->move.startY, c->move.endY);
    c->move.endZoom = right.move.startZoom;
    c->move.endX = right.move.startX;
    c->move.endY = right.move.startY;
    c->duration = left;
    const std::string id = right.id;
    e.clips.push_back(std::move(right));
    return id;
}

bool rippleDelete(VideoEdit& e, const std::string& clipId) {
    const auto n = e.clips.size();
    e.clips.erase(std::remove_if(e.clips.begin(), e.clips.end(), [&](const VideoClip& c) { return c.id == clipId; }),
                  e.clips.end());
    if (e.clips.size() == n) return false;
    closeUpStoryline(e);
    return true;
}

bool setClipDuration(VideoEdit& e, const std::string& clipId, double seconds) {
    VideoClip* c = e.find(clipId);
    if (!c) return false;
    c->duration = std::clamp(seconds, kMinClip, kMaxVideoSeconds);
    if (c->lane == 0) closeUpStoryline(e);
    return true;
}

bool moveStorylineClip(VideoEdit& e, const std::string& clipId, int newIndex) {
    auto story = e.storyline();
    std::vector<std::string> order;
    for (auto* c : story) order.push_back(c->id);
    auto it = std::find(order.begin(), order.end(), clipId);
    if (it == order.end()) return false;
    order.erase(it);
    newIndex = std::clamp(newIndex, 0, static_cast<int>(order.size()));
    order.insert(order.begin() + newIndex, clipId);
    double t = 0;
    for (const auto& id : order) {
        VideoClip* c = e.find(id);
        c->start = t;
        t += c->duration;
    }
    return true;
}

std::string appendClip(VideoEdit& e, VideoClip c) {
    if (c.id.empty()) c.id = newId();
    c.lane = 0;
    c.start = e.storylineEnd();
    const std::string id = c.id;
    e.clips.push_back(std::move(c));
    return id;
}

std::string insertClip(VideoEdit& e, VideoClip c, double atTime) {
    if (c.id.empty()) c.id = newId();
    c.lane = 0;
    // Split whatever is under the playhead, then make room.
    double at = std::clamp(atTime, 0.0, e.storylineEnd());
    if (auto* hit = e.storylineClipAt(at); hit && at > hit->start) {
        if (!bladeAt(e, at)) at = hit->start;  // too close to an edge: insert before it
    }
    for (auto& x : e.clips)
        if (x.lane == 0 && x.start >= at - 1e-9) x.start += c.duration;
    c.start = at;
    const std::string id = c.id;
    e.clips.push_back(std::move(c));
    closeUpStoryline(e);
    return id;
}

std::string connectClip(VideoEdit& e, VideoClip c, double atTime) {
    if (c.id.empty()) c.id = newId();
    if (c.lane < 1) c.lane = 1;
    c.start = std::max(0.0, atTime);
    const std::string id = c.id;
    e.clips.push_back(std::move(c));
    return id;
}

VideoEdit autoEdit(const std::vector<std::string>& photos, const VisualAnalysis& a, double barSeconds,
                   const VideoLook& look, VideoEdit base) {
    VideoEdit e = std::move(base);
    e.lookId = look.id;
    e.clips.clear();
    const double total = std::min(e.duration, kMaxVideoSeconds);
    // Shot length: the chosen cut sync, else the look's pace. Beat length from the bar.
    const double beatSec = barSeconds / 4.0;
    const double shot = e.beatsPerCut > 0 ? std::max(0.2, beatSec * e.beatsPerCut)
                                          : std::max(0.5, barSeconds * std::max(1, look.barsPerCut));
    const double snap = e.beatsPerCut > 0 && e.beatsPerCut <= 2 ? beatSec * 0.45 : 0.15;  // how far a cut may move to hit a beat
    // Cuts land on detected beats near each bar line when there are any (feels tighter).
    std::vector<double> cuts{0.0};
    for (double t = shot; t < total - 0.25; t += shot) {
        double best = t;
        double bestD = snap;
        for (int f : a.beatFrames) {
            const double bt = f / (a.fps > 0 ? a.fps : 30);
            if (std::abs(bt - t) < bestD) {
                bestD = std::abs(bt - t);
                best = bt;
            }
        }
        if (best > cuts.back() + 0.15) cuts.push_back(best);
    }
    cuts.push_back(total);
    const char* transitions[] = {"cut", "cut", "flash", "cut", "zoom", "cut", "cross"};
    for (size_t i = 0; i + 1 < cuts.size(); ++i) {
        VideoClip c;
        c.id = newId();
        if (!photos.empty()) {
            c.kind = VideoClipKind::Photo;
            c.media = photos[i % photos.size()];
        } else {
            c.kind = i % 2 == 0 ? VideoClipKind::Visualizer : VideoClipKind::Gradient;
            c.style = static_cast<int>(i / 2 % 3);
        }
        c.duration = cuts[i + 1] - cuts[i];
        // Alternate push-in, pull-out and pans so consecutive shots feel different.
        const int m = static_cast<int>(i % 4);
        c.move.startZoom = m == 1 ? 1.22f : 1.05f;
        c.move.endZoom = m == 1 ? 1.06f : 1.05f + look.push * 2.f;
        c.move.startX = m == 2 ? -0.04f : m == 3 ? 0.04f : 0.f;
        c.move.endX = -c.move.startX;
        if (i > 0) {
            c.transition = look.beatFlash > 0.2f ? (i % 2 ? "flash" : "zoom") : transitions[i % 7];
            c.transitionSec = c.transition == std::string("cross") ? 0.5 : 0.2;
        }
        appendClip(e, c);
    }
    if (!e.title.empty() || !e.artist.empty()) {
        VideoClip t;
        t.kind = VideoClipKind::Title;
        t.text = e.title;
        t.subtext = e.artist;
        t.duration = std::min(4.0, total);
        t.transition = "cross";
        t.transitionSec = 0.6;
        connectClip(e, t, 0.3);
    }
    return e;
}

Json videoEditToJson(const VideoEdit& e) {
    Json j = Json::object();
    j["format"] = "ynot-video";
    j["version"] = 1;
    j["look"] = e.lookId;
    j["width"] = e.width;
    j["height"] = e.height;
    j["fps"] = e.fps;
    j["songStart"] = e.songStart;
    j["duration"] = e.duration;
    j["title"] = e.title;
    j["artist"] = e.artist;
    j["visualizerOverlay"] = e.visualizerOverlay;
    j["beatsPerCut"] = e.beatsPerCut;
    Json clips = Json::array();
    for (const auto& c : e.clips) {
        Json o = Json::object();
        o["id"] = c.id;
        o["kind"] = videoClipKindId(c.kind);
        if (!c.media.empty()) o["media"] = c.media;
        if (!c.text.empty()) o["text"] = c.text;
        if (!c.subtext.empty()) o["subtext"] = c.subtext;
        o["style"] = c.style;
        o["lane"] = c.lane;
        o["start"] = c.start;
        o["duration"] = c.duration;
        Json mv = Json::object();
        mv["startZoom"] = static_cast<double>(c.move.startZoom);
        mv["endZoom"] = static_cast<double>(c.move.endZoom);
        mv["startX"] = static_cast<double>(c.move.startX);
        mv["startY"] = static_cast<double>(c.move.startY);
        mv["endX"] = static_cast<double>(c.move.endX);
        mv["endY"] = static_cast<double>(c.move.endY);
        o["move"] = mv;
        o["color"] = colorToJson(c.color);
        o["transition"] = c.transition;
        o["transitionSec"] = c.transitionSec;
        if (c.opacity != 1) o["opacity"] = static_cast<double>(c.opacity);
        if (c.kind == VideoClipKind::Movie) {
            o["sourceIn"] = c.sourceIn;
            o["synced"] = c.synced;
            o["syncSongTime"] = c.syncSongTime;
        }
        clips.push(o);
    }
    j["clips"] = clips;
    Json caps = Json::array();
    for (const auto& l : e.captions) {
        Json words = Json::array();
        for (const auto& w : l.words) {
            Json wj = Json::array();
            wj.push(w.text);
            wj.push(w.start);
            wj.push(w.end);
            words.push(wj);
        }
        caps.push(words);
    }
    j["captions"] = caps;
    Json st = Json::object();
    const auto& cs = e.captionStyle;
    st["font"] = cs.font;
    st["bold"] = cs.bold;
    st["animation"] = static_cast<int>(cs.animation);
    st["size"] = static_cast<double>(cs.size);
    st["color"] = static_cast<double>(cs.color);
    st["highlight"] = static_cast<double>(cs.highlight);
    st["position"] = cs.position;
    st["uppercase"] = cs.uppercase;
    st["box"] = cs.box;
    st["outline"] = cs.outline;
    j["captionStyle"] = st;
    j["showCaptions"] = e.showCaptions;
    if (e.visualSync != 0) j["visualSync"] = static_cast<int64_t>(e.visualSync);
    if (e.visualColours[0] || e.visualColours[1] || e.visualColours[2]) {
        Json cols = Json::array();
        for (auto c : e.visualColours) cols.push(static_cast<int64_t>(c));
        j["visualColours"] = cols;
    }
    return j;
}

VideoEdit videoEditFromJson(const Json& j) {
    VideoEdit e;
    if (!j.isObject()) return e;
    e.lookId = j.getString("look", "cinematic");
    if (!findVideoLook(e.lookId)) e.lookId = "cinematic";
    auto even = [](int64_t v, int def) { return v >= 64 && v <= 8192 ? static_cast<int>(v / 2 * 2) : def; };
    e.width = even(j.getInt("width", 1080), 1080);
    e.height = even(j.getInt("height", 1920), 1920);
    e.fps = static_cast<int>(std::clamp<int64_t>(j.getInt("fps", 30), 12, 60));
    e.songStart = std::max(0.0, j.getNumber("songStart", 0));
    e.duration = std::clamp(j.getNumber("duration", 30), 1.0, kMaxVideoSeconds);
    e.title = j.getString("title", "");
    e.artist = j.getString("artist", "");
    e.visualizerOverlay = j.getBool("visualizerOverlay", true);
    e.beatsPerCut = static_cast<int>(std::clamp<int64_t>(j.getInt("beatsPerCut", 0), 0, 32));
    if (auto* a = j.find("clips"); a && a->isArray())
        for (const auto& o : a->asArray()) {
            if (!o.isObject()) continue;
            VideoClip c;
            c.id = o.getString("id", newId());
            c.kind = kindFromId(o.getString("kind", "photo"));
            c.media = o.getString("media", "");
            // Media are plain file names inside the song's video/ folder: nothing else is read.
            if (c.media.find('/') != std::string::npos || c.media.find('\\') != std::string::npos ||
                c.media.find("..") != std::string::npos)
                c.media.clear();
            c.text = o.getString("text", "");
            c.subtext = o.getString("subtext", "");
            c.style = static_cast<int>(o.getInt("style", 0));
            c.lane = static_cast<int>(std::clamp<int64_t>(o.getInt("lane", 0), 0, 8));
            c.start = std::max(0.0, o.getNumber("start", 0));
            c.duration = std::clamp(o.getNumber("duration", 2), kMinClip, kMaxVideoSeconds);
            if (auto* mv = o.find("move"); mv && mv->isObject()) {
                c.move.startZoom = static_cast<float>(std::clamp(mv->getNumber("startZoom", 1.05), 1.0, 4.0));
                c.move.endZoom = static_cast<float>(std::clamp(mv->getNumber("endZoom", 1.15), 1.0, 4.0));
                c.move.startX = static_cast<float>(mv->getNumber("startX", 0));
                c.move.startY = static_cast<float>(mv->getNumber("startY", 0));
                c.move.endX = static_cast<float>(mv->getNumber("endX", 0));
                c.move.endY = static_cast<float>(mv->getNumber("endY", 0));
            }
            if (auto* col = o.find("color")) c.color = colorFromJson(*col);
            c.transition = o.getString("transition", "cut");
            c.transitionSec = std::clamp(o.getNumber("transitionSec", 0.3), 0.0, 3.0);
            c.opacity = static_cast<float>(std::clamp(o.getNumber("opacity", 1.0), 0.0, 1.0));
            c.sourceIn = std::max(0.0, o.getNumber("sourceIn", 0));
            c.synced = o.getBool("synced", false);
            c.syncSongTime = o.getNumber("syncSongTime", 0);
            e.clips.push_back(std::move(c));
        }
    if (auto* caps = j.find("captions"); caps && caps->isArray())
        for (const auto& lj : caps->asArray()) {
            if (!lj.isArray()) continue;
            CaptionLine l;
            for (const auto& wj : lj.asArray())
                if (wj.isArray() && wj.size() == 3 && wj.asArray()[0].isString())
                    l.words.push_back({wj.asArray()[0].asString(), std::max(0.0, wj.asArray()[1].asNumber()),
                                       std::max(0.0, wj.asArray()[2].asNumber())});
            if (!l.words.empty()) e.captions.push_back(std::move(l));
        }
    if (auto* st = j.find("captionStyle"); st && st->isObject()) {
        auto& cs = e.captionStyle;
        cs.font = st->getString("font", cs.font);
        cs.bold = st->getBool("bold", true);
        cs.animation = static_cast<CaptionAnimation>(std::clamp<int64_t>(st->getInt("animation", 0), 0, 4));
        cs.size = static_cast<float>(std::clamp(st->getNumber("size", 0.065), 0.02, 0.2));
        cs.color = static_cast<uint32_t>(st->getNumber("color", 4294967295.0));
        cs.highlight = static_cast<uint32_t>(st->getNumber("highlight", 4292006463.0));
        cs.position = static_cast<int>(std::clamp<int64_t>(st->getInt("position", 0), 0, 2));
        cs.uppercase = st->getBool("uppercase", false);
        cs.box = st->getBool("box", false);
        cs.outline = st->getBool("outline", true);
    }
    e.showCaptions = j.getBool("showCaptions", true);
    e.visualSync = static_cast<int>(j.getInt("visualSync", 0));
    if (const Json* cols = j.find("visualColours"); cols && cols->isArray())
        for (size_t i = 0; i < 3 && i < cols->size(); ++i) e.visualColours[i] = static_cast<uint32_t>(cols->asArray()[i].asInt());
    closeUpStoryline(e);
    return e;
}

namespace {
// Loudness envelope at 200 Hz: log RMS per 5 ms, then high-passed (onset-like) so steady
// levels don't dominate and the shape of the performance does.
std::vector<float> syncEnvelope(const AudioBuffer& a) {
    const int ch = std::max(1, a.channels);
    const auto hop = static_cast<int64_t>(a.sampleRate / 200.0);
    const int64_t n = a.frames() / std::max<int64_t>(1, hop);
    std::vector<float> env(static_cast<size_t>(std::max<int64_t>(0, n)));
    for (int64_t i = 0; i < n; ++i) {
        double sum = 0;
        for (int64_t k = i * hop; k < (i + 1) * hop; ++k)
            for (int c = 0; c < ch; ++c) {
                const double v = a.samples[static_cast<size_t>(k * ch + c)];
                sum += v * v;
            }
        env[static_cast<size_t>(i)] = static_cast<float>(std::log10(sum / static_cast<double>(hop * ch) + 1e-9));
    }
    std::vector<float> out(env.size(), 0.f);
    for (size_t i = 1; i < env.size(); ++i) out[i] = std::max(0.f, env[i] - env[i - 1]);  // rises only
    // Normalise.
    double mean = 0;
    for (float v : out) mean += v;
    mean /= std::max<size_t>(1, out.size());
    double var = 0;
    for (float v : out) var += (v - mean) * (v - mean);
    const auto sd = static_cast<float>(std::sqrt(var / std::max<size_t>(1, out.size())) + 1e-9);
    for (float& v : out) v = (v - static_cast<float>(mean)) / sd;
    return out;
}
}  // namespace

AudioSyncResult findAudioSync(const AudioBuffer& clip, const AudioBuffer& song, double maxSeconds) {
    AudioSyncResult r;
    const auto a = syncEnvelope(clip), b = syncEnvelope(song);
    if (a.size() < 200 || b.size() < 50) return r;  // need at least a second of clip
    // Compare the first (up to) 30 s of the clip against every offset in the song.
    const size_t len = std::min<size_t>(a.size(), 200 * 30);
    const auto maxLag = static_cast<int64_t>(std::min(maxSeconds * 200.0, static_cast<double>(b.size())));
    // Offsets: clip starts at song lag L (L can be negative: the clip starts before the song).
    double best = -1e18, second = -1e18;
    int64_t bestLag = 0;
    std::vector<double> scores;
    for (int64_t lag = -static_cast<int64_t>(len) / 2; lag < maxLag; ++lag) {
        double s = 0;
        size_t used = 0;
        for (size_t i = 0; i < len; ++i) {
            const int64_t j = lag + static_cast<int64_t>(i);
            if (j < 0 || j >= static_cast<int64_t>(b.size())) continue;
            s += static_cast<double>(a[i]) * b[static_cast<size_t>(j)];
            ++used;
        }
        if (used < len / 2) continue;
        s /= static_cast<double>(used);
        if (s > best) {
            if (std::llabs(lag - bestLag) > 20) second = best;  // a different alignment (>100 ms away)
            best = s;
            bestLag = lag;
        } else if (s > second && std::llabs(lag - bestLag) > 20) {
            second = s;
        }
    }
    r.songTime = static_cast<double>(bestLag) / 200.0;
    r.confidence = best <= 0 ? 0 : std::clamp((best - std::max(0.0, second)) / best, 0.0, 1.0);
    return r;
}

// ------------------------------------------------------------------ captions

std::string CaptionLine::text() const {
    std::string s;
    for (const auto& w : words) s += (s.empty() ? "" : " ") + w.text;
    return s;
}

const char* captionAnimationName(CaptionAnimation a) {
    switch (a) {
        case CaptionAnimation::Karaoke: return "Karaoke (words light up as they're sung)";
        case CaptionAnimation::WordPop: return "Word pop (one word at a time, big)";
        case CaptionAnimation::LineFade: return "Line fade";
        case CaptionAnimation::Typewriter: return "Typewriter";
        case CaptionAnimation::Bounce: return "Bounce (the sung word jumps)";
    }
    return "";
}

std::vector<CaptionLine> captionsFromLyrics(const std::string& lyrics) {
    std::vector<CaptionLine> out;
    size_t pos = 0;
    while (pos <= lyrics.size()) {
        const size_t nl = lyrics.find('\n', pos);
        std::string line = lyrics.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        pos = nl == std::string::npos ? lyrics.size() + 1 : nl + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        size_t a = 0;
        while (a < line.size() && (line[a] == ' ' || line[a] == '\t')) ++a;
        line = line.substr(a);
        if (line.empty()) continue;
        if ((line.front() == '[' && line.back() == ']') || (line.front() == '(' && line.back() == ')' && line.size() < 24))
            continue;  // [Chorus], (x2)...
        CaptionLine cl;
        size_t i = 0;
        while (i < line.size()) {
            while (i < line.size() && line[i] == ' ') ++i;
            size_t j = i;
            while (j < line.size() && line[j] != ' ') ++j;
            if (j > i) cl.words.push_back({line.substr(i, j - i), 0, 0});
            i = j;
        }
        if (!cl.words.empty()) out.push_back(std::move(cl));
    }
    return out;
}

void spreadWords(CaptionLine& line, double start, double end) {
    if (line.words.empty()) return;
    end = std::max(end, start + 0.05 * static_cast<double>(line.words.size()));
    double total = 0;
    std::vector<double> w;
    for (const auto& word : line.words) {
        // Weight ~ syllables: letters, with a floor so short words still get time.
        double letters = 0;
        for (unsigned char ch : word.text) letters += std::isalpha(ch) ? 1 : 0;
        w.push_back(std::max(2.0, letters) + 1.0);
        total += w.back();
    }
    double t = start;
    for (size_t i = 0; i < line.words.size(); ++i) {
        const double d = (end - start) * w[i] / total;
        line.words[i].start = t;
        line.words[i].end = t + d;
        t += d;
    }
}

void applyLineTaps(std::vector<CaptionLine>& lines, const std::vector<double>& taps, double maxLineSeconds) {
    std::vector<double> sorted = taps;
    std::sort(sorted.begin(), sorted.end());
    for (size_t i = 0; i < lines.size() && i < sorted.size(); ++i) {
        double end = i + 1 < sorted.size() ? sorted[i + 1] : sorted[i] + maxLineSeconds;
        end = std::min(end, sorted[i] + maxLineSeconds);
        // Leave a breath before the next line.
        spreadWords(lines[i], sorted[i], std::max(sorted[i] + 0.2, end - 0.08));
    }
}

void applyWordTaps(std::vector<CaptionLine>& lines, const std::vector<double>& taps) {
    std::vector<double> sorted = taps;
    std::sort(sorted.begin(), sorted.end());
    size_t k = 0;
    std::vector<CaptionWord*> words;
    for (auto& l : lines)
        for (auto& w : l.words) words.push_back(&w);
    for (; k < words.size() && k < sorted.size(); ++k) {
        words[k]->start = sorted[k];
        double next = k + 1 < sorted.size() ? sorted[k + 1] : sorted[k] + 0.6;
        words[k]->end = std::min(next, sorted[k] + 1.5);
    }
}

void spreadLinesOverBars(std::vector<CaptionLine>& lines, double start, double barSeconds, double end) {
    double t = start;
    for (auto& l : lines) {
        const double bars = l.words.size() > 7 ? 2.0 : 1.0;
        const double e = std::min(end, t + barSeconds * bars);
        if (t >= end) break;
        spreadWords(l, t, e - 0.08);
        t = e;
    }
}

void nudgeLine(CaptionLine& line, double dt) {
    if (!line.words.empty() && line.words.front().start + dt < 0) dt = -line.words.front().start;
    for (auto& w : line.words) {
        w.start += dt;
        w.end += dt;
    }
}

std::pair<int, int> activeCaption(const std::vector<CaptionLine>& lines, double t) {
    // Latest line first: when one line's linger overlaps the next line starting, the new line wins.
    for (size_t i = lines.size(); i-- > 0;) {
        const auto& l = lines[i];
        if (l.words.empty() || l.end() <= l.start()) continue;
        if (t >= l.start() - 0.15 && t < l.end() + 0.25) {  // shows just before it's sung, lingers a moment
            int w = -1;
            for (size_t j = 0; j < l.words.size(); ++j)
                if (t >= l.words[j].start) w = static_cast<int>(j);
            return {static_cast<int>(i), w};
        }
    }
    return {-1, -1};
}

}  // namespace ynot
