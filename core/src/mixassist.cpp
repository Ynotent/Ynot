#include "ynot/mixassist.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>

#include "fft_internal.hpp"
#include "ynot/demo.hpp"
#include "ynot/drums.hpp"
#include "ynot/edit.hpp"
#include "ynot/effects.hpp"
#include "ynot/sampler.hpp"

namespace ynot {

namespace {

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool has(const std::string& s, std::initializer_list<const char*> words) {
    for (const char* w : words)
        if (s.find(w) != std::string::npos) return true;
    return false;
}

std::string fmtDb(double db) {
    char b[32];
    std::snprintf(b, sizeof b, "%+.1f dB", db);
    return b;
}

// Band energies and the strongest low frequency, from a mono mix of the track.
void spectrum(const AudioBuffer& a, TrackAnalysis& t) {
    const int N = 8192;
    const int64_t n = a.frames();
    if (n < N) return;
    const int ch = std::max(1, a.channels);
    const detail::Fft fft(N);
    std::vector<std::complex<double>> buf(static_cast<size_t>(N));
    std::array<double, 5> e{};
    std::vector<double> lowMag(static_cast<size_t>(N / 2), 0.0);
    const double binHz = a.sampleRate / N;
    const int64_t hop = std::max<int64_t>(N, n / 64);  // up to 64 windows across the track
    for (int64_t s = 0; s + N <= n; s += hop) {
        for (int i = 0; i < N; ++i) {
            double v = 0;
            for (int c = 0; c < ch; ++c) v += a.samples[static_cast<size_t>((s + i) * ch + c)];
            buf[static_cast<size_t>(i)] = v / ch * (0.5 - 0.5 * std::cos(6.283185307179586 * i / N));
        }
        fft.run(buf, false);
        for (int k = 1; k < N / 2; ++k) {
            const double f = k * binHz, p = std::norm(buf[static_cast<size_t>(k)]);
            e[f < 60 ? 0 : f < 250 ? 1 : f < 800 ? 2 : f < 3000 ? 3 : 4] += p;
            if (f >= 40 && f <= 150) lowMag[static_cast<size_t>(k)] += p;
        }
    }
    double total = 0;
    for (double v : e) total += v;
    if (total <= 0) return;
    for (size_t i = 0; i < 5; ++i) t.bandsDb[i] = 10 * std::log10(e[i] / total + 1e-12);
    const auto best = std::max_element(lowMag.begin(), lowMag.end());
    if (*best > 0) t.lowPeakHz = static_cast<double>(best - lowMag.begin()) * binHz;
}

TrackRole guessRole(const Track& t, const TrackAnalysis& a, int vocalCount) {
    const std::string n = lower(t.name);
    if (has(n, {"lead vocal", "lead vox", "main vocal", "main vox"})) return TrackRole::LeadVocal;
    if (has(n, {"vocal", "vox", "voice", "adlib", "backing", "bgv", "harmony", "choir vox", "rap", "verse", "hook"}))
        return vocalCount == 1 ? TrackRole::LeadVocal : TrackRole::Vocal;
    if (has(n, {"kick", "bd "})) return TrackRole::Kick;
    if (has(n, {"snare", "clap"})) return TrackRole::Snare;
    if (has(n, {"hat", "perc", "shaker", "tamb", "conga", "bongo", "cowbell", "ride", "cymbal"})) return TrackRole::Percussion;
    if (has(n, {"808", "bass", "sub"})) return TrackRole::Bass;
    if (has(n, {"drum", "beat", "break", "kit"})) return TrackRole::Drums;
    if (has(n, {"key", "piano", "rhodes", "organ", "ep ", "chord"})) return TrackRole::Keys;
    if (has(n, {"gtr", "guitar"})) return TrackRole::Guitar;
    if (has(n, {"pad", "string", "choir", "atmos", "ambient"})) return TrackRole::Pad;
    if (has(n, {"lead", "synth", "pluck", "bell", "melody", "arp"})) return TrackRole::Lead;
    if (has(n, {"fx", "riser", "sweep", "impact", "noise"})) return TrackRole::Fx;
    if (t.instrument && t.instrument->format == PluginFormat::Builtin) {
        if (t.instrument->uid == kBuiltinDrums) return TrackRole::Drums;
        if (t.instrument->uid == kBuiltinSampler && t.instrument->params.getString("mode", "chop") == "chop") return TrackRole::Drums;
    }
    for (const auto& c : t.midiClips)
        if (c.steps) return TrackRole::Drums;
    // From the sound: mostly lows = bass; very punchy and broadband = drums.
    if (a.bandsDb[0] > -4 || (a.bandsDb[1] > -2.5 && a.bandsDb[4] < -15)) return TrackRole::Bass;
    if (a.crestDb > 18 && a.bandsDb[4] > -12) return TrackRole::Drums;
    return TrackRole::Other;
}

bool isAssistant(const PluginInstance& p) { return p.params.getBool("assistant", false); }

// Loudness of each role relative to the lead, by style (LU).
double targetOffset(TrackRole r, MixStyle s) {
    double v = 0;
    switch (r) {
        case TrackRole::LeadVocal: v = 0; break;
        case TrackRole::Vocal: v = -5; break;
        case TrackRole::Drums: v = -1; break;
        case TrackRole::Kick: v = -3; break;
        case TrackRole::Snare: v = -4; break;
        case TrackRole::Percussion: v = -11; break;
        case TrackRole::Bass: v = -4; break;
        case TrackRole::Keys: v = -7; break;
        case TrackRole::Guitar: v = -6; break;
        case TrackRole::Pad: v = -10; break;
        case TrackRole::Lead: v = -4; break;
        case TrackRole::Fx: v = -12; break;
        case TrackRole::Other: v = -7; break;
    }
    const bool vocal = r == TrackRole::LeadVocal || r == TrackRole::Vocal;
    const bool drums = r == TrackRole::Drums || r == TrackRole::Kick || r == TrackRole::Snare || r == TrackRole::Percussion;
    switch (s) {
        case MixStyle::Balanced: break;
        case MixStyle::VocalForward: v += vocal ? 0 : -2; break;
        case MixStyle::Punchy: v += drums ? 2 : r == TrackRole::Bass ? 1 : r == TrackRole::Pad ? -2 : 0; break;
        case MixStyle::Warm: v += r == TrackRole::Bass || r == TrackRole::Keys ? 1 : 0; break;
    }
    return v;
}

double highpassFor(TrackRole r) {
    switch (r) {
        case TrackRole::LeadVocal:
        case TrackRole::Vocal: return 90;
        case TrackRole::Guitar: return 90;
        case TrackRole::Keys: return 70;
        case TrackRole::Pad: return 150;
        case TrackRole::Lead: return 120;
        case TrackRole::Percussion: return 300;
        case TrackRole::Snare: return 80;
        case TrackRole::Fx: return 150;
        case TrackRole::Bass: return 28;
        case TrackRole::Kick:
        case TrackRole::Drums: return 28;
        case TrackRole::Other: return 50;
    }
    return 0;
}

double panWidth(TrackRole r) {
    switch (r) {
        case TrackRole::Guitar: return 0.55;
        case TrackRole::Keys: return 0.3;
        case TrackRole::Pad: return 0.4;
        case TrackRole::Percussion: return 0.35;
        case TrackRole::Vocal: return 0.4;
        case TrackRole::Lead: return 0.2;
        case TrackRole::Fx: return 0.5;
        case TrackRole::Other: return 0.25;
        default: return 0;  // lead vocal, bass, kick, snare, drums: centre
    }
}

double sendLevel(TrackRole r) {
    switch (r) {
        case TrackRole::LeadVocal: return -14;
        case TrackRole::Vocal: return -12;
        case TrackRole::Keys: return -16;
        case TrackRole::Guitar: return -18;
        case TrackRole::Pad: return -12;
        case TrackRole::Lead: return -16;
        case TrackRole::Snare: return -18;
        case TrackRole::Percussion: return -20;
        case TrackRole::Fx: return -14;
        case TrackRole::Other: return -18;
        default: return 1;  // none: bass, kick and full drums stay dry
    }
}

}  // namespace

const char* roleName(TrackRole r) {
    switch (r) {
        case TrackRole::LeadVocal: return "Lead vocal";
        case TrackRole::Vocal: return "Vocal";
        case TrackRole::Drums: return "Drums";
        case TrackRole::Kick: return "Kick";
        case TrackRole::Snare: return "Snare";
        case TrackRole::Percussion: return "Percussion";
        case TrackRole::Bass: return "Bass";
        case TrackRole::Keys: return "Keys";
        case TrackRole::Guitar: return "Guitar";
        case TrackRole::Pad: return "Pad";
        case TrackRole::Lead: return "Lead";
        case TrackRole::Fx: return "FX";
        case TrackRole::Other: return "Other";
    }
    return "";
}

const char* mixStyleName(MixStyle s) {
    switch (s) {
        case MixStyle::Balanced: return "Balanced";
        case MixStyle::VocalForward: return "Vocal forward";
        case MixStyle::Punchy: return "Punchy";
        case MixStyle::Warm: return "Warm";
    }
    return "";
}

std::vector<TrackAnalysis> analyzeTracks(const Project& p, MediaProvider& media, PluginHost& host, double sr) {
    std::vector<TrackAnalysis> out;
    int vocalNames = 0;
    for (const auto& t : p.tracks)
        if (t.kind != TrackKind::Bus && has(lower(t.name), {"vocal", "vox", "voice", "rap", "adlib", "backing", "bgv", "harmony", "hook"}))
            ++vocalNames;
    for (const auto* t : p.orderedTracks()) {
        if (t->kind == TrackKind::Bus) continue;
        TrackAnalysis a;
        a.trackId = t->id;
        a.name = t->name;
        // The assistant's own EQ/compressor are left out, so it hears the raw track.
        Project q = p;
        Track* qt = q.findTrack(t->id);
        qt->inserts.erase(std::remove_if(qt->inserts.begin(), qt->inserts.end(), isAssistant), qt->inserts.end());
        const auto audio = renderTrackPreFader(q, t->id, media, host, sr, 0.5);
        const auto loud = measureLoudness(audio);
        a.loudnessLufs = loud.integratedLufs;
        a.peakDb = loud.samplePeakDb;
        a.silent = loud.integratedLufs <= -69;
        a.crestDb = a.silent ? 0 : loud.samplePeakDb - loud.integratedLufs;
        spectrum(audio, a);
        a.role = guessRole(*t, a, vocalNames);
        out.push_back(a);
    }
    return out;
}

MixPlan suggestMix(const Project& p, const std::vector<TrackAnalysis>& tracks, MixStyle style) {
    MixPlan plan;
    plan.tracks = tracks;
    std::vector<const TrackAnalysis*> live;
    for (const auto& t : tracks)
        if (!t.silent) live.push_back(&t);
    if (live.empty()) {
        plan.summary = "Nothing to mix yet: no track makes sound.";
        return plan;
    }
    // The lead sits at -18 LUFS (pre-master headroom); everything else relative to it.
    constexpr double kLead = -18;
    for (const auto* a : live) {
        const Track* t = p.findTrack(a->trackId);
        if (!t) continue;
        const double want = std::clamp(kLead + targetOffset(a->role, style) - a->loudnessLufs, -30.0, 12.0);
        if (std::abs(want - t->gainDb) >= 1.0) {
            MixAction m;
            m.kind = MixAction::Kind::Gain;
            m.trackId = t->id;
            m.title = t->name + ": volume " + fmtDb(want - t->gainDb);
            m.reason = std::string("Balances the ") + roleName(a->role) + " against the rest of the mix (" +
                       mixStyleName(style) + ").";
            m.payload["gainDb"] = want;
            plan.actions.push_back(m);
        }
    }
    // Panning: centre the anchors, spread the rest alternately left and right.
    std::map<TrackRole, int> perRole;
    int side = 0;
    for (const auto* a : live) {
        const Track* t = p.findTrack(a->trackId);
        const double w = panWidth(a->role);
        if (!t || w <= 0 || std::abs(t->pan) > 0.05) continue;  // never undo the user's own panning
        const int k = perRole[a->role]++;
        const double pan = ((side++ % 2) ? 1 : -1) * std::min(0.8, w + 0.1 * (k / 2));
        MixAction m;
        m.kind = MixAction::Kind::Pan;
        m.trackId = t->id;
        m.title = t->name + ": pan " + std::to_string(static_cast<int>(std::lround(std::abs(pan) * 100))) + (pan < 0 ? " L" : " R");
        m.reason = "Spreads the mix so the centre stays clear for the vocal, bass and drums.";
        m.payload["pan"] = pan;
        plan.actions.push_back(m);
    }
    // Bass vs kick: where both are strong at the same low frequency, dip the bass there.
    double kickHz = 0;
    for (const auto* a : live)
        if ((a->role == TrackRole::Kick || a->role == TrackRole::Drums) && a->lowPeakHz > 0) kickHz = a->lowPeakHz;
    // EQ and compression.
    for (const auto* a : live) {
        const Track* t = p.findTrack(a->trackId);
        if (!t) continue;
        Json eq = Json::object();
        std::vector<std::string> why;
        const double hp = highpassFor(a->role);
        if (hp > 0 && a->role != TrackRole::Bass && a->role != TrackRole::Kick && a->role != TrackRole::Drums) {
            eq["hpHz"] = hp;
            why.push_back("cuts rumble below " + std::to_string(static_cast<int>(hp)) + " Hz");
        } else if (hp > 0) {
            eq["hpHz"] = hp;
            why.push_back("removes sub-sonic rumble");
        }
        const bool bassy = a->role == TrackRole::Bass || a->role == TrackRole::Kick || a->role == TrackRole::Drums;
        if (a->role == TrackRole::Bass && kickHz > 0 && std::abs(a->lowPeakHz - kickHz) < 25) {
            eq["peak1Hz"] = kickHz;
            eq["peak1Db"] = -3.0;
            eq["peak1Q"] = 1.4;
            why.push_back("makes room for the kick at " + std::to_string(static_cast<int>(kickHz)) + " Hz");
        } else if (!bassy && a->bandsDb[2] > -5) {
            eq["peak1Hz"] = 350.0;
            eq["peak1Db"] = -3.0;
            eq["peak1Q"] = 1.2;
            why.push_back("clears low-mid mud around 350 Hz");
        }
        if (a->role == TrackRole::LeadVocal || a->role == TrackRole::Vocal) {
            if (a->bandsDb[4] < -14) {
                eq["peak2Hz"] = 3500.0;
                eq["peak2Db"] = 2.5;
                eq["peak2Q"] = 0.9;
                why.push_back("adds presence so the words cut through");
            } else if (a->bandsDb[4] > -5) {
                eq["peak2Hz"] = 4500.0;
                eq["peak2Db"] = -2.5;
                eq["peak2Q"] = 1.5;
                why.push_back("softens harshness");
            }
        }
        if (style == MixStyle::Warm && !bassy) {
            eq["highShelfHz"] = 9000.0;
            eq["highShelfDb"] = -1.5;
            why.push_back("a little warmer on top");
        }
        if (style == MixStyle::Punchy && (a->role == TrackRole::Kick || a->role == TrackRole::Drums)) {
            eq["peak2Hz"] = 4000.0;
            eq["peak2Db"] = 2.0;
            eq["peak2Q"] = 1.0;
            why.push_back("more attack");
        }
        if (!why.empty()) {
            MixAction m;
            m.kind = MixAction::Kind::Eq;
            m.trackId = t->id;
            m.title = t->name + ": clean-up EQ";
            for (size_t i = 0; i < why.size(); ++i) m.reason += (i ? ", " : "") + why[i];
            m.reason[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(m.reason[0])));
            m.reason += ".";
            m.payload = eq;
            plan.actions.push_back(m);
        }
        Json comp = Json::object();
        std::string compWhy;
        if (a->role == TrackRole::LeadVocal || a->role == TrackRole::Vocal) {
            comp["thresholdDb"] = a->loudnessLufs + 4;
            comp["ratio"] = 3.0;
            comp["attackMs"] = 5.0;
            comp["releaseMs"] = 80.0;
            comp["makeupDb"] = 2.0;
            compWhy = "Evens out the vocal so quiet words stay audible.";
        } else if (a->role == TrackRole::Bass) {
            comp["thresholdDb"] = a->loudnessLufs + 3;
            comp["ratio"] = 4.0;
            comp["attackMs"] = 15.0;
            comp["releaseMs"] = 120.0;
            comp["makeupDb"] = 1.5;
            compWhy = "Keeps the bass steady under the whole song.";
        } else if ((a->role == TrackRole::Drums || a->role == TrackRole::Snare) && a->crestDb > 14) {
            comp["thresholdDb"] = a->loudnessLufs + 6;
            comp["ratio"] = 2.5;
            comp["attackMs"] = 20.0;  // lets the hit through, then holds the body
            comp["releaseMs"] = 100.0;
            comp["makeupDb"] = 1.0;
            compWhy = "Adds punch: the hit comes through, the tail is held in.";
        }
        if (!compWhy.empty()) {
            MixAction m;
            m.kind = MixAction::Kind::Compressor;
            m.trackId = t->id;
            m.title = t->name + ": compressor";
            m.reason = compWhy;
            m.payload = comp;
            plan.actions.push_back(m);
        }
    }
    // Reverb: an existing reverb return, or a new one.
    std::string reverbBus;
    for (const auto& t : p.tracks)
        if (t.kind == TrackKind::Bus)
            for (const auto& fx : t.inserts)
                if (fx.uid == kBuiltinReverb) reverbBus = t.id;
    for (const auto* a : live) {
        const Track* t = p.findTrack(a->trackId);
        const double lvl = sendLevel(a->role);
        if (!t || lvl > 0) continue;
        bool already = false;
        for (const auto& s : t->sends) already |= s.busId == reverbBus && !reverbBus.empty();
        if (already) continue;
        MixAction m;
        m.kind = MixAction::Kind::Send;
        m.trackId = t->id;
        m.title = t->name + ": reverb send " + std::to_string(static_cast<int>(lvl)) + " dB";
        m.reason = reverbBus.empty() ? "Puts it in a shared space (adds a Reverb return)." : "Puts it in the same space as the rest.";
        m.payload["busId"] = reverbBus.empty() ? std::string("new-reverb") : reverbBus;
        m.payload["levelDb"] = lvl;
        plan.actions.push_back(m);
    }
    int counts[13] = {};
    for (const auto* a : live) ++counts[static_cast<int>(a->role)];
    plan.summary = std::to_string(live.size()) + " tracks heard; " + std::to_string(plan.actions.size()) + " suggestions (" +
                   mixStyleName(style) + ").";
    return plan;
}

void applyMixActions(Project& p, const std::vector<MixAction>& actions) {
    std::string newReverb;
    auto replaceAssistantInsert = [&](Track& t, const char* uid, const char* name, Json params, size_t position) {
        params["assistant"] = true;
        for (auto& fx : t.inserts)
            if (fx.uid == uid && isAssistant(fx)) {
                fx.params = params;
                return;
            }
        PluginInstance fx = makeBuiltin(uid, name);
        fx.params = params;
        t.inserts.insert(t.inserts.begin() + static_cast<long>(std::min(position, t.inserts.size())), fx);
    };
    for (const auto& a : actions) {
        Track* t = p.findTrack(a.trackId);
        if (!t) continue;
        switch (a.kind) {
            case MixAction::Kind::Gain: t->gainDb = std::clamp(a.payload.getNumber("gainDb", t->gainDb), -96.0, 12.0); break;
            case MixAction::Kind::Pan: t->pan = std::clamp(a.payload.getNumber("pan", t->pan), -1.0, 1.0); break;
            case MixAction::Kind::Eq: replaceAssistantInsert(*t, kBuiltinEq, "Ynot EQ (assistant)", a.payload, 0); break;
            case MixAction::Kind::Compressor: {
                size_t after = 0;  // right after the assistant EQ, if there is one
                for (size_t i = 0; i < t->inserts.size(); ++i)
                    if (t->inserts[i].uid == kBuiltinEq && isAssistant(t->inserts[i])) after = i + 1;
                replaceAssistantInsert(*t, kBuiltinCompressor, "Ynot Compressor (assistant)", a.payload, after);
                break;
            }
            case MixAction::Kind::Send: {
                std::string bus = a.payload.getString("busId", "");
                if (bus == "new-reverb") {
                    if (newReverb.empty()) newReverb = addEffectReturn(p, kBuiltinReverb);
                    bus = newReverb;
                    t = p.findTrack(a.trackId);  // tracks may have moved in memory
                }
                setSend(p, a.trackId, bus, a.payload.getNumber("levelDb", -14));
                break;
            }
        }
    }
}

MasterTargetInfo masterTargetInfo(MasterTarget t) {
    switch (t) {
        case MasterTarget::Streaming: return {"Streaming (Spotify, Apple Music, YouTube)", -14, -1};
        case MasterTarget::Loud: return {"Loud (club, competitive)", -9, -1};
        case MasterTarget::Dynamic: return {"Dynamic (acoustic, film, classical)", -18, -1};
    }
    return {"", -14, -1};
}

MasterResult masterSong(Project& p, MediaProvider& media, PluginHost& host, double sr, MasterTarget target) {
    MasterResult res;
    const auto info = masterTargetInfo(target);
    // Start from the user's own master effects only.
    p.masterInserts.erase(std::remove_if(p.masterInserts.begin(), p.masterInserts.end(), isAssistant), p.masterInserts.end());
    const auto mix = renderProject(p, media, host, sr, 1.0);
    res.before = measureLoudness(mix);
    if (res.before.integratedLufs <= -69) {
        res.notes.push_back("The song is silent, so there's nothing to master yet.");
        return res;
    }
    TrackAnalysis tone;
    spectrum(mix, tone);
    // Tone: gentle shelves toward a balanced curve.
    Json eq = Json::object();
    eq["assistant"] = true;
    const double lows = 10 * std::log10(std::pow(10.0, tone.bandsDb[0] / 10) + std::pow(10.0, tone.bandsDb[1] / 10));
    if (lows > -2.5) {
        eq["lowShelfHz"] = 110.0;
        eq["lowShelfDb"] = -1.5;
        res.notes.push_back("Low end a little heavy: -1.5 dB below 110 Hz.");
    } else if (lows < -9) {
        eq["lowShelfHz"] = 110.0;
        eq["lowShelfDb"] = 1.5;
        res.notes.push_back("Low end a little light: +1.5 dB below 110 Hz.");
    }
    if (tone.bandsDb[4] < -16) {
        eq["highShelfHz"] = 9000.0;
        eq["highShelfDb"] = 2.0;
        res.notes.push_back("Top end a little dull: +2 dB of air above 9 kHz.");
    } else if (tone.bandsDb[4] > -6) {
        eq["highShelfHz"] = 9000.0;
        eq["highShelfDb"] = -1.5;
        res.notes.push_back("Top end a little bright: -1.5 dB above 9 kHz.");
    }
    eq["hpHz"] = 25.0;
    PluginInstance eqFx = makeBuiltin(kBuiltinEq, "Ynot EQ (mastering)");
    eqFx.params = eq;
    // Glue: gentle compression that starts working around the loud parts.
    PluginInstance glue = makeBuiltin(kBuiltinCompressor, "Ynot Compressor (glue)");
    glue.params["assistant"] = true;
    glue.params["thresholdDb"] = res.before.shortTermMaxLufs + 2;
    glue.params["ratio"] = 2.0;
    glue.params["attackMs"] = 30.0;
    glue.params["releaseMs"] = 150.0;
    glue.params["kneeDb"] = 6.0;
    res.notes.push_back("Gentle glue compression (2:1) to hold the mix together.");
    PluginInstance lim = makeBuiltin(kBuiltinLimiter, "Ynot Limiter (mastering)");
    lim.params["assistant"] = true;
    lim.params["ceilingDb"] = info.ceilingDb;
    lim.params["releaseMs"] = 80.0;
    double drive = info.lufs - res.before.integratedLufs;  // first guess
    const size_t userCount = p.masterInserts.size();
    for (int pass = 0; pass < 5; ++pass) {
        lim.params["inputDb"] = std::clamp(drive, -24.0, 24.0);
        p.masterInserts.resize(userCount);
        p.masterInserts.push_back(eqFx);
        p.masterInserts.push_back(glue);
        p.masterInserts.push_back(lim);
        res.after = measureLoudness(renderProject(p, media, host, sr, 1.0));
        const double miss = info.lufs - res.after.integratedLufs;
        if (std::abs(miss) <= 0.5) {
            res.reachedTarget = true;
            break;
        }
        drive += miss;
    }
    char b[200];
    std::snprintf(b, sizeof b, "Limiter at %.1f dBTP; loudness %.1f -> %.1f LUFS (target %.0f), true peak %.1f dBTP.",
                  info.ceilingDb, res.before.integratedLufs, res.after.integratedLufs, info.lufs, res.after.truePeakDb);
    res.notes.push_back(b);
    if (!res.reachedTarget)
        res.notes.push_back(drive > 12 ? "Couldn't get that loud without crushing the mix: turn the tracks up first."
                                       : "Close to the target, but not within half a LU.");
    return res;
}

}  // namespace ynot
