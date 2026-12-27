// Tessera Studio - the 物品圖示 (custom item icons) mode. Included inside StudioApp::Impl.
// The pack's optifine/cit rules: a list in the order the game checks them, a test stack (item, name,
// wear, count, enchantments, potion) that shows which rule the game would use and why, the rule's
// settings, and a wizard for the usual kinds (a name, wear stages, enchantments).

    static constexpr char const* kCiRules = "###ci_rules", *kCiTest = "###ci_test", *kCiRule = "###ci_rule";
    bool                          citMode = false, citLayoutReset = false;
    std::vector<citkit::RuleFile> citRules;
    bool                          citLoaded = false;
    int                           citSel = -1;
    std::string                   citSelectAfter;
    citkit::Stack                 citStack;
    citkit::Form                  citForm;
    std::string                   citFormFor, citRaw, citRawSaved, citStackFor;
    char                          citSearch[96] = {}, citItemSearch[96] = {};
    bool                          citDeleteAsk = false;
    std::map<std::string, java::Image> citModelIcons; // a rule's model drawn as an icon
    std::vector<std::string>      citItemList;        // every item id the pickers offer
    int                           citScrolledTo = -2; // the rule the test's list last brought into view
    bool                          citListScroll = false; // bring the chosen rule into view in the rules list
    // Icons of model rules drawn the way Tessera draws them in the game (the same code).
    java::BakeOptions                 citIconOpts;
    std::unique_ptr<java::ItemIcons>  citIcons;
    // The 3D view of a model rule (the preview is shared with the other modes: its own camera).
    Preview3D::Camera citCam, citOtherCam;
    bool              citCamSet = false;
    std::string       citViewFor;
    bool              citViewEmpty = true;
    // the wizard
    bool                     citWizOpen = false;
    char                     citWizSearch[96] = {}, citWizName[96] = {}, citWizFolder[96] = {};
    std::string              citWizItem;
    int                      citWizKind = 0, citWizStages = 4, citWizNameKind = 0;
    std::set<std::string>    citWizEnchants;
    bool                     citWiz3D    = false; // the rules' icons as 3D models
    float                    citWizDepth = 1.f;   // their thickness in pixels

    void buildCitLayout(ImGuiID dock, ImVec2 size) {
        ImGui::DockBuilderRemoveNode(dock);
        ImGui::DockBuilderAddNode(dock, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dock, size);
        ImGuiID       centre = dock;
        ImGuiID const left   = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Left, 0.24f, nullptr, &centre);
        ImGuiID const right  = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Right, 0.34f, nullptr, &centre);
        ImGui::DockBuilderDockWindow(kCiRules, left);
        ImGui::DockBuilderDockWindow(kCiTest, centre);
        ImGui::DockBuilderDockWindow(kCiRule, right);
        ImGui::DockBuilderFinish(dock);
    }

    void keepCitDraft() { // (as keepCtmDraft)
        if (citFormFor.empty()) return;
        for (auto const& f : citRules)
            if (f.path == citFormFor) {
                if (std::string text = citChanged(f); !text.empty()) citDrafts[f.path] = {std::move(text), citFormText};
                else citDrafts.erase(f.path);
            }
        citFormFor.clear();
    }
    std::string citFormText;
    bool        citFileMoved = false;

    void loadCitRules() {
        keepCitDraft();
        citLoaded = true;
        citModelIcons.clear();
        citIcons.reset();
        citViewFor.clear();
        std::string const keep = !citSelectAfter.empty() ? std::exchange(citSelectAfter, {})
                               : citSel >= 0 && size_t(citSel) < citRules.size() ? citRules[size_t(citSel)].path
                                                                                    : std::string{};
        citRules = pack && pack->assets ? citkit::loadRules(*pack->assets) : std::vector<citkit::RuleFile>{};
        citSel   = citRules.empty() ? -1 : 0;
        for (size_t i = 0; i < citRules.size(); ++i)
            if (citRules[i].path == keep) citSel = int(i);
        citFormFor.clear(), citStackFor.clear();
        citListScroll = true;
    }
    citkit::RuleFile const* citRule() const { return citSel >= 0 && size_t(citSel) < citRules.size() ? &citRules[size_t(citSel)] : nullptr; }

    // Every item the pickers offer: the game's named items, the blocks, and those the rules name.
    std::vector<std::string> const& citItems() {
        if (citItemList.empty()) {
            std::set<std::string> all;
            for (auto const& i : names.items()) all.insert(i);
            for (auto const& b : javaBlocks())
                if (!blockWithoutItem(b)) all.insert(b);
            for (auto const& i : citkit::wearingItems()) all.insert(i);
            for (auto const& f : citRules)
                if (f.rule)
                    for (auto const& i : f.rule->items) all.insert(i);
            citItemList.assign(all.begin(), all.end());
        }
        return citItemList;
    }

    // An item's own icon (no rule): its item texture, else its block drawn small.
    java::Image const* itemPicture(std::string const& id) {
        static std::map<std::string, char const*> const kOwn = {
            {"clock", "item/clock_00"},         {"compass", "item/compass_16"},   {"recovery_compass", "item/recovery_compass_16"},
            {"crossbow", "item/crossbow_standby"}, {"tipped_arrow", "item/tipped_arrow_head"}, {"light", "item/light_15"},
        };
        auto const        own  = kOwn.find(id);
        std::string const name = own != kOwn.end() ? own->second : "item/" + id;
        if (auto const& e = store.get(name); !e.image.empty()) return &e.image;
        // The game's own picture where its name differs from Java's.
        static std::map<std::string, char const*> const kBedrock = {
            {"enchanted_book", "book_enchanted"}, {"potion", "potion_bottle_drinkable"}, {"splash_potion", "potion_bottle_splash"},
            {"lingering_potion", "potion_bottle_lingering"}, {"writable_book", "book_writable"}, {"written_book", "book_written"},
            {"glass_bottle", "potion_bottle_empty"}, {"experience_bottle", "experience_bottle"}, {"golden_apple", "apple_golden"},
            {"enchanted_golden_apple", "apple_golden"}, {"filled_map", "map_filled"}, {"map", "map_empty"}, {"bucket", "bucket_empty"},
            {"cod", "fish_raw"}, {"cooked_cod", "fish_cooked"}, {"salmon", "fish_salmon_raw"}, {"cooked_salmon", "fish_salmon_cooked"}, {"tropical_fish", "fish_clownfish_raw"},
        };
        auto const  bed   = kBedrock.find(id);
        auto const& bedE  = store.get(std::string("bedrock:textures/items/") + (bed != kBedrock.end() ? bed->second : id.c_str()));
        if (!bedE.image.empty()) return &bedE.image;
        for (auto const& [java, bedrock] : {std::pair{"golden_", "gold_"}, std::pair{"wooden_", "wood_"}})
            if (id.starts_with(java))
                if (auto const& e = store.get("bedrock:textures/items/" + std::string(bedrock) + id.substr(std::strlen(java))); !e.image.empty()) return &e.image;
        for (auto const& n : bedrockItemPictures(id))
            if (auto const& e = store.get("bedrock:textures/items/" + n); !e.image.empty()) return &e.image;
        // A block item: the block drawn large enough for the slot (the game draws it in 3D, sharp).
        auto [it, fresh] = citModelIcons.try_emplace("block:" + id);
        if (fresh) it->second = rasterIcon(blockDrawn(id).quads, 128);
        if (!it->second.empty() && it->second.anyOpaque()) return &it->second;
        return nullptr;
    }

    // What a rule shows: its texture, or its model (item/generated layers stacked, else the model drawn small).
    java::Image const* citRuleIcon(cit::Rule const& r) {
        if (std::string const n = citkit::iconName(r); !n.empty()) {
            auto const& e = store.get(n);
            return e.image.empty() ? nullptr : &e.image;
        }
        if (r.model.empty()) return nullptr;
        auto [it, fresh] = citModelIcons.try_emplace(r.model);
        if (fresh && itemIcons())
            if (auto img = itemIcons()->icon(r.model, {}, false)) it->second = std::move(*img);
        return it->second.empty() ? nullptr : &it->second;
    }

    std::string itemLabel(std::string const& id) {
        std::string const n = names.name(id);
        return n.empty() || n == id ? id : n + "  " + id;
    }
    std::string enchantLabel(std::string const& id) {
        std::string const n = names.text(citkit::enchantmentKey(id));
        return n.empty() ? id : n;
    }
    char const* checkLabel(citkit::Check::What w) const {
        auto& t = T();
        switch (w) {
        case citkit::Check::What::Item: return t.citItem;
        case citkit::Check::What::Name: return t.citName;
        case citkit::Check::What::Damage: return t.citDamage;
        case citkit::Check::What::Count: return t.citCount;
        case citkit::Check::What::Enchant: return t.citEnchant;
        case citkit::Check::What::Hand: return t.citHand;
        case citkit::Check::What::Other: return t.citOther;
        default: return t.citPotion;
        }
    }

    // A stack that meets a rule, as far as it can be read off (a pattern's * left out, ? as "a").
    citkit::Stack stackFor(cit::Rule const& r) {
        citkit::Stack s;
        s.id = r.items.empty() ? "diamond_sword" : r.items[0];
        if (r.name) {
            s.named = true;
            s.name  = r.name->text;
            if (r.name->kind == cit::NameMatch::Kind::Pattern) {
                std::string n;
                for (char c : s.name)
                    if (c != '*') n += c == '?' ? 'a' : c;
                s.name = n;
            }
        }
        int const max = citkit::maxDamage(s.id);
        if (!r.damage.empty() && max > 0) {
            auto const& d  = r.damage[0];
            long        lo = d.lo == LONG_MIN ? 0 : d.lo;
            if (d.percent) lo = (lo * max + 99) / 100;
            s.damage = int(std::clamp<long>(lo, 0, max));
        }
        if (!r.stackSize.empty()) s.count = int(std::clamp<long>(r.stackSize[0].lo == LONG_MIN ? 1 : r.stackSize[0].lo, 1, 64));
        if (!r.enchantmentIds.empty()) {
            long lvl = 1;
            if (!r.enchantmentLevels.empty()) lvl = r.enchantmentLevels[0].lo == LONG_MIN ? 1 : r.enchantmentLevels[0].lo;
            s.enchants[r.enchantmentIds[0]] = int(std::clamp<long>(lvl, 1, 255));
        }
        if (!r.potions.empty()) s.potion = r.potions[0];
        return s;
    }

    // The first rule (in the game's order) that takes the stack, or -1.
    int citWinner(citkit::Stack const& s) const {
        cit::Facts const f = citkit::factsOf(s);
        for (size_t i = 0; i < citRules.size(); ++i)
            if (citRules[i].rule && cit::matches(*citRules[i].rule, f)) return int(i);
        return -1;
    }

    // Item icons drawn the way Tessera draws them in the game (made on first use).
    java::ItemIcons* itemIcons() {
        if (!citIcons && pack && pack->assets) {
            citIconOpts         = {};
            citIconOpts.pack    = pack->assets.get();
            citIconOpts.vanilla = src.jar;
            if (game) citIconOpts.fallbackTexture = [g = game.get()](std::string const& name) { return g->texture(name); };
            citIcons = std::make_unique<java::ItemIcons>(citIconOpts);
        }
        return citIcons.get();
    }

    void enterCit() {
        citOtherCam = preview.camera();
        if (citCamSet) preview.setCamera(citCam);
        citViewFor.clear();
        focusRequests.clear();
    }
    void leaveCit() {
        citCam    = preview.camera();
        citCamSet = true;
        preview.setCamera(citOtherCam);
        viewDirty = true, ctmDirty = true;
    }

    // A model rule's model in 3D (drag to turn, wheel to zoom), as it is built (no hand or slot placing).
    void citModelView(cit::Rule const& r, float w, float h) {
        auto& t = T();
        if (citViewFor != r.model) {
            citViewFor = r.model;
            Sources                            s = src;
            std::map<std::string, std::string> own;
            if (r.model.starts_with("assets/") && pack && pack->assets) // a model beside the rule ("./x")
                if (auto text = pack->assets->read(r.model)) own[r.model] = *text, s.overrides = &own;
            Drawn const d = drawPlacements(s, store, {Placement{r.model}}, "", {});
            preview.setQuads(d.quads);
            citViewEmpty = d.quads.empty();
            std::array<float, 3> lo{1, 1, 1}, hi{0, 0, 0};
            for (auto const& q : d.quads)
                for (size_t k = 0; k < 4; ++k)
                    for (size_t a = 0; a < 3; ++a) lo[a] = std::min(lo[a], q.p[k * 3 + a]), hi[a] = std::max(hi[a], q.p[k * 3 + a]);
            if (!d.quads.empty() && !citCamSet) preview.frame(lo, hi), citCamSet = true;
        }
        if (citViewEmpty) {
            ore::textWrapped(t.citFlatModel, ore::color::TextDim);
            return;
        }
        Preview3D::Options opts{settings.background, settings.grid, false, settings.sensitivity, settings.invertX, settings.invertY, false, 0};
        preview.setLighting({}), preview.setMaps({}), preview.setBox(false);
        preview.setOptions(opts);
        ImVec2 const      at  = ImGui::GetCursorScreenPos();
        ImTextureID const tex = preview.render(int(w), int(h));
        ImGui::InvisibleButton("##citview", {w, h}, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
        auto* dl = ImGui::GetWindowDrawList();
        dl->AddImage(tex, at, {at.x + w, at.y + h});
        dl->AddRect(at, {at.x + w, at.y + h}, ore::color::Outline, 0, 0, ore::s(2));
        ImGuiIO& io = ImGui::GetIO();
        if (ImGui::IsItemActive()) {
            if ((ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0) && !io.KeyShift) || ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0))
                preview.orbit(io.MouseDelta.x, io.MouseDelta.y);
            else if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0) || (io.KeyShift && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0)))
                preview.pan(io.MouseDelta.x, io.MouseDelta.y);
        }
        if (ImGui::IsItemHovered() && io.MouseWheel != 0) preview.zoom(io.MouseWheel);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
        wrapText(t.citViewHint, ore::color::TextDim);
        ImGui::PopTextWrapPos();
    }

    void citPanels() {
        auto& t = T();
        focusRequests.clear();
        if (!citLoaded) loadCitRules();
        auto title = [](char const* name, char const* id) {
            fonts::note(name);
            return std::string(name) + id;
        };
        if (ImGui::Begin(title(t.citRules, kCiRules).c_str())) citRulesPanel();
        ImGui::End();
        if (ImGui::Begin(title(t.citTest, kCiTest).c_str())) citTestPanel();
        ImGui::End();
        if (ImGui::Begin(title(t.citSettings, kCiRule).c_str())) citRulePanel();
        ImGui::End();
        citWizard();
        citAskDialogs();
    }

    // A slot with an icon in it, `size` across.
    void slot(java::Image const* img, float size) {
        ImVec2 const p0 = ImGui::GetCursorScreenPos();
        auto*        dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p0, {p0.x + size, p0.y + size}, ore::color::rgb(0x8B8B8B));
        dl->AddRect(p0, {p0.x + size, p0.y + size}, ore::color::rgb(0x373737), 0, 0, ore::s(2));
        if (img && !img->empty()) {
            float const pad = size * 0.1f, v = img->height > img->width ? float(img->width) / float(img->height) : 1.f;
            Preview3D::pixelArt(dl, true);
            dl->AddImage(preview.texture(img), {p0.x + pad, p0.y + pad}, {p0.x + size - pad, p0.y + size - pad}, {0, 0}, {1, v});
            Preview3D::pixelArt(dl, false);
        }
        ImGui::Dummy({size, size});
    }

    std::string citSummary(cit::Rule const& r) {
        std::string out;
        citkit::Stack none;
        none.id = r.items.empty() ? "" : r.items[0];
        for (auto const& c : citkit::explain(r, none))
            out += (out.empty() ? "" : " · ") + (c.what == citkit::Check::What::Item ? c.want : std::string(checkLabel(c.what)) + " " + c.want);
        return out;
    }

    // ---- item kinds, roughly as the creative inventory sorts them (for filtering the lists) ----
    enum ItemKind { IkAll, IkBlock, IkTool, IkArmor, IkFood, IkPotion, IkEgg, IkDisc, IkDye, IkOther, IkCount };
    static int itemKind(std::string id) {
        if (auto c = id.find(':'); c != std::string::npos) id.erase(0, c + 1);
        auto has  = [&](char const* s) { return id.find(s) != std::string::npos; };
        auto ends = [&](char const* s) { return id.ends_with(s); };
        auto any  = [&](std::initializer_list<char const*> l) { return std::any_of(l.begin(), l.end(), [&](char const* s) { return id == s; }); };
        if (ends("_spawn_egg")) return IkEgg;
        if (id.starts_with("music_disc") || id.starts_with("disc_fragment")) return IkDisc;
        if (ends("_dye")) return IkDye;
        if (has("potion") || id == "tipped_arrow" || id == "experience_bottle" || id == "ominous_bottle") return IkPotion;
        if (ends("_helmet") || ends("_chestplate") || ends("_leggings") || ends("_boots") || ends("_horse_armor") || ends("_nautilus_armor") || any({"elytra", "shield", "wolf_armor"}))
            return IkArmor;
        if (ends("_sword") || ends("_pickaxe") || ends("_axe") || ends("_shovel") || ends("_hoe") || ends("_spear") ||
            ends("_boat") || ends("_raft") || ends("minecart") || ends("bundle") || ends("_harness") || (ends("bucket") && id != "milk_bucket") ||
            any({"bow", "crossbow", "trident", "mace", "shears", "flint_and_steel", "fishing_rod", "carrot_on_a_stick", "warped_fungus_on_a_stick", "brush", "spyglass",
                 "compass", "recovery_compass", "clock", "lead", "name_tag", "bundle", "arrow", "spectral_arrow", "wind_charge", "fire_charge", "firework_rocket", "snowball", "egg", "brown_egg", "blue_egg",
                 "ender_pearl", "ender_eye", "end_crystal", "saddle", "totem_of_undying", "map", "filled_map", "goat_horn"}))
            return IkTool;
        if (has("cooked_") || ends("_stew") || ends("_soup") || ends("_berries") ||
            any({"apple", "golden_apple", "enchanted_golden_apple", "bread", "beef", "porkchop", "chicken", "mutton", "rabbit", "cod", "salmon", "tropical_fish",
                 "pufferfish", "carrot", "golden_carrot", "potato", "baked_potato", "poisonous_potato", "beetroot", "melon_slice", "cookie",
                 "pumpkin_pie", "cake", "dried_kelp", "honey_bottle", "chorus_fruit", "rotten_flesh", "spider_eye", "milk_bucket"}))
            return IkFood;
        if (std::binary_search(javaBlocks().begin(), javaBlocks().end(), id)) return IkBlock;
        return IkOther;
    }
    char const* itemKindName(int k) const {
        auto& t = T();
        char const* names[IkCount] = {t.ikAll, t.ikBlock, t.ikTool, t.ikArmor, t.ikFood, t.ikPotion, t.ikEgg, t.ikDisc, t.ikDye, t.ikOther};
        return names[std::clamp(k, 0, int(IkCount) - 1)];
    }
    // A small "kind: ..." combo; true when changed.
    bool itemKindFilter(char const* id, int& kind, float width) {
        bool changed = false;
        ImGui::SetNextItemWidth(width);
        std::string const label = tr(T().ikFilter, itemKindName(kind));
        fonts::note(label);
        if (ImGui::BeginCombo(id, label.c_str())) {
            for (int k = 0; k < IkCount; ++k)
                if (ImGui::Selectable(itemKindName(k), k == kind)) kind = k, changed = true;
            ImGui::EndCombo();
        }
        return changed;
    }
    int citKind = IkAll, citPickKind = IkAll;

    void citRulesPanel() {
        auto& t = T();
        if (ore::button("##citadd", t.citAdd, ore::Variant::Primary, {ImGui::GetContentRegionAvail().x, 0}, !editable())) startCitWizard();
        if (!editable() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ore::tooltip(t.readOnlyPack);
        ore::searchField("##citsearch", citSearch, sizeof(citSearch), t.search, ImGui::GetContentRegionAvail().x);
        itemKindFilter("##citkind", citKind, ImGui::GetContentRegionAvail().x);
        ore::textWrapped(t.citOrderNote, ore::color::TextDim);
        ImGui::BeginChild("##citlist");
        if (citRules.empty()) ore::textWrapped(t.citNone, ore::color::TextDim);
        std::string const needle = citSearch;
        ImGuiListClipper  clip;
        std::vector<int>  shown;
        for (size_t i = 0; i < citRules.size(); ++i) {
            auto const& f = citRules[i];
            if (!needle.empty() && !containsNoCase(f.path, needle) && !(f.rule && containsNoCase(citSummary(*f.rule), needle))) continue;
            bool const known = f.rule && !f.rule->items.empty(); // a rule that cannot be read, or names no item: under "other"
            if (citKind != IkAll && !(known ? std::any_of(f.rule->items.begin(), f.rule->items.end(), [&](std::string const& i) { return itemKind(i) == citKind; }) : citKind == IkOther))
                continue; // (the order stays the order the game checks them in)
            shown.push_back(int(i));
        }
        float const rowH = ore::s(40) + ImGui::GetStyle().ItemSpacing.y;
        if (citListScroll) { // a rule chosen from elsewhere (just made, or picked in the test): into view
            citListScroll = false;
            for (size_t k = 0; k < shown.size(); ++k)
                if (shown[k] == citSel) ImGui::SetScrollY(std::max(0.f, float(k) * rowH - ImGui::GetWindowHeight() * 0.3f));
        }
        clip.Begin(int(shown.size()), rowH);
        while (clip.Step())
            for (int k = clip.DisplayStart; k < clip.DisplayEnd; ++k) {
                size_t const i = size_t(shown[size_t(k)]);
                auto const&  f = citRules[i];
                ImGui::PushID(int(i));
                ImVec2 const at = ImGui::GetCursorScreenPos();
                if (ImGui::Selectable("##rule", citSel == int(i), 0, {0, ore::s(40)}) && citSel != int(i)) citSel = int(i), citStackFor.clear();
                auto*       dl = ImGui::GetWindowDrawList();
                float const th = ore::s(32);
                if (java::Image const* img = f.rule ? citRuleIcon(*f.rule) : nullptr) {
                    Preview3D::pixelArt(dl, true);
                    float const v = img->height > img->width ? float(img->width) / float(img->height) : 1.f;
                    dl->AddImage(preview.texture(img), {at.x + ore::s(4), at.y + ore::s(4)}, {at.x + ore::s(4) + th, at.y + ore::s(4) + th}, {0, 0}, {1, v});
                    Preview3D::pixelArt(dl, false);
                }
                float const       x    = at.x + th + ore::s(12);
                std::string const name = citkit::shortName(f.path);
                std::string const sub  = f.rule ? citSummary(*f.rule) : std::string(t.citBroken);
                fonts::note(name), fonts::note(sub);
                ImGui::PushClipRect({x, at.y}, {at.x + ImGui::GetContentRegionAvail().x, at.y + ore::s(40)}, true);
                dl->AddText({x, at.y + ore::s(3)}, ore::color::Text, (name + (citHasChanges(f.path) ? " *" : "")).c_str());
                dl->AddText({x, at.y + ore::s(21)}, !f.rule ? ore::color::Red : !f.rule->warnings.empty() ? ore::color::Yellow : ore::color::TextDim, sub.c_str());
                ImGui::PopClipRect();
                ImGui::PopID();
            }
        ImGui::EndChild();
    }

    // A searchable list of items as a combo.
    bool itemPicker(char const* id, std::string& item, float width) {
        bool         changed = false;
        std::string  label   = item.empty() ? std::string("-") : itemLabel(item);
        fonts::note(label);
        ImGui::SetNextItemWidth(width);
        if (ImGui::BeginCombo(id, label.c_str(), ImGuiComboFlags_HeightLarge)) {
            if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere(), citItemSearch[0] = 0;
            ore::searchField("##itemsearch", citItemSearch, sizeof(citItemSearch), T().citSearchItems, ImGui::GetContentRegionAvail().x);
            itemKindFilter("##pickkind", citPickKind, ImGui::GetContentRegionAvail().x);
            std::string const               needle = citItemSearch;
            std::vector<std::string const*> shown;
            for (auto const& i : citItems())
                if ((needle.empty() || containsNoCase(i, needle) || containsNoCase(names.name(i), needle)) && (citPickKind == IkAll || itemKind(i) == citPickKind))
                    shown.push_back(&i);
            ImGuiListClipper clip;
            clip.Begin(int(shown.size()), ore::s(27));
            while (clip.Step())
                for (int k = clip.DisplayStart; k < clip.DisplayEnd; ++k) {
                    std::string const& i = *shown[size_t(k)];
                    ImGui::PushID(i.c_str());
                    ImVec2 const at = ImGui::GetCursorScreenPos();
                    if (ImGui::Selectable("##it", item == i, 0, {0, ore::s(26)})) item = i, changed = true;
                    auto* dl = ImGui::GetWindowDrawList();
                    if (java::Image const* img = itemPicture(i)) {
                        Preview3D::pixelArt(dl, true);
                        float const v = img->height > img->width ? float(img->width) / float(img->height) : 1.f;
                        dl->AddImage(preview.texture(img), {at.x + ore::s(2), at.y + ore::s(3)}, {at.x + ore::s(22), at.y + ore::s(23)}, {0, 0}, {1, v});
                        Preview3D::pixelArt(dl, false);
                    }
                    std::string const l = itemLabel(i);
                    fonts::note(l);
                    dl->AddText({at.x + ore::s(30), at.y + ore::s(4)}, ore::color::Text, l.c_str());
                    ImGui::PopID();
                }
            ImGui::EndCombo();
        }
        return changed;
    }

    // ---- the test stack ----

    void citTestPanel() {
        auto& t = T();
        auto const* f = citRule();
        if (f && f->rule && citStackFor != f->path) citStackFor = f->path, citStack = stackFor(*f->rule);
        ore::textWrapped(t.citTestAbout, ore::color::TextDim);
        ImGui::Spacing();
        float const labelW = ore::s(90), w = ImGui::GetContentRegionAvail().x - labelW;
        auto row = [&](char const* label) {
            ore::text(label, ore::color::TextDim);
            ImGui::SameLine(labelW);
        };
        row(t.citItem);
        if (itemPicker("##stackitem", citStack.id, w)) citStack.damage = std::min(citStack.damage, citkit::maxDamage(citStack.id));
        row(t.citName);
        ImGui::Checkbox("##named", &citStack.named);
        ImGui::SameLine();
        ImGui::BeginDisabled(!citStack.named);
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        ImGui::InputTextWithHint("##stackname", t.citNameHint, citStack.name.data(), citStack.name.capacity() + 1, ImGuiInputTextFlags_CallbackResize, growString, &citStack.name);
        ImGui::EndDisabled();
        int const max = citkit::maxDamage(citStack.id);
        row(t.citDamage);
        if (max > 0) {
            ImGui::SetNextItemWidth(w * 0.55f);
            ImGui::SliderInt("##damage", &citStack.damage, 0, max);
            ImGui::SameLine();
            int const pc = (citStack.damage * 100 + max / 2) / max;
            ore::text(tr(t.citDamageOf, max - citStack.damage, max, pc).c_str(), ore::color::TextDim);
        } else ore::text(t.citNoWear, ore::color::TextDim);
        row(t.citCount);
        ImGui::SetNextItemWidth(w * 0.55f);
        ImGui::SliderInt("##count", &citStack.count, 1, 64);
        row(t.citEnchant);
        for (auto it = citStack.enchants.begin(); it != citStack.enchants.end();) {
            ImGui::PushID(it->first.c_str());
            std::string const chip = enchantLabel(it->first);
            fonts::note(chip);
            ore::text(chip.c_str(), ore::color::Text);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(ore::s(56));
            ImGui::InputInt("##lvl", &it->second, 0);
            it->second = std::clamp(it->second, 1, 255);
            ImGui::SameLine();
            bool const drop = ore::button("##x", "x", ore::Variant::Dark);
            ImGui::PopID();
            it = drop ? citStack.enchants.erase(it) : std::next(it);
            ImGui::SameLine();
        }
        ImGui::SetNextItemWidth(ore::s(150));
        if (ImGui::BeginCombo("##addench", t.citAddEnchant)) {
            for (auto const& e : citkit::enchantments()) {
                std::string const l = enchantLabel(e) + "  " + e;
                fonts::note(l);
                if (ImGui::Selectable(l.c_str(), citStack.enchants.contains(e))) citStack.enchants.try_emplace(e, 1);
            }
            ImGui::EndCombo();
        }
        bool const potionItem = citStack.id.find("potion") != std::string::npos || citStack.id == "tipped_arrow";
        if (potionItem) {
            row(t.citPotion);
            ImGui::SetNextItemWidth(w * 0.55f);
            if (ImGui::BeginCombo("##potion", citStack.potion.empty() ? "-" : citStack.potion.c_str())) {
                if (ImGui::Selectable("-", citStack.potion.empty())) citStack.potion.clear();
                for (auto const& p : citkit::potions())
                    if (ImGui::Selectable(p.c_str(), citStack.potion == p)) citStack.potion = p;
                ImGui::EndCombo();
            }
        }
        if (f && f->rule && ore::button("##meet", t.citMeetRule, ore::Variant::Dark)) citStack = stackFor(*f->rule);
        if (f && f->rule && ImGui::IsItemHovered()) ore::tooltip(t.citMeetRuleHint);

        // The result: the game's own icon, and what Tessera shows.
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        int const          win  = citWinner(citStack);
        java::Image const* own  = itemPicture(citStack.id);
        java::Image const* shown = win >= 0 ? citRuleIcon(*citRules[size_t(win)].rule) : own;
        float const        big   = ore::s(84);
        bool const         model = win >= 0 && !citRules[size_t(win)].rule->model.empty();
        float const        leftW = big * 2 + ore::s(64);
        ImGui::BeginGroup(); // the slots, and what decided it below them
        ImGui::BeginGroup();
        ore::text(t.citVanilla, ore::color::TextDim);
        slot(own, big);
        ImGui::EndGroup();
        ImGui::SameLine(0, ore::s(12));
        ImGui::BeginGroup();
        ImGui::Dummy({0, ImGui::GetTextLineHeightWithSpacing() + big / 2 - ImGui::GetTextLineHeight()});
        ore::text("→", ore::color::TextDim, fonts::title());
        ImGui::EndGroup();
        ImGui::SameLine(0, ore::s(12));
        ImGui::BeginGroup();
        ore::text(t.citInGame, ore::color::TextDim);
        slot(shown, big);
        ImGui::EndGroup();
        std::string const verdict = win >= 0 ? tr(t.citUses, citkit::shortName(citRules[size_t(win)].path)) : std::string(t.citNoRule);
        fonts::note(verdict);
        float const wrapW = model ? leftW : ImGui::GetContentRegionAvail().x;
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrapW);
        wrapText(verdict.c_str(), win >= 0 ? ore::color::GreenEdge : ore::color::Text);
        if (model) wrapText(t.citModelNote, ore::color::TextDim);
        ImGui::PopTextWrapPos();
        ImGui::EndGroup();
        // A model: seen in 3D beside them.
        if (model) {
            ImGui::SameLine(0, ore::s(16));
            ImGui::BeginGroup();
            ore::text(t.citModel3D, ore::color::TextDim);
            float const vw = std::max(ore::s(160), ImGui::GetContentRegionAvail().x - ore::s(8));
            citModelView(*citRules[size_t(win)].rule, vw, ore::s(230));
            ImGui::EndGroup();
        }

        // Wear: the rules of this item that look at wear, laid along its durability.
        std::vector<int> itemRules;
        for (size_t i = 0; i < citRules.size(); ++i)
            if (citRules[i].rule && std::find(citRules[i].rule->items.begin(), citRules[i].rule->items.end(), citStack.id) != citRules[i].rule->items.end())
                itemRules.push_back(int(i));
        bool wearRules = false;
        for (int i : itemRules) wearRules |= !citRules[size_t(i)].rule->damage.empty();
        if (max > 0 && wearRules) {
            ImGui::Spacing();
            ore::text(t.citWearBar, ore::color::TextDim);
            hintMark(t.citWearBarHint, true, "cit");
            float const  bw = ImGui::GetContentRegionAvail().x - ore::s(8), bh = ore::s(14), ih = ore::s(26);
            ImVec2 const p0 = ImGui::GetCursorScreenPos();
            auto*        dl = ImGui::GetWindowDrawList();
            // Which rule each wear value gets (other conditions as they are now).
            int const steps = std::min(max + 1, int(bw / 2));
            int       last = -2, runStart = 0;
            auto      flush = [&](int endStep, int who) {
                float const x0 = p0.x + bw * float(runStart) / float(steps), x1 = p0.x + bw * float(endStep) / float(steps);
                static constexpr uint32_t hues[] = {0x3080F0, 0xF05050, 0x50C850, 0xF0C030, 0xB060F0, 0x30D0D0, 0xF08030, 0xF060B0};
                ImU32 const col = who < 0 ? ore::color::rgb(0x555555) : ore::color::rgb(hues[size_t(who) % std::size(hues)]);
                dl->AddRectFilled({x0, p0.y + ih}, {x1, p0.y + ih + bh}, col);
                java::Image const* img = who >= 0 ? citRuleIcon(*citRules[size_t(who)].rule) : own;
                if (img && x1 - x0 >= ih * 0.8f) {
                    float const cx = (x0 + x1) / 2;
                    Preview3D::pixelArt(dl, true);
                    float const v = img->height > img->width ? float(img->width) / float(img->height) : 1.f;
                    dl->AddImage(preview.texture(img), {cx - ih / 2 + 2, p0.y}, {cx + ih / 2 - 2, p0.y + ih - 4}, {0, 0}, {1, v});
                    Preview3D::pixelArt(dl, false);
                }
            };
            for (int k = 0; k <= steps; ++k) {
                int who = -2;
                if (k < steps) {
                    citkit::Stack s = citStack;
                    s.damage        = int(int64_t(k) * max / std::max(1, steps - 1));
                    who             = citWinner(s);
                }
                if (k == 0) last = who;
                if (who != last || k == steps) {
                    flush(k, last);
                    runStart = k, last = who;
                }
            }
            float const mx = p0.x + bw * float(citStack.damage) / float(max);
            dl->AddTriangleFilled({mx, p0.y + ih + bh + 1}, {mx - ore::s(6), p0.y + ih + bh + ore::s(10)}, {mx + ore::s(6), p0.y + ih + bh + ore::s(10)}, ore::color::Yellow);
            ImGui::InvisibleButton("##wearbar", {bw, ih + bh + ore::s(12)});
            if (ImGui::IsItemActive()) citStack.damage = std::clamp(int((ImGui::GetIO().MousePos.x - p0.x) / bw * float(max) + 0.5f), 0, max);
            ore::text(t.citWearNew, ore::color::TextDim);
            std::string const worn = tr(t.citWearWorn, max);
            ImGui::SameLine(ImGui::GetCursorPosX() + bw - ImGui::CalcTextSize(worn.c_str()).x - ImGui::CalcTextSize(t.citWearNew).x - ImGui::GetStyle().ItemSpacing.x);
            ore::text(worn.c_str(), ore::color::TextDim);
        }

        // Every rule of this item, in order, condition by condition.
        ImGui::Spacing();
        ImGui::Separator();
        ore::text(tr(t.citItemRules, itemRules.size()).c_str(), ore::color::TextDim);
        hintMark(t.citItemRulesHint, true, "cit");
        ImGui::BeginChild("##itemrules", {0, std::max(ore::s(170), ImGui::GetContentRegionAvail().y)});
        for (int i : itemRules) {
            auto const& rf = citRules[size_t(i)];
            ImGui::PushID(i);
            auto const   checks = citkit::explain(*rf.rule, citStack);
            bool         all    = true, untested = false;
            for (auto const& c : checks) all &= c.ok, untested |= !c.known;
            ImVec2 const at = ImGui::GetCursorScreenPos();
            float const  rh = ore::s(52);
            if (ImGui::Selectable("##r", citSel == i, 0, {0, rh})) citSel = i, citListScroll = true;
            if (i == win && citScrolledTo != win) ImGui::SetScrollHereY(0.3f);
            auto*        dl = ImGui::GetWindowDrawList();
            float const  th = ore::s(32);
            if (java::Image const* img = citRuleIcon(*rf.rule)) {
                Preview3D::pixelArt(dl, true);
                float const v = img->height > img->width ? float(img->width) / float(img->height) : 1.f;
                dl->AddImage(preview.texture(img), {at.x + ore::s(4), at.y + ore::s(4)}, {at.x + ore::s(4) + th, at.y + ore::s(4) + th}, {0, 0}, {1, v});
                Preview3D::pixelArt(dl, false);
            }
            float             x    = at.x + th + ore::s(12);
            std::string const name = citkit::shortName(rf.path);
            std::string const tag  = untested ? std::string(t.citNotTested) : i == win ? std::string(t.citThisOne) : all && win >= 0 && i > win ? std::string(t.citEarlierWins) : std::string{};
            fonts::note(name), fonts::note(tag);
            dl->AddText({x, at.y + ore::s(3)}, ore::color::Text, name.c_str());
            if (!tag.empty())
                dl->AddText({x + ImGui::CalcTextSize(name.c_str()).x + ore::s(10), at.y + ore::s(3)}, i == win && !untested ? ore::color::GreenEdge : ore::color::Yellow, tag.c_str());
            // The conditions as chips: green met, red not.
            float cx = x;
            for (auto const& c : checks) {
                std::string const chip = std::string(checkLabel(c.what)) + " " + c.want;
                fonts::note(chip);
                ImVec2 const ts = ImGui::CalcTextSize(chip.c_str());
                float const  mk = ts.y * 0.8f; // the mark: a tick or a cross, drawn
                if (cx + ts.x + mk + ore::s(14) > at.x + ImGui::GetContentRegionAvail().x && cx > x) break;
                ImVec2 const c0{cx, at.y + ore::s(24)}, c1{cx + mk + ts.x + ore::s(14), at.y + ore::s(24) + ts.y + ore::s(4)};
                dl->AddRectFilled(c0, c1, !c.known ? ore::color::rgb(0x6B5A1E) : c.ok ? ore::color::rgb(0x2E6B34) : ore::color::rgb(0x7A2E2E), ore::s(3));
                ImVec2 const m0{c0.x + ore::s(5), c0.y + (c1.y - c0.y - mk) / 2};
                if (!c.known) dl->AddText({m0.x + mk * 0.25f, c0.y + ore::s(2)}, ore::color::Text, "?");
                else if (c.ok) dl->AddPolyline(std::array<ImVec2, 3>{ImVec2{m0.x, m0.y + mk * 0.55f}, ImVec2{m0.x + mk * 0.38f, m0.y + mk * 0.9f}, ImVec2{m0.x + mk, m0.y + mk * 0.1f}}.data(), 3, ore::color::Text, 0, ore::s(2));
                else {
                    dl->AddLine({m0.x + mk * 0.1f, m0.y + mk * 0.1f}, {m0.x + mk * 0.9f, m0.y + mk * 0.9f}, ore::color::Text, ore::s(2));
                    dl->AddLine({m0.x + mk * 0.9f, m0.y + mk * 0.1f}, {m0.x + mk * 0.1f, m0.y + mk * 0.9f}, ore::color::Text, ore::s(2));
                }
                dl->AddText({m0.x + mk + ore::s(4), c0.y + ore::s(2)}, ore::color::Text, chip.c_str());
                cx = c1.x + ore::s(6);
            }
            ImGui::PopID();
        }
        ImGui::EndChild();
        citScrolledTo = win;
    }

    // ---- the rule's settings ----

    static constexpr char const* kCitPreviewModel = "item/tessera_studio_cit_preview"; // a picture rule seen in 3D while painting

    // Opens the rule's icon in the painter, starting from the item's own icon when it has no file yet.
    void paintCitIcon() {
        auto const* f = citRule();
        if (!f || !f->rule || !editable()) return;
        std::string name = citkit::iconName(*f->rule);
        if (name.empty() && !f->rule->model.empty()) // a model: the picture it is drawn with (the first texture)
            if (auto text = src.readModel(f->rule->model)) {
                auto const j = Json::parse(*text, nullptr, false);
                if (j.is_object() && j.contains("textures") && j["textures"].is_object())
                    for (auto const& [k, v] : j["textures"].items())
                        if (k != "particle" && v.is_string() && !v.get<std::string>().starts_with("#")) {
                            name = v.get<std::string>();
                            if (name.starts_with("minecraft:")) name.erase(0, 10);
                            break;
                        }
            }
        if (name.empty()) return setMessage(T().citModelNoPaint, true);
        if (store.get(name).image.empty()) {
            java::Image const* own = itemPicture(f->rule->items.empty() ? "" : f->rule->items[0]);
            java::Image        img;
            if (own) img = *own;
            else img.width = img.height = 16, img.pixels.assign(256, 0);
            store.put(name, std::move(img), TextureStore::New);
        }
        // The 3D preview beside the canvas: the rule's model, or the picture held as a flat item (one pixel deep).
        ctmPaintFor.clear();
        javaBlock.clear(), jstate.clear(), bs.reset();
        if (!f->rule->model.empty()) modelPreview = f->rule->model;
        else {
            std::string const item = f->rule->items.empty() ? "" : f->rule->items[0];
            Json model = {{"textures", {{"0", name}, {"particle", name}}},
                          {"elements", extrudedElements(store.get(name).image, "0", 1.f)},
                          {"display", Json::parse(citkit::handDisplay(citkit::heldLikeTool(item)))}};
            modelOverrides[kCitPreviewModel] = model.dump();
            modelPreview = kCitPreviewModel;
        }
        flatView = false, viewDirty = true;
        openPainter(name);
        setMode(2);
    }

    std::string citUnsaved() const { // (as ctmUnsaved)
        for (auto const& f : citRules)
            if (f.path == citFormFor) return citChanged(f);
        return {};
    }
    std::string citChanged(citkit::RuleFile const& f) const {
        if (!editable()) return {};
        if (citRaw != citRawSaved) return citRaw;
        if (!f.rule) return {};
        std::string const text = citkit::writeForm(citForm, f.text);
        return text == f.text ? std::string{} : text;
    }

    void citRulePanel() {
        auto& t = T();
        auto const* f = citRule();
        if (!f) {
            ore::textWrapped(citRules.empty() ? t.citNone : t.citPickRule, ore::color::TextDim);
            return;
        }
        if (citFormFor != f->path) {
            keepCitDraft();
            citFormFor = f->path;
            citModelAsk = false;
            citRaw = citRawSaved = citFormText = f->text;
            citFileMoved = false;
            citForm = citkit::formOf(f->text);
            if (auto it = citDrafts.find(f->path); it != citDrafts.end()) {
                citFileMoved    = it->second.from != f->text;
                citRaw          = it->second.text;
                auto const form = citkit::formOf(citRaw);
                if (f->rule && citkit::writeForm(form, f->text) == citRaw) citForm = form, citRaw = f->text;
                citDrafts.erase(it);
            }
        }
        std::string const fileName = citkit::shortName(f->path);
        fonts::note(fileName);
        ore::text((fileName + (citHasChanges(f->path) ? " *" : "")).c_str(), ore::color::Text, fonts::bold());
        if (citFileMoved) ore::textWrapped(t.ruleFileMoved, ore::color::Yellow);
        if (auto const v = citkit::lostBackslash(f->text); !v.empty()) ore::textWrapped(tr(t.pfBackslash, v).c_str(), ore::color::Yellow);
        if (!f->rule) ore::textWrapped(tr(t.ctmCannotRead, f->error).c_str(), ore::color::Red);
        else
            for (auto const& w : f->rule->warnings) {
                fonts::note(w);
                ore::textWrapped(w.c_str(), ore::color::Yellow);
            }
        bool const ro = !editable();
        if (ImGui::BeginTabBar("##cittabs")) {
            if (f->rule && ImGui::BeginTabItem(t.ctmFormTab)) {
                citFormUi(*f, ro);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(t.ctmRawTab)) {
                ImGui::BeginDisabled(ro);
                if (ore::button("##citrawsave", t.save, ore::Variant::Primary, {0, 0}, citRaw == citRawSaved)) writeCitFile(f->path, citRaw);
                ImGui::SameLine();
                if (ore::button("##citrawrevert", t.codeRevert, ore::Variant::Dark, {0, 0}, citRaw == citRawSaved)) citRaw = citRawSaved;
                ImGui::EndDisabled();
                ImGuiInputTextFlags flags = ImGuiInputTextFlags_CallbackResize | ImGuiInputTextFlags_AllowTabInput;
                if (ro) flags |= ImGuiInputTextFlags_ReadOnly;
                ImGui::InputTextMultiline("##citraw", citRaw.data(), citRaw.capacity() + 1, ImGui::GetContentRegionAvail(), flags, growString, &citRaw);
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
    }

    void citFormUi(citkit::RuleFile const& f, bool ro) {
        auto& t = T();
        auto& r = *f.rule;
        // The icon, big, with the way to paint it.
        java::Image const* img = citRuleIcon(r);
        slot(img, ore::s(72));
        ImGui::SameLine(0, ore::s(12));
        ImGui::BeginGroup();
        std::string const iname = citkit::iconName(r);
        std::string const where = !r.model.empty() ? tr(t.citIconModel, r.model) : iname;
        fonts::note(where);
        ore::textWrapped(where.c_str(), ore::color::TextDim);
        if (!img && r.model.empty()) ore::textWrapped(t.citIconMissing, ore::color::Yellow);
        if (ore::button("##citpaint", t.citPaintIcon, ore::Variant::Secondary, {0, 0}, ro)) paintCitIcon();
        ImGui::EndGroup();
        ImGui::Spacing();

        ImGui::BeginDisabled(ro);
        float const w = ImGui::GetContentRegionAvail().x;
        ImGui::PushItemWidth(w);
        auto textField = [&](char const* label, char const* id, std::string& value, char const* hint = nullptr, char const* example = nullptr) {
            ore::text(label, ore::color::TextDim);
            if (hint) hintMark(hint, true, "cit");
            std::string const ex = example ? std::string(T().citExample) + example : std::string{};
            ImGui::InputTextWithHint(id, ex.c_str(), value.data(), value.capacity() + 1, ImGuiInputTextFlags_CallbackResize, growString, &value);
        };
        textField(t.citItems, "##items", citForm.items, t.citItemsHint, "diamond_sword iron_sword");
        ore::text(t.citIconKind, ore::color::TextDim);
        hintMark(t.citIconKindHint, true, "cit");
        int kind = citForm.model.empty() ? 0 : 1;
        if (segmented("citiconkind", {t.citIconPicture, t.citIconModelKind}, kind)) {
            if (kind == 0) citForm.model.clear();
            else if (citForm.model.empty()) citModelAsk = true; // pick or make one
        }
        if (kind == 0 && !citModelAsk) textField(t.citTexture, "##texture", citForm.texture, t.citTextureHint, "./excalibur");
        else citModelUi(f, ro);
        ore::text(t.citName, ore::color::TextDim);
        hintMark(t.citNameKindHint, true, "cit");
        char const* nameKinds[] = {t.citNameAny, t.citNameExact, t.citNamePattern, t.citNameRegex};
        if (ImGui::BeginCombo("##namekind", nameKinds[std::clamp(citForm.nameKind, 0, 3)])) {
            for (int k = 0; k < 4; ++k)
                if (ImGui::Selectable(nameKinds[k], citForm.nameKind == k)) citForm.nameKind = k;
            ImGui::EndCombo();
        }
        if (citForm.nameKind > 0) {
            std::string const ex = std::string(t.citExample) + (citForm.nameKind == 2 ? "*Excalibur*" : "Excalibur");
            ImGui::InputTextWithHint("##name", ex.c_str(), citForm.name.data(), citForm.name.capacity() + 1, ImGuiInputTextFlags_CallbackResize, growString, &citForm.name);
            if (citForm.nameKind >= 2) ImGui::Checkbox(t.citIgnoreCase, &citForm.nameIgnoreCase);
        }
        textField(t.citDamage, "##damage", citForm.damage, t.citDamageHint, "50%-100%");
        textField(t.citCount, "##stack", citForm.stackSize, t.citCountHint, "64");
        textField(t.citEnchantIds, "##ench", citForm.enchantIds, t.citEnchantHint, "sharpness");
        textField(t.citEnchantLevels, "##enchlv", citForm.enchantLevels, nullptr, "3-");
        textField(t.citPotion, "##potions", citForm.potions, nullptr, "healing strong_healing");
        ore::text(t.citWeight, ore::color::TextDim);
        hintMark(t.citWeightHint, true, "cit");
        ImGui::InputInt("##weight", &citForm.weight);
        ImGui::PopItemWidth();
        std::string const text    = citkit::writeForm(citForm, f.text);
        bool const        changed = text != f.text;
        ImGui::Spacing();
        if (citRaw != citRawSaved) ore::textWrapped(t.ruleRawChanged, ore::color::Yellow);
        if (ore::button("##citsave", t.save, ore::Variant::Primary, {0, 0}, !changed || citRaw != citRawSaved)) writeCitFile(f.path, text);
        ImGui::SameLine();
        if (ore::button("##citrevert", t.codeRevert, ore::Variant::Dark, {0, 0}, !changed)) citForm = citkit::formOf(f.text), citModelAsk = false;
        ImGui::SameLine();
        if (ore::button("##citdel", t.citDelete, ore::Variant::Destructive)) citDeleteAsk = true;
        ImGui::EndDisabled();
    }

    bool citModelAsk = false; // "3D model" chosen, no model named yet

    // The model of a 3D rule: one of the pack's, typed, or made from the icon; and the way to shape it.
    void citModelUi(citkit::RuleFile const& f, bool ro) {
        auto& t = T();
        auto& r = *f.rule;
        ore::text(t.citModel, ore::color::TextDim);
        hintMark(t.citModelHint, true, "cit");
        float const w = ImGui::GetContentRegionAvail().x;
        ImGui::SetNextItemWidth(w);
        if (ImGui::BeginCombo("##modelpick", citForm.model.empty() ? t.citPickModel : citForm.model.c_str(), ImGuiComboFlags_HeightLarge)) {
            for (auto const& m : packModels)
                if (m.starts_with("item/") && ImGui::Selectable(m.c_str(), citForm.model == m)) citForm.model = m, citModelAsk = false;
            ImGui::EndCombo();
        }
        ImGui::SetNextItemWidth(w);
        ImGui::InputTextWithHint("##model", (std::string(t.citExample) + "item/excalibur").c_str(), citForm.model.data(), citForm.model.capacity() + 1,
                                 ImGuiInputTextFlags_CallbackResize, growString, &citForm.model);
        if (!citForm.model.empty()) citModelAsk = false;
        ImGui::BeginDisabled(ro);
        if (ore::button("##citextrude", t.citMakeModel, ore::Variant::Secondary)) makeCitModel(f);
        if (ImGui::IsItemHovered()) ore::tooltip(t.citMakeModelHint);
        bool const own = !r.model.empty() && r.model == citForm.model && fileList("assets/minecraft/models/" + r.model + ".json") == 1
                      && std::find(packModels.begin(), packModels.end(), r.model) != packModels.end();
        ImGui::SameLine();
        if (ore::button("##citshape", t.citShapeModel, ore::Variant::Dark, {0, 0}, !own)) {
            startEditing(r.model);
            setMode(1);
        }
        if (!own && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ore::tooltip(t.citShapeModelNo);
        ImGui::EndDisabled();
    }

    // A model with thickness from the rule's icon (or the item's own), saved in the pack, and the rule
    // pointed at it.
    // A model with thickness from a picture, saved with its picture under `name` ("item/cit/x/y").
    bool writeExtrudedModel(std::string const& name, java::Image const& from, std::string const& item, float depth) {
        Json model = {{"textures", {{"0", "minecraft:" + name}, {"particle", "minecraft:" + name}}},
                      {"elements", extrudedElements(from, "0", depth)},
                      {"display", Json::parse(citkit::handDisplay(citkit::heldLikeTool(item)))},
                      {"tessera_studio", {{"kind", "extruded"}, {"depth", depth}, {"texture", "0"}}}};
        return writeFile(pack->folder / pathOf("assets/minecraft/textures/" + name + ".png"), java::encodePng(from))
            && writeFile(pack->folder / pathOf("assets/minecraft/models/" + name + ".json"), model.dump(2) + "\n");
    }

    void makeCitModel(citkit::RuleFile const& f) {
        if (!editable() || !f.rule) return;
        if (citFormFor == f.path && citRaw != citRawSaved) return setMessage(T().ruleRawChanged, true);
        auto const& r = *f.rule;
        std::string base = citkit::shortName(f.path);
        if (base.ends_with(".properties")) base.resize(base.size() - 11);
        std::string const  name = "item/cit/" + base; // the model and its picture share it
        java::Image const* from = r.model.empty() ? citRuleIcon(r) : nullptr;
        if (!from) from = itemPicture(r.items.empty() ? "" : r.items[0]);
        if (!from || from->empty()) return setMessage(T().citNoIcon, true);
        std::string const item = r.items.empty() ? "" : r.items[0];
        if (!writeExtrudedModel(name, *from, item, 1.f)) return setMessage(failText(T().ctmWriteFailed), true);
        citForm.model   = name;
        citForm.texture.clear();
        citModelAsk     = false;
        writeCitFile(f.path, citkit::writeForm(citForm, f.text));
        setMessage(tr(T().citModelMade, name), false);
    }

    void writeCitFile(std::string const& path, std::string const& text) {
        if (!editable()) return setMessage(T().needFolderPack, true);
        if (!writeFile(pack->folder / pathOf(path), text)) return setMessage(failText(T().ctmWriteFailed), true);
        setMessage(tr(T().saved, citkit::shortName(path)), false);
        citSelectAfter = path;
        if (citFormFor == path) citFormFor.clear();
        citDrafts.erase(path);
        for (auto& f : citRules) // (what is shown until the pack is read again)
            if (f.path == path) f.text = text, f.rule = cit::parse(path, text, f.error);
        reload();
    }

    void citAskDialogs() {
        auto& t = T();
        auto const* f = citRule();
        if (beginDialog("##citdelask", citDeleteAsk, 460)) {
            std::string const q = f ? tr(t.citDeleteAsk, citkit::shortName(f->path)) : std::string{};
            fonts::note(q);
            ore::textWrapped(q.c_str());
            ImGui::Spacing();
            if (ore::button("##yes", t.ctmDeleteYes, ore::Variant::Destructive) && f && editable()) {
                std::vector<fs::path> files{pack->folder / pathOf(f->path)};
                // Its picture too, when it sits under optifine/cit and no other rule uses it.
                if (f->rule && f->rule->texture.starts_with("assets/minecraft/optifine/cit/")) {
                    bool shared = false;
                    for (auto const& o : citRules)
                        shared |= &o != f && o.rule && o.rule->texture == f->rule->texture;
                    if (!shared) files.push_back(pack->folder / pathOf(f->rule->texture));
                }
                std::error_code ec;
                for (auto const& file : files)
                    if (fs::exists(file, ec)) moveToRecycleBin(file);
                setMessage(tr(t.deleted, citkit::shortName(f->path)), false);
                citDeleteAsk = false;
                citFormFor.clear(), citDrafts.erase(f->path);
                reload();
            }
            ImGui::SameLine();
            if (ore::button("##no", t.cancel) || ImGui::IsKeyPressed(ImGuiKey_Escape)) citDeleteAsk = false;
            ImGui::EndPopup();
        }
    }

    // ---- the wizard ----

    void startCitWizard() {
        citWizOpen = true;
        citWizSearch[0] = citWizName[0] = citWizFolder[0] = 0;
        citWizItem.clear();
        citWizKind = 0, citWizStages = 4, citWizNameKind = 0;
        citWizEnchants.clear();
        citWiz3D = false, citWizDepth = 1.f;
    }

    struct CitWizFile {
        std::string name;  // file name without extension
        std::string text;  // the .properties
        std::string about; // its condition in words
    };
    static std::string slugOf(std::string const& s) {
        std::string out;
        for (unsigned char c : s) {
            if (std::isalnum(c)) out += char(std::tolower(c));
            else if (c >= 0x80) out += char(c); // keep other scripts as they are
            else if (!out.empty() && out.back() != '_') out += '_';
        }
        while (!out.empty() && out.back() == '_') out.pop_back();
        return out.empty() ? "icon" : out;
    }
    std::vector<CitWizFile> citWizFiles() {
        auto& t = T();
        std::vector<CitWizFile> out;
        if (citWizItem.empty()) return out;
        auto make = [&](std::string name, citkit::Form form, std::string about) {
            form.items = citWizItem;
            if (citWiz3D) form.model = "item/cit/" + slugOf(citWizFolder) + "/" + name;
            else form.texture = "./" + name;
            out.push_back({name, citkit::writeForm(form, "type=item\n"), std::move(about)});
        };
        switch (citWizKind) {
        case 0: { // a name
            std::string const n = citWizName;
            if (n.empty()) break;
            citkit::Form form;
            form.nameKind = citWizNameKind == 0 ? 1 : 2;
            form.name     = citWizNameKind == 0 ? n : "*" + n + "*";
            form.nameIgnoreCase = citWizNameKind == 1;
            make(slugOf(n), form, tr(citWizNameKind == 0 ? t.citWizNameIs : t.citWizNameHas, n));
            break;
        }
        case 1: { // wear stages
            if (citkit::maxDamage(citWizItem) <= 0) break;
            int const n = std::clamp(citWizStages, 2, 6);
            for (int k = 0; k < n; ++k) {
                int const lo = k * 100 / n, hi = k == n - 1 ? 100 : (k + 1) * 100 / n - 1;
                citkit::Form form;
                form.damage = std::format("{}%-{}%", lo, hi);
                make(std::format("{}_{}", citWizItem, k + 1), form, tr(t.citWizStageIs, k + 1, lo, hi));
            }
            break;
        }
        case 2: // enchantments
            for (auto const& e : citkit::enchantments()) {
                if (!citWizEnchants.contains(e)) continue;
                citkit::Form form;
                form.enchantIds = e;
                make(e, form, tr(t.citWizEnchantIs, enchantLabel(e)));
            }
            break;
        default: make(citWizItem, {}, t.citWizAlwaysIs);
        }
        return out;
    }

    // A little picture of a kind: the item's icon, an arrow with the condition, and a new icon.
    void citKindPicture(ImDrawList* dl, ImVec2 at, float h, int kind, java::Image const* own) {
        float const s = h * 0.7f, y = at.y + (h - s) / 2;
        auto icon = [&](float x, float hue, float shade) {
            dl->AddRectFilled({x, y}, {x + s, y + s}, ore::color::rgb(0x8B8B8B));
            if (!own) return;
            Preview3D::pixelArt(dl, true);
            float const v = own->height > own->width ? float(own->width) / float(own->height) : 1.f;
            ImU32 const tint = hue < 0 ? IM_COL32(255, 255, 255, 255) : ImGui::ColorConvertFloat4ToU32(ImColor::HSV(hue, 0.55f, shade));
            dl->AddImage(preview.texture(own), {x + 2, y + 2}, {x + s - 2, y + s - 2}, {0, 0}, {1, v}, tint);
            Preview3D::pixelArt(dl, false);
        };
        icon(at.x, -1, 1);
        float const ax = at.x + s + ore::s(6), aw = ore::s(26);
        dl->AddLine({ax, at.y + h / 2}, {ax + aw, at.y + h / 2}, ore::color::TextDim, 2);
        dl->AddTriangleFilled({ax + aw + 6, at.y + h / 2}, {ax + aw - 2, at.y + h / 2 - 5}, {ax + aw - 2, at.y + h / 2 + 5}, ore::color::TextDim);
        float const x2 = ax + aw + ore::s(12);
        switch (kind) {
        case 1: // stages: a few icons
            for (int k = 0; k < 3; ++k) icon(x2 + float(k) * (s + 3), 0.08f, 1.f - 0.25f * float(k));
            break;
        case 2: // one per enchantment
            for (int k = 0; k < 3; ++k) icon(x2 + float(k) * (s + 3), 0.15f + 0.3f * float(k), 1.f);
            break;
        default: icon(x2, kind == 0 ? 0.6f : 0.3f, 1.f);
        }
    }

    void citWizard() {
        auto& t = T();
        if (!beginDialog("##citwiz", citWizOpen, 1040)) return;
        ore::text(t.citWizTitle, ore::color::Text, fonts::title());
        ImGui::Spacing();
        float const col = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2) / 3;
        // 1. The item.
        ImGui::BeginGroup();
        ore::text(t.citWizItem, ore::color::TextDim);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ore::searchField("##wizsearch", citWizSearch, sizeof(citWizSearch), t.citSearchItems, col);
        ImGui::BeginChild("##wizitems", {col, ore::s(400)}, ImGuiChildFlags_Borders);
        std::string const               needle = citWizSearch;
        std::vector<std::string const*> shown;
        for (auto const& i : citItems())
            if (needle.empty() || containsNoCase(i, needle) || containsNoCase(names.name(i), needle)) shown.push_back(&i);
        ImGuiListClipper clip;
        clip.Begin(int(shown.size()), ore::s(27));
        while (clip.Step())
            for (int k = clip.DisplayStart; k < clip.DisplayEnd; ++k) {
                std::string const& i = *shown[size_t(k)];
                ImGui::PushID(i.c_str());
                ImVec2 const at = ImGui::GetCursorScreenPos();
                if (citWizItem == i) chosenMark(ImGui::GetWindowDrawList(), at, {at.x + ImGui::GetContentRegionAvail().x, at.y + ore::s(26)});
                if (ImGui::Selectable("##wi", citWizItem == i, 0, {0, ore::s(26)})) {
                    citWizItem = i;
                    std::snprintf(citWizFolder, sizeof(citWizFolder), "%s", i.c_str());
                    if (citWizKind == 1 && citkit::maxDamage(i) <= 0) citWizKind = 0;
                }
                auto* dl = ImGui::GetWindowDrawList();
                if (java::Image const* img = itemPicture(i)) {
                    Preview3D::pixelArt(dl, true);
                    float const v = img->height > img->width ? float(img->width) / float(img->height) : 1.f;
                    dl->AddImage(preview.texture(img), {at.x + ore::s(2), at.y + ore::s(3)}, {at.x + ore::s(22), at.y + ore::s(23)}, {0, 0}, {1, v});
                    Preview3D::pixelArt(dl, false);
                }
                std::string const l = itemLabel(i);
                fonts::note(l);
                dl->AddText({at.x + ore::s(30), at.y + ore::s(4)}, ore::color::Text, l.c_str());
                ImGui::PopID();
            }
        ImGui::EndChild();
        ImGui::EndGroup();
        ImGui::SameLine();

        // 2. The kind, each with a little picture.
        ImGui::BeginGroup();
        ore::text(t.citWizKind, ore::color::TextDim);
        ImGui::BeginChild("##wizkinds", {col, ore::s(430)}, ImGuiChildFlags_Borders);
        java::Image const* own = citWizItem.empty() ? nullptr : itemPicture(citWizItem);
        char const* kinds[]  = {t.citKindName, t.citKindWear, t.citKindEnchant, t.citKindAlways};
        char const* abouts[] = {t.citKindNameAbout, t.citKindWearAbout, t.citKindEnchantAbout, t.citKindAlwaysAbout};
        for (int k = 0; k < 4; ++k) {
            ImGui::PushID(k);
            bool const   wears = citWizItem.empty() || citkit::maxDamage(citWizItem) > 0;
            bool const   off   = k == 1 && !wears;
            ImVec2 const at    = ImGui::GetCursorScreenPos();
            float const  picH  = ore::s(40), wrap = col - ore::s(36);
            ImVec2 const ds    = ImGui::CalcTextSize(abouts[k], nullptr, false, wrap);
            ImGui::BeginDisabled(off);
            if (ImGui::Selectable("##k", citWizKind == k, 0, {0, picH + ImGui::GetTextLineHeight() + ds.y + ore::s(16)})) citWizKind = k;
            ImGui::EndDisabled();
            auto* dl = ImGui::GetWindowDrawList();
            if (citWizKind == k) chosenMark(dl, at, ImGui::GetItemRectMax());
            fonts::note(kinds[k]);
            dl->AddText(fonts::bold(), fonts::bold()->FontSize, {at.x + ore::s(4), at.y + ore::s(2)}, off ? ore::color::TextDim : ore::color::Text, kinds[k]);
            citKindPicture(dl, {at.x + ore::s(4), at.y + ImGui::GetTextLineHeight() + ore::s(6)}, picH, k, own);
            dl->AddText(nullptr, 0, {at.x + ore::s(4), at.y + ImGui::GetTextLineHeight() + picH + ore::s(10)}, ore::color::TextDim,
                        off ? t.citKindWearNo : abouts[k], nullptr, wrap);
            ImGui::PopID();
        }
        ImGui::EndChild();
        ImGui::EndGroup();
        ImGui::SameLine();

        // 3. The kind's settings and what gets made.
        ImGui::BeginGroup();
        ore::text(t.citWizDetails, ore::color::TextDim);
        ImGui::PushItemWidth(col);
        if (citWizKind == 0) {
            ImGui::InputTextWithHint("##wizname", "Excalibur", citWizName, sizeof(citWizName));
            int nk = citWizNameKind;
            if (segmented("wiznamekind", {t.citWizNameExact, t.citWizNameContains}, nk)) citWizNameKind = nk;
        } else if (citWizKind == 1) {
            ore::text(t.citWizStages, ore::color::TextDim);
            ImGui::SliderInt("##stages", &citWizStages, 2, 6);
        } else if (citWizKind == 2) {
            ImGui::BeginChild("##wizench", {col, ore::s(150)}, ImGuiChildFlags_Borders);
            for (auto const& e : citkit::enchantments()) {
                bool on = citWizEnchants.contains(e);
                std::string const l = enchantLabel(e) + "  " + e;
                fonts::note(l);
                if (ImGui::Checkbox(l.c_str(), &on)) on ? (void)citWizEnchants.insert(e) : (void)citWizEnchants.erase(e);
            }
            ImGui::EndChild();
        }
        ore::text(t.citIconKind, ore::color::TextDim);
        int ik = citWiz3D ? 1 : 0;
        if (segmented("wizicon", {t.citIconPicture, t.citIconModelKind}, ik)) citWiz3D = ik == 1;
        if (citWiz3D) {
            ore::text(t.citWizDepth, ore::color::TextDim);
            ImGui::SliderFloat("##wizdepth", &citWizDepth, 0.5f, 4.f, t.citWizDepthFmt);
            citWizDepth = std::round(std::clamp(citWizDepth, 0.5f, 4.f) * 2) / 2;
        }
        ore::text(t.citWizFolder, ore::color::TextDim);
        ImGui::InputText("##wizfolder", citWizFolder, sizeof(citWizFolder));
        ImGui::PopItemWidth();
        auto const files = citWizFiles();
        ore::text(tr(t.citWizWillMake, files.size()).c_str(), ore::color::TextDim);
        ImGui::BeginChild("##wizfiles", {col, ore::s(130)}, ImGuiChildFlags_Borders);
        for (auto const& f : files) {
            std::string const l = f.name + ".properties · " + f.about;
            fonts::note(l);
            ore::textWrapped(l.c_str(), ore::color::Text);
        }
        ImGui::EndChild();
        ore::textWrapped(citWiz3D ? t.citWizModelNote : t.citWizIconNote, ore::color::TextDim);
        std::string const folder = slugOf(citWizFolder);
        bool              clash  = false;
        for (auto const& f : files) {
            std::error_code ec;
            clash |= editable() && fs::exists(pack->folder / pathOf(std::string(citkit::kDir) + folder + "/" + f.name + ".properties"), ec);
        }
        if (clash) ore::textWrapped(t.ctmWizExists, ore::color::Yellow);
        ImGui::EndGroup();

        ImGui::Spacing();
        if (ore::button("##make", t.create, ore::Variant::Primary, {0, 0}, files.empty() || !editable())) {
            int  wrote = 0;
            java::Image start;
            if (own) start = *own;
            else start.width = start.height = 16, start.pixels.assign(256, 0);
            for (auto const& f : files) {
                std::string const base = std::string(citkit::kDir) + folder + "/" + f.name;
                if (!writeFile(pack->folder / pathOf(base + ".properties"), f.text)) continue;
                std::error_code ec;
                if (citWiz3D) {
                    std::string const name = "item/cit/" + folder + "/" + f.name;
                    if (!fs::exists(pack->folder / pathOf("assets/minecraft/models/" + name + ".json"), ec)) writeExtrudedModel(name, start, citWizItem, citWizDepth);
                } else if (!fs::exists(pack->folder / pathOf(base + ".png"), ec)) writeFile(pack->folder / pathOf(base + ".png"), java::encodePng(start));
                ++wrote;
                if (wrote == 1) citSelectAfter = base + ".properties";
            }
            setMessage(tr(t.citWizMade, wrote), wrote == 0);
            citWizOpen = false;
            citItemList.clear();
            reload();
        }
        ImGui::SameLine();
        if (ore::button("##cancel", t.cancel) || ImGui::IsKeyPressed(ImGuiKey_Escape)) citWizOpen = false;
        ImGui::EndPopup();
    }
