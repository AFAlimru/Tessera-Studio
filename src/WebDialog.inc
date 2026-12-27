// Tessera Studio - the 匯出網頁預覽 (export web preview) dialog. Included inside StudioApp::Impl.
// The page is made on its own thread as soon as the dialog opens and again when a choice changes, so
// its real size and the game's pictures it holds are known before anything is written; saving only
// writes it. WebExport.* makes the page.

    struct WebJob {
        WebOptions                          options;
        std::shared_ptr<Baked const>        of;
        std::atomic<float>                  progress{0};
        std::atomic<bool>                   cancel{false};
        std::future<std::optional<WebPage>> page; // last: done before the rest goes
        ~WebJob() {
            cancel = true;
            if (page.valid()) page.wait();
        }
    };
    bool                         webOpen  = false;
    int                          webScope = 0; // 0 every block, 1 the one shown, 2 the chosen ones
    WebOptions                   webOptions;   // items and plain colours (its blocks follow webScope)
    std::set<std::string>        webChosen;
    char                         webSearch[96]{};
    std::unique_ptr<WebJob>      webJob;
    std::optional<WebPage>       webPage; // made, for webMade from webOf
    WebOptions                   webMade;
    std::shared_ptr<Baked const> webOf;

    WebSource webSource() const { return {pack, vanilla, game, baked}; }

    void startWebExport() {
        if (!pack) return;
        if ((painter.dirty() && !savePainter()) || !savePartsNow()) return;
        webOpen = true;
        if (webScope == 1) webScope = 0;
        webSearch[0] = 0;
    }

    // Takes a finished page in, and makes one for the choices as they are now.
    void webTick(WebOptions const& want, bool possible) {
        if (webJob && webJob->page.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            if (auto p = webJob->page.get(); p && !webJob->cancel) webPage = std::move(p), webMade = webJob->options, webOf = webJob->of;
            webJob.reset();
        }
        bool const waiting = baking || rebakeAt > 0 || pendingOpen;
        if (webJob) {
            if (!possible || waiting || !(webJob->options == want) || webJob->of != baked) webJob->cancel = true; // and again once it has stopped
            return;
        }
        if (!possible || waiting || !baked || (webPage && webMade == want && webOf == baked)) return;
        webPage.reset();
        webJob          = std::make_unique<WebJob>();
        webJob->options = want;
        webJob->of      = baked;
        webJob->page    = std::async(std::launch::async, [j = webJob.get(), s = webSource()] { return buildWebPage(s, j->options, &j->progress, &j->cancel); });
    }

    static std::string sizeText(size_t bytes) {
        return bytes >= 1024 * 1024 ? std::format("{:.1f} MB", double(bytes) / 1048576.0) : std::format("{} KB", (bytes + 1023) / 1024);
    }

    void saveWebPage(bool openIt) {
        std::wstring name = pack->folder.empty() ? pack->path.stem().wstring() : pack->folder.filename().wstring();
        auto         out  = pickPath(window, Pick::SaveWeb, name + L".html");
        if (!out || !webPage) return;
        if (!writeFile(*out, webPage->html)) return setMessage(T().exportFailed, true);
        setMessage(tr(T().webSaved, u8(*out), sizeText(webPage->html.size())), false);
        if (openIt) ShellExecuteW(nullptr, L"open", out->c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        webOpen = false;
    }

    void webDialog() {
        auto& t = T();
        float const tall = ImGui::GetMainViewport()->Size.y - ore::s(24); // in a low window it scrolls
        if (webOpen) ImGui::SetNextWindowSizeConstraints({0, 0}, {FLT_MAX, tall});
        if (!beginDialog("##web", webOpen, 600, true)) {
            if (webOpen) return;
            webPage.reset(), webOf.reset(); // closed: nothing is kept
            if (webJob) webJob->cancel = true, webTick({}, false);
            return;
        }
        ore::text(t.webTitle, ore::color::Text, fonts::title());
        ore::textWrapped(t.webAbout, ore::color::TextDim);
        ImGui::Spacing();

        // What goes in.
        std::vector<std::string> const all      = baked ? webBlocks(*baked) : std::vector<std::string>{};
        bool const                     hasShown = std::find(all.begin(), all.end(), javaBlock) != all.end();
        auto choice = [&](int value, std::string const& label) {
            fonts::note(label);
            if (ImGui::RadioButton((label + "##web" + std::to_string(value)).c_str(), webScope == value)) webScope = value;
        };
        choice(0, tr(t.webAll, all.size()));
        if (hasShown) choice(1, tr(t.webOne, displayName(javaBlock)));
        else if (webScope == 1) webScope = 0;
        choice(2, tr(t.webSome, webChosen.size()));
        if (webScope == 2) {
            ore::searchField("##websearch", webSearch, sizeof(webSearch), t.search, ImGui::GetContentRegionAvail().x);
            ImGui::BeginChild("##webblocks", {0, ore::s(150)}, ImGuiChildFlags_Borders);
            for (auto const& b : all) {
                std::string const label = displayName(b) + "  " + b;
                if (!containsNoCase(label, webSearch)) continue;
                bool on = webChosen.contains(b);
                if (ImGui::Checkbox((label + "##w" + b).c_str(), &on)) {
                    if (on) webChosen.insert(b);
                    else webChosen.erase(b);
                }
            }
            ImGui::EndChild();
        }
        ImGui::Spacing();
        ImGui::BeginDisabled(webScope == 1); // one block: no items
        ImGui::Checkbox(t.webItems, &webOptions.items);
        ImGui::EndDisabled();
        ImGui::Checkbox(t.webFlat, &webOptions.flatVanilla);
        if (ImGui::IsItemHovered()) ore::tooltip(t.webFlatTip);

        WebOptions want = webOptions;
        if (webScope == 1) want.blocks = {javaBlock}, want.items = false;
        else if (webScope == 2) {
            std::copy_if(all.begin(), all.end(), std::inserter(want.blocks, want.blocks.end()), [&](std::string const& b) { return webChosen.contains(b); });
        }
        bool const possible = webScope != 2 || !want.blocks.empty(); // an empty set would mean every block
        webTick(want, possible);

        // What it comes to.
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        bool const ready = possible && webPage && webMade == want && webOf == baked && (webPage->blocks || webPage->items);
        if (!possible) ore::text(t.webChoose, ore::color::TextDim);
        else if (webPage && webMade == want) {
            WebPage const&    p    = *webPage;
            std::string const line = ready ? tr(t.webSize, sizeText(p.html.size()), p.blocks, p.items, p.pictures) : std::string(t.webNothing);
            fonts::note(line);
            ore::text(line.c_str(), ore::color::Text, fonts::bold());
            if (p.html.size() > kWebPageLarge) ore::textWrapped(t.webLarge, ore::color::Yellow);
            if (ready) {
                std::string const vanillaLine = p.vanilla.empty() ? std::string(t.webNoVanilla) : tr(webMade.flatVanilla ? t.webVanillaFlat : t.webVanilla, p.vanilla.size());
                fonts::note(vanillaLine);
                ore::textWrapped(vanillaLine.c_str());
                if (!p.vanilla.empty()) {
                    ImGui::BeginChild("##webvanilla", {0, ore::s(84)}, ImGuiChildFlags_Borders);
                    ImGuiListClipper clip;
                    clip.Begin(int(p.vanilla.size()));
                    while (clip.Step())
                        for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) ore::text(p.vanilla[size_t(i)].c_str(), ore::color::TextDim);
                    ImGui::EndChild();
                }
            }
        } else if (webJob || baking || !baked) {
            ImGui::ProgressBar(webJob ? webJob->progress.load() : 0.f, {-1, 0}, webJob ? t.webMaking : t.baking);
        } else ore::text(t.webNothing, ore::color::TextDim);
        ore::textWrapped(t.webRights, ore::color::Yellow);
        ImGui::Spacing();
        if (ore::button("##websave", t.webSave, ore::Variant::Primary, {0, 0}, !ready)) saveWebPage(false);
        ImGui::SameLine();
        if (ore::button("##webopen", t.webSaveOpen, ore::Variant::Secondary, {0, 0}, !ready)) saveWebPage(true);
        ImGui::SameLine();
        if (ore::button("##webcancel", t.cancel, ore::Variant::Dark) || ImGui::IsKeyPressed(ImGuiKey_Escape)) webOpen = false;
        ImGui::EndPopup();
    }
