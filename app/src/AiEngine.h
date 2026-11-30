// The local AI music engine (ACE-Step 1.5 + Demucs) for AI Studio: one-time setup, the local
// server's lifetime, and requests to it (127.0.0.1 only; nothing leaves the computer except the
// first-time downloads of the engine and its models).
#pragma once

#include <juce_events/juce_events.h>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>

#include "ynot/ynot.hpp"

namespace ynotapp {

class AiEngine {
public:
    static AiEngine& get();
    ~AiEngine();

    enum class State { NotInstalled, Stopped, Starting, Ready, Failed };
    State state() const { return state_.load(); }
    juce::String stateText() const;
    juce::File dir() const;      // Application Support/Ynot/ai-music
    juce::File workDir() const;  // temporary audio for requests
    bool installed() const;
    bool supportedHere(juce::String* why = nullptr) const;

    // Setup steps run one after another on a background thread; output goes to the log.
    void setUp(std::function<void(bool ok, juce::String tail)> done);
    void start();  // the server (no-op when ready/starting)
    void stop();
    // Memory saver (default on computers with 16 GB or less): a lighter engine setup.
    bool memorySaver() const;
    void setMemorySaver(bool on);  // restarts a running engine
    bool busy() const { return setupRunning_.load(); }

    // Log lines from setup, the server and jobs (also saved to dir()/log.txt).
    void log(const juce::String& line);
    juce::StringArray recentLog(int maxLines) const;
    juce::String lastLogLine() const;

    // ---- requests (call from a background thread)
    struct Reply {
        int status = 0;
        std::string body, error;
    };
    Reply http(const std::string& method, const std::string& path, const std::string& body = {}, int timeoutMs = 30000);
    // Submits a task and waits for it; returns the decoded audio of each result.
    struct Outcome {
        bool ok = false;
        juce::String error;
        std::vector<ynot::AudioBuffer> audio;
        double bpm = 0;
        std::string key;
    };
    Outcome runTask(const ynot::Json& body, const std::atomic<bool>& cancel, const std::function<void(const juce::String&)>& progress);
    // Makes sure `model` is the engine's loaded model (switches when needed).
    bool ensureModel(const std::string& model, juce::String& error);
    // Runs a tool command (stem separation); returns false on failure.
    bool runCommand(const ynot::ToolCommand& c, const std::atomic<bool>& cancel, juce::String& tail);

    int port() const { return port_; }
    // The engine's language-model runtime here: MLX on Apple silicon, PyTorch elsewhere.
    static std::string lmBackend() {
#if JUCE_MAC && JUCE_ARM
        return "mlx";
#elif JUCE_MAC
        return juce::SystemStats::getCpuModel().containsIgnoreCase("Apple") ? "mlx" : "pt";
#else
        return "pt";
#endif
    }

private:
    AiEngine();
    void watchServer();
    juce::File findUv() const;
    std::atomic<State> state_{State::NotInstalled};
    std::atomic<bool> setupRunning_{false};
    std::unique_ptr<juce::ChildProcess> server_;
    int port_ = 18001;
    bool external_ = false;  // a server started elsewhere (tests)
    std::string loadedModel_ = ynot::kAiTurboModel;
    mutable std::mutex logLock_;
    juce::StringArray log_;
};

// argv that runs `c` (its working folder and environment) through /bin/sh and /usr/bin/env.
juce::StringArray commandArgv(const ynot::ToolCommand& c);

}  // namespace ynotapp
