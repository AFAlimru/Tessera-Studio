#include "PackEdit.h"

#include "BedrockVanilla.h"

#include <Windows.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>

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

fs::path texturePath(fs::path const& packFolder, std::string const& javaName) {
    if (javaName.starts_with("optifine/")) return packFolder / "assets" / "minecraft" / pathOf(javaName + ".png"); // a connected-texture tile
    return packFolder / "assets" / "minecraft" / "textures" / pathOf(javaName + ".png");
}

std::vector<std::string> importTextures(fs::path const& packFolder, std::vector<fs::path> const& files, bool items,
                                        std::vector<std::string>& failed) {
    std::vector<std::string> made;
    for (auto const& f : files) {
        auto data = readFile(f);
        if (!data || !java::decodePng(*data)) {
            failed.push_back(u8(f.filename()));
            continue;
        }
        std::string const name = std::string(items ? "item/" : "block/") + resourceName(u8(f.stem()));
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
    // A multipart part without "when" applies to every state of the block.
    Json const state = {{"multipart", Json::array({{{"apply", {{"model", "minecraft:block/" + javaBlock}}}}})}};
    fs::path const mc = packFolder / "assets" / "minecraft";
    return writeFile(mc / "models" / "block" / pathOf(javaBlock + ".json"), model.dump(2))
        && writeFile(mc / "blockstates" / pathOf(javaBlock + ".json"), state.dump(2));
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

bool unpackTo(java::Assets const& pack, fs::path const& folder, size_t& files) {
    files = 0;
    for (auto const& name : pack.list("")) {
        if (name.empty() || name.ends_with("/") || name.find("..") != std::string::npos) continue;
        if (auto d = pack.read(name)) {
            if (!writeFile(folder / pathOf(name), *d)) return false;
            ++files;
        }
    }
    return files > 0;
}

} // namespace tessera::studio
