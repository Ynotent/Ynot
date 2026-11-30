// The open project on this device: model + media + plugin host + live engine.
//
// Edits happen on the message thread. After an edit, rebuild() prepares a new
// ynot::Engine off the audio thread and swaps it in atomically; the audio
// callback never locks or allocates.
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <limits>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <thread>

#include "AudioExporter.h"
#include "AudioImporter.h"
#include "JuceAudioDevice.h"
#include "JucePluginHost.h"
#include "MidiClock.h"
#include "MidiControl.h"
#include "ynot/ynot.hpp"

namespace ynotapp {

// Keeps Ynot's built-in instruments and effects alive between engine rebuilds (as the plugin
// host does for third-party plugins), so an edit made while the song plays doesn't cut off
// sustained notes or reverb tails. A processor is reused while its settings are unchanged.
class ProcessorCache : public ynot::PluginHost {
public:
    explicit ProcessorCache(ynot::PluginHost& inner) : inner_(inner) {}
    std::unique_ptr<ynot::PluginProcessor> load(const ynot::PluginInstance& p, double sampleRate, int maxBlock) override;
    bool isAvailable(const ynot::PluginInstance& p) const override { return inner_.isAvailable(p); }
    void beginBuild() { used_.clear(); }
    void endBuild();  // forget processors the new engine doesn't use

private:
    ynot::PluginHost& inner_;
    std::map<std::string, std::shared_ptr<ynot::PluginProcessor>> cache_;
    std::set<std::string> used_;
};

class Session : private juce::MidiInputCallback {
public:
    explicit Session(JucePluginHost& host);
    ~Session();

    // Project lifecycle.
    void newDemo(const juce::File& packageDir);
    // New song: one audio and one instrument track, or what `setup` adds (a template).
    void newSong(const juce::File& packageDir, const std::function<void(ynot::Project&)>& setup = {});
    void open(const juce::File& packageDir);
    void save();
    // Copies the whole project (with its recordings) to a new folder and continues there.
    juce::String saveAs(const juce::File& packageDir);  // error message, or empty
    bool isModified() const { return modified_; }       // edits since the last save
    // Autosave: unsaved changes are written to a recovery file in the song folder every
    // minute (the song itself only changes when you save). After a crash, opening the song
    // offers to recover them.
    void autosaveNow();
    bool hasRecoverableAutosave() const;  // a recovery file newer than the saved song
    bool recoverAutosave();               // load it (as unsaved changes)
    void discardAutosave();
    // The crash-recovery copy, inside the song's package (Autosave/, like a pro DAW).
    juce::File autosaveFile() const { return dir_.getChildFile("Autosave").getChildFile("project.autosave.json"); }
    std::function<void()> onAutosaveFound;  // called after open() when there is one
    // Recently used projects on this device (most recent first).
    static juce::StringArray recentProjects();
    static void rememberRecent(const juce::File& packageDir);
    bool hasProject() const { return loaded_; }
    const ynot::Project& project() const { return project_; }
    juce::File packageDir() const { return dir_; }
    ynot::MediaProvider* mediaProvider() { return media_.get(); }  // the song's recordings
    JucePluginHost& pluginHost() { return host_; }

    // Edits (message thread). Each one rebuilds the engine.
    void edit(const std::function<void(ynot::Project&)>& fn, bool undoStep = true);
    void recordUndoStep() { if (loaded_) history_.record(project_); }  // before edit(fn, false) series
    // Step editor: the open pattern's track hears auditions (and live MIDI) even when not armed.
    void setAuditionTrack(const std::string& trackId);
    // The selected track plays from the MIDI keyboard without arming it (like a pro DAW).
    void setSelectedTrack(const std::string& trackId);
    void auditionNote(int note, int velocity);
    void freeze(const std::string& trackId);
    void reload() { rebuild(); }  // re-resolve plugins/media without an undo step
    bool undo();
    bool redo();
    bool canUndo() const { return history_.canUndo(); }
    bool canRedo() const { return history_.canRedo(); }

    // Playhead (message thread). Seeks are handed to the audio thread lock-free.
    void seekToTick(int64_t tick);
    int64_t positionTick() const;
    // Decoded audio for drawing waveforms (message thread; cached).
    const ynot::AudioBuffer* mediaAudio(const std::string& mediaId);
    void unfreeze(const std::string& trackId);

    // Audio.
    bool startAudio(const std::string& deviceId = {});
    void stopAudio();
    JuceAudioDevice& device() { return device_; }
    void play();
    void stop();
    bool isPlaying() const { return playing_.load(); }
    double positionSeconds() const;

    // Sample rate. The project remembers its rate; opening it switches this device to that
    // rate when the device supports it. Audio at other rates is resampled on playback.
    double sampleRate() const { return sampleRate_; }
    static const std::vector<double>& standardSampleRates();  // 44.1, 48, 88.2, 96, 192 kHz
    std::vector<double> availableSampleRates() const;          // what this device offers
    juce::String setSampleRate(double rate);                   // error message, or empty

    // Recording (armed audio tracks). Input channel choices are device-local and
    // never saved into the project, because another device has different inputs.
    bool startRecording(std::string& error);
    struct RecordResult {
        std::vector<std::string> newClips;
        int64_t droppedFrames = 0;
        int64_t droppedMidiEvents = 0;
        std::string error;
    };
    RecordResult stopRecording(bool keepPlaying = false);  // keepPlaying: punch out on the fly
    bool recordingOnTheFly() const { return onTheFly_; }  // started while the song was playing
    bool isRecording() const { return recording_.load(); }
    // Live waveform of a recording in progress, for drawing while it records (message thread).
    // Peaks are min/max of the track's input over kLivePeakFrames each; firstFrame is the
    // timeline frame of peak 0. With cycle recording, only the current pass is returned.
    static constexpr int kLivePeakFrames = 256;
    struct LiveWave {
        const float* lo = nullptr;
        const float* hi = nullptr;
        int count = 0;
        int64_t firstFrame = 0;
    };
    LiveWave liveWaveform(const std::string& trackId) const;
    double recordingSeconds() const;
    int64_t recordStartTick() const { return ynot::frameToTick(project_, recordStart_, sampleRate_); }
    int64_t recordEndTick() const {
        return recordEnd_ == std::numeric_limits<int64_t>::max() ? std::numeric_limits<int64_t>::max()
                                                                  : ynot::frameToTick(project_, recordEnd_, sampleRate_);
    }

    // Import an audio file (any format this device can decode) as a clip. Decoding runs on a
    // background thread; `done(error)` is called on the message thread (empty error = success).
    // trackId empty or not an audio track => a new audio track named after the file.
    void importAudioFile(const juce::File& file, const std::string& trackId, int64_t startTick,
                         std::function<void(const juce::String& error)> done);
    // Same, synchronously on the calling (message) thread. Returns an error, or empty.
    juce::String importAudioFileNow(const juce::File& file, const std::string& trackId, int64_t startTick);

    // Time stretch an audio clip. `ratio` is relative to the clip's original length (1 = reset).
    // Rendering runs on a background thread; `done(error)` runs on the message thread.
    void stretchClip(const std::string& trackId, const std::string& clipId, double ratio, ynot::StretchMode mode,
                     std::function<void(const juce::String& error)> done);
    juce::String stretchClipNow(const std::string& trackId, const std::string& clipId, double ratio,
                                ynot::StretchMode mode);
    bool isStretching() const { return stretchJobs_ > 0; }
    // Mode used for clips that haven't been stretched yet (user preference).
    void setDefaultStretchMode(ynot::StretchMode m) { defaultStretchMode_ = m; }
    ynot::StretchMode defaultStretchMode() const { return defaultStretchMode_; }

    // Export: builds the offline render (message thread); run it with runExport() on any thread.
    ExportJob prepareExport(const ExportSettings& s);

    // Quantize (device/user preference, not stored in the project).
    void setRecordQuantize(const std::string& presetId);  // "" = off
    const std::string& recordQuantizeId() const { return recordQuantizeId_; }
    void setQuantizeStrength(double s) { quantizeStrength_ = std::clamp(s, 0.0, 1.0); }
    double quantizeStrength() const { return quantizeStrength_; }
    bool quantizeClip(const std::string& trackId, const std::string& clipId, const std::string& presetId);
    // Time signature (stored in the project; undoable).
    void setTimeSignature(int numerator, int denominator);

    // Mixer: volume, pan, mute and solo change the sound immediately (no engine rebuild).
    // Call beginMixChange() once at the start of a fader/knob drag so the drag is one undo step;
    // mute/solo record their own undo step.
    void beginMixChange();
    void setTrackGain(const std::string& trackId, double gainDb);
    void setTrackPan(const std::string& trackId, double pan);
    void setTrackMute(const std::string& trackId, bool on);
    void setTrackSolo(const std::string& trackId, bool on);
    void setMasterGain(double gainDb);
    struct Meter { float left = 0, right = 0; };
    Meter takeMeter(const std::string& trackId);  // empty id = master; peak since the last call
    float outputLevel() const { return outputRms_.load(std::memory_order_relaxed); }  // RMS of the last block
    // The newest `n` mono samples of what's playing (for visuals; may be slightly torn).
    void recentOutput(std::vector<float>& dst, int n) const;

    // Loop (cycle): playback repeats the loop; recording records a take per pass (audio) or
    // merges every pass (MIDI). Stored in the project. Takes effect immediately, no rebuild.
    // How a MIDI take lands on existing notes (Merge = overdub, Replace, New region).
    void setMidiRecordMode(ynot::MidiRecordMode m) { midiRecordMode_ = m; }
    ynot::MidiRecordMode midiRecordMode() const { return midiRecordMode_; }
    void setLoopRange(int64_t startTick, int64_t endTick);
    void setLoopEnabled(bool on);
    bool loopEnabled() const { return project_.loop.enabled && project_.loop.valid(); }
    int64_t loopStart() const { return project_.loop.startTick; }
    int64_t loopEnd() const { return project_.loop.endTick; }
    bool selectTake(const std::string& trackId, const std::string& clipId, int index);

    // Punch recording: with punch on, Record pre-rolls a bar and records only between in and out.
    void setPunchEnabled(bool on) { punchEnabled_ = on; if (onChange) onChange(); }
    bool punchEnabled() const { return punchEnabled_; }
    void setPunchRange(int64_t inTick, int64_t outTick);
    int64_t punchIn() const { return punchIn_; }
    int64_t punchOut() const { return punchOut_; }
    int numInputChannels() const;
    // Inputs a track can record from: each channel alone, then stereo pairs, labelled with the
    // interface's own channel names ("In 3 (Guitar DI)").
    struct InputChoice {
        std::vector<int> channels;
        std::string label;
    };
    std::vector<InputChoice> inputChoices() const;
    void setInput(const std::string& trackId, const std::vector<int>& channels);
    std::string inputChannelName(int channel) const;
    float takeInputPeak(int channel);  // live input level since the last call (any track)

    // Input Pre: a mic preamp on each interface input, before monitoring and recording
    // (device-local, like the preamps on an interface; kept between sessions).
    static constexpr int kMaxPreampInputs = 64;
    ynot::PreampSettings preamp(int channel) const;
    void setPreamp(int channel, const ynot::PreampSettings& s);
    bool preampOn(int channel) const { return preamp(channel).on; }
    float takePreampPeak(int channel);  // level after the preamp since the last call
    bool takePreampClip(int channel);   // reached 0 dBFS since the last call

    // Outputs: the song plays through one stereo pair of the interface (device-local setting).
    int numOutputPairs() const;
    int mainOutputPair() const { return mainOutputPair_.load(); }
    void setMainOutputPair(int pair);
    std::string outputPairName(int pair) const;

    // Low Latency Mode (for playing and recording): the smallest buffer the interface offers,
    // and effects that add delay are skipped live (exports are unaffected). Device-local.
    juce::String enforceLowLatencyBuffer();  // Low Latency on: make sure the buffer is the smallest
    juce::String setLowLatency(bool on);  // error, or empty
    bool lowLatency() const { return lowLatency_; }
    int lowLatencyBypassed() const;  // effects skipped right now

    // Buffer size (latency vs. CPU safety). Device-local, remembered with the device.
    int bufferSize() const { return blockSize_; }
    std::vector<int> availableBufferSizes() const;
    juce::String setBufferSize(int frames);  // error message, or empty
    std::vector<int> inputFor(const std::string& trackId) const;
    void cycleInput(const std::string& trackId);
    std::string inputLabel(const std::string& trackId) const;

    // Hear armed tracks' inputs through their effects and fader (device-local setting).
    void setMonitoring(bool on);
    bool monitoring() const { return monitoring_.load(); }
    double monitoringLatencyMs() const;  // input + output + buffer, as the driver reports it
    // Bars of click before recording starts (0 = off).
    void setCountInBars(int bars) { countInBars_ = std::clamp(bars, 0, 4); }
    int countInBars() const { return countInBars_; }

    // MIDI: hardware inputs and the on-screen keyboard play armed instrument tracks.
    juce::MidiKeyboardState& keyboardState() { return keyboardState_; }
    int numMidiInputs() const;

    void setMetronome(bool on);
    bool metronome() const { return metronomeOn_.load(); }

    // Device-free operation for smoke tests and CI: declare simulated inputs,
    // then run audio callbacks directly.
    void simulateInputsForTesting(int numInputs) { simulatedInputs_ = numInputs; }
    void simulateOutputsForTesting(int numOutputs) { simulatedOutputs_ = numOutputs; }
    void processForTesting(const float* const* ins, int numIns, float* const* outs, int numOuts, int frames);

    // Compatibility for a target platform, using what's installed *here* for this device.
    ynot::CompatReport compatibilityFor(ynot::Platform target) const;
    std::vector<ynot::EngineIssue> engineIssues() const { return issues_; }
    std::vector<std::string> tracksToPrepareForMobile() const;

    // ---- On-device AI (runs on a background thread; `done` is called on the message thread).
    // Accounts/subscriptions aren't built yet (M8), so every tier-gated feature is unlocked;
    // aiAvailability still decides whether the feature runs on this kind of device.
    static ynot::AiAvailability aiAvailable(ynot::AiFeature f);
    struct SongAnalysis {
        ynot::KeyEstimate key;
        std::vector<ynot::ChordSpan> chords;
        juce::String error;
    };
    void analyzeSong(std::function<void(const SongAnalysis&)> done);
    // Chords from the last analysis, drawn above the timeline (cleared when the song changes).
    const std::vector<ynot::ChordSpan>& shownChords() const { return shownChords_; }
    void setShownChords(std::vector<ynot::ChordSpan> c) { shownChords_ = std::move(c); if (onChange) onChange(); }
    // Sets every Ynot Tune on the song to this key. Returns how many were changed.
    int applyKeyToTune(const ynot::KeyEstimate& k);
    void convertClipToMidi(const std::string& trackId, const std::string& clipId,
                           std::function<void(const juce::String& error)> done, bool polyphonic = false);
    void detectClipTempo(const std::string& trackId, const std::string& clipId,
                         std::function<void(ynot::TempoEstimate)> done);

    // ---- Ynot Sampler
    // New sampler track from an audio file (decoded in the background). Returns via done(error, trackId).
    void newSamplerFromFile(const juce::File& file, std::function<void(const juce::String&, const std::string&)> done);
    void loadSampleFile(const std::string& trackId, const juce::File& file, std::function<void(const juce::String&)> done);
    std::string sendClipToSampler(const std::string& trackId, const std::string& clipId);
    // ASR-style keymap: a file or an audio region becomes a zone on the next free keys of
    // `samplerTrackId`'s sampler (a new sampler track if empty). Returns the sampler track.
    void addFileAsZone(const std::string& samplerTrackId, const juce::File& file, std::function<void(const std::string&, const juce::String&)> done);
    std::string addClipAsZone(const std::string& samplerTrackId, const std::string& trackId, const std::string& clipId);  // new track id
    // Same as the file versions, synchronously (tests).
    juce::String newSamplerFromFileNow(const juce::File& file, std::string& trackId);

    // ---- Preview player (pack sounds, ideas): plays over everything, transport or not.
    void previewAudio(ynot::AudioBuffer audio);  // resampled to the device rate
    // Where the preview is (frames of the device-rate copy) and its rate ratio, for slicing on the fly.
    int64_t previewPosition() const { return previewPos_.load(); }
    double previewRateRatio() const { return previewRatio_; }
    void stopPreview();
    bool isPreviewing() const { return previewBuf_.load() != nullptr; }

    // ---- Sample clearance
    void setCredit(const ynot::SampleCredit& c);  // undoable
    juce::String exportClearanceSheet(const juce::File& csv) const;  // error, or empty

    // ---- "Inspired by": analyse a reference song (background), then add original ideas.
    // Also cuts the original's real sounds (drum hits, tones) into a kit, for "Sounds: your original".
    void analyzeReferenceFile(const juce::File& file,
                              std::function<void(const ynot::ReferenceProfile&, std::shared_ptr<const ynot::ReferenceKit>,
                                                 const juce::String& error)> done);
    // `kit` null: Ynot's synths and drums; otherwise samplers playing the original's sounds.
    std::vector<std::string> addIdea(const ynot::InspiredIdea& idea, bool useIdeaTempo, const std::string& referenceName,
                                     const ynot::ReferenceKit* kit = nullptr);
    std::string ideaToSampler(const ynot::InspiredIdea& idea, const std::string& referenceName,
                              const ynot::ReferenceKit* kit = nullptr);

    // ---- Mix and mastering assistants (analysis renders in the background with the built-in
    // processors; third-party plugins are left out of what the assistant listens to).
    void suggestMixAsync(ynot::MixStyle style, std::function<void(const ynot::MixPlan&)> done);
    void applyMixActions(const std::vector<ynot::MixAction>& actions);  // one undo step
    void masterAsync(ynot::MasterTarget target, std::function<void(const ynot::MasterResult&)> done);
    void removeAssistantMastering();
    void measureSongAsync(std::function<void(const ynot::LoudnessReport&)> done);
    bool usesThirdPartyPlugins() const;

    // ---- Ynot sound packs
    std::string addPackSoundToSampler(const std::string& soundId);
    std::string addPackSoundAsClip(const std::string& soundId);  // new audio track, at the playhead

    // Loops follow the song's tempo: a file the Loop Browser knows the tempo of is stretched to
    // the song's tempo when it's added (dragged in, double-clicked or imported).
    void setLoopTempo(const juce::File& file, double bpm);

    // What you play (MIDI keyboard, on-screen keys, musical typing): Octave and Transpose in
    // semitones (-48..48; an octave is 12), and the on-screen pitch and mod wheels.
    void setLiveTranspose(int semitones);
    int liveTranspose() const { return liveTranspose_.load(); }
    void sendLivePitchBend(int value14);  // 0..16383, 8192 = centre
    void sendLiveModWheel(int value7);    // 0..127

    // What the MIDI controller is doing, for the Controller view (written on the MIDI thread).
    int keyVelocity(int note) const { return keyDown_[static_cast<size_t>(note & 127)].load(std::memory_order_relaxed); }
    int padVelocity(int note) const { return padDown_[static_cast<size_t>(note & 127)].load(std::memory_order_relaxed); }
    int ccValue(int cc) const { return ccValue_[static_cast<size_t>(cc & 127)].load(std::memory_order_relaxed); }
    std::array<int, 8> recentKnobs() const;  // the 8 controllers moved most recently (-1 = none yet)
    int shownBend() const { return shownBend_.load(); }
    int shownMod() const { return shownMod_.load(); }
    uint32_t displayTick() const { return displayTick_.load(); }  // changes when anything moved
    void noteIncomingForDisplay(const juce::MidiMessage& m);
    double loopTempo(const juce::File& file) const;
    void setLoopsFollowTempo(bool on) { loopsFollowTempo_ = on; }
    bool loopsFollowTempo() const { return loopsFollowTempo_; }
    // Stretches the clip recorded at loopBpm to the song's tempo where it starts.
    void followSongTempo(const std::string& clipId, double loopBpm);
    // A factory loop as a clip at the playhead (new track), in the song's tempo. Returns the clip id.
    std::string addFactoryLoop(const std::string& soundId);
    std::string lastImportedClip() const { return lastImportedClip_; }
    void setLoopStretchSyncForTesting(bool on) { loopStretchSync_ = on; }

    // ---- Songs in shared/synced folders (Dropbox, Google Drive, OneDrive, iCloud Drive):
    // when someone else's saved version arrives, `onChangedOnDisk(hasLocalChanges)` is called
    // (reload silently when there are no local changes). Recordings that finish syncing later
    // are picked up automatically.
    std::function<void(bool hasLocalChanges)> onChangedOnDisk;
    void reloadFromDisk();          // take the version on disk (local unsaved changes are lost)
    void checkDiskForTesting() { checkDisk(); }
    void keepMineOverDisk();        // save ours over it
    juce::String saveMineAsCopy();  // keep both: ours goes to "<name> (my version).ynot"

    // ---- Sharing: the whole song (project and recordings) as one .ynotsong file to send.
    juce::String exportSongFile(const juce::File& file);                 // error, or empty
    juce::String importSongFile(const juce::File& file, juce::File& openedDir);  // unpacks and opens

    // ---- Live collaboration (CollabSession drives these)
    // Opens a song received from a collaborator: saved into `dir`, then opened.
    void openShared(const juce::File& dir, const ynot::Project& p);
    // Someone else's changes: replaces the song (keeps the playhead). Undo history is cleared,
    // or undo would undo their work. Mixer-only changes don't rebuild the engine.
    void applyRemoteProject(const ynot::Project& p, bool mixOnly);

    // Hardware controllers: MIDI Learn mappings, transport buttons (MMC) and MIDI clock out.
    MidiControlMap& midiControls() { return *midiControls_; }
    void setMidiClockOut(bool on);
    bool midiClockOut() const { return midiClock_.isEnabled(); }
    // The MIDI-thread entry point, for tests without hardware.
    void injectMidiForTesting(juce::MidiMessage m) {
        m.setTimeStamp(juce::Time::getMillisecondCounterHiRes() * 0.001);  // as a device stamps it
        handleIncomingMidiMessage(nullptr, m);
    }
    MidiClockSender& midiClockForTesting() { return midiClock_; }
    // Transport buttons on a controller (message thread). Set by the main window.
    std::function<void(TransportCommand)> onTransportCommand;

    std::function<void()> onChange;  // UI refresh hook

private:
    void rebuild(bool resetPlugins = false);  // false: playing notes and effect tails carry on

    void deviceChanged();                            // device reconfigured (any source)
    void applyDeviceFormat(double rate, int block);  // adopt a new rate/block size
    void applyProjectRate();                         // switch the device to the project's rate
    juce::String commitImport(const juce::File& file, const DecodedAudio& decoded, const std::string& trackId,
                              int64_t startTick);
    void handleIncomingMidiMessage(juce::MidiInput*, const juce::MidiMessage&) override;
    void audioCallback(const float* const* ins, int numIns, float* const* outs, int numOuts, int frames);

    JucePluginHost& host_;
    ProcessorCache processorCache_{host_};  // after host_: it keeps a reference to it
    std::map<std::string, std::string> midiSignature_;  // per track: what its instrument plays
    JuceAudioDevice device_;
    ynot::Project project_;
    juce::File dir_;
    bool loaded_ = false;
    bool modified_ = false;
    std::unique_ptr<ynot::PackageMediaProvider> media_;
    std::vector<ynot::EngineIssue> issues_;

    double sampleRate_ = 48000;
    int blockSize_ = 512;
    std::atomic<ynot::Engine*> active_{nullptr};
    std::atomic<bool> inCallback_{false};
    std::atomic<bool> playing_{false};
    std::atomic<int64_t> position_{0};
    static constexpr int kScratchFrames = 16384;
    std::vector<float> scratchL_, scratchR_;

    ynot::Recorder recorder_;
    std::atomic<bool> recording_{false};
    std::atomic<bool> draining_{false};
    std::thread drainThread_;
    std::map<std::string, std::vector<int>> inputs_;
    std::atomic<bool> metronomeOn_{false};
    std::atomic<bool> monitoring_{false};
    int countInBars_ = 0;
    int64_t forcedClickUntil_ = std::numeric_limits<int64_t>::min();
    ynot::History history_;

    static constexpr int kMaxLiveMidi = 512;
    juce::MidiMessageCollector collector_;
    std::vector<ynot::ChordSpan> shownChords_;
    struct AutosaveTimer : juce::Timer {
        Session& s;
        explicit AutosaveTimer(Session& session) : s(session) {}
        void timerCallback() override { s.autosaveNow(); }
    } autosaveTimer_{*this};
    struct DiskWatch : juce::Timer {
        Session& s;
        explicit DiskWatch(Session& session) : s(session) {}
        void timerCallback() override { s.checkDisk(); }
    } diskWatch_{*this};
    void checkDisk();
    void rememberDiskState();
    juce::Time diskTime_;
    juce::int64 diskSize_ = 0;
    bool diskChangePending_ = false;
    int lastMissing_ = -1;
    // Preview: the audio thread reads previewBuf_; buffers stay alive in previewKeep_ until a
    // later preview replaces them (never freed while the audio thread could be reading them).
    std::atomic<const ynot::AudioBuffer*> previewBuf_{nullptr};
    std::atomic<int64_t> previewPos_{0};
    double previewRatio_ = 1.0;  // device rate / source rate of the current preview
    std::vector<std::unique_ptr<ynot::AudioBuffer>> previewKeep_;
    // Background jobs hold this; it's cleared on destruction so late results are dropped.
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);
    template <typename Work, typename Then>
    void runInBackground(Work work, Then then);
    std::unique_ptr<MidiControlMap> midiControls_;
    MidiClockSender midiClock_;
    void applyMidiControl(const MidiMapping& map, int value);
    double lastMidiControlMs_ = 0;
    juce::MidiKeyboardState keyboardState_;
    juce::MidiBuffer midiBuffer_;
    std::vector<ynot::MidiEvent> liveMidi_, chunkMidi_;
    std::atomic<bool> liveMidiActive_{false};
    ynot::MidiTakeRecorder midiRecorder_;
    std::atomic<bool> recordingAudio_{false}, recordingMidi_{false};
    int64_t recordStart_ = 0;
    // Continuous clock for recording: like the playhead, but it keeps running across loop
    // jumps, so pass k of a cycle recording is at loop start + k * loop length.
    std::atomic<int64_t> recordClock_{0};
    bool cycleActive_ = false;  // this recording is a cycle recording
    int64_t cycleLoopFrames_ = 0;
    // Live waveform buffers: allocated when recording starts (message thread), filled by the
    // audio thread, read by the UI; `count` publishes how many peaks are complete.
    struct LivePeaks {
        std::string trackId;
        std::vector<int> channels;
        std::vector<float> lo, hi;
        std::atomic<int> count{0};
        float curLo = 0, curHi = 0;
        int curN = 0;
    };
    std::vector<std::unique_ptr<LivePeaks>> livePeaks_;
    void captureLivePeaks(const float* const* ins, int numIns, int frames, int64_t clock);
    void applyLoopToEngine(ynot::Engine& e) const;
    void pushMixToEngine();
    int64_t recordEnd_ = std::numeric_limits<int64_t>::max();
    const ynot::QuantizeSettings* recordQuantize();
    std::string recordQuantizeId_;
    ynot::QuantizeSettings recordQuantizeSettings_;
    double quantizeStrength_ = 1.0;
    bool punchEnabled_ = false;
    bool punchActive_ = false;
    bool onTheFly_ = false;
    int64_t punchIn_ = ynot::kTicksPerQuarter * 4;   // bar 2
    int64_t punchOut_ = ynot::kTicksPerQuarter * 8;  // bar 3
    static constexpr int64_t kNoSeek = std::numeric_limits<int64_t>::min();
    std::atomic<int64_t> pendingSeek_{kNoSeek};
    int simulatedInputs_ = 0, simulatedOutputs_ = 2;
    std::string auditionTrack_, selectedTrack_;
    ynot::MidiRecordMode midiRecordMode_ = ynot::MidiRecordMode::NewRegion;  // like a pro DAW: a new region
    static constexpr int kMaxMeteredInputs = 64;
    static constexpr int kPreampFrames = 8192;
    std::map<juce::String, double> loopTempos_;
    std::atomic<int> liveTranspose_{0};
    std::array<std::atomic<uint8_t>, 128> keyDown_{}, padDown_{}, ccValue_{};
    std::array<std::atomic<uint32_t>, 128> ccStamp_{};
    std::atomic<uint32_t> ccClock_{0}, displayTick_{0};
    std::atomic<int> shownBend_{8192}, shownMod_{0};
    std::array<int8_t, 128> heldTransposed_ = [] { std::array<int8_t, 128> a{}; a.fill(-1); return a; }();
    bool loopsFollowTempo_ = true, loopStretchSync_ = false;
    std::string lastImportedClip_;
    mutable juce::SpinLock preampLock_;
    std::array<ynot::PreampSettings, kMaxPreampInputs> preampSettings_{};
    std::atomic<bool> preampDirty_{true}, anyPreamp_{false};
    std::array<ynot::Preamp, kMaxPreampInputs> preamps_{};
    std::vector<float> preampBuf_ = std::vector<float>(static_cast<size_t>(kMaxPreampInputs) * kPreampFrames, 0.f);
    std::atomic<float> preampPeaks_[kMaxPreampInputs] = {};
    std::atomic<bool> preampClips_[kMaxPreampInputs] = {};
    double preampRate_ = 0;
    juce::File preampFile() const;
    void loadPreamps();
    void savePreamps() const;
    std::atomic<float> inputPeaks_[kMaxMeteredInputs] = {};
    std::atomic<int> mainOutputPair_{0};
    juce::File ioSettingsFile() const;
    void saveIoSettings() const;
    bool lowLatency_ = false;
    int bufferBeforeLowLatency_ = 0;
    std::atomic<float> outputRms_{0.f};
    static constexpr int kRecentFrames = 8192;
    std::vector<float> recent_ = std::vector<float>(kRecentFrames, 0.f);
    std::atomic<int> recentPos_{0};
    int stretchJobs_ = 0;
    ynot::StretchMode defaultStretchMode_ = ynot::StretchMode::Poly;
};

}  // namespace ynotapp
