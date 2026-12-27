    // The Check panel: what the block bake found, then the files it does not read (PackCheck.h).

    // The bake's words are English, in a few shapes; the common ones are said in the user's language.
    std::string problemText(std::string const& p) const {
        auto& t     = T();
        auto  split = [&](char const* mark, char const* say) -> std::optional<std::string> {
            auto const at = p.find(mark);
            if (at == std::string::npos) return std::nullopt;
            return tr(say, p.substr(0, at), p.substr(at + std::strlen(mark)));
        };
        if (auto s = split(": missing model ", t.pbMissingModel)) return *s;
        if (auto s = split(": cannot be read (", t.pbUnreadable)) {
            if (s->ends_with(')')) s->pop_back();
            return *s;
        }
        if (p.ends_with(" not found (ignored)"))
            if (auto const at = p.find(": parent "); at != std::string::npos) return tr(t.pbNoParent, p.substr(0, at), p.substr(at + 9, p.size() - at - 9 - 20));
        if (p.ends_with(": no blockstate")) return tr(t.pbNoStates, p.substr(0, p.size() - 15));
        if (p.ends_with(": no mapping")) return tr(t.pbNoBlock, p.substr(0, p.size() - 12));
        return p;
    }
    std::string problemText(FileProblem const& p) const {
        auto& t = T();
        using K = FileProblem::Kind;
        switch (p.kind) {
        case K::NotJson: return t.pfNotJson;
        case K::Broken: return tr(t.pfBroken, p.detail);
        case K::TilesMissing: return tr(t.pfTiles, p.count, p.detail.substr(p.detail.rfind('/') + 1));
        case K::PictureMissing: return tr(t.pfPicture, p.detail);
        case K::ModelMissing: return tr(t.missingModel, p.detail);
        case K::LostBackslash: return tr(t.pfBackslash, p.detail);
        default: return p.detail;
        }
    }
    static bool keptShape(FileProblem const& p) { return p.kind == FileProblem::Kind::NeighbourShape || p.kind == FileProblem::Kind::GameDrawn; }

    // A block state file that is not JSON is told once, with its file.
    bool toldByFile(std::string const& p) const {
        return p.ends_with(": no blockstate") && std::any_of(baked->fileProblems.begin(), baked->fileProblems.end(), [&](auto const& f) {
                   return f.kind == FileProblem::Kind::NotJson && f.path == stateFile(p.substr(0, p.size() - 15));
               });
    }
    size_t problemCount() const {
        if (!baked) return 0;
        size_t n = baked->missingTextures.size();
        for (auto const& p : baked->result.problems) n += !toldByFile(p);
        for (auto const& p : baked->fileProblems) n += !keptShape(p);
        return n;
    }

    void openProblemFile(FileProblem const& p) {
        bool const ctm = p.path.find("/ctm/") != std::string::npos, cit = p.path.find("/cit/") != std::string::npos;
        if (p.path.ends_with(".properties") && (ctm || cit)) {
            if (ctm) ctmSelectAfter = p.path, ctmLoaded = false, setMode(5);
            else citSelectAfter = p.path, citLoaded = false, setMode(6);
        } else openCode(p.path);
    }

    void checkPane() {
        auto& t = T();
        if (!baked) {
            ore::textWrapped(t.baking, ore::color::TextDim);
            return;
        }
        auto const& res = baked->result;
        std::set<std::string> blocksBaked;
        for (auto const& r : baked->rules) blocksBaked.insert(r.value("block", std::string{}));
        ore::textWrapped(tr(t.summary, res.ruleCount, blocksBaked.size(), res.textures.size()).c_str());
        ImGui::Spacing();
        // The blocks.
        std::vector<std::string> blockProblems;
        for (auto const& p : res.problems)
            if (!toldByFile(p)) blockProblems.push_back(problemText(p));
        ore::text(std::format("{} ({})", t.problemsBlocks, blockProblems.size()).c_str(), blockProblems.empty() ? ore::color::Text : ore::color::Yellow, fonts::bold());
        if (blockProblems.empty()) ore::text(t.noProblemsBlocks, ore::color::TextDim);
        for (auto const& p : blockProblems) {
            fonts::note(p);
            ore::textWrapped(("• " + p).c_str(), ore::color::TextDim);
        }
        // The rules and the other files, each with a way to it.
        std::vector<FileProblem const*> files, kept;
        for (auto const& p : baked->fileProblems) (keptShape(p) ? kept : files).push_back(&p);
        ImGui::Spacing();
        ore::text(std::format("{} ({})", t.problemsFiles, files.size()).c_str(), files.empty() ? ore::color::Text : ore::color::Yellow, fonts::bold());
        if (files.empty()) ore::textWrapped(t.noProblemsFiles, ore::color::TextDim);
        constexpr size_t kMost = 200; // (a pack for another mod can have thousands)
        for (size_t i = 0; i < files.size() && i < kMost; ++i) {
            auto const& p = *files[i];
            ImGui::PushID(int(i));
            std::string const name = p.path.starts_with("assets/minecraft/") ? p.path.substr(17) : p.path, text = problemText(p);
            fonts::note(name), fonts::note(text);
            if (ImGui::SmallButton(name.c_str())) openProblemFile(p);
            ore::textWrapped(text.c_str(), p.kind == FileProblem::Kind::Warning ? ore::color::TextDim : ore::color::Yellow);
            ImGui::PopID();
        }
        if (files.size() > kMost) ore::text(tr(t.pfMore, files.size() - kMost).c_str(), ore::color::TextDim);
        ImGui::Spacing();
        ore::text(std::format("{} ({})", t.missingTextures, baked->missingTextures.size()).c_str(), ore::color::Text, fonts::bold());
        for (auto const& n : baked->missingTextures)
            if (ImGui::SmallButton(n.c_str())) focusTexture = n, go(Details);
        // Blocks changed here whose shape stays the game's.
        if (!kept.empty()) {
            ImGui::Spacing();
            ore::text(std::format("{} ({})", t.keptShapes, kept.size()).c_str(), ore::color::Text, fonts::bold());
            ore::textWrapped(t.keptShapesNote, ore::color::TextDim);
            for (size_t i = 0; i < kept.size() && i < kMost; ++i)
                if (ImGui::SmallButton(kept[i]->detail.c_str())) {
                    chooseBlock(kept[i]->detail);
                    go(Details);
                }
        }
        if (!baked->fromGame.empty()) {
            ImGui::Spacing();
            ore::text(tr(t.fromGameCount, baked->fromGame.size()).c_str(), ore::color::TextDim);
        }
        ImGui::Spacing();
        ore::textWrapped(t.checkNotCovered, ore::color::TextDim);
    }
