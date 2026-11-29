// ynot::PluginHost implemented with JUCE's plugin hosting.
//
// Loads builtins (via the core) plus whatever formats this platform supports:
//   macOS: AU (v2/v3) + VST3 · Windows: VST3 · iOS: AUv3 · Android: builtins only
// Formats the platform profile says are unsupported are never loaded, even if
// JUCE could (e.g. VST3 on the Linux dev host), so behaviour matches the
// compatibility reports users see.
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <map>
#include <functional>
#include <mutex>

#include "ynot/compatibility.hpp"
#include "ynot/engine.hpp"

namespace ynotapp {

class SandboxedProcessor;
// Adds the plugin formats this platform can host (VST3 on desktop, AU on Apple).
void addPluginFormats(juce::AudioPluginFormatManager& fm);

// Plugin ids that are the same on every machine (JUCE's own identifier string
// contains a file-path hash, which differs between computers).
std::string portableUid(const juce::PluginDescription& d);
std::optional<ynot::PluginFormat> ynotFormatFor(const juce::PluginDescription& d);

// Standard base64 (RFC 4648) so plugin state survives any device or service.
std::string encodeState(const juce::MemoryBlock& mb);
juce::MemoryBlock decodeState(const std::string& b64);

// Wraps any juce::AudioProcessor as a realtime-safe ynot::PluginProcessor.
class JuceProcessorAdapter : public ynot::PluginProcessor {
public:
    JuceProcessorAdapter(std::unique_ptr<juce::AudioProcessor> p, double sampleRate, int maxBlock);
    ~JuceProcessorAdapter() override;
    void process(float* left, float* right, int frames, const ynot::MidiEvent* events, int numEvents) override;
    void setParameter(const std::string& id, double normalizedValue) override;
    void reset() override;
    // Plugins that look ahead (limiters, linear-phase EQs...) report it; the engine compensates.
    int latencySamples() const override { return proc_->getLatencySamples(); }
    juce::AudioProcessor& processor() { return *proc_; }
    // (id, name) of each automatable parameter.
    std::vector<std::pair<std::string, std::string>> parameterList() const {
        std::vector<std::pair<std::string, std::string>> v;
        for (const auto& [id, param] : params_)
            if (param->isAutomatable()) v.emplace_back(id, param->getName(64).toStdString());
        return v;
    }

private:
    std::unique_ptr<juce::AudioProcessor> proc_;
    juce::AudioBuffer<float> buffer_;
    juce::MidiBuffer midi_;
    std::map<std::string, juce::AudioProcessorParameter*> params_;
};

class JucePluginHost : public ynot::PluginHost {
public:
    JucePluginHost();
    ~JucePluginHost() override;

    std::unique_ptr<ynot::PluginProcessor> load(const ynot::PluginInstance& p, double sampleRate,
                                                int maxBlock) override;
    bool isAvailable(const ynot::PluginInstance& p) const override;

    // ---- Out-of-process plugin scanning ------------------------------------------------
    // Each plugin file is inspected by a child process (this same executable started with
    // --scan-one). A plugin that crashes or hangs only takes down the child: it's recorded
    // as failed and skipped next time, and Ynot keeps running.
    enum class ScanOutcome { Found, NoPlugin, Crashed, TimedOut };
    struct ScanReport {
        int found = 0;
        int alreadyKnown = 0;
        std::vector<std::string> failed;  // "file: reason"
    };
    ScanOutcome scanOneOutOfProcess(const juce::File& executable, const juce::String& formatName,
                                    const juce::String& fileOrIdentifier, int timeoutMs, juce::String& detail);
    // Thread-safe to call from a background thread; progress(done, total, current file).
    ScanReport scanOutOfProcess(const juce::File& executable,
                                std::function<void(int, int, const juce::String&)> progress = {},
                                std::function<bool()> shouldCancel = {});
    // Child-process entry point: scans one file and writes descriptions to an XML file.
    static int runScanChild(const juce::StringArray& args);

    // Remember scan results (and failures) between launches. Device-local, never synced.
    void loadCache(const juce::File& f);
    void saveCache(const juce::File& f) const;
    void addKnownPlugin(const juce::PluginDescription& d) { known_.addType(d); }
    void addFormat(std::unique_ptr<juce::AudioPluginFormat> f) { formats_.addFormat(f.release()); }

    // What's installed here, for analyzeCompatibility().
    ynot::DeviceCatalog catalog() const;
    // Creates a project PluginInstance from a scanned plugin.
    std::optional<ynot::PluginInstance> makeInstance(const juce::PluginDescription& d) const;
    const juce::KnownPluginList& knownPlugins() const { return known_; }

    // ---- Plugin Manager ------------------------------------------------------------------
    // Extra folders scanned besides each format's standard ones (some developers install
    // elsewhere). Saved with the scan cache.
    void setExtraFolders(const juce::StringArray& folders) { extraFolders_ = folders; }
    const juce::StringArray& extraFolders() const { return extraFolders_; }
    juce::StringArray failedPlugins() const { return known_.getBlacklistedFiles(); }
    void retryFailed() { known_.clearBlacklistedFiles(); }  // scanned again next time
    void forgetAll() { known_.clear(); known_.clearBlacklistedFiles(); }  // "Rescan all"
    juce::StringArray formatNames() const;
    // Where a user's plugins of this kind go (".vst3" -> the VST3 folder, ".component" -> Audio
    // Units on a Mac); invalid if this computer doesn't use that kind.
    static juce::File userPluginFolder(const juce::File& plugin);
    // Copies a plugin file/bundle into its folder (replacing an older copy) and, on a Mac,
    // clears the download quarantine on that one plugin so it can load. Error, or "".
    static juce::String installPluginFile(const juce::File& plugin, juce::File& installedTo);
    // A developer's installer (.pkg, .dmg, .exe, .msi) rather than a plugin.
    static bool isInstaller(const juce::File& f);

    // Run third-party plugins in sandbox processes (this executable with --plugin-sandbox).
    // On by default on desktop once the executable is set.
    void setSandboxExecutable(const juce::File& exe) { sandboxExecutable_ = exe; }
    void setSandboxEnabled(bool on) { sandboxEnabled_ = on; }
    bool sandboxEnabled() const { return sandboxEnabled_; }
    // Plugins this device can load, for the browser (instruments or effects), sorted by
    // manufacturer then name.
    std::vector<juce::PluginDescription> availablePlugins(bool instruments) const;
    // Opens the plugin's own window (generic controls if it has none). Returns false for
    // builtins or plugins that aren't loaded.
    bool openEditor(const std::string& pluginInstanceId);
    // Automatable parameters of a loaded third-party plugin (id, name); empty if it isn't loaded
    // in this process (sandboxed plugins are automated by id but not listed).
    std::vector<std::pair<std::string, std::string>> pluginParameters(const std::string& pluginInstanceId);

    // Message thread: plugins that crashed (or failed to load in a sandbox) since last call.
    std::vector<juce::String> takeCrashReports();

    // Writes each live plugin's current state back into the project (before save/handoff).
    void captureState(ynot::Project& project) const;
    // Message thread, every few seconds: remembers each live plugin's state (a sampler's loaded
    // kit, a synth's patch). A plugin that has to be created again (its protected process
    // restarted, plugins reloaded) comes back with this newest state, not the last saved one.
    void snapshotStates();

private:
    juce::AudioPluginFormatManager formats_;
    juce::KnownPluginList known_;
    ynot::BuiltinPluginHost builtin_;
    // Live plugin instances, shared by successive engines so edits don't reload plugins.
    struct LiveEntry {
        std::string instanceId;
        std::weak_ptr<ynot::PluginProcessor> processor;
        SandboxedProcessor* sandbox = nullptr;  // valid while processor is alive
        std::function<bool(juce::MemoryBlock&)> getState;
        std::weak_ptr<JuceProcessorAdapter> adapter;  // in-process plugins only
    };
    std::vector<std::unique_ptr<juce::DocumentWindow>> editorWindows_;
    mutable std::mutex liveMutex_;
    std::map<std::string, LiveEntry> live_;
    std::vector<std::weak_ptr<SandboxedProcessor>> sandboxes_;
    std::vector<juce::String> crashReports_;
    juce::File sandboxExecutable_;
    bool sandboxEnabled_ = true;
    juce::StringArray extraFolders_;
    mutable std::map<std::string, std::string> lastState_;  // instance id -> newest state (base64)
};

}  // namespace ynotapp
