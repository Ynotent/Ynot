#include "LoopBrowser.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <cmath>
#include <thread>

#include "AudioImporter.h"
#include "YnotFolders.h"
#include "ynot/packs.hpp"
#include "ynot/stretch.hpp"

namespace ynotapp {

namespace {
juce::File foldersFile() {
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("Ynot").getChildFile("loop-folders.txt");
}

std::vector<ynot::LoopInfo> factoryLoops() {
    std::vector<ynot::LoopInfo> out;
    for (const auto& s : ynot::packSounds()) {
        if (s.kind != "loop") continue;
        ynot::LoopInfo l = ynot::parseLoopName(s.name);
        l.id = s.id;
        l.name = s.name;
        l.factory = true;
        l.bpm = s.bpm;
        l.key = s.key;
        l.bars = s.bars;
        l.seconds = s.bpm > 0 ? s.bars * 240.0 / s.bpm : 0;
        if (s.pack.find("Break") != std::string::npos || s.key.empty()) l.category = "Drums";
        out.push_back(l);
    }
    return out;
}

// Reads the loops in these folders (with their lengths). Runs on a background thread.
std::vector<ynot::LoopInfo> scanFolders(const juce::StringArray& folders, const std::atomic<bool>& alive) {
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::vector<ynot::LoopInfo> out;
    for (const auto& path : folders) {
        const juce::File dir(path);
        if (!dir.isDirectory()) continue;
        for (const auto& entry : juce::RangedDirectoryIterator(dir, true, "*", juce::File::findFiles)) {
            if (!alive || out.size() >= 20000) return out;
            const auto f = entry.getFile();
            if (!ynot::isLoopFileName(f.getFileName().toStdString())) continue;
            auto l = ynot::parseLoopName(f.getFileName().toStdString());
            l.path = f.getFullPathName().toStdString();
            l.id = l.path;
            if (std::unique_ptr<juce::AudioFormatReader> r{fm.createReaderFor(f)}; r && r->sampleRate > 0)
                l.seconds = static_cast<double>(r->lengthInSamples) / r->sampleRate;
            if (l.seconds > 120.0) continue;  // songs, not loops
            ynot::completeLoopInfo(l);
            out.push_back(std::move(l));
        }
    }
    return out;
}

class LoopWindow : public juce::DocumentWindow {
public:
    LoopWindow(Session& s, const Theme& theme)
        : juce::DocumentWindow("Loops", theme.surface, juce::DocumentWindow::closeButton) {
        setUsingNativeTitleBar(true);
        setContentOwned(new LoopBrowser(s, theme), true);
        setResizable(true, false);
        setResizeLimits(420, 300, 2000, 1600);
        centreWithSize(getWidth(), getHeight());
        setVisible(true);
        toFront(true);
    }
    void closeButtonPressed() override { setVisible(false); }
};

std::unique_ptr<LoopWindow>& theWindow() {
    static std::unique_ptr<LoopWindow> w;
    return w;
}
}  // namespace

juce::File LoopBrowser::loopsFolder() {
    auto f = ynotFolder().getChildFile("Loops");
    f.createDirectory();
    return f;
}

juce::StringArray LoopBrowser::extraFolders() {
    juce::StringArray a;
    a.addLines(foldersFile().loadFileAsString());
    a.removeEmptyStrings();
    a.removeDuplicates(false);
    return a;
}

void LoopBrowser::addExtraFolder(const juce::File& dir) {
    auto a = extraFolders();
    a.addIfNotAlreadyThere(dir.getFullPathName());
    foldersFile().getParentDirectory().createDirectory();
    foldersFile().replaceWithText(a.joinIntoString("\n"));
}

void LoopBrowser::closeWindow() { theWindow().reset(); }

void LoopBrowser::show(Session& session, const Theme& theme, bool toggle) {
    auto& w = theWindow();
    if (w && w->isVisible() && toggle) {
        w->setVisible(false);
        session.stopPreview();
        return;
    }
    if (!w) w = std::make_unique<LoopWindow>(session, theme);
    w->setVisible(true);
    w->toFront(true);
}

LoopBrowser::LoopBrowser(Session& session, const Theme& theme) : session_(session), theme_(theme) {
    source_.addItem("All loops", 1);
    source_.addItem("Ynot Loops (factory, royalty-free)", 2);
    source_.addItem("My Loops", 3);
    source_.setSelectedId(1, juce::dontSendNotification);
    source_.onChange = [this] { refilter(); };
    addAndMakeVisible(source_);
    search_.setTextToShowWhenEmpty("Search: name, kind, key, tempo...", theme.textMuted);
    search_.onTextChange = [this] { refilter(); };
    addAndMakeVisible(search_);
    for (const auto& c : ynot::loopCategories()) {
        auto* b = cats_.add(new juce::TextButton(c));
        b->setClickingTogglesState(false);
        b->setColour(juce::TextButton::buttonOnColourId, theme.primary);
        b->onClick = [this, c] { setCategory(c); };
        addAndMakeVisible(b);
    }
    list_.setModel(this);
    list_.setRowHeight(26);
    list_.setColour(juce::ListBox::backgroundColourId, theme.background);
    list_.setMultipleSelectionEnabled(false);
    addAndMakeVisible(list_);
    previewTempo_.setToggleState(true, juce::dontSendNotification);
    follow_.setToggleState(session_.loopsFollowTempo(), juce::dontSendNotification);
    follow_.onClick = [this] { session_.setLoopsFollowTempo(follow_.getToggleState()); };
    follow_.setTooltip("Loops added to the song are stretched to its tempo");
    stop_.onClick = [this] { session_.stopPreview(); };
    add_.onClick = [this] { addToSong(list_.getSelectedRow()); };
    addFolder_.onClick = [this] {
        chooser_ = std::make_unique<juce::FileChooser>("Add a folder of loops", juce::File::getSpecialLocation(juce::File::userMusicDirectory));
        chooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [this](const juce::FileChooser& fc) {
                                  if (fc.getResult().isDirectory()) {
                                      addExtraFolder(fc.getResult());
                                      rescan();
                                  }
                              });
    };
    rescan_.onClick = [this] { rescan(); };
    openFolder_.onClick = [] { loopsFolder().startAsProcess(); };
    for (juce::Component* c : std::initializer_list<juce::Component*>{&previewTempo_, &follow_, &stop_, &add_, &addFolder_, &rescan_, &openFolder_, &status_})
        addAndMakeVisible(c);
    status_.setColour(juce::Label::textColourId, theme.textMuted);
    all_ = factoryLoops();
    setCategory("All");
    setSize(760, 560);
    rescan();
}

LoopBrowser::~LoopBrowser() {
    *alive_ = false;
    session_.stopPreview();
}

void LoopBrowser::rescan() {
    juce::StringArray folders{loopsFolder().getFullPathName()};
    folders.addArray(extraFolders());
    status_.setText("Looking for loops in " + folders.joinIntoString(", ") + "...", juce::dontSendNotification);
    std::thread([folders, alive = alive_, safe = juce::Component::SafePointer<LoopBrowser>(this)] {
        auto found = scanFolders(folders, *alive);
        juce::MessageManager::callAsync([safe, alive, found = std::move(found)]() mutable {
            if (*alive && safe) safe->scanDone(std::move(found));
        });
    }).detach();
}

void LoopBrowser::scanDone(std::vector<ynot::LoopInfo> found) {
    all_ = factoryLoops();
    const auto mine = found.size();
    for (auto& l : found) all_.push_back(std::move(l));
    refilter();
    status_.setText(juce::String(static_cast<int>(all_.size() - mine)) + " Ynot loops, " + juce::String(static_cast<int>(mine)) +
                        " of yours. Put loops in Music/Ynot/Loops or Add folder.",
                    juce::dontSendNotification);
}

void LoopBrowser::setLoopsForTesting(std::vector<ynot::LoopInfo> loops) {
    *alive_ = false;  // ignore a scan still running
    alive_ = std::make_shared<std::atomic<bool>>(true);
    all_ = std::move(loops);
    refilter();
}

void LoopBrowser::setQuery(const juce::String& q) {
    search_.setText(q, juce::dontSendNotification);
    refilter();
}

void LoopBrowser::setCategory(const juce::String& c) {
    category_ = c;
    for (auto* b : cats_) b->setToggleState(b->getButtonText() == c, juce::dontSendNotification);
    refilter();
}

void LoopBrowser::refilter() {
    const int src = source_.getSelectedId();
    std::vector<ynot::LoopInfo> pool;
    for (const auto& l : all_)
        if (src == 1 || (src == 2 && l.factory) || (src == 3 && !l.factory)) pool.push_back(l);
    shown_ = ynot::filterLoops(pool, search_.getText().toStdString(), category_.toStdString());
    list_.updateContent();
    list_.repaint();
}

int LoopBrowser::getNumRows() { return static_cast<int>(shown_.size()); }

void LoopBrowser::paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool selected) {
    if (row < 0 || row >= getNumRows()) return;
    const auto& l = shown_[static_cast<size_t>(row)];
    if (selected) g.fillAll(theme_.primary.withAlpha(0.35f));
    else if (row % 2) g.fillAll(theme_.surface.withAlpha(0.4f));
    g.setFont(juce::FontOptions(13.f));
    const int nameW = w - 330;
    g.setColour(theme_.text);
    g.drawText(juce::String(l.name), 10, 0, nameW - 14, h, juce::Justification::centredLeft, true);
    g.setColour(theme_.textMuted);
    g.drawText(juce::String(l.category), nameW, 0, 80, h, juce::Justification::centredLeft);
    g.drawText(l.bpm > 0 ? juce::String(l.bpm, l.bpm == std::round(l.bpm) ? 0 : 1) + " BPM" : juce::String("-"), nameW + 80, 0, 80, h,
               juce::Justification::centredLeft);
    g.drawText(l.key.empty() ? juce::String("-") : juce::String(l.key), nameW + 160, 0, 90, h, juce::Justification::centredLeft);
    g.drawText(l.bars > 0 ? juce::String(l.bars) + (l.bars == 1 ? " bar" : " bars") : juce::String(l.seconds, 1) + " s", nameW + 250, 0, 70, h,
               juce::Justification::centredLeft);
    if (l.factory) {
        g.setColour(theme_.secondary);
        g.fillEllipse(3.f, h / 2.f - 2.f, 4.f, 4.f);
    }
}

void LoopBrowser::listBoxItemClicked(int row, const juce::MouseEvent&) { preview(row); }
void LoopBrowser::listBoxItemDoubleClicked(int row, const juce::MouseEvent&) { addToSong(row); }

juce::File LoopBrowser::fileFor(const ynot::LoopInfo& l) {
    if (!l.factory) return juce::File(l.path);
    // Factory loops become real files (once) so they can be dragged anywhere, even to other apps.
    const auto dir = loopsFolder().getChildFile("Ynot Factory");
    dir.createDirectory();
    const auto f = dir.getChildFile(juce::File::createLegalFileName(juce::String(l.name) + " " + juce::String(juce::roundToInt(l.bpm)) + "bpm.wav"));
    if (f.existsAsFile()) return f;
    const auto audio = ynot::renderPackSound(l.id, 48000.0);
    if (audio.frames() <= 0) return {};
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> os(new juce::FileOutputStream(f));
    std::unique_ptr<juce::AudioFormatWriter> w(wav.createWriterFor(os.get(), audio.sampleRate, static_cast<unsigned>(audio.channels), 24, {}, 0));
    if (!w) return {};
    os.release();
    juce::AudioBuffer<float> buf(audio.channels, static_cast<int>(audio.frames()));
    for (int ch = 0; ch < audio.channels; ++ch)
        for (int64_t i = 0; i < audio.frames(); ++i)
            buf.setSample(ch, static_cast<int>(i), audio.samples[static_cast<size_t>(i * audio.channels + ch)]);
    w->writeFromAudioSampleBuffer(buf, 0, buf.getNumSamples());
    return f;
}

void LoopBrowser::preview(int row) {
    if (row < 0 || row >= getNumRows()) return;
    const auto l = shown_[static_cast<size_t>(row)];
    const double songBpm = session_.hasProject() ? session_.project().tempoAt(session_.positionTick()) : 120.0;
    const double ratio = previewTempo_.getToggleState() ? ynot::loopStretchRatio(l.bpm, songBpm) : 1.0;
    const int token = ++previewToken_;
    const double rate = session_.sampleRate();
    std::thread([l, ratio, rate, token, alive = alive_, safe = juce::Component::SafePointer<LoopBrowser>(this)] {
        ynot::AudioBuffer a;
        if (l.factory) a = ynot::renderPackSound(l.id, rate > 0 ? rate : 48000.0);
        else if (auto d = decodeAudioFile(juce::File(l.path)); d.ok) a = std::move(d.audio);
        if (a.frames() > 0 && std::abs(ratio - 1.0) > 0.002 && ratio >= ynot::kMinStretchRatio && ratio <= ynot::kMaxStretchRatio)
            a = ynot::timeStretch(a, ratio, l.category == "Drums" ? ynot::StretchMode::Slicing : ynot::StretchMode::Poly);
        juce::MessageManager::callAsync([safe, alive, token, a = std::move(a)]() mutable {
            if (*alive && safe && token == safe->previewToken_ && a.frames() > 0) safe->session_.previewAudio(std::move(a));
        });
    }).detach();
}

void LoopBrowser::addToSong(int row) {
    if (row < 0 || row >= getNumRows() || !session_.hasProject()) return;
    const auto l = shown_[static_cast<size_t>(row)];
    session_.stopPreview();
    if (l.factory) {
        session_.addFactoryLoop(l.id);
        status_.setText("Added \"" + juce::String(l.name) + "\" at the playhead" +
                            (session_.loopsFollowTempo() ? ", in the song's tempo." : "."),
                        juce::dontSendNotification);
        return;
    }
    const juce::File f(l.path);
    session_.setLoopTempo(f, l.bpm);
    session_.importAudioFile(f, {}, session_.positionTick(), [this, safe = juce::Component::SafePointer<LoopBrowser>(this), name = l.name](const juce::String& err) {
        if (!safe) return;
        status_.setText(err.isNotEmpty() ? err : "Added \"" + juce::String(name) + "\" at the playhead" +
                                                     (session_.loopsFollowTempo() ? ", in the song's tempo." : "."),
                        juce::dontSendNotification);
    });
}

juce::var LoopBrowser::getDragSourceDescription(const juce::SparseSet<int>& rows) {
    if (rows.isEmpty()) return {};
    return "loop:" + juce::String(rows[0]);
}

bool LoopBrowser::shouldDropFilesWhenDraggedExternally(const juce::DragAndDropTarget::SourceDetails& d, juce::StringArray& files,
                                                       bool& canMoveFiles) {
    const auto desc = d.description.toString();
    if (!desc.startsWith("loop:")) return false;
    const int row = desc.fromFirstOccurrenceOf("loop:", false, false).getIntValue();
    if (row < 0 || row >= getNumRows()) return false;
    const auto& l = shown_[static_cast<size_t>(row)];
    const auto f = fileFor(l);
    if (!f.existsAsFile()) return false;
    session_.setLoopTempo(f, l.bpm);  // dropped on a track: it follows the song's tempo
    session_.stopPreview();
    files.add(f.getFullPathName());
    canMoveFiles = false;
    return true;
}

void LoopBrowser::resized() {
    auto r = getLocalBounds().reduced(10);
    auto top = r.removeFromTop(28);
    source_.setBounds(top.removeFromLeft(240));
    top.removeFromLeft(8);
    rescan_.setBounds(top.removeFromRight(80));
    top.removeFromRight(6);
    addFolder_.setBounds(top.removeFromRight(110));
    top.removeFromRight(8);
    search_.setBounds(top);
    r.removeFromTop(8);
    auto catRow = r.removeFromTop(26);
    const int cw = catRow.getWidth() / std::max(1, cats_.size());
    for (auto* b : cats_) b->setBounds(catRow.removeFromLeft(cw).reduced(2, 0));
    r.removeFromTop(8);
    status_.setBounds(r.removeFromBottom(22));
    auto bottom = r.removeFromBottom(30);
    r.removeFromBottom(8);
    previewTempo_.setBounds(bottom.removeFromLeft(180));
    follow_.setBounds(bottom.removeFromLeft(160));
    add_.setBounds(bottom.removeFromRight(120));
    bottom.removeFromRight(6);
    stop_.setBounds(bottom.removeFromRight(70));
    bottom.removeFromRight(6);
    openFolder_.setBounds(bottom.removeFromRight(140));
    list_.setBounds(r);
}

void LoopBrowser::paint(juce::Graphics& g) { g.fillAll(theme_.surface); }

}  // namespace ynotapp
