#include "PluginSelector.h"

#include "ynot/master_suite.hpp"

#include <map>

#include "ynot/demo.hpp"
#include "ynot/drums.hpp"
#include "ynot/effects.hpp"
#include "ynot/factory.hpp"
#include "ynot/engine.hpp"
#include "ynot/pitch_correct.hpp"
#include "ynot/sampler.hpp"

namespace ynotapp {
namespace {

juce::File recentPluginsFile() {
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("Ynot")
        .getChildFile("recent-plugins.txt");
}

// One line per plugin: "builtin|uid|name" or "plugin|identifier|name".
juce::StringArray recentPlugins() {
    juce::StringArray lines;
    lines.addLines(recentPluginsFile().loadFileAsString());
    lines.removeEmptyStrings();
    return lines;
}

void rememberPlugin(const juce::String& line) {
    auto lines = recentPlugins();
    lines.removeString(line);
    lines.insert(0, line);
    while (lines.size() > 8) lines.remove(lines.size() - 1);
    recentPluginsFile().getParentDirectory().createDirectory();
    recentPluginsFile().replaceWithText(lines.joinIntoString("\n"));
}

struct Builtin {
    const char* category;
    const char* uid;
    const char* name;
    const char* params = nullptr;  // starting settings (JSON), e.g. a drum kit choice
};
const std::vector<Builtin>& builtinEffects() {
    static const std::vector<Builtin> v = [] {
        std::vector<Builtin> out = {
        {"EQ", ynot::kBuiltinEq, "Ynot EQ"},
        {"Dynamics", ynot::kBuiltinCompressor, "Ynot Compressor"},
        {"Dynamics", ynot::kBuiltinLimiter, "Ynot Limiter"},
        {"Reverb", ynot::kBuiltinReverb, "Ynot Reverb"},
        {"Delay", ynot::kBuiltinDelay, "Ynot Delay"},
        {"Pitch", ynot::kBuiltinTune, "Ynot Tune"},
        {"Filter", ynot::kBuiltinFilter, "Lowpass"},
        {"Utility", ynot::kBuiltinGain, "Gain"},
        {"Mastering", ynot::kBuiltinMasterSuite, "Ynot Master Suite"},
        };
        for (const auto& f : ynot::factoryPlugins())
            if (!f.instrument) out.push_back({f.category, f.uid, f.name});
        return out;
    }();
    return v;
}
const std::vector<Builtin>& builtinInstruments() {
    static const std::vector<Builtin> v = [] {
        std::vector<Builtin> out = {
            {"Synthesizer", ynot::kBuiltinSynth, "Ynot Synth"},
            {"Drums", ynot::kBuiltinDrums, "Ynot Drums"},
            {"Drums", ynot::kBuiltinDrums, "Ynot '80s Drum Machine", R"({"kit":1})"},
            {"Sampler", ynot::kBuiltinSampler, "Ynot Sampler"},
        };
        for (const auto& f : ynot::factoryPlugins())
            if (f.instrument) out.push_back({f.category, f.uid, f.name});
        return out;
    }();
    return v;
}

juce::String formatShort(const juce::PluginDescription& d) {
    if (d.pluginFormatName == "AudioUnit") return "AU";
    return d.pluginFormatName;  // "VST3"
}

}  // namespace

juce::String pluginCategory(const juce::PluginDescription& d) {
    const auto c = d.category.toLowerCase();
    if (d.isInstrument) {
        if (c.contains("drum")) return "Drums";
        if (c.contains("sampler")) return "Sampler";
        if (c.contains("piano") || c.contains("keys") || c.contains("organ") || c.contains("rhodes")) return "Keyboards";
        if (c.contains("bass")) return "Bass";
        return "Synthesizer";
    }
    if (c.contains("reverb")) return "Reverb";
    if (c.contains("delay") || c.contains("echo")) return "Delay";
    if (c.contains("eq")) return "EQ";
    if (c.contains("dynamic") || c.contains("compress") || c.contains("limit")) return "Dynamics";
    if (c.contains("distort") || c.contains("saturat")) return "Distortion";
    if (c.contains("modulat") || c.contains("chorus") || c.contains("flang") || c.contains("phas")) return "Modulation";
    if (c.contains("pitch")) return "Pitch";
    if (c.contains("filter")) return "Filter";
    if (c.contains("spatial") || c.contains("surround") || c.contains("imag")) return "Imaging";
    if (c.contains("analy") || c.contains("meter")) return "Metering";
    if (c.contains("tool") || c.contains("util")) return "Utility";
    return "Other";
}

juce::PopupMenu pluginSelectorMenu(JucePluginHost& host, const PluginSelectorOptions& opts,
                                   std::function<void(const ynot::PluginInstance&)> onPick) {
    juce::PopupMenu m;
    const auto installed = host.availablePlugins(opts.instruments);
    auto pickBuiltin = [onPick](const Builtin& b) {
        return [onPick, uid = juce::String(b.uid), name = juce::String(b.name), params = juce::String(b.params ? b.params : "")] {
            rememberPlugin("builtin|" + uid + "|" + name);
            auto inst = ynot::makeBuiltin(uid.toStdString(), name.toStdString());
            if (params.isNotEmpty()) inst.params = ynot::Json::parse(params.toStdString());
            onPick(inst);
        };
    };
    auto pickInstalled = [&host, onPick](const juce::PluginDescription& d) {
        return [&host, onPick, d] {
            if (auto inst = host.makeInstance(d)) {
                rememberPlugin("plugin|" + d.createIdentifierString() + "|" + d.name);
                onPick(*inst);
            }
        };
    };

    if (opts.offerNone) {
        m.addItem("No Plug-in", opts.onNone != nullptr, false, [f = opts.onNone] { if (f) f(); });
        m.addSeparator();
    }

    // Recently used (the ones still available here).
    juce::PopupMenu recent;
    const auto& builtins = opts.instruments ? builtinInstruments() : builtinEffects();
    for (const auto& line : recentPlugins()) {
        juce::StringArray parts;
        parts.addTokens(line, "|", {});
        if (parts.size() < 3) continue;
        if (parts[0] == "builtin") {
            for (const auto& b : builtins)
                if (parts[1] == b.uid && parts[2] == b.name) recent.addItem(b.name, pickBuiltin(b));
        } else {
            for (const auto& d : installed)
                if (d.createIdentifierString() == parts[1])
                    recent.addItem(d.name + "  (" + formatShort(d) + ")", pickInstalled(d));
        }
    }
    if (recent.getNumItems() > 0) {
        m.addSubMenu("Recent", recent);
        m.addSeparator();
    }

    // Built-ins by category; installed plugins that share a category appear in the same submenu.
    std::map<juce::String, juce::PopupMenu> byCategory;
    std::vector<juce::String> order;
    auto categoryMenu = [&](const juce::String& c) -> juce::PopupMenu& {
        if (!byCategory.count(c)) order.push_back(c);
        return byCategory[c];
    };
    for (const auto& b : builtins) categoryMenu(b.category).addItem(b.name, pickBuiltin(b));
    for (const auto& d : installed) {
        auto& sub = categoryMenu(pluginCategory(d));
        sub.addItem(d.name + "  (" + d.manufacturerName + ", " + formatShort(d) + ")", pickInstalled(d));
    }
    m.addSectionHeader(opts.instruments ? "Instruments" : "Effects");
    for (const auto& c : order) m.addSubMenu(c, byCategory[c]);

    // Installed plugins by format, then manufacturer.
    m.addSeparator();
    std::map<juce::String, std::map<juce::String, juce::PopupMenu>> byFormat;
    for (const auto& d : installed) {
        const auto maker = d.manufacturerName.isEmpty() ? juce::String("Other") : d.manufacturerName;
        byFormat[formatShort(d) == "AU" ? "Audio Units" : formatShort(d)][maker].addItem(d.name, pickInstalled(d));
    }
    if (byFormat.empty()) {
        m.addItem("No other plugins found yet: File > Plugins > Scan for plugins", false, false, [] {});
    } else {
        for (auto& [format, makers] : byFormat) {
            juce::PopupMenu sub;
            for (auto& [maker, items] : makers) sub.addSubMenu(maker, items);
            m.addSubMenu(format, sub);
        }
    }
    return m;
}

}  // namespace ynotapp
