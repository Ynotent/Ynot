#include "ynot/ai_music.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>

#include "ynot/edit.hpp"

namespace ynot {
namespace {

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string trim(const std::string& s) {
    const auto a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}
double pct(double v) { return std::clamp(v, 0.0, 100.0) / 100.0; }
bool turbo(const std::string& model) { return model.find("turbo") != std::string::npos; }

// Strength of the source's influence for a cover: the reference slider, raised when the user
// asks to keep its melody, chords or rhythm.
double coverStrength(const AiMusicRequest& r) {
    double s = pct(r.referenceInfluence);
    if (r.task == AiTask::Remix) s = 0.15 + 0.5 * s;
    if (r.keepMelody || r.keepChords) s = std::max(s, 0.75);
    if (r.keepRhythm) s = std::max(s, 0.65);
    if (r.keepMelody && r.keepChords && r.keepRhythm) s = std::max(s, 0.9);
    return std::clamp(s, 0.05, 1.0);
}

std::string caption(const AiMusicRequest& r) {
    std::string c = trim(r.prompt);
    std::vector<std::string> keep;
    if (r.keepMelody) keep.push_back("the original melody");
    if (r.keepChords) keep.push_back("the original chord progression");
    if (r.keepRhythm) keep.push_back("the original rhythm and groove");
    if (r.keepVocals) keep.push_back("the original vocals");
    if (!keep.empty()) {
        std::string k;
        for (size_t i = 0; i < keep.size(); ++i) k += (i ? (i + 1 == keep.size() ? " and " : ", ") : "") + keep[i];
        c += (c.empty() ? "Keep " : ". Keep ") + k;
    }
    if (!trim(r.exclude).empty()) c += (c.empty() ? "No " : ". No ") + trim(r.exclude);
    if (c.size() > 512) c.resize(512);
    return c;
}

void common(Json& b, const AiMusicRequest& r, const std::string& model) {
    b["model"] = model;
    b["lm_backend"] = r.lmBackend;
    b["audio_format"] = std::string("wav");
    b["batch_size"] = static_cast<int64_t>(std::clamp(r.variations, 1, 4));
    b["use_random_seed"] = r.seed < 0;
    if (r.seed >= 0) b["seed"] = static_cast<int64_t>(r.seed);
    b["vocal_language"] = std::string("en");
    const bool t = turbo(model);
    b["inference_steps"] = static_cast<int64_t>(t ? (r.quality ? 8 : 6) : (r.quality ? 50 : 32));
    if (t) b["shift"] = 3.0;
    b["guidance_scale"] = 3.0 + 9.0 * pct(r.promptInfluence);
    b["lm_cfg_scale"] = 1.5 + 2.5 * pct(r.promptInfluence);
    b["lm_temperature"] = 0.55 + 0.8 * pct(r.creativity);
    b["infer_method"] = std::string(r.creativity >= 60 ? "sde" : "ode");
    b["lm_negative_prompt"] = trim(r.exclude).empty() ? std::string("NO USER INPUT") : trim(r.exclude);
    if (r.lockTempoKey) {
        if (r.bpm > 0) b["bpm"] = static_cast<int64_t>(std::clamp(std::lround(r.bpm), 30L, 300L));
        if (!r.key.empty()) b["key_scale"] = r.key;
    }
}

}  // namespace

const char* aiTaskName(AiTask t) {
    switch (t) {
        case AiTask::Song: return "Song (with vocals)";
        case AiTask::Instrumental: return "Instrumental";
        case AiTask::VocalsOnly: return "Vocals only";
        case AiTask::Instrument: return "One instrument";
        case AiTask::Reconstruct: return "Reconstruct (new performance)";
        case AiTask::Regenerate: return "Regenerate section";
        case AiTask::Extend: return "Extend";
        case AiTask::Remix: return "Remix";
    }
    return "";
}

const std::vector<AiTrackType>& aiTrackTypes() {
    static const std::vector<AiTrackType> t = {
        {"vocals", "Lead vocals"},  {"backing_vocals", "Background vocals"}, {"drums", "Drums"},
        {"bass", "Bass and 808s"},  {"percussion", "Percussion"},            {"keyboard", "Piano and keyboards"},
        {"synth", "Synthesizers"},  {"guitar", "Guitar"},                    {"strings", "Strings"},
        {"brass", "Brass"},         {"woodwinds", "Woodwinds"},              {"fx", "Effects and other"}};
    return t;
}

const std::vector<AiTrackType>& exactStemTypes() {
    static const std::vector<AiTrackType> t = {{"vocals", "Vocals"}, {"drums", "Drums"}, {"bass", "Bass and 808s"},
                                               {"guitar", "Guitar"}, {"piano", "Piano and keys"},
                                               {"other", "Other instruments and effects"}};
    return t;
}

std::string aiModelFor(AiTask t) { return t == AiTask::Instrument ? kAiBaseModel : kAiTurboModel; }

std::string aiFormatLyrics(const std::string& lyrics) {
    static const std::vector<std::pair<std::string, std::string>> names = {
        {"pre-chorus", "Pre-Chorus"}, {"pre chorus", "Pre-Chorus"}, {"prechorus", "Pre-Chorus"}, {"chorus", "Chorus"},
        {"hook", "Chorus"},           {"refrain", "Chorus"},        {"verse", "Verse"},          {"bridge", "Bridge"},
        {"outro", "Outro"},           {"intro", "Intro"},           {"interlude", "Interlude"},  {"breakdown", "Breakdown"},
        {"drop", "Drop"},             {"post-chorus", "Post-Chorus"}};
    std::string out, line;
    auto flush = [&](const std::string& raw) {
        std::string t = trim(raw);
        std::string core = t;
        if (!core.empty() && (core.front() == '[' || core.front() == '{')) core = core.substr(1);
        while (!core.empty() && (core.back() == ']' || core.back() == '}' || core.back() == ':')) core.pop_back();
        core = trim(core);
        const auto lc = lower(core);
        for (const auto& [k, v] : names) {
            if (lc.rfind(k, 0) != 0) continue;
            const std::string rest = trim(core.substr(k.size()));
            // "Verse 2", "Chorus x2", "Hook (repeat)" are headers; "Verse of my life" is a lyric.
            const bool header = rest.empty() || std::isdigit(static_cast<unsigned char>(rest[0])) || rest[0] == '(' ||
                                lower(rest).rfind("x", 0) == 0 || t.back() == ':' || t.front() == '[';
            if (!header || rest.size() > 12) break;
            t = "[" + v + (rest.empty() || rest[0] == '(' || lower(rest).rfind("x", 0) == 0 ? "" : " " + rest) + "]";
            break;
        }
        out += t + "\n";
    };
    for (char c : lyrics) {
        if (c == '\n') {
            flush(line);
            line.clear();
        } else {
            line += c;
        }
    }
    if (!line.empty()) flush(line);
    while (!out.empty() && out.back() == '\n') out.pop_back();
    if (out.size() > 4096) out.resize(4096);
    return out;
}

Json aiTaskBody(const AiMusicRequest& r) {
    Json b = Json::object();
    const std::string model = aiModelFor(r.task);
    common(b, r, model);
    const std::string cap = caption(r);
    b["prompt"] = cap;
    const std::string lyr = aiFormatLyrics(r.lyrics);
    switch (r.task) {
        case AiTask::Song:
        case AiTask::VocalsOnly:
        case AiTask::Instrumental: {
            b["task_type"] = std::string("text2music");
            b["thinking"] = true;
            b["audio_duration"] = std::clamp(r.seconds, 10.0, 600.0);
            if (r.task == AiTask::Instrumental) {
                b["lyrics"] = std::string("[Instrumental]");
                b["instrumental"] = true;
            } else if (lyr.empty()) {  // the engine writes lyrics for the description
                b["sample_mode"] = true;
                b["sample_query"] = cap;
            } else {
                b["lyrics"] = lyr;
            }
            if (!r.sourcePath.empty() && r.referenceInfluence > 0) {
                b["reference_audio_path"] = r.sourcePath;
                b["audio_cover_strength"] = pct(r.referenceInfluence);
            }
            break;
        }
        case AiTask::Instrument:
            b["task_type"] = std::string("lego");
            b["src_audio_path"] = r.sourcePath;
            b["instruction"] = "Generate the " + r.instrument + " track based on the audio context:";
            b["repainting_start"] = 0.0;
            b["repainting_end"] = -1.0;
            b["thinking"] = true;
            break;
        case AiTask::Reconstruct:
        case AiTask::Remix:
            b["task_type"] = std::string("cover");
            b["src_audio_path"] = r.sourcePath;
            b["audio_cover_strength"] = coverStrength(r);
            if (!lyr.empty()) b["lyrics"] = lyr;
            break;
        case AiTask::Regenerate:
        case AiTask::Extend:
            b["task_type"] = std::string("repaint");
            b["src_audio_path"] = r.sourcePath;
            b["repainting_start"] = std::max(0.0, r.regionStart);
            b["repainting_end"] = r.task == AiTask::Extend ? -1.0 : r.regionEnd;
            b["chunk_mask_mode"] = std::string("explicit");
            if (!lyr.empty()) b["lyrics"] = lyr;
            break;
    }
    return b;
}

Json aiExtractBody(const std::string& trackId, const std::string& sourcePath, const std::string& lmBackend) {
    Json b = Json::object();
    b["lm_backend"] = lmBackend;
    b["model"] = std::string(kAiBaseModel);
    b["task_type"] = std::string("extract");
    b["src_audio_path"] = sourcePath;
    b["instruction"] = "Extract the " + trackId + " track from the audio:";
    b["audio_format"] = std::string("wav");
    b["batch_size"] = static_cast<int64_t>(1);
    b["inference_steps"] = static_cast<int64_t>(50);
    b["use_random_seed"] = false;
    b["seed"] = static_cast<int64_t>(42);
    return b;
}

Json aiAccompanimentBody(const AiMusicRequest& r, const std::string& vocalsPath) {
    Json b = Json::object();
    common(b, r, kAiBaseModel);
    b["task_type"] = std::string("complete");
    b["src_audio_path"] = vocalsPath;
    std::string parts = "drums, bass, keyboard, guitar, synth";
    b["instruction"] = "Complete the input track with " + parts + ":";
    b["prompt"] = caption(r);
    b["thinking"] = true;
    return b;
}

std::string aiRefusalReason(const std::string& body) {
    try {
        const auto j = Json::parse(body);
        if (const auto* d = j.find("detail")) {
            if (d->isString()) return d->asString();
            return d->dump();
        }
        if (const auto* e = j.find("error"); e && e->isString()) return e->asString();
    } catch (...) {
    }
    return body.substr(0, 300);
}

Json aiWithoutPlanning(Json b) {
    b["thinking"] = false;
    b.erase("sample_mode");
    b.erase("sample_query");
    b["use_cot_caption"] = false;
    b["use_cot_language"] = false;
    return b;
}

std::string aiParseTaskId(const std::string& body) {
    try {
        const auto j = Json::parse(body);
        if (const auto* d = j.find("data"); d && d->isObject()) return d->getString("task_id", "");
    } catch (...) {
    }
    return {};
}

AiTaskStatus aiParseQueryResult(const std::string& body, const std::string& taskId) {
    AiTaskStatus st;
    try {
        const auto j = Json::parse(body);
        const auto* d = j.find("data");
        if (!d || !d->isArray()) {
            st.status = 2;
            st.error = j.getString("error", "The AI engine sent an unexpected reply.");
            return st;
        }
        for (const auto& item : d->asArray()) {
            if (!item.isObject() || item.getString("task_id", "") != taskId) continue;
            st.status = static_cast<int>(item.getInt("status", 0));
            Json res;
            if (const auto* rr = item.find("result")) {
                if (rr->isString() && !rr->asString().empty()) res = Json::parse(rr->asString());
                else res = *rr;
            }
            if (res.isArray()) {
                for (const auto& a : res.asArray()) {
                    if (!a.isObject()) continue;
                    const auto f = a.getString("file", "");
                    if (!f.empty()) st.files.push_back(f);
                    if (const auto* m = a.find("metas"); m && m->isObject()) {
                        st.bpm = m->getNumber("bpm", st.bpm);
                        st.key = m->getString("keyscale", st.key);
                    }
                    if (st.error.empty()) st.error = a.getString("error", "");
                }
            }
            if (st.status == 2 && st.error.empty()) st.error = item.getString("error", "The AI engine couldn't make this one.");
            if (st.status == 1 && st.files.empty()) {
                st.status = 2;
                st.error = "The AI engine finished but returned no audio.";
            }
            return st;
        }
    } catch (const std::exception& e) {
        st.status = 2;
        st.error = std::string("Couldn't read the AI engine's reply: ") + e.what();
        return st;
    }
    return st;  // not listed yet: still running
}

std::string aiEngineCodeDir(const std::string& engineDir) { return engineDir + "/ACE-Step-1.5-main"; }
std::string aiEnginePython(const std::string& engineDir) { return aiEngineCodeDir(engineDir) + "/.venv/bin/python"; }
bool aiEngineInstalledAt(const std::string& engineDir) {
    std::error_code ec;
    return std::filesystem::exists(aiEnginePython(engineDir), ec) &&
           std::filesystem::exists(engineDir + "/.ynot-setup-done", ec);
}

std::vector<ToolCommand> aiSetupCommands(const std::string& uv, const std::string& engineDir) {
    const std::string code = aiEngineCodeDir(engineDir), py = aiEnginePython(engineDir), zip = engineDir + "/ace-step.zip";
    const std::vector<std::pair<std::string, std::string>> env = {{"UV_PYTHON_PREFERENCE", "only-managed"}};
    std::vector<ToolCommand> c;
    c.push_back({"Checking the internet connection", {"/usr/bin/curl", "-sSfI", "--max-time", "20", "https://huggingface.co"}, {}, {}});
    c.push_back({"Downloading the ACE-Step 1.5 music engine (open source, MIT)",
                 {"/usr/bin/curl", "-L", "--fail", "-o", zip, "https://github.com/ACE-Step/ACE-Step-1.5/archive/refs/heads/main.zip"},
                 {},
                 {}});
    c.push_back({"Unpacking the engine", {"/usr/bin/unzip", "-q", "-o", zip, "-d", engineDir}, {}, {}});
    c.push_back({"Installing the engine's Python and libraries (a few minutes)", {uv, "sync"}, env, code});
    c.push_back({"Adding the stem separator (Demucs, MIT)", {uv, "pip", "install", "--python", py, "demucs==4.1.0", "soundfile"}, env, code});
    c.push_back({"Downloading the stem separator's model (once)",
                 {py, "-c", "from demucs.pretrained import get_model; get_model('htdemucs_6s'); print('ok')"},
                 {{"HF_HUB_DISABLE_TELEMETRY", "1"}},
                 code});
    c.push_back({"Finishing", {"/usr/bin/touch", engineDir + "/.ynot-setup-done"}, {}, {}});
    c.push_back({"Removing the download", {"/bin/rm", "-f", zip}, {}, {}});
    return c;
}

ToolCommand aiServerCommand(const std::string& uv, const std::string& engineDir, int port, bool appleSilicon, bool memorySaver) {
    ToolCommand c;
    c.label = "Starting the AI music engine";
    c.cwd = aiEngineCodeDir(engineDir);
    // The environment's own launcher (not `uv run`), so stopping it stops the server itself.
    (void)uv;
    c.argv = {aiEngineCodeDir(engineDir) + "/.venv/bin/acestep-api", "--host", "127.0.0.1", "--port", std::to_string(port)};
    c.env = {{"TOKENIZERS_PARALLELISM", "false"},
             {"ACESTEP_INIT_LLM", "auto"},
             {"ACESTEP_CONFIG_PATH", kAiTurboModel},
             {"ACESTEP_LM_MODEL_PATH", "acestep-5Hz-lm-0.6B"},
             {"HF_HUB_DISABLE_TELEMETRY", "1"},
             {"DO_NOT_TRACK", "1"}};
    if (appleSilicon) c.env.push_back({"ACESTEP_LM_BACKEND", "mlx"});
    else c.env.push_back({"ACESTEP_LM_BACKEND", "pt"});
    if (memorySaver) {
        c.env.push_back({"ACESTEP_SAVE_MEMORY", "1"});
        c.env.push_back({"ACESTEP_MLX_VAE_CHUNK", "128"});
        c.env.push_back({"MAX_MPS_VRAM", "8"});
        c.env.push_back({"MAX_CUDA_VRAM", "8"});
        c.env.push_back({"PYTORCH_MPS_HIGH_WATERMARK_RATIO", "0.7"});
    }
    return c;
}

std::string exactStemsScript() {
    return R"PY(import os, sys
import numpy as np, soundfile as sf, torch
from demucs.api import Separator
inp, out = sys.argv[1], sys.argv[2]
os.makedirs(out, exist_ok=True)
data, sr = sf.read(inp, dtype='float32', always_2d=True)
wav = torch.from_numpy(np.ascontiguousarray(data.T))
if wav.shape[0] == 1:
    wav = wav.repeat(2, 1)
def run(dev):
    sep = Separator(model='htdemucs_6s', device=dev, progress=True)
    _, stems = sep.separate_tensor(wav, sr)
    return sep.samplerate, stems
dev = 'mps' if torch.backends.mps.is_available() else 'cpu'
try:
    rate, stems = run(dev)
except Exception as e:
    print('falling back to cpu:', e, flush=True)
    rate, stems = run('cpu')
for name, s in stems.items():
    sf.write(os.path.join(out, name + '.wav'), s.detach().cpu().numpy().T, rate, subtype='FLOAT')
print('STEMS ' + ','.join(stems.keys()), flush=True)
)PY";
}

ToolCommand exactStemsCommand(const std::string& engineDir, const std::string& inputWav, const std::string& outDir) {
    ToolCommand c;
    c.label = "Separating stems";
    c.argv = {aiEnginePython(engineDir), "-c", exactStemsScript(), inputWav, outDir};
    c.env = {{"PYTORCH_ENABLE_MPS_FALLBACK", "1"}, {"HF_HUB_DISABLE_TELEMETRY", "1"}};
    c.cwd = aiEngineCodeDir(engineDir);
    return c;
}

std::vector<std::string> addStemTracks(Project& p, const std::string& packageDir,
                                       const std::vector<std::pair<std::string, AudioBuffer>>& stems, int64_t atTick,
                                       const std::string& groupName) {
    std::vector<std::string> ids;
    for (const auto& [name, audio] : stems) {
        if (audio.frames() == 0) continue;
        const auto id = addTrack(p, TrackKind::Audio, groupName.empty() ? name : name + " (" + groupName + ")");
        importAudioClip(p, packageDir, id, audio, atTick);
        ids.push_back(id);
    }
    return ids;
}

std::vector<uint8_t> encodeWavPcm24(const AudioBuffer& a) {
    const int ch = std::max(1, a.channels);
    const auto frames = static_cast<uint32_t>(a.frames());
    const uint32_t dataBytes = frames * static_cast<uint32_t>(ch) * 3;
    std::vector<uint8_t> out;
    out.reserve(44 + dataBytes);
    auto u32 = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
    };
    auto u16 = [&](uint16_t v) {
        out.push_back(static_cast<uint8_t>(v));
        out.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto tag = [&](const char* t) { out.insert(out.end(), t, t + 4); };
    const auto rate = static_cast<uint32_t>(std::lround(a.sampleRate));
    tag("RIFF");
    u32(36 + dataBytes);
    tag("WAVE");
    tag("fmt ");
    u32(16);
    u16(1);
    u16(static_cast<uint16_t>(ch));
    u32(rate);
    u32(rate * static_cast<uint32_t>(ch) * 3);
    u16(static_cast<uint16_t>(ch * 3));
    u16(24);
    tag("data");
    u32(dataBytes);
    uint32_t seed = 22222;
    auto rnd = [&] {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<double>(seed >> 8) / 16777216.0;
    };
    for (float v : a.samples) {
        const double d = (rnd() - rnd());  // TPDF, +-1 LSB
        auto s = static_cast<int64_t>(std::llround(static_cast<double>(v) * 8388607.0 + d));
        s = std::clamp<int64_t>(s, -8388608, 8388607);
        const auto u = static_cast<uint32_t>(s);
        out.push_back(static_cast<uint8_t>(u));
        out.push_back(static_cast<uint8_t>(u >> 8));
        out.push_back(static_cast<uint8_t>(u >> 16));
    }
    return out;
}

AudioBuffer loopSection(const AudioBuffer& a, double startSec, double lengthSec, double fadeSec) {
    AudioBuffer out = a;
    const int ch = std::max(1, a.channels);
    const int64_t n = a.frames();
    const auto start = std::clamp<int64_t>(std::llround(startSec * a.sampleRate), 0, n);
    const auto len = std::clamp<int64_t>(std::llround(lengthSec * a.sampleRate), 0, n - start);
    if (len < 16) return out;
    const int64_t fade = std::min<int64_t>(len / 4, std::max<int64_t>(1, std::llround(fadeSec * a.sampleRate)));
    for (int64_t f = start + len; f < n; ++f) {
        const int64_t pos = (f - start) % len;  // where in the section this frame plays
        const int64_t src = start + pos;
        for (int c = 0; c < ch; ++c) {
            float v = a.samples[static_cast<size_t>(src * ch + c)];
            if (pos < fade) {  // the join: fade in the section over the audio that led into it
                const int64_t prev = start + len + pos;  // what originally followed the section
                const float tail = prev < n ? a.samples[static_cast<size_t>(prev * ch + c)] : 0.f;
                const double x = (static_cast<double>(pos) + 0.5) / static_cast<double>(fade);
                const float gin = static_cast<float>(std::sin(x * 1.5707963267948966));
                const float gout = static_cast<float>(std::cos(x * 1.5707963267948966));
                v = v * gin + tail * gout;
            }
            out.samples[static_cast<size_t>(f * ch + c)] = v;
        }
    }
    return out;
}

AudioBuffer mixBuffers(const std::vector<const AudioBuffer*>& parts) {
    AudioBuffer out;
    out.channels = 2;
    int64_t len = 0;
    for (const auto* p : parts)
        if (p) {
            out.sampleRate = p->sampleRate;
            len = std::max(len, p->frames());
        }
    out.samples.assign(static_cast<size_t>(len * 2), 0.f);
    for (const auto* p : parts) {
        if (!p) continue;
        const int ch = std::max(1, p->channels);
        for (int64_t f = 0; f < p->frames(); ++f)
            for (int c = 0; c < 2; ++c)
                out.samples[static_cast<size_t>(f * 2 + c)] += p->samples[static_cast<size_t>(f * ch + std::min(c, ch - 1))];
    }
    return out;
}

}  // namespace ynot
