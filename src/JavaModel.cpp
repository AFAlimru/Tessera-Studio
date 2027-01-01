#include "JavaModel.h"

#include "BedrockVanilla.h"
#include "core/JsonDepth.h"

#include <algorithm>
#include <cmath>
#include <mutex>

namespace tessera::studio {

namespace {

constexpr int kDir[6][3] = {{0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}};
char const*   kFace[6]   = {"down", "up", "north", "south", "west", "east"};

int faceIndex(std::string const& n) {
    for (int i = 0; i < 6; ++i)
        if (n == kFace[i]) return i;
    return -1;
}

int dirOf(float x, float y, float z) {
    for (int d = 0; d < 6; ++d)
        if (std::abs(x - float(kDir[d][0])) < 1e-3f && std::abs(y - float(kDir[d][1])) < 1e-3f && std::abs(z - float(kDir[d][2])) < 1e-3f) return d;
    return -1;
}

std::optional<Json> parseJson(std::string const& text) {
    if (nestsTooDeep(text)) return std::nullopt;
    auto j = Json::parse(text, nullptr, false, true);
    if (j.is_discarded()) return std::nullopt;
    return j;
}

// Java's default UV of a face, from the element's box (0..16).
std::array<float, 4> defaultUv(int face, std::array<float, 3> const& f, std::array<float, 3> const& t) {
    switch (face) {
    case 0: return {f[0], 16 - t[2], t[0], 16 - f[2]};
    case 1: return {f[0], f[2], t[0], t[2]};
    case 2: return {16 - t[0], 16 - t[1], 16 - f[0], 16 - f[1]};
    case 3: return {f[0], 16 - t[1], t[0], 16 - f[1]};
    case 4: return {f[2], 16 - t[1], t[2], 16 - f[1]};
    default: return {16 - t[2], 16 - t[1], 16 - f[2], 16 - f[1]};
    }
}

// The four corners of a face (top-left, top-right, bottom-right, bottom-left as the texture lies).
std::array<std::array<float, 3>, 4> faceCorners(int face, std::array<float, 3> const& f, std::array<float, 3> const& t) {
    float const x1 = f[0], y1 = f[1], z1 = f[2], x2 = t[0], y2 = t[1], z2 = t[2];
    switch (face) {
    case 0: return {{{x1, y1, z2}, {x2, y1, z2}, {x2, y1, z1}, {x1, y1, z1}}};
    case 1: return {{{x1, y2, z1}, {x2, y2, z1}, {x2, y2, z2}, {x1, y2, z2}}};
    case 2: return {{{x2, y2, z1}, {x1, y2, z1}, {x1, y1, z1}, {x2, y1, z1}}};
    case 3: return {{{x1, y2, z2}, {x2, y2, z2}, {x2, y1, z2}, {x1, y1, z2}}};
    case 4: return {{{x1, y2, z1}, {x1, y2, z2}, {x1, y1, z2}, {x1, y1, z1}}};
    default: return {{{x2, y2, z2}, {x2, y2, z1}, {x2, y1, z1}, {x2, y1, z2}}};
    }
}

// Blockstate rotation in steps of 90 degrees, around the block's centre (coordinates 0..16).
std::array<float, 3> placeRotate(std::array<float, 3> p, int xSteps, int ySteps, int zSteps, bool vector) {
    float c = vector ? 0.f : 8.f;
    float x = p[0] - c, y = p[1] - c, z = p[2] - c;
    for (int i = 0; i < xSteps; ++i) { // north -> down
        float const ny = z, nz = -y;
        y = ny, z = nz;
    }
    for (int i = 0; i < ySteps; ++i) { // north -> east
        float const nx = -z, nz = x;
        x = nx, z = nz;
    }
    for (int i = 0; i < zSteps; ++i) { // up -> east
        float const nx = y, ny = -x;
        x = nx, y = ny;
    }
    return {x + c, y + c, z + c};
}

std::mutex                                   gStatesMutex;
std::map<std::string, BlockStates>           gStates;

} // namespace

std::string normalName(std::string const& name) {
    std::string n = name;
    if (n.starts_with("minecraft:")) n = n.substr(10);
    return n;
}

std::string assetPath(std::string const& name, char const* kind, char const* ext) {
    std::string ns = "minecraft", path = normalName(name);
    if (auto c = path.find(':'); c != std::string::npos) ns = path.substr(0, c), path = path.substr(c + 1);
    // Connected-texture tiles live beside their rule, not among the textures: "optifine/ctm/glass/0".
    if (ns == "minecraft" && std::string_view(kind) == "textures" && path.starts_with("optifine/")) return "assets/minecraft/" + path + ext;
    return "assets/" + ns + "/" + kind + "/" + path + ext;
}

std::optional<std::string> Sources::readModel(std::string const& name, int* from) const {
    if (overrides)
        if (auto it = overrides->find(normalName(name)); it != overrides->end()) {
            if (from) *from = 1;
            return it->second;
        }
    if (shapes)
        if (auto it = shapes->find(normalName(name)); it != shapes->end()) {
            if (from) *from = 4;
            return it->second;
        }
    std::string const path = assetPath(name, "models", ".json");
    if (pack)
        if (auto d = pack->read(path)) {
            if (from) *from = 1;
            return d;
        }
    if (jar)
        if (auto d = jar->read(path)) {
            if (from) *from = 2;
            return d;
        }
    if (auto d = java::builtinModel(normalName(name))) {
        if (from) *from = 3;
        return d;
    }
    return std::nullopt;
}

std::optional<std::string> Sources::readBlockstate(std::string const& javaBlock, int* from) const {
    std::string const path = "assets/minecraft/blockstates/" + javaBlock + ".json";
    if (pack)
        if (auto d = pack->read(path)) {
            if (from) *from = 1;
            return d;
        }
    if (jar)
        if (auto d = jar->read(path)) {
            if (from) *from = 2;
            return d;
        }
    // A pack may bring only the models: the game draws them where the block's own states say, so does Studio.
    // (A block the pack leaves alone keeps Studio's shape, in the game's own textures.)
    if (pack)
        if (auto d = java::readVanilla(nullptr, path))
            if (auto bs = Blockstate::parse(*d)) {
                auto const changes = [&](std::vector<Placement> const& ps) {
                    return std::any_of(ps.begin(), ps.end(), [&](Placement const& p) { return packChanges(p.model); });
                };
                if (std::any_of(bs->variants.begin(), bs->variants.end(), [&](auto const& v) { return changes(v.second); }) ||
                    std::any_of(bs->parts.begin(), bs->parts.end(), [&](auto const& p) { return changes(p.apply); })) {
                    if (from) *from = 3;
                    return d;
                }
            }
    return std::nullopt;
}

bool Sources::packChanges(std::string const& model) const {
    std::string m = model;
    for (int guard = 0; guard < 16 && !m.empty(); ++guard) {
        int  from = 0;
        auto text = readModel(m, &from);
        if (!text) return false;
        if (from == 1) return true;
        auto const j = parseModel(*text);
        if (!j.is_object()) return false;
        m = j.value("parent", std::string{});
    }
    return false;
}

// ---- pictures ----

TextureStore::Entry const& TextureStore::get(std::string const& name) {
    auto it = mEntries.find(name);
    if (it != mEntries.end()) return it->second;
    Entry e;
    if (name.starts_with("bedrock:")) {
        // The pack's own copy (painted in Studio, or any Bedrock pack override) before the game's.
        if (mSources.pack)
            if (auto d = mSources.pack->read(name.substr(8) + ".png"))
                if (auto img = java::decodePng(*d)) e.image = std::move(*img), e.source = Pack;
        if (e.source == None && mSources.game)
            if (auto img = mSources.game->image(name.substr(8))) e.image = std::move(*img), e.source = Game;
    } else {
        std::string const path = assetPath(name, "textures", ".png");
        if (mSources.pack)
            if (auto d = mSources.pack->read(path))
                if (auto img = java::decodePng(*d)) e.image = std::move(*img), e.source = Pack;
        if (e.source == None && mSources.pack) // the pack's Bedrock picture of it comes before Java's vanilla one, as in the bake
            if (auto img = packBedrockTexture(*mSources.pack, name)) e.image = std::move(*img), e.source = Pack;
        if (e.source == None && mSources.jar)
            if (auto d = mSources.jar->read(path))
                if (auto img = java::decodePng(*d)) e.image = std::move(*img), e.source = Jar;
        if (e.source == None && mSources.game && name.find(':') == std::string::npos)
            if (auto img = mSources.game->texture(name)) e.image = std::move(*img), e.source = Game;
        // Java pictures of one colour all over (nothing to see in the first): Bedrock has none of them.
        if (e.source == None && (name == "block/redstone_dust_overlay" || name == "block/lightning_rod_on"))
            e.image = {16, 16, std::vector<uint32_t>(256, name == "block/lightning_rod_on" ? 0xFFFFFFFFu : 0u)}, e.source = Jar;
    }
    return mEntries.emplace(name, std::move(e)).first->second;
}

java::Image* TextureStore::edit(std::string const& name) {
    get(name);
    return &mEntries[name].image;
}

void TextureStore::put(std::string const& name, java::Image image, Source source) {
    auto& e  = mEntries[name];
    e.image  = std::move(image);
    e.source = source;
}

std::string TextureStore::nameOf(java::Image const* image) const {
    for (auto const& [n, e] : mEntries)
        if (&e.image == image) return n;
    return {};
}

void TextureStore::forget(std::string const& name) { mEntries.erase(name); }

// ---- models ----

std::string Model::resolve(std::string ref) const {
    if (!ref.starts_with("#") && textures.contains(ref)) ref.insert(ref.begin(), '#'); // Java takes the key without its '#' too
    for (int guard = 0; guard < 16 && ref.starts_with("#"); ++guard) {
        auto it = textures.find(ref.substr(1));
        if (it == textures.end()) return {};
        ref = it->second;
    }
    if (ref.starts_with("#")) return {};
    return normalName(ref);
}

namespace {
bool asNumber(Json& v) {
    if (v.is_number()) return true;
    if (v.is_string()) {
        std::string const& s   = v.get_ref<std::string const&>();
        char*              end = nullptr;
        double const       d   = std::strtod(s.c_str(), &end);
        if (end != s.c_str() && *end == 0 && std::isfinite(d)) {
            if (d == std::floor(d) && std::abs(d) < 1e9) v = int(d);
            else v = d;
            return true;
        }
    }
    return false;
}
bool asNumbers(Json& v, size_t n) {
    return v.is_array() && v.size() == n && std::all_of(v.begin(), v.end(), asNumber);
}
void keepNumber(Json& in, char const* key) {
    if (auto it = in.find(key); it != in.end() && !asNumber(*it)) in.erase(it);
}
void keepNumbers(Json& in, char const* key, size_t n) {
    if (auto it = in.find(key); it != in.end() && !asNumbers(*it, n)) in.erase(it);
}
void keepText(Json& in, char const* key) {
    if (auto it = in.find(key); it != in.end() && !it->is_string()) {
        if (it->is_number() || it->is_boolean()) *it = it->dump();
        else in.erase(it);
    }
}
} // namespace

Json parseModel(std::string const& text) {
    Json j = nestsTooDeep(text) ? Json() : Json::parse(text, nullptr, false, true);
    if (!j.is_object()) return Json();
    if (auto p = j.find("parent"); p != j.end() && !p->is_string()) j.erase(p);
    if (auto t = j.find("textures"); t != j.end() && !t->is_object()) j.erase(t);
    auto els = j.find("elements");
    if (els == j.end()) return j;
    if (!els->is_array()) {
        j.erase(els);
        return j;
    }
    for (auto it = els->begin(); it != els->end();) it = it->is_object() ? it + 1 : els->erase(it);
    for (auto& e : *els) {
        if (!e.contains("from") || !asNumbers(e["from"], 3)) e["from"] = {0, 0, 0};
        if (!e.contains("to") || !asNumbers(e["to"], 3)) e["to"] = {16, 16, 16};
        keepText(e, "name");
        if (auto r = e.find("rotation"); r != e.end()) {
            if (!r->is_object()) e.erase(r);
            else {
                keepNumbers(*r, "origin", 3);
                if (auto a = r->find("axis"); a != r->end() && !a->is_string()) r->erase(a);
                keepNumber(*r, "angle");
                if (auto s = r->find("rescale"); s != r->end() && !s->is_boolean()) r->erase(s);
            }
        }
        auto fs = e.find("faces");
        if (fs == e.end()) continue;
        if (!fs->is_object()) {
            *fs = Json::object();
            continue;
        }
        for (auto it = fs->begin(); it != fs->end();) it = it->is_object() ? std::next(it) : fs->erase(it);
        for (auto& f : *fs) {
            keepText(f, "texture");
            keepNumbers(f, "uv", 4);
            keepNumber(f, "rotation");
            keepNumber(f, "tintindex");
        }
    }
    return j;
}

Model loadModel(Sources const& sources, std::string const& name) {
    Model                 m;
    std::string           cur = normalName(name);
    std::set<std::string> seen;
    bool                  haveElements = false;
    while (!cur.empty() && seen.insert(cur).second) {
        auto text = sources.readModel(cur);
        if (!text) {
            if (!cur.starts_with("builtin/")) m.missing = cur;
            break;
        }
        Json const doc = parseModel(*text);
        if (!doc.is_object()) {
            m.missing = cur;
            break;
        }
        Json const* const j = &doc;
        m.chain.push_back(cur);
        m.found = true;
        if (auto t = j->find("textures"); t != j->end() && t->is_object())
            for (auto const& [k, v] : t->items())
                if (v.is_string() && !m.textures.contains(k)) m.textures[k] = v.get<std::string>();
        if (!haveElements)
            if (auto e = j->find("elements"); e != j->end() && e->is_array()) {
                haveElements = true;
                for (auto const& je : *e) {
                    ModelElement el;
                    if (!je.contains("from") || !je.contains("to")) continue;
                    for (size_t i = 0; i < 3; ++i) el.from[i] = je["from"][i].get<float>(), el.to[i] = je["to"][i].get<float>();
                    if (auto r = je.find("rotation"); r != je.end() && r->is_object()) {
                        el.rotated = true;
                        if (auto o = r->find("origin"); o != r->end() && o->is_array() && o->size() == 3)
                            for (size_t i = 0; i < 3; ++i) el.origin[i] = (*o)[i].get<float>();
                        std::string const a = r->value("axis", std::string{"y"});
                        el.axis              = a.empty() ? 'y' : a[0];
                        el.angle             = r->value("angle", 0.f);
                        el.rescale           = r->value("rescale", false);
                    }
                    if (auto fs = je.find("faces"); fs != je.end() && fs->is_object())
                        for (auto const& [fk, fv] : fs->items()) {
                            int const fi = faceIndex(fk);
                            if (fi < 0 || !fv.is_object()) continue;
                            ModelFace f;
                            f.texture = fv.value("texture", std::string{});
                            if (auto uv = fv.find("uv"); uv != fv.end() && uv->is_array() && uv->size() == 4) {
                                for (size_t i = 0; i < 4; ++i) f.uv[i] = (*uv)[i].get<float>();
                                f.hasUv = true;
                            }
                            f.rotation     = fv.value("rotation", 0);
                            f.tint         = fv.value("tintindex", -1);
                            el.faces[size_t(fi)] = f;
                        }
                    m.elements.push_back(std::move(el));
                }
            }
        cur = normalName(j->value("parent", std::string{}));
    }
    return m;
}

// ---- blockstates ----

Json Placement::toJson() const {
    Json            j   = written.is_object() ? written : Json::object(); // only what was changed is written anew
    Placement const was = fromJson(j);
    if (was.model != model || !j.contains("model")) j["model"] = model.find(':') == std::string::npos ? "minecraft:" + model : model;
    auto set = [&](char const* key, bool same, bool plain, Json value) {
        if (same) return;
        if (plain) j.erase(key);
        else j[key] = std::move(value);
    };
    set("x", was.x == x, x == 0, x);
    set("y", was.y == y, y == 0, y);
    set("z", was.z == z, z == 0, z);
    set("uvlock", was.uvlock == uvlock, !uvlock, true);
    set("weight", was.weight == weight, weight == 1, weight);
    return j;
}

Placement Placement::fromJson(Json const& j) {
    Placement p;
    if (!j.is_object()) return p;
    // a value of another type (text, say) counts as not written, as in the bake: value() would throw
    auto const number = [&](char const* key, int fallback) {
        auto const it = j.find(key);
        return it != j.end() && it->is_number() ? it->get<int>() : fallback;
    };
    if (auto const m = j.find("model"); m != j.end() && m->is_string()) p.model = normalName(m->get<std::string>());
    p.x = ((number("x", 0) % 360) + 360) % 360;
    p.y = ((number("y", 0) % 360) + 360) % 360;
    p.z = ((number("z", 0) % 360) + 360) % 360; // since Java 1.21.11
    if (auto const u = j.find("uvlock"); u != j.end() && u->is_boolean()) p.uvlock = u->get<bool>();
    p.weight  = number("weight", 1);
    p.written = j;
    return p;
}

namespace {
std::vector<Placement> placementsOf(Json const& v) {
    std::vector<Placement> out;
    if (v.is_array())
        for (auto const& e : v) out.push_back(Placement::fromJson(e));
    else if (v.is_object()) out.push_back(Placement::fromJson(v));
    return out;
}
Json placementsJson(std::vector<Placement> const& ps) {
    if (ps.size() == 1) return ps.front().toJson();
    Json a = Json::array();
    for (auto const& p : ps) a.push_back(p.toJson());
    return a;
}
bool whenMatches(Json const& when, State const& state) {
    if (when.is_null()) return true;
    if (!when.is_object()) return false;
    if (auto o = when.find("OR"); o != when.end() && o->is_array())
        return std::any_of(o->begin(), o->end(), [&](Json const& w) { return whenMatches(w, state); });
    if (auto a = when.find("AND"); a != when.end() && a->is_array())
        return std::all_of(a->begin(), a->end(), [&](Json const& w) { return whenMatches(w, state); });
    for (auto const& [k, v] : when.items()) {
        std::string const want = v.is_string() ? v.get<std::string>() : v.dump();
        auto              s    = state.find(k);
        std::string const have = s == state.end() ? std::string{} : s->second;
        bool              any  = false;
        size_t            start = 0;
        while (start <= want.size()) {
            size_t const bar = want.find('|', start);
            if (want.substr(start, bar - start) == have) any = true;
            if (bar == std::string::npos) break;
            start = bar + 1;
        }
        if (!any) return false;
    }
    return true;
}
} // namespace

State parseKey(std::string const& key) {
    State  s;
    size_t start = 0;
    while (start < key.size()) {
        size_t const comma = key.find(',', start);
        std::string  part  = key.substr(start, comma - start);
        if (auto eq = part.find('='); eq != std::string::npos) s[part.substr(0, eq)] = part.substr(eq + 1);
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return s;
}

std::string stateKey(State const& state) {
    std::string k;
    for (auto const& [a, b] : state) k += (k.empty() ? "" : ",") + a + "=" + b;
    return k;
}

bool keyMatches(std::string const& key, State const& state) {
    for (auto const& [k, v] : parseKey(key)) {
        auto it = state.find(k);
        if (it == state.end() || it->second != v) return false;
    }
    return true;
}

std::optional<Blockstate> Blockstate::parse(std::string const& text) {
    auto j = parseJson(text);
    if (!j || !j->is_object()) return std::nullopt;
    Blockstate b;
    b.written     = *j;
    b.hadVariants = j->contains("variants");
    b.written.erase("variants");
    if (auto v = j->find("variants"); v != j->end() && v->is_object())
        for (auto const& [k, val] : v->items()) b.variants.emplace_back(k == "normal" ? std::string{} : k, placementsOf(val));
    if (auto mp = j->find("multipart"); mp != j->end() && mp->is_array()) {
        b.multipart = true;
        b.written.erase("multipart");
        if (j->contains("variants")) b.written["variants"] = (*j)["variants"]; // (not used, but the author's)
        for (auto const& part : *mp) {
            Part p;
            if (part.is_object()) p.written = part, p.written.erase("when"), p.written.erase("apply");
            if (auto w = part.find("when"); w != part.end()) p.when = *w;
            if (auto a = part.find("apply"); a != part.end()) p.apply = placementsOf(*a);
            b.parts.push_back(std::move(p));
        }
    }
    return b;
}

Json Blockstate::toJson() const {
    Json out = written.is_object() ? written : Json::object();
    if (multipart) {
        Json a = Json::array();
        for (auto const& p : parts) {
            Json part = p.written.is_object() ? p.written : Json::object();
            part["apply"] = placementsJson(p.apply);
            if (!p.when.is_null()) part["when"] = p.when;
            a.push_back(part);
        }
        out["multipart"] = a;
        return out;
    }
    Json v = Json::object();
    for (auto const& [k, ps] : variants) v[k] = placementsJson(ps);
    if (hadVariants || !v.empty()) out["variants"] = v; // (not added to a file that has none)
    return out;
}

int Blockstate::variantFor(State const& state) const {
    for (size_t i = 0; i < variants.size(); ++i)
        if (keyMatches(variants[i].first, state)) return int(i);
    return -1;
}

std::vector<int> Blockstate::partsFor(State const& state) const {
    std::vector<int> out;
    for (size_t i = 0; i < parts.size(); ++i)
        if (whenMatches(parts[i].when, state)) out.push_back(int(i));
    return out;
}

std::vector<Placement> Blockstate::placementsFor(State const& state) const {
    std::vector<Placement> out;
    if (multipart) {
        for (int i : partsFor(state))
            if (!parts[size_t(i)].apply.empty()) out.push_back(parts[size_t(i)].apply.front());
    } else if (int v = variantFor(state); v >= 0 && !variants[size_t(v)].second.empty())
        out.push_back(variants[size_t(v)].second.front());
    return out;
}

std::vector<std::string> const& javaBlocks() {
    static std::vector<std::string> names = [] {
        std::vector<std::string> v;
        for (auto const table = java::mappings(); auto const& [k, s] : *table) v.push_back(k);
        return v;
    }();
    return names;
}

BlockStates const& statesOf(std::string const& javaBlock) {
    std::lock_guard lock(gStatesMutex);
    if (auto it = gStates.find(javaBlock); it != gStates.end()) return it->second;
    BlockStates bs;
    auto const  table = java::mappings();
    auto const& m     = *table;
    if (auto it = m.find(javaBlock); it != m.end()) {
        bool const hasProps = std::any_of(it->second.begin(), it->second.end(), [](auto const& e) { return !e.first.empty(); });
        // The table goes back to old versions of Java: only the newest set of properties is a state of today
        // (a jigsaw had "facing" once, now "orientation"; no blockstate file answers to the old one).
        auto properties = [](State const& s) {
            std::string names;
            for (auto const& [k, v] : s) names += k + ",";
            return names;
        };
        std::string today;
        int         newest = -1;
        for (auto const& [key, bed] : it->second)
            if (!key.empty() && bed.dataVersion > newest) newest = bed.dataVersion, today = properties(parseKey(key));
        for (auto const& [key, bed] : it->second) {
            if (hasProps && key.empty()) continue;
            State s = parseKey(key);
            if (hasProps && properties(s) != today) continue;
            bs.all.push_back(s);
            for (auto const& [k, v] : s) {
                auto p = std::find_if(bs.props.begin(), bs.props.end(), [&](auto const& e) { return e.first == k; });
                if (p == bs.props.end()) bs.props.push_back({k, {v}});
                else if (std::find(p->second.begin(), p->second.end(), v) == p->second.end()) p->second.push_back(v);
            }
        }
        // Numbers in order; the default state is the table's "" entry when it names one.
        for (auto& [k, vals] : bs.props)
            if (std::all_of(vals.begin(), vals.end(), [](std::string const& v) { return !v.empty() && std::all_of(v.begin(), v.end(), ::isdigit); }))
                std::sort(vals.begin(), vals.end(), [](std::string const& a, std::string const& b) { return std::stoi(a) < std::stoi(b); });
        if (!bs.all.empty()) bs.defaults = bs.all.front();
        if (auto d = it->second.find(""); d != it->second.end() && hasProps)
            for (auto const& [key, bed] : it->second)
                if (!key.empty() && bed.states == d->second.states && properties(parseKey(key)) == today) {
                    bs.defaults = parseKey(key);
                    break;
                }
    }
    return gStates.emplace(javaBlock, std::move(bs)).first->second;
}

std::string bedrockNameOf(std::string const& javaBlock) {
    auto const  table = java::mappings();
    auto const& m     = *table;
    if (auto it = m.find(javaBlock); it != m.end() && !it->second.empty()) return it->second.begin()->second.name;
    return javaBlock;
}

std::pair<std::string, State> bedrockStateOf(std::string const& javaBlock, State const& state) {
    auto const  table = java::mappings();
    auto const& m     = *table;
    auto        it = m.find(javaBlock);
    if (it == m.end()) return {};
    auto s = it->second.find(stateKey(state));
    if (s == it->second.end()) s = it->second.find("");
    if (s == it->second.end()) return {};
    State bs;
    for (auto const& [k, v] : parseKey(s->second.states)) bs[normalName(k)] = v;
    // Bedrock has one direction for two of Java's on a floor or ceiling, and the table swaps on and off to keep
    // the handle's side. A pack shows power, so the rules go by that (Tessera's kAgree): so does the lookup.
    if (javaBlock == "lever")
        if (auto p = state.find("powered"); p != state.end()) bs["open_bit"] = p->second;
    return {s->second.name, bs};
}

// ---- drawing ----

uint32_t tintFor(std::string const& b, State const& state) {
    auto has = [&](char const* s) { return b.find(s) != std::string::npos; };
    if (b == "redstone_wire") {
        int const p = state.contains("power") ? std::atoi(state.at("power").c_str()) : 0;
        float const f = float(p) / 15.f;
        int const   r = int(255 * (f * 0.6f + (f > 0 ? 0.4f : 0.3f)));
        int const   g = int(std::clamp(f * f * 0.7f - 0.5f, 0.f, 1.f) * 255);
        int const   bl = int(std::clamp(f * f * 0.6f - 0.7f, 0.f, 1.f) * 255);
        return uint32_t(r << 16 | g << 8 | bl);
    }
    if (b == "birch_leaves") return 0x80A755;
    if (b == "spruce_leaves") return 0x619961;
    if (b == "cherry_leaves" || b == "pale_oak_leaves" || b == "azalea_leaves" || b == "flowering_azalea_leaves") return 0xFFFFFF;
    if (has("leaves") || b == "vine") return 0x48B518;
    if (has("water") || b == "bubble_column") return 0x3F76E4;
    if (b == "lily_pad") return 0x208030;
    if (b == "melon_stem" || b == "pumpkin_stem") { // from green to yellow as it grows
        int const age = state.contains("age") ? std::atoi(state.at("age").c_str()) : 0;
        return uint32_t(age * 32 << 16 | (255 - age * 8) << 8 | age * 4);
    }
    if (b.starts_with("attached_")) return 0xE0C71C;
    if (b.ends_with("_banner")) { // the cloth's dye (Java's DyeColor)
        static std::map<std::string, uint32_t> const dyes = {
            {"white", 0xF9FFFE},      {"orange", 0xF9801D}, {"magenta", 0xC74EBD}, {"light_blue", 0x3AB3DA}, {"yellow", 0xFED83D}, {"lime", 0x80C71F},
            {"pink", 0xF38BAA},       {"gray", 0x474F52},   {"light_gray", 0x9D9D97}, {"cyan", 0x169C9C},    {"purple", 0x8932B8}, {"blue", 0x3C44AA},
            {"brown", 0x835432},      {"green", 0x5E7C16},  {"red", 0xB02E26},     {"black", 0x1D1D21}};
        auto it = dyes.find(b.substr(0, b.size() - (b.ends_with("_wall_banner") ? 12 : 7)));
        return it == dyes.end() ? 0xFFFFFF : it->second;
    }
    if (b == "leaf_litter") return 0xA37546; // dry foliage
    if (has("grass") || has("fern") || b == "sugar_cane" || b == "bush" || b == "pink_petals" || b == "wildflowers") return 0x91BD59;
    return b.empty() ? 0x91BD59 : 0xFFFFFF; // a model by itself: grass; Java tints no other block
}

Drawn drawPlacements(Sources const& sources, TextureStore& store, std::vector<Placement> const& placements, std::string const& javaBlock,
                     State const& state) {
    Drawn          out;
    uint32_t const tint = tintFor(javaBlock, state);
    out.placed = placements;
    for (size_t pi = 0; pi < placements.size(); ++pi) {
        auto const& pl    = placements[pi];
        Model const model = loadModel(sources, pl.model);
        if (!model.found || !model.missing.empty()) out.missingModels.push_back(model.missing.empty() ? pl.model : model.missing);
        int const xs = pl.x / 90 % 4, ys = pl.y / 90 % 4, zs = pl.z / 90 % 4;
        for (size_t ei = 0; ei < model.elements.size(); ++ei) {
            auto const& el = model.elements[ei];
            for (int fi = 0; fi < 6; ++fi) {
                auto const& face = el.faces[size_t(fi)];
                if (!face) continue;
                std::string const texName = model.resolve(face->texture);
                auto corners = faceCorners(fi, el.from, el.to);
                // Element rotation (Java: counter-clockwise looking from the positive axis).
                if (el.rotated && el.angle != 0) {
                    float const a = el.angle * 3.14159265f / 180.f, c = std::cos(a), s = std::sin(a);
                    float const k = el.rescale ? 1.f / c : 1.f;
                    for (auto& p : corners) {
                        float x = p[0] - el.origin[0], y = p[1] - el.origin[1], z = p[2] - el.origin[2];
                        float nx = x, ny = y, nz = z;
                        if (el.axis == 'x') ny = y * c - z * s, nz = y * s + z * c, ny *= k, nz *= k;
                        else if (el.axis == 'z') nx = x * c - y * s, ny = x * s + y * c, nx *= k, ny *= k;
                        else nx = x * c + z * s, nz = -x * s + z * c, nx *= k, nz *= k;
                        p = {nx + el.origin[0], ny + el.origin[1], nz + el.origin[2]};
                    }
                }
                for (auto& p : corners) p = placeRotate(p, xs, ys, zs, false);
                // Later models (overlays of a multipart) sit a hair outside, as the bake places them,
                // so a decal in the plane of a face shows on top of it.
                if (pi > 0) {
                    auto const nrm = placeRotate({float(kDir[fi][0]), float(kDir[fi][1]), float(kDir[fi][2])}, xs, ys, zs, true);
                    for (auto& p : corners)
                        for (size_t a = 0; a < 3; ++a) p[a] += nrm[a] * 0.032f * float(std::min<size_t>(pi, 4));
                }
                // The face's direction after both rotations (-1 when tilted).
                auto const n = placeRotate({float(kDir[fi][0]), float(kDir[fi][1]), float(kDir[fi][2])}, xs, ys, zs, true);
                int        dir = el.rotated && el.angle != 0 ? -1 : dirOf(n[0], n[1], n[2]);
                std::array<float, 4> uv = face->hasUv ? face->uv : defaultUv(fi, el.from, el.to);
                std::array<std::array<float, 2>, 4> const uvc{{{uv[0], uv[1]}, {uv[2], uv[1]}, {uv[2], uv[3]}, {uv[0], uv[3]}}};
                int const                                 rot = ((face->rotation / 90) % 4 + 4) % 4;
                Quad                                      q;
                auto const&                               entry = store.get(texName);
                q.tex  = entry.image.empty() ? nullptr : &entry.image;
                q.dir  = dir;
                q.tint = face->tint >= 0 ? tint : 0xFFFFFF;
                for (size_t v = 0; v < 4; ++v) {
                    for (size_t a = 0; a < 3; ++a) q.p[v * 3 + a] = corners[v][a] / 16.f;
                    auto c = uvc[(v + 4 - size_t(rot)) % 4]; // "rotation" turns the texture clockwise
                    if (pl.uvlock && (xs || ys || zs)) { // by the baker's own rule, so both agree
                        auto const locked = java::lockedUv(fi, xs * 90, ys * 90, zs * 90, c[0], c[1]);
                        c = {float(locked.first), float(locked.second)};
                    }
                    q.uv[v * 2]     = c[0] / 16.f;
                    q.uv[v * 2 + 1] = c[1] / 16.f;
                }
                out.quads.push_back(q);
                out.textures.push_back(texName);
                out.elements.push_back(int(ei));
                out.placements.push_back(int(pi));
            }
        }
    }
    return out;
}

Drawn drawBedrockCube(BedrockVanilla const* game, TextureStore& store, std::string const& javaBlock) {
    Drawn out;
    if (!game) return out;
    auto const faces = game->cubeFaces(bedrockNameOf(javaBlock), javaBlock);
    if (!faces) return out;
    for (int fi = 0; fi < 6; ++fi) {
        std::string const name  = (*faces)[size_t(fi)];
        auto const&       entry = store.get(name);
        auto const        c     = faceCorners(fi, {0, 0, 0}, {16, 16, 16});
        Quad              q;
        q.tex = entry.image.empty() ? nullptr : &entry.image;
        q.dir = fi;
        if (javaBlock.ends_with("_leaves")) q.tint = tintFor(javaBlock, {}); // grey in the file, coloured by the game
        static constexpr float uv[8] = {0, 0, 1, 0, 1, 1, 0, 1};
        for (size_t v = 0; v < 4; ++v) {
            for (size_t a = 0; a < 3; ++a) q.p[v * 3 + a] = c[v][a] / 16.f;
            q.uv[v * 2] = uv[v * 2], q.uv[v * 2 + 1] = uv[v * 2 + 1];
        }
        out.quads.push_back(q);
        out.textures.push_back(name);
        out.elements.push_back(-1);
        out.placements.push_back(-1);
    }
    return out;
}

java::Image rasterIcon(std::vector<Quad> const& quads, int size) {
    java::Image img;
    img.width = img.height = size;
    img.pixels.assign(size_t(size) * size_t(size), 0);
    // Isometric: looking from the south-east, above (as inventory blocks are drawn).
    float const yaw = 0.7854f, pitch = 0.5236f;
    float const cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    auto        project = [&](float x, float y, float z, float& sx, float& sy2, float& depth) {
        x -= 0.5f, y -= 0.5f, z -= 0.5f;
        float const rx = x * cy - z * sy;
        float const rz = x * sy + z * cy;
        float const ry = y * cp - rz * sp;
        depth          = y * sp + rz * cp;
        float const s  = float(size) * 0.6f;
        sx             = float(size) / 2 + rx * s;
        sy2            = float(size) / 2 - ry * s;
    };
    std::vector<float> zbuf(size_t(size) * size_t(size), -1e9f);
    static constexpr float kShade[6] = {0.5f, 1.0f, 0.8f, 0.8f, 0.6f, 0.6f};
    for (auto const& q : quads) {
        if (!q.tex || q.tex->empty()) continue;
        float sx[4], syy[4], dz[4];
        for (int k = 0; k < 4; ++k) project(q.p[size_t(k * 3)], q.p[size_t(k * 3 + 1)], q.p[size_t(k * 3 + 2)], sx[k], syy[k], dz[k]);
        float const shade = q.dir >= 0 && q.dir < 6 ? kShade[q.dir] : 0.8f;
        float const vs    = q.tex->height > q.tex->width && q.tex->height % q.tex->width == 0 ? float(q.tex->width) / float(q.tex->height) : 1.f;
        for (auto const& tri : {std::array<int, 3>{0, 1, 2}, std::array<int, 3>{0, 2, 3}}) {
            float const x0 = sx[tri[0]], y0 = syy[tri[0]], x1 = sx[tri[1]], y1 = syy[tri[1]], x2 = sx[tri[2]], y2 = syy[tri[2]];
            float const area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
            if (std::abs(area) < 1e-6f) continue;
            int const minX = std::max(0, int(std::floor(std::min({x0, x1, x2}))));
            int const maxX = std::min(size - 1, int(std::ceil(std::max({x0, x1, x2}))));
            int const minY = std::max(0, int(std::floor(std::min({y0, y1, y2}))));
            int const maxY = std::min(size - 1, int(std::ceil(std::max({y0, y1, y2}))));
            for (int y = minY; y <= maxY; ++y)
                for (int x = minX; x <= maxX; ++x) {
                    float const px = float(x) + 0.5f, py = float(y) + 0.5f;
                    float const w1 = ((px - x0) * (y2 - y0) - (x2 - x0) * (py - y0)) / area;
                    float const w2 = ((x1 - x0) * (py - y0) - (px - x0) * (y1 - y0)) / area;
                    float const w0 = 1 - w1 - w2;
                    if (w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f) continue;
                    float const d = w0 * dz[tri[0]] + w1 * dz[tri[1]] + w2 * dz[tri[2]];
                    float&      zb = zbuf[size_t(y) * size_t(size) + size_t(x)];
                    if (d < zb) continue;
                    float const u  = w0 * q.uv[size_t(tri[0] * 2)] + w1 * q.uv[size_t(tri[1] * 2)] + w2 * q.uv[size_t(tri[2] * 2)];
                    float const v  = (w0 * q.uv[size_t(tri[0] * 2 + 1)] + w1 * q.uv[size_t(tri[1] * 2 + 1)] + w2 * q.uv[size_t(tri[2] * 2 + 1)]) * vs;
                    int const   tx = std::clamp(int(u * float(q.tex->width)), 0, q.tex->width - 1);
                    int const   ty = std::clamp(int(v * float(q.tex->height)), 0, q.tex->height - 1);
                    uint32_t const t = q.tex->at(tx, ty);
                    if ((t >> 24) < 26) continue;
                    zb = d;
                    auto ch = [&](int sh, int tsh) { return uint32_t(std::clamp(float((t >> sh) & 0xFF) * shade * float((q.tint >> tsh) & 0xFF) / 255.f, 0.f, 255.f)); };
                    img.pixels[size_t(y) * size_t(size) + size_t(x)] = ch(0, 16) | (ch(8, 8) << 8) | (ch(16, 0) << 16) | 0xFF000000u;
                }
        }
    }
    return img;
}

} // namespace tessera::studio
