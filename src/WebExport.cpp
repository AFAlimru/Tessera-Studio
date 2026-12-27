#include "WebExport.h"

#include "BedrockVanilla.h"
#include "BlockInfo.h"
#include "JavaModel.h"
#include "VanillaShapes.h"

#include "core/item/ItemDef.h"

#include <Windows.h>
#include <bcrypt.h>
#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <unordered_map>

#pragma comment(lib, "bcrypt.lib")

namespace tessera::studio {

namespace {

// ---- bytes ----------------------------------------------------------------------------------------

std::string base64(void const* data, size_t size) {
    static constexpr char kDigits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    auto const*           p         = static_cast<uint8_t const*>(data);
    std::string           out;
    out.reserve((size + 2) / 3 * 4);
    for (size_t i = 0; i < size; i += 3) {
        uint32_t const v = uint32_t(p[i]) << 16 | (i + 1 < size ? uint32_t(p[i + 1]) << 8 : 0) | (i + 2 < size ? uint32_t(p[i + 2]) : 0);
        out += kDigits[v >> 18];
        out += kDigits[(v >> 12) & 63];
        out += i + 1 < size ? kDigits[(v >> 6) & 63] : '=';
        out += i + 2 < size ? kDigits[v & 63] : '=';
    }
    return out;
}

// 'sha256-<base64>', as a Content-Security-Policy names an inline script or style.
std::string cspHash(std::string_view text) {
    uint8_t digest[32]{};
    BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<char*>(text.data())), ULONG(text.size()), digest, sizeof(digest));
    return "'sha256-" + base64(digest, sizeof(digest)) + "'";
}

std::string deflated(std::string const& data) {
    uLongf      size = compressBound(uLong(data.size()));
    std::string out(size, '\0');
    if (compress2(reinterpret_cast<Bytef*>(out.data()), &size, reinterpret_cast<Bytef const*>(data.data()), uLong(data.size()), 9) != Z_OK) return {};
    out.resize(size);
    return out;
}

// Little-endian numbers, as the page's typed arrays read them.
template <class T>
void put(std::string& out, T v) {
    out.append(reinterpret_cast<char const*>(&v), sizeof(v));
}

std::string htmlEscaped(std::string const& s) {
    std::string out;
    for (char const c : s) switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&#39;"; break;
        default: out += c;
        }
    return out;
}

// Text as Minecraft shows it, without its colour codes ("§l").
std::string withoutCodes(std::string const& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\xC2' && i + 1 < s.size() && s[i + 1] == '\xA7') {
            ++i;
            if (i + 1 < s.size() && !(s[i + 1] & 0x80)) ++i;
            continue;
        }
        out += s[i];
    }
    return out;
}

// The page's source, without carriage returns: a browser drops them before it hashes the script.
std::string viewerSource() {
    HRSRC const   res  = FindResourceW(nullptr, L"WEBVIEWER", MAKEINTRESOURCEW(10)); // RT_RCDATA, src/app.rc
    HGLOBAL const mem  = res ? LoadResource(nullptr, res) : nullptr;
    auto const*   text = mem ? static_cast<char const*>(LockResource(mem)) : nullptr;
    if (!text) return {};
    std::string s(text, SizeofResource(nullptr, res));
    std::erase(s, '\r');
    return s;
}

// The text between two marks, both left out.
std::string_view between(std::string_view s, std::string_view a, std::string_view b) {
    size_t const i = s.find(a);
    if (i == s.npos) return {};
    size_t const from = i + a.size(), to = s.find(b, from);
    return to == s.npos ? std::string_view{} : s.substr(from, to - from);
}

void replaceOnce(std::string& s, std::string_view mark, std::string const& with) {
    if (size_t const i = s.find(mark); i != s.npos) s.replace(i, mark.size(), with);
}

// ---- pictures ---------------------------------------------------------------------------------------

// Animated strips show their first frame, as the game does for baked blocks.
java::Image firstFrame(java::Image const& img) {
    if (img.width <= 0 || img.height <= img.width || img.height % img.width) return img;
    java::Image out;
    out.width = out.height = img.width;
    out.pixels.assign(img.pixels.begin(), img.pixels.begin() + long(size_t(img.width) * size_t(img.width)));
    return out;
}

// One colour (the average of what shows), keeping what is see-through.
void flatten(java::Image& img) {
    uint64_t sum[3]{}, weight = 0;
    for (uint32_t const p : img.pixels) {
        uint32_t const a = p >> 24;
        for (int c = 0; c < 3; ++c) sum[c] += uint64_t((p >> (c * 8)) & 0xFF) * a;
        weight += a;
    }
    if (!weight) return;
    uint32_t colour = 0;
    for (int c = 0; c < 3; ++c) colour |= uint32_t(sum[c] / weight) << (c * 8);
    for (uint32_t& p : img.pixels) p = (p & 0xFF000000u) | colour;
}

// Made smaller by a whole factor, so that neither side is above `most`.
java::Image shrunk(java::Image const& img, int most) {
    int const k = (std::max(img.width, img.height) + most - 1) / most;
    if (k <= 1) return img;
    java::Image out;
    out.width = std::max(1, img.width / k), out.height = std::max(1, img.height / k);
    out.pixels.assign(size_t(out.width) * size_t(out.height), 0);
    for (int y = 0; y < out.height; ++y)
        for (int x = 0; x < out.width; ++x) {
            uint32_t sum[3]{}, a = 0, n = 0;
            for (int j = y * k; j < std::min((y + 1) * k, img.height); ++j)
                for (int i = x * k; i < std::min((x + 1) * k, img.width); ++i, ++n) {
                    uint32_t const p = img.at(i, j);
                    for (int c = 0; c < 3; ++c) sum[c] += ((p >> (c * 8)) & 0xFF) * (p >> 24);
                    a += p >> 24;
                }
            uint32_t v = n ? (a / n) << 24 : 0;
            if (a)
                for (int c = 0; c < 3; ++c) v |= (sum[c] / a) << (c * 8);
            out.pixels[size_t(y) * size_t(out.width) + size_t(x)] = v;
        }
    return out;
}

// Every picture once, whatever it was called.
class Pictures {
public:
    int add(java::Image img) {
        for (uint32_t& p : img.pixels)
            if (!(p >> 24)) p = 0; // never seen: equal pictures stay equal, and it packs better
        uint64_t h = java::stampMix(1469598103934665603ull, &img.width, sizeof(img.width));
        h          = java::stampMix(h, img.pixels.data(), img.pixels.size() * 4);
        for (auto [it, end] = mByHash.equal_range(h); it != end; ++it)
            if (auto const& o = mList[size_t(it->second)]; o.width == img.width && o.pixels == img.pixels) return it->second;
        mByHash.emplace(h, int(mList.size()));
        mList.push_back(std::move(img));
        return int(mList.size()) - 1;
    }
    size_t size() const { return mList.size(); }
    // Each: u16 width, u16 height, u16 colours, then (colours > 0) the colours and one byte per
    // pixel, or (0) the pixels as they are. Pixel art has few colours, so this packs well.
    std::string bytes() const {
        std::string out;
        for (auto const& img : mList) {
            std::vector<uint32_t>                  colours;
            std::unordered_map<uint32_t, uint32_t> at;
            for (uint32_t const p : img.pixels) {
                if (at.try_emplace(p, uint32_t(colours.size())).second) colours.push_back(p);
                if (colours.size() > 256) break;
            }
            bool const few = colours.size() <= 256;
            put(out, uint16_t(img.width)), put(out, uint16_t(img.height)), put(out, uint16_t(few ? colours.size() : 0));
            if (few) {
                for (uint32_t const c : colours) put(out, c);
                for (uint32_t const p : img.pixels) out += char(at[p]);
            } else
                for (uint32_t const p : img.pixels) put(out, p);
        }
        return out;
    }

private:
    std::vector<java::Image>               mList;
    std::unordered_multimap<uint64_t, int> mByHash;
};

// ---- meshes ------------------------------------------------------------------------------------------

// A face's place, picture area and brightness, in whole steps: 1/8192 block (the bake moves faces by
// as little as 1/512) and 1/16384 of a picture.
using FaceShape = std::array<int16_t, 21>;         // 12 corners, 8 uv, 1 shade (0 down, 1 up, 2 north/south, 3 west/east)
using Mesh      = std::vector<std::array<int, 3>>; // face shape, picture, tint

// A face to put on the page.
struct Face {
    Quad quad;
    int  picture = -1;
    bool shade   = true;
};

template <class T>
int indexIn(std::map<T, int>& ids, T const& v) {
    return ids.try_emplace(v, int(ids.size())).first->second;
}

// Do these faces fill the block's six sides, and nothing else?
bool fullCube(std::vector<Quad> const& quads) {
    float area[6]{};
    for (auto const& q : quads) {
        if (q.dir < 0 || q.dir > 5) return false;
        size_t const axis = q.dir < 2 ? 1 : q.dir < 4 ? 2 : 0;
        float const  side = q.dir & 1 ? 1.f : 0.f;
        for (size_t k = 0; k < 4; ++k)
            if (std::abs(q.p[k * 3 + axis] - side) > 0.01f) return false;
        size_t const a = (axis + 1) % 3, b = (axis + 2) % 3;
        area[q.dir] += std::abs((q.p[3 + a] - q.p[a]) * (q.p[9 + b] - q.p[b]) - (q.p[3 + b] - q.p[b]) * (q.p[9 + a] - q.p[a]));
    }
    return std::all_of(std::begin(area), std::end(area), [](float v) { return v > 0.98f; });
}

// A rule with its conditions ready to compare.
struct ReadyRule {
    Json const*                                      rule = nullptr;
    std::vector<std::pair<std::string, std::string>> when;
    std::array<int, 3>                               pick{}; // from, to, total (total 0: not one of several)
};

// The game's pictures, each in its one average colour.
struct FlatAssets : java::Assets {
    java::Assets const& in;
    explicit FlatAssets(java::Assets const& a) : in(a) {}
    std::optional<std::string> read(std::string const& p) const override {
        auto d = in.read(p);
        if (d && p.ends_with(".png"))
            if (auto img = java::decodePng(*d)) {
                flatten(*img);
                return java::encodePng(*img);
            }
        return d;
    }
    std::vector<std::string> list(std::string const& p) const override { return in.list(p); }
};

class Builder {
public:
    Builder(WebSource const& s, WebOptions const& o) : mSource(s), mOptions(o) {
        mSrc = Sources{s.pack->assets.get(), s.jar.get(), s.game.get(), nullptr, &mShapes};
        mStore.setSources(mSrc);
        // The pack's own pictures, in any namespace (the bake names them without it).
        for (auto const& p : s.pack->assets->list("assets/"))
            if (size_t const at = p.find("/textures/"); at != p.npos && p.ends_with(".png") && p.find('/', 7) == at)
                mOwn.insert(p.substr(at + 10, p.size() - at - 14));
        for (auto const& r : s.baked->rules) {
            if (r.value("item", false)) continue;
            ReadyRule rr;
            rr.rule = &r;
            if (auto w = r.find("when"); w != r.end() && w->is_object())
                for (auto const& [k, v] : w->items()) rr.when.emplace_back(normalName(k), v.is_string() ? v.get<std::string>() : v.dump());
            if (auto p = r.find("pick"); p != r.end() && p->is_array() && p->size() == 3)
                for (size_t i = 0; i < 3; ++i) rr.pick[i] = (*p)[i].get<int>();
            mRules[r.value("block", std::string{})].push_back(std::move(rr));
        }
        for (auto const& [n, img] : s.baked->result.textures) mBakedNames[&img] = n;
        if (s.game)
            for (int i = 0; i < 3; ++i) mNames[i].load(s.game->root(), kLangs[i]);
    }

    // One block: its look in every state (left out when nothing of it can be drawn).
    void block(std::string const& name) {
        auto const&        states = statesOf(name);
        std::vector<State> all    = states.all;
        if (all.empty()) all.push_back({});
        std::vector<int> looks;
        for (auto const& s : all) looks.push_back(lookOf(name, s));
        if (std::all_of(looks.begin(), looks.end(), [](int l) { return l < 0; })) return;
        // Only the states that make a difference become controls (mostly not "waterlogged").
        auto props = states.props;
        for (size_t p = 0; p < props.size();) {
            std::map<std::string, int> rest;
            bool                       same = true;
            for (size_t i = 0; i < all.size() && same; ++i) {
                State s = all[i];
                s.erase(props[p].first);
                same = rest.try_emplace(stateKey(s), looks[i]).first->second == looks[i];
            }
            if (!same) {
                ++p;
                continue;
            }
            for (auto& s : all) s.erase(props[p].first);
            props.erase(props.begin() + long(p));
        }
        // A table over what is left, the last property fastest; -1: left to the game, -2: no such state.
        size_t total = 1;
        for (auto const& [k, v] : props) total *= v.size();
        auto indexOf = [&](State const& s) {
            size_t at = 0;
            for (auto const& [k, vals] : props) {
                auto const   it = s.find(k);
                size_t const i  = it == s.end() ? 0 : size_t(std::find(vals.begin(), vals.end(), it->second) - vals.begin());
                at              = at * vals.size() + std::min(i, vals.size() - 1);
            }
            return at;
        };
        std::vector<int> table(total, -2);
        for (size_t i = 0; i < all.size(); ++i) table[indexOf(all[i])] = looks[i];
        size_t start = indexOf(states.defaults);
        if (table[start] < 0) // the usual state is left to the game: begin with one the pack changes
            start = size_t(std::find_if(table.begin(), table.end(), [](int l) { return l >= 0; }) - table.begin());
        Json jp = Json::array();
        for (auto const& [k, vals] : props) jp.push_back(Json::array({k, vals}));
        mBlocks.push_back({{"id", name}, {"n", namesOf([&](BlockNames const& n) { return n.name(name); })}, {"p", jp}, {"s", table}, {"d", start}});
    }

    // Item icons as the game draws them: from the pack's item definitions, and from Java's own where
    // the pack changes what they draw (those can only be read from a Java client).
    void items(std::function<bool(float)> const& tick) {
        std::optional<FlatAssets> flat; // "plain colours": the game's pictures reach the icons that way
        java::BakeOptions         options;
        options.pack    = mSource.pack->assets.get();
        options.vanilla = mSource.jar.get();
        if (mSource.jar && mOptions.flatVanilla) options.vanilla = &flat.emplace(*mSource.jar);
        if (mSource.game)
            options.fallbackTexture = [this](std::string const& n) {
                auto img = mSource.game->texture(n);
                if (img && mOptions.flatVanilla) flatten(*img);
                return img;
            };
        java::ItemIcons             icons(options);
        std::string const           dir = "assets/minecraft/items/";
        std::map<std::string, bool> files; // path -> Java's own
        if (mSource.jar)
            for (auto const& p : mSource.jar->list(dir)) files[p] = true;
        for (auto const& p : mSource.pack->assets->list(dir)) files[p] = false;
        size_t done = 0;
        for (auto const& [path, javas] : files) {
            if (!tick(float(done++) / float(files.size()))) return;
            if (!path.ends_with(".json") || path.find('/', dir.size()) != path.npos) continue;
            auto const  text = javas ? mSource.jar->read(path) : mSource.pack->assets->read(path);
            std::string error;
            auto const  def = text ? itemdef::parse(path, *text, error) : std::nullopt;
            if (!def) continue;
            cit::Facts facts;
            facts.id = def->item;
            itemdef::Context ctx;
            ctx.facts      = &facts;
            auto const set = itemdef::pick(*def, ctx);
            if (!set || set->empty()) continue;
            bool                     ok = true, touched = false;
            std::vector<java::Image> layers;
            std::set<std::string>    pictures;
            for (auto const& spec : *set) {
                auto const sp   = itemdef::splitSpec(spec);
                auto const info = icons.info(sp.model);
                // Items that show a block's model are in the block list already.
                std::optional<java::Image> icon;
                if (info.found && (info.flat || normalName(sp.model).starts_with("item/"))) icon = icons.icon(sp.model, sp.tints, false);
                if (!icon || icon->empty()) {
                    ok = false;
                    break;
                }
                touched |= info.touched || info.ownModel;
                layers.push_back(std::move(*icon));
                Model const m = loadModel(mSrc, sp.model);
                for (auto const& [k, v] : m.textures)
                    if (std::string const t = m.resolve(v); !t.empty() && k != "particle") pictures.insert(t);
            }
            if (!ok || !touched) continue;
            java::Image icon = std::move(layers.front());
            for (size_t i = 1; i < layers.size(); ++i) icon = over(icon, layers[i]);
            if (!icon.anyOpaque()) continue;
            for (auto const& p : pictures)
                if (vanilla(p)) mVanilla.insert(p);
            std::string const& id   = def->item;
            auto const         name = [&](BlockNames const& n) {
                std::string const t = n.text("item." + id + ".name");
                return t.empty() ? n.name(id) : t;
            };
            mItems.push_back({{"id", id}, {"n", namesOf(name)}, {"i", mPictures.add(std::move(icon))}});
        }
    }

    // Everything as the page reads it: a u32 length and the JSON, then the pictures, the face shapes
    // and the meshes, each list by columns (they pack better that way).
    std::string payload() {
        std::string                   columns;
        std::vector<FaceShape const*> shapes(mShapeIds.size());
        for (auto const& [s, i] : mShapeIds) shapes[size_t(i)] = &s;
        for (size_t c = 0; c < 21; ++c)
            for (auto const* s : shapes) put(columns, (*s)[c]);
        std::vector<Mesh const*> meshes(mMeshIds.size());
        for (auto const& [m, i] : mMeshIds) meshes[size_t(i)] = &m;
        size_t faces = 0;
        for (auto const* m : meshes) put(columns, uint32_t(m->size())), faces += m->size();
        int last = 0;
        for (auto const* m : meshes)
            for (auto const& f : *m) put(columns, int32_t(f[0] - last)), last = f[0]; // mostly the next one
        for (size_t c : {1, 2})
            for (auto const* m : meshes)
                for (auto const& f : *m) put(columns, uint32_t(f[c]));
        std::vector<uint32_t> tints(mTintIds.size());
        for (auto const& [t, i] : mTintIds) tints[size_t(i)] = t;
        std::vector<std::vector<int>> looks(mLookIds.size());
        for (auto const& [l, i] : mLookIds) looks[size_t(i)] = l;
        int icon = -1;
        if (auto d = mSource.pack->assets->read("pack_icon.png"))
            if (auto img = java::decodePng(*d); img && !img->empty()) icon = mPictures.add(shrunk(*img, 128));
        Json const head = {{"v", 1},
                           {"studio", TESSERA_STUDIO_VERSION},
                           {"title", packText("name", mSource.pack->title)},
                           {"desc", packText("description", {})},
                           {"icon", icon},
                           {"blocks", mBlocks},
                           {"items", mItems},
                           {"looks", looks},
                           {"tints", tints},
                           {"vanilla", mVanilla.size()},
                           {"flat", mOptions.flatVanilla},
                           {"pictures", mPictures.size()},
                           {"shapes", shapes.size()},
                           {"meshes", meshes.size()},
                           {"faces", faces}};
        std::string const json = head.dump(-1, ' ', false, Json::error_handler_t::replace);
        std::string       out;
        put(out, uint32_t(json.size()));
        return out + json + mPictures.bytes() + columns;
    }

    std::string title() const { return packText("name", mSource.pack->title)[2].get<std::string>(); }

    void fill(WebPage& page) const {
        page.blocks = mBlocks.size(), page.items = mItems.size(), page.looks = mMeshIds.size(), page.pictures = mPictures.size();
        page.vanilla.assign(mVanilla.begin(), mVanilla.end());
    }

private:
    static constexpr Lang kLangs[3] = {Lang::Hant, Lang::Hans, Lang::En};

    template <class F>
    Json namesOf(F const& name) const {
        std::string const a = name(mNames[0]), b = name(mNames[1]), c = name(mNames[2]);
        if (a == c && b == c) return Json::array({c});
        return Json::array({a, b, c});
    }

    // The manifest's name or description in the three languages ("pack.name" is looked up in texts/).
    Json packText(char const* key, std::string const& fallback) const {
        std::string v = fallback;
        if (auto m = mSource.pack->assets->read("manifest.json"))
            if (auto j = Json::parse(*m, nullptr, false, true); j.is_object() && j.contains("header") && j["header"].is_object())
                if (auto h = j["header"].find(key); h != j["header"].end() && h->is_string()) v = h->get<std::string>();
        Json out = Json::array();
        for (std::string const code : {"zh_TW", "zh_CN", "en_US"}) {
            std::string text = v.starts_with("pack.") ? fallback : v;
            if (v.starts_with("pack."))
                for (std::string const& file : {"texts/" + code + ".lang", std::string("texts/en_US.lang")}) {
                    auto const t = mSource.pack->assets->read(file);
                    if (!t) continue;
                    size_t const at = ("\n" + *t).find("\n" + v + "=");
                    if (at == std::string::npos) continue;
                    size_t const from = at + v.size() + 1, to = t->find_first_of("\r\n", from);
                    text              = t->substr(from, to == t->npos ? t->npos : to - from);
                    break;
                }
            out.push_back(withoutCodes(text));
        }
        return out;
    }

    // Is this Java texture the game's own (the pack has no such file)?
    bool vanilla(std::string const& texture) const {
        if (texture.starts_with("bedrock:")) return !mSource.pack->assets->read(texture.substr(8) + ".png");
        size_t const      colon = texture.find(':');
        std::string const name  = colon == texture.npos ? texture : texture.substr(colon + 1);
        return !name.starts_with("optifine/") && !mOwn.contains(name) && !mSource.baked->fromBedrock.contains(name);
    }

    static java::Image over(java::Image const& under, java::Image const& top) {
        int const   size = std::max(under.width, top.width);
        java::Image out;
        out.width = out.height = size;
        out.pixels.resize(size_t(size) * size_t(size));
        auto at = [&](java::Image const& i, int x, int y) {
            int const sx = x * i.width / size, sy = y * i.width / size;
            return sy < i.height ? i.at(sx, sy) : 0u;
        };
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                uint32_t const d = at(under, x, y), s = at(top, x, y), a = s >> 24;
                uint32_t       v = d;
                if (a == 255 || (a && !(d >> 24))) v = s;
                else if (a) {
                    v = std::max(a, d >> 24) << 24;
                    for (int c = 0; c < 24; c += 8) v |= ((((s >> c) & 0xFF) * a + ((d >> c) & 0xFF) * (255 - a)) / 255) << c;
                }
                out.pixels[size_t(y) * size_t(size) + size_t(x)] = v;
            }
        return out;
    }

    // The Java property a state Tessera works out itself stands for (Tessera's JavaPack.cpp, kBridge
    // and the panes and doors after it): "tessera:pane_east" is a pane's "east".
    static std::string javaPropOf(std::string const& state) {
        std::string const name = state.substr(8);
        if (name == "signal") return "power";
        for (std::string_view const of : {"pane_", "redstone_", "tripwire_", "door_"})
            if (name.starts_with(of)) return name.substr(of.size());
        return name;
    }

    // The rule the game uses for a Java state (as Studio's game view picks it), and the others it
    // chooses from by place when there are several.
    std::vector<ReadyRule const*> rulesFor(std::string const& block, State const& state) const {
        auto const [bedName, bedState] = bedrockStateOf(block, state);
        std::vector<ReadyRule const*> best;
        size_t                        bestN = 0;
        auto const                    it    = mRules.find(bedName);
        if (it == mRules.end()) return best;
        for (auto const& r : it->second) {
            bool   ok = true;
            size_t n  = 0;
            for (auto const& [k, v] : r.when) {
                std::string const* have = nullptr;
                if (auto b = bedState.find(k); b != bedState.end()) have = &b->second;
                else if (k.starts_with("tessera:"))
                    if (auto j = state.find(javaPropOf(k)); j != state.end()) have = &j->second;
                if (!have) continue;
                ok &= *have == v;
                ++n;
            }
            if (!ok) continue;
            if (best.empty() || n > bestN) best.assign(1, &r), bestN = n;
            else if (n == bestN && r.pick[2] && best.front()->pick[2] == r.pick[2] && best.front()->when == r.when) best.push_back(&r);
        }
        return best;
    }

    // The meshes a state can have (one, or the alternatives the game picks from by place): -1 for none.
    int lookOf(std::string const& block, State const& state) {
        std::vector<int> look;
        for (auto const* r : rulesFor(block, state)) {
            int const m = meshOf(block, state, *r->rule);
            if (m >= 0 && std::find(look.begin(), look.end(), m) == look.end()) look.push_back(m);
        }
        return look.empty() ? -1 : indexIn(mLookIds, look);
    }

    int meshOf(std::string const& block, State const& state, Json const& rule) {
        std::vector<Face> faces;
        uint32_t const    tint = tintFor(block, state);
        if (auto g = rule.find("geometry"); g != rule.end() && g->is_array() && !g->empty()) {
            auto const key = std::pair{&rule, tint};
            if (auto it = mGeometryMesh.find(key); it != mGeometryMesh.end()) return it->second;
            auto const quads = ruleQuads(rule, mSource.baked->result.textures);
            size_t     at    = 0;
            for (auto const& jq : *g) {
                if (!jq.contains("p") || !jq.contains("uv") || jq["p"].size() != 12 || jq["uv"].size() != 8) continue; // as ruleQuads skips them
                if (at >= quads.size()) break;
                Face f{quads[at++], bakedPicture(jq.value("t", std::string{}), 0), jq.value("s", true)};
                if (!jq.contains("tc")) f.quad.tint = jq.value("ti", -1) >= 0 ? tint : 0xFFFFFF; // the biome's colour
                faces.push_back(f);
            }
            return mGeometryMesh[key] = add(faces);
        }
        // No shape in the rule: the block keeps the game's, with new pictures. A full cube is drawn from
        // the baked ones; stairs, fences and such as their models say (the pack's, Java's or Studio's own).
        std::string  key;
        Drawn const& own  = drawnOf(block, state, key);
        auto const   memo = std::pair{&rule, key + std::to_string(tint)};
        if (auto it = mReplaceMesh.find(memo); it != mReplaceMesh.end()) return it->second;
        if (!own.quads.empty() && !fullCube(own.quads)) {
            for (size_t i = 0; i < own.quads.size(); ++i) faces.push_back({own.quads[i], storePicture(own.textures[i])});
            return mReplaceMesh[memo] = add(faces);
        }
        std::array<uint32_t, 6> sideTint; // the sides the model tints
        sideTint.fill(0xFFFFFF);
        for (auto const& q : own.quads)
            if (q.dir >= 0 && q.tint != 0xFFFFFF) sideTint[size_t(q.dir)] = q.tint;
        for (auto const& q : ruleQuads(rule, mSource.baked->result.textures)) {
            auto const        n    = mBakedNames.find(q.tex);
            std::string const name = n == mBakedNames.end() ? std::string{} : n->second;
            // Grass block sides: their alpha says where the grass colour goes, not what is see-through.
            bool const mask = name.ends_with("_grass");
            Face       f{q, bakedPicture(name, mask ? tint : 0)};
            if (!mask && q.dir >= 0) f.quad.tint = sideTint[size_t(q.dir)];
            faces.push_back(f);
        }
        return mReplaceMesh[memo] = add(faces);
    }

    // The block as its models draw it. `key`: the same for two states drawn alike.
    Drawn const& drawnOf(std::string const& block, State const& state, std::string& key) {
        auto [it, fresh] = mBlockstates.try_emplace(block);
        if (fresh)
            if (auto t = mSrc.readBlockstate(block)) it->second = Blockstate::parse(*t);
        std::vector<Placement> placed;
        bool                   known = true;
        if (it->second) placed = it->second->placementsFor(state);
        else if (auto shape = shapeOf(block, state)) {
            for (auto const& [k, v] : shape->models) mShapes[normalName(k)] = v;
            placed = shape->placements;
        } else known = false;
        key = block + "|";
        for (auto const& p : placed) key += p.toJson().dump();
        auto [memo, first] = mDrawn.try_emplace(key);
        if (first) {
            memo->second = known ? drawPlacements(mSrc, mStore, placed, block, state) : drawBedrockCube(mSource.game.get(), mStore, block);
            // Chests, signs... : Java's model has no parts, so Studio's shape shows them (as in the editor).
            if (it->second && !placed.empty() && memo->second.quads.empty())
                if (int from = 0; mSrc.readBlockstate(block, &from) && from != 1)
                    if (auto shape = shapeOf(block, state)) {
                        for (auto const& [k, v] : shape->models) mShapes[normalName(k)] = v;
                        memo->second = drawPlacements(mSrc, mStore, shape->placements, block, state);
                    }
        }
        return memo->second;
    }

    // Studio's shape for a block with no model to read (as in the editor).
    std::optional<VanillaShape> shapeOf(std::string const& b, State const& state) {
        std::string own;
        if (mSource.game)
            if (auto faces = mSource.game->cubeFaces(bedrockNameOf(b), b)) own = (*faces)[2].starts_with("bedrock:") ? (*faces)[2] : "minecraft:" + (*faces)[2];
        return vanillaShape(b, state, [&](std::string const& n) { return !mStore.get(n).image.empty(); }, own,
                            [&](std::string const& id) -> Json const* { return mSource.game ? mSource.game->geometry(id) : nullptr; });
    }

    // A baked picture's number on the page (-1: missing). mask: a grass side, coloured this way where
    // it is grass (0: a plain picture).
    int bakedPicture(std::string name, uint32_t mask) {
        if (auto h = name.find('#'); h != name.npos) name.resize(h);
        auto const key = std::pair{name, mask};
        if (auto it = mBakedPictures.find(key); it != mBakedPictures.end()) return it->second;
        auto const& res = mSource.baked->result;
        auto const  it  = res.textures.find(name);
        if (it == res.textures.end() || it->second.empty()) return mBakedPictures[key] = -1;
        java::Image img = firstFrame(it->second);
        bool        own = true;
        if (auto s = res.textureSources.find(name); s != res.textureSources.end())
            for (auto const& t : s->second)
                if (vanilla(t)) mVanilla.insert(t), own = false;
        if (mask)
            for (uint32_t& p : img.pixels) {
                if (p >> 24)
                    for (int c = 0; c < 3; ++c) {
                        uint32_t const t = (mask >> (16 - c * 8)) & 0xFF, v = (p >> (c * 8)) & 0xFF;
                        p                = (p & ~(0xFFu << (c * 8))) | (v * t / 255) << (c * 8);
                    }
                p |= 0xFF000000u;
            }
        if (!own && mOptions.flatVanilla) flatten(img);
        return mBakedPictures[key] = mPictures.add(std::move(img));
    }

    // The same for a texture a model names.
    int storePicture(std::string const& name) {
        if (auto it = mStorePictures.find(name); it != mStorePictures.end()) return it->second;
        java::Image img = firstFrame(mStore.get(name).image);
        if (img.empty()) return mStorePictures[name] = -1;
        if (vanilla(name)) {
            mVanilla.insert(name);
            if (mOptions.flatVanilla) flatten(img);
        }
        return mStorePictures[name] = mPictures.add(std::move(img));
    }

    int add(std::vector<Face> const& faces) {
        if (faces.empty()) return -1;
        static constexpr int16_t kShade[6] = {0, 1, 2, 2, 3, 3};
        auto const step = [](float v, float scale) { return int16_t(std::clamp(std::lround(v * scale), -32767l, 32767l)); };
        Mesh       mesh;
        for (auto const& f : faces) {
            FaceShape s{};
            for (size_t i = 0; i < 12; ++i) s[i] = step(f.quad.p[i], 8192);
            for (size_t i = 0; i < 8; ++i) s[12 + i] = step(f.quad.uv[i], 16384);
            // A face the model leaves unshaded is full bright in the game, as the ones on top are.
            s[20] = !f.shade || f.quad.dir < 0 || f.quad.dir > 5 ? int16_t(1) : kShade[f.quad.dir];
            mesh.push_back({indexIn(mShapeIds, s), f.picture + 1, indexIn(mTintIds, f.quad.tint & 0xFFFFFF)}); // picture 0: missing
        }
        return indexIn(mMeshIds, mesh);
    }

    WebSource const&  mSource;
    WebOptions const& mOptions;

    Sources                                            mSrc;
    TextureStore                                       mStore;
    std::map<std::string, std::string>                 mShapes; // Studio's own models ("studio:...")
    std::set<std::string>                              mOwn;    // the pack's textures
    std::set<std::string>                              mVanilla; // the game's textures on the page
    std::map<std::string, std::vector<ReadyRule>>      mRules;  // by Bedrock block
    BlockNames                                         mNames[3];
    std::map<std::string, std::optional<Blockstate>>   mBlockstates;
    std::map<std::string, Drawn>                       mDrawn;
    std::map<java::Image const*, std::string>          mBakedNames;
    std::map<std::pair<std::string, uint32_t>, int>    mBakedPictures;
    std::map<std::string, int>                         mStorePictures;
    std::map<std::pair<Json const*, uint32_t>, int>    mGeometryMesh;
    std::map<std::pair<Json const*, std::string>, int> mReplaceMesh;

    // The page's lists, each thing once.
    Pictures                        mPictures;
    std::map<FaceShape, int>        mShapeIds;
    std::map<uint32_t, int>         mTintIds;
    std::map<Mesh, int>             mMeshIds;
    std::map<std::vector<int>, int> mLookIds;
    Json                            mBlocks = Json::array(), mItems = Json::array();
};

} // namespace

std::vector<std::string> webBlocks(Baked const& baked) {
    std::vector<std::string> out;
    for (auto const& [b, n] : baked.result.rulesPerBlock)
        if (n > 0) out.push_back(b);
    return out;
}

std::optional<WebPage> buildWebPage(WebSource const& source, WebOptions const& options, std::atomic<float>* progress, std::atomic<bool> const* cancel) {
    auto tick = [&](float v) {
        if (progress) *progress = v;
        return !(cancel && *cancel);
    };
    if (!source.pack || !source.baked || !tick(0)) return std::nullopt;
    Builder b(source, options);
    auto    blocks = webBlocks(*source.baked);
    if (!options.blocks.empty()) std::erase_if(blocks, [&](std::string const& n) { return !options.blocks.contains(n); });
    for (size_t i = 0; i < blocks.size(); ++i) {
        if (!tick(0.75f * float(i) / float(blocks.size()))) return std::nullopt;
        b.block(blocks[i]);
    }
    if (options.items) b.items([&](float v) { return tick(0.75f + 0.1f * v); });
    if (!tick(0.85f)) return std::nullopt;

    std::string const packed = deflated(b.payload());
    if (!tick(0.95f)) return std::nullopt;
    WebPage page;
    page.html = viewerSource();
    if (page.html.empty() || packed.empty()) return std::nullopt;
    // Only this script and this style may run, and nothing may be fetched. The data is base64, so no
    // text of the pack can end the element it is in; the title, the one text outside it, is escaped
    // (and goes in last, so nothing it says is taken for a mark).
    std::string const csp = "default-src 'none'; script-src " + cspHash(between(page.html, "<script>", "</script>")) + "; style-src "
                          + cspHash(between(page.html, "<style>", "</style>")) + "; img-src data:; base-uri 'none'; form-action 'none'";
    replaceOnce(page.html, "@DATA@", base64(packed.data(), packed.size()));
    replaceOnce(page.html, "@CSP@", csp);
    replaceOnce(page.html, "@TITLE@", htmlEscaped(b.title()));
    b.fill(page);
    tick(1);
    return page;
}

} // namespace tessera::studio
