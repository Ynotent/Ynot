#include "ynot/project_tools.hpp"

#include "ynot/sampler.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <set>

#include "ynot/clearance.hpp"
#include "ynot/project_format.hpp"
#include "ynot/recorder.hpp"
#include "ynot/regions.hpp"

namespace ynot {
namespace fs = std::filesystem;

namespace {
bool contains(const std::vector<ClipRef>& v, const ClipRef& r) { return std::find(v.begin(), v.end(), r) != v.end(); }
bool onTracks(const std::vector<std::string>& ids, const std::string& id) {
    return ids.empty() || std::find(ids.begin(), ids.end(), id) != ids.end();
}
MidiClip* midiOf(Project& p, const std::string& trackId, const std::string& clipId) {
    if (Track* t = p.findTrack(trackId))
        for (auto& c : t->midiClips)
            if (c.id == clipId) return &c;
    return nullptr;
}
const AudioClip* audioOf(const Project& p, const std::string& trackId, const std::string& clipId) {
    if (const Track* t = p.findTrack(trackId))
        for (const auto& c : t->audioClips)
            if (c.id == clipId) return &c;
    return nullptr;
}
}  // namespace

// ---------------------------------------------------------------- selection

std::vector<ClipRef> allRegions(const Project& p) {
    std::vector<ClipRef> v;
    for (const auto& t : p.tracks) {
        for (const auto& c : t.audioClips) v.push_back({t.id, c.id});
        for (const auto& c : t.midiClips) v.push_back({t.id, c.id});
    }
    return v;
}

std::vector<ClipRef> selectAllFollowing(const Project& p, int64_t tick, const std::vector<std::string>& trackIds) {
    std::vector<ClipRef> v;
    for (const auto& r : allRegions(p))
        if (onTracks(trackIds, r.trackId))
            if (auto s = findClip(p, r.trackId, r.clipId); s && s->startTick >= tick) v.push_back(r);
    return v;
}

std::vector<ClipRef> selectInsideCycle(const Project& p) {
    std::vector<ClipRef> v;
    if (!p.loop.valid()) return v;
    for (const auto& r : allRegions(p))
        if (auto s = findClip(p, r.trackId, r.clipId);
            s && s->startTick >= p.loop.startTick && s->startTick + s->lengthTick <= p.loop.endTick)
            v.push_back(r);
    return v;
}

std::vector<ClipRef> selectEqualRegions(const Project& p, const ClipRef& ref) {
    std::vector<ClipRef> v;
    const auto refSpan = findClip(p, ref.trackId, ref.clipId);
    if (!refSpan) return v;
    const AudioClip* ra = audioOf(p, ref.trackId, ref.clipId);
    const MidiClip* rm = nullptr;
    if (const Track* t = p.findTrack(ref.trackId))
        for (const auto& c : t->midiClips)
            if (c.id == ref.clipId) rm = &c;
    for (const auto& t : p.tracks) {
        if (ra)
            for (const auto& c : t.audioClips)
                if (c.mediaId == ra->mediaId && c.lengthTick == ra->lengthTick && c.sourceOffsetFrames == ra->sourceOffsetFrames)
                    v.push_back({t.id, c.id});
        if (rm)
            for (const auto& c : t.midiClips) {
                if (c.lengthTick != rm->lengthTick || c.notes.size() != rm->notes.size()) continue;
                bool same = true;
                for (size_t i = 0; i < c.notes.size() && same; ++i) {
                    const auto &a = c.notes[i], &b = rm->notes[i];
                    same = a.tick == b.tick && a.pitch == b.pitch && a.lengthTick == b.lengthTick;
                }
                if (same) v.push_back({t.id, c.id});
            }
    }
    return v;
}

std::vector<ClipRef> selectSameTracks(const Project& p, const std::vector<ClipRef>& sel) {
    std::set<std::string> tracks;
    for (const auto& r : sel) tracks.insert(r.trackId);
    std::vector<ClipRef> v;
    for (const auto& r : allRegions(p))
        if (tracks.count(r.trackId)) v.push_back(r);
    return v;
}

std::vector<ClipRef> selectMuted(const Project& p) {
    std::vector<ClipRef> v;
    for (const auto& r : allRegions(p))
        if (const Track* t = p.findTrack(r.trackId); t && isRegionMuted(*t, r.clipId)) v.push_back(r);
    return v;
}

std::vector<ClipRef> invertSelection(const Project& p, const std::vector<ClipRef>& sel) {
    std::vector<ClipRef> v;
    for (const auto& r : allRegions(p))
        if (!contains(sel, r)) v.push_back(r);
    return v;
}

std::vector<int> selectSamePitch(const MidiClip& c, const std::vector<int>& sel) {
    std::set<int> pitches;
    for (int i : sel)
        if (i >= 0 && i < static_cast<int>(c.notes.size())) pitches.insert(c.notes[static_cast<size_t>(i)].pitch);
    std::vector<int> v;
    for (size_t i = 0; i < c.notes.size(); ++i)
        if (pitches.count(c.notes[i].pitch)) v.push_back(static_cast<int>(i));
    return v;
}

std::vector<int> selectVelocityAtLeast(const MidiClip& c, int velocity) {
    std::vector<int> v;
    for (size_t i = 0; i < c.notes.size(); ++i)
        if (c.notes[i].velocity >= velocity) v.push_back(static_cast<int>(i));
    return v;
}

// ---------------------------------------------------------------- event list

std::vector<EventRow> listEvents(const MidiClip& c) {
    std::vector<EventRow> v;
    for (size_t i = 0; i < c.notes.size(); ++i) {
        const auto& n = c.notes[i];
        if (n.tick < 0 || n.tick >= c.lengthTick) continue;
        v.push_back({EventKind::Note, static_cast<int>(i), c.startTick + n.tick, n.lengthTick, n.pitch, n.velocity});
    }
    for (size_t i = 0; i < c.controls.size(); ++i) {
        const auto& m = c.controls[i];
        if (m.tick < 0 || m.tick >= c.lengthTick) continue;
        v.push_back({m.kind == MidiControl::Kind::PitchBend ? EventKind::PitchBend : EventKind::Control, static_cast<int>(i),
                     c.startTick + m.tick, 0, m.number, m.value});
    }
    std::stable_sort(v.begin(), v.end(), [](const EventRow& a, const EventRow& b) {
        if (a.tick != b.tick) return a.tick < b.tick;
        return a.kind == EventKind::Note && b.kind != EventKind::Note;  // notes first at the same time
    });
    return v;
}

bool editEvent(Project& p, const std::string& trackId, const std::string& clipId, const EventRow& e) {
    MidiClip* c = midiOf(p, trackId, clipId);
    if (!c) return false;
    const int64_t rel = std::clamp<int64_t>(e.tick - c->startTick, 0, std::max<int64_t>(0, c->lengthTick - 1));
    if (e.kind == EventKind::Note) {
        if (e.index < 0 || e.index >= static_cast<int>(c->notes.size())) return false;
        auto& n = c->notes[static_cast<size_t>(e.index)];
        n.tick = rel;
        n.lengthTick = std::max<int64_t>(1, e.length);
        n.pitch = std::clamp(e.number, 0, 127);
        n.velocity = std::clamp(e.value, 1, 127);
        std::stable_sort(c->notes.begin(), c->notes.end(), [](const MidiNote& a, const MidiNote& b) { return a.tick < b.tick; });
        return true;
    }
    if (e.index < 0 || e.index >= static_cast<int>(c->controls.size())) return false;
    auto& m = c->controls[static_cast<size_t>(e.index)];
    m.tick = rel;
    if (e.kind == EventKind::PitchBend) {
        m.value = std::clamp(e.value, 0, 16383);
    } else {
        m.number = std::clamp(e.number, 0, 127);
        m.value = std::clamp(e.value, 0, 127);
    }
    std::stable_sort(c->controls.begin(), c->controls.end(), [](const MidiControl& a, const MidiControl& b) { return a.tick < b.tick; });
    return true;
}

bool deleteEvents(Project& p, const std::string& trackId, const std::string& clipId, const std::vector<EventRow>& rows) {
    MidiClip* c = midiOf(p, trackId, clipId);
    if (!c) return false;
    std::vector<int> notes, controls;
    for (const auto& r : rows) (r.kind == EventKind::Note ? notes : controls).push_back(r.index);
    std::sort(notes.rbegin(), notes.rend());
    std::sort(controls.rbegin(), controls.rend());
    for (int i : notes)
        if (i >= 0 && i < static_cast<int>(c->notes.size())) c->notes.erase(c->notes.begin() + i);
    for (int i : controls)
        if (i >= 0 && i < static_cast<int>(c->controls.size())) c->controls.erase(c->controls.begin() + i);
    return !rows.empty();
}

bool addControlEvent(Project& p, const std::string& trackId, const std::string& clipId, EventKind kind, int64_t tick,
                     int number, int value) {
    MidiClip* c = midiOf(p, trackId, clipId);
    if (!c || kind == EventKind::Note) return false;
    MidiControl m;
    m.tick = std::clamp<int64_t>(tick - c->startTick, 0, std::max<int64_t>(0, c->lengthTick - 1));
    m.kind = kind == EventKind::PitchBend ? MidiControl::Kind::PitchBend : MidiControl::Kind::Control;
    m.number = std::clamp(number, 0, 127);
    m.value = kind == EventKind::PitchBend ? std::clamp(value, 0, 16383) : std::clamp(value, 0, 127);
    c->controls.push_back(m);
    std::stable_sort(c->controls.begin(), c->controls.end(), [](const MidiControl& a, const MidiControl& b) { return a.tick < b.tick; });
    return true;
}

std::string describeTick(const Project& p, int64_t tick) {
    const int64_t bar = p.barTicks(), beat = p.beatTicks(), div = std::max<int64_t>(1, beat / 4);
    tick = std::max<int64_t>(0, tick);
    const int64_t b = tick / bar, inBar = tick % bar;
    const int64_t bt = inBar / beat, inBeat = inBar % beat;
    const int64_t d = inBeat / div, t = inBeat % div;
    return std::to_string(b + 1) + " " + std::to_string(bt + 1) + " " + std::to_string(d + 1) + " " + std::to_string(t + 1);
}

// ---------------------------------------------------------------- project audio

std::vector<MediaInfo> projectAudio(const Project& p, const std::string& packageDir) {
    std::map<std::string, std::vector<MediaUse>> uses;
    for (const auto& t : p.tracks) {
        for (const auto& c : t.audioClips) {
            uses[c.mediaId].push_back({t.id, c.id, "region"});
            if (!c.stretchSourceMediaId.empty()) uses[c.stretchSourceMediaId].push_back({t.id, c.id, "stretch source"});
        }
        if (t.freeze && !t.freeze->mediaId.empty()) uses[t.freeze->mediaId].push_back({t.id, "", "freeze"});
        if (t.instrument) {
            const auto id = t.instrument->params.getString("mediaId", "");
            if (!id.empty()) uses[id].push_back({t.id, "", "sampler"});
            for (const auto& z : samplerZones(*t.instrument))
                if (!z.mediaId.empty()) uses[z.mediaId].push_back({t.id, "", "sampler zone"});
        }
    }
    std::vector<MediaInfo> out;
    for (const auto& m : p.media) {
        MediaInfo i;
        i.media = &m;
        i.seconds = m.sampleRate > 0 ? static_cast<double>(m.frames) / m.sampleRate : 0;
        std::error_code ec;
        const auto size = fs::file_size(fs::path(packageDir) / m.fileName, ec);
        i.bytes = ec ? 0 : static_cast<int64_t>(size);
        if (auto it = uses.find(m.id); it != uses.end()) i.uses = it->second;
        out.push_back(i);
    }
    return out;
}

std::pair<int, int64_t> deleteUnusedMedia(Project& p, const std::string& packageDir) {
    std::set<std::string> unused;
    std::set<std::string> files;
    int64_t bytes = 0;
    for (const auto& i : projectAudio(p, packageDir))
        if (i.unused()) {
            unused.insert(i.media->id);
            bytes += i.bytes;
        }
    if (unused.empty()) return {0, 0};
    // A file can only go if no remaining media entry still points at it.
    std::set<std::string> keepFiles;
    for (const auto& m : p.media)
        if (!unused.count(m.id)) keepFiles.insert(m.fileName);
    for (const auto& m : p.media)
        if (unused.count(m.id) && !keepFiles.count(m.fileName)) files.insert(m.fileName);
    p.media.erase(std::remove_if(p.media.begin(), p.media.end(), [&](const MediaRef& m) { return unused.count(m.id) > 0; }),
                  p.media.end());
    p.credits.erase(std::remove_if(p.credits.begin(), p.credits.end(),
                                   [&](const SampleCredit& c) { return unused.count(c.mediaId) > 0; }),
                    p.credits.end());
    for (const auto& f : files) {
        std::error_code ec;
        fs::remove(fs::path(packageDir) / f, ec);
    }
    return {static_cast<int>(unused.size()), bytes};
}

// ---------------------------------------------------------------- audio file editor

const char* audioEditName(AudioEdit e) {
    switch (e) {
        case AudioEdit::Silence: return "Silence";
        case AudioEdit::Gain: return "Change Gain";
        case AudioEdit::FadeIn: return "Fade In";
        case AudioEdit::FadeOut: return "Fade Out";
        case AudioEdit::Normalize: return "Normalize";
        case AudioEdit::Reverse: return "Reverse";
        case AudioEdit::Invert: return "Invert (polarity)";
    }
    return "";
}

std::optional<AudioBuffer> regionAudio(const Project& p, MediaProvider& media, const std::string& trackId,
                                       const std::string& clipId) {
    const AudioClip* c = audioOf(p, trackId, clipId);
    if (!c) return std::nullopt;
    const MediaRef* m = p.findMedia(c->mediaId);
    const AudioBuffer* b = m ? media.get(*m) : nullptr;
    if (!b || b->channels <= 0) return std::nullopt;
    const int64_t from = std::clamp<int64_t>(c->sourceOffsetFrames, 0, b->frames());
    const int64_t n = std::clamp<int64_t>(framesSpanning(p, c->startTick, c->lengthTick, b->sampleRate), 0, b->frames() - from);
    AudioBuffer out;
    out.sampleRate = b->sampleRate;
    out.channels = b->channels;
    out.samples.assign(b->samples.begin() + static_cast<std::ptrdiff_t>(from * b->channels),
                       b->samples.begin() + static_cast<std::ptrdiff_t>((from + n) * b->channels));
    return out;
}

bool editAudioRange(Project& p, const std::string& packageDir, MediaProvider& media, const std::string& trackId,
                    const std::string& clipId, int64_t from, int64_t to, AudioEdit op, double gainDb, std::string* error) {
    auto audio = regionAudio(p, media, trackId, clipId);
    if (!audio) {
        if (error) *error = "The recording for this region isn't available.";
        return false;
    }
    const int ch = audio->channels;
    const int64_t n = audio->frames();
    from = std::clamp<int64_t>(from, 0, n);
    to = std::clamp<int64_t>(to, from, n);
    const int64_t len = to - from;
    if (len <= 0) {
        if (error) *error = "Select part of the waveform first.";
        return false;
    }
    auto at = [&](int64_t f, int c) -> float& { return audio->samples[static_cast<size_t>(f * ch + c)]; };
    switch (op) {
        case AudioEdit::Silence:
            for (int64_t f = from; f < to; ++f)
                for (int c = 0; c < ch; ++c) at(f, c) = 0;
            break;
        case AudioEdit::Gain: {
            const auto g = static_cast<float>(std::pow(10.0, gainDb / 20.0));
            for (int64_t f = from; f < to; ++f)
                for (int c = 0; c < ch; ++c) at(f, c) *= g;
            break;
        }
        case AudioEdit::FadeIn:
        case AudioEdit::FadeOut:
            for (int64_t f = from; f < to; ++f) {
                // Equal-power curve: smooth and without a dip in the middle.
                const double x = static_cast<double>(f - from) / static_cast<double>(len);
                const double g = op == AudioEdit::FadeIn ? std::sin(x * 1.5707963) : std::cos(x * 1.5707963);
                for (int c = 0; c < ch; ++c) at(f, c) *= static_cast<float>(g);
            }
            break;
        case AudioEdit::Normalize: {
            float peak = 0;
            for (int64_t f = from; f < to; ++f)
                for (int c = 0; c < ch; ++c) peak = std::max(peak, std::abs(at(f, c)));
            if (peak < 1e-6f) {
                if (error) *error = "The selection is silent.";
                return false;
            }
            const float g = 0.98855f / peak;  // -0.1 dBFS
            for (int64_t f = from; f < to; ++f)
                for (int c = 0; c < ch; ++c) at(f, c) *= g;
            break;
        }
        case AudioEdit::Reverse:
            for (int64_t i = 0; i < len / 2; ++i)
                for (int c = 0; c < ch; ++c) std::swap(at(from + i, c), at(to - 1 - i, c));
            break;
        case AudioEdit::Invert:
            for (int64_t f = from; f < to; ++f)
                for (int c = 0; c < ch; ++c) at(f, c) = -at(f, c);
            break;
    }
    // Tiny crossfades at the edges of the selection so edits never click.
    if (op == AudioEdit::Silence || op == AudioEdit::Gain || op == AudioEdit::Reverse || op == AudioEdit::Invert ||
        op == AudioEdit::Normalize) {
        auto original = regionAudio(p, media, trackId, clipId);
        const int64_t xf = std::min<int64_t>(len / 2, static_cast<int64_t>(audio->sampleRate * 0.003));
        for (int64_t i = 0; i < xf; ++i) {
            const float k = static_cast<float>(i) / static_cast<float>(xf);
            for (int c = 0; c < ch; ++c) {
                const auto a = static_cast<size_t>((from + i) * ch + c), b = static_cast<size_t>((to - 1 - i) * ch + c);
                audio->samples[a] = original->samples[a] * (1 - k) + audio->samples[a] * k;
                audio->samples[b] = original->samples[b] * (1 - k) + audio->samples[b] * k;
            }
        }
    }
    const std::string mediaId = addMedia(p, packageDir, *audio, "edit").id;
    Track* t = p.findTrack(trackId);
    for (auto& c : t->audioClips)
        if (c.id == clipId) {
            inheritCredit(p, mediaId, c.mediaId);  // clearance follows the edited audio
            c.mediaId = mediaId;
            c.sourceOffsetFrames = 0;
            c.takeOffsets.clear();
            c.activeTake = 0;
        }
    return true;
}

}  // namespace ynot
