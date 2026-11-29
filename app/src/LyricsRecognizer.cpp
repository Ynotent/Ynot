#include "LyricsRecognizer.h"

#if YNOT_WITH_WHISPER
#include <whisper.h>
#endif

#include <algorithm>
#include <cmath>
#include <thread>

namespace ynotapp {

const std::vector<WhisperModelInfo>& whisperModels() {
    static const std::vector<WhisperModelInfo> m = {
        {"large-v3-turbo", "Best (Whisper large-v3 turbo, 1.6 GB)", "ggml-large-v3-turbo.bin", 1620},
        {"small", "Faster (Whisper small, 0.5 GB)", "ggml-small.bin", 488},
        {"base", "Quick draft (Whisper base, 0.15 GB)", "ggml-base.bin", 148},
    };
    return m;
}

juce::File whisperModelFile(const WhisperModelInfo& m) {
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("Ynot")
        .getChildFile("models")
        .getChildFile(m.file);
}

juce::URL whisperModelUrl(const WhisperModelInfo& m) {
    return juce::URL("https://huggingface.co/ggerganov/whisper.cpp/resolve/main/" + juce::String(m.file));
}

bool whisperBuiltIn() {
#if YNOT_WITH_WHISPER
    return true;
#else
    return false;
#endif
}

#if YNOT_WITH_WHISPER
namespace {
// Whisper listens at 16 kHz mono.
std::vector<float> to16kMono(const ynot::AudioBuffer& a) {
    const int ch = std::max(1, a.channels);
    const int64_t n = a.frames();
    std::vector<float> mono(static_cast<size_t>(n));
    for (int64_t i = 0; i < n; ++i) {
        float s = 0;
        for (int c = 0; c < ch; ++c) s += a.samples[static_cast<size_t>(i * ch + c)];
        mono[static_cast<size_t>(i)] = s / static_cast<float>(ch);
    }
    const double ratio = a.sampleRate / 16000.0;
    std::vector<float> out(static_cast<size_t>(static_cast<double>(n) / ratio));
    juce::LagrangeInterpolator interp;
    interp.process(ratio, mono.data(), out.data(), static_cast<int>(out.size()));
    // Normalise so quiet vocal stems are heard well.
    float peak = 0;
    for (float v : out) peak = std::max(peak, std::abs(v));
    if (peak > 1e-4f)
        for (float& v : out) v *= 0.9f / peak;
    return out;
}
}  // namespace
#endif

std::vector<ynot::HeardWord> recognizeWords(const juce::File& model, const ynot::AudioBuffer& audio,
                                            const std::string& prompt, juce::String& error,
                                            const std::function<bool(double)>& progress) {
    std::vector<ynot::HeardWord> words;
#if YNOT_WITH_WHISPER
    if (!model.existsAsFile()) {
        error = "The speech model isn't downloaded yet.";
        return words;
    }
    whisper_context_params cp = whisper_context_default_params();
    cp.use_gpu = true;
    whisper_context* ctx = whisper_init_from_file_with_params(model.getFullPathName().toRawUTF8(), cp);
    if (!ctx) {
        error = "Couldn't load the speech model (the download may be incomplete: delete it and try again).";
        return words;
    }
    const auto pcm = to16kMono(audio);
    whisper_full_params p = whisper_full_default_params(WHISPER_SAMPLING_BEAM_SEARCH);
    p.beam_search.beam_size = 5;
    p.n_threads = std::max(1, static_cast<int>(std::thread::hardware_concurrency()) - 1);
    p.language = "auto";
    p.translate = false;
    p.token_timestamps = true;  // a time for every word
    p.max_len = 1;
    p.split_on_word = true;
    p.print_progress = false;
    p.print_realtime = false;
    p.print_timestamps = false;
    p.print_special = false;
    p.suppress_blank = true;
    // Your lyrics as a hint: Whisper then spells sung words the way you wrote them.
    std::string hint = prompt.substr(0, 600);
    if (!hint.empty()) p.initial_prompt = hint.c_str();
    struct Cb {
        const std::function<bool(double)>* fn;
        bool cancelled = false;
    } cb{&progress};
    p.progress_callback = [](whisper_context*, whisper_state*, int pct, void* user) {
        auto* c = static_cast<Cb*>(user);
        if (*c->fn && !(*c->fn)(pct / 100.0)) c->cancelled = true;
    };
    p.progress_callback_user_data = &cb;
    p.abort_callback = [](void* user) { return static_cast<Cb*>(user)->cancelled; };
    p.abort_callback_user_data = &cb;
    if (whisper_full(ctx, p, pcm.data(), static_cast<int>(pcm.size())) != 0) {
        error = cb.cancelled ? juce::String("Cancelled.") : juce::String("Speech recognition failed.");
        whisper_free(ctx);
        return words;
    }
    const int n = whisper_full_n_segments(ctx);
    for (int i = 0; i < n; ++i) {
        juce::String text = juce::String::fromUTF8(whisper_full_get_segment_text(ctx, i)).trim();
        if (text.isEmpty() || text.startsWithChar('[') || text.startsWithChar('(')) continue;  // [Music], (singing)
        const double t0 = static_cast<double>(whisper_full_get_segment_t0(ctx, i)) / 100.0;
        const double t1 = static_cast<double>(whisper_full_get_segment_t1(ctx, i)) / 100.0;
        words.push_back({text.toStdString(), t0, std::max(t1, t0 + 0.05)});
    }
    whisper_free(ctx);
    if (words.empty()) error = "No words were heard. Pick the vocal track under \"Listen to\".";
#else
    juce::ignoreUnused(model, audio, prompt, progress);
    error = "Automatic caption timing isn't available on this device. Use Tap Sync.";
#endif
    return words;
}

}  // namespace ynotapp
