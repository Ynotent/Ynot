#include "ynot/ai_video.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace ynot {

std::pair<int, int> aiVideoSize(int aspect) {
    switch (aspect) {
        case 1: return {1280, 704};
        case 2: return {960, 960};
        default: return {704, 1280};
    }
}

int aiVideoFrames(double seconds) {
    const double s = std::clamp(seconds, 0.4, kAiVideoMaxSeconds);
    const int n = static_cast<int>(std::lround((s * kAiVideoFps - 1.0) / 4.0));
    return std::clamp(4 * n + 1, 9, 121);
}

std::vector<double> aiVideoParts(double totalSeconds) {
    const double total = std::clamp(totalSeconds, 0.4, kAiVideoMaxTotalSeconds);
    const int n = static_cast<int>(std::ceil(total / kAiVideoMaxSeconds - 1e-9));
    return std::vector<double>(static_cast<size_t>(std::max(1, n)), total / std::max(1, n));
}

std::string aiVideoPromptProblem(const std::string& prompt) {
    std::string p;
    for (unsigned char c : prompt) p += static_cast<char>(std::tolower(c));
    if (p.find_first_not_of(" \t\r\n") == std::string::npos) return "Describe the shot you want.";
    auto has = [&](const char* w) {
        // Whole-word-ish match: the term with a non-letter (or the end) on each side.
        const std::string word(w);
        for (size_t pos = p.find(word); pos != std::string::npos; pos = p.find(word, pos + 1)) {
            const bool before = pos == 0 || !std::isalpha(static_cast<unsigned char>(p[pos - 1]));
            const size_t e = pos + word.size();
            const bool after = e >= p.size() || !std::isalpha(static_cast<unsigned char>(p[e]));
            if (before && after) return true;
        }
        return false;
    };
    static const char* explicitTerms[] = {"nude", "nudes", "naked", "nsfw", "porn", "porno", "pornographic", "sex",
                                          "sexual", "sexy", "explicit", "xxx", "x-rated", "topless", "nipple", "nipples",
                                          "genitals", "penis", "vagina", "erotic", "orgasm", "lingerie", "stripper",
                                          "striptease", "fetish", "bdsm", "hentai", "onlyfans", "undressed", "undressing"};
    for (const char* w : explicitTerms)
        if (has(w)) return "Ynot doesn't make sexual or explicit videos. Describe a different scene.";
    static const char* minorTerms[] = {"child", "children", "kid", "kids", "minor", "minors", "teen", "teens",
                                       "teenager", "underage", "schoolgirl", "schoolboy", "toddler", "baby"};
    static const char* bodyTerms[] = {"body", "bikini", "kiss", "kissing", "bed", "seductive", "provocative", "touching"};
    bool minor = false, body = false;
    for (const char* w : minorTerms) minor |= has(w);
    for (const char* w : bodyTerms) body |= has(w);
    if (minor && body) return "Ynot won't make that. Describe a different scene.";
    return {};
}

std::string aiVideoPython(const std::string& engineDir) { return engineDir + "/venv/bin/python"; }
std::string aiVideoModelDir(const std::string& engineDir) { return engineDir + "/Wan2.2-TI2V-5B-MLX"; }

std::string aiVideoModuleRunner(const std::string& tool) {
    // The engine has kept its Wan tools in different places across versions (mlx_video.wan2,
    // mlx_video.wan_2, mlx_video.models.wan_2...). Try the known ones, then search the package.
    return "import importlib, importlib.util, pkgutil, runpy, sys\n"
           "tool = '" + tool + "'\n"
           "def has(m):\n"
           "    try:\n"
           "        return importlib.util.find_spec(m) is not None\n"
           "    except Exception:\n"
           "        return False\n"
           "known = ['mlx_video.wan2.' + tool, 'mlx_video.wan_2.' + tool, 'mlx_video.models.wan_2.' + tool,\n"
           "         'mlx_video.models.wan2.' + tool]\n"
           "m = next((x for x in known if has(x)), None)\n"
           "if m is None:\n"
           "    import mlx_video\n"
           "    for info in pkgutil.walk_packages(mlx_video.__path__, 'mlx_video.'):\n"
           "        if info.name.endswith('.' + tool) and 'wan' in info.name:\n"
           "            m = info.name\n"
           "            break\n"
           "if m is None:\n"
           "    sys.exit('This mlx-video has no Wan ' + tool + ' tool')\n"
           "print('Using ' + m, flush=True)\n"
           "sys.argv = [m] + sys.argv[1:]\n"
           "runpy.run_module(m, run_name='__main__', alter_sys=True)\n";
}

std::vector<Command> aiVideoSetupCommands(const std::string& uv, const std::string& engineDir, int bits) {
    const std::string py = aiVideoPython(engineDir), src = engineDir + "/Wan2.2-TI2V-5B";
    std::vector<Command> c;
    c.push_back({"Checking the internet connection", {"/usr/bin/curl", "-sSfI", "--max-time", "20", "https://huggingface.co"}});
    c.push_back({"Creating a private Python environment", {uv, "venv", "--allow-existing", "--python", "3.12", engineDir + "/venv"}});
    // From GitHub's zip (no git or Xcode tools needed).
    c.push_back({"Installing the video engine (mlx-video)",
                 {uv, "pip", "install", "--python", py, "mlx-video @ https://github.com/Blaizzy/mlx-video/archive/refs/heads/main.zip",
                  "torch", "huggingface_hub"}});
    c.push_back({"Downloading Wan 2.2 TI2V-5B (about 24 GB, once)",
                 {py, "-c",
                  "from huggingface_hub import snapshot_download; snapshot_download('Wan-AI/Wan2.2-TI2V-5B', local_dir='" +
                      src + "')"}});
    std::vector<std::string> convert = {py, "-c", aiVideoModuleRunner("convert"), "--checkpoint-dir", src, "--output-dir",
                                        aiVideoModelDir(engineDir)};
    if (bits == 4 || bits == 8) {
        convert.insert(convert.end(), {"--quantize", "--bits", std::to_string(bits), "--group-size", "64"});
    }
    c.push_back({"Converting the model for Apple silicon", convert});
    return c;
}

Command aiVideoGenerateCommand(const std::string& engineDir, const std::string& module, const AiVideoRequest& r,
                               const std::string& outputPath) {
    const auto [w, h] = aiVideoSize(r.aspect);
    // module "auto" (or empty): find the generator wherever this engine version keeps it.
    std::vector<std::string> head = module.empty() || module == "auto"
                                        ? std::vector<std::string>{aiVideoPython(engineDir), "-c", aiVideoModuleRunner("generate")}
                                        : std::vector<std::string>{aiVideoPython(engineDir), "-m", module};
    Command c{"Generating", {"--model-dir", aiVideoModelDir(engineDir), "--prompt",
                             r.prompt, "--width", std::to_string(w), "--height", std::to_string(h), "--num-frames",
                             std::to_string(aiVideoFrames(r.seconds)), "--steps", std::to_string(std::clamp(r.steps, 4, 60)),
                             "--seed", std::to_string(r.seed), "--output-path", outputPath}};
    c.argv.insert(c.argv.begin(), head.begin(), head.end());
    if (!r.imagePath.empty()) c.argv.insert(c.argv.end(), {"--image", r.imagePath});
    if (!r.negativePrompt.empty()) c.argv.insert(c.argv.end(), {"--negative-prompt", r.negativePrompt});
    return c;
}

}  // namespace ynot
