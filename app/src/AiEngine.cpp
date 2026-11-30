#include "AiEngine.h"

#include "AudioImporter.h"

namespace ynotapp {

juce::StringArray commandArgv(const ynot::ToolCommand& c) {
    juce::StringArray a;
    a.addArray({"/bin/sh", "-c", "cd \"$1\" && shift && exec \"$@\"", "sh"});
    a.add(c.cwd.empty() ? juce::String("/") : juce::String(c.cwd));
    a.add("/usr/bin/env");
    a.addArray({"PYTHONUNBUFFERED=1", "HF_HUB_DISABLE_TELEMETRY=1", "DO_NOT_TRACK=1"});
    for (const auto& [k, v] : c.env) a.add(juce::String(k) + "=" + juce::String(v));
    for (const auto& x : c.argv) a.add(juce::String(x));
    return a;
}

AiEngine& AiEngine::get() {
    static AiEngine e;
    return e;
}

AiEngine::AiEngine() {
    const auto testPort = juce::SystemStats::getEnvironmentVariable("YNOT_AI_TEST_PORT", {});
    if (testPort.isNotEmpty()) {
        port_ = testPort.getIntValue();
        external_ = true;
    }
    const auto port = juce::SystemStats::getEnvironmentVariable("YNOT_AI_PORT", {});
    if (port.isNotEmpty()) port_ = port.getIntValue();
    state_ = installed() ? State::Stopped : State::NotInstalled;
}

AiEngine::~AiEngine() { stop(); }

juce::File AiEngine::dir() const {
    const auto over = juce::SystemStats::getEnvironmentVariable("YNOT_AI_ENGINE_DIR", {});
    if (over.isNotEmpty()) return juce::File(over);
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("Ynot").getChildFile("ai-music");
}

juce::File AiEngine::workDir() const {
    // The engine only reads audio from the system's temporary folder (it refuses any other
    // absolute path), so audio for it goes there: $TMPDIR, as the engine itself sees it.
    const auto tmp = juce::SystemStats::getEnvironmentVariable("TMPDIR", {});
    auto d = (tmp.isNotEmpty() ? juce::File(tmp) : juce::File("/tmp")).getChildFile("ynot-ai");
    d.createDirectory();
    return d;
}

bool AiEngine::installed() const { return external_ || ynot::aiEngineInstalledAt(dir().getFullPathName().toStdString()); }

bool AiEngine::supportedHere(juce::String* why) const {
    if (external_) return true;
#if JUCE_MAC
    juce::ignoreUnused(why);
    return true;  // Apple silicon uses MLX; Intel Macs run it slower on the CPU
#elif JUCE_LINUX
    juce::ignoreUnused(why);
    return true;
#else
    if (why) *why = "AI Studio runs on macOS and Linux for now (Windows support is coming).";
    return false;
#endif
}

juce::String AiEngine::stateText() const {
    switch (state_.load()) {
        case State::NotInstalled: return "Not set up";
        case State::Stopped: return "Off";
        case State::Starting: return "Starting...";
        case State::Ready: return "Ready";
        case State::Failed: return "Stopped (see log)";
    }
    return {};
}

void AiEngine::log(const juce::String& line) {
    {
        std::lock_guard<std::mutex> l(logLock_);
        log_.add(line);
        if (log_.size() > 4000) log_.removeRange(0, 1000);
    }
    dir().createDirectory();
    dir().getChildFile("log.txt").appendText(line + "\n");
}

juce::String AiEngine::lastLogLine() const {
    std::lock_guard<std::mutex> l(logLock_);
    for (int i = log_.size() - 1; i >= 0; --i)
        if (log_[i].trim().isNotEmpty()) return log_[i].trim();
    return {};
}

juce::StringArray AiEngine::recentLog(int maxLines) const {
    std::lock_guard<std::mutex> l(logLock_);
    juce::StringArray out;
    for (int i = std::max(0, log_.size() - maxLines); i < log_.size(); ++i) out.add(log_[i]);
    return out;
}

juce::File AiEngine::findUv() const {
    const auto home = juce::File::getSpecialLocation(juce::File::userHomeDirectory);
    for (const auto& f : {home.getChildFile(".local/bin/uv"), home.getChildFile(".cargo/bin/uv"), juce::File("/opt/homebrew/bin/uv"),
                          juce::File("/usr/local/bin/uv")})
        if (f.existsAsFile()) return f;
    return {};
}

namespace {
// Runs one command, streaming its output into the log. Returns the exit code (-1: didn't start
// or cancelled).
int runLogged(AiEngine& e, const juce::StringArray& argv, const std::atomic<bool>& cancel, juce::String& tail) {
    juce::ChildProcess proc;
    if (!proc.start(argv, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr)) {
        tail = "Couldn't start " + argv[argv.size() > 7 ? 7 : 0];
        return -1;
    }
    char buf[4096];
    juce::String partial;
    while (true) {
        if (cancel.load()) {
            proc.kill();
            return -1;
        }
        const int n = proc.readProcessOutput(buf, sizeof(buf));
        if (n <= 0) {
            if (!proc.isRunning()) break;
            juce::Thread::sleep(50);
            continue;
        }
        partial += juce::String::fromUTF8(buf, n);
        partial = partial.replace("\r", "\n");
        while (partial.containsChar('\n')) {
            const auto line = partial.upToFirstOccurrenceOf("\n", false, false);
            partial = partial.fromFirstOccurrenceOf("\n", false, false);
            if (line.trim().isNotEmpty()) {
                e.log(line);
                tail = (tail + "\n" + line).getLastCharacters(2000);
            }
        }
    }
    return static_cast<int>(proc.getExitCode());
}
}  // namespace

void AiEngine::setUp(std::function<void(bool, juce::String)> done) {
    if (setupRunning_.exchange(true)) return;
    const auto d = dir();
    d.createDirectory();
    log("---- " + juce::Time::getCurrentTime().toString(true, true) + ": setting up AI Studio in " + d.getFullPathName());
    auto uv = findUv();
    std::vector<ynot::ToolCommand> steps;
    if (!uv.existsAsFile()) {
        uv = juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile(".local/bin/uv");
        // uv (Astral, MIT/Apache) gives the engine its own private Python.
        steps.push_back({"Installing uv (the engine's private Python manager)",
                         {"/bin/sh", "-c", "curl -LsSf https://astral.sh/uv/install.sh | env UV_NO_MODIFY_PATH=1 sh"}, {}, {}});
    }
    for (auto& c : ynot::aiSetupCommands(uv.getFullPathName().toStdString(), d.getFullPathName().toStdString())) steps.push_back(c);
    juce::Thread::launch([this, steps, done] {
        std::atomic<bool> never{false};
        bool ok = true;
        juce::String tail;
        for (const auto& s : steps) {
            log("$ " + juce::String(s.label));
            if (runLogged(*this, commandArgv(s), never, tail) != 0) {
                tail = (tail + "\n" + juce::String(s.label) + " failed").getLastCharacters(2000);
                ok = false;
                break;
            }
        }
        setupRunning_ = false;
        state_ = ok ? State::Stopped : State::NotInstalled;
        juce::MessageManager::callAsync([done, ok, tail] { done(ok, tail); });
    });
}

void AiEngine::start() {
    const auto s = state_.load();
    if (s == State::Ready || s == State::Starting || !installed()) return;
    state_ = State::Starting;
    if (http("GET", "/health", {}, 1500).status == 200) {  // already running (test server, or left over)
        state_ = State::Ready;
        return;
    }
    if (external_) {
        state_ = State::Failed;
        return;
    }
    juce::String why;
#if JUCE_MAC && JUCE_ARM
    const bool apple = true;
#elif JUCE_MAC
    const bool apple = juce::SystemStats::getCpuModel().containsIgnoreCase("Apple");
#else
    const bool apple = false;
#endif
    const auto cmd = ynot::aiServerCommand(findUv().getFullPathName().toStdString(), dir().getFullPathName().toStdString(), port_, apple,
                                           memorySaver());
    log(memorySaver() ? "Memory saver on (lighter engine setup)." : "Memory saver off (full engine setup).");
    log("$ " + juce::String(cmd.label) + " (first start downloads the models, about 10 GB, once)");
    server_ = std::make_unique<juce::ChildProcess>();
    if (!server_->start(commandArgv(cmd), juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr)) {
        log("Couldn't start the engine.");
        state_ = State::Failed;
        return;
    }
    juce::Thread::launch([this] { watchServer(); });
}

void AiEngine::watchServer() {
    // Health is checked on its own thread: reading the server's output blocks while it's quiet
    // (once it's loaded it prints nothing), so readiness must not depend on it.
    auto* proc = server_.get();
    juce::Thread::launch([this, proc] {
        while (proc == server_.get() && state_.load() == State::Starting) {
            if (http("GET", "/health", {}, 1500).status == 200) {
                state_ = State::Ready;
                log("AI engine ready.");
                return;
            }
            juce::Thread::sleep(1000);
        }
    });
    char buf[4096];
    juce::String partial;
    while (proc && proc == server_.get()) {
        const int n = proc->readProcessOutput(buf, sizeof(buf));
        if (n > 0) {
            partial += juce::String::fromUTF8(buf, n);
            partial = partial.replace("\r", "\n");
            while (partial.containsChar('\n')) {
                const auto line = partial.upToFirstOccurrenceOf("\n", false, false);
                partial = partial.fromFirstOccurrenceOf("\n", false, false);
                if (line.trim().isNotEmpty()) log(line);
            }
        } else if (!proc->isRunning()) {
            if (proc == server_.get()) {
                log("The AI engine stopped.");
                state_ = State::Failed;
            }
            return;
        } else {
            juce::Thread::sleep(100);
        }
    }
}

bool AiEngine::memorySaver() const {
    const auto f = dir().getChildFile("memory-mode.txt");
    if (f.existsAsFile()) return f.loadFileAsString().trim() != "full";
    return juce::SystemStats::getMemorySizeInMegabytes() <= 18 * 1024;
}

void AiEngine::setMemorySaver(bool on) {
    dir().createDirectory();
    dir().getChildFile("memory-mode.txt").replaceWithText(on ? "saver" : "full");
    if (server_ || state_.load() == State::Ready || state_.load() == State::Starting) {
        stop();
        juce::Thread::launch([this] { start(); });
    }
}

void AiEngine::stop() {
    if (server_) {
        auto p = std::move(server_);
        p->kill();
    }
    if (state_.load() != State::NotInstalled) state_ = State::Stopped;
}

AiEngine::Reply AiEngine::http(const std::string& method, const std::string& path, const std::string& body, int timeoutMs) {
    Reply r;
    juce::StreamingSocket s;
    if (!s.connect("127.0.0.1", port_, 3000)) {
        r.error = "The AI engine isn't running.";
        return r;
    }
    const std::string req = method + " " + path + " HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(port_) +
                            "\r\nConnection: close\r\nAccept: */*\r\nContent-Type: application/json\r\nContent-Length: " +
                            std::to_string(body.size()) + "\r\n\r\n" + body;
    if (s.write(req.data(), static_cast<int>(req.size())) != static_cast<int>(req.size())) {
        r.error = "Couldn't send to the AI engine.";
        return r;
    }
    std::string resp;
    std::vector<char> buf(1 << 16);
    const double deadline = juce::Time::getMillisecondCounterHiRes() + timeoutMs;
    while (juce::Time::getMillisecondCounterHiRes() < deadline) {
        const int ready = s.waitUntilReady(true, 500);
        if (ready < 0) break;
        if (ready == 0) continue;
        const int n = s.read(buf.data(), static_cast<int>(buf.size()), false);
        if (n <= 0) break;
        resp.append(buf.data(), static_cast<size_t>(n));
    }
    const auto headerEnd = resp.find("\r\n\r\n");
    if (headerEnd == std::string::npos) {
        r.error = "No reply from the AI engine.";
        return r;
    }
    const std::string head = resp.substr(0, headerEnd);
    std::string payload = resp.substr(headerEnd + 4);
    r.status = juce::String(head).fromFirstOccurrenceOf(" ", false, false).getIntValue();
    if (juce::String(head).toLowerCase().contains("transfer-encoding: chunked")) {
        std::string out;
        size_t pos = 0;
        while (pos < payload.size()) {
            const auto eol = payload.find("\r\n", pos);
            if (eol == std::string::npos) break;
            const auto len = std::stoul(payload.substr(pos, eol - pos), nullptr, 16);
            if (len == 0) break;
            out.append(payload, eol + 2, len);
            pos = eol + 2 + len + 2;
        }
        payload = std::move(out);
    }
    r.body = std::move(payload);
    return r;
}

bool AiEngine::ensureModel(const std::string& model, juce::String& error) {
    if (model == loadedModel_) return true;
    log("Switching the AI engine to " + juce::String(model) + "...");
    ynot::Json b = ynot::Json::object();
    b["model"] = model;
    b["slot"] = static_cast<int64_t>(1);
    b["init_llm"] = true;
    const auto r = http("POST", "/v1/init", b.dump(), 30 * 60 * 1000);
    if (r.status != 200) {
        error = "Couldn't load the " + juce::String(model) + " model: " + juce::String(r.error.empty() ? r.body.substr(0, 300) : r.error);
        return false;
    }
    loadedModel_ = model;
    return true;
}

AiEngine::Outcome AiEngine::runTask(const ynot::Json& body, const std::atomic<bool>& cancel,
                                    const std::function<void(const juce::String&)>& progress) {
    Outcome o;
    if (!ensureModel(body.getString("model", ynot::kAiTurboModel), o.error)) return o;
    progress("Sending to the AI engine...");
    const auto rel = http("POST", "/release_task", body.dump(), 60000);
    const auto id = ynot::aiParseTaskId(rel.body);
    if (rel.status != 200 || id.empty()) {
        o.error = "The AI engine refused the request: " +
                  juce::String(rel.error.empty() ? ynot::aiRefusalReason(rel.body) : rel.error);
        log(o.error);
        return o;
    }
    const double t0 = juce::Time::getMillisecondCounterHiRes();
    ynot::AiTaskStatus st;
    while (true) {
        if (cancel.load()) {
            o.error = "Cancelled.";
            return o;
        }
        ynot::Json q = ynot::Json::object();
        ynot::Json ids = ynot::Json::array();
        ids.push(id);
        q["task_id_list"] = ids;
        const auto r = http("POST", "/query_result", q.dump(), 30000);
        st = ynot::aiParseQueryResult(r.body, id);
        if (st.status != 0) break;
        const int secs = static_cast<int>((juce::Time::getMillisecondCounterHiRes() - t0) / 1000);
        progress("Generating... " + juce::String(secs / 60) + ":" + juce::String(secs % 60).paddedLeft('0', 2));
        juce::Thread::sleep(1000);
    }
    if (st.status != 1) {
        o.error = juce::String(st.error);
        log("The AI engine couldn't make it: " + o.error);
        // Once more without the optional planning step (the engine's language model), which
        // is what fails when that model can't load on this computer.
        if (body.getBool("thinking", false) || body.contains("sample_mode")) {
            progress("Trying again without the planning step...");
            return runTask(ynot::aiWithoutPlanning(body), cancel, progress);
        }
        return o;
    }
    progress("Downloading the result...");
    int i = 0;
    for (const auto& f : st.files) {
        const auto r = http("GET", f, {}, 10 * 60 * 1000);
        if (r.status != 200 || r.body.empty()) {
            o.error = "Couldn't download the result.";
            return o;
        }
        const auto file = workDir().getChildFile("result-" + juce::String(juce::Time::currentTimeMillis()) + "-" + juce::String(i++) + ".wav");
        file.replaceWithData(r.body.data(), r.body.size());
        auto d = decodeAudioFile(file);
        file.deleteFile();
        if (!d.ok) {
            o.error = "Couldn't read the result: " + d.error;
            return o;
        }
        o.audio.push_back(std::move(d.audio));
    }
    o.ok = true;
    o.bpm = st.bpm;
    o.key = st.key;
    return o;
}

bool AiEngine::runCommand(const ynot::ToolCommand& c, const std::atomic<bool>& cancel, juce::String& tail) {
    log("$ " + juce::String(c.label));
    return runLogged(*this, commandArgv(c), cancel, tail) == 0;
}

}  // namespace ynotapp
