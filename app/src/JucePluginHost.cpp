#include "JucePluginHost.h"

#include "PluginSandbox.h"

#include "ynot/platform.hpp"

namespace ynotapp {

std::string portableUid(const juce::PluginDescription& d) {
    // uniqueId is the VST3 class-id hash / AU component code: stable across machines.
    return juce::String::toHexString(d.uniqueId).paddedLeft('0', 8).toStdString() + ":" +
           d.manufacturerName.toStdString() + ":" + d.name.toStdString();
}

std::optional<ynot::PluginFormat> ynotFormatFor(const juce::PluginDescription& d) {
    if (d.pluginFormatName == "VST3") return ynot::PluginFormat::VST3;
    if (d.pluginFormatName == "AudioUnit") {
        // On iOS every Audio Unit is an AUv3 extension. On macOS JUCE scans v2 and v3
        // components together; they're recorded as AU (v2), which is conservative: a
        // macOS AUv3 that also exists on iOS is reported as unavailable there.
        return ynot::currentPlatform() == ynot::Platform::IOS ? ynot::PluginFormat::AUv3
                                                              : ynot::PluginFormat::AudioUnit;
    }
    return std::nullopt;
}

std::string encodeState(const juce::MemoryBlock& mb) {
    return juce::Base64::toBase64(mb.getData(), mb.getSize()).toStdString();
}

juce::MemoryBlock decodeState(const std::string& b64) {
    juce::MemoryOutputStream out;
    if (!b64.empty()) juce::Base64::convertFromBase64(out, juce::String(b64));
    return out.getMemoryBlock();
}

// ---------------------------------------------------------------- adapter

JuceProcessorAdapter::JuceProcessorAdapter(std::unique_ptr<juce::AudioProcessor> p, double sr, int maxBlock)
    : proc_(std::move(p)) {
    proc_->enableAllBuses();
    const int channels = std::max({2, proc_->getTotalNumInputChannels(), proc_->getTotalNumOutputChannels()});
    buffer_.setSize(channels, maxBlock);
    midi_.ensureSize(4096);
    proc_->setRateAndBufferSizeDetails(sr, maxBlock);
    proc_->prepareToPlay(sr, maxBlock);
    for (auto* param : proc_->getParameters()) {
        if (auto* hosted = dynamic_cast<juce::HostedAudioProcessorParameter*>(param))
            params_[hosted->getParameterID().toStdString()] = param;
        else
            params_[std::to_string(param->getParameterIndex())] = param;
    }
}

JuceProcessorAdapter::~JuceProcessorAdapter() { proc_->releaseResources(); }

void JuceProcessorAdapter::process(float* left, float* right, int frames, const ynot::MidiEvent* events,
                                   int numEvents) {
    frames = std::min(frames, buffer_.getNumSamples());
    // Use the preallocated buffer (no allocation on the audio thread).
    buffer_.setSize(buffer_.getNumChannels(), frames, false, false, true);
    buffer_.clear();
    buffer_.copyFrom(0, 0, left, frames);
    buffer_.copyFrom(1, 0, right, frames);
    midi_.clear();
    for (int i = 0; i < numEvents; ++i) {
        const auto& e = events[i];
        juce::MidiMessage msg;
        switch (e.kind) {
            case ynot::MidiEvent::Kind::Control:
                msg = juce::MidiMessage::controllerEvent(1, std::clamp(e.pitch, 0, 127), std::clamp(e.velocity, 0, 127));
                break;
            case ynot::MidiEvent::Kind::PitchBend:
                msg = juce::MidiMessage::pitchWheel(1, std::clamp(e.velocity, 0, 16383));
                break;
            case ynot::MidiEvent::Kind::Note:
                msg = e.noteOn ? juce::MidiMessage::noteOn(1, e.pitch, static_cast<juce::uint8>(e.velocity))
                               : juce::MidiMessage::noteOff(1, e.pitch);
                break;
        }
        midi_.addEvent(msg, std::clamp(e.frameOffset, 0, frames - 1));
    }
    proc_->processBlock(buffer_, midi_);
    if (proc_->acceptsMidi() && proc_->getTotalNumInputChannels() == 0) {
        // Instruments add to whatever is already on the track.
        juce::FloatVectorOperations::add(left, buffer_.getReadPointer(0), frames);
        juce::FloatVectorOperations::add(right, buffer_.getReadPointer(1), frames);
    } else {
        juce::FloatVectorOperations::copy(left, buffer_.getReadPointer(0), frames);
        juce::FloatVectorOperations::copy(right, buffer_.getReadPointer(1), frames);
    }
}

void JuceProcessorAdapter::setParameter(const std::string& id, double v) {
    auto it = params_.find(id);
    if (it != params_.end()) it->second->setValue(static_cast<float>(std::clamp(v, 0.0, 1.0)));
}

void JuceProcessorAdapter::reset() { proc_->reset(); }


// ---------------------------------------------------------------- host

namespace {
// Pseudo-format used only by tests to exercise crash/hang/success paths of the child.
constexpr const char* kTestFormat = "YnotScanTest";

// VST3 hosting exists only on desktop; on iOS/Android JUCE declares the class without an
// implementation, so it must not even be compiled there.
}  // namespace

void addPluginFormats(juce::AudioPluginFormatManager& fm) {
    const auto platform = ynot::currentPlatform();
#if JUCE_PLUGINHOST_VST3 && (JUCE_MAC || JUCE_WINDOWS || JUCE_LINUX)
    if (ynot::platformLoadsFormat(platform, ynot::PluginFormat::VST3)) fm.addFormat(new juce::VST3PluginFormat());
#endif
#if JUCE_PLUGINHOST_AU && (JUCE_MAC || JUCE_IOS)
    fm.addFormat(new juce::AudioUnitPluginFormat());
#endif
    juce::ignoreUnused(platform, fm);
}

JucePluginHost::JucePluginHost() { addPluginFormats(formats_); }

JucePluginHost::~JucePluginHost() = default;

bool JucePluginHost::isAvailable(const ynot::PluginInstance& p) const {
    if (p.format == ynot::PluginFormat::Builtin) return builtin_.isAvailable(p);
    if (!ynot::platformLoadsFormat(ynot::currentPlatform(), p.format)) return false;
    for (const auto& d : known_.getTypes())
        if (ynotFormatFor(d) == p.format && portableUid(d) == p.uid) return true;
    return false;
}

namespace {
// Lets several engines (the live one and the one being prepared after an edit) share one
// plugin instance, so edits don't reload plugins or restart their sandboxes.
class SharedProcessorRef : public ynot::PluginProcessor {
public:
    explicit SharedProcessorRef(std::shared_ptr<ynot::PluginProcessor> p) : p_(std::move(p)) {}
    void process(float* l, float* r, int n, const ynot::MidiEvent* e, int ne) override { p_->process(l, r, n, e, ne); }
    void setParameter(const std::string& id, double v) override { p_->setParameter(id, v); }
    void reset() override { p_->reset(); }
    int latencySamples() const override { return p_->latencySamples(); }  // keep delay compensation

private:
    std::shared_ptr<ynot::PluginProcessor> p_;
};
}  // namespace

std::unique_ptr<ynot::PluginProcessor> JucePluginHost::load(const ynot::PluginInstance& p, double sr,
                                                            int maxBlock) {
    if (p.format == ynot::PluginFormat::Builtin) return builtin_.load(p, sr, maxBlock);
    if (!isAvailable(p)) return nullptr;
    juce::PluginDescription desc;
    bool found = false;
    for (const auto& d : known_.getTypes())
        if (ynotFormatFor(d) == p.format && portableUid(d) == p.uid) { desc = d; found = true; break; }
    if (!found) return nullptr;

    const bool sandboxed = sandboxEnabled_ && sandboxExecutable_.existsAsFile();
    const std::string key = p.id + "|" + p.uid + "|" + std::to_string(sr) + "|" + std::to_string(maxBlock) +
                            (sandboxed ? "|sandbox" : "|inproc");
    std::lock_guard<std::mutex> lock(liveMutex_);
    if (auto it = live_.find(key); it != live_.end()) {
        auto existing = it->second.processor.lock();
        const bool deadSandbox = it->second.sandbox && it->second.sandbox->isDead();
        if (existing && !deadSandbox) return std::make_unique<SharedProcessorRef>(existing);
        live_.erase(it);  // gone, or crashed: create a fresh one
    }

    // The newest state we've seen for this instance (snapshots), else the saved one.
    const auto last = lastState_.find(p.id);
    const auto state = decodeState(last != lastState_.end() && !last->second.empty() ? last->second : p.stateBase64);
    LiveEntry entry;
    entry.instanceId = p.id;
    if (sandboxed) {
        SandboxedProcessor::Spec spec;
        spec.executable = sandboxExecutable_;
        spec.formatName = desc.pluginFormatName;
        spec.identifier = desc.fileOrIdentifier;
        spec.uid = p.uid;
        spec.state = state;
        spec.sampleRate = sr;
        spec.maxBlock = maxBlock;
        spec.isInstrument = desc.isInstrument;
        spec.displayName = desc.name;
        auto sb = std::make_shared<SandboxedProcessor>(spec);
        if (!sb->ok()) {
            crashReports_.push_back(desc.name + ": " + sb->error());
            return nullptr;
        }
        entry.sandbox = sb.get();
        entry.processor = sb;
        entry.getState = [w = std::weak_ptr<SandboxedProcessor>(sb)](juce::MemoryBlock& mb) {
            auto s = w.lock();
            return s && s->getState(mb);
        };
        live_[key] = entry;
        sandboxes_.push_back(sb);
        return std::make_unique<SharedProcessorRef>(sb);
    }

    juce::String error;
    // Synchronous creation must run on the message thread. AUv3 on iOS needs the
    // async API; the iOS shell (M4) adds that path.
    std::unique_ptr<juce::AudioProcessor> inst = formats_.createPluginInstance(desc, sr, maxBlock, error);
    if (!inst) return nullptr;
    if (state.getSize() > 0) inst->setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    auto adapter = std::make_shared<JuceProcessorAdapter>(std::move(inst), sr, maxBlock);
    entry.processor = adapter;
    entry.adapter = adapter;
    entry.getState = [w = std::weak_ptr<JuceProcessorAdapter>(adapter)](juce::MemoryBlock& mb) {
        auto a = w.lock();
        if (!a) return false;
        a->processor().getStateInformation(mb);
        return true;
    };
    live_[key] = entry;
    return std::make_unique<SharedProcessorRef>(adapter);
}

std::vector<juce::PluginDescription> JucePluginHost::availablePlugins(bool instruments) const {
    std::vector<juce::PluginDescription> out;
    const auto platform = ynot::currentPlatform();
    for (const auto& d : known_.getTypes()) {
        auto f = ynotFormatFor(d);
        if (!f || !ynot::platformLoadsFormat(platform, *f) || d.isInstrument != instruments) continue;
        out.push_back(d);
    }
    std::sort(out.begin(), out.end(), [](const juce::PluginDescription& a, const juce::PluginDescription& b) {
        const int m = a.manufacturerName.compareIgnoreCase(b.manufacturerName);
        return m != 0 ? m < 0 : a.name.compareIgnoreCase(b.name) < 0;
    });
    return out;
}

namespace {
// In-process plugin window. Keeps the plugin alive while open.
class PluginWindow : public juce::DocumentWindow {
public:
    PluginWindow(std::shared_ptr<JuceProcessorAdapter> a, std::function<void(PluginWindow*)> onClose)
        : juce::DocumentWindow(a->processor().getName(), juce::Colours::black, juce::DocumentWindow::closeButton),
          adapter_(std::move(a)), onClose_(std::move(onClose)) {
        auto& p = adapter_->processor();
        juce::AudioProcessorEditor* ed = p.hasEditor() ? p.createEditorIfNeeded() : nullptr;
        if (ed == nullptr) ed = new juce::GenericAudioProcessorEditor(p);
        setUsingNativeTitleBar(true);
        setContentOwned(ed, true);
        setResizable(ed->isResizable(), false);
        centreWithSize(getWidth(), getHeight());
        setVisible(true);
    }
    ~PluginWindow() override { clearContentComponent(); }  // editor goes before the plugin
    void closeButtonPressed() override {
        auto cb = onClose_;
        juce::MessageManager::callAsync([cb, self = this] { cb(self); });
    }

private:
    std::shared_ptr<JuceProcessorAdapter> adapter_;
    std::function<void(PluginWindow*)> onClose_;
};
}  // namespace

std::vector<std::pair<std::string, std::string>> JucePluginHost::pluginParameters(const std::string& instanceId) {
    std::lock_guard<std::mutex> lock(liveMutex_);
    for (auto& [key, e] : live_)
        if (e.instanceId == instanceId)
            if (auto a = e.adapter.lock()) return a->parameterList();
    return {};
}

bool JucePluginHost::openEditor(const std::string& instanceId) {
    std::shared_ptr<JuceProcessorAdapter> adapter;
    SandboxedProcessor* sandbox = nullptr;
    std::shared_ptr<ynot::PluginProcessor> keepAlive;
    {
        std::lock_guard<std::mutex> lock(liveMutex_);
        for (auto& [key, e] : live_) {
            if (e.instanceId != instanceId) continue;
            keepAlive = e.processor.lock();
            if (!keepAlive) continue;
            adapter = e.adapter.lock();
            sandbox = e.sandbox;
            break;
        }
    }
    if (sandbox) {
        sandbox->showEditor();
        return true;
    }
    if (!adapter) return false;
    for (auto& w : editorWindows_)  // this instance's window is already open: bring it forward
        if (w->getComponentID() == juce::String(instanceId)) {
            w->setVisible(true);
            w->toFront(true);
            return true;
        }
    editorWindows_.push_back(std::make_unique<PluginWindow>(adapter, [this](PluginWindow* w) {
        editorWindows_.erase(std::remove_if(editorWindows_.begin(), editorWindows_.end(),
                                            [w](const auto& p) { return p.get() == w; }),
                             editorWindows_.end());
    }));
    editorWindows_.back()->setComponentID(juce::String(instanceId));  // one window per instance
    return true;
}

std::vector<juce::String> JucePluginHost::takeCrashReports() {
    std::lock_guard<std::mutex> lock(liveMutex_);
    std::vector<juce::String> out;
    std::swap(out, crashReports_);
    for (auto it = sandboxes_.begin(); it != sandboxes_.end();) {
        auto sb = it->lock();
        if (!sb) { it = sandboxes_.erase(it); continue; }
        if (sb->pollCrashed())
            out.push_back(sb->displayName() + " crashed and was switched off. Ynot kept running; "
                                              "your project and the plugin's last saved settings are safe.");
        ++it;
    }
    return out;
}



int JucePluginHost::runScanChild(const juce::StringArray& args) {
    // args: --scan-one <format> <fileOrIdentifier> <outFile>
    const int i = args.indexOf("--scan-one");
    if (i < 0 || i + 3 >= args.size()) return 2;
    const juce::String formatName = args[i + 1].unquoted(), id = args[i + 2].unquoted();
    const juce::File out(args[i + 3].unquoted());
    juce::XmlElement root("PLUGINS");
    if (formatName == kTestFormat) {
        if (id == "crash") std::abort();                         // simulates a plugin crashing the scanner
        if (id == "hang") for (;;) juce::Thread::sleep(1000);    // simulates a plugin that never returns
        juce::PluginDescription d;
        d.name = "Scan Test Plugin";
        d.pluginFormatName = kTestFormat;
        d.fileOrIdentifier = id;
        d.manufacturerName = "Ynot";
        d.uniqueId = 7;
        root.addChildElement(d.createXml().release());
        return root.writeTo(out) ? 0 : 3;
    }
    juce::AudioPluginFormatManager fm;
    addPluginFormats(fm);
    for (auto* f : fm.getFormats())
        if (f->getName() == formatName) {
            juce::OwnedArray<juce::PluginDescription> found;
            f->findAllTypesForFile(found, id);
            for (auto* d : found) root.addChildElement(d->createXml().release());
            return root.writeTo(out) ? 0 : 3;
        }
    return 4;  // unknown format
}

JucePluginHost::ScanOutcome JucePluginHost::scanOneOutOfProcess(const juce::File& exe, const juce::String& formatName,
                                                                const juce::String& id, int timeoutMs,
                                                                juce::String& detail) {
    auto out = juce::File::createTempFile(".xml");
    juce::ChildProcess child;
    juce::StringArray cmd{exe.getFullPathName(), "--scan-one", formatName, id, out.getFullPathName()};
    if (!child.start(cmd, 0)) {
        detail = "could not start the scanner";
        return ScanOutcome::Crashed;
    }
    if (!child.waitForProcessToFinish(timeoutMs)) {
        child.kill();
        detail = "timed out after " + juce::String(timeoutMs / 1000) + " s";
        out.deleteFile();
        return ScanOutcome::TimedOut;
    }
    const auto code = child.getExitCode();
    auto xml = juce::XmlDocument::parse(out);
    out.deleteFile();
    if (code != 0 || xml == nullptr) {
        detail = "crashed while loading (exit " + juce::String(static_cast<int>(code)) + ")";
        return ScanOutcome::Crashed;
    }
    int n = 0;
    for (auto* e : xml->getChildIterator()) {
        juce::PluginDescription d;
        if (d.loadFromXml(*e)) {
            known_.addType(d);
            ++n;
        }
    }
    return n > 0 ? ScanOutcome::Found : ScanOutcome::NoPlugin;
}

JucePluginHost::ScanReport JucePluginHost::scanOutOfProcess(const juce::File& exe,
                                                            std::function<void(int, int, const juce::String&)> progress,
                                                            std::function<bool()> shouldCancel) {
    ScanReport report;
    struct Item { juce::AudioPluginFormat* format; juce::String id; };
    std::vector<Item> todo;
    for (auto* f : formats_.getFormats()) {
        auto where = f->getDefaultLocationsToSearch();
        for (const auto& extra : extraFolders_)
            if (juce::File::isAbsolutePath(extra) && juce::File(extra).isDirectory()) where.addIfNotAlreadyThere(juce::File(extra));
        for (auto& id : f->searchPathsForPlugins(where, true, false)) {
            if (known_.getBlacklistedFiles().contains(id)) continue;  // failed before: skip
            bool knownAlready = false;
            for (const auto& t : known_.getTypes()) knownAlready |= t.fileOrIdentifier == id;
            if (knownAlready) { ++report.alreadyKnown; continue; }
            todo.push_back({f, id});
        }
    }
    for (size_t i = 0; i < todo.size(); ++i) {
        if (shouldCancel && shouldCancel()) break;
        const auto& item = todo[i];
        const auto shortName = juce::File::createFileWithoutCheckingPath(item.id).getFileName();
        if (progress) progress(static_cast<int>(i), static_cast<int>(todo.size()), shortName.isEmpty() ? item.id : shortName);
        juce::String detail;
        switch (scanOneOutOfProcess(exe, item.format->getName(), item.id, 60000, detail)) {
            case ScanOutcome::Found: ++report.found; break;
            case ScanOutcome::NoPlugin: break;
            case ScanOutcome::Crashed:
            case ScanOutcome::TimedOut:
                known_.addToBlacklist(item.id);  // don't retry it on every scan
                report.failed.push_back((shortName.isEmpty() ? item.id : shortName).toStdString() + ": " +
                                        detail.toStdString());
                break;
        }
    }
    if (progress) progress(static_cast<int>(todo.size()), static_cast<int>(todo.size()), {});
    return report;
}

juce::StringArray JucePluginHost::formatNames() const {
    juce::StringArray names;
    for (auto* f : formats_.getFormats()) names.add(f->getName() == "AudioUnit" ? juce::String("Audio Units") : f->getName());
    return names;
}

juce::File JucePluginHost::userPluginFolder(const juce::File& plugin) {
    const auto ext = plugin.getFileExtension().toLowerCase();
#if JUCE_MAC
    const auto base = juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile("Library/Audio/Plug-Ins");
    if (ext == ".vst3") return base.getChildFile("VST3");
    if (ext == ".component") return base.getChildFile("Components");
#elif JUCE_WINDOWS
    // The per-user VST3 folder (no administrator needed): %LOCALAPPDATA%\Programs\Common\VST3.
    if (ext == ".vst3")
        return juce::File::getSpecialLocation(juce::File::windowsLocalAppData).getChildFile("Programs").getChildFile("Common").getChildFile("VST3");
#elif JUCE_LINUX
    if (ext == ".vst3") return juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile(".vst3");
#endif
    juce::ignoreUnused(ext);
    return {};
}

bool JucePluginHost::isInstaller(const juce::File& f) {
    const auto ext = f.getFileExtension().toLowerCase();
    return ext == ".pkg" || ext == ".mpkg" || ext == ".dmg" || ext == ".exe" || ext == ".msi";
}

juce::String JucePluginHost::installPluginFile(const juce::File& plugin, juce::File& installedTo) {
    if (!plugin.exists()) return "That file doesn't exist any more.";
    const auto folder = userPluginFolder(plugin);
    if (folder == juce::File())
        return plugin.getFileName() + " isn't a plugin this computer can use (Ynot hosts VST3 everywhere and Audio Units "
                                      "on a Mac).";
    if (!folder.createDirectory()) return "Couldn't create " + folder.getFullPathName() + ".";
    installedTo = folder.getChildFile(plugin.getFileName());
    if (installedTo == plugin) return {};  // already there
    if (installedTo.exists() && !installedTo.deleteRecursively()) return "Couldn't replace the older " + plugin.getFileName() + ".";
    const bool ok = plugin.isDirectory() ? plugin.copyDirectoryTo(installedTo) : plugin.copyFileTo(installedTo);
    if (!ok) return "Couldn't copy " + plugin.getFileName() + " into " + folder.getFullPathName() + ".";
#if JUCE_MAC
    // Downloaded plugins carry macOS's quarantine flag and won't load until it's cleared;
    // clear it on this plugin only (the user chose to install it).
    juce::ChildProcess xattr;
    if (xattr.start(juce::StringArray{"/usr/bin/xattr", "-dr", "com.apple.quarantine", installedTo.getFullPathName()}))
        xattr.waitForProcessToFinish(10000);
#endif
    return {};
}

void JucePluginHost::loadCache(const juce::File& f) {
    if (auto xml = juce::XmlDocument::parse(f)) known_.recreateFromXml(*xml);
    extraFolders_ = juce::StringArray::fromLines(f.getSiblingFile("plugin-folders.txt").loadFileAsString());
    extraFolders_.removeEmptyStrings();
}

void JucePluginHost::saveCache(const juce::File& f) const {
    if (auto xml = known_.createXml()) {
        f.getParentDirectory().createDirectory();
        xml->writeTo(f);
    }
    f.getSiblingFile("plugin-folders.txt").replaceWithText(extraFolders_.joinIntoString("\n"));
}

ynot::DeviceCatalog JucePluginHost::catalog() const {
    ynot::DeviceCatalog c{ynot::currentPlatform(), {}, false};
    for (const auto& d : known_.getTypes())
        if (auto f = ynotFormatFor(d); f && ynot::platformLoadsFormat(c.platform, *f))
            c.installed.insert({*f, portableUid(d)});
    return c;
}

std::optional<ynot::PluginInstance> JucePluginHost::makeInstance(const juce::PluginDescription& d) const {
    auto f = ynotFormatFor(d);
    if (!f) return std::nullopt;
    ynot::PluginInstance p;
    p.id = ynot::newId();
    p.name = d.name.toStdString();
    p.vendor = d.manufacturerName.toStdString();
    p.format = *f;
    p.uid = portableUid(d);
    p.version = d.version.toStdString();
    p.seenOn.insert(ynot::currentPlatform());
    return p;
}

void JucePluginHost::captureState(ynot::Project& project) const {
    std::lock_guard<std::mutex> lock(liveMutex_);
    auto capture = [&](ynot::PluginInstance& p) {
        for (const auto& [key, entry] : live_) {
            if (entry.instanceId != p.id || !entry.getState) continue;
            juce::MemoryBlock mb;
            if (!entry.getState(mb)) continue;
            p.stateBase64 = encodeState(mb);
            lastState_[p.id] = p.stateBase64;
            p.seenOn.insert(ynot::currentPlatform());
            return;
        }
    };
    for (auto& t : project.tracks) {
        if (t.instrument) capture(*t.instrument);
        for (auto& p : t.inserts) capture(p);
    }
}

void JucePluginHost::snapshotStates() {
    std::vector<std::pair<std::string, std::function<bool(juce::MemoryBlock&)>>> todo;
    {
        std::lock_guard<std::mutex> lock(liveMutex_);
        for (const auto& [key, entry] : live_)
            if (entry.getState && !entry.processor.expired()) todo.push_back({entry.instanceId, entry.getState});
    }
    for (auto& [id, get] : todo) {  // outside the lock: a sandbox answers over IPC
        juce::MemoryBlock mb;
        if (!get(mb) || mb.getSize() == 0) continue;
        std::lock_guard<std::mutex> lock(liveMutex_);
        lastState_[id] = encodeState(mb);
    }
}

}  // namespace ynotapp
