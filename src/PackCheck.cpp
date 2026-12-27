#include "PackCheck.h"

#include "BedrockVanilla.h"
#include "CitKit.h"
#include "CtmKit.h"
#include "JavaModel.h"

#include "core/item/ItemDef.h"

#include <set>

namespace tessera::studio {

std::vector<FileProblem> checkFiles(java::Assets const& pack, java::Assets const* vanilla, BedrockVanilla const* game) {
    using Kind = FileProblem::Kind;
    std::vector<FileProblem>    out;
    auto const                  all = pack.list("assets/");
    std::set<std::string> const files(all.begin(), all.end());
    auto const picture = [&](std::string const& path) { // "assets/minecraft/textures/block/x.png"
        if (files.contains(path) || (vanilla && vanilla->read(path))) return true;
        constexpr std::string_view dir = "assets/minecraft/textures/";
        return game && path.starts_with(dir) && path.ends_with(".png") && game->texture(path.substr(dir.size(), path.size() - dir.size() - 4)).has_value();
    };
    auto const model = [&](std::string ref) {
        if (ref.starts_with("assets/")) return files.contains(ref);
        std::string ns = "minecraft";
        if (auto c = ref.find(':'); c != std::string::npos) ns = ref.substr(0, c), ref = ref.substr(c + 1);
        std::string const path = "assets/" + ns + "/models/" + ref + ".json";
        return files.contains(path) || (vanilla && vanilla->read(path)) || (ns == "minecraft" && java::builtinModel(ref));
    };

    for (auto const& f : ctmkit::loadRules(pack)) {
        if (!f.rule) {
            out.push_back({Kind::Broken, f.path, f.error});
            continue;
        }
        for (auto const& w : f.rule->warnings) out.push_back({Kind::Warning, f.path, w});
        size_t      missing = 0;
        std::string first;
        for (auto const& tile : f.rule->tiles)
            if (tile.kind == ctm::Tile::Kind::Image && !picture(tile.path) && !missing++) first = tile.path;
        if (missing) out.push_back({Kind::TilesMissing, f.path, first, missing});
    }
    for (auto const& f : citkit::loadRules(pack)) {
        if (!f.rule) {
            out.push_back({Kind::Broken, f.path, f.error});
            continue;
        }
        for (auto const& w : f.rule->warnings) out.push_back({Kind::Warning, f.path, w});
        if (auto const v = citkit::lostBackslash(f.text); !v.empty()) out.push_back({Kind::LostBackslash, f.path, v});
        if (!f.rule->model.empty() ? !model(f.rule->model) : !f.rule->texture.empty() && !picture(f.rule->texture))
            out.push_back({f.rule->model.empty() ? Kind::PictureMissing : Kind::ModelMissing, f.path, f.rule->model.empty() ? f.rule->texture : f.rule->model});
    }
    for (auto const& p : all) {
        if (!p.ends_with(".json")) continue;
        auto const ns = p.find('/', 7);
        if (ns == std::string::npos) continue;
        std::string_view const in = std::string_view(p).substr(ns + 1);
        if (in.starts_with("items/")) {
            auto const  text = pack.read(p);
            std::string error;
            auto const  def = text ? itemdef::parse(p, *text, error) : std::nullopt;
            if (!def) {
                out.push_back({text && !parseModel(*text).is_object() ? Kind::NotJson : Kind::Broken, p, error});
                continue;
            }
            for (auto const& w : def->warnings) out.push_back({Kind::Warning, p, w});
            std::set<std::string> missing;
            for (auto const& set : itemdef::outcomes(*def))
                for (auto const& spec : set)
                    if (auto const m = itemdef::splitSpec(spec).model; !m.empty() && !model(m)) missing.insert(m);
            for (auto const& m : missing) out.push_back({Kind::ModelMissing, p, m});
        } else if (in.starts_with("blockstates/") && p.starts_with("assets/minecraft/")) {
            std::string const block = std::string(in.substr(12, in.size() - 12 - 5));
            auto const        text  = pack.read(p);
            if (!text || !parseModel(*text).is_object()) out.push_back({Kind::NotJson, p, {}});
            else if (auto const why = java::blockSkipReason(block))
                out.push_back({why->starts_with("drawn") ? Kind::GameDrawn : Kind::NeighbourShape, p, block});
        }
    }
    return out;
}

} // namespace tessera::studio
