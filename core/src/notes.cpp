#include "ynot/notes.hpp"

#include <algorithm>
#include <numeric>
#include <cstdint>
#include <limits>
#include <set>

namespace ynot {

namespace {

// Sorts the clip's notes and returns where the notes that were at `tracked` ended up.
std::vector<int> resort(MidiClip& c, const std::vector<int>& tracked) {
    std::vector<int> order(c.notes.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        const auto& x = c.notes[static_cast<size_t>(a)];
        const auto& y = c.notes[static_cast<size_t>(b)];
        return x.tick != y.tick ? x.tick < y.tick : x.pitch < y.pitch;
    });
    std::vector<int> where(order.size());
    std::vector<MidiNote> sorted;
    for (size_t i = 0; i < order.size(); ++i) {
        where[static_cast<size_t>(order[i])] = static_cast<int>(i);
        sorted.push_back(c.notes[static_cast<size_t>(order[i])]);
    }
    c.notes = std::move(sorted);
    std::vector<int> out;
    for (int t : tracked)
        if (t >= 0 && t < static_cast<int>(where.size())) out.push_back(where[static_cast<size_t>(t)]);
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<int> valid(const MidiClip& c, const std::vector<int>& idx) {
    std::set<int> s;
    for (int i : idx)
        if (i >= 0 && i < static_cast<int>(c.notes.size())) s.insert(i);
    return {s.begin(), s.end()};
}

void growToFit(const Project& p, MidiClip& c) {
    int64_t end = c.lengthTick;
    for (const auto& n : c.notes) end = std::max(end, n.tick + n.lengthTick);
    if (end > c.lengthTick) {
        const int64_t bar = std::max<int64_t>(1, p.barTicks());
        c.lengthTick = (end + bar - 1) / bar * bar;
    }
}

}  // namespace

MidiClip* findMidiClip(Project& p, const std::string& trackId, const std::string& clipId) {
    Track* t = p.findTrack(trackId);
    if (!t) return nullptr;
    for (auto& c : t->midiClips)
        if (c.id == clipId) return &c;
    return nullptr;
}

const MidiClip* findMidiClip(const Project& p, const std::string& trackId, const std::string& clipId) {
    return findMidiClip(const_cast<Project&>(p), trackId, clipId);
}

std::vector<int> addNotes(Project& p, const std::string& trackId, const std::string& clipId, const std::vector<MidiNote>& notes) {
    MidiClip* c = findMidiClip(p, trackId, clipId);
    if (!c) return {};
    std::vector<int> added;
    for (auto n : notes) {
        n.tick = std::max<int64_t>(0, n.tick);
        n.lengthTick = std::max<int64_t>(1, n.lengthTick);
        n.pitch = std::clamp(n.pitch, 0, 127);
        n.velocity = std::clamp(n.velocity, 1, 127);
        added.push_back(static_cast<int>(c->notes.size()));
        c->notes.push_back(n);
    }
    growToFit(p, *c);
    return resort(*c, added);
}

bool deleteNotes(Project& p, const std::string& trackId, const std::string& clipId, const std::vector<int>& indices) {
    MidiClip* c = findMidiClip(p, trackId, clipId);
    if (!c) return false;
    const auto idx = valid(*c, indices);
    for (auto it = idx.rbegin(); it != idx.rend(); ++it) c->notes.erase(c->notes.begin() + *it);
    return !idx.empty();
}

std::vector<int> moveNotes(Project& p, const std::string& trackId, const std::string& clipId, const std::vector<int>& indices,
                           int64_t dt, int dp) {
    MidiClip* c = findMidiClip(p, trackId, clipId);
    if (!c) return {};
    const auto idx = valid(*c, indices);
    if (idx.empty()) return {};
    // Limit the move so every note stays in range (the group keeps its shape).
    int64_t minTick = std::numeric_limits<int64_t>::max();
    int lo = 127, hi = 0;
    for (int i : idx) {
        const auto& n = c->notes[static_cast<size_t>(i)];
        minTick = std::min(minTick, n.tick);
        lo = std::min(lo, n.pitch);
        hi = std::max(hi, n.pitch);
    }
    dt = std::max(dt, -minTick);
    dp = std::clamp(dp, -lo, 127 - hi);
    for (int i : idx) {
        auto& n = c->notes[static_cast<size_t>(i)];
        n.tick += dt;
        n.pitch += dp;
    }
    growToFit(p, *c);
    return resort(*c, idx);
}

std::vector<int> resizeNotes(Project& p, const std::string& trackId, const std::string& clipId, const std::vector<int>& indices,
                             int64_t d, bool fromStart, int64_t minTicks) {
    MidiClip* c = findMidiClip(p, trackId, clipId);
    if (!c) return {};
    const auto idx = valid(*c, indices);
    for (int i : idx) {
        auto& n = c->notes[static_cast<size_t>(i)];
        if (fromStart) {
            const int64_t end = n.tick + n.lengthTick;
            n.tick = std::clamp<int64_t>(n.tick + d, 0, end - minTicks);
            n.lengthTick = end - n.tick;
        } else {
            n.lengthTick = std::max(minTicks, n.lengthTick + d);
        }
    }
    growToFit(p, *c);
    return resort(*c, idx);
}

std::vector<int> setNoteVelocity(Project& p, const std::string& trackId, const std::string& clipId,
                                 const std::vector<int>& indices, int velocity) {
    MidiClip* c = findMidiClip(p, trackId, clipId);
    if (!c) return {};
    const auto idx = valid(*c, indices);
    for (int i : idx) c->notes[static_cast<size_t>(i)].velocity = std::clamp(velocity, 1, 127);
    return idx;
}

std::vector<int> offsetNoteVelocity(Project& p, const std::string& trackId, const std::string& clipId,
                                    const std::vector<int>& indices, int delta) {
    MidiClip* c = findMidiClip(p, trackId, clipId);
    if (!c) return {};
    const auto idx = valid(*c, indices);
    for (int i : idx) {
        auto& v = c->notes[static_cast<size_t>(i)].velocity;
        v = std::clamp(v + delta, 1, 127);
    }
    return idx;
}

std::vector<int> quantizeNotes(Project& p, const std::string& trackId, const std::string& clipId,
                               const std::vector<int>& indices, const QuantizeSettings& q) {
    MidiClip* c = findMidiClip(p, trackId, clipId);
    if (!c) return {};
    const auto idx = valid(*c, indices);
    for (int i : idx) {
        auto& n = c->notes[static_cast<size_t>(i)];
        // Song position, so the grid lines up with the song's bars wherever the clip starts.
        const int64_t songTick = c->startTick + n.tick;
        const int64_t target = quantizeTick(songTick, q) - c->startTick;
        const int64_t end = n.tick + n.lengthTick;
        n.tick = std::max<int64_t>(0, target);
        if (q.quantizeLengths) {
            const int64_t qEnd = quantizeTick(c->startTick + end, q) - c->startTick;
            n.lengthTick = std::max<int64_t>(q.gridTicks / 2, qEnd - n.tick);
        }
    }
    return resort(*c, idx);
}

std::vector<int> duplicateNotes(Project& p, const std::string& trackId, const std::string& clipId,
                                const std::vector<int>& indices, int64_t span) {
    MidiClip* c = findMidiClip(p, trackId, clipId);
    if (!c) return {};
    const auto idx = valid(*c, indices);
    if (idx.empty()) return {};
    int64_t from = std::numeric_limits<int64_t>::max(), to = 0;
    for (int i : idx) {
        const auto& n = c->notes[static_cast<size_t>(i)];
        from = std::min(from, n.tick);
        to = std::max(to, n.tick + n.lengthTick);
    }
    if (span <= 0) {
        // Whole beats, so a one-bar phrase lands on the next bar.
        const int64_t beat = std::max<int64_t>(1, p.beatTicks());
        span = std::max<int64_t>(beat, (to - from + beat - 1) / beat * beat);
    }
    std::vector<MidiNote> copies;
    for (int i : idx) {
        auto n = c->notes[static_cast<size_t>(i)];
        n.tick += span;
        copies.push_back(n);
    }
    return addNotes(p, trackId, clipId, copies);
}

std::vector<MidiNote> copyNotes(const Project& p, const std::string& trackId, const std::string& clipId,
                                const std::vector<int>& indices) {
    const MidiClip* c = findMidiClip(p, trackId, clipId);
    if (!c) return {};
    const auto idx = valid(*c, indices);
    std::vector<MidiNote> out;
    int64_t first = std::numeric_limits<int64_t>::max();
    for (int i : idx) first = std::min(first, c->notes[static_cast<size_t>(i)].tick);
    for (int i : idx) {
        auto n = c->notes[static_cast<size_t>(i)];
        n.tick -= first;
        out.push_back(n);
    }
    return out;
}

std::vector<int> pasteNotes(Project& p, const std::string& trackId, const std::string& clipId,
                            const std::vector<MidiNote>& clipboard, int64_t atTick) {
    std::vector<MidiNote> notes;
    for (auto n : clipboard) {
        n.tick += atTick;
        notes.push_back(n);
    }
    return addNotes(p, trackId, clipId, notes);
}

std::vector<int> notesInRect(const MidiClip& c, int64_t fromTick, int64_t toTick, int lowPitch, int highPitch) {
    std::vector<int> out;
    if (fromTick > toTick) std::swap(fromTick, toTick);
    if (lowPitch > highPitch) std::swap(lowPitch, highPitch);
    for (size_t i = 0; i < c.notes.size(); ++i) {
        const auto& n = c.notes[i];
        // Touching the box counts (Logic-style rubber band).
        if (n.tick < toTick && n.tick + n.lengthTick > fromTick && n.pitch >= lowPitch && n.pitch <= highPitch)
            out.push_back(static_cast<int>(i));
    }
    return out;
}

std::vector<int> legatoNotes(Project& p, const std::string& trackId, const std::string& clipId, const std::vector<int>& indices) {
    MidiClip* c = findMidiClip(p, trackId, clipId);
    if (!c) return {};
    const auto idx = valid(*c, indices);
    for (size_t k = 0; k + 1 < idx.size(); ++k) {
        auto& n = c->notes[static_cast<size_t>(idx[k])];
        // The next selected note that starts later.
        for (size_t j = k + 1; j < idx.size(); ++j) {
            const auto& m = c->notes[static_cast<size_t>(idx[j])];
            if (m.tick > n.tick) {
                n.lengthTick = m.tick - n.tick;
                break;
            }
        }
    }
    return resort(*c, idx);
}

}  // namespace ynot
