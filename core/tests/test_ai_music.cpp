#include <filesystem>

#include "helpers.hpp"
#include "test.hpp"

using namespace ynot;

TEST("ai music: lyrics become section tags; ad-libs and lines stay") {
    const auto l = aiFormatLyrics("Verse 1:\nI walk the line\n(yeah)\nHook\nWe up all night\npre chorus\nBridge:\nVerse of my life\n[Outro]");
    CHECK(l.find("[Verse 1]") != std::string::npos);
    CHECK(l.find("(yeah)") != std::string::npos);
    CHECK(l.find("[Chorus]") != std::string::npos);
    CHECK(l.find("[Pre-Chorus]") != std::string::npos);
    CHECK(l.find("[Bridge]") != std::string::npos);
    CHECK(l.find("Verse of my life") != std::string::npos);  // a lyric, not a header
    CHECK(l.find("[Outro]") != std::string::npos);
}

TEST("ai music: a song request carries prompt, lyrics, length, tempo/key lock and sliders") {
    AiMusicRequest r;
    r.prompt = "dark trap, 808s, piano";
    r.lyrics = "Verse:\nline one";
    r.seconds = 95;
    r.lockTempoKey = true;
    r.bpm = 140.4;
    r.key = "F minor";
    r.promptInfluence = 100;
    r.creativity = 0;
    r.exclude = "guitar";
    const auto b = aiTaskBody(r);
    CHECK_EQ(b.getString("task_type", ""), std::string("text2music"));
    CHECK(b.getString("prompt", "").find("No guitar") != std::string::npos);
    CHECK(b.getString("lyrics", "").find("[Verse]") != std::string::npos);
    CHECK(std::abs(b.getNumber("audio_duration", 0) - 95) < 1e-9);
    CHECK_EQ(b.getInt("bpm", 0), int64_t(140));
    CHECK_EQ(b.getString("key_scale", ""), std::string("F minor"));
    CHECK(b.getNumber("guidance_scale", 0) > 11.9);
    CHECK(b.getNumber("lm_temperature", 1) < 0.6);
    CHECK_EQ(b.getString("lm_negative_prompt", ""), std::string("guitar"));
    CHECK_EQ(b.getString("audio_format", ""), std::string("wav"));
}

TEST("ai music: instrumental, reconstruct, regenerate, extend and one-instrument requests") {
    AiMusicRequest r;
    r.task = AiTask::Instrumental;
    CHECK_EQ(aiTaskBody(r).getString("lyrics", ""), std::string("[Instrumental]"));
    r.task = AiTask::Reconstruct;
    r.sourcePath = "/tmp/src.wav";
    r.referenceInfluence = 20;
    CHECK(std::abs(aiTaskBody(r).getNumber("audio_cover_strength", 0) - 0.2) < 1e-9);
    r.keepMelody = true;  // keeping the melody needs the source to steer more
    CHECK(aiTaskBody(r).getNumber("audio_cover_strength", 0) >= 0.75);
    CHECK(aiTaskBody(r).getString("prompt", "").find("original melody") != std::string::npos);
    r.task = AiTask::Regenerate;
    r.regionStart = 10;
    r.regionEnd = 20;
    auto b = aiTaskBody(r);
    CHECK_EQ(b.getString("task_type", ""), std::string("repaint"));
    CHECK(std::abs(b.getNumber("repainting_end", 0) - 20) < 1e-9);
    r.task = AiTask::Extend;
    CHECK(aiTaskBody(r).getNumber("repainting_end", 0) < 0);
    r.task = AiTask::Instrument;
    r.instrument = "strings";
    b = aiTaskBody(r);
    CHECK_EQ(b.getString("task_type", ""), std::string("lego"));
    CHECK_EQ(b.getString("model", ""), std::string(kAiBaseModel));
    CHECK(b.getString("instruction", "").find("strings") != std::string::npos);
    CHECK_EQ(aiTrackTypes().size(), size_t(12));
    CHECK_EQ(aiExtractBody("brass", "/x.wav").getString("task_type", ""), std::string("extract"));
}

TEST("ai music: the engine's replies are read") {
    CHECK_EQ(aiParseTaskId(R"({"data":{"task_id":"abc","status":"queued"},"code":200})"), std::string("abc"));
    const std::string done =
        R"({"data":[{"task_id":"abc","status":1,"result":"[{\"file\": \"/v1/audio?path=%2Fo%2F1.wav\", \"status\": 1, \"metas\": {\"bpm\": 120, \"keyscale\": \"C Major\"}}]"}],"code":200})";
    const auto s = aiParseQueryResult(done, "abc");
    CHECK_EQ(s.status, 1);
    CHECK_EQ(s.files.size(), size_t(1));
    CHECK_EQ(s.key, std::string("C Major"));
    CHECK_EQ(aiParseQueryResult(R"({"data":[{"task_id":"abc","status":0,"result":""}]})", "abc").status, 0);
    CHECK_EQ(aiParseQueryResult(R"({"data":[{"task_id":"abc","status":2,"result":""}]})", "abc").status, 2);
}

TEST("ai music: stems land as aligned tracks; 24-bit WAV round trip") {
    AudioBuffer a;
    a.sampleRate = 44100;
    a.channels = 2;
    for (int i = 0; i < 4410; ++i) {
        a.samples.push_back(static_cast<float>(0.5 * std::sin(i * 0.05)));
        a.samples.push_back(static_cast<float>(-0.25 * std::sin(i * 0.05)));
    }
    const auto bytes = encodeWavPcm24(a);
    CHECK_EQ(bytes.size(), size_t(44 + 4410 * 2 * 3));
    const auto back = decodeWav(bytes);
    CHECK_EQ(back.frames(), a.frames());
    double err = 0;
    for (size_t i = 0; i < a.samples.size(); ++i) err = std::max(err, std::abs(static_cast<double>(back.samples[i] - a.samples[i])));
    CHECK(err < 1e-6);
    const auto dir = (std::filesystem::temp_directory_path() / "ynot-stems-test").string();
    Project p;
    const auto ids = addStemTracks(p, dir, {{"Drums", a}, {"Bass", a}, {"Empty", AudioBuffer{}}}, 3840, "My Song");
    CHECK_EQ(ids.size(), size_t(2));
    for (const auto& id : ids) {
        const auto* t = p.findTrack(id);
        CHECK(t && t->audioClips.size() == 1 && t->audioClips[0].startTick == 3840);
    }
    CHECK_EQ(p.findTrack(ids[0])->name, std::string("Drums (My Song)"));
    std::filesystem::remove_all(dir);
    const auto m = mixBuffers({&a, &a});
    CHECK(std::abs(m.samples[200] - 2 * a.samples[200]) < 1e-6);
}

TEST("ai music: setup and commands point inside the engine folder") {
    const auto steps = aiSetupCommands("/u/uv", "/e");
    CHECK(steps.size() >= 6);
    const auto server = aiServerCommand("/u/uv", "/e", 8123, true);
    CHECK_EQ(server.cwd, aiEngineCodeDir("/e"));
    bool mlx = false;
    for (const auto& [k, v] : server.env) mlx = mlx || (k == "ACESTEP_LM_BACKEND" && v == "mlx");
    CHECK(mlx);
    bool saver = false;
    for (const auto& [k, v] : aiServerCommand("/u/uv", "/e", 8123, true, true).env) saver = saver || (k == "ACESTEP_SAVE_MEMORY" && v == "1");
    CHECK(saver);
    const auto st = exactStemsCommand("/e", "/in.wav", "/out");
    CHECK_EQ(st.argv.front(), aiEnginePython("/e"));
    CHECK(exactStemsScript().find("htdemucs_6s") != std::string::npos);
}

TEST("ai music: bars loop through the rest of the song, in time") {
    AudioBuffer a;
    a.sampleRate = 48000;
    a.channels = 2;
    const int64_t bar = 96000;  // 2 s bars (120 BPM, 4/4)
    a.samples.assign(static_cast<size_t>(bar * 10 * 2), 0.f);
    // A click at the start of every bar in bars 1-4, nothing after: like drums that stop.
    for (int b = 0; b < 4; ++b)
        for (int c = 0; c < 2; ++c) a.samples[static_cast<size_t>((b * bar + 1000) * 2 + c)] = 1.f;
    const auto out = loopSection(a, 0.0, 8.0);  // bars 1-4
    CHECK_EQ(out.frames(), a.frames());
    for (int b = 0; b < 10; ++b) CHECK(std::abs(out.samples[static_cast<size_t>((b * bar + 1000) * 2)] - 1.f) < 1e-6);
    // Nothing doubled or shifted between the clicks.
    int clicks = 0;
    for (int64_t f = 0; f < out.frames(); ++f) clicks += out.samples[static_cast<size_t>(f * 2)] > 0.5f;
    CHECK_EQ(clicks, 10);
    // The part before the section end is untouched.
    CHECK(std::equal(a.samples.begin(), a.samples.begin() + bar * 4 * 2, out.samples.begin()));
}
