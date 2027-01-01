// Tessera Studio - the 遊戲內檢查 (in-game check) panel. Included inside StudioApp::Impl.
// What the linked game sends back through files in its mods/Tessera/data folder (Tessera's
// src/game/StudioLink.*): whether it runs, the last load's report (what was taken in, the warnings
// and errors), the block looked at when F3+S was pressed; and a picture of the game's window
// to set beside the 3D view.

    struct GameStatus {
        bool     present = false; // the file exists
        bool     known   = false; // ... and this Studio reads its version
        DWORD    pid     = 0;
        int64_t  written = 0; // unix ms
        bool     inWorld = false, loading = false;
        int64_t  report  = 0;
    };
    struct GameProblem {
        bool        error = false;
        std::string text;
        std::string file; // the open pack's file it names, or ""
    };
    struct GameReport {
        std::string                                   reason;
        int64_t                                       finished = 0, ms = 0;
        std::vector<std::pair<std::string, size_t>>   counts;
        std::vector<GameProblem>                      problems;
        size_t                                        dropped = 0;
    };
    static constexpr int      kGameLink = 1; // the file version this Studio reads (Tessera's kLinkVersion)
    fs::path                  gameFor;       // the game all of this is about
    GameStatus                gameStatus;
    std::optional<GameReport> gameReport;
    bool                      gameAlive = false;
    double                    gameNextPoll = 0;
    fs::file_time_type        gameStatusTime{}, gameReportTime{}, gamePickTime{};
    bool                      gamePickSeen = false; // the pick file as it was when Studio started is not a request
    std::string               gamePick;             // "grass_block · 4312, -61, 4149"
    std::string               gamePickNote;         // why it could not be followed
    char                      gameFilter[96] = {};
    bool                      gameErrorsOnly = false;
    std::unique_ptr<java::Image> gameShot;
    std::string               gameShotNote;
    int64_t                   gameShotForReport = 0; // the report the last automatic picture was taken after
    struct ShotJob {
        std::atomic<bool>            done{false};
        std::unique_ptr<java::Image> image; // null: it did not work
    };
    std::shared_ptr<ShotJob> gameShotJob; // the picture being taken
    double                   gameShotAsked = 0;

    fs::path gameData() const { return settings.liveGame / "data"; }

    // `written`: when the game last wrote its status. A process started after that only got the same number.
    static bool processAlive(DWORD pid, int64_t written) {
        if (!pid) return false;
        HANDLE const h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!h) return false;
        DWORD code = 0;
        bool  alive = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE;
        FILETIME made{}, gone{}, kernel{}, user{};
        if (alive && written > 0 && GetProcessTimes(h, &made, &gone, &kernel, &user)) {
            int64_t const ms = ((int64_t(made.dwHighDateTime) << 32 | made.dwLowDateTime) - 116444736000000000ll) / 10000; // 1601 -> unix
            alive = ms <= written + 2000;
        }
        CloseHandle(h);
        return alive;
    }
    // Read at once and in nobody's way: the game replaces these files at any moment.
    static std::optional<nlohmann::json> readJsonFile(fs::path const& file) {
        HANDLE const h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) return std::nullopt;
        std::string text;
        char        part[16384];
        DWORD       got = 0;
        bool        ok  = false;
        while ((ok = ReadFile(h, part, sizeof part, &got, nullptr)) && got) text.append(part, got);
        CloseHandle(h);
        if (!ok) return std::nullopt;
        auto j = nlohmann::json::parse(text, nullptr, false);
        if (j.is_discarded() || !j.is_object()) return std::nullopt;
        return j;
    }
    // The file when it changed since `seen`; one that could not be read is tried again at the next look.
    static std::optional<nlohmann::json> readChanged(fs::path const& file, fs::file_time_type& seen, std::error_code& ec) {
        auto const t = fs::last_write_time(file, ec);
        if (ec || t == seen) return std::nullopt;
        auto j = readJsonFile(file);
        if (j) seen = t;
        return j;
    }

    // Another game (or none): nothing of the old one stays.
    void forgetGame() {
        gameStatus = {}, gameReport.reset(), gameAlive = false, gameNextPoll = 0;
        gameStatusTime = gameReportTime = gamePickTime = {}, gamePickSeen = false;
        gamePick.clear(), gamePickNote.clear();
        if (gameShot) preview.forget(gameShot.get()), gameShot.reset();
        gameShotNote.clear(), gameShotForReport = 0, gameShotJob.reset();
    }

    // Twice a second, whatever panel is showing (a pick moves the editor even when the panel is shut).
    // Between frames: a new picture lets go of the old one's texture, which a frame being built may use.
    void gameTick() {
        if (settings.liveGame != gameFor) gameFor = settings.liveGame, forgetGame();
        if (settings.liveGame.empty()) return;
        takeShotDone();
        double const now = ImGui::GetTime();
        if (now < gameNextPoll) return;
        gameNextPoll = now + 0.5;
        std::error_code ec;
        fs::path const  dir = gameData();
        if (auto j = readChanged(dir / "studio_status.json", gameStatusTime, ec)) {
            gameStatus         = {};
            gameStatus.present = true;
            gameStatus.known   = valueOr(*j, "link", 0) == kGameLink;
            if (gameStatus.known) {
                gameStatus.pid     = valueOr(*j, "pid", DWORD(0));
                gameStatus.written = valueOr(*j, "written", int64_t(0));
                gameStatus.inWorld = valueOr(*j, "in_world", false);
                gameStatus.loading = valueOr(*j, "loading", false);
                gameStatus.report  = valueOr(*j, "report", int64_t(0));
            }
        } else if (ec) gameStatus = {};
        gameAlive = gameStatus.known && processAlive(gameStatus.pid, gameStatus.written);
        if (auto j = readChanged(dir / "studio_report.json", gameReportTime, ec)) {
            gameReport.reset();
            if (valueOr(*j, "link", 0) == kGameLink) {
                GameReport r;
                r.reason   = valueOr(*j, "reason", std::string{});
                r.finished = valueOr(*j, "finished", int64_t(0));
                r.ms       = valueOr(*j, "ms", int64_t(0));
                r.dropped  = valueOr(*j, "dropped", size_t(0));
                if (auto c = j->find("counts"); c != j->end() && c->is_object())
                    for (auto const& [k, v] : c->items())
                        if (v.is_number_unsigned()) r.counts.emplace_back(k, v.get<size_t>());
                if (auto p = j->find("problems"); p != j->end() && p->is_array())
                    for (auto const& e : *p)
                        if (e.is_object()) r.problems.push_back({valueOr(e, "level", std::string{}) == "error", valueOr(e, "text", std::string{}), {}});
                gameReport = std::move(r);
                locateProblems();
                // A picture after each load, when asked for (the game has drawn the new look by then).
                if (settings.gameAutoShot && gameAlive && gameStatus.inWorld && gameReport->finished != gameShotForReport) {
                    gameShotForReport = gameReport->finished;
                    takeGameShot();
                }
            }
        }
        if (!gamePickSeen) { // as it was when Studio started (or the game was linked)
            gamePickTime = fs::last_write_time(dir / "studio_pick.json", ec), gamePickSeen = true;
            if (ec) gamePickTime = {};
        } else if (auto j = readChanged(dir / "studio_pick.json", gamePickTime, ec); j && gameStatus.known) followPick(*j);
    }

    // The Java block and state a Bedrock block is, from the Java -> Bedrock table read backwards:
    // of the Java states that turn into this block, the one matching the most of its states.
    static bool sameValue(std::string const& a, std::string const& b) {
        auto norm = [](std::string const& v) { return v == "1" ? std::string("true") : v == "0" ? std::string("false") : v; };
        return a == b || norm(a) == norm(b);
    }
    static std::optional<std::pair<std::string, State>> javaOf(std::string bedrock, State const& states) {
        if (bedrock.starts_with("minecraft:")) bedrock.erase(0, 10);
        std::optional<std::pair<std::string, State>> best;
        int bestScore = -1, bestVersion = -1;
        for (auto const table = java::mappings(); auto const& [javaName, variants] : *table)
            for (auto const& [key, bed] : variants) {
                if (bed.name != bedrock) continue;
                State const want = parseKey(bed.states);
                int         score = 0;
                bool        ok    = true;
                for (auto const& [k, v] : want) {
                    auto const it = states.find(k);
                    if (it == states.end()) continue; // a state this game version does not have
                    if (!sameValue(it->second, v)) {
                        ok = false;
                        break;
                    }
                    ++score;
                }
                if (!ok || score < bestScore || (score == bestScore && bed.dataVersion <= bestVersion)) continue;
                bestScore = score, bestVersion = bed.dataVersion;
                best = std::pair{javaName, parseKey(key)};
            }
        return best;
    }

    void followPick(nlohmann::json const& j) {
        auto&             t       = T();
        std::string const bedrock = valueOr(j, "bedrock", std::string{});
        if (bedrock.empty()) return;
        State             states;
        if (auto s = j.find("states"); s != j.end() && s->is_object())
            for (auto const& [k, v] : s->items()) states[k] = v.is_string() ? v.get<std::string>() : v.dump();
        gamePick = bedrock.starts_with("minecraft:") ? bedrock.substr(10) : bedrock;
        if (auto p = j.find("pos"); p != j.end() && p->is_array() && p->size() == 3 && std::all_of(p->begin(), p->end(), [](auto const& v) { return v.is_number(); }))
            gamePick += std::format("  ({}, {}, {})", (*p)[0].get<int>(), (*p)[1].get<int>(), (*p)[2].get<int>());
        gamePickNote.clear();
        if (!settings.gameFollow) return;
        auto const java = javaOf(bedrock, states);
        if (!java) {
            gamePickNote = tr(t.gameNoJava, bedrock);
            return;
        }
        chooseBlock(java->first);
        auto const& all = statesOf(java->first).all;
        if (auto it = std::find(all.begin(), all.end(), java->second); it != all.end()) jstate = *it;
        else if (!all.empty()) jstate = statesOf(java->first).defaults;
        viewDirty = true;
        setMessage(tr(t.gameFollowed, java->first), false);
        if (HWND const w = GetActiveWindow(); !w) FlashWindow(studioWindow(), TRUE); // Studio is behind the game
    }
    static HWND studioWindow() {
        HWND found = nullptr;
        EnumThreadWindows(GetCurrentThreadId(), [](HWND w, LPARAM out) {
            if (!IsWindowVisible(w) || GetWindow(w, GW_OWNER)) return TRUE;
            *reinterpret_cast<HWND*>(out) = w;
            return FALSE;
        }, LPARAM(&found));
        return found;
    }

    // The game's main window: the biggest visible top-level window of its process.
    static HWND gameWindow(DWORD pid) {
        struct Find {
            DWORD pid;
            HWND  best = nullptr;
            LONG  area = 0;
        } f{pid};
        EnumWindows([](HWND w, LPARAM lp) {
            auto& f = *reinterpret_cast<Find*>(lp);
            DWORD p = 0;
            GetWindowThreadProcessId(w, &p);
            if (p != f.pid || !IsWindowVisible(w) || GetWindow(w, GW_OWNER)) return TRUE;
            RECT r{};
            GetClientRect(w, &r);
            if (LONG const a = (r.right - r.left) * (r.bottom - r.top); a > f.area) f.area = a, f.best = w;
            return TRUE;
        }, LPARAM(&f));
        return f.best;
    }
    // A picture of the game's window as it is on screen (PrintWindow with PW_RENDERFULLCONTENT also
    // catches what the game draws with Direct3D, even when other windows cover it).
    // PrintWindow waits for the game to answer, which it does not while it builds its atlas: a thread of its own
    // does the waiting, and gameTick takes the picture when it is there.
    void takeGameShot() {
        auto& t = T();
        if (gameShotJob) return; // still waiting for the last one
        gameShotNote.clear();
        HWND const w = gameAlive ? gameWindow(gameStatus.pid) : nullptr;
        if (!w) {
            gameShotNote = t.gameShotNoWindow;
            return;
        }
        if (IsIconic(w)) {
            gameShotNote = t.gameShotMinimized;
            return;
        }
        RECT r{};
        GetClientRect(w, &r);
        int const width = r.right - r.left, height = r.bottom - r.top;
        if (width <= 0 || height <= 0) {
            gameShotNote = t.gameShotNoWindow;
            return;
        }
        auto job = std::make_shared<ShotJob>();
        std::thread([job, w, width, height] {
            try {
                job->image = captureWindow(w, width, height);
            } catch (...) {}
            job->done.store(true, std::memory_order_release);
        }).detach();
        gameShotJob   = std::move(job);
        gameShotAsked = ImGui::GetTime();
    }
    void takeShotDone() {
        if (!gameShotJob || !gameShotJob->done.load(std::memory_order_acquire)) return;
        auto const job = std::exchange(gameShotJob, nullptr);
        if (!job->image) {
            gameShotNote = T().gameShotFailed;
            return;
        }
        if (gameShot) preview.forget(gameShot.get());
        gameShot = std::move(job->image);
    }
    static std::unique_ptr<java::Image> captureWindow(HWND w, int width, int height) {
        HDC const screen = GetDC(nullptr);
        HDC const mem    = CreateCompatibleDC(screen);
        BITMAPINFO bi{};
        bi.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
        void*         bits = nullptr;
        HBITMAP const bmp  = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        HGDIOBJ const old  = SelectObject(mem, bmp);
        std::unique_ptr<java::Image> img;
        if (bmp && PrintWindow(w, mem, PW_CLIENTONLY | PW_RENDERFULLCONTENT)) {
            img         = std::make_unique<java::Image>();
            img->width  = width;
            img->height = height;
            img->pixels.resize(size_t(width) * size_t(height));
            auto const* src = static_cast<uint32_t const*>(bits);
            for (size_t i = 0; i < img->pixels.size(); ++i) { // BGRA -> RGBA, opaque
                uint32_t const p = src[i];
                img->pixels[i]   = 0xFF000000u | ((p & 0xFF) << 16) | (p & 0xFF00) | ((p >> 16) & 0xFF);
            }
        }
        SelectObject(mem, old);
        if (bmp) DeleteObject(bmp);
        DeleteDC(mem);
        ReleaseDC(nullptr, screen);
        return img;
    }

    static std::string lowerAscii(std::string s) {
        for (char& c : s) c = char(std::tolower(uint8_t(c)));
        return s;
    }
    static std::string clockTime(int64_t unixMs) {
        if (unixMs <= 0) return "?";
        std::time_t const s = std::time_t(unixMs / 1000);
        std::tm           tm{};
        localtime_s(&tm, &s);
        return std::format("{:02}:{:02}:{:02}", tm.tm_hour, tm.tm_min, tm.tm_sec);
    }
    // The report's numbers in the order they read best (what the pack is, then what came of it).
    static constexpr std::pair<char const*, char const* Texts::*> kCounts[] = {
        {"rules", &Texts::gcRules},           {"java_rules", &Texts::gcJavaRules}, {"java_images", &Texts::gcJavaImages},
        {"java_problems", &Texts::gcJavaProblems}, {"ctm_rules", &Texts::gcCtmRules}, {"ctm_tiles", &Texts::gcCtmTiles},
        {"item_defs", &Texts::gcItemDefs},    {"item_icons", &Texts::gcItemIcons}, {"cit_rules", &Texts::gcCitRules},
        {"cit_icons", &Texts::gcCitIcons},
    };
    // A pack file named in a problem ("assets/.../x.json: ..."), when the open pack has it; else "".
    std::string fileIn(std::string const& text) const {
        size_t const at = text.find("assets/");
        if (at == std::string::npos) return {};
        size_t end = at;
        while (end < text.size() && text[end] != ' ' && text[end] != ':' && text[end] != ',' && text[end] != ')') ++end;
        std::string const path = text.substr(at, end - at);
        return std::binary_search(packFiles.begin(), packFiles.end(), path) ? path : std::string{};
    }
    // Once per report and per opened pack: there can be hundreds of problems, drawn every frame.
    void locateProblems() {
        if (gameReport)
            for (auto& p : gameReport->problems) p.file = fileIn(p.text);
    }

    void gamePane() {
        auto& t = T();
        // ---- the link ----
        if (settings.liveGame.empty() || !pack) {
            ore::textWrapped(t.gameNotLinked, ore::color::TextDim);
            ImGui::Spacing();
            if (ore::button("##gameLink", t.liveMenu, ore::Variant::Primary, {0, 0}, !pack)) liveOpen = true, liveError.clear();
            return;
        }
        ImU32       col = ore::color::TextDim;
        std::string state;
        if (!gameStatus.present) state = t.gameOld;
        else if (!gameStatus.known) state = t.gameNewer;
        else if (!gameAlive) state = t.gameNotRunning;
        else {
            col   = ore::color::GreenEdge;
            state = gameStatus.loading ? t.gameLoading : gameStatus.inWorld ? t.gameInWorld : t.gameInMenu;
        }
        ore::text(state.c_str(), col, fonts::bold());
        ImGui::SameLine();
        if (ore::button("##gameReload", t.gameReload, ore::Variant::Dark, {0, 0}, !gameAlive || gameStatus.loading)) signalGame();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", t.liveApplyTip);
        ImGui::Spacing();

        // ---- the block looked at ----
        ore::text(t.gamePickTitle, ore::color::Text, fonts::bold());
        if (ImGui::Checkbox(t.gameFollow, &settings.gameFollow)) saveSettings(settings);
        ore::textWrapped(t.gamePickHint, ore::color::TextDim);
        if (!gamePick.empty()) ore::textWrapped(tr(t.gamePickLast, gamePick).c_str());
        if (!gamePickNote.empty()) ore::textWrapped(gamePickNote.c_str(), ore::color::Yellow);
        ImGui::Spacing();

        // ---- a picture of the game ----
        ore::text(t.gameShotTitle, ore::color::Text, fonts::bold());
        if (ore::button("##gameShot", t.gameShot, ore::Variant::Dark, {0, 0}, !gameAlive || gameShotJob)) takeGameShot();
        ImGui::SameLine();
        if (ImGui::Checkbox(t.gameAutoShot, &settings.gameAutoShot)) saveSettings(settings);
        if (!gameShotNote.empty()) ore::textWrapped(gameShotNote.c_str(), ore::color::Yellow);
        else if (gameShotJob && ImGui::GetTime() - gameShotAsked > 1) ore::textWrapped(t.gameShotWaiting, ore::color::Yellow);
        if (gameShot && !gameShot->empty()) {
            float const w = ImGui::GetContentRegionAvail().x;
            float const h = w * float(gameShot->height) / float(gameShot->width);
            ImGui::Image(preview.texture(gameShot.get()), {w, h});
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", t.gameShotTip);
        }
        ImGui::Spacing();

        // ---- the last load ----
        if (!gameReport) {
            ore::textWrapped(t.gameNoReport, ore::color::TextDim);
            return;
        }
        auto const& r = *gameReport;
        ore::text(tr(t.gameReportTitle, clockTime(r.finished), double(r.ms) / 1000.0).c_str(), ore::color::Text, fonts::bold());
        if (ImGui::BeginTable("##gameCounts", 2, ImGuiTableFlags_SizingStretchProp)) {
            for (auto const& [key, name] : kCounts) {
                auto const it = std::find_if(r.counts.begin(), r.counts.end(), [&](auto const& c) { return c.first == key; });
                if (it == r.counts.end()) continue;
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ore::text(t.*name, ore::color::TextDim);
                ImGui::TableNextColumn();
                ore::text(std::to_string(it->second).c_str());
            }
            ImGui::EndTable();
        }
        ImGui::Spacing();
        size_t errors = 0;
        for (auto const& p : r.problems) errors += p.error;
        ore::text(tr(t.gameProblems, r.problems.size() + r.dropped, errors).c_str(), r.problems.empty() ? ore::color::Text : ore::color::Yellow,
                  fonts::bold());
        if (r.problems.empty()) {
            ore::text(t.noProblems, ore::color::TextDim);
            return;
        }
        ore::textWrapped(t.gameProblemsHint, ore::color::TextDim);
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.6f);
        ImGui::InputTextWithHint("##gameFilter", t.search, gameFilter, sizeof gameFilter);
        ImGui::SameLine();
        ImGui::Checkbox(t.gameErrorsOnly, &gameErrorsOnly);
        std::string const needle = lowerAscii(gameFilter);
        int               id     = 0;
        for (auto const& [error, text, file] : r.problems) {
            if (gameErrorsOnly && !error) continue;
            if (!needle.empty() && lowerAscii(text).find(needle) == std::string::npos) continue;
            ImGui::PushID(id++);
            ore::textWrapped(("• " + text).c_str(), error ? ore::color::Red : ore::color::TextDim);
            if (!file.empty()) {
                ImGui::SameLine();
                if (ImGui::SmallButton(t.gameOpenFile)) openCode(file);
            }
            ImGui::PopID();
        }
        if (r.dropped) ore::text(tr(t.gameDropped, r.dropped).c_str(), ore::color::TextDim);
    }
