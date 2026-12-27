// Tessera Studio - which baked rule a Java state gets, and whether two drawings of a block look alike.
#include "RuleLook.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace tessera::studio {

namespace {

constexpr int kSide = 48; // from -4 to 20 sixteenths, two samples to a texel

using Views = std::array<std::vector<uint32_t>, 6>; // 0xFFrrggbb, 0 where nothing is

Views viewsOf(std::vector<Quad> const& quads) {
    Views                             out;
    std::array<std::vector<float>, 6> depth;
    for (int d = 0; d < 6; ++d) out[size_t(d)].assign(size_t(kSide) * kSide, 0), depth[size_t(d)].assign(size_t(kSide) * kSide, -1e9f);
    for (auto const& q : quads) {
        float p[4][3], e1[3], e2[3];
        for (int k = 0; k < 4; ++k)
            for (int a = 0; a < 3; ++a) p[k][a] = (q.p[size_t(k * 3 + a)] * 16 + 4) * kSide / 24;
        for (int a = 0; a < 3; ++a) e1[a] = p[1][a] - p[0][a], e2[a] = p[2][a] - p[0][a];
        float const n[3]   = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
        float const length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (length < 1e-6f) continue;
        float const vs = q.tex && q.tex->height > q.tex->width && q.tex->height % q.tex->width == 0 ? float(q.tex->width) / float(q.tex->height) : 1.f;
        for (int d = 0; d < 6; ++d) { // down, up, north, south, west, east
            int const   axis = d / 2 == 0 ? 1 : d / 2 == 1 ? 2 : 0, ua = axis == 0 ? 2 : 0, va = axis == 1 ? 2 : 1;
            float const sign = d % 2 ? 1.f : -1.f;
            if (n[axis] * sign / length > -0.05f) continue; // its back, or edge on (corners go round as seen from outside)
            for (auto const& t : {std::array<int, 3>{0, 1, 2}, std::array<int, 3>{0, 2, 3}}) {
                float const x0 = p[t[0]][ua], y0 = p[t[0]][va], x1 = p[t[1]][ua], y1 = p[t[1]][va], x2 = p[t[2]][ua], y2 = p[t[2]][va];
                float const area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
                if (std::abs(area) < 1e-6f) continue;
                int const minX = std::max(0, int(std::min({x0, x1, x2}))), maxX = std::min(kSide - 1, int(std::max({x0, x1, x2})));
                int const minY = std::max(0, int(std::min({y0, y1, y2}))), maxY = std::min(kSide - 1, int(std::max({y0, y1, y2})));
                for (int y = minY; y <= maxY; ++y)
                    for (int x = minX; x <= maxX; ++x) {
                        float const px = float(x) + 0.5f, py = float(y) + 0.5f;
                        float const w1 = ((px - x0) * (y2 - y0) - (x2 - x0) * (py - y0)) / area;
                        float const w2 = ((x1 - x0) * (py - y0) - (px - x0) * (y1 - y0)) / area;
                        float const w0 = 1 - w1 - w2;
                        if (w0 < -1e-3f || w1 < -1e-3f || w2 < -1e-3f) continue;
                        size_t const at = size_t(y * kSide + x);
                        float const  z  = sign * (w0 * p[t[0]][axis] + w1 * p[t[1]][axis] + w2 * p[t[2]][axis]);
                        if (z < depth[size_t(d)][at] - 1e-4f) continue;
                        uint32_t c = 0xFF00FF;
                        if (q.tex && !q.tex->empty()) {
                            float const u = w0 * q.uv[size_t(t[0] * 2)] + w1 * q.uv[size_t(t[1] * 2)] + w2 * q.uv[size_t(t[2] * 2)];
                            float const v = (w0 * q.uv[size_t(t[0] * 2 + 1)] + w1 * q.uv[size_t(t[1] * 2 + 1)] + w2 * q.uv[size_t(t[2] * 2 + 1)]) * vs;
                            c = q.tex->at(std::clamp(int(u * float(q.tex->width)), 0, q.tex->width - 1), std::clamp(int(v * float(q.tex->height)), 0, q.tex->height - 1));
                            if ((c >> 24) < 26) continue;
                        }
                        uint32_t shown = 0xFF000000u;
                        for (int s : {0, 8, 16}) shown |= ((c >> s) & 0xFF) * ((q.tint >> (16 - s)) & 0xFF) / 255 << s;
                        depth[size_t(d)][at] = z, out[size_t(d)][at] = shown;
                    }
            }
        }
    }
    return out;
}

} // namespace

std::string javaPropertyOf(std::string const& key) {
    if (!key.starts_with("tessera:")) return {};
    std::string const name = key.substr(8);
    if (name == "signal") return "power";
    for (std::string_view prefix : {"pane_", "redstone_", "tripwire_", "door_"})
        if (name.starts_with(prefix)) return name.substr(prefix.size());
    return name;
}

std::vector<Quad> gameQuads(Json const& rule, std::map<std::string, java::Image> const& textures, std::vector<Quad> const& own,
                            uint32_t blockTint, MaskedPictures& masked) {
    auto cube = ruleQuads(rule, textures, blockTint);
    if (auto g = rule.find("geometry"); g != rule.end() && g->is_array() && !g->empty()) return cube;
    // Grass block sides: their alpha says where the grass colour goes, not what is see-through.
    for (auto& q : cube)
        for (auto const& [name, img] : textures)
            if (&img == q.tex && name.ends_with("_grass")) {
                auto [it, fresh] = masked.try_emplace(std::pair{&img, blockTint}, img);
                if (fresh)
                    for (uint32_t& p : it->second.pixels) {
                        if (p >> 24)
                            for (int c : {0, 8, 16}) p = (p & ~(0xFFu << c)) | ((p >> c & 0xFF) * (blockTint >> (16 - c) & 0xFF) / 255) << c;
                        p |= 0xFF000000u;
                    }
                q.tex = &it->second;
                break;
            }
    auto grassSide = [&](Quad const& q) { return std::any_of(masked.begin(), masked.end(), [&](auto const& m) { return &m.second == q.tex; }); };
    if (own.empty()) return cube;
    std::vector<Quad> out;
    for (auto q : own) {
        auto const side = std::find_if(cube.begin(), cube.end(), [&](Quad const& c) { return c.dir == q.dir; });
        if (q.dir < 0 || side == cube.end()) { // the rule has no picture for it: the game's stays
            out.push_back(q);
            continue;
        }
        if (grassSide(*side)) { // one picture has it all; the vanilla shape's overlay would lie over it
            if (std::none_of(out.begin(), out.end(), [&](Quad const& o) { return o.tex == side->tex && o.dir == q.dir; })) out.push_back(*side);
            continue;
        }
        // The part of the whole face's picture that lies over this piece of it.
        std::array<float, 3> along{}, down{};
        float                al = 0, dl = 0;
        for (size_t a = 0; a < 3; ++a) {
            along[a] = side->p[3 + a] - side->p[a], down[a] = side->p[9 + a] - side->p[a];
            al += along[a] * along[a], dl += down[a] * down[a];
        }
        for (size_t v = 0; v < 4; ++v) {
            float s = 0, t = 0;
            for (size_t a = 0; a < 3; ++a) s += (q.p[v * 3 + a] - side->p[a]) * along[a] / al, t += (q.p[v * 3 + a] - side->p[a]) * down[a] / dl;
            for (size_t k = 0; k < 2; ++k) q.uv[v * 2 + k] = side->uv[k] + s * (side->uv[2 + k] - side->uv[k]) + t * (side->uv[6 + k] - side->uv[k]);
        }
        q.tex = side->tex;
        out.push_back(q);
    }
    return out;
}

double lookDifference(std::vector<Quad> const& a, std::vector<Quad> const& b) {
    Views const va = viewsOf(a), vb = viewsOf(b);
    size_t      shown = 0, off = 0;
    for (size_t d = 0; d < 6; ++d)
        for (size_t i = 0; i < va[d].size(); ++i) {
            uint32_t const x = va[d][i], y = vb[d][i];
            if (!x && !y) continue;
            ++shown;
            int far = !x || !y ? 255 : 0;
            for (int s : {0, 8, 16}) far = std::max(far, std::abs(int(x >> s & 0xFF) - int(y >> s & 0xFF)));
            off += far > 12;
        }
    return shown ? double(off) / double(shown) : 0.0;
}

java::Image lookSheet(std::vector<Quad> const& a, std::vector<Quad> const& b) {
    java::Image out;
    out.width = kSide * 6, out.height = kSide * 2;
    out.pixels.assign(size_t(out.width) * size_t(out.height), 0xFF404040u);
    for (int half = 0; half < 2; ++half) {
        Views const v = viewsOf(half ? b : a);
        for (int d = 0; d < 6; ++d)
            for (int y = 0; y < kSide; ++y)
                for (int x = 0; x < kSide; ++x) // up in the picture is up in the block
                    if (uint32_t const c = v[size_t(d)][size_t((kSide - 1 - y) * kSide + x)]) out.pixels[size_t(half * kSide + y) * size_t(out.width) + size_t(d * kSide + x)] = c;
    }
    return out;
}

} // namespace tessera::studio
