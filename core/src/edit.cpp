#include "ynot/edit.hpp"
#include "ynot/factory.hpp"
#include "ynot/demo.hpp"
#include "ynot/effects.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "ynot/engine.hpp"
#include "ynot/project_format.hpp"
#include "ynot/recorder.hpp"

namespace ynot {

int64_t snapTick(int64_t tick, int64_t grid) {
    if (grid <= 0) return tick;
    return static_cast<int64_t>(std::llround(static_cast<double>(tick) / static_cast<double>(grid))) * grid;
}

namespace {
AudioClip* findAudio(Track& t, const std::string& id) {
    for (auto& c : t.audioClips)
        if (c.id == id) return &c;
    return nullptr;
}
MidiClip* findMidi(Track& t, const std::string& id) {
    for (auto& c : t.midiClips)
        if (c.id == id) return &c;
    return nullptr;
}
double mediaRate(const Project& p, const AudioClip& c) {
    const MediaRef* m = p.findMedia(c.mediaId);
    return m ? m->sampleRate : 48000.0;
}
}  // namespace

int64_t maxAudioClipTicks(const Project& p, const AudioClip& c) {
    const MediaRef* m = p.findMedia(c.mediaId);
    if (!m || m->frames <= 0) return std::numeric_limits<int64_t>::max() / 4;  // unknown: don't constrain
    return ticksSpanning(p, c.startTick, std::max<int64_t>(0, m->frames - c.sourceOffsetFrames), m->sampleRate);
}

std::optional<ClipSpan> findClip(const Project& p, const std::string& trackId, const std::string& clipId) {
    const Track* t = p.findTrack(trackId);
    if (!t) return std::nullopt;
    for (auto& c : t->audioClips)
        if (c.id == clipId) return ClipSpan{trackId, clipId, true, c.startTick, c.lengthTick};
    for (auto& c : t->midiClips)
        if (c.id == clipId) return ClipSpan{trackId, clipId, false, c.startTick, c.lengthTick};
    return std::nullopt;
}

bool moveClip(Project& p, const std::string& trackId, const std::string& clipId, int64_t newStartTick,
              const std::string& toTrackId) {
    Track* from = p.findTrack(trackId);
    if (!from) return false;
    Track* to = toTrackId.empty() ? from : p.findTrack(toTrackId);
    if (!to) return false;
    newStartTick = std::max<int64_t>(0, newStartTick);

    if (AudioClip* c = findAudio(*from, clipId)) {
        if (to->kind != TrackKind::Audio) return false;
        AudioClip moved = *c;
        moved.startTick = newStartTick;
        from->audioClips.erase(from->audioClips.begin() + (c - from->audioClips.data()));
        placeClipReplacing(p, *to, moved);
        return true;
    }
    if (MidiClip* c = findMidi(*from, clipId)) {
        if (to->kind != TrackKind::Instrument) return false;
        MidiClip moved = *c;
        moved.startTick = newStartTick;
        from->midiClips.erase(from->midiClips.begin() + (c - from->midiClips.data()));
        to->midiClips.push_back(moved);
        std::sort(to->midiClips.begin(), to->midiClips.end(),
                  [](const MidiClip& a, const MidiClip& b) { return a.startTick < b.startTick; });
        return true;
    }
    return false;
}

bool trimClipStart(Project& p, const std::string& trackId, const std::string& clipId, int64_t newStartTick) {
    Track* t = p.findTrack(trackId);
    if (!t) return false;
    if (AudioClip* c = findAudio(*t, clipId)) {
        const int64_t end = c->startTick + c->lengthTick;
        const double rate = mediaRate(p, *c);
        // Can't reveal audio before the start of the recording.
        const int64_t earliest = c->startTick + ticksSpanning(p, c->startTick, -c->sourceOffsetFrames, rate);
        newStartTick = std::clamp<int64_t>(newStartTick, std::max<int64_t>(0, earliest), end - kMinClipTicks);
        const int64_t delta = newStartTick - c->startTick;
        c->sourceOffsetFrames = std::max<int64_t>(0, c->sourceOffsetFrames + framesSpanning(p, c->startTick, delta, rate));
        c->startTick = newStartTick;
        c->lengthTick = end - newStartTick;
        return true;
    }
    if (MidiClip* c = findMidi(*t, clipId)) {
        const int64_t end = c->startTick + c->lengthTick;
        newStartTick = std::clamp<int64_t>(newStartTick, 0, end - kMinClipTicks);
        const int64_t delta = newStartTick - c->startTick;
        for (auto& n : c->notes) n.tick -= delta;  // notes before the clip start are hidden, not deleted
        for (auto& m : c->controls) m.tick -= delta;
        c->startTick = newStartTick;
        c->lengthTick = end - newStartTick;
        return true;
    }
    return false;
}

bool trimClipEnd(Project& p, const std::string& trackId, const std::string& clipId, int64_t newEndTick) {
    Track* t = p.findTrack(trackId);
    if (!t) return false;
    if (AudioClip* c = findAudio(*t, clipId)) {
        const int64_t maxLen = maxAudioClipTicks(p, *c);
        c->lengthTick = std::clamp<int64_t>(newEndTick - c->startTick, kMinClipTicks, maxLen);
        return true;
    }
    if (MidiClip* c = findMidi(*t, clipId)) {
        c->lengthTick = std::max<int64_t>(kMinClipTicks, newEndTick - c->startTick);
        return true;
    }
    return false;
}

std::optional<std::string> splitClip(Project& p, const std::string& trackId, const std::string& clipId,
                                     int64_t atTick) {
    Track* t = p.findTrack(trackId);
    if (!t) return std::nullopt;
    if (AudioClip* c = findAudio(*t, clipId)) {
        const int64_t s = c->startTick, e = c->startTick + c->lengthTick;
        if (atTick < s + kMinClipTicks || atTick > e - kMinClipTicks) return std::nullopt;
        AudioClip right = *c;
        right.id = newId();
        right.startTick = atTick;
        right.lengthTick = e - atTick;
        right.sourceOffsetFrames = c->sourceOffsetFrames + framesSpanning(p, s, atTick - s, mediaRate(p, *c));
        c->lengthTick = atTick - s;
        c->loopTick = right.loopTick = 0;  // splitting ends a region loop
        std::string id = right.id;
        if (std::find(t->mutedClips.begin(), t->mutedClips.end(), clipId) != t->mutedClips.end())
            t->mutedClips.push_back(id);  // both halves of a muted region stay muted
        t->audioClips.push_back(right);
        std::sort(t->audioClips.begin(), t->audioClips.end(),
                  [](const AudioClip& a, const AudioClip& b) { return a.startTick < b.startTick; });
        return id;
    }
    if (MidiClip* c = findMidi(*t, clipId)) {
        const int64_t s = c->startTick, e = c->startTick + c->lengthTick;
        if (atTick < s + kMinClipTicks || atTick > e - kMinClipTicks) return std::nullopt;
        MidiClip right = *c;
        right.id = newId();
        right.startTick = atTick;
        right.lengthTick = e - atTick;
        for (auto& n : right.notes) n.tick -= atTick - s;
        for (auto& m : right.controls) m.tick -= atTick - s;
        c->lengthTick = atTick - s;
        c->loopTick = right.loopTick = 0;  // splitting ends a region loop
        std::string id = right.id;
        if (std::find(t->mutedClips.begin(), t->mutedClips.end(), clipId) != t->mutedClips.end())
            t->mutedClips.push_back(id);
        t->midiClips.push_back(right);
        std::sort(t->midiClips.begin(), t->midiClips.end(),
                  [](const MidiClip& a, const MidiClip& b) { return a.startTick < b.startTick; });
        return id;
    }
    return std::nullopt;
}

bool deleteClip(Project& p, const std::string& trackId, const std::string& clipId) {
    Track* t = p.findTrack(trackId);
    if (!t) return false;
    auto a = std::remove_if(t->audioClips.begin(), t->audioClips.end(), [&](const AudioClip& c) { return c.id == clipId; });
    auto m = std::remove_if(t->midiClips.begin(), t->midiClips.end(), [&](const MidiClip& c) { return c.id == clipId; });
    bool removed = a != t->audioClips.end() || m != t->midiClips.end();
    t->audioClips.erase(a, t->audioClips.end());
    t->midiClips.erase(m, t->midiClips.end());
    return removed;
}

int eraseNotesInRange(Track& track, int64_t fromTick, int64_t toTick) {
    int removed = 0;
    for (auto& c : track.midiClips) {
        auto& notes = c.notes;
        const auto before = notes.size();
        notes.erase(std::remove_if(notes.begin(), notes.end(),
                                   [&](const MidiNote& n) {
                                       if (n.tick < 0 || n.tick >= c.lengthTick) return false;  // hidden: keep
                                       const int64_t abs = c.startTick + n.tick;
                                       return abs >= fromTick && abs < toTick;
                                   }),
                    notes.end());
        removed += static_cast<int>(before - notes.size());
        // Punch replaces the controller data in the range too (bends, pedal moves).
        c.controls.erase(std::remove_if(c.controls.begin(), c.controls.end(),
                                        [&](const MidiControl& m) {
                                            const int64_t abs = c.startTick + m.tick;
                                            return m.tick >= 0 && m.tick < c.lengthTick && abs >= fromTick &&
                                                   abs < toTick;
                                        }),
                         c.controls.end());
    }
    return removed;
}

std::string importAudioClip(Project& p, const std::string& packageDir, const std::string& trackId,
                            const AudioBuffer& audio, int64_t startTick) {
    Track* t = p.findTrack(trackId);
    if (!t || t->kind != TrackKind::Audio || audio.frames() <= 0 || audio.sampleRate <= 0) return {};
    const std::string mediaId = addMedia(p, packageDir, audio, "import").id;
    t = p.findTrack(trackId);
    AudioClip c;
    c.id = newId();
    c.mediaId = mediaId;
    c.startTick = std::max<int64_t>(0, startTick);
    c.lengthTick = std::max<int64_t>(kMinClipTicks, ticksSpanning(p, c.startTick, audio.frames(), audio.sampleRate));
    const std::string id = c.id;
    placeClipReplacing(p, *t, std::move(c));
    return id;
}

std::vector<ClipboardItem> copyClips(const Project& p, const std::vector<ClipRef>& clips) {
    std::vector<ClipboardItem> out;
    for (const auto& r : clips) {
        const Track* t = p.findTrack(r.trackId);
        if (!t) continue;
        for (const auto& c : t->audioClips)
            if (c.id == r.clipId) out.push_back({r.trackId, c, std::nullopt});
        for (const auto& c : t->midiClips)
            if (c.id == r.clipId) out.push_back({r.trackId, std::nullopt, c});
    }
    return out;
}

namespace {
int64_t startOf(const ClipboardItem& i) { return i.audio ? i.audio->startTick : i.midi->startTick; }
int64_t endOf(const ClipboardItem& i) {
    return i.audio ? i.audio->startTick + i.audio->lengthTick : i.midi->startTick + i.midi->lengthTick;
}

// Places clips (keeping their ids) at start + delta. Audio covers what it lands on.
std::vector<ClipRef> place(Project& p, std::vector<ClipboardItem> items, int64_t delta, bool newIds) {
    std::vector<ClipRef> out;
    // Earliest first, so a later clip from the same set wins where two overlap after the move.
    std::stable_sort(items.begin(), items.end(),
                     [](const ClipboardItem& a, const ClipboardItem& b) { return startOf(a) < startOf(b); });
    for (auto& i : items) {
        Track* t = p.findTrack(i.trackId);
        if (!t) continue;
        if (i.audio && t->kind == TrackKind::Audio) {
            AudioClip c = *i.audio;
            if (newIds) c.id = newId();
            c.startTick = std::max<int64_t>(0, c.startTick + delta);
            out.push_back({t->id, c.id});
            placeClipReplacing(p, *t, std::move(c));
        } else if (i.midi && t->kind == TrackKind::Instrument) {
            MidiClip c = *i.midi;
            if (newIds) c.id = newId();
            c.startTick = std::max<int64_t>(0, c.startTick + delta);
            out.push_back({t->id, c.id});
            t->midiClips.push_back(std::move(c));
            std::sort(t->midiClips.begin(), t->midiClips.end(),
                      [](const MidiClip& a, const MidiClip& b) { return a.startTick < b.startTick; });
        }
    }
    return out;
}
}  // namespace

bool deleteClips(Project& p, const std::vector<ClipRef>& clips) {
    bool any = false;
    for (const auto& r : clips) any |= deleteClip(p, r.trackId, r.clipId);
    return any;
}

bool moveClips(Project& p, const std::vector<ClipRef>& clips, int64_t deltaTicks) {
    auto items = copyClips(p, clips);
    if (items.empty()) return false;
    int64_t earliest = startOf(items.front());
    for (const auto& i : items) earliest = std::min(earliest, startOf(i));
    deltaTicks = std::max(deltaTicks, -earliest);  // keep everything at or after the song start
    if (deltaTicks == 0) return true;
    deleteClips(p, clips);  // lift them all first, so they don't cut each other
    place(p, std::move(items), deltaTicks, false);
    return true;
}

double audioClipSoundStart(const Project& p, const AudioClip& c) {
    const auto* m = p.findMedia(c.mediaId);
    const double rate = m && m->sampleRate > 0 ? m->sampleRate : 48000.0;
    return p.tickToSeconds(static_cast<double>(c.startTick)) - static_cast<double>(c.sourceOffsetFrames) / rate;
}

bool nudgeClipsBySeconds(Project& p, const std::vector<ClipRef>& clips, double seconds) {
    bool any = false;
    for (const auto& r : clips) {
        auto* t = p.findTrack(r.trackId);
        if (!t) continue;
        for (auto& c : t->audioClips) {
            if (c.id != r.clipId) continue;
            const auto* m = p.findMedia(c.mediaId);
            const double rate = m && m->sampleRate > 0 ? m->sampleRate : 48000.0;
            const double regionStart = p.tickToSeconds(static_cast<double>(c.startTick));
            const double sound = regionStart - static_cast<double>(c.sourceOffsetFrames) / rate;
            // Real trim (audio hidden at the region's start) stays; a lead-in from an earlier nudge doesn't count.
            const double trim = static_cast<double>(std::max<int64_t>(0, c.sourceOffsetFrames)) / rate;
            const double newSound = std::max(sound + seconds, -trim);
            const double newRegion = newSound + trim;
            (void)regionStart;
            const auto tick = std::max<int64_t>(0, static_cast<int64_t>(std::floor(p.secondsToTick(newRegion) + 1e-6)));
            const int64_t offset = std::llround((p.tickToSeconds(static_cast<double>(tick)) - newSound) * rate);
            c.startTick = tick;
            c.sourceOffsetFrames = offset;  // takes keep their own offsets: switching keeps the nudge
            any = true;
        }
        for (auto& c : t->midiClips) {
            if (c.id != r.clipId) continue;
            const double now = p.tickToSeconds(static_cast<double>(c.startTick));
            auto d = static_cast<int64_t>(std::llround(p.secondsToTick(std::max(0.0, now + seconds)))) - c.startTick;
            if (d == 0) d = seconds > 0 ? 1 : (c.startTick > 0 ? -1 : 0);
            c.startTick = std::max<int64_t>(0, c.startTick + d);
            any = true;
        }
    }
    return any;
}

bool setClipLoop(Project& p, const std::string& trackId, const std::string& clipId, int64_t endTick) {
    auto* t = p.findTrack(trackId);
    if (!t) return false;
    auto apply = [&](auto& c) {
        const int64_t loop = endTick - c.startTick;
        c.loopTick = loop > c.lengthTick ? loop : 0;
        return true;
    };
    for (auto& c : t->audioClips)
        if (c.id == clipId) return apply(c);
    for (auto& c : t->midiClips)
        if (c.id == clipId) return apply(c);
    return false;
}

bool nudgeClipsBySamples(Project& p, const std::vector<ClipRef>& clips, int64_t samples) {
    bool any = false;
    for (const auto& r : clips) {
        double rate = 48000;
        if (const auto* t = p.findTrack(r.trackId))
            for (const auto& c : t->audioClips)
                if (c.id == r.clipId)
                    if (const auto* m = p.findMedia(c.mediaId); m && m->sampleRate > 0) rate = m->sampleRate;
        any |= nudgeClipsBySeconds(p, {r}, static_cast<double>(samples) / rate);
    }
    return any;
}

namespace {
bool shiftClips(Project& p, std::vector<ClipRef>& clips, int64_t deltaTicks, int trackShift, bool copy);
}

bool moveClipsAcross(Project& p, std::vector<ClipRef>& clips, int64_t deltaTicks, int trackShift) {
    return shiftClips(p, clips, deltaTicks, trackShift, false);
}

bool copyClipsAcross(Project& p, std::vector<ClipRef>& clips, int64_t deltaTicks, int trackShift) {
    return shiftClips(p, clips, deltaTicks, trackShift, true);
}

namespace {
bool shiftClips(Project& p, std::vector<ClipRef>& clips, int64_t deltaTicks, int trackShift, bool copy) {
    auto items = copyClips(p, clips);
    if (items.empty()) return false;
    const auto ordered = p.orderedTracks();
    auto indexOf = [&](const std::string& id) {
        for (size_t i = 0; i < ordered.size(); ++i)
            if (ordered[i]->id == id) return static_cast<int>(i);
        return -1;
    };
    int lo = static_cast<int>(ordered.size()), hi = -1;
    for (const auto& i : items) {
        const int k = indexOf(i.trackId);
        lo = std::min(lo, k);
        hi = std::max(hi, k);
    }
    trackShift = std::clamp(trackShift, -lo, static_cast<int>(ordered.size()) - 1 - hi);
    if (trackShift != 0)
        for (const auto& i : items) {
            const Track* to = ordered[static_cast<size_t>(indexOf(i.trackId) + trackShift)];
            const bool ok = i.audio ? to->kind == TrackKind::Audio : to->kind == TrackKind::Instrument;
            if (!ok) {
                trackShift = 0;
                break;
            }
        }
    int64_t earliest = startOf(items.front());
    for (const auto& i : items) earliest = std::min(earliest, startOf(i));
    deltaTicks = std::max(deltaTicks, -earliest);
    if (deltaTicks == 0 && trackShift == 0 && !copy) return true;
    for (auto& i : items) i.trackId = ordered[static_cast<size_t>(indexOf(i.trackId) + trackShift)]->id;
    if (!copy) deleteClips(p, clips);
    clips = place(p, std::move(items), deltaTicks, copy);  // a copy gets new ids (the originals stay)
    return true;
}
}  // namespace

bool moveTracks(Project& p, const std::vector<std::string>& trackIds, int toIndex) {
    const auto ordered = p.orderedTracks();
    std::vector<std::string> moving, rest;
    for (const auto* t : ordered)
        (std::find(trackIds.begin(), trackIds.end(), t->id) != trackIds.end() ? moving : rest).push_back(t->id);
    if (moving.empty()) return false;
    toIndex = std::clamp(toIndex, 0, static_cast<int>(rest.size()));
    rest.insert(rest.begin() + toIndex, moving.begin(), moving.end());
    bool changed = false;
    for (size_t i = 0; i < rest.size(); ++i) {
        Track* t = p.findTrack(rest[i]);
        if (t->order != static_cast<int>(i)) changed = true;
        t->order = static_cast<int>(i);
    }
    return changed;
}

bool nudgeTracks(Project& p, const std::vector<std::string>& trackIds, int rows) {
    const auto ordered = p.orderedTracks();
    int first = -1;
    for (size_t i = 0; i < ordered.size(); ++i)
        if (std::find(trackIds.begin(), trackIds.end(), ordered[i]->id) != trackIds.end()) {
            first = static_cast<int>(i);
            break;
        }
    if (first < 0) return false;
    return moveTracks(p, trackIds, first + rows);
}

std::vector<ClipRef> pasteClips(Project& p, const std::vector<ClipboardItem>& items, int64_t atTick) {
    if (items.empty()) return {};
    int64_t earliest = startOf(items.front());
    for (const auto& i : items) earliest = std::min(earliest, startOf(i));
    return place(p, items, std::max<int64_t>(0, atTick) - earliest, true);
}

std::vector<ClipRef> duplicateClips(Project& p, const std::vector<ClipRef>& clips) {
    auto items = copyClips(p, clips);
    if (items.empty()) return {};
    int64_t earliest = startOf(items.front()), latest = endOf(items.front());
    for (const auto& i : items) {
        earliest = std::min(earliest, startOf(i));
        latest = std::max(latest, endOf(i));
    }
    return place(p, std::move(items), latest - earliest, true);
}

std::vector<ClipRef> clipsInRange(const Project& p, const std::vector<std::string>& trackIds, int64_t fromTick,
                                  int64_t toTick) {
    std::vector<ClipRef> out;
    if (toTick < fromTick) std::swap(fromTick, toTick);
    for (const auto& id : trackIds) {
        const Track* t = p.findTrack(id);
        if (!t) continue;
        for (const auto& c : t->audioClips)
            if (c.startTick < toTick && c.startTick + c.lengthTick > fromTick) out.push_back({id, c.id});
        for (const auto& c : t->midiClips)
            if (c.startTick < toTick && c.startTick + c.lengthTick > fromTick) out.push_back({id, c.id});
    }
    return out;
}

bool selectTake(Project& p, const std::string& trackId, const std::string& clipId, int index) {
    Track* t = p.findTrack(trackId);
    AudioClip* c = t ? findAudio(*t, clipId) : nullptr;
    if (!c || index < 0 || index >= static_cast<int>(c->takeOffsets.size())) return false;
    const int64_t intoTake = c->sourceOffsetFrames - c->takeOffsets[static_cast<size_t>(c->activeTake)];
    c->sourceOffsetFrames = std::max<int64_t>(0, c->takeOffsets[static_cast<size_t>(index)] + intoTake);
    c->activeTake = index;
    return true;
}

namespace {
template <class F>
void retempo(Project& p, F&& change) {
    std::vector<double> durations;  // audio clips' real durations under the old tempo map
    {
        const TempoMap before(p);
        for (auto& t : p.tracks)
            for (auto& c : t.audioClips)
                durations.push_back(before.tickToSeconds(static_cast<double>(c.startTick + c.lengthTick)) -
                                    before.tickToSeconds(static_cast<double>(c.startTick)));
    }
    change();
    std::stable_sort(p.tempoChanges.begin(), p.tempoChanges.end(),
                     [](const TempoChange& a, const TempoChange& b) { return a.tick < b.tick; });
    const TempoMap after(p);
    size_t i = 0;
    for (auto& t : p.tracks)
        for (auto& c : t.audioClips) {
            const double start = after.tickToSeconds(static_cast<double>(c.startTick));
            const auto end = static_cast<int64_t>(std::llround(after.secondsToTick(start + durations[i++])));
            c.lengthTick = std::max<int64_t>(kMinClipTicks, end - c.startTick);
        }
}
}  // namespace

void setTempo(Project& p, double bpm) {
    bpm = std::clamp(bpm, kMinBpm, kMaxBpm);
    retempo(p, [&] { p.tempoBpm = bpm; });
}

bool setTempoChange(Project& p, int64_t tick, double bpm) {
    if (tick <= 0) {
        setTempo(p, bpm);
        return true;
    }
    bpm = std::clamp(bpm, kMinBpm, kMaxBpm);
    retempo(p, [&] {
        for (auto& c : p.tempoChanges)
            if (c.tick == tick) {
                c.bpm = bpm;
                return;
            }
        p.tempoChanges.push_back({tick, bpm});
    });
    return true;
}

bool removeTempoChange(Project& p, int64_t tick) {
    auto it = std::find_if(p.tempoChanges.begin(), p.tempoChanges.end(),
                           [&](const TempoChange& c) { return c.tick == tick; });
    if (it == p.tempoChanges.end()) return false;
    retempo(p, [&] { p.tempoChanges.erase(it); });
    return true;
}

const std::vector<std::string>& trackPalette() {
    static const std::vector<std::string> v = {"#7C5CFF", "#2BD9A8", "#FFB547", "#FF6B9A",
                                               "#4DA3FF", "#B8E04A", "#FF8A4D", "#A98BFF"};
    return v;
}

std::string addTrack(Project& p, TrackKind kind, const std::string& name) {
    Track t;
    t.id = newId();
    t.kind = kind;
    int count = 0;
    double maxOrder = 0;
    for (auto& existing : p.tracks) {
        maxOrder = std::max(maxOrder, existing.order);
        count += existing.kind == kind;
    }
    t.order = maxOrder + 1;
    t.name = !name.empty() ? name
                           : (kind == TrackKind::Audio ? "Audio " : kind == TrackKind::Bus ? "Bus " : "Instrument ") +
                                 std::to_string(count + 1);
    t.color = trackPalette()[p.tracks.size() % trackPalette().size()];
    if (kind == TrackKind::Instrument) {
        PluginInstance synth;
        synth.id = newId();
        synth.name = "Ynot Synth";
        synth.vendor = "Ynot";
        synth.format = PluginFormat::Builtin;
        synth.uid = kBuiltinSynth;
        synth.version = "1";
        t.instrument = synth;
    }
    p.tracks.push_back(t);
    return t.id;
}

bool removeTrack(Project& p, const std::string& trackId) {
    auto it = std::find_if(p.tracks.begin(), p.tracks.end(), [&](const Track& t) { return t.id == trackId; });
    if (it == p.tracks.end()) return false;
    const bool wasBus = it->kind == TrackKind::Bus;
    p.tracks.erase(it);
    if (wasBus)  // nothing may point at a bus that's gone
        for (auto& t : p.tracks) {
            if (t.outputBusId == trackId) t.outputBusId.clear();
            t.sends.erase(std::remove_if(t.sends.begin(), t.sends.end(), [&](const Send& s) { return s.busId == trackId; }),
                          t.sends.end());
        }
    return true;
}

// ---------------------------------------------------------------- buses and sends

std::string addBus(Project& p, const std::string& name) { return addTrack(p, TrackKind::Bus, name); }

std::string addEffectReturn(Project& p, const std::string& effectUid) {
    const bool reverb = effectUid == kBuiltinReverb;
    const std::string id = addBus(p, reverb ? "Reverb" : "Delay");
    PluginInstance fx = makeBuiltin(effectUid, reverb ? "Ynot Reverb" : "Ynot Delay");
    fx.params["mix"] = 1.0;  // a return is all effect; the dry sound stays on the tracks
    addInsert(p, id, fx);
    return id;
}

const char* auxPresetName(AuxPreset a) {
    switch (a) {
        case AuxPreset::Empty: return "Aux";
        case AuxPreset::Reverb: return "Reverb";
        case AuxPreset::Delay: return "Delay";
        case AuxPreset::ParallelCompression: return "Parallel Comp";
        case AuxPreset::ParallelSaturation: return "Parallel Drive";
    }
    return "Aux";
}

std::string addAux(Project& p, AuxPreset preset) {
    switch (preset) {
        case AuxPreset::Reverb: return addEffectReturn(p, kBuiltinReverb);
        case AuxPreset::Delay: return addEffectReturn(p, kBuiltinDelay);
        case AuxPreset::Empty: {
            int n = 1;
            for (const auto& t : p.tracks) n += t.kind == TrackKind::Bus ? 1 : 0;
            return addBus(p, "Aux " + std::to_string(n));
        }
        case AuxPreset::ParallelCompression: {
            const std::string id = addBus(p, auxPresetName(preset));
            PluginInstance c = makeBuiltin(kBuiltinCompressor, "Ynot Compressor");
            c.params["thresholdDb"] = -32.0;  // squash hard...
            c.params["ratio"] = 8.0;
            c.params["kneeDb"] = 3.0;
            c.params["attackMs"] = 2.0;       // ...fast, so the aux is all body and sustain
            c.params["releaseMs"] = 90.0;
            c.params["makeupDb"] = 12.0;      // back up to level, then blend with the send
            c.params["mix"] = 1.0;
            addInsert(p, id, c);
            return id;
        }
        case AuxPreset::ParallelSaturation: {
            const std::string id = addBus(p, auxPresetName(preset));
            PluginInstance d = makeBuiltin(kBuiltinDistortion, "Ynot Drive");
            d.params["drive"] = 0.7;
            d.params["mode"] = 1.0;  // tube
            d.params["mix"] = 1.0;
            addInsert(p, id, d);
            return id;
        }
    }
    return {};
}

namespace {
bool isBusId(const Project& p, const std::string& id) {
    const Track* b = p.findTrack(id);
    return b && b->kind == TrackKind::Bus;
}
}  // namespace

std::string placeRecordedMidi(Track& t, MidiClip rec, MidiRecordMode mode) {
    const int64_t in = rec.startTick, out = rec.startTick + rec.lengthTick;
    if (mode == MidiRecordMode::Replace) {
        for (auto& c : t.midiClips)
            c.notes.erase(std::remove_if(c.notes.begin(), c.notes.end(),
                                         [&](const MidiNote& n) {
                                             const int64_t at = c.startTick + n.tick;
                                             return at >= in && at < out;
                                         }),
                          c.notes.end());
    }
    if (mode == MidiRecordMode::Merge)
        for (auto& c : t.midiClips)
            if (c.startTick <= in && in < c.startTick + c.lengthTick && !c.steps) {
                for (auto n : rec.notes) {
                    n.tick += rec.startTick - c.startTick;
                    c.notes.push_back(n);
                }
                c.lengthTick = std::max(c.lengthTick, out - c.startTick);
                std::sort(c.notes.begin(), c.notes.end(), [](const MidiNote& a, const MidiNote& b) { return a.tick < b.tick; });
                return c.id;
            }
    if (rec.id.empty()) rec.id = newId();
    const auto id = rec.id;
    t.midiClips.push_back(std::move(rec));
    std::sort(t.midiClips.begin(), t.midiClips.end(), [](const MidiClip& a, const MidiClip& b) { return a.startTick < b.startTick; });
    return id;
}

std::vector<std::string> placeMidiParts(Project& p, const std::vector<MidiPart>& parts, int64_t atTick,
                                        const std::string& ontoTrackId) {
    std::vector<std::string> out;
    atTick = std::max<int64_t>(0, atTick);
    const Track* onto = p.findTrack(ontoTrackId);
    const bool useOnto = onto && onto->kind == TrackKind::Instrument && parts.size() == 1;
    for (const auto& part : parts) {
        if (part.notes.empty()) continue;
        int64_t end = 0;
        for (const auto& n : part.notes) end = std::max(end, n.tick + n.lengthTick);
        const int64_t bar = std::max<int64_t>(1, p.barTicks());
        MidiClip c;
        c.id = newId();
        c.startTick = atTick;
        c.lengthTick = std::max(bar, (end + bar - 1) / bar * bar);  // whole bars
        c.notes = part.notes;
        c.controls = part.controls;
        const std::string tid = useOnto ? ontoTrackId : addTrack(p, TrackKind::Instrument, part.name.empty() ? std::string() : part.name);
        Track* t = p.findTrack(tid);
        t->midiClips.push_back(std::move(c));
        std::sort(t->midiClips.begin(), t->midiClips.end(), [](const MidiClip& a, const MidiClip& b) { return a.startTick < b.startTick; });
        out.push_back(tid);
    }
    return out;
}

std::string hardwareOutputId(int pair) { return "out:" + std::to_string(std::max(0, pair)); }

int hardwareOutputPair(const std::string& id) {
    if (id.rfind("out:", 0) != 0 || id.size() < 5) return -1;
    int n = 0;
    for (size_t i = 4; i < id.size(); ++i) {
        if (id[i] < '0' || id[i] > '9') return -1;
        n = n * 10 + (id[i] - '0');
        if (n > 255) return -1;
    }
    return n;
}

bool routesTo(const Project& p, const std::string& fromId, const std::string& busId) {
    std::vector<std::string> todo{fromId}, seen;
    while (!todo.empty()) {
        const auto id = todo.back();
        todo.pop_back();
        if (std::find(seen.begin(), seen.end(), id) != seen.end()) continue;
        seen.push_back(id);
        const Track* t = p.findTrack(id);
        if (!t) continue;
        auto visit = [&](const std::string& b) {
            if (b.empty() || !isBusId(p, b)) return false;
            if (b == busId) return true;
            todo.push_back(b);
            return false;
        };
        if (visit(t->outputBusId)) return true;
        for (const auto& s : t->sends)
            if (visit(s.busId)) return true;
    }
    return false;
}

bool wouldLoop(const Project& p, const std::string& trackId, const std::string& busId) {
    return trackId == busId || routesTo(p, busId, trackId);
}

bool setSend(Project& p, const std::string& trackId, const std::string& busId, double levelDb, bool preFader) {
    Track* t = p.findTrack(trackId);
    if (!t || !isBusId(p, busId) || wouldLoop(p, trackId, busId)) return false;
    levelDb = std::clamp(levelDb, -96.0, 12.0);
    for (auto& s : t->sends)
        if (s.busId == busId) {
            s.levelDb = levelDb;
            s.preFader = preFader;
            return true;
        }
    t->sends.push_back({busId, levelDb, preFader});
    return true;
}

bool removeSend(Project& p, const std::string& trackId, const std::string& busId) {
    Track* t = p.findTrack(trackId);
    if (!t) return false;
    const auto before = t->sends.size();
    t->sends.erase(std::remove_if(t->sends.begin(), t->sends.end(), [&](const Send& s) { return s.busId == busId; }),
                   t->sends.end());
    return t->sends.size() != before;
}

bool setTrackOutput(Project& p, const std::string& trackId, const std::string& busId) {
    Track* t = p.findTrack(trackId);
    if (!t) return false;
    if (hardwareOutputPair(busId) >= 0) {
        t->outputBusId = busId;
        return true;
    }
    if (!busId.empty() && (!isBusId(p, busId) || wouldLoop(p, trackId, busId))) return false;
    t->outputBusId = busId;
    return true;
}

bool isAudible(const Project& p, const Track& t) {
    if (t.mute) return false;
    bool anySolo = false;
    for (const auto& x : p.tracks) anySolo |= x.solo;
    if (!anySolo || t.solo) return true;
    if (t.kind == TrackKind::Bus) {
        // A bus stays on while it carries a soloed track (its group or its effect, directly or
        // through other buses).
        for (const auto& x : p.tracks)
            if (x.solo && x.id != t.id && routesTo(p, x.id, t.id)) return true;
        return false;
    }
    // Soloing a group bus plays what's routed into it.
    if (const Track* out = t.outputBusId.empty() ? nullptr : p.findTrack(t.outputBusId)) return out->solo;
    return false;
}

bool renameTrack(Project& p, const std::string& trackId, const std::string& name) {
    Track* t = p.findTrack(trackId);
    if (!t || name.empty()) return false;
    t->name = name;
    return true;
}

std::string addInsert(Project& p, const std::string& trackId, PluginInstance plugin, int index) {
    Track* t = p.findTrack(trackId);
    if (!t) return {};
    if (plugin.id.empty()) plugin.id = newId();
    const auto pos = (index < 0 || index > static_cast<int>(t->inserts.size())) ? t->inserts.end()
                                                                                 : t->inserts.begin() + index;
    std::string id = plugin.id;
    t->inserts.insert(pos, std::move(plugin));
    return id;
}

bool setInstrument(Project& p, const std::string& trackId, PluginInstance plugin) {
    Track* t = p.findTrack(trackId);
    if (!t || t->kind != TrackKind::Instrument) return false;
    if (plugin.id.empty()) plugin.id = newId();
    t->instrument = std::move(plugin);
    t->frozen = false;  // the sound changed: an old freeze no longer applies
    return true;
}

bool removePlugin(Project& p, const std::string& trackId, const std::string& pluginId) {
    Track* t = p.findTrack(trackId);
    if (!t) return false;
    if (t->instrument && t->instrument->id == pluginId) {
        t->instrument.reset();
        return true;
    }
    auto it = std::find_if(t->inserts.begin(), t->inserts.end(), [&](const PluginInstance& x) { return x.id == pluginId; });
    if (it == t->inserts.end()) return false;
    t->inserts.erase(it);
    return true;
}

bool setPluginBypassed(Project& p, const std::string& trackId, const std::string& pluginId, bool bypassed) {
    Track* t = p.findTrack(trackId);
    if (!t) return false;
    if (t->instrument && t->instrument->id == pluginId) {
        t->instrument->bypassed = bypassed;
        return true;
    }
    for (auto& x : t->inserts)
        if (x.id == pluginId) {
            x.bypassed = bypassed;
            return true;
        }
    return false;
}

bool moveInsert(Project& p, const std::string& trackId, const std::string& pluginId, int newIndex) {
    Track* t = p.findTrack(trackId);
    if (!t) return false;
    auto it = std::find_if(t->inserts.begin(), t->inserts.end(), [&](const PluginInstance& x) { return x.id == pluginId; });
    if (it == t->inserts.end()) return false;
    PluginInstance moved = *it;
    t->inserts.erase(it);
    newIndex = std::clamp(newIndex, 0, static_cast<int>(t->inserts.size()));
    t->inserts.insert(t->inserts.begin() + newIndex, moved);
    return true;
}

void History::record(const Project& before) {
    undo_.push_back(projectToJson(before));
    if (undo_.size() > limit_) undo_.erase(undo_.begin());
    redo_.clear();
}

bool History::undo(Project& current) {
    if (undo_.empty()) return false;
    redo_.push_back(projectToJson(current));
    current = projectFromJson(undo_.back());
    undo_.pop_back();
    return true;
}

bool History::redo(Project& current) {
    if (redo_.empty()) return false;
    undo_.push_back(projectToJson(current));
    current = projectFromJson(redo_.back());
    redo_.pop_back();
    return true;
}

void History::clear() {
    undo_.clear();
    redo_.clear();
}

}  // namespace ynot
