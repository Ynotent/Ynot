#include "AiVideoPanel.h"

#include "MovieReader.h"
#include "VideoWriter.h"

namespace ynotapp {

juce::File aiVideoEngineDir() {
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("Ynot").getChildFile("ai-video");
}

int aiVideoPreviewState = 0;

bool aiVideoEngineReady() {
    if (aiVideoPreviewState) return aiVideoPreviewState == 2;
    const auto dir = aiVideoEngineDir().getFullPathName().toStdString();
    return juce::File(ynot::aiVideoPython(dir)).existsAsFile() &&
           juce::File(ynot::aiVideoModelDir(dir)).getChildFile("config.json").existsAsFile();
}

bool aiVideoSupportedHere(juce::String* why) {
    if (aiVideoPreviewState) return true;
#if JUCE_MAC
#if JUCE_ARM
    return true;
#else
    // An Intel build (or Rosetta) can still launch the arm64 engine on Apple silicon.
    if (juce::SystemStats::getCpuModel().containsIgnoreCase("Apple")) return true;
    if (why) *why = "AI video needs a Mac with Apple silicon (M1 or later).";
    return false;
#endif
#else
    if (why) *why = "AI video runs on a Mac with Apple silicon (M1 or later) for now.";
    return false;
#endif
}

namespace {
juce::File findUv() {
    const auto home = juce::File::getSpecialLocation(juce::File::userHomeDirectory);
    for (const auto& f : {home.getChildFile(".local/bin/uv"), home.getChildFile(".cargo/bin/uv"), juce::File("/opt/homebrew/bin/uv"),
                          juce::File("/usr/local/bin/uv")})
        if (f.existsAsFile()) return f;
    return {};
}
}  // namespace

AiVideoPanel::AiVideoPanel(const Theme& theme, juce::File outputDir, int aspect, juce::File photo)
    : theme_(theme), outputDir_(std::move(outputDir)), photo_(std::move(photo)) {
    title_.setText("AI Video (Wan 2.2, on this Mac)", juce::dontSendNotification);
    title_.setFont(juce::FontOptions(theme.titleSize, juce::Font::bold));
    title_.setColour(juce::Label::textColourId, theme.text);
    info_.setColour(juce::Label::textColourId, theme.textMuted);
    info_.setJustificationType(juce::Justification::topLeft);
    status_.setColour(juce::Label::textColourId, theme.secondary);
    for (auto* c : {&title_, &info_, &status_}) addAndMakeVisible(*c);
    const auto ramGB = juce::SystemStats::getMemorySizeInMegabytes() / 1024;
    precision_.addItem("8-bit model (best quality, for 32 GB and up)", 1);
    precision_.addItem("4-bit model (lighter, for 24 GB)", 2);
    precision_.setSelectedItemIndex(ramGB >= 30 ? 0 : 1, juce::dontSendNotification);
    deleteOriginal_.setToggleState(true, juce::dontSendNotification);
    deleteOriginal_.setColour(juce::ToggleButton::textColourId, theme.text);
    prompt_.setMultiLine(true, true);
    prompt_.setReturnKeyStartsNewLine(true);
    prompt_.setTextToShowWhenEmpty("Describe the shot: subject, action, place, light, camera. e.g. \"A singer on a rooftop "
                                   "at night, neon city behind, slow dolly in, rain, cinematic\"",
                                   theme.textMuted);
    negative_.setTextToShowWhenEmpty("Avoid (optional): blurry, distorted hands, text, watermark", theme.textMuted);
    negative_.setText("blurry, low quality, distorted, deformed hands, text, watermark", false);
    aspect_.addItemList({"Vertical 9:16 (704x1280)", "Wide 16:9 (1280x704)", "Square (960x960)"}, 1);
    aspect_.setSelectedItemIndex(std::clamp(aspect, 0, 2), juce::dontSendNotification);
    quality_.addItemList({"Final (40 steps, best)", "Draft (20 steps, about twice as fast)"}, 1);
    quality_.setSelectedItemIndex(0, juce::dontSendNotification);
    seconds_.setRange(1, ynot::kAiVideoMaxTotalSeconds, 0.5);
    seconds_.setTooltip("Length: up to 30 s as one continuous shot (longer takes longer: about 6 times as long for 30 s as for 5 s)");
    seconds_.setValue(5, juce::dontSendNotification);
    seconds_.setTextValueSuffix(" s");
    seconds_.setTextBoxStyle(juce::Slider::TextBoxRight, false, 50, 20);
    usePhoto_.setButtonText(photo_.existsAsFile() ? "Animate the selected photo: " + photo_.getFileName()
                                                  : juce::String("Animate a photo (select one in the Browser first)"));
    usePhoto_.setEnabled(photo_.existsAsFile());
    usePhoto_.setToggleState(photo_.existsAsFile(), juce::dontSendNotification);
    usePhoto_.setColour(juce::ToggleButton::textColourId, theme.text);
    log_.setMultiLine(true);
    log_.setReadOnly(true);
    log_.setFont(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), 11.f, juce::Font::plain));
    log_.setColour(juce::TextEditor::backgroundColourId, theme.background);
    log_.setColour(juce::TextEditor::textColourId, theme.text);
    log_.setColour(juce::TextEditor::outlineColourId, theme.border);
    log_.setTextToShowWhenEmpty("Progress shows here.", theme.textMuted);
    copyLog_.setTooltip("Copy the whole setup log (to send it if something goes wrong)");
    copyLog_.onClick = [this] {
        juce::SystemClipboard::copyTextToClipboard(logFile().loadFileAsString());
        status_.setText("Log copied. It's also saved at " + logFile().getFullPathName(), juce::dontSendNotification);
    };
    setup_.onClick = [this] { setUp(); };
    generate_.onClick = [this] { generate(); };
    cancel_.onClick = [this] { cancel(); };
    close_.onClick = [this] {
        if (auto* w = findParentComponentOfClass<juce::DialogWindow>()) w->exitModalState(0);
    };
    for (juce::Component* c : std::initializer_list<juce::Component*>{&setup_, &generate_, &cancel_, &close_, &copyLog_, &deleteOriginal_,
                                                                      &usePhoto_, &quality_, &aspect_, &precision_, &seconds_,
                                                                      &prompt_, &negative_, &log_})
        addAndMakeVisible(*c);
    refresh();
    startTimerHz(4);
    setSize(760, 680);
}

AiVideoPanel::~AiVideoPanel() {
    *alive_ = false;
    cancelFlag_->store(true);
    stopTimer();
}

void AiVideoPanel::show(const Theme& theme, const juce::File& outputDir, int aspect, const juce::File& photo,
                        std::function<void(const juce::File&)> onClipMade) {
    auto* p = new AiVideoPanel(theme, outputDir, aspect, photo);
    p->onClipMade = std::move(onClipMade);
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned(p);
    o.dialogTitle = "AI Video";
    o.dialogBackgroundColour = theme.surface;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = true;
    o.launchAsync();
}

void AiVideoPanel::refresh() {
    juce::String why;
    const bool here = aiVideoSupportedHere(&why);
    const bool ready = aiVideoEngineReady();
    const auto freeGB = aiVideoEngineDir().getParentDirectory().getBytesFreeOnVolume() / (1024LL * 1024 * 1024);
    juce::String text;
    if (!here) {
        text = why;
    } else if (!ready) {
        text << "Free and private: Ynot sets up the open Wan 2.2 video model on this Mac (about 24 GB to download once, "
                "about 6-11 GB after converting; " << freeGB << " GB free now). After that, clips are made offline. "
                "Each 5-second clip takes several minutes on an M2.";
        const auto ramGB = juce::SystemStats::getMemorySizeInMegabytes() / 1024;
        if (ramGB < 24)
            text << " Note: this Mac has " << ramGB << " GB of memory; the video model needs about 24 GB, so making clips "
                    "may be very slow or fail even after setup.";
    } else {
        text << "Ready. Clips are up to 5 seconds at about 720p, 24 fps; chain clips (animate the last frame) for longer "
                "shots. Ynot's looks and colour tools then make them match your video.";
    }
    info_.setText(text, juce::dontSendNotification);
    setup_.setVisible(here && !ready);
    precision_.setVisible(here && !ready);
    deleteOriginal_.setVisible(here && !ready);
    for (juce::Component* c : std::initializer_list<juce::Component*>{&generate_, &prompt_, &negative_, &aspect_, &quality_,
                                                                      &seconds_, &usePhoto_})
        c->setVisible(here && ready);
    setup_.setEnabled(!running_);
    generate_.setEnabled(!running_);
    cancel_.setVisible(running_);
    resized();
}

void AiVideoPanel::resized() {
    auto r = getLocalBounds().reduced(14);
    title_.setBounds(r.removeFromTop(28));
    info_.setBounds(r.removeFromTop(70));
    r.removeFromTop(6);
    auto bottom = r.removeFromBottom(30);
    close_.setBounds(bottom.removeFromRight(90));
    bottom.removeFromRight(8);
    copyLog_.setBounds(bottom.removeFromRight(90));
    bottom.removeFromRight(8);
    cancel_.setBounds(bottom.removeFromRight(90));
    status_.setBounds(bottom);
    r.removeFromBottom(6);
    if (setup_.isVisible()) {
        precision_.setBounds(r.removeFromTop(26));
        r.removeFromTop(4);
        deleteOriginal_.setBounds(r.removeFromTop(24));
        r.removeFromTop(6);
        setup_.setBounds(r.removeFromTop(32));
        r.removeFromTop(8);
    } else if (generate_.isVisible()) {
        prompt_.setBounds(r.removeFromTop(90));
        r.removeFromTop(4);
        negative_.setBounds(r.removeFromTop(26));
        r.removeFromTop(4);
        auto row = r.removeFromTop(26);
        aspect_.setBounds(row.removeFromLeft(row.getWidth() / 2).reduced(2, 0));
        quality_.setBounds(row.reduced(2, 0));
        r.removeFromTop(4);
        row = r.removeFromTop(26);
        seconds_.setBounds(row.removeFromLeft(row.getWidth() / 2).reduced(2, 0));
        usePhoto_.setBounds(row.reduced(2, 0));
        r.removeFromTop(6);
        generate_.setBounds(r.removeFromTop(32));
        r.removeFromTop(8);
    }
    log_.setBounds(r);
}

void AiVideoPanel::paint(juce::Graphics& g) { g.fillAll(theme_.surface); }

void AiVideoPanel::log(const juce::String& line) {
    const juce::ScopedLock l(logBuf_->lock);
    logBuf_->lines.add(line);
}

void AiVideoPanel::timerCallback() {
    juce::StringArray lines;
    {
        const juce::ScopedLock l(logBuf_->lock);
        lines.swapWith(logBuf_->lines);
    }
    if (!lines.isEmpty()) {
        logFile().getParentDirectory().createDirectory();
        logFile().appendText(lines.joinIntoString("\n") + "\n");
        log_.moveCaretToEnd();
        log_.insertTextAtCaret(lines.joinIntoString("\n") + "\n");
        // Keep the log from growing without bound (progress bars print a lot).
        if (log_.getTotalNumChars() > 60000) log_.setText(log_.getText().getLastCharacters(30000), false);
    }
    if (running_) {
        const int secs = static_cast<int>((juce::Time::getMillisecondCounterHiRes() - started_) / 1000.0);
        status_.setText(stepLabel_ + "  (" + juce::String(secs / 60) + ":" + juce::String(secs % 60).paddedLeft('0', 2) + ")",
                        juce::dontSendNotification);
    }
}

void AiVideoPanel::runSteps(std::vector<ynot::Command> steps, std::function<void(bool, const juce::String&)> done) {
    running_ = true;
    cancelFlag_->store(false);
    started_ = juce::Time::getMillisecondCounterHiRes();
    refresh();
    auto cancel = cancelFlag_;
    std::weak_ptr<bool> alive = alive_;
    juce::Component::SafePointer<AiVideoPanel> safe(this);
    auto logBuf = logBuf_;
    auto log = [logBuf](const juce::String& line) {
        const juce::ScopedLock l(logBuf->lock);
        logBuf->lines.add(line);
    };
    juce::Thread::launch([log, steps, done, cancel, alive, safe] {
        bool ok = true;
        juce::String tail;
        for (const auto& step : steps) {
            if (cancel->load()) {
                ok = false;
                break;
            }
            juce::MessageManager::callAsync([safe, label = juce::String(step.label)] {
                if (safe) safe->stepLabel_ = label + "...";
            });
            log("$ " + juce::String(step.label));
            juce::StringArray argv;
            // No telemetry from the Python tools: the engine stays private.
            argv.addArray({"/usr/bin/env", "HF_HUB_DISABLE_TELEMETRY=1", "DO_NOT_TRACK=1", "PYTHONUNBUFFERED=1"});
            for (const auto& a : step.argv) argv.add(juce::String(a));
            juce::ChildProcess proc;
            if (!proc.start(argv, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr)) {
                log("Couldn't start: " + juce::String(step.argv.front()));
                tail = "Couldn't start " + juce::String(step.argv.front()) + " (" + juce::String(step.label) + ")";
                ok = false;
                break;
            }
            char buf[4096];
            juce::String partial;
            while (true) {
                if (cancel->load()) {
                    proc.kill();
                    ok = false;
                    break;
                }
                const int n = proc.readProcessOutput(buf, sizeof(buf));
                if (n <= 0) {
                    if (!proc.isRunning()) break;
                    juce::Thread::sleep(50);
                    continue;
                }
                partial += juce::String::fromUTF8(buf, n);
                // Progress bars rewrite the line with \r: treat it as a new line.
                partial = partial.replace("\r", "\n");
                while (partial.containsChar('\n')) {
                    const auto line = partial.upToFirstOccurrenceOf("\n", false, false);
                    partial = partial.fromFirstOccurrenceOf("\n", false, false);
                    if (line.trim().isNotEmpty()) {
                        log(line);
                        tail = (tail + "\n" + line).getLastCharacters(2000);
                    }
                }
            }
            if (!ok) break;
            const auto code = proc.getExitCode();
            if (code != 0) {
                log("Step failed (exit code " + juce::String(static_cast<int>(code)) + ").");
                tail = (tail + "\n" + juce::String(step.label) + " failed (exit code " + juce::String(static_cast<int>(code)) + ")").getLastCharacters(2000);
                ok = false;
                break;
            }
        }
        juce::MessageManager::callAsync([safe, ok, tail, done] {
            if (!safe) return;
            safe->running_ = false;
            safe->refresh();
            done(ok, tail);
        });
    });
}

juce::File AiVideoPanel::logFile() { return aiVideoEngineDir().getChildFile("setup-log.txt"); }

void AiVideoPanel::setUp() {
    const auto dir = aiVideoEngineDir();
    if (!dir.createDirectory()) {
        status_.setText("Couldn't create " + dir.getFullPathName(), juce::dontSendNotification);
        return;
    }
    log("---- " + juce::Time::getCurrentTime().toString(true, true) + ": setting up AI Video in " + dir.getFullPathName());
    // Room: the download (~24 GB) and the converted model (~6 GB at 4-bit, ~11 GB at 8-bit) exist
    // together for a while. Whatever is already downloaded counts as done.
    const auto freeGB = dir.getBytesFreeOnVolume() / (1024LL * 1024 * 1024);
    juce::int64 downloaded = 0;
    for (const auto& e : juce::RangedDirectoryIterator(dir.getChildFile("Wan2.2-TI2V-5B"), true, "*", juce::File::findFiles))
        downloaded += e.getFileSize();
    const auto needGB = (precision_.getSelectedItemIndex() == 0 ? 36 : 31) - downloaded / (1024LL * 1024 * 1024);
    if (freeGB < needGB && !juce::SystemStats::getEnvironmentVariable("YNOT_AI_VIDEO_TEST", {}).isNotEmpty()) {
        const auto msg = "Not enough free disk space: setup needs about " + juce::String(needGB) +
                         " GB free while it downloads and converts (" + juce::String(freeGB) +
                         " GB free now). Free some space, or choose the 4-bit model, and click Set Up again.";
        log(msg);
        status_.setText(msg, juce::dontSendNotification);
        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "AI Video", msg);
        return;
    }
    status_.setText("Starting setup...", juce::dontSendNotification);
    auto uv = findUv();
    const bool needUv = !uv.existsAsFile();
    if (needUv) uv = juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile(".local/bin/uv");
    const int bits = precision_.getSelectedItemIndex() == 0 ? 8 : 4;
    std::vector<ynot::Command> steps;
    for (auto& c : ynot::aiVideoSetupCommands(uv.getFullPathName().toStdString(), dir.getFullPathName().toStdString(), bits)) {
        steps.push_back(c);
        if (needUv && steps.size() == 1)  // right after the internet check
            // uv (Astral, MIT/Apache) manages a private Python for the engine; it installs into ~/.local/bin.
            steps.push_back({"Installing uv (manages the engine's own Python)",
                             {"/bin/sh", "-c", "curl -LsSf https://astral.sh/uv/install.sh | env UV_NO_MODIFY_PATH=1 sh"}});
    }
    if (deleteOriginal_.getToggleState())
        steps.push_back({"Removing the original download (keeping the converted model)",
                         {"/bin/rm", "-rf", dir.getChildFile("Wan2.2-TI2V-5B").getFullPathName().toStdString()}});
    juce::Component::SafePointer<AiVideoPanel> safe(this);
    runSteps(steps, [safe](bool ok, const juce::String& tail) {
        if (!safe) return;
        safe->status_.setText(ok ? "AI Video is set up. Describe a shot and click Generate Clip."
                                 : "Setup stopped. Click Set Up again to continue (finished steps are quick), or Copy log.",
                              juce::dontSendNotification);
        if (!ok && !safe->cancelFlag_->load())
            juce::AlertWindow::showMessageBoxAsync(
                juce::MessageBoxIconType::WarningIcon, "AI Video setup stopped",
                "The last lines were:\n\n" + tail.getLastCharacters(700).trim() +
                    "\n\nClick Set Up again to retry (it continues where it stopped). If it keeps stopping, click Copy log "
                    "and send it.");
    });
}

void AiVideoPanel::generate() {
    ynot::AiVideoRequest r;
    r.prompt = prompt_.getText().toStdString();
    const auto problem = ynot::aiVideoPromptProblem(r.prompt);
    if (!problem.empty()) {
        status_.setText(problem, juce::dontSendNotification);
        return;
    }
    r.negativePrompt = negative_.getText().toStdString();
    r.aspect = aspect_.getSelectedItemIndex();
    r.seconds = seconds_.getValue();
    r.steps = quality_.getSelectedItemIndex() == 1 ? 20 : 40;
    r.seed = juce::Random::getSystemRandom().nextInt(1 << 30);  // one look for the whole shot
    if (usePhoto_.getToggleState() && photo_.existsAsFile()) r.imagePath = photo_.getFullPathName().toStdString();
    outputDir_.createDirectory();
    const auto stamp = juce::Time::getCurrentTime().formatted("%Y%m%d-%H%M%S");
    const auto out = outputDir_.getChildFile("ai-" + stamp + ".mp4");
    // A long shot is made as one continuous take: each part continues from the last frame
    // of the one before, then they're joined into one file (no cuts).
    const auto parts = ynot::aiVideoParts(r.seconds);
    const auto work = outputDir_.getChildFile(".ai-parts-" + stamp);
    work.createDirectory();
    auto state = std::make_shared<ChainState>();
    state->request = r;
    state->parts = parts;
    state->out = out;
    state->work = work;
    generatePart(state, 0);
}

void AiVideoPanel::generatePart(std::shared_ptr<ChainState> st, size_t index) {
    juce::Component::SafePointer<AiVideoPanel> safe(this);
    if (index >= st->parts.size()) {
        joinParts(st);
        return;
    }
    auto r = st->request;
    r.seconds = st->parts[index];
    if (index > 0) r.imagePath = st->work.getChildFile("part" + juce::String(static_cast<int>(index)) + "-last.png").getFullPathName().toStdString();
    const auto partFile = st->work.getChildFile("part" + juce::String(static_cast<int>(index + 1)) + ".mp4");
    const auto dir = aiVideoEngineDir().getFullPathName().toStdString();
    // "auto": the generator is found wherever this engine version keeps it.
    std::vector<ynot::Command> step{ynot::aiVideoGenerateCommand(dir, "auto", r, partFile.getFullPathName().toStdString())};
    const auto total = juce::String(st->request.seconds, 1);
    step[0].label = st->parts.size() == 1
                        ? "Generating " + total.toStdString() + " s"
                        : ("Generating " + total + " s: part " + juce::String(static_cast<int>(index + 1)) + " of " +
                           juce::String(static_cast<int>(st->parts.size())))
                              .toStdString();
    runSteps(step, [safe, st, index, partFile](bool ok, const juce::String&) {
        if (!safe) return;
        if (!ok || !partFile.existsAsFile()) {
            safe->status_.setText("The video wasn't made. See the log (Copy log).", juce::dontSendNotification);
            return;
        }
        st->files.push_back(partFile);
        if (index + 1 < st->parts.size()) {
            // The next part starts from this part's last frame.
            juce::String err;
            auto movie = openMovie(partFile, err);
            juce::Image last;
            if (!movie || !movie->frameAt(std::max(0.0, movie->duration - 0.5 / std::max(1.0, movie->fps)), last) || !last.isValid()) {
                safe->status_.setText("Couldn't read the end of part " + juce::String(static_cast<int>(index + 1)) + ": " + err,
                                      juce::dontSendNotification);
                return;
            }
            const auto png = st->work.getChildFile("part" + juce::String(static_cast<int>(index + 1)) + "-last.png");
            png.deleteFile();
            juce::FileOutputStream os(png);
            juce::PNGImageFormat().writeImageToStream(last, os);
        }
        safe->generatePart(st, index + 1);
    });
}

void AiVideoPanel::joinParts(std::shared_ptr<ChainState> st) {
    juce::Component::SafePointer<AiVideoPanel> safe(this);
    auto done = [safe, st](bool ok, juce::String err) {
        if (!safe) return;
        if (ok && st->out.existsAsFile()) {
            st->work.deleteRecursively();
            safe->status_.setText("Made " + st->out.getFileName() + " (" + juce::String(st->request.seconds, 1) +
                                      " s, one continuous shot). It's in the Browser: add it with E, W or Q.",
                                  juce::dontSendNotification);
            if (safe->onClipMade) safe->onClipMade(st->out);
        } else {
            safe->status_.setText("Couldn't join the parts: " + err, juce::dontSendNotification);
        }
    };
    if (st->files.size() == 1) {  // one part: it is the video
        const bool ok = st->files[0].moveFileTo(st->out);
        done(ok, ok ? juce::String() : "couldn't move the file");
        return;
    }
    status_.setText("Joining the parts into one " + juce::String(st->request.seconds, 1) + " s video...", juce::dontSendNotification);
    juce::Thread::launch([st, done] {
        juce::String err;
        std::unique_ptr<VideoWriter> writer;
        bool ok = true;
        for (size_t i = 0; i < st->files.size() && ok; ++i) {
            auto movie = openMovie(st->files[i], err);
            if (!movie) {
                ok = false;
                break;
            }
            if (!writer) {
                VideoSpec spec;
                spec.codec = VideoCodec::H264;
                spec.width = movie->width;
                spec.height = movie->height;
                spec.fps = static_cast<int>(std::lround(movie->fps > 1 ? movie->fps : ynot::kAiVideoFps));
                spec.videoKbps = 20000;
                writer = openVideoWriter(st->out, spec, err);
                if (!writer) {
                    ok = false;
                    break;
                }
            }
            const double fps = movie->fps > 1 ? movie->fps : ynot::kAiVideoFps;
            const int frames = static_cast<int>(std::floor(movie->duration * fps + 1e-6));
            juce::Image frame;
            // Each part after the first starts on the previous part's last frame: skip it.
            for (int f = i == 0 ? 0 : 1; f < frames; ++f) {
                if (!movie->frameAt((f + 0.5) / fps, frame) || !writer->writeFrame(frame)) {
                    ok = false;
                    err = writer->error.isNotEmpty() ? writer->error : juce::String("couldn't read a frame");
                    break;
                }
            }
        }
        if (writer && !writer->finish()) {
            ok = false;
            err = writer->error;
        }
        juce::MessageManager::callAsync([done, ok, err] { done(ok, err); });
    });
}

void AiVideoPanel::cancel() { cancelFlag_->store(true); }

}  // namespace ynotapp
