// Tessera Studio - checks that the editor's own model drawing (JavaModel) matches Tessera's bake:
// for every state of every block the pack defines, the faces drawn must be the same.
#include "BedrockVanilla.h"
#include "JavaModel.h"
#include "PackKit.h"

#include "ui/UiCommon.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>

namespace tessera::studio {

namespace {

using Key = std::vector<long>;

// A face as rounded numbers, its corners in a fixed order (so the start corner does not matter).
Key faceKey(Quad const& q) {
    std::array<std::array<long, 5>, 4> c;
    for (size_t v = 0; v < 4; ++v)
        c[v] = {std::lround(q.p[v * 3] * 1000), std::lround(q.p[v * 3 + 1] * 1000), std::lround(q.p[v * 3 + 2] * 1000),
                std::lround(q.uv[v * 2] * 1000), std::lround(q.uv[v * 2 + 1] * 1000)};
    size_t start = 0;
    for (size_t v = 1; v < 4; ++v)
        if (std::lexicographical_compare(c[v].begin(), c[v].begin() + 3, c[start].begin(), c[start].begin() + 3)) start = v;
    Key k;
    for (size_t i = 0; i < 4; ++i)
        for (long x : c[(start + i) % 4]) k.push_back(x);
    return k;
}

std::map<std::string, std::string> whenOf(Json const& r) {
    std::map<std::string, std::string> m;
    if (auto w = r.find("when"); w != r.end() && w->is_object())
        for (auto const& [k, v] : w->items()) m[normalName(k)] = v.is_string() ? v.get<std::string>() : v.dump();
    return m;
}

} // namespace

// Returns the share of states that match; details go to the log.
double compareWithBake(java::Assets const& pack, java::Assets const* jar, BedrockVanilla const* game) {
    Baked        baked = bakePack(pack, jar, game);
    Sources      src{&pack, jar, game};
    TextureStore store;
    store.setSources(src);
    std::map<std::string, std::vector<Json const*>> rules;
    for (auto const& r : baked.rules)
        if (!r.value("item", false)) rules[r.value("block", std::string{})].push_back(&r);
    size_t total = 0, same = 0, logged = 0;
    for (auto const& path : pack.list("assets/minecraft/blockstates/")) {
        if (!path.ends_with(".json")) continue;
        std::string const block = path.substr(29, path.size() - 29 - 5);
        auto              text  = pack.read(path);
        auto              bs    = text ? Blockstate::parse(*text) : std::nullopt;
        if (!bs) continue;
        // Java states that share one Bedrock state cannot all look as in Java (the game has one shape for them).
        std::map<std::string, int> shared;
        for (auto const& state : statesOf(block).all) {
            auto [n, s] = bedrockStateOf(block, state);
            ++shared[n + "|" + stateKey(s)];
        }
        for (auto const& state : statesOf(block).all) {
            auto [bedName, bedState] = bedrockStateOf(block, state);
            if (shared[bedName + "|" + stateKey(bedState)] > 1 && !std::getenv("STUDIO_COMPARE_ALL")) continue;
            auto it = rules.find(bedName);
            if (it == rules.end()) continue;
            // The rule for this state: every condition it has must hold.
            Json const* rule = nullptr;
            size_t      best = 0;
            for (Json const* r : it->second) {
                bool   ok = true;
                size_t n  = 0;
                for (auto const& [k, v] : whenOf(*r)) {
                    std::string key = k;
                    std::string have;
                    if (auto b = bedState.find(key); b != bedState.end()) have = b->second;
                    else if (key.starts_with("tessera:") && state.contains(key.substr(8))) have = state.at(key.substr(8));
                    else continue;
                    if (have != v) ok = false;
                    ++n;
                }
                if (ok && (!rule || n > best)) rule = r, best = n;
            }
            if (!rule) continue;
            ++total;
            auto const   mine = drawPlacements(src, store, bs->placementsFor(state), block, state);
            auto const   theirs = ruleQuads(*rule, baked.result.textures);
            std::vector<Key> a, b;
            for (auto const& q : mine.quads) a.push_back(faceKey(q));
            for (auto const& q : theirs) b.push_back(faceKey(q));
            std::sort(a.begin(), a.end());
            std::sort(b.begin(), b.end());
            if (char const* only = std::getenv("STUDIO_COMPARE_BLOCK"); only && block == only) {
                auto show = [](Key const& k) {
                    std::string s;
                    for (size_t i = 0; i < k.size(); ++i) s += std::format("{}{}", i % 5 == 0 ? " | " : ",", k[i]);
                    return s;
                };
                ui::log::info("dump {} [{}]", block, stateKey(state));
                for (auto const& k : a) ui::log::info("   studio:{}", show(k));
                for (auto const& k : b) ui::log::info("   bake:  {}", show(k));
                only = nullptr;
            }
            if (a == b) {
                ++same;
                continue;
            }
            ui::log::warn("compare: {} [{}]: studio {} faces, bake {} faces", block, stateKey(state), a.size(), b.size());
            if (logged++ < 20) {
                std::vector<Key> onlyA, onlyB;
                std::set_difference(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(onlyA));
                std::set_difference(b.begin(), b.end(), a.begin(), a.end(), std::back_inserter(onlyB));
                auto show = [](Key const& k) {
                    std::string s;
                    for (size_t i = 0; i < k.size(); ++i) s += std::format("{}{}", i % 5 == 0 ? " | " : ",", k[i]);
                    return s;
                };
                for (size_t i = 0; i < std::min<size_t>(onlyA.size(), 2); ++i) ui::log::warn("   studio only:{}", show(onlyA[i]));
                for (size_t i = 0; i < std::min<size_t>(onlyB.size(), 2); ++i) ui::log::warn("   bake only:  {}", show(onlyB[i]));
            }
        }
    }
    ui::log::info("compare: {} of {} states draw the same faces as the bake", same, total);
    return total ? double(same) / double(total) : 1.0;
}

} // namespace tessera::studio
