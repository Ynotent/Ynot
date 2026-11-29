#include "PluginManager.h"

#include "PluginSelector.h"

namespace ynotapp {

PluginManager::PluginManager(JucePluginHost& host, const Theme& theme, std::function<void(std::function<void()>)> scan,
                             std::function<void()> saveCache)
    : host_(host), theme_(theme), scan_(std::move(scan)), saveCache_(std::move(saveCache)) {
    search_.setTextToShowWhenEmpty("Search plugins or developers", theme.textMuted);
    search_.onTextChange = [this] { refreshList(); };
    addAndMakeVisible(search_);
    scanButton_.onClick = [this] { runScan(); };
    scanButton_.setColour(juce::TextButton::buttonColourId, theme.primary);
    installButton_.setTooltip("Choose a plugin (.vst3, or .component on a Mac) or a developer's installer (.pkg, .dmg, .exe, .msi)");
    installButton_.onClick = [this] {
        chooser_ = std::make_unique<juce::FileChooser>("Install a plugin, or run a developer's installer",
                                                       juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile("Downloads"),
                                                       "*.vst3;*.component;*.pkg;*.mpkg;*.dmg;*.exe;*.msi");
        juce::Component::SafePointer<PluginManager> safe(this);
        chooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles |
                                  juce::FileBrowserComponent::canSelectDirectories | juce::FileBrowserComponent::canSelectMultipleItems,
                              [safe](const juce::FileChooser& fc) {
                                  if (safe && !fc.getResults().isEmpty()) safe->install(fc.getResults());
                              });
    };
    folderButton_.setTooltip("Some developers install plugins into their own folder: add it and Ynot scans it too");
    folderButton_.onClick = [this] {
        chooser_ = std::make_unique<juce::FileChooser>("Add a folder of plugins", juce::File::getSpecialLocation(juce::File::userHomeDirectory));
        juce::Component::SafePointer<PluginManager> safe(this);
        chooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [safe](const juce::FileChooser& fc) {
                                  if (!safe || fc.getResult() == juce::File()) return;
                                  auto folders = safe->host_.extraFolders();
                                  folders.addIfNotAlreadyThere(fc.getResult().getFullPathName());
                                  safe->host_.setExtraFolders(folders);
                                  if (safe->saveCache_) safe->saveCache_();
                                  safe->runScan();
                              });
    };
    retryButton_.setTooltip("Plugins that crashed or hung while being scanned are skipped; try them again (each runs in "
                            "its own process, so Ynot keeps running)");
    retryButton_.onClick = [this] {
        host_.retryFailed();
        runScan();
    };
    rescanButton_.setTooltip("Forget the list and scan every plugin again (after updating plugins)");
    rescanButton_.onClick = [this] {
        host_.forgetAll();
        runScan();
    };
    for (auto* b : {&scanButton_, &installButton_, &folderButton_, &retryButton_, &rescanButton_}) addAndMakeVisible(*b);
    list_.setModel(this);
    list_.setRowHeight(26);
    list_.setColour(juce::ListBox::backgroundColourId, theme.background);
    addAndMakeVisible(list_);
    for (auto* l : {&summary_, &status_, &formats_}) {
        l->setColour(juce::Label::textColourId, theme.textMuted);
        addAndMakeVisible(*l);
    }
    formats_.setFont(juce::FontOptions(theme.bodySize - 2.f));
    formats_.setJustificationType(juce::Justification::topLeft);
    const auto names = host_.formatNames();
    formats_.setText("Ynot loads " + (names.isEmpty() ? juce::String("VST3 (and, on a Mac, Audio Units)") : names.joinIntoString(" and ")) +
                         " plugins from any developer: the formats almost every developer makes. Each plugin runs in "
                         "its own protected process, so a crashing plugin can't take Ynot down. Drag plugins or installers "
                         "onto this window to install them.",
                     juce::dontSendNotification);
    refreshList();
    setSize(860, 620);
    startTimer(1000);
}

PluginManager::~PluginManager() { stopTimer(); }

void PluginManager::show(JucePluginHost& host, const Theme& theme, std::function<void(std::function<void()>)> scan,
                         std::function<void()> saveCache) {
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned(new PluginManager(host, theme, std::move(scan), std::move(saveCache)));
    o.dialogTitle = "Plugin Manager";
    o.dialogBackgroundColour = theme.surface;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = true;
    o.launchAsync();
}

void PluginManager::refreshList() {
    rows_.clear();
    const auto q = search_.getText().trim();
    for (const auto& d : host_.knownPlugins().getTypes())
        if (q.isEmpty() || d.name.containsIgnoreCase(q) || d.manufacturerName.containsIgnoreCase(q) || d.category.containsIgnoreCase(q))
            rows_.push_back(d);
    std::sort(rows_.begin(), rows_.end(), [](const juce::PluginDescription& a, const juce::PluginDescription& b) {
        const int m = a.manufacturerName.compareIgnoreCase(b.manufacturerName);
        return m != 0 ? m < 0 : a.name.compareIgnoreCase(b.name) < 0;
    });
    juce::StringArray devs;
    for (const auto& d : host_.knownPlugins().getTypes()) devs.addIfNotAlreadyThere(d.manufacturerName);
    const int failed = host_.failedPlugins().size();
    summary_.setText(juce::String(host_.knownPlugins().getNumTypes()) + " plugins from " + juce::String(devs.size()) + " developers" +
                         (failed > 0 ? ", " + juce::String(failed) + " couldn't be scanned (Retry Failed)" : juce::String()) +
                         (host_.extraFolders().isEmpty() ? juce::String() : "; also scanning " + host_.extraFolders().joinIntoString(", ")),
                     juce::dontSendNotification);
    list_.updateContent();
    repaint();
}

void PluginManager::paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool selected) {
    if (row < 0 || row >= static_cast<int>(rows_.size())) return;
    const auto& d = rows_[static_cast<size_t>(row)];
    if (selected) g.fillAll(theme_.primary.withAlpha(0.25f));
    else if (row % 2) g.fillAll(theme_.surface.withAlpha(0.4f));
    auto r = juce::Rectangle<int>(0, 0, w, h).reduced(8, 0);
    g.setColour(theme_.text);
    g.setFont(juce::FontOptions(theme_.bodySize, juce::Font::bold));
    g.drawText(d.name, r.removeFromLeft(w * 2 / 5), juce::Justification::centredLeft, true);
    g.setFont(juce::FontOptions(theme_.bodySize));
    g.setColour(theme_.textMuted);
    g.drawText(d.manufacturerName, r.removeFromLeft(w / 4), juce::Justification::centredLeft, true);
    g.drawText(d.pluginFormatName == "AudioUnit" ? juce::String("Audio Unit") : d.pluginFormatName, r.removeFromLeft(w / 8),
               juce::Justification::centredLeft, true);
    const auto cat = pluginCategory(d);
    g.drawText(d.isInstrument ? juce::String("Instrument") : cat == "Other" ? juce::String("Effect") : cat, r, juce::Justification::centredLeft, true);
}

bool PluginManager::isInterestedInFileDrag(const juce::StringArray& files) {
    for (const auto& f : files) {
        const juce::File file(f);
        if (JucePluginHost::isInstaller(file) || JucePluginHost::userPluginFolder(file) != juce::File()) return true;
    }
    return false;
}

void PluginManager::filesDropped(const juce::StringArray& files, int, int) {
    juce::Array<juce::File> list;
    for (const auto& f : files) list.add(juce::File(f));
    install(list);
}

void PluginManager::install(const juce::Array<juce::File>& files) {
    juce::StringArray done, problems;
    for (const auto& f : files) {
        if (JucePluginHost::isInstaller(f)) {
            // The developer's own installer: open it (it may ask for your password), then scan
            // once it has finished.
            if (f.startAsProcess()) {
                waitingInstallers_.push_back(f);
                done.add("Opened " + f.getFileName() + ": finish the installer; Ynot scans when it's done (or press Scan)");
            } else {
                problems.add("Couldn't open " + f.getFileName());
            }
            continue;
        }
        juce::File to;
        const auto err = JucePluginHost::installPluginFile(f, to);
        if (err.isEmpty()) done.add("Installed " + f.getFileName() + " in " + to.getParentDirectory().getFullPathName());
        else problems.add(err);
    }
    status_.setText((done.joinIntoString("; ") + (problems.isEmpty() ? juce::String() : "  Problems: " + problems.joinIntoString("; "))).trim(),
                    juce::dontSendNotification);
    bool anyPlugin = false;
    for (const auto& f : files) anyPlugin = anyPlugin || !JucePluginHost::isInstaller(f);
    if (anyPlugin && problems.size() < files.size()) runScan();
}

void PluginManager::runScan() {
    if (scanning_ || !scan_) return;
    scanning_ = true;
    scanButton_.setEnabled(false);
    scanButton_.setButtonText("Scanning...");
    juce::Component::SafePointer<PluginManager> safe(this);
    scan_([safe] {
        if (!safe) return;
        safe->scanning_ = false;
        safe->scanButton_.setEnabled(true);
        safe->scanButton_.setButtonText("Scan for New Plugins");
        safe->refreshList();
    });
}

void PluginManager::timerCallback() {
    // After a developer's installer was opened: scan every 20 s for 10 minutes, so new plugins
    // show up without pressing anything.
    if (waitingInstallers_.empty() || scanning_) return;
    if (++pollCount_ % 20 == 0) runScan();
    if (pollCount_ > 600) waitingInstallers_.clear(), pollCount_ = 0;
}

void PluginManager::paint(juce::Graphics& g) {
    g.fillAll(theme_.surface);
    if (dragging_) {
        g.setColour(theme_.primary);
        g.drawRect(getLocalBounds(), 3);
    }
}

void PluginManager::resized() {
    auto r = getLocalBounds().reduced(14);
    auto top = r.removeFromTop(32);
    for (auto* b : {&rescanButton_, &retryButton_, &folderButton_, &installButton_}) {
        b->setBounds(top.removeFromRight(b == &installButton_ ? 130 : 112));
        top.removeFromRight(6);
    }
    scanButton_.setBounds(top.removeFromLeft(170));
    top.removeFromLeft(8);
    search_.setBounds(top);
    r.removeFromTop(8);
    summary_.setBounds(r.removeFromTop(22));
    formats_.setBounds(r.removeFromBottom(48));
    status_.setBounds(r.removeFromBottom(24));
    list_.setBounds(r);
}

}  // namespace ynotapp
