#include "ynot/markers.hpp"

#include <algorithm>

#include "ynot/edit.hpp"

namespace ynot {

namespace {
void sortMarkers(Project& p) {
    std::stable_sort(p.markers.begin(), p.markers.end(), [](const Marker& a, const Marker& b) { return a.tick < b.tick; });
}
Marker* findMut(Project& p, const std::string& id) {
    for (auto& m : p.markers)
        if (m.id == id) return &m;
    return nullptr;
}
int64_t endOfSong(const Project& p) {
    int64_t e = 0;
    for (const auto& t : p.tracks) {
        for (const auto& c : t.audioClips) e = std::max(e, c.startTick + c.lengthTick);
        for (const auto& c : t.midiClips) e = std::max(e, c.startTick + c.lengthTick);
    }
    return e;
}
}  // namespace

std::string addMarker(Project& p, int64_t tick, const std::string& name, int64_t lengthTick) {
    Marker m;
    m.id = newId();
    m.tick = std::max<int64_t>(0, tick);
    m.lengthTick = std::max<int64_t>(0, lengthTick);
    m.name = name.empty() ? "Marker " + std::to_string(p.markers.size() + 1) : name;
    p.markers.push_back(m);
    sortMarkers(p);
    return m.id;
}

bool removeMarker(Project& p, const std::string& id) {
    const auto before = p.markers.size();
    p.markers.erase(std::remove_if(p.markers.begin(), p.markers.end(), [&](const Marker& m) { return m.id == id; }), p.markers.end());
    return p.markers.size() != before;
}

bool renameMarker(Project& p, const std::string& id, const std::string& name) {
    auto* m = findMut(p, id);
    if (!m || name.empty()) return false;
    m->name = name;
    return true;
}

bool moveMarker(Project& p, const std::string& id, int64_t tick) {
    auto* m = findMut(p, id);
    if (!m) return false;
    m->tick = std::max<int64_t>(0, tick);
    sortMarkers(p);
    return true;
}

bool setMarkerLength(Project& p, const std::string& id, int64_t lengthTick) {
    auto* m = findMut(p, id);
    if (!m) return false;
    m->lengthTick = std::max<int64_t>(0, lengthTick);
    return true;
}

const Marker* findMarker(const Project& p, const std::string& id) {
    for (const auto& m : p.markers)
        if (m.id == id) return &m;
    return nullptr;
}

const Marker* markerAt(const Project& p, int64_t tick) {
    const Marker* best = nullptr;
    for (const auto& m : p.markers)
        if (m.tick <= tick) best = &m;
    return best;
}

std::optional<int64_t> nextMarkerTick(const Project& p, int64_t tick) {
    for (const auto& m : p.markers)
        if (m.tick > tick) return m.tick;
    return std::nullopt;
}

std::optional<int64_t> previousMarkerTick(const Project& p, int64_t tick) {
    std::optional<int64_t> best;
    for (const auto& m : p.markers)
        if (m.tick < tick) best = m.tick;
    return best;
}

const std::vector<std::string>& sectionNames() {
    static const std::vector<std::string> n{"Intro", "Verse", "Pre-Chorus", "Chorus", "Hook", "Post-Chorus",
                                            "Bridge", "Breakdown", "Build-up", "Drop", "Solo", "Outro"};
    return n;
}

bool isSection(const Marker& m) { return m.lengthTick > 0; }

std::string addSection(Project& p, const std::string& name, int64_t tick, int64_t lengthTick) {
    if (lengthTick <= 0) lengthTick = 8 * p.barTicks();
    if (tick < 0) {
        tick = 0;
        for (const auto& m : p.markers)
            if (isSection(m)) tick = std::max(tick, m.tick + m.lengthTick);
    }
    return addMarker(p, tick, name.empty() ? "Section" : name, lengthTick);
}

int autoSections(Project& p, int barsEach) {
    const int64_t len = std::max(1, barsEach) * p.barTicks();
    const int64_t end = endOfSong(p);
    if (end <= 0) return 0;
    static const char* plan[] = {"Intro", "Verse", "Chorus", "Verse", "Chorus", "Bridge", "Chorus", "Outro"};
    int n = 0;
    p.markers.erase(std::remove_if(p.markers.begin(), p.markers.end(), [](const Marker& m) { return isSection(m); }), p.markers.end());
    const int count = static_cast<int>((end + len - 1) / len);
    for (int i = 0; i < count; ++i) {
        std::string name = i == count - 1 && count > 1 ? "Outro" : plan[std::min(i, 7)];
        if (i >= 8 && i < count - 1) name = (i % 2) ? "Verse" : "Chorus";
        addMarker(p, i * len, name, len);
        ++n;
    }
    return n;
}

void splitAllAt(Project& p, int64_t tick) {
    for (auto& t : p.tracks) {
        std::vector<std::string> cut;
        for (const auto& c : t.audioClips)
            if (c.startTick < tick && c.startTick + c.lengthTick > tick) cut.push_back(c.id);
        for (const auto& c : t.midiClips)
            if (c.startTick < tick && c.startTick + c.lengthTick > tick) cut.push_back(c.id);
        for (const auto& id : cut) splitClip(p, t.id, id, tick);
    }
}

bool insertTime(Project& p, int64_t at, int64_t length) {
    if (length <= 0 || at < 0) return false;
    splitAllAt(p, at);
    for (auto& t : p.tracks) {
        for (auto& c : t.audioClips)
            if (c.startTick >= at) c.startTick += length;
        for (auto& c : t.midiClips)
            if (c.startTick >= at) c.startTick += length;
        for (auto& lane : t.automation)
            for (auto& pt : lane.points)
                if (pt.tick >= at) pt.tick += length;
    }
    for (auto& m : p.markers) {
        if (m.tick >= at) m.tick += length;
        else if (isSection(m) && m.tick + m.lengthTick > at) m.lengthTick += length;  // opened inside it
    }
    for (auto& tc : p.tempoChanges)
        if (tc.tick >= at) tc.tick += length;
    if (p.loop.startTick >= at) {
        p.loop.startTick += length;
        p.loop.endTick += length;
    } else if (p.loop.endTick > at) {
        p.loop.endTick += length;
    }
    return true;
}

bool removeTime(Project& p, int64_t from, int64_t to) {
    if (to <= from || from < 0) return false;
    const int64_t len = to - from;
    splitAllAt(p, from);
    splitAllAt(p, to);
    std::vector<ClipRef> gone;
    for (auto& t : p.tracks) {
        for (const auto& c : t.audioClips)
            if (c.startTick >= from && c.startTick < to) gone.push_back({t.id, c.id});
        for (const auto& c : t.midiClips)
            if (c.startTick >= from && c.startTick < to) gone.push_back({t.id, c.id});
    }
    deleteClips(p, gone);
    for (auto& t : p.tracks) {
        for (auto& c : t.audioClips)
            if (c.startTick >= to) c.startTick -= len;
        for (auto& c : t.midiClips)
            if (c.startTick >= to) c.startTick -= len;
        for (auto& lane : t.automation) {
            lane.points.erase(std::remove_if(lane.points.begin(), lane.points.end(),
                                             [&](const AutomationPoint& pt) { return pt.tick >= from && pt.tick < to; }),
                              lane.points.end());
            for (auto& pt : lane.points)
                if (pt.tick >= to) pt.tick -= len;
        }
    }
    p.markers.erase(std::remove_if(p.markers.begin(), p.markers.end(), [&](const Marker& m) { return m.tick >= from && m.tick < to; }),
                    p.markers.end());
    for (auto& m : p.markers) {
        if (m.tick >= to) m.tick -= len;
        else if (isSection(m) && m.tick + m.lengthTick > from)  // a section the cut overlaps gets shorter
            m.lengthTick = std::max<int64_t>(0, m.lengthTick - (std::min(to, m.tick + m.lengthTick) - from));
    }
    p.tempoChanges.erase(std::remove_if(p.tempoChanges.begin(), p.tempoChanges.end(),
                                        [&](const TempoChange& tc) { return tc.tick >= from && tc.tick < to; }),
                         p.tempoChanges.end());
    for (auto& tc : p.tempoChanges)
        if (tc.tick >= to) tc.tick -= len;
    auto shiftTick = [&](int64_t x) { return x >= to ? x - len : x > from ? from : x; };
    p.loop.startTick = shiftTick(p.loop.startTick);
    p.loop.endTick = shiftTick(p.loop.endTick);
    if (!p.loop.valid()) p.loop.enabled = false;
    return true;
}

std::optional<std::string> copySection(Project& p, const std::string& sectionId, int64_t toTick) {
    const Marker* sec = findMarker(p, sectionId);
    if (!sec || !isSection(*sec)) return std::nullopt;
    const Marker section = *sec;
    const int64_t from = section.tick, len = section.lengthTick, to = std::max<int64_t>(0, toTick);
    splitAllAt(p, from);
    splitAllAt(p, from + len);
    // What's inside, as it is now.
    struct Item {
        std::string trackId;
        std::optional<AudioClip> audio;
        std::optional<MidiClip> midi;
    };
    std::vector<Item> items;
    struct Pt {
        std::string trackId, target;
        AutomationPoint pt;
    };
    std::vector<Pt> points;
    for (const auto& t : p.tracks) {
        for (const auto& c : t.audioClips)
            if (c.startTick >= from && c.startTick < from + len) items.push_back({t.id, c, std::nullopt});
        for (const auto& c : t.midiClips)
            if (c.startTick >= from && c.startTick < from + len) items.push_back({t.id, std::nullopt, c});
        for (const auto& lane : t.automation)
            for (const auto& pt : lane.points)
                if (pt.tick >= from && pt.tick < from + len) points.push_back({t.id, lane.target, pt});
    }
    std::vector<Marker> inner;
    for (const auto& m : p.markers)
        if (m.id != sectionId && m.tick >= from && m.tick < from + len && !isSection(m)) inner.push_back(m);
    insertTime(p, to, len);
    const int64_t delta = to - from;
    for (auto& it : items) {
        Track* t = p.findTrack(it.trackId);
        if (!t) continue;
        if (it.audio) {
            auto c = *it.audio;
            c.id = newId();
            c.startTick += delta;
            t->audioClips.push_back(c);
        } else if (it.midi) {
            auto c = *it.midi;
            c.id = newId();
            c.startTick += delta;
            t->midiClips.push_back(c);
        }
    }
    for (const auto& pt : points)
        if (Track* t = p.findTrack(pt.trackId))
            for (auto& lane : t->automation)
                if (lane.target == pt.target) {
                    auto q = pt.pt;
                    q.tick += delta;
                    lane.points.push_back(q);
                    std::stable_sort(lane.points.begin(), lane.points.end(),
                                     [](const AutomationPoint& a, const AutomationPoint& b) { return a.tick < b.tick; });
                }
    for (auto m : inner) {
        m.id = newId();
        m.tick += delta;
        p.markers.push_back(m);
    }
    Marker copy = section;
    copy.id = newId();
    copy.tick = to;
    p.markers.push_back(copy);
    sortMarkers(p);
    return copy.id;
}

bool moveSection(Project& p, const std::string& sectionId, int64_t toTick) {
    const Marker* sec = findMarker(p, sectionId);
    if (!sec || !isSection(*sec)) return false;
    const int64_t from = sec->tick, len = sec->lengthTick;
    toTick = std::max<int64_t>(0, toTick);
    if (toTick >= from && toTick <= from + len) return false;  // dropped onto itself
    const std::string name = sec->name;
    if (!copySection(p, sectionId, toTick)) return false;
    // The original: still at `from`, unless the copy went in before it.
    const int64_t origin = toTick <= from ? from + len : from;
    removeTime(p, origin, origin + len);
    return true;
}

bool deleteSection(Project& p, const std::string& sectionId) {
    const Marker* sec = findMarker(p, sectionId);
    if (!sec || !isSection(*sec)) return false;
    const int64_t from = sec->tick, to = sec->tick + sec->lengthTick;
    return removeTime(p, from, to);
}

std::optional<std::string> duplicateSection(Project& p, const std::string& sectionId) {
    const Marker* sec = findMarker(p, sectionId);
    if (!sec || !isSection(*sec)) return std::nullopt;
    return copySection(p, sectionId, sec->tick + sec->lengthTick);
}

}  // namespace ynot
