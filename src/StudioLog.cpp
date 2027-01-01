// The log and string list Tessera's window code (Fonts / OreTheme) expects, outside the game:
// lines go to %LOCALAPPDATA%\TesseraStudio\studio.log and the debugger.
#include "Manual.h"
#include "StudioText.h"

#include "ui/MenuMetrics.h"
#include "ui/PackTexts.h"
#include "ui/UiCommon.h"

#include <Windows.h>

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <mutex>

namespace tessera::ui {

void setLogger(ll::io::Logger*) {}
void setTraceFile(std::string const&) {}

namespace {
std::mutex    gMutex;
std::ofstream gFile;
bool          gOpened = false;
} // namespace

namespace log {
void write(int level, std::string const& message) {
    std::lock_guard lock(gMutex);
    if (!gOpened) {
        gOpened = true;
        auto const dir = studio::dataDir();
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        gFile.open(dir / "studio.log", std::ios::trunc);
    }
    auto const        now  = std::chrono::current_zone()->to_local(std::chrono::system_clock::now());
    std::string const line = std::format("{:%H:%M:%S} {} {}\n", std::chrono::floor<std::chrono::seconds>(now),
                                         level == 2 ? "ERROR" : level == 1 ? "WARN " : "INFO ", message);
    if (gFile) gFile << line << std::flush;
    OutputDebugStringA(line.c_str());
}
} // namespace log

std::vector<std::string> allStrings() { return studio::allTexts(); }

namespace menu {
// The letters the title font needs: here any of Studio's own words may stand in a title.
std::array<char const*, 4> titles() {
    static std::string const all = [] {
        std::string s = "→";
        for (char c = ' '; c <= '~'; ++c) s += c;
        for (auto const& text : studio::allTexts()) s += text;
        for (auto const lang : {studio::Lang::Hant, studio::Lang::Hans, studio::Lang::En})
            for (auto const& chapter : studio::manualChapters(lang)) s += chapter.title;
        return s;
    }();
    return {all.c_str(), "", "", ""};
}
} // namespace menu

// Tessera times its own window with these; nothing is measured here.
namespace menumetrics {
Scope::Scope(std::string_view stage) : mStage(stage) {}
Scope::~Scope() = default;
} // namespace menumetrics

} // namespace tessera::ui

namespace tessera::studio {
std::filesystem::path dataDir() {
    wchar_t buf[MAX_PATH]{};
    DWORD   n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    return (n ? std::filesystem::path(buf) : std::filesystem::temp_directory_path()) / L"TesseraStudio";
}
} // namespace tessera::studio
