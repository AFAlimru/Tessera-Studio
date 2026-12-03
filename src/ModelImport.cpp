#include "ModelImport.h"

#include "JavaModel.h"
#include "PackEdit.h"
#include "StudioText.h"

#include <algorithm>
#include <cmath>

namespace tessera::studio {

namespace {

std::string base64Decode(std::string_view in) {
    static auto const table = [] {
        std::array<int, 256> t{};
        t.fill(-1);
        char const* chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        for (int i = 0; i < 64; ++i) t[uint8_t(chars[i])] = i;
        return t;
    }();
    std::string out;
    int         val = 0, bits = -8;
    for (unsigned char c : in) {
        if (table[c] < 0) continue;
        val = (val << 6) + table[c];
        bits += 6;
        if (bits >= 0) {
            out.push_back(char((val >> bits) & 0xFF));
            bits -= 8;
        }
    }
    return out;
}

char const* kFaces[6] = {"down", "up", "north", "south", "west", "east"};

// Java allows one axis and -45..45 in steps of 22.5.
bool javaRotation(Json const& rot, std::string& axis, float& angle) {
    if (!rot.is_array() || rot.size() != 3) return true;
    int   nonZero = 0;
    float a[3];
    for (size_t i = 0; i < 3; ++i) {
        a[i] = rot[i].get<float>();
        if (std::abs(a[i]) > 0.01f) ++nonZero, axis = "xyz"[i], angle = a[i];
    }
    if (nonZero == 0) {
        axis.clear();
        return true;
    }
    if (nonZero > 1) return false;
    float const snapped = std::round(angle / 22.5f) * 22.5f;
    if (std::abs(snapped) > 45.f || std::abs(snapped - angle) > 0.01f) return false;
    angle = snapped;
    return true;
}

ImportedModel fromBlockbench(fs::path const& packFolder, Json const& bb, std::string const& name, std::string& error) {
    ImportedModel out;
    // Texture resolution: UVs in a .bbmodel are in these units; Java models use 0..16.
    float resW = 16, resH = 16;
    if (auto r = bb.find("resolution"); r != bb.end() && r->is_object()) resW = r->value("width", 16.f), resH = r->value("height", 16.f);
    Json model = {{"textures", Json::object()}, {"elements", Json::array()}};
    if (auto tx = bb.find("textures"); tx != bb.end() && tx->is_array())
        for (size_t i = 0; i < tx->size(); ++i) {
            auto const& t   = (*tx)[i];
            std::string src = t.value("source", std::string{});
            std::string png;
            if (auto comma = src.find("base64,"); comma != std::string::npos) png = base64Decode(std::string_view(src).substr(comma + 7));
            else if (std::string const p = t.value("path", std::string{}); !p.empty())
                if (auto d = readFile(pathOf(p))) png = *d;
            if (png.empty() || !java::decodePng(png)) {
                out.notes.push_back(tr(T().noteNoPicture, i + 1));
                continue;
            }
            std::string const tname = "block/" + name + (tx->size() > 1 ? "_" + std::to_string(i) : "");
            writeFile(texturePath(packFolder, tname), png);
            model["textures"][std::to_string(i)] = "minecraft:" + tname;
            if (i == 0) model["textures"]["particle"] = "minecraft:" + tname;
            out.textures.push_back(tname);
            if (i == 0)
                if (auto img = java::decodePng(png); img && t.contains("uv_width")) resW = t.value("uv_width", resW), resH = t.value("uv_height", resH);
        }
    size_t skipped = 0;
    if (auto els = bb.find("elements"); els != bb.end() && els->is_array())
        for (auto const& e : *els) {
            if (e.value("type", std::string{"cube"}) != "cube" || !e.contains("from") || !e.contains("to")) {
                ++skipped;
                continue;
            }
            Json je = {{"from", e["from"]}, {"to", e["to"]}, {"faces", Json::object()}};
            if (e.contains("name")) je["name"] = e["name"];
            std::string axis;
            float       angle = 0;
            if (!javaRotation(e.value("rotation", Json::array({0, 0, 0})), axis, angle)) {
                out.notes.push_back(tr(T().noteRotation, e.value("name", std::string{"?"})));
            } else if (!axis.empty())
                je["rotation"] = {{"origin", e.value("origin", Json::array({8, 8, 8}))}, {"axis", axis}, {"angle", angle}};
            if (auto fs = e.find("faces"); fs != e.end() && fs->is_object())
                for (char const* f : kFaces) {
                    auto it = fs->find(f);
                    if (it == fs->end() || !it->is_object()) continue;
                    auto const& face = *it;
                    if (face.contains("texture") && face["texture"].is_null()) continue; // no texture: not drawn
                    Json jf = Json::object();
                    if (auto uv = face.find("uv"); uv != face.end() && uv->is_array() && uv->size() == 4)
                        jf["uv"] = {(*uv)[0].get<float>() * 16 / resW, (*uv)[1].get<float>() * 16 / resH, (*uv)[2].get<float>() * 16 / resW,
                                    (*uv)[3].get<float>() * 16 / resH};
                    int const tex = face.value("texture", 0);
                    jf["texture"] = "#" + std::to_string(tex);
                    if (int r = face.value("rotation", 0)) jf["rotation"] = r;
                    if (face.contains("tint") && face["tint"].is_number() && face["tint"].get<int>() >= 0) jf["tintindex"] = face["tint"];
                    if (face.contains("cullface") && face["cullface"].is_string() && !face["cullface"].get<std::string>().empty()) jf["cullface"] = face["cullface"];
                    je["faces"][f] = jf;
                }
            model["elements"].push_back(je);
        }
    if (skipped) out.notes.push_back(tr(T().noteNonCube, skipped));
    if (model["elements"].empty()) {
        error = "no cubes";
        return {};
    }
    if (bb.value("ambientocclusion", true) == false) model["ambientocclusion"] = false;
    out.model = "block/" + name;
    writeFile(packFolder / "assets" / "minecraft" / "models" / "block" / pathOf(name + ".json"), model.dump(2));
    return out;
}

ImportedModel fromJava(fs::path const& packFolder, fs::path const& file, Json model, std::string const& name, std::string& error) {
    ImportedModel out;
    // Textures: those the pack does not have yet are looked for next to the model file.
    if (auto tx = model.find("textures"); tx != model.end() && tx->is_object())
        for (auto& [k, v] : tx->items()) {
            if (!v.is_string() || v.get<std::string>().starts_with("#")) continue;
            std::string const tname = normalName(v.get<std::string>());
            if (fs::exists(texturePath(packFolder, tname))) continue;
            std::string const leaf = tname.substr(tname.rfind('/') + 1);
            fs::path const    dir  = file.parent_path();
            std::optional<fs::path> found;
            for (fs::path const& c : {dir / pathOf(leaf + ".png"), dir / "textures" / pathOf(tname + ".png"), dir / pathOf(tname + ".png"),
                                      dir.parent_path() / "textures" / pathOf(tname + ".png")})
                if (fs::exists(c)) {
                    found = c;
                    break;
                }
            if (!found) {
                std::error_code ec;
                for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
                    if (it->path().filename() == pathOf(leaf + ".png")) {
                        found = it->path();
                        break;
                    }
            }
            if (found) {
                if (auto d = readFile(*found); d && writeFile(texturePath(packFolder, tname), *d)) out.textures.push_back(tname);
            } else out.notes.push_back(tr(T().notePictureMissing, tname));
        }
    if (!model.contains("elements") && !model.contains("parent")) {
        error = "no elements";
        return {};
    }
    out.model = "block/" + name;
    writeFile(packFolder / "assets" / "minecraft" / "models" / "block" / pathOf(name + ".json"), model.dump(2));
    return out;
}

} // namespace

ImportedModel importModel(fs::path const& packFolder, fs::path const& file, std::string& error) {
    auto text = readFile(file);
    if (!text) {
        error = "cannot read";
        return {};
    }
    auto j = Json::parse(*text, nullptr, false, true);
    if (!j.is_object()) {
        error = "not JSON";
        return {};
    }
    std::string const name = resourceName(u8(file.stem()));
    if (j.contains("meta") && j["meta"].is_object() && j["meta"].contains("format_version")) return fromBlockbench(packFolder, j, name, error);
    return fromJava(packFolder, file, std::move(j), name, error);
}

} // namespace tessera::studio
