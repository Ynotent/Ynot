#include <filesystem>
#include <chrono>
#include <cstdlib>
#include <fstream>

#include "helpers.hpp"
#include "test.hpp"

using namespace ynot;
namespace fs = std::filesystem;

namespace {
void writeFile(const fs::path& p, size_t bytes) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << std::string(bytes, 'x');
}
}  // namespace

TEST("library folder: finds finished audio, skips partial downloads, guesses stems") {
    const fs::path dir = th::tempDir("library");
    writeFile(dir / "Midnight Drive.mp3", 100);
    writeFile(dir / "Midnight Drive (Stems)" / "Midnight Drive - Vocals.wav", 100);
    writeFile(dir / "Midnight Drive (Stems)" / "Midnight Drive - Drums.wav", 100);
    writeFile(dir / "Midnight Drive (Stems)" / "Midnight Drive - Instrumental.wav", 100);
    writeFile(dir / "Next Song.wav.crdownload", 100);
    writeFile(dir / "notes.txt", 10);
    writeFile(dir / ".hidden.wav", 10);
    auto files = scanLibraryFolder(dir.string());
    CHECK_EQ(files.size(), size_t(4));
    int stems = 0;
    for (const auto& f : files) {
        if (f.group == "Midnight Drive (Stems)") ++stems;
        if (f.name == "Midnight Drive - Vocals.wav") CHECK_EQ(f.stem, std::string("Vocals"));
        if (f.name == "Midnight Drive - Instrumental.wav") CHECK_EQ(f.stem, std::string("Instrumental"));
        if (f.name == "Midnight Drive.mp3") CHECK(f.stem.empty() && f.group.empty());
    }
    CHECK_EQ(stems, 3);
    const auto now = std::chrono::duration_cast<std::chrono::seconds>(
                         std::chrono::system_clock::now().time_since_epoch()).count();
    CHECK(std::llabs(files[0].modified - now) < 600);  // real dates (Unix time), not the file clock's
    CHECK(scanLibraryFolder((dir / "missing").string()).empty());
}

TEST("library folder: the watcher reports a file once, after it stops growing") {
    const fs::path dir = th::tempDir("watch");
    LibraryWatcher w;
    w.setFolder(dir.string());
    CHECK(w.poll({}).empty());
    writeFile(dir / "song.wav", 100);
    CHECK(w.poll({}).empty());  // just appeared: maybe still downloading
    writeFile(dir / "song.wav", 200);
    CHECK(w.poll({}).empty());  // grew
    auto ready = w.poll({});
    CHECK_EQ(ready.size(), size_t(1));
    CHECK(w.poll({}).empty());  // only once
    writeFile(dir / "old.wav", 50);
    w.poll({});
    CHECK(w.poll({(dir / "old.wav").string()}).empty());  // already in the library list
}

TEST("library folder: AI-service credits start not cleared, with a note to check the plan") {
    const auto c = aiServiceCredit("Suno", "m1", "song.wav");
    CHECK(c.status == ClearanceStatus::Unknown);
    CHECK(needsClearance(c.status));
    CHECK(c.artist.find("Suno") != std::string::npos);
    CHECK(c.notes.find("plan") != std::string::npos);
    const auto paid = aiServiceCredit("Suno", "m2", "song.wav", true);
    CHECK(paid.status == ClearanceStatus::Cleared);
    CHECK(!needsClearance(paid.status));
    CHECK(paid.notes.find("proof") != std::string::npos);
}

TEST("library folder: the Suno folder is locked to this account; Suno audio in a song is counted") {
    const fs::path dir = th::tempDir("private");
    writeFile(dir / "stems" / "a.wav", 10);
    CHECK(makeOwnerOnly(dir.string()));
#ifndef _WIN32
    using P = fs::perms;
    CHECK((fs::status(dir).permissions() & (P::group_all | P::others_all)) == P::none);
    CHECK((fs::status(dir / "stems" / "a.wav").permissions() & (P::group_all | P::others_all)) == P::none);
    CHECK((fs::status(dir / "stems" / "a.wav").permissions() & P::owner_read) != P::none);
#endif
    Project p;
    p.media.push_back({"m1", "", "a.wav", 48000, 2, 10, "import"});
    p.media.push_back({"m2", "", "b.wav", 48000, 2, 10, "import"});
    setCredit(p, aiServiceCredit("Suno", "m1", "a.wav", true));
    CHECK_EQ(aiServiceMediaCount(p, "Suno"), 1);
}
