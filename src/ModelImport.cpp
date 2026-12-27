#include "ModelImport.h"

#include "JavaModel.h"
#include "PackEdit.h"
#include "StudioText.h"

#include <algorithm>
#include <map>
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

// Java's form turns around one axis. The angle is kept as it is: Tessera draws any, old versions of Java only
// -45..45 in steps of 22.5 (`plain`: whether it is one of those).
bool javaRotation(Json const& rot, std::string& axis, float& angle, bool& plain) {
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
    if (std::abs(snapped - angle) <= 0.01f) angle = snapped;
    plain = angle == snapped && std::abs(angle) <= 45.f;
    return true;
}

// Groups turned as a whole (Java's form has none), by name.
void turnedGroups(Json const& list, std::vector<std::string>& out, int depth = 0) {
    if (!list.is_array() || depth > 32) return;
    for (auto const& g : list) {
        if (!g.is_object()) continue;
        if (auto r = g.find("rotation"); r != g.end() && r->is_array() &&
            std::any_of(r->begin(), r->end(), [](Json const& a) { return a.is_number() && std::abs(a.get<float>()) > 0.01f; }))
            out.push_back(valueOr(g, "name", std::string{"?"}));
        if (auto c = g.find("children"); c != g.end()) turnedGroups(*c, out, depth + 1);
    }
}

ImportedModel fromBlockbench(fs::path const& packFolder, Json const& bb, std::string const& name, std::string& error) {
    ImportedModel out;
    // Texture resolution: UVs in a .bbmodel are in these units; Java models use 0..16.
    float resW = 16, resH = 16;
    if (auto r = bb.find("resolution"); r != bb.end() && r->is_object()) resW = r->value("width", 16.f), resH = r->value("height", 16.f);
    Json model = {{"textures", Json::object()}, {"elements", Json::array()}};
    std::map<int, std::pair<float, float>> uvSize; // a picture's own UV units, where it has them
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
            if (!writeFile(texturePath(packFolder, tname), png)) {
                error = writeError();
                return {};
            }
            model["textures"][std::to_string(i)] = "minecraft:" + tname;
            if (i == 0) model["textures"]["particle"] = "minecraft:" + tname;
            out.textures.push_back(tname);
            float const uw = valueOr(t, "uv_width", 0.f), uh = valueOr(t, "uv_height", 0.f);
            if (uw > 0 && uh > 0) uvSize[int(i)] = {uw, uh};
        }
    std::vector<std::string> groups;
    for (char const* k : {"outliner", "groups"}) // ("groups": where newer Blockbench files keep them)
        if (auto g = bb.find(k); g != bb.end()) turnedGroups(*g, groups);
    std::sort(groups.begin(), groups.end());
    groups.erase(std::unique(groups.begin(), groups.end()), groups.end());
    if (!groups.empty()) {
        std::string names;
        for (size_t i = 0; i < groups.size() && i < 3; ++i) names += (i ? ", " : "") + groups[i];
        out.notes.push_back(tr(T().noteGroupTurn, groups.size(), names));
    }
    size_t skipped = 0;
    if (auto els = bb.find("elements"); els != bb.end() && els->is_array())
        for (auto const& e : *els) {
            if (e.value("type", std::string{"cube"}) != "cube" || !e.contains("from") || !e.contains("to")) {
                ++skipped;
                continue;
            }
            if (!valueOr(e, "export", true)) continue; // marked in Blockbench as not to be exported
            Json je = {{"from", e["from"]}, {"to", e["to"]}, {"faces", Json::object()}};
            if (float const grow = valueOr(e, "inflate", 0.f); grow != 0 && je["from"].size() == 3 && je["to"].size() == 3)
                for (size_t a = 0; a < 3; ++a) je["from"][a] = e["from"][a].get<float>() - grow, je["to"][a] = e["to"][a].get<float>() + grow;
            if (!valueOr(e, "shade", true)) je["shade"] = false;
            if (int const light = valueOr(e, "light_emission", 0); light > 0) je["light_emission"] = light;
            if (e.contains("name")) je["name"] = e["name"];
            std::string axis;
            float       angle = 0;
            bool        plain = true;
            if (!javaRotation(e.value("rotation", Json::array({0, 0, 0})), axis, angle, plain)) {
                out.notes.push_back(tr(T().noteRotation, e.value("name", std::string{"?"})));
            } else if (!axis.empty()) {
                je["rotation"] = {{"origin", e.value("origin", Json::array({8, 8, 8}))}, {"axis", axis}, {"angle", angle}};
                if (valueOr(e, "rescale", false)) je["rotation"]["rescale"] = true;
                if (!plain) out.notes.push_back(tr(T().noteFreeAngle, e.value("name", std::string{"?"}), angle));
            }
            if (auto fs = e.find("faces"); fs != e.end() && fs->is_object())
                for (char const* f : kFaces) {
                    auto it = fs->find(f);
                    if (it == fs->end() || !it->is_object()) continue;
                    auto const& face = *it;
                    if (face.contains("texture") && face["texture"].is_null()) continue; // no texture: not drawn
                    Json      jf  = Json::object();
                    int const tex = valueOr(face, "texture", 0);
                    auto const [unitW, unitH] = uvSize.contains(tex) ? uvSize[tex] : std::pair{resW, resH};
                    if (auto uv = face.find("uv"); uv != face.end() && uv->is_array() && uv->size() == 4)
                        jf["uv"] = {(*uv)[0].get<float>() * 16 / unitW, (*uv)[1].get<float>() * 16 / unitH, (*uv)[2].get<float>() * 16 / unitW,
                                    (*uv)[3].get<float>() * 16 / unitH};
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
    if (!valueOr(bb, "ambientocclusion", true)) model["ambientocclusion"] = false;
    if (std::string const l = valueOr(bb, "front_gui_light", std::string{}); l == "front") model["gui_light"] = l;
    if (auto d = bb.find("display"); d != bb.end() && d->is_object() && !d->empty()) model["display"] = *d; // (how an item is held)
    out.model = "block/" + name;
    if (!writeFile(packFolder / "assets" / "minecraft" / "models" / "block" / pathOf(name + ".json"), model.dump(2))) {
        error = writeError();
        return {};
    }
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
    if (!writeFile(packFolder / "assets" / "minecraft" / "models" / "block" / pathOf(name + ".json"), model.dump(2))) {
        error = writeError();
        return {};
    }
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
    std::string const stem = u8(file.stem());
    std::string       name = resourceName(stem);
    if (resourceNameLoses(stem)) // two models with Chinese names must not become one
        name = freeName(name, [&](std::string const& n) {
            std::error_code ec;
            return fs::exists(packFolder / "assets" / "minecraft" / "models" / "block" / pathOf(n + ".json"), ec) || fs::exists(texturePath(packFolder, "block/" + n), ec);
        });
    if (j.contains("meta") && j["meta"].is_object() && j["meta"].contains("format_version")) return fromBlockbench(packFolder, j, name, error);
    return fromJava(packFolder, file, std::move(j), name, error);
}

} // namespace tessera::studio
