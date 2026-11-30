#include "helpers.hpp"
#include "test.hpp"

using namespace ynot;

TEST("ai video: sizes divide by 32, frame counts are 4n+1, unsafe prompts are refused") {
    for (int a = 0; a < 3; ++a) {
        const auto [w, h] = aiVideoSize(a);
        CHECK(w % 32 == 0 && h % 32 == 0);
    }
    CHECK(aiVideoSize(0).second > aiVideoSize(0).first);  // vertical
    for (double s : {0.1, 1.0, 2.5, 5.0, 9.0}) {
        const int f = aiVideoFrames(s);
        CHECK((f - 1) % 4 == 0);
        CHECK(f >= 9 && f <= 121);
    }
    CHECK_EQ(aiVideoFrames(5.0), 121);
    CHECK(aiVideoPromptProblem("Neon city street at night, slow dolly in, rain, cinematic").empty());
    CHECK(aiVideoPromptProblem("A singer on a rooftop at sunset, wind in her hair").empty());
    CHECK(!aiVideoPromptProblem("NSFW scene").empty());
    CHECK(!aiVideoPromptProblem("a naked dancer").empty());
    CHECK(!aiVideoPromptProblem("teen in a bikini").empty());
    CHECK(aiVideoPromptProblem("kids playing football in the park").empty());
    CHECK(aiVideoPromptProblem("Essex countryside").empty());  // "sex" inside a word is fine
    CHECK(!aiVideoPromptProblem("   ").empty());
}

TEST("ai video: setup and generate commands") {
    const auto steps = aiVideoSetupCommands("/u/uv", "/eng", 8);
    CHECK_EQ(steps.size(), size_t(5));
    CHECK(steps[4].argv.back() == "64");
    for (const auto& st : steps)  // no git (or Xcode tools) needed
        for (const auto& a : st.argv) CHECK(a.find("git+") == std::string::npos);
    AiVideoRequest r;
    r.prompt = "rain on a window";
    r.imagePath = "/p/cover.png";
    r.seconds = 3;
    const auto g = aiVideoGenerateCommand("/eng", "mlx_video.wan2.generate", r, "/out/clip.mp4");
    auto at = [&](const std::string& flag) {
        for (size_t i = 0; i + 1 < g.argv.size(); ++i)
            if (g.argv[i] == flag) return g.argv[i + 1];
        return std::string();
    };
    CHECK_EQ(at("--num-frames"), std::string("73"));
    CHECK_EQ(at("--image"), std::string("/p/cover.png"));
    CHECK_EQ(at("--width"), std::string("704"));
    CHECK_EQ(g.argv[0], std::string("/eng/venv/bin/python"));
    const auto a = aiVideoGenerateCommand("/eng", "auto", r, "/out/clip.mp4");
    CHECK(a.argv[1] == "-c" && a.argv[2].find("generate") != std::string::npos && a.argv[3] == "--model-dir");
}

TEST("ai video: long shots are made in equal parts of 5 s or less, up to 30 s") {
    auto p = aiVideoParts(30);
    CHECK_EQ(p.size(), size_t(6));
    CHECK(std::abs(p[0] - 5.0) < 1e-9);
    p = aiVideoParts(12);
    CHECK_EQ(p.size(), size_t(3));
    CHECK(std::abs(p[2] - 4.0) < 1e-9);
    CHECK_EQ(aiVideoParts(5).size(), size_t(1));
    CHECK_EQ(aiVideoParts(90).size(), size_t(6));  // capped at 30 s
}
