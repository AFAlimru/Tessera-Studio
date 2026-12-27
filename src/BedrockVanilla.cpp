#include "BedrockVanilla.h"

#include "PackKit.h"

#include <Windows.h>

#include <algorithm>
#include <cstring>
#include <vector>

namespace tessera::studio {

namespace {

uint32_t rd32(std::string const& d, size_t at) {
    uint32_t v = 0;
    std::memcpy(&v, d.data() + at, 4);
    return v;
}

void readArchive(fs::path const& file, std::string const& dir, std::map<std::string, std::string>& into) {
    auto data = readFile(file);
    if (!data || data->size() < 16) return;
    uint32_t const count = rd32(*data, 8);
    size_t const   base  = 16 + size_t(count) * 256;
    if (base > data->size()) return;
    for (uint32_t i = 0; i < count; ++i) {
        size_t const e   = 16 + size_t(i) * 256;
        size_t const len = uint8_t((*data)[e]);
        if (len == 0 || len > 247) continue;
        std::string const name(data->data() + e + 1, len);
        uint32_t const    off = rd32(*data, e + 248), size = rd32(*data, e + 252);
        if (base + size_t(off) + size > data->size()) continue;
        into.insert_or_assign(dir + "/" + name, data->substr(base + off, size));
    }
}

fs::path envPath(wchar_t const* name) {
    wchar_t buf[MAX_PATH]{};
    DWORD   n = GetEnvironmentVariableW(name, buf, MAX_PATH);
    return n && n < MAX_PATH ? fs::path(buf) : fs::path();
}

} // namespace

std::optional<java::Image> decodeTga(std::string const& b) {
    if (b.size() < 18) return std::nullopt;
    auto const* p    = reinterpret_cast<uint8_t const*>(b.data());
    int const   type = p[2], bpp = p[16];
    int const   w = p[12] | (p[13] << 8), h = p[14] | (p[15] << 8);
    bool const  topDown = (p[17] & 0x20) != 0;
    if ((type != 2 && type != 10) || (bpp != 24 && bpp != 32) || w <= 0 || h <= 0 || p[1] != 0) return std::nullopt;
    size_t const px = size_t(bpp / 8);
    size_t       at = 18 + p[0];
    java::Image  img;
    img.width = w, img.height = h;
    img.pixels.assign(size_t(w) * size_t(h), 0);
    auto get = [&](uint32_t& out) {
        if (at + px > b.size()) return false;
        uint8_t const bl = p[at], g = p[at + 1], r = p[at + 2], a = px == 4 ? p[at + 3] : 255;
        out = uint32_t(r) | (uint32_t(g) << 8) | (uint32_t(bl) << 16) | (uint32_t(a) << 24);
        at += px;
        return true;
    };
    size_t const total = size_t(w) * size_t(h);
    size_t       i     = 0;
    auto put = [&](uint32_t c) {
        size_t const x = i % size_t(w), y = i / size_t(w);
        size_t const row = topDown ? y : size_t(h) - 1 - y;
        img.pixels[row * size_t(w) + x] = c;
        ++i;
    };
    while (i < total) {
        if (type == 2) {
            uint32_t c;
            if (!get(c)) return std::nullopt;
            put(c);
            continue;
        }
        if (at >= b.size()) return std::nullopt;
        uint8_t const head = p[at++];
        size_t const  n    = size_t(head & 0x7F) + 1;
        if (head & 0x80) {
            uint32_t c;
            if (!get(c)) return std::nullopt;
            for (size_t k = 0; k < n && i < total; ++k) put(c);
        } else
            for (size_t k = 0; k < n && i < total; ++k) {
                uint32_t c;
                if (!get(c)) return std::nullopt;
                put(c);
            }
    }
    return img;
}

namespace {

// One pack's block and item textures (later packs replace earlier ones, as the game stacks them).
void readPack(fs::path const& pack, std::map<std::string, std::string>& into) {
    std::error_code ec;
    fs::path const  archives = pack / "__brarchive" / "textures";
    for (auto it = fs::recursive_directory_iterator(archives, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file() || it->path().extension() != ".brarchive") continue;
        std::string rel = u8(fs::relative(it->path(), archives));
        rel.resize(rel.size() - std::string(".brarchive").size());
        if (!(rel.starts_with("blocks") || rel.starts_with("items") || rel.starts_with("colormap") || rel.starts_with("misc") || rel.starts_with("entity") || rel.starts_with("environment")))
            continue;
        readArchive(it->path(), "textures/" + rel, into);
    }
    for (char const* sub : {"textures/blocks", "textures/items", "textures/entity", "textures/environment"}) {
        fs::path const dir = pack / sub;
        for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (!it->is_regular_file()) continue;
            auto const ext = it->path().extension();
            if (ext != ".png" && ext != ".tga") continue;
            if (auto d = readFile(it->path())) into.insert_or_assign(u8(fs::relative(it->path(), pack)), std::move(*d));
        }
    }
}

// The pack's models (geometry files), normalised to {"tw", "th", "bones"} by identifier.
void readModels(fs::path const& pack, std::map<std::string, Json>& into) {
    std::map<std::string, std::string> files;
    std::error_code                    ec;
    readArchive(pack / "__brarchive" / "models.brarchive", "models", files);
    fs::path const dir = pack / "__brarchive" / "models";
    for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
        if (it->is_regular_file() && it->path().extension() == ".brarchive") readArchive(it->path(), "models/x", files);
    for (auto const& [name, text] : files) {
        auto j = Json::parse(text, nullptr, false, true);
        if (!j.is_object()) continue;
        if (j.contains("minecraft:geometry") && j["minecraft:geometry"].is_array()) { // 1.12+ files
            for (auto const& g : j["minecraft:geometry"]) {
                if (!g.is_object() || !g.contains("description")) continue;
                auto const& d = g["description"];
                into[d.value("identifier", std::string{})] = {{"tw", d.value("texture_width", 64)}, {"th", d.value("texture_height", 64)},
                                                              {"bones", g.value("bones", Json::array())}};
            }
            continue;
        }
        for (auto const& [k, g] : j.items()) { // the old format: "geometry.x[:parent]": {...}
            if (!k.starts_with("geometry.") || !g.is_object()) continue;
            std::string const id = k.substr(0, k.find(':'));
            into[id] = {{"tw", g.value("texturewidth", 64)}, {"th", g.value("textureheight", 64)}, {"bones", g.value("bones", Json::array())}};
        }
    }
}

// "vanilla_1.21.30" -> {1,21,30}; plain "vanilla" sorts first.
std::vector<int> packVersion(std::string const& name) {
    std::vector<int> v;
    if (!name.starts_with("vanilla_")) return v;
    int cur = 0;
    bool any = false;
    for (char c : name.substr(8)) {
        if (c >= '0' && c <= '9') cur = cur * 10 + (c - '0'), any = true;
        else if (c == '.') v.push_back(cur), cur = 0;
        else return {-1};
    }
    if (any) v.push_back(cur);
    return v;
}

} // namespace

std::unique_ptr<BedrockVanilla> BedrockVanilla::load(fs::path const& vanillaPack) {
    auto v   = std::unique_ptr<BedrockVanilla>(new BedrockVanilla());
    v->mRoot = vanillaPack;
    // The base pack and the versioned packs beside it (newer blocks live in those), oldest first.
    std::vector<std::pair<std::vector<int>, fs::path>> packs{{{}, vanillaPack}};
    std::error_code                                     ec;
    for (auto const& e : fs::directory_iterator(vanillaPack.parent_path(), ec)) {
        if (!e.is_directory()) continue;
        auto ver = packVersion(u8(e.path().filename()));
        if (!ver.empty() && ver[0] >= 0) packs.emplace_back(std::move(ver), e.path());
    }
    std::sort(packs.begin(), packs.end(), [](auto const& a, auto const& b) { return a.first < b.first; });
    for (auto const& [ver, pack] : packs) {
        readPack(pack, v->mFiles);
        readModels(pack, v->mGeometry);
        // Which picture each block face uses (blocks.json -> terrain_texture.json).
        if (auto t = readFile(pack / "textures" / "terrain_texture.json"))
            if (auto j = Json::parse(*t, nullptr, false, true); j.is_object() && j.contains("texture_data"))
                for (auto const& [k, e] : j["texture_data"].items()) {
                    Json const* tex = e.is_object() && e.contains("textures") ? &e["textures"] : nullptr;
                    if (!tex) continue;
                    Json const* first = tex->is_array() && !tex->empty() ? &(*tex)[0] : tex;
                    if (first->is_object() && first->contains("path")) first = &(*first)["path"];
                    if (first->is_string()) v->mTerrain[k] = first->get<std::string>();
                }
        if (auto t = readFile(pack / "textures" / "flipbook_textures.json"))
            if (auto j = Json::parse(*t, nullptr, false, true); j.is_array())
                for (auto const& e : j) {
                    if (!e.is_object() || !e.contains("flipbook_texture") || !e["flipbook_texture"].is_string()) continue;
                    Json a = Json::object();
                    if (auto f = e.find("ticks_per_frame"); f != e.end() && f->is_number_integer()) a["frametime"] = *f;
                    if (auto f = e.find("frames"); f != e.end() && f->is_array()) a["frames"] = *f;
                    v->mFlipbooks[e["flipbook_texture"].get<std::string>()] = {{"animation", a}};
                }
        if (auto b = readFile(pack / "blocks.json"))
            if (auto j = Json::parse(*b, nullptr, false, true); j.is_object())
                for (auto const& [k, e] : j.items()) {
                    if (!e.is_object() || !e.contains("textures")) continue;
                    auto const&               t = e["textures"];
                    std::array<std::string, 6> f;
                    if (t.is_string()) f.fill(t.get<std::string>());
                    else if (t.is_object()) {
                        std::string const side = t.value("side", std::string{});
                        f = {t.value("down", side), t.value("up", side), t.value("north", side), t.value("south", side), t.value("west", side),
                             t.value("east", side)};
                    } else continue;
                    v->mBlocks[k] = f;
                }
    }
    if (v->mFiles.empty()) return nullptr;
    return v;
}

std::unique_ptr<BedrockVanilla> BedrockVanilla::find() {
    std::vector<fs::path> candidates;
    std::error_code       ec;
    fs::path const        instances = envPath(L"LOCALAPPDATA") / "LeviLauncher" / "Instances";
    for (auto const& e : fs::directory_iterator(instances, ec))
        if (e.is_directory()) candidates.push_back(e.path() / "data" / "resource_packs" / "vanilla");
    for (wchar_t drive = L'C'; drive <= L'H'; ++drive) {
        fs::path const root = std::wstring{drive, L':', L'\\'};
        candidates.push_back(root / "XboxGames" / "Minecraft for Windows" / "Content" / "data" / "resource_packs" / "vanilla");
    }
    for (auto const& c : candidates) {
        if (!fs::exists(c / "manifest.json", ec)) continue;
        if (auto v = load(c)) return v;
    }
    return nullptr;
}

std::optional<java::Image> BedrockVanilla::decode(std::string const& path) const {
    if (auto it = mFiles.find(path + ".png"); it != mFiles.end())
        if (auto img = java::decodePng(it->second)) return img;
    if (auto it = mFiles.find(path + ".tga"); it != mFiles.end()) return decodeTga(it->second);
    return std::nullopt;
}

std::optional<std::array<std::string, 6>> BedrockVanilla::cubeFaces(std::string const& bedrockName, std::string const& javaBlock) const {
    std::array<std::string, 6> out;
    if (auto it = mBlocks.find(bedrockName); it != mBlocks.end()) {
        bool ok = true;
        for (size_t i = 0; i < 6; ++i) {
            auto t = mTerrain.find(it->second[i]);
            if (t == mTerrain.end() || !has(t->second)) {
                ok = false;
                break;
            }
            out[i] = "bedrock:" + t->second;
        }
        // blocks.json gives the front of a turning block on the south; Java models face north.
        if (ok) std::swap(out[2], out[3]);
        if (ok) return out;
    }
    // Newer blocks are not in blocks.json: guess Java-style names (Bedrock's names come from them).
    auto have = [&](std::string const& n) { return hasTexture(n); };
    std::string const b    = "block/" + javaBlock;
    std::string const side = have(b) ? b : have(b + "_side") ? b + "_side" : "";
    if (side.empty()) return std::nullopt;
    std::string const top    = have(b + "_top") ? b + "_top" : side;
    std::string const bottom = have(b + "_bottom") ? b + "_bottom" : top;
    std::string const front  = have(b + "_front") ? b + "_front" : side;
    return std::array<std::string, 6>{bottom, top, front, side, side, side};
}

bool BedrockVanilla::hasTexture(std::string const& javaName) const {
    std::string const dir = javaName.starts_with("item/") ? "textures/items/" : "textures/blocks/";
    for (auto const& name : java::bedrockTextureNames(javaName))
        if (has(dir + name)) return true;
    return false;
}

std::optional<java::Image> BedrockVanilla::texture(std::string const& javaName) const {
    std::string const dir = javaName.starts_with("item/") ? "textures/items/" : "textures/blocks/";
    return java::bedrockAsJava(javaName, [&](std::string const& name) { return decode(dir + name); });
}

nlohmann::json BedrockVanilla::animation(std::string const& name) const {
    std::string path; // the game's own picture behind the name
    if (name.starts_with("bedrock:")) path = name.substr(8);
    else {
        std::string const java = name.starts_with("minecraft:") ? name.substr(10) : name;
        std::string const dir  = java.starts_with("item/") ? "textures/items/" : "textures/blocks/";
        java::bedrockAsJava(java, [&](std::string const& n) {
            auto img = decode(dir + n);
            if (img) path = dir + n;
            return img;
        });
    }
    auto it = mFlipbooks.find(path);
    return it == mFlipbooks.end() ? Json() : it->second;
}

} // namespace tessera::studio
