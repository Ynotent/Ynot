// Shared audio engine.
//
// The same block-based render path drives live playback (from a platform audio
// device callback), offline bounce, and track freezing, so a mix sounds the
// same everywhere. process() does not allocate or lock; everything is built in
// prepare() on a non-realtime thread.
//
// Platform-specific work is isolated behind two interfaces:
//   * PluginHost  — loads plugins (builtin everywhere; VST3/AU on desktop,
//                   AUv3 on Apple, AAP on Android — implemented in the app shells)
//   * AudioDevice — see audio_device.hpp
#pragma once

#include <atomic>
#include <limits>
#include <map>
#include <set>
#include <memory>
#include <string>
#include <vector>

#include "ynot/media.hpp"
#include "ynot/model.hpp"

namespace ynot {
namespace detail { class SincTable; }

// A MIDI event within an audio block: a note, a controller (CC: mod wheel, sustain pedal,
// knobs...) or pitch bend.
struct MidiEvent {
    enum class Kind : uint8_t { Note, Control, PitchBend };
    int frameOffset = 0;  // within the current block
    bool noteOn = false;  // notes: on/off
    int pitch = 0;        // notes: note number; controls: CC number
    int velocity = 0;     // notes: velocity; controls: 0..127; pitch bend: 0..16383 (8192 = centre)
    Kind kind = Kind::Note;

    MidiEvent() = default;
    MidiEvent(int offset, bool on, int note, int vel, Kind k = Kind::Note)
        : frameOffset(offset), noteOn(on), pitch(note), velocity(vel), kind(k) {}
    static MidiEvent control(int offset, int cc, int value) { return {offset, false, cc, value, Kind::Control}; }
    static MidiEvent bend(int offset, int value) { return {offset, false, 0, value, Kind::PitchBend}; }
    bool isNote() const { return kind == Kind::Note; }
};
inline constexpr int kCcModWheel = 1, kCcSustain = 64, kPitchBendCentre = 8192;

class PluginProcessor {
public:
    virtual ~PluginProcessor() = default;
    // In-place stereo processing. Instruments ignore input and add their output.
    virtual void process(float* left, float* right, int frames, const MidiEvent* events,
                         int numEvents) = 0;
    virtual void setParameter(const std::string& id, double normalizedValue) = 0;
    virtual void reset() = 0;
    // Delay the processor adds (look-ahead). The engine compensates, so the track stays in time.
    virtual int latencySamples() const { return 0; }
};

class PluginHost {
public:
    virtual ~PluginHost() = default;
    // Returns nullptr if the plugin cannot be loaded on this device.
    virtual std::unique_ptr<PluginProcessor> load(const PluginInstance& p, double sampleRate,
                                                  int maxBlock) = 0;
    virtual bool isAvailable(const PluginInstance& p) const = 0;
};

// Loads Ynot's builtin processors. Platform hosts wrap this and add their own formats.
class BuiltinPluginHost : public PluginHost {
public:
    std::unique_ptr<PluginProcessor> load(const PluginInstance& p, double sampleRate,
                                          int maxBlock) override;
    bool isAvailable(const PluginInstance& p) const override;
    static std::vector<std::string> builtinIds();
};

// Builtin ids.
inline constexpr const char* kBuiltinSynth = "ynot.synth.basic";
inline constexpr const char* kBuiltinGain = "ynot.fx.gain";
inline constexpr const char* kBuiltinFilter = "ynot.fx.lowpass";
// Also built in: kBuiltinDrums (drums.hpp) and kBuiltinTune (pitch_correct.hpp).

// Supplies decoded media (cached) for the engine.
class MediaProvider {
public:
    virtual ~MediaProvider() = default;
    virtual const AudioBuffer* get(const MediaRef& m) = 0;
};

class PackageMediaProvider : public MediaProvider {
public:
    explicit PackageMediaProvider(std::string packageDir) : dir_(std::move(packageDir)) {}
    const AudioBuffer* get(const MediaRef& m) override;
    void put(const std::string& mediaId, AudioBuffer buf) { cache_[mediaId] = std::move(buf); }

private:
    std::string dir_;
    std::map<std::string, AudioBuffer> cache_;
};

double dbToGain(double db);

struct EngineIssue {
    std::string trackId;
    std::string message;
};

struct EngineOptions {
    double sampleRate = 48000;
    int maxBlock = 512;
    // When set, render only this track, pre-fader and ignoring mute/solo and
    // its own freeze (used to create freezes).
    std::string isolateTrackPreFader;
    // Live input monitoring: track id -> input channel(s) (1 = mono, 2 = stereo pair).
    std::map<std::string, std::vector<int>> monitorInputs;
    // Instrument tracks played live (armed for MIDI).
    std::set<std::string> liveMidiTracks;
    // Low Latency Mode (live playing and recording): effects that add delay (look-ahead
    // limiters, pitch correction, latent plugins) are skipped, so what you play is heard with
    // only the audio interface's own latency. Never used for exports.
    bool lowLatency = false;
    // Low Latency for just these tracks (the track's own Low Latency button). Live only.
    std::set<std::string> lowLatencyTracks;
    // Tracks whose instrument should release every note on the first block (their notes were
    // edited while playing, so a note-off the instrument is waiting for may be gone).
    std::set<std::string> releaseNotesOnTracks;
};

class Engine {
public:
    Engine();
    ~Engine();
    // Non-realtime. Builds the render graph from a snapshot of the project.
    void prepare(const Project& project, MediaProvider& media, PluginHost& host,
                 const EngineOptions& opts);
    // Realtime-safe. Renders the next `frames` (<= maxBlock) into non-interleaved stereo.
    // `inputs` feed monitored tracks. With transportRunning=false, the position holds,
    // clips/MIDI don't play, but monitored input and effect tails still sound.
    // `liveMidi` (offsets within this block, sorted) plays the instruments of tracks listed
    // in EngineOptions::liveMidiTracks, e.g. from a MIDI controller or on-screen keyboard.
    void process(float* left, float* right, int frames, const float* const* inputs = nullptr,
                 int numInputs = 0, bool transportRunning = true, const MidiEvent* liveMidi = nullptr,
                 int numLiveMidi = 0);
    // Direct outs from the last process(): channels routed to interface output pairs ("out:N").
    int hardwareOutputPairs() const { return static_cast<int>(hwOut_.size() / 2); }
    const float* hardwareOutput(int pair, int channel) const { return hwOut_[static_cast<size_t>(pair * 2 + channel)].data(); }
    void seek(int64_t frame);
    // Position without resetting instruments and effects (sustained notes and reverb tails
    // carry on): used when the song is rebuilt after an edit while it plays.
    void continueFrom(int64_t frame);
    int64_t position() const { return pos_; }
    // Cycle: while enabled and the transport runs, reaching endTick jumps back to startTick,
    // sample-accurately. Held notes are released at the jump; effect tails carry on. Safe to
    // call from another thread while audio runs. Offline renders don't loop.
    void setLoop(int64_t startTick, int64_t endTick, bool enabled);
    int64_t loopStartFrame() const { return loopStart_.load(); }
    // Tempo at a frame (realtime-safe; for MIDI clock and the like).
    double bpmAtFrame(int64_t frame) const { return tempo_.bpmAt(tickAtFrame(frame)); }
    double tickAtFrame(int64_t frame) const { return tempo_.secondsToTick(static_cast<double>(frame) / opts_.sampleRate); }
    int64_t loopEndFrame() const { return loopEnd_.load(); }
    int maxBlock() const { return opts_.maxBlock; }
    // Live-only click (never part of bounces or freezes). Realtime-safe toggle.
    void setMetronome(bool on) { metronome_.store(on); }
    bool metronome() const { return metronome_.load(); }
    // Count-in: click sounds for frames before `frame` even with the metronome off.
    void setForcedClickUntil(int64_t frame) { clickUntil_.store(frame); }
    const std::vector<EngineIssue>& issues() const { return issues_; }
    int lowLatencyBypassed() const { return lowLatencyBypassed_; }  // effects skipped by Low Latency Mode

    // Mixer (safe to call from another thread while audio runs; no rebuild needed).
    int numTracks() const { return static_cast<int>(tracks_.size()); }
    const std::string& trackId(int index) const;
    int trackIndex(const std::string& trackId) const;  // -1 if not in this engine
    void setTrackMix(int index, double gainDb, double pan, bool muted);
    void setMasterGain(double gainDb) { masterGain_.store(static_cast<float>(dbToGain(gainDb))); }
    // Meters: highest absolute sample (post-fader) since the last call, then reset.
    // index -1 = the master output.
    float takePeak(int index, int channel);

private:
    struct TrackState;
    std::vector<std::unique_ptr<TrackState>> tracks_;
    std::vector<int> busOrder_;
    // Direct outs: what's routed to interface output pairs (index = pair), for the last process().
    std::vector<std::vector<float>> hwOut_;
    int hwOffset_ = 0;  // buses in an order where every bus comes after the buses feeding it
    std::vector<EngineIssue> issues_;
    EngineOptions opts_;
    TempoMap tempo_;
    std::vector<std::pair<double, std::unique_ptr<detail::SincTable>>> sincTables_;
    std::vector<std::unique_ptr<PluginProcessor>> masterFx_;  // mastering chain
    // Bypassed effects stay loaded (not processed) so their windows open and keep their settings.
    std::vector<std::unique_ptr<PluginProcessor>> parked_;
    int lowLatencyBypassed_ = 0;
    int64_t pos_ = 0;
    std::vector<float> scratchL_, scratchR_;
    std::atomic<bool> metronome_{false};
    std::atomic<int64_t> clickUntil_{std::numeric_limits<int64_t>::min()};
    int beatsPerBar_ = 4;
    int64_t beatTicks_ = kTicksPerQuarter;
    int clickRemaining_ = 0;
    double clickPhase_ = 0, clickInc_ = 0;
    void renderClick(float* left, float* right, int frames, int64_t blockStart);
    void processSegment(float* left, float* right, int frames, const float* const* inputs, int numInputs,
                        bool transportRunning, const MidiEvent* liveMidi, int numLiveMidi);
    void jumpTo(int64_t frame);  // loop wrap: like seek, but effects keep their tails
    std::atomic<int64_t> loopStart_{0}, loopEnd_{0};
    std::atomic<bool> loopOn_{false};
    std::vector<MidiEvent> liveScratch_;
    std::atomic<float> masterGain_{1.f};
    std::atomic<float> masterPeak_[2] = {{0.f}, {0.f}};
};

// Offline helpers built on Engine.
AudioBuffer renderProject(const Project& p, MediaProvider& media, PluginHost& host,
                          double sampleRate, double tailSeconds = 1.0,
                          std::vector<EngineIssue>* issues = nullptr);
AudioBuffer renderTrackPreFader(const Project& p, const std::string& trackId, MediaProvider& media,
                                PluginHost& host, double sampleRate, double tailSeconds = 1.0);

}  // namespace ynot
