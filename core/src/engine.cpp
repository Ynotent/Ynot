#include "ynot/engine.hpp"
#include "ynot/master_suite.hpp"
#include "ynot/factory.hpp"
#include "ynot/sampler.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#include "ynot/drums.hpp"
#include "ynot/edit.hpp"
#include "ynot/effects.hpp"
#include "sinc_internal.hpp"
#include "denormals_internal.hpp"
#include "ynot/pitch_correct.hpp"
#include "ynot/project_format.hpp"

namespace ynot {

namespace {
// Mono / Mono -> Stereo plugin channels: the input is folded to mono; Mono also folds the output.
class ChannelModeWrapper : public PluginProcessor {
public:
    ChannelModeWrapper(std::unique_ptr<PluginProcessor> p, int mode) : p_(std::move(p)), mode_(mode) {}
    void process(float* l, float* r, int n, const MidiEvent* e, int ne) override {
        for (int i = 0; i < n; ++i) l[i] = r[i] = 0.5f * (l[i] + r[i]);
        p_->process(l, r, n, e, ne);
        if (mode_ == 1)
            for (int i = 0; i < n; ++i) l[i] = r[i] = 0.5f * (l[i] + r[i]);
    }
    void setParameter(const std::string& id, double v) override { p_->setParameter(id, v); }
    void reset() override { p_->reset(); }
    int latencySamples() const override { return p_->latencySamples(); }

private:
    std::unique_ptr<PluginProcessor> p_;
    int mode_;
};
std::unique_ptr<PluginProcessor> withChannels(std::unique_ptr<PluginProcessor> p, int channels) {
    if (!p || channels == 0) return p;
    return std::make_unique<ChannelModeWrapper>(std::move(p), channels);
}
}  // namespace

namespace {
constexpr int kMaxLiveMidiPerBlock = 512;
}

double dbToGain(double db) { return db <= -144.0 ? 0.0 : std::pow(10.0, db / 20.0); }

namespace {
constexpr double kPi = 3.14159265358979323846;

double paramOr(const Json& params, const char* key, double def) { return params.getNumber(key, def); }

// --------------------------------------------------------------- builtin synth

class BasicSynth : public PluginProcessor {
public:
    BasicSynth(const Json& params, double sr) : sr_(sr) {
        wave_ = paramOr(params, "wave", 1.0);
        attack_ = paramOr(params, "attack", 0.005);
        release_ = paramOr(params, "release", 0.15);
        level_ = paramOr(params, "level", 0.25);
    }
    void process(float* l, float* r, int frames, const MidiEvent* ev, int nev) override {
        int e = 0;
        for (int i = 0; i < frames; ++i) {
            while (e < nev && ev[e].frameOffset <= i) handle(ev[e++]);
            // Pitch bend and mod-wheel vibrato (about 5.5 Hz, up to a quarter tone) scale every voice.
            double pitchScale = bend_;
            if (mod_ > 0) {
                lfo_ += 5.5 / sr_;
                if (lfo_ >= 1.0) lfo_ -= 1.0;
                pitchScale *= 1.0 + 0.0145 * mod_ * std::sin(2 * kPi * lfo_);
            }
            double s = 0;
            for (auto& v : voices_) {
                if (!v.active) continue;
                const bool sounding = v.on || v.sustained;
                double a = sounding ? std::min(1.0, v.env + 1.0 / std::max(1.0, attack_ * sr_))
                                    : v.env - 1.0 / std::max(1.0, release_ * sr_);
                v.env = a;
                if (v.env <= 0) { v.active = false; continue; }
                // Saw with PolyBLEP: the jump at the end of each cycle is smoothed by a band-limited
                // correction, so high notes don't alias into harsh, out-of-tune tones.
                const double dt = v.inc * pitchScale;
                double osc;
                if (wave_ < 0.5) {
                    osc = std::sin(2 * kPi * v.phase);
                } else if (dt > 1.0 / 64) {
                    // High notes (few harmonics fit below Nyquist): build the saw from exactly
                    // those harmonics, so nothing aliases. sin(k*x) by recurrence: cheap.
                    const int harmonics = std::max(1, static_cast<int>(0.45 / dt));
                    const double x = 2 * kPi * v.phase, c2 = 2 * std::cos(x);
                    double s1 = std::sin(x), s0 = 0, sum = 0;
                    for (int k = 1; k <= harmonics; ++k) {
                        sum += s1 / k;
                        const double next = c2 * s1 - s0;
                        s0 = s1;
                        s1 = next;
                    }
                    osc = -sum * (2.0 / kPi);  // same shape and level as the rising saw below
                } else {
                    osc = 2.0 * v.phase - 1.0;
                    const double t = v.phase;
                    if (t < dt) {
                        const double x = t / dt;
                        osc -= x + x - x * x - 1.0;
                    } else if (t > 1.0 - dt) {
                        const double x = (t - 1.0) / dt;
                        osc -= x * x + x + x + 1.0;
                    }
                }
                v.phase += dt;
                if (v.phase >= 1.0) v.phase -= 1.0;
                s += osc * v.env * v.vel;
            }
            float out = static_cast<float>(s * level_);
            l[i] += out;
            r[i] += out;
        }
        while (e < nev) handle(ev[e++]);
    }
    void setParameter(const std::string& id, double v) override {
        if (id == "level") level_ = v;
        else if (id == "wave") wave_ = v;
    }
    void reset() override {
        for (auto& v : voices_) v = Voice{};
        sustain_ = false;
        bend_ = 1.0;
        mod_ = 0;
    }

private:
    struct Voice {
        bool active = false, on = false, sustained = false;
        int pitch = 0;
        double phase = 0, inc = 0, env = 0, vel = 0;
    };
    void handle(const MidiEvent& e) {
        if (e.kind == MidiEvent::Kind::PitchBend) {  // +-2 semitones
            bend_ = std::pow(2.0, 2.0 * (std::clamp(e.velocity, 0, 16383) - kPitchBendCentre) / 8192.0 / 12.0);
            return;
        }
        if (e.kind == MidiEvent::Kind::Control) {
            if (e.pitch == kCcModWheel) mod_ = std::clamp(e.velocity, 0, 127) / 127.0;
            if (e.pitch == kCcSustain) {
                sustain_ = e.velocity >= 64;
                if (!sustain_)  // pedal up: release the notes it was holding
                    for (auto& v : voices_) v.sustained = false;
            }
            if (e.pitch == 123 || e.pitch == 120)  // all notes off / all sound off
                for (auto& v : voices_) v.on = v.sustained = false;
            return;
        }
        if (e.noteOn && e.velocity > 0) {
            Voice* slot = nullptr;
            for (auto& v : voices_)
                if (!v.active) { slot = &v; break; }
            if (!slot) slot = &voices_[0];  // simple voice stealing
            *slot = Voice{true, true, false, e.pitch, 0.0,
                          440.0 * std::pow(2.0, (e.pitch - 69) / 12.0) / sr_, 0.0, e.velocity / 127.0};
        } else {
            for (auto& v : voices_)
                if (v.active && v.on && v.pitch == e.pitch) {
                    v.on = false;
                    v.sustained = sustain_;  // the pedal keeps it ringing
                }
        }
    }
    double sr_, wave_, attack_, release_, level_;
    bool sustain_ = false;
    double bend_ = 1.0, mod_ = 0, lfo_ = 0;
    std::array<Voice, 16> voices_{};
};

class GainFx : public PluginProcessor {
public:
    explicit GainFx(const Json& params) { setDb(paramOr(params, "gainDb", 0.0)); }
    void process(float* l, float* r, int frames, const MidiEvent*, int) override {
        for (int i = 0; i < frames; ++i) { l[i] *= g_; r[i] *= g_; }
    }
    // normalized 0..1 maps to -60..+12 dB
    void setParameter(const std::string& id, double v) override {
        if (id == "gainDb") setDb(-60.0 + v * 72.0);
    }
    void reset() override {}

private:
    void setDb(double db) { g_ = static_cast<float>(dbToGain(db)); }
    float g_ = 1.0f;
};

class LowpassFx : public PluginProcessor {
public:
    LowpassFx(const Json& params, double sr) : sr_(sr) { setCutoff(paramOr(params, "cutoffHz", 8000)); }
    void process(float* l, float* r, int frames, const MidiEvent*, int) override {
        for (int i = 0; i < frames; ++i) {
            zl_ += a_ * (l[i] - zl_);
            zr_ += a_ * (r[i] - zr_);
            l[i] = zl_;
            r[i] = zr_;
        }
    }
    // normalized 0..1 maps logarithmically to 20 Hz..20 kHz
    void setParameter(const std::string& id, double v) override {
        if (id == "cutoffHz") setCutoff(20.0 * std::pow(1000.0, std::clamp(v, 0.0, 1.0)));
    }
    void reset() override { zl_ = zr_ = 0; }

private:
    void setCutoff(double hz) {
        hz = std::clamp(hz, 20.0, sr_ * 0.45);
        a_ = static_cast<float>(1.0 - std::exp(-2.0 * kPi * hz / sr_));
    }
    double sr_;
    float a_ = 1, zl_ = 0, zr_ = 0;
};

}  // namespace

std::vector<std::string> BuiltinPluginHost::builtinIds() {
    std::vector<std::string> ids = {kBuiltinSynth, kBuiltinGain, kBuiltinFilter, kBuiltinDrums, kBuiltinTune, kBuiltinSampler,
                                    kBuiltinReverb, kBuiltinDelay, kBuiltinEq, kBuiltinCompressor, kBuiltinLimiter,
                                    kBuiltinMasterSuite};
    for (const auto& f : factoryPlugins()) ids.emplace_back(f.uid);
    return ids;
}

bool BuiltinPluginHost::isAvailable(const PluginInstance& p) const {
    if (p.format != PluginFormat::Builtin) return false;
    auto ids = builtinIds();
    return std::find(ids.begin(), ids.end(), p.uid) != ids.end();
}

std::unique_ptr<PluginProcessor> BuiltinPluginHost::load(const PluginInstance& p, double sr, int) {
    if (!isAvailable(p)) return nullptr;
    if (p.uid == kBuiltinSynth) return std::make_unique<BasicSynth>(p.params, sr);
    if (p.uid == kBuiltinDrums) return makeDrumKit(p.params, sr);
    if (p.uid == kBuiltinMasterSuite) return makeMasterSuite(p.params, p.id, sr);
    if (p.uid == kBuiltinTune) return makePitchCorrector(p.params, sr);
    if (p.uid == kBuiltinSampler) return makeSampler(p.params, nullptr, sr);  // the engine supplies the sample
    if (p.uid == kBuiltinGain) return std::make_unique<GainFx>(p.params);
    if (p.uid == kBuiltinReverb) return makeReverb(p.params, sr);
    if (p.uid == kBuiltinDelay) return makeDelay(p.params, sr);
    if (p.uid == kBuiltinEq) return makeEq(p.params, sr);
    if (p.uid == kBuiltinCompressor) return makeCompressor(p.params, sr);
    if (p.uid == kBuiltinLimiter) return makeLimiter(p.params, sr);
    if (p.uid == kBuiltinFilter) return std::make_unique<LowpassFx>(p.params, sr);
    return makeFactoryPlugin(p.uid, p.params, sr);
}

const AudioBuffer* PackageMediaProvider::get(const MediaRef& m) {
    auto it = cache_.find(m.id);
    if (it != cache_.end()) return &it->second;
    try {
        auto [ins, _] = cache_.emplace(m.id, loadMedia(m, dir_));
        return &ins->second;
    } catch (...) {
        return nullptr;  // missing media (e.g. not yet downloaded) is reported by the engine
    }
}

// --------------------------------------------------------------- engine

struct Engine::TrackState {
    std::string id;
    // Live mix: written by the mixer (any thread), read by the audio thread.
    std::atomic<bool> muted{false};
    std::atomic<double> gain{1.0}, pan{0.0};
    std::atomic<float> peak[2] = {{0.f}, {0.f}};
    const AutomationLane* gainLane = nullptr;  // points into `track` copy below
    const AutomationLane* panLane = nullptr;
    Track track;  // snapshot

    // Source: either frozen audio, audio clips, or instrument + MIDI.
    const AudioBuffer* frozenAudio = nullptr;
    struct ClipSrc {
        int64_t startFrame, endFrame;
        double srcOffset, ratio, gain;
        const AudioBuffer* buf;
        const detail::SincTable* sinc = nullptr;  // set when the clip needs resampling
        int64_t fadeIn = 0, fadeOut = 0;           // fade lengths in output frames
    };
    std::vector<ClipSrc> clips;
    std::unique_ptr<PluginProcessor> instrument;
    struct TimedEvent { int64_t frame; MidiEvent ev; };
    std::vector<TimedEvent> events;  // sorted
    size_t eventCursor = 0;
    std::vector<MidiEvent> blockEvents;
    std::vector<std::unique_ptr<PluginProcessor>> inserts;
    struct PluginAuto { PluginProcessor* proc; std::string param; const AutomationLane* lane; };
    std::vector<PluginAuto> pluginAutomation;
    std::vector<int> monitor;  // live input channels routed into this track
    bool liveMidi = false;     // plays live MIDI input
    bool releaseNotes = false; // send all-notes-off on the next block
    int64_t latency = 0;       // plugin delay on this track: sources are read this far ahead
    // Routing. Buses mix what's sent or routed to them (busIn) instead of playing sources.
    bool isBus = false;
    std::vector<float> busInL, busInR;
    int outBus = -1;  // index in tracks_ of the bus this track plays into (-1 = master)
    int hwPair = -1;  // direct out: an interface output pair instead of the master
    struct SendDst { int bus; float gain; bool pre; };
    std::vector<SendDst> sends;
};

Engine::Engine() = default;
Engine::~Engine() = default;

void Engine::prepare(const Project& project, MediaProvider& media, PluginHost& host,
                     const EngineOptions& opts) {
    opts_ = opts;
    tracks_.clear();
    parked_.clear();
    lowLatencyBypassed_ = 0;
    issues_.clear();
    tempo_ = TempoMap(project);
    masterGain_.store(opts.isolateTrackPreFader.empty() ? static_cast<float>(dbToGain(project.masterGainDb)) : 1.f);
    beatsPerBar_ = std::max(1, project.timeSigNumerator);
    beatTicks_ = project.beatTicks();
    clickRemaining_ = 0;
    scratchL_.assign(static_cast<size_t>(opts.maxBlock), 0.f);
    scratchR_.assign(static_cast<size_t>(opts.maxBlock), 0.f);
    liveScratch_.assign(static_cast<size_t>(kMaxLiveMidiPerBlock), MidiEvent{});
    const double sr = opts.sampleRate;
    auto tickToFrame = [&](int64_t tick) { return tempo_.tickToFrame(tick, sr); };

    bool isolate = !opts.isolateTrackPreFader.empty();

    for (const Track* tp : project.orderedTracks()) {
        if (isolate && tp->id != opts.isolateTrackPreFader) continue;
        auto ts = std::make_unique<TrackState>();
        ts->track = *tp;
        const Track& t = ts->track;
        ts->id = t.id;
        ts->releaseNotes = opts.releaseNotesOnTracks.count(t.id) > 0;
        if (!isolate) {
            auto mon = opts.monitorInputs.find(t.id);
            if (mon != opts.monitorInputs.end()) ts->monitor = mon->second;
            ts->liveMidi = opts.liveMidiTracks.count(t.id) > 0;
        }
        ts->muted = !isolate && !isAudible(project, t);
        if (t.kind == TrackKind::Bus) {
            // A bus has no sources: just its effects and fader, fed by sends and routed tracks.
            ts->isBus = true;
            ts->busInL.assign(static_cast<size_t>(opts.maxBlock), 0.f);
            ts->busInR.assign(static_cast<size_t>(opts.maxBlock), 0.f);
            ts->gain = dbToGain(t.gainDb);
            ts->pan = t.pan;
            ts->gainLane = t.lane("track.gainDb");
            ts->panLane = t.lane("track.pan");
            for (auto& p : t.inserts) {
                if (p.bypassed) {
                    if (!isolate) if (auto proc = host.load(p, sr, opts.maxBlock)) parked_.push_back(std::move(proc));
                    continue;
                }
                if (auto proc = withChannels(host.load(p, sr, opts.maxBlock), p.channels)) {
                    if ((opts.lowLatency || opts.lowLatencyTracks.count(t.id)) && proc->latencySamples() > 0) ++lowLatencyBypassed_;
                    else ts->inserts.push_back(std::move(proc));
                }
                else issues_.push_back({t.id, "Effect '" + p.name + "' is unavailable on this device and is bypassed."});
            }
            tracks_.push_back(std::move(ts));
            continue;
        }
        ts->gain = isolate ? 1.0 : dbToGain(t.gainDb);
        ts->pan = isolate ? 0.0 : t.pan;
        if (!isolate) {
            ts->gainLane = t.lane("track.gainDb");
            ts->panLane = t.lane("track.pan");
        }

        // Prefer a valid freeze when the user froze the track.
        bool useFreeze = false;
        if (!isolate && t.frozen && t.freeze) {
            if (auto* m = project.findMedia(t.freeze->mediaId)) {
                ts->frozenAudio = media.get(*m);
                useFreeze = ts->frozenAudio != nullptr;
            }
            if (!useFreeze)
                issues_.push_back({t.id, "Frozen audio for '" + t.name +
                                             "' is missing on this device; trying live processing."});
            else if (!hasFreshFreeze(project, t))
                issues_.push_back({t.id, "Freeze of '" + t.name +
                                             "' is older than the latest edits; refreeze to update."});
        }
        if (useFreeze) {
            AudioBuffer const* b = ts->frozenAudio;
            ts->clips.push_back({0, std::numeric_limits<int64_t>::max(), 0.0, b->sampleRate / sr, 1.0, b});
            tracks_.push_back(std::move(ts));
            continue;
        }

        auto regionMuted = [&t](const std::string& id) {
            return std::find(t.mutedClips.begin(), t.mutedClips.end(), id) != t.mutedClips.end();
        };
        for (auto& c : t.audioClips) {
            if (regionMuted(c.id)) continue;
            auto* m = project.findMedia(c.mediaId);
            const AudioBuffer* b = m ? media.get(*m) : nullptr;
            if (!b) {
                issues_.push_back({t.id, "Recording for a clip on '" + t.name +
                                             "' is not available on this device yet (still syncing?)."});
                continue;
            }
            // Clip edges are rounded to whole output samples, but the source position is
            // computed from the exact (fractional) start time, so splitting a clip never
            // shifts the audio after the split point. A looped region plays once per repeat.
            const int64_t loopEnd = clipEndWithLoop(c);
            for (int64_t at = c.startTick; c.lengthTick > 0 && at < loopEnd; at += c.lengthTick) {
                const int64_t startFrame = tickToFrame(at);
                const double exactStart = tempo_.tickToSeconds(static_cast<double>(at)) * sr;
                const double ratio = b->sampleRate / sr;
                const double srcOffset =
                    static_cast<double>(c.sourceOffsetFrames) + (static_cast<double>(startFrame) - exactStart) * ratio;
                const int64_t endFrame = tickToFrame(std::min(at + c.lengthTick, loopEnd));
                TrackState::ClipSrc src{startFrame, endFrame, srcOffset, ratio, dbToGain(c.gainDb), b};
                // Fades never overlap: together they are at most the clip's length.
                const int64_t len = std::max<int64_t>(0, endFrame - startFrame);
                src.fadeIn = std::min<int64_t>(len, std::llround(c.fadeInMs * 0.001 * sr));
                src.fadeOut = std::min<int64_t>(len - src.fadeIn, std::llround(c.fadeOutMs * 0.001 * sr));
                ts->clips.push_back(src);
            }
        }

        if (t.instrument && !t.instrument->bypassed) {
            if (t.instrument->format == PluginFormat::Builtin && t.instrument->uid == kBuiltinSampler) {
                // The sampler plays project media, which only the engine has.
                const MediaRef* m = project.findMedia(t.instrument->params.getString("mediaId", ""));
                const AudioBuffer* b = m ? media.get(*m) : nullptr;
                if (m && !b)
                    issues_.push_back({t.id, "The sample in '" + t.name + "' is not available on this device yet."});
                std::vector<const AudioBuffer*> zoneBufs;  // multi mode: each zone's sample
                for (const auto& z : samplerZones(*t.instrument)) {
                    const MediaRef* zm = project.findMedia(z.mediaId);
                    zoneBufs.push_back(zm ? media.get(*zm) : nullptr);
                }
                ts->instrument = makeSampler(t.instrument->params, b, sr, zoneBufs);
            } else {
                ts->instrument = host.load(*t.instrument, sr, opts.maxBlock);
            }
            if (!ts->instrument)
                issues_.push_back({t.id, "Instrument '" + t.instrument->name + "' (" +
                                             toString(t.instrument->format) +
                                             ") is unavailable on this device; track is silent. "
                                             "Freeze it on a device that has the plugin."});
        }
        for (auto& c0 : t.midiClips) {
            if (regionMuted(c0.id)) continue;
            const int64_t loopEnd = clipEndWithLoop(c0);
            for (int64_t base = c0.startTick; c0.lengthTick > 0 && base < loopEnd; base += c0.lengthTick) {
            MidiClip c = c0;  // this repeat: the same notes from `base`, cut at the loop's end
            c.startTick = base;
            c.lengthTick = std::min(c0.lengthTick, loopEnd - base);
            int64_t clipEnd = c.startTick + c.lengthTick;
            for (auto& n : c.notes) {
                if (n.tick < 0) continue;  // hidden by a start trim (kept, not deleted)
                if (c.steps && std::find(c.steps->mutedRows.begin(), c.steps->mutedRows.end(), n.pitch) != c.steps->mutedRows.end())
                    continue;  // a muted row in the step sequencer
                int64_t on = c.startTick + n.tick;
                if (on >= clipEnd) continue;
                int64_t off = std::min(on + n.lengthTick, clipEnd);
                // Region and track Transpose (not on drum patterns: each row is its own sound).
                const int pitch = c.steps ? n.pitch : std::clamp(n.pitch + c.transpose + t.transpose, 0, 127);
                ts->events.push_back({tickToFrame(on), {0, true, pitch, n.velocity}});
                ts->events.push_back({tickToFrame(off), {0, false, pitch, 0}});
            }
            // Controller data (pitch bend, mod wheel, sustain...). At the clip's end, anything
            // left bent or held is put back, so the next clip doesn't inherit it.
            bool bent = false, held = false, modded = false;
            for (const auto& m : c.controls) {
                if (m.tick < 0 || m.tick >= c.lengthTick) continue;
                const int64_t at = tickToFrame(c.startTick + m.tick);
                if (m.kind == MidiControl::Kind::PitchBend) {
                    ts->events.push_back({at, MidiEvent::bend(0, m.value)});
                    bent = m.value != kPitchBendCentre;
                } else {
                    ts->events.push_back({at, MidiEvent::control(0, m.number, m.value)});
                    if (m.number == kCcSustain) held = m.value >= 64;
                    if (m.number == kCcModWheel) modded = m.value > 0;
                }
            }
            const int64_t endFrame = tickToFrame(clipEnd);
            if (bent) ts->events.push_back({endFrame, MidiEvent::bend(0, kPitchBendCentre)});
            if (held) ts->events.push_back({endFrame, MidiEvent::control(0, kCcSustain, 0)});
            if (modded) ts->events.push_back({endFrame, MidiEvent::control(0, kCcModWheel, 0)});
            }
        }
        std::stable_sort(ts->events.begin(), ts->events.end(),
                         [](const TrackState::TimedEvent& a, const TrackState::TimedEvent& b) {
                             if (a.frame != b.frame) return a.frame < b.frame;
                             // Same moment: controls first (a bend or pedal applies to the note that
                             // starts with it), then note-offs, then note-ons.
                             auto rank = [](const MidiEvent& e) { return !e.isNote() ? 0 : e.noteOn ? 2 : 1; };
                             return rank(a.ev) < rank(b.ev);
                         });
        ts->blockEvents.reserve(ts->events.size() + kMaxLiveMidiPerBlock + 2);

        for (auto& p : t.inserts) {
            if (p.bypassed) {
                if (!isolate) if (auto proc = host.load(p, sr, opts.maxBlock)) parked_.push_back(std::move(proc));
                continue;
            }
            auto proc = withChannels(host.load(p, sr, opts.maxBlock), p.channels);
            if (!proc) {
                issues_.push_back({t.id, "Effect '" + p.name + "' (" + toString(p.format) +
                                             ") is unavailable on this device and is bypassed."});
                continue;
            }
            if ((opts.lowLatency || opts.lowLatencyTracks.count(t.id)) && proc->latencySamples() > 0) {  // Low Latency Mode: skip what adds delay
                ++lowLatencyBypassed_;
                continue;
            }
            for (auto& lane : t.automation) {
                std::string prefix = "plugin:" + p.id + ":";
                if (lane.target.rfind(prefix, 0) == 0)
                    ts->pluginAutomation.push_back({proc.get(), lane.target.substr(prefix.size()), &lane});
            }
            ts->inserts.push_back(std::move(proc));
        }
        ts->latency = ts->instrument ? ts->instrument->latencySamples() : 0;
        for (auto& ins : ts->inserts) ts->latency += ins->latencySamples();
        if (ts->instrument)
            for (auto& lane : t.automation) {
                std::string prefix = "plugin:" + t.instrument->id + ":";
                if (lane.target.rfind(prefix, 0) == 0)
                    ts->pluginAutomation.push_back(
                        {ts->instrument.get(), lane.target.substr(prefix.size()), &lane});
            }
        tracks_.push_back(std::move(ts));
    }
    // Master effects (mastering chain). Their delay is made up by every track reading ahead.
    masterFx_.clear();
    if (!isolate)
        for (const auto& pl : project.masterInserts) {
            if (pl.bypassed) {
                if (auto proc = host.load(pl, sr, opts.maxBlock)) parked_.push_back(std::move(proc));  // (master: never isolated here)
                continue;
            }
            if (auto proc = withChannels(host.load(pl, sr, opts.maxBlock), pl.channels)) {
                // The Master Suite stays on in Low Latency mode (its 3 ms look-ahead is too small to feel).
                if (opts.lowLatency && proc->latencySamples() > 0 && pl.uid != kBuiltinMasterSuite) ++lowLatencyBypassed_;
                else masterFx_.push_back(std::move(proc));
            } else
                issues_.push_back({"", "Master effect '" + pl.name + "' is unavailable on this device and is bypassed."});
        }
    int64_t masterLatency = 0;
    for (auto& fx : masterFx_) masterLatency += fx->latencySamples();
    if (masterLatency > 0)
        for (auto& ts : tracks_) ts->latency += masterLatency;
    // Clips at another rate (or between samples) play through a windowed-sinc interpolator;
    // one table per distinct ratio.
    sincTables_.clear();
    for (auto& ts : tracks_)
        for (auto& c : ts->clips) {
            const bool exact = std::abs(c.ratio - 1.0) < 1e-12 && std::abs(c.srcOffset - std::round(c.srcOffset)) < 1e-9;
            if (exact) continue;
            auto it = std::find_if(sincTables_.begin(), sincTables_.end(),
                                   [&](const auto& t) { return std::abs(t.first - c.ratio) < 1e-9; });
            if (it == sincTables_.end()) {
                sincTables_.emplace_back(c.ratio, std::make_unique<detail::SincTable>(c.ratio));
                it = sincTables_.end() - 1;
            }
            c.sinc = it->second.get();
        }
    // Routing: outputs into buses and sends. A bus's own delay (latent effects) is made up by
    // the tracks routed into it reading further ahead.
    busOrder_.clear();
    if (!isolate) {
        // Bus-to-bus routing is fine as long as it never loops (edits refuse loops; a file
        // edited elsewhere could still have one, so loops are dropped here too: that bus goes
        // to the master instead).
        for (auto& ts : tracks_) {
            const Track& t = ts->track;
            auto okBus = [&](const std::string& id) {
                const int b = trackIndex(id);
                return b >= 0 && tracks_[static_cast<size_t>(b)]->isBus && !wouldLoop(project, t.id, id) ? b : -1;
            };
            if (const int hw = hardwareOutputPair(t.outputBusId); hw >= 0) ts->hwPair = hw;
            else if (!t.outputBusId.empty()) ts->outBus = okBus(t.outputBusId);
            for (const auto& snd : t.sends)
                if (const int b = okBus(snd.busId); b >= 0)
                    ts->sends.push_back({b, static_cast<float>(dbToGain(snd.levelDb)), snd.preFader});
            if (ts->outBus >= 0) {
                int64_t busLatency = 0;
                for (auto& ins : tracks_[static_cast<size_t>(ts->outBus)]->inserts) busLatency += ins->latencySamples();
                ts->latency += busLatency;
            }
        }
    }
    {
        int pairs = 0;
        for (const auto& ts : tracks_) pairs = std::max(pairs, ts->hwPair + 1);
        hwOut_.assign(static_cast<size_t>(pairs * 2), std::vector<float>(static_cast<size_t>(opts.maxBlock), 0.f));
    }
    // Bus order: a bus is processed once everything feeding it has been (Kahn's algorithm).
    {
        const int n = static_cast<int>(tracks_.size());
        std::vector<int> waiting(static_cast<size_t>(n), 0);
        for (int i = 0; i < n; ++i) {
            const auto& ts = *tracks_[static_cast<size_t>(i)];
            if (!ts.isBus) continue;
            if (ts.outBus >= 0) ++waiting[static_cast<size_t>(ts.outBus)];
            for (const auto& snd : ts.sends) ++waiting[static_cast<size_t>(snd.bus)];
        }
        std::vector<int> ready;
        for (int i = 0; i < n; ++i)
            if (tracks_[static_cast<size_t>(i)]->isBus && waiting[static_cast<size_t>(i)] == 0) ready.push_back(i);
        while (!ready.empty()) {
            const int i = ready.front();
            ready.erase(ready.begin());
            busOrder_.push_back(i);
            const auto& ts = *tracks_[static_cast<size_t>(i)];
            auto done = [&](int b) {
                if (--waiting[static_cast<size_t>(b)] == 0) ready.push_back(b);
            };
            if (ts.outBus >= 0) done(ts.outBus);
            for (const auto& snd : ts.sends) done(snd.bus);
        }
        for (int i = 0; i < n; ++i)  // safety: anything left (can't happen without a loop) still plays
            if (tracks_[static_cast<size_t>(i)]->isBus && std::find(busOrder_.begin(), busOrder_.end(), i) == busOrder_.end())
                busOrder_.push_back(i);
    }
    continueFrom(0);  // fresh processors: nothing to reset
}

void Engine::continueFrom(int64_t frame) {
    pos_ = frame;
    for (auto& ts : tracks_) {
        auto it = std::lower_bound(ts->events.begin(), ts->events.end(), frame + ts->latency,
                                   [](const TrackState::TimedEvent& e, int64_t f) { return e.frame < f; });
        ts->eventCursor = static_cast<size_t>(it - ts->events.begin());
    }
}

void Engine::seek(int64_t frame) {
    pos_ = frame;
    for (auto& ts : tracks_) {
        auto it = std::lower_bound(ts->events.begin(), ts->events.end(), frame + ts->latency,
                                   [](const TrackState::TimedEvent& e, int64_t f) { return e.frame < f; });
        ts->eventCursor = static_cast<size_t>(it - ts->events.begin());
        if (ts->instrument) ts->instrument->reset();
        for (auto& p : ts->inserts) p->reset();
    }
    for (auto& fx : masterFx_) fx->reset();
}

const std::string& Engine::trackId(int index) const { return tracks_[static_cast<size_t>(index)]->id; }

int Engine::trackIndex(const std::string& id) const {
    for (size_t i = 0; i < tracks_.size(); ++i)
        if (tracks_[i]->id == id) return static_cast<int>(i);
    return -1;
}

void Engine::setTrackMix(int index, double gainDb, double pan, bool muted) {
    if (index < 0 || index >= numTracks()) return;
    auto& ts = *tracks_[static_cast<size_t>(index)];
    ts.gain.store(dbToGain(gainDb));
    ts.pan.store(std::clamp(pan, -1.0, 1.0));
    ts.muted.store(muted);
}

float Engine::takePeak(int index, int channel) {
    channel = std::clamp(channel, 0, 1);
    if (index < 0) return masterPeak_[channel].exchange(0.f);
    if (index >= numTracks()) return 0.f;
    return tracks_[static_cast<size_t>(index)]->peak[channel].exchange(0.f);
}

void Engine::setLoop(int64_t startTick, int64_t endTick, bool enabled) {
    const double sr = opts_.sampleRate;
    const int64_t s = tempo_.tickToFrame(std::max<int64_t>(0, startTick), sr);
    const int64_t e = tempo_.tickToFrame(endTick, sr);
    loopStart_.store(s);
    loopEnd_.store(e);
    loopOn_.store(enabled && e > s);
}

void Engine::jumpTo(int64_t frame) {
    pos_ = frame;
    for (auto& ts : tracks_) {
        auto it = std::lower_bound(ts->events.begin(), ts->events.end(), frame + ts->latency,
                                   [](const TrackState::TimedEvent& e, int64_t f) { return e.frame < f; });
        ts->eventCursor = static_cast<size_t>(it - ts->events.begin());
        if (ts->instrument) ts->instrument->reset();  // release notes still sounding at the loop end
    }
}

void Engine::process(float* left, float* right, int frames, const float* const* inputs, int numInputs,
                     bool transportRunning, const MidiEvent* liveMidi, int numLiveMidi) {
    const detail::ScopedFlushDenormals noDenormals;
    frames = std::min(frames, opts_.maxBlock);
    for (auto& ch : hwOut_) std::fill(ch.begin(), ch.begin() + frames, 0.f);
    hwOffset_ = 0;
    const bool loop = transportRunning && loopOn_.load(std::memory_order_relaxed);
    const int64_t ls = loopStart_.load(std::memory_order_relaxed), le = loopEnd_.load(std::memory_order_relaxed);
    if (!loop || le <= ls || pos_ >= le || pos_ + frames < le) {
        processSegment(left, right, frames, inputs, numInputs, transportRunning, liveMidi, numLiveMidi);
        return;
    }
    // The block reaches the loop end: render up to it, jump back, render the rest (repeating
    // for loops shorter than a block).
    constexpr int kMaxInputs = 256;
    const float* ins[kMaxInputs];
    const int numIns = std::min(numInputs, kMaxInputs);
    for (int done = 0; done < frames;) {
        int n = frames - done;
        const bool wrap = pos_ < le && pos_ + n >= le;
        if (wrap) n = static_cast<int>(le - pos_);
        for (int c = 0; c < numIns; ++c) ins[c] = inputs && inputs[c] ? inputs[c] + done : nullptr;
        int numLive = 0;
        for (int k = 0; k < numLiveMidi && numLive < static_cast<int>(liveScratch_.size()); ++k)
            if (liveMidi[k].frameOffset >= done && liveMidi[k].frameOffset < done + n) {
                liveScratch_[static_cast<size_t>(numLive)] = liveMidi[k];
                liveScratch_[static_cast<size_t>(numLive++)].frameOffset -= done;
            }
        hwOffset_ = done;
        processSegment(left + done, right + done, n, inputs ? ins : nullptr, numIns, transportRunning,
                       liveScratch_.data(), numLive);
        done += n;
        if (wrap) jumpTo(ls);
    }
}

void Engine::processSegment(float* left, float* right, int frames, const float* const* inputs, int numInputs,
                            bool transportRunning, const MidiEvent* liveMidi, int numLiveMidi) {
    std::fill(left, left + frames, 0.f);
    std::fill(right, right + frames, 0.f);
    const int64_t blockStart = pos_, blockEnd = pos_ + frames;
    const double sr = opts_.sampleRate;
    const auto blockTick = static_cast<int64_t>(tempo_.secondsToTick(static_cast<double>(blockStart) / sr));

    for (auto& tsp : tracks_)
        if (tsp->isBus) {
            std::fill(tsp->busInL.begin(), tsp->busInL.begin() + frames, 0.f);
            std::fill(tsp->busInR.begin(), tsp->busInR.begin() + frames, 0.f);
        }
    // Tracks first (they feed the buses), then the buses in feeding order.
    const size_t nonBus = tracks_.size();
    for (size_t step = 0; step < nonBus + busOrder_.size(); ++step) {
        TrackState& ts = step < nonBus ? *tracks_[step] : *tracks_[static_cast<size_t>(busOrder_[step - nonBus])];
        if (step < nonBus && ts.isBus) continue;
        float* l = scratchL_.data();
        float* r = scratchR_.data();
        if (ts.isBus) {
            std::copy(ts.busInL.begin(), ts.busInL.begin() + frames, l);
            std::copy(ts.busInR.begin(), ts.busInR.begin() + frames, r);
        } else {
            std::fill(l, l + frames, 0.f);
            std::fill(r, r + frames, 0.f);
        }

        // Audio sources (clips or frozen render), linear-interpolated resampling. With plugin
        // latency on the track, sources are read that far ahead so the output lands on time.
        const int64_t srcStart = blockStart + ts.latency, srcEnd = blockEnd + ts.latency;
        for (auto& c : ts.clips) {
            if (!transportRunning) break;
            if (c.endFrame <= srcStart || c.startFrame >= srcEnd) continue;
            const AudioBuffer& b = *c.buf;
            const int64_t n = b.frames();
            int from = static_cast<int>(std::max<int64_t>(0, c.startFrame - srcStart));
            int to = static_cast<int>(std::min<int64_t>(frames, c.endFrame - srcStart));
            const auto g0 = static_cast<float>(c.gain);
            const int rc = std::min(1, b.channels - 1);
            // Linear fades at the clip's edges; outside them the gain is constant.
            const bool fades = c.fadeIn > 0 || c.fadeOut > 0;
            auto gainAt = [&](int i) {
                if (!fades) return g0;
                const int64_t pos = srcStart + i - c.startFrame, len = c.endFrame - c.startFrame;
                double f = 1.0;
                if (c.fadeIn > 0 && pos < c.fadeIn) f = static_cast<double>(pos) / static_cast<double>(c.fadeIn);
                if (c.fadeOut > 0 && pos >= len - c.fadeOut)
                    f = std::min(f, static_cast<double>(len - pos) / static_cast<double>(c.fadeOut));
                return g0 * static_cast<float>(std::clamp(f, 0.0, 1.0));
            };
            if (!c.sinc) {  // same rate, on whole samples: a straight copy
                const auto off = static_cast<int64_t>(std::llround(c.srcOffset)) - c.startFrame + srcStart;
                for (int i = from; i < to; ++i) {
                    const int64_t idx = off + i;
                    if (idx < 0) continue;
                    if (idx >= n) break;
                    const float g = gainAt(i);
                    l[i] += b.samples[static_cast<size_t>(idx * b.channels)] * g;
                    r[i] += b.samples[static_cast<size_t>(idx * b.channels + rc)] * g;
                }
                continue;
            }
            for (int i = from; i < to; ++i) {
                const double src = c.srcOffset + static_cast<double>(srcStart + i - c.startFrame) * c.ratio;
                if (src < 0) continue;
                if (src >= static_cast<double>(n - 1)) break;
                const float g = gainAt(i);
                l[i] += c.sinc->at(b.samples.data(), n, b.channels, 0, src) * g;
                r[i] += c.sinc->at(b.samples.data(), n, b.channels, rc, src) * g;
            }
        }

        // Live input monitoring: the input runs through the track's inserts, fader and pan,
        // so the performer hears what will be recorded (works with the transport stopped).
        if (!ts.monitor.empty() && inputs) {
            for (size_t k = 0; k < ts.monitor.size() && k < 2; ++k) {
                const int in = ts.monitor[k];
                if (in < 0 || in >= numInputs || !inputs[in]) continue;
                const bool mono = ts.monitor.size() == 1;
                for (int i = 0; i < frames; ++i) {
                    if (mono || k == 0) l[i] += inputs[in][i];
                    if (mono || k == 1) r[i] += inputs[in][i];
                }
            }
        }

        // Block-rate plugin automation.
        for (auto& pa : ts.pluginAutomation) pa.proc->setParameter(pa.param, pa.lane->valueAt(blockTick, 0.0));

        if (ts.instrument) {
            ts.blockEvents.clear();
            if (ts.releaseNotes) {  // edited while playing: let go of anything left sounding
                ts.blockEvents.push_back(MidiEvent::control(0, kCcSustain, 0));
                ts.blockEvents.push_back(MidiEvent::control(0, 123, 0));
                ts.releaseNotes = false;
            }
            while (transportRunning && ts.eventCursor < ts.events.size() &&
                   ts.events[ts.eventCursor].frame < blockEnd + ts.latency) {
                auto e = ts.events[ts.eventCursor++];
                e.ev.frameOffset = static_cast<int>(std::max<int64_t>(0, e.frame - ts.latency - blockStart));
                ts.blockEvents.push_back(e.ev);
            }
            if (ts.liveMidi && liveMidi) {
                // Merge live events in offset order (insertion sort: no allocation).
                for (int k = 0; k < numLiveMidi && k < kMaxLiveMidiPerBlock; ++k) {
                    MidiEvent ev = liveMidi[k];
                    ev.frameOffset = std::clamp(ev.frameOffset, 0, frames - 1);
                    ts.blockEvents.push_back(ev);
                    for (size_t j = ts.blockEvents.size() - 1;
                         j > 0 && ts.blockEvents[j - 1].frameOffset > ts.blockEvents[j].frameOffset; --j)
                        std::swap(ts.blockEvents[j - 1], ts.blockEvents[j]);
                }
            }
            ts.instrument->process(l, r, frames, ts.blockEvents.data(),
                                   static_cast<int>(ts.blockEvents.size()));
        }
        for (auto& p : ts.inserts) p->process(l, r, frames, nullptr, 0);

        if (ts.muted.load(std::memory_order_relaxed)) continue;
        const double faderGain = ts.gain.load(std::memory_order_relaxed);
        const double faderPan = ts.pan.load(std::memory_order_relaxed);
        double gainDb0 = ts.gainLane ? ts.gainLane->valueAt(blockTick, ts.track.gainDb) : 0;
        double gain = ts.gainLane ? dbToGain(gainDb0) : faderGain;
        double pan = ts.panLane ? ts.panLane->valueAt(blockTick, faderPan) : faderPan;
        pan = std::clamp(pan, -1.0, 1.0);
        // Constant-power pan law (-3 dB centre).
        double angle = (pan + 1.0) * kPi / 4.0;
        auto gl = static_cast<float>(gain * std::cos(angle) * std::sqrt(2.0));
        auto gr = static_cast<float>(gain * std::sin(angle) * std::sqrt(2.0));
        if (!opts_.isolateTrackPreFader.empty()) gl = gr = 1.0f;
        // Pre-fader sends take the track's sound before the fader.
        for (const auto& snd : ts.sends) {
            if (!snd.pre) continue;
            auto& bus = *tracks_[static_cast<size_t>(snd.bus)];
            for (int i = 0; i < frames; ++i) {
                bus.busInL[static_cast<size_t>(i)] += l[i] * snd.gain;
                bus.busInR[static_cast<size_t>(i)] += r[i] * snd.gain;
            }
        }
        float* outL = left;
        float* outR = right;
        if (ts.outBus >= 0) {
            outL = tracks_[static_cast<size_t>(ts.outBus)]->busInL.data();
            outR = tracks_[static_cast<size_t>(ts.outBus)]->busInR.data();
        } else if (ts.hwPair >= 0) {
            outL = hwOut_[static_cast<size_t>(ts.hwPair * 2)].data() + hwOffset_;
            outR = hwOut_[static_cast<size_t>(ts.hwPair * 2 + 1)].data() + hwOffset_;
        }
        float pl = 0, pr = 0;
        for (int i = 0; i < frames; ++i) {
            const float a = l[i] * gl, b = r[i] * gr;
            outL[i] += a;
            outR[i] += b;
            l[i] = a;  // post-fader signal, for post-fader sends
            r[i] = b;
            pl = std::max(pl, std::abs(a));
            pr = std::max(pr, std::abs(b));
        }
        for (const auto& snd : ts.sends) {
            if (snd.pre) continue;
            auto& bus = *tracks_[static_cast<size_t>(snd.bus)];
            for (int i = 0; i < frames; ++i) {
                bus.busInL[static_cast<size_t>(i)] += l[i] * snd.gain;
                bus.busInR[static_cast<size_t>(i)] += r[i] * snd.gain;
            }
        }
        if (pl > ts.peak[0].load(std::memory_order_relaxed)) ts.peak[0].store(pl, std::memory_order_relaxed);
        if (pr > ts.peak[1].load(std::memory_order_relaxed)) ts.peak[1].store(pr, std::memory_order_relaxed);
    }
    if (opts_.isolateTrackPreFader.empty()) {
        for (auto& fx : masterFx_) fx->process(left, right, frames, nullptr, 0);
        const float mg = masterGain_.load(std::memory_order_relaxed);
        float pl = 0, pr = 0;
        for (int i = 0; i < frames; ++i) {
            left[i] *= mg;
            right[i] *= mg;
            pl = std::max(pl, std::abs(left[i]));
            pr = std::max(pr, std::abs(right[i]));
        }
        if (pl > masterPeak_[0].load(std::memory_order_relaxed)) masterPeak_[0].store(pl, std::memory_order_relaxed);
        if (pr > masterPeak_[1].load(std::memory_order_relaxed)) masterPeak_[1].store(pr, std::memory_order_relaxed);
    }
    if (transportRunning) {
        const int64_t forcedUntil = clickUntil_.load(std::memory_order_relaxed);
        if (metronome_.load(std::memory_order_relaxed))
            renderClick(left, right, frames, blockStart);
        else if (blockStart < forcedUntil)  // count-in: click even when the metronome is off
            renderClick(left, right, static_cast<int>(std::min<int64_t>(frames, forcedUntil - blockStart)), blockStart);
        pos_ = blockEnd;
    }
}

void Engine::renderClick(float* left, float* right, int frames, int64_t blockStart) {
    const double sr = opts_.sampleRate;
    const int clickLen = static_cast<int>(0.03 * sr);  // 30 ms
    // Beats are time-signature beats in musical time; the tempo map places them in frames.
    const auto bt = static_cast<double>(beatTicks_);
    auto beat = static_cast<int64_t>(std::ceil(tempo_.secondsToTick(static_cast<double>(blockStart) / sr) / bt - 1e-9));
    auto frameOfBeat = [&](int64_t b) {
        return static_cast<int64_t>(std::llround(tempo_.tickToSeconds(static_cast<double>(b) * bt) * sr));
    };
    int64_t nextBeatFrame = frameOfBeat(beat);
    if (nextBeatFrame < blockStart) nextBeatFrame = frameOfBeat(++beat);
    for (int i = 0; i < frames; ++i) {
        if (blockStart + i == nextBeatFrame) {
            const bool downbeat = beat % beatsPerBar_ == 0;
            clickInc_ = (downbeat ? 1500.0 : 1000.0) / sr;
            clickPhase_ = 0;
            clickRemaining_ = clickLen;
            ++beat;
            nextBeatFrame = frameOfBeat(beat);
        }
        if (clickRemaining_ > 0) {
            const double env = static_cast<double>(clickRemaining_) / clickLen;
            const auto v = static_cast<float>(0.3 * env * env * std::sin(2 * kPi * clickPhase_));
            clickPhase_ += clickInc_;
            --clickRemaining_;
            left[i] += v;
            right[i] += v;
        }
    }
}

namespace {
AudioBuffer renderWith(const Project& p, MediaProvider& media, PluginHost& host, EngineOptions opts,
                       double tailSeconds, std::vector<EngineIssue>* issues) {
    Engine e;
    e.prepare(p, media, host, opts);
    if (issues) *issues = e.issues();
    auto total = static_cast<int64_t>(
        std::ceil((p.tickToSeconds(static_cast<double>(p.endTick())) + tailSeconds) * opts.sampleRate));
    AudioBuffer out;
    out.sampleRate = opts.sampleRate;
    out.channels = 2;
    out.samples.resize(static_cast<size_t>(total * 2));
    std::vector<float> l(static_cast<size_t>(opts.maxBlock)), r(static_cast<size_t>(opts.maxBlock));
    for (int64_t done = 0; done < total;) {
        int n = static_cast<int>(std::min<int64_t>(opts.maxBlock, total - done));
        e.process(l.data(), r.data(), n);
        for (int i = 0; i < n; ++i) {
            out.samples[static_cast<size_t>((done + i) * 2)] = l[static_cast<size_t>(i)];
            out.samples[static_cast<size_t>((done + i) * 2 + 1)] = r[static_cast<size_t>(i)];
        }
        done += n;
    }
    return out;
}
}  // namespace

AudioBuffer renderProject(const Project& p, MediaProvider& media, PluginHost& host, double sampleRate,
                          double tailSeconds, std::vector<EngineIssue>* issues) {
    EngineOptions o;
    o.sampleRate = sampleRate;
    return renderWith(p, media, host, o, tailSeconds, issues);
}

AudioBuffer renderTrackPreFader(const Project& p, const std::string& trackId, MediaProvider& media,
                                PluginHost& host, double sampleRate, double tailSeconds) {
    EngineOptions o;
    o.sampleRate = sampleRate;
    o.isolateTrackPreFader = trackId;
    return renderWith(p, media, host, o, tailSeconds, nullptr);
}

}  // namespace ynot
