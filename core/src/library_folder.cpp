#include "ynot/library_folder.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <map>

namespace ynot {
namespace fs = std::filesystem;

namespace {
std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
bool endsWith(const std::string& s, const std::string& e) {
    return s.size() >= e.size() && s.compare(s.size() - e.size(), e.size(), e) == 0;
}
}  // namespace

bool isLibraryAudioFile(const std::string& fileName) {
    const auto n = lower(fileName);
    for (const char* e : {".wav", ".aif", ".aiff", ".flac", ".mp3", ".m4a", ".ogg"})
        if (endsWith(n, e)) return !isPartialDownload(fileName);
    return false;
}

bool isPartialDownload(const std::string& fileName) {
    const auto n = lower(fileName);
    if (n.empty() || n[0] == '.' || n.rfind("~$", 0) == 0) return true;
    for (const char* e : {".crdownload", ".part", ".download", ".tmp", ".partial"})
        if (endsWith(n, e)) return true;
    return false;
}

std::string guessStem(const std::string& fileName) {
    const auto n = lower(fileName);
    const std::pair<const char*, const char*> stems[] = {
        {"instrumental", "Instrumental"}, {"acapella", "Vocals"}, {"a cappella", "Vocals"}, {"backing vocal", "Backing Vocals"},
        {"vocal", "Vocals"}, {"voice", "Vocals"}, {"drum", "Drums"}, {"percussion", "Percussion"},
        {"bass", "Bass"}, {"guitar", "Guitar"}, {"piano", "Keys"}, {"keyboard", "Keys"}, {"synth", "Synth"},
        {"string", "Strings"}, {"brass", "Brass"}, {"woodwind", "Woodwinds"}, {"fx", "FX"}, {"other", "Other"},
    };
    for (const auto& [key, name] : stems)
        if (n.find(key) != std::string::npos) return name;
    return {};
}

std::vector<LibraryFile> scanLibraryFolder(const std::string& dir) {
    std::vector<LibraryFile> out;
    std::error_code ec;
    if (dir.empty() || !fs::is_directory(dir, ec)) return out;
    const fs::path root(dir);
    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        if (it.depth() > 3) {  // a library, not the whole disk
            it.disable_recursion_pending();
            continue;
        }
        const auto& p = it->path();
        if (!it->is_regular_file(ec)) continue;
        const auto name = p.filename().string();
        if (!isLibraryAudioFile(name)) continue;
        LibraryFile f;
        f.path = p.string();
        f.name = name;
        f.group = p.parent_path() == root ? "" : fs::relative(p.parent_path(), root, ec).generic_string();
        f.stem = guessStem(name);
        f.size = static_cast<int64_t>(it->file_size(ec));
        const auto t = fs::last_write_time(p, ec);
        // The file clock's epoch differs between standard libraries: convert via "now" to Unix time.
        const auto sys = std::chrono::system_clock::now() +
                         std::chrono::duration_cast<std::chrono::system_clock::duration>(t - fs::file_time_type::clock::now());
        f.modified = std::chrono::duration_cast<std::chrono::seconds>(sys.time_since_epoch()).count();
        out.push_back(std::move(f));
    }
    std::sort(out.begin(), out.end(), [](const LibraryFile& a, const LibraryFile& b) {
        return a.modified != b.modified ? a.modified > b.modified : a.path < b.path;
    });
    return out;
}

void LibraryWatcher::setFolder(const std::string& dir) {
    if (dir == dir_) return;
    dir_ = dir;
    last_.clear();
    reported_.clear();
}

std::vector<LibraryFile> LibraryWatcher::poll(const std::set<std::string>& known) {
    auto now = scanLibraryFolder(dir_);
    std::map<std::string, const LibraryFile*> before;
    for (const auto& f : last_) before[f.path] = &f;
    std::vector<LibraryFile> ready;
    for (const auto& f : now) {
        if (known.count(f.path) || reported_.count(f.path)) continue;
        auto it = before.find(f.path);
        if (it == before.end() || it->second->size != f.size || it->second->modified != f.modified || f.size == 0)
            continue;  // new or still growing: check again next time
        reported_.insert(f.path);
        ready.push_back(f);
    }
    last_ = std::move(now);
    return ready;
}

SampleCredit aiServiceCredit(const std::string& service, const std::string& mediaId, const std::string& fileName,
                             bool paidPlan) {
    SampleCredit c;
    c.mediaId = mediaId;
    c.fileName = fileName;
    c.title = fileName;
    c.artist = service + " (AI-generated)";
    if (paidPlan) {
        c.masterOwner = "You (made on a paid " + service + " plan)";
        c.license = service + " paid plan: commercial use under " + service + "'s terms";
        c.notes = "Made with " + service + " on a paid plan, which allows commercial release. Keep proof you were "
                  "subscribed when it was made, use the file you downloaded from " + service +
                  ", and check " + service + "'s current terms if anything changes. " + service +
                  " doesn't promise that a copyright exists in AI output, so others may be able to make similar music.";
        c.status = ClearanceStatus::Cleared;
    } else {
        c.masterOwner = "Depends on your " + service + " plan when it was made";
        c.license = service + " terms of service";
        c.notes = "Made with " + service + ". Free plans have been non-commercial: you can't release this unless it "
                  "was made on a paid plan. If it was, mark it Cleared.";
        c.status = ClearanceStatus::Unknown;
    }
    return c;
}

int aiServiceMediaCount(const Project& p, const std::string& service) {
    int n = 0;
    const auto tag = service + " (AI-generated)";
    for (const auto& c : p.credits)
        if (c.artist == tag && p.findMedia(c.mediaId)) ++n;
    return n;
}

bool makeOwnerOnly(const std::string& path) {
#ifdef _WIN32
    (void)path;
    return true;
#else
    std::error_code ec;
    if (!fs::exists(path, ec)) return false;
    const auto dirPerms = fs::perms::owner_all;
    const auto filePerms = fs::perms::owner_read | fs::perms::owner_write;
    bool ok = true;
    auto apply = [&](const fs::path& p, bool dir) {
        fs::permissions(p, dir ? dirPerms : filePerms, fs::perm_options::replace, ec);
        ok = ok && !ec;
    };
    if (!fs::is_directory(path, ec)) {
        apply(path, false);
        return ok;
    }
    apply(path, true);
    fs::recursive_directory_iterator it(path, fs::directory_options::skip_permission_denied, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        if (it->is_symlink(ec)) continue;  // never follow links out of the folder
        if (it->is_directory(ec)) apply(it->path(), true);
        else if (it->is_regular_file(ec)) apply(it->path(), false);
    }
    return ok;
#endif
}

}  // namespace ynot
