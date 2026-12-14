#include "CtmKit.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <map>
#include <set>
#include <sstream>

namespace tessera::studio::ctmkit {

std::vector<RuleFile> loadRules(java::Assets const& pack) {
    std::vector<RuleFile> out;
    for (auto const& path : pack.list(kDir)) {
        if (!path.ends_with(".properties")) continue;
        RuleFile f;
        f.path = path;
        if (auto t = pack.read(path)) f.text = *t;
        f.rule = ctm::parse(path, f.text, f.error);
        out.push_back(std::move(f));
    }
    std::sort(out.begin(), out.end(), [](auto const& a, auto const& b) { return a.path < b.path; });
    return out;
}

std::string tileName(std::string const& packPath) {
    std::string p = packPath;
    if (p.ends_with(".png")) p.resize(p.size() - 4);
    if (p.starts_with("assets/minecraft/optifine/")) return p.substr(std::string("assets/minecraft/").size());
    if (p.starts_with("assets/minecraft/textures/")) return p.substr(std::string("assets/minecraft/textures/").size());
    if (p.starts_with("assets/")) { // another namespace: "ns:path"
        std::string const rest = p.substr(7);
        auto const        slash = rest.find('/');
        if (slash != std::string::npos && rest.compare(slash + 1, 9, "textures/") == 0)
            return rest.substr(0, slash) + ":" + rest.substr(slash + 10);
    }
    return p;
}

std::string tilePath(std::string const& name) {
    if (name.starts_with("optifine/")) return "assets/minecraft/" + name + ".png";
    if (auto c = name.find(':'); c != std::string::npos) return "assets/" + name.substr(0, c) + "/textures/" + name.substr(c + 1) + ".png";
    return "assets/minecraft/textures/" + name + ".png";
}

int tileCount(ctm::Method m) {
    switch (m) {
    case ctm::Method::Ctm:
    case ctm::Method::OverlayCtm: return 47;
    case ctm::Method::Compact: return 5;
    case ctm::Method::Horizontal:
    case ctm::Method::Vertical: return 4;
    case ctm::Method::HorizontalVertical:
    case ctm::Method::VerticalHorizontal: return 7;
    case ctm::Method::Top:
    case ctm::Method::Fixed:
    case ctm::Method::OverlayFixed: return 1;
    case ctm::Method::Overlay: return 17;
    default: return 0;
    }
}

bool isOverlay(ctm::Method m) {
    return m == ctm::Method::Overlay || m == ctm::Method::OverlayCtm || m == ctm::Method::OverlayRandom || m == ctm::Method::OverlayRepeat
        || m == ctm::Method::OverlayFixed;
}

int tileMask(ctm::Method m, int tile) {
    using namespace ctm;
    switch (m) {
    case Method::Compact: {
        static constexpr int masks[5] = {0, 0xFF, Up | Down, Left | Right, Left | Right | Up | Down};
        return tile >= 0 && tile < 5 ? masks[tile] : -1;
    }
    case Method::Top: return tile == 0 ? Up : -1;
    case Method::Overlay: { // the fewest neighbours that draw just this tile
        int best = -1;
        for (int mask = 0; mask < 256; ++mask) {
            auto const ts = overlayTiles(uint8_t(mask));
            if (ts.size() == 1 && ts[0] == tile && (best < 0 || std::popcount(unsigned(mask)) < std::popcount(unsigned(best)))) best = mask;
        }
        return best;
    }
    case Method::Ctm:
    case Method::Horizontal:
    case Method::Vertical:
    case Method::HorizontalVertical:
    case Method::VerticalHorizontal: break;
    default: return -1;
    }
    // The fewest connections that give this tile (Tessera's own choice of tile, read backwards).
    int best = -1;
    for (int mask = 0; mask < 256; ++mask) {
        uint8_t const nb = uint8_t(mask);
        int const     t  = m == Method::Ctm                  ? ctmTile(nb)
                         : m == Method::Horizontal           ? horizontalTile(nb)
                         : m == Method::Vertical             ? verticalTile(nb)
                         : m == Method::HorizontalVertical   ? horizontalVerticalTile(nb)
                                                             : verticalHorizontalTile(nb);
        if (t != tile) continue;
        if (best < 0 || std::popcount(unsigned(mask)) < std::popcount(unsigned(best))) best = mask;
    }
    return best;
}

namespace {

// The texture with its border taken away where the mask connects.
java::Image carve(java::Image const& base, int b, int mask) {
    int const   w = base.width, h = std::min(base.height, base.width); // the first frame of a strip
    java::Image out;
    out.width  = w;
    out.height = h;
    out.pixels.resize(size_t(w) * size_t(h));
    b = std::clamp(b, 0, std::max(0, std::min(w, h) / 2 - 1));
    // Without any border: the pixels just inside it stand in for it.
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            int const sx = x < b ? x + b : x >= w - b ? x - b : x;
            int const sy = y < b ? y + b : y >= h - b ? y - b : y;
            out.pixels[size_t(y) * size_t(w) + size_t(x)] = base.at(sx, sy);
        }
    auto keep = [&](int x0, int y0, int x1, int y1) {
        for (int y = std::max(y0, 0); y < std::min(y1, h); ++y)
            for (int x = std::max(x0, 0); x < std::min(x1, w); ++x) out.pixels[size_t(y) * size_t(w) + size_t(x)] = base.at(x, y);
    };
    if (!(mask & ctm::Left)) keep(0, 0, b, h);
    if (!(mask & ctm::Right)) keep(w - b, 0, w, h);
    if (!(mask & ctm::Up)) keep(0, 0, w, b);
    if (!(mask & ctm::Down)) keep(0, h - b, w, h);
    // Inner corners: both sides connect but the block across the corner does not.
    if ((mask & ctm::Left) && (mask & ctm::Up) && !(mask & ctm::UpLeft)) keep(0, 0, b, b);
    if ((mask & ctm::Right) && (mask & ctm::Up) && !(mask & ctm::UpRight)) keep(w - b, 0, w, b);
    if ((mask & ctm::Left) && (mask & ctm::Down) && !(mask & ctm::DownLeft)) keep(0, h - b, b, h);
    if ((mask & ctm::Right) && (mask & ctm::Down) && !(mask & ctm::DownRight)) keep(w - b, h - b, w, h);
    return out;
}

// See-through but for the base's border on the sides (and corners) the mask has: an overlay's edge.
java::Image edges(java::Image const& base, int b, int mask) {
    int const   w = base.width, h = std::min(base.height, base.width);
    java::Image out;
    out.width  = w;
    out.height = h;
    out.pixels.assign(size_t(w) * size_t(h), 0u);
    b = std::clamp(b, 1, std::max(1, std::min(w, h) / 2));
    auto keep = [&](int x0, int y0, int x1, int y1) {
        for (int y = std::max(y0, 0); y < std::min(y1, h); ++y)
            for (int x = std::max(x0, 0); x < std::min(x1, w); ++x) out.pixels[size_t(y) * size_t(w) + size_t(x)] = base.at(x, y);
    };
    if (mask & ctm::Left) keep(0, 0, b, h);
    if (mask & ctm::Right) keep(w - b, 0, w, h);
    if (mask & ctm::Up) keep(0, 0, w, b);
    if (mask & ctm::Down) keep(0, h - b, w, h);
    if (mask & ctm::UpLeft) keep(0, 0, b, b);
    if (mask & ctm::UpRight) keep(w - b, 0, w, b);
    if (mask & ctm::DownLeft) keep(0, h - b, b, h);
    if (mask & ctm::DownRight) keep(w - b, h - b, w, h);
    return out;
}

java::Image firstFrame(java::Image const& base) {
    if (base.height <= base.width) return base;
    java::Image out;
    out.width  = base.width;
    out.height = base.width;
    out.pixels.assign(base.pixels.begin(), base.pixels.begin() + std::ptrdiff_t(size_t(base.width) * size_t(base.width)));
    return out;
}

} // namespace

std::vector<java::Image> makeTiles(ctm::Method m, java::Image const& base, int border, int count) {
    std::vector<java::Image> out;
    if (base.empty()) return out;
    int const n = tileCount(m) ? tileCount(m) : std::max(count, 1);
    for (int i = 0; i < n; ++i) {
        if (m == ctm::Method::Overlay) {
            out.push_back(edges(base, border, tileMask(m, i)));
        } else if (isOverlay(m)) {
            java::Image blank = firstFrame(base);
            std::fill(blank.pixels.begin(), blank.pixels.end(), 0u);
            out.push_back(std::move(blank));
        } else if (int const mask = tileMask(m, i); mask >= 0) {
            out.push_back(carve(base, border, mask));
        } else {
            out.push_back(firstFrame(base));
        }
    }
    return out;
}

// ---- the sample build ----

namespace {

struct Axes {
    int right[3], up[3], normal[3];
};
// As Tessera's game layer (src/game/Ctm.cpp axesOf): the face's image axes in the world.
Axes axesOf(int d) {
    switch (ctm::Dir(d)) {
    case ctm::Dir::Up: return {{1, 0, 0}, {0, 0, -1}, {0, 1, 0}};
    case ctm::Dir::Down: return {{1, 0, 0}, {0, 0, 1}, {0, -1, 0}};
    case ctm::Dir::North: return {{-1, 0, 0}, {0, 1, 0}, {0, 0, -1}};
    case ctm::Dir::South: return {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    case ctm::Dir::West: return {{0, 0, 1}, {0, 1, 0}, {-1, 0, 0}};
    default: return {{0, 0, -1}, {0, 1, 0}, {1, 0, 0}};
    }
}

// '#': the rule's block, 'o': another block (what an overlay draws against), '.': air.
struct Layout {
    std::vector<std::string> rows; // top row first
    bool                     floor = false; // rows run along z on the ground instead of up a wall
    int                      depth = 1;     // layers (the cube)
};

Layout layoutOf(Shape s, bool overlay) {
    switch (s) {
    case Shape::Floor:
        return overlay ? Layout{{"#####", "##o##", "#ooo#", "##o##", "#####"}, true}
                       : Layout{{"####.", "#.##.", "#####", "..###"}, true};
    case Shape::Pillar: return {{"#", "#", "#", "#"}};
    case Shape::Cube: return {{"###", "###", "###"}, false, 3};
    case Shape::Row: return overlay ? Layout{{"o##o#"}} : Layout{{"####"}};
    default: return overlay ? Layout{{"#####", "##o##", "#ooo#", "#####"}} : Layout{{"####.", "#.##.", "#####", "..###"}};
    }
}

} // namespace

Sample buildSample(ctm::Rule const& rule, std::vector<java::Image const*> const& tiles, java::Image const* base,
                   java::Image const* other, Shape shape) {
    bool const   overlay = isOverlay(rule.method);
    Layout const lay     = layoutOf(shape, overlay);
    std::map<std::array<int, 3>, char> cells;
    int const H = int(lay.rows.size());
    for (int k = 0; k < lay.depth; ++k)
        for (int r = 0; r < H; ++r)
            for (int c = 0; c < int(lay.rows[size_t(r)].size()); ++c) {
                char const ch = lay.rows[size_t(r)][size_t(c)];
                if (ch == '.') continue;
                // The cube: its front corner taken out, so inner corners show.
                if (lay.depth > 1 && k == lay.depth - 1 && r == 0 && c == int(lay.rows[0].size()) - 1) continue;
                std::array<int, 3> const p = lay.floor ? std::array<int, 3>{c, 0, r} : std::array<int, 3>{c, H - 1 - r, -k};
                cells[p]                   = ch;
            }
    auto kindAt = [&](int x, int y, int z) -> char {
        auto it = cells.find({x, y, z});
        return it == cells.end() ? '.' : it->second;
    };
    // True size, whole blocks on the view's block grid: the middle block at the view's block, the bottom on the ground.
    int lo[3] = {1 << 20, 1 << 20, 1 << 20}, hi[3] = {-(1 << 20), -(1 << 20), -(1 << 20)};
    for (auto const& [p, ch] : cells)
        for (int i = 0; i < 3; ++i) lo[i] = std::min(lo[i], p[size_t(i)]), hi[i] = std::max(hi[i], p[size_t(i)] + 1);
    float const shift[3] = {-std::floor(float(lo[0] + hi[0] - 1) / 2), -float(lo[1]), -std::floor(float(lo[2] + hi[2] - 1) / 2)};

    Sample out;
    if (!cells.empty())
        for (int i = 0; i < 3; ++i) out.min[size_t(i)] = float(lo[i]) + shift[i], out.max[size_t(i)] = float(hi[i]) + shift[i];
    uint8_t curMask = 0, curKind = 0; // what the face being drawn looks at (see Sample::mask)
    auto addQuad = [&](std::array<int, 3> const& p, int d, java::Image const* tex, ctm::Range r, int tile, float lift) {
        Axes const a = axesOf(d);
        float      c[3];
        for (int i = 0; i < 3; ++i) c[i] = float(p[size_t(i)]) + 0.5f + (0.5f + lift) * float(a.normal[i]);
        auto at = [&](float u, float v, float* o) {
            for (int i = 0; i < 3; ++i) o[i] = c[i] + float(a.right[i]) * (u - 0.5f) + float(a.up[i]) * (0.5f - v) + shift[i];
        };
        Quad q;
        q.tex                     = tex;
        q.dir                     = d;
        float const corners[4][2] = {{r.u0, r.v0}, {r.u1, r.v0}, {r.u1, r.v1}, {r.u0, r.v1}};
        for (size_t k = 0; k < 4; ++k) {
            at(corners[k][0], corners[k][1], &q.p[k * 3]);
            q.uv[k * 2]     = corners[k][0];
            q.uv[k * 2 + 1] = corners[k][1];
        }
        out.quads.push_back(q);
        out.tile.push_back(tile);
        out.cell.push_back(p);
        out.face.push_back(d);
        out.mask.push_back(curMask);
        out.maskKind.push_back(curKind);
    };
    auto tileAt = [&](int t) -> java::Image const* { return t >= 0 && size_t(t) < tiles.size() ? tiles[size_t(t)] : nullptr; };
    static constexpr struct {
        int     du, dv;
        uint8_t bit;
    } offs[8] = {
        {-1, 0, ctm::Left},   {1, 0, ctm::Right},   {0, 1, ctm::Up},        {0, -1, ctm::Down},
        {-1, 1, ctm::UpLeft}, {1, 1, ctm::UpRight}, {-1, -1, ctm::DownLeft}, {1, -1, ctm::DownRight},
    };
    for (auto const& [p, kind] : cells)
        for (int d = 0; d < 6; ++d) {
            Axes const a = axesOf(d);
            if (kindAt(p[0] + a.normal[0], p[1] + a.normal[1], p[2] + a.normal[2]) != '.') continue; // hidden
            curMask = 0, curKind = 0;
            if (kind == 'o') {
                curKind = 3; // the other block itself
                addQuad(p, d, other ? other : base, {0, 0, 1, 1}, -1, 0);
                continue;
            }
            bool const applies = (rule.faces & ctm::dirBit(ctm::Dir(d))) != 0;
            // Neighbours on the face as Tessera's game layer finds them (src/game/Ctm.cpp neighbours).
            auto connections = [&](bool sameKind) {
                uint8_t bits = 0;
                for (auto const& o : offs) {
                    int const n[3] = {p[0] + a.right[0] * o.du + a.up[0] * o.dv, p[1] + a.right[1] * o.du + a.up[1] * o.dv,
                                      p[2] + a.right[2] * o.du + a.up[2] * o.dv};
                    char const k   = kindAt(n[0], n[1], n[2]);
                    if (sameKind) {
                        if (k != '#') continue;
                        if (!rule.innerSeams && kindAt(n[0] + a.normal[0], n[1] + a.normal[1], n[2] + a.normal[2]) == '#') continue;
                    } else if (k != 'o') {
                        continue;
                    }
                    bits |= o.bit;
                }
                return bits;
            };
            if (applies) switch (rule.method) {
                case ctm::Method::Overlay: curMask = connections(false), curKind = 2; break;
                case ctm::Method::Ctm:
                case ctm::Method::Compact:
                case ctm::Method::Horizontal:
                case ctm::Method::Vertical:
                case ctm::Method::HorizontalVertical:
                case ctm::Method::VerticalHorizontal:
                case ctm::Method::OverlayCtm: curMask = connections(true), curKind = 1; break;
                case ctm::Method::Top:
                    if (d != int(ctm::Dir::Up) && d != int(ctm::Dir::Down)) curMask = kindAt(p[0], p[1] + 1, p[2]) == '#' ? ctm::Up : 0, curKind = 1;
                    break;
                default: break;
                }
            int const cu = p[0] * a.right[0] + p[1] * a.right[1] + p[2] * a.right[2];
            int const cv = -(p[0] * a.up[0] + p[1] * a.up[1] + p[2] * a.up[2]);
            if (overlay) {
                addQuad(p, d, base, {0, 0, 1, 1}, -1, 0);
                if (!applies) continue;
                std::vector<int> ts;
                switch (rule.method) {
                case ctm::Method::Overlay: ts = ctm::overlayTiles(connections(false)); break;
                case ctm::Method::OverlayCtm: ts = {ctm::ctmTile(connections(true))}; break;
                case ctm::Method::OverlayFixed: ts = {0}; break;
                case ctm::Method::OverlayRandom: ts = {ctm::randomTile(rule, p[0], p[1], p[2], ctm::Dir(d))}; break;
                case ctm::Method::OverlayRepeat: ts = {ctm::repeatTile(rule, cu, cv)}; break;
                default: break;
                }
                for (int t : ts)
                    if (auto const* img = tileAt(t)) addQuad(p, d, img, {0, 0, 1, 1}, t, 0.002f);
                continue;
            }
            int whole = -1;
            if (applies) switch (rule.method) {
                case ctm::Method::Compact: {
                    auto const q       = ctm::compactQuarters(connections(true));
                    bool const uniform = std::all_of(q.begin(), q.end(), [&](int t) { return t == q[0]; });
                    if (uniform) {
                        whole = q[0];
                        break;
                    }
                    bool all = true;
                    for (int t : q) all = all && tileAt(t);
                    for (size_t i = 0; i < 4; ++i)
                        addQuad(p, d, all ? tileAt(q[i]) : base, all ? ctm::kQuarters[i] : ctm::kQuarters[i], q[i], 0);
                    continue;
                }
                case ctm::Method::Ctm: whole = ctm::ctmTile(connections(true)); break;
                case ctm::Method::Horizontal: whole = ctm::horizontalTile(connections(true)); break;
                case ctm::Method::Vertical: whole = ctm::verticalTile(connections(true)); break;
                case ctm::Method::HorizontalVertical: whole = ctm::horizontalVerticalTile(connections(true)); break;
                case ctm::Method::VerticalHorizontal: whole = ctm::verticalHorizontalTile(connections(true)); break;
                case ctm::Method::Fixed: whole = 0; break;
                case ctm::Method::Random: whole = ctm::randomTile(rule, p[0], p[1], p[2], ctm::Dir(d)); break;
                case ctm::Method::Repeat: whole = ctm::repeatTile(rule, cu, cv); break;
                case ctm::Method::Top:
                    if (d != int(ctm::Dir::Up) && d != int(ctm::Dir::Down) && kindAt(p[0], p[1] + 1, p[2]) == '#') whole = 0;
                    break;
                default: break;
                }
            java::Image const* img = tileAt(whole);
            addQuad(p, d, img ? img : base, {0, 0, 1, 1}, whole, 0);
        }
    return out;
}

// ---- the wizard's little pictures ----

java::Image wallPicture(ctm::Method m, std::vector<java::Image> const& tiles, java::Image const& base, java::Image const& other, int cell, int repeatW,
                        int repeatH) {
    bool const               overlay = isOverlay(m);
    std::vector<std::string> rows    = overlay ? std::vector<std::string>{"#####", "##o##", "#ooo#", "#####"}
                                               : std::vector<std::string>{"####.", "#.##.", "#####", "..###"};
    int const   W = 5, H = 4;
    java::Image out;
    out.width  = W * cell;
    out.height = H * cell;
    out.pixels.assign(size_t(out.width) * size_t(out.height), 0);
    auto at = [&](int x, int y) { return x >= 0 && y >= 0 && x < W && y < H ? rows[size_t(y)][size_t(x)] : '.'; };
    auto blit = [&](java::Image const& t, int cx, int cy, ctm::Range r, uint32_t tint = 0xFFFFFFFFu) {
        if (t.empty()) return;
        int const th = std::min(t.width, t.height);
        int const x0 = int(r.u0 * float(cell)), x1 = int(r.u1 * float(cell)), y0 = int(r.v0 * float(cell)), y1 = int(r.v1 * float(cell));
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) {
                uint32_t p = t.at(std::clamp(x * t.width / cell, 0, t.width - 1), std::clamp(y * th / cell, 0, th - 1));
                if ((p >> 24) == 0) continue;
                if (tint != 0xFFFFFFFFu) // darker: the other kind of block
                    p = (p & 0xFF000000u) | (((p >> 16 & 0xFF) * 5 / 10) << 16) | (((p >> 8 & 0xFF) * 5 / 10) << 8) | ((p & 0xFF) * 5 / 10);
                uint32_t& d = out.pixels[size_t(cy * cell + y) * size_t(out.width) + size_t(cx * cell + x)];
                uint32_t const a = p >> 24;
                if (a == 255 || d == 0) d = p;
                else { // over what is there
                    auto mix = [&](int sh) { return (((p >> sh) & 0xFF) * a + ((d >> sh) & 0xFF) * (255 - a)) / 255; };
                    d = 0xFF000000u | (mix(16) << 16) | (mix(8) << 8) | mix(0);
                }
            }
    };
    ctm::Rule rule;
    rule.method = m;
    rule.tiles.resize(tiles.size());
    rule.width = repeatW, rule.height = repeatH;
    auto tileAt = [&](int t) -> java::Image const* { return t >= 0 && size_t(t) < tiles.size() && !tiles[size_t(t)].empty() ? &tiles[size_t(t)] : nullptr; };
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            char const k = at(x, y);
            if (k == '.') continue;
            if (k == 'o') {
                if (other.empty()) blit(base, x, y, {0, 0, 1, 1}, 0);
                else blit(other, x, y, {0, 0, 1, 1});
                continue;
            }
            auto bits = [&](char want) {
                uint8_t nb = 0;
                if (at(x - 1, y) == want) nb |= ctm::Left;
                if (at(x + 1, y) == want) nb |= ctm::Right;
                if (at(x, y - 1) == want) nb |= ctm::Up;
                if (at(x, y + 1) == want) nb |= ctm::Down;
                if (at(x - 1, y - 1) == want) nb |= ctm::UpLeft;
                if (at(x + 1, y - 1) == want) nb |= ctm::UpRight;
                if (at(x - 1, y + 1) == want) nb |= ctm::DownLeft;
                if (at(x + 1, y + 1) == want) nb |= ctm::DownRight;
                return nb;
            };
            auto one = [&](int t) {
                blit(tileAt(t) ? *tileAt(t) : base, x, y, {0, 0, 1, 1});
                // Random, repeat and top start from copies of one picture: a colour per tile shows which goes where.
                if (t < 0 || (m != ctm::Method::Random && m != ctm::Method::Repeat && m != ctm::Method::Top)) return;
                static constexpr uint32_t hues[] = {0x3080F0, 0xF05050, 0x50C850, 0xF0C030, 0xB060F0, 0x30D0D0, 0xF08030, 0xF060B0};
                uint32_t const            h      = hues[size_t(t) % std::size(hues)];
                for (int py = 0; py < cell; ++py)
                    for (int px = 0; px < cell; ++px) {
                        uint32_t& d = out.pixels[size_t(y * cell + py) * size_t(out.width) + size_t(x * cell + px)];
                        if (!d) continue;
                        auto mix = [&](int sh, int hsh) { return ((d >> sh & 0xFF) * 5 + (h >> hsh & 0xFF) * 4) / 9; };
                        d = (d & 0xFF000000u) | (mix(16, 0) << 16) | (mix(8, 8) << 8) | mix(0, 16);
                    }
            };
            switch (m) {
            case ctm::Method::Ctm: one(ctm::ctmTile(bits('#'))); break;
            case ctm::Method::Horizontal: one(ctm::horizontalTile(bits('#'))); break;
            case ctm::Method::Vertical: one(ctm::verticalTile(bits('#'))); break;
            case ctm::Method::HorizontalVertical: one(ctm::horizontalVerticalTile(bits('#'))); break;
            case ctm::Method::VerticalHorizontal: one(ctm::verticalHorizontalTile(bits('#'))); break;
            case ctm::Method::Compact: {
                auto const q = ctm::compactQuarters(bits('#'));
                for (size_t i = 0; i < 4; ++i) blit(tileAt(q[i]) ? *tileAt(q[i]) : base, x, y, ctm::kQuarters[i]);
                break;
            }
            case ctm::Method::Top: at(x, y - 1) == '#' ? one(0) : blit(base, x, y, {0, 0, 1, 1}); break;
            case ctm::Method::Random: one(ctm::randomTile(rule, x, -y, 0, ctm::Dir::South)); break;
            case ctm::Method::Repeat: one(ctm::repeatTile(rule, x, y)); break;
            case ctm::Method::Overlay:
                blit(base, x, y, {0, 0, 1, 1});
                for (int t : ctm::overlayTiles(bits('o')))
                    if (auto const* img = tileAt(t)) blit(*img, x, y, {0, 0, 1, 1});
                break;
            default: one(0);
            }
        }
    return out;
}

// ---- the properties file ----

namespace {

std::map<std::string, std::string> keysOf(std::string const& text) {
    std::map<std::string, std::string> out;
    std::istringstream                 in(text);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        auto const s = line.find_first_not_of(" \t");
        if (s == std::string::npos || line[s] == '#' || line[s] == '!') continue;
        auto const eq = line.find_first_of("=:", s);
        if (eq == std::string::npos) continue;
        std::string k = line.substr(s, eq - s), v = line.substr(eq + 1);
        while (!k.empty() && (k.back() == ' ' || k.back() == '\t')) k.pop_back();
        auto const vs = v.find_first_not_of(" \t");
        v             = vs == std::string::npos ? "" : v.substr(vs);
        while (!v.empty() && (v.back() == ' ' || v.back() == '\t')) v.pop_back();
        out[k] = v;
    }
    return out;
}

std::string facesText(uint8_t faces) {
    if (faces == ctm::kAllDirs || faces == 0) return {};
    static char const* names[6] = {"bottom", "top", "north", "south", "west", "east"};
    std::string        out;
    for (int d = 0; d < 6; ++d)
        if (faces & (1u << d)) out += (out.empty() ? "" : " ") + std::string(names[d]);
    return out;
}

} // namespace

Form formOf(ctm::Rule const& rule, std::string const& text) {
    auto const k = keysOf(text);
    auto       v = [&](char const* key) {
        auto it = k.find(key);
        return it == k.end() ? std::string{} : it->second;
    };
    Form f;
    f.method        = rule.method;
    f.tiles         = v("tiles");
    f.matchBlocks   = v("matchBlocks");
    f.matchTiles    = v("matchTiles");
    f.faces         = rule.faces;
    f.connect       = int(rule.connect);
    f.innerSeams    = rule.innerSeams;
    f.weight        = rule.weight;
    f.width         = rule.width;
    f.height        = rule.height;
    f.weights       = v("weights");
    f.connectBlocks = v("connectBlocks");
    f.biomes        = v("biomes");
    f.heights       = v("heights");
    return f;
}

std::string writeForm(Form const& f, std::string const& oldText) {
    bool const repeat = f.method == ctm::Method::Repeat || f.method == ctm::Method::OverlayRepeat;
    bool const random = f.method == ctm::Method::Random || f.method == ctm::Method::OverlayRandom;
    int const  defaultConnect = f.matchTiles.empty() ? 0 : 1;
    std::vector<std::pair<std::string, std::string>> want = {
        {"method", ctm::methodName(f.method)},
        {"tiles", f.tiles},
        {"matchBlocks", f.matchBlocks},
        {"matchTiles", f.matchTiles},
        {"faces", facesText(f.faces)},
        {"connect", f.connect == defaultConnect ? std::string{} : f.connect == 2 ? "state" : f.connect == 1 ? "tile" : "block"},
        {"innerSeams", f.innerSeams ? "true" : ""},
        {"weight", f.weight ? std::to_string(f.weight) : ""},
        {"width", repeat && f.width > 0 ? std::to_string(f.width) : ""},
        {"height", repeat && f.height > 0 ? std::to_string(f.height) : ""},
        {"weights", random ? f.weights : ""},
        {"connectBlocks", isOverlay(f.method) ? f.connectBlocks : ""},
        {"biomes", f.biomes},
        {"heights", f.heights},
    };
    std::set<std::string> done;
    std::string           out;
    std::istringstream    in(oldText);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        auto const s  = line.find_first_not_of(" \t");
        auto const eq = s == std::string::npos ? std::string::npos : line.find_first_of("=:", s);
        if (s != std::string::npos && line[s] != '#' && line[s] != '!' && eq != std::string::npos) {
            std::string k = line.substr(s, eq - s);
            while (!k.empty() && (k.back() == ' ' || k.back() == '\t')) k.pop_back();
            auto it = std::find_if(want.begin(), want.end(), [&](auto const& w) { return w.first == k; });
            if (it != want.end()) {
                done.insert(k);
                if (!it->second.empty()) out += k + "=" + it->second + "\n";
                continue;
            }
        }
        out += line + "\n";
    }
    for (auto const& [k, v] : want)
        if (!done.contains(k) && !v.empty()) out += k + "=" + v + "\n";
    return out;
}

} // namespace tessera::studio::ctmkit
