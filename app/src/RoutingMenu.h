// Track routing menus (sends to buses, output to master or a group), shared by the
// arrangement's track menu and the mixer.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "Session.h"
#include "ynot/edit.hpp"
#include "ynot/effects.hpp"

namespace ynotapp {

// Adds "Sends" and "Output" submenus for `track` (not a bus) to `m`.
inline void addRoutingItems(juce::PopupMenu& m, Session& session, const ynot::Track& track) {
    // Routing: sends to effect returns, and the output (master or a group bus).
    std::vector<const ynot::Track*> buses;
    for (const auto* t2 : session.project().orderedTracks())
        if (t2->kind == ynot::TrackKind::Bus) buses.push_back(t2);
    juce::PopupMenu sends, output;
    for (const auto* b : buses) {
        double level = 1;  // 1 = no send
        for (const auto& snd : track.sends)
            if (snd.busId == b->id) level = snd.levelDb;
        juce::PopupMenu lv;
        for (double db : {-24.0, -18.0, -12.0, -6.0, 0.0})
            lv.addItem(juce::String(static_cast<int>(db)) + " dB", true, std::abs(level - db) < 0.01,
                       [&session, tid = track.id, bid = b->id, db] {
                           session.edit([&](ynot::Project& p) { ynot::setSend(p, tid, bid, db); });
                       });
        lv.addSeparator();
        lv.addItem("No send", level < 0.5, false, [&session, tid = track.id, bid = b->id] {
            session.edit([&](ynot::Project& p) { ynot::removeSend(p, tid, bid); });
        });
        sends.addSubMenu(juce::String(b->name) + (level < 0.5 ? "  (" + juce::String(juce::roundToInt(level)) + " dB)" : juce::String()), lv);
        output.addItem(b->name, true, track.outputBusId == b->id, [&session, tid = track.id, bid = b->id] {
            session.edit([&](ynot::Project& p) { ynot::setTrackOutput(p, tid, bid); });
        });
    }
    if (!buses.empty()) sends.addSeparator();
    sends.addSectionHeader("New Aux + send");
    for (auto preset : {ynot::AuxPreset::Reverb, ynot::AuxPreset::Delay, ynot::AuxPreset::ParallelCompression,
                        ynot::AuxPreset::ParallelSaturation, ynot::AuxPreset::Empty})
        sends.addItem(juce::String(ynot::auxPresetName(preset)) + (preset == ynot::AuxPreset::Empty ? "" : " Aux"),
                      [&session, tid = track.id, preset] {
                          session.edit([&](ynot::Project& p) { ynot::setSend(p, tid, ynot::addAux(p, preset), -12); });
                      });
    m.addSubMenu("Sends" + (track.sends.empty() ? juce::String() : " (" + juce::String(static_cast<int>(track.sends.size())) + ")"), sends);
    output.addSeparator();
    output.addItem("Master", true, track.outputBusId.empty(), [&session, tid = track.id] {
        session.edit([&](ynot::Project& p) { ynot::setTrackOutput(p, tid, {}); });
    });
    m.addSubMenu("Output", output);
}

// Where a track's sound goes, for labels: "Master" or the bus name.
inline juce::String outputName(const Session& session, const ynot::Track& t) {
    if (t.kind == ynot::TrackKind::Bus) return "Master";
    const auto* b = session.project().findTrack(t.outputBusId);
    return b ? juce::String(b->name) : juce::String("Master");
}

}  // namespace ynotapp
