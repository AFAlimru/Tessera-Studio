// Tessera Studio - updating itself from the project's GitHub releases: check, download the
// Windows zip, swap the program file, start again.
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace tessera::studio::update {

char const* currentVersion(); // e.g. "0.1.0-alpha.1"

struct Release {
    std::string tag;     // "v0.1.0-alpha.2"
    std::string version; // "0.1.0-alpha.2"
    std::string name, notes, page, asset; // asset: the win-x64 zip's download address (or a local file in tests)
    bool        prerelease = false;
};

// <0 when a is older than b (semantic versions: 0.1.0-alpha.1 < 0.1.0-alpha.2 < 0.1.0 < 0.1.1).
int compareVersions(std::string const& a, std::string const& b);

// The releases, newest first. `feed` is the GitHub API address, or a local JSON file (tests).
std::optional<std::vector<Release>> fetchReleases(std::string const& feed, std::string& error);
// The newest release above the running version (prereleases only when asked), if any.
std::optional<Release> newestAbove(std::vector<Release> const& all, bool prereleases, std::string const& skip);

// Downloads `asset` and puts its TesseraStudio.exe in place of the running one (the running file is
// renamed aside and removed on a later start). `progress(done, total)` is called on the way.
bool install(Release const& r, std::function<void(uint64_t, uint64_t)> const& progress, std::string& error);
// Starts the program file again with the same arguments.
bool restart();
// Removes program files left aside by an earlier update.
void cleanupOld();

std::string defaultFeed(); // https://api.github.com/repos/AFAlimru/Tessera-Studio/releases

} // namespace tessera::studio::update
