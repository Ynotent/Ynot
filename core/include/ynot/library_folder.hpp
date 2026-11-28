// Library folders: a folder the user downloads songs and stems into from an outside service
// (Suno and other AI music tools have no public sync API, so Ynot watches the folder their
// downloads land in). Files show up in Ynot when they've finished downloading.
#pragma once

#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "ynot/model.hpp"

namespace ynot {

struct LibraryFile {
    std::string path;       // full path
    std::string name;       // file name
    std::string group;      // sub-folder relative to the library ("" at the top), e.g. one song's stems
    std::string stem;       // "Vocals", "Drums", "Bass", "Instrumental"... or "" for a full song
    int64_t size = 0;
    int64_t modified = 0;   // seconds since the epoch
};

bool isLibraryAudioFile(const std::string& fileName);  // wav, aif(f), flac, mp3, m4a, ogg
bool isPartialDownload(const std::string& fileName);    // .crdownload, .part, .download, .tmp, hidden
std::string guessStem(const std::string& fileName);

// Every finished audio file under `dir` (sub-folders included), newest first.
std::vector<LibraryFile> scanLibraryFolder(const std::string& dir);

// Reports files once they're complete: a file counts as ready when its size and time were
// the same on the previous poll (so half-downloaded files are skipped).
class LibraryWatcher {
public:
    void setFolder(const std::string& dir);
    const std::string& folder() const { return dir_; }
    // Files that became ready since the last poll and aren't in `known`.
    std::vector<LibraryFile> poll(const std::set<std::string>& known);

private:
    std::string dir_;
    std::vector<LibraryFile> last_;
    std::set<std::string> reported_;
};

// The clearance entry for audio made with an AI music service.
// Free plan: "not cleared" (free AI plans have been non-commercial), with a note.
// Paid plan (e.g. Suno Pro/Premier): "cleared", noting that the paid-plan terms allow
// commercial release, that recent terms tie that to songs downloaded from the service while
// subscribed, and that the user should keep proof of the subscription.
SampleCredit aiServiceCredit(const std::string& service, const std::string& mediaId, const std::string& fileName,
                             bool paidPlan = false);

// How many of the song's recordings came from an AI service (credits from aiServiceCredit),
// so sharing and live collaboration can warn before sending them to anyone.
int aiServiceMediaCount(const Project& p, const std::string& service);

// Locks a folder (and everything in it) to this computer account: owner-only access on
// macOS/Linux (rwx------ folders, rw------- files). Windows user folders are already private.
bool makeOwnerOnly(const std::string& path);

}  // namespace ynot
