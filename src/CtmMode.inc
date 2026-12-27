// Tessera Studio - the 連接材質 (connected textures) mode. Included inside StudioApp::Impl.
// The pack's optifine/ctm rules: a list, a sample build drawn the way Tessera draws it in the
// game, the rule's settings, and a wizard that makes a new rule with tiles cut from a block's texture.

    static constexpr char const* kCmRules = "###cm_rules", *kCmView = "###cm_view", *kCmRule = "###cm_rule";
    bool                         ctmMode = false, ctmLayoutReset = false;
    std::vector<ctmkit::RuleFile> ctmRules;
    bool                         ctmLoaded = false, ctmDirty = true;
    int                          ctmSel = -1, ctmShape = 0, ctmPick = -1;
    std::string                  ctmSelectAfter; // a rule just made: chosen when the pack comes back
    Preview3D::Camera            ctmCam, editCam; // each view keeps its own camera (they share the preview)
    bool                         ctmCamSet = false, ctmFrame = true;
    ctmkit::Sample               ctmSample;
    ctmkit::Form                 ctmForm;
    std::string                  ctmFormFor, ctmRaw, ctmRawSaved;
    std::string                  ctmFormText; // the file's text the form was filled from
    bool                         ctmFileMoved = false; // the file changed since the kept changes were made
    char                         ctmSearch[96] = {};
    bool                         ctmDeleteAsk = false, ctmRemakeAsk = false;
    // the wizard
    bool                     ctmWizOpen = false;
    char                     ctmWizSearch[96] = {};
    std::string              ctmWizBlock, ctmWizTexture, ctmWizMadeFor;
    int                      ctmWizMethod = 0, ctmWizBorder = 1, ctmWizCount = 4, ctmWizW = 2, ctmWizH = 2;
    char                     ctmWizFolder[96] = {};
    std::vector<java::Image> ctmWizTiles;
    std::vector<java::Image> ctmWizPics; // per method of the wizard: a little wall
    // The rule's tiles: 0 missing, 1 as Studio cut them from the block's texture, 2 painted.
    std::string              ctmTileStateFor;
    std::vector<int>         ctmTileState;
    // The first-steps guide shown while the pack has no rules: block, plain wall, joined wall, tiles.
    std::vector<java::Image> ctmGuidePics;
    std::vector<int>         ctmGuideTiles; // which tile each of ctmGuidePics[3..] is
    bool                     ctmListScroll = false;
    // Painting one of a rule's tiles: the paint mode's 3D view shows the rule's sample build (its path; empty: not).
    std::string              ctmPaintFor;
    bool                     ctmPaintFrame = false; // bring the picked face's tile into view in the to-paint list
    std::string              ctmWizPicsFor;
    bool                     ctmNumbers = false; // tile numbers on the view

    // The methods the wizard offers, in its order.
    static constexpr ctm::Method kWizMethods[] = {ctm::Method::Ctm,    ctm::Method::Compact, ctm::Method::Horizontal, ctm::Method::Vertical,
                                                  ctm::Method::HorizontalVertical, ctm::Method::VerticalHorizontal, ctm::Method::Top,
                                                  ctm::Method::Random, ctm::Method::Repeat, ctm::Method::Fixed, ctm::Method::Overlay};

    char const* methodLabel(ctm::Method m) const {
        auto& t = T();
        switch (m) {
        case ctm::Method::Ctm: return t.mCtm;
        case ctm::Method::Compact: return t.mCompact;
        case ctm::Method::Horizontal: return t.mHorizontal;
        case ctm::Method::Vertical: return t.mVertical;
        case ctm::Method::HorizontalVertical: return t.mHV;
        case ctm::Method::VerticalHorizontal: return t.mVH;
        case ctm::Method::Top: return t.mTop;
        case ctm::Method::Random: return t.mRandom;
        case ctm::Method::Repeat: return t.mRepeat;
        case ctm::Method::Fixed: return t.mFixed;
        case ctm::Method::Overlay: return t.mOverlay;
        case ctm::Method::OverlayCtm: return t.mOverlayCtm;
        case ctm::Method::OverlayRandom: return t.mOverlayRandom;
        case ctm::Method::OverlayRepeat: return t.mOverlayRepeat;
        default: return t.mOverlayFixed;
        }
    }
    char const* methodAbout(ctm::Method m) const {
        auto& t = T();
        switch (m) {
        case ctm::Method::Ctm: return t.dCtm;
        case ctm::Method::Compact: return t.dCompact;
        case ctm::Method::Horizontal: return t.dHorizontal;
        case ctm::Method::Vertical: return t.dVertical;
        case ctm::Method::HorizontalVertical: return t.dHV;
        case ctm::Method::VerticalHorizontal: return t.dVH;
        case ctm::Method::Top: return t.dTop;
        case ctm::Method::Random: return t.dRandom;
        case ctm::Method::Repeat: return t.dRepeat;
        case ctm::Method::Fixed: return t.dFixed;
        default: return t.dOverlay;
        }
    }

    void enterCtm() {
        editCam = preview.camera();
        if (ctmCamSet) preview.setCamera(ctmCam);
        else ctmFrame = true;
        tool = 0, area = -1, ctmDirty = true;
        focusRequests.clear();
    }
    void leaveCtm() {
        ctmCam    = preview.camera();
        ctmCamSet = true;
        preview.setCamera(editCam);
        viewDirty = true; // and the block again
    }

    // A 3 x 3 picture of a face's neighbours: the middle is the block, lit squares the neighbours it
    // joins with (green: the same block; orange: another block an overlay lies against). A corner
    // shows only where it matters (both sides beside it join), else it is left out.
    void maskIcon(ImDrawList* dl, ImVec2 at, float size, int mask, int kind) {
        float const c = size / 3, g = std::max(1.f, size / 18);
        static constexpr uint8_t bits[3][3] = {{ctm::UpLeft, ctm::Up, ctm::UpRight}, {ctm::Left, 0, ctm::Right}, {ctm::DownLeft, ctm::Down, ctm::DownRight}};
        ImU32 const on = kind == 2 ? ore::color::rgb(0xF0A030) : ore::color::rgb(0x5CC85C);
        dl->AddRectFilled(at, {at.x + size, at.y + size}, ore::color::rgb(0x000000, 120), ore::s(2));
        for (int r = 0; r < 3; ++r)
            for (int q = 0; q < 3; ++q) {
                ImVec2 const p0{at.x + float(q) * c + g, at.y + float(r) * c + g}, p1{at.x + float(q + 1) * c - g, at.y + float(r + 1) * c - g};
                uint8_t const b = bits[r][q];
                if (!b) {
                    dl->AddRectFilled(p0, p1, ore::color::rgb(0xFFFFFF, 220)); // the block itself
                    continue;
                }
                bool const corner = r != 1 && q != 1;
                if (corner && kind != 2) { // matters only where both sides beside it join
                    uint8_t const side1 = r == 0 ? ctm::Up : ctm::Down, side2 = q == 0 ? ctm::Left : ctm::Right;
                    if (!((mask & side1) && (mask & side2))) continue;
                }
                if (mask >= 0 && (mask & b)) dl->AddRectFilled(p0, p1, on);
                else dl->AddRect(p0, p1, ore::color::rgb(0xFFFFFF, 70));
            }
    }

    // Wrapped text that keeps to the wrap position set around it (ore::textWrapped wraps at the window's edge).
    static void wrapText(char const* text, ImU32 color = ore::color::Text) {
        fonts::note(text);
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(color));
        ImGui::TextUnformatted(text);
        ImGui::PopStyleColor();
    }

    // The chosen row of a wizard's list: lighter, with a green edge (a Selectable's own highlight barely shows in dialogs).
    static void chosenMark(ImDrawList* dl, ImVec2 p0, ImVec2 p1) {
        dl->AddRectFilled(p0, p1, ore::color::rgb(0xFFFFFF, 34));
        dl->AddRectFilled(p0, {p0.x + ore::s(3), p1.y}, ore::color::GreenEdge);
    }

    void buildCtmLayout(ImGuiID dock, ImVec2 size) {
        ImGui::DockBuilderRemoveNode(dock);
        ImGui::DockBuilderAddNode(dock, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dock, size);
        ImGuiID       centre = dock;
        ImGuiID const left   = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Left, 0.22f, nullptr, &centre);
        ImGuiID const right  = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Right, 0.34f, nullptr, &centre);
        ImGui::DockBuilderDockWindow(kCmRules, left);
        ImGui::DockBuilderDockWindow(kCmView, centre);
        ImGui::DockBuilderDockWindow(kCmRule, right);
        ImGui::DockBuilderFinish(dock);
    }

    // The texture a block shows on its side, "" when none is found (found the way the block icons are drawn).
    // A block's side as the game shows it: its side pictures over each other, tinted (grass, leaves...).
    std::map<std::string, java::Image> ctmSides;
    java::Image const& blockSide(std::string const& block) {
        if (auto it = ctmSides.find(block); it != ctmSides.end()) return it->second;
        java::Image& out      = ctmSides[block];
        auto const&  defaults = statesOf(block).defaults;
        Drawn        d;
        if (auto t = src.readBlockstate(block))
            if (auto bst = Blockstate::parse(*t)) d = drawPlacements(src, store, bst->placementsFor(defaults), block, defaults);
        if (d.quads.empty())
            if (auto shape = shapeOf(block, defaults)) d = drawPlacements(src, store, shape->placements, block, defaults);
        if (d.quads.empty()) d = drawBedrockCube(game.get(), store, block);
        for (size_t i = 0; i < d.quads.size() && i < d.textures.size(); ++i) {
            if (d.quads[i].dir != 2 || d.textures[i].empty()) continue;
            java::Image const& img = store.get(d.textures[i]).image;
            if (img.empty()) continue;
            int const      w = img.width, h = std::min(img.width, img.height);
            uint32_t const tint = d.quads[i].tint;
            if (out.empty()) out.width = w, out.height = h, out.pixels.assign(size_t(w) * size_t(h), 0);
            for (int y = 0; y < out.height; ++y)
                for (int x = 0; x < out.width; ++x) {
                    uint32_t p = img.at(x * w / out.width, y * h / out.height);
                    uint32_t const a = p >> 24;
                    if (!a) continue;
                    auto ch = [&](int sh, int tsh) { return ((p >> sh) & 0xFF) * ((tint >> tsh) & 0xFF) / 255; };
                    p = (a << 24) | (ch(16, 0) << 16) | (ch(8, 8) << 8) | ch(0, 16);
                    uint32_t& o = out.pixels[size_t(y) * size_t(out.width) + size_t(x)];
                    if (a == 255 || !o) o = p;
                    else {
                        auto mix = [&](int sh) { return (((p >> sh) & 0xFF) * a + ((o >> sh) & 0xFF) * (255 - a)) / 255; };
                        o = (o & 0xFF000000u) | (mix(16) << 16) | (mix(8) << 8) | mix(0);
                    }
                }
        }
        return out;
    }

    std::string blockTexture(std::string const& block) {
        std::string const plain = "block/" + block;
        if (!store.get(plain).image.empty()) return plain;
        auto const& defaults = statesOf(block).defaults;
        Drawn       d;
        if (auto t = src.readBlockstate(block))
            if (auto bst = Blockstate::parse(*t)) d = drawPlacements(src, store, bst->placementsFor(defaults), block, defaults);
        if (d.quads.empty())
            if (auto shape = shapeOf(block, defaults)) d = drawPlacements(src, store, shape->placements, block, defaults);
        if (d.quads.empty()) d = drawBedrockCube(game.get(), store, block);
        std::string first;
        for (size_t i = 0; i < d.quads.size() && i < d.textures.size(); ++i) {
            if (d.textures[i].empty() || store.get(d.textures[i]).image.empty()) continue;
            if (d.quads[i].dir == 2) return d.textures[i]; // north: a side
            if (first.empty()) first = d.textures[i];
        }
        return first;
    }
    // The picture a rule changes: its first texture, or its first block's.
    std::string ctmBaseName(ctm::Rule const& r) {
        if (!r.matchTiles.empty()) {
            std::string n = normalName(r.matchTiles[0]);
            if (n.find('/') == std::string::npos) n = "block/" + n;
            return n;
        }
        if (!r.matchBlocks.empty()) return blockTexture(r.matchBlocks[0].name);
        return {};
    }

    // A rule's changes that are not in its file yet, kept while another rule is looked at or the pack is read again.
    struct RuleDraft {
        std::string text; // the whole file as it would be saved
        std::string from; // the file's text it was made from
    };
    std::map<std::string, RuleDraft> ctmDrafts, citDrafts;
    void keepCtmDraft() {
        if (ctmFormFor.empty()) return;
        for (auto const& f : ctmRules)
            if (f.path == ctmFormFor) {
                if (std::string text = ctmChanged(f); !text.empty()) ctmDrafts[f.path] = {std::move(text), ctmFormText};
                else ctmDrafts.erase(f.path);
            }
        ctmFormFor.clear();
    }
    // Every rule's changes, as the files would be written.
    std::vector<std::pair<std::string, std::string>> ruleChanges() const {
        std::vector<std::pair<std::string, std::string>> out;
        for (bool ctm : {true, false}) {
            for (auto const& [path, d] : ctm ? ctmDrafts : citDrafts)
                if (path != (ctm ? ctmFormFor : citFormFor)) out.emplace_back(path, d.text);
            if (std::string text = ctm ? ctmUnsaved() : citUnsaved(); !text.empty()) out.emplace_back(ctm ? ctmFormFor : citFormFor, std::move(text));
        }
        return out;
    }
    bool ctmHasChanges(std::string const& path) const { return path == ctmFormFor ? !ctmUnsaved().empty() : ctmDrafts.contains(path); }
    bool citHasChanges(std::string const& path) const { return path == citFormFor ? !citUnsaved().empty() : citDrafts.contains(path); }

    void loadCtmRules() {
        keepCtmDraft();
        ctmLoaded = true;
        ctmSides.clear();
        ctmTileStateFor.clear();
        ctmDirty  = true;
        std::string const keep = !ctmSelectAfter.empty() ? std::exchange(ctmSelectAfter, {})
                               : ctmSel >= 0 && size_t(ctmSel) < ctmRules.size() ? ctmRules[size_t(ctmSel)].path
                                                                                    : std::string{};
        ctmRules = pack && pack->assets ? ctmkit::loadRules(*pack->assets) : std::vector<ctmkit::RuleFile>{};
        ctmSel   = ctmRules.empty() ? -1 : 0;
        for (size_t i = 0; i < ctmRules.size(); ++i)
            if (ctmRules[i].path == keep) ctmSel = int(i);
        ctmFormFor.clear();
        ctmPick = -1;
    }

    ctmkit::RuleFile const* ctmRule() const { return ctmSel >= 0 && size_t(ctmSel) < ctmRules.size() ? &ctmRules[size_t(ctmSel)] : nullptr; }

    // The tile names of a rule, as the store and the painter name pictures ("" where it has none).
    std::vector<std::string> ctmTileNames(ctm::Rule const& r) const {
        std::vector<std::string> out;
        for (auto const& tl : r.tiles) out.push_back(tl.kind == ctm::Tile::Kind::Image ? ctmkit::tileName(tl.path) : std::string{});
        return out;
    }

    void rebuildCtmView() {
        ctmDirty = false;
        ctmSample = {};
        auto const* f = ctmRule();
        if (f && f->rule) {
            std::vector<java::Image const*> tiles;
            for (auto const& n : ctmTileNames(*f->rule)) {
                java::Image const* img = n.empty() ? nullptr : &store.get(n).image;
                tiles.push_back(img && !img->empty() ? img : nullptr);
            }
            std::string const  baseName = ctmBaseName(*f->rule);
            java::Image const* base     = baseName.empty() ? nullptr : &store.get(baseName).image;
            if (base && base->empty()) base = nullptr;
            java::Image const* other = f->rule->connectBlocks.empty() ? nullptr : &blockSide(f->rule->connectBlocks[0].name);
            if (!other || other->empty()) other = &store.get("block/stone").image;
            ctmSample = ctmkit::buildSample(*f->rule, tiles, base, other->empty() ? nullptr : other, ctmkit::Shape(ctmShape));
        }
        preview.setQuads(ctmSample.quads);
        if (ctmFrame) preview.frame(ctmSample.min, ctmSample.max), ctmFrame = false;
        if (ctmPick < 0 || size_t(ctmPick) >= ctmSample.quads.size()) ctmPick = -1;
    }

    void ctmPanels() {
        auto& t = T();
        focusRequests.clear();
        if (!ctmLoaded) loadCtmRules();
        auto title = [](char const* name, char const* id) {
            fonts::note(name);
            return std::string(name) + id;
        };
        if (ImGui::Begin(title(t.ctmRules, kCmRules).c_str())) ctmRulesPanel();
        ImGui::End();
        if (ImGui::Begin(title(t.preview, kCmView).c_str(), nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
            ctmViewPanel();
        ImGui::End();
        if (ImGui::Begin(title(t.ctmSettings, kCmRule).c_str())) ctmRulePanel();
        ImGui::End();
        ctmWizard();
        ctmAskDialogs();
    }

    void ctmRulesPanel() {
        auto& t = T();
        if (ore::button("##ctmadd", t.ctmAdd, ore::Variant::Primary, {ImGui::GetContentRegionAvail().x, 0}, !editable())) startCtmWizard();
        if (!editable() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ore::tooltip(t.readOnlyPack);
        ore::searchField("##ctmsearch", ctmSearch, sizeof(ctmSearch), t.search, ImGui::GetContentRegionAvail().x);
        ImGui::BeginChild("##ctmlist");
        if (ctmRules.empty()) ore::textWrapped(t.ctmNone, ore::color::TextDim);
        std::string const needle = ctmSearch;
        for (size_t i = 0; i < ctmRules.size(); ++i) {
            auto const&       f    = ctmRules[i];
            std::string const name = f.path.substr(std::string(ctmkit::kDir).size());
            std::string       what;
            if (f.rule) {
                for (auto const& b : f.rule->matchBlocks) what += (what.empty() ? "" : " ") + b.name;
                for (auto const& m : f.rule->matchTiles) what += (what.empty() ? "" : " ") + m;
            }
            if (!needle.empty() && !containsNoCase(name, needle) && !containsNoCase(what, needle)) continue;
            ImGui::PushID(int(i));
            ImVec2 const at = ImGui::GetCursorScreenPos();
            if (ImGui::Selectable("##rule", ctmSel == int(i), 0, {0, ore::s(40)}) && ctmSel != int(i)) {
                ctmSel = int(i), ctmDirty = true, ctmPick = -1;
            }
            auto*       dl = ImGui::GetWindowDrawList();
            float const th = ore::s(32);
            if (f.rule) {
                java::Image const* img = nullptr;
                for (auto const& n : ctmTileNames(*f.rule))
                    if (!n.empty() && !store.get(n).image.empty()) {
                        img = &store.get(n).image;
                        break;
                    }
                if (img) {
                    Preview3D::pixelArt(dl, true);
                    float const v = img->height > img->width ? float(img->width) / float(img->height) : 1.f;
                    dl->AddImage(preview.texture(img), {at.x + ore::s(4), at.y + ore::s(4)}, {at.x + ore::s(4) + th, at.y + ore::s(4) + th}, {0, 0}, {1, v});
                    Preview3D::pixelArt(dl, false);
                }
            }
            float const x = at.x + th + ore::s(12);
            fonts::note(name);
            dl->AddText({x, at.y + ore::s(3)}, ore::color::Text, (name + (ctmHasChanges(f.path) ? " *" : "")).c_str());
            std::string sub = f.rule ? std::string(methodLabel(f.rule->method)) + (what.empty() ? "" : " · " + what) : std::string(t.ctmBroken);
            fonts::note(sub);
            ImU32 const subColor = !f.rule ? ore::color::Red : !f.rule->warnings.empty() ? ore::color::Yellow : ore::color::TextDim;
            ImGui::PushClipRect({x, at.y}, {at.x + ImGui::GetContentRegionAvail().x, at.y + ore::s(40)}, true);
            dl->AddText({x, at.y + ore::s(21)}, subColor, sub.c_str());
            ImGui::PopClipRect();
            ImGui::PopID();
        }
        ImGui::EndChild();
    }

    // While the pack has no rules: what connected textures are and the three steps to one, with pictures.
    void ctmGuide() {
        auto& t = T();
        if (ctmGuidePics.empty()) {
            java::Image base = store.get("block/glass").image;
            if (base.empty()) base = store.get("block/stone_bricks").image;
            if (!base.empty()) {
                auto const tiles = ctmkit::makeTiles(ctm::Method::Ctm, base, 1, 47);
                ctmGuidePics.push_back(base);
                ctmGuidePics.push_back(ctmkit::wallPicture(ctm::Method::Fixed, {base}, base, {}, 16, 1, 1));
                ctmGuidePics.push_back(ctmkit::wallPicture(ctm::Method::Ctm, tiles, base, {}, 16, 1, 1));
                ctmGuideTiles.clear();
                for (int want : {0, ctm::Left | ctm::Right, ctm::Up | ctm::Down | ctm::Right, 0xFF})
                    for (int i = 0; i < 47; ++i)
                        if (ctmkit::tileMask(ctm::Method::Ctm, i) == want) {
                            ctmGuidePics.push_back(tiles[size_t(i)]), ctmGuideTiles.push_back(i);
                            break;
                        }
                for (auto& p : ctmGuidePics) preview.refresh(&p);
            }
        }
        float const w   = std::min(ImGui::GetContentRegionAvail().x, ore::s(760));
        float const pad = std::max(0.f, (ImGui::GetContentRegionAvail().x - w) / 2);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + pad);
        ImGui::BeginGroup();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
        ore::text(t.ctmGuideTitle, ore::color::Text, fonts::title());
        wrapText(t.ctmGuideIntro, ore::color::TextDim);
        auto pic = [&](size_t k, float size) {
            if (k < ctmGuidePics.size()) image(&ctmGuidePics[k], size);
            else ImGui::Dummy({size, size});
        };
        float const big = ore::s(110), tiny = ore::s(48);
        // Before and after.
        ImGui::Spacing();
        ImGui::BeginGroup();
        pic(1, big);
        ore::text(t.ctmGuideBefore, ore::color::TextDim);
        ImGui::EndGroup();
        ImGui::SameLine(0, ore::s(16));
        ImGui::BeginGroup();
        ImGui::Dummy({0, big / 2 - ImGui::GetTextLineHeight()});
        ore::text("→", ore::color::TextDim, fonts::title());
        ImGui::EndGroup();
        ImGui::SameLine(0, ore::s(16));
        ImGui::BeginGroup();
        pic(2, big);
        ore::text(t.ctmGuideAfter, ore::color::TextDim);
        ImGui::EndGroup();
        // The steps.
        auto step = [&](char const* title, char const* about, auto&& picture) {
            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();
            ore::text(title, ore::color::Text, fonts::bold());
            wrapText(about, ore::color::TextDim);
            picture();
        };
        step(t.ctmGuideStep1, t.ctmGuideStep1About, [&] { pic(0, tiny); });
        step(t.ctmGuideStep2, t.ctmGuideStep2About, [] {});
        step(t.ctmGuideStep3, t.ctmGuideStep3About, [&] {
            for (size_t k = 0; k < ctmGuideTiles.size(); ++k) {
                if (k) ImGui::SameLine(0, ore::s(18));
                ImGui::BeginGroup();
                pic(3 + k, tiny);
                ImVec2 const m0 = ImGui::GetCursorScreenPos();
                maskIcon(ImGui::GetWindowDrawList(), {m0.x + tiny * 0.15f, m0.y}, tiny * 0.7f, ctmkit::tileMask(ctm::Method::Ctm, ctmGuideTiles[k]), 1);
                ImGui::Dummy({tiny, tiny * 0.7f});
                ImGui::EndGroup();
                if (ImGui::IsItemHovered()) {
                    std::string const tip = tileWhere(ctm::Method::Ctm, ctmGuideTiles[k], 47);
                    fonts::note(tip);
                    ore::tooltip(tip.c_str());
                }
            }
            ImGui::SameLine(0, ore::s(18));
            ore::text(t.ctmGuideMore, ore::color::TextDim);
        });
        ImGui::Spacing();
        ImGui::Spacing();
        ImGui::BeginDisabled(!editable());
        if (ore::button("##ctmguidenew", t.ctmAdd, ore::Variant::Primary)) startCtmWizard();
        ImGui::EndDisabled();
        if (!editable()) wrapText(t.needFolderPack, ore::color::Yellow);
        ImGui::PopTextWrapPos();
        ImGui::EndGroup();
    }

    void ctmViewPanel() {
        auto& t = T();
        if (ctmRules.empty()) {
            ImGui::BeginChild("##ctmguide", {0, 0});
            ctmGuide();
            ImGui::EndChild();
            return;
        }
        // The sample build.
        int shape = ctmShape;
        if (segmented("ctmshape", {t.ctmShapeWall, t.ctmShapeFloor, t.ctmShapePillar, t.ctmShapeCube, t.ctmShapeRow}, shape)) ctmShape = shape, ctmDirty = true, ctmFrame = true, ctmPick = -1;
        ImGui::SameLine(0, ore::s(16));
        ImGui::Checkbox(t.ctmShowNumbers, &ctmNumbers);
        ImVec2 size = ImGui::GetContentRegionAvail();
        float const infoH = ore::s(100);
        size.y -= infoH;
        if (size.x < 32 || size.y < 32) return;
        if (ctmDirty) rebuildCtmView();
        // A floor of whole blocks under the whole build; no one-block frame (the build is at true size).
        int reach = 0;
        for (int i : {0, 2}) reach = std::max({reach, int(std::abs(ctmSample.min[size_t(i)])), int(std::abs(ctmSample.max[size_t(i)] - 1))});
        Preview3D::Options opts{settings.background, settings.grid, false, settings.sensitivity, settings.invertX, settings.invertY, false, 2 * reach + 3};
        preview.setLighting({}), preview.setMaps({}), preview.setBox(false);
        preview.setOptions(opts);
        ImVec2 const      at  = ImGui::GetCursorScreenPos();
        ImTextureID const tex = preview.render(int(size.x), int(size.y));
        ImGui::InvisibleButton("##ctmview", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
        auto* dl = ImGui::GetWindowDrawList();
        dl->AddImage(tex, at, {at.x + size.x, at.y + size.y});
        dl->AddRect(at, {at.x + size.x, at.y + size.y}, ore::color::Outline, 0, 0, ore::s(2));
        ImGuiIO& io = ImGui::GetIO();
        if (ImGui::IsItemActivated()) dragging = false;
        if (ImGui::IsItemActive()) {
            if ((ImGui::IsMouseDragging(ImGuiMouseButton_Left, ore::s(3)) && !io.KeyShift) || ImGui::IsMouseDragging(ImGuiMouseButton_Right, ore::s(2)))
                dragging = true, preview.orbit(io.MouseDelta.x, io.MouseDelta.y);
            else if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0) || (io.KeyShift && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0)))
                dragging = true, preview.pan(io.MouseDelta.x, io.MouseDelta.y);
        }
        if (ImGui::IsItemHovered() && io.MouseWheel != 0) preview.zoom(io.MouseWheel);
        auto pickAt = [&](float x, float y) {
            auto const hit = preview.pickAt(x, y, false);
            ctmPick        = hit.quad >= 0 && size_t(hit.quad) < ctmSample.quads.size() ? hit.quad : -1;
            ctmListScroll  = ctmPick >= 0;
        };
        if (ImGui::IsItemDeactivated() && !dragging && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) pickAt(io.MousePos.x - at.x, io.MousePos.y - at.y);
        if (testPick) pickAt(testPick->x * size.x, testPick->y * size.y), testPick.reset();
        // Each face's tile number where the face looks at the camera (a compact face: one per quarter).
        if (ctmNumbers && !ctmSample.quads.empty()) {
            ImGui::PushClipRect(at, {at.x + size.x, at.y + size.y}, true);
            std::map<std::pair<std::array<int, 3>, int>, std::string> overlayLabels;
            std::map<std::pair<std::array<int, 3>, int>, ImVec2>      overlayAt;
            for (size_t i = 0; i < ctmSample.quads.size(); ++i) {
                if (ctmSample.tile[i] < 0) continue;
                auto const& q = ctmSample.quads[i];
                ImVec2      sp[4];
                bool        ok = true;
                for (size_t k = 0; k < 4; ++k) ok = preview.project(q.p[k * 3], q.p[k * 3 + 1], q.p[k * 3 + 2], sp[k]) && ok;
                if (!ok) continue;
                float area = 0;
                for (int k = 0; k < 4; ++k) area += sp[k].x * sp[(k + 1) % 4].y - sp[(k + 1) % 4].x * sp[k].y;
                if (area <= 0) continue; // turned away
                ImVec2 const mid{at.x + (sp[0].x + sp[1].x + sp[2].x + sp[3].x) / 4, at.y + (sp[0].y + sp[1].y + sp[2].y + sp[3].y) / 4};
                std::string const n = std::to_string(ctmSample.tile[i]);
                if (ctmkit::isOverlay(ctmRule() && ctmRule()->rule ? ctmRule()->rule->method : ctm::Method::Ctm)) { // several on one face: one label
                    auto const key = std::make_pair(ctmSample.cell[i], ctmSample.face[i]);
                    overlayLabels[key] += (overlayLabels[key].empty() ? "" : ",") + n;
                    overlayAt[key] = mid;
                    continue;
                }
                ImVec2 const ts = ImGui::CalcTextSize(n.c_str());
                dl->AddRectFilled({mid.x - ts.x / 2 - ore::s(3), mid.y - ts.y / 2 - ore::s(1)}, {mid.x + ts.x / 2 + ore::s(3), mid.y + ts.y / 2 + ore::s(1)}, ore::color::rgb(0x000000, 170), ore::s(3));
                dl->AddText({mid.x - ts.x / 2, mid.y - ts.y / 2}, IM_COL32(255, 255, 255, 235), n.c_str());
            }
            for (auto const& [key, n] : overlayLabels) {
                ImVec2 const mid = overlayAt[key], ts = ImGui::CalcTextSize(n.c_str());
                dl->AddRectFilled({mid.x - ts.x / 2 - ore::s(3), mid.y - ts.y / 2 - ore::s(1)}, {mid.x + ts.x / 2 + ore::s(3), mid.y + ts.y / 2 + ore::s(1)}, ore::color::rgb(0x000000, 170), ore::s(3));
                dl->AddText({mid.x - ts.x / 2, mid.y - ts.y / 2}, ore::color::rgb(0xF0A030), n.c_str());
            }
            ImGui::PopClipRect();
        }
        // The picked face, whole (a compact face is four quarters; an overlay lies over the block's own picture).
        if (ctmPick >= 0) {
            float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
            for (size_t i = 0; i < ctmSample.quads.size(); ++i)
                if (ctmSample.cell[i] == ctmSample.cell[size_t(ctmPick)] && ctmSample.face[i] == ctmSample.face[size_t(ctmPick)])
                    for (size_t k = 0; k < 4; ++k)
                        for (size_t a = 0; a < 3; ++a)
                            lo[a] = std::min(lo[a], ctmSample.quads[i].p[k * 3 + a]), hi[a] = std::max(hi[a], ctmSample.quads[i].p[k * 3 + a]);
            int const flat = ctmSample.face[size_t(ctmPick)] / 2; // 0: y (down/up), 1: z (north/south), 2: x (west/east)
            int const n    = flat == 0 ? 1 : flat == 1 ? 2 : 0, a = n == 0 ? 1 : 0, b = n == 2 ? 1 : 2;
            float const ua[4] = {lo[a], hi[a], hi[a], lo[a]}, ub[4] = {lo[b], lo[b], hi[b], hi[b]};
            ImVec2 pts[4];
            bool   ok = true;
            for (int k = 0; k < 4; ++k) {
                float p3[3];
                p3[n] = (lo[n] + hi[n]) / 2, p3[a] = ua[k], p3[b] = ub[k];
                ImVec2 sp;
                ok = preview.project(p3[0], p3[1], p3[2], sp) && ok;
                pts[k] = {at.x + sp.x, at.y + sp.y};
            }
            if (ok) {
                ImGui::PushClipRect(at, {at.x + size.x, at.y + size.y}, true);
                dl->AddPolyline(pts, 4, ore::color::Yellow, ImDrawFlags_Closed, ore::s(2));
                ImGui::PopClipRect();
            }
        }
        // Double-click: paint the tile.
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && ctmPick >= 0) paintCtmTile(ctmSample.tile[size_t(ctmPick)]);
        char const* overlay = !ctmRule() ? (ctmRules.empty() ? t.ctmNone : t.ctmPickRule) : !ctmRule()->rule ? t.ctmBroken : ctmSample.quads.empty() ? t.nothingVisible : nullptr;
        if (overlay) {
            ImGui::PushClipRect(at, {at.x + size.x, at.y + size.y}, true);
            ImVec2 const ts = ImGui::CalcTextSize(overlay, nullptr, false, size.x - ore::s(24));
            dl->AddText(nullptr, 0, {at.x + std::max(ore::s(12), (size.x - ts.x) / 2), at.y + ore::s(16)}, ore::color::TextDim, overlay, nullptr, size.x - ore::s(24));
            ImGui::PopClipRect();
        }
        // What the picked face shows.
        ImGui::Dummy({0, ore::s(2)});
        if (ctmPick >= 0) {
            auto const* f = ctmRule();
            // Every tile on the picked face (an overlay lays its tiles over the block's own texture).
            std::vector<int> onFace;
            for (size_t i = 0; i < ctmSample.quads.size(); ++i)
                if (ctmSample.cell[i] == ctmSample.cell[size_t(ctmPick)] && ctmSample.face[i] == ctmSample.face[size_t(ctmPick)] && ctmSample.tile[i] >= 0
                    && std::find(onFace.begin(), onFace.end(), ctmSample.tile[i]) == onFace.end())
                    onFace.push_back(ctmSample.tile[i]);
            // The clicked quarter's or overlay's tile is the one to paint.
            int const tile = ctmSample.tile[size_t(ctmPick)] >= 0 ? ctmSample.tile[size_t(ctmPick)] : onFace.empty() ? -1 : onFace.back();
            std::vector<int> quarters; // a compact face drawn in four: top left, top right, bottom left, bottom right
            if (f && f->rule && f->rule->method == ctm::Method::Compact)
                for (size_t i = 0; i < ctmSample.quads.size(); ++i)
                    if (ctmSample.cell[i] == ctmSample.cell[size_t(ctmPick)] && ctmSample.face[i] == ctmSample.face[size_t(ctmPick)]) quarters.push_back(ctmSample.tile[i]);
            std::string line;
            if (ctmSample.maskKind[size_t(ctmPick)] == 3) line = t.ctmOtherBlockCell;
            else if (onFace.empty()) line = t.ctmOwnTexture;
            else if (quarters.size() == 4) line = tr(t.ctmQuarters, quarters[0], quarters[1], quarters[2], quarters[3]);
            else {
                auto const names = f && f->rule ? ctmTileNames(*f->rule) : std::vector<std::string>{};
                for (int tl : onFace) {
                    bool const has = size_t(tl) < names.size() && !names[size_t(tl)].empty() && !store.get(names[size_t(tl)]).image.empty();
                    line += (line.empty() ? "" : " · ") + tr(has ? t.ctmTileOf : t.ctmMissingTile, tl);
                }
                if (onFace.size() == 1 && size_t(tile) < names.size() && !names[size_t(tile)].empty()) line += "  " + names[size_t(tile)];
            }
            // Pictures: the neighbours the tile was chosen by, and the face as drawn (its quarters numbered).
            float const pic   = ore::s(60);
            ImVec2 const p0   = ImGui::GetCursorScreenPos();
            auto*        idl  = ImGui::GetWindowDrawList();
            int const    kind = ctmSample.maskKind[size_t(ctmPick)] == 3 ? 0 : ctmSample.maskKind[size_t(ctmPick)];
            if (kind) maskIcon(idl, p0, pic, ctmSample.mask[size_t(ctmPick)], kind);
            ImVec2 const f0{p0.x + (kind ? pic + ore::s(10) : 0), p0.y};
            idl->AddRectFilled(f0, {f0.x + pic, f0.y + pic}, ore::color::Inset);
            Preview3D::pixelArt(idl, true);
            std::vector<std::pair<float, float>> labelAt;
            for (size_t i = 0; i < ctmSample.quads.size(); ++i) {
                if (ctmSample.cell[i] != ctmSample.cell[size_t(ctmPick)] || ctmSample.face[i] != ctmSample.face[size_t(ctmPick)]) continue;
                auto const& q = ctmSample.quads[i];
                float const u0 = q.uv[0], v0 = q.uv[1], u1 = q.uv[4], v1 = q.uv[5];
                java::Image const* img = q.tex;
                float const vs = img && img->height > img->width && img->width > 0 ? float(img->width) / float(img->height) : 1.f;
                idl->AddImage(preview.texture(img), {f0.x + u0 * pic, f0.y + v0 * pic}, {f0.x + u1 * pic, f0.y + v1 * pic}, {u0, v0 * vs}, {u1, v1 * vs});
                if (quarters.size() == 4 && ctmSample.tile[i] >= 0) {
                    std::string const n = std::to_string(ctmSample.tile[i]);
                    ImVec2 const      c{f0.x + (u0 + u1) / 2 * pic, f0.y + (v0 + v1) / 2 * pic}, ts = ImGui::CalcTextSize(n.c_str());
                    idl->AddRectFilled({c.x - ts.x / 2 - 2, c.y - ts.y / 2}, {c.x + ts.x / 2 + 2, c.y + ts.y / 2}, ore::color::rgb(0x000000, 170), 2);
                    idl->AddText({c.x - ts.x / 2, c.y - ts.y / 2}, IM_COL32(255, 255, 255, 235), n.c_str());
                }
            }
            Preview3D::pixelArt(idl, false);
            if (quarters.size() == 4) { // the quarter lines
                idl->AddLine({f0.x + pic / 2, f0.y}, {f0.x + pic / 2, f0.y + pic}, ore::color::rgb(0xFFFFFF, 140));
                idl->AddLine({f0.x, f0.y + pic / 2}, {f0.x + pic, f0.y + pic / 2}, ore::color::rgb(0xFFFFFF, 140));
            }
            ImGui::Dummy({f0.x - p0.x + pic, pic});
            if (kind && ImGui::IsMouseHoveringRect(p0, {p0.x + pic, p0.y + pic})) ore::tooltip(kind == 2 ? t.ctmNeighboursOther : t.ctmNeighboursSame);
            ImGui::SameLine(0, ore::s(12));
            ImGui::BeginGroup();
            fonts::note(line);
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::max(ore::s(120), ImGui::GetContentRegionAvail().x));
            wrapText(line.c_str(), ore::color::Text);
            ImGui::PopTextWrapPos();
            if (kind) ore::text(kind == 2 ? t.ctmNeighboursOtherShort : t.ctmNeighboursSameShort, ore::color::TextDim);
            if (tile >= 0 && ore::button("##ctmpaint", t.ctmPaintTile, ore::Variant::Dark, {0, 0}, !editable())) paintCtmTile(tile);
            ImGui::EndGroup();
        } else ore::text(t.ctmClickFace, ore::color::TextDim);
    }

    // Opens a tile in the painter (paint mode), making it from the block's texture when it has no file yet.
    void paintCtmTile(int tile) {
        auto const* f = ctmRule();
        if (tile < 0 || !f || !f->rule || !editable()) return;
        auto const names = ctmTileNames(*f->rule);
        if (size_t(tile) >= names.size() || names[size_t(tile)].empty()) return;
        std::string const name = names[size_t(tile)];
        if (store.get(name).image.empty()) {
            std::string const base = ctmBaseName(*f->rule);
            auto made = base.empty() ? std::vector<java::Image>{}
                                     : ctmkit::makeTiles(f->rule->method, store.get(base).image, 1, int(f->rule->tiles.size()));
            if (size_t(tile) < made.size()) store.put(name, std::move(made[size_t(tile)]), TextureStore::New);
        }
        ctmPaintFor = f->path, ctmPaintFrame = true, viewDirty = true;
        openPainter(name);
        setMode(2);
    }

    // The paint mode's view while one of the chosen rule's tiles is on the canvas: the sample build,
    // each face known by its tile's picture (so painting on it paints that tile). False: not that case.
    bool ctmPaintView(Drawn& out) {
        if (ctmPaintFor.empty()) return false;
        auto const* f = ctmRule();
        if (!f || !f->rule || f->path != ctmPaintFor || !painter.isOpen()) return ctmPaintFor.clear(), false;
        auto const names = ctmTileNames(*f->rule);
        if (std::find(names.begin(), names.end(), painter.name()) == names.end()) return ctmPaintFor.clear(), false;
        rebuildCtmView();
        std::string const base = ctmBaseName(*f->rule);
        out = {};
        out.quads = ctmSample.quads;
        for (size_t i = 0; i < ctmSample.quads.size(); ++i) {
            int const tile = ctmSample.tile[i];
            out.textures.push_back(tile >= 0 && size_t(tile) < names.size() ? names[size_t(tile)] : base);
        }
        out.elements.assign(out.quads.size(), -1);
        out.placements.assign(out.quads.size(), -1);
        if (ctmPaintFrame) preview.frame(ctmSample.min, ctmSample.max), ctmPaintFrame = false;
        return true;
    }

    // In words, where a tile is used: the neighbours that join (or, for an overlay, the other blocks beside).
    std::string tileWhere(ctm::Method m, int tile, int count) {
        auto&     t    = T();
        int const mask = ctmkit::tileMask(m, tile);
        if (mask < 0) {
            switch (m) {
            case ctm::Method::Random:
            case ctm::Method::OverlayRandom: return tr(t.ctmWhereRandom, count);
            case ctm::Method::Repeat:
            case ctm::Method::OverlayRepeat: return t.ctmWhereRepeat;
            case ctm::Method::Fixed:
            case ctm::Method::OverlayFixed: return t.ctmWhereFixed;
            case ctm::Method::Top: return t.ctmWhereTopNone;
            default: return t.ctmWhereOther;
            }
        }
        if (m == ctm::Method::Compact && mask == 0xFF) return t.ctmWhereAll;
        if (m == ctm::Method::Compact && mask == (ctm::Up | ctm::Down | ctm::Left | ctm::Right)) return t.ctmWhereInnerCorner;
        static constexpr std::pair<uint8_t, int> sides[4] = {{ctm::Up, 0}, {ctm::Down, 1}, {ctm::Left, 2}, {ctm::Right, 3}};
        char const* names[4] = {t.dirUpShort, t.dirDownShort, t.dirLeftShort, t.dirRightShort};
        std::string joined;
        int         n = 0;
        for (auto [b, i] : sides)
            if (mask & b) joined += (joined.empty() ? "" : t.listSep) + std::string(names[i]), ++n;
        bool const overlay = m == ctm::Method::Overlay;
        std::string out;
        if (overlay) out = tr(t.ctmWhereOverlay, joined);
        else if (n == 0) out = t.ctmWhereAlone;
        else if (n == 4 && m != ctm::Method::Ctm) out = t.ctmWhereAll;
        else out = tr(t.ctmWhereJoined, joined);
        if (m == ctm::Method::Ctm && !overlay) { // corners count where both sides beside them join
            static constexpr std::array<std::array<uint8_t, 3>, 4> corners{{{ctm::UpLeft, ctm::Up, ctm::Left}, {ctm::UpRight, ctm::Up, ctm::Right},
                                                                             {ctm::DownLeft, ctm::Down, ctm::Left}, {ctm::DownRight, ctm::Down, ctm::Right}}};
            char const* cnames[4] = {t.cornerUpLeft, t.cornerUpRight, t.cornerDownLeft, t.cornerDownRight};
            std::string open, closed;
            for (size_t c = 0; c < 4; ++c)
                if ((mask & corners[c][1]) && (mask & corners[c][2]))
                    ((mask & corners[c][0]) ? closed : open) += ((mask & corners[c][0]) ? (closed.empty() ? "" : t.listSep) : (open.empty() ? "" : t.listSep)) + std::string(cnames[c]);
            if (n == 4 && open.empty()) out = t.ctmWhereAll;
            else if (!open.empty()) out += tr(t.ctmWhereCornerOpen, open);
        }
        return out;
    }

    // Which tiles are missing, as Studio cut them, or painted (for the to-paint list).
    void ctmTileStates(ctmkit::RuleFile const& f) {
        if (ctmTileStateFor == f.path) return;
        ctmTileStateFor = f.path;
        auto const names = ctmTileNames(*f.rule);
        ctmTileState.assign(names.size(), 0);
        std::string const base = ctmBaseName(*f.rule);
        java::Image const* bimg = base.empty() ? nullptr : &store.get(base).image;
        std::vector<std::vector<java::Image>> cuts;
        if (bimg && !bimg->empty())
            for (int border : {1, 2, 3, 4}) cuts.push_back(ctmkit::makeTiles(f.rule->method, *bimg, border, int(names.size())));
        for (size_t i = 0; i < names.size(); ++i) {
            java::Image const* img = names[i].empty() ? nullptr : &store.get(names[i]).image;
            if (!img || img->empty()) continue;
            bool same = false;
            for (auto const& c : cuts)
                same |= i < c.size() && c[i].width == img->width && c[i].height == img->height && c[i].pixels == img->pixels;
            ctmTileState[i] = same ? 1 : 2;
        }
    }

    // The rule's tiles one per row: picture, where it is used, whether it was painted; a click paints it.
    void ctmTileList(ctmkit::RuleFile const& f, bool ro) {
        auto& t = T();
        auto& r = *f.rule;
        ctmTileStates(f);
        auto const names = ctmTileNames(r);
        int        painted = 0, missing = 0;
        for (int st : ctmTileState) painted += st == 2, missing += st == 0;
        ore::text(tr(t.ctmToPaint, painted, names.size()).c_str(), ore::color::Text, fonts::bold());
        hintMark(t.ctmToPaintHint, true, "ctm");
        ore::textWrapped(ctmkit::isOverlay(r.method) ? t.ctmToPaintAboutOverlay : t.ctmToPaintAbout, ore::color::TextDim);
        float const th = ore::s(40);
        float const h  = std::min((th + ore::s(14)) * float(names.size()) + ore::s(8), ore::s(360));
        ImGui::BeginChild("##ctmtiles", {0, h}, ImGuiChildFlags_Borders);
        for (size_t i = 0; i < names.size(); ++i) {
            ImGui::PushID(int(i));
            ImVec2 const p0  = ImGui::GetCursorScreenPos();
            float const  w   = ImGui::GetContentRegionAvail().x;
            bool const   hasMask = ctmkit::tileMask(r.method, int(i)) >= 0;
            float const  textX   = ore::s(6) + th + ore::s(8) + (hasMask ? th : 0);
            std::string const where = tileWhere(r.method, int(i), int(names.size()));
            fonts::note(where);
            float const textW = std::max(ore::s(40), w - textX - ore::s(4));
            float const whereH = ImGui::CalcTextSize(where.c_str(), nullptr, false, textW).y;
            float const rowH   = std::max(th, whereH + ImGui::GetTextLineHeight()) + ore::s(10);
            bool const   cur = ctmPick >= 0 && ctmSample.tile[size_t(ctmPick)] == int(i);
            if (ImGui::Selectable("##row", cur, 0, {w, rowH - ImGui::GetStyle().ItemSpacing.y}) && !ro) paintCtmTile(int(i));
            bool const hovered = ImGui::IsItemHovered();
            if (hovered) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                std::string const tip = names[i].empty() ? std::string(t.ctmMissingTileShort) : names[i] + "\n" + t.clickToPaint;
                fonts::note(tip);
                ore::tooltip(tip.c_str());
            }
            auto* dl = ImGui::GetWindowDrawList();
            if (cur) chosenMark(dl, p0, {p0.x + w, p0.y + rowH - ImGui::GetStyle().ItemSpacing.y});
            java::Image const* img = names[i].empty() ? nullptr : &store.get(names[i]).image;
            if (img && img->empty()) img = nullptr;
            ImVec2 const ip{p0.x + ore::s(6), p0.y + ore::s(2)};
            dl->AddRectFilled(ip, {ip.x + th, ip.y + th}, ore::color::rgb(0x000000, 90));
            if (img) {
                Preview3D::pixelArt(dl, true);
                dl->AddImage(preview.texture(img), ip, {ip.x + th, ip.y + th});
                Preview3D::pixelArt(dl, false);
            }
            std::string const n = std::to_string(i);
            dl->AddText({ip.x + ore::s(2), ip.y + th - ImGui::GetTextLineHeight()}, img ? IM_COL32(255, 255, 255, 220) : ore::color::Red, n.c_str());
            float x = ip.x + th + ore::s(8);
            if (int const mk = ctmkit::tileMask(r.method, int(i)); mk >= 0) {
                maskIcon(dl, {x, ip.y + ore::s(4)}, th - ore::s(8), mk, r.method == ctm::Method::Overlay ? 2 : 1);
                x += th;
            }
            x = p0.x + textX;
            dl->AddText(nullptr, 0, {x, ip.y}, ore::color::Text, where.c_str(), nullptr, textW);
            int const   st  = i < ctmTileState.size() ? ctmTileState[i] : 0;
            char const* sts = st == 0 ? t.ctmTileMissing : st == 1 ? t.ctmTileAuto : t.ctmTilePainted;
            dl->AddText({x, ip.y + whereH}, st == 0 ? ore::color::Red : st == 1 ? ore::color::TextDim : ore::color::GreenEdge, sts);
            if (cur && ctmListScroll) ImGui::SetScrollHereY(0.3f), ctmListScroll = false;
            ImGui::PopID();
        }
        ImGui::EndChild();
        ImGui::BeginDisabled(ro);
        if (missing > 0 && ore::button("##ctmfill", tr(t.ctmFillMissing, missing).c_str(), ore::Variant::Secondary)) makeCtmTiles(false);
        if (ore::button("##ctmremake", t.ctmRemake, ore::Variant::Dark)) ctmRemakeAsk = true;
        ImGui::SameLine();
        if (ore::button("##ctmdel", t.ctmDelete, ore::Variant::Destructive)) ctmDeleteAsk = true;
        ImGui::EndDisabled();
        ImGui::Spacing();
        ImGui::Separator();
    }

    void ctmRulePanel() {
        auto& t = T();
        auto const* f = ctmRule();
        if (!f) {
            ore::textWrapped(ctmRules.empty() ? t.ctmNone : t.ctmPickRule, ore::color::TextDim);
            return;
        }
        if (ctmFormFor != f->path) {
            keepCtmDraft();
            ctmFormFor = f->path;
            ctmRaw = ctmRawSaved = ctmFormText = f->text;
            ctmFileMoved = false;
            if (f->rule) ctmForm = ctmkit::formOf(*f->rule, f->text);
            if (auto it = ctmDrafts.find(f->path); it != ctmDrafts.end()) { // changed before and not saved
                ctmFileMoved = it->second.from != f->text;
                ctmRaw       = it->second.text;
                std::string error;
                // The form takes them when it can say all of them; else they stay in the text.
                if (auto const r = ctm::parse(f->path, ctmRaw, error); r && f->rule) {
                    auto const form = ctmkit::formOf(*r, ctmRaw);
                    if (ctmkit::writeForm(form, f->text) == ctmRaw) ctmForm = form, ctmRaw = f->text;
                }
                ctmDrafts.erase(it);
            }
        }
        std::string const fileName = f->path.substr(std::string(ctmkit::kDir).size());
        fonts::note(fileName);
        ore::text((fileName + (ctmHasChanges(f->path) ? " *" : "")).c_str(), ore::color::Text, fonts::bold());
        if (ctmFileMoved) ore::textWrapped(t.ruleFileMoved, ore::color::Yellow);
        if (!f->rule) ore::textWrapped(tr(t.ctmCannotRead, f->error).c_str(), ore::color::Red);
        else
            for (auto const& w : f->rule->warnings) {
                fonts::note(w);
                ore::textWrapped(w.c_str(), ore::color::Yellow);
            }
        bool const ro = !editable();
        if (f->rule) ctmTileList(*f, ro);
        if (ImGui::BeginTabBar("##ctmtabs")) {
            if (f->rule && ImGui::BeginTabItem(t.ctmFormTab)) {
                ctmFormUi(*f, ro);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(t.ctmRawTab)) {
                ImGui::BeginDisabled(ro);
                if (ore::button("##ctmrawsave", t.save, ore::Variant::Primary, {0, 0}, ctmRaw == ctmRawSaved)) writeCtmFile(f->path, ctmRaw);
                ImGui::SameLine();
                if (ore::button("##ctmrawrevert", t.codeRevert, ore::Variant::Dark, {0, 0}, ctmRaw == ctmRawSaved)) ctmRaw = ctmRawSaved;
                ImGui::EndDisabled();
                ImGuiInputTextFlags flags = ImGuiInputTextFlags_CallbackResize | ImGuiInputTextFlags_AllowTabInput;
                if (ro) flags |= ImGuiInputTextFlags_ReadOnly;
                ImGui::InputTextMultiline("##ctmraw", ctmRaw.data(), ctmRaw.capacity() + 1, ImGui::GetContentRegionAvail(), flags, growString, &ctmRaw);
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
    }

    void ctmFormUi(ctmkit::RuleFile const& f, bool ro) {
        auto& t = T();
        auto& r = *f.rule;
        ImGui::BeginDisabled(ro);
        float const w = ImGui::GetContentRegionAvail().x;
        ImGui::PushItemWidth(w);
        auto textField = [&](char const* label, char const* id, std::string& value, char const* hint = nullptr) {
            ore::text(label, ore::color::TextDim);
            if (hint) hintMark(hint, true, "ctm");
            ImGui::InputText(id, value.data(), value.capacity() + 1, ImGuiInputTextFlags_CallbackResize, growString, &value);
        };
        ore::text(t.ctmMethod, ore::color::TextDim);
        if (ImGui::BeginCombo("##method", methodLabel(ctmForm.method))) {
            for (int m = 0; m <= int(ctm::Method::OverlayFixed); ++m)
                if (ImGui::Selectable(methodLabel(ctm::Method(m)), ctmForm.method == ctm::Method(m))) ctmForm.method = ctm::Method(m);
            ImGui::EndCombo();
        }
        ore::textWrapped(methodAbout(ctmForm.method), ore::color::TextDim);
        textField(t.ctmTiles, "##tiles", ctmForm.tiles, t.ctmTilesHint);
        textField(t.ctmMatchBlocks, "##blocks", ctmForm.matchBlocks);
        textField(t.ctmMatchTiles, "##mtiles", ctmForm.matchTiles);
        ore::text(t.ctmFaces, ore::color::TextDim);
        char const* faceNames[6] = {t.dirDown, t.dirUp, t.dirNorth, t.dirSouth, t.dirWest, t.dirEast};
        for (int d = 0; d < 6; ++d) {
            bool on = (ctmForm.faces >> d) & 1;
            if (d % 3) ImGui::SameLine(ore::s(8) + float(d % 3) * (w / 3));
            if (ImGui::Checkbox(std::format("{}##face{}", faceNames[d], d).c_str(), &on)) ctmForm.faces = uint8_t(on ? ctmForm.faces | (1u << d) : ctmForm.faces & ~(1u << d));
        }
        ore::text(t.ctmConnect, ore::color::TextDim);
        segmented("ctmconnect", {t.connectBlock, t.connectTile, t.connectState}, ctmForm.connect);
        ImGui::Checkbox(t.ctmInnerSeams, &ctmForm.innerSeams);
        ore::text(t.ctmWeight, ore::color::TextDim);
        ImGui::InputInt("##weight", &ctmForm.weight);
        if (ctmForm.method == ctm::Method::Repeat || ctmForm.method == ctm::Method::OverlayRepeat) {
            ore::text(t.ctmRepeatSize, ore::color::TextDim);
            ImGui::PushItemWidth((w - ImGui::GetStyle().ItemSpacing.x) / 2);
            ImGui::InputInt("##rw", &ctmForm.width);
            ImGui::SameLine();
            ImGui::InputInt("##rh", &ctmForm.height);
            ImGui::PopItemWidth();
        }
        if (ctmForm.method == ctm::Method::Random || ctmForm.method == ctm::Method::OverlayRandom) textField(t.ctmWeights, "##weights", ctmForm.weights);
        if (ctmkit::isOverlay(ctmForm.method)) textField(t.ctmConnectBlocks, "##cblocks", ctmForm.connectBlocks);
        if (ImGui::TreeNode(t.ctmMore)) {
            textField(t.ctmBiomes, "##biomes", ctmForm.biomes);
            textField(t.ctmHeights, "##heights", ctmForm.heights);
            ImGui::TreePop();
        }
        ImGui::PopItemWidth();
        std::string const text    = ctmkit::writeForm(ctmForm, f.text);
        bool const        changed = text != f.text;
        ImGui::Spacing();
        if (ctmRaw != ctmRawSaved) ore::textWrapped(t.ruleRawChanged, ore::color::Yellow); // one or the other can be saved
        if (ore::button("##ctmsave", t.save, ore::Variant::Primary, {0, 0}, !changed || ctmRaw != ctmRawSaved)) writeCtmFile(f.path, text);
        ImGui::SameLine();
        if (ore::button("##ctmrevert", t.codeRevert, ore::Variant::Dark, {0, 0}, !changed)) ctmForm = ctmkit::formOf(r, f.text);
        ImGui::EndDisabled();
    }

    // The chosen rule's text as changed in its panel and not saved ("": nothing to save).
    std::string ctmUnsaved() const {
        for (auto const& f : ctmRules)
            if (f.path == ctmFormFor) return ctmChanged(f);
        return {};
    }
    std::string ctmChanged(ctmkit::RuleFile const& f) const { // (f: the rule the form is of)
        if (!editable()) return {};
        if (ctmRaw != ctmRawSaved) return ctmRaw;
        if (!f.rule) return {};
        std::string const text = ctmkit::writeForm(ctmForm, f.text);
        return text == f.text ? std::string{} : text;
    }

    void writeCtmFile(std::string const& path, std::string const& text) {
        if (!editable()) return setMessage(T().needFolderPack, true);
        if (!writeFile(pack->folder / pathOf(path), text)) return setMessage(failText(T().ctmWriteFailed), true);
        setMessage(tr(T().saved, path.substr(std::string(ctmkit::kDir).size())), false);
        ctmSelectAfter = path;
        if (ctmFormFor == path) ctmFormFor.clear();
        ctmDrafts.erase(path);
        for (auto& f : ctmRules) // (what is shown until the pack is read again)
            if (f.path == path) f.text = text, f.rule = ctm::parse(path, text, f.error);
        reload();
    }

    // Tiles from the block's texture: only the missing ones, or all of them (old files to the Recycle Bin).
    void makeCtmTiles(bool all) {
        auto const* f = ctmRule();
        if (!f || !f->rule || !editable()) return;
        std::string const base = ctmBaseName(*f->rule);
        if (base.empty() || store.get(base).image.empty()) return setMessage(T().ctmWizNoTexture, true);
        auto const names = ctmTileNames(*f->rule);
        auto const made  = ctmkit::makeTiles(f->rule->method, store.get(base).image, 1, int(names.size()));
        int        wrote = 0;
        for (size_t i = 0; i < names.size() && i < made.size(); ++i) {
            if (names[i].empty() || (!all && !store.get(names[i]).image.empty())) continue;
            fs::path const file = pack->folder / pathOf(ctmkit::tilePath(names[i]));
            std::error_code ec;
            if (all && fs::exists(file, ec)) moveToRecycleBin(file);
            if (writeFile(file, java::encodePng(made[i]))) ++wrote;
        }
        setMessage(tr(T().ctmWizMade, f->path.substr(std::string(ctmkit::kDir).size()), wrote), false);
        ctmSelectAfter = f->path;
        reload();
    }

    void ctmAskDialogs() {
        auto& t = T();
        auto const* f = ctmRule();
        if (beginDialog("##ctmdelask", ctmDeleteAsk, 460)) {
            std::string const q = f ? tr(t.ctmDeleteAsk, f->path.substr(std::string(ctmkit::kDir).size())) : std::string{};
            fonts::note(q);
            ore::textWrapped(q.c_str());
            ImGui::Spacing();
            if (ore::button("##yes", t.ctmDeleteYes, ore::Variant::Destructive) && f && editable()) {
                // The rule and its tiles that sit beside it.
                std::vector<fs::path> files{pack->folder / pathOf(f->path)};
                if (f->rule)
                    for (auto const& n : ctmTileNames(*f->rule))
                        if (n.starts_with("optifine/")) files.push_back(pack->folder / pathOf(ctmkit::tilePath(n)));
                std::error_code ec;
                for (auto const& file : files)
                    if (fs::exists(file, ec)) moveToRecycleBin(file);
                setMessage(tr(t.deleted, f->path.substr(std::string(ctmkit::kDir).size())), false);
                ctmDeleteAsk = false;
                ctmFormFor.clear(), ctmDrafts.erase(f->path);
                reload();
            }
            ImGui::SameLine();
            if (ore::button("##no", t.cancel) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ctmDeleteAsk = false;
            ImGui::EndPopup();
        }
        if (beginDialog("##ctmremakeask", ctmRemakeAsk, 460)) {
            std::string const base = f && f->rule ? ctmBaseName(*f->rule) : std::string{};
            std::string const q    = tr(t.ctmRemakeAsk, base, f && f->rule ? f->rule->tiles.size() : 0);
            fonts::note(q);
            ore::textWrapped(q.c_str());
            ImGui::Spacing();
            if (ore::button("##yes", t.ctmRemakeYes, ore::Variant::Destructive)) makeCtmTiles(true), ctmRemakeAsk = false;
            ImGui::SameLine();
            if (ore::button("##no", t.cancel) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ctmRemakeAsk = false;
            ImGui::EndPopup();
        }
    }

    // ---- the wizard ----

    void startCtmWizard() {
        ctmWizOpen = true;
        ctmWizSearch[0] = 0;
        ctmWizBlock.clear(), ctmWizTexture.clear(), ctmWizMadeFor.clear();
        ctmWizTiles.clear();
        ctmWizMethod = 0, ctmWizBorder = 1;
        ctmWizFolder[0] = 0;
    }

    ctm::Method ctmWizM() const { return kWizMethods[std::clamp(ctmWizMethod, 0, int(std::size(kWizMethods)) - 1)]; }
    int ctmWizN() const {
        ctm::Method const m = ctmWizM();
        if (m == ctm::Method::Repeat) return std::max(1, ctmWizW) * std::max(1, ctmWizH);
        if (m == ctm::Method::Random) return std::max(2, ctmWizCount);
        return ctmkit::tileCount(m);
    }

    void ctmWizard() {
        auto& t = T();
        if (!beginDialog("##ctmwiz", ctmWizOpen, 1040)) return;
        // In a low window the lists give way, so that the buttons under them are there without scrolling.
        float const less = std::clamp(ore::s(780) - ImGui::GetIO().DisplaySize.y, 0.f, ore::s(200));
        ore::text(t.ctmWizTitle, ore::color::Text, fonts::title());
        ImGui::Spacing();
        float const col = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2) / 3;
        // 1. The block.
        ImGui::BeginGroup();
        ore::text(t.ctmWizBlock, ore::color::TextDim);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ore::searchField("##wizsearch", ctmWizSearch, sizeof(ctmWizSearch), t.searchBlocks, col);
        ImGui::BeginChild("##wizblocks", {col, ore::s(380) - less}, ImGuiChildFlags_Borders);
        std::string const               needle = ctmWizSearch;
        std::vector<std::string const*> shown;
        for (auto const& b : javaBlocks())
            if (containsNoCase(b, needle) || containsNoCase(names.name(b), needle)) shown.push_back(&b);
        ImGuiListClipper clip;
        clip.Begin(int(shown.size()), ore::s(27));
        while (clip.Step())
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
                std::string const& b = *shown[size_t(i)];
                ImGui::PushID(b.c_str());
                ImVec2 const at = ImGui::GetCursorScreenPos();
                if (ctmWizBlock == b) chosenMark(ImGui::GetWindowDrawList(), at, {at.x + ImGui::GetContentRegionAvail().x, at.y + ore::s(26)});
                if (ImGui::Selectable("##wb", ctmWizBlock == b, 0, {0, ore::s(26)})) {
                    ctmWizBlock   = b;
                    ctmWizTexture = blockTexture(b);
                    std::snprintf(ctmWizFolder, sizeof(ctmWizFolder), "%s", b.c_str());
                }
                auto* dl = ImGui::GetWindowDrawList();
                if (ImTextureID tex = icon(b)) dl->AddImage(tex, {at.x + 2, at.y + 2}, {at.x + ore::s(24), at.y + ore::s(24)});
                std::string const n = displayName(b);
                dl->AddText({at.x + ore::s(30), at.y + ore::s(4)}, ore::color::Text, n.c_str());
                ImGui::PopID();
            }
        ImGui::EndChild();
        ImGui::EndGroup();
        ImGui::SameLine();
        // 2. The method.
        ImGui::BeginGroup();
        ore::text(t.ctmWizMethod, ore::color::TextDim);
        ImGui::BeginChild("##wizmethods", {col, ore::s(410) - less}, ImGuiChildFlags_Borders);
        // A little wall per method, cut from the chosen texture.
        std::string const picsKey = std::format("{}|{}|{}|{}|{}|{}", ctmWizTexture, ctmWizBlock, ctmWizBorder, ctmWizCount, ctmWizW, ctmWizH);
        if (picsKey != ctmWizPicsFor) {
            ctmWizPicsFor = picsKey;
            ctmWizPics.resize(std::size(kWizMethods));
            java::Image const& tex = ctmWizTexture.empty() ? java::Image{} : store.get(ctmWizTexture).image;
            for (size_t k = 0; k < std::size(kWizMethods); ++k) {
                ctm::Method const mk = kWizMethods[k];
                int const         n  = mk == ctm::Method::Repeat ? std::max(1, ctmWizW) * std::max(1, ctmWizH) : mk == ctm::Method::Random ? std::max(2, ctmWizCount) : ctmkit::tileCount(mk);
                if (tex.empty()) {
                    ctmWizPics[k] = {};
                } else if (ctmkit::isOverlay(mk)) { // the block's own face, with edges cut from the chosen texture's block lying on it
                    std::string const own = ctmWizBlock.empty() ? std::string{} : blockTexture(ctmWizBlock);
                    java::Image const& ob = own.empty() || own == ctmWizTexture ? store.get("block/stone").image : store.get(own).image;
                    ctmWizPics[k] = ctmkit::wallPicture(mk, ctmkit::makeTiles(mk, tex, ctmWizBorder, n), ob.empty() ? tex : ob, tex, 16, ctmWizW, ctmWizH);
                } else {
                    ctmWizPics[k] = ctmkit::wallPicture(mk, ctmkit::makeTiles(mk, tex, ctmWizBorder, n), tex, {}, 16, ctmWizW, ctmWizH);
                }
                preview.refresh(&ctmWizPics[k]);
            }
        }
        float const picW = ore::s(80), picH = picW * 4 / 5;
        for (int i = 0; i < int(std::size(kWizMethods)); ++i) {
            ctm::Method const m = kWizMethods[i];
            ImGui::PushID(i);
            ImVec2 const at   = ImGui::GetCursorScreenPos();
            std::string  head = methodLabel(m);
            if (int const n = ctmkit::tileCount(m)) head += "  " + tr(t.ctmTileCount, n);
            float const tx   = picW + ore::s(12);
            float const wrap = col - ore::s(20) - tx;
            ImVec2 const ds  = ImGui::CalcTextSize(methodAbout(m), nullptr, false, wrap);
            if (ImGui::Selectable("##m", ctmWizMethod == i, 0, {0, std::max(picH + ore::s(8), ImGui::GetTextLineHeight() + ds.y + ore::s(8))})) ctmWizMethod = i;
            auto* dl = ImGui::GetWindowDrawList();
            if (ctmWizMethod == i) chosenMark(dl, at, ImGui::GetItemRectMax());
            if (size_t(i) < ctmWizPics.size() && !ctmWizPics[size_t(i)].empty()) {
                Preview3D::pixelArt(dl, true);
                dl->AddImage(preview.texture(&ctmWizPics[size_t(i)]), {at.x + ore::s(4), at.y + ore::s(4)}, {at.x + ore::s(4) + picW, at.y + ore::s(4) + picH});
                Preview3D::pixelArt(dl, false);
            } else dl->AddRect({at.x + ore::s(4), at.y + ore::s(4)}, {at.x + ore::s(4) + picW, at.y + ore::s(4) + picH}, ore::color::rgb(0xFFFFFF, 50));
            fonts::note(head);
            dl->AddText(fonts::bold(), fonts::bold()->FontSize, {at.x + tx, at.y + ore::s(2)}, ore::color::Text, head.c_str());
            dl->AddText(nullptr, 0, {at.x + tx, at.y + ImGui::GetTextLineHeight() + ore::s(4)}, ore::color::TextDim, methodAbout(m), nullptr, wrap);
            ImGui::PopID();
        }
        ImGui::EndChild();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + col);
        wrapText(t.ctmWizPicsHint, ore::color::TextDim);
        ImGui::PopTextWrapPos();
        ImGui::EndGroup();
        ImGui::SameLine();
        // 3. The tiles.
        ImGui::BeginGroup();
        ImGui::PushItemWidth(col);
        ore::text(t.ctmWizTexture, ore::color::TextDim);
        {
            java::Image const* img = ctmWizTexture.empty() ? nullptr : &store.get(ctmWizTexture).image;
            image(img && !img->empty() ? img : nullptr, ore::s(36));
            ImGui::SameLine();
            ImGui::SetNextItemWidth(col - ore::s(36) - ImGui::GetStyle().ItemSpacing.x);
            if (ImGui::BeginCombo("##wiztex", ctmWizTexture.empty() ? t.chooseTexture : ctmWizTexture.c_str())) {
                std::vector<std::string> choices = ownTextures;
                if (!ctmWizTexture.empty() && std::find(choices.begin(), choices.end(), ctmWizTexture) == choices.end()) choices.insert(choices.begin(), ctmWizTexture);
                for (auto const& n : choices)
                    if ((n.starts_with("block/") || n == ctmWizTexture) && ImGui::Selectable(n.c_str(), n == ctmWizTexture)) ctmWizTexture = n;
                ImGui::EndCombo();
            }
            if (!ctmWizBlock.empty() && (!img || img->empty())) ore::textWrapped(t.ctmWizNoTexture, ore::color::Yellow);
        }
        ctm::Method const m = ctmWizM();
        if (m != ctm::Method::Random && m != ctm::Method::Repeat && m != ctm::Method::Fixed) {
            ore::text(t.ctmWizBorder, ore::color::TextDim);
            hintMark(t.ctmWizBorderHint, true, "ctm");
            ImGui::SliderInt("##border", &ctmWizBorder, 1, 4);
        }
        if (m == ctm::Method::Random) {
            ore::text(t.ctmWizCount, ore::color::TextDim);
            ImGui::SliderInt("##count", &ctmWizCount, 2, 16);
        }
        if (m == ctm::Method::Repeat) {
            ore::text(t.ctmRepeatSize, ore::color::TextDim);
            ImGui::PushItemWidth((col - ImGui::GetStyle().ItemSpacing.x) / 2);
            ImGui::SliderInt("##rw", &ctmWizW, 1, 8);
            ImGui::SameLine();
            ImGui::SliderInt("##rh", &ctmWizH, 1, 8);
            ImGui::PopItemWidth();
        }
        // The tiles, made again whenever a choice changes.
        std::string const key = std::format("{}|{}|{}|{}", ctmWizTexture, ctmWizMethod, ctmWizBorder, ctmWizN());
        if (key != ctmWizMadeFor) {
            ctmWizMadeFor = key;
            for (auto const& img : ctmWizTiles) preview.refresh(&img);
            ctmWizTiles.clear();
            if (!ctmWizTexture.empty() && !store.get(ctmWizTexture).image.empty())
                ctmWizTiles = ctmkit::makeTiles(m, store.get(ctmWizTexture).image, ctmWizBorder, ctmWizN());
            for (auto const& img : ctmWizTiles) preview.refresh(&img);
        }
        ore::text(tr(t.ctmAllTiles, ctmWizN()).c_str(), ore::color::TextDim);
        if (ctmkit::tileMask(m, 0) >= 0) ore::textWrapped(m == ctm::Method::Overlay ? t.ctmTileMasksOther : t.ctmTileMasksSame, ore::color::TextDim);
        ImGui::BeginChild("##wiztiles", {col, ore::s(200) - std::min(less, ore::s(110))}, ImGuiChildFlags_Borders);
        float const th  = ore::s(42);
        int const   per = std::max(1, int((ImGui::GetContentRegionAvail().x + ImGui::GetStyle().ItemSpacing.x) / (th + ImGui::GetStyle().ItemSpacing.x)));
        for (size_t i = 0; i < ctmWizTiles.size(); ++i) {
            if (i % size_t(per)) ImGui::SameLine();
            ImGui::BeginGroup();
            ImVec2 const p0 = ImGui::GetCursorScreenPos();
            image(&ctmWizTiles[i], th);
            bool const hov = ImGui::IsItemHovered();
            ImGui::GetWindowDrawList()->AddText({p0.x + 2, p0.y + th - ImGui::GetTextLineHeight()}, IM_COL32(255, 255, 255, 200), std::to_string(i).c_str());
            if (int const mk = ctmkit::tileMask(m, int(i)); mk >= 0) {
                ImVec2 const m0 = ImGui::GetCursorScreenPos();
                maskIcon(ImGui::GetWindowDrawList(), {m0.x + th * 0.1f, m0.y}, th * 0.8f, mk, m == ctm::Method::Overlay ? 2 : 1);
                ImGui::Dummy({th, th * 0.8f});
            }
            ImGui::EndGroup();
            if (hov) ore::tooltip(m == ctm::Method::Overlay ? t.ctmTileMasksOther : t.ctmTileMasksSame);
        }
        ImGui::EndChild();
        if (m == ctm::Method::Overlay) ore::textWrapped(t.ctmWizOverlayHint, ore::color::TextDim);
        ore::text(t.ctmWizFolder, ore::color::TextDim);
        ImGui::InputText("##folder", ctmWizFolder, sizeof(ctmWizFolder), ImGuiInputTextFlags_CharsNoBlank);
        std::string folder = ctmWizFolder;
        for (char& c : folder)
            if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '/')) c = '_';
        while (!folder.empty() && folder.back() == '/') folder.pop_back();
        std::string const leaf  = folder.substr(folder.rfind('/') == std::string::npos ? 0 : folder.rfind('/') + 1);
        std::string const where = std::string(ctmkit::kDir) + folder + "/" + leaf + ".properties";
        fonts::note(where);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + col);
        wrapText(where.c_str(), ore::color::TextDim);
        ImGui::PopTextWrapPos();
        std::error_code ec;
        bool const exists = editable() && !folder.empty() && fs::exists(pack->folder / pathOf(std::string(ctmkit::kDir) + folder), ec);
        if (exists) ore::textWrapped(t.ctmWizExists, ore::color::Yellow);
        if (!ctmWizBlock.empty()) {
            ImGui::Spacing();
            std::string const made = tr(ctmkit::isOverlay(m) ? t.ctmWizResultOverlay : t.ctmWizResult, ctmWizN());
            fonts::note(made);
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + col);
            wrapText(made.c_str(), ore::color::Text);
            ImGui::PopTextWrapPos();
        }
        ImGui::PopItemWidth();
        ImGui::EndGroup();
        ImGui::Spacing();
        bool const ready = editable() && !ctmWizBlock.empty() && !ctmWizTiles.empty() && !folder.empty();
        if (ore::button("##create", t.create, ore::Variant::Primary, {0, 0}, !ready)) {
            fs::path const dir = pack->folder / pathOf(std::string(ctmkit::kDir) + folder);
            bool ok = true;
            for (size_t i = 0; i < ctmWizTiles.size(); ++i) ok = writeFile(dir / (std::to_string(i) + ".png"), java::encodePng(ctmWizTiles[i])) && ok;
            ctmkit::Form form;
            form.method      = m;
            form.tiles       = ctmWizTiles.size() == 1 ? "0" : std::format("0-{}", ctmWizTiles.size() - 1);
            form.matchBlocks = ctmWizBlock;
            if (m == ctm::Method::Repeat) form.width = ctmWizW, form.height = ctmWizH;
            std::string const text = ctmkit::writeForm(form, "");
            ok = writeFile(dir / (leaf + ".properties"), text) && ok;
            if (!ok) setMessage(t.ctmWriteFailed, true);
            else {
                setMessage(tr(t.ctmWizMade, folder + "/" + leaf + ".properties", ctmWizTiles.size()), false);
                ctmSelectAfter = where;
                ctmWizOpen     = false;
                reload();
            }
        }
        ImGui::SameLine();
        if (ore::button("##cancel", t.cancel) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ctmWizOpen = false;
        ImGui::EndPopup();
    }
