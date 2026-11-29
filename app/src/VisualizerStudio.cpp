#include "VisualizerStudio.h"

#include "SceneVisualizer.h"

namespace ynotapp {

namespace {
struct Format {
    const char* name;
    int w, h;
};
const Format kFormats[] = {{"16:9 HD (1920 x 1080): YouTube", 1920, 1080},
                           {"9:16 (1080 x 1920): TikTok, Reels, Shorts", 1080, 1920},
                           {"1:1 (1080 x 1080): feed posts", 1080, 1080},
                           {"16:9 4K (3840 x 2160)", 3840, 2160}};
const double kLengths[] = {30, 60, 180};
}  // namespace

VisualizerStudio::VisualizerStudio(Session& session, const Theme& theme) : session_(session), theme_(theme) {
    for (const auto& t : ynot::visualTemplates()) {
        auto* b = templates_.add(new juce::TextButton(t.name));
        b->setClickingTogglesState(true);
        b->setRadioGroupId(9001);
        b->setColour(juce::TextButton::buttonOnColourId, theme.primary);
        b->setTooltip(t.description);
        b->onClick = [this, id = t.id] { selectTemplate(id); };
        addAndMakeVisible(b);
    }
    for (int i = 0; i < ynot::kVisualSyncCount; ++i) sync_.addItem(ynot::visualSyncName(static_cast<ynot::VisualSync>(i)), i + 1);
    for (int i = 0; i < ynot::kVisualSceneCount; ++i) scene_.addItem(ynot::visualSceneName(static_cast<ynot::VisualScene>(i)), i + 1);
    for (int i = 0; i < 4; ++i) format_.addItem(kFormats[i].name, i + 1);
    format_.setSelectedId(1, juce::dontSendNotification);
    length_.addItem("30 seconds from the playhead", 1);
    length_.addItem("1 minute from the playhead", 2);
    length_.addItem("Whole song (up to 3 minutes)", 3);
    length_.setSelectedId(1, juce::dontSendNotification);
    for (auto c : availableVideoCodecs()) codec_.addItem(videoCodecName(c), static_cast<int>(c) + 1);
    codec_.setSelectedItemIndex(0, juce::dontSendNotification);
    for (auto* l : {&syncLabel_, &sceneLabel_, &formatLabel_, &lengthLabel_, &codecLabel_}) {
        l->setColour(juce::Label::textColourId, theme.textMuted);
        addAndMakeVisible(*l);
    }
    for (auto* c : {&sync_, &scene_, &format_, &length_, &codec_}) addAndMakeVisible(*c);
    sync_.onChange = [this] {
        if (section_) drives_ = ynot::driveForSection(section_->analysis, static_cast<ynot::VisualSync>(sync_.getSelectedId() - 1));
        repaint();
    };
    scene_.onChange = [this] { repaint(); };
    length_.onChange = [this] { renderSection(); };
    description_.setColour(juce::Label::textColourId, theme.text);
    description_.setJustificationType(juce::Justification::topLeft);
    addAndMakeVisible(description_);
    status_.setColour(juce::Label::textColourId, theme.textMuted);
    addAndMakeVisible(status_);
    rights_.setText("Made on this device by Ynot's own generative visuals: no watermark, no stock footage or licensed "
                    "imagery, so the video is yours to use commercially (your music's own rights still apply).",
                    juce::dontSendNotification);
    rights_.setColour(juce::Label::textColourId, theme.textMuted);
    rights_.setFont(juce::FontOptions(theme.bodySize - 2.f));
    rights_.setJustificationType(juce::Justification::topLeft);
    addAndMakeVisible(rights_);
    play_.onClick = [this] { togglePreviewPlay(); };
    export_.setColour(juce::TextButton::buttonColourId, theme.primary);
    export_.onClick = [this] { exportVideo(); };
    addAndMakeVisible(play_);
    addAndMakeVisible(export_);
    progressBar_ = new juce::ProgressBar(progress_);
    addChildComponent(progressBar_);
    selectTemplate(templateId_);
    setSize(1100, 720);
    renderSection();
    startTimerHz(30);
}

VisualizerStudio::~VisualizerStudio() {
    stopTimer();
    cancel_->store(true);
    if (playing_) session_.stopPreview();
    delete progressBar_;
}

void VisualizerStudio::show(Session& session, const Theme& theme) {
    if (!session.hasProject()) return;
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned(new VisualizerStudio(session, theme));
    o.dialogTitle = "Visualizer Studio";
    o.dialogBackgroundColour = theme.surface;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = true;
    o.launchAsync();
}

void VisualizerStudio::selectTemplate(const std::string& id) {
    const auto* t = ynot::findVisualTemplate(id);
    if (!t) return;
    templateId_ = id;
    const auto& all = ynot::visualTemplates();
    for (int i = 0; i < templates_.size(); ++i)
        templates_[i]->setToggleState(all[static_cast<size_t>(i)].id == id, juce::dontSendNotification);
    sync_.setSelectedId(static_cast<int>(t->sync) + 1, juce::sendNotificationSync);
    scene_.setSelectedId(static_cast<int>(t->scene) + 1, juce::dontSendNotification);
    const auto* look = ynot::findVideoLook(t->lookId);
    description_.setText(juce::String(t->description) + (look ? "\nColour grade: " + juce::String(look->name) : juce::String()),
                         juce::dontSendNotification);
    repaint();
}

VideoCodec VisualizerStudio::codec() const {
    return static_cast<VideoCodec>(std::max(0, codec_.getSelectedId() - 1));
}

ynot::VideoEdit VisualizerStudio::makeEdit() const {
    ynot::VideoEdit e;
    const auto* t = ynot::findVisualTemplate(templateId_);
    const auto& fmt = kFormats[std::clamp(format_.getSelectedId() - 1, 0, 3)];
    e.width = fmt.w;
    e.height = fmt.h;
    e.fps = 30;
    e.lookId = t ? t->lookId : "cinematic";
    e.visualSync = std::max(0, sync_.getSelectedId() - 1);
    if (t) e.visualColours = t->colours;
    e.visualizerOverlay = false;
    e.title = session_.hasProject() ? session_.project().name : std::string();
    if (section_) {
        e.songStart = section_->start;
        e.duration = section_->duration;
    }
    ynot::VideoClip c;
    c.id = "scene";
    c.kind = ynot::VideoClipKind::Visualizer;
    c.style = 3 + std::max(0, scene_.getSelectedId() - 1);
    c.duration = e.duration;
    c.lane = 0;
    e.clips.push_back(c);
    return e;
}

void VisualizerStudio::renderSection() {
    if (!session_.hasProject()) return;
    cancel_->store(true);
    cancel_ = std::make_shared<std::atomic<bool>>(false);
    section_.reset();
    drives_.clear();
    const double songEnd = ynot::TempoMap(session_.project()).tickToSeconds(static_cast<double>(session_.project().endTick()));
    const int li = std::clamp(length_.getSelectedId() - 1, 0, 2);
    double start = li == 2 ? 0.0 : std::max(0.0, session_.positionSeconds());
    if (songEnd > 1 && start >= songEnd - 1) start = 0;
    const double dur = std::clamp(li == 2 ? songEnd : kLengths[li], 4.0, ynot::kMaxVideoSeconds);
    status_.setText("Listening to your song (" + juce::String(dur, 0) + " s)...", juce::dontSendNotification);
    auto job = std::make_shared<ExportJob>(prepareVideoSection(session_, start, dur));
    const ynot::Project project = session_.project();
    auto cancel = cancel_;
    std::weak_ptr<bool> alive = alive_;
    juce::Component::SafePointer<VisualizerStudio> safe(this);
    juce::Thread::launch([job, project, start, dur, cancel, alive, safe] {
        auto s = std::make_shared<VideoSection>(renderVideoSection(*job, project, start, dur, 30, [cancel](double) { return !cancel->load(); }));
        if (cancel->load()) return;
        juce::MessageManager::callAsync([s, alive, safe, cancel] {
            if (alive.expired() || !safe || cancel->load()) return;
            safe->setSectionForTesting(s);
        });
    });
}

void VisualizerStudio::setSectionForTesting(std::shared_ptr<VideoSection> s) {
    section_ = std::move(s);
    drives_ = ynot::driveForSection(section_->analysis, static_cast<ynot::VisualSync>(std::max(0, sync_.getSelectedId() - 1)));
    frame_ = 0;
    status_.setText("Ready: " + juce::String(static_cast<int>(section_->analysis.beatFrames.size())) + " beats found" +
                        (section_->analysis.bpm > 0 ? " (" + juce::String(std::lround(section_->analysis.bpm)) + " BPM)" : juce::String()) +
                        ". Play the preview, then Export.",
                    juce::dontSendNotification);
    repaint();
}

void VisualizerStudio::togglePreviewPlay() {
    if (!section_) return;
    if (playing_) {
        playing_ = false;
        session_.stopPreview();
        play_.setButtonText("Play preview");
        return;
    }
    playing_ = true;
    frame_ = 0;
    playStart_ = juce::Time::getMillisecondCounterHiRes();
    session_.previewAudio(section_->audio);
    play_.setButtonText("Stop preview");
}

void VisualizerStudio::timerCallback() {
    if (!section_) return;
    const int frames = static_cast<int>(section_->analysis.frames.size());
    if (playing_) {
        frame_ = static_cast<int>((juce::Time::getMillisecondCounterHiRes() - playStart_) / 1000.0 * 30.0);
        if (frame_ >= frames || !session_.isPreviewing()) {
            playing_ = false;
            play_.setButtonText("Play preview");
            frame_ = 0;
        }
    }
    repaint(previewArea());
}

juce::Rectangle<int> VisualizerStudio::previewArea() const {
    auto r = getLocalBounds().reduced(16);
    r.removeFromLeft(380);
    r.removeFromBottom(70);
    const auto& fmt = kFormats[std::clamp(format_.getSelectedId() - 1, 0, 3)];
    const float aspect = static_cast<float>(fmt.w) / static_cast<float>(fmt.h);
    int w = r.getWidth(), h = static_cast<int>(static_cast<float>(w) / aspect);
    if (h > r.getHeight()) h = r.getHeight(), w = static_cast<int>(static_cast<float>(h) * aspect);
    return r.withSizeKeepingCentre(w, h);
}

void VisualizerStudio::paint(juce::Graphics& g) {
    g.fillAll(theme_.surface);
    const auto area = previewArea().toFloat();
    if (!section_ || section_->analysis.frames.empty()) {
        g.setColour(juce::Colours::black);
        g.fillRect(area);
        g.setColour(theme_.textMuted);
        g.drawText("Getting the preview ready...", area, juce::Justification::centred);
        return;
    }
    const auto* t = ynot::findVisualTemplate(templateId_);
    const int f = std::clamp(frame_, 0, static_cast<int>(section_->analysis.frames.size()) - 1);
    const ynot::SceneDrive d = drives_.empty() ? ynot::SceneDrive{} : drives_[static_cast<size_t>(std::min(f, static_cast<int>(drives_.size()) - 1))];
    drawScene(g, area, static_cast<ynot::VisualScene>(std::max(0, scene_.getSelectedId() - 1)), section_->analysis.frames[static_cast<size_t>(f)],
              d, sceneColours(t ? t->colours : std::array<uint32_t, 3>{0x7c5cff, 0x2bd9a8, 0xffb547}));
    g.setColour(theme_.border);
    g.drawRect(area, 1.f);
}

void VisualizerStudio::resized() {
    auto r = getLocalBounds().reduced(16);
    auto left = r.removeFromLeft(364);
    auto grid = left.removeFromTop(((templates_.size() + 1) / 2) * 44);
    const int w = grid.getWidth() / 2;
    for (int i = 0; i < templates_.size(); ++i)
        templates_[i]->setBounds(grid.getX() + (i % 2) * w, grid.getY() + (i / 2) * 44, w - 6, 38);
    left.removeFromTop(8);
    description_.setBounds(left.removeFromTop(54));
    auto row = [&](juce::Label& l, juce::ComboBox& c) {
        l.setBounds(left.removeFromTop(20));
        c.setBounds(left.removeFromTop(28));
        left.removeFromTop(6);
    };
    row(syncLabel_, sync_);
    row(sceneLabel_, scene_);
    row(formatLabel_, format_);
    row(lengthLabel_, length_);
    row(codecLabel_, codec_);
    rights_.setBounds(left.removeFromTop(64));
    auto bottom = r.removeFromBottom(54);
    export_.setBounds(bottom.removeFromRight(170).withSizeKeepingCentre(170, 38));
    bottom.removeFromRight(8);
    play_.setBounds(bottom.removeFromRight(140).withSizeKeepingCentre(140, 38));
    bottom.removeFromRight(8);
    progressBar_->setBounds(bottom.removeFromBottom(18).removeFromLeft(std::min(300, bottom.getWidth())));
    status_.setBounds(bottom);
}

void VisualizerStudio::exportVideo() {
    if (!section_ || busy_) return;
    if (playing_) togglePreviewPlay();
    const auto edit = makeEdit();
    if (!codecSupportsSize(codec(), edit.width, edit.height)) {
        status_.setText(videoCodecName(codec()) + " can't make " + juce::String(edit.width) + " x " + juce::String(edit.height) +
                            " on this computer; choose another file type or format.",
                        juce::dontSendNotification);
        return;
    }
    const auto* t = ynot::findVisualTemplate(templateId_);
    const auto name = juce::File::createLegalFileName(juce::String(session_.project().name) + " - " + (t ? juce::String(t->name) : "Visualizer"));
    chooser_ = std::make_unique<juce::FileChooser>(
        "Export the visualizer video",
        juce::File::getSpecialLocation(juce::File::userMoviesDirectory).getChildFile(name + videoFileExtension(codec())),
        "*" + videoFileExtension(codec()));
    juce::Component::SafePointer<VisualizerStudio> safe(this);
    chooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles, [safe, edit](const juce::FileChooser& fc) {
        if (!safe || fc.getResult() == juce::File()) return;
        const auto c = safe->codec();
        auto out = fc.getResult().withFileExtension(videoFileExtension(c).substring(1));
        safe->busy_ = true;
        safe->export_.setEnabled(false);
        safe->progress_ = 0;
        safe->progressBar_->setVisible(true);
        const auto section = safe->section_;
        const auto dir = videoMediaDir(safe->session_);
        auto cancel = safe->cancel_;
        std::weak_ptr<bool> alive = safe->alive_;
        juce::Thread::launch([safe, edit, section, dir, out, cancel, alive, c] {
            const auto err = exportMusicVideo(edit, *section, dir, out, [safe, alive, cancel](double p) {
                juce::MessageManager::callAsync([safe, alive, p] {
                    if (!alive.expired() && safe) safe->progress_ = p;
                });
                return !cancel->load();
            }, c);
            juce::MessageManager::callAsync([safe, alive, err, out] {
                if (alive.expired() || !safe) return;
                safe->busy_ = false;
                safe->export_.setEnabled(true);
                safe->progressBar_->setVisible(false);
                safe->status_.setText(err.isEmpty() ? "Saved " + out.getFileName() + " (" + juce::String(out.getSize() / (1024.0 * 1024.0), 1) + " MB)."
                                                    : "Export failed: " + err,
                                      juce::dontSendNotification);
                if (err.isEmpty()) out.revealToUser();
            });
        });
    });
}

}  // namespace ynotapp
