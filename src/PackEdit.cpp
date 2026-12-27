#include "PackEdit.h"

#include "BedrockVanilla.h"
#include "StateEdit.h"

#include <Windows.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <cstring>

namespace tessera::studio {

std::string resourceName(std::string const& stem) {
    std::string out;
    for (unsigned char c : stem) {
        if (c >= 'A' && c <= 'Z') out += char(c - 'A' + 'a');
        else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.') out += char(c);
        else if (!out.empty() && out.back() != '_') out += '_';
    }
    while (!out.empty() && (out.back() == '_' || out.back() == '.')) out.pop_back();
    if (out.empty()) out = "texture";
    return out;
}

bool resourceNameLoses(std::string const& stem) {
    return std::any_of(stem.begin(), stem.end(), [](char c) { return (unsigned char)c >= 0x80; }) || resourceName(stem) == "texture";
}

fs::path texturePath(fs::path const& packFolder, std::string const& javaName) {
    if (javaName.starts_with("bedrock:")) return packFolder / pathOf(javaName.substr(8) + ".png"); // the game's own picture, overridden
    if (javaName.starts_with("optifine/")) return packFolder / "assets" / "minecraft" / pathOf(javaName + ".png"); // a connected-texture tile
    return packFolder / "assets" / "minecraft" / "textures" / pathOf(javaName + ".png");
}

std::vector<std::string> importReplaces(fs::path const& packFolder, std::vector<fs::path> const& files, bool items) {
    std::vector<std::string> out;
    for (auto const& f : files) {
        std::string const stem = u8(f.stem()), name = std::string(items ? "item/" : "block/") + resourceName(stem);
        if (resourceNameLoses(stem)) continue; // (gets a name of its own)
        auto const old = readFile(texturePath(packFolder, name));
        if (!old || std::find(out.begin(), out.end(), name) != out.end()) continue;
        auto const data = readFile(f);
        if (data && *data != *old) out.push_back(name);
    }
    return out;
}

std::vector<std::string> importTextures(fs::path const& packFolder, std::vector<fs::path> const& files, bool items,
                                        std::vector<std::string>& failed, bool keepBoth) {
    std::vector<std::string> made;
    for (auto const& f : files) {
        auto data = readFile(f);
        if (!data || !java::decodePng(*data)) {
            failed.push_back(u8(f.filename()));
            continue;
        }
        std::string const stem = u8(f.stem());
        bool const        own  = keepBoth || resourceNameLoses(stem);
        std::string const name = freeName(std::string(items ? "item/" : "block/") + resourceName(stem), [&](std::string const& n) {
            if (std::find(made.begin(), made.end(), n) != made.end()) return true;
            if (!own) return false;
            auto const there = readFile(texturePath(packFolder, n));
            return there && *there != *data; // (the same picture again: its name)
        });
        if (auto const old = readFile(texturePath(packFolder, name)); old && *old != *data) moveToRecycleBin(texturePath(packFolder, name));
        if (!writeFile(texturePath(packFolder, name), *data)) {
            failed.push_back(u8(f.filename()));
            continue;
        }
        made.push_back(name);
    }
    return made;
}

std::vector<std::string> packTextures(java::Assets const& pack) {
    std::vector<std::string> out;
    std::string const        prefix = "assets/minecraft/textures/";
    for (auto const& p : pack.list(prefix)) {
        if (!p.ends_with(".png")) continue;
        std::string name = p.substr(prefix.size(), p.size() - prefix.size() - 4);
        if (name.starts_with("block/") || name.starts_with("item/")) out.push_back(std::move(name));
    }
    std::sort(out.begin(), out.end());
    return out;
}

ShapeInfo shapeInfo(Shape shape) {
    switch (shape) {
    case Shape::Column: return {"block/cube_column", {"end", "side"}};
    case Shape::BottomTop: return {"block/cube_bottom_top", {"top", "bottom", "side"}};
    case Shape::Orientable: return {"block/orientable", {"front", "side", "top"}};
    case Shape::Cross: return {"block/cross", {"cross"}};
    default: return {"block/cube_all", {"all"}};
    }
}

bool addBlock(fs::path const& packFolder, std::string const& javaBlock, Shape shape, std::vector<std::string> const& textures) {
    ShapeInfo const info = shapeInfo(shape);
    if (textures.size() != info.slots.size()) return false;
    Json model = {{"parent", std::string("minecraft:") + info.parent}, {"textures", Json::object()}};
    for (size_t i = 0; i < textures.size(); ++i) model["textures"][info.slots[i]] = "minecraft:" + textures[i];
    model["textures"]["particle"] = "minecraft:" + textures.back();
    fs::path const mc = packFolder / "assets" / "minecraft";
    if (!writeFile(mc / "models" / "block" / pathOf(javaBlock + ".json"), model.dump(2))) return false;
    Placement const look{"block/" + javaBlock};
    // A front, or ends and sides: they follow the block's direction (a furnace's facing, a log's axis, a barrel's lid).
    Blockstate        bs;
    std::string const dir = shape == Shape::Orientable || shape == Shape::Column || shape == Shape::BottomTop ? directionProperty(statesOf(javaBlock)) : std::string{};
    if (!dir.empty()) {
        std::string const from = dir == "axis" ? "y" : shape == Shape::Orientable ? "north" : "up"; // how the model itself stands
        auto const&       props = statesOf(javaBlock).props;
        auto const        vals  = std::find_if(props.begin(), props.end(), [&](auto const& e) { return e.first == dir; });
        if (std::find(vals->second.begin(), vals->second.end(), from) != vals->second.end()) {
            bs.variants.emplace_back(dir + "=" + from, std::vector<Placement>{look});
            std::string error;
            applyToDirections(bs, javaBlock, {{dir, from}}, dir, error);
        }
    }
    if (bs.variants.empty()) { // a multipart part without "when" applies to every state of the block
        bs.multipart = true;
        bs.parts.push_back({nullptr, {look}});
    }
    return saveBlockstate(packFolder, javaBlock, bs);
}

namespace {

// `text` with the names changed that say `from`; nothing when none does. A model's "parent" and a texture can have the
// same name, so the key before a value tells which it is.
std::optional<std::string> renamedIn(std::string const& path, std::string const& text, bool model, std::string const& from, std::string const& to) {
    auto const other = [&](std::string const& v) -> std::optional<std::string> {
        if (v == from) return to;
        if (from.find(':') == std::string::npos && v == "minecraft:" + from) return "minecraft:" + to;
        return std::nullopt;
    };
    std::string out;
    bool        found = false;
    if (path.ends_with(".properties")) { // words of tiles=, texture=, model=...
        std::string const dir = model ? "models/" : "textures/", end = model ? ".json" : ".png";
        for (size_t i = 0; i < text.size();) {
            size_t j = i;
            while (j < text.size() && !std::strchr(" \t\r\n=", text[j])) ++j;
            std::string word = text.substr(i, j - i), head, tail;
            for (std::string const& h : {"assets/minecraft/" + dir, "minecraft:" + dir, dir})
                if (word.starts_with(h)) {
                    head = h, word.erase(0, h.size());
                    break;
                }
            if (word.ends_with(end)) tail = end, word.resize(word.size() - end.size());
            bool const key = j < text.size() && text[j] == '=' && (i == 0 || text[i - 1] == '\n');
            if (auto n = key ? std::nullopt : other(word)) out += head + *n + tail, found = true;
            else out += text.substr(i, j - i);
            if (j < text.size()) out += text[j++];
            i = j;
        }
        return found ? std::optional(out) : std::nullopt;
    }
    std::string key;
    for (size_t i = 0; i < text.size();) {
        if (text[i] == '/' && i + 1 < text.size() && text[i + 1] == '/') { // a comment
            size_t const e = std::min(text.find('\n', i), text.size());
            out += text.substr(i, e - i), i = e;
            continue;
        }
        if (text[i] != '"') {
            out += text[i++];
            continue;
        }
        size_t j = i + 1;
        while (j < text.size() && text[j] != '"') j += text[j] == '\\' ? 2 : 1;
        j = std::min(j, text.size());
        std::string const s    = text.substr(i + 1, j - i - 1);
        size_t const      next = text.find_first_not_of(" \t\r\n", std::min(j + 1, text.size()));
        bool const        isKey = next != std::string::npos && text[next] == ':';
        if (isKey) key = s;
        bool const names = !isKey && (key == "parent" || key == "model" || key == "base") == model;
        auto const n     = names ? other(s) : std::nullopt;
        out += '"' + n.value_or(s);
        found |= n.has_value();
        if (j < text.size()) out += '"', ++j;
        i = j;
    }
    return found ? std::optional(out) : std::nullopt;
}

bool canName(std::string const& path, bool model) {
    auto const ns = path.starts_with("assets/") ? path.find('/', 7) : std::string::npos;
    if (ns == std::string::npos) return false;
    std::string_view const in = std::string_view(path).substr(ns + 1);
    if (path.ends_with(".properties")) return in.starts_with("optifine/") || in.starts_with("mcpatcher/");
    return path.ends_with(".json") && (in.starts_with("models/") || (model && (in.starts_with("blockstates/") || in.starts_with("items/"))));
}

} // namespace

std::vector<std::string> assetUsers(java::Assets const& pack, bool model, std::string const& name) {
    std::vector<std::string> out;
    for (auto const& p : pack.list("assets/"))
        if (canName(p, model))
            if (auto t = pack.read(p); t && t->find(name) != std::string::npos && renamedIn(p, *t, model, name, name)) out.push_back(p);
    return out;
}

std::optional<size_t> renameAsset(fs::path const& packFolder, java::Assets const& pack, bool model, std::string const& from, std::string const& to, std::string& error) {
    std::string const unreadable = std::exchange(error, {}); // the caller's words for a file that cannot be read
    auto const fileOf = [&](std::string const& n) { return model ? packFolder / pathOf(assetPath(n, "models", ".json")) : texturePath(packFolder, n); };
    std::vector<std::pair<fs::path, fs::path>> moves{{fileOf(from), fileOf(to)}};
    std::error_code ec;
    if (!model) {
        for (char const* map : {"_n", "_s", "_e"})
            if (fs::exists(fileOf(from + map), ec) && !fs::exists(fileOf(to + map), ec)) moves.push_back({fileOf(from + map), fileOf(to + map)});
        for (size_t i = 0, n = moves.size(); i < n; ++i) {
            fs::path a = moves[i].first, b = moves[i].second;
            a += ".mcmeta", b += ".mcmeta";
            if (fs::exists(a, ec)) moves.push_back({a, b});
        }
    }
    auto const undo = [&](size_t made) { // the copies made so far go again
        for (size_t i = 0; i < made; ++i) fs::remove(moves[i].second, ec);
    };
    for (size_t i = 0; i < moves.size(); ++i) {
        auto const data = readFile(moves[i].first);
        if (!data || fs::exists(moves[i].second, ec) || !writeFile(moves[i].second, *data)) {
            error = !data ? u8(moves[i].first.filename()) + ": " + unreadable : u8(moves[i].second.filename()) + (writeError().empty() ? "" : ": " + writeError());
            undo(i);
            return std::nullopt;
        }
    }
    size_t changed = 0;
    for (auto const& p : assetUsers(pack, model, from)) {
        auto const text = readFile(packFolder / pathOf(p));
        auto const now  = text ? renamedIn(p, *text, model, from, to) : std::nullopt;
        if (!now) continue;
        if (!writeFile(packFolder / pathOf(p), *now)) { // both names are there then, and every file still finds its own
            error = p + (writeError().empty() ? "" : ": " + writeError());
            return std::nullopt;
        }
        ++changed;
    }
    for (auto const& m : moves) fs::remove(m.first, ec);
    return changed;
}

bool hasBlockstate(java::Assets const& pack, std::string const& javaBlock) {
    return pack.read("assets/minecraft/blockstates/" + javaBlock + ".json").has_value();
}

std::optional<std::string> vanillaPng(std::string const& javaName, java::Assets const* jar, BedrockVanilla const* game) {
    if (jar)
        if (auto d = jar->read("assets/minecraft/textures/" + javaName + ".png")) return d;
    if (game)
        if (auto img = game->texture(javaName)) return java::encodePng(*img);
    return std::nullopt;
}

bool openInEditor(fs::path const& file, fs::path const& editor) {
    if (!editor.empty()) {
        std::wstring cmd = L"\"" + editor.wstring() + L"\" \"" + file.wstring() + L"\"";
        STARTUPINFOW        si{sizeof(si)};
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(editor.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, file.parent_path().c_str(), &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return true;
        }
        return false;
    }
    if (INT_PTR(ShellExecuteW(nullptr, L"edit", file.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32) return true;
    return INT_PTR(ShellExecuteW(nullptr, L"open", file.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
}

void revealInExplorer(fs::path const& file) {
    std::wstring const args = L"/select,\"" + file.wstring() + L"\"";
    ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}

bool moveToRecycleBin(fs::path const& file) {
    std::wstring from = file.wstring();
    from.push_back(L'\0'); // double-null-terminated list
    SHFILEOPSTRUCTW op{};
    op.wFunc  = FO_DELETE;
    op.pFrom  = from.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
}

bool staysInside(std::string const& name) {
    if (name.empty() || name.find(':') != std::string::npos || name.find('\0') != std::string::npos) return false; // "C:/x", a stream of a file
    fs::path const p = pathOf(name);
    if (p.has_root_path()) return false; // "/x", "\\server\x"
    return std::none_of(p.begin(), p.end(), [](fs::path const& part) { // ("..." and ".. " are ".." to Windows)
        std::wstring s = part.wstring();
        while (!s.empty() && s.back() == L' ') s.pop_back();
        return s.size() >= 2 && s.find_first_not_of(L'.') == std::wstring::npos;
    });
}

bool unpackTo(java::Assets const& pack, fs::path const& folder, size_t& files, size_t& skipped) {
    files = skipped = 0;
    for (auto const& name : pack.list("")) {
        if (name.empty() || name.ends_with("/")) continue;
        auto d = staysInside(name) ? pack.read(name) : std::nullopt;
        if (!d) {
            ++skipped;
            continue;
        }
        if (!writeFile(folder / pathOf(name), *d)) return false;
        ++files;
    }
    return files > 0;
}

} // namespace tessera::studio
