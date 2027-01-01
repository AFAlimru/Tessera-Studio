// The tables are files for StructGen's library (it opens a folder), while Tessera Studio is one program that its
// updater swaps: so they travel in the program (xmake.lua packs them, one after another) and are written out once
// for each version of them.
#include "Tables.h"
#include "StudioText.h"

#include "core/java/Profiles.h"
#include "ui/UiCommon.h"

#include <Windows.h>

#include <charconv>
#include <filesystem>
#include <format>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace tessera::studio {
namespace {
namespace fs = std::filesystem;

std::string_view packed() {
    HRSRC const   res = FindResourceW(nullptr, L"BLOCKTABLES", MAKEINTRESOURCEW(10)); // RT_RCDATA
    HGLOBAL const mem = res ? LoadResource(nullptr, res) : nullptr;
    auto const*   at  = mem ? static_cast<char const*>(LockResource(mem)) : nullptr;
    return at ? std::string_view(at, SizeofResource(nullptr, res)) : std::string_view{};
}

std::string_view line(std::string_view& rest) {
    size_t const end = rest.find('\n');
    if (end == rest.npos) throw std::runtime_error("the packed tables are cut short");
    auto const l = rest.substr(0, end);
    rest.remove_prefix(end + 1);
    return l;
}

// "<hash>\n", then for each file "<size> <path>\n" and its bytes.
fs::path layDown(std::string_view data) {
    auto const      folder = dataDir() / "tables" / std::string(line(data));
    std::error_code ec;
    bool const      fresh = !fs::exists(folder, ec);
    while (!data.empty()) {
        auto const head  = line(data);
        size_t     size  = 0;
        auto const space = head.find(' ');
        auto const read  = std::from_chars(head.data(), head.data() + std::min(space, head.size()), size);
        if (space == head.npos || read.ec != std::errc{} || size > data.size()) throw std::runtime_error("the packed tables are damaged");
        fs::path const file = folder / std::string(head.substr(space + 1));
        if (fs::file_size(file, ec) != size || ec) {
            // Written beside and renamed: another window of the program may be reading them.
            fs::create_directories(file.parent_path());
            auto const part = fs::path(file) += std::format(".{}", GetCurrentProcessId());
            {
                std::ofstream out(part, std::ios::binary);
                out.write(data.data(), std::streamsize(size));
                if (!out.flush()) throw std::runtime_error("cannot write " + file.generic_string());
            }
            fs::rename(part, file);
        }
        data.remove_prefix(size);
    }
    if (fresh) // those an earlier version of the program left
        for (auto const& e : fs::directory_iterator(folder.parent_path(), ec))
            if (std::error_code left; e.path() != folder) fs::remove_all(e.path(), left);
    return folder;
}
} // namespace

bool loadTables() {
    try {
        auto const data = packed();
        if (data.empty()) throw std::runtime_error("the program holds no tables");
        // (Tessera's core looks for "versions" beside the data folder it is given)
        if (!java::profiles::load(layDown(data) / "data") || java::mappings()->empty()) throw std::runtime_error(java::profiles::report());
        ui::log::info("block tables: {}", java::profiles::report());
        return true;
    } catch (std::exception const& e) {
        ui::log::error("block tables: {}", e.what());
        return false;
    }
}
} // namespace tessera::studio
