#include "VanillaShapes.h"
#include "VanillaCubes.h"

#include <array>
#include <cmath>
#include <cstring>

namespace tessera::studio {

namespace {

using V3 = std::array<float, 3>;
char const* kFaces[6] = {"down", "up", "north", "south", "west", "east"};

// A box with the given faces (all by default) drawing texture variable `tex`.
Json box(V3 f, V3 t, std::string const& tex = "#t", std::vector<int> faces = {0, 1, 2, 3, 4, 5}) {
    Json fs = Json::object();
    for (int i : faces) fs[kFaces[i]] = {{"texture", tex}};
    return {{"from", {f[0], f[1], f[2]}}, {"to", {t[0], t[1], t[2]}}, {"faces", fs}};
}
// Sets the UV of side faces and of end (up / down) faces.
Json uvs(Json e, std::array<float, 4> side, std::array<float, 4> end) {
    for (auto& [k, f] : e["faces"].items()) f["uv"] = (k == "up" || k == "down") ? Json{end[0], end[1], end[2], end[3]} : Json{side[0], side[1], side[2], side[3]};
    return e;
}
Json turned(Json e, char axis, float angle, V3 origin) {
    e["rotation"] = {{"origin", {origin[0], origin[1], origin[2]}}, {"axis", std::string(1, axis)}, {"angle", angle}};
    return e;
}
// Sets the UV (and turn) of some faces.
Json uvOf(Json e, std::initializer_list<char const*> faces, std::array<float, 4> uv, int rotation = 0) {
    for (char const* k : faces)
        if (e["faces"].contains(k)) {
            e["faces"][k]["uv"] = {uv[0], uv[1], uv[2], uv[3]};
            if (rotation) e["faces"][k]["rotation"] = rotation;
        }
    return e;
}
// Two crossed pictures, corner to corner (plants), as Java draws them: the whole picture on each,
// stretched so they reach as far as they did straight.
std::vector<Json> crossed(float y0, float y1, std::array<float, 4> uv = {0, 0, 16, 16}, std::string const& tex = "#t", float in = 0.8f) {
    std::vector<Json> out{box({in, y0, 8}, {16 - in, y1, 8}, tex, {2, 3}), box({8, y0, in}, {8, y1, 16 - in}, tex, {4, 5})};
    for (auto& e : out) {
        e = turned(uvOf(e, {"north", "south", "west", "east"}, uv), 'y', 45, {8, 8, 8});
        e["rotation"]["rescale"] = true;
    }
    return out;
}
// A torch standing on (x, y, z): the picture keeps it in its middle.
Json torchAt(float x, float y, float z, float h, std::string const& tex = "#t") {
    return uvs(box({x, y, z}, {x + 2, y + h, z + 2}, tex), {7, 6, 9, 6 + h}, {7, 6, 9, 8});
}
// Signs, heads and banners stand in 16 directions, a model turns in quarters: `quarter` is the nearest
// one (degrees) and stepped() turns the parts by what is left (-1..2 steps of 22.5 degrees).
struct Steps {
    int quarter = 0, rest = 0;
};
Steps stepsOf(std::string const& rotation) {
    int const r = std::atoi(rotation.c_str()) & 15;
    return {(r + 1) / 4 % 4 * 90, r - (r + 1) / 4 * 4};
}
std::vector<Json> stepped(std::vector<Json> els, int rest) {
    if (rest)
        for (auto& e : els) e = turned(e, 'y', -22.5f * float(rest), {8, 8, 8}); // an element turns the other way round
    return els;
}
std::string model(Json textures, std::vector<Json> const& elements) {
    Json m = {{"textures", textures}, {"elements", Json::array()}};
    for (auto const& e : elements) m["elements"].push_back(e);
    if (!m["textures"].contains("particle") && m["textures"].contains("t")) m["textures"]["particle"] = m["textures"]["t"];
    return m.dump();
}

int yFor(std::string const& facing, int north = 0) { // horizontal facing -> y rotation (model faces `north` at 0)
    int y = facing == "east" ? 90 : facing == "south" ? 180 : facing == "west" ? 270 : 0;
    return (y + north) % 360;
}

struct Builder {
    std::string                                     block;
    State const&                                    st;
    std::function<bool(std::string const&)> const&  has;
    std::string                                     own; // the block's own picture when its Java name is not found
    VanillaShape                                    out;
    std::function<Json const*(std::string const&)>  geometry;

    std::string get(std::string const& k) const {
        auto it = st.find(k);
        return it == st.end() ? std::string{} : it->second;
    }
    // The first texture that exists of these names.
    std::string tex(std::initializer_list<std::string> names) const {
        bool mine = false;
        for (auto const& n : names) {
            if (n.empty()) continue;
            if (has("bedrock:textures/blocks/" + n)) return "bedrock:textures/blocks/" + n; // the game's own name
            if (has("block/" + n)) return "minecraft:block/" + n;
            mine |= n == block || ("waxed_" + n) == block;
        }
        (void)mine;
        return own; // the block's own picture in the game: better than no shape at all
    }
    // By the Java name first: a picture the pack has for it shows, and names both games share stay Java's.
    std::string java(std::string const& n) const { return has("block/" + n) ? "minecraft:block/" + n : tex({n}); }
    // The material texture of "<material>_<kind>" blocks.
    std::string material(std::string const& suffix) const {
        std::string m = block.substr(0, block.size() - suffix.size());
        static std::map<std::string, std::string> const special = {
            {"petrified_oak", "oak_planks"}, {"smooth_stone", "smooth_stone"}, {"smooth_quartz", "quartz_block_bottom"},
            {"quartz", "quartz_block_side"}, {"smooth_sandstone", "sandstone_top"}, {"smooth_red_sandstone", "red_sandstone_top"},
            {"nether_brick", "nether_bricks"}, {"red_nether_brick", "red_nether_bricks"}, {"end_stone_brick", "end_stone_bricks"},
            {"brick", "bricks"}, {"stone_brick", "stone_bricks"}, {"mossy_stone_brick", "mossy_stone_bricks"}, {"mud_brick", "mud_bricks"},
            {"prismarine_brick", "prismarine_bricks"}, {"purpur", "purpur_block"}, {"light_weighted", "gold_block"},
            {"heavy_weighted", "iron_block"}, {"cut_copper", "cut_copper"}, {"bamboo_mosaic", "bamboo_mosaic"}};
        if (auto it = special.find(m); it != special.end()) return tex({it->second});
        return tex({m + "_planks", m, m + "s", m + "_block", m + "_top"});
    }
    void add(std::string const& name, std::string const& json, int x = 0, int y = 0, bool uvlock = false) {
        std::string const full = "studio:" + name;
        out.models[full]       = json;
        Placement p{full};
        p.x = x, p.y = y, p.uvlock = uvlock && (x || y);
        out.placements.push_back(p);
    }
};

bool ends(std::string const& s, char const* suffix) { return s.ends_with(suffix); }

// ---- Bedrock models (box UV cubes) as parts ----
// Where a model's axis goes in the block: block[i] = sign[i] * scale * geo[axis[i]] + offset[i].
struct GeoMap {
    std::array<int, 3>   axis{0, 1, 2};
    std::array<float, 3> sign{1, 1, 1};
    std::array<float, 3> offset{0, 0, 0};
    float                scale = 1;
};
using I3 = std::array<int, 3>;
// Face n (kFaces order: down up north south west east) as a direction, and back.
I3 faceDir(int n) {
    static I3 const d[6] = {{{0, -1, 0}}, {{0, 1, 0}}, {{0, 0, -1}}, {{0, 0, 1}}, {{-1, 0, 0}}, {{1, 0, 0}}};
    return d[n];
}
int dirFace(I3 v) {
    for (int n = 0; n < 6; ++n)
        if (faceDir(n) == v) return n;
    return -1;
}
// How a face shows its picture by default: (picture's right, picture's up) as directions.
std::pair<I3, I3> faceFrame(int n) {
    switch (n) {
    case 0: return {{1, 0, 0}, {0, 0, 1}};  // down: south at the top
    case 1: return {{1, 0, 0}, {0, 0, -1}}; // up: north at the top
    case 2: return {{-1, 0, 0}, {0, 1, 0}}; // north, seen from the north: west on the right
    case 3: return {{1, 0, 0}, {0, 1, 0}};
    case 4: return {{0, 0, 1}, {0, 1, 0}};
    default: return {{0, 0, -1}, {0, 1, 0}};
    }
}
I3 mapDir(GeoMap const& m, I3 g) {
    I3 out{0, 0, 0};
    for (int i = 0; i < 3; ++i) out[size_t(i)] = g[size_t(m.axis[size_t(i)])] * int(m.sign[size_t(i)]);
    return out;
}
I3 neg(I3 v) { return {-v[0], -v[1], -v[2]}; }

// The cubes of a model's bones as parts, drawing texture variable `tex`.
std::vector<Json> geoParts(Json const& geo, GeoMap const& m, std::string const& tex = "#t") {
    std::vector<Json> out;
    float const tw = geo.value("tw", 64.f), th = geo.value("th", 64.f);
    for (auto const& bone : geo.value("bones", Json::array())) {
        bool const boneMirror = bone.value("mirror", false);
        for (auto const& c : bone.value("cubes", Json::array())) {
            if (!c.contains("origin") || !c.contains("size")) continue;
            std::array<float, 3> o{c["origin"][0].get<float>(), c["origin"][1].get<float>(), c["origin"][2].get<float>()};
            std::array<float, 3> sz{c["size"][0].get<float>(), c["size"][1].get<float>(), c["size"][2].get<float>()};
            if (!c.contains("uv") || !c["uv"].is_array()) continue; // per-face UV maps are not read yet
            float const u = c["uv"][0].get<float>(), v = c["uv"][1].get<float>();
            float const w = sz[0], h = sz[1], d = sz[2];
            bool const  mirror = c.value("mirror", boneMirror);
            // Box UV: the picture rectangle of each face of the cube (in its own axes).
            std::array<std::array<float, 4>, 6> rect;
            rect[1] = {u + d, v, u + d + w, v + d};                         // up
            rect[0] = {u + d + w, v + d, u + d + 2 * w, v};                 // down (upside down in the picture)
            rect[2] = {u + d, v + d, u + d + w, v + d + h};                 // north (the front)
            rect[3] = {u + 2 * d + w, v + d, u + 2 * d + 2 * w, v + d + h}; // south
            rect[5] = {u, v + d, u + d, v + d + h};                         // east
            rect[4] = {u + d + w, v + d, u + 2 * d + w, v + d + h};         // west
            if (mirror) {
                std::swap(rect[4], rect[5]);
                for (auto& r : rect) std::swap(r[0], r[2]);
            }
            Json                 faces = Json::object();
            std::array<float, 3> from{}, to{};
            for (int i = 0; i < 3; ++i) {
                int const   a  = m.axis[size_t(i)];
                float const p0 = m.sign[size_t(i)] * m.scale * o[size_t(a)] + m.offset[size_t(i)];
                float const p1 = m.sign[size_t(i)] * m.scale * (o[size_t(a)] + sz[size_t(a)]) + m.offset[size_t(i)];
                from[size_t(i)] = std::min(p0, p1), to[size_t(i)] = std::max(p0, p1);
            }
            for (int n = 0; n < 6; ++n) {
                int const bn = dirFace(mapDir(m, faceDir(n))); // where this face of the cube ends up
                if (bn < 0) continue;
                auto [gr, gu]       = faceFrame(n);
                I3 const right      = mapDir(m, gr), up = mapDir(m, gu);
                auto const [jr, ju] = faceFrame(bn);
                std::array<float, 4> r = rect[size_t(n)];
                I3                   rr = right;
                int                  rot = -1;
                for (int pass = 0; pass < 2 && rot < 0; ++pass) {
                    if (up == ju && rr == jr) rot = 0;
                    else if (up == neg(ju) && rr == neg(jr)) rot = 180;
                    else if (up == jr && rr == neg(ju)) rot = 90;
                    else if (up == neg(jr) && rr == ju) rot = 270;
                    else { // turned over: the picture is mirrored on this face
                        std::swap(r[0], r[2]);
                        rr = neg(rr);
                    }
                }
                Json f = {{"texture", tex}, {"uv", {r[0] * 16 / tw, r[1] * 16 / th, r[2] * 16 / tw, r[3] * 16 / th}}};
                if (rot > 0) f["rotation"] = rot;
                faces[kFaces[bn]] = f;
            }
            out.push_back({{"from", {from[0], from[1], from[2]}}, {"to", {to[0], to[1], to[2]}}, {"faces", faces}});
        }
    }
    return out;
}

// More vanilla shapes: buttons, signs, beds, banners, candles, chests, heads, anvils, cauldrons, workstations,
// redstone parts, vines and floor covers. Approximate geometry (the game's own drawing differs in detail),
// so a block reads as itself instead of a cube. True when the block was handled.
Json cube3(V3 f, V3 t) { // a box drawing #top, #side and #bottom
    Json e = box(f, t, "#side");
    e["faces"]["up"]["texture"] = "#top", e["faces"]["down"]["texture"] = "#bottom";
    return e;
}
Json plane(V3 f, V3 t, std::vector<int> faces, std::string const& tex = "#t") { return box(f, t, tex, faces); }

std::string woolOf(std::string const& color) { return "wool_colored_" + (color == "light_gray" ? std::string("silver") : color); }

// Blocks the game draws with a model and an entity picture of its own (beds, heads, chests, signs,
// banners): its own model where the game ships one, else the picture's standard box layout.
// False when the game's files are not there (the shapes below stand in then).
bool nativeShape(Builder& B, std::string const& b) {
    auto ent = [&](std::initializer_list<std::string> names) -> std::string {
        for (auto const& n : names)
            if (B.has("bedrock:textures/entity/" + n)) return "bedrock:textures/entity/" + n;
        return {};
    };
    auto geo = [&](char const* id) -> Json const* { return B.geometry ? B.geometry(id) : nullptr; };
    auto T   = [](std::string const& t) { return Json{{"t", t}, {"particle", t}}; };
    auto box = [](std::initializer_list<std::array<float, 8>> cubes, float tw, float th) { // origin, size, uv
        Json bone = {{"cubes", Json::array()}};
        for (auto const& c : cubes) bone["cubes"].push_back({{"origin", {c[0], c[1], c[2]}}, {"size", {c[3], c[4], c[5]}}, {"uv", {c[6], c[7]}}});
        return Json{{"tw", tw}, {"th", th}, {"bones", Json::array({bone})}};
    };
    std::string const facing = B.get("facing");
    Steps const       steps  = stepsOf(B.get("rotation"));
    std::string const step   = steps.rest ? "_" + std::to_string((steps.rest + 4) % 4) : "";

    if (ends(b, "_bed")) {
        std::string color = b.substr(0, b.size() - 4);
        if (color == "light_gray") color = "silver";
        std::string const t = ent({"bed/" + color});
        Json const*       g = geo("geometry.bed");
        if (t.empty() || !g) return false;
        // The model stands upright (its length along y, the legs towards +z): laid down, head to the north.
        bool const head = B.get("part") == "head";
        GeoMap     m;
        m.axis = {0, 2, 1}, m.sign = {-1, -1, -1}, m.offset = {16, 9, head ? 32.f : 16.f};
        B.add(b + (head ? "_head" : "_foot"), model(T(t), geoParts(*g, m)), 0, yFor(facing));
        return true;
    }
    if (ends(b, "_skull") || ends(b, "_head")) {
        bool const        wall = ends(b, "_wall_skull") || ends(b, "_wall_head");
        std::string kind = b; // skeleton, wither_skeleton, zombie, creeper, piglin, player, dragon
        for (char const* suffix : {"_wall_skull", "_wall_head", "_skull", "_head"})
            if (kind.ends_with(suffix)) {
                kind.resize(kind.size() - std::strlen(suffix));
                break;
            }
        std::string const t    = kind == "player" ? ent({"steve"}) : kind == "dragon" ? ent({"dragon/dragon"}) : kind == "piglin" ? ent({"piglin/piglin"})
                                                                                                             : ent({"skulls/" + kind, kind + "/" + kind});
        Json const*       g    = geo(kind == "player" ? "geometry.player_head" : kind == "dragon" ? "geometry.dragon_head" : "geometry.mob_head");
        if (t.empty() || !g) return false;
        GeoMap m; // the model's head sits at y 24..32 and looks to -z
        // Against the wall behind it, looking out, or on the floor. Both look north at y = 0: unlike a
        // sign, a head at rotation 0 does (Java draws a wall head with the rotation of the way behind it).
        m.offset = wall ? std::array<float, 3>{8, -20, 12} : std::array<float, 3>{8, -24, 8};
        if (kind == "dragon") m.scale = 0.75f, m.offset[1] = wall ? -11 : -12;
        B.add(b + step, model(T(t), stepped(geoParts(*g, m), steps.rest)), 0, wall ? yFor(facing) : steps.quarter);
        return true;
    }
    if (ends(b, "chest")) {
        std::string const t = b == "ender_chest" ? ent({"chest/ender"}) : b == "trapped_chest" ? ent({"chest/trapped"}) : b == "chest" ? ent({"chest/normal"})
                            : ent({"chest/copper_" + std::string(b.find("oxidized") != std::string::npos ? "oxidized" : b.find("weathered") != std::string::npos ? "weathered"
                                                                : b.find("exposed") != std::string::npos ? "exposed" : "default")});
        if (t.empty()) return false;
        // The chest picture's layout: base, lid, latch (front to the north).
        Json const g = box({{1, 0, 1, 14, 10, 14, 0, 19}, {1, 9, 1, 14, 5, 14, 0, 0}, {7, 7, 0, 2, 4, 1, 0, 0}}, 64, 64);
        B.add(b, model(T(t), geoParts(g, GeoMap{})), 0, yFor(facing));
        return true;
    }
    if (ends(b, "_sign") || b == "sign") {
        if (ends(b, "_hanging_sign")) {
            // The picture's layout and the places are those of Java's hanging sign renderer: a board, and
            // over it a beam (on a wall), chains, or one crossed pair of chains (under something narrow).
            bool const        wall = ends(b, "_wall_hanging_sign");
            std::string const t    = ent({b.substr(0, b.size() - (wall ? 18 : 13)) + "_hanging_sign"});
            if (t.empty()) return false;
            // Text to the south at rotation 0 (north at y = 0 on a wall, as the other wall shapes).
            GeoMap m;
            if (wall) m.offset = {8, 0, 8};
            else m.sign = {-1, 1, -1}, m.offset = {8, 0, 8};
            auto els = stepped(geoParts(wall ? box({{-7, 0, -1, 14, 10, 2, 0, 12}, {-8, 14, -2, 16, 2, 4, 0, 0}}, 64, 32) : box({{-7, 0, -1, 14, 10, 2, 0, 12}}, 64, 32), m), steps.rest);
            // A flat chain, its picture at (u, 6) in the 64 x 32 picture, front and back side by side.
            auto chain = [&](float x, float w, float u, float angle) {
                float const a  = (wall ? 0.f : float(steps.rest)) * 22.5f;
                float const r  = a * 3.14159265f / 180.f;
                V3 const    at = {8 + x * std::cos(r), 10, 8 + x * std::sin(r)}; // turned with the sign
                angle -= a;
                std::array<float, 4> front{u / 4, 3, (u + w) / 4, 6}, back{(u + w) / 4, 3, (u + 2 * w) / 4, 6};
                if (wall) std::swap(front, back); // looks north here
                // Models turn a part by 45 degrees at most: beyond that the other way of a cross is meant.
                bool const  side = std::abs(angle) > 45.5f;
                if (side) angle += angle > 0 ? -90.f : 90.f;
                bool const  over = side && angle < 0; // came from +67.5: its south side is now the east one
                Json e = side ? plane({at[0], 10, at[2] - w / 2}, {at[0], 16, at[2] + w / 2}, {4, 5}) : plane({at[0] - w / 2, 10, at[2]}, {at[0] + w / 2, 16, at[2]}, {2, 3});
                e = uvOf(uvOf(e, {side ? (over ? "east" : "west") : "south"}, front), {side ? (over ? "west" : "east") : "north"}, back);
                return angle ? turned(e, 'y', angle, at) : e;
            };
            bool const attached = !wall && B.get("attached") == "true";
            if (attached) els.push_back(chain(0, 12, 14, 0));
            else
                for (float x : {-5.f, 5.f}) els.push_back(chain(x, 3, 0, 45)), els.push_back(chain(x, 3, 6, -45));
            B.add(b + (attached ? "_attached" : "") + step, model(T(t), els), 0, wall ? yFor(facing) : steps.quarter);
            return true;
        }
        bool const        wall = ends(b, "_wall_sign") || b == "wall_sign";
        std::string       wood = b == "sign" || b == "wall_sign" ? "oak" : b.substr(0, b.size() - (wall ? 10 : 5));
        std::string const t    = wood == "oak" ? ent({"sign"}) : ent({"sign_" + std::string(wood == "dark_oak" ? "darkoak" : wood), wood + "_sign"});
        if (t.empty()) return false;
        // The sign picture's layout: a 24 x 12 board and a post, drawn at two thirds.
        float const k = 2.f / 3;
        Json const  g = wall ? box({{-12, 14, -1, 24, 12, 2, 0, 0}}, 64, 32) : box({{-12, 14, -1, 24, 12, 2, 0, 0}, {-1, 0, -1, 2, 14, 2, 0, 14}}, 64, 32);
        GeoMap      m;
        m.scale = k;
        if (wall) m.offset = {8, -5, 15}; // on the wall behind it, text to the north at y = 0
        else m.sign = {-1, 1, -1}, m.offset = {8, 0, 8};
        B.add(b + step, model(T(t), stepped(geoParts(g, m), steps.rest)), 0, wall ? yFor(facing) : steps.quarter);
        return true;
    }
    if (ends(b, "_shelf")) {
        // The shelf picture (32 x 32): front with its slots, back, then the edges: half a block deep, against the back.
        std::string const t = B.has("bedrock:textures/blocks/" + b) ? "bedrock:textures/blocks/" + b : std::string{};
        if (t.empty()) return false;
        // As the game draws it: a thin back board (its front shows the three compartments) with a ledge at
        // the top and the bottom, open to the front (north at y = 0).
        auto face = [](std::array<float, 4> uv, int rot = 0) {
            Json f = {{"texture", "#t"}, {"uv", {uv[0], uv[1], uv[2], uv[3]}}};
            if (rot) f["rotation"] = rot;
            return f;
        };
        bool const on = B.get("powered") == "true"; // powered shelves join: the board shows the other quarter of the picture
        Json const board = {{"from", {0, 0, 13}}, {"to", {16, 16, 16}},
                            {"faces", {{"north", on ? face({8, 10, 16, 18}) : face({0, 0, 8, 8})}, {"south", face({8, 0, 16, 8})}, {"west", face({14.5f, 0, 16, 8})},
                                       {"east", face({8, 0, 9.5f, 8})}, {"up", face({16, 5, 8, 3.5f})}, {"down", face({16, 6, 8, 4.5f})}}}};
        auto ledge = [&](float y, float v, Json const& up, Json const& down) {
            return Json{{"from", {0, y, 11}}, {"to", {16, y + 4, 13}},
                        {"faces", {{"north", face({0, v, 8, v + 2})}, {"up", up}, {"down", down}, {"west", face({5.5f, v, 6.5f, v + 2})}, {"east", face({1.5f, v, 2.5f, v + 2})}}}};
        };
        B.add(b + (on ? "_on" : ""), model(T(t), {board, ledge(12, 0, face({16, 6, 8, 5}), face({8, 5, 16, 6})), ledge(0, 6, face({8, 3.5f, 16, 4.5f}), face({16, 4.5f, 8, 3.5f}))}), 0, yFor(facing));
        return true;
    }
    if (ends(b, "_banner")) {
        bool const        wall = ends(b, "_wall_banner");
        std::string const t    = ent({"banner/banner_base", "banner/banner"});
        if (t.empty()) return false;
        // The banner picture's layout: cloth (dyed: see tintFor), bar, pole, at two thirds.
        float const k = 2.f / 3;
        Json const  g = wall ? box({{-10, 4, -2, 20, 40, 1, 0, 0}, {-10, 42, -1, 20, 2, 2, 0, 42}}, 64, 64)
                             : box({{-10, 4, -2, 20, 40, 1, 0, 0}, {-10, 42, -1, 20, 2, 2, 0, 42}, {-1, 0, -1, 2, 42, 2, 44, 0}}, 64, 64);
        GeoMap      m;
        m.scale = k;
        if (wall) m.offset = {8, 41.f / 3 - 44 * k, 15};
        else m.sign = {-1, 1, -1}, m.offset = {8, 0, 8};
        auto els = geoParts(g, m);
        for (auto& [side, f] : els[0]["faces"].items()) f["tintindex"] = 0;
        B.add(b + step, model(T(t), stepped(els, steps.rest)), 0, wall ? yFor(facing) : steps.quarter);
        return true;
    }
    return false;
}

bool moreShapes(Builder& B, std::string const& b, std::string const& tb) {
    if (nativeShape(B, b)) return true;
    auto T  = [](std::string const& t) { return Json{{"t", t}}; };
    auto T3 = [](std::string const& top, std::string const& side, std::string const& bottom) {
        return Json{{"top", top}, {"side", side.empty() ? top : side}, {"bottom", bottom.empty() ? top : bottom}, {"particle", side.empty() ? top : side}};
    };
    auto wood = [&](std::string const& suffix) { return B.material(suffix); };
    std::string const facing = B.get("facing");
    auto              color  = [&](std::string const& suffix) { return b.substr(0, b.size() - suffix.size()); };

    if (ends(b, "_button")) {
        std::string const t = ends(b, "stone_button") ? B.tex({b.substr(0, b.size() - 7)}) : wood("_button");
        if (t.empty()) return true;
        bool const        down = B.get("powered") == "true";
        std::string const face = B.get("face");
        int const         x    = face == "wall" ? 90 : face == "ceiling" ? 180 : 0;
        B.add(b + (down ? "_down" : ""), model(T(t), {box({5, 0, 6}, {11, down ? 1.f : 2.f, 10})}), x, yFor(facing, face == "ceiling" ? 180 : 0), face == "wall");
    } else if (ends(b, "_wall_hanging_sign") || ends(b, "_hanging_sign")) {
        bool const        wall = ends(b, "_wall_hanging_sign");
        std::string const t    = wood(wall ? "_wall_hanging_sign" : "_hanging_sign");
        if (t.empty()) return true;
        std::vector<Json> els{box({1, 0, 7}, {15, 10, 9}), box({2.5f, 10, 7.5f}, {3.5f, wall ? 14.f : 16.f, 8.5f}), box({12.5f, 10, 7.5f}, {13.5f, wall ? 14.f : 16.f, 8.5f})};
        if (wall) els.push_back(box({0, 14, 6}, {16, 16, 10}));
        int const y = wall ? yFor(facing) : (std::atoi(B.get("rotation").c_str()) + 2) / 4 % 4 * 90;
        B.add(b, model(T(t), els), 0, y);
    } else if (ends(b, "_wall_sign") || b == "wall_sign") {
        std::string const t = b == "wall_sign" ? B.tex({"oak_planks"}) : wood("_wall_sign");
        if (t.empty()) return true;
        B.add(b, model(T(t), {box({0, 4.5f, 14}, {16, 12.5f, 16})}), 0, yFor(facing));
    } else if (ends(b, "_sign") || b == "sign") {
        std::string const t = b == "sign" ? B.tex({"oak_planks"}) : wood("_sign");
        if (t.empty()) return true;
        int const y = (std::atoi(B.get("rotation").c_str()) + 2) / 4 % 4 * 90;
        B.add(b, model(T(t), {box({0, 8, 7.25f}, {16, 16, 8.75f}), box({7.25f, 0, 7.25f}, {8.75f, 8, 8.75f})}), 0, y);
    } else if (ends(b, "_shelf")) {
        std::string const t = B.tex({b}).empty() ? wood("_shelf") : B.tex({b});
        if (t.empty()) return true;
        B.add(b, model(T(t), {box({0, 0, 13}, {16, 16, 16}), box({0, 0, 8}, {16, 2, 13}), box({0, 14, 8}, {16, 16, 13})}), 0, yFor(facing));
    } else if (ends(b, "_bed")) {
        std::string const t = B.tex({woolOf(color("_bed")), color("_bed") + "_wool"});
        if (t.empty()) return true;
        bool const        head = B.get("part") == "head";
        std::vector<Json> els{box({0, 3, 0}, {16, 9, 16})};
        if (head) els.push_back(box({0, 0, 0}, {3, 3, 3})), els.push_back(box({13, 0, 0}, {16, 3, 3}));
        else els.push_back(box({0, 0, 13}, {3, 3, 16})), els.push_back(box({13, 0, 13}, {16, 3, 16}));
        B.add(b + (head ? "_head" : "_foot"), model(T(t), els), 0, yFor(facing));
    } else if (ends(b, "_wall_banner")) {
        std::string const t = B.tex({woolOf(color("_wall_banner")), color("_wall_banner") + "_wool"});
        if (t.empty()) return true;
        B.add(b, model(T(t), {box({-2, -12, 14}, {18, 15, 15}), box({-2, 15, 13}, {18, 17, 15})}), 0, yFor(facing));
    } else if (ends(b, "_banner")) {
        std::string const t = B.tex({woolOf(color("_banner")), color("_banner") + "_wool"}), pole = B.tex({"oak_planks"});
        if (t.empty()) return true;
        int const y = (std::atoi(B.get("rotation").c_str()) + 2) / 4 % 4 * 90;
        B.add(b, model({{"t", t}, {"pole", pole.empty() ? t : pole}, {"particle", t}},
                       {box({7, 0, 7}, {9, 30, 9}, "#pole"), box({-2, 28, 6}, {18, 30, 8}, "#pole"), box({-2, 2, 8}, {18, 28, 9})}),
              0, y);
    } else if (ends(b, "candle_cake")) {
        std::string const top = B.tex({"cake_top"}), side = B.tex({"cake_side"}), bottom = B.tex({"cake_bottom"});
        std::string const candle = B.tex({"candles/" + b.substr(0, b.size() - 5), b.substr(0, b.size() - 5)});
        if (top.empty()) return true;
        Json tex = T3(top, side, bottom);
        tex["candle"] = candle.empty() ? top : candle;
        B.add(b, model(tex, {cube3({1, 0, 1}, {15, 8, 15}), uvs(box({7, 8, 7}, {9, 14, 9}, "#candle"), {0, 8, 2, 14}, {0, 6, 2, 8})}));
    } else if (b == "candle" || ends(b, "_candle")) {
        std::string const t = B.tex({"candles/" + b + (B.get("lit") == "true" ? "_lit" : ""), "candles/" + b, b});
        if (t.empty()) return true;
        int const              n = std::clamp(std::atoi(B.get("candles").c_str()), 1, 4);
        static V3 const        at[4][4] = {{{7, 6, 7}}, {{9, 6, 6}, {5, 5, 7}}, {{8, 6, 6}, {5, 5, 7}, {7, 3, 9}}, {{8, 6, 5}, {5, 5, 5}, {9, 5, 8}, {6, 3, 8}}}; // x, height, z
        std::vector<Json>      els;
        for (int i = 0; i < n; ++i) {
            V3 const p = at[n - 1][i];
            float const h = p[1];
            els.push_back(uvOf(uvs(box({p[0], 0, p[2]}, {p[0] + 2, h, p[2] + 2}), {0, 8, 2, 8 + h}, {0, 6, 2, 8}), {"down"}, {0, 14, 2, 16})); // the picture keeps the candle in its corner
            for (float turn : {45.f, -45.f}) // the wick
                els.push_back(turned(uvOf(plane({p[0] + 0.5f, h, p[2] + 1}, {p[0] + 1.5f, h + 1, p[2] + 1}, {2, 3}), {"north", "south"}, {0, 5, 1, 6}), 'y', turn, {p[0] + 1, h, p[2] + 1}));
        }
        B.add(b + std::to_string(n), model(T(t), els));
    } else if (ends(b, "chest")) { // chest, trapped, ender, copper chests
        std::string const t = B.tex({tb == "ender_chest" ? "obsidian" : tb.find("copper") != std::string::npos ? tb.substr(0, tb.size() - 6) : "oak_planks", tb});
        if (t.empty()) return true;
        B.add(b, model(T(t), {box({1, 0, 1}, {15, 14, 15}), box({7, 7, 0}, {9, 11, 1})}), 0, yFor(facing, 180));
    } else if (ends(b, "_wall_head") || ends(b, "_wall_skull")) {
        std::string const t = B.tex({b});
        if (t.empty()) return true;
        B.add(b, model(T(t), {box({4, 4, 8}, {12, 12, 16})}), 0, yFor(facing));
    } else if (ends(b, "_head") || ends(b, "_skull")) {
        std::string const t = B.tex({b});
        if (t.empty()) return true;
        B.add(b, model(T(t), {box({4, 0, 4}, {12, 8, 12})}), 0, (std::atoi(B.get("rotation").c_str()) + 2) / 4 % 4 * 90);
    } else if (ends(b, "anvil")) {
        std::string const top = B.tex({b + "_top", "anvil_top_damaged_0", "anvil"}), side = B.tex({"anvil", b});
        if (side.empty()) return true;
        Json const tex = T3(top.empty() ? side : top, side, side);
        // The sides take the picture lying down, as the foot, neck and head are cut from it.
        auto part = [](Json e, float bottom, float top) {
            auto const &f = e["from"], &t = e["to"];
            float const x0 = f[0].get<float>(), x1 = t[0].get<float>(), z0 = f[2].get<float>(), z1 = t[2].get<float>();
            e = uvOf(uvOf(e, {"up", "down"}, {x0, z0, x1, z1}, 180), {"north", "south"}, {x0, 16 - top, x1, 16 - bottom});
            return uvOf(uvOf(e, {"west"}, {bottom, z0, top, z1}, 90), {"east"}, {top, z0, bottom, z1}, 270);
        };
        Json head = part(cube3({3, 10, 0}, {13, 16, 16}), 10, 16);
        B.add(b, model(tex, {part(box({2, 0, 2}, {14, 4, 14}, "#side"), 0, 4), part(box({4, 4, 3}, {12, 5, 13}, "#side"), 4, 5),
                             part(box({6, 5, 4}, {10, 10, 12}, "#side"), 5, 10), uvOf(head, {"north", "south"}, {3, 0, 13, 6})}),
              0, yFor(facing, 180)); // lies along the way it faces
    } else if (ends(b, "cauldron")) {
        std::string const side = B.tex({"cauldron_side", "cauldron"}), top = B.tex({"cauldron_top"}), inner = B.tex({"cauldron_inner"});
        if (side.empty()) return true;
        Json tex = T3(top.empty() ? side : top, side, inner.empty() ? side : inner);
        std::vector<Json> els{cube3({0, 3, 0}, {2, 16, 16}), cube3({14, 3, 0}, {16, 16, 16}), cube3({2, 3, 0}, {14, 16, 2}), cube3({2, 3, 14}, {14, 16, 16}),
                              cube3({2, 3, 2}, {14, 4, 14}), cube3({0, 0, 0}, {4, 3, 2}), cube3({12, 0, 0}, {16, 3, 2}), cube3({0, 0, 14}, {4, 3, 16}),
                              cube3({12, 0, 14}, {16, 3, 16})};
        std::string liquid;
        float       h = 0;
        if (b == "water_cauldron") liquid = B.tex({"cauldron_water", "water_still", "water"}), h = 6.f + 3.f * float(std::clamp(std::atoi(B.get("level").c_str()), 1, 3));
        else if (b == "lava_cauldron") liquid = B.tex({"lava_still", "lava"}), h = 15;
        else if (b == "powder_snow_cauldron") liquid = B.tex({"powder_snow"}), h = 6.f + 3.f * float(std::clamp(std::atoi(B.get("level").c_str()), 1, 3));
        if (!liquid.empty()) {
            tex["liquid"] = liquid;
            Json l        = plane({2, h, 2}, {14, h, 14}, {1}, "#liquid");
            if (b == "water_cauldron") l["faces"]["up"]["tintindex"] = 0;
            els.push_back(l);
        }
        B.add(b + B.get("level"), model(tex, els));
    } else if (b == "composter") {
        std::string const side = B.tex({"composter_side"}), top = B.tex({"composter_top"}), bottom = B.tex({"composter_bottom"});
        if (side.empty()) return true;
        B.add(b, model(T3(top, side, bottom), {cube3({0, 0, 0}, {16, 2, 16}), cube3({0, 0, 0}, {2, 16, 16}), cube3({14, 0, 0}, {16, 16, 16}),
                                              cube3({2, 0, 0}, {14, 16, 2}), cube3({2, 0, 14}, {14, 16, 16})}));
    } else if (b == "hopper") {
        std::string const t = B.tex({"hopper_outside", "hopper"}), top = B.tex({"hopper_top"});
        if (t.empty()) return true;
        std::vector<Json> els{cube3({0, 10, 0}, {16, 16, 16}), box({4, 4, 4}, {12, 10, 12}, "#side")};
        if (facing == "down" || facing.empty()) els.push_back(box({6, 0, 6}, {10, 4, 10}, "#side"));
        else els.push_back(box({6, 4, 0}, {10, 8, 4}, "#side"));
        B.add(b + facing, model(T3(top.empty() ? t : top, t, t), els), 0, facing == "down" || facing.empty() ? 0 : yFor(facing));
    } else if (b == "brewing_stand") {
        std::string const rod = B.tex({"brewing_stand"}), base = B.tex({"brewing_stand_base"});
        if (rod.empty()) return true;
        B.add(b, model({{"t", rod}, {"base", base.empty() ? rod : base}, {"particle", rod}},
                       {box({7, 0, 7}, {9, 14, 9}), box({9, 0, 5}, {15, 2, 11}, "#base"), box({1, 0, 1}, {7, 2, 7}, "#base"), box({1, 0, 9}, {7, 2, 15}, "#base")}));
    } else if (b == "enchanting_table") {
        std::string const top = B.tex({"enchanting_table_top"}), side = B.tex({"enchanting_table_side"}), bottom = B.tex({"enchanting_table_bottom", "obsidian"});
        if (side.empty() && top.empty()) return true;
        B.add(b, model(T3(top, side, bottom), {cube3({0, 0, 0}, {16, 12, 16})}));
    } else if (b == "end_portal_frame") {
        std::string const top = B.tex({"end_portal_frame_top"}), side = B.tex({"end_portal_frame_side"}), bottom = B.tex({"end_stone"});
        if (side.empty() && top.empty()) return true;
        Json              tex = T3(top, side, bottom);
        std::vector<Json> els{cube3({0, 0, 0}, {16, 13, 16})};
        if (B.get("eye") == "true") tex["eye"] = B.tex({"end_portal_frame_eye"}), els.push_back(box({4, 13, 4}, {12, 16, 12}, "#eye"));
        B.add(b + B.get("eye"), model(tex, els), 0, yFor(facing, 180));
    } else if (b == "daylight_detector") {
        bool const        inv = B.get("inverted") == "true";
        std::string const top = B.tex({inv ? "daylight_detector_inverted_top" : "daylight_detector_top"}), side = B.tex({"daylight_detector_side"});
        if (top.empty() && side.empty()) return true;
        B.add(b + (inv ? "_inv" : ""), model(T3(top, side, side), {cube3({0, 0, 0}, {16, 6, 16})}));
    } else if (b == "comparator" || b == "repeater") {
        bool const        on   = B.get("powered") == "true";
        std::string const top  = B.tex({b + (on ? "_on" : ""), b}), side = B.tex({"smooth_stone"});
        std::string const tor  = B.tex({on ? "redstone_torch" : "redstone_torch_off", "redstone_torch"});
        if (top.empty()) return true;
        Json tex = T3(top, side.empty() ? top : side, side.empty() ? top : side);
        tex["torch"] = tor.empty() ? top : tor;
        std::vector<Json> els{cube3({0, 0, 0}, {16, 2, 16})};
        if (b == "repeater") {
            float const d = 6.f + 2.f * float(std::clamp(std::atoi(B.get("delay").c_str()), 1, 4) - 1);
            els.push_back(torchAt(7, 2, 2, 5, "#torch")), els.push_back(torchAt(7, 2, d, 5, "#torch"));
        } else els.push_back(torchAt(4, 2, 11, 5, "#torch")), els.push_back(torchAt(10, 2, 11, 5, "#torch")), els.push_back(torchAt(7, 2, 2, 3, "#torch"));
        B.add(b + (on ? "_on" : "") + B.get("delay"), model(tex, els), 0, yFor(facing, 180));
    } else if (b == "lectern") {
        std::string const top = B.tex({"lectern_top"}), side = B.tex({"lectern_sides", "lectern_front"}), base = B.tex({"lectern_base", "oak_planks"});
        std::string const front = B.tex({"lectern_front"}), wood = B.tex({"oak_planks"});
        if (side.empty() && top.empty()) return true;
        Json tex = T3(top, side, base);
        tex["base"] = base.empty() ? side : base, tex["front"] = front.empty() ? side : front, tex["bottom"] = wood.empty() ? side : wood;
        // Foot, post and the slanted desk, low side to the reader (north).
        Json foot = uvOf(uvOf(uvOf(box({0, 0, 0}, {16, 2, 16}, "#base"), {"up"}, {0, 0, 16, 16}, 180), {"west", "south", "east"}, {0, 6, 16, 8}), {"north"}, {0, 14, 16, 16});
        foot["faces"]["down"]["texture"] = "#bottom";
        Json post = uvOf(uvOf(uvOf(uvOf(box({4, 2, 4}, {12, 15, 12}, "#side", {2, 3, 4, 5}), {"north"}, {0, 0, 8, 13}), {"south"}, {8, 3, 16, 16}), {"east"}, {2, 16, 15, 8}, 90), {"west"}, {2, 8, 15, 16}, 90);
        post["faces"]["north"]["texture"] = "#front", post["faces"]["south"]["texture"] = "#front";
        Json desk = uvOf(uvOf(uvOf(uvOf(uvOf(cube3({0.0125f, 12, 3}, {15.9875f, 16, 16}), {"up"}, {0, 1, 16, 14}, 180), {"down"}, {0, 0, 16, 13}), {"north"}, {0, 0, 16, 4}), {"south"}, {0, 4, 16, 8}), {"west", "east"}, {0, 4, 13, 8});
        B.add(b, model(tex, {foot, post, turned(desk, 'x', -22.5f, {8, 8, 8})}), 0, yFor(facing));
    } else if (b == "stonecutter") {
        std::string const top = B.tex({"stonecutter2_top", "stonecutter_top"}), side = B.tex({"stonecutter2_side", "stonecutter_side"}), bottom = B.tex({"stonecutter2_bottom", "stonecutter_bottom"}), saw = B.tex({"stonecutter2_saw", "stonecutter_saw"});
        if (side.empty() && top.empty()) return true;
        Json tex = T3(top, side, bottom);
        tex["saw"] = saw.empty() ? side : saw;
        B.add(b, model(tex, {cube3({0, 0, 0}, {16, 9, 16}), uvOf(uvOf(plane({1, 9, 8}, {15, 16, 8}, {2, 3}, "#saw"), {"north"}, {1, 9, 15, 16}), {"south"}, {15, 9, 1, 16})}), 0, yFor(facing));
    } else if (b == "grindstone") {
        std::string const side = B.tex({"grindstone_side"}), round = B.tex({"grindstone_round"}), pivot = B.tex({"grindstone_pivot"}), leg = B.tex({"dark_oak_log"});
        if (side.empty() && round.empty()) return true;
        Json tex = {{"side", side.empty() ? round : side}, {"round", round.empty() ? side : round}, {"pivot", pivot.empty() ? side : pivot}, {"leg", leg.empty() ? side : leg},
                    {"particle", side}};
        // Every picture sits in the top left corner of its file: the wheel's round and flat sides, the pivot
        // (its side, then its edges); the legs show the log.
        Json wheel = uvOf(uvOf(box({4, 4, 2}, {12, 16, 14}, "#round"), {"north", "south", "up", "down"}, {0, 0, 8, 12}), {"west", "east"}, {0, 0, 12, 12});
        wheel["faces"]["west"]["texture"] = "#side", wheel["faces"]["east"]["texture"] = "#side";
        auto pivotAt = [](float x) {
            return uvOf(uvOf(uvOf(box({x, 7, 5}, {x + 2, 13, 11}, "#pivot"), {"west", "east"}, {0, 0, 6, 6}), {"north", "south"}, {6, 0, 8, 6}), {"up", "down"}, {8, 0, 10, 6});
        };
        std::string const face = B.get("face");
        B.add(b, model(tex, {wheel, pivotAt(2), pivotAt(12), uvOf(box({2, 0, 6}, {4, 7, 10}, "#leg"), {"east"}, {10, 16, 6, 9}),
                             uvOf(box({12, 0, 6}, {14, 7, 10}, "#leg"), {"east"}, {10, 16, 6, 9})}),
              face == "wall" ? 90 : face == "ceiling" ? 180 : 0, yFor(facing, face == "ceiling" ? 180 : 0));
    } else if (ends(b, "campfire")) {
        std::string const log = B.tex({"campfire_log", "oak_log"}); // the bark; the game's lit picture is the glowing ends
        std::string const fire = B.tex({b == "soul_campfire" ? "soul_campfire" : "campfire", b == "soul_campfire" ? "soul_fire_0" : "fire_0"});
        if (log.empty()) return true;
        bool const        lit = B.get("lit") != "false";
        std::string const glow = lit ? B.tex({b + "_log_lit", "campfire_log_lit"}) : log; // the embers' picture
        Json              tex = {{"log", log}, {"lit", glow.empty() ? log : glow}, {"fire", fire.empty() ? log : fire}, {"particle", log}};
        // The log picture: bark along its top rows, the cut end below it on the left.
        auto logZ = [](V3 f, V3 t) { // a log running north-south
            Json e = box(f, t, "#log");
            for (char const* k : {"west", "east"}) e["faces"][k]["uv"] = {0, 0, 16, 4};
            for (char const* k : {"up", "down"}) e["faces"][k]["uv"] = {0, 0, 16, 4}, e["faces"][k]["rotation"] = 90;
            for (char const* k : {"north", "south"}) e["faces"][k]["uv"] = {0, 4, 4, 8};
            return e;
        };
        auto logX = [](V3 f, V3 t) { // a log running east-west
            Json e = box(f, t, "#log");
            for (char const* k : {"north", "south", "up", "down"}) e["faces"][k]["uv"] = {0, 0, 16, 4};
            for (char const* k : {"west", "east"}) e["faces"][k]["uv"] = {0, 4, 4, 8};
            return e;
        };
        std::vector<Json> els{logZ({1, 0, 0}, {5, 4, 16}), logZ({11, 0, 0}, {15, 4, 16}), logX({0, 3, 1}, {16, 7, 5}), logX({0, 3, 11}, {16, 7, 15}),
                              uvOf(uvOf(uvOf(box({5, 0, 0}, {11, 1, 16}, "#log", {0, 1, 2, 3}), {"up", "down"}, {0, 8, 16, 14}, 90), {"north"}, {0, 15, 6, 16}), {"south"}, {10, 15, 16, 16})};
        if (lit) { // the sides towards the embers glow
            els[0]["faces"]["east"] = {{"texture", "#lit"}, {"uv", {0, 1, 16, 5}}}, els[1]["faces"]["west"] = {{"texture", "#lit"}, {"uv", {16, 1, 0, 5}}};
            for (size_t i : {2, 3}) {
                els[i]["faces"]["north"]["texture"] = "#lit", els[i]["faces"]["south"]["texture"] = "#lit";
                els[i]["faces"]["down"] = {{"texture", "#lit"}, {"uv", {0, 4, 16, 8}}};
            }
            els[4]["faces"]["up"]["texture"] = "#lit";
        }
        if (lit && !fire.empty())
            for (bool across : {false, true}) {
                Json e = across ? turned(plane({8, 1, 0.8f}, {8, 17, 15.2f}, {4, 5}, "#fire"), 'y', 45, {8, 8, 8})
                                : turned(plane({0.8f, 1, 8}, {15.2f, 17, 8}, {2, 3}, "#fire"), 'y', 45, {8, 8, 8});
                e["rotation"]["rescale"] = true;
                els.push_back(uvOf(e, {"north", "south", "west", "east"}, {0, 0, 16, 16}));
            }
        B.add(b + (lit ? "_lit" : ""), model(tex, els), 0, yFor(facing, 180));
    } else if (b == "bell") {
        std::string const body = B.tex({"bell_body", "gold_block"}), bar = B.tex({"dark_oak_planks", "oak_planks"});
        if (body.empty()) return true;
        Json tex = {{"t", body}, {"bar", bar.empty() ? body : bar}, {"particle", body}};
        std::vector<Json> els{box({5, 6, 5}, {11, 13, 11}), box({4, 4, 4}, {12, 6, 12})};
        std::string const at = B.get("attachment");
        if (at == "floor" || at.empty()) {
            if (std::string const stone = B.tex({"stone"}); !stone.empty()) tex["post"] = stone;
            else tex["post"] = tex["bar"];
            els.push_back(box({2, 13, 7}, {14, 15, 9}, "#bar"));
            for (float x : {0.f, 14.f}) els.push_back(uvOf(uvs(box({x, 0, 6}, {x + 2, 16, 10}, "#post"), {0, 1, 4, 16}, {0, 0, 2, 4}), {"north", "south"}, {0, 1, 2, 16}));
        }
        else if (at == "ceiling") els.push_back(box({7, 13, 7}, {9, 16, 9}, "#bar"));
        else els.push_back(box({7, 13, at == "double_wall" ? 0.f : 3.f}, {9, 15, 16}, "#bar")); // from the wall it faces (south at y = 0)
        B.add(b + at, model(tex, els), 0, at.ends_with("wall") ? yFor(facing, 180) : yFor(facing));
    } else if (b == "cactus") {
        std::string const side = B.tex({"cactus_side"}), top = B.tex({"cactus_top"}), bottom = B.tex({"cactus_bottom"});
        if (side.empty()) return true;
        B.add(b, model(T3(top, side, bottom), {cube3({1, 0, 1}, {15, 16, 15})}));
    } else if (b == "chorus_plant") {
        std::string const t = B.tex({"chorus_plant"});
        if (t.empty()) return true;
        std::vector<Json> els{box({4, 4, 4}, {12, 12, 12})};
        if (B.get("north") == "true") els.push_back(box({4, 4, 0}, {12, 12, 4}));
        if (B.get("south") == "true") els.push_back(box({4, 4, 12}, {12, 12, 16}));
        if (B.get("west") == "true") els.push_back(box({0, 4, 4}, {4, 12, 12}));
        if (B.get("east") == "true") els.push_back(box({12, 4, 4}, {16, 12, 12}));
        if (B.get("up") == "true") els.push_back(box({4, 12, 4}, {12, 16, 12}));
        if (B.get("down") == "true") els.push_back(box({4, 0, 4}, {12, 4, 12}));
        B.add(b + "_" + stateKey(B.st), model(T(t), els));
    } else if (b == "cocoa") {
        int const         age = std::clamp(std::atoi(B.get("age").c_str()), 0, 2);
        std::string const t   = B.tex({"cocoa_stage_" + std::to_string(age), "cocoa_stage" + std::to_string(age), "cocoa"});
        if (t.empty()) return true;
        float const w = 4.f + 2.f * float(age), h = 5.f + 2.f * float(age);
        B.add(b + std::to_string(age), model(T(t), {uvs(box({8 - w / 2, 12 - h, 15 - w}, {8 + w / 2, 12, 15}), {16 - w, 4, 16, 4 + h}, {0, 0, w, w}),
                                                         uvOf(uvOf(plane({8, 12, 12}, {8, 16, 16}, {4, 5}), {"west"}, {12, 0, 16, 4}), {"east"}, {16, 0, 12, 4})}), 0, yFor(facing, 180));
    } else if (b == "conduit") {
        std::string const t = B.tex({"conduit_closed", "conduit", "prismarine"});
        if (t.empty()) return true;
        B.add(b, model(T(t), {box({5, 5, 5}, {11, 11, 11})}));
    } else if (b == "vine" || b == "glow_lichen" || b == "sculk_vein" || b == "resin_clump") {
        std::string const t = B.tex({b});
        if (t.empty()) return true;
        std::vector<Json> els;
        if (B.get("north") == "true") els.push_back(plane({0, 0, 0.8f}, {16, 16, 0.8f}, {2, 3}));
        if (B.get("south") == "true") els.push_back(plane({0, 0, 15.2f}, {16, 16, 15.2f}, {2, 3}));
        if (B.get("west") == "true") els.push_back(plane({0.8f, 0, 0}, {0.8f, 16, 16}, {4, 5}));
        if (B.get("east") == "true") els.push_back(plane({15.2f, 0, 0}, {15.2f, 16, 16}, {4, 5}));
        if (B.get("up") == "true") els.push_back(plane({0, 15.2f, 0}, {16, 15.2f, 16}, {0, 1}));
        if (B.get("down") == "true") els.push_back(plane({0, 0.8f, 0}, {16, 0.8f, 16}, {0, 1}));
        if (els.empty()) els.push_back(plane({0, 0, 0.8f}, {16, 16, 0.8f}, {2, 3})); // the default state: on one side
        if (b == "vine")
            for (auto& e : els)
                for (auto& [k, f] : e["faces"].items()) f["tintindex"] = 0;
        B.add(b + "_" + stateKey(B.st), model(T(t), els));
    } else if (b == "redstone_wire") { // a line to each side it joins, up the block there too, and a dot where they meet
        std::string const dot = B.java("redstone_dust_dot"), ns = B.java("redstone_dust_line0"), we = B.java("redstone_dust_line1");
        if (dot.empty() || ns.empty()) return true;
        Json const tex  = {{"dot", dot}, {"ns", ns}, {"we", we.empty() ? ns : we}, {"particle", dot}};
        auto       runs = [&](char const* side) { return B.get(side) == "side" || B.get(side) == "up"; };
        bool const n = runs("north"), s = runs("south"), w = runs("west"), e = runs("east");
        std::vector<std::pair<Json, int>> parts; // a part and the turn it is placed with
        auto half = [](float z, std::string const& t) {
            return uvOf(uvOf(plane({0, 0.25f, z}, {16, 0.25f, z + 8}, {0, 1}, t), {"up"}, {0, z, 16, z + 8}), {"down"}, {0, 16 - z, 16, 8 - z});
        };
        if ((n || s) == (w || e)) parts.push_back({uvs(plane({4, 0.25f, 4}, {12, 0.25f, 12}, {0, 1}, "#dot"), {4, 4, 12, 12}, {4, 4, 12, 12}), 0});
        if (n) parts.push_back({half(0, "#ns"), 0});
        if (s) parts.push_back({half(8, "#ns"), 0});
        if (e) parts.push_back({half(8, "#we"), 270});
        if (w) parts.push_back({half(0, "#we"), 270});
        for (auto const& [side, turn] : {std::pair{"north", 0}, {"east", 90}, {"south", 180}, {"west", 270}})
            if (B.get(side) == "up") parts.push_back({uvOf(uvOf(plane({0, 0, 0.25f}, {16, 16, 0.25f}, {2, 3}, "#ns"), {"south"}, {0, 0, 16, 16}), {"north"}, {16, 0, 0, 16}), turn});
        for (std::size_t i = 0; i < parts.size(); ++i) {
            for (auto& [k, f] : parts[i].first["faces"].items()) f["tintindex"] = 0;
            B.add(b + "_" + stateKey(B.st) + "_" + std::to_string(i), model(tex, {parts[i].first}), 0, parts[i].second);
        }
    } else if (b == "tripwire") {
        std::string const t = B.tex({"trip_wire", "tripwire"});
        if (t.empty()) return true;
        // The picture has the string lying along its top edge: a quarter of it for each quarter of the way.
        bool const n = B.get("north") == "true", s = B.get("south") == "true", w = B.get("west") == "true", e = B.get("east") == "true";
        std::vector<Json> els;
        auto run = [&](bool there, float from, bool northSouth) {
            if (there)
                for (float a : {from, from + 4}) {
                    Json const p = northSouth ? plane({7.75f, 1.5f, a}, {8.25f, 1.5f, a + 4}, {0, 1}) : plane({a, 1.5f, 7.75f}, {a + 4, 1.5f, 8.25f}, {0, 1});
                    els.push_back(uvOf(p, {"up", "down"}, {0, 0, 16, 2}, northSouth ? 90 : 0));
                }
        };
        bool const none = !(n || s || w || e);
        run(n || none, 0, true), run(s || none, 8, true), run(w, 0, false), run(e, 8, false);
        B.add(b + "_" + stateKey(B.st), model(T(t), els));
    } else if (b == "pink_petals" || b == "leaf_litter" || b == "wildflowers" || b == "frogspawn") {
        std::string const t = B.tex({b});
        if (t.empty()) return true;
        float const y = 0.25f;
        Json        e = plane({0, y, 0}, {16, y, 16}, {0, 1});
        if (b == "leaf_litter")
            for (auto& [k, f] : e["faces"].items()) f["tintindex"] = 0;
        B.add(b, model(T(t), {e}), 0, yFor(facing));
    } else if (b == "tripwire_hook") {
        std::string const t = B.tex({"trip_wire_source", "tripwire_hook"}), wood = B.tex({"oak_planks"});
        if (t.empty()) return true;
        B.add(b, model({{"t", t}, {"w", wood.empty() ? t : wood}, {"particle", t}}, {box({6.2f, 0, 14}, {9.8f, 8, 16}, "#w"), box({7.5f, 4, 10}, {8.5f, 5, 14})}),
              0, yFor(facing));
    } else if (b == "scaffolding") {
        std::string const top = B.tex({"scaffolding_top"}), side = B.tex({"scaffolding_side"}), bottom = B.tex({"scaffolding_bottom"});
        if (top.empty() && side.empty()) return true;
        Json tex = T3(top, side, bottom);
        std::vector<Json> els;
        for (float x : {0.f, 14.f})
            for (float z : {0.f, 14.f}) els.push_back(box({x, 0, z}, {x + 2, 16, z + 2}, "#side", {0, 2, 3, 4, 5}));
        // A frame with a floor in it: at the top, and at the foot too where nothing holds it up.
        for (float y : B.get("bottom") == "true" ? std::vector<float>{14, 0} : std::vector<float>{14}) {
            els.push_back(uvOf(plane({0, y + 1.99f, 0}, {16, y + 2, 16}, {0, 1}, "#top"), {"down"}, {0, 16, 16, 0}));
            for (float at : {0.f, 14.f}) { // the bars: the picture's top rows outside, the next two rows inside
                char const *out = at == 0 ? "north" : "south", *in = at == 0 ? "south" : "north";
                els.push_back(uvOf(uvOf(box({2, y, at}, {14, y + 2, at + 2}, "#side", {0, 2, 3}), {out}, {2, 0, 14, 2}), {in}, {2, 2, 14, 4}));
                out = at == 0 ? "west" : "east", in = at == 0 ? "east" : "west";
                els.push_back(uvOf(uvOf(box({at, y, 2}, {at + 2, y + 2, 14}, "#side", {0, 4, 5}), {out}, {14, 0, 2, 2}), {in}, {14, 2, 2, 4}));
            }
        }
        for (auto& e : els)
            if (e["faces"].contains("down") && e["faces"]["down"]["texture"] == "#side") e["faces"]["down"]["texture"] = "#bottom";
        B.add(b + B.get("bottom"), model(tex, els));
    } else if (b == "decorated_pot") {
        std::string const t = B.tex({"decorated_pot_side", "decorated_pot", "terracotta"});
        if (t.empty()) return true;
        B.add(b, model(T(t), {box({1, 0, 1}, {15, 13, 15}), box({4, 13, 4}, {12, 16, 12})}), 0, yFor(facing));
    } else if (b == "dragon_egg") {
        std::string const t = B.tex({"dragon_egg"});
        if (t.empty()) return true;
        B.add(b, model(T(t), {box({1, 0, 1}, {15, 4, 15}), box({2, 4, 2}, {14, 10, 14}), box({4, 10, 4}, {12, 14, 12}), box({6, 14, 6}, {10, 16, 10})}));
    } else if (b == "turtle_egg" || b == "sniffer_egg" || b == "dried_ghast") {
        std::string const t = B.tex({b + "_not_cracked_top", b + "_not_cracked", b, b + "_top"});
        if (t.empty()) return true;
        std::vector<Json> els;
        if (b == "sniffer_egg") {
            std::string const cracks = b + (B.get("hatch") == "2" ? "_very_cracked_" : B.get("hatch") == "1" ? "_slightly_cracked_" : "_not_cracked_");
            Json tex = {{"particle", t}}, egg = uvOf(uvs(box({1, 0, 2}, {15, 16, 14}), {0, 0, 14, 16}, {0, 0, 14, 12}), {"west", "east"}, {0, 0, 12, 16});
            for (auto& [k, f] : egg["faces"].items()) tex[k] = B.tex({cracks + (k == "up" ? "top" : k == "down" ? "bottom" : k)}), f["texture"] = "#" + k;
            B.add(b + B.get("hatch"), model(tex, {egg}));
            return true;
        }
        if (b == "turtle_egg") {
            int const n = std::clamp(std::atoi(B.get("eggs").c_str()), 1, 4);
            static V3 const at[4] = {{{5, 0, 4}}, {{1, 0, 7}}, {{9, 0, 9}}, {{6, 0, 11}}};
            for (int i = 0; i < n; ++i) els.push_back(box(at[i], {at[i][0] + 4, 7, at[i][2] + 4}));
        } else els.push_back(box({3, 0, 3}, {13, 10, 13}));
        B.add(b + B.get("eggs"), model(T(t), els), 0, yFor(facing));
    } else if (b == "bamboo") {
        std::string const t = B.tex({"bamboo_stalk", "bamboo"});
        if (t.empty()) return true;
        float const w = B.get("age") == "0" ? 2.f : 3.f; // young stalks are thinner
        Json        tex = T(t);
        std::vector<Json> els{uvOf(uvs(box({8 - w / 2, 0, 8 - w / 2}, {8 + w / 2, 16, 8 + w / 2}), {0, 0, w, 16}, {13, 0, 13 + w, w}), {"down"}, {13, 4, 13 + w, 4 + w})};
        std::string const leaves = B.get("leaves");
        if (std::string const l = leaves == "small" || leaves == "large" ? B.java("bamboo_" + leaves + "_leaves") : std::string{}; !l.empty()) {
            tex["leaves"] = l;
            for (Json e : {plane({0.8f, 0, 8}, {15.2f, 16, 8}, {2, 3}, "#leaves"), plane({8, 0, 0.8f}, {8, 16, 15.2f}, {4, 5}, "#leaves")}) els.push_back(uvs(e, {0, 0, 16, 16}, {0, 0, 16, 16}));
        }
        B.add(b + "_" + stateKey(B.st), model(tex, els));
    } else if (b == "azalea" || b == "flowering_azalea") { // a hollow bush on its plant
        std::string const top = B.java(b + "_top"), side = B.java(b + "_side"), plant = B.java("azalea_plant");
        if (top.empty() || side.empty()) return true;
        std::vector<Json> els{uvOf(uvOf(plane({0, 16, 0}, {16, 16, 16}, {0, 1}, "#top"), {"up"}, {0, 0, 16, 16}), {"down"}, {0, 16, 16, 0})};
        for (float at : {0.01f, 15.99f}) {
            std::array<float, 4> const one{0, 0, 16, 11}, other{16, 0, 0, 11};
            els.push_back(uvOf(uvOf(plane({0, 5, at}, {16, 16, at}, {2, 3}, "#side"), {"north"}, at < 8 ? one : other), {"south"}, at < 8 ? other : one));
            els.push_back(uvOf(uvOf(plane({at, 5, 0}, {at, 16, 16}, {4, 5}, "#side"), {"west"}, at < 8 ? one : other), {"east"}, at < 8 ? other : one));
        }
        if (!plant.empty())
            for (auto const& e : crossed(0, 15.9f, {0, 0, 16, 16}, "#plant", 0.1f)) els.push_back(e);
        B.add(b, model({{"top", top}, {"side", side}, {"plant", plant.empty() ? side : plant}, {"particle", side}}, els));
    } else if (b == "big_dripleaf" || b == "big_dripleaf_stem") {
        std::string const stem = B.java("big_dripleaf_stem"), top = B.java("big_dripleaf_top"), side = B.java("big_dripleaf_side"), tip = B.java("big_dripleaf_tip");
        if (stem.empty()) return true;
        bool const        leaf = b == "big_dripleaf";
        std::vector<Json> els;
        for (float a : {45.f, -45.f}) {
            els.push_back(turned(uvs(plane({5, 0, 12}, {11, leaf ? 15.f : 16.f, 12}, {2, 3}, "#stem"), {3, 0, 14, 16}, {}), 'y', a, {8, 8, 12}));
            els.back()["rotation"]["rescale"] = true;
        }
        std::string const tilt = B.get("tilt");
        if (leaf) {
            std::vector<Json> parts{uvOf(uvOf(plane({0, 15, 0}, {16, 15, 16}, {0, 1}, "#top"), {"up"}, {0, 0, 16, 16}), {"down"}, {0, 16, 16, 0}),
                                    uvOf(uvOf(plane({0, 11, 0}, {16, 15, 0}, {2, 3}, "#tip"), {"north"}, {0, 0, 16, 4}), {"south"}, {16, 0, 0, 4})};
            for (float x : {0.f, 16.f}) parts.push_back(uvOf(uvOf(plane({x, 11, 0}, {x, 15, 16}, {4, 5}, "#side"), {"west"}, {0, 0, 16, 4}), {"east"}, {16, 0, 0, 4}));
            for (auto& e : parts) els.push_back(tilt == "full" || tilt == "partial" ? turned(e, 'x', tilt == "full" ? -45.f : -22.5f, {8, 15, 16}) : e);
        }
        Json const tex = {{"stem", stem}, {"top", top.empty() ? stem : top}, {"side", side.empty() ? stem : side}, {"tip", tip.empty() ? stem : tip}, {"particle", stem}};
        B.add(b + tilt, model(tex, els), 0, yFor(facing));
    } else if (b == "sea_pickle") {
        std::string const t = B.java("sea_pickle");
        if (t.empty()) return true;
        struct Pickle {
            float x, z, h;
        };
        static std::vector<Pickle> const of[4] = {{{6, 6, 6}}, {{3, 3, 6}, {8, 8, 4}}, {{6, 9, 6}, {2, 2, 4}, {8, 4, 6}}, {{2, 2, 6}, {9, 10, 4}, {9, 2, 6}, {2, 8, 7}}};
        std::vector<Json> els;
        for (auto const& [x, z, h] : of[std::clamp(std::atoi(B.get("pickles").c_str()), 1, 4) - 1]) {
            Json e = uvOf(uvOf(box({x, 0, z}, {x + 4, h, z + 4}), {"up"}, {4, 1, 8, 5}), {"down"}, {8, 1, 12, 5});
            e      = uvOf(uvOf(uvOf(uvOf(e, {"north"}, {4, 5, 8, 5 + h}), {"south"}, {0, 5, 4, 5 + h}), {"west"}, {8, 5, 12, 5 + h}), {"east"}, {12, 5, 16, 5 + h});
            els.push_back(e);
            els.push_back(uvs(plane({x, h - 0.05f, z}, {x + 4, h - 0.05f, z + 4}, {1}), {8, 1, 12, 5}, {8, 1, 12, 5}));
            if (B.get("waterlogged") == "false") continue; // its light is out on land
            Json a = uvOf(uvOf(plane({x + 1.5f, h - 0.8f, z + 2}, {x + 2.5f, h + 2.7f, z + 2}, {2, 3}), {"north"}, {1, 0, 3, 5}), {"south"}, {3, 0, 1, 5});
            Json c = uvOf(uvOf(plane({x + 2, h - 0.8f, z + 1.5f}, {x + 2, h + 2.7f, z + 2.5f}, {4, 5}), {"west"}, {13, 0, 15, 5}), {"east"}, {15, 0, 13, 5});
            for (Json* p : {&a, &c}) {
                *p                          = turned(*p, 'y', 45, {x + 2, 8, z + 2});
                (*p)["rotation"]["rescale"] = true;
                els.push_back(*p);
            }
        }
        B.add(b + "_" + stateKey(B.st), model(T(t), els));
    } else if (b == "spore_blossom" || (ends(b, "_coral_fan"))) { // four petals sloping down from the middle
        std::string const t = B.java(b);
        if (t.empty()) return true;
        bool const        hangs = b == "spore_blossom";
        float const       y = hangs ? 15.7f : 0.f, o = hangs ? 16.f : 0.f, a = hangs ? -22.5f : 22.5f;
        std::vector<Json> els{
            turned(uvOf(uvOf(plane({8, y, 0}, {24, y, 16}, {0, 1}), {"up"}, {0, 0, 16, 16}, 90), {"down"}, {0, 16, 16, 0}, 270), 'z', a, {8, o, 0}),
            turned(uvOf(uvOf(plane({-8, y, 0}, {8, y, 16}, {0, 1}), {"up"}, {0, 0, 16, 16}, 270), {"down"}, {0, 16, 16, 0}, 90), 'z', -a, {8, o, 0}),
            turned(uvOf(uvOf(plane({0, y, 8}, {16, y, 24}, {0, 1}), {"up"}, {16, 16, 0, 0}), {"down"}, {16, 0, 0, 16}), 'x', -a, {0, o, 8}),
            turned(uvOf(uvOf(plane({0, y, -8}, {16, y, 8}, {0, 1}), {"up"}, {0, 0, 16, 16}), {"down"}, {0, 16, 16, 0}), 'x', a, {0, o, 8})};
        Json tex = T(t);
        if (std::string const base = hangs ? B.java("spore_blossom_base") : std::string{}; !base.empty())
            tex["base"] = base, els.push_back(uvs(plane({1, 15.9f, 1}, {15, 15.9f, 15}, {0, 1}, "#base"), {1, 1, 15, 15}, {1, 1, 15, 15}));
        B.add(b, model(tex, els));
    } else if (ends(b, "_coral_wall_fan")) {
        std::string const t = B.java(b.substr(0, b.size() - 9) + "_fan");
        if (t.empty()) return true;
        std::vector<Json> els;
        for (float a : {22.5f, -22.5f}) {
            els.push_back(turned(uvOf(uvOf(plane({0, 8, 0}, {16, 8, 16}, {0, 1}), {"up"}, {0, 0, 16, 16}), {"down"}, {16, 16, 0, 0}), 'x', a, {8, 8, 14}));
            els.back()["rotation"]["rescale"] = true;
        }
        B.add(b, model(T(t), els), 0, yFor(facing));
    } else if (b == "end_portal" || b == "end_gateway") {
        std::string const t = B.tex({"end_portal", "obsidian"});
        if (t.empty()) return true;
        B.add(b, model(T(t), {b == "end_portal" ? plane({0, 12, 0}, {16, 12, 16}, {0, 1}) : box({0, 0, 0}, {16, 16, 16})}));
    } else if (b == "nether_portal") {
        std::string const t = B.tex({"portal", "nether_portal"});
        if (t.empty()) return true;
        B.add(b, model(T(t), {box({0, 0, 6}, {16, 16, 10})}), 0, B.get("axis") == "z" ? 90 : 0);
    } else if (ends(b, "copper_golem_statue")) {
        std::string const t = B.tex({tb.substr(0, tb.size() - 12) + "_block", "copper_block"});
        if (t.empty()) return true;
        B.add(b, model(T(t), {box({4, 0, 5}, {12, 7, 11}), box({3.5f, 7, 4}, {12.5f, 13, 12}), box({7, 13, 7}, {9, 16, 9})}), 0, yFor(facing));
    } else return false;
    return true;
}

} // namespace

std::optional<VanillaShape> vanillaShape(std::string const& b, State const& st, std::function<bool(std::string const&)> const& has,
                                         std::string const& ownTexture, std::function<Json const*(std::string const&)> const& geometry) {
    Builder B{b, st, has, ownTexture, {}, geometry};
    auto    T = [](std::string const& t) { return Json{{"t", t}}; };
    // Waxed copper looks like the copper it covers.
    std::string const tb = b.starts_with("waxed_") ? b.substr(6) : b;

    auto const java = [&](std::string const& n) { return B.java(n); };
    if (auto cube = vanillaCube(b, st, java)) {
        B.add(b + "_" + stateKey(st), cube->model, cube->x, cube->y);
    } else if (b == "water" || b == "lava" || b == "bubble_column") {
        // How high it stands by itself: as many ninths of a block as there is fluid (8 in a source and in a
        // falling column; more fluid above would fill the block).
        std::string const fluid = b == "lava" ? "lava" : "water";
        std::string const still = java(fluid + "_still"), flow = java(fluid + "_flow");
        if (still.empty()) return std::nullopt;
        int const   level = b == "bubble_column" ? 0 : std::atoi(B.get("level").c_str());
        float const h     = float(level > 0 && level < 8 ? 8 - level : 8) / 9 * 16;
        Json        e     = uvOf(uvOf(box({0, 0, 0}, {16, h, 16}), {"up", "down"}, {0, 0, 16, 16}), {"north", "south", "west", "east"}, {0, (16 - h) / 2, 8, 8});
        for (char const* k : {"north", "south", "west", "east"}) e["faces"][k]["texture"] = flow.empty() ? "#t" : "#flow"; // its picture is two blocks wide
        if (fluid == "water")
            for (auto& [k, f] : e["faces"].items()) f["tintindex"] = 0;
        B.add(b + "_" + std::to_string(level), model({{"t", still}, {"flow", flow.empty() ? still : flow}, {"particle", still}}, {e}));
    } else if (ends(b, "_slab")) {
        std::string const t = B.material("_slab");
        if (t.empty()) return std::nullopt;
        std::string const type = B.get("type");
        V3 f{0, 0, 0}, to{16, 8, 16};
        if (type == "top") f[1] = 8, to[1] = 16;
        if (type == "double") to[1] = 16;
        B.add(b + "_" + type, model(T(t), {box(f, to)}));
    } else if (ends(b, "_stairs")) {
        std::string const t = B.material("_stairs");
        if (t.empty()) return std::nullopt;
        // Faces east at y=0: the low step on the west, the full part on the east.
        std::vector<Json> els{box({0, 0, 0}, {16, 8, 16}), box({8, 8, 0}, {16, 16, 16})};
        bool const  top   = B.get("half") == "top";
        std::string shape = B.get("shape");
        // Upside down it is turned over its east-west line: still facing the same way, left and right swapped.
        if (top && shape != "straight" && !shape.empty()) shape = shape.substr(0, 6) + (shape.ends_with("left") ? "right" : "left");
        if (shape == "outer_left") els = {box({0, 0, 0}, {16, 8, 16}), box({8, 8, 0}, {16, 16, 8})};
        else if (shape == "outer_right") els = {box({0, 0, 0}, {16, 8, 16}), box({8, 8, 8}, {16, 16, 16})};
        else if (shape == "inner_left") els.push_back(box({0, 8, 0}, {8, 16, 8}));
        else if (shape == "inner_right") els.push_back(box({0, 8, 8}, {8, 16, 16}));
        // The grain keeps its direction whichever way the stairs face, as in Java.
        B.add(b + "_" + shape, model(T(t), els), top ? 180 : 0, (yFor(B.get("facing")) + 270) % 360, true); // east -> 0
    } else if (ends(b, "_fence_gate")) {
        std::string const t = B.material("_fence_gate");
        if (t.empty()) return std::nullopt;
        bool const        open = B.get("open") == "true";
        std::vector<Json> els{box({0, 5, 7}, {2, 16, 9}), box({14, 5, 7}, {16, 16, 9})};
        if (open)
            for (float x : {0.f, 14.f}) {
                els.push_back(box({x, 6, 13}, {x + 2, 15, 15}));
                for (float y : {6.f, 12.f}) els.push_back(uvOf(box({x, y, 9}, {x + 2, y + 3, 13}, "#t", {0, 1, 4, 5}), {"west", "east"}, {13, 13 - y, 15, 16 - y}));
            }
        else els.push_back(box({2, 6, 7}, {14, 9, 9})), els.push_back(box({2, 12, 7}, {14, 15, 9})), els.push_back(box({6, 9, 7}, {10, 12, 9}));
        bool const inWall = B.get("in_wall") == "true"; // three pixels lower, the pictures as before
        if (inWall)
            for (auto& e : els) {
                float const x0 = e["from"][0].get<float>(), y0 = e["from"][1].get<float>(), z0 = e["from"][2].get<float>();
                float const x1 = e["to"][0].get<float>(), y1 = e["to"][1].get<float>(), z1 = e["to"][2].get<float>();
                if (!e["faces"].value("west", Json::object()).contains("uv")) e = uvOf(e, {"west", "east"}, {z0, 16 - y1, z1, 16 - y0});
                e = uvOf(e, {"north", "south"}, {x0, 16 - y1, x1, 16 - y0});
                e["from"][1] = y0 - 3, e["to"][1] = y1 - 3;
            }
        B.add(b + (open ? "_open" : "") + (inWall ? "_wall" : ""), model(T(t), els), 0, yFor(B.get("facing"), 180), true);
    } else if (ends(b, "_fence")) {
        std::string const t = B.material("_fence");
        if (t.empty()) return std::nullopt;
        std::vector<Json> els{box({6, 0, 6}, {10, 16, 10})};
        if (B.get("north") == "true") els.push_back(box({7, 12, 0}, {9, 15, 6})), els.push_back(box({7, 6, 0}, {9, 9, 6}));
        if (B.get("south") == "true") els.push_back(box({7, 12, 10}, {9, 15, 16})), els.push_back(box({7, 6, 10}, {9, 9, 16}));
        if (B.get("west") == "true") els.push_back(box({0, 12, 7}, {6, 15, 9})), els.push_back(box({0, 6, 7}, {6, 9, 9}));
        if (B.get("east") == "true") els.push_back(box({10, 12, 7}, {16, 15, 9})), els.push_back(box({10, 6, 7}, {16, 9, 9}));
        B.add(b + "_" + stateKey(st), model(T(t), els));
    } else if (ends(b, "_wall")) {
        std::string const t = B.material("_wall");
        if (t.empty()) return std::nullopt;
        std::vector<Json> els;
        if (B.get("up") != "false") els.push_back(box({4, 0, 4}, {12, 16, 12}));
        auto arm = [&](std::string const& side, V3 f, V3 to) {
            std::string const v = B.get(side);
            if (v == "none" || v == "false" || v.empty()) return;
            if (v == "tall") to[1] = 16;
            els.push_back(box(f, to));
        };
        arm("north", {5, 0, 0}, {11, 14, 8});
        arm("south", {5, 0, 8}, {11, 14, 16});
        arm("west", {0, 0, 5}, {8, 14, 11});
        arm("east", {8, 0, 5}, {16, 14, 11});
        if (els.empty()) els.push_back(box({4, 0, 4}, {12, 16, 12})); // nothing joined: a post (as the game places it)
        B.add(b + "_" + stateKey(st), model(T(t), els));
    } else if (ends(b, "_pane") || ends(b, "_bars")) {
        std::string t = ends(b, "_bars") ? B.tex({tb}) : B.tex({b.substr(0, b.size() - 5), "glass"});
        if (t.empty()) return std::nullopt;
        bool const n = B.get("north") == "true", s = B.get("south") == "true", w = B.get("west") == "true", e = B.get("east") == "true";
        std::vector<Json> els;
        Json              tex = T(t);
        if (ends(b, "_bars")) { // flat pictures crossing in the middle
            auto wall = [&](bool there, V3 f, V3 to, bool northSouth, float u = 7, float v = 9) {
                if (!there) return;
                Json const p = northSouth ? plane(f, to, {4, 5}) : plane(f, to, {2, 3});
                els.push_back(uvOf(uvOf(p, {"west", "north"}, {u, 0, v, 16}), {"east", "south"}, {v, 0, u, 16}));
            };
            bool const none = !(n || s || w || e);
            wall(n, {8, 0, 0}, {8, 16, 8}, true, 16, 8), wall(s, {8, 0, 8}, {8, 16, 16}, true, 8, 0), wall(w, {0, 0, 8}, {8, 16, 8}, false, 8, 0), wall(e, {8, 0, 8}, {16, 16, 8}, false, 16, 8);
            wall(none, {8, 0, 7}, {8, 16, 9}, true), wall(none, {7, 0, 8}, {9, 16, 8}, false);
            // The ends, and the strip along the top and the bottom.
            auto cap = [&](bool there, V3 f, V3 to, int out) {
                if (!there) return;
                els.push_back(plane(f, to, {out}));
                for (float y : {0.001f, 15.999f}) els.push_back(plane({f[0], y, f[2]}, {to[0], y, to[2]}, {0, 1}));
            };
            cap(n, {7, 0, 0}, {9, 16, 7}, 2), cap(s, {7, 0, 9}, {9, 16, 16}, 3), cap(w, {0, 0, 7}, {7, 16, 9}, 4), cap(e, {9, 0, 7}, {16, 16, 9}, 5);
            for (float y : {0.001f, 15.999f}) els.push_back(plane({7, y, 7}, {9, y, 9}, {0, 1}));
        } else {
            // Glass on the sides, the edge picture on the narrow faces; the middle shows glass where nothing joins.
            std::string const edge = B.java(b + "_top");
            tex["edge"]            = edge.empty() || edge == B.own ? t : edge;
            std::vector<int> open;
            for (auto const& [joined, face] : {std::pair{n, 2}, {s, 3}, {w, 4}, {e, 5}})
                if (!joined) open.push_back(face);
            if (!open.empty()) els.push_back(plane({7, 0, 7}, {9, 16, 9}, open));
            els.push_back(uvs(box({7, 0, 7}, {9, 16, 9}, "#edge", {0, 1}), {}, {7, 7, 9, 9}));
            auto arm = [&](bool there, V3 f, V3 to, int out) {
                if (!there) return;
                bool const ns = out < 4;
                els.push_back(plane(f, to, ns ? std::vector<int>{4, 5} : std::vector<int>{2, 3}));
                Json const ends = uvs(box(f, to, "#edge", {0, 1, out}), {7, 0, 9, 16}, {7, 0, 9, 7});
                els.push_back(ns ? ends : uvOf(ends, {"up", "down"}, {7, 0, 9, 7}, 90));
            };
            arm(n, {7, 0, 0}, {9, 16, 7}, 2), arm(s, {7, 0, 9}, {9, 16, 16}, 3), arm(w, {0, 0, 7}, {7, 16, 9}, 4), arm(e, {9, 0, 7}, {16, 16, 9}, 5);
        }
        B.add(b + "_" + stateKey(st), model(tex, els));
    } else if (ends(b, "_pressure_plate")) {
        std::string const t = B.material("_pressure_plate");
        if (t.empty()) return std::nullopt;
        bool const down = B.get("powered") == "true" || (!B.get("power").empty() && B.get("power") != "0");
        B.add(b + (down ? "_down" : ""), model(T(t), {box({1, 0, 1}, {15, down ? 0.5f : 1.f, 15})}));
    } else if (ends(b, "_carpet")) {
        std::string const t = b == "moss_carpet" ? B.tex({"moss_block"}) : B.tex({b.substr(0, b.size() - 7) + "_wool", b});
        if (t.empty()) return std::nullopt;
        B.add(b, model(T(t), {box({0, 0, 0}, {16, 1, 16})}));
    } else if (b == "snow") {
        std::string const t = B.tex({"snow"});
        int const         n = std::max(1, std::atoi(B.get("layers").c_str()));
        B.add(b + std::to_string(n), model(T(t), {box({0, 0, 0}, {16, float(2 * n), 16})}));
    } else if (b == "torch" || b == "soul_torch" || b == "redstone_torch" || b == "copper_torch") {
        std::string const t = b == "redstone_torch" ? B.tex({B.get("lit") == "false" ? "redstone_torch_off" : "redstone_torch"}) : B.tex({b});
        if (t.empty()) return std::nullopt;
        B.add(b + B.get("lit"), model(T(t), {torchAt(7, 0, 7, 10)}));
    } else if (b == "wall_torch" || b == "soul_wall_torch" || b == "redstone_wall_torch" || b == "copper_wall_torch") {
        std::string const name = b.substr(0, b.find("wall_")) + "torch";
        std::string const t    = name == "redstone_torch" ? B.tex({B.get("lit") == "false" ? "redstone_torch_off" : "redstone_torch"}) : B.tex({name});
        if (t.empty()) return std::nullopt;
        // Leans away from the wall on the west (faces east at y=0).
        B.add(b + B.get("lit"), model(T(t), {turned(torchAt(-1, 3.5f, 7, 10), 'z', -22.5f, {0, 3.5f, 8})}),
              0, (yFor(B.get("facing")) + 270) % 360);
    } else if (b == "lever") {
        std::string const base = B.tex({"cobblestone"}), stick = B.tex({"lever"});
        if (base.empty() || stick.empty()) return std::nullopt;
        bool const on  = B.get("powered") == "true";
        Json const tex = {{"base", base}, {"lever", stick}, {"particle", base}};
        std::string const face = B.get("face");
        int const         x    = face == "wall" ? 90 : face == "ceiling" ? 180 : 0;
        int const         y    = yFor(B.get("facing"), face == "ceiling" ? 180 : 0);
        B.add(b + (on ? "_on" : ""), model(tex, {uvOf(uvOf(box({5, 0, 4}, {11, 3, 12}, "#base"), {"north", "south"}, {5, 0, 11, 3}), {"west", "east"}, {4, 0, 12, 3}),
                                                  turned(uvs(box({7, 1, 7}, {9, 11, 9}, "#lever"), {7, 6, 9, 16}, {7, 6, 9, 8}), 'x', on ? -45.f : 45.f, {8, 1, 8})}),
              x, y);
    } else if (ends(b, "lightning_rod") || b == "end_rod") {
        std::string const t = B.tex({tb, b});
        if (t.empty()) return std::nullopt;
        // The pictures keep the rod and its end in the corner (as the game's own do).
        std::vector<Json> els = b == "end_rod"
                                    ? std::vector<Json>{uvs(box({6, 0, 6}, {10, 1, 10}), {2, 6, 6, 7}, {2, 2, 6, 6}), uvs(box({7, 1, 7}, {9, 16, 9}), {0, 0, 2, 15}, {0, 0, 2, 2})}
                                    : std::vector<Json>{uvs(box({7, 0, 7}, {9, 12, 9}), {0, 4, 2, 16}, {0, 4, 2, 6}), uvs(box({6, 12, 6}, {10, 16, 10}), {0, 0, 4, 4}, {0, 0, 4, 4})};
        std::string const f = B.get("facing");
        int x = 0, y = 0;
        if (f == "down") x = 180;
        else if (f != "up" && !f.empty()) x = 90, y = yFor(f);
        B.add(b, model(T(t), els), x, y);
    } else if (b == "chain" || ends(b, "_chain")) {
        std::string const t = B.tex({b == "chain" || b == "iron_chain" ? "chain1" : tb + "1", tb, "chain1"});
        if (t.empty()) return std::nullopt;
        // The links are in the picture's left three columns (as the game's chain picture has them).
        std::vector<Json> els{turned(uvs(box({6.5f, 0, 8}, {9.5f, 16, 8}, "#t", {2, 3}), {0, 0, 3, 16}, {0, 0, 3, 3}), 'y', 45, {8, 8, 8}),
                              turned(uvs(box({8, 0, 6.5f}, {8, 16, 9.5f}, "#t", {4, 5}), {3, 0, 6, 16}, {3, 0, 6, 3}), 'y', 45, {8, 8, 8})};
        std::string const a = B.get("axis");
        B.add(b, model(T(t), els), a == "y" || a.empty() ? 0 : 90, a == "x" ? 90 : 0);
    } else if (b == "lantern" || b == "soul_lantern" || ends(b, "copper_lantern")) {
        std::string const t = B.tex({tb, b});
        if (t.empty()) return std::nullopt;
        bool const        hang = B.get("hanging") == "true";
        float const       o    = hang ? 1.f : 0.f; // a hanging lantern sits one pixel higher, its chain above
        std::vector<Json> els{uvs(box({5, o, 5}, {11, 7 + o, 11}), {0, 2, 6, 9}, {0, 9, 6, 15}), uvs(box({6, 7 + o, 6}, {10, 9 + o, 10}), {1, 0, 5, 2}, {1, 10, 5, 14})};
        if (hang)
            els.push_back(turned(uvs(box({6.5f, 10, 8}, {9.5f, 16, 8}, "#t", {2, 3}), {14, 1, 11, 7}, {14, 1, 11, 7}), 'y', 45, {8, 8, 8})),
                els.push_back(turned(uvs(box({8, 10, 6.5f}, {8, 16, 9.5f}, "#t", {4, 5}), {14, 1, 11, 7}, {14, 1, 11, 7}), 'y', 45, {8, 8, 8}));
        else
            els.push_back(turned(uvs(box({6.5f, 9, 8}, {9.5f, 11, 8}, "#t", {2, 3}), {14, 1, 11, 3}, {14, 1, 11, 3}), 'y', 45, {8, 8, 8})),
                els.push_back(turned(uvs(box({8, 9, 6.5f}, {8, 11, 9.5f}, "#t", {4, 5}), {14, 1, 11, 3}, {14, 1, 11, 3}), 'y', 45, {8, 8, 8}));
        B.add(b + (hang ? "_hanging" : ""), model(T(t), els));
    } else if (b == "ladder") {
        std::string const t = B.tex({"ladder"});
        if (t.empty()) return std::nullopt;
        B.add(b, model(T(t), {box({0, 0, 15.2f}, {16, 16, 15.2f}, "#t", {2, 3})}), 0, yFor(B.get("facing")));
    } else if (b == "rail" || ends(b, "_rail")) {
        std::string const shape = B.get("shape");
        bool const        corner = shape == "north_east" || shape == "north_west" || shape == "south_east" || shape == "south_west";
        bool const        on     = B.get("powered") == "true";
        std::string const t = B.tex({b + (corner ? "_corner" : "") + (on ? "_on" : ""), b});
        if (t.empty()) return std::nullopt;
        // The curve's picture joins south and east; a slope goes up to the north or the south, turned for the others.
        int const y = shape == "east_west" || shape == "ascending_east" || shape == "ascending_west" || shape == "south_west" ? 90
                    : shape == "north_west" ? 180 : shape == "north_east" ? 270 : 0;
        Json      e = uvOf(box({0, 1, 0}, {16, 1, 16}, "#t", {0, 1}), {"down"}, {0, 16, 16, 0});
        if (shape.starts_with("ascending")) {
            e["from"][1] = 9, e["to"][1] = 9;
            e = turned(uvOf(e, {"up"}, {0, 0, 16, 16}), 'x', shape == "ascending_north" || shape == "ascending_east" ? 45.f : -45.f, {8, 9, 8});
            e["rotation"]["rescale"] = true;
        }
        B.add(b + shape + (on ? "_on" : ""), model(T(t), {e}), 0, y);
    } else if (b == "lily_pad") {
        std::string const t = B.tex({"lily_pad"});
        if (t.empty()) return std::nullopt;
        Json e                       = box({0, 0.25f, 0}, {16, 0.25f, 16}, "#t", {0, 1});
        e["faces"]["up"]["tintindex"] = 0, e["faces"]["down"]["tintindex"] = 0;
        B.add(b, model(T(t), {e}));
    } else if (ends(b, "_door")) {
        bool const        upper = B.get("half") == "upper";
        std::string const t     = B.tex({b + (upper ? "_top" : "_bottom"), b});
        if (t.empty()) return std::nullopt;
        bool const open = B.get("open") == "true";
        bool const right = B.get("hinge") == "right";
        int        y     = yFor(B.get("facing"), 270); // facing east at y = 0: against the west side
        if (open) y = (y + (right ? 270 : 90)) % 360;
        // The picture has the handle away from a left hinge as seen from outside; a right hinge mirrors it, opening mirrors it back.
        std::array<float, 4> const whole{0, 0, 16, 16}, mirrored{16, 0, 0, 16}, edge{0, 0, 3, 16}, edgeBack{3, 0, 0, 16};
        Json e = box({0, 0, 0}, {3, 16, 16});
        e      = uvOf(uvOf(e, {"west"}, right != open ? mirrored : whole), {"east"}, right != open ? whole : mirrored);
        e      = uvOf(uvOf(e, {"north"}, open && !right ? edge : edgeBack), {"south"}, open && right ? edgeBack : edge);
        e      = uvOf(e, {"down"}, right != open ? std::array<float, 4>{0, 13, 16, 16} : std::array<float, 4>{16, 13, 0, 16}, 90);
        if (right) e = uvOf(e, {"up"}, {0, 0, 16, 3}, open ? 90 : 270);
        else e = uvOf(e, {"up"}, {0, 3, 16, 0}, open ? 270 : 90);
        B.add(b + "_" + stateKey(st), model(T(t), {e}), 0, y);
    } else if (ends(b, "_trapdoor")) {
        std::string const t = B.tex({b});
        if (t.empty()) return std::nullopt;
        // Most wooden ones turn with the way they face, closed too (their pictures have an upside); the
        // others lie the same way whichever way they face.
        static char const* const turning[] = {"acacia_", "bamboo_", "birch_", "cherry_", "crimson_", "jungle_", "mangrove_", "pale_oak_", "spruce_", "warped_"};
        bool turns = false;
        for (char const* w : turning) turns |= b.starts_with(w);
        bool const top = B.get("half") == "top";
        if (turns) {
            int const y = yFor(B.get("facing"));
            if (B.get("open") == "true") {
                Json e = uvOf(uvOf(uvOf(box({0, 0, 13}, {16, 16, 16}), {"north", "south"}, {0, 16, 16, 0}), {"down"}, {0, 0, 16, 3}), {"up"}, {0, 3, 16, 0});
                e = uvOf(uvOf(e, {"west"}, {0, 0, 16, 3}, 90), {"east"}, {0, 3, 16, 0}, 90);
                B.add(b + "_open", model(T(t), {e}), top ? 180 : 0, top ? (y + 180) % 360 : y);
            } else {
                Json const e = uvOf(uvOf(uvOf(box({0, top ? 13.f : 0.f, 0}, {16, top ? 16.f : 3.f, 16}), {"north", "south", "west", "east"}, {0, 0, 16, 3}), {"up"}, {0, 16, 16, 0}), {"down"}, {0, 0, 16, 16});
                B.add(b + (top ? "_top" : "_bottom"), model(T(t), {e}), 0, y);
            }
        } else if (B.get("open") == "true") B.add(b + "_open", model(T(t), {box({0, 0, 13}, {16, 16, 16})}), 0, yFor(B.get("facing")));
        else if (B.get("half") == "top") B.add(b + "_top", model(T(t), {box({0, 13, 0}, {16, 16, 16})}));
        else B.add(b + "_bottom", model(T(t), {box({0, 0, 0}, {16, 3, 16})}));
    } else if (b == "flower_pot" || b.starts_with("potted_")) {
        std::string const t = B.tex({"flower_pot"});
        if (t.empty()) return std::nullopt;
        std::vector<Json> els{box({5, 0, 5}, {11, 6, 11})};
        Json              tex = T(t);
        if (b.starts_with("potted_")) {
            std::string const p = B.tex({b.substr(7)});
            if (!p.empty()) tex["plant"] = p, els = crossed(4, 16, {0, 0, 16, 16}, "#plant", 2.6f), els.insert(els.begin(), box({5, 0, 5}, {11, 6, 11}));
        }
        B.add(b, model(tex, els));
    } else if (b == "cake") {
        std::string const top = B.tex({"cake_top"}), side = B.tex({"cake_side"}), bottom = B.tex({"cake_bottom"});
        if (top.empty()) return std::nullopt;
        int const bites = std::atoi(B.get("bites").c_str());
        Json      e     = box({float(1 + 2 * bites), 0, 1}, {15, 8, 15}, "#side");
        e["faces"]["up"]["texture"] = "#top", e["faces"]["down"]["texture"] = "#bottom";
        B.add(b + std::to_string(bites), model({{"top", top}, {"side", side.empty() ? top : side}, {"bottom", bottom.empty() ? top : bottom}, {"particle", side}}, {e}));
    } else if (b == "grass_block") {
        std::string const top = B.tex({"grass_block_top", "grass_top"}), side = B.tex({"grass_block_side", "grass_side_carried", "grass_side"}), bottom = B.tex({"dirt"});
        if (top.empty() || side.empty()) return std::nullopt;
        Json e = box({0, 0, 0}, {16, 16, 16}, "#side");
        e["faces"]["up"]   = {{"texture", "#top"}, {"tintindex", 0}};
        e["faces"]["down"] = {{"texture", "#bottom"}};
        B.add(b, model({{"top", top}, {"side", side}, {"bottom", bottom.empty() ? side : bottom}, {"particle", bottom.empty() ? side : bottom}}, {e}));
    } else if (b == "dirt_path" || b == "grass_path" || b == "farmland") {
        bool const        path = b != "farmland";
        bool const        wet  = B.get("moisture") == "7";
        std::string const top  = path ? B.tex({"dirt_path_top", "grass_path_top"}) : B.tex({wet ? "farmland_moist" : "farmland", wet ? "farmland_wet" : "farmland_dry"});
        std::string const side = path ? B.tex({"dirt_path_side", "grass_path_side"}) : B.tex({"dirt"}), bottom = B.tex({"dirt"});
        if (top.empty()) return std::nullopt;
        Json e = box({0, 0, 0}, {16, 15, 16}, "#side");
        for (char const* k : {"north", "south", "west", "east"}) e["faces"][k]["uv"] = {0, 1, 16, 16};
        e["faces"]["up"]["texture"] = "#top", e["faces"]["down"]["texture"] = "#bottom";
        B.add(b + (wet ? "_moist" : ""), model({{"top", top}, {"side", side.empty() ? top : side}, {"bottom", bottom.empty() ? top : bottom}, {"particle", bottom}}, {e}));
    } else if (b == "melon_stem" || b == "pumpkin_stem" || b == "attached_melon_stem" || b == "attached_pumpkin_stem") {
        bool const        attached = b.starts_with("attached_");
        std::string const t        = B.tex({b, attached ? b.substr(9) : b});
        if (t.empty()) return std::nullopt;
        float const h = attached ? 10.f : float(2 * (std::atoi(B.get("age").c_str()) + 1));
        // It grows out of the ground: the top of its picture shows first.
        std::string const young = attached ? B.tex({b.substr(9)}) : t;
        std::vector<Json> els   = crossed(-1, attached ? 7.f : h - 1, {0, 0, 16, attached ? 8.f : h}, "#t", 0);
        Json              tex   = T(young.empty() ? t : young);
        if (attached) { // and bends over to the fruit (west at y = 0)
            tex["bent"] = t;
            els.push_back(uvOf(uvOf(plane({0, 0, 8}, {9, 16, 8}, {2, 3}, "#bent"), {"north"}, {9, 0, 0, 16}), {"south"}, {0, 0, 9, 16}));
        }
        for (auto& e : els)
            for (auto& [k, f] : e["faces"].items()) f["tintindex"] = 0;
        B.add(b + "_" + stateKey(st), model(tex, els), 0, attached ? yFor(B.get("facing"), 90) : 0);
    } else if (b == "heavy_core") {
        std::string const t = B.tex({"heavy_core"});
        if (t.empty()) return std::nullopt;
        B.add(b, model(T(t), {uvOf(uvs(box({4, 0, 4}, {12, 8, 12}), {0, 8, 8, 16}, {0, 0, 8, 8}), {"down"}, {8, 0, 16, 8})}));
    } else if (b == "sculk_sensor" || b == "calibrated_sculk_sensor") {
        std::string const top = B.tex({b + "_top", "sculk_sensor_top"}), side = B.tex({"sculk_sensor_side"}), bottom = B.tex({"sculk_sensor_bottom"});
        std::string const tendril = B.tex({"sculk_sensor_tendril_inactive", "sculk_sensor_tendril"});
        if (top.empty() || side.empty()) return std::nullopt;
        Json base = box({0, 0, 0}, {16, 8, 16}, "#side");
        for (char const* k : {"north", "south", "west", "east"}) base["faces"][k]["uv"] = {0, 8, 16, 16};
        base["faces"]["up"]["texture"] = "#top", base["faces"]["down"]["texture"] = "#bottom";
        std::vector<Json> els{base};
        Json              tex{{"top", top}, {"side", side}, {"bottom", bottom.empty() ? side : bottom}, {"particle", side}};
        if (!tendril.empty()) {
            tex["tendril"] = tendril;
            for (float x : {3.f, 13.f}) // one in each corner, across it
                for (float z : {3.f, 13.f}) {
                    std::array<float, 4> const one{4, 8, 12, 16}, other{12, 8, 4, 16};
                    Json const e = plane({x - 4, 8, z}, {x + 4, 16, z}, {2, 3}, "#tendril");
                    els.push_back(turned(uvOf(uvOf(e, {"north"}, x < 8 ? one : other), {"south"}, x < 8 ? other : one), 'y', x == z ? 45.f : -45.f, {x, 12, z}));
                }
        }
        bool const calibrated = b == "calibrated_sculk_sensor"; // a crystal in the middle, its input on the south
        if (calibrated) {
            std::string const crystal = B.tex({b + "_amethyst"}), input = B.tex({b + "_input_side"});
            if (!input.empty()) tex["input"] = input, els[0]["faces"]["south"]["texture"] = "#input";
            if (!crystal.empty()) {
                tex["crystal"] = crystal;
                for (auto const& e : crossed(8, 20, {0, 4, 16, 16}, "#crystal", 0)) els.push_back(e);
            }
        }
        bool const active = calibrated && B.get("sculk_sensor_phase") != "inactive" && !B.get("sculk_sensor_phase").empty();
        if (active)
            if (std::string const t = B.tex({"sculk_sensor_tendril_active"}); !t.empty()) tex["tendril"] = t;
        B.add(b + (active ? "_active" : ""), model(tex, els), 0, calibrated ? yFor(B.get("facing")) : 0);
    } else if (b == "sculk_shrieker") {
        std::string const top = B.tex({"sculk_shrieker_top"}), side = B.tex({"sculk_shrieker_side"}), bottom = B.tex({"sculk_shrieker_bottom"});
        std::string const inner = B.tex({"sculk_shrieker_inner_top"});
        if (top.empty() || side.empty()) return std::nullopt;
        Json base = box({0, 0, 0}, {16, 8, 16}, "#side");
        for (char const* k : {"north", "south", "west", "east"}) base["faces"][k]["uv"] = {0, 8, 16, 16};
        base["faces"]["up"]["texture"] = "#top", base["faces"]["down"]["texture"] = "#bottom";
        Json up = box({1, 8, 1}, {15, 15, 15}, "#side", {1, 2, 3, 4, 5});
        for (char const* k : {"north", "south", "west", "east"}) up["faces"][k]["uv"] = {1, 1, 15, 8};
        up["faces"]["up"]["texture"] = inner.empty() ? "#top" : "#inner";
        B.add(b, model({{"top", top}, {"side", side}, {"bottom", bottom.empty() ? side : bottom}, {"inner", inner.empty() ? top : inner}, {"particle", side}}, {base, up}));
    } else if (b == "piston_head") {
        bool const        sticky = B.get("type") == "sticky";
        std::string const face   = B.tex({sticky ? "piston_top_sticky" : "piston_top", sticky ? "piston_top_sticky" : "piston_top_normal"});
        std::string const side   = B.tex({"piston_side"});
        if (face.empty() || side.empty()) return std::nullopt;
        Json plate = box({0, 0, 0}, {16, 16, 4}, "#face");
        for (char const* k : {"up", "down", "west", "east"}) plate["faces"][k] = {{"texture", "#side"}, {"uv", {0, 0, 16, 4}}};
        Json rod = box({6, 6, 4}, {10, 10, 20}, "#side", {0, 1, 4, 5});
        for (auto& [k, f] : rod["faces"].items()) f["uv"] = {0, 4, 16, 8};
        std::string const facing = B.get("facing");
        int const         x      = facing == "up" ? 270 : facing == "down" ? 90 : 0;
        B.add(b + (sticky ? "_sticky" : ""), model({{"face", face}, {"side", side}, {"particle", side}}, {plate, rod}), x, x ? 0 : yFor(facing));
    } else if (b == "honey_block") {
        std::string const top = B.tex({"honey_block_top", "honey_top"}), side = B.tex({"honey_block_side", "honey_side"}), bottom = B.tex({"honey_block_bottom", "honey_bottom"});
        if (side.empty()) return std::nullopt;
        Json inner = box({1, 1, 1}, {15, 15, 15}, "#side"), outer = box({0, 0, 0}, {16, 16, 16}, "#side");
        for (Json* e : {&inner, &outer}) (*e)["faces"]["up"]["texture"] = "#top", (*e)["faces"]["down"]["texture"] = "#bottom";
        B.add(b, model({{"top", top.empty() ? side : top}, {"side", side}, {"bottom", bottom.empty() ? side : bottom}, {"particle", side}}, {inner, outer}));
    } else if (b == "beacon") {
        std::string const glass = B.tex({"glass"}), obsidian = B.tex({"obsidian"}), core = B.tex({"beacon"});
        if (glass.empty() || core.empty()) return std::nullopt;
        B.add(b, model({{"glass", glass}, {"obsidian", obsidian.empty() ? glass : obsidian}, {"core", core}, {"particle", glass}},
                       {box({3, 3, 3}, {13, 14, 13}, "#core"), box({2, 0.1f, 2}, {14, 3, 14}, "#obsidian"), box({0, 0, 0}, {16, 16, 16}, "#glass")}));
    } else if (b != "piston_head" && moreShapes(B, b, tb)) {
    } else {
        // Plants: two crossed pictures (tall plants: the half's picture).
        static char const* const plants[] = {"sapling", "dandelion", "poppy", "orchid", "allium", "bluet", "tulip", "daisy", "cornflower",
                                             "lily_of_the_valley", "wither_rose", "mushroom", "short_grass", "fern", "dead_bush", "seagrass",
                                             "sweet_berry_bush", "torchflower", "eyeblossom", "roots", "fungus", "nether_sprouts", "bush",
                                             "sunflower", "lilac", "rose_bush", "peony", "tall_grass", "large_fern", "pitcher_plant", "cobweb",
                                             "sugar_cane", "wheat", "carrots", "potatoes", "beetroots", "coral", "kelp", "weeping_vines",
                                             "twisting_vines", "cave_vines", "pale_hanging_moss", "spore_blossom", "mangrove_propagule",
                                             "short_dry_grass", "tall_dry_grass", "amethyst_cluster", "amethyst_bud", "pointed_dripstone",
                                             "azalea", "dripleaf", "pitcher_crop", "nether_wart", "sea_pickle", "cactus_flower", "firefly_bush"};
        bool plant = false;
        for (char const* p : plants) plant |= b.find(p) != std::string::npos;
        plant |= b == "grass" || b == "fire" || b == "soul_fire";
        if (!plant || b.find("block") != std::string::npos || b.find("leaves") != std::string::npos || b.starts_with("potted")) return std::nullopt;
        std::string t;
        bool        crop = false;
        if (!B.get("half").empty()) t = B.tex({b + (B.get("half") == "upper" ? "_top" : "_bottom")});
        else if (!B.get("age").empty()) {
            int const age = std::atoi(B.get("age").c_str());
            // Carrots and potatoes have four pictures for eight ages, nether wart three for four.
            int const stage = b == "carrots" || b == "potatoes" ? (age >= 7 ? 3 : age >= 4 ? 2 : age / 2) : b == "nether_wart" ? (age + 1) / 2 : age;
            crop = b == "wheat" || b == "beetroots" || b == "carrots" || b == "potatoes" || b == "nether_wart";
            if (crop) t = java(b + "_stage" + std::to_string(stage));
            if (t.empty()) t = B.tex({b + "_stage" + B.get("age"), b + "_stage0", b});
        } else t = B.tex({b});
        if (t.empty()) return std::nullopt;
        std::vector<Json> els = crossed(0, 16);
        if (crop) { // four rows, a pixel into the ground
            els.clear();
            for (float at : {4.f, 12.f}) {
                std::array<float, 4> const one{0, 0, 16, 16}, other{16, 0, 0, 16};
                els.push_back(uvOf(uvOf(plane({at, -1, 0}, {at, 15, 16}, {4, 5}), {"west"}, at < 8 ? one : other), {"east"}, at < 8 ? other : one));
                els.push_back(uvOf(uvOf(plane({0, -1, at}, {16, 15, at}, {2, 3}), {"north"}, at < 8 ? one : other), {"south"}, at < 8 ? other : one));
            }
        }
        int x = 0, y = 0;
        if (b.find("amethyst") != std::string::npos) // grows out of any side of a block
            if (std::string const f = B.get("facing"); f == "down") x = 180;
            else if (f != "up" && !f.empty()) x = 90, y = yFor(f);
        bool const tinted = (b.find("grass") != std::string::npos && b.find("dry") == std::string::npos) || b.find("fern") != std::string::npos || b == "sugar_cane";
        if (tinted)
            for (auto& e : els)
                for (auto& [k, f] : e["faces"].items()) f["tintindex"] = 0;
        B.add(b + "_" + stateKey(st), model(T(t), els), x, y);
    }
    if (B.out.placements.empty()) return std::nullopt;
    return B.out;
}

} // namespace tessera::studio
