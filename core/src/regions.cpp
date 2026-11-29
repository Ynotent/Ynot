#include "ynot/regions.hpp"

#include <algorithm>
#include <cmath>
#include <map>

#include "ynot/project_format.hpp"
#include "ynot/recorder.hpp"

namespace ynot {
namespace {

AudioClip* findAudio(Project& p, const std::string& trackId, const std::string& clipId) {
    Track* t = p.findTrack(trackId);
    if (!t) return nullptr;
    for (auto& c : t->audioClips)
        if (c.id == clipId) return &c;
    return nullptr;
}

void fail(std::string* error, const std::string& msg) {
    if (error) *error = msg;
}

// The part of the media a clip plays, in the media's frames.
struct ClipAudio {
    const AudioBuffer* buf = nullptr;
    int64_t from = 0, frames = 0;
};

std::optional<ClipAudio> clipAudio(const Project& p, MediaProvider& media, const AudioClip& c) {
    const MediaRef* m = p.findMedia(c.mediaId);
    const AudioBuffer* b = m ? media.get(*m) : nullptr;
    if (!b || b->channels <= 0) return std::nullopt;
    ClipAudio a;
    a.buf = b;
    a.from = std::clamp<int64_t>(c.sourceOffsetFrames, 0, b->frames());
    a.frames = std::clamp<int64_t>(framesSpanning(p, c.startTick, c.lengthTick, b->sampleRate), 0,
                                   b->frames() - a.from);
    return a;
}

double fadeGain(const AudioClip& c, int64_t pos, int64_t len, double sr) {
    const auto fi = static_cast<int64_t>(std::llround(c.fadeInMs * 0.001 * sr));
    const auto fo = static_cast<int64_t>(std::llround(c.fadeOutMs * 0.001 * sr));
    double f = 1.0;
    if (fi > 0 && pos < fi) f = static_cast<double>(pos) / static_cast<double>(fi);
    if (fo > 0 && pos >= len - fo) f = std::min(f, static_cast<double>(len - pos) / static_cast<double>(fo));
    return std::clamp(f, 0.0, 1.0);
}

}  // namespace

bool isRegionMuted(const Track& t, const std::string& clipId) {
    return std::find(t.mutedClips.begin(), t.mutedClips.end(), clipId) != t.mutedClips.end();
}

bool setRegionMuted(Project& p, const std::string& trackId, const std::string& clipId, bool muted) {
    Track* t = p.findTrack(trackId);
    if (!t || !findClip(p, trackId, clipId)) return false;
    auto& v = t->mutedClips;
    const bool is = isRegionMuted(*t, clipId);
    if (muted && !is) v.push_back(clipId);
    if (!muted && is) v.erase(std::remove(v.begin(), v.end(), clipId), v.end());
    return true;
}

bool toggleRegionsMuted(Project& p, const std::vector<ClipRef>& clips) {
    bool allMuted = !clips.empty();
    for (const auto& r : clips) {
        const Track* t = p.findTrack(r.trackId);
        if (t && !isRegionMuted(*t, r.clipId)) allMuted = false;
    }
    bool any = false;
    for (const auto& r : clips) any |= setRegionMuted(p, r.trackId, r.clipId, !allMuted);
    return any;
}

bool setClipFades(Project& p, const std::string& trackId, const std::string& clipId, double fadeInMs,
                  double fadeOutMs) {
    AudioClip* c = findAudio(p, trackId, clipId);
    if (!c) return false;
    const TempoMap m(p);
    const double lenMs = (m.tickToSeconds(static_cast<double>(c->startTick + c->lengthTick)) -
                          m.tickToSeconds(static_cast<double>(c->startTick))) * 1000.0;
    c->fadeInMs = std::clamp(fadeInMs, 0.0, lenMs);
    c->fadeOutMs = std::clamp(fadeOutMs, 0.0, lenMs - c->fadeInMs);
    return true;
}

std::vector<ClipRef> joinClips(Project& p, const std::string& packageDir, MediaProvider& media,
                               const std::vector<ClipRef>& clips, std::string* error) {
    std::map<std::string, std::vector<std::string>> byTrack;
    for (const auto& r : clips) byTrack[r.trackId].push_back(r.clipId);
    std::vector<ClipRef> out;
    for (auto& [trackId, ids] : byTrack) {
        Track* t = p.findTrack(trackId);
        if (!t || ids.size() < 2) continue;
        auto chosen = [&](const std::string& id) { return std::find(ids.begin(), ids.end(), id) != ids.end(); };

        std::vector<const MidiClip*> midi;
        for (const auto& c : t->midiClips)
            if (chosen(c.id)) midi.push_back(&c);
        std::vector<const AudioClip*> audio;
        for (const auto& c : t->audioClips)
            if (chosen(c.id)) audio.push_back(&c);

        if (midi.size() >= 2) {
            int64_t start = INT64_MAX, end = 0;
            for (auto* c : midi) {
                start = std::min(start, c->startTick);
                end = std::max(end, c->startTick + c->lengthTick);
            }
            MidiClip j;
            j.id = newId();
            j.startTick = start;
            j.lengthTick = end - start;
            for (auto* c : midi) {
                const int64_t shift = c->startTick - start;
                for (auto n : c->notes) {
                    if (n.tick < 0 || n.tick >= c->lengthTick) continue;  // hidden by trims
                    n.lengthTick = std::min(n.lengthTick, c->lengthTick - n.tick);
                    n.tick += shift;
                    j.notes.push_back(n);
                }
                for (auto m : c->controls) {
                    if (m.tick < 0 || m.tick >= c->lengthTick) continue;
                    m.tick += shift;
                    j.controls.push_back(m);
                }
            }
            std::stable_sort(j.notes.begin(), j.notes.end(),
                             [](const MidiNote& a, const MidiNote& b) { return a.tick < b.tick; });
            std::stable_sort(j.controls.begin(), j.controls.end(),
                             [](const auto& a, const auto& b) { return a.tick < b.tick; });
            const bool wasMuted = isRegionMuted(*t, midi.front()->id);
            for (auto* c : midi) t->mutedClips.erase(std::remove(t->mutedClips.begin(), t->mutedClips.end(), c->id),
                                                     t->mutedClips.end());
            t->midiClips.erase(std::remove_if(t->midiClips.begin(), t->midiClips.end(),
                                              [&](const MidiClip& c) { return chosen(c.id); }),
                               t->midiClips.end());
            t->midiClips.push_back(j);
            std::sort(t->midiClips.begin(), t->midiClips.end(),
                      [](const MidiClip& a, const MidiClip& b) { return a.startTick < b.startTick; });
            if (wasMuted) t->mutedClips.push_back(j.id);
            out.push_back({trackId, j.id});
        }

        if (audio.size() >= 2) {
            const MediaRef* first = p.findMedia(audio.front()->mediaId);
            if (!first) {
                fail(error, "A recording in the selection isn't available on this device yet.");
                continue;
            }
            const double sr = first->sampleRate;
            int64_t start = INT64_MAX, end = 0;
            for (auto* c : audio) {
                start = std::min(start, c->startTick);
                end = std::max(end, c->startTick + c->lengthTick);
            }
            const TempoMap tm(p);
            const double t0 = tm.tickToSeconds(static_cast<double>(start));
            AudioBuffer mix;
            mix.sampleRate = sr;
            mix.channels = 2;
            const int64_t total = std::max<int64_t>(1, framesSpanning(p, start, end - start, sr));
            mix.samples.assign(static_cast<size_t>(total * 2), 0.f);
            bool ok = true;
            for (auto* c : audio) {
                auto a = clipAudio(p, media, *c);
                if (!a || std::abs(a->buf->sampleRate - sr) > 0.5) {
                    fail(error, a ? "Clips recorded at different sample rates can't be joined."
                                  : "A recording in the selection isn't available on this device yet.");
                    ok = false;
                    break;
                }
                const auto at = static_cast<int64_t>(
                    std::llround((tm.tickToSeconds(static_cast<double>(c->startTick)) - t0) * sr));
                const double g = std::pow(10.0, c->gainDb / 20.0);
                const AudioBuffer& b = *a->buf;
                const int rc = std::min(1, b.channels - 1);
                for (int64_t i = 0; i < a->frames && at + i < total; ++i) {
                    if (at + i < 0) continue;
                    const auto fg = static_cast<float>(g * fadeGain(*c, i, a->frames, sr));
                    const auto src = static_cast<size_t>((a->from + i) * b.channels);
                    mix.samples[static_cast<size_t>((at + i) * 2)] += b.samples[src] * fg;
                    mix.samples[static_cast<size_t>((at + i) * 2 + 1)] += b.samples[src + static_cast<size_t>(rc)] * fg;
                }
            }
            if (!ok) continue;
            AudioClip j;
            j.id = newId();
            j.mediaId = addMedia(p, packageDir, mix, "join").id;
            j.startTick = start;
            j.lengthTick = end - start;
            const bool wasMuted = isRegionMuted(*t, audio.front()->id);
            for (auto* c : audio) t->mutedClips.erase(std::remove(t->mutedClips.begin(), t->mutedClips.end(), c->id),
                                                      t->mutedClips.end());
            t->audioClips.erase(std::remove_if(t->audioClips.begin(), t->audioClips.end(),
                                               [&](const AudioClip& c) { return chosen(c.id); }),
                                t->audioClips.end());
            placeClipReplacing(p, *t, j);
            if (wasMuted) t->mutedClips.push_back(j.id);
            out.push_back({trackId, j.id});
        }
    }
    if (out.empty() && error && error->empty()) *error = "Select two or more regions on the same track to join.";
    return out;
}

bool reverseClip(Project& p, const std::string& packageDir, MediaProvider& media, const std::string& trackId,
                 const std::string& clipId, std::string* error) {
    AudioClip* c = findAudio(p, trackId, clipId);
    if (!c) {
        fail(error, "Reverse works on audio regions.");
        return false;
    }
    auto a = clipAudio(p, media, *c);
    if (!a || a->frames <= 0) {
        fail(error, "The recording for this region isn't available on this device yet.");
        return false;
    }
    const AudioBuffer& b = *a->buf;
    AudioBuffer r;
    r.sampleRate = b.sampleRate;
    r.channels = b.channels;
    r.samples.resize(static_cast<size_t>(a->frames * b.channels));
    for (int64_t i = 0; i < a->frames; ++i)
        for (int ch = 0; ch < b.channels; ++ch)
            r.samples[static_cast<size_t>(i * b.channels + ch)] =
                b.samples[static_cast<size_t>((a->from + a->frames - 1 - i) * b.channels + ch)];
    const std::string mediaId = addMedia(p, packageDir, r, "reverse").id;
    c = findAudio(p, trackId, clipId);  // addMedia may have grown the project's vectors
    c->mediaId = mediaId;
    c->sourceOffsetFrames = 0;
    c->takeOffsets.clear();
    c->activeTake = 0;
    c->stretchSourceMediaId.clear();
    c->stretchSourceOffsetFrames = 0;
    c->stretchRatio = 1.0;
    c->stretchMode.clear();
    std::swap(c->fadeInMs, c->fadeOutMs);
    return true;
}

std::optional<double> normalizeClip(Project& p, MediaProvider& media, const std::string& trackId,
                                    const std::string& clipId, double targetDb) {
    AudioClip* c = findAudio(p, trackId, clipId);
    if (!c) return std::nullopt;
    auto a = clipAudio(p, media, *c);
    if (!a) return std::nullopt;
    float peak = 0.f;
    const AudioBuffer& b = *a->buf;
    for (int64_t i = 0; i < a->frames * b.channels; ++i)
        peak = std::max(peak, std::abs(b.samples[static_cast<size_t>(a->from * b.channels + i)]));
    if (peak < 1e-6f) return std::nullopt;
    c->gainDb = targetDb - 20.0 * std::log10(static_cast<double>(peak));
    return c->gainDb;
}

namespace {
AutomationLane* findLane(Project& p, const std::string& trackId, const std::string& target) {
    Track* t = p.findTrack(trackId);
    if (!t) return nullptr;
    for (auto& l : t->automation)
        if (l.target == target) return &l;
    return nullptr;
}
}  // namespace

std::pair<double, double> automationRange(const std::string& target) {
    if (target == "track.gainDb") return {-60.0, 12.0};
    if (target == "track.pan") return {-1.0, 1.0};
    return {0.0, 1.0};
}

int addAutomationPoint(Project& p, const std::string& trackId, const std::string& target, int64_t tick, double value) {
    Track* t = p.findTrack(trackId);
    if (!t) return -1;
    AutomationLane* l = findLane(p, trackId, target);
    if (!l) {
        t->automation.push_back({target, {}});
        l = &t->automation.back();
    }
    const auto [lo, hi] = automationRange(target);
    value = std::clamp(value, lo, hi);
    tick = std::max<int64_t>(0, tick);
    auto it = std::lower_bound(l->points.begin(), l->points.end(), tick,
                               [](const AutomationPoint& a, int64_t x) { return a.tick < x; });
    if (it != l->points.end() && it->tick == tick) it->value = value;
    else it = l->points.insert(it, {tick, value});
    return static_cast<int>(it - l->points.begin());
}

bool moveAutomationPoint(Project& p, const std::string& trackId, const std::string& target, int index, int64_t tick,
                         double value) {
    AutomationLane* l = findLane(p, trackId, target);
    if (!l || index < 0 || index >= static_cast<int>(l->points.size())) return false;
    const auto i = static_cast<size_t>(index);
    const int64_t lo = i > 0 ? l->points[i - 1].tick : 0;
    const int64_t hi = i + 1 < l->points.size() ? l->points[i + 1].tick : INT64_MAX;
    const auto [vlo, vhi] = automationRange(target);
    l->points[i] = {std::clamp(tick, lo, hi), std::clamp(value, vlo, vhi)};
    return true;
}

bool removeAutomationPoint(Project& p, const std::string& trackId, const std::string& target, int index) {
    AutomationLane* l = findLane(p, trackId, target);
    if (!l || index < 0 || index >= static_cast<int>(l->points.size())) return false;
    l->points.erase(l->points.begin() + index);
    if (l->points.empty()) clearAutomation(p, trackId, target);
    return true;
}

bool clearAutomation(Project& p, const std::string& trackId, const std::string& target) {
    Track* t = p.findTrack(trackId);
    if (!t) return false;
    const auto n = t->automation.size();
    t->automation.erase(std::remove_if(t->automation.begin(), t->automation.end(),
                                       [&](const AutomationLane& l) { return l.target == target; }),
                        t->automation.end());
    return t->automation.size() != n;
}

std::string bounceInPlace(Project& p, const std::string& packageDir, MediaProvider& media, PluginHost& host,
                          const std::string& trackId, int64_t fromTick, int64_t toTick, double sampleRate,
                          double tailSeconds, std::string* error) {
    const Track* src = p.findTrack(trackId);
    if (!src || src->kind == TrackKind::Bus || toTick <= fromTick) {
        fail(error, "Select regions on an audio or instrument track to bounce.");
        return {};
    }
    // Render a copy where the track plays only what's inside the range.
    Project copy = p;
    Track* t = copy.findTrack(trackId);
    t->frozen = false;
    t->mute = false;
    auto outside = [&](int64_t s, int64_t len) { return s + len <= fromTick || s >= toTick; };
    t->audioClips.erase(std::remove_if(t->audioClips.begin(), t->audioClips.end(),
                                       [&](const AudioClip& c) { return outside(c.startTick, c.lengthTick) || isRegionMuted(*t, c.id); }),
                        t->audioClips.end());
    t->midiClips.erase(std::remove_if(t->midiClips.begin(), t->midiClips.end(),
                                      [&](const MidiClip& c) { return outside(c.startTick, c.lengthTick) || isRegionMuted(*t, c.id); }),
                       t->midiClips.end());
    const AudioBuffer full = renderTrackPreFader(copy, trackId, media, host, sampleRate, tailSeconds);
    const TempoMap tm(p);
    const int64_t a = std::clamp<int64_t>(tm.tickToFrame(fromTick, sampleRate), 0, full.frames());
    const int64_t b = std::clamp<int64_t>(tm.tickToFrame(toTick, sampleRate) + static_cast<int64_t>(tailSeconds * sampleRate), a,
                                          full.frames());
    AudioBuffer part;
    part.sampleRate = sampleRate;
    part.channels = 2;
    part.samples.assign(full.samples.begin() + static_cast<std::ptrdiff_t>(a * 2), full.samples.begin() + static_cast<std::ptrdiff_t>(b * 2));
    // Trim silent tail (keep the tail only as long as it rings).
    int64_t last = part.frames();
    while (last > tm.tickToFrame(toTick, sampleRate) - a && last > 0 &&
           std::abs(part.samples[static_cast<size_t>((last - 1) * 2)]) < 1e-5f &&
           std::abs(part.samples[static_cast<size_t>((last - 1) * 2 + 1)]) < 1e-5f)
        --last;
    part.samples.resize(static_cast<size_t>(std::max<int64_t>(1, last) * 2));
    float peak = 0;
    for (float v : part.samples) peak = std::max(peak, std::abs(v));
    if (peak < 1e-6f) {
        fail(error, "There's nothing to bounce in that range (it renders silent).");
        return {};
    }
    const std::string mediaId = addMedia(p, packageDir, part, "bounce").id;
    const Track* orig = p.findTrack(trackId);
    const std::string name = orig->name + " Bounce";
    const std::string color = orig->color;
    const double order = orig->order;
    double next = order + 2.0;  // the order of the track below, if any
    for (const auto& x : p.tracks)
        if (x.order > order) next = std::min(next, x.order);
    const std::string outBus = orig->outputBusId;
    const std::string newId = addTrack(p, TrackKind::Audio, name);
    Track* nt = p.findTrack(newId);
    nt->color = color;
    nt->order = (order + next) / 2.0;  // just below the original
    nt->outputBusId = outBus;
    AudioClip c;
    c.id = ynot::newId();
    c.mediaId = mediaId;
    c.startTick = fromTick;
    c.lengthTick = std::max<int64_t>(kMinClipTicks, ticksSpanning(p, fromTick, part.frames(), sampleRate));
    nt->audioClips.push_back(c);
    // Mute what was bounced.
    Track* o = p.findTrack(trackId);
    for (const auto& ac : o->audioClips)
        if (!outside(ac.startTick, ac.lengthTick) && !isRegionMuted(*o, ac.id)) o->mutedClips.push_back(ac.id);
    for (const auto& mc : o->midiClips)
        if (!outside(mc.startTick, mc.lengthTick) && !isRegionMuted(*o, mc.id)) o->mutedClips.push_back(mc.id);
    return newId;
}

}  // namespace ynot
