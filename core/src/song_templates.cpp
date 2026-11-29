#include "ynot/song_templates.hpp"

#include <algorithm>

#include "ynot/demo.hpp"
#include "ynot/drums.hpp"
#include "ynot/edit.hpp"
#include "ynot/engine.hpp"
#include "ynot/factory.hpp"
#include "ynot/sampler.hpp"

namespace ynot {

const std::vector<SongTemplate>& songTemplates() {
    static const std::vector<SongTemplate> t = {
        {"empty", "Empty Project", "No tracks: add exactly the audio and instrument tracks you want."},
        {"basic", "Basic", "One audio track and one software instrument."},
        {"beat", "Beat Making", "Drums with a pattern ready, 808-style bass, keys and a sampler for chops (90 BPM)."},
        {"songwriter", "Songwriter", "Vocal and guitar audio tracks, piano, plus a reverb aux for the vocal."},
        {"band", "Band Recording", "Eight audio tracks for live instruments and vocals."},
        {"podcast", "Voice / Podcast", "Two voice tracks and a music bed."},
    };
    return t;
}

std::vector<std::pair<std::string, std::string>> newTrackInstruments() {
    std::vector<std::pair<std::string, std::string>> v = {{kBuiltinSynth, "Ynot Synth"},
                                                          {kBuiltinDrums, "Ynot Drums"},
                                                          {kBuiltinSampler, "Ynot Sampler"}};
    for (const auto& f : factoryPlugins())
        if (f.instrument) v.emplace_back(f.uid, f.name);
    return v;
}

namespace {
std::string instrumentName(const std::string& uid) {
    for (const auto& [u, n] : newTrackInstruments())
        if (u == uid) return n;
    return "Ynot Synth";
}
// "Ynot Electric Piano" -> "Electric Piano".
std::string trackNameFor(const std::string& uid) {
    std::string n = instrumentName(uid);
    if (n.rfind("Ynot ", 0) == 0) n = n.substr(5);
    if (uid == kBuiltinSynth) n = "Synth";
    return n;
}
}  // namespace

std::vector<std::string> addNewTracks(Project& p, TrackKind kind, int count, const std::string& instrumentUid,
                                      const std::string& afterTrackId) {
    std::vector<std::string> ids;
    count = std::clamp(count, 0, 64);
    const std::string uid = instrumentUid.empty() ? std::string(kBuiltinSynth) : instrumentUid;
    for (int i = 0; i < count; ++i) {
        std::string id;
        if (kind == TrackKind::Instrument) {
            int same = 0;
            for (const auto& t : p.tracks)
                if (t.instrument && t.instrument->uid == uid) ++same;
            const std::string base = trackNameFor(uid);
            id = addTrack(p, TrackKind::Instrument, same == 0 ? base : base + " " + std::to_string(same + 1));
            auto inst = makeBuiltin(uid, instrumentName(uid));
            inst.id = newId();
            p.findTrack(id)->instrument = inst;
            if (uid == kBuiltinDrums) addPatternClip(p, id, 0, 1);
        } else {
            id = addTrack(p, kind);
        }
        ids.push_back(id);
    }
    // Place them just below a track, keeping the rest in order.
    if (!afterTrackId.empty() && p.findTrack(afterTrackId) && !ids.empty()) {
        std::vector<std::string> order;
        for (const auto* t : p.orderedTracks())
            if (std::find(ids.begin(), ids.end(), t->id) == ids.end()) {
                order.push_back(t->id);
                if (t->id == afterTrackId) order.insert(order.end(), ids.begin(), ids.end());
            }
        for (size_t i = 0; i < order.size(); ++i) p.findTrack(order[i])->order = static_cast<double>(i);
    }
    return ids;
}

void applySongTemplate(Project& p, const std::string& id) {
    auto named = [&](TrackKind k, const std::string& name) { return addTrack(p, k, name); };
    auto inst = [&](const std::string& uid, const std::string& name) {
        auto ids = addNewTracks(p, TrackKind::Instrument, 1, uid);
        p.findTrack(ids[0])->name = name;
        return ids[0];
    };
    if (id == "empty") return;
    if (id == "beat") {
        p.tempoBpm = 90;
        inst(kBuiltinDrums, "Drums");
        inst(kBuiltinBass, "808 Bass");
        inst(kBuiltinKeys, "Keys");
        inst(kBuiltinSampler, "Chops");
        named(TrackKind::Audio, "Vocals");
        return;
    }
    if (id == "songwriter") {
        const auto vox = named(TrackKind::Audio, "Vocal");
        named(TrackKind::Audio, "Guitar");
        inst(kBuiltinKeys, "Piano");
        const auto verb = addAux(p, AuxPreset::Reverb);
        setSend(p, vox, verb, -14.0, false);
        return;
    }
    if (id == "band") {
        for (const char* n : {"Kick", "Snare", "Overheads", "Bass", "Guitar 1", "Guitar 2", "Keys", "Vocal"})
            named(TrackKind::Audio, n);
        return;
    }
    if (id == "podcast") {
        named(TrackKind::Audio, "Host");
        named(TrackKind::Audio, "Guest");
        named(TrackKind::Audio, "Music Bed");
        return;
    }
    named(TrackKind::Audio, "Audio 1");  // basic
    named(TrackKind::Instrument, "Instrument 1");
}

}  // namespace ynot
