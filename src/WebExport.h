// Tessera Studio - the pack as one web page: a single .html file, opened by a double click, that shows
// the blocks the pack changes in 3D to someone who has neither Studio nor the mod.
//
// The page draws what the bake made (the same rules, meshes and pictures as the game uses), so it shows
// what the game shows. Its own source is src/web/viewer.html (in the program as a resource, src/app.rc).
#pragma once

#include "PackKit.h"

#include <atomic>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace tessera::studio {

class BedrockVanilla;

// What the page is made from; held by the export while it runs on its own thread.
struct WebSource {
    std::shared_ptr<OpenedPack>      pack;
    std::shared_ptr<java::ZipAssets> jar;  // may be null
    std::shared_ptr<BedrockVanilla>  game; // may be null
    std::shared_ptr<Baked const>     baked;
};

struct WebOptions {
    std::set<std::string> blocks;              // Java names; empty: every block the pack changes
    bool                  items       = true;  // item icons too
    bool                  flatVanilla = false; // the game's own pictures become one plain colour each
    bool                  operator==(WebOptions const&) const = default;
};

struct WebPage {
    std::string              html;
    size_t                   blocks = 0, looks = 0, items = 0, pictures = 0;
    std::vector<std::string> vanilla; // the game's own pictures on the page, by Java texture name
};

// Above this many bytes the dialog suggests choosing fewer blocks.
inline constexpr size_t kWebPageLarge = 25u * 1024 * 1024;

// The Java blocks the pack changes, sorted: what a page can hold.
std::vector<std::string> webBlocks(Baked const& baked);
// Makes the page (nothing is written). progress goes 0..1; nullopt when cancelled or impossible.
std::optional<WebPage> buildWebPage(WebSource const& source, WebOptions const& options, std::atomic<float>* progress = nullptr,
                                    std::atomic<bool> const* cancel = nullptr);

} // namespace tessera::studio
