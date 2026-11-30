// Ynot application entry point (all platforms).
//
//   Ynot                        normal GUI launch
//   Ynot --smoke-test <dir>     headless check of the JUCE <-> core integration (CI)
//   Ynot --open <dir>           open a project at launch (--show-keys: on-screen keyboard open)
//   Ynot --simulate-audio       run the audio callback in real time without hardware (UI tests)
//   Ynot --screenshot <png> <w> <h> [--open <dir>] [--layout-as ios|android|macos|windows]
//                               render the UI at a size and exit (layout checks)
#include <juce_gui_extra/juce_gui_extra.h>

#include <iostream>

#include "AiPanel.h"
#include "CollabSession.h"
#include "CollabPanel.h"
#include "HelpPanel.h"
#include "TutorialPanel.h"
#include "CreatorPanels.h"
#include "MixAssistantPanel.h"
#include "MainComponent.h"
#include "SunoFolder.h"
#include "LyricsRecognizer.h"
#include "MovieReader.h"
#include "ProjectEditors.h"
#include "AiStudio.h"
#include "AiEngine.h"
#include "PluginWindow.h"
#include "NewSongPanel.h"
#include "MoodLight.h"
#include "SceneVisualizer.h"
#include "VisualizerStudio.h"
#include "PluginManager.h"
#include "PreampPanel.h"
#include "LoopBrowser.h"
#include "MasterSuitePanel.h"
#include "PlayControls.h"
#include "YnotFolders.h"
#include "VideoEditor.h"
#include "VideoMaker.h"
#include "VideoRenderer.h"
#include "VideoWriter.h"
#include "AudioImporter.h"
#include "PluginSandbox.h"

namespace ynotapp {

static int runSmokeTest(const juce::File& dir) {
    int failures = 0;
    auto expect = [&](bool ok, const char* what) {
        std::cout << (ok ? "  ok   " : "  FAIL ") << what << std::endl;
        failures += ok ? 0 : 1;
    };
    JucePluginHost host;
    Session session(host);
    dir.deleteRecursively();
    session.newDemo(dir);
    expect(session.project().tracks.size() == 3, "demo project created through the app session");

    auto ios = session.compatibilityFor(ynot::Platform::IOS);
    expect(ios.count(ynot::Severity::Blocking) == 1, "iOS report blocks the AU-only instrument");

    ynot::PackageMediaProvider media(dir.getFullPathName().toStdString());
    auto mix = ynot::renderProject(session.project(), media, host, 48000, 0.5);
    double peak = 0;
    for (float s : mix.samples) peak = std::max(peak, static_cast<double>(std::abs(s)));
    expect(peak > 0.05, "mixdown through JucePluginHost is audible");

    auto devices = session.device().enumerate();
    std::cout << "  info " << devices.size() << " audio device(s) visible to JUCE on this host" << std::endl;
    bool audio = session.startAudio();
    std::cout << "  info live audio " << (audio ? "started" : "unavailable here: " + session.device().lastError())
              << std::endl;
    session.stopAudio();

    // Record 1 s of a 440 Hz tone onto Vocals through the same callback the device uses.
    std::string vocalsId;
    for (auto& t : session.project().tracks)
        if (t.name == "Vocals") vocalsId = t.id;
    session.edit([&](ynot::Project& p) {
        for (auto& t : p.tracks) t.armed = t.id == vocalsId;
    });
    session.simulateInputsForTesting(2);
    {   // Monitoring: input is audible through the track while the transport is stopped.
        session.setMonitoring(true);
        std::vector<float> in(256, 0.25f), silence(256), outL(256), outR(256);
        const float* ins[2] = {in.data(), silence.data()};
        float* outs[2] = {outL.data(), outR.data()};
        session.processForTesting(ins, 2, outs, 2, 256);
        expect(std::abs(outL[100]) > 0.05f && std::abs(session.positionSeconds()) < 1e-9,
               "armed track monitors its input with the transport stopped");
        // Input Pre: +12 dB on input 1 is heard through monitoring (what's recorded), off again after.
        const auto saved = session.preamp(0);
        const float before = std::abs(outL[100]);
        ynot::PreampSettings pre;
        pre.on = true;
        pre.gainDb = 12.f;
        session.setPreamp(0, pre);
        session.processForTesting(ins, 2, outs, 2, 256);
        const float pk = session.takePreampPeak(0);
        expect(std::abs(pk - 0.25f * 3.981f) < 0.05f && std::abs(outL[100]) > before * 3.5f,
               "Input Pre: the preamp's gain is on the monitored input (and so on the recording)");
        session.setPreamp(0, saved);
        session.processForTesting(ins, 2, outs, 2, 256);
        expect(std::abs(std::abs(outL[100]) - before) < 1e-3f, "Input Pre off: the input is untouched");
        session.setMonitoring(false);
    }
    session.setCountInBars(1);  // 1 bar of 4/4 at 120 BPM = 2 s of click before recording
    std::string recError;
    expect(session.startRecording(recError), "recording starts on the armed track");
    if (!recError.empty()) std::cout << "       " << recError << std::endl;
    {
        const int block = 256;
        std::vector<float> in(block), silence(block), outL(block), outR(block);
        const float* ins[2] = {in.data(), silence.data()};
        float* outs[2] = {outL.data(), outR.data()};
        for (int b = 0; b < 3 * 48000 / block; ++b) {  // 2 s count-in + 1 s take
            for (int i = 0; i < block; ++i)
                in[static_cast<size_t>(i)] = 0.5f * std::sin(2.0f * juce::MathConstants<float>::pi * 440.0f *
                                                             static_cast<float>(b * block + i) / 48000.0f);
            session.processForTesting(ins, 2, outs, 2, block);
        }
    }
    {   // While recording, the waveform is available to draw: 1 s of the tone after the count-in.
        const auto wave = session.liveWaveform(vocalsId);
        float top = 0, bottom = 0;
        for (int k = 0; k < wave.count; ++k) top = std::max(top, wave.hi[k]), bottom = std::min(bottom, wave.lo[k]);
        expect(std::abs(wave.count - 48000 / Session::kLivePeakFrames) <= 2 && std::abs(top - 0.5f) < 0.01f &&
                   std::abs(bottom + 0.5f) < 0.01f,
               "the recording's waveform is drawn live (peaks follow the input while recording)");
    }
    const size_t clipsBefore = session.project().findTrack(vocalsId)->audioClips.size();
    auto rec = session.stopRecording();
    const auto* vox = session.project().findTrack(vocalsId);
    expect(rec.newClips.size() == 1 && rec.droppedFrames == 0, "take committed with no dropped audio");
    expect(vox->audioClips.size() >= clipsBefore, "take placed on the Vocals track");
    bool takeOk = false;
    for (auto& c : vox->audioClips)
        if (!rec.newClips.empty() && c.id == rec.newClips[0])
            if (auto* m = session.project().findMedia(c.mediaId))
                takeOk = m->origin == "recording" && m->frames > 47000 && m->frames < 49000 && c.startTick == 0 &&
                         dir.getChildFile(m->fileName).existsAsFile();
    expect(takeOk, "count-in not recorded; take starts at the record point and is stored as media");

    {   // Punch on the fly: Record while playing drops in right there (no count-in, no jump back);
        // Record again drops out and the song keeps playing.
        const auto clipsBefore = session.project().findTrack(vocalsId)->audioClips.size();
        session.seekToTick(0);
        session.play();
        const int block = 256;
        std::vector<float> tone(block), outL(block), outR(block);
        const float* ins[2] = {tone.data(), tone.data()};
        float* outs[2] = {outL.data(), outR.data()};
        int64_t n = 0;
        auto run = [&](int64_t frames) {
            for (int64_t f = 0; f < frames; f += block) {
                for (int i = 0; i < block; ++i) tone[static_cast<size_t>(i)] = 0.3f * std::sin(static_cast<float>(n++) * 0.0575f);
                session.processForTesting(ins, 2, outs, 2, block);
            }
        };
        run(48000);  // 1 s in
        const double before = session.positionSeconds();
        std::string err;
        const bool started = session.startRecording(err);
        expect(started && std::abs(session.positionSeconds() - before) < 1e-6 && session.recordingOnTheFly(),
               "punch in on the fly: recording starts where the song is, no count-in or jump back");
        run(48000);  // record 1 s
        session.stopRecording(true);
        const auto* v = session.project().findTrack(vocalsId);
        bool placed = false;
        if (v->audioClips.size() == clipsBefore + 1) {
            const auto& c = v->audioClips.back();
            const int64_t oneSec = ynot::kTicksPerQuarter * 2;  // 120 BPM
            placed = std::abs(c.startTick - oneSec) < oneSec / 10 && std::abs(c.lengthTick - oneSec) < oneSec / 10;
        }
        expect(placed, "punch on the fly: the take sits where it was played (1 s in, 1 s long)");
        expect(session.isPlaying() && !session.isRecording(), "punch out on the fly: the song keeps playing");
        session.stop();
        session.undo();  // the take
    }

    {   // MIDI: play the on-screen keyboard into the armed Keys track while recording.
        std::string keysId;
        for (auto& t : session.project().tracks)
            if (t.name == "Keys") keysId = t.id;
        session.edit([&](ynot::Project& p) {
            for (auto& t : p.tracks) t.armed = t.id == keysId;
        });
        const size_t before = session.project().findTrack(keysId)->midiClips.size();
        session.setCountInBars(0);
        std::string err;
        expect(session.startRecording(err), "MIDI recording starts on the armed instrument track");
        const int block = 256;
        std::vector<float> silence(block), outL(block), outR(block);
        const float* ins[2] = {silence.data(), silence.data()};
        float* outs[2] = {outL.data(), outR.data()};
        float livePeak = 0;
        for (int b = 0; b < 48000 / block; ++b) {
            if (b == 20) session.keyboardState().noteOn(1, 64, 0.8f);
            if (b == 120) session.keyboardState().noteOff(1, 64, 0.f);
            session.processForTesting(ins, 2, outs, 2, block);
            if (b > 25 && b < 115)
                for (float v : outL) livePeak = std::max(livePeak, std::abs(v));
            juce::Thread::sleep(1);  // let the collector see real time pass, as a device would
        }
        expect(livePeak > 0.05f, "on-screen keyboard plays the armed instrument live");
        auto res = session.stopRecording();
        const auto* keys = session.project().findTrack(keysId);
        bool noteOk = false;
        if (keys->midiClips.size() == before + 1)
            for (auto& n : keys->midiClips.back().notes) noteOk |= n.pitch == 64 && n.lengthTick > 0;
        expect(res.newClips.size() == 1 && noteOk, "MIDI take committed with the played note");
        {   // Merge mode: a second take joins that region instead of making another.
            session.setMidiRecordMode(ynot::MidiRecordMode::Merge);
            const size_t regions = session.project().findTrack(keysId)->midiClips.size();
            const auto firstStart = session.project().findTrack(keysId)->midiClips.back().startTick;
            auto count67 = [&] {
                int n = 0;
                for (const auto& c : session.project().findTrack(keysId)->midiClips)
                    for (const auto& x : c.notes) n += x.pitch == 67;
                return n;
            };
            const int before67 = count67();
            session.seekToTick(firstStart);
            std::string err2;
            const bool started2 = session.startRecording(err2);
            for (int b = 0; b < 30000 / block; ++b) {
                if (b == 10) session.keyboardState().noteOn(1, 67, 0.8f);
                if (b == 60) session.keyboardState().noteOff(1, 67, 0.f);
                session.processForTesting(ins, 2, outs, 2, block);
                juce::Thread::sleep(1);
            }
            session.stopRecording();
            const bool merged = session.project().findTrack(keysId)->midiClips.size() == regions;
            expect(merged && count67() == before67 + 1, "MIDI recording in Merge mode overdubs into the region that's there");
            session.setMidiRecordMode(ynot::MidiRecordMode::NewRegion);
        }
    }

    {   // Punch + quantize: only the punch range is recorded and replaced, notes land on the grid.
        std::string keysId;
        for (auto& t : session.project().tracks)
            if (t.name == "Keys") keysId = t.id;
        const int64_t bar = session.project().barTicks();
        auto notesAt = [&](int64_t from, int64_t to) {
            int n = 0;
            for (auto& c : session.project().findTrack(keysId)->midiClips)
                for (auto& note : c.notes)
                    if (note.tick >= 0 && note.tick < c.lengthTick && c.startTick + note.tick >= from &&
                        c.startTick + note.tick < to)
                        ++n;
            return n;
        };
        const int bar1Before = notesAt(0, bar);
        session.edit([&](ynot::Project& p) { for (auto& t : p.tracks) t.armed = t.id == keysId; });
        session.setCountInBars(0);
        session.setPunchRange(bar, 2 * bar);  // bar 2
        session.setPunchEnabled(true);
        session.setRecordQuantize("straight-1-16");
        session.seekToTick(5 * bar);          // punch ignores the playhead
        std::string err;
        expect(session.startRecording(err), "punch recording starts (pre-roll from bar 1)");
        const int block = 256;  // bar = 96000 frames at 120 BPM: punch-in at block 375, out at 750
        std::vector<float> silence(block), outL(block), outR(block);
        const float* ins[2] = {silence.data(), silence.data()};
        float* outs[2] = {outL.data(), outR.data()};
        for (int b = 0; b < 850; ++b) {
            if (b == 100) session.keyboardState().noteOn(1, 50, 0.8f);   // pre-roll: ignored
            if (b == 140) session.keyboardState().noteOff(1, 50, 0.f);
            if (b == 452) session.keyboardState().noteOn(1, 67, 0.8f);   // inside the punch: kept
            if (b == 520) session.keyboardState().noteOff(1, 67, 0.f);
            if (b == 790) session.keyboardState().noteOn(1, 72, 0.8f);   // after punch-out: ignored
            if (b == 820) session.keyboardState().noteOff(1, 72, 0.f);
            session.processForTesting(ins, 2, outs, 2, block);
            juce::Thread::sleep(1);
        }
        auto res = session.stopRecording();
        session.setPunchEnabled(false);
        session.setRecordQuantize({});
        bool onlyInside = res.newClips.size() == 1, onGrid = false;
        for (auto& c : session.project().findTrack(keysId)->midiClips)
            if (!res.newClips.empty() && c.id == res.newClips[0]) {
                onlyInside &= c.notes.size() == 1 && c.notes[0].pitch == 67;
                onGrid = !c.notes.empty() && (c.startTick + c.notes[0].tick) % (ynot::kTicksPerQuarter / 4) == 0;
            }
        expect(onlyInside, "punch keeps only the note played inside the range");
        expect(onGrid, "quantize-while-recording puts it on the 1/16 grid");
        expect(notesAt(0, bar) == bar1Before && notesAt(bar, 2 * bar) == 1,
               "old notes inside the range are replaced; bar 1 is untouched");
    }

    {   // Out-of-process scanning: a crashing or hanging plugin only kills the helper.
        const auto self = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
        juce::String detail;
        using O = JucePluginHost::ScanOutcome;
        expect(host.scanOneOutOfProcess(self, "YnotScanTest", "ok", 30000, detail) == O::Found,
               "scanner helper reports a plugin");
        expect(host.scanOneOutOfProcess(self, "YnotScanTest", "crash", 30000, detail) == O::Crashed,
               "a plugin that crashes the scanner is caught; Ynot keeps running");
        expect(host.scanOneOutOfProcess(self, "YnotScanTest", "hang", 3000, detail) == O::TimedOut,
               "a plugin that hangs the scanner times out and is skipped");
        auto cache = juce::File::createTempFile(".xml");
        host.saveCache(cache);
        JucePluginHost fresh;
        fresh.loadCache(cache);
        cache.deleteFile();
        expect(fresh.knownPlugins().getNumTypes() == host.knownPlugins().getNumTypes(),
               "scan results are remembered between launches");
    }

    {   // Plugin sandbox: DSP in a helper process; crashes and slow plugins can't hurt the host.
        const auto self = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
        auto spec = [&](juce::String format, juce::String id, juce::String state = {}) {
            SandboxedProcessor::Spec sp;
            sp.executable = self;
            sp.formatName = format;
            sp.identifier = id;
            sp.state.append(state.toRawUTF8(), state.getNumBytesAsUTF8());
            sp.sampleRate = 48000;
            sp.maxBlock = 256;
            sp.displayName = id;
            return sp;
        };
        const int n = 256;
        std::vector<float> l(n), r(n), l2(n), r2(n);
        auto fill = [&](std::vector<float>& a, std::vector<float>& b, int block) {
            for (int i = 0; i < n; ++i) a[static_cast<size_t>(i)] = b[static_cast<size_t>(i)] =
                std::sin(0.05f * static_cast<float>(block * n + i));
        };

        // 1. A builtin effect in a sandbox sounds identical to in-process, with no added latency.
        SandboxedProcessor boxed(spec("Builtin", ynot::kBuiltinGain, R"({"gainDb": -6})"));
        ynot::PluginInstance gainInst = ynot::makeBuiltin(ynot::kBuiltinGain, "Gain");
        gainInst.params["gainDb"] = -6.0;
        auto local = ynot::BuiltinPluginHost{}.load(gainInst, 48000, n);
        double maxDiff = 0;
        for (int b = 0; b < 50; ++b) {
            fill(l, r, b);
            fill(l2, r2, b);
            boxed.process(l.data(), r.data(), n, nullptr, 0);
            local->process(l2.data(), r2.data(), n, nullptr, 0);
            for (int i = 0; i < n; ++i) maxDiff = std::max(maxDiff, static_cast<double>(std::abs(l[size_t(i)] - l2[size_t(i)])));
        }
        expect(boxed.ok() && maxDiff < 1e-6 && boxed.lateBlocks() == 0,
               "sandboxed plugin output matches in-process exactly (same block, no latency)");

        // 2. Parameters and state cross the process boundary.
        SandboxedProcessor test(spec("YnotSandboxTest", "gain2", "my-plugin-state"));
        fill(l, r, 0);
        const float before = l[100];
        test.process(l.data(), r.data(), n, nullptr, 0);
        test.setParameter("gain", 0.75);  // -> x3
        fill(l2, r2, 0);
        test.process(l2.data(), r2.data(), n, nullptr, 0);
        juce::MemoryBlock st;
        expect(std::abs(l[100] - 2 * before) < 1e-5f && std::abs(l2[100] - 3 * before) < 1e-5f &&
                   test.getState(st) && st.toString() == "my-plugin-state",
               "sandbox passes audio, parameter changes and plugin state");

        // 3. A plugin that crashes mid-playback is switched off; the host keeps running.
        SandboxedProcessor crashy(spec("YnotSandboxTest", "crash-after:5"));
        bool crashedNoticed = false, dryAfterCrash = false;
        for (int b = 0; b < 40 && !crashedNoticed; ++b) {
            fill(l, r, b);
            crashy.process(l.data(), r.data(), n, nullptr, 0);
            juce::Thread::sleep(5);
            crashedNoticed = crashy.pollCrashed();
        }
        fill(l, r, 99);
        const float dry = l[50];
        crashy.process(l.data(), r.data(), n, nullptr, 0);
        dryAfterCrash = std::abs(l[50] - dry) < 1e-9f;
        expect(crashedNoticed && dryAfterCrash, "a plugin that crashes is detected and bypassed; Ynot keeps running");

        // 4. A plugin too slow for real time never stalls the audio thread.
        SandboxedProcessor slow(spec("YnotSandboxTest", "slow"));
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        for (int b = 0; b < 20; ++b) {
            fill(l, r, b);
            slow.process(l.data(), r.data(), n, nullptr, 0);
        }
        const double perBlockMs = (juce::Time::getMillisecondCounterHiRes() - t0) / 20.0;
        expect(slow.lateBlocks() > 0 && perBlockMs < 4.0,
               "a too-slow plugin is skipped per block without stalling audio");
        std::cout << "  info sandbox: slow plugin skipped " << slow.lateBlocks() << "/20 blocks, "
                  << juce::String(perBlockMs, 2) << " ms per call" << std::endl;
    }

    {   // Audio import: every fixture this platform can decode, and a clear reason for the rest.
        auto fixtures = juce::File::getCurrentWorkingDirectory().getChildFile("app/tests/fixtures");
        if (auto* env = std::getenv("YNOT_FIXTURES")) fixtures = juce::File(env);
        if (!fixtures.isDirectory()) {
            std::cout << "  info audio import fixtures not found (run from the repo root); skipped" << std::endl;
        } else {
#if JUCE_MAC || JUCE_IOS
            const juce::StringArray mustWork{"wav", "flac", "ogg", "mp3", "m4a", "mp4"}, mustFail{"wmv", "wma"};
#elif JUCE_WINDOWS
            const juce::StringArray mustWork{"wav", "flac", "ogg", "mp3", "wma", "wmv", "m4a", "mp4"}, mustFail{};
#else
            const juce::StringArray mustWork{"wav", "flac", "ogg", "mp3"}, mustFail{"mp4", "m4a", "wmv", "wma"};
#endif
            bool allOk = true, reasonsOk = true;
            for (auto& ext : mustWork) {
                auto d = decodeAudioFile(fixtures.getChildFile("tone." + ext));
                // 0.5 s of a 440 Hz tone at 44.1 kHz (lossy codecs may pad a little).
                const bool good = d.ok && std::abs(d.audio.sampleRate - 44100.0) < 1.0 && d.audio.frames() >= 21000 &&
                                  d.audio.frames() <= 26000;
                float importPeak = 0;
                for (float v : d.audio.samples) importPeak = std::max(importPeak, std::abs(v));
                std::cout << "  info import ." << ext << ": " << (good ? "ok via " + d.formatName : "FAILED " + d.error)
                          << " (" << d.formatName << ", " << d.audio.sampleRate << " Hz, " << d.audio.channels
                          << " ch, " << d.audio.frames() << " frames, peak " << importPeak << ")" << std::endl;
                allOk &= good;
            }
            for (auto& ext : mustFail) {
                auto d = decodeAudioFile(fixtures.getChildFile("tone." + ext));
                std::cout << "  info import ." << ext << " (not supported here): "
                          << (d.ok ? juce::String("unexpectedly decoded") : d.error.upToFirstOccurrenceOf(".", true, false))
                          << std::endl;
                reasonsOk &= d.ok || d.error.isNotEmpty();
            }
            expect(allOk, "audio files this platform supports are decoded correctly");
            expect(reasonsOk, "unsupported formats give a clear reason");

            // Import through the session (background decode -> new track -> clip), like the UI does.
            const size_t tracksBefore = session.project().tracks.size();
            const auto err = session.importAudioFileNow(fixtures.getChildFile("tone.mp3"), {}, 0);
            const auto& tracks = session.project().tracks;
            expect(err.isEmpty() && tracks.size() == tracksBefore + 1 && tracks.back().name == "tone" &&
                       tracks.back().audioClips.size() == 1,
                   "importing an MP3 creates a track named after the file with the audio on it");
        }
    }

    {   // Sample rate: switching keeps the playhead's musical position, is saved with the project,
        // and a take recorded at 96 kHz keeps its rate and the right length on the timeline.
        const int64_t bar2 = ynot::kTicksPerQuarter * 4;
        session.seekToTick(bar2);
        auto err = session.setSampleRate(96000);
        auto near = [](double a, double b) { return std::abs(a - b) < 0.5; };
        expect(err.isEmpty() && near(session.sampleRate(), 96000) && session.positionTick() == bar2 &&
                   near(session.project().sampleRateHint, 96000),
               "switching to 96 kHz keeps the playhead in place and is saved with the project");
        expect(session.setSampleRate(12345).isNotEmpty() && near(session.sampleRate(), 96000),
               "an unsupported rate is refused with a message");
        session.edit([&](ynot::Project& p) {
            for (auto& t : p.tracks) t.armed = t.id == vocalsId;
        });
        session.setPunchEnabled(false);
        session.setCountInBars(0);
        std::string recErr;
        const bool started = session.startRecording(recErr);
        const int block = 512, rate = 96000;
        std::vector<float> in(block), silence(block), outL(block), outR(block);
        const float* ins[2] = {in.data(), silence.data()};
        float* outs[2] = {outL.data(), outR.data()};
        for (int b = 0; b < rate / block; ++b) {  // 1 s
            for (int i = 0; i < block; ++i)
                in[static_cast<size_t>(i)] = 0.5f * std::sin(2.0f * juce::MathConstants<float>::pi * 440.0f *
                                                             static_cast<float>(b * block + i) / float(rate));
            session.processForTesting(ins, 2, outs, 2, block);
        }
        auto res = session.stopRecording();
        bool take96Ok = false;
        const double oneSecondTicks = static_cast<double>(ynot::ticksSpanning(session.project(), bar2, rate, rate));
        for (auto& c : session.project().findTrack(vocalsId)->audioClips)
            if (started && !res.newClips.empty() && c.id == res.newClips[0])
                if (auto* m = session.project().findMedia(c.mediaId))
                    take96Ok = near(m->sampleRate, 96000) && std::abs(m->frames - rate) < block &&
                             std::abs(static_cast<double>(c.lengthTick) - oneSecondTicks) < 20 && c.startTick == bar2;
        expect(take96Ok, "a 1 s take at 96 kHz is stored at 96 kHz and spans 1 s on the timeline");

        err = session.setSampleRate(44100);
        auto saved = ynot::loadProjectPackage(dir.getFullPathName().toStdString());
        expect(err.isEmpty() && near(session.sampleRate(), 44100) && near(saved.sampleRateHint, 44100),
               "switching to 44.1 kHz works and the project file remembers it");
        session.setSampleRate(48000);
    }

    {   // Time stretch through the session: Poly to 150%, Mono back to 75%, undo, reset.
        const ynot::AudioClip* clip = nullptr;
        for (auto& c : session.project().findTrack(vocalsId)->audioClips) clip = &c;
        const std::string clipId = clip ? clip->id : std::string();
        const int64_t len = clip ? clip->lengthTick : 0;
        auto find = [&]() -> const ynot::AudioClip* {
            for (auto& c : session.project().findTrack(vocalsId)->audioClips)
                if (c.id == clipId) return &c;
            return nullptr;
        };
        auto err = session.stretchClipNow(vocalsId, clipId, 1.5, ynot::StretchMode::Poly);
        const auto* c = find();
        expect(err.isEmpty() && c && std::abs(c->lengthTick - len * 3 / 2) <= 2 &&
                   ynot::clipStretchMode(*c) == ynot::StretchMode::Poly,
               "time stretch (Poly) makes the clip 150% long");
        err = session.stretchClipNow(vocalsId, clipId, 0.75, ynot::StretchMode::Mono);
        c = find();
        expect(err.isEmpty() && c && std::abs(c->lengthTick - len * 3 / 4) <= 2,
               "re-stretching (Mono) works from the original length");
        session.undo();
        c = find();
        expect(c && std::abs(c->lengthTick - len * 3 / 2) <= 2, "undo restores the previous stretch");
        err = session.stretchClipNow(vocalsId, clipId, 1.0, ynot::StretchMode::Poly);
        c = find();
        expect(err.isEmpty() && c && std::abs(c->lengthTick - len) <= 1 && !ynot::clipStretchMode(*c),
               "reset returns the clip to its original audio and length");
    }

    {   // Loops follow the song's tempo: a 4-bar loop at 100 BPM lands as 4 bars of the song.
        const auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("ynot-loop-test");
        dir.createDirectory();
        const auto f = dir.getChildFile("Test Beat 100bpm.wav");
        f.deleteFile();
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> os(new juce::FileOutputStream(f));
            std::unique_ptr<juce::AudioFormatWriter> w(wav.createWriterFor(os.get(), 48000, 1, 16, {}, 0));
            os.release();
            juce::AudioBuffer<float> b(1, 48000 * 96 / 10);  // 9.6 s = 4 bars at 100 BPM
            for (int i = 0; i < b.getNumSamples(); ++i) b.setSample(0, i, (i % 28800) < 400 ? 0.8f : 0.f);  // a hit each beat
            w->writeFromAudioSampleBuffer(b, 0, b.getNumSamples());
        }
        auto info = ynot::parseLoopName(f.getFileName().toStdString());
        expect(info.bpm == 100, "Loop Browser: the loop's tempo is read from its name");
        session.setLoopTempo(f, info.bpm);
        session.setLoopStretchSyncForTesting(true);
        const auto err = session.importAudioFileNow(f, {}, 0);
        session.setLoopStretchSyncForTesting(false);
        const ynot::AudioClip* clip = nullptr;
        for (const auto& t : session.project().tracks)
            for (const auto& c : t.audioClips)
                if (c.id == session.lastImportedClip()) clip = &c;
        const int64_t fourBars = session.project().barTicks() * 4;
        std::cout << "  info loop: err='" << err << "' clip=" << (clip ? clip->lengthTick : -1) << " want " << fourBars
                  << " tempo " << session.project().tempoAt(0) << " hint " << session.loopTempo(f) << std::endl;
        expect(err.isEmpty() && clip && std::abs(clip->lengthTick - fourBars) <= fourBars / 200,
               "Loop Browser: a loop added to the song follows the song's tempo (4 bars stay 4 bars)");
        session.undo();  // stretch
        session.undo();  // import
        dir.deleteRecursively();
    }

    {   // Audio interface: inputs by channel, input meters, main output pair, buffer size.
        session.simulateInputsForTesting(4);
        session.simulateOutputsForTesting(4);
        const auto choices = session.inputChoices();
        expect(choices.size() == 6 && choices[2].label == "In 3" && choices[4].channels == std::vector<int>{0, 1} &&
                   choices[5].label == "In 3+4 (stereo)",
               "every interface input is offered, alone and as stereo pairs");
        session.setInput(vocalsId, {2});
        expect(session.inputFor(vocalsId) == std::vector<int>{2}, "a track's input can be chosen directly");
        const int block = 256;
        std::vector<float> quiet(block), loud(block, 0.5f), o0(block), o1(block), o2(block), o3(block);
        const float* ins[4] = {quiet.data(), quiet.data(), loud.data(), quiet.data()};
        float* outs[4] = {o0.data(), o1.data(), o2.data(), o3.data()};
        for (int c = 0; c < 4; ++c) session.takeInputPeak(c);
        session.processForTesting(ins, 4, outs, 4, block);
        expect(std::abs(session.takeInputPeak(2) - 0.5f) < 1e-6f && session.takeInputPeak(0) <= 0.f,
               "each input has its own level meter");
        session.setMainOutputPair(1);
        session.seekToTick(0);
        session.play();
        float pair0 = 0, pair1 = 0;
        for (int b = 0; b < 100; ++b) {
            session.processForTesting(ins, 4, outs, 4, block);
            for (int i = 0; i < block; ++i) {
                pair0 = std::max(pair0, std::abs(o0[static_cast<size_t>(i)]) + std::abs(o1[static_cast<size_t>(i)]));
                pair1 = std::max(pair1, std::abs(o2[static_cast<size_t>(i)]) + std::abs(o3[static_cast<size_t>(i)]));
            }
        }
        session.stop();
        expect(pair1 > 0.01f && pair0 <= 0.f, "the song plays through the chosen output pair (Out 3+4) only");
        session.setMainOutputPair(0);
        auto err = session.setBufferSize(128);
        expect(err.isEmpty() && session.bufferSize() == 128 && session.setBufferSize(100).isNotEmpty(),
               "buffer size can be changed; unsupported sizes are refused");
        session.setBufferSize(512);
        session.setInput(vocalsId, {0});
        session.simulateInputsForTesting(2);
        session.simulateOutputsForTesting(2);
    }

    {   // Mixer: a fader drag changes the level at once and is one undo step; meters follow.
        std::string keysId;
        for (auto& t : session.project().tracks)
            if (t.name == "Keys") keysId = t.id;
        session.edit([&](ynot::Project& p) {
            for (auto& t : p.tracks) t.armed = false;
        });
        session.seekToTick(0);
        session.play();
        std::vector<float> silence(512), outL(512), outR(512);
        const float* ins[2] = {silence.data(), silence.data()};
        float* outs[2] = {outL.data(), outR.data()};
        auto run = [&] {
            for (int b = 0; b < 40; ++b) session.processForTesting(ins, 2, outs, 2, 512);
            return session.takeMeter(keysId);
        };
        session.takeMeter(keysId);
        const auto before = run();
        session.beginMixChange();
        for (double db = -1; db >= -20; db -= 1) session.setTrackGain(keysId, db);  // a drag
        const auto after = run();
        session.setTrackMute(keysId, true);
        const auto muted = run();
        const auto master = session.takeMeter({});
        expect(before.left > 0.01f && after.left < before.left * 0.2f && muted.left <= 0.f,
               "mixer fader and mute change the level immediately; meters follow");
        session.undo();  // the mute
        session.undo();  // the whole drag
        expect(std::abs(session.project().findTrack(keysId)->gainDb) < 1e-9 && !session.project().findTrack(keysId)->mute,
               "a fader drag is one undo step");
        expect(master.left >= 0.f, "the master meter reads");
        session.stop();
        session.seekToTick(0);
    }

    {   // Loop + cycle recording: 2.5 passes over bar 2 -> one clip with 3 takes, last full pass active.
        const int64_t bar = session.project().barTicks();
        session.edit([&](ynot::Project& p) {
            for (auto& t : p.tracks) t.armed = t.id == vocalsId;
        });
        session.setPunchEnabled(false);
        session.setCountInBars(0);
        session.setLoopRange(bar, 2 * bar);
        session.setLoopEnabled(true);
        std::string err;
        const bool started = session.startRecording(err);
        const int block = 500;  // not a divisor of the loop length: wraps land mid-block
        std::vector<float> in(block, 0.25f), silence(block), outL(block), outR(block);
        const float* ins[2] = {in.data(), silence.data()};
        float* outs[2] = {outL.data(), outR.data()};
        bool stayedInLoop = true;
        for (int b = 0; b < 5 * 48000 / block; ++b) {  // 5 s = 2.5 passes of a 2 s bar
            session.processForTesting(ins, 2, outs, 2, block);
            // Give the disk-writer thread time, as real-time audio would (the test runs far faster).
            if (b % 4 == 0) juce::Thread::sleep(1);
            const int64_t t = session.positionTick();
            stayedInLoop &= t >= bar && t <= 2 * bar;
        }
        auto res = session.stopRecording();
        const ynot::AudioClip* take = nullptr;
        for (auto& c : session.project().findTrack(vocalsId)->audioClips)
            if (!res.newClips.empty() && c.id == res.newClips[0]) take = &c;
        std::cout << "  info cycle take: " << (take ? "clip at " + std::to_string(take->startTick) + " len " +
                                                          std::to_string(take->lengthTick) + " takes " +
                                                          std::to_string(take->takeOffsets.size()) + " active " +
                                                          std::to_string(take->activeTake)
                                                    : std::string("none"))
                  << ", " << res.newClips.size() << " new clip(s), dropped " << res.droppedFrames << " frames"
                  << std::endl;
        expect(started && stayedInLoop, "with the loop on, recording plays the loop over and over");
        expect(take && res.droppedFrames == 0 && take->startTick == bar && take->lengthTick == bar &&
                   take->takeOffsets.size() == 3 && take->activeTake == 1,
               "cycle recording keeps each pass as a take; the last complete pass plays");
        if (take) {
            const auto id = take->id;
            expect(session.selectTake(vocalsId, id, 0), "an earlier take can be chosen");
        }
        session.setLoopEnabled(false);
        session.seekToTick(0);
    }

    {   // Export: every format this platform offers, read back with the importer.
        const auto outDir = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("ynot-export-test");
        outDir.deleteRecursively();
        const ynot::TempoMap tempo(session.project());
        const double songSeconds = tempo.tickToSeconds(static_cast<double>(session.project().endTick()));
        bool allOk = true;
        for (auto f : availableExportFormats()) {
            ExportSettings es;
            es.format = f;
            es.sampleRate = 48000;
            es.bitDepth = f == ExportFormat::Wav ? 16 : 24;
            es.normalize = true;
            const auto file = outDir.getChildFile("song" + formatExtension(f));
            auto job = session.prepareExport(es);
            const auto err = runExport(job, file);
            const auto back = decodeAudioFile(file);
            float exportPeak = 0;
            for (float v : back.audio.samples) exportPeak = std::max(exportPeak, std::abs(v));
            const double seconds = back.ok ? static_cast<double>(back.audio.frames()) / back.audio.sampleRate : 0;
            // Song plus a reverb/delay tail (at most 10 s); lossy encoders may pad a little.
            const bool good = err.isEmpty() && back.ok && std::abs(back.audio.sampleRate - exportRateFor(es)) < 1 &&
                              seconds >= songSeconds - 0.01 && seconds <= songSeconds + 10.2 && exportPeak > 0.8f &&
                              exportPeak < 1.0f;
            std::cout << "  info export " << formatName(f) << ": "
                      << (good ? juce::String("ok") : "FAILED " + err + " " + back.error) << " (" << seconds
                      << " s of " << songSeconds << ", peak " << exportPeak << ", " << file.getSize() << " bytes)" << std::endl;
            allOk &= good;
        }
        expect(allOk, "export writes every available format; files read back at the right length and level");

        ExportSettings loopOnly;
        loopOnly.format = ExportFormat::Wav;
        loopOnly.loopOnly = true;
        session.setLoopRange(0, session.project().barTicks());
        const auto loopFile = outDir.getChildFile("loop.wav");
        auto job = session.prepareExport(loopOnly);
        const auto err = runExport(job, loopFile);
        const auto back = decodeAudioFile(loopFile);
        const int64_t barFrames = tempo.tickToFrame(session.project().barTicks(), 48000);
        expect(err.isEmpty() && back.ok && back.audio.frames() == barFrames,
               "loop export is exactly the loop's length (seamless)");
        outDir.deleteRecursively();
    }

    {   // Drums: a step pattern plays through the session; auditioning works with the transport stopped.
        std::string drums, clip;
        session.edit([&](ynot::Project& p) {
            drums = ynot::addDrumTrack(p, 0, 1);
            clip = p.findTrack(drums)->midiClips[0].id;
            for (int s : {0, 4, 8, 12}) ynot::setStep(p, drums, clip, 36, s, 110);
            for (auto& t : p.tracks) t.mute = t.id != drums;
        });
        std::vector<float> silence(512), outL(512), outR(512);
        const float* ins[2] = {silence.data(), silence.data()};
        float* outs[2] = {outL.data(), outR.data()};
        auto peakOf = [&](int blocks) {
            float pk = 0;
            for (int b = 0; b < blocks; ++b) {
                session.processForTesting(ins, 2, outs, 2, 512);
                for (float v : outL) pk = std::max(pk, std::abs(v));
            }
            return pk;
        };
        session.seekToTick(0);
        session.play();
        const float playing = peakOf(60);
        session.stop();
        peakOf(100);  // let the tail die
        session.setAuditionTrack(drums);
        const float before = peakOf(10);
        session.auditionNote(38, 110);
        juce::Thread::sleep(5);
        const float audition = peakOf(20);
        session.setAuditionTrack({});
        expect(playing > 0.1f, "a drum pattern made in the step sequencer plays");
        expect(before < 1e-4f && audition > 0.05f, "clicking a drum name auditions it with the transport stopped");
        session.edit([&](ynot::Project& p) {
            for (auto& t : p.tracks) t.mute = false;
        });
    }

    {   // Ynot Tune loads as an insert and the track keeps playing (in time, via delay compensation).
        session.edit([&](ynot::Project& p) {
            auto fx = ynot::makeBuiltin(ynot::kBuiltinTune, "Ynot Tune");
            fx.params["key"] = static_cast<int64_t>(9);  // A minor
            fx.params["scale"] = static_cast<int64_t>(2);
            ynot::addInsert(p, vocalsId, fx);
        });
        bool loaded = true;
        for (const auto& i : session.engineIssues()) loaded &= i.message.find("Ynot Tune") == std::string::npos;
        std::vector<float> silence(512), outL(512), outR(512);
        const float* ins[2] = {silence.data(), silence.data()};
        float* outs[2] = {outL.data(), outR.data()};
        session.seekToTick(0);
        session.play();
        float pk = 0;
        for (int b = 0; b < 100; ++b) {
            session.processForTesting(ins, 2, outs, 2, 512);
            for (float v : outL) pk = std::max(pk, std::abs(v));
        }
        session.stop();
        expect(loaded && pk > 0.01f, "Ynot Tune loads on a vocal track and the track plays through it");
        session.undo();
        session.seekToTick(0);
    }

    {   // Tempo: a change at bar 3 moves the playhead's time but not its bar; undo restores it.
        const int64_t bar3 = 2 * session.project().barTicks();
        session.seekToTick(bar3 + ynot::kTicksPerQuarter);
        const double before = session.positionSeconds();
        session.edit([&](ynot::Project& p) { ynot::setTempoChange(p, bar3, 60); });
        session.seekToTick(bar3 + ynot::kTicksPerQuarter);
        const double after = session.positionSeconds();
        expect(std::abs(after - before - 0.5) < 1e-3 && session.positionTick() == bar3 + ynot::kTicksPerQuarter &&
                   std::abs(session.project().tempoAt(bar3) - 60) < 1e-9,
               "a tempo change slows the song from its bar on; the playhead keeps its bar and beat");
        session.undo();
        expect(session.project().tempoChanges.empty(), "undo removes the tempo change");
        session.seekToTick(0);
    }

    {   // MIDI controllers (e.g. Akai MPK25): bend/mod play live, MIDI Learn, MMC transport, clock out.
        auto& mc = session.midiControls();
        const auto settings = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("ynot-midi-test.json");
        settings.deleteFile();
        mc.useSettingsFileForTesting(settings);
        std::string keysId;
        for (auto& t : session.project().tracks)
            if (t.name == "Keys") keysId = t.id;
        session.edit([&](ynot::Project& p) {
            for (auto& t : p.tracks) {
                t.armed = t.id == keysId;
                t.mute = t.id != keysId;
            }
        });
        const int block = 256;
        std::vector<float> silence(block), outL(block), outR(block), heard;
        const float* ins[2] = {silence.data(), silence.data()};
        float* outs[2] = {outL.data(), outR.data()};
        auto render = [&](int blocks) {
            heard.clear();
            for (int b = 0; b < blocks; ++b) {
                session.processForTesting(ins, 2, outs, 2, block);
                heard.insert(heard.end(), outL.begin(), outL.end());
                juce::Thread::sleep(1);
            }
        };
        auto pitch = [&] {
            const int n = static_cast<int>(heard.size()) / 2;
            return ynot::detectPitchHz(heard.data() + n, n, 48000);
        };
        session.injectMidiForTesting(juce::MidiMessage::noteOn(1, 57, static_cast<juce::uint8>(100)));
        render(60);
        const double plain = pitch();
        session.injectMidiForTesting(juce::MidiMessage::pitchWheel(1, 16383));
        render(60);
        const double bent = pitch();
        session.injectMidiForTesting(juce::MidiMessage::pitchWheel(1, 8192));
        session.injectMidiForTesting(juce::MidiMessage::controllerEvent(1, 64, 127));  // sustain down
        session.injectMidiForTesting(juce::MidiMessage::noteOff(1, 57));
        render(40);
        float sustained = 0;
        for (float v : heard) sustained = std::max(sustained, std::abs(v));
        session.injectMidiForTesting(juce::MidiMessage::controllerEvent(1, 64, 0));  // pedal up
        render(200);
        float released = 0;
        for (size_t i = heard.size() / 2; i < heard.size(); ++i) released = std::max(released, std::abs(heard[i]));
        const double semis = 12.0 * std::log2(bent / std::max(1.0, plain));
        expect(plain > 0 && std::abs(semis - 2.0) < 0.15, "pitch bend from a MIDI controller bends the synth 2 semitones");
        expect(sustained > 0.02f && released < 1e-3f, "the sustain pedal holds notes and releases them");
        {   // Octave up: the same key plays an octave higher; letting go releases it even after
            // the octave changes back. The Controller view saw the key.
            session.setLiveTranspose(12);
            session.injectMidiForTesting(juce::MidiMessage::noteOn(1, 57, static_cast<juce::uint8>(100)));
            render(60);
            const double up = pitch();
            const bool shown = session.keyVelocity(57) == 100;
            session.setLiveTranspose(0);
            session.injectMidiForTesting(juce::MidiMessage::noteOff(1, 57));
            render(200);
            float tail = 0;
            for (size_t i = heard.size() / 2; i < heard.size(); ++i) tail = std::max(tail, std::abs(heard[i]));
            expect(up > 0 && std::abs(12.0 * std::log2(up / std::max(1.0, plain)) - 12.0) < 0.3 && tail < 1e-3f && shown,
                   "Octave +1 plays an octave up; the held note still lets go after the octave changes back");
        }

        // MIDI Learn: right-click > MIDI Learn on track 1's fader, then turn a knob.
        mc.startLearning(MidiTarget::TrackVolume, 0);
        session.injectMidiForTesting(juce::MidiMessage::controllerEvent(1, 22, 100));
        mc.flushForTesting();
        const auto learned = mc.mappingFor(MidiTarget::TrackVolume, 0);
        session.injectMidiForTesting(juce::MidiMessage::controllerEvent(1, 22, 50));
        mc.flushForTesting();
        const double gain = session.project().tracks[0].gainDb;
        mc.startLearning(MidiTarget::TrackPan, 0);
        session.injectMidiForTesting(juce::MidiMessage::controllerEvent(1, 23, 0));
        mc.flushForTesting();
        const double pan = session.project().tracks[0].pan;
        expect(learned && learned->cc == 22 && !mc.isLearning() && std::abs(gain - 20 * std::log10(0.25)) < 0.01 &&
                   std::abs(pan + 1.0) < 1e-9,
               "MIDI Learn assigns a knob to a track's volume and pan");
        session.undo();  // knob moves are undoable
        session.undo();
        mc.useSettingsFileForTesting(settings);  // saved and reloaded
        expect(mc.mappings().size() == 2, "MIDI Learn assignments are saved on this computer");

        // Transport buttons: MMC Play / Stop (the MPK25 default).
        std::vector<TransportCommand> got;
        session.onTransportCommand = [&](TransportCommand c) { got.push_back(c); };
        const juce::uint8 play[] = {0xF0, 0x7F, 0x7F, 0x06, 0x02, 0xF7}, stop[] = {0xF0, 0x7F, 0x7F, 0x06, 0x01, 0xF7};
        session.injectMidiForTesting(juce::MidiMessage(play, 6));
        session.injectMidiForTesting(juce::MidiMessage(stop, 6));
        mc.flushForTesting();
        session.onTransportCommand = nullptr;
        expect(got.size() == 2 && got[0] == TransportCommand::Play && got[1] == TransportCommand::Stop,
               "MMC transport buttons (Play/Stop) reach the transport");

        // MIDI clock out: 24 pulses per beat while playing, with Start and Stop.
        auto& clock = session.midiClockForTesting();
        clock.holdForTesting(true);
        session.setMidiClockOut(true);
        int pulses = 0, starts = 0, stops = 0;
        auto sink = [&](const juce::MidiMessage& m) {
            pulses += m.isMidiClock();
            starts += m.isMidiStart() || m.isMidiContinue();
            stops += m.isMidiStop();
        };
        clock.drainForTesting([](const juce::MidiMessage&) {});
        session.seekToTick(0);
        session.play();
        render(48000 * 2 / block);  // 2 s at 120 BPM = 4 beats
        session.stop();
        render(2);
        clock.drainForTesting(sink);
        session.setMidiClockOut(false);
        clock.holdForTesting(false);
        expect(starts == 1 && stops == 1 && std::abs(pulses - 96) <= 1, "MIDI clock out sends 24 pulses per beat with Start/Stop");
        mc.clear();
        settings.deleteFile();
        session.edit([&](ynot::Project& p) {
            for (auto& t : p.tracks) t.armed = t.mute = false;
        });
    }

    {   // Ynot Sampler: a sample file becomes a sampler track, auto-chopped onto pads that play.
        ynot::AudioBuffer hits;
        hits.sampleRate = 44100;
        hits.channels = 1;
        hits.samples.assign(44100 * 2, 0.f);
        for (int h = 0; h < 4; ++h)
            for (int i = 0; i < 15000; ++i)
                hits.samples[static_cast<size_t>(h * 22050 + i)] =
                    static_cast<float>(0.6 * std::exp(-i / 3000.0) * std::sin(6.2831853 * (200 + 100 * h) * i / 44100.0));
        const auto wav = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("ynot-smoke-hits.wav");
        ynot::writeFileBytes(wav.getFullPathName().toStdString(), ynot::encodeWavFloat32(hits));
        std::string id;
        const auto err = session.newSamplerFromFileNow(wav, id);
        const auto* s = ynot::samplerOf(session.project(), id);
        expect(err.isEmpty() && s && ynot::samplerSlices(*s).size() == 4,
               "a sample file becomes a Ynot Sampler track, auto-chopped into its 4 hits");
        session.edit([&](ynot::Project& p) {
            for (auto& t : p.tracks) t.mute = t.id != id;
        });
        session.setAuditionTrack(id);
        std::vector<float> silence(512), outL(512), outR(512);
        const float* ins[2] = {silence.data(), silence.data()};
        float* outs[2] = {outL.data(), outR.data()};
        auto peakOf = [&](int blocks) {
            float pk = 0;
            for (int b = 0; b < blocks; ++b) {
                session.processForTesting(ins, 2, outs, 2, 512);
                for (float v : outL) pk = std::max(pk, std::abs(v));
                juce::Thread::sleep(1);
            }
            return pk;
        };
        const float quiet = peakOf(5);
        session.auditionNote(38, 110);  // pad 3
        juce::Thread::sleep(5);
        const float pad = peakOf(20);
        session.setAuditionTrack({});
        expect(quiet < 1e-4f && pad > 0.05f, "a sampler pad plays its slice (as an MPK pad would)");
        session.undo();  // unmute
        session.undo();  // remove the sampler track
        wav.deleteFile();
    }

    {   // Clearance, original ideas, sound packs and the preview player.
        const int before = ynot::unclearedCount(session.project());
        ynot::ReferenceProfile ref;
        ref.bpm = 96;
        ref.key.tonic = 9;
        ref.key.minor = true;
        ref.chords = {"Am", "F", "C", "G"};
        const auto idea = ynot::generateOriginalIdea(ref, 5);
        const size_t tracksBefore = session.project().tracks.size();
        const auto ids = session.addIdea(idea, false, "Reference");
        const auto sampler = session.ideaToSampler(idea, "Reference");
        const auto* s = ynot::samplerOf(session.project(), sampler);
        const auto* credit = s ? ynot::findCredit(session.project(), s->params.getString("mediaId", "")) : nullptr;
        expect(ids.size() == 4 && session.project().tracks.size() == tracksBefore + 5 && credit &&
                   credit->status == ynot::ClearanceStatus::Original && ynot::unclearedCount(session.project()) == before,
               "an original idea becomes 4 editable tracks or a sample, credited as original (nothing to clear)");
        {   // Sounds: your original's real sounds (a drum break + keys stand in for the user's song).
            auto song = ynot::renderPackSound("breaks/lofi-84", 48000);
            const auto keys = ynot::renderPackSound("loops/late-night-keys", 48000);
            for (size_t i = 0; i < std::min(song.samples.size(), keys.samples.size()); ++i) song.samples[i] += keys.samples[i];
            const auto kit = ynot::extractReferenceKit(song);
            const size_t n0 = session.project().tracks.size();
            const auto kitIds = session.addIdea(idea, false, "My song", &kit);
            bool allSamplers = kitIds.size() == 4;
            for (const auto& id : kitIds) allSamplers = allSamplers && ynot::samplerOf(session.project(), id);
            const auto heard = ynot::renderIdeaWithKit(idea, kit, 48000);
            float pk = 0;
            for (float v : heard.samples) pk = std::max(pk, std::abs(v));
            expect(kit.valid() && kit.kick.frames() > 0 && allSamplers && session.project().tracks.size() == n0 + 4 && pk > 0.05f,
                   "an idea plays with drum hits and tones cut from the user's original");
            session.undo();
        }
        const auto pack = session.addPackSoundToSampler("breaks/lofi-84");
        const auto clip = session.addPackSoundAsClip("loops/late-night-keys");
        expect(!pack.empty() && !clip.empty() && ynot::unclearedCount(session.project()) == before,
               "Ynot pack sounds go into the sampler or the song, credited royalty-free");
        // Preview plays with the transport stopped.
        std::vector<float> silence(512), outL(512), outR(512);
        const float* ins[2] = {silence.data(), silence.data()};
        float* outs[2] = {outL.data(), outR.data()};
        session.stop();
        session.edit([&](ynot::Project& p) { for (auto& t : p.tracks) t.mute = true; });
        session.previewAudio(ynot::renderPackSound("drums/36", 44100));
        float pk = 0;
        for (int b = 0; b < 20; ++b) {
            session.processForTesting(ins, 2, outs, 2, 512);
            for (float v : outL) pk = std::max(pk, std::abs(v));
        }
        session.stopPreview();
        session.processForTesting(ins, 2, outs, 2, 512);
        float after = 0;
        for (float v : outL) after = std::max(after, std::abs(v));
        expect(pk > 0.1f && after < 1e-4f, "sound previews play (and stop) with the transport stopped");
        // An imported file needs clearing and is listed with its file name.
        const auto wav = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("ynot-smoke-loop.wav");
        ynot::writeFileBytes(wav.getFullPathName().toStdString(), ynot::encodeWavFloat32(ynot::renderPackSound("drums/38", 44100)));
        const auto err = session.importAudioFileNow(wav, {}, 0);
        bool listed = false;
        for (const auto& u : ynot::clearanceReport(session.project()))
            listed |= u.name == "ynot-smoke-loop.wav" && u.status == ynot::ClearanceStatus::Unknown;
        const auto csv = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("ynot-smoke-clearance.csv");
        const auto csvErr = session.exportClearanceSheet(csv);
        expect(err.isEmpty() && listed && ynot::unclearedCount(session.project()) == before + 1 && csvErr.isEmpty() &&
                   csv.loadFileAsString().contains("ynot-smoke-loop.wav"),
               "imported audio is listed for clearance by file name; the clearance sheet is written");
        wav.deleteFile();
        csv.deleteFile();
        for (int i = 0; i < 6; ++i) session.undo();
    }

    {   // Buses: a reverb return fed by a send rings on after the track stops.
        session.edit([&](ynot::Project& p) {
            const auto rev = ynot::addEffectReturn(p, ynot::kBuiltinReverb);
            for (auto& t : p.tracks)
                if (t.kind != ynot::TrackKind::Bus) {
                    t.mute = t.name != "Keys";
                    ynot::setSend(p, t.id, rev, -6);
                }
        });
        bool reverbLoaded = true;
        for (const auto& i : session.engineIssues()) reverbLoaded &= i.message.find("Reverb") == std::string::npos;
        std::vector<float> silence(512), outL(512), outR(512);
        const float* ins[2] = {silence.data(), silence.data()};
        float* outs[2] = {outL.data(), outR.data()};
        session.seekToTick(0);
        session.play();
        float pk = 0;
        for (int b = 0; b < 60; ++b) {
            session.processForTesting(ins, 2, outs, 2, 512);
            for (float v : outL) pk = std::max(pk, std::abs(v));
        }
        session.stop();
        expect(reverbLoaded && pk > 0.01f, "a reverb return bus with sends loads and plays in the app");
        session.undo();
    }

    {   // Mix assistant + mastering in the app: suggestions apply as one undo step; the master
        // chain loads and keeps the output under its ceiling while playing.
        ynot::PackageMediaProvider media(session.packageDir().getFullPathName().toStdString());
        ynot::BuiltinPluginHost builtin;
        const auto plan = ynot::suggestMix(session.project(), ynot::analyzeTracks(session.project(), media, builtin, 48000),
                                           ynot::MixStyle::Balanced);
        session.applyMixActions(plan.actions);
        const bool undoable = session.canUndo();
        ynot::Project copy = session.project();
        const auto r = ynot::masterSong(copy, media, builtin, 48000, ynot::MasterTarget::Streaming);
        session.edit([&](ynot::Project& p) { p.masterInserts = copy.masterInserts; });
        bool loaded = true;
        for (const auto& i : session.engineIssues()) loaded &= i.message.find("Master effect") == std::string::npos;
        std::vector<float> silence(512), outL(512), outR(512);
        const float* ins[2] = {silence.data(), silence.data()};
        float* outs[2] = {outL.data(), outR.data()};
        session.seekToTick(0);
        session.play();
        float pk = 0;
        for (int b = 0; b < 200; ++b) {
            session.processForTesting(ins, 2, outs, 2, 512);
            for (int i = 0; i < 512; ++i) pk = std::max({pk, std::abs(outL[static_cast<size_t>(i)]), std::abs(outR[static_cast<size_t>(i)])});
        }
        session.stop();
        std::cout << "  info mix assistant: " << plan.actions.size() << " suggestions; mastered "
                  << r.before.integratedLufs << " -> " << r.after.integratedLufs << " LUFS" << std::endl;
        expect(!plan.actions.empty() && undoable && loaded && r.reachedTarget && pk <= std::pow(10.0f, -1.0f / 20) + 1e-3f,
               "the mix assistant's suggestions apply; mastering hits -14 LUFS and the output stays under -1 dB");
        session.undo();  // mastering
        session.undo();  // mix
    }

    {   // Ynot AI runs on this device: key of the demo song.
        const auto avail = Session::aiAvailable(ynot::AiFeature::ChordAndKeyDetection);
        ynot::PackageMediaProvider media(session.packageDir().getFullPathName().toStdString());
        const auto key = ynot::detectSongKey(session.project(), media);
        const auto chords = ynot::detectChords(session.project(), media);
        std::cout << "  info detected key of the demo song: " << key.name() << ", " << chords.size() << " chord spans" << std::endl;
        expect(avail.available && avail.runtime == ynot::AiRuntime::OnDevice && !chords.empty(),
               "key & chord detection runs on this device");
        expect(Session::aiAvailable(ynot::AiFeature::TranscribeAudioToMidi).available, "audio to MIDI is available on this device");
    }

    {   // Autosave: unsaved changes survive a crash and can be recovered; saving clears them.
        session.save();
        session.edit([&](ynot::Project& p) { p.tracks[0].name = "Recovered name"; });
        session.autosaveNow();
        const bool written = session.autosaveFile().existsAsFile();
        const auto dirNow = session.packageDir();
        // Simulate a crash: reopen without saving.
        bool offered = false;
        session.onAutosaveFound = [&] { offered = true; };
        session.open(dirNow);
        const bool beforeRecover = session.project().tracks[0].name != "Recovered name";
        const bool recovered = session.recoverAutosave() && session.project().tracks[0].name == "Recovered name" &&
                               session.isModified();
        session.save();
        session.onAutosaveFound = nullptr;
        expect(session.autosaveFile().getParentDirectory().getFileName() == "Autosave" &&
                   session.autosaveFile().isAChildOf(session.packageDir()),
               "the autosave lives in the song's own Autosave folder");
        expect(ynotFolder().getFileName() == "Ynot" && bouncesFolder().isDirectory() && bouncesFolder().isAChildOf(ynotFolder()),
               "Ynot's folder (Music/Ynot) with Bounces inside");
        expect(written && offered && beforeRecover && recovered && !session.autosaveFile().existsAsFile(),
               "autosave keeps unsaved changes through a crash; recovering restores them; saving clears it");
        session.edit([&](ynot::Project& p) { p.tracks[0].name = "Lead vocal"; });
        session.save();
    }

    {   // Shared folders: another device's saved version is picked up; with local changes, the
        // user is asked.
        session.save();
        const auto dirNow = session.packageDir().getFullPathName().toStdString();
        auto other = ynot::loadProjectPackage(dirNow);
        other.tracks[0].name = "Changed elsewhere";
        juce::Thread::sleep(1100);  // file times have 1 s resolution on some file systems
        ynot::saveProjectPackage(other, dirNow);
        int calls = 0;
        bool sawLocal = true;
        session.onChangedOnDisk = [&](bool local) { ++calls; sawLocal = local; };
        session.checkDiskForTesting();
        const bool reloaded = session.project().tracks[0].name == "Changed elsewhere" && calls == 1 && !sawLocal;
        session.edit([](ynot::Project& p) { p.tracks[0].name = "Mine"; });
        other.tracks[0].name = "Theirs";
        juce::Thread::sleep(1100);
        ynot::saveProjectPackage(other, dirNow);
        session.checkDiskForTesting();
        const bool asked = calls == 2 && sawLocal && session.project().tracks[0].name == "Mine";
        session.keepMineOverDisk();
        session.onChangedOnDisk = nullptr;
        expect(reloaded && asked && ynot::loadProjectPackage(dirNow).tracks[0].name == "Mine",
               "a song saved by another device (shared folder) reloads; with local changes the user decides");
        session.edit([](ynot::Project& p) { p.tracks[0].name = "Lead vocal"; });
        session.save();
    }

    {   // Plugin Manager: a plugin file installs into this computer's VST3 folder.
        const auto tmp = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("Ynot Test Plugin.vst3");
        tmp.deleteRecursively();
        tmp.getChildFile("Contents").createDirectory();
        tmp.getChildFile("Contents").getChildFile("Info.txt").replaceWithText("test");
        juce::File to;
        const auto err = JucePluginHost::installPluginFile(tmp, to);
        expect(err.isEmpty() && to.getChildFile("Contents").getChildFile("Info.txt").existsAsFile() &&
                   to.getParentDirectory() == JucePluginHost::userPluginFolder(tmp),
               "Install Plugin copies a .vst3 into this computer's VST3 folder");
        std::cout << "  info installed to " << to.getParentDirectory().getFullPathName() << std::endl;
        to.deleteRecursively();
        tmp.deleteRecursively();
        expect(JucePluginHost::isInstaller(juce::File::getCurrentWorkingDirectory().getChildFile("Setup.pkg")) &&
                   !JucePluginHost::isInstaller(tmp),
               "developer installers (.pkg/.dmg/.exe/.msi) are told apart from plugins");
    }
    {   // Low Latency Mode: smallest buffer, effects that add delay skipped live, and back again.
        session.edit([](ynot::Project& p) { ynot::addInsert(p, p.tracks[0].id, ynot::makeBuiltin(ynot::kBuiltinTune, "Ynot Tune")); });
        const int before = session.bufferSize();
        // The smallest size this device offers (32 or more); virtual test devices sometimes list none.
        int smallest = before;
        {
            auto* dev = session.device().manager().getCurrentAudioDevice();
            std::cout << "  info device: " << (dev ? dev->getName().toStdString() + " (" + dev->getTypeName().toStdString() + ")" : std::string("none"))
                      << std::endl;
        }
        std::cout << "  info buffer sizes:";
        for (int sz : session.availableBufferSizes()) {
            std::cout << " " << sz;
            if (sz >= 32) smallest = std::min(smallest, sz);
        }
        std::cout << std::endl;
        const auto err = session.setLowLatency(true);
        const bool on = err.isEmpty() && session.lowLatency() && session.bufferSize() <= 64 && session.bufferSize() < before && session.lowLatencyBypassed() == 1;
        (void)smallest;
        std::cout << "  info low latency: buffer " << before << " -> " << session.bufferSize() << ", skipped "
                  << session.lowLatencyBypassed() << (err.isEmpty() ? "" : ", error: " + err.toStdString()) << std::endl;
        {   // Restart with Low Latency left on: the new session must come up with the small buffer
            // (it used to show Low Latency on while running at the usual size).
            Session restarted(host);
            expect(restarted.lowLatency() && restarted.bufferSize() <= 64,
                   "Low Latency left on: after a restart the buffer is the smallest again");
            expect(restarted.setLowLatency(true).isEmpty() && restarted.bufferSize() <= 64,
                   "pressing Low Latency when it's already on keeps the smallest buffer");
        }
        session.setLowLatency(false);
        std::cout << "  info after off: low=" << session.lowLatency() << " buffer " << session.bufferSize() << " skipped "
                  << session.lowLatencyBypassed() << std::endl;
        expect(on && !session.lowLatency() && session.bufferSize() == before && session.lowLatencyBypassed() == 0,
               "Low Latency Mode: smallest buffer and delay-adding effects skipped; turning it off restores both");
        session.undo();
    }

    {   // Editing while the song plays: a held note and the reverb tail carry on through an edit
        // elsewhere (instruments and effects aren't reset); editing that track's notes lets go.
        session.edit([](ynot::Project& p) {
            for (auto& t : p.tracks) t.mute = t.name != "Keys";
            const auto rev = ynot::addEffectReturn(p, ynot::kBuiltinReverb);
            for (auto& t : p.tracks)
                if (t.name == "Keys") {
                    t.midiClips = {{ynot::newId(), 0, 16 * ynot::kTicksPerQuarter, {{0, 16 * ynot::kTicksPerQuarter, 60, 100}}, std::nullopt, {}}};
                    ynot::setSend(p, t.id, rev, -6);
                }
        });
        std::vector<float> silence(512), outL(512), outR(512);
        const float* ins[2] = {silence.data(), silence.data()};
        float* outs[2] = {outL.data(), outR.data()};
        auto level = [&](int blocks) {
            double e = 0;
            for (int b = 0; b < blocks; ++b) {
                session.processForTesting(ins, 2, outs, 2, 512);
                for (float v : outL) e += static_cast<double>(v) * v;
            }
            return std::sqrt(e / (blocks * 512.0));
        };
        session.seekToTick(0);
        session.play();
        const double before = level(40);
        session.edit([](ynot::Project& p) { p.tempoBpm = 121; });  // an edit somewhere else
        const double after = level(4);
        std::string keys;
        for (const auto& t : session.project().tracks)
            if (t.name == "Keys") keys = t.id;
        session.edit([&](ynot::Project& p) {
            for (auto& t : p.tracks)
                if (t.id == keys) t.midiClips[0].notes.clear();  // the held note is deleted
        });
        level(40);  // release + reverb tail die away
        const double released = level(8);
        session.stop();
        expect(before > 0.01 && after > 0.5 * before && released < 0.2 * before,
               "editing while playing doesn't cut sound off; deleting a held note releases it");
        session.undo();
        session.undo();
        session.undo();
    }

    {   // Sharing: the song (with its recordings) as one .ynotsong file that opens anywhere.
        session.save();
        const auto original = session.packageDir();
        const auto before = ynot::projectToJson(session.project()).dump();
        const auto file = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("ynot-smoke-share.ynotsong");
        const auto err = session.exportSongFile(file);
        juce::File opened;
        const auto err2 = session.importSongFile(file, opened);
        bool media = !session.project().media.empty();
        for (const auto& m : session.project().media) media &= opened.getChildFile(m.fileName).existsAsFile();
        expect(err.isEmpty() && err2.isEmpty() && opened != original && media &&
                   ynot::projectToJson(session.project()).dump() == before,
               "a song sent as a .ynotsong file opens with everything, recordings included");
        // A damaged or hostile file is refused.
        juce::File bad = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("ynot-smoke-bad.ynotsong");
        bad.replaceWithText("not a song");
        juce::File none;
        expect(session.importSongFile(bad, none).isNotEmpty(), "a file that isn't a song is refused");
        bad.deleteFile();
        file.deleteFile();
        session.open(original);
        opened.deleteRecursively();
    }

    {   // Save As copies the song (with its recordings) and continues in the copy; edits mark it unsaved.
        session.edit([&](ynot::Project& p) { p.tracks[0].name = "Lead vocal"; });
        const bool markedEdited = session.isModified();
        const auto copyDir = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("ynot-saveas-test.ynot");
        copyDir.deleteRecursively();
        const auto original = session.packageDir();
        const auto err = session.saveAs(copyDir);
        auto copy = ynot::loadProjectPackage(copyDir.getFullPathName().toStdString());
        bool mediaCopied = !copy.media.empty();
        for (const auto& m : copy.media) mediaCopied &= copyDir.getChildFile(m.fileName).existsAsFile();
        expect(markedEdited && err.isEmpty() && !session.isModified() && session.packageDir() == copyDir &&
                   copy.tracks[0].name == "Lead vocal" && copy.name == "ynot-saveas-test" && mediaCopied &&
                   Session::recentProjects().contains(copyDir.getFullPathName()),
               "Save As copies the song and its recordings, continues there and lists it under recent songs");
        expect(session.saveAs(original).isNotEmpty(), "Save As refuses to overwrite an existing song");
        session.open(original);  // carry on with the original for the rest of the test
        copyDir.deleteRecursively();
    }

    {   // Master Suite: on the Stereo Out, the song runs through it live; settings change the sound
        // immediately (no rebuild), the ceiling holds, meters and spectrum feed fill, presets save.
        const auto pid = MasterSuitePanel::ensureOnMaster(session);
        bool onMaster = false;
        for (const auto& x : session.project().masterInserts) onMaster |= x.id == pid && x.uid == ynot::kBuiltinMasterSuite;
        expect(onMaster && MasterSuitePanel::ensureOnMaster(session) == pid, "Master Suite goes on the Stereo Out once");
        auto live = ynot::masterSuiteLive(pid);
        session.seekToTick(0);
        session.play();
        const int block = 512;
        std::vector<float> silence(block), outL(block), outR(block);
        const float* ins[2] = {silence.data(), silence.data()};
        float* outs[2] = {outL.data(), outR.data()};
        auto run = [&](int blocks, float& peak) {
            peak = 0;
            for (int b = 0; b < blocks; ++b) {
                session.processForTesting(ins, 2, outs, 2, block);
                for (int i = 0; i < block; ++i) peak = std::max({peak, std::abs(outL[static_cast<size_t>(i)]), std::abs(outR[static_cast<size_t>(i)])});
            }
        };
        session.setLowLatency(true);  // the suite must keep running in Low Latency mode too
        const uint32_t before = live->written.load();
        float peak = 0;
        run(200, peak);
        const bool flowing = live->written.load() - before >= 200u * block && live->lufsOut.load() > -60.f;
        expect(flowing && peak <= std::pow(10.0f, -1.0f / 20.f) + 1e-4f, "the song plays through the Master Suite live, under its -1 dB ceiling");
        // Live change: louder output with the ceiling lowered to -6 dB: heard at once, nothing rebuilt.
        auto s = ynot::MasterSuiteSettings::fromJson(session.project().masterInserts.back().params);
        s.ceilingDb = -6;
        live->setSettings(s);
        run(100, peak);
        expect(peak <= std::pow(10.0f, -6.0f / 20.f) + 1e-4f, "Master Suite changes are heard immediately while playing");
        {
            MasterSuitePanel panel(session, Theme::load(), pid);
            panel.applyPreset(1);  // Hip-Hop
            const auto saved = ynot::MasterSuiteSettings::fromJson(session.project().masterInserts.back().params);
            expect(saved == ynot::masterSuitePresets()[1].settings, "a Master Suite preset is applied and saved with the song");
            panel.selectModule(0);
            panel.feedForTesting();
        }
        session.stop();
        session.setLowLatency(false);
        session.edit([&](ynot::Project& p) {
            p.masterInserts.erase(std::remove_if(p.masterInserts.begin(), p.masterInserts.end(),
                                                 [&](const ynot::PluginInstance& x) { return x.id == pid; }),
                                  p.masterInserts.end());
        });
    }

    session.save();
    auto reopened = ynot::loadProjectPackage(dir.getFullPathName().toStdString());
    expect(ynot::projectToJson(reopened) == ynot::projectToJson(session.project()), "save/reopen is lossless");
    std::cout << (failures ? "SMOKE TEST FAILED" : "smoke test passed") << std::endl;
    return failures ? 1 : 0;
}

// Drives the session's audio callback in real time without hardware (UI tests on machines
// with no sound card). Same thread model as a real device: a separate high-priority thread.
class SimulatedAudio : private juce::HighResolutionTimer {
public:
    // `inputTone`: feed a varying test tone into the inputs (to see recording waveforms).
    SimulatedAudio(Session& s, bool inputTone) : session_(s), tone_(inputTone), in_(256, 0.f), outL_(256), outR_(256) {
        session_.simulateInputsForTesting(2);
        startTimer(5);  // ~256 frames at 48 kHz per 5.3 ms
    }
    ~SimulatedAudio() override { stopTimer(); }

private:
    void hiResTimerCallback() override {
        if (tone_)
            for (int i = 0; i < 240; ++i, ++t_) {
                const double env = 0.5 + 0.45 * std::sin(t_ / 48000.0 * 2.0);  // swells, like a voice
                in_[static_cast<size_t>(i)] = static_cast<float>(0.6 * env * std::sin(t_ * 2 * 3.14159265 * 220.0 / 48000.0));
            }
        const float* ins[2] = {in_.data(), in_.data()};
        float* outs[2] = {outL_.data(), outR_.data()};
        session_.processForTesting(ins, 2, outs, 2, 240);  // 240 frames = 5 ms at 48 kHz
    }
    Session& session_;
    bool tone_;
    int64_t t_ = 0;
    std::vector<float> in_, outL_, outR_;
};

class MainWindow : public juce::DocumentWindow, private juce::KeyListener {
public:
    MainWindow(const juce::String& name, Session& session, JucePluginHost& host)
        : DocumentWindow(name, juce::Colours::black, DocumentWindow::allButtons) {
        // Shortcuts must work even when nothing inside the window has keyboard focus
        // (e.g. right after a popup menu closes): unhandled keys reach the window, which
        // forwards them to the main component.
        addKeyListener(this);
        setUsingNativeTitleBar(true);
        setContentOwned(new MainComponent(session, host), true);
#if JUCE_IOS || JUCE_ANDROID
        setFullScreen(true);
#else
        setResizable(true, true);
        setResizeLimits(360, 480, 10000, 10000);
        centreWithSize(getWidth(), getHeight());
#endif
        setVisible(true);
        if (auto* c = getContentComponent()) c->grabKeyboardFocus();
    }
    // Shortcuts keep working when the user returns to the window.
    void activeWindowStatusChanged() override {
        DocumentWindow::activeWindowStatusChanged();
        if (isActiveWindow())
            if (auto* c = getContentComponent())
                if (!c->hasKeyboardFocus(true)) c->grabKeyboardFocus();
    }
    void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }

private:
    // The focused component lives in another window (AI Studio's prompt box, say) but the keys
    // came here: they belong to it, not to musical typing.
    static juce::Component* focusElsewhere(juce::Component* self) {
        auto* f = juce::Component::getCurrentlyFocusedComponent();
        return f != nullptr && f->getTopLevelComponent() != self ? f : nullptr;
    }
    bool keyPressed(const juce::KeyPress& key, juce::Component*) override {
        if (auto* f = focusElsewhere(this)) {
            if (auto* te = dynamic_cast<juce::TextEditor*>(f)) {
                if (te->keyPressed(key)) return true;
                if (key.getTextCharacter() >= ' ' && !key.getModifiers().isCommandDown() && !key.getModifiers().isCtrlDown()) {
                    te->insertTextAtCaret(juce::String::charToString(key.getTextCharacter()));
                    return true;
                }
            }
            return f->keyPressed(key);
        }
        auto* mc = dynamic_cast<MainComponent*>(getContentComponent());
        return mc != nullptr && mc->keyPressed(key);
    }
    bool keyStateChanged(bool isKeyDown, juce::Component*) override {
        if (focusElsewhere(this)) return false;  // no notes while typing in another window
        auto* mc = dynamic_cast<MainComponent*>(getContentComponent());
        return mc != nullptr && mc->keyStateChanged(isKeyDown);
    }
};


// Live collaboration check: two Ynot sessions in one process talk over a real TCP connection
// (direct, or through a relay given as --relay host:port). Runs on the message loop.
class CollabTest : private juce::Timer {
public:
    CollabTest(const juce::File& dir, juce::String relay) : dir_(dir), relay_(std::move(relay)) {
        dir_.deleteRecursively();
        a_ = std::make_unique<Session>(host_);
        b_ = std::make_unique<Session>(host_);
        a_->newDemo(dir_.getChildFile("alice.ynot"));
        ca_ = std::make_unique<CollabSession>(*a_);
        cb_ = std::make_unique<CollabSession>(*b_);
        juce::String err;
        if (relay_.isEmpty()) {
            err = ca_->host("Alice", 47911, false);
            if (err.isEmpty()) err = cb_->join("Bob", "127.0.0.1", 47911, dir_.getChildFile("bob"));
        } else {
            const auto h = relay_.upToFirstOccurrenceOf(":", false, false);
            const int port = relay_.fromFirstOccurrenceOf(":", false, false).getIntValue();
            const auto code = ca_->hostViaRelay("Alice", h, port, err);
            if (err.isEmpty()) err = cb_->joinViaRelay("Bob", h, port, code, dir_.getChildFile("bob"));
        }
        expect(err.isEmpty(), "connected (" + juce::String(relay_.isEmpty() ? "direct" : "relay") + ")" +
                                  (err.isEmpty() ? juce::String() : ": " + err));
        startTimer(50);
    }
    int failures = 0;
    std::function<void()> onDone;

private:
    void expect(bool ok, const juce::String& what) {
        std::cout << (ok ? "  ok   " : "  FAIL ") << what << std::endl;
        failures += ok ? 0 : 1;
    }
    bool same() const { return ynot::projectToJson(a_->project()).dump() == ynot::projectToJson(b_->project()).dump(); }
    void timerCallback() override {
        ++ticks_;
        if (ticks_ > 400) {  // 20 s
            expect(false, "timed out at step " + juce::String(step_));
            finish();
            return;
        }
        switch (step_) {
            case 0:  // Bob receives the song and its recordings
                if (cb_->joined() && b_->hasProject() && cb_->mediaReceived() >= static_cast<int>(a_->project().media.size())) {
                    expect(same(), "the guest gets the host's song");
                    bool files = true;
                    for (const auto& m : b_->project().media) files &= b_->packageDir().getChildFile(m.fileName).existsAsFile();
                    expect(files, "the guest gets every recording");
                    expect(ca_->participants().size() == 2, "the host sees the guest: " + ca_->participants().joinIntoString(", "));
                    // Both edit at the same time.
                    a_->edit([](ynot::Project& p) { p.tracks[0].name = "Alice was here"; });
                    b_->edit([](ynot::Project& p) { ynot::addTrack(p, ynot::TrackKind::Audio, "Bob's guitar"); });
                    b_->setTrackGain(b_->project().tracks[1].id, -7);
                    step_ = 1;
                    ticks_ = 0;
                }
                break;
            case 1:  // everyone ends up with both edits
                if (ticks_ > 10 && same()) {
                    bool bobTrack = false;
                    for (const auto& t : a_->project().tracks) bobTrack |= t.name == "Bob's guitar";
                    expect(bobTrack && a_->project().tracks[0].name == "Alice was here" &&
                               std::abs(a_->project().tracks[1].gainDb + 7) < 1e-9,
                           "simultaneous edits from both sides merge into the same song");
                    // Bob adds a recording: the host receives the file.
                    ynot::AudioBuffer take;
                    take.channels = 1;
                    for (int i = 0; i < 24000; ++i) take.samples.push_back(static_cast<float>(0.3 * std::sin(i * 0.05)));
                    b_->edit([&](ynot::Project& p) {
                        const auto t = ynot::addTrack(p, ynot::TrackKind::Audio, "Bob take");
                        ynot::importAudioClip(p, b_->packageDir().getFullPathName().toStdString(), t, take, 0);
                    });
                    step_ = 2;
                    ticks_ = 0;
                }
                break;
            case 2:
                if (ticks_ > 10 && same()) {
                    bool files = true;
                    for (const auto& m : a_->project().media) files &= a_->packageDir().getChildFile(m.fileName).existsAsFile();
                    if (!files) break;
                    expect(true, "a guest's new recording reaches the host");
                    finish();
                }
                break;
            default: break;
        }
    }
    void finish() {
        stopTimer();
        ca_->leave();
        cb_->leave();
        if (onDone) onDone();
    }
    juce::File dir_;
    juce::String relay_;
    JucePluginHost host_;
    std::unique_ptr<Session> a_, b_;
    std::unique_ptr<CollabSession> ca_, cb_;
    int step_ = 0, ticks_ = 0;
};

juce::File pluginCacheFile() {
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("Ynot").getChildFile("plugins.xml");
}


// ---- AI Studio self test: drives the window step by step (each step waits for the last).
namespace {
struct StepRunner : juce::Timer {
    std::vector<std::function<bool()>> steps;  // true when the step is finished
    size_t at = 0;
    int waited = 0;
    std::function<void()> onTimeout, onDone;
    void timerCallback() override {
        if (at >= steps.size()) {
            stopTimer();
            onDone();
            return;
        }
        if (steps[at]()) {
            ++at;
            waited = 0;
        } else if (++waited > 1200) {  // 2 minutes
            stopTimer();
            onTimeout();
        }
    }
};

void runAiStudioTest(Session& session, juce::DocumentWindow& window, const juce::File& shot, std::function<void(int)> finish) {
    auto* runner = new StepRunner();
    auto failures = std::make_shared<int>(0);
    auto expect = [failures](bool ok, const juce::String& what) {
        std::cout << (ok ? "  ok   " : "  FAIL ") << what << std::endl;
        *failures += ok ? 0 : 1;
    };
    juce::ignoreUnused(window);
    auto reqLog = juce::File(juce::SystemStats::getEnvironmentVariable("YNOT_AI_TEST_OUT", "/tmp")).getChildFile("requests.jsonl");
    auto lastRequest = [reqLog] {
        juce::StringArray lines;
        reqLog.readLines(lines);
        lines.removeEmptyStrings();
        return lines.isEmpty() ? juce::String() : lines[lines.size() - 1];
    };
    auto panel = [] { return AiStudio::panelForTesting(); };
    // A 4 s source: chords over a pulse.
    ynot::AudioBuffer src;
    src.sampleRate = 48000;
    src.channels = 2;
    for (int i = 0; i < 4 * 48000; ++i) {
        const double t = i / 48000.0;
        const float v = static_cast<float>(0.2 * (std::sin(2 * 3.14159265 * 220 * t) + std::sin(2 * 3.14159265 * 277.2 * t)) *
                                           (0.6 + 0.4 * std::cos(2 * 3.14159265 * 2 * t)));
        src.samples.push_back(v);
        src.samples.push_back(v);
    }
    auto tracks0 = std::make_shared<size_t>(0);
    auto& st = runner->steps;
    st.push_back([&session, panel] {
        AiStudio::open(session, Theme::load(true));
        return panel() != nullptr;
    });
    st.push_back([] { return AiEngine::get().state() == AiEngine::State::Ready; });
    st.push_back([panel, expect, tracks0, &session] {
        expect(true, "AI Studio opens and finds the AI engine ready");
        *tracks0 = session.project().tracks.size();
        panel()->setPromptForTesting("dark melodic trap, 808s, airy vocals", "Verse 1:\nfirst line\nHook\nsecond line (yeah)");
        panel()->generateForTesting();
        return true;
    });
    st.push_back([panel] { return !panel()->busyForTesting(); });
    st.push_back([panel, expect, lastRequest, &session, tracks0] {
        const auto req = lastRequest();
        expect(panel()->resultCountForTesting() == 1, "Generate: a song comes back from the engine (" + panel()->statusForTesting() + ")");
        expect(req.contains("dark melodic trap") && req.contains("[Verse 1]") && req.contains("[Chorus]") && req.contains("(yeah)"),
               "the prompt and the lyrics (with section tags and ad-libs) are sent");
        panel()->playResultForTesting(0);
        expect(session.isPreviewing() && panel()->visualLevelForTesting() > 0.01f, "Play: it plays and the live display moves");
        panel()->addResultToTimelineForTesting(0);
        expect(session.project().tracks.size() == *tracks0 + 1, "Add to timeline: the result becomes a track");
        panel()->showPage(3);
        const auto lib = AiStudioPanel::libraryDir().findChildFiles(juce::File::findFiles, false, "*.wav");
        expect(panel()->libraryCountForTesting() == 1 && lib.size() == 1 && lib[0].withFileExtension("json").existsAsFile(),
               "My AI Tracks: the finished track is saved and listed");
        panel()->showPage(0);
        return true;
    });
    auto srcCopy = std::make_shared<ynot::AudioBuffer>(src);
    st.push_back([panel, srcCopy] {
        panel()->setSourceForTesting(*srcCopy, "Test Song");
        panel()->showPage(1);
        panel()->separateForTesting(true);
        return true;
    });
    st.push_back([panel] { return !panel()->busyForTesting(); });
    st.push_back([panel, expect, srcCopy, &session, shot] {
        expect(panel()->stemCountForTesting() == 6, "Stems (exact): 6 stems (" + panel()->statusForTesting() + ")");
        const auto mix = panel()->stemMixForTesting();
        float err = 0;
        for (size_t i = 0; i < std::min(mix.samples.size(), srcCopy->samples.size()); i += 7)
            err = std::max(err, std::abs(mix.samples[i] - srcCopy->samples[i]));
        expect(mix.frames() == srcCopy->frames() && err < 1e-4f, "the stems line up and add back up to the source");
        panel()->toggleStemForTesting(0, true, false);
        const auto muted = panel()->stemMixForTesting();
        panel()->toggleStemForTesting(1, false, true);
        const auto solo = panel()->stemMixForTesting();
        expect(std::abs(muted.samples[1000] - 0.7f * srcCopy->samples[1000]) < 1e-4f && std::abs(solo.samples[1000] - 0.25f * srcCopy->samples[1000]) < 1e-4f,
               "mute and solo change what plays");
        panel()->toggleStemForTesting(0, false, false);
        panel()->toggleStemForTesting(1, false, false);
        {   // Loop bars: drums bar 1 (1 s at 240 BPM) repeats to the end; Restore brings the original back.
            const auto before = panel()->stemAudioForTesting(1);
            panel()->loopStemForTesting(1, 1, 1, 240);
            const auto& looped = panel()->stemAudioForTesting(1);
            const int64_t len = static_cast<int64_t>(looped.sampleRate);
            bool periodic = looped.frames() == before.frames();
            for (int64_t f = static_cast<int64_t>(2.1 * looped.sampleRate); periodic && f < static_cast<int64_t>(2.9 * looped.sampleRate); f += 97)
                periodic = std::abs(looped.samples[static_cast<size_t>(f * looped.channels)] -
                                    looped.samples[static_cast<size_t>((f + len) * looped.channels)]) < 1e-6f;
            const bool changed = looped.samples != before.samples;
            panel()->restoreStemForTesting(1);
            expect(periodic && changed && panel()->stemAudioForTesting(1).samples == before.samples,
                   "Loop bars: the chosen bars repeat in time to the end; Restore undoes it");
        }
        const auto n0 = session.project().tracks.size();
        const auto ids = panel()->addStemsToTimelineForTesting();
        bool aligned = ids.size() == 6;
        int64_t start = -1;
        for (const auto& id : ids)
            if (const auto* t = session.project().findTrack(id)) {
                if (start < 0) start = t->audioClips.at(0).startTick;
                aligned = aligned && t->audioClips.size() == 1 && t->audioClips[0].startTick == start;
            }
        expect(aligned && session.project().tracks.size() == n0 + 6, "Add all to timeline: 6 tracks starting at the same tick");
        const auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("ynot-stem-export");
        dir.deleteRecursively();
        const bool ok = panel()->exportStemsForTesting(dir);
        juce::MemoryBlock head;
        const auto files = dir.findChildFiles(juce::File::findFiles, false, "*.wav");
        if (!files.isEmpty()) files[0].loadFileAsData(head);
        expect(ok && files.size() == 6 && head.getSize() > 44 && static_cast<uint8_t>(head[34]) == 24, "Export: 6 stems as 24-bit WAV");
        dir.deleteRecursively();
        panel()->playResultForTesting(0);
        panel()->visualLevelForTesting();
        if (shot != juce::File()) {
            auto img = panel()->createComponentSnapshot(panel()->getLocalBounds(), true, 1.0f);
            shot.deleteFile();
            juce::FileOutputStream os(shot);
            juce::PNGImageFormat().writeImageToStream(img, os);
        }
        panel()->separateForTesting(false);
        return true;
    });
    st.push_back([panel] { return !panel()->busyForTesting(); });
    st.push_back([panel, expect, shot] {
        expect(panel()->stemCountForTesting() == 10, "Stems (detailed): 12 extracted, the 2 silent ones left out (" + panel()->statusForTesting() + ")");
        if (shot != juce::File()) {
            auto img = panel()->createComponentSnapshot(panel()->getLocalBounds(), true, 1.0f);
            const auto f = shot.getSiblingFile(shot.getFileNameWithoutExtension() + "-stems.png");
            f.deleteFile();
            juce::FileOutputStream os(f);
            juce::PNGImageFormat().writeImageToStream(img, os);
        }
        panel()->showPage(2);
        panel()->analyzeForTesting();
        return true;
    });
    st.push_back([panel] { return !panel()->busyForTesting(); });
    st.push_back([panel, expect, shot] {
        const auto a = panel()->analysisForTesting();
        expect(a.contains("Tempo") && a.contains("Key") && a.contains("Chord") && a.contains("structure") && a.contains("Instrumentation"),
               "Analyze: tempo, key, chords, structure and instruments are listed");
        if (shot != juce::File()) {
            auto img = panel()->createComponentSnapshot(panel()->getLocalBounds(), true, 1.0f);
            const auto f = shot.getSiblingFile(shot.getFileNameWithoutExtension() + "-analyze.png");
            f.deleteFile();
            juce::FileOutputStream os(f);
            juce::PNGImageFormat().writeImageToStream(img, os);
        }
        panel()->showPage(0);
        panel()->setTask(static_cast<int>(ynot::AiTask::Reconstruct));
        panel()->generateForTesting();
        return true;
    });
    st.push_back([panel] { return !panel()->busyForTesting(); });
    st.push_back([panel, expect, lastRequest] {
        const auto req = lastRequest();
        expect(panel()->resultCountForTesting() == 2 && req.contains("\"cover\"") && req.contains("\"_src_existed\": true"),
               "Reconstruct: the source goes to the engine and a new performance comes back");
        panel()->showPage(1);
        panel()->regenerateStemForTesting(0);
        return true;
    });
    st.push_back([panel] { return !panel()->busyForTesting(); });
    st.push_back([panel, expect, lastRequest, shot] {
        expect(panel()->statusForTesting().contains("New part") && lastRequest().contains("\"lego\""),
               "Regenerate a stem: the engine plays a new part over the others");
        panel()->showPage(0);
        panel()->setTask(static_cast<int>(ynot::AiTask::Song));
        panel()->setPromptForTesting("Dark melodic trap at 140 BPM, hard 808s, rolling hi-hats, airy female vocals with harmonies, piano and strings",
                                     "[Verse]\nCity lights and I'm still up\n\n[Pre-Chorus]\nHold on...\n\n[Chorus]\nWe don't stop (yeah)\n\n[Bridge]\n...");
        panel()->playResultForTesting(0);
        panel()->visualLevelForTesting();
        if (shot != juce::File()) {
            auto img = panel()->createComponentSnapshot(panel()->getLocalBounds(), true, 1.0f);
            const auto f = shot.getSiblingFile(shot.getFileNameWithoutExtension() + "-generate.png");
            f.deleteFile();
            juce::FileOutputStream os(f);
            juce::PNGImageFormat().writeImageToStream(img, os);
        }
        return true;
    });
    runner->onTimeout = [runner, failures, finish] {
        std::cout << "  FAIL a step timed out" << std::endl;
        std::cout << "AI STUDIO TEST FAILED" << std::endl;
        finish(1);
        juce::ignoreUnused(runner);
    };
    runner->onDone = [failures, finish] {
        std::cout << (*failures ? "AI STUDIO TEST FAILED" : "ai studio test passed") << std::endl;
        finish(*failures);
    };
    runner->startTimer(100);
}
}  // namespace

class YnotApplication : public juce::JUCEApplication {
public:
    const juce::String getApplicationName() override { return "Ynot"; }
    const juce::String getApplicationVersion() override { return ynot::kCoreVersion; }
    // The plugin-scan helper and test modes run alongside the real app.
    bool moreThanOneInstanceAllowed() override {
        const auto args = getCommandLineParameters();
        return args.contains("--scan-one") || args.contains("--plugin-sandbox") || args.contains("--smoke-test") ||
               args.contains("--screenshot") || args.contains("--collab-test");
    }

    void initialise(const juce::String& commandLine) override {
        auto args = juce::StringArray::fromTokens(commandLine, true);
        if (args.contains("--plugin-sandbox")) {  // plugin sandbox helper: runs one plugin, no window
#if JUCE_MAC
            juce::Process::setDockIconVisible(false);
#endif
            const int rc = runSandboxChild(args);
            if (rc != 0) {
                setApplicationReturnValue(rc);
                quit();
            }
            return;  // keeps running (message loop alive for the plugin) until the host says quit
        }
        if (args.contains("--scan-one")) {  // plugin-scan helper process: no window, no audio
#if JUCE_MAC
            juce::Process::setDockIconVisible(false);
#endif
            setApplicationReturnValue(JucePluginHost::runScanChild(args));
            quit();
            return;
        }
        if (args.contains("--collab-test")) {
            const auto dir = juce::File(args[args.indexOf("--collab-test") + 1].unquoted());
            const juce::String relay = args.contains("--relay") ? args[args.indexOf("--relay") + 1] : juce::String();
            collabTest_ = std::make_unique<CollabTest>(dir, relay);
            collabTest_->onDone = [this] {
                std::cout << (collabTest_->failures ? "COLLAB TEST FAILED" : "collab test passed") << std::endl;
                setApplicationReturnValue(collabTest_->failures ? 1 : 0);
                quit();
            };
            return;
        }
        if (args.contains("--lyrics-test")) {  // --lyrics-test <whisper model> <audio file> <lyrics...>
            const int i = args.indexOf("--lyrics-test");
            const juce::File model(args[i + 1].unquoted()), audioFile(args[i + 2].unquoted());
            juce::String lyricsText;
            for (int k = i + 3; k < args.size(); ++k) lyricsText << args[k].unquoted() << "\n";
            int failures = 0;
            auto expect = [&](bool ok, const juce::String& what) {
                std::cout << (ok ? "  ok   " : "  FAIL ") << what << std::endl;
                failures += ok ? 0 : 1;
            };
            const auto decoded = decodeAudioFile(audioFile);
            expect(decoded.ok, "the test vocal decodes");
            juce::String err;
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            const auto heard = recognizeWords(model, decoded.audio, lyricsText.toStdString(), err);
            std::cout << "  heard:";
            for (const auto& w : heard) std::cout << " " << w.text << "@" << juce::String(w.start, 2);
            std::cout << "  (" << (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0 << " s)" << std::endl;
            expect(!heard.empty(), "Whisper hears words" + (err.isEmpty() ? juce::String() : ": " + err));
            auto lines = ynot::captionsFromLyrics(lyricsText.toStdString());
            const auto st = ynot::alignLyrics(lines, heard);
            expect(st.coverage() >= 0.7, "most lyric words are matched (" + juce::String(st.matched) + " of " + juce::String(st.lyricWords) + ")");
            double last = -1;
            bool ordered = true;
            for (const auto& l : lines)
                for (const auto& w : l.words) {
                    ordered &= w.start >= last - 1e-6 && w.end > w.start;
                    last = w.start;
                }
            expect(ordered, "words are timed in order");
            const double dur = static_cast<double>(decoded.audio.frames()) / decoded.audio.sampleRate;
            expect(!lines.empty() && lines.back().end() <= dur + 0.5 && lines.front().start() < 2.0, "timings fall inside the audio");
            std::cout << (failures ? "LYRICS TEST FAILED" : "lyrics test passed") << std::endl;
            setApplicationReturnValue(failures ? 1 : 0);
            quit();
            return;
        }
        if (args.contains("--suno-test")) {  // Suno folder: zipped stems unpack safely and are listed
            const juce::File dir(args[args.indexOf("--suno-test") + 1].unquoted());
            dir.deleteRecursively();
            dir.createDirectory();
            int failures = 0;
            auto expect = [&](bool ok, const char* what) {
                std::cout << (ok ? "  ok   " : "  FAIL ") << what << std::endl;
                failures += ok ? 0 : 1;
            };
            ynot::AudioBuffer tone;
            tone.channels = 2;
            for (int i = 0; i < 4800; ++i) tone.samples.insert(tone.samples.end(), 2, static_cast<float>(std::sin(i * 0.05) * 0.3));
            const auto wav = ynot::encodeWavFloat32(tone);
            dir.getChildFile("Midnight Drive.wav").replaceWithData(wav.data(), wav.size());
            {
                juce::ZipFile::Builder zb;
                const auto tmp = dir.getParentDirectory().getChildFile("suno-test-src");
                tmp.createDirectory();
                for (const char* n : {"Midnight Drive - Vocals.wav", "Midnight Drive - Drums.wav"}) {
                    tmp.getChildFile(n).replaceWithData(wav.data(), wav.size());
                    zb.addFile(tmp.getChildFile(n), 0, n);
                }
                tmp.getChildFile("evil.wav").replaceWithData(wav.data(), wav.size());
                zb.addFile(tmp.getChildFile("evil.wav"), 0, "../../evil.wav");
                juce::FileOutputStream out(dir.getChildFile("Midnight Drive (Stems).zip"));
                zb.writeToStream(out, nullptr);
            }
            expect(unzipNewArchives(dir) == 3, "zipped stems are unpacked");
            expect(!dir.getParentDirectory().getChildFile("evil.wav").exists() &&
                       !dir.getParentDirectory().getParentDirectory().getChildFile("evil.wav").exists(),
                   "a zip can't write outside the Suno folder");
            expect(unzipNewArchives(dir) == 0, "each zip is unpacked once");
            const auto files = ynot::scanLibraryFolder(dir.getFullPathName().toStdString());
            int stems = 0;
            for (const auto& f : files) stems += f.stem.empty() ? 0 : 1;
            expect(files.size() == 4 && stems == 2, "the song and its stems are listed, stems named");
            DecodedAudio d = decodeAudioFile(juce::File(files.back().path));
            expect(d.ok && d.audio.frames() == 4800, "the files decode for preview and import");
            std::cout << (failures ? "SUNO TEST FAILED" : "suno test passed") << std::endl;
            setApplicationReturnValue(failures ? 1 : 0);
            quit();
            return;
        }
        if (args.contains("--smoke-test")) {
            auto dirArg = args[args.indexOf("--smoke-test") + 1].unquoted();
            auto dir = dirArg.isNotEmpty() ? juce::File(dirArg)
                                           : juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("ynot-smoke.ynot");
            setApplicationReturnValue(runSmokeTest(dir));
            quit();
            return;
        }
        if (args.contains("--layout-as"))
            MainComponent::layoutPlatformOverride =
                ynot::platformFromString(args[args.indexOf("--layout-as") + 1].toStdString());
        host_ = std::make_unique<JucePluginHost>();
        host_->loadCache(pluginCacheFile());  // plugins scanned on a previous launch
        host_->setSandboxExecutable(juce::File::getSpecialLocation(juce::File::currentExecutableFile));
        session_ = std::make_unique<Session>(*host_);
        if (args.contains("--open")) {
            try {
                session_->open(juce::File(args[args.indexOf("--open") + 1].unquoted()));
            } catch (const std::exception& e) {
                std::cerr << "could not open project: " << e.what() << std::endl;
            }
        }
        window_ = std::make_unique<MainWindow>(getApplicationName(), *session_, *host_);
        for (const auto& a : args)  // launched by opening a song file
            if (!a.startsWith("-") && (a.unquoted().endsWith(".ynotsong") || a.unquoted().endsWith(".ynot")))
                if (auto* mc = dynamic_cast<MainComponent*>(window_->getContentComponent())) mc->openFile(juce::File(a.unquoted()));
        if (args.contains("--show-keys"))
            if (auto* mc = dynamic_cast<MainComponent*>(window_->getContentComponent())) mc->showKeyboard(true);
        if (args.contains("--with-reverb-return") && session_->hasProject())  // UI checks: a return with sends
            session_->edit([](ynot::Project& p) {
                const auto rev = ynot::addEffectReturn(p, ynot::kBuiltinReverb);
                for (auto& t : p.tracks)
                    if (t.kind != ynot::TrackKind::Bus && t.id != rev) ynot::setSend(p, t.id, rev, -12);
            });
        if (args.contains("--show-pianoroll") && session_->hasProject())  // UI checks
            if (auto* mc = dynamic_cast<MainComponent*>(window_->getContentComponent()))
                for (const auto& t : session_->project().tracks)
                    if (t.name == "Keys" && !t.midiClips.empty()) {
                        mc->openPianoRoll(t.id, t.midiClips[0].id);
                        break;
                    }
        if (args.contains("--keys-test")) {  // presses Logic-style key commands and checks what they did
            auto* mc = dynamic_cast<MainComponent*>(window_->getContentComponent());
            int failures = 0;
            auto expect = [&](bool ok, const char* what) {
                std::cout << (ok ? "  ok   " : "  FAIL ") << what << std::endl;
                failures += ok ? 0 : 1;
            };
            auto& s = *session_;
            const auto cmd = juce::ModifierKeys::commandModifier, alt = juce::ModifierKeys::altModifier;
            auto press = [&](int code, int mods = 0, juce::juce_wchar ch = 0) { mc->keyPressed(juce::KeyPress(code, mods, ch)); };
            auto keys = [&]() -> const ynot::Track* {
                for (const auto& t : s.project().tracks)
                    if (t.name == "Keys") return &t;
                return nullptr;
            };
            if (!mc || !s.hasProject() || !keys() || keys()->midiClips.empty()) {
                std::cout << "keys test needs the demo song (--open)" << std::endl;
                failures = 1;
            } else {
                auto& av = mc->arrange();
                const std::string kid = keys()->id;
                const auto first = keys()->midiClips[0];
                av.focusTrack(kid);
                s.seekToTick(0);
                av.clearSelection();
                press(juce::KeyPress::rightKey);
                expect(av.selectedClipId() == first.id, "Right arrow selects the first region on the selected track");
                s.seekToTick(first.startTick + first.lengthTick / 2);
                const size_t before = keys()->midiClips.size();
                press('t', cmd);
                expect(keys()->midiClips.size() == before + 1, "Cmd+T splits the region at the playhead");
                press('a', cmd);
                press('j', cmd);
                expect(keys()->midiClips.size() == before, "Cmd+J joins the selected regions again");
                av.focusTrack(kid);
                s.seekToTick(0);
                av.clearSelection();
                press(juce::KeyPress::rightKey);
                const auto start = keys()->midiClips[0].startTick;
                press(juce::KeyPress::rightKey, alt);
                expect(keys()->midiClips[0].startTick == start + ynot::kTicksPerQuarter / 4 ||
                           keys()->midiClips[0].startTick > start,
                       "Option+Right nudges the region later");
                press(juce::KeyPress::leftKey, alt);
                expect(keys()->midiClips[0].startTick == start, "Option+Left nudges it back");
                {   // Plain arrows nudge the selected region, by the Nudge value.
                    press(juce::KeyPress::rightKey);
                    const bool later = keys()->midiClips[0].startTick > start;
                    press(juce::KeyPress::leftKey);
                    expect(later && keys()->midiClips[0].startTick == start, "Right / Left nudge the selected region and back");
                    av.setNudgeUnit(ArrangeView::NudgeUnit::Bar);
                    press(juce::KeyPress::rightKey);
                    expect(keys()->midiClips[0].startTick == start + s.project().barTicks(), "Nudge value Bar: one press moves a bar");
                    press(juce::KeyPress::leftKey);
                    // An audio region, one sample at a time.
                    const ynot::Track* at = nullptr;
                    for (const auto& t : s.project().tracks)
                        if (!t.audioClips.empty()) at = &t;
                    if (at) {
                        const auto tid = at->id, cid = at->audioClips[0].id;
                        const double mrate = s.project().findMedia(at->audioClips[0].mediaId)->sampleRate;
                        auto sound = [&] {
                            for (const auto& t : s.project().tracks)
                                for (const auto& c : t.audioClips)
                                    if (c.id == cid) return ynot::audioClipSoundStart(s.project(), c) * mrate;
                            return -1.0;
                        };
                        av.clearSelection();
                        av.focusTrack(tid);
                        s.seekToTick(0);
                        press(juce::KeyPress::rightKey);  // selects it
                        av.setNudgeUnit(ArrangeView::NudgeUnit::Sample);
                        const double s0 = sound();
                        for (int i = 0; i < 3; ++i) press(juce::KeyPress::rightKey);
                        const double moved = sound() - s0;
                        press(juce::KeyPress::leftKey);
                        expect(av.selectedClipId() == cid && std::abs(moved - 3) < 0.05 && std::abs(sound() - s0 - 2) < 0.05,
                               "Nudge value Sample: each press moves the audio exactly one sample");
                        s.undo();
                        s.undo();
                        s.undo();
                        s.undo();
                        juce::ignoreUnused(tid);
                    }
                    av.setNudgeUnit(ArrangeView::NudgeUnit::Grid);
                    // Click the ruler: the arrows move the playhead instead.
                    av.setPlayheadFocus(true);
                    s.seekToTick(0);
                    press(juce::KeyPress::rightKey);
                    const auto p1 = s.positionTick();
                    press(juce::KeyPress::rightKey, juce::ModifierKeys::shiftModifier);
                    const auto p2 = s.positionTick();
                    press(juce::KeyPress::leftKey);
                    expect(p1 > 0 && p2 >= s.project().barTicks() && s.positionTick() < p2 && keys()->midiClips[0].startTick == start,
                           "After a ruler click, Right / Shift+Right / Left move the playhead (regions stay put)");
                    av.setPlayheadFocus(false);
                    expect(mc->nudgeButtonForTesting().isShowing(), "the Nudge drop-down is on the toolbar");
                    av.clearSelection();
                    av.focusTrack(kid);
                    s.seekToTick(0);
                    press(juce::KeyPress::rightKey);  // the Keys region again, for the next checks
                }
#if JUCE_MAC
                press('m', juce::ModifierKeys::ctrlModifier);
#else
                press('M', juce::ModifierKeys::ctrlModifier | juce::ModifierKeys::shiftModifier);
#endif
                expect(ynot::isRegionMuted(*keys(), keys()->midiClips[0].id), "Ctrl+M mutes the region");
                press('s', 0, 's');
                expect(keys()->solo, "S solos the selected track");
                press('s', 0, 's');
                press('m', 0, 'm');
                expect(keys()->mute, "M mutes the selected track");
                press('m', 0, 'm');
                const bool loop = s.loopEnabled();
                press('c', 0, 'c');
                expect(s.loopEnabled() != loop, "C toggles Cycle");
                const bool click = s.metronome();
                press('k', 0, 'k');
                expect(s.metronome() != click, "K toggles the metronome");
                s.seekToTick(0);
                press('.', 0, '.');
                expect(s.positionTick() == s.project().barTicks(), ". moves forward one bar");
                press(',', 0, ',');
                expect(s.positionTick() == 0, ", moves back one bar");
                press('3', 0, '3');
                expect(av.tool() == ArrangeView::Tool::Eraser, "3 picks the Eraser tool");
                press(juce::KeyPress::escapeKey);
                expect(av.tool() == ArrangeView::Tool::Pointer, "Esc goes back to the Pointer");
                const size_t tracks = s.project().tracks.size();
                press('a', cmd | alt);
                press('s', cmd | alt);
                expect(s.project().tracks.size() == tracks + 2, "Option+Cmd+A / Option+Cmd+S add audio and instrument tracks");
                press(juce::KeyPress::upKey);
                expect(av.focusedTrackId() != "", "Up arrow selects the track above");
                {  // Logic's selection commands
                    const auto shift = juce::ModifierKeys::shiftModifier;
                    av.clearSelection();
                    s.seekToTick(0);
                    press('F', shift, 'F');
                    expect(av.selectionCount() == static_cast<int>(ynot::allRegions(s.project()).size()),
                           "Shift+F selects all following (from the start: every region)");
                    av.clearSelection();
                    av.focusTrack(kid);
                    s.seekToTick(0);
                    av.clearSelection();
                    press(juce::KeyPress::rightKey);  // one region on the Keys track
                    press('T', shift, 'T');
                    expect(av.selectionCount() == static_cast<int>(ynot::allRegions(s.project()).size()) - 1,
                           "Shift+T inverts the selection");
                    press('M', shift, 'M');
                    expect(av.selectionCount() == static_cast<int>(ynot::selectMuted(s.project()).size()),
                           "Shift+M selects the muted regions");
                }
                {  // track selection and moving tracks
                    auto order = [&] {
                        std::vector<std::string> v;
                        for (const auto* t : s.project().orderedTracks()) v.push_back(t->id);
                        return v;
                    };
                    const auto o0 = order();
                    if (o0.size() >= 3) {
                        av.selectTrackClick(o0[0], false, false);
                        av.selectTrackClick(o0[1], true, false);  // Cmd-click adds
                        expect(av.selectedTracks().size() == 2, "Cmd-click selects two tracks");
                        press(juce::KeyPress::downKey, cmd | alt);
                        const auto o1 = order();
                        expect(o1[1] == o0[0] && o1[2] == o0[1], "Option+Cmd+Down moves both selected tracks down");
                        av.moveSelectedTracksTo(0);
                        expect(order() == o0, "dragging them back to the top restores the order");
                        av.selectTrackClick(o0[0], false, false);
                        av.selectTrackClick(o0[2], false, true);  // Shift-click: a range
                        expect(av.selectedTracks().size() == 3, "Shift-click selects a range of tracks");
                        av.setSelectedTracks({});
                    }
                }
                {  // Mood light: on, behind the tracks, frames follow the song
                    auto& mc2 = *mc;
                    (void)mc2;
                    MoodController moodTest(s);
                    moodTest.settings.on = true;
                    moodTest.settings.motion = ynot::MoodMotion::Beat;
                    std::optional<ynot::MoodFrame> got;
                    moodTest.onBackgroundFrame = [&](const std::optional<ynot::MoodFrame>& f) { got = f; };
                    moodTest.apply();
                    expect(got.has_value() && got->brightness > 0.f, "Mood light on: frames paint behind the tracks");
                    moodTest.settings.on = false;
                    moodTest.apply();
                    expect(!got.has_value(), "Mood light off: the tracks are plain again");
                }
                {  // snap follows the time signature
                    av.setSnap(s.project().beatTicks());
                    s.setTimeSignature(6, 8);
                    auto choices = ynot::kTicksPerQuarter > 0 ? ArrangeView::snapChoices(s.project()) : std::vector<int64_t>{};
                    auto sorted = choices;
                    std::sort(sorted.begin(), sorted.end());
                    const bool unique = std::adjacent_find(sorted.begin(), sorted.end()) == sorted.end();
                    const bool hasQuarter = std::find(choices.begin(), choices.end(), ynot::kTicksPerQuarter) != choices.end();
                    const bool hasDotted = std::find(choices.begin(), choices.end(), ynot::kTicksPerQuarter * 3 / 2) != choices.end();
                    expect(unique && hasQuarter && hasDotted, "6/8: the Snap menu lists every note value once (1/4 and 1/4. too)");
                    expect(av.snap() == ynot::kTicksPerQuarter / 2, "Snap: Beat follows the time signature (an eighth in 6/8)");
                    expect(ArrangeView::noteValueName(ynot::kTicksPerQuarter / 3) == "1/8T" &&
                               ArrangeView::noteValueName(ynot::kTicksPerQuarter * 3 / 4) == "1/8.",
                           "triplet and dotted names");
                    s.setTimeSignature(4, 4);
                    av.setSnap(0);
                }
                {  // plugin windows: adding a built-in effect opens its window; knobs change the song
                    std::string pid;
                    s.edit([&](ynot::Project& p) {
                        auto fx = ynot::makeBuiltin(ynot::kBuiltinCompressor, "Ynot Compressor");
                        pid = fx.id;
                        ynot::addInsert(p, kid, fx);
                    });
                    static Theme t = Theme::load(true);
                    expect(openPluginWindow(s, t, pid) && openBuiltinPluginWindows() == 1, "a built-in effect opens its window");
                    expect(openPluginWindow(s, t, pid) && openBuiltinPluginWindows() == 1, "opening it again brings the same window forward");
                    BuiltinPluginPanel panel(s, t, pid);
                    panel.setControlForTesting("thresholdDb", -30);
                    double thr = 0;
                    for (const auto& fx : keys()->inserts)
                        if (fx.id == pid) thr = fx.params.getNumber("thresholdDb", 0);
                    expect(std::abs(thr + 30) < 1e-6, "turning a knob changes the plugin's setting");
                    s.undo();
                    for (const auto& fx : keys()->inserts)
                        if (fx.id == pid) thr = fx.params.getNumber("thresholdDb", 0);
                    expect(std::abs(thr + 30) > 1e-6, "Cmd+Z undoes the knob move");
                    panel.setExpanded(true);
                    expect(panel.getWidth() > 600, "Expand makes the controls bigger");
                    closeAllPluginWindows();
                }
                {  // S: slice on the fly while playing; stopped, S solos
                    av.clearSelection();
                    av.focusTrack(kid);
                    const auto c0 = keys()->midiClips[0];
                    const size_t before = keys()->midiClips.size();
                    s.seekToTick(c0.startTick + c0.lengthTick / 2);
                    s.play();
                    press('s', 0, 's');
                    s.stop();
                    expect(keys()->midiClips.size() == before + 1, "S while playing slices the region under the playhead");
                    s.undo();
                    const bool soloBefore = keys()->solo;
                    press('s', 0, 's');
                    expect(keys()->solo != soloBefore, "S while stopped solos the track (like before)");
                    press('s', 0, 's');
                }
                {  // Drag regions out (files) and MIDI files back in
                    const auto mid = av.regionToFile(kid, keys()->midiClips[0].id);
                    const size_t notes = keys()->midiClips[0].notes.size();
                    expect(mid.existsAsFile() && mid.getFileExtension() == ".mid", "a MIDI region drags out as a .mid file");
                    const size_t tracksBefore = s.project().tracks.size();
                    expect(av.importMidiFile(mid, {}, 8 * s.project().barTicks()), "dropping a .mid file imports it");
                    bool same = false;
                    if (s.project().tracks.size() == tracksBefore + 1)
                        for (const auto& t : s.project().tracks)
                            if (!t.midiClips.empty() && t.midiClips[0].startTick == 8 * s.project().barTicks()) same = t.midiClips[0].notes.size() == notes;
                    expect(same, "on a new instrument track, with the same notes, where it was dropped");
                    std::string audioTrack, audioClip;
                    for (const auto& t : s.project().tracks)
                        if (!t.audioClips.empty()) audioTrack = t.id, audioClip = t.audioClips[0].id;
                    if (!audioTrack.empty()) {
                        const auto wav = av.regionToFile(audioTrack, audioClip);
                        expect(wav.existsAsFile() && wav.getSize() > 1000, "an audio region drags out as a WAV file");
                    }
                    s.undo();
                }
                {  // Bounce in Place
                    const size_t tracksBefore = s.project().tracks.size();
                    s.edit([&](ynot::Project& p) { p.findTrack(kid)->mutedClips.clear(); });  // muted by Ctrl+M above
                    av.clearSelection();
                    av.setSelectedTracks({kid});
                    av.focusTrack(kid);
#if JUCE_MAC
                    press('B', cmd | juce::ModifierKeys::ctrlModifier);
#else
                    press('B', juce::ModifierKeys::ctrlModifier | alt);
#endif
                    bool bounced = s.project().tracks.size() == tracksBefore + 1;
                    for (const auto& t : s.project().tracks)
                        if (t.name == "Keys Bounce") bounced = bounced && t.audioClips.size() == 1;
                    expect(bounced && ynot::isRegionMuted(*keys(), keys()->midiClips[0].id),
                           "Bounce in Place renders Keys to a new audio track and mutes its regions");
                    s.undo();
                    expect(s.project().tracks.size() == tracksBefore, "Cmd+Z undoes the bounce");
                }
                press('a', 0, 'a');
                expect(av.automationVisible(), "A shows automation");
                press('a', 0, 'a');
                expect(!av.automationVisible(), "A again hides it");
                {   // Page arrows: an 8-bar drum pattern shows a page of bars; > goes to the next page.
                    std::string did;
                    s.edit([&](ynot::Project& p) { did = ynot::addDrumTrack(p, 0, 8); });
                    const auto* dt = s.project().findTrack(did);
                    mc->openPatternForTesting(did, dt->midiClips[0].id);
                    mc->resized();
                    auto& sv = mc->stepsView();
                    const int page = sv.pageStepsForTesting();
                    sv.nextPageForTesting();
                    expect(page > 0 && page < 128 && sv.firstStepForTesting() == page,
                           "Step sequencer: long patterns page by bars, the arrow shows the next bars");
                    s.undo();
                    // Piano Roll: the right arrow moves to later bars.
                    av.focusTrack(kid);
                    s.seekToTick(0);
                    av.clearSelection();
                    press(juce::KeyPress::rightKey);
                    press('p', 0, 'p');
                    auto& pr = mc->pianoRoll();
                    const double t0 = pr.scrollTickForTesting();
                    pr.pageForTesting(1);
                    expect(pr.scrollTickForTesting() > t0, "Piano Roll: the right arrow shows later bars");
                    press('p', 0, 'p');
                }
                {   // Double-click an audio region: its wave docks at the bottom with stretch/height/page arrows.
                    for (const auto& t : s.project().tracks)
                        if (!t.audioClips.empty()) {
                            auto* ed = mc->openAudioEditorForTesting(t.id, t.audioClips[0].id);
                            expect(ed && ed->getY() > mc->getHeight() / 3, "Audio editor opens docked at the bottom");
                            const auto why = ed ? ProjectEditors::audioEditorArrowTest(ed) : std::string("not open");
                            if (!why.empty()) std::printf("    audio editor: %s\n", why.c_str());
                            expect(why.empty(), "Audio editor: arrows stretch, enlarge and page the wave");
                            break;
                        }
                }
                {   // N: the selected MIDI region as a score; N again closes it.
                    av.focusTrack(kid);
                    s.seekToTick(0);
                    av.clearSelection();
                    press(juce::KeyPress::rightKey);
                    press('n', 0, 'n');
                    const bool shown = mc->pianoRoll().isVisible() && mc->pianoRoll().scoreMode();
                    press('n', 0, 'n');
                    expect(shown && !mc->pianoRoll().isVisible(), "N shows the selected region as a score; N again closes it");
                }
                {   // Markers: Option+' adds one at the playhead; Option+, / Option+. jump between them.
                    const size_t before = s.project().markers.size();
                    s.seekToTick(ynot::kTicksPerQuarter * 4);
                    press('\'', alt);
                    s.seekToTick(ynot::kTicksPerQuarter * 12);
                    press('\'', alt);
                    s.seekToTick(0);
                    press('.', alt);
                    const bool next = s.positionTick() == ynot::kTicksPerQuarter * 4;
                    press('.', alt);
                    press(',', alt);
                    expect(s.project().markers.size() == before + 2 && next && s.positionTick() == ynot::kTicksPerQuarter * 4 &&
                               av.markerTrackVisible(),
                           "Option+' adds markers; Option+. / Option+, go to the next / previous marker");
                    s.undo();
                    s.undo();
                }
                {   // Zoom sliders: Width zooms time, Height sizes every track.
                    const double ppb = av.pixelsPerBeat();
                    auto& zh = av.zoomSliderForTesting(false);
                    zh.setValue(zh.getValue() + 0.7, juce::sendNotificationSync);  // about 2x
                    const int h0 = av.trackHeight(kid);
                    av.zoomSliderForTesting(true).setValue(h0 + 60, juce::sendNotificationSync);
                    expect(av.pixelsPerBeat() > ppb * 1.8 && av.trackHeight(kid) == h0 + 60,
                           "Width and Height sliders zoom time and track height");
                    zh.setValue(std::log(ppb), juce::sendNotificationSync);
                    av.zoomSliderForTesting(true).setValue(h0, juce::sendNotificationSync);
                }
            }
            std::cout << (failures ? "KEYS TEST FAILED" : "keys test passed") << std::endl;
            setApplicationReturnValue(failures ? 1 : 0);
            quit();
            return;
        }
        if (args.contains("--show-automation") && session_->hasProject())  // UI checks: a volume ride on track 1
            if (auto* mc = dynamic_cast<MainComponent*>(window_->getContentComponent())) {
                const auto tid = session_->project().orderedTracks().front()->id;
                session_->edit([&](ynot::Project& p) {
                    ynot::addAutomationPoint(p, tid, "track.gainDb", 0, -12);
                    ynot::addAutomationPoint(p, tid, "track.gainDb", 960 * 2, 0);
                    ynot::addAutomationPoint(p, tid, "track.gainDb", 960 * 6, -3);
                    if (auto* t = p.findTrack(tid); t && !t->audioClips.empty()) {
                        t->audioClips[0].fadeInMs = 300;
                        t->audioClips[0].fadeOutMs = 600;
                    }
                    for (auto& t : p.tracks)
                        if (t.name == "Strings" && !t.midiClips.empty()) t.mutedClips.push_back(t.midiClips[0].id);
                });
                mc->arrange().setAutomationVisible(true);
            }
        if (args.contains("--video-test") && session_->hasProject()) {  // makes a short music video and reads it back
            const juce::File out(args[args.indexOf("--video-test") + 1].unquoted());
            int failures = 0;
            auto expect = [&](bool ok, const juce::String& what) {
                std::cout << (ok ? "  ok   " : "  FAIL ") << what << std::endl;
                failures += ok ? 0 : 1;
            };
            // A test photo (drawn here) in the song's video folder.
            juce::Image photo(juce::Image::RGB, 1600, 1200, true);
            {
                juce::Graphics g(photo);
                g.setGradientFill(juce::ColourGradient(juce::Colours::orange, 0, 0, juce::Colours::darkblue, 1600, 1200, false));
                g.fillAll();
                g.setColour(juce::Colours::white);
                g.fillEllipse(600, 350, 400, 400);
            }
            const auto tmpPng = out.getSiblingFile("ynot-test-photo.png");
            {
                tmpPng.deleteFile();
                juce::FileOutputStream os(tmpPng);
                juce::PNGImageFormat().writeImageToStream(photo, os);
            }
            const auto stored = addVideoPhoto(*session_, tmpPng);
            expect(!stored.empty(), "photos are copied into the song's video folder");
            ynot::VideoEdit base = loadVideoEdit(*session_);
            base.width = 540;
            base.height = 960;
            base.fps = 30;
            base.duration = 4;
            base.artist = "Ynot";
            auto job = prepareVideoSection(*session_, 0, base.duration);
            const auto section = renderVideoSection(job, session_->project(), 0, base.duration, base.fps);
            expect(section.audio.frames() == static_cast<int64_t>(4 * 48000) && section.analysis.frames.size() == 120,
                   "the song section renders and is analysed (one frame of features per video frame)");
            int ok = 0;
            for (const auto& look : ynot::videoLooks()) {
                auto e = ynot::autoEdit({stored}, section.analysis, section.barSeconds, look, base);
                VideoRenderer r(e, section.analysis, videoMediaDir(*session_), section.barSeconds, 270, 480);
                const auto img = r.render(15);
                ok += img.isValid() && img.getPixelAt(135, 240).getBrightness() > 0.02f;
            }
            expect(ok == static_cast<int>(ynot::videoLooks().size()), "every look renders a visible frame");
            {  // Visualizer Studio: every template renders a lit frame, and exports.
                int lit = 0;
                for (const auto& t : ynot::visualTemplates()) {
                    ynot::VideoEdit ve = base;
                    ve.clips.clear();
                    ve.lookId = t.lookId;
                    ve.visualSync = static_cast<int>(t.sync);
                    ve.visualColours = t.colours;
                    ve.visualizerOverlay = false;
                    ynot::VideoClip sc;
                    sc.id = "scene";
                    sc.kind = ynot::VideoClipKind::Visualizer;
                    sc.style = 3 + static_cast<int>(t.scene);
                    sc.duration = base.duration;
                    ve.clips.push_back(sc);
                    VideoRenderer r(ve, section.analysis, videoMediaDir(*session_), section.barSeconds, 270, 480);
                    const auto img = r.render(40);
                    float best = 0;
                    for (int y = 0; y < 480; y += 12)
                        for (int x = 0; x < 270; x += 12) best = std::max(best, img.getPixelAt(x, y).getBrightness());
                    lit += best > 0.3f;
                    if (best <= 0.3f) std::cout << "    dark template: " << t.id << std::endl;
                }
                expect(lit == static_cast<int>(ynot::visualTemplates().size()), "every Visualizer Studio template renders a lit frame");
                VisualizerStudio studio(*session_, Theme::load(true));
                studio.selectTemplate("tunnel");
                studio.setSectionForTesting(std::make_shared<VideoSection>(section));
                auto ve = studio.makeEdit();
                ve.width = 540, ve.height = 960;
                const auto visOut = out.getSiblingFile("visualizer" + out.getFileExtension());
                const auto verr = exportMusicVideo(ve, section, videoMediaDir(*session_), visOut, {}, VideoCodec::H264);
                const auto vprobe = probeVideoFile(visOut);
                expect(verr.isEmpty() && vprobe.ok && std::abs(vprobe.seconds - 4.0) < 0.2 && vprobe.hasAudio,
                       "a Visualizer Studio video exports with the song (" + juce::String(vprobe.seconds, 2) + " s)" +
                           (verr.isEmpty() ? juce::String() : ": " + verr));
            }
            auto e = ynot::autoEdit({stored}, section.analysis, section.barSeconds, *ynot::findVideoLook("cinematic"), base);
            ynot::VideoClip vis;
            vis.kind = ynot::VideoClipKind::Visualizer;
            vis.style = 2;
            vis.duration = 2;
            ynot::appendClip(e, vis);
            e.clips.front().color.shadowsWheel = {200, 0.6f, 0};
            saveVideoEdit(*session_, e);
            expect(loadVideoEdit(*session_).clips.size() == e.clips.size(), "the edit is saved with the song");
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            VideoCodec codec = VideoCodec::H264;
            if (args.contains("--video-codec")) {
                const auto c = args[args.indexOf("--video-codec") + 1];
                codec = c == "hevc" ? VideoCodec::HEVC : c == "prores" ? VideoCodec::ProRes422 : VideoCodec::H264;
            }
            const auto err = exportMusicVideo(e, section, videoMediaDir(*session_), out, {}, codec);
            const auto secs = (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;
            expect(err.isEmpty(), "export finishes" + (err.isEmpty() ? juce::String() : ": " + err));
            const auto probe = probeVideoFile(out);
            expect(probe.ok && probe.width == 540 && probe.height == 960, "the video file opens: " + juce::String(probe.width) + "x" + juce::String(probe.height));
            expect(std::abs(probe.seconds - 4.0) < 0.2, "it is 4 seconds long (" + juce::String(probe.seconds, 2) + " s)");
            expect(probe.hasAudio, "it has the song's sound");
#if JUCE_MAC || JUCE_WINDOWS
            {  // Import: read the exported file back as footage, and lip-sync it to the song.
                juce::String merr;
                auto movie = openMovie(out, merr);
                expect(movie != nullptr, "the exported video imports as footage" + (merr.isEmpty() ? juce::String() : ": " + merr));
                if (movie) {
                    juce::Image f1;
                    expect(movie->frameAt(1.0, f1) && f1.getWidth() == 540 && f1.getHeight() == 960, "frames decode at full size");
                    juce::Image f0;
                    expect(movie->frameAt(0.2, f0) && f0.isValid(), "seeking back works");
                    const auto snd = movie->readAudio(60);
                    expect(snd.frames() > 3 * 48000, "its sound reads back");
                    const auto r = ynot::findAudioSync(snd, section.audio, 10);
                    expect(std::abs(r.songTime) < 0.03, "lip sync finds where it lines up (" + juce::String(r.songTime, 3) + " s)");
                    // Footage in an edit renders.
                    const auto stored = addVideoPhoto(*session_, out);
                    ynot::VideoEdit fe = base;
                    ynot::VideoClip m;
                    m.kind = ynot::VideoClipKind::Movie;
                    m.media = stored;
                    m.duration = 3;
                    m.synced = true;
                    m.syncSongTime = 0;
                    ynot::appendClip(fe, m);
                    VideoRenderer vr(fe, section.analysis, videoMediaDir(*session_), section.barSeconds, 270, 480);
                    expect(vr.render(30).getPixelAt(135, 240).getBrightness() > 0.02f, "an edit with imported footage renders");
                }
            }
#endif
            std::cout << "  (" << videoCodecName(codec) << " -> " << videoFormatName() << ", " << out.getSize() / 1024 << " KB, rendered in " << secs << " s)" << std::endl;
            if (args.contains("--video-frames")) {  // a few frames as PNGs for a look
                const juce::File dir(args[args.indexOf("--video-frames") + 1].unquoted());
                dir.createDirectory();
                e.width = 1080;
                e.height = 1920;
                for (const auto* id : {"cinematic", "trap", "rnb", "lofi", "edm", "mono"}) {
                    e.lookId = id;
                    VideoRenderer r(e, section.analysis, videoMediaDir(*session_), section.barSeconds, 540, 960);
                    juce::FileOutputStream os(dir.getChildFile(juce::String(id) + ".png"));
                    os.setPosition(0);
                    os.truncate();
                    juce::PNGImageFormat().writeImageToStream(r.render(20), os);
                }
            }
            std::cout << (failures ? "VIDEO TEST FAILED" : "video test passed") << std::endl;
            setApplicationReturnValue(failures ? 1 : 0);
            quit();
            return;
        }
        if (args.contains("--ai-type-test") && session_->hasProject()) {  // real typing into AI Studio's prompt box
            const juce::File coords(args[args.indexOf("--ai-type-test") + 1].unquoted());
            AiStudio::open(*session_, Theme::load(true));
            struct FocusLog : juce::FocusChangeListener {
                void globalFocusChanged(juce::Component* f) override {
                    std::cout << "    focus -> " << (f ? typeid(*f).name() : "none") << " @" << juce::Time::getMillisecondCounter() % 100000 << std::endl;
                }
            };
            static FocusLog focusLog;
            juce::Desktop::getInstance().addFocusChangeListener(&focusLog);
            static int waited = 0;
            static std::function<void()> poll;
            poll = [this, coords] {
                auto* p = AiStudio::panelForTesting();
                if (p && !coords.existsAsFile()) {
                    const auto c = p->promptScreenCentreForTesting();
                    coords.replaceWithText(juce::String(c.x) + " " + juce::String(c.y));
                }
                const auto text = p ? p->promptTextForTesting() : juce::String();
                if (waited % 20 == 5) {
                    auto* f = juce::Component::getCurrentlyFocusedComponent();
                    std::cout << "    focus: " << (f ? typeid(*f).name() : "none") << " top="
                              << (f && f->getTopLevelComponent() ? f->getTopLevelComponent()->getName() : juce::String("-")) << std::endl;
                }
                if (text.contains("hello world") || ++waited > 300) {
                    const bool ok = text.contains("hello world");
                    std::cout << (ok ? "  ok   " : "  FAIL ") << "typing goes into the AI Studio prompt box (got \"" << text << "\")" << std::endl;
                    std::cout << (ok ? "type test passed" : "TYPE TEST FAILED") << std::endl;
                    setApplicationReturnValue(ok ? 0 : 1);
                    quit();
                    return;
                }
                juce::Timer::callAfterDelay(100, poll);
            };
            juce::Timer::callAfterDelay(800, poll);
            return;
        }
        if (args.contains("--loop-drag-test") && session_->hasProject()) {  // a real mouse drags a region's loop handle
            auto* mc = dynamic_cast<MainComponent*>(window_->getContentComponent());
            const juce::File coords(args[args.indexOf("--loop-drag-test") + 1].unquoted());
            const juce::File png(args[args.indexOf("--loop-drag-test") + 2].unquoted());
            std::string tid, cid;
            for (const auto& t : session_->project().tracks)
                if (t.name == "Keys" && !t.midiClips.empty()) {
                    tid = t.id;
                    cid = t.midiClips[0].id;
                }
            auto& av = mc->arrange();
            av.focusTrack(tid);
            session_->seekToTick(0);
            av.clearSelection();
            mc->keyPressed(juce::KeyPress(juce::KeyPress::rightKey));  // select the Keys region
            static int waited = 0;
            static std::function<void()> poll;
            poll = [this, mc, coords, png, tid, cid] {
                auto& a = mc->arrange();
                if (!coords.existsAsFile()) {
                    const auto pos = a.loopHandleScreenPos(tid, cid);
                    const auto span = ynot::findClip(session_->project(), tid, cid);
                    if (pos && span) {
                        const int barPx = static_cast<int>(a.tickToXForTesting(span->startTick + span->lengthTick + session_->project().barTicks() * 3) -
                                                           a.tickToXForTesting(span->startTick + span->lengthTick));
                        const int right = mc->getScreenBounds().getRight() - 30;  // stay inside the window
                        coords.replaceWithText(juce::String(pos->x) + " " + juce::String(pos->y) + " " + juce::String(std::min(pos->x + barPx, right)));
                    }
                }
                int64_t loop = 0, len = 0;
                for (const auto& t : session_->project().tracks)
                    for (const auto& c : t.midiClips)
                        if (c.id == cid) {
                            loop = c.loopTick;
                            len = c.lengthTick;
                        }
                if (loop > 0 || ++waited > 600) {
                    juce::Timer::callAfterDelay(400, [this, loop, len, png] {
                        if (png != juce::File()) {
                            auto img = window_->getContentComponent()->createComponentSnapshot(window_->getContentComponent()->getLocalBounds());
                            png.deleteFile();
                            juce::FileOutputStream os(png);
                            juce::PNGImageFormat().writeImageToStream(img, os);
                        }
                        const bool ok = loop >= len + session_->project().barTicks() / 4;
                        std::cout << (ok ? "  ok   " : "  FAIL ") << "dragging the loop handle repeats the region (loop "
                                  << loop << " ticks, region " << len << ")" << std::endl;
                        std::cout << (ok ? "loop drag test passed" : "LOOP DRAG TEST FAILED") << std::endl;
                        setApplicationReturnValue(ok ? 0 : 1);
                        quit();
                    });
                    return;
                }
                juce::Timer::callAfterDelay(100, poll);
            };
            juce::Timer::callAfterDelay(500, poll);
            return;
        }
        if (args.contains("--ai-studio-test") && session_->hasProject()) {  // AI Studio against a stand-in engine
            static juce::File shot;
            shot = juce::File(args[args.indexOf("--ai-studio-test") + 1].unquoted());
            runAiStudioTest(*session_, *window_, shot, [this](int failures) {
                setApplicationReturnValue(failures ? 1 : 0);
                quit();
            });
            return;
        }
        if (args.contains("--tutorial-test")) {  // every tutorial button works, even with no song open
            auto* mc = dynamic_cast<MainComponent*>(window_->getContentComponent());
            int failures = 0;
            auto expect = [&](bool ok, const juce::String& what) {
                std::cout << (ok ? "  ok   " : "  FAIL ") << what << std::endl;
                failures += ok ? 0 : 1;
            };
            expect(!session_->hasProject(), "starts with no song open (first launch)");
            auto steps = mc->tutorialSteps();
            int drumStep = -1;
            for (size_t i = 0; i < steps.size(); ++i)
                if (steps[i].actionLabel.containsIgnoreCase("drum")) drumStep = static_cast<int>(i);
            expect(drumStep >= 0, "the tutorial has the drum step");
            if (drumStep >= 0) steps[static_cast<size_t>(drumStep)].action();  // pressed without step 1
            bool drums = false;
            if (session_->hasProject())
                for (const auto& t : session_->project().tracks)
                    drums |= t.instrument && t.instrument->uid == ynot::kBuiltinDrums && !t.midiClips.empty();
            expect(session_->hasProject(), "pressing it makes a song first");
            expect(drums, "and adds a drum track with a pattern");
            for (size_t i = 1; i < steps.size(); ++i)
                if (steps[i].action && static_cast<int>(i) != drumStep && !steps[i].actionLabel.containsIgnoreCase("export") &&
                    !steps[i].actionLabel.containsIgnoreCase("audio settings") && !steps[i].actionLabel.containsIgnoreCase("collab") &&
                    !steps[i].actionLabel.containsIgnoreCase("mix") && !steps[i].actionLabel.containsIgnoreCase("record"))
                    steps[i].action();
            expect(session_->hasProject(), "the other steps' buttons run without trouble");
            std::cout << (failures ? "TUTORIAL TEST FAILED" : "tutorial test passed") << std::endl;
            setApplicationReturnValue(failures ? 1 : 0);
            quit();
            return;
        }
        if (args.contains("--show-mixer"))
            if (auto* mc = dynamic_cast<MainComponent*>(window_->getContentComponent())) mc->showPanel("mixer");
        if (args.contains("--show-chords") && session_->hasProject()) {  // UI checks: detected chords on the ruler
            ynot::PackageMediaProvider media(session_->packageDir().getFullPathName().toStdString());
            session_->setShownChords(ynot::detectChords(session_->project(), media));
        }
        if (args.contains("--show-sampler")) {  // UI checks: --show-sampler [sample file to load]
            const juce::File f(args[args.indexOf("--show-sampler") + 1].unquoted());
            std::string id;
            if (f.existsAsFile()) session_->newSamplerFromFileNow(f, id);
        }
        if (args.contains("--show-sampler"))
            if (auto* mc = dynamic_cast<MainComponent*>(window_->getContentComponent())) mc->showPanel("sampler");
        if (args.contains("--screenshot")) {
            int i = args.indexOf("--screenshot");
            juce::File png(args[i + 1].unquoted());
            int w = args[i + 2].getIntValue(), h = args[i + 3].getIntValue();
            juce::Component* content = window_->getContentComponent();
            static Theme panelTheme = Theme::load(true);
            if (args.contains("--panel") && session_->hasProject()) {  // UI checks: clearance | inspire | packs
                const auto which = args[args.indexOf("--panel") + 1];
                if (which == "clearance") aiPanel_ = std::make_unique<ClearancePanel>(*session_, panelTheme);
                if (which == "video") {  // the music video editor with a section ready
                    auto ed = std::make_unique<VideoEditor>(*session_, panelTheme);
                    const double dur = std::min(20.0, ed->edit().duration);
                    auto job = prepareVideoSection(*session_, ed->edit().songStart, dur);
                    auto sec = std::make_shared<VideoSection>(
                        renderVideoSection(job, session_->project(), ed->edit().songStart, dur, ed->edit().fps));
                    ed->setSectionForTesting(sec);
                    for (const auto& c : ed->edit().clips)
                        if (c.lane == 0 && c.kind == ynot::VideoClipKind::Photo) {
                            ed->selectClipForTesting(c.id);
                            break;
                        }
                    if (args.contains("--captions")) {
                        ed->editForTesting([](ynot::VideoEdit& e) {
                            e.captions = ynot::captionsFromLyrics("City lights are calling me\nOut on the midnight drive\n"
                                                                  "We don't stop till the morning\nFeel the bass come alive");
                            ynot::applyLineTaps(e.captions, {0.4, 2.4, 4.4, 6.4});
                            e.captionStyle.font = "DejaVu Sans";
                        });
                        ed->showCaptionsTabForTesting();
                        ed->setPlayheadForTesting(3.1);
                    }
                    ed->setSize(1500, 940);
                    aiPanel_ = std::move(ed);
                }
                if (which == "eventlist" || which == "audioeditor") {
                    for (const auto& t : session_->project().tracks) {
                        if (which == "eventlist" && !t.midiClips.empty()) {
                            aiPanel_.reset(ProjectEditors::makeEventList(*session_, panelTheme, t.id, t.midiClips[0].id));
                            break;
                        }
                        if (which == "audioeditor" && !t.audioClips.empty()) {
                            aiPanel_.reset(ProjectEditors::makeAudioEditor(*session_, panelTheme, t.id, t.audioClips[0].id));
                            break;
                        }
                    }
                }
                if (which.startsWith("plugin:")) {  // a built-in plugin's window, e.g. plugin:ynot.fx.compressor
                    const std::string uid = which.fromFirstOccurrenceOf(":", false, false).toStdString();
                    std::string pid;
                    session_->edit([&](ynot::Project& p) {
                        for (const auto* t : p.orderedTracks())
                            if (t->kind == ynot::TrackKind::Audio || t->kind == ynot::TrackKind::Instrument) {
                                auto fx = ynot::makeBuiltin(uid, uid);
                                pid = fx.id;
                                ynot::addInsert(p, t->id, fx);
                                break;
                            }
                    });
                    auto panel = std::make_unique<BuiltinPluginPanel>(*session_, panelTheme, pid);
                    panel->setExpanded(args.contains("--expanded"));
                    aiPanel_ = std::move(panel);
                }
                if (which == "studio" || which.startsWith("scene:")) {  // Visualizer Studio / one scene, at a moment of the song
                    auto job = prepareVideoSection(*session_, 0, 12);
                    auto sec = std::make_shared<VideoSection>(renderVideoSection(job, session_->project(), 0, 12, 30));
                    if (which == "studio") {
                        auto st = std::make_unique<VisualizerStudio>(*session_, panelTheme);
                        if (args.contains("--template")) st->selectTemplate(args[args.indexOf("--template") + 1].toStdString());
                        st->setSectionForTesting(sec);
                        st->setPreviewFrameForTesting(95);
                        aiPanel_ = std::move(st);
                    } else {
                        struct SceneShot : juce::Component {
                            std::shared_ptr<VideoSection> s;
                            ynot::VisualScene scene{};
                            ynot::VisualSync sync{};
                            std::array<uint32_t, 3> cols{};
                            void paint(juce::Graphics& g) override {
                                const auto d = ynot::driveForSection(s->analysis, sync);
                                const int f = std::min<int>(95, static_cast<int>(d.size()) - 1);
                                drawScene(g, getLocalBounds().toFloat(), scene, s->analysis.frames[static_cast<size_t>(f)], d[static_cast<size_t>(f)],
                                          sceneColours(cols));
                            }
                        };
                        auto shot = std::make_unique<SceneShot>();
                        const auto* t = ynot::findVisualTemplate(which.fromFirstOccurrenceOf(":", false, false).toStdString());
                        if (!t) t = &ynot::visualTemplates().front();
                        shot->s = sec;
                        shot->scene = t->scene;
                        shot->sync = t->sync;
                        shot->cols = t->colours;
                        shot->setSize(960, 540);
                        aiPanel_ = std::move(shot);
                    }
                }
                if (which == "mastersuite") {  // the Master Suite with the demo playing through it (Hip-Hop preset)
                    const auto pid = MasterSuitePanel::ensureOnMaster(*session_);
                    session_->seekToTick(0);
                    session_->play();
                    std::vector<float> silence(512), oL(512), oR(512);
                    const float* ins[2] = {silence.data(), silence.data()};
                    float* outs[2] = {oL.data(), oR.data()};
                    auto panel = std::make_unique<MasterSuitePanel>(*session_, panelTheme, pid);
                    panel->applyPreset(1);
                    for (int b = 0; b < 120; ++b) session_->processForTesting(ins, 2, outs, 2, 512);
                    panel->setSize(1200, 780);
                    panel->selectModule(args.contains("--expanded") ? 0 : 4);
                    panel->feedForTesting();
                    for (int b = 0; b < 4; ++b) session_->processForTesting(ins, 2, outs, 2, 512);
                    panel->feedForTesting();
                    aiPanel_ = std::move(panel);
                }
                if (which == "controller") {  // the Controller view with a chord, a pad and two knobs moving
                    for (auto m : {juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(100)),
                                   juce::MidiMessage::noteOn(1, 64, static_cast<juce::uint8>(90)),
                                   juce::MidiMessage::noteOn(1, 67, static_cast<juce::uint8>(80)),
                                   juce::MidiMessage::noteOn(10, 36, static_cast<juce::uint8>(120)),
                                   juce::MidiMessage::controllerEvent(1, 20, 90), juce::MidiMessage::controllerEvent(1, 21, 40),
                                   juce::MidiMessage::pitchWheel(1, 12000), juce::MidiMessage::controllerEvent(1, 1, 64)})
                        session_->noteIncomingForDisplay(m);
                    struct Both : juce::Component {
                        PlayControls pc;
                        ControllerView cv;
                        Both(Session& s, const Theme& t) : pc(s, t), cv(s, t) {
                            addAndMakeVisible(pc);
                            addAndMakeVisible(cv);
                            pc.setControllerView(true);
                            setSize(1000, 240);
                        }
                        void resized() override {
                            auto r = getLocalBounds();
                            pc.setBounds(r.removeFromLeft(190));
                            r.removeFromLeft(6);
                            cv.setBounds(r);
                        }
                    };
                    aiPanel_ = std::make_unique<Both>(*session_, panelTheme);
                }
                if (which == "loops") {  // the Loop Browser with factory loops and some of "yours"
                    auto lb = std::make_unique<LoopBrowser>(*session_, panelTheme);
                    auto loops = std::vector<ynot::LoopInfo>{};
                    for (const char* n : {"Dusty Keys 92bpm Am.wav", "Trap Hats 140 F#m.wav", "Funk Guitar Strum 105bpm E.wav",
                                          "Lofi Vox Chop Ebmaj 85 bpm.wav", "Sub Bass 808 140bpm Fm.wav"}) {
                        auto l = ynot::parseLoopName(n);
                        l.path = std::string("/demo/") + n;
                        l.seconds = l.bpm > 0 ? 4 * 240.0 / l.bpm : 4;
                        ynot::completeLoopInfo(l);
                        loops.push_back(l);
                    }
                    for (const auto& s : ynot::packSounds())
                        if (s.kind == "loop") {
                            ynot::LoopInfo l = ynot::parseLoopName(s.name);
                            l.id = s.id, l.name = s.name, l.factory = true, l.bpm = s.bpm, l.key = s.key, l.bars = s.bars;
                            if (s.key.empty()) l.category = "Drums";
                            loops.push_back(l);
                        }
                    lb->setLoopsForTesting(loops);
                    aiPanel_ = std::move(lb);
                }
                if (which == "preamp") {  // Input Pre on input 1 with the Vocal preset
                    session_->setPreamp(0, ynot::preampPresets()[1].settings);
                    aiPanel_ = std::make_unique<PreampPanel>(*session_, panelTheme, 0);
                }
                if (which == "plugins") {  // the Plugin Manager with some known plugins
                    for (auto [name, dev, fmt, inst] : {std::tuple<const char*, const char*, const char*, bool>{"Pro-Q 3", "FabFilter", "VST3", false},
                                                        {"Serum", "Xfer Records", "VST3", true},
                                                        {"Valhalla VintageVerb", "Valhalla DSP", "AudioUnit", false},
                                                        {"Kontakt 7", "Native Instruments", "VST3", true},
                                                        {"Decapitator", "Soundtoys", "AudioUnit", false}}) {
                        juce::PluginDescription d;
                        d.name = name;
                        d.manufacturerName = dev;
                        d.pluginFormatName = fmt;
                        d.isInstrument = inst;
                        d.category = inst ? "Instrument" : "Fx";
                        d.fileOrIdentifier = juce::String("/demo/") + name;
                        host_->addKnownPlugin(d);
                    }
                    aiPanel_ = std::make_unique<PluginManager>(*host_, panelTheme, [](std::function<void()> d) { d(); }, [] {});
                }
                if (which == "mood") {  // the full-screen mood view at a beat (screenshots)
                    struct MoodShot : juce::Component {
                        ynot::MoodFrame f;
                        void paint(juce::Graphics& g) override {
                            g.fillAll(juce::Colours::black);
                            paintMood(g, getLocalBounds().toFloat(), f, 1.f);
                        }
                    };
                    auto shot = std::make_unique<MoodShot>();
                    const auto style = args.contains("--club") ? ynot::MoodStyle::Club : ynot::MoodStyle::Sunset;
                    shot->f = ynot::moodFrame(style, ynot::MoodMotion::Beat, 12.0, 8.05, 4, 0.6, true);
                    shot->setSize(1280, 720);
                    aiPanel_ = std::move(shot);
                }
                if (which == "newsong" || which == "newtracks")
                    aiPanel_ = std::make_unique<NewSongPanel>(panelTheme, which == "newsong", [](const NewSongChoice&) {});
                if (which == "projectaudio") aiPanel_.reset(ProjectEditors::makeProjectAudio(*session_, panelTheme));
                if (which == "suno") aiPanel_ = std::make_unique<SunoFolderPanel>(*session_, panelTheme);
                if (which == "packs") aiPanel_ = std::make_unique<SoundPacksPanel>(*session_, panelTheme);
                if (which == "guide") aiPanel_.reset(HelpPanel::makeGuideForTesting(panelTheme));
                if (which == "tutorial") {
                    auto t = std::make_unique<TutorialPanel>(panelTheme, std::vector<TutorialPanel::Step>{
                        {"Welcome", "x", {}, {}},
                        {"3. Make a beat",
                         "The step sequencer: each row is a drum sound, each column a 16th note. Click squares to turn "
                         "hits on, drag to paint, Shift-click for accents. Press Space to hear it loop.",
                         "Add a drum track", [] {}},
                        {"End", "y", {}, {}}});
                    t->goTo(1);
                    aiPanel_ = std::move(t);
                }
                if (which == "collab")
                    if (auto* mc = dynamic_cast<MainComponent*>(window_->getContentComponent())) {
                        mc->collab().host("Me", 47913, false);
                        aiPanel_ = std::make_unique<CollabPanel>(*session_, mc->collab(), panelTheme);
                    }
                if (which == "mixassist") {
                    auto panel = std::make_unique<MixAssistantPanel>(*session_, panelTheme);
                    ynot::PackageMediaProvider media(session_->packageDir().getFullPathName().toStdString());
                    ynot::BuiltinPluginHost builtin;
                    panel->setPlan(ynot::suggestMix(session_->project(),
                                                    ynot::analyzeTracks(session_->project(), media, builtin, 48000),
                                                    ynot::MixStyle::Balanced));
                    ynot::Project copy = session_->project();
                    panel->setMasterResult(ynot::masterSong(copy, media, builtin, 48000, ynot::MasterTarget::Streaming));
                    aiPanel_ = std::move(panel);
                }
                if (which == "inspire") {
                    ynot::ReferenceProfile ref;
                    ref.bpm = 92;
                    ref.key.tonic = 9;
                    ref.key.minor = true;
                    ref.chords = {"Am", "F", "C", "G"};
                    aiPanel_ = std::make_unique<InspirePanel>(*session_, panelTheme, ref, "my-favourite-song");
                }
                if (aiPanel_) {
                    content = aiPanel_.get();
                    w = content->getWidth();
                    h = content->getHeight();
                }
            }
            if (args.contains("--ai-panel") && session_->hasProject()) {  // UI checks: the Key & Chords window
                ynot::PackageMediaProvider media(session_->packageDir().getFullPathName().toStdString());
                Session::SongAnalysis r{ynot::detectSongKey(session_->project(), media),
                                        ynot::detectChords(session_->project(), media), {}};
                static Theme theme = Theme::load(true);
                aiPanel_ = std::make_unique<AiResultsPanel>(*session_, theme, r);
                content = aiPanel_.get();
                w = content->getWidth();
                h = content->getHeight();
            }
            content->setSize(w, h);
            juce::Timer::callAfterDelay(300, [content, png] {
                auto img = content->createComponentSnapshot(content->getLocalBounds(), true, 2.0f);
                png.deleteFile();
                juce::FileOutputStream out(png);
                juce::PNGImageFormat().writeImageToStream(img, out);
                out.flush();
                quit();
            });
            return;
        }
        if (args.contains("--simulate-audio")) simulated_ = std::make_unique<SimulatedAudio>(*session_, args.contains("--simulate-input-tone"));
        else session_->startAudio();  // default device; the user can change it in Audio settings
    }

    void shutdown() override {
        shutdownSandboxChild();
        simulated_.reset();
        aiPanel_.reset();  // panels talk to the session: before it goes
        AiStudio::closeAll();
        AiEngine::get().stop();
        collabTest_.reset();
        window_.reset();
        session_.reset();
        host_.reset();
    }

    // Double-clicking a song (or a .ynotsong someone sent) while Ynot is open.
    void anotherInstanceStarted(const juce::String& commandLine) override {
        const juce::File f(commandLine.unquoted().trim());
        if (window_ && (f.hasFileExtension("ynotsong") || f.hasFileExtension("ynot") || f.getFileName() == "project.json"))
            if (auto* mc = dynamic_cast<MainComponent*>(window_->getContentComponent())) mc->openFile(f);
    }

    void systemRequestedQuit() override {
        if (session_ && session_->hasProject()) session_->save();
        quit();
    }

private:
    std::unique_ptr<JucePluginHost> host_;
    std::unique_ptr<Session> session_;
    std::unique_ptr<MainWindow> window_;
    std::unique_ptr<juce::Component> aiPanel_;
    std::unique_ptr<CollabTest> collabTest_;
    std::unique_ptr<SimulatedAudio> simulated_;
};

}  // namespace ynotapp

START_JUCE_APPLICATION(ynotapp::YnotApplication)
