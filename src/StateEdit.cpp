#include "StateEdit.h"

#include "BedrockVanilla.h"
#include "PackEdit.h"

#include <algorithm>
#include <array>
#include <set>

namespace tessera::studio {

namespace {

using Vec = std::array<int, 3>;

std::optional<Vec> dirVec(std::string const& prop, std::string const& v) {
    if (prop == "axis") {
        if (v == "x") return Vec{1, 0, 0};
        if (v == "y") return Vec{0, 1, 0};
        if (v == "z") return Vec{0, 0, 1};
        return std::nullopt;
    }
    if (v == "north") return Vec{0, 0, -1};
    if (v == "south") return Vec{0, 0, 1};
    if (v == "east") return Vec{1, 0, 0};
    if (v == "west") return Vec{-1, 0, 0};
    if (v == "up") return Vec{0, 1, 0};
    if (v == "down") return Vec{0, -1, 0};
    return std::nullopt;
}

// As the blockstate turns models: x first (north -> down), then y (north -> east).
Vec turn(Vec v, int x, int y) {
    for (int i = 0; i < x / 90 % 4; ++i) v = {v[0], v[2], -v[1]};
    for (int i = 0; i < y / 90 % 4; ++i) v = {-v[2], v[1], v[0]};
    return v;
}

bool same(Vec a, Vec b, bool axis) { return a == b || (axis && a == Vec{-b[0], -b[1], -b[2]}); }

// The rotation that points the model's own direction `m` at `target` (fewest x turns first).
std::optional<std::pair<int, int>> rotationFor(Vec m, Vec target, bool axis) {
    for (int x : {0, 90, 270, 180})
        for (int y : {0, 90, 180, 270})
            if (same(turn(m, x, y), target, axis)) return std::pair{x, y};
    return std::nullopt;
}

// The model's own direction, given how it is placed for the current value.
std::optional<Vec> nativeDir(Placement const& p, Vec current, bool axis) {
    for (Vec m : {Vec{0, 0, -1}, Vec{0, 0, 1}, Vec{1, 0, 0}, Vec{-1, 0, 0}, Vec{0, 1, 0}, Vec{0, -1, 0}})
        if (same(turn(m, p.x, p.y), current, axis)) return m;
    return std::nullopt;
}

std::vector<Placement> turned(std::vector<Placement> ps, std::string const& prop, std::string const& from, std::string const& to) {
    bool const axis = prop == "axis";
    auto const cur  = dirVec(prop, from);
    auto const tgt  = dirVec(prop, to);
    if (!cur || !tgt) return {};
    for (auto& p : ps) {
        if (p.written.is_object() && valueOr(p.written, "z", 0) % 360 != 0) return {}; // a turn about z too (Java 1.21.11): not worked out here
        auto m = nativeDir(p, *cur, axis);
        if (!m) return {};
        auto r = rotationFor(*m, *tgt, axis);
        if (!r) return {};
        p.x = r->first, p.y = r->second;
    }
    return ps;
}

std::string replaceInKey(std::string const& key, std::string const& prop, std::string const& value) {
    State s = parseKey(key);
    s[prop] = value;
    // Keep the key's own order of properties.
    std::string out;
    bool        found = false;
    size_t      start = 0;
    while (start < key.size()) {
        size_t const comma = key.find(',', start);
        std::string  part  = key.substr(start, comma - start);
        std::string  k     = part.substr(0, part.find('='));
        out += (out.empty() ? "" : ",") + (k == prop ? k + "=" + value : part);
        found |= k == prop;
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return found ? out : std::string{};
}

} // namespace

std::string directionProperty(BlockStates const& states) {
    for (char const* p : {"facing", "horizontal_facing", "axis"})
        for (auto const& [k, v] : states.props)
            if (k == p) return k;
    return {};
}

int applyToDirections(Blockstate& bs, std::string const& javaBlock, State const& state, std::string const& prop, std::string& error) {
    auto const& states = statesOf(javaBlock);
    auto        values = std::find_if(states.props.begin(), states.props.end(), [&](auto const& e) { return e.first == prop; });
    if (values == states.props.end() || !state.contains(prop)) {
        error = "no direction";
        return 0;
    }
    std::string const from    = state.at(prop);
    int               written = 0;
    if (!bs.multipart) {
        int const v = bs.variantFor(state);
        if (v < 0) {
            error = "no entry";
            return 0;
        }
        std::string const key = bs.variants[size_t(v)].first;
        if (!parseKey(key).contains(prop)) {
            error = "applies to all";
            return 0;
        }
        for (auto const& to : values->second) {
            if (to == from) continue;
            auto ps = turned(bs.variants[size_t(v)].second, prop, from, to);
            if (ps.empty()) continue;
            std::string const k  = replaceInKey(key, prop, to);
            auto              it = std::find_if(bs.variants.begin(), bs.variants.end(), [&](auto const& e) { return e.first == k; });
            if (it != bs.variants.end()) it->second = ps;
            else bs.variants.emplace_back(k, ps);
            ++written;
        }
        return written;
    }
    // Multipart: the parts drawn now that name this direction get a turned copy for every other one.
    std::vector<Blockstate::Part> add;
    for (int pi : bs.partsFor(state)) {
        auto const& part = bs.parts[size_t(pi)];
        if (!part.when.is_object() || !part.when.contains(prop) || !part.when[prop].is_string() || part.when[prop].get<std::string>() != from) continue;
        for (auto const& to : values->second) {
            if (to == from) continue;
            auto ps = turned(part.apply, prop, from, to);
            if (ps.empty()) continue;
            Json when  = part.when;
            when[prop] = to;
            auto it    = std::find_if(bs.parts.begin(), bs.parts.end(), [&](auto const& p) { return p.when == when; });
            if (it != bs.parts.end()) it->apply = ps;
            else add.push_back({when, ps});
            ++written;
        }
    }
    for (auto& p : add) bs.parts.push_back(std::move(p));
    if (!written) error = "no part names the direction";
    return written;
}

bool splitVariants(Blockstate& bs, std::string const& javaBlock) {
    if (bs.multipart) return false;
    auto const& states = statesOf(javaBlock);
    if (states.all.empty() || states.all.size() > 1024) return false;
    std::vector<std::pair<std::string, std::vector<Placement>>> out;
    for (auto const& s : states.all) {
        int const v = bs.variantFor(s);
        if (v >= 0) out.emplace_back(stateKey(s), bs.variants[size_t(v)].second);
    }
    bs.variants = std::move(out);
    return true;
}

bool saveBlockstate(fs::path const& packFolder, std::string const& javaBlock, Blockstate const& bs) {
    return writeFile(packFolder / "assets" / "minecraft" / "blockstates" / pathOf(javaBlock + ".json"), bs.toJson().dump(2));
}

bool startBlock(fs::path const& packFolder, Sources const& sources, TextureStore& store, std::string const& javaBlock, std::string& note) {
    // Java's own, with the models it uses (so the pack keeps working without Java Edition).
    if (sources.jar)
        if (auto text = sources.jar->read("assets/minecraft/blockstates/" + javaBlock + ".json"))
            if (auto bs = Blockstate::parse(*text)) {
                std::set<std::string> models;
                for (auto const& [k, ps] : bs->variants)
                    for (auto const& p : ps) models.insert(p.model);
                for (auto const& part : bs->parts)
                    for (auto const& p : part.apply) models.insert(p.model);
                for (std::string m : models)
                    for (int guard = 0; guard < 8 && !m.empty(); ++guard) {
                        if (java::builtinModel(m)) break; // Tessera has it
                        // (a model the pack has already is the author's: it stays)
                        std::string const path = assetPath(m, "models", ".json");
                        auto              t    = sources.pack ? sources.pack->read(path) : std::nullopt;
                        if (!t) {
                            if (!(t = sources.jar->read(path))) break;
                            writeFile(packFolder / pathOf(path), *t);
                        }
                        auto const j = parseModel(*t);
                        m            = j.is_object() ? normalName(j.value("parent", std::string{})) : std::string{};
                    }
                note = "java";
                return writeFile(packFolder / "assets" / "minecraft" / "blockstates" / pathOf(javaBlock + ".json"), *text);
            }
    // The pack has the block's models already: only the states are missing.
    int from = 0;
    if (auto text = sources.readBlockstate(javaBlock, &from); text && from == 3) {
        note = "java";
        return writeFile(packFolder / "assets" / "minecraft" / "blockstates" / pathOf(javaBlock + ".json"), *text);
    }
    // A cube of the game's own textures, copied into the pack.
    if (!sources.game) return false;
    auto faces = sources.game->cubeFaces(bedrockNameOf(javaBlock), javaBlock);
    if (!faces) return false;
    char const*                        names[6] = {"down", "up", "north", "south", "west", "east"};
    std::map<std::string, std::string> written; // source -> texture name in the pack
    Json                               tex = Json::object();
    for (size_t i = 0; i < 6; ++i) {
        std::string const& src = (*faces)[i];
        if (!written.contains(src)) {
            auto const& e = store.get(src);
            if (e.image.empty()) return false;
            std::string leaf = src.substr(src.rfind('/') + 1);
            std::string const name = "block/" + resourceName(leaf);
            std::error_code ec; // (pictures and models the pack has already are the author's: they stay)
            if (!fs::exists(texturePath(packFolder, name), ec)) writeFile(texturePath(packFolder, name), java::encodePng(e.image));
            written[src] = name;
        }
        tex[names[i]] = "minecraft:" + written[src];
    }
    tex["particle"] = tex["north"];
    Json const model = {{"parent", "minecraft:block/cube"}, {"textures", tex}};
    fs::path const modelFile = packFolder / "assets" / "minecraft" / "models" / "block" / pathOf(javaBlock + ".json");
    std::error_code ec;
    if (!fs::exists(modelFile, ec)) writeFile(modelFile, model.dump(2));
    // A block that turns gets one entry per direction (the cube's front faces north, as Java models do).
    Blockstate        bs;
    auto const&       states = statesOf(javaBlock);
    std::string const dp     = directionProperty(states);
    if (!dp.empty()) {
        std::string const base = dp == "axis" ? "y" : "north";
        auto              it   = std::find_if(states.props.begin(), states.props.end(), [&](auto const& e) { return e.first == dp; });
        if (it != states.props.end() && std::find(it->second.begin(), it->second.end(), base) != it->second.end()) {
            bs.variants.emplace_back(dp + "=" + base, std::vector<Placement>{Placement{"block/" + javaBlock}});
            State st = states.defaults;
            st[dp]   = base;
            std::string error;
            applyToDirections(bs, javaBlock, st, dp, error);
        }
    }
    if (bs.variants.empty()) {
        bs.multipart = true;
        bs.parts.push_back({nullptr, {Placement{"block/" + javaBlock}}});
    }
    note = "bedrock";
    return saveBlockstate(packFolder, javaBlock, bs);
}

} // namespace tessera::studio
