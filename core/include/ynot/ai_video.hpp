// Ynot AI Video: generates short clips on the computer with Wan 2.2 TI2V-5B (Alibaba's
// open model, Apache 2.0) running through Apple's MLX via the open-source mlx-video project
// (MIT). Free and private: the engine and model download once (about 24 GB, converted to about
// 6-11 GB) into Ynot's folder in Application Support, and clips are made offline.
//
// This header only builds the commands and checks requests; the app runs them.
#pragma once

#include <string>
#include <vector>

namespace ynot {

inline constexpr int kAiVideoFps = 24;            // Wan 2.2 TI2V-5B makes 24 fps video
inline constexpr double kAiVideoMaxSeconds = 5.0;  // per generation (longer: chain clips)
inline constexpr double kAiVideoMaxTotalSeconds = 30.0;  // one continuous shot, made in parts

struct AiVideoRequest {
    std::string prompt;
    std::string negativePrompt;
    std::string imagePath;   // optional: animate this photo (image-to-video)
    int aspect = 0;          // 0 vertical 9:16, 1 wide 16:9, 2 square
    double seconds = 5.0;
    int steps = 40;          // fewer = faster, rougher (20 is a quick draft)
    int seed = -1;
};

// Frame size for an aspect: about 720p, divisible by 32 as the model requires.
std::pair<int, int> aiVideoSize(int aspect);
// Frame count for a length: 4n+1 at 24 fps, clamped to 9..121 (0.4 to 5 s).
int aiVideoFrames(double seconds);

// A long shot in parts the model can make (each <= 5 s, all equal): 30 s -> six 5 s parts,
// 12 s -> three 4 s parts. Each part starts from the last frame of the one before.
std::vector<double> aiVideoParts(double totalSeconds);

// Prompts that ask for sexual or explicit content, or that sexualise minors, are refused.
// Returns an empty string when the prompt is fine, otherwise the reason to show.
std::string aiVideoPromptProblem(const std::string& prompt);

struct Command {
    std::string label;              // shown in the progress list
    std::vector<std::string> argv;  // program + arguments (run without a shell)
};

// One-time setup inside `engineDir`: a Python 3.12 environment (made by `uv`), mlx-video,
// the Wan 2.2 TI2V-5B weights, and conversion to MLX (`bits` 8 = best quality for 32 GB Macs,
// 4 = smaller and faster for 24 GB). `uv` is the path to the uv tool.
std::vector<Command> aiVideoSetupCommands(const std::string& uv, const std::string& engineDir, int bits);
std::string aiVideoPython(const std::string& engineDir);   // the environment's python
std::string aiVideoModelDir(const std::string& engineDir); // converted MLX model

// Python that runs the engine's Wan `tool` ("convert", "generate") wherever this version keeps it.
std::string aiVideoModuleRunner(const std::string& tool);
// The generate command for a request. `module` is the generator's module path, or "auto" to
// find it (the engine has moved it between versions).
Command aiVideoGenerateCommand(const std::string& engineDir, const std::string& module, const AiVideoRequest& r,
                               const std::string& outputPath);

}  // namespace ynot
