// Menus for quantize presets and time signatures, shared by the toolbar, the
// phone "More" menu and the clip context menu, so every entry point matches.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

#include "ynot/quantize.hpp"

namespace ynotapp {

// "120" or "92.5": tempo for buttons, menus and the ruler.
inline juce::String bpmText(double bpm) {
    return juce::String(bpm, std::abs(bpm - std::round(bpm)) < 0.05 ? 0 : 1);
}

// Presets grouped by family. `ticked` marks the current choice; `offItem` adds "Off".
inline juce::PopupMenu quantizePresetMenu(const std::string& ticked,
                                          std::function<void(const std::string& presetId)> onPick,
                                          bool offItem) {
    juce::PopupMenu m;
    if (offItem) {
        m.addItem("Off", true, ticked.empty(), [onPick] { onPick({}); });
        m.addSeparator();
    }
    struct Group {
        const char* title;
        const char* prefix;
    };
    const Group groups[] = {{"Straight", "straight-"},
                            {"Triplet", "triplet-"},
                            {"Sampler swing (MPC-style)", "mpc-"},
                            {"Drum machine shuffle", "analog-"},
                            {"Vintage drum machines", "vintage-"},
                            {"Vintage drum machines", "early-"}};
    juce::String lastTitle;
    for (const auto& grp : groups) {
        if (lastTitle != grp.title) {
            m.addSectionHeader(grp.title);
            lastTitle = grp.title;
        }
        for (const auto& p : ynot::quantizePresets())
            if (juce::String(p.id).startsWith(grp.prefix)) {
                juce::PopupMenu::Item item(p.name);
                item.setTicked(p.id == ticked);
                item.setAction([onPick, id = p.id] { onPick(id); });
                m.addItem(item);
            }
    }
    return m;
}

inline juce::PopupMenu strengthMenu(double current, std::function<void(double)> onPick) {
    juce::PopupMenu m;
    for (int pct : {100, 75, 50, 25})
        m.addItem(juce::String(pct) + "%", true, std::abs(current * 100.0 - pct) < 0.5,
                  [onPick, pct] { onPick(pct / 100.0); });
    return m;
}

inline juce::PopupMenu timeSignatureMenu(int num, int den, std::function<void(int, int)> onPick) {
    juce::PopupMenu m;
    juce::PopupMenu simple, compound, odd;
    bool listed = false;
    for (auto [n, d] : ynot::commonTimeSignatures()) {
        const bool isCompound = d >= 8 && n % 3 == 0 && n > 3;
        const bool isOdd = n == 5 || n == 7 || n == 11 || n == 15;
        auto& menu = isOdd ? odd : isCompound ? compound : simple;
        listed = listed || (n == num && d == den);
        menu.addItem(juce::String(n) + "/" + juce::String(d), true, n == num && d == den,
                     [onPick, n = n, d = d] { onPick(n, d); });
    }
    m.addSectionHeader("Simple");
    for (juce::PopupMenu::MenuItemIterator it(simple); it.next();) m.addItem(it.getItem());
    m.addSectionHeader("Compound (beats in threes)");
    for (juce::PopupMenu::MenuItemIterator it(compound); it.next();) m.addItem(it.getItem());
    m.addSectionHeader("Odd");
    for (juce::PopupMenu::MenuItemIterator it(odd); it.next();) m.addItem(it.getItem());
    m.addSeparator();
    m.addItem(listed ? juce::String("Other...") : "Other... (now " + juce::String(num) + "/" + juce::String(den) + ")", true, !listed,
              [onPick, num, den] {
                  auto* w = new juce::AlertWindow("Time Signature", "Beats per bar, and the note that gets the beat.",
                                                  juce::MessageBoxIconType::NoIcon);
                  w->addTextEditor("n", juce::String(num), "Beats per bar (1 to 32)");
                  w->addComboBox("d", {"2 (half note)", "4 (quarter note)", "8 (eighth note)", "16 (sixteenth note)"}, "Beat");
                  w->getComboBoxComponent("d")->setSelectedItemIndex(den == 2 ? 0 : den == 8 ? 2 : den == 16 ? 3 : 1);
                  w->addButton("OK", 1, juce::KeyPress(juce::KeyPress::returnKey));
                  w->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
                  w->enterModalState(true, juce::ModalCallbackFunction::create([w, onPick](int r) {
                      if (r != 1) return;
                      const int n = juce::jlimit(1, 32, w->getTextEditorContents("n").getIntValue());
                      static const int dens[] = {2, 4, 8, 16};
                      onPick(n, dens[juce::jlimit(0, 3, w->getComboBoxComponent("d")->getSelectedItemIndex())]);
                  }), true);
              });
    return m;
}

}  // namespace ynotapp
