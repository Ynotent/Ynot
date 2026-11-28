#include "SunoFolder.h"

#include "AudioImporter.h"
#include "ynot/clearance.hpp"

namespace ynotapp {

namespace {
juce::File settingsDir() {
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("Ynot");
}
juce::File settingsFile() { return settingsDir().getChildFile("suno-folder.txt"); }
juce::File knownFile() { return settingsDir().getChildFile("suno-known.txt"); }

std::set<std::string> mediaIds(const ynot::Project& p) {
    std::set<std::string> s;
    for (const auto& m : p.media) s.insert(m.id);
    return s;
}
}  // namespace

SunoSettings SunoSettings::load() {
    SunoSettings s;
    juce::StringArray lines;
    lines.addLines(settingsFile().loadFileAsString());
    for (const auto& l : lines) {
        if (l.startsWith("folder=")) s.folder = juce::File(l.fromFirstOccurrenceOf("=", false, false));
        if (l.startsWith("paid=")) s.paidPlan = l.endsWith("1");
    }
    return s;
}

void SunoSettings::save() const {
    settingsDir().createDirectory();
    settingsFile().replaceWithText("folder=" + folder.getFullPathName() + "\npaid=" + (paidPlan ? "1" : "0") + "\n");
    ynot::makeOwnerOnly(settingsFile().getFullPathName().toStdString());
}

juce::File SunoSettings::defaultFolder() {
    return juce::File::getSpecialLocation(juce::File::userMusicDirectory).getChildFile("Suno Downloads");
}

std::set<std::string> sunoKnownFiles() {
    juce::StringArray lines;
    lines.addLines(knownFile().loadFileAsString());
    std::set<std::string> s;
    for (const auto& l : lines)
        if (l.isNotEmpty()) s.insert(l.toStdString());
    return s;
}

void markSunoFilesKnown(const std::vector<ynot::LibraryFile>& files) {
    auto known = sunoKnownFiles();
    for (const auto& f : files) known.insert(f.path);
    juce::StringArray lines;
    for (const auto& k : known) lines.add(k);
    settingsDir().createDirectory();
    knownFile().replaceWithText(lines.joinIntoString("\n"));
    ynot::makeOwnerOnly(knownFile().getFullPathName().toStdString());  // it lists your song names
}

int unzipNewArchives(const juce::File& folder) {
    int n = 0;
    for (const auto& zip : folder.findChildFiles(juce::File::findFiles, false, "*.zip")) {
        const auto dest = folder.getChildFile(zip.getFileNameWithoutExtension());
        if (dest.exists()) continue;  // done before
        juce::ZipFile z(zip);
        if (z.getNumEntries() == 0) continue;  // still downloading, or not a zip
        dest.createDirectory();
        for (int i = 0; i < z.getNumEntries(); ++i) {
            const auto* e = z.getEntry(i);
            const auto name = juce::File::createLegalFileName(
                e->filename.fromLastOccurrenceOf("/", false, false).fromLastOccurrenceOf("\\", false, false));
            // Only audio, and never outside the destination (no ../ or absolute paths).
            if (name.isEmpty() || !ynot::isLibraryAudioFile(name.toStdString())) continue;
            std::unique_ptr<juce::InputStream> in(z.createStreamForEntry(i));
            if (!in) continue;
            juce::FileOutputStream out(dest.getChildFile(name));
            if (out.openedOk()) {
                out.writeFromInputStream(*in, -1);
                ++n;
            }
        }
    }
    return n;
}

// ------------------------------------------------------------------ panel

SunoFolderPanel::SunoFolderPanel(Session& session, const Theme& theme)
    : session_(session), theme_(theme), settings_(SunoSettings::load()) {
    list_.setModel(this);
    list_.setRowHeight(30);
    list_.setMultipleSelectionEnabled(true);
    list_.setColour(juce::ListBox::backgroundColourId, theme.background);
    addAndMakeVisible(list_);
    folderLabel_.setColour(juce::Label::textColourId, theme.text);
    hint_.setColour(juce::Label::textColourId, theme.textMuted);
    hint_.setText("Download songs or stems from Suno into this folder (or move them here). New files show up "
                  "here when they finish downloading. Zipped stems are unpacked for you.",
                  juce::dontSendNotification);
    hint_.setJustificationType(juce::Justification::topLeft);
    status_.setColour(juce::Label::textColourId, theme.secondary);
    for (auto* c : {static_cast<juce::Component*>(&folderLabel_), static_cast<juce::Component*>(&hint_),
                    static_cast<juce::Component*>(&status_), static_cast<juce::Component*>(&paid_)})
        addAndMakeVisible(*c);
    paid_.setToggleState(settings_.paidPlan, juce::dontSendNotification);
    paid_.setColour(juce::ToggleButton::textColourId, theme.text);
    paid_.setTooltip("Paid Suno plans allow releasing the songs commercially; free-plan songs are non-commercial. "
                     "Imports are logged in File > Sample Clearance either way.");
    paid_.onClick = [this] {
        settings_.paidPlan = paid_.getToggleState();
        settings_.save();
    };
    choose_.onClick = [this] { chooseFolder(); };
    reveal_.onClick = [this] {
        if (settings_.folder.isDirectory()) settings_.folder.startAsProcess();
    };
    openSuno_.onClick = [] { juce::URL("https://suno.com").launchInDefaultBrowser(); };
    preview_.onClick = [this] {
        const auto* f = selected();
        if (!f) return;
        status_.setText("Loading preview...", juce::dontSendNotification);
        const juce::File file(f->path);
        std::weak_ptr<bool> alive = alive_;
        juce::Thread::launch([this, file, alive] {
            auto decoded = std::make_shared<DecodedAudio>(decodeAudioFile(file));
            juce::MessageManager::callAsync([this, decoded, alive, file] {
                if (alive.expired()) return;
                if (!decoded->ok) {
                    status_.setText(decoded->error, juce::dontSendNotification);
                    return;
                }
                session_.previewAudio(std::move(decoded->audio));
                status_.setText("Playing " + file.getFileName(), juce::dontSendNotification);
            });
        });
    };
    stop_.onClick = [this] { session_.stopPreview(); };
    add_.onClick = [this] {
        std::vector<ynot::LibraryFile> chosen;
        for (int i = 0; i < list_.getNumSelectedRows(); ++i) {
            const int r = list_.getSelectedRow(i);
            if (r >= 0 && r < static_cast<int>(files_.size())) chosen.push_back(files_[static_cast<size_t>(r)]);
        }
        addFiles(chosen, false);
    };
    stems_.onClick = [this] {
        const auto* f = selected();
        if (!f) return;
        std::vector<ynot::LibraryFile> group;
        for (const auto& x : files_)
            if (x.group == f->group) group.push_back(x);
        addFiles(group, true);
    };
    sampler_.onClick = [this] {
        const auto* f = selected();
        if (!f) return;
        const auto before = mediaIds(session_.project());
        const auto name = f->name;
        std::weak_ptr<bool> alive = alive_;
        status_.setText("Loading into a new Sampler track...", juce::dontSendNotification);
        session_.newSamplerFromFile(juce::File(f->path), [this, alive, before, name](const juce::String& err, const std::string& tid) {
            if (alive.expired()) return;
            if (err.isNotEmpty()) {
                status_.setText(err, juce::dontSendNotification);
                return;
            }
            creditNewMedia(before, name);
            status_.setText("Added \"" + juce::String(name) + "\" to a new Sampler track.", juce::dontSendNotification);
            if (onSampler) onSampler(tid);
        });
    };
    close_.onClick = [this] {
        if (auto* w = findParentComponentOfClass<juce::DialogWindow>()) w->exitModalState(0);
    };
    for (auto* b : {&choose_, &reveal_, &openSuno_, &preview_, &stop_, &add_, &stems_, &sampler_, &close_})
        addAndMakeVisible(*b);
    rescan();
    startTimer(3000);
    setSize(760, 600);
}

SunoFolderPanel::~SunoFolderPanel() {
    *alive_ = false;
    session_.stopPreview();
    markSunoFilesKnown(files_);
}

void SunoFolderPanel::chooseFolder() {
    const auto start = settings_.folder.isDirectory() ? settings_.folder : SunoSettings::defaultFolder();
    if (!start.exists()) start.createDirectory();
    chooser_ = std::make_unique<juce::FileChooser>("Folder your Suno downloads go into", start);
    std::weak_ptr<bool> alive = alive_;
    chooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                          [this, alive](const juce::FileChooser& fc) {
                              if (alive.expired() || !fc.getResult().isDirectory()) return;
                              const auto home = juce::File::getSpecialLocation(juce::File::userHomeDirectory);
                              if (fc.getResult() == home || !fc.getResult().isAChildOf(home)) {
                                  status_.setText("Choose a folder inside your home folder (for example Music/Suno Downloads), "
                                                  "so it can be kept private to your account.",
                                                  juce::dontSendNotification);
                                  return;
                              }
                              settings_.folder = fc.getResult();
                              settings_.save();
                              rescan();
                          });
}

void SunoFolderPanel::rescan() {
    if (settings_.folder.getFullPathName().isEmpty()) {  // first time: a dedicated folder in Music
        settings_.folder = SunoSettings::defaultFolder();
        settings_.folder.createDirectory();
        settings_.save();
    }
    folderLabel_.setText("Suno folder: " + settings_.folder.getFullPathName() + "  (private to your account)",
                         juce::dontSendNotification);
    unzipNewArchives(settings_.folder);
    // Other accounts on this computer can't open the folder or what's downloaded into it.
    ynot::makeOwnerOnly(settings_.folder.getFullPathName().toStdString());
    const auto known = sunoKnownFiles();
    const auto selectedPath = selected() ? selected()->path : std::string();
    files_ = ynot::scanLibraryFolder(settings_.folder.getFullPathName().toStdString());
    newOnes_.clear();
    for (const auto& f : files_)
        if (!known.count(f.path)) newOnes_.insert(f.path);
    list_.updateContent();
    for (size_t i = 0; i < files_.size(); ++i)
        if (files_[i].path == selectedPath) list_.selectRow(static_cast<int>(i));
    if (files_.empty())
        status_.setText("No songs here yet. In Suno, download a song (or its stems) into this folder.",
                        juce::dontSendNotification);
    repaint();
}

void SunoFolderPanel::timerCallback() {
    // Pick up downloads while the window is open (cheap: one folder, a few levels deep).
    const auto before = files_.size();
    if (!list_.isMouseButtonDown()) rescan();
    if (files_.size() > before) status_.setText("New download found.", juce::dontSendNotification);
}

const ynot::LibraryFile* SunoFolderPanel::selected() const {
    const int r = list_.getSelectedRow();
    return r >= 0 && r < static_cast<int>(files_.size()) ? &files_[static_cast<size_t>(r)] : nullptr;
}

int SunoFolderPanel::getNumRows() { return static_cast<int>(files_.size()); }

void SunoFolderPanel::paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool isSelected) {
    if (row < 0 || row >= getNumRows()) return;
    const auto& f = files_[static_cast<size_t>(row)];
    if (isSelected) g.fillAll(theme_.surfaceRaised);
    int x = 10;
    if (newOnes_.count(f.path)) {
        g.setColour(theme_.accent);
        g.fillRoundedRectangle(juce::Rectangle<float>(static_cast<float>(x), h / 2.f - 8.f, 36.f, 16.f), 4.f);
        g.setColour(theme_.background);
        g.setFont(juce::FontOptions(theme_.bodySize - 3.f, juce::Font::bold));
        g.drawText("NEW", x, h / 2 - 8, 36, 16, juce::Justification::centred);
        x += 44;
    }
    g.setColour(theme_.text);
    g.setFont(juce::FontOptions(theme_.bodySize, juce::Font::bold));
    g.drawText(juce::File(f.path).getFileNameWithoutExtension(), x, 0, w * 3 / 5 - x, h, juce::Justification::centredLeft, true);
    g.setColour(theme_.textMuted);
    g.setFont(juce::FontOptions(theme_.bodySize - 1.f));
    juce::String info;
    if (!f.stem.empty()) info << "Stem: " << juce::String(f.stem) << "  |  ";
    if (!f.group.empty()) info << juce::String(f.group) << "  |  ";
    info << juce::Time(f.modified * 1000).toString(true, true, false);
    g.drawText(info, w * 3 / 5, 0, w * 2 / 5 - 10, h, juce::Justification::centredRight, true);
}

void SunoFolderPanel::listBoxItemDoubleClicked(int, const juce::MouseEvent&) { preview_.triggerClick(); }

void SunoFolderPanel::creditNewMedia(const std::set<std::string>& mediaBefore, const std::string& fileName) {
    for (const auto& m : session_.project().media)
        if (!mediaBefore.count(m.id))
            session_.setCredit(ynot::aiServiceCredit("Suno", m.id, fileName, settings_.paidPlan));
}

void SunoFolderPanel::addFiles(std::vector<ynot::LibraryFile> files, bool asStems) {
    if (files.empty()) return;
    if (!session_.hasProject()) {
        status_.setText("Open or create a song first.", juce::dontSendNotification);
        return;
    }
    // All start at the playhead, each on its own new track (stems line up).
    const int64_t at = session_.positionTick();
    auto queue = std::make_shared<std::vector<ynot::LibraryFile>>(std::move(files));
    auto done = std::make_shared<int>(0);
    std::weak_ptr<bool> alive = alive_;
    auto next = std::make_shared<std::function<void()>>();
    *next = [this, queue, done, alive, at, asStems, next] {
        if (alive.expired()) return;
        if (*done >= static_cast<int>(queue->size())) {
            status_.setText("Added " + juce::String(*done) + (asStems ? " stems" : " song(s)") +
                                " at the playhead. Logged in Sample Clearance as made with Suno" +
                                (settings_.paidPlan ? " (paid plan: cleared)." : " (not cleared: free plan)."),
                            juce::dontSendNotification);
            juce::MessageManager::callAsync([next] { *next = nullptr; });  // break the self-reference later
            return;
        }
        const auto f = (*queue)[static_cast<size_t>(*done)];
        status_.setText("Adding " + juce::String(f.name) + "...", juce::dontSendNotification);
        const auto before = mediaIds(session_.project());
        std::set<std::string> tracksBefore;
        for (const auto& t : session_.project().tracks) tracksBefore.insert(t.id);
        session_.importAudioFile(juce::File(f.path), {}, at, [this, f, before, tracksBefore, done, alive, next](const juce::String& err) {
            if (alive.expired()) return;
            if (err.isNotEmpty()) {
                status_.setText(juce::String(f.name) + ": " + err, juce::dontSendNotification);
                *next = nullptr;
                return;
            }
            creditNewMedia(before, f.name);
            if (!f.stem.empty())  // name the stem's track after what it is
                for (const auto& t : session_.project().tracks)
                    if (!tracksBefore.count(t.id)) {
                        const auto id = t.id, name = f.stem;
                        session_.edit([&](ynot::Project& p) { ynot::renameTrack(p, id, name); });
                        break;
                    }
            ++*done;
            if (*next) (*next)();
        });
    };
    (*next)();
}

void SunoFolderPanel::resized() {
    auto r = getLocalBounds().reduced(14);
    auto top = r.removeFromTop(28);
    openSuno_.setBounds(top.removeFromRight(120));
    top.removeFromRight(6);
    reveal_.setBounds(top.removeFromRight(110));
    top.removeFromRight(6);
    choose_.setBounds(top.removeFromRight(130));
    top.removeFromRight(8);
    folderLabel_.setBounds(top);
    r.removeFromTop(4);
    hint_.setBounds(r.removeFromTop(36));
    paid_.setBounds(r.removeFromTop(26));
    r.removeFromTop(6);
    auto buttons = r.removeFromBottom(30);
    close_.setBounds(buttons.removeFromRight(80));
    buttons.removeFromRight(8);
    sampler_.setBounds(buttons.removeFromRight(120));
    buttons.removeFromRight(6);
    stems_.setBounds(buttons.removeFromRight(110));
    buttons.removeFromRight(6);
    add_.setBounds(buttons.removeFromRight(100));
    preview_.setBounds(buttons.removeFromLeft(80));
    buttons.removeFromLeft(6);
    stop_.setBounds(buttons.removeFromLeft(60));
    r.removeFromBottom(6);
    status_.setBounds(r.removeFromBottom(22));
    list_.setBounds(r);
}

void SunoFolderPanel::paint(juce::Graphics& g) { g.fillAll(theme_.surface); }

void SunoFolderPanel::show(Session& session, const Theme& theme, std::function<void(const std::string&)> onSampler) {
    auto* p = new SunoFolderPanel(session, theme);
    p->onSampler = std::move(onSampler);
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned(p);
    o.dialogTitle = "Suno Folder";
    o.dialogBackgroundColour = theme.surface;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = true;
    o.launchAsync();
}

}  // namespace ynotapp
