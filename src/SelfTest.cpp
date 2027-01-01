// Tessera Studio - checks that the editor's own model drawing (JavaModel) matches Tessera's bake:
// for every state of every block the pack defines, the faces drawn must be the same.
#include "BedrockVanilla.h"
#include "CitKit.h"
#include "CtmKit.h"
#include "JavaModel.h"
#include "PackKit.h"
#include "RuleLook.h"

#include "ui/UiCommon.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <sstream>
#include <set>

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

// The whole bake as text, one rule a line (STUDIO_COMPARE_DUMP=<file>), to compare two builds of the baker.
void dumpBake(Baked const& baked, fs::path const& file) {
    std::string out = std::format("rules {}\ntextures {}\nproblems {}\nmissing {}\n", baked.rules.size(), baked.result.textures.size(),
                                  baked.result.problems.size(), baked.missingTextures.size());
    for (auto const& p : baked.result.problems) out += "problem " + p + "\n";
    for (auto const& n : baked.missingTextures) out += "missing " + n + "\n";
    for (auto const& r : baked.rules) out += "rule " + r.dump() + "\n"; // a texture's name is a hash of its pixels
    writeFile(file, out);
}

// The game has no state for this (the water is a block of its own): it is the dry one's twin.
bool underWater(State const& state) {
    auto const it = state.find("waterlogged");
    return it != state.end() && it->second == "true";
}

} // namespace

// Returns the share of states that match; details go to the log.
double compareWithBake(java::Assets const& pack, java::Assets const* jar, BedrockVanilla const* game) {
    Baked        baked = bakePack(pack, jar, game);
    Sources      src{&pack, jar, game};
    TextureStore store;
    store.setSources(src);
    if (char const* file = std::getenv("STUDIO_COMPARE_DUMP")) dumpBake(baked, file);
    std::map<std::string, std::vector<Json const*>> rules;
    for (auto const& r : baked.rules)
        if (!r.value("item", false)) rules[r.value("block", std::string{})].push_back(&r);
    size_t total = 0, same = 0, alike = 0, logged = 0;
    // Java blocks the game has as one (every potted plant is a flower pot there) get one rule between them.
    std::map<std::string, std::set<std::string>> sharing;
    for (auto const& path : pack.list("assets/minecraft/blockstates/")) {
        if (!path.ends_with(".json")) continue;
        std::string const block = path.substr(29, path.size() - 29 - 5);
        for (auto const& state : statesOf(block).all) {
            if (underWater(state)) continue;
            auto [n, s] = bedrockStateOf(block, state);
            sharing[n + "|" + stateKey(s)].insert(block);
        }
    }
    for (auto const& path : pack.list("assets/minecraft/blockstates/")) {
        if (!path.ends_with(".json")) continue;
        std::string const block = path.substr(29, path.size() - 29 - 5);
        auto              text  = pack.read(path);
        auto              bs    = text ? Blockstate::parse(*text) : std::nullopt;
        if (!bs) continue;
        // Java states that share one Bedrock state cannot all look as in Java (the game has one shape for them).
        std::map<std::string, int> shared;
        for (auto const& state : statesOf(block).all) {
            if (underWater(state)) continue;
            auto [n, s] = bedrockStateOf(block, state);
            ++shared[n + "|" + stateKey(s)];
        }
        for (auto const& state : statesOf(block).all) {
            if (underWater(state)) continue;
            auto [bedName, bedState] = bedrockStateOf(block, state);
            if ((shared[bedName + "|" + stateKey(bedState)] > 1 || sharing[bedName + "|" + stateKey(bedState)].size() > 1) && !std::getenv("STUDIO_COMPARE_ALL")) continue;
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
                    else if (auto p = state.find(javaPropertyOf(key)); p != state.end()) have = p->second;
                    else continue;
                    if (have != v) ok = false;
                    ++n;
                }
                if (ok && (!rule || n > best)) rule = r, best = n;
            }
            if (!rule) continue;
            ++total;
            auto const   mine = drawPlacements(src, store, bs->placementsFor(state), block, state);
            auto const   theirs = ruleQuads(*rule, baked.result.textures, tintFor(block, state));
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
            double const off = lookDifference(mine.quads, theirs);
            if (off < 0.01) { // cut or nudged differently, but it shows the same
                ++alike;
                continue;
            }
            if (char const* dir = std::getenv("STUDIO_COMPARE_SHOW")) { // the editor's drawing over the bake's, as pictures
                std::string file = block + "_" + stateKey(state) + ".png";
                std::replace(file.begin(), file.end(), ',', '_');
                writeFile(fs::path(dir) / file, java::encodePng(lookSheet(mine.quads, theirs)));
            }
            ui::log::warn("compare: {} [{}]: studio {} faces, bake {} faces, {:.0f}% looks different", block, stateKey(state), a.size(), b.size(), off * 100);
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
    ui::log::info("compare: {} of {} states draw the same faces as the bake, {} more look the same", same, total, alike);
    return total ? double(same) / double(total) : 1.0;
}

// The settings forms of the rule files (--rules <pack>): a file nobody changed is written back byte for byte, one
// changed setting changes one line, and a new file made from a form says the same as the form. How many fail.
size_t checkRuleFiles(java::Assets const& pack, std::string& report) {
    size_t files = 0, bad = 0;
    auto const lines = [](std::string const& t) {
        std::vector<std::string> out;
        std::stringstream        in(t);
        for (std::string l; std::getline(in, l);) out.push_back(l.ends_with('\r') ? l.substr(0, l.size() - 1) : l); // (a last line without its end gets one)
        return out;
    };
    auto const check = [&](std::string const& path, std::string const& text, auto const& write, auto form, auto const& again) {
        ++files;
        auto const fail = [&](char const* what) { ++bad, report += std::format("{}: {}\n", path, what); };
        if (write(form, text) != text) fail("changed though nothing was");
        form.weight += form.weight == -1 ? 2 : 1; // (0 is not written)
        std::string const one = write(form, text);
        auto const        a = lines(text), b = lines(one);
        size_t            other = b.size() > a.size() ? b.size() - a.size() : a.size() - b.size();
        for (size_t i = 0; i < std::min(a.size(), b.size()); ++i) other += a[i] != b[i];
        if (other != 1) fail("one setting changed more than one line");
        if (!again(form, one)) fail("the changed file does not say what the form says");
        if (!again(form, write(form, ""))) fail("a new file does not say what the form says");
    };
    for (auto const& f : ctmkit::loadRules(pack))
        if (f.rule)
            check(f.path, f.text, ctmkit::writeForm, ctmkit::formOf(*f.rule, f.text), [&](ctmkit::Form const& form, std::string const& text) {
                std::string error;
                auto const  r = ctm::parse(f.path, text, error);
                return r && r->method == form.method && r->weight == form.weight && ctmkit::writeForm(form, text) == text;
            });
    for (auto const& f : citkit::loadRules(pack))
        if (f.rule)
            check(f.path, f.text, citkit::writeForm, citkit::formOf(f.text), [&](citkit::Form const& form, std::string const& text) {
                auto const now = citkit::formOf(text);
                return now.items == form.items && now.texture == form.texture && now.model == form.model && now.name == form.name && now.nameKind == form.nameKind &&
                       now.damage == form.damage && now.weight == form.weight && citkit::writeForm(form, text) == text;
            });
    report += std::format("{} rule files, {} wrong\n", files, bad);
    return bad;
}

} // namespace tessera::studio
