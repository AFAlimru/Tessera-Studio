#include "Hint.h"
#include "StudioApp.h"

#include "BedrockVanilla.h"
#include "BlockInfo.h"
#include "CitKit.h"
#include "CtmKit.h"
#include "JavaModel.h"
#include "Keys.h"
#include "ItemIds.h"
#include "Manual.h"
#include "Markdown.h"
#include "Updater.h"
#include "ModelImport.h"
#include "PackCheck.h"
#include "StateWords.h"
#include "PackEdit.h"
#include "PackKit.h"
#include "Painter.h"
#include "Preview3D.h"
#include "RuleLook.h"
#include "Settings.h"
#include "StateEdit.h"
#include "StudioText.h"
#include "VanillaShapes.h"
#include "WebExport.h"

#include "ui/Fonts.h"
#include "ui/OreTheme.h"
#include "ui/UiCommon.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <shobjidl.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <format>
#include <fstream>
#include <functional>
#include <future>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <thread>

namespace tessera::studio {

namespace ore   = tessera::ui::ore;
namespace fonts = tessera::ui::fonts;

namespace {

// ---- file dialogs -------------------------------------------------------------------------------

std::wstring wide(std::string const& s) {
    int const    len = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), len);
    return w;
}

enum class Pick { Folder, Pack, Images, Models, SavePack, SaveWeb, Exe };

std::vector<fs::path> pickPaths(HWND owner, Pick what, fs::path const& suggested = {}) {
    bool const   save = what == Pick::SavePack || what == Pick::SaveWeb;
    IFileDialog* dlg  = nullptr;
    if (FAILED(CoCreateInstance(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                save ? IID_IFileSaveDialog : IID_IFileOpenDialog, reinterpret_cast<void**>(&dlg))))
        return {};
    DWORD flags = 0;
    dlg->GetOptions(&flags);
    flags |= FOS_FORCEFILESYSTEM;
    if (what == Pick::Folder) flags |= FOS_PICKFOLDERS;
    if (what == Pick::Images || what == Pick::Models) flags |= FOS_ALLOWMULTISELECT;
    dlg->SetOptions(flags);
    std::wstring name;
    if (what == Pick::Pack || what == Pick::SavePack) {
        name = wide(T().filterPacks);
        COMDLG_FILTERSPEC spec{name.c_str(), save ? L"*.mcpack" : L"*.mcpack;*.zip"};
        dlg->SetFileTypes(1, &spec);
        if (save) dlg->SetDefaultExtension(L"mcpack");
    } else if (what == Pick::Images) {
        name = wide(T().filterImages);
        COMDLG_FILTERSPEC spec{name.c_str(), L"*.png"};
        dlg->SetFileTypes(1, &spec);
    } else if (what == Pick::Models) {
        name = wide(T().filterModels);
        COMDLG_FILTERSPEC spec{name.c_str(), L"*.bbmodel;*.json"};
        dlg->SetFileTypes(1, &spec);
    } else if (what == Pick::SaveWeb) {
        name = wide(T().filterWeb);
        COMDLG_FILTERSPEC spec{name.c_str(), L"*.html"};
        dlg->SetFileTypes(1, &spec);
        dlg->SetDefaultExtension(L"html");
    } else if (what == Pick::Exe) {
        COMDLG_FILTERSPEC spec{L"*.exe", L"*.exe"};
        dlg->SetFileTypes(1, &spec);
    }
    if (!suggested.empty()) dlg->SetFileName(suggested.filename().c_str());
    std::vector<fs::path> out;
    if (SUCCEEDED(dlg->Show(owner))) {
        auto add = [&](IShellItem* item) {
            PWSTR p = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
                out.emplace_back(p);
                CoTaskMemFree(p);
            }
        };
        IFileOpenDialog* open  = nullptr;
        IShellItemArray* items = nullptr;
        if (!save && SUCCEEDED(dlg->QueryInterface(IID_PPV_ARGS(&open))) && SUCCEEDED(open->GetResults(&items))) {
            DWORD n = 0;
            items->GetCount(&n);
            for (DWORD i = 0; i < n; ++i) {
                IShellItem* item = nullptr;
                if (SUCCEEDED(items->GetItemAt(i, &item))) add(item), item->Release();
            }
            items->Release();
        } else {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dlg->GetResult(&item))) add(item), item->Release();
        }
        if (open) open->Release();
    }
    dlg->Release();
    return out;
}

std::optional<fs::path> pickPath(HWND owner, Pick what, fs::path const& suggested = {}) {
    auto v = pickPaths(owner, what, suggested);
    if (v.empty()) return std::nullopt;
    return v.front();
}

std::string openErrorText(OpenError e) {
    switch (e) {
    case OpenError::NotFound: return T().openFailedNotFound;
    case OpenError::NotZip: return T().openFailedNotZip;
    case OpenError::NoPackRoot: return T().openFailedNoRoot;
    default: return {};
    }
}

bool containsNoCase(std::string const& hay, std::string const& needle) {
    if (needle.empty()) return true;
    auto it = std::search(hay.begin(), hay.end(), needle.begin(), needle.end(),
                          [](char a, char b) { return std::tolower(uint8_t(a)) == std::tolower(uint8_t(b)); });
    return it != hay.end();
}

// A signature of every file in a folder (size and time), to notice changes.
size_t folderSignature(fs::path const& dir) {
    size_t          h = 1469598103934665603ull;
    std::error_code ec;
    auto            mix = [&](size_t v) { h = (h ^ v) * 1099511628211ull; };
    for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        std::error_code e2;
        if (!it->is_regular_file(e2) || isTempFile(it->path())) continue;
        mix(std::hash<std::wstring>{}(it->path().native()));
        mix(size_t(it->file_size(e2)));
        mix(size_t(it->last_write_time(e2).time_since_epoch().count()));
    }
    return h;
}

// Watches the open pack folder on its own thread.
class Watcher {
public:
    Watcher()
    : mThread([this](std::stop_token stop) {
          while (!stop.stop_requested()) {
              std::this_thread::sleep_for(std::chrono::milliseconds(800));
              fs::path dir;
              bool     rebase = false;
              {
                  std::lock_guard lock(mMutex);
                  dir     = mDir;
                  rebase  = mRebase;
                  mRebase = false;
              }
              if (dir.empty() || !mEnabled) {
                  mHave = false;
                  continue;
              }
              size_t const sig = folderSignature(dir);
              if (mHave && !rebase && sig != mSig) mChanged = true;
              mSig  = sig;
              mHave = true;
          }
      }) {}
    void watch(fs::path const& dir) {
        std::lock_guard lock(mMutex);
        if (dir != mDir) mHave = false;
        mDir    = dir;
        mRebase = true;
    }
    void rebase() {
        std::lock_guard lock(mMutex);
        mRebase = true;
    }
    void enable(bool on) { mEnabled = on; }
    bool takeChange() { return mChanged.exchange(false); }

private:
    std::mutex        mMutex;
    fs::path          mDir;
    bool              mRebase = false;
    std::atomic<bool> mEnabled{true};
    std::atomic<bool> mChanged{false};
    std::atomic<bool> mHave{false};
    size_t            mSig = 0;
    std::jthread      mThread;
};

constexpr float kPi = 3.14159265f;

std::string whenString(Json const& when) {
    if (when.is_null()) return T().always;
    if (!when.is_object()) return when.dump();
    std::string s;
    for (auto const& [k, v] : when.items()) s += (s.empty() ? "" : ", ") + k + "=" + (v.is_string() ? v.get<std::string>() : v.dump());
    return s;
}

// A tree of "a/b/c" names: folders fold, `row` draws each name. Folders holding only one other folder share its
// line ("assets/minecraft/optifine"), and the levels are close together: names stay readable in a narrow column.
void pathTree(std::vector<std::string> const& names, std::string const& needle, std::function<void(std::string const&)> const& row) {
    ImGui::PushStyleVar(ImGuiStyleVar_IndentSpacing, ore::s(8));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {ore::s(2), ImGui::GetStyle().FramePadding.y}); // (also the room round the arrow)
    std::map<std::string, std::pair<std::string, bool>, std::less<>> only; // folder -> the one thing in it; true: more than that
    for (auto const& n : names) {
        if (!containsNoCase(n, needle)) continue;
        for (size_t slash = n.find('/'); slash != std::string::npos;) {
            size_t const      next  = n.find('/', slash + 1);
            std::string const child = n.substr(slash + 1, next == std::string::npos ? next : next - slash);
            auto [it, fresh] = only.try_emplace(n.substr(0, slash + 1), child, false);
            if (!fresh && it->second.first != child) it->second.second = true;
            slash = next;
        }
    }
    std::vector<std::string> open;        // folders entered, outermost first
    int                      closed = -1; // index in `open` of a folded folder (its contents are skipped)
    auto                     pop    = [&](size_t keep) {
        while (open.size() > keep) {
            int const i = int(open.size()) - 1;
            if (closed < 0 || i < closed) ImGui::TreePop(); // a folded node pushed nothing
            if (i == closed) closed = -1;
            open.pop_back();
        }
    };
    for (auto const& n : names) {
        if (!containsNoCase(n, needle)) continue;
        std::vector<std::string> dirs;
        size_t                   start = 0, from = std::string::npos;
        for (size_t slash = n.find('/'); slash != std::string::npos; slash = n.find('/', start)) {
            auto const it = only.find(std::string_view(n).substr(0, slash + 1));
            if (it != only.end() && !it->second.second && it->second.first.ends_with('/')) { // goes on in the next folder's name
                size_t const next = n.find('/', slash + 1);
                if (next != std::string::npos) {
                    if (from == std::string::npos) from = start;
                    start = slash + 1;
                    continue;
                }
            }
            size_t const begin = std::exchange(from, std::string::npos);
            dirs.push_back(n.substr(begin == std::string::npos ? start : begin, slash - (begin == std::string::npos ? start : begin)));
            start = slash + 1;
        }
        size_t common = 0;
        while (common < open.size() && common < dirs.size() && open[common] == dirs[common]) ++common;
        pop(common);
        std::string prefix;
        for (size_t d = 0; d < dirs.size(); ++d) {
            prefix += dirs[d] + "/";
            if (d < open.size()) continue;
            open.push_back(dirs[d]);
            if (closed >= 0) continue;
            if (!needle.empty()) ImGui::SetNextItemOpen(true, ImGuiCond_Always);
            std::string const id = dirs[d] + "###d" + prefix;
            if (!ImGui::TreeNodeEx(id.c_str(), ImGuiTreeNodeFlags_SpanAvailWidth | (d == 0 ? ImGuiTreeNodeFlags_DefaultOpen : 0))) closed = int(open.size()) - 1;
        }
        if (closed < 0) row(n);
    }
    pop(0);
    ImGui::PopStyleVar(2);
}

} // namespace

// ---- state --------------------------------------------------------------------------------------

struct StudioApp::Impl {
    enum Panel { Blocks, Models, Textures, Preview, Canvas, Details, Paint, Check, Elements, Files, Code, Game, PanelCount };
    static char const* panelId(int p) {
        static char const* ids[] = {"###blocks", "###models", "###textures", "###preview", "###canvas", "###details",
                                    "###paint",  "###check",  "###elements", "###files",   "###code",     "###game"};
        static_assert(sizeof ids / sizeof *ids == PanelCount);
        return ids[p];
    }

    HWND                 window{};
    ID3D11Device*        device{};
    ID3D11DeviceContext* context{};
    Preview3D            preview;
    Settings             settings;
    Watcher              watcher;
    Painter              painter;
    BlockNames           names;
    Keymap               keymap;
    int                  capturing = -1; // the action waiting for a new key in the settings
    int                  settingsPage = 0;
    std::optional<fs::path> openAsked; // another pack to open once the question about unsaved work is answered
    bool                 bsBroken = false; // the shown block's state file is in the pack but cannot be read
    bool                 closeAsked = false, quitNow = false; // closing the window with an unsaved painting

    // Updating: the check and the download run on their own threads and leave their results here.
    struct UpdState {
        std::mutex                    mu;
        std::atomic<int>              check{0}; // 0 none, 1 running, 2 answer waiting
        bool                          checkOk = false;
        std::vector<update::Release>  list;
        std::string                   checkError;
        std::atomic<int>              phase{0}; // 0 idle, 1 downloading, 2 installed, 3 failed
        std::atomic<uint64_t>         done{0}, total{0};
        std::string                   error;
    };
    std::shared_ptr<UpdState>      upd = std::make_shared<UpdState>();
    std::string                    updFeed = update::defaultFeed();
    std::optional<update::Release> updAvail;
    std::string                    updMsg; // why the check found nothing (an error), else empty
    bool                           updOpen = false, updManual = false, updChecked = false;
    double               lastStroke = 0;
    bool                 flatView  = false; // the block's faces unfolded instead of 3D

    std::shared_ptr<java::ZipAssets> vanilla;
    fs::path                         vanillaJar;
    std::shared_ptr<BedrockVanilla>  game;

    std::shared_ptr<OpenedPack> pack;
    Sources                     src;
    TextureStore                store;
    std::future<Baked>          pending;
    std::shared_ptr<std::atomic<bool>> stopBake;
    std::vector<std::future<Baked>>    oldBakes; // given up, about to end
    bool                        baking = false, rebakeAgain = false;
    double                      rebakeAt = 0;
    std::shared_ptr<Baked const> baked; // shared with a web page being made
    std::optional<fs::path>     pendingOpen;

    // The pack's files.
    std::vector<std::string>                     packBlocks, packModels, ownTextures, jarModels;
    std::map<std::string, std::set<std::string>> usedBy; // texture -> Java blocks (from the bake)
    std::map<std::string, std::string>           javaOfBedrock;

    // What is shown.
    std::string               javaBlock;
    State                     jstate;
    std::optional<Blockstate> bs;
    int                       bsFrom = 0; // 1 pack, 2 Java vanilla, 3 the built-in states with the pack's models
    std::string               modelPreview;
    std::string               focusTexture;
    std::string               selectAfterOpen, paintAfterOpen;
    std::optional<State>      stateAfterOpen; // with selectAfterOpen: stay on this state
    // Where the person was (block and state, model, texture), for Back.
    struct Place {
        std::string block;
        State       state;
        std::string model, texture;
        bool operator==(Place const&) const = default;
    };
    // A button that takes the person to another frame (a tab in the same place, or a panel that was
    // closed) leaves a way back: that frame shows "Back", which returns to where they were.
    struct Frame {
        int         to = 0, from = 0;
        bool        toWasOpen = true, painting = false;
        Place       place;
    };
    std::vector<Frame> frames;
    // Live preview in the game: the pack linked into a game's mods/Tessera/resourcepacks, and the
    // game told to reload (data/studio_reload.txt) when the pack's files change.
    bool        liveOpen = false;
    double      liveNextCheck = 0, liveChangedAt = -1;
    uint64_t    liveSig = 0;
    fs::path    liveFor; // the pack liveSig belongs to
    std::map<std::string, std::pair<uint64_t, int64_t>> liveApplied; // the pack's files (size, time) as last sent
    std::string liveError;
    int         livePending = 0; // saved changes not yet sent to the game
    // The pack's files (Folder) and the JSON open in the editor.
    std::vector<std::string> packFiles;
    char                     fileSearch[96]{};
    std::string              codePath, codeText, codeSavedText;
    bool                     codeReadOnly = false;
    std::string              codeErr;
    int                      codeErrLine = 0, codeErrCol = 0;
    Place              framePlace;            // where the person was when this frame of the app began
    bool               framePainting = false; //
    int                splitDir      = -1;    // a face to give its own picture once the view is rebuilt
    std::string        splitTex;
    std::string        modelAfterOpen;        // a model dropped on a block not yet in the pack              // ...this picture (dropped on it), else a copy of its own
    bool                      gameView = false, viewDirty = true;
    Drawn                     drawn;
    int                       picked = -1;
    std::string               lastViewKey, lastShownKey;
    int                       keepPicked = -1;
    bool                      relayer    = false; // the picked face's layers are read again after the view is rebuilt // picked again after the view is rebuilt (the same face, changed)
    int                       keepEl = -1, keepDir = -1, keepPl = -1; // that face: its part, side and placement
    // Layers: more parts over a face, each with a picture of its own ("name": "layer:..." in the model).
    struct LayerCtx {
        std::string model, face; // the model and the side of its base part
        int         base = -1;   // the base part
    };
    struct Layer {
        int         el = -1; // in the model's parts
        std::string tex, label;
    };
    std::optional<LayerCtx> layerCtx;
    std::vector<Layer>      layerStack; // base first, then upwards
    int                     layerSel = 0;
    std::set<std::string>   hiddenLayers; // pictures of layers hidden in Studio
    bool                    showStack = true;
    char                    layerNameBuf[64]{};
    static constexpr float  kLayerLift = 0.05f; // pixels each layer sits out from the one below
    std::vector<int>          focusRequests; // panels to bring forward next frame
    bool                      layoutReset = false;
    int                       modeMenuOpen = -1; // the mode group whose menu is open
    int                       modeMenuWant = -1; // ... to be opened in the next frame (a click closes any popup first)
    bool                      modeMenuPinned = false; // opened by a click: stays when the mouse leaves
    int                       modeHover = -1;         // the group under the mouse, and since when
    double                    modeHoverAt = 0, modeMenuLeftAt = 0;
    bool                      paintMode = false, paintLayoutReset = false; // the painting layout (its own docks)
    bool                      modelMode = false, modelLayoutReset = false; // the modelling layout (its own docks)
    int                       uvFace    = 1;                               // the face the UV editor shows (kFaceNames order)
    int                       uvDrag    = 0;                               // 1 moving, 2 resizing a face's area
    ImVec2                    uvDragFrom{};
    std::array<float, 4>      uvDragStart{};
    bool                      uvPushed = false; // one undo step per drag
    bool                      pmFramesOn = false, pmFocusFrames = false; // the frames panel asked for (a still picture)
    int                       pmDrawerOpen = -1;                         // the paint panel pulled out of the right drawer
    ImVec2                    pmStripAt{};
    float                     pmStripH = 0, pmDrawerWidth = 0;
    bool                      lightMode = false, lightLayoutReset = false; // the light layout (its own docks)
    std::string               pbrTex, pbrLastFocus, pbrLoaded, pbrViewsOf;
    int                       pbrLastPick = -2, pbrMask = 0;
    float                     pbrThreshold = 0.6f, pbrNormalStrength = 2.f, pbrMetalV = 0, pbrRoughV = 1, pbrEmitV = 0;
    float                     sunYaw = -2.0f, sunPower = 1.f, dayTime = 9.f; // facing from the camera's side at first; hours
    int                       weather = 0;                                   // 0 clear, 1 rain, 2 thunder
    struct Lamp {
        int                  kind  = 0;
        int                  level = 15; // the light block's own level
        std::array<float, 3> pos{}; // view space
    };
    std::vector<Lamp> lamps;
    int               lightDrag = -1, lampKind = 0, lampLevel = 15; // -1 none, 0 the sun, 1+ lamp i-1
    struct LampKind {
        char const* tex;
        char const* bedrock;
        int         level;
        float       r, g, b;
    };
    static constexpr int      kLampCount   = 7;
    static constexpr LampKind kLampKinds[kLampCount] = {
        {"item/light_15", "light_block_15", 15, 1.f, 0.93f, 0.8f}, // the light block (its level is the lamp's)
        {"block/torch", "torch_on", 14, 1.f, 0.72f, 0.42f},
        {"block/lantern", "lantern", 15, 1.f, 0.75f, 0.45f},
        {"block/glowstone", "glowstone", 15, 1.f, 0.85f, 0.6f},
        {"block/sea_lantern", "sea_lantern", 15, 0.75f, 0.9f, 1.f},
        {"block/soul_torch", "soul_torch", 10, 0.45f, 0.85f, 1.f},
        {"block/redstone_torch", "redstone_torch_on", 7, 1.f, 0.25f, 0.15f},
    };
    // A picture from the pack (or the game's own under `bedrock` in textures/<dir>).
    java::Image const& lightPicture(std::string const& name, char const* dir, std::string const& bedrock) {
        if (auto const& e = store.get(name); !e.image.empty()) return e.image;
        return store.get(std::format("bedrock:textures/{}/{}", dir, bedrock)).image;
    }
    java::Image const& lampPicture(Lamp const& L) {
        if (L.kind == 0) {
            int const v = std::clamp(L.level, 0, 15);
            if (auto const& i = lightPicture(std::format("item/light_{:02}", v), "items", std::format("light_block_{}", v)); !i.empty()) return i;
        }
        auto const& k = kLampKinds[size_t(std::clamp(L.kind, 0, kLampCount - 1))];
        return lightPicture(k.tex, "blocks", k.bedrock);
    }
    std::array<java::Image, 2> skyPics; // the sun, the moon (cut out of the game's pictures)
    std::array<bool, 2>        skyPicsMade{};
    java::Image const& skyPicture(bool sun) {
        size_t const i = sun ? 0 : 1;
        if (skyPicsMade[i]) return skyPics[i];
        skyPicsMade[i]       = true;
        java::Image const& g = lightPicture(sun ? "environment/sun" : "environment/moon_phases", "environment", sun ? "sun" : "moon_phases");
        if (g.empty()) return skyPics[i];
        int const w = sun ? g.width : g.width / 4, h = sun ? g.height : g.height / 2; // the moon: its first phase (full)
        int       x0 = w, y0 = h, x1 = -1, y1 = -1;
        java::Image out;
        out.width = w, out.height = h, out.pixels.assign(size_t(w) * size_t(h), 0);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                uint32_t const c = g.at(x, y);
                uint32_t const r = c & 255, gg = (c >> 8) & 255, b = (c >> 16) & 255, a = c >> 24;
                uint32_t const mx = std::max({r, gg, b}), m = mx * a / 255; // brightness becomes cover, as the game adds it
                if (m < 40) continue; // not the faint glow round it
                auto const up = [&](uint32_t v) { return std::min(v * 255 / std::max<uint32_t>(mx, 1), 255u); };
                out.pixels[size_t(y) * size_t(w) + size_t(x)] = up(r) | up(gg) << 8 | up(b) << 16 | m << 24;
                x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
            }
        if (x1 < 0) return skyPics[i];
        java::Image crop; // only the lit part
        crop.width = x1 - x0 + 1, crop.height = y1 - y0 + 1;
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) crop.pixels.push_back(out.at(x, y));
        skyPics[i] = std::move(crop);
        return skyPics[i];
    }
    char const* lampName(int k) const {
        auto& t = T();
        char const* n[kLampCount] = {t.lampLight, t.lampTorch, t.lampLantern, t.lampGlowstone, t.lampSeaLantern, t.lampSoulTorch, t.lampRedstoneTorch};
        return n[std::clamp(k, 0, kLampCount - 1)];
    }

    // The sun by day (6..18h), the moon by night: its height follows the time, `sunYaw` turns it.
    bool  isDay() const { return dayTime >= 6.f && dayTime < 18.f; }
    float skyPhase() const { return std::fmod(dayTime - 6.f + 24.f, 12.f); } // 0..12 across the sky
    std::array<float, 3> sunDir() const {
        float const e  = skyPhase() / 12.f * 3.14159265f; // 0 rising .. pi setting
        float const p  = std::max(e <= 1.5707963f ? e : 3.14159265f - e, 0.03f);
        float const az = sunYaw + (e > 1.5707963f ? 3.14159265f : 0.f);
        return {std::cos(p) * std::sin(az), std::sin(p), -std::cos(p) * std::cos(az)};
    }
    Preview3D::Lighting lighting() const {
        Preview3D::Lighting l;
        l.on           = true;
        l.dir          = sunDir();
        auto lerp3     = [](std::array<float, 3> a, std::array<float, 3> b, float k) {
            return std::array<float, 3>{a[0] + (b[0] - a[0]) * k, a[1] + (b[1] - a[1]) * k, a[2] + (b[2] - a[2]) * k};
        };
        if (isDay()) {
            float const k = std::clamp(l.dir[1] / 0.6f, 0.f, 1.f);
            l.color       = lerp3({1.f, 0.5f, 0.25f}, {1.f, 0.97f, 0.9f}, k);
            l.strength    = sunPower * (0.35f + 0.65f * k);
            l.ambient     = lerp3({0.45f, 0.38f, 0.42f}, {0.62f, 0.72f, 0.92f}, k);
        } else {
            l.color    = {0.6f, 0.7f, 1.f};
            l.strength = sunPower * 0.22f;
            l.ambient  = {0.07f, 0.09f, 0.17f};
        }
        if (weather > 0) {
            float const s = weather == 1 ? 0.3f : 0.15f, a = weather == 1 ? 0.55f : 0.4f, add = weather == 1 ? 0.12f : 0.05f;
            l.strength *= s;
            for (float& v : l.ambient) v = v * a + add;
            l.wet = 1;
            if (weather == 2) {
                float const f = float(std::fmod(ImGui::GetTime(), 7.0));
                if (f < 0.12f || (f > 0.25f && f < 0.33f))
                    for (float& v : l.ambient) v += 1.2f;
            }
        }
        for (auto const& lp : lamps) {
            if (l.points.size() >= 4) break;
            auto const& k     = kLampKinds[size_t(std::clamp(lp.kind, 0, kLampCount - 1))];
            int const   level = lp.kind == 0 ? lp.level : k.level;
            if (level <= 0) continue;
            l.points.push_back({lp.pos, 1.f + float(level) / 15.f * 2.5f, {k.r, k.g, k.b}, 0.5f + 0.8f * float(level) / 15.f});
        }
        return l;
    }
    struct PbrStep {
        std::string name;
        java::Image before;
        bool        existed = false;
    };
    std::vector<std::vector<PbrStep>> pbrUndo;
    std::array<java::Image, 3>        pbrView;
    bool                              pbrViewDirty = true;
    std::string               mmBlock;          // the block whose model the modelling layout last took up
    char                      search[128]{}, modelSearch[128]{}, texSearch[128]{};
    int                       area = -1; // the panel last focused (keyboard shortcuts act there)

    // Studio's shapes of every state written into the pack as the block's own models and blockstate.
    bool writeShapeBlock() {
        auto const& all = statesOf(javaBlock).all;
        if (bsFrom == 3) return false; // the pack has its own models: startBlock() writes the states for them
        if (all.empty() || all.size() > 4096 || !shapeOf(javaBlock, all.front())) return false;
        std::map<std::string, std::string> written; // studio name -> pack name
        Blockstate                         out;
        for (auto const& state : all) {
            auto shape = shapeOf(javaBlock, state);
            if (!shape) continue;
            std::vector<Placement> ps;
            for (auto p : shape->placements) {
                std::string const key = normalName(p.model);
                if (!written.contains(key)) {
                    std::string leaf = key.substr(key.find(':') + 1);
                    for (char& c : leaf)
                        if (c == '=' || c == ',') c = '_';
                    std::string const name = "block/" + leaf;
                    // Pictures named in the game's own way get the pack's own copy.
                    Json m = Json::parse(shapeModels[key], nullptr, false);
                    if (m.is_object() && m.contains("textures"))
                        for (auto& [k, v] : m["textures"].items())
                            if (v.is_string() && v.get<std::string>().starts_with("bedrock:")) {
                                std::string const src0 = v.get<std::string>();
                                std::string const tname = "block/" + resourceName(src0.substr(src0.rfind('/') + 1));
                                std::error_code ec;
                                if (auto const& e = store.get(src0); !e.image.empty() && !fs::exists(texturePath(pack->folder, tname), ec)) writeFile(texturePath(pack->folder, tname), java::encodePng(e.image));
                                v = "minecraft:" + tname;
                            }
                    std::error_code ec; // (a model the pack has already is the author's: it stays)
                    if (!fs::exists(modelPath(name), ec)) writeFile(modelPath(name), m.is_object() ? m.dump(2) : shapeModels[key]);
                    written[key] = name;
                }
                p.model = written[key];
                ps.push_back(p);
            }
            out.variants.emplace_back(stateKey(state), ps);
        }
        return !out.variants.empty() && saveBlockstate(pack->folder, javaBlock, out);
    }

    // The model whose parts are edited.
    std::string                        editName;  // "block/x"
    Json                               editJson;  // its file, being changed
    std::optional<std::string>         editText;  // that file as last read or written (none: not in the pack)
    Json                               inheritedParts = Json::array(); // the parts it shows when it has none of its own
    bool                               editOwn = false; // the pack holds it with its own parts
    int                                selPart = -1;
    Placement                          partPlace; // how the edited model is turned in the view (blockstate x / y / z)
    std::vector<Json>                  partUndo, partRedo;
    std::map<std::string, std::string> modelOverrides; // shown before it is saved
    MaskedPictures                     gameMasks;      // the game view's grass sides (of `baked`'s pictures)
    std::map<std::string, std::string> shapeModels;    // Studio's shapes of vanilla blocks with no model
    double                             partSaveAt = 0;
    Json                               clipPart;
    char                               partName[96]{};
    // The 3D tool: 0 pick faces, 1 parts, 2 paint; the parts handles: 0 move, 1 resize.
    int    tool = 0, gizmoMode = 0;
    int    extrudeVar = 0;
    float  extrudeDepth = 1.f;
    int    gizmoAxis = -1, gizmoHover = -1; // 0..5: +x -x +y -y +z -z
    bool   gizmoUsed = false;
    Json   gizmoStart;
    ImVec2 gizmoMouse0{};

    // Icons of blocks, made a few per frame.
    std::map<std::string, java::Image> icons;
    int                                iconBudget = 0;

    // Copy and paste.
    std::vector<Placement> clipPlacements;
    std::string            clipFile;
    int                    clipKind = 0; // 1 texture, 2 model

    // Preview interaction.
    bool                  dragging = false, painting3d = false;
    std::optional<ImVec2> testPick;

    std::string message;
    bool        messageError = false, messageWarn = false;
    double      messageTime  = 0;

    // Dialogs.
    bool                     settingsOpen = false, newPackOpen = false, addOpen = false, newTexOpen = false;
    char                     newName[96]{};
    char                     newDescription[160]{};
    char                     addSearch[96]{};
    std::string              addJava, addModel;
    Shape                    addShape  = Shape::All;
    bool                     addCustom = false;
    int                      addKind = 0, addFlat = 0; // 0 block (3D), 1 flat (2D); the flat layout
    std::map<std::string, int> modelKind;              // pack model -> 0 3D, 1 flat, 2 item
    std::vector<std::string> addSlots;
    char                     texName[96]{};
    int                      texSize = 16;

    // ---- helpers ----

    void show(int panel) {
        settings.panels[size_t(panel)] = true;
        if (inDrawer(panel) && settings.drawerShut) settings.drawerShut = false, saveSettings(settings);
        focusRequests.push_back(panel);
    }
    static bool inDrawer(int p) { return p == Blocks || p == Models || p == Textures; }
    bool tabShown(int p) const {
        ImGuiWindow* w = ImGui::FindWindowByName(panelId(p));
        return settings.panels[size_t(p)] && w && w->DockTabIsVisible;
    }

    // The thin strip left of the edit layout: opens and closes the blocks / models / textures drawer.
    float drawerStrip(float height) {
        auto&       t = T();
        float const w = ore::s(34);
        ImGui::BeginChild("##drawer", {w, height}, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        auto* dl     = ImGui::GetWindowDrawList();
        auto  button = [&](char const* id, std::string const& label, bool on, float h) {
            ImVec2 const at = ImGui::GetCursorScreenPos();
            bool const   hit = ImGui::InvisibleButton(id, {w, h});
            bool const   hov = ImGui::IsItemHovered();
            dl->AddRectFilled(at, {at.x + w, at.y + h}, on ? ore::color::Green : hov ? ore::color::DarkHover : ore::color::Dark, ore::s(2));
            // Chinese reads top to bottom as it is; other scripts are turned on their side.
            bool const wide = std::any_of(label.begin(), label.end(), [](char c) { return (unsigned char)c >= 0x80; });
            float const lh  = ImGui::GetTextLineHeight();
            if (wide) {
                std::vector<std::string> chars;
                for (size_t i = 0; i < label.size();) {
                    size_t n = (unsigned char)label[i] >= 0xF0 ? 4 : (unsigned char)label[i] >= 0xE0 ? 3 : (unsigned char)label[i] >= 0xC0 ? 2 : 1;
                    chars.push_back(label.substr(i, n)), i += n;
                }
                float y = at.y + (h - lh * float(chars.size())) / 2;
                for (auto const& c : chars) {
                    float const cw = ImGui::CalcTextSize(c.c_str()).x;
                    dl->AddText({at.x + (w - cw) / 2, y}, ore::color::Text, c.c_str()), y += lh;
                }
            } else {
                int const   first = dl->VtxBuffer.Size;
                ImVec2 const sz   = ImGui::CalcTextSize(label.c_str());
                ImVec2 const c{at.x + w / 2, at.y + h / 2};
                // Written to the right of its middle, then turned round it: the letters left of the strip would be left out.
                dl->PushClipRectFullScreen();
                dl->AddText({c.x, c.y - sz.y / 2}, ore::color::Text, label.c_str());
                for (int i = first; i < dl->VtxBuffer.Size; ++i) { // a quarter turn clockwise about the centre
                    ImVec2& p = dl->VtxBuffer[i].pos;
                    ImVec2 const d{p.x - c.x - sz.x / 2, p.y - c.y};
                    p = {c.x - d.y, c.y + d.x};
                }
                dl->PopClipRect();
            }
            return hit;
        };
        fonts::note("«»");
        bool const shut = settings.drawerShut;
        if (button("##dtoggle", shut ? "»" : "«", false, ore::s(30))) settings.drawerShut = !shut, saveSettings(settings);
        ore::tooltip(shut ? t.drawerOpen : t.drawerClose);
        ImGui::Dummy({0, ore::s(4)});
        for (int p : {Blocks, Models, Textures}) {
            char const* name = p == Blocks ? t.tabBlocks : p == Models ? t.tabModels : t.tabTextures;
            bool const  on   = !shut && tabShown(p);
            float const h    = std::max(ore::s(70), ImGui::GetTextLineHeight() * 2.6f + ore::s(16));
            if (button(std::format("##d{}", p).c_str(), name, on, h)) {
                if (on) settings.drawerShut = true, saveSettings(settings);
                else show(p);
            }
            ImGui::Dummy({0, ore::s(2)});
        }
        ImGui::EndChild();
        ImGui::SameLine(0, ore::s(4));
        return w + ore::s(4);
    }

    // What could not be written, with the system's own reason.
    static std::string failText(char const* what) {
        std::string const why = writeError();
        return why.empty() ? std::string(what) : std::format("{} ({})", what, why);
    }
    // Errors and warnings stay until they are clicked away or something newer is said.
    bool messageShown() const { return !message.empty() && (messageError || messageWarn || ImGui::GetTime() - messageTime < 12); }
    ImU32 messageColor() const { return messageError ? ore::color::Red : messageWarn ? ore::color::Yellow : ore::color::GreenEdge; }

    void setMessage(std::string text, bool error, bool warn = false) {
        fonts::note(text);
        message      = std::move(text);
        messageError = error;
        messageWarn  = warn;
        messageTime  = ImGui::GetCurrentContext() ? ImGui::GetTime() : 0;
    }

    bool editable() const { return pack && !pack->folder.empty(); }

    void loadSources() {
        vanilla.reset();
        vanillaJar.clear();
        if (settings.useJava)
            if (auto v = openVanilla(vanillaJar)) vanilla = std::move(v);
        jarModels.clear();
        if (vanilla)
            for (auto const& p : vanilla->list("assets/minecraft/models/block/"))
                if (p.ends_with(".json")) jarModels.push_back(p.substr(24, p.size() - 24 - 5));
        game.reset();
        std::unique_ptr<BedrockVanilla> g;
        if (!settings.bedrockFolder.empty()) {
            fs::path        p = settings.bedrockFolder;
            std::error_code ec;
            if (fs::exists(p / "data" / "resource_packs" / "vanilla", ec)) p = p / "data" / "resource_packs" / "vanilla";
            else if (fs::exists(p / "resource_packs" / "vanilla", ec)) p = p / "resource_packs" / "vanilla";
            g = BedrockVanilla::load(p);
        }
        if (!g) g = BedrockVanilla::find();
        if (g) tessera::ui::log::info("Bedrock textures: {} files in {}", g->size(), u8(g->root()));
        game = std::move(g);
        loadNames();
        if (javaOfBedrock.empty())
            for (auto const& b : javaBlocks()) javaOfBedrock.try_emplace(bedrockNameOf(b), b);
    }

    void loadNames() {
        texBlockNames.clear(); // (they are in the old language)
        if (game) names.load(game->root(), language());
        // Their characters all at once: one by one, each new one on the screen has the font drawn again (0.1 s),
        // and scrolling a list for the first time stutters.
        if (game) {
            for (auto const& b : javaBlocks()) fonts::note(names.name(b));
            for (auto const& i : names.items()) fonts::note(names.name(i));
        }
    }

    std::string displayName(std::string const& b) {
        std::string n = names.name(b);
        fonts::note(n);
        return n;
    }

    void startBake() {
        if (!pack) return;
        if (baking) {
            rebakeAgain = true;
            return;
        }
        auto p = pack;
        auto v = vanilla;
        auto g = game;
        baking   = true;
        stopBake = std::make_shared<std::atomic<bool>>(false);
        pending  = std::async(std::launch::async, [p, v, g, stop = stopBake] {
            try {
                Baked b        = bakePack(*p->assets, v.get(), g.get(), stop.get());
                b.fileProblems = checkFiles(*p->assets, v.get(), g.get());
                return b;
            } catch (BakeStopped const&) {
                return Baked{};
            } catch (std::exception const& e) { // a file the baker cannot read: a problem in the list, not the end of Studio
                Baked failed;
                failed.result.problems.push_back(e.what());
                return failed;
            }
        });
    }
    // A bake nobody waits for any more ends by itself, beside whatever comes next.
    void dropBake() {
        if (!baking) return;
        *stopBake = true;
        oldBakes.push_back(std::move(pending));
        baking = false;
    }
    void scheduleRebake() { rebakeAt = ImGui::GetTime() + 0.8; }

    // Opening another pack: what is not saved in this one is asked about first.
    void open(fs::path const& path) {
        if (pack && path != pack->path && !unsaved().empty()) {
            if (settings.autoSave && painter.isOpen() && painter.dirty()) savePainter();
            if (!unsaved().empty()) {
                openAsked = path, closeAsked = false;
                return;
            }
        }
        pendingOpen = path;
    }

    // The work that would be lost by leaving this pack or closing Studio, as shown in the question.
    std::vector<std::string> unsaved() const {
        std::vector<std::string> out;
        if (!pack) return out;
        if (painter.isOpen() && painter.dirty()) out.push_back(painter.name());
        if (partSaveFailed && partSaveAt > 0) out.push_back(editName);
        if (codeDirty()) out.push_back(codePath);
        for (auto const& [path, text] : ruleChanges()) out.push_back(path);
        return out;
    }
    // Saves all of it; false (with a message) when something could not be saved.
    bool saveUnsaved() {
        if (painter.isOpen() && painter.dirty() && !savePainter()) return false;
        if (!savePartsNow()) return false;
        if (codeDirty()) {
            if (!codeErr.empty()) {
                setMessage(tr(T().codeBroken, codePath), true);
                show(Code), go(Code);
                return false;
            }
            if (!saveCode()) {
                show(Code), go(Code);
                return false;
            }
        }
        for (auto const& [path, text] : ruleChanges())
            if (!writeFile(pack->folder / pathOf(path), text)) {
                setMessage(failText(T().ctmWriteFailed), true);
                return false;
            }
        ctmDrafts.clear(), citDrafts.clear(), ctmFormFor.clear(), citFormFor.clear();
        ctmLoaded = citLoaded = false;
        return true;
    }
    // Everything the editor holds of the open pack's files. Kept into another pack, it would be written over the
    // other pack's files of the same names.
    void forgetPack() {
        painter.close(); // (before the store goes: a floating piece is put down on its picture)
        if (tool == 2) tool = 0;
        editName.clear(), editJson = Json(), editText.reset(), inheritedParts = Json::array(), editOwn = false, selPart = -1;
        partUndo.clear(), partRedo.clear(), mergeSteps.clear(), removedBlank.clear(), modelOverrides.clear(), partSaveAt = 0, partSaveFailed = false;
        partPlace = {}, gizmoAxis = -1, gizmoUsed = false;
        layerCtx.reset(), layerStack.clear(), hiddenLayers.clear(), layerSel = 0;
        picked = keepPicked = -1, preview.setHighlight(-1);
        pbrUndo.clear(), pbrTex.clear(), pbrLoaded.clear(), pbrLastFocus.clear(), pbrLastPick = -2, pbrViewDirty = true;
        codePath.clear(), codeText.clear(), codeSavedText.clear(), codeErr.clear(), codeReadOnly = codeChanged = false;
        stateUndo.clear(), stateRedo.clear(), stateText.reset();
        ctmDrafts.clear(), citDrafts.clear();
        ctmFormFor.clear(), ctmPaintFor.clear(), ctmSelectAfter.clear(), ctmSel = -1, ctmRules.clear();
        citFormFor.clear(), citSelectAfter.clear(), citSel = -1, citRules.clear();
        splitDir = -1, splitTex.clear(), importAsk = false, importFiles.clear();
        frames.clear();
    }
    void reload() {
        if (!pack) return;
        watcher.rebase();
        pendingOpen = pack->path;
    }

    // Runs between frames: pictures the last frame drew can go now.
    void performOpen(fs::path const& path) {
        if (pack && pack->path == path && picked >= 0 && keepPicked < 0) keepPick(picked); // the same pack again: the same face stays picked
        if (!savePartsNow() && partSaveFailed && (!pack || pack->path != path)) return; // a change still waiting goes into the pack it was made in
        OpenError err = OpenError::None;
        auto      opened = openPack(path, err);
        if (!opened) {
            setMessage(openErrorText(err) + ": " + u8(path), true);
            return;
        }
        dropBake(); // it is of the files as they were
        rebakeAgain = false, rebakeAt = 0;
        bool const same = pack && pack->path == path;
        if (!same) {
            forgetPack();
            preview.clearTextures(), gameMasks.clear();
            baked.reset(), usedBy.clear();
        }
        // The painter's unsaved picture survives a reload.
        std::string                keepName = painter.isOpen() ? painter.name() : std::string{};
        std::optional<java::Image> keep;
        TextureStore::Source       keepSource = TextureStore::None;
        if (!keepName.empty() && (painter.dirty() || painter.floating())) keep = *painter.image(), keepSource = store.get(keepName).source;
        preview.clearTextures();
        store.clear();
        metaCache.clear();
        icons.clear();
        pack = std::make_shared<OpenedPack>(std::move(*opened));
        // The pack's kept colours (Studio's settings, by pack folder).
        painter.swatches   = settings.swatches[u8(pack->folder)];
        painter.onSwatches = [this] { settings.swatches[u8(pack->folder)] = painter.swatches; saveSettings(settings); };
        src  = Sources{pack->assets.get(), vanilla.get(), game.get(), &modelOverrides, &shapeModels};
        store.setSources(src);
        fonts::note(pack->title);
        if (!same) {
            javaBlock.clear(), jstate.clear(), modelPreview.clear(), focusTexture.clear();
            settings.remember(path);
            saveSettings(settings);
        }
        if (!keepName.empty()) {
            if (keep) store.put(keepName, std::move(*keep), keepSource);
            painter.rebind(store.edit(keepName));
        }
        rescanPack();
        if (same) reloadEdited(), refreshCode();
        if (!selectAfterOpen.empty()) {
            chooseBlock(selectAfterOpen), selectAfterOpen.clear();
            if (stateAfterOpen) jstate = *stateAfterOpen, loadBlockstate();
        }
        else if (!same && !packBlocks.empty()) chooseBlock(packBlocks.front()); // something to look at right away
        else loadBlockstate();
        stateAfterOpen.reset();
        if (!modelAfterOpen.empty() && bs) useModel(std::exchange(modelAfterOpen, {}));
        modelAfterOpen.clear();
        if (!paintAfterOpen.empty()) openPainter(paintAfterOpen), paintAfterOpen.clear();
        viewDirty = true;
        ctmLoaded = false, ctmDirty = true; // the rules are read again (and the sample drawn with the new pictures)
        citLoaded = false, citItemList.clear(), citViewFor.clear();
        watcher.watch(pack->folder);
        startBake();
    }

    void rescanPack() {
        packFiles = pack && pack->assets ? pack->assets->list("") : std::vector<std::string>{};
        std::sort(packFiles.begin(), packFiles.end());
        packBlocks.clear(), packModels.clear();
        for (auto const& p : pack->assets->list("assets/minecraft/blockstates/"))
            if (p.ends_with(".json")) packBlocks.push_back(p.substr(29, p.size() - 29 - 5));
        modelKind.clear();
        for (auto const& p : pack->assets->list("assets/minecraft/models/"))
            if (p.ends_with(".json")) {
                std::string const name = p.substr(24, p.size() - 24 - 5);
                packModels.push_back(name);
                int kind = name.starts_with("item/") ? 2 : 0;
                if (kind == 0)
                    if (auto text = pack->assets->read(p)) {
                        auto j = Json::parse(*text, nullptr, false, true);
                        if (j.is_object() && j.contains("tessera_studio") && valueOr(j["tessera_studio"], "kind", std::string{}) == "flat") kind = 1;
                        else if (j.is_object() && j.contains("elements") && j["elements"].is_array() && !j["elements"].empty()) {
                            // Flat: every part has no thickness on some axis.
                            bool flat = true;
                            for (auto const& e : j["elements"]) {
                                auto const f = vec3(valueOr(e, "from", Json())), t2 = vec3(valueOr(e, "to", Json()));
                                flat &= std::abs(f[0] - t2[0]) < 0.01f || std::abs(f[1] - t2[1]) < 0.01f || std::abs(f[2] - t2[2]) < 0.01f;
                            }
                            if (flat) kind = 1;
                        }
                    }
                modelKind[name] = kind;
            }
        ownTextures = packTextures(*pack->assets);
        { // the game's pictures the pack overrides (textures/blocks/x.png, e.g. painted over in Studio)
            std::error_code ec;
            for (char const* dir : {"textures/blocks", "textures/items"})
                for (auto it = fs::recursive_directory_iterator(pack->folder / dir, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
                    if (it->is_regular_file(ec) && it->path().extension() == ".png") {
                        std::string rel = u8(fs::relative(it->path(), pack->folder, ec).replace_extension());
                        std::replace(rel.begin(), rel.end(), '\\', '/');
                        ownTextures.push_back("bedrock:" + rel);
                    }
            std::sort(ownTextures.begin(), ownTextures.end());
        }
        locateProblems();
    }

    void loadBlockstate() {
        bs.reset();
        bsFrom   = 0;
        bsBroken = false;
        stateText.reset();
        if (javaBlock.empty()) return;
        if (auto t = src.readBlockstate(javaBlock, &bsFrom)) {
            bs       = Blockstate::parse(*t);
            bsBroken = !bs && bsFrom == 1; // the pack has it, with a mistake in it: not the same as not having it
            if (bsFrom == 1) stateText = std::move(t);
        }
        if (!bs) bsFrom = 0;
    }
    std::string stateFile(std::string const& block) const { return "assets/minecraft/blockstates/" + block + ".json"; }
    // Adding a block writes its state file: never over one that is only broken.
    bool stateBroken() {
        if (!bsBroken) return false;
        setMessage(tr(T().stateBroken, javaBlock), true);
        return true;
    }

    void takeBake() {
        std::erase_if(oldBakes, [](auto& b) { return b.wait_for(std::chrono::seconds(0)) == std::future_status::ready; });
        if (!baking || pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        baking = false;
        // The old bake's pictures may be cached by address: drop every upload (between frames).
        preview.clearTextures();
        gameMasks.clear();
        baked = std::make_shared<Baked const>(pending.get());
        usedBy.clear();
        for (auto const& r : baked->rules) {
            std::string const bed  = r.value("block", std::string{});
            std::string const java = javaOfBedrock.contains(bed) ? javaOfBedrock[bed] : bed;
            auto              add  = [&](std::string n) {
                if (auto h = n.find('#'); h != n.npos) n.resize(h);
                if (auto s = baked->result.textureSources.find(n); s != baked->result.textureSources.end())
                    for (auto const& src : s->second) usedBy[src].insert(java);
            };
            if (auto g = r.find("geometry"); g != r.end() && g->is_array())
                for (auto const& q : *g) add(q.value("t", std::string{}));
            if (auto rep = r.find("replace"); rep != r.end() && rep->is_object())
                for (auto const& [k, v] : rep->items())
                    if (v.is_string()) add(v.get<std::string>());
        }
        for (auto const& p : baked->result.problems) fonts::note(p);
        viewDirty = true;
        ctmDirty  = true; // the connected-texture view's quads went too
        citViewFor.clear(); // ... and the item model view's
    }

    // The baked rule the game uses for the shown Java state.
    Json const* bakedRule() const {
        if (!baked || javaBlock.empty()) return nullptr;
        auto [bedName, bedState] = bedrockStateOf(javaBlock, jstate);
        Json const* best = nullptr;
        size_t      bestN = 0;
        for (auto const& r : baked->rules) {
            if (r.value("block", std::string{}) != bedName || r.value("item", false)) continue;
            bool   ok = true;
            size_t n  = 0;
            if (auto w = r.find("when"); w != r.end() && w->is_object())
                for (auto const& [k0, v0] : w->items()) {
                    std::string const k = normalName(k0);
                    std::string const v = v0.is_string() ? v0.get<std::string>() : v0.dump();
                    std::string       have;
                    if (auto b = bedState.find(k); b != bedState.end()) have = b->second;
                    else if (auto p = jstate.find(javaPropertyOf(k)); p != jstate.end()) have = p->second;
                    else continue;
                    ok &= have == v;
                    ++n;
                }
            if (ok && (!best || n > bestN)) best = &r, bestN = n;
        }
        return best;
    }

    void keepPick(int q) {
        keepPicked = q;
        bool const ok = q >= 0 && size_t(q) < drawn.quads.size();
        keepEl  = ok ? drawn.elements[size_t(q)] : -1;
        keepDir = ok ? drawn.quads[size_t(q)].dir : -1;
        keepPl  = ok ? drawn.placements[size_t(q)] : -1;
    }

    void restorePick() {
        if (keepPicked >= 0) {
            int found = -1; // the same part's same side (quads move when parts are hidden or added)
            if (keepEl >= 0)
                for (size_t i = 0; i < drawn.quads.size() && found < 0; ++i)
                    if (drawn.elements[i] == keepEl && drawn.quads[i].dir == keepDir && drawn.placements[i] == keepPl) found = int(i);
            if (found < 0 && keepEl >= 0 && layerCtx) // that part went (a layer removed): its base's side
                for (size_t i = 0; i < drawn.quads.size() && found < 0; ++i)
                    if (drawn.elements[i] == layerCtx->base && drawn.quads[i].dir == keepDir && drawn.placements[i] == keepPl) found = int(i);
            if (found < 0 && keepEl < 0 && size_t(keepPicked) < drawn.quads.size()) found = keepPicked;
            if (found >= 0) picked = found, preview.setHighlight(picked);
        }
        keepPicked = -1;
        if (relayer && picked >= 0) pickLayers(picked);
        relayer = false;
        refreshLayers();
        if (std::exchange(layerFollow, false) && !layerStack.empty() &&
            std::none_of(layerStack.begin(), layerStack.end(), [&](Layer const& l) { return l.tex == painter.name(); }))
            followPainter(layerStack[0].tex), refreshLayers(); // the painted layer went with the undo
    }

    // ---- layers ----

    // The model of the layers open for reading (and, with own, as the pack's own copy).
    bool layerModel(bool own) {
        if (!layerCtx) return false;
        if (editName != layerCtx->model) {
            if (!savePartsNow()) return false;
            editName = layerCtx->model;
            partUndo.clear(), partRedo.clear(), mergeSteps.clear();
            loadEditJson();
        }
        if (own && !editOwn) makeEditable();
        return !own || (editOwn && editJson.contains("elements"));
    }
    Json const& layerParts() const { return editJson.contains("elements") && editJson["elements"].is_array() ? editJson["elements"] : inheritedParts; }

    void refreshLayers() {
        layerStack.clear();
        layerNameBuf[0] = 0;
        if (!layerCtx || editName != layerCtx->model) return;
        Json const& els = layerParts();
        int const   b   = layerCtx->base;
        if (!els.is_array() || b < 0 || b >= int(els.size())) return;
        Model const m = loadModel(src, editName);
        Json const& base = els[size_t(b)];
        std::string bt;
        if (base.contains("faces") && base["faces"].contains(layerCtx->face)) bt = normalName(m.resolve(base["faces"][layerCtx->face].value("texture", std::string{})));
        std::string const named = base.contains("name") && base["name"].is_string() ? base["name"].get<std::string>() : std::string{};
        layerStack.push_back({b, bt, named.empty() ? std::string(T().layerBase) : std::format("{} · {}", T().layerBase, named)}); // (a layer split off is a part with a name)
        for (int k = b + 1; k < int(els.size()); ++k) {
            Json const& el = els[size_t(k)];
            if (!isLayer(el) && sameBox(el, base) && el.value("name", Json()).is_string()) break; // a layer split off: what is above it lies on that part
            if (!isLayer(el) || !sameBox(el, base) || !el.contains("faces") || !el["faces"].contains(layerCtx->face)) continue;
            layerStack.push_back({k, normalName(m.resolve(el["faces"][layerCtx->face].value("texture", std::string{}))), el["name"].get<std::string>().substr(6)});
        }
        layerSel = 0;
        for (size_t i = 0; i < layerStack.size(); ++i)
            if (painter.isOpen() && layerStack[i].tex == painter.name()) layerSel = int(i);
    }

    // The layers of the picked face: its part, or the part it is a layer of.
    void pickLayers(int quad) {
        layerCtx.reset();
        layerStack.clear();
        if (quad < 0 || size_t(quad) >= drawn.quads.size()) return;
        int const dir = drawn.quads[size_t(quad)].dir;
        if (dir < 0 || drawn.elements[size_t(quad)] < 0 || drawn.placements[size_t(quad)] < 0) return;
        Placement const   pl    = drawn.placed[size_t(drawn.placements[size_t(quad)])];
        std::string const model = normalName(pl.model);
        LayerCtx          ctx{model, {}, drawn.elements[size_t(quad)]};
        layerCtx = ctx;
        if (!layerModel(false)) return;
        Json const& els = layerParts();
        if (!els.is_array() || ctx.base >= int(els.size())) return layerCtx.reset();
        static char const* names[6] = {"down", "up", "north", "south", "west", "east"};
        static std::array<float, 3> const vecs[6] = {{{0, -1, 0}}, {{0, 1, 0}}, {{0, 0, -1}}, {{0, 0, 1}}, {{-1, 0, 0}}, {{1, 0, 0}}};
        auto const want = unturnVec(vecs[dir], pl);
        Json const& el  = els[size_t(ctx.base)];
        for (int i = 0; i < 6; ++i)
            if (std::abs(vecs[i][0] - want[0]) + std::abs(vecs[i][1] - want[1]) + std::abs(vecs[i][2] - want[2]) < 0.1f && el.contains("faces") && el["faces"].contains(names[i]))
                layerCtx->face = names[i];
        if (layerCtx->face.empty()) return layerCtx.reset();
        // A layer picked: its stack starts at the part below it with the same box.
        if (isLayer(el))
            for (int j = ctx.base - 1; j >= 0; --j)
                if (!isLayer(els[size_t(j)]) && sameBox(els[size_t(j)], el)) {
                    layerCtx->base = j;
                    break;
                }
        refreshLayers();
    }

    // Layers sit out from their base by kLayerLift each, so none hides another.
    void relift() {
        if (layerStack.empty()) return;
        Json&      els = editJson["elements"];
        auto const f   = vec3(els[size_t(layerStack[0].el)]["from"]), t = vec3(els[size_t(layerStack[0].el)]["to"]);
        for (size_t i = 1; i < layerStack.size(); ++i) {
            float const d = kLayerLift * float(i);
            auto        r = [](float v) { return std::round(double(v) * 1000.0) / 1000.0; };
            els[size_t(layerStack[i].el)]["from"] = Json::array({r(f[0] - d), r(f[1] - d), r(f[2] - d)});
            els[size_t(layerStack[i].el)]["to"]   = Json::array({r(t[0] + d), r(t[1] + d), r(t[2] + d)});
        }
    }

    // The model written now (layers change pictures and parts together).
    void writeLayers() {
        partSaveAt = 0;
        if (!writeEdited(editJson)) return;
        if (hiddenLayers.empty()) modelOverrides.erase(editName);
        else modelOverrides[editName] = shownJson().dump();
        icons.clear();
        keepPick(picked);
        viewDirty  = true;
        scheduleRebake();
    }

    void addLayer(bool whole) {
        auto& t = T();
        if (!layerModel(true) || layerStack.empty()) return setMessage(t.layerNo, true);
        refreshLayers();
        Json& els = editJson["elements"];
        if (!editJson.contains("textures") || !editJson["textures"].is_object()) editJson["textures"] = Json::object();
        int n = 1;
        while (editJson["textures"].contains(std::format("layer{}", n))) ++n;
        std::string const leaf = editName.substr(editName.rfind('/') + 1);
        std::string       tex  = std::format("block/{}_layer{}", leaf, n);
        for (int k = 2; !store.get(tex).image.empty() || fs::exists(texturePath(pack->folder, tex)); ++k) tex = std::format("block/{}_layer{}_{}", leaf, n, k);
        // A see-through picture the size of the one below (one frame of it).
        java::Image const& below = store.get(layerStack[0].tex).image;
        java::Image        blank;
        blank.width  = below.empty() ? 16 : below.width;
        blank.height = below.empty() ? 16 : below.height > below.width && below.height % below.width == 0 ? below.width : below.height;
        blank.pixels.assign(size_t(blank.width) * size_t(blank.height), 0);
        if (!writeFile(texturePath(pack->folder, tex), java::encodePng(blank))) return setMessage(t.exportFailed, true);
        pushPartUndo();
        Json el = els[size_t(layerStack[0].el)];
        std::string const label = tr(t.layerName, n);
        el["name"] = "layer:" + label;
        if (!whole) {
            Json const f = el["faces"][layerCtx->face];
            el["faces"]  = Json{{layerCtx->face, f}};
        }
        for (auto& [k, f] : el["faces"].items()) {
            f["texture"] = std::format("#layer{}", n);
            f.erase("tintindex");
        }
        editJson["textures"][std::format("layer{}", n)] = tex;
        int const at = layerStack.back().el + 1;
        els.insert(els.begin() + at, el);
        refreshLayers();
        relift();
        writeLayers();
        setMessage(tr(t.layerAdded, label), false);
        // The new picture: loaded with the pack again, then painted.
        paintAfterOpen  = tex;
        selectAfterOpen = javaBlock;
        stateAfterOpen  = jstate;
        reload();
    }

    void moveLayer(int by) {
        int const to = layerSel + by;
        if (!layerModel(true) || layerSel < 1 || to < 1 || to >= int(layerStack.size())) return;
        pushPartUndo();
        painter.pushOther(partUndo.size());
        Json& els = editJson["elements"];
        std::swap(els[size_t(layerStack[size_t(layerSel)].el)], els[size_t(layerStack[size_t(to)].el)]);
        std::string const keep = layerStack[size_t(layerSel)].tex;
        refreshLayers();
        relift();
        writeLayers();
        for (size_t i = 0; i < layerStack.size(); ++i)
            if (layerStack[i].tex == keep) layerSel = int(i);
    }

    void deleteLayer() {
        if (!layerModel(true) || layerSel < 1 || layerSel >= int(layerStack.size())) return;
        pushPartUndo();
        Json&             els = editJson["elements"];
        std::string const tex = layerStack[size_t(layerSel)].tex;
        Json const        old = els[size_t(layerStack[size_t(layerSel)].el)];
        els.erase(els.begin() + layerStack[size_t(layerSel)].el);
        // Its picture's name goes when nothing else uses it.
        if (old.contains("faces") && !old["faces"].empty()) {
            std::string const var = old["faces"].begin()->value("texture", std::string{});
            bool              used = false;
            for (auto const& e : els)
                if (e.contains("faces"))
                    for (auto const& [k, f] : e["faces"].items()) used |= f.value("texture", std::string{}) == var;
            if (!used && var.starts_with("#") && editJson.contains("textures")) editJson["textures"].erase(var.substr(1));
            // A layer never painted leaves no file behind (undo writes it again); a painted one is kept.
            java::Image const& img = store.get(tex).image;
            bool const blank = !used && !img.empty() && inPack(tex) && std::all_of(img.pixels.begin(), img.pixels.end(), [](uint32_t c) { return (c >> 24) == 0; });
            if (blank && !(painter.isOpen() && painter.name() == tex && painter.dirty())) {
                std::error_code ec;
                if (fs::remove(texturePath(pack->folder, tex), ec)) {
                    removedBlank[tex] = {img.width, img.height};
                    std::erase(ownTextures, tex);
                }
            }
        }
        hiddenLayers.erase(tex);
        refreshLayers();
        relift();
        writeLayers();
        if (painter.isOpen() && painter.name() == tex && !layerStack.empty()) openPainter(layerStack[0].tex);
    }

    // The part of a picture one face of a part shows, in its pixels.
    static std::array<int, 4> faceRect(Json const& el, std::string const& key, int w, int h) {
        float uv[4] = {0, 0, 16, 16};
        Json const& f = el["faces"][key];
        if (f.contains("uv") && f["uv"].is_array() && f["uv"].size() == 4)
            for (int i = 0; i < 4; ++i) uv[i] = f["uv"][size_t(i)].get<float>();
        else {
            auto const  a = vec3(el["from"]), b = vec3(el["to"]);
            static char const* names[6] = {"down", "up", "north", "south", "west", "east"};
            float const autos[6][4] = {{a[0], 16 - b[2], b[0], 16 - a[2]}, {a[0], a[2], b[0], b[2]}, {16 - b[0], 16 - b[1], 16 - a[0], 16 - a[1]},
                                       {a[0], 16 - b[1], b[0], 16 - a[1]}, {a[2], 16 - b[1], b[2], 16 - a[1]}, {16 - b[2], 16 - b[1], 16 - a[2], 16 - a[1]}};
            for (int i = 0; i < 6; ++i)
                if (key == names[i])
                    for (int k = 0; k < 4; ++k) uv[k] = autos[i][k];
        }
        auto px = [](float v, int n) { return std::clamp(int(std::lround(v / 16.f * float(n))), 0, n); };
        return {px(std::min(uv[0], uv[2]), w), px(std::min(uv[1], uv[3]), h), px(std::max(uv[0], uv[2]), w), px(std::max(uv[1], uv[3]), h)};
    }

    void mergeLayerDown() {
        auto& t = T();
        if (!layerModel(true) || layerSel < 1 || layerSel >= int(layerStack.size())) return;
        Layer const top = layerStack[size_t(layerSel)], under = layerStack[size_t(layerSel - 1)];
        if (painter.isOpen() && painter.dirty() && !savePainter()) return;
        java::Image const  src = store.get(top.tex).image;
        java::Image*       dst = store.edit(under.tex);
        if (src.empty() || !dst || dst->empty()) return;
        int const sfh = src.height > src.width && src.height % src.width == 0 ? src.width : src.height;
        int const dfh = dst->height > dst->width && dst->height % dst->width == 0 ? dst->width : dst->height;
        java::Image const before = *dst;
        Json const& el = editJson["elements"][size_t(top.el)];
        for (auto const& [key, f] : el["faces"].items()) {
            auto const r = faceRect(el, key, dst->width, dfh);
            for (int frame = 0; frame < dst->height / std::max(1, dfh); ++frame) // every frame of the picture below
                for (int y = r[1]; y < r[3]; ++y)
                    for (int x = r[0]; x < r[2]; ++x) {
                        int const      sx = std::min(src.width - 1, x * src.width / dst->width), sy = std::min(sfh - 1, y * sfh / dfh);
                        uint32_t const c  = src.at(sx, sy);
                        uint32_t const a  = c >> 24;
                        if (!a) continue;
                        uint32_t& d = dst->pixels[size_t(y + frame * dfh) * size_t(dst->width) + size_t(x)];
                        if (a == 255) {
                            d = c;
                            continue;
                        }
                        uint32_t const da = d >> 24, oa = a + da * (255 - a) / 255;
                        uint32_t       out = oa << 24;
                        for (int k = 0; k < 3; ++k) {
                            uint32_t const sc = (c >> (8 * k)) & 0xFF, dc = (d >> (8 * k)) & 0xFF;
                            out |= (oa ? (sc * a + dc * da * (255 - a) / 255) / oa : 0) << (8 * k);
                        }
                        d = out;
                    }
        }
        if (!writeFile(texturePath(pack->folder, under.tex), java::encodePng(*dst))) return setMessage(t.exportFailed, true);
        store.setSource(under.tex, TextureStore::Pack);
        if (std::find(ownTextures.begin(), ownTextures.end(), under.tex) == ownTextures.end()) ownTextures.push_back(under.tex), std::sort(ownTextures.begin(), ownTextures.end());
        preview.refresh(dst);
        java::Image const after = *dst;
        size_t const      had   = partUndo.size();
        deleteLayer();
        if (partUndo.size() > had) mergeSteps.push_back({partUndo.size(), under.tex, before, after});
        if (painter.isOpen() && painter.name() != under.tex) openPainter(under.tex);
        setMessage(tr(t.layerMerged, under.tex), false);
    }

    void splitLayer() {
        if (!layerModel(true) || layerSel < 1 || layerSel >= int(layerStack.size())) return;
        pushPartUndo();
        painter.pushOther(partUndo.size());
        int const el = layerStack[size_t(layerSel)].el;
        editJson["elements"][size_t(el)]["name"] = std::string(T().layerPart) + " " + layerStack[size_t(layerSel)].label;
        writeLayers();
        if (keepPicked >= 0) keepEl = el, relayer = true; // the new part's side is the one picked now
        refreshLayers();
        selPart = el;
        setMessage(T().layerSplitDone, false);
    }

    void layersPanel(bool title = true) {
        auto& t = T();
        if (title) {
            ImGui::AlignTextToFramePadding();
            ore::text(t.layersTitle, ore::color::Text, fonts::bold());
        }
        if (!layerCtx || layerStack.empty() || !editable()) {
            ore::textWrapped(t.layersPick, ore::color::TextDim);
            return;
        }
        for (size_t i = 0; i < layerStack.size(); ++i) // the one being painted is the chosen one
            if (painter.isOpen() && layerStack[i].tex == painter.name() && layerSel != int(i)) layerSel = int(i), layerNameBuf[0] = 0;
        // Top first, as they stack.
        float const th = ore::s(26);
        for (int i = int(layerStack.size()) - 1; i >= 0; --i) {
            Layer const& L = layerStack[size_t(i)];
            ImGui::PushID(i);
            if (i > 0) {
                bool shown = !hiddenLayers.contains(L.tex);
                if (ImGui::Checkbox("##eye", &shown)) {
                    if (shown) hiddenLayers.erase(L.tex);
                    else hiddenLayers.insert(L.tex);
                    layerModel(false);
                    if (hiddenLayers.empty() && partSaveAt <= 0) modelOverrides.erase(editName);
                    else modelOverrides[editName] = shownJson().dump();
                    keepPick(picked);
                    viewDirty  = true;
                }
                if (ImGui::IsItemHovered()) ore::tooltip(t.layerHide);
            } else ImGui::Dummy({ImGui::GetFrameHeight(), ImGui::GetFrameHeight()});
            ImGui::SameLine();
            ImVec2 const at = ImGui::GetCursorScreenPos();
            float const  w  = ImGui::GetContentRegionAvail().x;
            bool const   on = i == layerSel;
            if (ImGui::Selectable("##row", on, 0, {w, th})) {
                layerSel = i;
                if (!L.tex.empty() && L.tex != painter.name()) openPainter(L.tex);
                std::snprintf(layerNameBuf, sizeof(layerNameBuf), "%s", L.label.c_str());
            }
            auto* dl = ImGui::GetWindowDrawList();
            java::Image const& img = store.get(L.tex).image;
            if (!img.empty()) {
                float const v = img.height > img.width && img.height % img.width == 0 ? float(img.width) / float(img.height) : 1.f;
                dl->AddRectFilled(at, {at.x + th, at.y + th}, IM_COL32(58, 58, 62, 255));
                Preview3D::pixelArt(dl, true);
                dl->AddImage(preview.texture(&img), at, {at.x + th, at.y + th}, {0, 0}, {1, v});
                Preview3D::pixelArt(dl, false);
            }
            fonts::note(L.label);
            dl->AddText({at.x + th + ore::s(8), at.y + (th - ImGui::GetTextLineHeight()) / 2}, on ? ore::color::Text : ore::color::TextDim, L.label.c_str());
            ImGui::PopID();
        }
        // New layers.
        if (ore::button("##addface", t.layerAddFace, ore::Variant::Primary)) addLayer(false);
        if (ImGui::IsItemHovered()) ore::tooltip(t.layerAddFaceTip);
        flowGroup({t.layerAddWhole}); // under it when the panel is narrow
        if (ore::button("##addwhole", t.layerAddWhole, ore::Variant::Dark)) addLayer(true);
        if (ImGui::IsItemHovered()) ore::tooltip(t.layerAddWholeTip);
        // The chosen layer.
        bool const isTop = layerSel >= 1 && layerSel < int(layerStack.size());
        if (isTop) {
            if (std::strlen(layerNameBuf) == 0 || ImGui::IsWindowAppearing()) std::snprintf(layerNameBuf, sizeof(layerNameBuf), "%s", layerStack[size_t(layerSel)].label.c_str());
            ImGui::AlignTextToFramePadding();
            ore::text(t.layerRename, ore::color::TextDim);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(-1);
            ImGui::InputText("##lname", layerNameBuf, sizeof(layerNameBuf));
            if (ImGui::IsItemDeactivatedAfterEdit() && layerModel(true) && std::strlen(layerNameBuf)) {
                pushPartUndo();
                painter.pushOther(partUndo.size());
                editJson["elements"][size_t(layerStack[size_t(layerSel)].el)]["name"] = std::string("layer:") + layerNameBuf;
                writeLayers();
                refreshLayers();
            }
            if (ore::button("##lup", t.layerUp, ore::Variant::Dark, {0, 0}, layerSel + 1 >= int(layerStack.size()))) moveLayer(1);
            ImGui::SameLine();
            if (ore::button("##ldown", t.layerDown, ore::Variant::Dark, {0, 0}, layerSel <= 1)) moveLayer(-1);
            ImGui::SameLine();
            if (ore::button("##lmerge", t.layerMerge, ore::Variant::Dark)) mergeLayerDown();
            if (ImGui::IsItemHovered()) ore::tooltip(t.layerMergeTip);
            if (ore::button("##lsplit", t.layerSplit, ore::Variant::Dark)) splitLayer();
            if (ImGui::IsItemHovered()) ore::tooltip(t.layerSplitTip);
            ImGui::SameLine();
            if (ore::button("##ldel", t.layerDelete, ore::Variant::Dark)) deleteLayer();
            if (ImGui::IsItemHovered()) ore::tooltip(t.layerDeleteTip);
        } else layerNameBuf[0] = 0;
        ImGui::Checkbox(t.layerShowStack, &showStack);
    }

    // What the canvas shows besides the picture: the layers under it, and over it.
    void canvasStack() {
        std::vector<java::Image const*> below, above;
        if (showStack && painter.isOpen()) {
            int at = -1;
            for (size_t i = 0; i < layerStack.size(); ++i)
                if (layerStack[i].tex == painter.name()) at = int(i);
            if (at >= 0)
                for (int i = 0; i < int(layerStack.size()); ++i) {
                    if (i == at || (i > 0 && hiddenLayers.contains(layerStack[size_t(i)].tex))) continue;
                    java::Image const* img = &store.get(layerStack[size_t(i)].tex).image;
                    (i < at ? below : above).push_back(img);
                }
        }
        painter.setStack(std::move(below), std::move(above));
    }

    bool gameAsIs = false; // In game view: nothing of the pack applies, the block is the game's own
    void rebuildView() {
        viewDirty = false, gameAsIs = false;
        // The same block shown again (a reload, a new bake): the picked face stays picked.
        std::string const viewKey = std::format("{}|{}|{}|{}", javaBlock, Json(jstate).dump(), modelPreview, int(gameView));
        if (picked >= 0 && keepPicked < 0 && viewKey == lastViewKey) keepPick(picked);
        lastViewKey = viewKey;
        picked      = -1;
        drawn       = {};
        if (ctmPaintView(drawn)) { // a connected texture's tile on the canvas: its sample build (quads already set)
            lastShownKey = viewKey;
            return;
        }
        if (gameView && !modelPreview.size()) {
            // A rule with pictures only, or none: the game keeps the block's own shape, whatever model the pack has for it.
            Drawn own;
            if (auto shape = shapeOf(javaBlock, jstate)) own = drawPlacements(src, store, shape->placements, javaBlock, jstate);
            else own = drawBedrockCube(game.get(), store, javaBlock);
            Json const* r = bakedRule();
            gameAsIs      = !r && !javaBlock.empty();
            if (gameAsIs) drawn = std::move(own);
            if (r) {
                drawn.quads = gameQuads(*r, baked->result.textures, own.quads, tintFor(javaBlock, jstate), gameMasks);
                for (auto const& q : drawn.quads) {
                    std::string name;
                    for (auto const& [n, img] : baked->result.textures)
                        if (auto m = gameMasks.find({&img, tintFor(javaBlock, jstate)}); &img == q.tex || (m != gameMasks.end() && &m->second == q.tex)) {
                            auto s = baked->result.textureSources.find(n);
                            name   = s != baked->result.textureSources.end() && !s->second.empty() ? s->second.front() : n;
                            break;
                        }
                    drawn.textures.push_back(name);
                }
            }
        } else if (!modelPreview.empty()) drawn = drawPlacements(src, store, {Placement{modelPreview}}, "", {});
        else if (!javaBlock.empty()) {
            if (bs) drawn = drawBlockstate(*bs, bsFrom, javaBlock, jstate);
            else if (auto shape = shapeOf(javaBlock, jstate)) drawn = drawPlacements(src, store, shape->placements, javaBlock, jstate);
            else drawn = drawBedrockCube(game.get(), store, javaBlock);
        }
        preview.setQuads(drawn.quads);
        // Another block or model on view: the canvas shows one of its pictures.
        if (viewKey != lastShownKey && painter.isOpen() && !gameView &&
            std::find(drawn.textures.begin(), drawn.textures.end(), painter.name()) == drawn.textures.end())
            for (auto const& n : drawn.textures)
                if (!n.empty() && !n.starts_with("bedrock:") && !store.get(n).image.empty()) {
                    followPainter(n);
                    break;
                }
        lastShownKey = viewKey;
        if (splitDir >= 0) { // the block was just added to the pack to give one face its own picture
            int const         d   = splitDir;
            std::string const tex = std::exchange(splitTex, {});
            splitDir              = -1;
            for (size_t i = 0; i < drawn.quads.size(); ++i)
                if (drawn.quads[i].dir == d && drawn.elements[i] >= 0) {
                    splitFace(int(i), tex);
                    break;
                }
        }
    }

    // A block from its blockstate. Java draws signs, beds, chests, fluids... in code: its own files give them a
    // model with a picture and no parts, so Studio's shape shows them (what a pack gives is shown as it is).
    Drawn drawBlockstate(Blockstate const& states, int from, std::string const& b, State const& state) {
        auto const ps = states.placementsFor(state);
        Drawn      d  = drawPlacements(src, store, ps, b, state);
        if (from != 1 && d.quads.empty() && !ps.empty())
            if (auto shape = shapeOf(b, state)) d = drawPlacements(src, store, shape->placements, b, state);
            else if (b.ends_with("shulker_box")) d = drawBedrockCube(game.get(), store, b);
        return d;
    }

    // Studio's own shape for a vanilla block (its models go into shapeModels).
    std::optional<VanillaShape> shapeOf(std::string const& b, State const& state) {
        std::string own; // the block's own picture in the game (blocks.json), for names Bedrock spells differently
        if (game)
            if (auto faces = game->cubeFaces(bedrockNameOf(b), b)) own = (*faces)[2].starts_with("bedrock:") ? (*faces)[2] : "minecraft:" + (*faces)[2];
        auto shape = vanillaShape(b, state, [&](std::string const& n) { return !store.get(n).image.empty(); }, own,
                                  [&](std::string const& id) -> Json const* { return game ? game->geometry(id) : nullptr; });
        if (shape)
            for (auto const& [k, v] : shape->models) shapeModels[normalName(k)] = v;
        return shape;
    }

    Place here() const { return {javaBlock, jstate, modelPreview, focusTexture}; }

    void chooseBlock(std::string const& b) {
        ctmPaintFor.clear();
        javaBlock = b;
        modelPreview.clear();
        focusTexture.clear();
        jstate = statesOf(b).defaults;
        loadBlockstate();
        flatView = !bs && !shapeOf(b, jstate); // no model and no shape: its faces unfolded tell more than a cube
        if (bs) {
            auto const ps = bs->placementsFor(jstate);
            flatView = !ps.empty() && std::all_of(ps.begin(), ps.end(), [&](Placement const& p) {
                auto it = modelKind.find(normalName(p.model));
                return it != modelKind.end() && it->second == 1;
            });
        }
        viewDirty = true;
        show(Details);
    }

    ImTextureID icon(std::string const& b) {
        auto it = icons.find(b);
        if (it == icons.end()) {
            if (iconBudget <= 0) return ImTextureID(0);
            --iconBudget;
            it = icons.emplace(b, rasterIcon(blockDrawn(b).quads, 32)).first;
        }
        return it->second.empty() || !it->second.anyOpaque() ? ImTextureID(0) : preview.texture(&it->second);
    }

    // A block in its default state: its pack or vanilla model, else its shape, else a plain Bedrock cube.
    Drawn blockDrawn(std::string const& b) {
        Drawn d;
        int   from = 0;
        if (auto t = src.readBlockstate(b, &from))
            if (auto s = Blockstate::parse(*t)) d = drawPlacements(src, store, s->placementsFor(statesOf(b).defaults), b, statesOf(b).defaults);
        if (d.quads.empty())
            if (auto shape = shapeOf(b, statesOf(b).defaults)) d = drawPlacements(src, store, shape->placements, b, statesOf(b).defaults);
        if (d.quads.empty()) d = drawBedrockCube(game.get(), store, b);
        return d;
    }

    // A model drawn small (for the models list).
    ImTextureID modelIcon(std::string const& m) {
        std::string const key = "model:" + m;
        auto              it  = icons.find(key);
        if (it == icons.end()) {
            if (iconBudget <= 0) return ImTextureID(0);
            --iconBudget;
            Drawn const d = drawPlacements(src, store, {Placement{m}}, "", {});
            it            = icons.emplace(key, rasterIcon(d.quads, 32)).first;
        }
        return it->second.empty() || !it->second.anyOpaque() ? ImTextureID(0) : preview.texture(&it->second);
    }

    // A picture; with `paintName` a click on it opens it on the canvas.
    void image(java::Image const* img, float size, std::string const* paintName = nullptr) {
        ImVec2 const p0 = ImGui::GetCursorScreenPos();
        auto*        dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p0, {p0.x + size, p0.y + size}, ore::color::Inset);
        float const v = img && img->height > img->width && img->width > 0 ? float(img->width) / float(img->height) : 1.f;
        Preview3D::pixelArt(dl, true);
        ImGui::Image(preview.texture(img), {size, size}, {0, 0}, {1, v});
        Preview3D::pixelArt(dl, false);
        if (paintName && canPaint(*paintName) && ImGui::IsItemHovered()) {
            dl->AddRect(p0, {p0.x + size, p0.y + size}, ore::color::Yellow, 0, 0, 2);
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            ore::tooltip(T().clickToPaint);
            if (ImGui::IsItemClicked()) openPainter(*paintName);
        }
    }

    // ---- actions ----

    void importImages(std::vector<fs::path> const& files) {
        if (!editable()) {
            setMessage(T().needFolderPack, true);
            return;
        }
        std::vector<fs::path> pngs, models;
        for (auto const& f : files) {
            std::wstring ext = f.extension().wstring();
            std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);
            (ext == L".png" ? pngs : models).push_back(f);
        }
        if (auto names = importReplaces(pack->folder, pngs, false); !names.empty()) { // which one is wanted is asked first
            importAsk = true, importFiles = files, importNames = std::move(names);
            return;
        }
        importNow(files, false);
    }
    void importNow(std::vector<fs::path> const& files, bool keepBoth) {
        std::vector<fs::path> pngs, models;
        for (auto const& f : files) {
            std::wstring ext = f.extension().wstring();
            std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);
            (ext == L".png" ? pngs : models).push_back(f);
        }
        std::vector<std::string> failed;
        auto made = importTextures(pack->folder, pngs, false, failed, keepBoth);
        for (auto const& m : models) importModelFile(m);
        if (!failed.empty()) {
            std::string list;
            for (auto const& f : failed) list += (list.empty() ? "" : ", ") + f;
            setMessage(tr(T().importFailed, list), true);
        } else if (!made.empty()) {
            std::string msg = tr(T().imported, made.size());
            if (made.size() <= 3 && std::any_of(pngs.begin(), pngs.end(), [](fs::path const& f) { return resourceNameLoses(u8(f.stem())); })) { // their new names
                msg += ": ";
                for (size_t i = 0; i < made.size(); ++i) msg += (i ? ", " : "") + made[i];
            }
            setMessage(msg, false);
        }
        if (!made.empty()) {
            focusTexture = made.front();
            go(Textures);
        }
        if (!made.empty() || !models.empty()) reload();
    }

    void importModelFile(fs::path const& file) {
        std::string   error;
        ImportedModel m;
        try {
            m = importModel(pack->folder, file, error);
        } catch (std::exception const& e) { // a value of the wrong type in it
            m = {}, error = e.what();
        }
        if (m.model.empty()) {
            setMessage(tr(T().importFailed, u8(file.filename()) + " (" + error + ")"), true);
            return;
        }
        std::string msg = tr(T().modelImported, m.model);
        if (!m.notes.empty()) msg += "  " + tr(T().importNotes, m.notes.front());
        for (size_t i = 1; i < m.notes.size(); ++i) msg += "；" + m.notes[i];
        setMessage(msg, false, !m.notes.empty());
        modelPreview = m.model;
        javaBlock.clear();
        go(Models);
        viewDirty = true;
    }

    // Pictures that can go on the canvas: the pack's and Java ones, and the game's own Bedrock pictures
    // ("bedrock:textures/blocks/x"), which are saved into the pack under the same Bedrock path.
    bool canPaint(std::string const& name) const { return !name.empty() && (!name.starts_with("bedrock:") || editable()); }
    bool inPack(std::string const& tex) const {
        std::error_code ec;
        return editable() && fs::exists(texturePath(pack->folder, tex), ec); // ("bedrock:": the pack's override of it)
    }

    // Picks a face while painting: its picture goes on the canvas, nothing is painted yet.
    void pickForPaint(int quad) {
        picked = quad;
        preview.setHighlight(picked);
        selectPart(picked);
        pickLayers(quad);
        std::string const& name = drawn.textures[size_t(quad)];
        if (!canPaint(name)) go(Details); // nothing to paint there: show what it is
        else if (name != painter.name()) openPainter(name);
    }

    // The paint tool: paints the picked face's picture (else the chosen one, else the block's first),
    // so the paint panel has its brushes and colours right away.
    void startPaintTool() {
        tool              = 2;
        auto paintable    = [&](std::string const& n) { return canPaint(n); };
        std::string name  = painter.isOpen() ? painter.name() : std::string();
        if (!paintable(name) && picked >= 0 && size_t(picked) < drawn.textures.size()) name = drawn.textures[size_t(picked)];
        if (!paintable(name)) name = focusTexture;
        if (!paintable(name))
            for (auto const& n : drawn.textures)
                if (paintable(n)) {
                    name = n;
                    break;
                }
        if (paintable(name) && !painter.isOpen()) openPainter(name);
        else go(Paint);
    }

    // The canvas follows what is chosen (another picture, face or block) without changing the tool.
    // (The name is a copy: saving the old picture can move the list it comes from.)
    void followPainter(std::string name) {
        if (!painter.isOpen() || !canPaint(name) || name == painter.name()) return;
        if (painter.dirty() && !savePainter()) return; // (it would be lost: the canvas keeps it)
        java::Image* img = store.edit(name);
        if (img->empty()) return; // only pictures that exist
        painter.onOther = [this](bool again, size_t step) { return otherStep(again, step); };
        painter.open(name, img);
        painter.setMeta(readMeta(name));
    }

    void openPainter(std::string name) { // (a copy, as above)
        if (!canPaint(name)) return;
        closeDrawerForWork();
        if (painter.isOpen() && painter.dirty() && painter.name() != name && !savePainter()) return;
        java::Image* img = store.edit(name);
        if (img->empty()) { // a texture nothing has yet: a blank one
            img->width = img->height = 16;
            img->pixels.assign(256, 0);
            store.setSource(name, TextureStore::New);
        }
        painter.onOther = [this](bool again, size_t step) { return otherStep(again, step); };
        painter.open(name, img);
        painter.setMeta(readMeta(name));
        tool = 2;
        go(Paint);
        go(Canvas);
    }

    // A picture's .mcmeta (null when it has none).
    Json readMeta(std::string const& name) const {
        std::string n = name, ns = "minecraft";
        if (auto c = n.find(':'); c != std::string::npos) ns = n.substr(0, c), n = n.substr(c + 1);
        std::string const path = "assets/" + ns + "/textures/" + n + ".png.mcmeta";
        std::optional<std::string> text;
        if (pack && pack->assets) text = pack->assets->read(path);
        if (!text && src.jar) text = src.jar->read(path);
        if (!text) return Json();
        Json j = Json::parse(*text, nullptr, false, true);
        return j.is_object() ? j : Json();
    }

    // Ends painting: the picture is saved (when changed) and the canvas goes away.
    void closePainter() {
        if (!painter.isOpen()) return;
        if (painter.dirty() && !savePainter()) return;
        painter.close();
        if (tool == 2) tool = 0;
    }

    bool savePainter() {
        if (!painter.isOpen()) return true;
        lastStroke = ImGui::GetTime(); // (saving by itself: tried again a moment later, not every frame)
        if (!editable()) {
            setMessage(T().needFolderPack, true);
            return false;
        }
        // As it looks: a piece being moved is in the file where it is now, and can still be moved.
        if (!writeFile(texturePath(pack->folder, painter.name()), java::encodePng(painter.flattened()))) {
            setMessage(failText(T().saveFailed), true);
            return false;
        }
        if (painter.metaTouched()) { // the animation's .mcmeta next to it
            fs::path meta = texturePath(pack->folder, painter.name());
            meta += ".mcmeta";
            std::error_code ec;
            if (painter.meta().is_object() && !painter.meta().empty()) {
                if (!writeFile(meta, painter.meta().dump(2))) {
                    setMessage(failText(T().saveFailed), true);
                    return false;
                }
            } else fs::remove(meta, ec);
        }
        watcher.rebase();
        metaCache.erase(painter.name());
        painter.markSaved();
        store.setSource(painter.name(), TextureStore::Pack);
        if (std::find(ownTextures.begin(), ownTextures.end(), painter.name()) == ownTextures.end()) {
            ownTextures.push_back(painter.name());
            std::sort(ownTextures.begin(), ownTextures.end());
        }
        setMessage(tr(T().saved, painter.name()), false);
        scheduleRebake();
        return true;
    }

    void openExternal(std::string name) { // (a copy, as above)
        if (!editable()) {
            setMessage(T().needFolderPack, true);
            return;
        }
        if (painter.isOpen() && painter.name() == name && painter.dirty() && !savePainter()) return;
        if (!inPack(name)) {
            auto const& e = store.get(name);
            java::Image img = e.image;
            if (img.empty()) img.width = img.height = 16, img.pixels.assign(256, 0);
            writeFile(texturePath(pack->folder, name), java::encodePng(img));
        }
        if (!openInEditor(texturePath(pack->folder, name), settings.editor)) setMessage(T().openFailed, true);
    }

    void replaceTexture(std::string const& name) {
        if (!editable()) return;
        auto file = pickPath(window, Pick::Images);
        if (!file) return;
        auto data = readFile(*file);
        if (!data || !java::decodePng(*data) || !writeFile(texturePath(pack->folder, name), *data)) {
            setMessage(tr(T().importFailed, u8(file->filename())), true);
            return;
        }
        setMessage(tr(T().replaced, name), false);
        reload();
    }

    void deleteFile(fs::path const& file, std::string const& name) {
        if (moveToRecycleBin(file)) {
            setMessage(tr(T().deleted, name), false);
            if (focusTexture == name) focusTexture.clear();
            if (modelPreview == name) modelPreview.clear();
            if (painter.name() == name) painter.close();
            reload();
        }
    }

    // The block is the game's own again: its state file goes to the Recycle Bin, its models and pictures stay.
    void takeOut(std::string const& block) {
        fs::path const file   = pack->folder / pathOf(stateFile(block));
        auto           before = readFile(file);
        if (!moveToRecycleBin(file)) return setMessage(failText(T().saveFailed), true);
        stateUndo.push_back({block, std::move(before), std::nullopt});
        stateRedo.clear();
        if (codePath == stateFile(block)) codePath.clear(), codeText.clear(), codeSavedText.clear(), codeErr.clear();
        setMessage(tr(T().takenOut, displayName(block)), false);
        selectAfterOpen = block;
        reload();
    }

    // ---- another name for a picture or a model ----

    bool                     renameOpen = false, renameModel = false;
    std::string              renameFrom;
    std::vector<std::string> renameUsers;
    char                     renameTo[160] = "";
    void askRename(bool model, std::string const& name) {
        renameModel = model, renameFrom = model ? normalName(name) : name;
        renameUsers = assetUsers(*pack->assets, model, renameFrom);
        std::snprintf(renameTo, sizeof(renameTo), "%s", renameFrom.c_str());
        renameOpen = true;
    }
    void renameDialog() {
        auto& t = T();
        if (!beginDialog("##rename", renameOpen, 520)) return;
        ore::text(renameModel ? t.renameModelTitle : t.renameTextureTitle, ore::color::Text, fonts::title());
        ore::text(renameFrom.c_str(), ore::color::TextDim);
        ImGui::SetNextItemWidth(-1);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::InputText("##to", renameTo, sizeof(renameTo));
        std::string to, part;
        for (char const* c = renameTo;; ++c) { // as Java allows names, folder by folder
            if (*c && *c != '/') part += *c;
            else {
                if (!part.empty()) to += (to.empty() ? "" : "/") + resourceName(part);
                part.clear();
                if (!*c) break;
            }
        }
        if (to.find('/') == std::string::npos && !to.empty()) to = renameFrom.substr(0, renameFrom.rfind('/') + 1) + to;
        std::error_code ec;
        bool const      taken = to != renameFrom && !to.empty() && fs::exists(renameModel ? modelPath(to) : texturePath(pack->folder, to), ec);
        if (to != renameTo && !to.empty()) ore::text(tr(t.renameBecomes, to).c_str(), ore::color::TextDim);
        if (taken) ore::textWrapped(t.renameTaken, ore::color::Yellow);
        ImGui::Spacing();
        ore::textWrapped(tr(t.renameUsers, renameUsers.size()).c_str(), ore::color::TextDim);
        ore::textWrapped(renameModel ? t.renameModelNote : t.renameTextureNote, ore::color::TextDim);
        ImGui::Spacing();
        bool const ok = !to.empty() && to != renameFrom && !taken;
        if (ore::button("##ren", t.rename, ore::Variant::Primary, {0, 0}, !ok) || (ok && ImGui::IsKeyPressed(ImGuiKey_Enter, false))) renameNow(to);
        ImGui::SameLine();
        if (ore::button("##cren", t.cancel) || ImGui::IsKeyPressed(ImGuiKey_Escape)) renameOpen = false;
        ImGui::EndPopup();
    }
    void renameNow(std::string const& to) {
        // Everything on its way into a file first: the files are about to change under it.
        if ((painter.dirty() && !savePainter()) || !savePartsNow()) return;
        if (codeDirty() && !saveCode()) return setMessage(tr(T().codeBroken, codePath), true);
        std::string error   = T().renameUnreadable;
        auto const  changed = renameAsset(pack->folder, *pack->assets, renameModel, renameFrom, to, error);
        if (!changed) { // (the dialog stays, with the reason in it)
            setMessage(tr(T().renameFailed, error), true);
            return reload();
        }
        renameOpen = false;
        setMessage(tr(T().renamed, renameFrom, to, *changed), false);
        stateUndo.clear(), stateRedo.clear(); // (their texts have the old name)
        if (renameModel) {
            if (editName == renameFrom) editName = to, partUndo.clear(), partRedo.clear(), mergeSteps.clear(), modelOverrides.erase(renameFrom);
            if (normalName(modelPreview) == renameFrom) modelPreview = to;
            if (codePath == "assets/minecraft/models/" + renameFrom + ".json") codePath = "assets/minecraft/models/" + to + ".json";
        } else {
            if (painter.isOpen() && painter.name() == renameFrom) painter.close(), paintAfterOpen = to;
            if (focusTexture == renameFrom) focusTexture = to;
        }
        viewDirty = true;
        if (!javaBlock.empty()) selectAfterOpen = javaBlock, stateAfterOpen = jstate;
        reload();
    }

    fs::path modelPath(std::string const& m) const { return pack->folder / pathOf(assetPath(m, "models", ".json")); }

    void duplicate(int kind, std::string const& name) {
        if (!editable()) return;
        fs::path const from = kind == 1 ? texturePath(pack->folder, name) : modelPath(name);
        std::string    copy;
        for (int i = 1; i < 100; ++i) {
            copy = name + (i == 1 ? "_copy" : "_copy" + std::to_string(i));
            if (!fs::exists(kind == 1 ? texturePath(pack->folder, copy) : modelPath(copy))) break;
        }
        auto d = readFile(from);
        if (!d && kind == 1)
            if (auto const& e = store.get(name); !e.image.empty()) d = java::encodePng(e.image);
        if (!d || !writeFile(kind == 1 ? texturePath(pack->folder, copy) : modelPath(copy), *d)) return;
        setMessage(tr(T().duplicated, copy), false);
        if (kind == 1) focusTexture = copy;
        else modelPreview = copy, javaBlock.clear(), viewDirty = true;
        reload();
    }

    // One step of a block's state file: its text before and after (none: it was not in the pack).
    struct StateStep {
        std::string                block;
        std::optional<std::string> before, after;
    };
    std::vector<StateStep>     stateUndo, stateRedo;
    std::optional<std::string> stateText; // the shown block's state file as last read or written
    // Another program changed the file since: its version is shown, nothing is written over it.
    bool stateChangedOutside() {
        if (readFile(pack->folder / pathOf(stateFile(javaBlock))) == stateText) return false;
        loadBlockstate();
        icons.erase(javaBlock);
        viewDirty = true;
        setMessage(tr(T().changedOutside, stateFile(javaBlock)), false, true);
        scheduleRebake();
        return true;
    }
    void stateStep(bool again) {
        auto &from = again ? stateRedo : stateUndo, &to = again ? stateUndo : stateRedo;
        if (from.empty() || !editable()) return;
        StateStep const s = from.back();
        if (s.block != javaBlock || !modelPreview.empty()) chooseBlock(s.block);
        auto const &now = again ? s.before : s.after, &want = again ? s.after : s.before;
        fs::path const file = pack->folder / pathOf(stateFile(s.block));
        if (readFile(file) != now) { // changed since by another program or in the JSON panel: that is not this step's to undo
            from.clear();
            loadBlockstate(), viewDirty = true;
            return setMessage(tr(T().changedOutside, stateFile(s.block)), false, true);
        }
        if (want ? !writeFile(file, *want) : !moveToRecycleBin(file)) return setMessage(failText(T().saveFailed), true);
        from.pop_back();
        to.push_back(s);
        watcher.rebase();
        loadBlockstate();
        if (!want) std::erase(packBlocks, s.block);
        else if (std::find(packBlocks.begin(), packBlocks.end(), s.block) == packBlocks.end()) packBlocks.push_back(s.block), std::sort(packBlocks.begin(), packBlocks.end());
        icons.erase(s.block);
        viewDirty = true;
        setMessage(tr(again ? T().stateRedone : T().stateUndone, displayName(s.block)), false);
        scheduleRebake();
    }

    void saveState() {
        if (!bs || !editable() || stateChangedOutside()) return;
        auto before = stateText;
        if (!saveBlockstate(pack->folder, javaBlock, *bs)) {
            loadBlockstate(), viewDirty = true;
            return setMessage(failText(T().saveFailed), true);
        }
        stateText = readFile(pack->folder / pathOf(stateFile(javaBlock)));
        if (stateText != before) {
            stateUndo.push_back({javaBlock, std::move(before), stateText});
            if (stateUndo.size() > 100) stateUndo.erase(stateUndo.begin());
            stateRedo.clear();
        }
        bsFrom = 1;
        watcher.rebase();
        if (std::find(packBlocks.begin(), packBlocks.end(), javaBlock) == packBlocks.end()) {
            packBlocks.push_back(javaBlock);
            std::sort(packBlocks.begin(), packBlocks.end());
        }
        icons.erase(javaBlock);
        viewDirty = true;
        scheduleRebake();
    }

    // The placements shown for this state that copy/paste work on.
    std::vector<Placement>* currentPlacements() {
        if (!bs) return nullptr;
        if (!bs->multipart) {
            int const v = bs->variantFor(jstate);
            return v < 0 ? nullptr : &bs->variants[size_t(v)].second;
        }
        auto parts = bs->partsFor(jstate);
        return parts.empty() ? nullptr : &bs->parts[size_t(parts.front())].apply;
    }

    void copyPlacements() {
        if (auto* ps = currentPlacements()) {
            clipPlacements = *ps;
            setMessage(T().copiedSetting, false);
        }
    }
    void pastePlacements() {
        if (clipPlacements.empty() || bsFrom != 1) return;
        if (auto* ps = currentPlacements()) {
            *ps = clipPlacements;
            saveState();
        }
    }

    void exportPack() {
        if (!editable()) return;
        if ((painter.dirty() && !savePainter()) || !savePartsNow()) return; // (the message says why; an export without them would mislead)
        auto out = pickPath(window, Pick::SavePack, pack->folder.filename().wstring() + L".mcpack");
        if (out) exportPackTo(*out);
    }
    void exportPackTo(fs::path const& out) {
        size_t                   files = 0;
        std::vector<std::string> unreadable;
        if (exportMcpack(pack->folder, out, pack->title, files, unreadable)) {
            setMessage(tr(T().exported, files, u8(out)), false);
            exportOpen = true, exportFile = out;
            exportLeft = unsaved();
        } else if (!unreadable.empty()) {
            std::string names;
            for (size_t i = 0; i < unreadable.size() && i < 5; ++i) names += (i ? ", " : "") + unreadable[i];
            setMessage(tr(T().exportUnreadable, unreadable.size(), names), true);
        } else setMessage(failText(T().exportFailed), true);
    }

    // After an export: where the file goes. The game's own import would not show a thing of it.
    bool                     exportOpen = false;
    fs::path                 exportFile;
    std::vector<std::string> exportLeft; // changes not saved, so not in it
    void exportDialog() {
        auto& t = T();
        if (!beginDialog("##exported", exportOpen, 560)) return;
        ore::text(t.exportDoneTitle, ore::color::Text, fonts::title());
        std::string const where = u8(exportFile);
        fonts::note(where);
        ore::textWrapped(where.c_str(), ore::color::TextDim);
        ImGui::Spacing();
        ore::textWrapped(t.exportDoneHow);
        if (!exportLeft.empty()) {
            ore::textWrapped(t.exportNotSaved, ore::color::Yellow);
            for (auto const& u : exportLeft) ore::textWrapped(("· " + u).c_str(), ore::color::TextDim);
        }
        ImGui::Spacing();
        if (ore::button("##expshow", t.revealFile, ore::Variant::Primary)) revealInExplorer(exportFile);
        ImGui::SameLine();
        if (ore::button("##expclose", t.close) || ImGui::IsKeyPressed(ImGuiKey_Escape)) exportOpen = false;
        ImGui::EndPopup();
    }

    void unpack() {
        if (!pack || editable()) return;
        auto dir = pickPath(window, Pick::Folder);
        if (!dir) return;
        fs::path const target = *dir / pack->path.stem();
        size_t         files  = 0, skipped = 0;
        if (unpackTo(*pack->assets, target, files, skipped)) {
            if (skipped) setMessage(tr(T().unpackedSkipped, u8(target), skipped), false, true);
            else setMessage(tr(T().unpacked, u8(target)), false);
            open(target);
        } else setMessage(T().exportFailed, true);
    }

    void startNewPack() {
        newPackOpen = true;
        std::string     name = "My Tessera Pack";
        std::error_code ec;
        for (int i = 2; fs::exists(settings.newPackDir / pathOf(name), ec) && i < 1000; ++i) name = "My Tessera Pack " + std::to_string(i);
        std::snprintf(newName, sizeof(newName), "%s", name.c_str());
        newDescription[0] = 0;
    }

    void startAddBlock(std::string const& model = {}) {
        if (!editable()) {
            setMessage(T().needFolderPack, true);
            return;
        }
        addOpen      = true;
        addSearch[0] = 0;
        addJava.clear();
        addShape  = Shape::All;
        addCustom = !model.empty();
        addModel  = model;
        addSlots.assign(1, {});
    }

    void finishAddBlock() {
        bool ok = false;
        // What the pack had for this block goes to the Recycle Bin (the dialog said it is replaced).
        std::error_code ec;
        for (fs::path const& old : {pack->folder / pathOf(stateFile(addJava)), addCustom && addKind == 0 ? fs::path() : modelPath("block/" + addJava)})
            if (!old.empty() && fs::exists(old, ec)) moveToRecycleBin(old);
        if (addKind == 1 && !addSlots.empty() && !addSlots[0].empty()) { // a flat (2D) thing
            Json const        tex = {{"t", "minecraft:" + addSlots[0]}, {"particle", "minecraft:" + addSlots[0]}};
            auto              face = [](std::vector<char const*> fs) {
                Json o = Json::object();
                for (char const* f : fs) o[f] = {{"texture", "#t"}};
                return o;
            };
            Json els = Json::array();
            if (addFlat == 0) {
                for (auto [f, t2, fs] : {std::tuple{Json{0.8, 0, 8}, Json{15.2, 16, 8}, std::vector<char const*>{"north", "south"}},
                                         std::tuple{Json{8, 0, 0.8}, Json{8, 16, 15.2}, std::vector<char const*>{"west", "east"}}})
                    els.push_back({{"from", f}, {"to", t2}, {"rotation", {{"origin", {8, 8, 8}}, {"axis", "y"}, {"angle", 45}}}, {"shade", false}, {"faces", face(fs)}});
            } else if (addFlat == 1) els.push_back({{"from", {0, 0, 8}}, {"to", {16, 16, 8}}, {"faces", face({"north", "south"})}});
            else if (addFlat == 2) els.push_back({{"from", {0, 0.1, 0}}, {"to", {16, 0.1, 16}}, {"faces", face({"up", "down"})}});
            else els.push_back({{"from", {0, 0, 15.9}}, {"to", {16, 16, 15.9}}, {"faces", face({"north", "south"})}});
            // "tessera_studio" marks it flat for the Studio (the game ignores the key).
            Json const model = {{"textures", tex}, {"elements", els}, {"tessera_studio", {{"kind", "flat"}}}};
            std::string const name = "block/" + addJava;
            writeFile(modelPath(name), model.dump(2));
            Blockstate b;
            b.multipart = true;
            b.parts.push_back({nullptr, {Placement{name}}});
            ok = saveBlockstate(pack->folder, addJava, b);
        } else if (addCustom) {
            Blockstate b;
            b.multipart = true;
            b.parts.push_back({nullptr, {Placement{addModel}}});
            ok = saveBlockstate(pack->folder, addJava, b);
        } else ok = addBlock(pack->folder, addJava, addShape, addSlots);
        if (ok) {
            setMessage(tr(T().added, addJava), false);
            selectAfterOpen = addJava;
            addOpen         = false;
            show(Blocks);
            reload();
        } else setMessage(failText(T().saveFailed), true);
    }

    // ---- top bar ----

    std::string chordOf(Action a) const { return keymap.get(a).key == ImGuiKey_None ? std::string() : chordText(keymap.get(a)); }

    // A slim menu bar (file, view, windows), the message, and the modes on the right.
    void topBar(float width) {
        auto& t = T();
        if (!ImGui::BeginMenuBar()) return;
        for (char const* n : {t.menuFile, t.menuView, t.windows, t.settings, t.editView, t.gameView}) fonts::note(n);
        if (ImGui::BeginMenu(t.menuFile)) {
            for (char const* n : {t.menuOpen, t.menuAdd, t.menuGame}) fonts::note(n);
            if (ImGui::MenuItem(t.newPack, chordOf(Action::NewPack).c_str())) startNewPack();
            if (ImGui::BeginMenu(t.menuOpen)) {
                if (ImGui::MenuItem(t.openFolder, chordOf(Action::OpenFolder).c_str()))
                    if (auto p = pickPath(window, Pick::Folder)) open(*p);
                if (ImGui::MenuItem(t.openFile))
                    if (auto p = pickPath(window, Pick::Pack)) open(*p);
                ImGui::EndMenu();
            }
            ImGui::Separator();
            if (ImGui::BeginMenu(t.menuAdd, editable())) {
                if (ImGui::MenuItem(t.actImport, chordOf(Action::ImportTextures).c_str())) importImages(pickPaths(window, Pick::Images));
                if (ImGui::MenuItem(t.actAddBlock, chordOf(Action::AddBlock).c_str())) startAddBlock();
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu(t.menuGame, bool(pack))) {
                if (ImGui::MenuItem(t.liveMenu, nullptr, liveActive())) liveOpen = true, liveError.clear();
                if (ImGui::MenuItem(t.panelGame, nullptr, false, !settings.liveGame.empty())) setMode(0), show(Game);
                ImGui::EndMenu();
            }
            ImGui::Separator();
            if (ImGui::MenuItem(t.reload, chordOf(Action::Reload).c_str(), false, bool(pack))) reload();
            if (pack && !editable()) {
                if (ImGui::MenuItem(t.unpack)) unpack();
            } else if (ImGui::MenuItem(t.exportPack, chordOf(Action::Export).c_str(), false, editable()))
                exportPack();
            if (ImGui::MenuItem(t.webMenu, nullptr, false, bool(pack))) startWebExport();
            ImGui::EndMenu();
        }
        if (pack && ImGui::BeginMenu(t.menuView)) {
            for (char const* n : {t.menuShow, t.menuCamera}) fonts::note(n);
            if (ImGui::BeginMenu(t.menuShow)) {
                if (ImGui::MenuItem(t.viewShape, nullptr, !flatView)) flatView = false;
                if (ImGui::MenuItem(t.viewFlat, nullptr, flatView)) flatView = true;
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu(t.menuCamera)) {
                for (auto const& v : cameraViews())
                    if (ImGui::MenuItem(v.label)) flatView = false, preview.setView(v.yaw, v.pitch);
                ImGui::Separator();
                if (ImGui::MenuItem(t.actResetView, chordOf(Action::ResetView).c_str())) flatView = false, preview.setView(-2.4f, 0.5f);
                ImGui::EndMenu();
            }
            ImGui::Separator();
            if (ImGui::MenuItem(t.axes, nullptr, &settings.axes)) saveSettings(settings);
            ImGui::EndMenu();
        }
        if (pack && ImGui::BeginMenu(t.windows)) {
            windowItems();
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem(t.settings)) settingsOpen = true;
        fonts::note(t.menuHelp);
        if (ImGui::BeginMenu(t.menuHelp)) {
            if (ImGui::MenuItem(t.manualTitle, "F1")) openManual();
            fonts::note(t.menuChapters);
            if (ImGui::BeginMenu(t.menuChapters)) {
                for (auto const& c : manualChapters()) {
                    fonts::note(c.title);
                    if (ImGui::MenuItem(c.title)) openManual(c.id);
                }
                ImGui::EndMenu();
            }
            ImGui::Separator();
            if (ImGui::MenuItem(t.updCheckMenu)) startUpdateCheck(true);
            std::string const ver = tr(t.updVersionNow, update::currentVersion());
            fonts::note(ver);
            ImGui::MenuItem(ver.c_str(), nullptr, false, false);
            ImGui::EndMenu();
        }
        // A newer version waits (or is in place and needs a restart).
        if (updAvail || upd->phase == 2) {
            std::string const label = upd->phase == 2 ? std::string(t.updRestartNow) : tr(t.updAvailable, updAvail->version);
            fonts::note(label);
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ore::color::GreenEdge));
            if (ImGui::MenuItem(label.c_str())) updOpen = true;
            ImGui::PopStyleColor();
        }
        // Linked to a game: saved changes go there when asked (the count of waiting ones).
        if (liveActive() && !settings.liveAuto) {
            std::string const label = livePending ? tr(t.liveApplyN, livePending) : std::string(t.liveApply);
            fonts::note(label);
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(livePending ? ore::color::Yellow : ore::color::TextDim));
            if (ImGui::MenuItem(label.c_str(), nullptr, false, livePending > 0)) applyLive();
            ImGui::PopStyleColor();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ore::tooltip(t.liveApplyTip);
        }

        // The modes on the right, in three groups (a group's menu lists its modes): making the block
        // (edit, model, paint), Java extras (connected textures, item icons, light), and the game's look.
        struct ModeGroup {
            char const*      name;
            std::vector<int> modes; // setMode's numbers
        };
        ModeGroup const groups[] = {{t.modeGroupMake, {0, 1, 2}}, {t.modeGroupExtra, {5, 6, 3}}, {t.gameView, {4}}};
        char const*     modes[]  = {t.editView, t.modelMode, t.paintMode, t.lightMode, t.gameView, t.ctmMode, t.citMode};
        char const*     hints[]  = {nullptr, t.modelModeHint, t.paintModeHint, t.lightModeHint, t.gameViewHint, t.ctmModeHint, t.citModeHint};
        int const       current  = modelMode ? 1 : paintMode ? 2 : lightMode ? 3 : gameView ? 4 : ctmMode ? 5 : citMode ? 6 : 0;
        bool  tight = false; // a narrow window or big text: only the groups' names, closer together
        auto  label = [&](ModeGroup const& g) { // the mode in use names its group
            bool const in = std::find(g.modes.begin(), g.modes.end(), current) != g.modes.end();
            if (g.modes.size() == 1 || tight) return std::string(g.name);
            return in ? std::format("{} · {}", g.name, modes[current]) : std::string(g.name); // (an arrow is drawn after it)
        };
        float const right  = ImGui::GetWindowPos().x + width - ImGui::GetStyle().WindowPadding.x;
        float       modesW = 0, groupPad = ore::s(28);
        for (int pass = 0; pass < 2; ++pass) {
            modesW = 0;
            for (auto const& g : groups) {
                std::string const l = label(g);
                fonts::note(l);
                modesW += ImGui::CalcTextSize(l.c_str()).x + groupPad + (g.modes.size() > 1 ? ore::s(14) : 0.f);
            }
            if (right - modesW >= ImGui::GetCursorScreenPos().x) break; // the menus on the left stay readable
            tight = true, groupPad = ore::s(14);
        }
        if (messageShown()) {
            ImVec2 const at  = ImGui::GetCursorScreenPos();
            float const  x   = at.x + ore::s(16);
            float const  end = right - (pack ? modesW : 0) - ore::s(16);
            float const  y   = at.y + (ImGui::GetFrameHeight() - ImGui::GetTextLineHeight()) / 2;
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(messageColor()));
            if (end > x) ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), {x, y}, {end, y + ImGui::GetTextLineHeight()}, end, end, message.c_str(), nullptr, nullptr);
            ImGui::PopStyleColor();
            float const wide = std::min(end, x + ImGui::CalcTextSize(message.c_str()).x);
            if (end > x && ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect({x, at.y}, {wide, at.y + ImGui::GetFrameHeight()})) {
                ore::tooltip((message + "\n" + t.messageDismiss).c_str());
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) message.clear();
            }
        }
        if (pack) {
            ImGui::SetCursorScreenPos({right - modesW, ImGui::GetCursorScreenPos().y});
            float const h  = ImGui::GetFrameHeight();
            auto*       dl = ImGui::GetWindowDrawList();
            // One of these menus being open must not hide the groups beside it from the mouse (any other popup does).
            bool const   menuUp = modeMenuOpen >= 0;
            double const now    = ImGui::GetTime();
            int          under  = -1;
            for (size_t gi = 0; gi < std::size(groups); ++gi) {
                auto const&       g   = groups[gi];
                std::string const l   = label(g);
                ImVec2 const      at  = ImGui::GetCursorScreenPos();
                float const       arrow = g.modes.size() > 1 ? ore::s(14) : 0.f; // room for the menu's arrow
                float const       w   = ImGui::CalcTextSize(l.c_str()).x + groupPad + arrow;
                bool const        on  = std::find(g.modes.begin(), g.modes.end(), current) != g.modes.end();
                std::string const pid = std::format("##modes{}", gi);
                ImGui::PushID(int(gi));
                bool const press = ImGui::InvisibleButton("##group", {w, h});
                bool const hov   = ImGui::IsItemHovered(menuUp ? ImGuiHoveredFlags_AllowWhenBlockedByPopup : ImGuiHoveredFlags_None);
                bool const click = press || (menuUp && hov && ImGui::IsMouseClicked(ImGuiMouseButton_Left));
                ImGui::PopID();
                if (hov) under = int(gi);
                if (g.modes.size() == 1) {
                    if (click && !on) setMode(g.modes[0]);
                    if (hov && hints[g.modes[0]]) ore::tooltip(hints[g.modes[0]]);
                } else {
                    // Opens when the mouse rests on it (at once while another group's menu is open), so a mode is one
                    // click away; a click keeps it open. Not in the middle of a drag or of typing.
                    bool const otherOpen = modeMenuOpen >= 0 && modeMenuOpen != int(gi);
                    bool const rested    = hov && modeHover == int(gi) && now - modeHoverAt > 0.12 && !ImGui::IsAnyMouseDown() && !ImGui::IsAnyItemActive() &&
                                        !ImGui::GetDragDropPayload();
                    if (click) modeMenuWant = int(gi), modeMenuPinned = true;
                    else if (modeMenuWant == int(gi) || (hov && otherOpen) || (rested && !menuUp)) {
                        if (otherOpen) ImGui::ClosePopupToLevel(0, true);
                        else if (modeMenuWant != int(gi)) modeMenuPinned = false;
                        modeMenuWant = -1;
                        ImGui::OpenPopup(pid.c_str());
                        modeMenuLeftAt = now;
                    }
                    ImGui::SetNextWindowPos({at.x, at.y + h});
                    if (ImGui::BeginPopup(pid.c_str())) {
                        modeMenuOpen = int(gi);
                        // Closes on Esc, and by itself once the mouse has left it (when only pointing at it opened it).
                        ImVec2 const p0 = ImGui::GetWindowPos(), p1{p0.x + ImGui::GetWindowWidth(), p0.y + ImGui::GetWindowHeight()};
                        float const  m0 = ore::s(8);
                        if (hov || modeMenuPinned || ImGui::IsMouseHoveringRect({p0.x - m0, p0.y - m0}, {p1.x + m0, p1.y + m0}, false)) modeMenuLeftAt = now;
                        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || now - modeMenuLeftAt > 0.25) ImGui::CloseCurrentPopup(), modeHoverAt = now + 1e9;
                        for (int m : g.modes) {
                            fonts::note(modes[m]);
                            if (ImGui::MenuItem(modes[m], nullptr, m == current) && m != current) setMode(m);
                            if (hints[m] && ImGui::IsItemHovered()) ore::tooltip(hints[m]);
                        }
                        ImGui::EndPopup();
                    } else if (modeMenuOpen == int(gi)) modeMenuOpen = -1;
                }
                bool const opened = modeMenuOpen == int(gi);
                if (on) dl->AddRectFilled(at, {at.x + w, at.y + h}, ore::color::PanelLight);
                else if (hov || opened) dl->AddRectFilled(at, {at.x + w, at.y + h}, ore::color::rgb(0xFFFFFF, 18));
                if (on) dl->AddRectFilled({at.x, at.y + h - ore::s(3)}, {at.x + w, at.y + h}, ore::color::GreenEdge);
                ImVec2 const ts = ImGui::CalcTextSize(l.c_str());
                ImU32 const  tc = on ? ore::color::Text : ore::color::TextDim;
                float const  tx = at.x + (w - arrow - ts.x) / 2;
                dl->AddText({tx, at.y + (h - ts.y) / 2}, tc, l.c_str());
                if (arrow > 0) { // a small downward triangle: this opens a menu
                    float const ax = tx + ts.x + ore::s(6), ay = at.y + h / 2, r = ore::s(3.5f);
                    dl->AddTriangleFilled({ax, ay - r * 0.5f}, {ax + r * 2, ay - r * 0.5f}, {ax + r, ay + r * 0.7f}, tc);
                }
                ImGui::SameLine(0, 0);
            }
            if (under != modeHover) modeHover = under, modeHoverAt = now; // (after Esc the same group waits for the mouse to come back)
        }
        ImGui::EndMenuBar();
    }

    // Work moves on (another mode, the canvas): the left drawer makes room, if the setting says so.
    void closeDrawerForWork() {
        if (settings.drawerOnMode && !settings.drawerShut) settings.drawerShut = true, saveSettings(settings);
    }
    // 0 edit, 1 model (the modelling layout), 2 paint (the painting layout), 3 light (shader maps), 4 in game.
    void setMode(int m) {
        bool const wasGame = gameView, wasCtm = ctmMode, wasCit = citMode;
        ctmMode   = m == 5;
        citMode   = m == 6;
        modelMode = m == 1;
        paintMode = m == 2;
        lightMode = m == 3;
        gameView  = m == 4;
        if (m != 0) closeDrawerForWork();
        if (lightMode) tool = 0, focusRequests.clear(), pbrLastPick = picked, pbrLastFocus = focusTexture;
        if (ctmMode && !wasCtm) enterCtm(); // the view shows the sample build
        if (wasCtm && !ctmMode) leaveCtm();
        if (citMode && !wasCit) enterCit();
        if (wasCit && !citMode) leaveCit();
        if (modelMode) {
            tool = 0;
            focusRequests.clear();
            if (editName.empty() && modelPreview.empty() && bs) // the shown block's model, ready to change
                if (auto const ps = bs->placementsFor(jstate); !ps.empty()) startEditing(ps.front().model), focusRequests.clear();
        }
        if (gameView != wasGame) viewDirty = true;
        if (paintMode) {
            if (gameView) gameView = false, viewDirty = true;
            startPaintTool();
            focusRequests.clear(); // the edit layout's panels are not shown now
        }
    }

    void shortcuts() {
        ImGuiIO& io = ImGui::GetIO();
        // (A mode menu that only opened because the mouse rests there does not take the keys, except Esc, which closes it.)
        bool const passing = modeMenuOpen >= 0 && !modeMenuPinned && !ImGui::IsKeyPressed(ImGuiKey_Escape);
        if (io.WantTextInput || (!passing && ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId))) return;
        bool const painterKeys = painter.isOpen() && (paintMode || area == Canvas || area == Paint || (area == Preview && tool == 2));
        if (painterKeys && io.KeyCtrl && editOwn) { // nothing painted to undo: the model's last change (a layer added, removed...)
            bool const z = ImGui::IsKeyPressed(ImGuiKey_Z), y = ImGui::IsKeyPressed(ImGuiKey_Y);
            if (z && !io.KeyShift && !painter.canUndo() && !partUndo.empty()) undoParts();
            else if ((y || (z && io.KeyShift)) && !painter.canRedo() && !partRedo.empty()) redoParts();
        }
        if (painterKeys) painter.shortcuts([&] { savePainter(); });
        bool const partKeys = !painterKeys && editOwn && (area == Elements || (area == Preview && tool != 2));
        if (partKeys) {
            if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z)) io.KeyShift ? redoParts() : undoParts();
            if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y)) redoParts();
            if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C) && selPart >= 0) clipPart = (*parts())[size_t(selPart)];
            if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V) && !clipPart.is_null()) addPart(clipPart);
            if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D) && selPart >= 0) addPart((*parts())[size_t(selPart)]);
            if (ImGui::IsKeyPressed(ImGuiKey_Delete) && selPart >= 0) deletePart();
            if (ImGui::IsKeyPressed(ImGuiKey_Escape)) selPart = -1;
        }
        // The block's settings: in their panel always, in the view and the lists when no part was changed.
        if (!painterKeys && io.KeyCtrl && !lightMode && !ctmMode && !citMode &&
            (area == Details || (!partKeys && area != Code) || (partKeys && area == Preview && partUndo.empty() && partRedo.empty()))) {
            bool const z = ImGui::IsKeyPressed(ImGuiKey_Z), y = ImGui::IsKeyPressed(ImGuiKey_Y);
            if (z && !io.KeyShift) stateStep(false);
            else if (y || z) stateStep(true);
        }
        if (keymap.pressed(Action::NewPack)) startNewPack();
        if (keymap.pressed(Action::OpenFolder))
            if (auto p = pickPath(window, Pick::Folder)) open(*p);
        if (keymap.pressed(Action::ImportTextures) && editable()) importImages(pickPaths(window, Pick::Images));
        if (keymap.pressed(Action::AddBlock)) startAddBlock();
        if (keymap.pressed(Action::Export)) exportPack();
        if (!painterKeys && !partKeys && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C)) {
            if (area == Textures && !focusTexture.empty()) clipKind = 1, clipFile = focusTexture;
            else if (area == Models && !modelPreview.empty()) clipKind = 2, clipFile = modelPreview;
            else copyPlacements();
        }
        if (!painterKeys && !partKeys && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V)) {
            if ((area == Textures || area == Models) && clipKind && !clipFile.empty()) duplicate(clipKind, clipFile);
            else pastePlacements();
        }
        if (keymap.pressed(Action::Reload)) reload();
        if ((keymap.pressed(Action::Back) || ImGui::IsMouseClicked(3)) && !frames.empty()) goBackFrom(frames.size() - 1); // also the mouse's back button
        if (keymap.pressed(Action::ResetView)) preview.resetCamera();
        if (!painterKeys && ImGui::IsKeyPressed(ImGuiKey_Escape)) picked = -1, preview.setHighlight(-1);
        if (!painterKeys) {
            if (keymap.pressed(Action::GizmoMove)) gizmoMode = 0, tool = tool == 2 ? 0 : tool;
            if (keymap.pressed(Action::GizmoRotate)) gizmoMode = 2, tool = tool == 2 ? 0 : tool;
            if (keymap.pressed(Action::GizmoResize)) gizmoMode = 1, tool = tool == 2 ? 0 : tool;
            if (keymap.pressed(Action::ToggleSpace)) settings.gizmoLocal = !settings.gizmoLocal, saveSettings(settings);
            if (keymap.pressed(Action::ToolPick)) {
                if (tool == 2) closePainter();
                tool = 0;
            }
            if (keymap.pressed(Action::ToolPaint)) modelMode ? setMode(2) : startPaintTool();
        }
        // Nudging the picked part by one step.
        if (!painterKeys && selPart >= 0 && showsEdited()) {
            struct N {
                Action a;
                int    axis, sign;
            } const nudges[] = {{Action::NudgeXPlus, 0, 1}, {Action::NudgeXMinus, 0, -1}, {Action::NudgeYPlus, 1, 1},
                                {Action::NudgeYMinus, 1, -1}, {Action::NudgeZPlus, 2, 1}, {Action::NudgeZMinus, 2, -1}};
            for (auto const& n : nudges)
                if (keymap.pressed(n.a, true)) nudgePart(n.axis, n.sign);
        }
        // The view moves with the arrow keys; Page Up / Down zoom (keys as set).
        float const panStep = 14;
        if (keymap.down(Action::PanLeft)) preview.pan(panStep, 0);
        if (keymap.down(Action::PanRight)) preview.pan(-panStep, 0);
        if (keymap.down(Action::PanUp)) preview.pan(0, panStep);
        if (keymap.down(Action::PanDown)) preview.pan(0, -panStep);
        if (keymap.pressed(Action::ZoomIn, true)) preview.zoom(1);
        if (keymap.pressed(Action::ZoomOut, true)) preview.zoom(-1);
    }

    // ---- start page ----

    void startPage(ImVec2 size) {
        auto&       t = T();
        float const w = std::min(size.x, ore::s(640));
        ImGui::SetCursorPos({(size.x - w) / 2, std::max(ore::s(40), size.y * 0.12f)});
        ImGui::BeginGroup();
        ore::text("Tessera Studio", ore::color::Text, fonts::title());
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
        ore::textWrapped(t.welcome, ore::color::TextDim);
        ImGui::Spacing();
        ore::textWrapped(t.startHint, ore::color::Yellow);
        ImGui::PopTextWrapPos();
        ImGui::Dummy({0, ore::s(12)});
        float const bw = (w - ImGui::GetStyle().ItemSpacing.x * 2) / 3;
        if (ore::button("##sNew", t.newPack, ore::Variant::Primary, {bw, ore::s(52)})) startNewPack();
        ImGui::SameLine();
        if (ore::button("##sFolder", t.openFolder, ore::Variant::Secondary, {bw, ore::s(52)}))
            if (auto p = pickPath(window, Pick::Folder)) open(*p);
        ImGui::SameLine();
        if (ore::button("##sFile", t.openFile, ore::Variant::Secondary, {bw, ore::s(52)}))
            if (auto p = pickPath(window, Pick::Pack)) open(*p);
        ImGui::Dummy({0, ore::s(16)});
        ore::text(t.recent, ore::color::Text, fonts::bold());
        {
            ImVec2 const p = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddLine(p, {p.x + w, p.y}, ore::color::PanelEdge, ore::s(1));
            ImGui::Dummy({w, ore::s(4)});
        }
        if (settings.recent.empty()) ore::text(t.noRecent, ore::color::TextDim);
        std::optional<fs::path> chosen;
        for (auto const& p : settings.recent) {
            std::error_code   ec;
            bool const        exists = fs::exists(p, ec);
            std::string const name   = u8(p.filename());
            std::string const where  = u8(p.parent_path());
            fonts::note(name), fonts::note(where);
            ImGui::PushID(where.c_str());
            ImGui::PushID(name.c_str());
            ImVec2 const at = ImGui::GetCursorScreenPos();
            if (ImGui::Selectable("##r", false, exists ? 0 : ImGuiSelectableFlags_Disabled, {w, ImGui::GetTextLineHeight() * 2 + ore::s(6)}))
                chosen = p;
            auto* dl = ImGui::GetWindowDrawList();
            dl->AddText(fonts::bold(), fonts::bold()->FontSize, {at.x + ore::s(6), at.y + ore::s(2)}, exists ? ore::color::Text : ore::color::TextDim,
                        name.c_str());
            dl->AddText({at.x + ore::s(6), at.y + ore::s(4) + ImGui::GetTextLineHeight()}, ore::color::TextDim, where.c_str());
            ImGui::PopID();
            ImGui::PopID();
        }
        ImGui::Dummy({0, ore::s(16)});
        ore::text(t.dropHint, ore::color::TextDim);
        ImGui::EndGroup();
        if (chosen) open(*chosen);
    }

    // ---- left ----

    void blockRow(std::string const& b, bool inThisPack) {
        ImGui::PushID(b.c_str());
        ImVec2 const at = ImGui::GetCursorScreenPos();
        float const  w  = ImGui::GetContentRegionAvail().x;
        float const  h  = ore::s(26);
        if (ImGui::Selectable("##b", b == javaBlock && modelPreview.empty(), 0, {w, h})) chooseBlock(b);
        auto*             dl   = ImGui::GetWindowDrawList();
        float const       is   = ore::s(22);
        ImTextureID const tex  = icon(b);
        if (tex) {
            Preview3D::pixelArt(dl, true);
            dl->AddImage(tex, {at.x + ore::s(2), at.y + (h - is) / 2}, {at.x + ore::s(2) + is, at.y + (h - is) / 2 + is});
            Preview3D::pixelArt(dl, false);
        }
        std::string const name = displayName(b);
        float const       ty   = at.y + (h - ImGui::GetTextLineHeight()) / 2;
        dl->AddText({at.x + is + ore::s(8), ty}, ore::color::Text, name.c_str());
        float const nw = ImGui::CalcTextSize(name.c_str()).x;
        float const idX = at.x + is + ore::s(8) + nw + ore::s(8);
        if (idX < at.x + w - ore::s(20)) {
            ImGui::PushClipRect({idX, at.y}, {at.x + w - ore::s(14), at.y + h}, true);
            dl->AddText({idX, ty}, ore::color::TextDim, b.c_str());
            ImGui::PopClipRect();
        }
        if (inThisPack) dl->AddCircleFilled({at.x + w - ore::s(7), at.y + h / 2}, ore::s(3.5f), ore::color::GreenEdge);
        if (inThisPack && ImGui::BeginPopupContextItem("##bctx")) {
            if (ImGui::MenuItem(T().openJsonMenu)) chooseBlock(b), openCode("assets/minecraft/blockstates/" + b + ".json");
            if (ImGui::MenuItem(T().revealFile, nullptr, false, editable())) revealInExplorer(pack->folder / pathOf(stateFile(b)));
            ImGui::Separator();
            if (ImGui::MenuItem(T().takeOut, nullptr, false, editable())) takeOut(b);
            if (ImGui::IsItemHovered()) ore::tooltip(T().takeOutHint);
            ImGui::EndPopup();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ore::tooltip(std::format("{}\n{}", name, b).c_str());
        ImGui::PopID();
    }

    void blocksTab() {
        auto& t = T();
        if (ore::button("##addBlock", t.addBlock, ore::Variant::Primary, {ImGui::GetContentRegionAvail().x, 0}, !editable())) startAddBlock();
        if (!editable() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ore::tooltip(t.readOnlyPack);
        ore::searchField("##search", search, sizeof(search), t.search, ImGui::GetContentRegionAvail().x);
        ImGui::BeginChild("##blocklist");
        std::string const needle = search;
        auto matches = [&](std::string const& b) { return containsNoCase(b, needle) || containsNoCase(names.name(b), needle); };
        std::set<std::string> const in(packBlocks.begin(), packBlocks.end());
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {ImGui::GetStyle().ItemSpacing.x, ore::s(1)});
        ImGui::PushStyleVar(ImGuiStyleVar_IndentSpacing, ore::s(16));
        {
            std::vector<std::string> list;
            for (auto const& b : packBlocks)
                if (matches(b)) list.push_back(b);
            if (!needle.empty()) ImGui::SetNextItemOpen(true, ImGuiCond_Always);
            if (ImGui::TreeNodeEx(std::format("{} ({})###inpack", t.inPackBlocks, list.size()).c_str(), ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth)) {
                if (list.empty()) ore::textWrapped(t.noRules, ore::color::TextDim);
                for (auto const& b : list) blockRow(b, true);
                ImGui::TreePop();
            }
        }
        // Every block, by group.
        static std::vector<std::pair<Category, std::string>> const all = [] {
            std::vector<std::pair<Category, std::string>> v;
            for (auto const& b : javaBlocks()) v.push_back({categoryOf(b), b});
            return v;
        }();
        for (int c = 0; c < int(Category::Count); ++c) {
            std::vector<std::string const*> list;
            for (auto const& [cat, b] : all)
                if (cat == Category(c) && matches(b)) list.push_back(&b);
            if (list.empty()) continue;
            if (!needle.empty()) ImGui::SetNextItemOpen(true, ImGuiCond_Always);
            if (ImGui::TreeNodeEx(std::format("{} ({})###cat{}", categoryName(Category(c)), list.size(), c).c_str(), ImGuiTreeNodeFlags_SpanAvailWidth)) {
                ImGuiListClipper clip;
                clip.Begin(int(list.size()), ore::s(26) + ore::s(1));
                while (clip.Step())
                    for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) blockRow(*list[size_t(i)], in.contains(*list[size_t(i)]));
                ImGui::TreePop();
            }
        }
        filesGroup(0, search);
        ImGui::PopStyleVar(2);
        ImGui::EndChild();
    }

    void modelsTab() {
        auto& t = T();
        if (ore::button("##importModel", t.importModel, ore::Variant::Primary, {ImGui::GetContentRegionAvail().x, 0}, !editable()))
            importImages(pickPaths(window, Pick::Models));
        ore::searchField("##msearch", modelSearch, sizeof(modelSearch), t.search, ImGui::GetContentRegionAvail().x);
        ImGui::BeginChild("##modellist");
        if (packModels.empty()) ore::textWrapped(t.noModels, ore::color::TextDim);
        auto modelRow = [&](std::string const& m) {
            ImGui::PushID(m.c_str());
            std::string const leaf = m.substr(m.rfind('/') + 1);
            // Its picture in 3D on the left, as the blocks list has.
            ImVec2 const at = ImGui::GetCursorScreenPos();
            float const  h  = ore::s(26), is = ore::s(22);
            bool const   chosen = ImGui::Selectable(("##m" + leaf).c_str(), modelPreview == m, 0, {ImGui::GetContentRegionAvail().x, h});
            if (ImGui::BeginDragDropSource()) { // onto the 3D view: the shown block uses it
                ImGui::SetDragDropPayload("TS_MODEL", m.c_str(), m.size() + 1);
                if (ImTextureID const tex = modelIcon(m)) ImGui::Image(tex, {ore::s(32), ore::s(32)}), ImGui::SameLine();
                ImGui::TextUnformatted(m.c_str());
                ImGui::EndDragDropSource();
            }
            auto*        dl     = ImGui::GetWindowDrawList();
            if (ImTextureID const tex = modelIcon(m)) {
                Preview3D::pixelArt(dl, true);
                dl->AddImage(tex, {at.x + ore::s(2), at.y + (h - is) / 2}, {at.x + ore::s(2) + is, at.y + (h - is) / 2 + is});
                Preview3D::pixelArt(dl, false);
            }
            fonts::note(leaf);
            dl->AddText({at.x + is + ore::s(8), at.y + (h - ImGui::GetTextLineHeight()) / 2}, ore::color::Text, leaf.c_str());
            if (chosen) {
                        modelPreview = m;
                javaBlock.clear();
                focusTexture.clear();
                viewDirty = true;
                go(Details);
            }
            if (ImGui::BeginPopupContextItem("##ctx")) {
                if (ImGui::MenuItem(t.openJsonMenu)) openModelJson(m);
                if (ImGui::MenuItem(t.elEditThis)) startEditing(m);
                if (ImGui::MenuItem(t.useInNewBlock, nullptr, false, editable())) startAddBlock(m);
                if (ImGui::MenuItem(t.duplicate, "Ctrl+C/V", false, editable())) duplicate(2, m);
                if (ImGui::MenuItem(t.renameMenu, nullptr, false, editable())) askRename(true, m);
                if (ImGui::MenuItem(t.revealFile, nullptr, false, editable())) revealInExplorer(modelPath(m));
                ImGui::Separator();
                if (ImGui::MenuItem(t.deleteTexture, nullptr, false, editable())) deleteFile(modelPath(m), m);
                ImGui::EndPopup();
            }
            ImGui::PopID();
        };
        // In groups: 3D, flat (2D) and item models, each a folder tree.
        char const* groups[] = {t.models3d, t.modelsFlat, t.modelsItem};
        for (int g = 0; g < 3; ++g) {
            std::vector<std::string> list;
            for (auto const& m : packModels)
                if (modelKind[m] == g && containsNoCase(m, modelSearch)) list.push_back(m);
            if (list.empty()) continue;
            if (modelSearch[0]) ImGui::SetNextItemOpen(true, ImGuiCond_Always);
            if (ImGui::TreeNodeEx(std::format("{} ({})###mg{}", groups[g], list.size(), g).c_str(), ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth)) {
                pathTree(list, modelSearch, modelRow);
                ImGui::TreePop();
            }
        }
        filesGroup(1, modelSearch);
        ImGui::EndChild();
    }

    // ---- the textures list: the shown block's pictures first, then the pack's by kind ----

    enum TexGroup { TgBlock, TgItem, TgEntity, TgCtm, TgBedrock, TgOther, TgCount };
    static int textureGroup(std::string const& n) {
        if (n.starts_with("bedrock:")) return TgBedrock;
        std::string_view p = n;
        if (auto c = p.find(':'); c != std::string_view::npos) p.remove_prefix(c + 1);
        if (p.starts_with("block/")) return TgBlock;
        if (p.starts_with("item/")) return TgItem;
        if (p.starts_with("entity/")) return TgEntity;
        if (p.starts_with("optifine/")) return TgCtm;
        return TgOther;
    }
    // The block a picture most likely belongs to, in words ("anvil_top" -> 鐵砧), or "".
    std::map<std::string, std::string> texBlockNames;
    std::string const& textureBlock(std::string const& name) {
        auto [it, fresh] = texBlockNames.try_emplace(name);
        if (!fresh) return it->second;
        std::string leaf = name.substr(name.rfind('/') + 1);
        for (char const* end : {"_n", "_s"}) // labPBR maps: their picture's block
            if (leaf.size() > 2 && leaf.ends_with(end)) leaf.resize(leaf.size() - 2);
        std::string best;
        for (auto const& b : javaBlocks())
            if (b.size() > best.size() && leaf.starts_with(b) && (leaf.size() == b.size() || leaf[b.size()] == '_')) best = b;
        if (!best.empty()) it->second = displayName(best);
        return it->second;
    }
    char const* texTag(std::string const& name) const {
        auto& t = T();
        if (name.ends_with("_n")) return t.texTagNormal;
        if (name.ends_with("_s")) return t.texTagSpecular;
        if (name.starts_with("bedrock:")) return t.texTagBedrock;
        return nullptr;
    }

    void textureRow(std::string const name, char const* id) { // (a copy: a click can save a picture, which moves the lists)
        auto&       t  = T();
        float const th = ore::s(36);
        ImGui::PushID(id);
        ImGui::PushID(name.c_str());
        ImVec2 const at = ImGui::GetCursorScreenPos();
        float const  w  = ImGui::GetContentRegionAvail().x;
        bool const clicked = ImGui::Selectable("##t", focusTexture == name, ImGuiSelectableFlags_AllowOverlap | ImGuiSelectableFlags_AllowDoubleClick, {w, th + ore::s(4)});
        if (ImGui::BeginDragDropSource()) { // onto a face of the 3D view, or onto the canvas
            ImGui::SetDragDropPayload("TS_TEX", name.c_str(), name.size() + 1);
            auto const& e = store.get(name);
            if (!e.image.empty()) image(&e.image, ore::s(32)), ImGui::SameLine();
            ImGui::TextUnformatted(name.c_str());
            ImGui::EndDragDropSource();
        }
        if (clicked) {
            focusTexture = name;
            picked       = -1;
            preview.setHighlight(-1);
            if (paintMode) openPainter(name), focusRequests.clear();
            else {
                followPainter(name);
                go(Details);
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) openPainter(name);
            }
        }
        if (ImGui::IsItemHovered()) ore::tooltip(name.c_str());
        if (ImGui::BeginPopupContextItem("##ctx")) {
            textureMenu(name);
            ImGui::EndPopup();
        }
        ImGui::SetCursorScreenPos({at.x + ore::s(2), at.y + ore::s(2)});
        auto const& e = store.get(name);
        image(e.image.empty() ? nullptr : &e.image, th);
        // Two lines: the picture's name, then the block it is for and what kind of picture it is.
        std::string const  leaf  = name.substr(name.rfind('/') + 1);
        std::string const& block = textureBlock(name);
        std::string        sub   = block;
        if (char const* tag = texTag(name)) sub += (sub.empty() ? "" : " · ") + std::string(tag);
        if (e.source == TextureStore::Game || e.source == TextureStore::Jar) sub += (sub.empty() ? "" : " · ") + std::string(t.texTagVanilla);
        fonts::note(sub);
        auto*       dl = ImGui::GetWindowDrawList();
        float const x  = at.x + th + ore::s(10);
        ImGui::PushClipRect({x, at.y}, {at.x + w, at.y + th + ore::s(4)}, true);
        if (sub.empty()) dl->AddText({x, at.y + (th + ore::s(4) - ImGui::GetTextLineHeight()) / 2}, painter.name() == name ? ore::color::Yellow : ore::color::Text, leaf.c_str());
        else {
            dl->AddText({x, at.y + ore::s(2)}, painter.name() == name ? ore::color::Yellow : ore::color::Text, leaf.c_str());
            dl->AddText({x, at.y + ore::s(20)}, ore::color::TextDim, sub.c_str());
        }
        ImGui::PopClipRect();
        ImGui::SetCursorScreenPos({at.x, at.y + th + ore::s(6)});
        ImGui::PopID();
        ImGui::PopID();
    }

    void texturesTab() {
        auto& t = T();
        float       half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) / 2;
        bool const  two  = std::max(ImGui::CalcTextSize(t.importTextures).x, ImGui::CalcTextSize(t.newTexture).x) + ore::s(16) <= half;
        if (!two) half = ImGui::GetContentRegionAvail().x; // no room for both: one under the other
        if (ore::button("##import", t.importTextures, ore::Variant::Primary, {half, 0}, !editable())) importImages(pickPaths(window, Pick::Images));
        if (two) ImGui::SameLine();
        if (ore::button("##newTex", t.newTexture, ore::Variant::Secondary, {half, 0}, !editable())) {
            newTexOpen = true;
            std::snprintf(texName, sizeof(texName), "%s", "block/new_texture");
            texSize = 16;
        }
        ore::searchField("##texsearch", texSearch, sizeof(texSearch), t.search, ImGui::GetContentRegionAvail().x);
        ImGui::BeginChild("##texlist");
        std::string const needle = texSearch;
        auto matches = [&](std::string const& n) { return needle.empty() || containsNoCase(n, needle) || containsNoCase(textureBlock(n), needle); };
        // The shown block's pictures (the pack's and the game's), in the order its faces use them.
        std::vector<std::string> mine;
        for (auto const& n : drawn.textures)
            if (!n.empty() && std::find(mine.begin(), mine.end(), n) == mine.end() && matches(n)) mine.push_back(n);
        if (!mine.empty() && !javaBlock.empty()) {
            std::string const head = tr(t.texThisBlock, displayName(javaBlock), mine.size()) + "###texmine";
            fonts::note(head);
            ImGui::SetNextItemOpen(true, ImGuiCond_Once);
            if (ImGui::CollapsingHeader(head.c_str())) {
                for (auto const& n : mine) textureRow(n, "mine");
                ImGui::Spacing();
            }
        }
        // The pack's own pictures by kind.
        std::array<std::vector<std::string>, TgCount> groups; // copies: a click in the list can add to ownTextures
        for (auto const& n : ownTextures)
            if (matches(n)) groups[size_t(textureGroup(n))].push_back(n);
        char const* titles[TgCount] = {t.texGroupBlock, t.texGroupItem, t.texGroupEntity, t.texGroupCtm, t.texGroupBedrock, t.texGroupOther};
        if (ownTextures.empty()) ore::textWrapped(t.noTextures, ore::color::TextDim);
        for (int g = 0; g < TgCount; ++g) {
            if (groups[size_t(g)].empty()) continue;
            std::string const head = std::format("{} ({})###texg{}", titles[g], groups[size_t(g)].size(), g);
            fonts::note(head);
            if (!needle.empty()) ImGui::SetNextItemOpen(true); // a search shows what it found
            else ImGui::SetNextItemOpen(g == TgBlock, ImGuiCond_Once);
            if (!ImGui::CollapsingHeader(head.c_str())) continue;
            ImGuiListClipper clip; // packs hold thousands of pictures
            clip.Begin(int(groups[size_t(g)].size()), ore::s(36) + ore::s(6));
            while (clip.Step())
                for (int k = clip.DisplayStart; k < clip.DisplayEnd; ++k) textureRow(groups[size_t(g)][size_t(k)], "own");
        }
        filesGroup(2, texSearch);
        ImGui::EndChild();
    }

    void textureMenu(std::string const& name) {
        auto& t = T();
        if (ImGui::MenuItem(t.paintThis, nullptr, false, canPaint(name))) openPainter(name);
        std::string const meta = "assets/minecraft/textures/" + name + ".png.mcmeta";
        if (std::find(packFiles.begin(), packFiles.end(), meta) != packFiles.end() && ImGui::MenuItem(t.openMcmeta)) openCode(meta);
        if (ImGui::MenuItem(t.openExternal, nullptr, false, editable())) openExternal(name);
        if (ImGui::MenuItem(t.replaceTexture, nullptr, false, editable())) replaceTexture(name);
        if (ImGui::MenuItem(t.duplicate, "Ctrl+C/V", false, editable())) duplicate(1, name);
        if (ImGui::MenuItem(t.renameMenu, nullptr, false, inPack(name) && !name.starts_with("bedrock:") && !name.starts_with("optifine/"))) askRename(false, name);
        if (ImGui::MenuItem(t.revealFile, nullptr, false, inPack(name))) revealInExplorer(texturePath(pack->folder, name));
        ImGui::Separator();
        if (ImGui::MenuItem(t.deleteTexture, nullptr, false, inPack(name))) deleteFile(texturePath(pack->folder, name), name);
    }

    // ---- centre ----

    bool segmented(char const* id, std::vector<char const*> const& labels, int& value, ore::Variant on = ore::Variant::Primary) {
        bool changed = false;
        ImGui::PushID(id);
        for (size_t i = 0; i < labels.size(); ++i) {
            if (i) ImGui::SameLine(0, ore::s(2));
            std::string const bid = std::format("##s{}", i);
            if (ore::button(bid.c_str(), labels[i], int(i) == value ? on : ore::Variant::Dark)) {
                changed = value != int(i);
                value   = int(i);
            }
        }
        ImGui::PopID();
        return changed;
    }

    void stateBar() {
        if (javaBlock.empty() || !modelPreview.empty()) return;
        auto const& states = statesOf(javaBlock);
        float const avail = ImGui::GetContentRegionAvail().x;
        float       used  = 0;
        for (auto const& [key, values] : states.props) {
            std::string const cur   = jstate.contains(key) ? jstate[key] : values.front();
            std::string const label = key + ":";
            float             comboW = ore::s(70);
            for (auto const& v : values) comboW = std::max(comboW, ImGui::CalcTextSize(v.c_str()).x + ore::s(40));
            float const itemW = ImGui::CalcTextSize(label.c_str()).x + comboW + ore::s(16);
            if (used > 0 && used + itemW < avail) ImGui::SameLine(0, ore::s(14));
            else used = 0;
            used += itemW;
            ImGui::AlignTextToFramePadding();
            ore::text(label.c_str(), ore::color::TextDim);
            std::string const says = stateWord(key), curSays = stateWord(cur);
            auto const tip = [&] {
                if (says.empty() || !ImGui::IsItemHovered()) return;
                std::string const text = std::format("{}：{}", says, curSays.empty() ? cur : curSays);
                fonts::note(text), ore::tooltip(text.c_str());
            };
            tip();
            ImGui::SameLine();
            ImGui::SetNextItemWidth(comboW);
            if (ImGui::BeginCombo(("##p_" + key).c_str(), cur.c_str())) {
                for (auto const& v : values) {
                    std::string const word = stateWord(v), shown = word.empty() ? v : std::format("{}  {}", v, word);
                    fonts::note(shown);
                    if (ImGui::Selectable(shown.c_str(), v == cur)) {
                        jstate[key] = v;
                        viewDirty   = true;
                    }
                }
                ImGui::EndCombo();
            } else tip();
        }
    }

    // Does showing `to` cover `from` (same tabbed place), or open a panel that was closed?
    bool replaces(int from, int to) const {
        if (!settings.panels[size_t(to)]) return true;
        ImGuiWindow* a = ImGui::FindWindowByName(panelId(from));
        ImGuiWindow* b = ImGui::FindWindowByName(panelId(to));
        return a && b && a->DockNode && a->DockNode == b->DockNode;
    }
    // Shows a panel because of something the person did; remembers the way back when it is a new frame.
    void go(int to) {
        int const from = area;
        if (from != to && from >= 0 && from < PanelCount && replaces(from, to)) {
            frames.push_back({to, from, settings.panels[size_t(to)] != 0, framePainting, framePlace});
            if (frames.size() > 50) frames.erase(frames.begin());
        }
        show(to);
    }
    void goBackFrom(size_t i) {
        Frame const f = frames[i];
        frames.resize(i);
        if (!(f.place == here())) {
            javaBlock = f.place.block, jstate = f.place.state, modelPreview = f.place.model, focusTexture = f.place.texture;
            loadBlockstate();
            picked    = -1;
            viewDirty = true;
        }
        if ((f.to == Canvas || f.to == Paint) && !f.painting) { // painting ends: its other frame goes too
            closePainter();
            std::erase_if(frames, [](Frame const& g) { return g.to == Canvas || g.to == Paint; });
        }
        if (!f.toWasOpen) settings.panels[size_t(f.to)] = false;
        show(f.from);
    }
    // "← Back" at the top of a panel that was reached by a button.
    void frameBack(int panel) {
        for (size_t i = frames.size(); i-- > 0;)
            if (frames[i].to == panel) {
                std::string const label = std::format("← {}  ·  {}", T().back, panelName(frames[i].from));
                fonts::note(label);
                if (ore::button(std::format("##back{}", panel).c_str(), label.c_str(), ore::Variant::Dark)) goBackFrom(i);
                ImGui::Spacing();
                return;
            }
    }

    struct CamView {
        char const* label;
        float       yaw, pitch;
    };
    std::array<CamView, 4> cameraViews() const {
        auto& t = T();
        return {{{t.camFront, kPi, 0.f}, {t.camSide, -kPi / 2, 0.f}, {t.camTop, kPi, 1.55f}, {t.camIso, -2.4f, 0.5f}}};
    }

    // A drawn tool picture (no icon font): 0 move, 1 rotate, 2 resize, 3 paint.
    static void toolIcon(ImDrawList* dl, int which, ImVec2 c, float r, ImU32 col) {
        float const w = std::max(1.5f, r * 0.14f);
        auto        head = [&](ImVec2 tip, ImVec2 dir) { // a small filled arrow head
            ImVec2 const n{-dir.y, dir.x};
            float const  l = r * 0.32f, h = r * 0.22f;
            dl->AddTriangleFilled(tip, {tip.x - dir.x * l + n.x * h, tip.y - dir.y * l + n.y * h}, {tip.x - dir.x * l - n.x * h, tip.y - dir.y * l - n.y * h}, col);
        };
        switch (which) {
        case 0: // four arrows
            dl->AddLine({c.x - r * 0.8f, c.y}, {c.x + r * 0.8f, c.y}, col, w);
            dl->AddLine({c.x, c.y - r * 0.8f}, {c.x, c.y + r * 0.8f}, col, w);
            head({c.x + r, c.y}, {1, 0}), head({c.x - r, c.y}, {-1, 0}), head({c.x, c.y - r}, {0, -1}), head({c.x, c.y + r}, {0, 1});
            break;
        case 1: { // a turning arrow
            dl->PathArcTo(c, r * 0.75f, -kPi * 0.35f, kPi * 1.25f, 24);
            dl->PathStroke(col, 0, w);
            float const a = -kPi * 0.35f;
            ImVec2 const tip{c.x + std::cos(a) * r * 0.75f, c.y + std::sin(a) * r * 0.75f};
            head({tip.x + r * 0.1f, tip.y + r * 0.25f}, {std::sin(-a), std::cos(a) * -1.f});
            break;
        }
        case 2: // a box with a corner pulled out
            dl->AddRect({c.x - r * 0.85f, c.y - r * 0.2f}, {c.x + r * 0.2f, c.y + r * 0.85f}, col, 0, 0, w);
            dl->AddLine({c.x - r * 0.1f, c.y + r * 0.1f}, {c.x + r * 0.75f, c.y - r * 0.75f}, col, w);
            head({c.x + r * 0.9f, c.y - r * 0.9f}, {0.7071f, -0.7071f});
            break;
        default: // a brush
            dl->AddLine({c.x + r * 0.85f, c.y - r * 0.85f}, {c.x - r * 0.1f, c.y + r * 0.1f}, col, w * 1.6f);
            dl->AddCircleFilled({c.x - r * 0.45f, c.y + r * 0.45f}, r * 0.38f, col);
        }
    }

    // The tools, one below the other on the left of the view.
    void toolStrip() {
        auto&       t  = T();
        float const b  = ore::s(40);
        auto*       dl = ImGui::GetWindowDrawList();
        struct Tool {
            char const* name;
            Action      key;
        } const tools[] = {{t.gizmoMove, Action::GizmoMove}, {t.gizmoRotate, Action::GizmoRotate}, {t.gizmoResize, Action::GizmoResize}, {t.toolPaint, Action::ToolPaint}};
        int const current = tool == 2 ? 3 : gizmoMode == 2 ? 1 : gizmoMode == 1 ? 2 : 0;
        for (int i = 0; i < 4; ++i) {
            ImVec2 const at = ImGui::GetCursorScreenPos();
            ImGui::PushID(i);
            bool const click = ImGui::InvisibleButton("##tool", {b, b}) && !gameView;
            bool const hov   = ImGui::IsItemHovered();
            ImGui::PopID();
            bool const on = i == current && !gameView;
            dl->AddRectFilled(at, {at.x + b, at.y + b}, on ? ore::color::Green : hov && !gameView ? ore::color::DarkHover : ore::color::Dark, ore::s(3));
            if (on) dl->AddRect(at, {at.x + b, at.y + b}, ore::color::GreenEdge, ore::s(3), 0, ore::s(1.5f));
            toolIcon(dl, i, {at.x + b / 2, at.y + b / 2}, b * 0.3f, gameView ? ore::color::PanelEdge : on ? ore::color::Text : ore::color::Gray);
            if (hov) {
                std::string const key = chordOf(tools[i].key);
                std::string const tip = key.empty() ? std::string(tools[i].name) : std::format("{}  ({})", tools[i].name, key);
                fonts::note(tip);
                ore::tooltip(tip.c_str());
            }
            if (click) {
                if (i == 3) modelMode ? setMode(2) : startPaintTool(); // the parts layout has no canvas: painting has its own mode
                else {
                    if (tool == 2) closePainter(); // leaving the paint tool ends painting (saved)
                    tool      = 0;
                    gizmoMode = i == 0 ? 0 : i == 1 ? 2 : 1;
                }
            }
            if (i == 2) ImGui::Dummy({b, ore::s(6)}); // painting is apart from the part tools
        }
    }

    // Above the view: what is shown, the handles' space and step on the right, then the block's states.
    void viewHeader() {
        auto& t = T();
        std::string const title = !modelPreview.empty() ? modelPreview : javaBlock.empty() ? std::string() : displayName(javaBlock);
        fonts::note(title);
        float const rightEdge = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        ImGui::AlignTextToFramePadding();
        ore::text(title.c_str(), ore::color::Text, fonts::bold());
        if (modelPreview.empty() && !javaBlock.empty()) {
            ImGui::SameLine();
            ore::text(javaBlock.c_str(), ore::color::TextDim);
        }
        if (tool != 2 && !gameView) {
            float const steps[] = {1.f, 0.5f, 0.25f, 0.1f, 0.f};
            int         si      = 0;
            for (int i = 0; i < 5; ++i)
                if (std::abs(settings.moveStep - steps[i]) < 1e-4f) si = i;
            char const*       stepNames[] = {"1", "0.5", "0.25", "0.1", t.stepFree};
            std::string const stepLabel   = std::format("{} {}", t.step, stepNames[si]);
            char const*       spaceLabel  = settings.gizmoLocal ? t.spaceLocal : t.spaceWorld;
            fonts::note(stepLabel);
            float const comboW = ore::s(118);
            float const x      = rightEdge - comboW * 2 - ore::s(8);
            if (x > ImGui::GetItemRectMax().x + ore::s(16)) {
                ImGui::SameLine();
                ImGui::SetCursorScreenPos({x, ImGui::GetCursorScreenPos().y});
            }
            ImGui::SetNextItemWidth(comboW);
            if (ImGui::BeginCombo("##space", spaceLabel)) {
                if (ImGui::Selectable(t.spaceWorld, !settings.gizmoLocal)) settings.gizmoLocal = false, saveSettings(settings);
                if (ImGui::Selectable(t.spaceLocal, settings.gizmoLocal)) settings.gizmoLocal = true, saveSettings(settings);
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered()) ore::tooltip(t.spaceHint);
            ImGui::SameLine(0, ore::s(8));
            ImGui::SetNextItemWidth(comboW);
            if (ImGui::BeginCombo("##step", stepLabel.c_str())) {
                for (int i = 0; i < 5; ++i)
                    if (ImGui::Selectable(stepNames[i], i == si)) settings.moveStep = steps[i], saveSettings(settings);
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered()) ore::tooltip(t.stepHint);
        }
        stateBar();
    }

    // Floating on the view's top right: 3D / unfolded and the camera views; "?" for the mouse hints.
    void viewOverlay(ImVec2 at, ImVec2 size) {
        auto&       t   = T();
        ImVec2 const keep = ImGui::GetCursorScreenPos();
        float const pad = ore::s(8);
        float const camW = ImGui::CalcTextSize(t.camera).x + ore::s(34);
        float const segW = ImGui::CalcTextSize(t.viewShape).x + ImGui::CalcTextSize(t.viewFlat).x + ore::s(34) * 2 + ore::s(2);
        bool const  one  = segW + ore::s(8) + camW + pad * 2 <= size.x; // a narrow view: the camera on a line of its own
        ImGui::SetCursorScreenPos({std::max(at.x + size.x - segW - (one ? camW + ore::s(8) : 0.f) - pad, at.x), at.y + pad});
        int flat = flatView ? 1 : 0;
        if (segmented("flat", {t.viewShape, t.viewFlat}, flat, ore::Variant::Secondary)) flatView = flat == 1;
        if (one) ImGui::SameLine(0, ore::s(8));
        else ImGui::SetCursorScreenPos({std::max(at.x + size.x - camW - pad, at.x), ImGui::GetItemRectMax().y + ore::s(4)});
        if (ore::button("##camMenu", t.camera, ore::Variant::Dark)) ImGui::OpenPopup("##cams");
        if (ImGui::BeginPopup("##cams")) {
            for (auto const& v : cameraViews())
                if (ImGui::MenuItem(v.label)) flatView = false, preview.setView(v.yaw, v.pitch);
            ImGui::EndPopup();
        }
        float const q = ImGui::GetFrameHeight();
        ImGui::SetCursorScreenPos({at.x + size.x - q - pad, at.y + size.y - q - pad});
        if (ore::button("##help", "?", ore::Variant::Dark, {q, q})) openManual("preview");
        if (ImGui::IsItemHovered())
            ore::tooltip(std::format("{}\n{}", tool == 2 && painter.isOpen() && painter.paintsWithPointer() && !gameView ? t.paintCamHint : t.camHint, t.manualClick).c_str());
        ImGui::SetCursorScreenPos(keep);
    }

    // Something dragged from a list and let go on the 3D view: a picture goes on the face under it,
    // a model becomes the shown block's model.
    void viewDrop(ImVec2 at) {
        if (!ImGui::BeginDragDropTarget()) return;
        ImVec2 const m = ImGui::GetIO().MousePos;
        if (ImGuiPayload const* pl = ImGui::AcceptDragDropPayload("TS_TEX", ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) {
            int const q = gameView ? -1 : preview.pick(m.x - at.x, m.y - at.y);
            if (q >= 0 && editable()) splitFace(q, static_cast<char const*>(pl->Data));
            else setMessage(T().dropNoFace, true);
        }
        if (ImGuiPayload const* pl = ImGui::AcceptDragDropPayload("TS_MODEL")) useModel(static_cast<char const*>(pl->Data));
        ImGui::EndDragDropTarget();
    }
    void useModel(std::string const& model) {
        auto& t = T();
        if (!modelPreview.empty() || javaBlock.empty()) { // looking at a model, not a block: look at this one
            modelPreview = model, viewDirty = true;
            return;
        }
        if (!editable()) return setMessage(t.needFolderPack, true);
        if (stateBroken()) return;
        if (!bs) { // not in the pack yet: add it first
            std::string note;
            if (startBlock(pack->folder, src, store, javaBlock, note)) modelAfterOpen = model, selectAfterOpen = javaBlock, stateAfterOpen = jstate, reload();
            else setMessage(t.cannotStart, true);
            return;
        }
        std::vector<Placement>* ps = nullptr;
        if (!bs->multipart) {
            int const v = bs->variantFor(jstate);
            if (v < 0) bs->variants.emplace_back(stateKey(jstate), std::vector<Placement>{Placement{model}});
            else ps = &bs->variants[size_t(v)].second;
        } else if (auto const parts = bs->partsFor(jstate); !parts.empty()) ps = &bs->parts[size_t(parts.front())].apply;
        if (ps && !ps->empty()) ps->front().model = model;
        else if (ps) ps->push_back(Placement{model});
        saveState();
        setMessage(tr(t.modelDropped, model), false);
    }

    // Animated pictures play in the 3D view as in the game (the one being painted shows the canvas's frame).
    std::map<std::string, Json> metaCache;
    bool viewMoves = false;
    void animateView() {
        std::map<java::Image const*, int> frames;
        double const                      ticks = ImGui::GetTime() * 20.0;
        for (size_t i = 0; i < drawn.quads.size() && i < drawn.textures.size(); ++i) {
            java::Image const* img = drawn.quads[i].tex;
            if (!img || frames.contains(img) || img->width <= 0 || img->height <= img->width || img->height % img->width) continue;
            std::string const& name = drawn.textures[i];
            int const          n    = img->height / img->width;
            if (painter.isOpen() && painter.name() == name) {
                frames[img] = std::clamp(painter.shownFrame(), 0, n - 1);
                continue;
            }
            auto it = metaCache.find(name);
            if (it == metaCache.end()) {
                Json meta = readMeta(name);
                if (meta.is_null() && game && store.get(name).source == TextureStore::Game) meta = game->animation(name); // the game's flipbooks
                it = metaCache.emplace(name, std::move(meta)).first;
            }
            Json const& m = it->second;
            if (!m.is_object() || !m.contains("animation") || !m["animation"].is_object()) continue;
            Json const& a  = m["animation"];
            int const   ft = std::max(1, valueOr(a, "frametime", 1));
            std::vector<std::pair<int, int>> seq;
            if (a.contains("frames") && a["frames"].is_array())
                for (auto const& e : a["frames"]) {
                    if (e.is_number_integer()) seq.push_back({e.get<int>(), ft});
                    else if (e.is_object()) seq.push_back({valueOr(e, "index", 0), std::max(1, valueOr(e, "time", ft))});
                }
            std::erase_if(seq, [&](auto const& f) { return f.first < 0 || f.first >= n; });
            if (seq.empty())
                for (int k = 0; k < n; ++k) seq.push_back({k, ft});
            long long total = 0;
            for (auto const& f : seq) total += f.second;
            long long at = (long long)ticks % total;
            for (auto const& f : seq) {
                if (at < f.second) {
                    frames[img] = f.first;
                    break;
                }
                at -= f.second;
            }
        }
        viewMoves = !frames.empty();
        preview.setFrames(std::move(frames));
    }

    void view3d(ImVec2 size) {
        auto& t = T();
        if (viewDirty) rebuildView(), restorePick();
        animateView();
        Preview3D::Options opts{settings.background, settings.grid, settings.outline, settings.sensitivity, settings.invertX, settings.invertY, settings.axes};
        if (lightMode) {
            auto const l = lighting();
            preview.setLighting(l), preview.setMaps(pbrMaps());
            for (int i = 0; i < 3; ++i) opts.background[size_t(i)] = std::min(l.ambient[size_t(i)] * 0.45f + 0.05f, 1.f); // the sky
        } else preview.setLighting({}), preview.setMaps({});
        preview.setOptions(opts);
        ImVec2 const      at  = ImGui::GetCursorScreenPos();
        ImTextureID const tex = preview.render(int(size.x), int(size.y));
        ImGui::SetNextItemAllowOverlap(); // the buttons floating on the view stay clickable
        ImGui::InvisibleButton("##view", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
        viewDrop(at);
        auto* dl = ImGui::GetWindowDrawList();
        dl->AddImage(tex, at, {at.x + size.x, at.y + size.y}); // first, so handles and labels draw over it
        dl->AddRect(at, {at.x + size.x, at.y + size.y}, ore::color::Outline, 0, 0, ore::s(2));
        ImGuiIO&   io        = ImGui::GetIO();
        bool const paintMode = tool == 2 && painter.isOpen() && painter.paintsWithPointer() && !gameView;
        bool const partsMode = tool != 2 && !gameView && !editName.empty() && selPart >= 0 && showsEdited();
        float const mx = io.MousePos.x - at.x, my = io.MousePos.y - at.y;
        if (ImGui::IsItemActivated()) dragging = false, gizmoUsed = false;
        bool const shift = io.KeyShift;
        if (lightMode && !gameView) lightOverlay(at, size);
        // Turning, moving, zooming.
        if (ImGui::IsItemActive() && gizmoAxis < 0 && lightDrag < 0) {
            bool const turnButton = paintMode ? ImGui::IsMouseDragging(ImGuiMouseButton_Right, ore::s(2))
                                              : (ImGui::IsMouseDragging(ImGuiMouseButton_Left, ore::s(3)) && !shift) || ImGui::IsMouseDragging(ImGuiMouseButton_Right, ore::s(2));
            bool const panButton = ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0) || (!paintMode && shift && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0));
            if (turnButton) dragging = true, preview.orbit(io.MouseDelta.x, io.MouseDelta.y);
            else if (panButton) dragging = true, preview.pan(io.MouseDelta.x, io.MouseDelta.y);
        }
        if (ImGui::IsItemHovered() && io.MouseWheel != 0) preview.zoom(io.MouseWheel);
        // Parts: the handles of the picked part, else a click picks a part.
        if (partsMode) partsGizmo(at, size);
        else preview.setBox(false);
        // Painting on the model, or picking a face.
        if (paintMode) {
            auto paintAt = [&](bool first) {
                auto const hit = preview.pickAt(mx, my, false);
                if (hit.quad < 0 || size_t(hit.quad) >= drawn.textures.size()) return;
                std::string const& name = drawn.textures[size_t(hit.quad)];
                if (hit.quad != picked) { // another face: a click picks it, the next one paints
                    if (first) pickForPaint(hit.quad);
                    return;
                }
                if (!canPaint(name)) return;
                if (name != painter.name()) openPainter(name);
                java::Image* img = painter.image();
                int const    fh  = painter.frameHeight();
                int const    px  = std::clamp(int(hit.u * float(img->width)), 0, img->width - 1);
                int const    py  = std::clamp(int(hit.v * float(img->height > img->width ? img->width : img->height)), 0, fh - 1);
                if (first) painter.strokeBegin();
                painter.strokeAt(px, py, false);
            };
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                painting3d = true;
                paintAt(true);
            } else if (painting3d && ImGui::IsMouseDown(ImGuiMouseButton_Left)) paintAt(false);
            if (painting3d && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                painter.strokeEnd();
                painting3d = false;
            }
        } else if (ImGui::IsItemDeactivated() && !dragging && !gizmoUsed && gizmoHover < 0 && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            pickFace(mx, my);
            selectPart(picked); // its part gets the X / Y / Z arrows
        }
        if (testPick) {
            pickFace(testPick->x * size.x, testPick->y * size.y);
            selectPart(picked);
            testPick.reset();
        }

        if (paintMode) dl->AddRect({at.x + 1, at.y + 1}, {at.x + size.x - 1, at.y + size.y - 1}, IM_COL32(255, 160, 40, 255), 0, 0, ore::s(3));
        // Axis names and the compass on the ground.
        if (settings.axes) {
            struct Label {
                float       x, y, z;
                char const* text;
                ImU32       color;
            } const labels[] = {{1.7f, 0, 0, "X", IM_COL32(242, 77, 77, 255)},     {0, 1.7f, 0, "Y", IM_COL32(102, 230, 90, 255)},
                                {0, 0, 1.7f, "Z", IM_COL32(90, 140, 255, 255)},    {0.5f, 0, -1.25f, t.dirNorth, ore::color::TextDim},
                                {0.5f, 0, 2.25f, t.dirSouth, ore::color::TextDim}, {2.25f, 0, 0.5f, t.dirEast, ore::color::TextDim},
                                {-1.25f, 0, 0.5f, t.dirWest, ore::color::TextDim}};
            for (auto const& l : labels) {
                ImVec2 p;
                if (!preview.project(l.x, l.y, l.z, p) || p.x < 0 || p.y < 0 || p.x > size.x || p.y > size.y) continue;
                ImVec2 const ts = ImGui::CalcTextSize(l.text);
                dl->AddText(fonts::bold(), fonts::bold()->FontSize, {at.x + p.x - ts.x / 2, at.y + p.y - ts.y / 2}, l.color, l.text);
            }
            // A small turning axis cross in the corner.
            ImVec2 const c{at.x + ore::s(42), at.y + size.y - ore::s(42)};
            float const  len = ore::s(28);
            struct Axis {
                float       x, y, z;
                char const* n;
                ImU32       col;
            } const axes3[] = {{1, 0, 0, "X", IM_COL32(242, 77, 77, 255)}, {0, 1, 0, "Y", IM_COL32(102, 230, 90, 255)}, {0, 0, 1, "Z", IM_COL32(90, 140, 255, 255)}};
            dl->AddCircleFilled(c, len + ore::s(10), IM_COL32(0, 0, 0, 90));
            for (auto const& a : axes3) {
                ImVec2 const d = preview.screenDir(a.x, a.y, a.z);
                ImVec2 const e{c.x + d.x * len, c.y + d.y * len};
                dl->AddLine(c, e, a.col, ore::s(2.5f));
                dl->AddText({e.x - ore::s(4), e.y - ore::s(8)}, a.col, a.n);
            }
        }
        char const* overlay = nullptr;
        if (gameView && baking) overlay = t.baking;
        else if (drawn.quads.empty() && !javaBlock.empty() && !gameView && !bs) overlay = t.cannotStart;
        else if (javaBlock.empty() && modelPreview.empty()) overlay = t.pickBlock;
        else if (gameView && gameAsIs && !javaBlock.empty())
            overlay = java::blockSkipReason(javaBlock) ? t.gameKeepsShape : bsFrom == 1 ? t.gameNoRule : t.gameNotInPack;
        else if (drawn.quads.empty() && drawn.missingModels.empty()) overlay = t.nothingVisible;
        if (overlay) {
            ImVec2 const ts = ImGui::CalcTextSize(overlay);
            dl->AddText({at.x + std::max(ore::s(8), (size.x - ts.x) / 2), at.y + ore::s(16)}, ore::color::TextDim, overlay);
        }
        if (!drawn.missingModels.empty()) {
            std::string const m = tr(t.missingModel, drawn.missingModels.front());
            fonts::note(m);
            dl->AddText({at.x + ore::s(8), at.y + ore::s(8)}, ore::color::Yellow, m.c_str());
        }
        if (!bs && !javaBlock.empty() && !gameView && !drawn.quads.empty())
        {   // the note sits at the bottom, between the axis cross and the "?" button
            ImVec2 const p0{at.x + ore::s(96), at.y + size.y - ImGui::GetFrameHeight() - ore::s(4)};
            float const  end = at.x + size.x - ImGui::GetFrameHeight() - ore::s(16);
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ore::color::TextDim));
            if (end > p0.x)
                ImGui::RenderTextEllipsis(dl, p0, {end, p0.y + ImGui::GetTextLineHeight()}, end, end, shapeOf(javaBlock, jstate) ? t.shapeRef : t.vanillaRef, nullptr, nullptr);
            ImGui::PopStyleColor();
        }
    }

    void previewPanel() {
        ImGui::BeginGroup();
        toolStrip();
        ImGui::EndGroup();
        ImGui::SameLine(0, ore::s(8));
        ImGui::BeginGroup();
        viewHeader();
        ImVec2 const avail = ImGui::GetContentRegionAvail();
        ImVec2 const size{std::max(avail.x, 16.f), std::max(avail.y, 16.f)};
        ImVec2 const at = ImGui::GetCursorScreenPos();
        if (flatView) flatFaces(size);
        else view3d(size);
        viewOverlay(at, size);
        ImGui::EndGroup();
    }

    // ---- Folder: every file of the pack; JSON: a plain text editor ----

    bool codeDirty() const { return !codeReadOnly && codeText != codeSavedText; }

    void checkCode() {
        codeErr.clear(), codeErrLine = 0, codeErrCol = 0;
        try {
            (void)Json::parse(codeText, nullptr, true, true);
        } catch (Json::parse_error const& e) {
            size_t const at = std::min(codeText.size(), size_t(e.byte > 0 ? e.byte - 1 : 0));
            codeErrLine     = 1 + int(std::count(codeText.begin(), codeText.begin() + std::ptrdiff_t(at), '\n'));
            size_t const ls = at == 0 ? std::string::npos : codeText.rfind('\n', at - 1);
            codeErrCol      = int(at - (ls == std::string::npos ? 0 : ls + 1)) + 1;
            std::string w = e.what();
            if (auto c = w.find("parse error"); c != std::string::npos) w = w.substr(c);
            codeErr = w;
        }
    }

    // Opens a file of the pack ("assets/minecraft/models/block/x.json"); read-only text when it is not in the pack.
    void openCode(std::string const& path, std::optional<std::string> readOnlyText = std::nullopt) {
        if (codeDirty() && path == codePath) return go(Code); // open already, with changes
        if (codeDirty() && !saveCode()) { // text with a mistake, or a file changed meanwhile: it stays
            if (!codeErr.empty()) setMessage(tr(T().codeBroken, codePath), true);
            return go(Code);
        }
        std::optional<std::string> text = readOnlyText;
        codeReadOnly = readOnlyText.has_value() || !editable();
        if (!text && pack && pack->assets) text = pack->assets->read(path);
        if (!text) return;
        codePath      = path;
        codeText      = *text;
        codeSavedText = codeText;
        checkCode();
        go(Code);
    }
    void openModelJson(std::string const& model) {
        std::string const n    = normalName(model);
        std::string const path = "assets/minecraft/models/" + n.substr(n.find(':') == std::string::npos ? 0 : n.find(':') + 1) + ".json";
        if (pack && pack->assets && pack->assets->read(path)) return openCode(path);
        if (auto it = shapeModels.find(n); it != shapeModels.end()) return openCode(n, Json::parse(it->second, nullptr, false).dump(2));
        if (auto t = src.readModel(n)) openCode(n, *t);
    }
    // The file open in the panel may have changed (parts moved in the view, another program): unchanged text follows
    // it, changed text is kept and the panel says so.
    bool   codeChanged = false, codeReread = false;
    double codeCheckedAt = 0;
    void   refreshCode() {
        codeCheckedAt = ImGui::GetTime();
        if (codePath.empty() || codeReadOnly || !editable()) return;
        auto now = readFile(pack->folder / pathOf(codePath));
        if (!now || *now == codeSavedText) {
            codeChanged = false;
            return;
        }
        if (codeDirty() && *now != codeText) {
            codeChanged = true;
            return;
        }
        codeText = codeSavedText = std::move(*now);
        codeChanged = false;
        codeReread  = true;
        checkCode();
    }
    bool saveCode(bool over = false) {
        if (!pack || !codeErr.empty()) return false;
        if (!savePartsNow()) return false;
        refreshCode();
        if (!codeDirty()) return true;
        if (codeChanged && !over) {
            setMessage(tr(T().codeChangedMsg, codePath), true);
            return false;
        }
        if (!writeFile(pack->folder / pathOf(codePath), codeText)) {
            setMessage(failText(T().saveFailed), true);
            return false;
        }
        codeSavedText = codeText;
        codeChanged   = false;
        watcher.rebase();
        setMessage(tr(T().codeSaved, codePath), false);
        State const keep = jstate;
        selectAfterOpen  = javaBlock;
        stateAfterOpen   = keep;
        reload();
        return true;
    }

    static int growString(ImGuiInputTextCallbackData* d) {
        if (d->EventFlag == ImGuiInputTextFlags_CallbackResize) {
            auto* str = static_cast<std::string*>(d->UserData);
            str->resize(size_t(d->BufTextLen));
            d->Buf = str->data();
        }
        return 0;
    }

    void codePanel() {
        auto& t = T();
        if (codePath.empty()) {
            ore::textWrapped(t.codeNone, ore::color::TextDim);
            return;
        }
        if (ImGui::GetTime() - codeCheckedAt > 0.5) refreshCode();
        fonts::note(codePath);
        ore::text(codePath.c_str(), ore::color::TextDim);
        if (codeChanged) {
            ore::textWrapped(t.codeChangedHint, ore::color::Yellow);
            if (ore::button("##cover", t.codeKeepMine, ore::Variant::Primary, {0, 0}, !codeErr.empty())) saveCode(true);
            ImGui::SameLine();
            if (ore::button("##cload", t.codeLoadNew, ore::Variant::Dark)) codeText = codeSavedText, refreshCode();
        }
        if (codeReadOnly) ore::textWrapped(t.codeReadOnly, ore::color::Yellow);
        else {
            if (ore::button("##csave", t.codeSave, ore::Variant::Primary, {0, 0}, !codeDirty() || !codeErr.empty())) saveCode(); // broken JSON is not saved
            ImGui::SameLine();
            if (ore::button("##crevert", t.codeRevert, ore::Variant::Dark, {0, 0}, !codeDirty())) codeText = codeSavedText, checkCode();
            ImGui::SameLine();
            if (ore::button("##cformat", t.codeFormat, ore::Variant::Dark, {0, 0}, !codeErr.empty())) {
                codeText = nlohmann::ordered_json::parse(codeText, nullptr, false, true).dump(2) + "\n"; // keeps the keys in their order
                checkCode();
            }
        }
        if (codeErr.empty()) ore::text(t.codeOk, ore::color::GreenEdge);
        else {
            std::string const e = tr(t.codeError, codeErrLine, codeErrCol);
            fonts::note(e);
            ore::text(e.c_str(), ore::color::Red);
            if (ImGui::IsItemHovered()) ore::tooltip(codeErr.c_str());
        }
        ImGuiInputTextFlags flags = ImGuiInputTextFlags_AllowTabInput | ImGuiInputTextFlags_CallbackResize;
        if (codeReadOnly) flags |= ImGuiInputTextFlags_ReadOnly;
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImGui::ColorConvertU32ToFloat4(ore::color::Inset));
        if (std::exchange(codeReread, false)) // the field keeps its own copy while the cursor is in it
            if (ImGuiID const id = ImGui::GetID("##code"); ImGui::GetActiveID() == id)
                if (auto* st = ImGui::GetInputTextState(id)) st->ReloadUserBufAndKeepSelection();
        if (ImGui::InputTextMultiline("##code", codeText.data(), codeText.capacity() + 1, ImGui::GetContentRegionAvail(), flags, growString, &codeText)) checkCode();
        ImGui::PopStyleColor();
        if (!codeReadOnly && codeErr.empty() && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S) && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) saveCode();
    }

    // One file of the pack in a list: JSON opens in the editor (a blockstate or model also shows in
    // the view), a picture shows in the details (double click: paint it).
    void fileRow(std::string const& f) {
        auto&             t    = T();
        std::string const leaf = f.substr(f.rfind('/') + 1);
        bool const        json = f.ends_with(".json") || f.ends_with(".mcmeta") || f.ends_with(".txt") || f.ends_with(".lang") || f.ends_with(".properties");
        bool const        png  = f.ends_with(".png") || f.ends_with(".tga");
        fonts::note(leaf);
        ImGui::PushID(f.c_str());
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(json ? ore::color::Yellow : png ? ore::color::GreenEdge : ore::color::TextDim));
        bool const clicked = ImGui::Selectable(leaf.c_str(), f == codePath, ImGuiSelectableFlags_AllowDoubleClick);
        ImGui::PopStyleColor();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ore::tooltip(f.c_str());
        if (clicked) {
            std::string const tex = "assets/minecraft/textures/";
            if (json) {
                openCode(f);
                if (f.starts_with("assets/minecraft/blockstates/")) chooseBlock(f.substr(29, f.size() - 29 - 5));
                else if (f.starts_with("assets/minecraft/models/")) modelPreview = f.substr(24, f.size() - 24 - 5), javaBlock.clear(), viewDirty = true;
            } else if (png && f.starts_with(tex)) {
                std::string const name = f.substr(tex.size(), f.size() - tex.size() - 4);
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) openPainter(name);
                else focusTexture = name, picked = -1, go(Details);
            }
        }
        if (ImGui::BeginPopupContextItem("##fctx")) {
            if (ImGui::MenuItem(t.revealFile, nullptr, false, editable())) revealInExplorer(pack->folder / pathOf(f));
            ImGui::EndPopup();
        }
        ImGui::PopID();
    }

    // Which list a file of the pack belongs in: 0 blocks, 1 models, 2 textures.
    static int fileList(std::string const& f) {
        std::string const mc = "assets/minecraft/";
        if (f.starts_with(mc + "models/") || f.starts_with(mc + "items/") || f.starts_with(mc + "optifine/cit/")) return 1;
        if (f.starts_with(mc + "textures/") || f.starts_with(mc + "optifine/ctm/")) return 2;
        return 0; // blockstates, the manifest, the icon and anything else
    }

    // Already in the list itself (pictures in Textures, models in Models): not again under Files.
    static bool listedAbove(std::string const& f) {
        std::string const mc = "assets/minecraft/";
        return (f.starts_with(mc + "textures/") && f.ends_with(".png")) || (f.starts_with(mc + "models/") && f.ends_with(".json"));
    }

    // At the end of a list: the rest of its files as they are in the pack's folders.
    void filesGroup(int list, char const* needle) {
        std::vector<std::string> files;
        for (auto const& f : packFiles)
            if (fileList(f) == list && containsNoCase(f, needle) && !listedAbove(f)) files.push_back(f);
        if (files.empty()) return;
        ImGui::Spacing();
        if (needle[0]) ImGui::SetNextItemOpen(true, ImGuiCond_Always);
        if (ImGui::TreeNodeEx(std::format("{} ({})###files{}", T().packFilesGroup, files.size(), list).c_str(), ImGuiTreeNodeFlags_SpanAvailWidth)) {
            pathTree(files, needle, [&](std::string const& f) { fileRow(f); });
            ImGui::TreePop();
        }
    }

    // ---- live preview in the game ----

    struct GameInstall {
        std::string label;
        fs::path    tessera; // .../mods/Tessera
    };
    static std::vector<GameInstall> findGames() {
        std::vector<GameInstall> out;
        std::error_code          ec;
        wchar_t                  buf[MAX_PATH]{};
        DWORD const              n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
        if (!n || n >= MAX_PATH) return out;
        fs::path const local = buf;
        auto           add   = [&](fs::path const& dir, std::string const& kind) {
            for (auto const& e : fs::directory_iterator(dir, ec)) {
                fs::path const t = e.path() / "mods" / "Tessera";
                if (e.is_directory() && fs::exists(t / "Tessera.dll", ec)) out.push_back({kind + u8(e.path().filename()), t});
            }
        };
        add(local / "LeviLauncher" / "Instances", "LeviLauncher：");
        add(local / "BeDD" / "instances", "Be.D.D.：");
        return out;
    }
    fs::path liveLinkPath() const { return settings.liveGame / "resourcepacks" / pack->folder.filename(); }

    // A directory junction (no administrator rights needed), made with the system's mklink.
    static bool makeJunction(fs::path const& link, fs::path const& target, std::string& error) {
        std::wstring cmd = L"cmd.exe /c mklink /J \"" + link.wstring() + L"\" \"" + target.wstring() + L"\"";
        STARTUPINFOW        si{sizeof si};
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            error = "mklink";
            return false;
        }
        WaitForSingleObject(pi.hProcess, 10000);
        DWORD code = 1;
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hProcess), CloseHandle(pi.hThread);
        std::error_code ec;
        if (code != 0 || !fs::exists(link / "manifest.json", ec)) {
            error = "mklink /J";
            return false;
        }
        return true;
    }
    static bool isJunction(fs::path const& p) {
        DWORD const a = GetFileAttributesW(p.c_str());
        return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT);
    }

    // Puts the pack on top of Tessera's list (data/resourcepacks.json), switched on; `on` false takes it off the list.
    static void listPack(fs::path const& tessera, std::string const& name, bool on) {
        fs::path const listFile = tessera / "data" / "resourcepacks.json";
        Json           list     = Json::object();
        if (auto t = readFile(listFile)) list = Json::parse(*t, nullptr, false, true);
        if (!list.is_object()) list = Json::object();
        Json packs = Json::array();
        if (on) packs.push_back({{"name", name}, {"on", true}});
        if (list.contains("packs") && list["packs"].is_array())
            for (auto const& p : list["packs"])
                if (p.is_object() && valueOr(p, "name", std::string{}) != name) packs.push_back(p);
        list["packs"] = packs;
        std::error_code ec;
        fs::create_directories(listFile.parent_path(), ec);
        writeFile(listFile, list.dump(2) + "\n");
    }

    void startLive(GameInstall const& g) {
        auto& t = T();
        liveError.clear();
        if (!editable()) {
            liveError = t.liveNeedFolder;
            return;
        }
        stopLive();
        settings.liveGame = g.tessera;
        fs::path const  link = liveLinkPath();
        std::error_code ec;
        fs::create_directories(link.parent_path(), ec);
        if (fs::exists(link, ec) && !isJunction(link)) {
            liveError         = t.liveTaken;
            settings.liveGame.clear();
            return;
        }
        if (!fs::exists(link, ec)) {
            std::string err;
            if (!makeJunction(link, pack->folder, err)) {
                liveError = tr(t.liveFailed, err);
                settings.liveGame.clear();
                return;
            }
        }
        listPack(g.tessera, u8(pack->folder.filename()), true);
        saveSettings(settings);
        liveSig = packSignature(), liveFor = pack->folder, liveApplied = packSnapshot();
        signalGame(); // the game takes the pack in at once
        setMessage(tr(t.liveOn, g.label), false);
    }
    void stopLive() {
        if (settings.liveGame.empty()) return;
        if (pack) {
            fs::path const link = liveLinkPath();
            if (isJunction(link)) RemoveDirectoryW(link.c_str()); // the link only; the pack stays
            listPack(settings.liveGame, u8(pack->folder.filename()), false);
            signalGame();
        }
        settings.liveGame.clear();
        saveSettings(settings);
    }
    bool liveActive() const { return pack && !settings.liveGame.empty() && isJunction(liveLinkPath()); }

    // The pack's files: path -> (size, time).
    std::map<std::string, std::pair<uint64_t, int64_t>> packSnapshot() const {
        std::map<std::string, std::pair<uint64_t, int64_t>> out;
        std::error_code                                     ec;
        for (auto it = fs::recursive_directory_iterator(pack->folder, fs::directory_options::skip_permission_denied, ec);
             !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
            if (it->is_regular_file(ec))
                out[u8(it->path().lexically_relative(pack->folder))] = {uint64_t(it->file_size(ec)), int64_t(it->last_write_time(ec).time_since_epoch().count())};
        return out;
    }
    // Only pictures that were there before changed: the game can update just those.
    bool onlyPicturesChanged(std::map<std::string, std::pair<uint64_t, int64_t>> const& now) const {
        if (liveApplied.empty()) return false;
        auto picture = [](std::string f) {
            std::replace(f.begin(), f.end(), '\\', '/');
            return f.starts_with("assets/minecraft/textures/") && f.ends_with(".png");
        };
        for (auto const& [f, v] : now) {
            auto it = liveApplied.find(f);
            if (it == liveApplied.end()) return false; // a new file
            if (it->second != v && !picture(f)) return false;
        }
        for (auto const& [f, v] : liveApplied)
            if (!now.contains(f)) return false; // a removed file
        return true;
    }

    // Every file's size and time, folded together: changes when anything in the pack is saved.
    uint64_t packSignature() const {
        uint64_t        h = 1469598103934665603ull;
        std::error_code ec;
        for (auto it = fs::recursive_directory_iterator(pack->folder, fs::directory_options::skip_permission_denied, ec);
             !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (!it->is_regular_file(ec)) continue;
            uint64_t const v = uint64_t(it->file_size(ec)) * 1000003ull ^ uint64_t(it->last_write_time(ec).time_since_epoch().count());
            h = (h ^ v) * 1099511628211ull;
            for (char c : u8(it->path().filename())) h = (h ^ uint8_t(c)) * 1099511628211ull;
        }
        return h;
    }
    // quick: only pictures changed (the game writes them into its atlas); else the pack is reloaded.
    void signalGame(bool quick = false) {
        std::error_code ec;
        fs::create_directories(settings.liveGame / "data", ec);
        writeFile(settings.liveGame / "data" / "studio_reload.txt", std::format("{}\n{}\n", quick ? "quick" : "full", GetTickCount64()));
    }
    // Once a second: a change in the pack, settled for half a second, makes the game reload.
    void liveTick() {
        if (!liveActive()) return;
        double const now = ImGui::GetTime();
        if (now < liveNextCheck) return;
        liveNextCheck = now + 0.5;
        if (liveFor != pack->folder) liveFor = pack->folder, liveSig = 0; // another pack opened
        uint64_t const sig = packSignature();
        if (liveSig == 0) { // just opened: this is how the pack is now, nothing to send
            liveSig     = sig;
            liveApplied = packSnapshot();
            return;
        }
        if (sig != liveSig) liveSig = sig, liveChangedAt = now;
        else if (liveChangedAt >= 0 && now - liveChangedAt >= 0.5) {
            liveChangedAt = -1;
            if (settings.liveAuto) applyLive();
            else ++livePending; // sent when the person says so (a reload pauses the game)
        }
    }

    void applyLive() {
        auto now = packSnapshot();
        signalGame(onlyPicturesChanged(now));
        liveApplied = std::move(now);
        livePending = 0;
        setMessage(T().liveSent, false);
    }

    void liveDialog() {
        auto& t = T();
        if (!beginDialog("##live", liveOpen, 560)) return;
        ore::text(t.liveTitle, ore::color::Text, fonts::title());
        hintMark(t.liveHint, true, "game");
        ImGui::Spacing();
        auto const games = findGames();
        if (games.empty()) ore::textWrapped(t.liveNoGame, ore::color::Yellow);
        for (size_t i = 0; i < games.size(); ++i) {
            auto const& g      = games[i];
            bool const  linked = liveActive() && settings.liveGame == g.tessera;
            fonts::note(g.label);
            ImGui::PushID(int(i));
            ImGui::AlignTextToFramePadding();
            ore::text(g.label.c_str(), linked ? ore::color::GreenEdge : ore::color::Text, fonts::bold());
            ImGui::SameLine(ImGui::GetContentRegionAvail().x - ore::s(150));
            if (linked) {
                if (ore::button("##stop", t.liveStop, ore::Variant::Dark, {ore::s(150), 0})) stopLive();
            } else if (ore::button("##go", t.liveStart, ore::Variant::Primary, {ore::s(150), 0}, !editable())) startLive(g);
            ImGui::PopID();
        }
        ImGui::Spacing();
        if (ImGui::Checkbox(t.liveAuto, &settings.liveAuto)) saveSettings(settings);
        if (!liveError.empty()) {
            ImGui::Spacing();
            ore::textWrapped(liveError.c_str(), ore::color::Red);
        }
        ImGui::Spacing();
        if (ore::button("##liveClose", t.close, ore::Variant::Dark)) liveOpen = false;
        ImGui::EndPopup();
    }

    void canvasPanel() {
        if (!painter.isOpen()) {
            ore::textWrapped(T().noPainting, ore::color::TextDim);
            // A picture dropped here is opened for painting.
            ImGuiWindow* w = ImGui::GetCurrentWindow();
            if (ImGui::BeginDragDropTargetCustom(w->InnerRect, w->ID)) {
                if (ImGuiPayload const* pl = ImGui::AcceptDragDropPayload("TS_TEX")) openPainter(static_cast<char const*>(pl->Data));
                ImGui::EndDragDropTarget();
            }
            return;
        }
        painter.setArea(pickedArea());
        canvasStack();
        painter.canvas(ImGui::GetContentRegionAvail(), preview);
        if (auto d = painter.takeDrop()) { // a picture let go on the canvas: a piece of it to move into place
            java::Image const& img = store.get(d->name).image;
            if (!img.empty()) painter.pasteImage(img, d->x, d->y), setMessage(tr(T().texPasted, d->name), false);
        }
        if (auto mv = painter.takeAreaMove()) moveFaceUv(picked, (*mv)[0], (*mv)[1]);
    }

    // The picked face uses another part of its picture: its UV moved by whole pixels.
    void moveFaceUv(int quad, int dx, int dy) {
        if (quad < 0 || size_t(quad) >= drawn.quads.size() || !painter.image() || !editable()) return;
        int const dir = drawn.quads[size_t(quad)].dir;
        if (dir < 0 || drawn.elements[size_t(quad)] < 0 || drawn.placements[size_t(quad)] < 0) return setMessage(T().uvMoveNo, true);
        Placement const   pl    = drawn.placed[size_t(drawn.placements[size_t(quad)])];
        int const         ei    = drawn.elements[size_t(quad)];
        std::string const model = normalName(pl.model);
        if (editName != model) {
            if (!savePartsNow()) return;
            editName = model;
            partUndo.clear(), partRedo.clear(), mergeSteps.clear();
            modelOverrides.clear();
            loadEditJson();
        }
        if (!editOwn) makeEditable();
        if (!editOwn || !editJson.contains("elements") || ei >= int(editJson["elements"].size())) return setMessage(T().uvMoveNo, true);
        Json& el = editJson["elements"][size_t(ei)];
        if (!el.contains("faces")) return;
        static char const* names[6] = {"down", "up", "north", "south", "west", "east"};
        static std::array<float, 3> const vecs[6] = {{{0, -1, 0}}, {{0, 1, 0}}, {{0, 0, -1}}, {{0, 0, 1}}, {{-1, 0, 0}}, {{1, 0, 0}}};
        auto const want = unturnVec(vecs[dir], pl);
        int        fi   = -1;
        for (int i = 0; i < 6; ++i)
            if (std::abs(vecs[i][0] - want[0]) + std::abs(vecs[i][1] - want[1]) + std::abs(vecs[i][2] - want[2]) < 0.1f && el["faces"].contains(names[i])) fi = i;
        if (fi < 0) return setMessage(T().uvMoveNo, true);
        Json& face = el["faces"][names[fi]];
        float uv[4];
        if (face.contains("uv") && face["uv"].is_array() && face["uv"].size() == 4)
            for (int i = 0; i < 4; ++i) uv[i] = face["uv"][size_t(i)].get<float>();
        else { // the automatic UV: the box seen from that side
            auto const f = vec3(el["from"]), t = vec3(el["to"]);
            float const autos[6][4] = {{f[0], 16 - t[2], t[0], 16 - f[2]}, {f[0], f[2], t[0], t[2]}, {16 - t[0], 16 - t[1], 16 - f[0], 16 - f[1]},
                                       {f[0], 16 - t[1], t[0], 16 - f[1]}, {f[2], 16 - t[1], t[2], 16 - f[1]}, {16 - t[2], 16 - t[1], 16 - f[2], 16 - f[1]}};
            for (int i = 0; i < 4; ++i) uv[i] = autos[fi][i];
        }
        java::Image const& img = *painter.image();
        float const        su  = 16.f / float(img.width), sv = 16.f / float(img.height > img.width ? img.width : img.height);
        auto round = [](float v) { return std::round(v * 1000.f) / 1000.f; };
        pushPartUndo();
        painter.pushOther(partUndo.size()); // Ctrl+Z on the canvas puts it back
        face["uv"] = {round(uv[0] + float(dx) * su), round(uv[1] + float(dy) * sv), round(uv[2] + float(dx) * su), round(uv[3] + float(dy) * sv)};
        partsChanged();
        keepPick(quad);
        setMessage(T().uvMoved, false);
    }

    // The part of the painted picture the picked face shows, in its pixels.
    std::optional<std::array<float, 4>> pickedArea() const {
        if (picked < 0 || size_t(picked) >= drawn.quads.size() || drawn.textures[size_t(picked)] != painter.name() || !painter.image()) return std::nullopt;
        Quad const&        q   = drawn.quads[size_t(picked)];
        java::Image const& img = *painter.image();
        if (img.width <= 0 || img.height <= 0) return std::nullopt;
        float const vs = img.height > img.width ? float(img.width) / float(img.height) : 1.f; // strips: the first frame
        float       u0 = 1e9f, v0 = 1e9f, u1 = -1e9f, v1 = -1e9f;
        for (int k = 0; k < 4; ++k) {
            float const u = q.uv[size_t(k * 2)], v = q.uv[size_t(k * 2 + 1)] * vs;
            u0 = std::min(u0, u), u1 = std::max(u1, u), v0 = std::min(v0, v), v1 = std::max(v1, v);
        }
        auto px = [](float f, int n) { return std::round(std::clamp(f, 0.f, 1.f) * float(n)); };
        return std::array<float, 4>{px(u0, img.width), px(v0, img.height), px(u1, img.width), px(v1, img.height)};
    }

    // ---- model parts ----

    static std::array<float, 3> vec3(Json const& j, std::array<float, 3> def = {0, 0, 0}) {
        if (!j.is_array() || j.size() != 3 || !j[0].is_number() || !j[1].is_number() || !j[2].is_number()) return def;
        return {j[0].get<float>(), j[1].get<float>(), j[2].get<float>()};
    }
    static Json arr3(std::array<float, 3> const& v) { return Json::array({v[0], v[1], v[2]}); }
    static Json arr3(float const* v) { return Json::array({v[0], v[1], v[2]}); }

    Json* parts() {
        if (!editJson.is_object() || !editJson.contains("elements") || !editJson["elements"].is_array()) return nullptr;
        return &editJson["elements"];
    }

    void loadEditJson() {
        int from = 0;
        editJson = Json();
        editText = editable() ? readFile(modelPath(editName)) : std::nullopt;
        if (auto t = src.readModel(editName, &from)) editJson = parseModel(*t);
        editOwn = from == 1 && editable() && editJson.contains("elements");
        // The parts drawn come from the first model of the chain that has them.
        inheritedParts = Json::array();
        std::string           cur = editName;
        std::set<std::string> seen;
        while (!cur.empty() && seen.insert(cur).second) {
            auto t = src.readModel(cur);
            if (!t) break;
            auto j = parseModel(*t);
            if (!j.is_object()) break;
            if (j.contains("elements") && j["elements"].is_array()) {
                inheritedParts = j["elements"];
                break;
            }
            cur = normalName(j.value("parent", std::string{}));
        }
    }

    // Writes the edited model, unless another program changed its file since Studio read it: then that version is
    // shown, and undo brings Studio's own back.
    bool writeEdited(Json const& j) {
        fs::path const file = modelPath(editName);
        if (readFile(file) != editText) {
            Json const mine = editOwn ? editJson : Json();
            modelOverrides.erase(editName);
            partUndo.clear(), partRedo.clear(), mergeSteps.clear();
            partSaveAt = 0;
            loadEditJson();
            if (editOwn && mine.is_object()) partUndo.push_back(mine);
            afterEditedReload();
            setMessage(tr(T().changedOutsideModel, editName), false, true);
            return false;
        }
        std::string text = j.dump(2);
        if (!writeFile(file, text)) {
            setMessage(failText(T().saveFailed), true);
            return false;
        }
        editText = std::move(text);
        watcher.rebase();
        return true;
    }
    void afterEditedReload() {
        if (auto* ps = parts(); !ps || selPart >= int(ps->size())) selPart = -1;
        if (!hiddenLayers.empty() && editOwn) modelOverrides[editName] = shownJson().dump();
        icons.clear(), viewDirty = true, relayer = true;
        scheduleRebake();
    }
    // The pack was read again: the edited model follows its file. (Undo stays when nothing in it changed.)
    void reloadEdited() {
        if (editName.empty() || !editable()) return;
        if (readFile(modelPath(editName)) == editText) {
            if (!editOwn) loadEditJson(); // (its parent's parts may have changed)
            return;
        }
        partUndo.clear(), partRedo.clear(), mergeSteps.clear();
        modelOverrides.erase(editName);
        loadEditJson();
        afterEditedReload();
    }

    void startEditing(std::string const& name) {
        ctmPaintFor.clear();
        if (!savePartsNow()) return;
        editName = normalName(name);
        selPart  = -1;
        partUndo.clear(), partRedo.clear(), mergeSteps.clear();
        modelOverrides.clear();
        loadEditJson();
        modelPreview = editName;
        flatView     = false; // a model being shaped is seen in 3D
        partPlace    = Placement{editName};
        focusTexture.clear();
        tool      = 0;
        viewDirty = true;
        go(Elements);
    }

    // The pack's own copy, with the parts and textures it inherits written out.
    void makeEditable() {
        if (!editable()) return;
        Json own = editJson.is_object() ? editJson : Json::object();
        if (!own.contains("elements")) {
            std::string           cur = editName;
            std::set<std::string> seen;
            while (!cur.empty() && seen.insert(cur).second) {
                auto t = src.readModel(cur);
                if (!t) break;
                auto j = parseModel(*t);
                if (!j.is_object()) break;
                if (j.contains("elements")) {
                    own["elements"] = j["elements"];
                    break;
                }
                cur = normalName(j.value("parent", std::string{}));
            }
        }
        Model const m   = loadModel(src, editName);
        Json        tex = own.contains("textures") && own["textures"].is_object() ? own["textures"] : Json::object();
        for (auto const& [k, v] : m.textures)
            if (!tex.contains(k)) tex[k] = v;
        own["textures"] = tex;
        if (!own.contains("elements")) own["elements"] = Json::array();
        if (!writeEdited(own)) return;
        if (std::find(packModels.begin(), packModels.end(), editName) == packModels.end()) {
            packModels.push_back(editName);
            std::sort(packModels.begin(), packModels.end());
        }
        loadEditJson();
        viewDirty = true;
        scheduleRebake();
    }

    static bool isLayer(Json const& el) {
        return el.is_object() && el.contains("name") && el["name"].is_string() && el["name"].get<std::string>().starts_with("layer:");
    }
    static bool sameBox(Json const& a, Json const& b) {
        auto fa = vec3(a.value("from", Json())), ta = vec3(a.value("to", Json())), fb = vec3(b.value("from", Json())), tb = vec3(b.value("to", Json()));
        for (int i = 0; i < 3; ++i)
            if (std::abs(fa[size_t(i)] - fb[size_t(i)]) > 0.2f || std::abs(ta[size_t(i)] - tb[size_t(i)]) > 0.2f) return false;
        return a.value("rotation", Json()) == b.value("rotation", Json());
    }
    // A layer part's picture (layers name theirs in the model's own textures).
    std::string layerTexture(Json const& el) const {
        if (!el.contains("faces") || !el["faces"].is_object() || el["faces"].empty()) return {};
        std::string v = el["faces"].begin()->value("texture", std::string{});
        for (int guard = 0; guard < 8 && v.starts_with("#"); ++guard) {
            auto const t = editJson.find("textures");
            if (t == editJson.end() || !t->is_object() || !t->contains(v.substr(1)) || !(*t)[v.substr(1)].is_string()) return {};
            v = (*t)[v.substr(1)].get<std::string>();
        }
        return normalName(v);
    }
    // The model as shown: hidden layers have no faces (so parts keep their places).
    Json shownJson() const {
        if (hiddenLayers.empty() || !editJson.contains("elements")) return editJson;
        Json j = editJson;
        for (auto& el : j["elements"])
            if (isLayer(el) && hiddenLayers.contains(layerTexture(el))) el["faces"] = Json::object();
        return j;
    }

    void partsChanged() {
        modelOverrides[editName] = shownJson().dump();
        viewDirty                = true;
        partSaveAt               = ImGui::GetTime() + 0.6;
    }
    void pushPartUndo() {
        if (partUndo.size() >= 100) {
            partUndo.erase(partUndo.begin());
            for (auto& s : mergeSteps) --s.step;
        }
        partUndo.push_back(editJson);
        partRedo.clear();
        std::erase_if(mergeSteps, [&](MergeStep const& s) { return s.step == 0 || s.step >= partUndo.size(); });
    }
    // A merge also changed the picture below: undone and redone with its step (numbered by its place in partUndo).
    struct MergeStep {
        size_t      step = 0;
        std::string tex;
        java::Image before, after;
    };
    std::vector<MergeStep> mergeSteps;
    void mergePictures(size_t step, bool again) {
        for (auto const& s : mergeSteps) {
            if (s.step != step) continue;
            java::Image* img = store.edit(s.tex);
            auto const & from = again ? s.before : s.after, &to = again ? s.after : s.before;
            if (!img || img->pixels.size() != from.pixels.size() || to.pixels.size() != from.pixels.size()) continue;
            for (size_t i = 0; i < from.pixels.size(); ++i) // only the merged pixels, and not those painted over since
                if (from.pixels[i] != to.pixels[i] && img->pixels[i] == from.pixels[i]) img->pixels[i] = to.pixels[i];
            if (writeFile(texturePath(pack->folder, s.tex), java::encodePng(*img))) watcher.rebase();
            preview.refresh(img);
            icons.clear();
        }
    }
    // A step the canvas's undo comes to (see Painter::pushOther): is it still the parts' last one?
    bool otherStep(bool again, size_t step) {
        if (again ? partRedo.empty() || partUndo.size() + 1 != step : partUndo.empty() || partUndo.size() != step) return false;
        again ? redoParts() : undoParts();
        return true;
    }
    // Parts changed back or forth under the picked face: its layers are read again, and a canvas that showed one
    // of them stays with them.
    void layersAfterUndo() {
        if (!layerCtx || editName != layerCtx->model) return;
        layerFollow = painter.isOpen() && std::any_of(layerStack.begin(), layerStack.end(), [&](Layer const& l) { return l.tex == painter.name(); });
        keepPick(picked);
        relayer = true;
    }
    bool layerFollow = false;
    void undoParts() {
        if (partUndo.empty()) return;
        mergePictures(partUndo.size(), false);
        layersAfterUndo();
        partRedo.push_back(editJson);
        editJson = std::move(partUndo.back());
        partUndo.pop_back();
        if (auto* ps = parts(); !ps || selPart >= int(ps->size())) selPart = -1;
        restoreBlankLayers();
        partsChanged();
    }
    void redoParts() {
        if (partRedo.empty()) return;
        mergePictures(partUndo.size() + 1, true);
        layersAfterUndo();
        partUndo.push_back(editJson);
        editJson = std::move(partRedo.back());
        partRedo.pop_back();
        restoreBlankLayers();
        partsChanged();
    }
    // Blank layer pictures removed with their layer come back when undo brings the layer back.
    std::map<std::string, std::array<int, 2>> removedBlank;
    void restoreBlankLayers() {
        if (removedBlank.empty() || !pack || !editJson.contains("elements")) return;
        bool wrote = false;
        for (auto const& el : editJson["elements"]) {
            if (!isLayer(el)) continue;
            auto const it = removedBlank.find(layerTexture(el));
            if (it == removedBlank.end()) continue;
            java::Image blank;
            blank.width = it->second[0], blank.height = it->second[1];
            blank.pixels.assign(size_t(blank.width) * size_t(blank.height), 0);
            if (writeFile(texturePath(pack->folder, it->first), java::encodePng(blank))) {
                store.put(it->first, std::move(blank), TextureStore::Pack);
                if (std::find(ownTextures.begin(), ownTextures.end(), it->first) == ownTextures.end()) ownTextures.push_back(it->first);
                wrote = true;
            }
            removedBlank.erase(it);
        }
        if (wrote) std::sort(ownTextures.begin(), ownTextures.end()), watcher.rebase();
    }
    // False: they are not in the file (the message says why) and are still here to be saved.
    bool savePartsNow() {
        if (partSaveAt <= 0 || editName.empty() || !editOwn) return true;
        double const again = ImGui::GetTime() + 3; // (tried again a moment later, not every frame)
        partSaveAt         = 0;
        partSaveFailed     = false;
        if (writeEdited(editJson)) {
            if (hiddenLayers.empty()) modelOverrides.erase(editName);
            else modelOverrides[editName] = shownJson().dump();
            icons.clear();
            setMessage(tr(T().elSaved, editName), false);
            scheduleRebake();
            return true;
        }
        if (messageError) partSaveAt = again, partSaveFailed = true; // (else the file was changed by another program: said and handled there)
        return false;
    }
    bool partSaveFailed = false;

    // Every opaque pixel of the picture becomes a block of the given thickness, rows merged into runs.
    static Json extrudedElements(java::Image const& img, std::string const& var, float depth) {
        Json els = Json::array();
        if (img.empty()) return els;
        int const   w = img.width, h = img.height > img.width && img.height % img.width == 0 ? img.width : img.height; // first frame of a strip
        float const su = 16.f / float(w), sv = 16.f / float(h), z0 = 8 - depth / 2, z1 = 8 + depth / 2;
        auto        solid = [&](int x, int y) { return x >= 0 && y >= 0 && x < w && y < h && (img.at(x, y) >> 24) >= 26; };
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w;) {
                if (!solid(x, y)) {
                    ++x;
                    continue;
                }
                int x1 = x;
                while (x1 + 1 < w && solid(x1 + 1, y)) ++x1;
                std::string const tv = "#" + var;
                auto uv = [&](int a, int b2) { return Json{float(a) * su, float(y) * sv, float(b2) * su, float(y + 1) * sv}; };
                Json faces = {{"south", {{"texture", tv}, {"uv", uv(x, x1 + 1)}}},
                              {"north", {{"texture", tv}, {"uv", Json{float(x1 + 1) * su, float(y) * sv, float(x) * su, float(y + 1) * sv}}}},
                              {"west", {{"texture", tv}, {"uv", uv(x, x + 1)}}},
                              {"east", {{"texture", tv}, {"uv", uv(x1, x1 + 1)}}}};
                // Top and bottom only where they show (no pixel above / below along the run).
                bool openUp = false, openDown = false;
                for (int k = x; k <= x1; ++k) openUp |= !solid(k, y - 1), openDown |= !solid(k, y + 1);
                if (openUp) faces["up"] = {{"texture", tv}, {"uv", uv(x, x1 + 1)}};
                if (openDown) faces["down"] = {{"texture", tv}, {"uv", uv(x, x1 + 1)}};
                els.push_back({{"from", {float(x) * su, 16 - float(y + 1) * sv, z0}}, {"to", {float(x1 + 1) * su, 16 - float(y) * sv, z1}}, {"faces", faces}});
                x = x1 + 1;
            }
        return els;
    }
    void extrude(std::string const& texName, std::string const& var) {
        if (!editOwn) makeEditable();
        if (!editOwn) return;
        java::Image const& img = store.get(texName).image;
        if (img.empty()) return;
        pushPartUndo();
        Json els                   = extrudedElements(img, var, extrudeDepth);
        editJson["elements"]       = els;
        editJson["tessera_studio"] = {{"kind", "extruded"}, {"depth", extrudeDepth}, {"texture", var}};
        selPart                    = -1;
        partsChanged();
        setMessage(tr(T().extruded, els.size()), false);
    }

    // A picture of the game's own ("bedrock:...") for a model: Java models cannot name it, so the pack gets
    // a copy under block/. A different picture already there is kept, and the copy takes another name.
    std::string javaCopy(std::string const& name) {
        java::Image const& img = store.get(name).image;
        if (img.empty()) return {};
        std::string const base = "block/" + resourceName(name.substr(name.rfind('/') + 1));
        std::string       out  = base;
        for (int n = 2;; out = std::format("{}_{}", base, n++)) {
            auto const data = readFile(texturePath(pack->folder, out));
            if (!data) break;
            if (auto const old = java::decodePng(*data); old && old->width == img.width && old->pixels == img.pixels) return out;
        }
        return writeFile(texturePath(pack->folder, out), java::encodePng(img)) ? out : std::string{};
    }

    // Gives one face of the model its own copy of the picture (the others keep the shared one).
    // With use: that face shows the given picture instead (a picture dropped on it).
    void splitFace(int quad, std::string const& use = {}) {
        if (quad < 0 || size_t(quad) >= drawn.quads.size()) return;
        int const dir = drawn.quads[size_t(quad)].dir;
        if (stateBroken()) return;
        if (!bs) { // not in the pack yet: add it, then split once it is shown again
            std::string note;
            if (startBlock(pack->folder, src, store, javaBlock, note)) splitDir = dir, splitTex = use, selectAfterOpen = javaBlock, stateAfterOpen = jstate, reload();
            return;
        }
        if (drawn.elements[size_t(quad)] < 0 || drawn.placements[size_t(quad)] < 0) return;
        Placement const   pl  = drawn.placed[size_t(drawn.placements[size_t(quad)])];
        std::string const old = drawn.textures[size_t(quad)];
        int const         ei  = drawn.elements[size_t(quad)];
        if (!savePartsNow()) return;
        editName = normalName(pl.model);
        partUndo.clear(), partRedo.clear(), mergeSteps.clear();
        modelOverrides.clear();
        loadEditJson();
        if (!editOwn) makeEditable();
        if (!editOwn || !editJson.contains("elements") || ei >= int(editJson["elements"].size())) return;
        Json& el = editJson["elements"][size_t(ei)];
        if (!el.contains("faces")) return;
        // Which of the part's faces looks that way, once the blockstate has turned it.
        static char const* names[6] = {"down", "up", "north", "south", "west", "east"};
        static std::array<float, 3> const vecs[6] = {{{0, -1, 0}}, {{0, 1, 0}}, {{0, 0, -1}}, {{0, 0, 1}}, {{-1, 0, 0}}, {{1, 0, 0}}};
        auto const want = unturnVec(vecs[dir], pl);
        std::string key;
        for (int i = 0; i < 6; ++i)
            if (std::abs(vecs[i][0] - want[0]) + std::abs(vecs[i][1] - want[1]) + std::abs(vecs[i][2] - want[2]) < 0.1f && el["faces"].contains(names[i])) key = names[i];
        if (key.empty()) return;
        // A new picture next to the model: block/<model>_<face> (or the one dropped on it).
        std::string leaf = editName.substr(editName.find('/') + 1);
        std::string name = use.empty() ? "block/" + leaf + "_" + key : use;
        if (name.starts_with("bedrock:") && (name = javaCopy(name)).empty()) return setMessage(T().exportFailed, true);
        if (use.empty()) {
            for (int n = 2; !store.get(name).image.empty() || fs::exists(texturePath(pack->folder, name)); ++n) name = std::format("block/{}_{}{}", leaf, key, n);
            java::Image const& img = store.get(old).image;
            if (img.empty() || !writeFile(texturePath(pack->folder, name), java::encodePng(img))) return;
        }
        pushPartUndo();
        std::string var = "face_" + key;
        if (!editJson.contains("textures") || !editJson["textures"].is_object()) editJson["textures"] = Json::object();
        editJson["textures"][var]     = name.find(':') == std::string::npos ? "minecraft:" + name : name;
        el["faces"][key]["texture"]   = "#" + var;
        if (!writeEdited(editJson)) return;
        partSaveAt = 0;
        setMessage(tr(use.empty() ? T().splitDone : T().texDropped, name), false);
        paintAfterOpen  = name;
        selectAfterOpen = javaBlock;
        stateAfterOpen  = jstate;
        reload();
    }

    void addPart(Json part) {
        auto* ps = parts();
        if (!ps) return;
        pushPartUndo();
        if (part.is_null()) {
            std::string var = "all";
            if (auto t = editJson.find("textures"); t != editJson.end() && t->is_object() && !t->empty()) var = t->begin().key();
            Json faces = Json::object();
            for (char const* f : {"down", "up", "north", "south", "west", "east"}) faces[f] = {{"texture", "#" + var}};
            part = {{"from", {4, 0, 4}}, {"to", {12, 8, 12}}, {"faces", faces}};
        } else if (selPart >= 0) { // a copy sits one pixel up, so it can be seen
            auto f = vec3(part["from"]), t = vec3(part["to"]);
            f[1] += 1, t[1] += 1;
            part["from"] = arr3(f), part["to"] = arr3(t);
        }
        ps->push_back(part);
        selPart = int(ps->size()) - 1;
        partsChanged();
    }

    void deletePart() {
        auto* ps = parts();
        if (!ps || selPart < 0 || selPart >= int(ps->size())) return;
        pushPartUndo();
        ps->erase(ps->begin() + selPart);
        selPart = std::min(selPart, int(ps->size()) - 1);
        partsChanged();
    }

    // Blockstate turns in 90 degree steps (x first: north -> down, then y: north -> east), on
    // vectors or on points of the 0..16 box.
    static std::array<float, 3> turnVec(std::array<float, 3> v, Placement const& by) {
        for (int i = 0; i < by.x / 90; ++i) v = {v[0], v[2], -v[1]};
        for (int i = 0; i < by.y / 90; ++i) v = {-v[2], v[1], v[0]};
        for (int i = 0; i < by.z / 90; ++i) v = {v[1], -v[0], v[2]};
        return v;
    }
    static std::array<float, 3> unturnVec(std::array<float, 3> v, Placement const& by) {
        for (int i = 0; i < by.z / 90; ++i) v = {-v[1], v[0], v[2]};
        for (int i = 0; i < by.y / 90; ++i) v = {v[2], v[1], -v[0]};
        for (int i = 0; i < by.x / 90; ++i) v = {v[0], -v[2], v[1]};
        return v;
    }
    std::array<float, 3> turnPoint(std::array<float, 3> p) const {
        auto v = turnVec({p[0] - 8, p[1] - 8, p[2] - 8}, partPlace);
        return {v[0] + 8, v[1] + 8, v[2] + 8};
    }

    // Is the edited model in the view now (alone, or placed by the shown block)?
    bool showsEdited() const {
        if (!modelPreview.empty()) return modelPreview == editName;
        return std::any_of(drawn.placed.begin(), drawn.placed.end(), [&](Placement const& p) { return normalName(p.model) == editName; });
    }

    // The part a face belongs to (from the drawn view): it becomes the edited one.
    void selectPart(int quad) {
        if (quad < 0 || size_t(quad) >= drawn.elements.size() || drawn.elements[size_t(quad)] < 0 || drawn.placements[size_t(quad)] < 0) {
            selPart = -1;
            return;
        }
        Placement const pl   = drawn.placed[size_t(drawn.placements[size_t(quad)])];
        std::string const nm = normalName(pl.model);
        if (nm != editName) {
            if (!savePartsNow()) return;
            editName = nm;
            partUndo.clear(), partRedo.clear(), mergeSteps.clear();
            loadEditJson();
        }
        partPlace = pl;
        selPart   = drawn.elements[size_t(quad)];
    }

    // A direction of the handles: on screen as `world`, changing the model along axis `m` (sign `ms`).
    struct Dir {
        std::array<float, 3> world;
        int                  m;
        float                ms;
        int                  label; // 0 X 1 Y 2 Z, as shown
    };
    Dir handleDir(int axis, int sign) const {
        Dir       d;
        d.label = axis;
        if (settings.gizmoLocal) { // the model's own axis, turned like the model
            std::array<float, 3> md{0, 0, 0};
            md[size_t(axis)] = float(sign);
            d.world          = turnVec(md, partPlace);
            d.m = axis, d.ms = float(sign);
        } else { // the world's axis, found in the model
            d.world               = {0, 0, 0};
            d.world[size_t(axis)] = float(sign);
            auto const md         = unturnVec(d.world, partPlace);
            d.m                   = 0;
            for (int i = 1; i < 3; ++i)
                if (std::abs(md[size_t(i)]) > std::abs(md[size_t(d.m)])) d.m = i;
            d.ms = md[size_t(d.m)] > 0 ? 1.f : -1.f;
        }
        return d;
    }

    float snapped(float pixels) const {
        ImGuiIO& io   = ImGui::GetIO();
        float    step = settings.moveStep;
        if (io.KeyCtrl || step <= 0) return std::round(pixels * 100) / 100; // free (to 1/100 px)
        if (io.KeyShift) step /= 4;
        return std::round(pixels / step) * step;
    }

    // Moves the picked part along a world (or local) axis by one step.
    void nudgePart(int axis, int sign) {
        if (!editOwn) makeEditable();
        auto* ps = parts();
        if (!ps || selPart < 0 || selPart >= int(ps->size())) return;
        pushPartUndo();
        Dir const   d    = handleDir(axis, sign);
        float const step = settings.moveStep > 0 ? settings.moveStep : 1.f;
        Json&       e    = (*ps)[size_t(selPart)];
        auto        f = vec3(e["from"]), t = vec3(e["to"]);
        f[size_t(d.m)] += step * d.ms, t[size_t(d.m)] += step * d.ms;
        e["from"] = arr3(f), e["to"] = arr3(t);
        if (e.contains("rotation") && e["rotation"].contains("origin")) {
            auto o = vec3(e["rotation"]["origin"], {8, 8, 8});
            o[size_t(d.m)] += step * d.ms;
            e["rotation"]["origin"] = arr3(o);
        }
        partsChanged();
    }

    // The handles of the picked part: arrows (move), face handles (resize) or rings (rotate).
    // The sun (or moon) and the light blocks drawn on the lit view; dragging them moves them.
    void lightOverlay(ImVec2 at, ImVec2 size) {
        auto*        dl = ImGui::GetWindowDrawList();
        ImGuiIO&     io = ImGui::GetIO();
        float const  R  = 1.15f, pi = 3.14159265f;
        auto         proj = [&](std::array<float, 3> const& p, ImVec2& o) {
            if (!preview.projectView(p, o)) return false;
            o.x += at.x, o.y += at.y;
            return true;
        };
        ImGui::PushClipRect(at, {at.x + size.x, at.y + size.y}, true);
        struct PopClip {
            ~PopClip() { ImGui::PopClipRect(); }
        } popClip;
        // The path across the sky.
        for (int i = 0; i <= 40; ++i) {
            float const e = float(i) / 40.f * pi;
            ImVec2      o;
            if (proj({R * std::cos(e) * std::sin(sunYaw), R * std::sin(e), -R * std::cos(e) * std::cos(sunYaw)}, o)) dl->AddCircleFilled(o, ore::s(1.5f), IM_COL32(255, 230, 150, 110));
        }
        auto const sd = sunDir();
        ImVec2     sp;
        bool const sunOk = proj({sd[0] * R, sd[1] * R, sd[2] * R}, sp);
        float const sr   = ore::s(isDay() ? 26 : 22);
        if (sunOk) { // kept inside the view when zoomed in
            float const m = sr + ore::s(5);
            sp.x = std::clamp(sp.x, at.x + m, at.x + size.x - m), sp.y = std::clamp(sp.y, at.y + m, at.y + size.y - m);
            bool const         day = isDay();
            java::Image const& img = skyPicture(day);
            if (!img.empty()) {
                Preview3D::pixelArt(dl, true);
                dl->AddImage(preview.texture(&img), {sp.x - sr, sp.y - sr}, {sp.x + sr, sp.y + sr});
                Preview3D::pixelArt(dl, false);
            } else if (day) { // a square sun, as in the game
                float const q = sr * 0.6f;
                dl->AddRectFilled({sp.x - q * 1.25f, sp.y - q * 1.25f}, {sp.x + q * 1.25f, sp.y + q * 1.25f}, IM_COL32(255, 200, 60, 120));
                dl->AddRectFilled({sp.x - q, sp.y - q}, {sp.x + q, sp.y + q}, IM_COL32(255, 240, 150, 255));
            } else {
                float const q = sr * 0.55f;
                dl->AddRectFilled({sp.x - q, sp.y - q}, {sp.x + q, sp.y + q}, IM_COL32(215, 222, 240, 255));
                dl->AddRectFilled({sp.x - q * 0.2f, sp.y - q * 0.6f}, {sp.x + q * 0.3f, sp.y - q * 0.1f}, IM_COL32(170, 178, 200, 255));
            }
            if (lightDrag == 0) dl->AddRect({sp.x - sr - ore::s(3), sp.y - sr - ore::s(3)}, {sp.x + sr + ore::s(3), sp.y + sr + ore::s(3)}, IM_COL32(255, 220, 80, 255), 0, 0, ore::s(1.5f));
        }
        // The light blocks, each with a line down to the floor.
        std::vector<ImVec2> lp(lamps.size());
        std::vector<char>   lok(lamps.size());
        float const         lr = ore::s(13);
        for (size_t i = 0; i < lamps.size(); ++i) {
            auto const& L = lamps[i];
            ImVec2      g;
            lok[i] = proj(L.pos, lp[i]);
            if (!lok[i]) continue;
            if (proj({L.pos[0], -0.5f, L.pos[2]}, g)) {
                dl->AddLine(lp[i], g, IM_COL32(255, 255, 255, 90), ore::s(1));
                dl->AddCircleFilled(g, ore::s(2.5f), IM_COL32(255, 255, 255, 110));
            }
            auto const& k = kLampKinds[size_t(std::clamp(L.kind, 0, kLampCount - 1))];
            dl->AddCircleFilled(lp[i], lr + ore::s(3), IM_COL32(10, 12, 20, 200));
            java::Image const& img = lampPicture(L);
            if (!img.empty()) {
                float const h = img.height > img.width ? float(img.width) / float(img.height) : 1.f; // the first frame
                Preview3D::pixelArt(dl, true);
                dl->AddImage(preview.texture(&img), {lp[i].x - lr * 0.8f, lp[i].y - lr * 0.8f}, {lp[i].x + lr * 0.8f, lp[i].y + lr * 0.8f}, {0, 0}, {1, h});
                Preview3D::pixelArt(dl, false);
            }
            dl->AddCircle(lp[i], lr + ore::s(3), lightDrag == int(i) + 1 ? IM_COL32(255, 220, 80, 255) : ImGui::ColorConvertFloat4ToU32({k.r, k.g, k.b, 0.9f}), 0, ore::s(1.5f));
        }
        // Grabbing one.
        auto const d2 = [&](ImVec2 a) { return (a.x - io.MousePos.x) * (a.x - io.MousePos.x) + (a.y - io.MousePos.y) * (a.y - io.MousePos.y); };
        int   hover   = -1;
        float best    = 1e30f;
        if (sunOk && d2(sp) < (sr + ore::s(6)) * (sr + ore::s(6))) hover = 0, best = d2(sp);
        for (size_t i = 0; i < lamps.size(); ++i)
            if (lok[i] && d2(lp[i]) < (lr + ore::s(5)) * (lr + ore::s(5)) && d2(lp[i]) < best) hover = int(i) + 1, best = d2(lp[i]);
        if (!ImGui::IsItemHovered()) hover = -1;
        if (lightDrag < 0 && hover >= 0 && ImGui::IsItemClicked(ImGuiMouseButton_Left)) lightDrag = hover, gizmoUsed = true;
        if (hover >= 0 || lightDrag >= 0) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (lightDrag >= 0 && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            lightDrag = -1;
            return;
        }
        if (lightDrag < 0) return;
        gizmoUsed = true;
        std::array<float, 3> o, d;
        if (!preview.ray(io.MousePos.x - at.x, io.MousePos.y - at.y, o, d)) return;
        if (lightDrag == 0) {
            // Where the ray meets the sky's sphere (or comes closest to it).
            float const b = o[0] * d[0] + o[1] * d[1] + o[2] * d[2], c = o[0] * o[0] + o[1] * o[1] + o[2] * o[2] - R * R, disc = b * b - c;
            float const t = disc >= 0 ? -b - std::sqrt(disc) : -b;
            std::array<float, 3> P{o[0] + t * d[0], o[1] + t * d[1], o[2] + t * d[2]};
            float const          l = std::sqrt(P[0] * P[0] + P[1] * P[1] + P[2] * P[2]);
            if (l < 1e-4f) return;
            float const p   = std::asin(std::clamp(P[1] / l, 0.03f, 1.f));
            float       az  = std::atan2(P[0], -P[2]);
            float       dif = std::remainder(az - sunYaw, 2 * pi);
            float       e   = p;
            if (std::abs(dif) > pi / 2) e = pi - p, az -= pi; // the setting half of the path
            sunYaw  = std::remainder(az, 2 * pi);
            dayTime = std::fmod((isDay() ? 6.f : 18.f) + e / pi * 12.f, 24.f);
        } else if (size_t(lightDrag - 1) < lamps.size()) {
            auto& pos = lamps[size_t(lightDrag - 1)].pos;
            if (io.KeyShift) pos[1] -= io.MouseDelta.y * 0.01f;
            else if (std::abs(d[1]) > 1e-4f) {
                float const t = (pos[1] - o[1]) / d[1];
                if (t > 0) pos[0] = o[0] + t * d[0], pos[2] = o[2] + t * d[2];
            }
            for (float& v : pos) v = std::clamp(v, -1.5f, 2.5f);
        }
    }

    void partsGizmo(ImVec2 at, ImVec2 size) {
        (void)size;
        Json* ps = parts() ? parts() : &inheritedParts; // inherited parts show too; a drag copies the model in first
        if (!ps || selPart < 0 || selPart >= int(ps->size())) {
            preview.setBox(false);
            gizmoAxis = gizmoHover = -1;
            return;
        }
        Json const& part = (*ps)[size_t(selPart)];
        auto const  f = vec3(part["from"]), tt = vec3(part["to"]);
        std::array<float, 3> mn{1e9f, 1e9f, 1e9f}, mx{-1e9f, -1e9f, -1e9f};
        for (int c = 0; c < 8; ++c) {
            auto const q = turnPoint({c & 1 ? tt[0] : f[0], c & 2 ? tt[1] : f[1], c & 4 ? tt[2] : f[2]});
            for (size_t i = 0; i < 3; ++i) mn[i] = std::min(mn[i], q[i]), mx[i] = std::max(mx[i], q[i]);
        }
        preview.setBox(true, {mn[0] / 16, mn[1] / 16, mn[2] / 16}, {mx[0] / 16, mx[1] / 16, mx[2] / 16});
        ImGuiIO& io    = ImGui::GetIO();
        auto*    dl    = ImGui::GetWindowDrawList();
        int const style = settings.gizmoStyle;
        float const k  = settings.gizmoSize;
        std::array<float, 3> const c{(mn[0] + mx[0]) / 32, (mn[1] + mx[1]) / 32, (mn[2] + mx[2]) / 32};
        ImU32 const colors[3] = {IM_COL32(236, 72, 72, 255), IM_COL32(110, 220, 80, 255), IM_COL32(72, 128, 255, 255)};
        auto        proj      = [&](std::array<float, 3> const& p, ImVec2& out) {
            ImVec2 q;
            if (!preview.project(p[0], p[1], p[2], q)) return false;
            out = {at.x + q.x, at.y + q.y};
            return true;
        };
        auto add = [](std::array<float, 3> a, std::array<float, 3> const& b, float s) {
            for (size_t i = 0; i < 3; ++i) a[i] += b[i] * s;
            return a;
        };
        ImVec2 centre;
        if (!proj(c, centre)) return;
        // Handles keep one size on screen (about 90 px), however near the view or small the part.
        float ppb = 0; // pixels per block, the longest axis on screen
        for (int i = 0; i < 3; ++i) {
            std::array<float, 3> e{0, 0, 0};
            e[size_t(i)] = 1;
            if (ImVec2 q; proj(add(c, e, 1), q)) ppb = std::max(ppb, std::sqrt((q.x - centre.x) * (q.x - centre.x) + (q.y - centre.y) * (q.y - centre.y)));
        }
        float const L = ppb > 1 ? ore::s(90) * k / ppb : 0.6f * k;

        // Handles: id 0..5 axes (+x -x +y -y +z -z), 6..8 planes (xy xz yz), 10..12 rings (x y z).
        struct Handle {
            int                  id;
            Dir                  d, d2;
            ImVec2               a, b;
            float                blocks;
            std::vector<ImVec2>  ring; // rings: the projected circle
            std::array<ImVec2, 4> quad{};
        };
        std::vector<Handle> handles;
        if (gizmoMode == 2) { // rotate: a ring around each axis
            float const r = 0.75f * L;
            for (int axis = 0; axis < 3; ++axis) {
                Dir const   w  = handleDir(axis, 1);
                Dir const   uD = handleDir((axis + 1) % 3, 1), vD = handleDir((axis + 2) % 3, 1);
                Handle      h{10 + axis, w, w, centre, centre, r};
                for (int i = 0; i <= 64; ++i) {
                    float const th = float(i) / 64 * 6.2831853f;
                    ImVec2      q;
                    if (proj(add(add(c, uD.world, std::cos(th) * r), vD.world, std::sin(th) * r), q)) h.ring.push_back(q);
                }
                handles.push_back(h);
            }
        } else {
            for (int axis = 0; axis < 3; ++axis)
                for (int sign : {1, -1}) {
                    if (gizmoMode == 0 && sign < 0) continue;
                    Dir const            d   = handleDir(axis, sign);
                    float const          len = (gizmoMode == 0 ? 0.8f : 0.45f) * L;
                    std::array<float, 3> s0  = c;
                    // Both kinds start on the part's face, so they stand out of the part, not inside it.
                    for (size_t i = 0; i < 3; ++i)
                        if (d.world[i] != 0) s0[i] = (d.world[i] > 0 ? mx[i] : mn[i]) / 16;
                    Handle h{axis * 2 + (sign < 0), d, d, {}, {}, len};
                    if (!proj(s0, h.a) || !proj(add(s0, d.world, len), h.b)) continue;
                    handles.push_back(h);
                }
            if (gizmoMode == 0 && style == 1) // plane handles: move along two axes at once
                for (auto [a1, a2, id] : {std::tuple{0, 1, 6}, std::tuple{0, 2, 7}, std::tuple{1, 2, 8}}) {
                    Dir const   d1 = handleDir(a1, 1), d2 = handleDir(a2, 1);
                    float const p0 = 0.14f * L, p1 = 0.36f * L;
                    Handle      h{id, d1, d2, centre, centre, 0.8f * L};
                    bool        ok = proj(add(add(c, d1.world, p0), d2.world, p0), h.quad[0]) && proj(add(add(c, d1.world, p1), d2.world, p0), h.quad[1]) &&
                              proj(add(add(c, d1.world, p1), d2.world, p1), h.quad[2]) && proj(add(add(c, d1.world, p0), d2.world, p1), h.quad[3]);
                    ImVec2 e1, e2;
                    if (ok && proj(add(c, d1.world, h.blocks), e1) && proj(add(c, d2.world, h.blocks), e2)) {
                        h.a = e1, h.b = e2; // screen ends of the two axes (for solving the drag)
                        handles.push_back(h);
                    }
                }
        }
        // Under the mouse.
        auto segDist = [](ImVec2 p, ImVec2 a, ImVec2 b) {
            ImVec2 const d{b.x - a.x, b.y - a.y};
            float const  l2 = d.x * d.x + d.y * d.y;
            float const  t  = std::clamp(l2 > 0 ? ((p.x - a.x) * d.x + (p.y - a.y) * d.y) / l2 : 0.f, 0.f, 1.f);
            float const  dx = p.x - (a.x + d.x * t), dy = p.y - (a.y + d.y * t);
            return std::sqrt(dx * dx + dy * dy);
        };
        gizmoHover = -1;
        float best = ore::s(13);
        for (auto const& h : handles) {
            float dist = 1e9f;
            if (h.id >= 10)
                for (size_t i = 1; i < h.ring.size(); ++i) dist = std::min(dist, segDist(io.MousePos, h.ring[i - 1], h.ring[i]));
            else if (h.id >= 6) dist = ImTriangleContainsPoint(h.quad[0], h.quad[1], h.quad[2], io.MousePos) ||
                                           ImTriangleContainsPoint(h.quad[0], h.quad[2], h.quad[3], io.MousePos)
                                         ? 0.f
                                         : 1e9f;
            else dist = segDist(io.MousePos, h.a, h.b);
            if (dist < best) best = dist, gizmoHover = h.id;
        }
        if (gizmoAxis < 0 && gizmoHover >= 0 && ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
            if (!editOwn) makeEditable(); // the first drag puts the pack's own copy in place
            if (editOwn && parts() && selPart < int(parts()->size())) {
                gizmoAxis   = gizmoHover;
                gizmoStart  = (*parts())[size_t(selPart)];
                gizmoMouse0 = io.MousePos;
                gizmoUsed   = true;
                pushPartUndo();
            }
        }
        // Dragging.
        auto ringAngle = [&](Handle const& h, ImVec2 p) { // the angle on the ring nearest to p
            int   bestI = 0;
            float bd    = 1e18f;
            for (size_t i = 0; i < h.ring.size(); ++i) {
                float const dx = p.x - h.ring[i].x, dy = p.y - h.ring[i].y, dd = dx * dx + dy * dy;
                if (dd < bd) bd = dd, bestI = int(i);
            }
            return float(bestI) / 64 * 360.f;
        };
        if (gizmoAxis >= 0) {
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) gizmoAxis = -1;
            else
                for (auto const& h : handles) {
                    if (h.id != gizmoAxis) continue;
                    Json& live = (*parts())[size_t(selPart)];
                    auto  nf = vec3(gizmoStart["from"]), nt = vec3(gizmoStart["to"]);
                    auto  moveModel = [&](Dir const& d, float px) {
                        nf[size_t(d.m)] += px * d.ms, nt[size_t(d.m)] += px * d.ms;
                    };
                    if (h.id >= 10) { // rotate around the ring's axis, 22.5 degree steps, within -45..45
                        float delta = ringAngle(h, io.MousePos) - ringAngle(h, gizmoMouse0);
                        while (delta > 180) delta -= 360;
                        while (delta < -180) delta += 360;
                        std::string const axisName(1, "xyz"[h.d.m]);
                        Json              rot = gizmoStart.contains("rotation") && gizmoStart["rotation"].is_object() ? gizmoStart["rotation"] : Json::object();
                        float             a0  = rot.value("axis", axisName) == axisName ? rot.value("angle", 0.f) : 0.f;
                        // In steps of 22.5 from -45 to 45; a turn already beyond that keeps its room, and one not moved stays as it is.
                        float const       most = std::max(45.f, std::abs(a0));
                        float const       ang  = std::abs(delta) < 6 ? a0 : std::clamp(std::round((a0 + delta * h.d.ms) / 22.5f) * 22.5f, -most, most);
                        if (!rot.contains("origin")) rot["origin"] = arr3({(nf[0] + nt[0]) / 2, (nf[1] + nt[1]) / 2, (nf[2] + nt[2]) / 2});
                        rot["axis"]  = axisName;
                        rot["angle"] = ang;
                        if (ang == 0 && !rot.value("rescale", false)) live.erase("rotation");
                        else live["rotation"] = rot;
                        partsChanged();
                        break;
                    }
                    if (h.id >= 6) { // a plane: the mouse move split along the two axes on screen
                        ImVec2 const u{h.a.x - centre.x, h.a.y - centre.y}, v{h.b.x - centre.x, h.b.y - centre.y};
                        ImVec2 const dm{io.MousePos.x - gizmoMouse0.x, io.MousePos.y - gizmoMouse0.y};
                        float const  det = u.x * v.y - u.y * v.x;
                        if (std::abs(det) < 1) break;
                        float const alpha = (dm.x * v.y - dm.y * v.x) / det, beta = (u.x * dm.y - u.y * dm.x) / det;
                        moveModel(h.d, snapped(alpha * h.blocks * 16));
                        moveModel(h.d2, snapped(beta * h.blocks * 16));
                    } else {
                        ImVec2 const d{h.b.x - h.a.x, h.b.y - h.a.y};
                        float const  len = std::sqrt(d.x * d.x + d.y * d.y);
                        if (len < 1) break;
                        float const along  = ((io.MousePos.x - gizmoMouse0.x) * d.x + (io.MousePos.y - gizmoMouse0.y) * d.y) / len;
                        float const pixels = snapped(along / len * h.blocks * 16);
                        if (gizmoMode == 0) moveModel(h.d, pixels);
                        else if (h.d.ms > 0) nt[size_t(h.d.m)] = std::max(nf[size_t(h.d.m)], nt[size_t(h.d.m)] + pixels);
                        else nf[size_t(h.d.m)] = std::min(nt[size_t(h.d.m)], nf[size_t(h.d.m)] - pixels);
                    }
                    if (gizmoMode == 0 && gizmoStart.contains("rotation") && gizmoStart["rotation"].contains("origin")) {
                        auto o = vec3(gizmoStart["rotation"]["origin"], {8, 8, 8});
                        auto f0 = vec3(gizmoStart["from"]);
                        for (size_t i = 0; i < 3; ++i) o[i] += nf[i] - f0[i];
                        live["rotation"]["origin"] = arr3(o);
                    }
                    if (vec3(live["from"]) != nf || vec3(live["to"]) != nt) {
                        live["from"] = arr3(nf), live["to"] = arr3(nt);
                        partsChanged();
                    }
                    break;
                }
        }
        // Where a step move can land: dots one step apart along the arrow (or across the plane) held or
        // pointed at; the next step each way is marked bigger.
        if (gizmoMode == 0 && settings.moveStep > 0 && !io.KeyCtrl) {
            int const   id   = gizmoAxis >= 0 ? gizmoAxis : gizmoHover;
            float const step = (io.KeyShift ? settings.moveStep / 4 : settings.moveStep) / 16.f; // blocks
            for (auto const& h : handles) {
                if (h.id != id || id < 0 || id >= 10) continue;
                int const n = std::min(32, int(1.f / step + 0.5f));
                auto dot = [&](std::array<float, 3> const& p, int i, int j) {
                    ImVec2 q;
                    if (!proj(p, q)) return;
                    bool const next = std::abs(i) + std::abs(j) == 1;
                    if (i == 0 && j == 0) dl->AddCircleFilled(q, ore::s(3.5f), IM_COL32(255, 255, 255, 230));
                    else dl->AddCircleFilled(q, ore::s(next ? 3.5f : 1.8f), next ? ore::color::Yellow : IM_COL32(255, 255, 255, 120));
                };
                if (id < 6)
                    for (int i = -n; i <= n; ++i) dot(add(c, h.d.world, float(i) * step), i, 0);
                else
                    for (int i = -n / 2; i <= n / 2; ++i)
                        for (int j = -n / 2; j <= n / 2; ++j) dot(add(add(c, h.d.world, float(i) * step), h.d2.world, float(j) * step), i, j);
                break;
            }
        }
        // Draw.
        char const* letters[3] = {"X", "Y", "Z"};
        // The part's centre joined to where each move arrow starts: which arrow belongs to it stays clear.
        if (gizmoMode == 0)
            for (auto const& h : handles)
                if (h.id < 6) dl->AddLine(centre, h.a, (colors[h.d.label] & 0x00FFFFFF) | 0x66000000, ore::s(1.5f));
        float const thick      = style == 2 ? 2.f : 3.5f;
        for (auto const& h : handles) {
            bool const  hot = h.id == gizmoAxis || (gizmoAxis < 0 && h.id == gizmoHover);
            ImU32 const col = hot ? ore::color::Yellow : colors[h.d.label];
            if (h.id >= 10) {
                if (h.ring.size() > 1) {
                    dl->AddPolyline(h.ring.data(), int(h.ring.size()), IM_COL32(0, 0, 0, 120), 0, ore::s(thick + 3));
                    dl->AddPolyline(h.ring.data(), int(h.ring.size()), col, 0, ore::s(hot ? thick + 1.5f : thick));
                }
                continue;
            }
            if (h.id >= 6) {
                ImU32 const fill = hot ? IM_COL32(255, 232, 102, 150) : (colors[3 - h.d.label - h.d2.label] & 0x00FFFFFF) | 0x70000000;
                dl->AddQuadFilled(h.quad[0], h.quad[1], h.quad[2], h.quad[3], fill);
                dl->AddQuad(h.quad[0], h.quad[1], h.quad[2], h.quad[3], hot ? ore::color::Yellow : colors[3 - h.d.label - h.d2.label], ore::s(1.5f));
                continue;
            }
            ImVec2 const d{h.b.x - h.a.x, h.b.y - h.a.y};
            float const  l = std::max(1.f, std::sqrt(d.x * d.x + d.y * d.y));
            ImVec2 const u{d.x / l, d.y / l}, n{-u.y, u.x};
            ImVec2 const from = h.a;
            if (style != 2) dl->AddLine(from, h.b, IM_COL32(0, 0, 0, 130), ore::s(thick + 2.5f));
            dl->AddLine(from, h.b, col, ore::s(hot ? thick + 1.f : thick));
            if (gizmoMode == 0) {
                if (style == 2) dl->AddCircleFilled(h.b, ore::s(hot ? 6.f : 4.5f), col);
                else {
                    float const s = ore::s(18) * k, w = ore::s(8) * k;
                    ImVec2 const tip{h.b.x + u.x * s, h.b.y + u.y * s};
                    dl->AddTriangleFilled(tip, {h.b.x + n.x * w, h.b.y + n.y * w}, {h.b.x - n.x * w, h.b.y - n.y * w}, col);
                    dl->AddTriangle(tip, {h.b.x + n.x * w, h.b.y + n.y * w}, {h.b.x - n.x * w, h.b.y - n.y * w}, IM_COL32(0, 0, 0, 150), ore::s(1));
                    // "+X" with the side it heads to (east / up / south), on a dark tag.
                    std::string const tag = std::format("+{} {}", letters[h.d.label], h.d.label == 0 ? T().dirEast : h.d.label == 1 ? T().gizmoUp : T().dirSouth);
                    ImVec2 const      ts  = fonts::bold()->CalcTextSizeA(fonts::bold()->FontSize, FLT_MAX, 0, tag.c_str());
                    ImVec2 const      tc{tip.x + u.x * (ts.x * 0.5f + ore::s(8)), tip.y + u.y * (ts.y * 0.5f + ore::s(8))};
                    dl->AddRectFilled({tc.x - ts.x / 2 - ore::s(4), tc.y - ts.y / 2 - ore::s(1)}, {tc.x + ts.x / 2 + ore::s(4), tc.y + ts.y / 2 + ore::s(1)},
                                      IM_COL32(0, 0, 0, 150), ore::s(3));
                    dl->AddText(fonts::bold(), fonts::bold()->FontSize, {tc.x - ts.x / 2, tc.y - ts.y / 2}, col, tag.c_str());
                }
            } else {
                float const r = ore::s(style == 2 ? 5.f : 8.f) * k;
                dl->AddRectFilled({h.b.x - r, h.b.y - r}, {h.b.x + r, h.b.y + r}, col);
                if (style != 2) dl->AddRect({h.b.x - r, h.b.y - r}, {h.b.x + r, h.b.y + r}, IM_COL32(0, 0, 0, 160));
            }
        }
        if (gizmoMode != 2) dl->AddCircleFilled(centre, ore::s(4), IM_COL32(235, 235, 235, 255));
        if (gizmoMode == 2 && (gizmoHover >= 10 || gizmoAxis >= 10)) ore::tooltip(T().rotateNote);
        if (ImGui::IsItemHovered() && (gizmoHover >= 0 || gizmoAxis >= 0)) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }

    // The block's faces laid out flat, at their true sizes: up above, west / north / east / south
    // across, down below. Each side shows every face looking that way (lower steps, layers...),
    // nearer ones over farther ones, as seen from outside.
    void flatFaces(ImVec2 size) {
        auto& t = T();
        if (viewDirty) rebuildView(), restorePick();
        animateView();
        ImVec2 const at = ImGui::GetCursorScreenPos();
        ImGui::SetNextItemAllowOverlap();
        ImGui::InvisibleButton("##flat", size);
        bool const clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
        ImVec2 const mouse = ImGui::GetIO().MousePos;
        int          hit   = -1; // the face under a click (the nearest one)
        struct Shown {
            size_t i;
            ImVec2 c[4];
        };
        std::vector<Shown> shown; // every face as drawn, nearest last
        ImVec2       pickedAt[4];
        bool         hasPicked = false;
        auto inside = [&](ImVec2 const (&c)[4]) {
            int sign = 0;
            for (int k = 0; k < 4; ++k) {
                ImVec2 const a = c[k], b = c[(k + 1) % 4];
                float const  x = (b.x - a.x) * (mouse.y - a.y) - (b.y - a.y) * (mouse.x - a.x);
                if (std::abs(x) < 1e-4f) continue;
                int const sg = x > 0 ? 1 : -1;
                if (sign && sg != sign) return false;
                sign = sg;
            }
            return sign != 0;
        };
        auto* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(at, {at.x + size.x, at.y + size.y},
                          ImGui::ColorConvertFloat4ToU32({settings.background[0], settings.background[1], settings.background[2], 1}));
        if (drawn.quads.empty()) return;
        // The model's box.
        std::array<float, 3> lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
        for (auto const& q : drawn.quads)
            for (size_t v = 0; v < 4; ++v)
                for (size_t i = 0; i < 3; ++i) lo[i] = std::min(lo[i], q.p[v * 3 + i]), hi[i] = std::max(hi[i], q.p[v * 3 + i]);
        float const X = std::max(hi[0] - lo[0], 1e-3f), Y = std::max(hi[1] - lo[1], 1e-3f), Z = std::max(hi[2] - lo[2], 1e-3f);
        // Layout in box units: a row of west (Z), north (X), east (Z), south (X) faces, Y tall; up and down (X by Z).
        float const gap = 0.06f * std::max({X, Y, Z});
        float const W   = 2 * X + 2 * Z + 3 * gap, H = Y + 2 * Z + 2 * gap;
        float const top = ore::s(30);
        float const sc  = std::min((size.x - ore::s(20)) / W, (size.y - top - ore::s(20)) / H);
        ImVec2 const o{at.x + (size.x - W * sc) / 2, at.y + top + (size.y - top - H * sc) / 2};
        struct Cell {
            int         dir;
            float       x, y, w, h; // in box units
            char const* name;
        };
        float const rowY = Z + gap;
        Cell const  cells[] = {{4, 0, rowY, Z, Y, t.dirWest},         {2, Z + gap, rowY, X, Y, t.dirNorth},
                              {5, Z + X + 2 * gap, rowY, Z, Y, t.dirEast}, {3, 2 * Z + X + 3 * gap, rowY, X, Y, t.dirSouth},
                              {1, Z + gap, 0, X, Z, t.dirUp},          {0, Z + gap, rowY + Y + gap, X, Z, t.dirDown}};
        // Which side a face looks to (tilted faces go to the nearest one).
        auto sideOf = [](Quad const& q) {
            if (q.dir >= 0) return q.dir;
            float const ax = q.p[3] - q.p[0], ay = q.p[4] - q.p[1], az = q.p[5] - q.p[2];
            float const bx = q.p[9] - q.p[0], by = q.p[10] - q.p[1], bz = q.p[11] - q.p[2];
            float const n[3] = {ay * bz - az * by, az * bx - ax * bz, ax * by - ay * bx};
            int         a    = 0;
            for (int i = 1; i < 3; ++i)
                if (std::abs(n[i]) > std::abs(n[a])) a = i;
            return a == 0 ? (n[0] > 0 ? 5 : 4) : a == 1 ? (n[1] > 0 ? 1 : 0) : (n[2] > 0 ? 3 : 2);
        };
        // A point of the block on a side's picture (0..w, 0..h, as seen from outside that side).
        auto flat = [&](int dir, float x, float y, float z) -> ImVec2 {
            switch (dir) {
            case 2: return {hi[0] - x, hi[1] - y};   // north: east on the left
            case 3: return {x - lo[0], hi[1] - y};   // south
            case 4: return {z - lo[2], hi[1] - y};   // west: south on the right
            case 5: return {hi[2] - z, hi[1] - y};   // east
            // Up and down fold onto the north face (the net folds back into the block): their north edge
            // touches it, and east stays on the left as on the north face.
            case 1: return {hi[0] - x, hi[2] - z};  // up: north at the bottom (towards the north face below it)
            default: return {hi[0] - x, z - lo[2]}; // down: north at the top (towards the north face above it)
            }
        };
        for (auto const& cl : cells) {
            ImVec2 const p0{o.x + cl.x * sc, o.y + cl.y * sc};
            ImVec2 const p1{p0.x + cl.w * sc, p0.y + cl.h * sc};
            dl->AddRectFilled(p0, p1, ore::color::Inset);
            // Faces of this side, farthest first.
            std::vector<std::pair<float, size_t>> order;
            for (size_t i = 0; i < drawn.quads.size(); ++i) {
                Quad const& q = drawn.quads[i];
                if (!q.tex || sideOf(q) != cl.dir) continue;
                float const cx = (q.p[0] + q.p[3] + q.p[6] + q.p[9]) / 4, cy = (q.p[1] + q.p[4] + q.p[7] + q.p[10]) / 4,
                            cz = (q.p[2] + q.p[5] + q.p[8] + q.p[11]) / 4;
                float const depth = cl.dir == 0 ? -cy : cl.dir == 1 ? cy : cl.dir == 2 ? -cz : cl.dir == 3 ? cz : cl.dir == 4 ? -cx : cx;
                order.push_back({depth, i});
            }
            std::sort(order.begin(), order.end());
            dl->PushClipRect(p0, p1, true);
            Preview3D::pixelArt(dl, true);
            for (auto const& [depth, i] : order) {
                Quad const&  q  = drawn.quads[i];
                float const  vs = q.tex->height > q.tex->width && q.tex->width > 0 ? float(q.tex->width) / float(q.tex->height) : 1.f;
                ImVec2       c[4];
                for (int v = 0; v < 4; ++v) {
                    ImVec2 const f = flat(cl.dir, q.p[size_t(v * 3)], q.p[size_t(v * 3 + 1)], q.p[size_t(v * 3 + 2)]);
                    c[v]           = {p0.x + f.x * sc, p0.y + f.y * sc};
                }
                uint32_t const tint = q.tint == 0xFFFFFF ? 0xFFFFFFFF : (0xFF000000u | ((q.tint & 0xFF) << 16) | (q.tint & 0xFF00) | ((q.tint >> 16) & 0xFF));
                float const    f0   = float(preview.frameOf(q.tex)); // an animated picture's frame
                dl->AddImageQuad(preview.texture(q.tex), c[0], c[1], c[2], c[3], {q.uv[0], (q.uv[1] + f0) * vs}, {q.uv[2], (q.uv[3] + f0) * vs},
                                 {q.uv[4], (q.uv[5] + f0) * vs}, {q.uv[6], (q.uv[7] + f0) * vs}, tint);
                if (int(i) == picked) std::copy(c, c + 4, pickedAt), hasPicked = true;
                Shown sh{i, {}};
                std::copy(c, c + 4, sh.c);
                shown.push_back(sh);
                if (clicked && mouse.x >= p0.x && mouse.y >= p0.y && mouse.x < p1.x && mouse.y < p1.y && inside(c)) hit = int(i);
            }
            Preview3D::pixelArt(dl, false);
            dl->PopClipRect();
            dl->AddRect(p0, p1, ore::color::Outline, 0, 0, ore::s(1.5f));
            dl->AddText({p0.x + ore::s(4), p0.y + ore::s(2)}, ore::color::Text, cl.name);
            // Up and down: which side each of their edges joins when folded back.
            if (cl.dir == 0 || cl.dir == 1) {
                char const* towardN = t.dirNorth;
                char const* towardS  = t.dirSouth;
                ImU32 const col  = ore::color::TextDim;
                auto        mid  = [&](char const* s, float x, float y) {
                    ImVec2 const ts = ImGui::CalcTextSize(s);
                    dl->AddText({x - ts.x / 2, y - ts.y / 2}, col, s);
                };
                float const cx = (p0.x + p1.x) / 2, cy = (p0.y + p1.y) / 2, pad = ore::s(9);
                mid(cl.dir == 1 ? towardS : towardN, cx, p0.y - pad);  // outside the top edge
                mid(cl.dir == 1 ? towardN : towardS, cx, p1.y + pad);  // outside the bottom edge
                mid(t.dirEast, p0.x - pad, cy);                 // east on the left, as on the north face
                mid(t.dirWest, p1.x + pad, cy);
            }
        }
        if (hasPicked) dl->AddPolyline(pickedAt, 4, ore::color::Yellow, ImDrawFlags_Closed, ore::s(3));
        if (!bs && !javaBlock.empty() && !shapeOf(javaBlock, jstate)) dl->AddText({at.x + ore::s(96), at.y + size.y - ImGui::GetFrameHeight() - ore::s(4)}, ore::color::TextDim, t.flatNote);
        // The paint tool paints on these faces as on the model.
        bool const paintMode = tool == 2 && !gameView && (!painter.isOpen() || painter.paintsWithPointer());
        if (paintMode) {
            if (paintMode && ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            auto paintAt = [&](bool first) {
                for (size_t k = shown.size(); k-- > 0;) {
                    ImVec2 const(&c)[4] = shown[k].c;
                    if (!inside(c)) continue;
                    size_t const       i    = shown[k].i;
                    std::string const& name = drawn.textures[i];
                    if (int(i) != picked) { // another face: a click picks it, the next one paints
                        if (first) pickForPaint(int(i));
                        return;
                    }
                    if (!canPaint(name)) return;
                    if (name != painter.name()) openPainter(name);
                    // Where in the picture: by the triangle of the face the mouse is in.
                    Quad const& q   = drawn.quads[i];
                    auto        bary = [&](int a, int b, int d, float& wa, float& wb, float& wd) {
                        float const den = (c[b].y - c[d].y) * (c[a].x - c[d].x) + (c[d].x - c[b].x) * (c[a].y - c[d].y);
                        if (std::abs(den) < 1e-6f) return false;
                        wa = ((c[b].y - c[d].y) * (mouse.x - c[d].x) + (c[d].x - c[b].x) * (mouse.y - c[d].y)) / den;
                        wb = ((c[d].y - c[a].y) * (mouse.x - c[d].x) + (c[a].x - c[d].x) * (mouse.y - c[d].y)) / den;
                        wd = 1 - wa - wb;
                        return wa >= -0.01f && wb >= -0.01f && wd >= -0.01f;
                    };
                    float wa, wb, wd;
                    int   a = 0, b = 1, d = 2;
                    if (!bary(0, 1, 2, wa, wb, wd)) a = 0, b = 2, d = 3, bary(0, 2, 3, wa, wb, wd);
                    float const u = wa * q.uv[size_t(a * 2)] + wb * q.uv[size_t(b * 2)] + wd * q.uv[size_t(d * 2)];
                    float const v = wa * q.uv[size_t(a * 2 + 1)] + wb * q.uv[size_t(b * 2 + 1)] + wd * q.uv[size_t(d * 2 + 1)];
                    java::Image* img = painter.image();
                    float const  vs  = img->height > img->width ? float(img->width) / float(img->height) : 1.f;
                    int const    px  = std::clamp(int(u * float(img->width)), 0, img->width - 1);
                    int const    py  = std::clamp(int(v * vs * float(img->height)), 0, painter.frameHeight() - 1);
                    if (first) painter.strokeBegin();
                    painter.strokeAt(px, py, false);
                    return;
                }
            };
            if (clicked) {
                painting3d = true;
                paintAt(true);
            } else if (painting3d && ImGui::IsMouseDown(ImGuiMouseButton_Left)) paintAt(false);
            if (painting3d && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                painter.strokeEnd();
                painting3d = false;
            }
        } else if (clicked) { // a face picked here works like one picked in 3D
            picked = hit;
            preview.setHighlight(picked);
            if (picked >= 0) {
                focusTexture.clear();
                selectPart(picked);
                go(Details);
            }
        }
    }

    // The next group of buttons on this line when all of it fits, else on the next line.
    void flowGroup(std::vector<char const*> const& labels, float extra = 0) {
        float w = extra;
        for (auto const* l : labels) w += ImGui::CalcTextSize(l).x + ore::s(36);
        float const last = ImGui::GetItemRectMax().x;
        float const end  = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x; // the cell edge inside side-by-side sections
        if (last + ore::s(14) + w <= end) ImGui::SameLine(0, ore::s(14));
    }

    // A row of three numbers; true when changed (an undo step is taken when the change starts).
    bool drag3(char const* label, float v[3], float speed = 0.25f) {
        ImGui::AlignTextToFramePadding();
        ore::text(label, ore::color::TextDim);
        ImGui::SameLine(ore::s(92));
        ImGui::SetNextItemWidth(-1);
        bool const changed = ImGui::DragFloat3((std::string("##") + label).c_str(), v, speed, -32.f, 48.f, "%.2f");
        if (ImGui::IsItemActivated()) pushPartUndo();
        return changed;
    }

    void elementsPanel() {
        auto& t = T();
        // Which model: the shown state's, or the model picked in the models list.
        if (modelPreview.empty() && !javaBlock.empty() && bs)
            for (auto const& pl : bs->placementsFor(jstate)) {
                ImGui::PushID(pl.model.c_str());
                ore::textWrapped(tr(t.elStateModel, pl.model).c_str(), ore::color::TextDim);
                if (ore::button("##edit", t.elEditThis, ore::Variant::Primary)) startEditing(pl.model);
                ImGui::PopID();
            }
        else if (!modelPreview.empty() && modelPreview != editName) {
            ore::textWrapped(tr(t.elStateModel, modelPreview).c_str(), ore::color::TextDim);
            if (ore::button("##editm", t.elEditThis, ore::Variant::Primary)) startEditing(modelPreview);
        }
        if (editName.empty()) {
            ore::textWrapped(t.elNone, ore::color::TextDim);
            return;
        }
        ImGui::Separator();
        ore::text(tr(t.elModel, editName).c_str(), ore::color::Text, fonts::bold());
        if (modelPreview != editName) {
            if (ore::button("##show", t.elEditThis, ore::Variant::Dark)) modelPreview = editName, partPlace = Placement{editName}, viewDirty = true, tool = 0;
        }
        if (!editOwn) {
            ore::textWrapped(t.elNotInPack, ore::color::Yellow);
            if (ore::button("##own", t.elMakeEditable, ore::Variant::Primary, {0, 0}, !editable())) makeEditable();
            return;
        }
        SideBySide cols("##elcols");
        auto*      ps = parts();
        ore::text(tr(t.elCount, ps ? ps->size() : 0).c_str(), ore::color::TextDim);
        hintMark(t.elHint, true, "model");
        // The parts.
        ImGui::BeginChild("##parts", {0, ore::s(150)}, ImGuiChildFlags_Borders | ImGuiChildFlags_ResizeY);
        if (ps)
            for (size_t i = 0; i < ps->size(); ++i) {
                Json const&       e    = (*ps)[i];
                auto const        f    = vec3(e.value("from", Json()));
                auto const        to   = vec3(e.value("to", Json()));
                std::string const name = e.value("name", std::string{});
                std::string const label = std::format("{}{}  [{:g},{:g},{:g}]–[{:g},{:g},{:g}]##p{}", name.empty() ? "#" : name + " #", i, f[0], f[1], f[2],
                                                      to[0], to[1], to[2], i);
                fonts::note(label);
                if (ImGui::Selectable(label.c_str(), selPart == int(i))) {
                    selPart = int(i);
                    if (tool == 2) tool = 0;
                    if (!showsEdited()) modelPreview = editName, partPlace = Placement{editName}, viewDirty = true;
                }
            }
        ImGui::EndChild();
        if (ore::button("##add", t.elAdd, ore::Variant::Primary)) addPart(nullptr);
        flow(t.elDuplicate);
        if (ore::button("##dup", t.elDuplicate, ore::Variant::Dark, {0, 0}, selPart < 0)) addPart((*ps)[size_t(selPart)]);
        flow(t.elDelete);
        if (ore::button("##del", t.elDelete, ore::Variant::Destructive, {0, 0}, selPart < 0)) deletePart();
        flow(t.undo);
        if (ore::button("##undo", t.undo, ore::Variant::Dark, {0, 0}, partUndo.empty())) undoParts();
        flow(t.redo);
        if (ore::button("##redo", t.redo, ore::Variant::Dark, {0, 0}, partRedo.empty())) redoParts();

        Model const merged = loadModel(src, editName);
        if (ps && selPart >= 0 && selPart < int(ps->size())) {
            Json& e = (*ps)[size_t(selPart)];
            cols.next();
            // Name.
            std::string const name = e.value("name", std::string{});
            if (ImGui::IsWindowAppearing() || std::string(partName) != name) std::snprintf(partName, sizeof(partName), "%s", name.c_str());
            ImGui::AlignTextToFramePadding();
            ore::text(t.elName, ore::color::TextDim);
            ImGui::SameLine(ore::s(92));
            ImGui::SetNextItemWidth(-1);
            if (ImGui::InputText("##pname", partName, sizeof(partName))) {
                if (partName[0]) e["name"] = std::string(partName);
                else e.erase("name");
                partsChanged();
            }
            if (ImGui::IsItemActivated()) pushPartUndo();
            // Box.
            auto  f = vec3(e["from"]), to = vec3(e["to"]);
            float vf[3] = {f[0], f[1], f[2]}, vt[3] = {to[0], to[1], to[2]};
            float pos[3] = {f[0], f[1], f[2]}, sz[3] = {to[0] - f[0], to[1] - f[1], to[2] - f[2]};
            if (drag3(t.elPosition, pos)) {
                for (int i = 0; i < 3; ++i) vt[i] = pos[i] + sz[i], vf[i] = pos[i];
                e["from"] = arr3(vf), e["to"] = arr3(vt);
                partsChanged();
            }
            if (drag3(t.elSize, sz)) {
                for (int i = 0; i < 3; ++i) vt[i] = vf[i] + std::max(0.f, sz[i]);
                e["to"] = arr3(vt);
                partsChanged();
            }
            if (drag3(t.elFrom, vf)) e["from"] = arr3(vf), partsChanged();
            if (drag3(t.elTo, vt)) e["to"] = arr3(vt), partsChanged();
            // Quick placing: each axis to the block's low side, its middle or its high side.
            ImGui::Spacing();
            ore::text(t.alignTitle, ore::color::Text, fonts::bold());
            {
                char const* lows[3]  = {t.dirWest, t.alignBottom, t.dirNorth};
                char const* highs[3] = {t.dirEast, t.alignTop, t.dirSouth};
                float const bw       = (ImGui::GetContentRegionAvail().x - ore::s(92) - ImGui::GetStyle().ItemSpacing.x * 2) / 3;
                for (int a = 0; a < 3; ++a) {
                    ImGui::PushID(a);
                    ImGui::AlignTextToFramePadding();
                    ore::text(a == 0 ? "X" : a == 1 ? "Y" : "Z", ore::color::TextDim);
                    ImGui::SameLine(ore::s(92));
                    float const lo = std::min(f[size_t(a)], to[size_t(a)]), hi = std::max(f[size_t(a)], to[size_t(a)]);
                    float       d  = 0;
                    bool        go = false;
                    std::string const l1 = tr(t.alignTo, lows[a]), l3 = tr(t.alignTo, highs[a]);
                    fonts::note(l1), fonts::note(l3);
                    if (ore::button("##lo", l1.c_str(), ore::Variant::Dark, {bw, 0})) d = -lo, go = true;
                    ImGui::SameLine();
                    if (ore::button("##mid", t.alignMid, ore::Variant::Dark, {bw, 0})) d = 8 - (lo + hi) / 2, go = true;
                    ImGui::SameLine();
                    if (ore::button("##hi", l3.c_str(), ore::Variant::Dark, {bw, 0})) d = 16 - hi, go = true;
                    if (go && d != 0) {
                        pushPartUndo();
                        auto nf = vec3(e["from"]), nt = vec3(e["to"]);
                        nf[size_t(a)] += d, nt[size_t(a)] += d;
                        e["from"] = arr3(nf), e["to"] = arr3(nt);
                        if (e.contains("rotation") && e["rotation"].is_object() && e["rotation"].contains("origin")) {
                            auto o = vec3(e["rotation"]["origin"], {8, 8, 8});
                            o[size_t(a)] += d;
                            e["rotation"]["origin"] = arr3(o);
                        }
                        partsChanged();
                    }
                    ImGui::PopID();
                }
            }
            // Rotation.
            ImGui::Spacing();
            ore::text(t.elRotation, ore::color::Text, fonts::bold());
            if (ImGui::IsItemHovered()) ore::tooltip(t.elJava);
            Json        rot   = e.contains("rotation") && e["rotation"].is_object() ? e["rotation"] : Json{{"origin", {8, 8, 8}}, {"axis", "y"}, {"angle", 0}};
            int         axis  = rot.value("axis", std::string{"y"}) == "x" ? 0 : rot.value("axis", std::string{"y"}) == "z" ? 2 : 1;
            float const angle = rot.value("angle", 0.f);
            int const   near22 = int(std::lround(angle / 22.5f));
            int         ai    = std::abs(angle - float(near22) * 22.5f) < 0.01f && std::abs(near22) <= 2 ? near22 + 2 : -1; // (-1: an angle of its own)
            float       turnBy = angle;
            bool        rch   = false;
            ImGui::AlignTextToFramePadding();
            ore::text(t.elAxis, ore::color::TextDim);
            ImGui::SameLine(ore::s(92));
            if (segmented("axis", {"X", "Y", "Z"}, axis)) rch = true;
            ImGui::AlignTextToFramePadding();
            ore::text(t.elAngle, ore::color::TextDim);
            ImGui::SameLine(ore::s(92));
            if (segmented("angle", {"-45", "-22.5", "0", "22.5", "45"}, ai)) turnBy = float(ai - 2) * 22.5f, rch = true;
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ore::s(92) - ImGui::GetStyle().WindowPadding.x);
            ImGui::SetNextItemWidth(ore::s(150));
            if (ImGui::InputFloat("##anyangle", &turnBy, 1.f, 5.f, "%.2f", ImGuiInputTextFlags_EnterReturnsTrue)) turnBy = std::clamp(turnBy, -180.f, 180.f), rch = true;
            if (ImGui::IsItemHovered()) ore::tooltip(t.anyAngleHint);
            auto  o      = vec3(rot.value("origin", Json()), {8, 8, 8});
            float vo[3]  = {o[0], o[1], o[2]};
            if (drag3(t.elOrigin, vo)) rch = true;
            bool rescale = rot.value("rescale", false);
            if (ImGui::Checkbox(t.elRescale, &rescale)) rch = true;
            if (rch) {
                if (!ImGui::IsMouseDragging(ImGuiMouseButton_Left)) pushPartUndo();
                if (turnBy == 0 && !rescale && vo[0] == 8 && vo[1] == 8 && vo[2] == 8) e.erase("rotation");
                else { // only what was changed: other keys, and an angle between the steps, stay
                    rot["origin"] = arr3(vo), rot["axis"] = std::string(1, "xyz"[axis]), rot["angle"] = turnBy;
                    if (rescale) rot["rescale"] = true;
                    else rot.erase("rescale");
                    e["rotation"] = rot;
                }
                partsChanged();
            }
            // Faces.
            ImGui::Spacing();
            ore::text(t.elFaces, ore::color::Text, fonts::bold());
            std::vector<std::string> vars;
            for (auto const& [k, v] : merged.textures)
                if (k != "particle") vars.push_back("#" + k);
            char const* faceNames[6] = {t.dirDown, t.dirUp, t.dirNorth, t.dirSouth, t.dirWest, t.dirEast};
            char const* faceKeys[6]  = {"down", "up", "north", "south", "west", "east"};
            for (int fi = 0; fi < 6; ++fi) {
                ImGui::PushID(fi);
                Json*      face = e.contains("faces") && e["faces"].contains(faceKeys[fi]) ? &e["faces"][faceKeys[fi]] : nullptr;
                bool       on   = face != nullptr;
                if (ImGui::Checkbox(faceNames[fi], &on)) {
                    pushPartUndo();
                    if (on) e["faces"][faceKeys[fi]] = {{"texture", vars.empty() ? std::string("#all") : vars.front()}};
                    else e["faces"].erase(faceKeys[fi]);
                    partsChanged();
                    face = on ? &e["faces"][faceKeys[fi]] : nullptr;
                }
                if (face) {
                    ImGui::SameLine(ore::s(80));
                    ImGui::SetNextItemWidth(ore::s(120));
                    std::string const cur = face->value("texture", std::string{});
                    if (ImGui::BeginCombo("##tex", cur.c_str())) {
                        for (auto const& v : vars)
                            if (ImGui::Selectable(v.c_str(), v == cur)) {
                                pushPartUndo();
                                (*face)["texture"] = v;
                                partsChanged();
                            }
                        ImGui::EndCombo();
                    }
                    ImGui::Indent(ore::s(28));
                    ImGui::AlignTextToFramePadding();
                    ore::text(t.elFaceRot, ore::color::TextDim);
                    ImGui::SameLine();
                    int fr = face->value("rotation", 0) / 90;
                    if (segmented("frot", {"0", "90", "180", "270"}, fr)) {
                        pushPartUndo();
                        if (fr) (*face)["rotation"] = fr * 90;
                        else face->erase("rotation");
                        partsChanged();
                    }
                    // UV: automatic (from the box) until set.
                    bool hasUv = face->contains("uv");
                    if (ImGui::Checkbox(t.elUv, &hasUv)) {
                        pushPartUndo();
                        if (hasUv) (*face)["uv"] = {0, 0, 16, 16};
                        else face->erase("uv");
                        partsChanged();
                    }
                    if (hasUv && face->contains("uv") && (*face)["uv"].is_array() && (*face)["uv"].size() == 4) {
                        ImGui::SameLine();
                        float uv[4] = {(*face)["uv"][0].get<float>(), (*face)["uv"][1].get<float>(), (*face)["uv"][2].get<float>(), (*face)["uv"][3].get<float>()};
                        ImGui::SetNextItemWidth(-1);
                        if (ImGui::DragFloat4("##uv", uv, 0.25f, 0.f, 16.f, "%.2f")) {
                            (*face)["uv"] = {uv[0], uv[1], uv[2], uv[3]};
                            partsChanged();
                        }
                        if (ImGui::IsItemActivated()) pushPartUndo();
                    } else if (!hasUv) {
                        ImGui::SameLine();
                        ore::text(t.elAutoUv, ore::color::TextDim);
                    }
                    ImGui::Unindent(ore::s(28));
                }
                ImGui::PopID();
            }
        }
        // A picture turned into blocks with thickness.
        cols.next();
        ore::text(t.extrudeTitle, ore::color::Text, fonts::bold());
        hintMark(t.extrudeHint, true, "model");
        {
            std::vector<std::string> vars;
            for (auto const& [k, v] : merged.textures)
                if (k != "particle") vars.push_back(k);
            if (!vars.empty()) {
                extrudeVar = std::clamp(extrudeVar, 0, int(vars.size()) - 1);
                ImGui::AlignTextToFramePadding();
                ore::text(t.extrudePicture, ore::color::TextDim);
                ImGui::SameLine(ore::s(130));
                ImGui::SetNextItemWidth(-1);
                if (ImGui::BeginCombo("##exvar", ("#" + vars[size_t(extrudeVar)]).c_str())) {
                    for (int i = 0; i < int(vars.size()); ++i)
                        if (ImGui::Selectable(("#" + vars[size_t(i)]).c_str(), i == extrudeVar)) extrudeVar = i;
                    ImGui::EndCombo();
                }
                ImGui::AlignTextToFramePadding();
                ore::text(t.thickness, ore::color::TextDim);
                ImGui::SameLine(ore::s(130));
                ImGui::SetNextItemWidth(ore::s(140));
                ImGui::InputFloat("##exdepth", &extrudeDepth, 0.25f, 1.f, "%.2f");
                extrudeDepth = std::clamp(extrudeDepth, 0.1f, 16.f);
                if (ore::button("##extrude", t.extrudeDo, ore::Variant::Primary, {ImGui::GetContentRegionAvail().x, 0})) extrude(merged.resolve("#" + vars[size_t(extrudeVar)]), vars[size_t(extrudeVar)]);
            }
        }

        // Texture variables of the model.
        ImGui::Spacing();
        ore::text(t.elTextures, ore::color::Text, fonts::bold());
        Json& tex = editJson["textures"];
        if (!tex.is_object()) tex = Json::object();
        std::vector<std::string> keys;
        for (auto const& [k, v] : merged.textures) keys.push_back(k);
        for (auto const& k : keys) {
            ImGui::PushID(k.c_str());
            std::string const value = tex.contains(k) && tex[k].is_string() ? tex[k].get<std::string>() : merged.textures.at(k);
            std::string const res   = merged.resolve("#" + k);
            auto const&       e     = store.get(res);
            image(e.image.empty() ? nullptr : &e.image, ore::s(28), &res);
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ore::text(("#" + k).c_str(), ore::color::TextDim);
            ImGui::SameLine(ore::s(150));
            ImGui::SetNextItemWidth(-1);
            if (ImGui::BeginCombo("##v", value.c_str())) {
                for (auto const& n : ownTextures) // (a Java model cannot name the game's own pictures)
                    if (!n.starts_with("bedrock:") && ImGui::Selectable(n.c_str(), "minecraft:" + n == value || n == value)) {
                        pushPartUndo();
                        tex[k] = "minecraft:" + n;
                        partsChanged();
                    }
                ImGui::EndCombo();
            }
            ImGui::PopID();
        }
        if (ore::button("##addvar", t.elAddVar, ore::Variant::Dark)) {
            pushPartUndo();
            std::string k;
            for (int i = keys.size(); i < 100; ++i)
                if (!merged.textures.contains(k = "tex" + std::to_string(i))) break;
            auto const own = std::find_if(ownTextures.begin(), ownTextures.end(), [](std::string const& n) { return !n.starts_with("bedrock:"); });
            tex[k] = own == ownTextures.end() ? std::string("minecraft:block/stone") : "minecraft:" + *own;
            partsChanged();
        }
    }

    // Clear edges between panels, and between a dragged panel and what is under it.
    static void dockStyle(float scale) {
        auto& st                 = ImGui::GetStyle();
        st.WindowBorderSize      = 1.5f;
        st.ChildBorderSize       = 1.f;
        st.DockingSeparatorSize  = std::max(3.f, 4 * scale);
        st.TabBarBorderSize      = 2.f;
        // No x on the tabs: names keep their room, and a click on one never closes it. The bar's own x closes the one shown.
        st.TabCloseButtonMinWidthSelected = st.TabCloseButtonMinWidthUnselected = FLT_MAX;
        auto set = [&](ImGuiCol c, ImU32 v) { st.Colors[c] = ImGui::ColorConvertU32ToFloat4(v); };
        set(ImGuiCol_Border, ore::color::rgb(0x5A5B5C));
        set(ImGuiCol_Separator, ore::color::rgb(0x111112));
        set(ImGuiCol_SeparatorHovered, ore::color::rgb(0x5A8DEE));
        set(ImGuiCol_SeparatorActive, ore::color::rgb(0x2E6BE5));
        set(ImGuiCol_TitleBg, ore::color::rgb(0x1A1A1B));
        set(ImGuiCol_TitleBgActive, ore::color::rgb(0x23314F));
        set(ImGuiCol_TitleBgCollapsed, ore::color::rgb(0x1A1A1B));
        set(ImGuiCol_Tab, ore::color::rgb(0x2B2C2E));
        set(ImGuiCol_TabHovered, ore::color::rgb(0x4A6FBF));
        set(ImGuiCol_TabSelected, ore::color::rgb(0x3D3E41));
        set(ImGuiCol_TabSelectedOverline, ore::color::rgb(0x6CC349));
        set(ImGuiCol_TabDimmed, ore::color::rgb(0x242526));
        set(ImGuiCol_TabDimmedSelected, ore::color::rgb(0x323335));
        set(ImGuiCol_DockingPreview, ore::color::rgb(0x6CC349, 120)); // where a dragged panel lands: the app's green
        set(ImGuiCol_NavWindowingHighlight, ore::color::rgb(0xFFFFFF, 200));
        set(ImGuiCol_DockingEmptyBg, ore::color::rgb(0x18181A));
        set(ImGuiCol_ResizeGrip, ore::color::rgb(0x5A8DEE, 60));
        set(ImGuiCol_ResizeGripHovered, ore::color::rgb(0x5A8DEE, 180));
        set(ImGuiCol_ResizeGripActive, ore::color::rgb(0x2E6BE5, 255));
    }

    // ---- layout ----

    char const* panelName(int p) const {
        auto& t = T();
        char const* names[] = {t.tabBlocks, t.tabModels, t.tabTextures, t.preview, t.viewCanvas, t.tabDetails,
                               t.paintTab,  t.tabCheck,  t.panelElements, t.panelFiles, t.panelCode, t.panelGame};
        return p >= 0 && p < PanelCount ? names[p] : "";
    }
    std::string panelTitle(int p) {
        auto&       t = T();
        std::string name;
        switch (p) {
        case Blocks: name = t.tabBlocks; break;
        case Models: name = t.tabModels; break; // (how many: beside the groups in the list)
        case Textures: name = t.tabTextures; break;
        case Preview: name = t.preview; break;
        case Canvas: name = painter.isOpen() ? std::format("{} · {}", t.viewCanvas, painter.name()) : std::string(t.viewCanvas); break;
        case Details: name = t.tabDetails; break;
        case Paint: name = painter.isOpen() && painter.dirty() ? std::format("{} *", t.paintTab) : std::string(t.paintTab); break;
        case Elements: name = partSaveAt > 0 ? std::format("{} *", t.panelElements) : std::string(t.panelElements); break;
        case Files: name = t.panelFiles; break;
        case Game:
            name = gameReport && !gameReport->problems.empty() && !settings.liveGame.empty()
                     ? std::format("{} ({})", t.panelGame, gameReport->problems.size() + gameReport->dropped)
                     : std::string(t.panelGame);
            break;
        case Code: name = codePath.empty() ? std::string(t.panelCode) : std::format("{} · {}{}", t.panelCode, codePath.substr(codePath.rfind('/') + 1), codeDirty() ? " *" : ""); break;
        default:
            name = t.tabCheck; // (how many: in the status bar, a narrow tab cuts it off)
        }
        fonts::note(name);
        return name + panelId(p);
    }

    // The starting arrangement: lists on the left, the 3D view and the canvas in the middle, details on the right.
    void buildLayout(ImGuiID dock, ImVec2 size) {
        ImGui::DockBuilderRemoveNode(dock);
        ImGui::DockBuilderAddNode(dock, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dock, size);
        ImGuiID centre = dock;
        ImGuiID const left   = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Left, 0.21f, nullptr, &centre);
        ImGuiID const right  = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Right, 0.33f, nullptr, &centre);
        ImGuiID const canvas = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Right, 0.45f, nullptr, &centre);
        for (int p : {Blocks, Models, Textures}) ImGui::DockBuilderDockWindow(panelId(p), left);
        ImGui::DockBuilderDockWindow(panelId(Preview), centre);
        ImGui::DockBuilderDockWindow(panelId(Canvas), canvas);
        ImGui::DockBuilderDockWindow(panelId(Code), canvas);
        for (int p : {Details, Elements, Paint, Check, Game}) ImGui::DockBuilderDockWindow(panelId(p), right);
        ImGui::DockBuilderFinish(dock);
        focusRequests = {Blocks, Details};
    }

    // The painting panels besides the canvas: 0 tools, 1 textures, 2 colours, 3 small view, 4 frames, 5 layers.
    static constexpr int         kPmCount                 = 6;
    static constexpr char const* kPmIds[kPmCount]         = {"###pm_tools", "###pm_textures", "###pm_colors", "###pm_preview", "###pm_frames", "###pm_layers"};
    static constexpr char const* kPmDrawerIds[kPmCount]   = {"###pmd_tools", "###pmd_textures", "###pmd_colors", "###pmd_preview", "###pmd_frames", "###pmd_layers"};
    static constexpr char const* kPmCanvas                = "###pm_canvas";
    char const* pmName(int i) {
        auto& t = T();
        char const* names[kPmCount] = {t.pmTools, panelName(Textures), t.pmColors, t.pmPreview, t.pmFrames, t.layersTitle};
        return names[i];
    }
    // Frames only matter for moving pictures (or once asked for).
    bool pmFramesWanted() const { return painter.isOpen() && (painter.frameCount() > 1 || pmFramesOn); }
    bool pmShown(int i) const { return !((settings.pmHidden >> i) & 1) && (i != 4 || pmFramesWanted()); }
    bool pmInDrawer(int i) const { return (settings.pmDrawer >> i) & 1; }
    void pmSet(int& bits, int i, bool on) {
        bits = on ? bits | (1 << i) : bits & ~(1 << i);
        saveSettings(settings);
    }

    // The painting layout: the view and the pictures on the left, the canvas in the middle with the
    // colours and layers under it (frames join the layers when a picture moves), the tools on the right.
    void buildPaintLayout(ImGuiID dock, ImVec2 size) {
        ImGui::DockBuilderRemoveNode(dock);
        ImGui::DockBuilderAddNode(dock, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dock, size);
        ImGuiID       centre = dock;
        ImGuiID       left   = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Left, 0.20f, nullptr, &centre);
        ImGuiID const right  = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Right, 0.20f, nullptr, &centre);
        ImGuiID const pics   = ImGui::DockBuilderSplitNode(left, ImGuiDir_Down, 0.50f, nullptr, &left);
        ImGuiID       bottom = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Down, 0.42f, nullptr, &centre);
        ImGuiID const layers = ImGui::DockBuilderSplitNode(bottom, ImGuiDir_Right, 0.34f, nullptr, &bottom); // colours 2 : layers 1
        ImGui::DockBuilderDockWindow(kPmIds[3], left);
        ImGui::DockBuilderDockWindow(kPmIds[1], pics);
        ImGui::DockBuilderDockWindow(kPmCanvas, centre);
        ImGui::DockBuilderDockWindow(kPmIds[0], right);
        ImGui::DockBuilderDockWindow(kPmIds[2], bottom);
        ImGui::DockBuilderDockWindow(kPmIds[5], layers);
        ImGui::DockBuilderDockWindow(kPmIds[4], layers);
        ImGui::DockBuilderFinish(dock);
    }

    void pmContent(int i) {
        auto&      t    = T();
        auto const save = [&] { savePainter(); };
        auto const ext  = [&] { openExternal(painter.name()); };
        switch (i) {
        case 0:
            painter.toolPanel(save, ext, Painter::PartHeader | Painter::PartTools | Painter::PartActions | Painter::PartKeys);
            if (painter.isOpen() && !pmFramesWanted() && !painter.name().starts_with("bedrock:")) { // (no .mcmeta for the game's own)
                ImGui::Spacing();
                if (ore::button("##mkanim", t.pmMakeAnim, ore::Variant::Dark)) pmFramesOn = true, pmFocusFrames = true;
            }
            break;
        case 1: texturesTab(); break;
        case 2: painter.toolPanel(save, ext, Painter::PartColors); break;
        case 3: {
            tool               = 2; // a click on a face paints its picture
            ImVec2 const avail = ImGui::GetContentRegionAvail();
            ImVec2 const size{std::max(avail.x, 16.f), std::max(avail.y, 16.f)};
            ImVec2 const at = ImGui::GetCursorScreenPos();
            if (flatView) flatFaces(size);
            else view3d(size);
            viewOverlay(at, size);
            break;
        }
        case 4:
            if (painter.isOpen()) painter.framesPanel(preview, true);
            break;
        default: layersPanel(false);
        }
    }
    // Right-click on a panel's empty space: hide it or put it in the drawer.
    void pmPanelMenu(int i) {
        auto& t = T();
        if (i == 3 || !ImGui::BeginPopupContextWindow("##pmctx", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) return;
        bool const drawer = pmInDrawer(i);
        if (ImGui::MenuItem(drawer ? t.pmFromDrawer : t.pmToDrawer)) pmSet(settings.pmDrawer, i, !drawer), pmDrawerOpen = -1;
        if (ImGui::MenuItem(t.pmHide)) {
            if (i == 4) pmFramesOn = false;
            else pmSet(settings.pmHidden, i, true);
        }
        ImGui::EndPopup();
    }

    void paintPanels() {
        auto& t = T();
        focusRequests.clear();
        auto title = [](char const* name, char const* id) {
            fonts::note(name);
            return std::string(name) + id;
        };
        ImGuiWindowFlags const still = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
        for (int i = 0; i < kPmCount; ++i) {
            if (!pmShown(i)) continue;
            if (pmInDrawer(i)) { // in the right drawer: a panel over the layout while it is pulled out
                if (pmDrawerOpen != i) continue;
                float const w = std::max(ore::s(320), pmDrawerWidth);
                ImGui::SetNextWindowPos({pmStripAt.x - w - ore::s(2), pmStripAt.y});
                ImGui::SetNextWindowSize({w, pmStripH});
                bool open = true;
                if (ImGui::Begin(title(pmName(i), kPmDrawerIds[i]).c_str(), &open,
                                 ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
                                     (i == 3 ? still : 0))) {
                    pmContent(i);
                    pmPanelMenu(i);
                }
                ImGui::End();
                if (!open) pmDrawerOpen = -1;
                continue;
            }
            if (ImGui::Begin(title(pmName(i), kPmIds[i]).c_str(), nullptr, i == 3 ? still : 0)) {
                pmContent(i);
                pmPanelMenu(i);
            }
            ImGui::End();
        }
        std::string const canvasName = painter.isOpen() ? std::format("{} · {}", t.viewCanvas, painter.name()) : std::string(t.viewCanvas);
        if (ImGui::Begin(title(canvasName.c_str(), kPmCanvas).c_str(), nullptr, still)) {
            if (painter.isOpen()) canvasPanel();
            else ore::textWrapped(t.pmPick, ore::color::TextDim);
        }
        ImGui::End();
        if (pmFocusFrames) { // just asked for: its tab comes to the front
            if (ImGuiWindow* w = ImGui::FindWindowByName(kPmIds[4]); w && w->DockNode && w->DockNode->TabBar) w->DockNode->TabBar->NextSelectedTabId = w->TabId;
            pmFocusFrames = false;
        }
    }

    // The paint layout's right edge: one button per panel put in the drawer.
    float pmStripWidth() const {
        for (int i = 0; i < kPmCount; ++i)
            if (pmShown(i) && pmInDrawer(i)) return ore::s(34) + ore::s(4);
        return 0;
    }
    void pmStrip(float height) {
        float const w = ore::s(34);
        ImGui::SameLine(0, ore::s(4));
        pmStripAt = ImGui::GetCursorScreenPos();
        pmStripH  = height;
        ImGui::BeginChild("##pmdrawer", {w, height}, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        for (int i = 0; i < kPmCount; ++i) {
            if (!pmShown(i) || !pmInDrawer(i)) continue;
            float const h = std::max(ore::s(70), ImGui::GetTextLineHeight() * 2.6f + ore::s(16));
            if (verticalButton(std::format("##pmd{}", i).c_str(), pmName(i), pmDrawerOpen == i, w, h)) pmDrawerOpen = pmDrawerOpen == i ? -1 : i;
            ImGui::Dummy({0, ore::s(2)});
        }
        ImGui::EndChild();
    }
    // A tall button with its label read top to bottom (Chinese) or turned on its side (other scripts).
    bool verticalButton(char const* id, std::string const& label, bool on, float w, float h) {
        auto*        dl  = ImGui::GetWindowDrawList();
        ImVec2 const at  = ImGui::GetCursorScreenPos();
        bool const   hit = ImGui::InvisibleButton(id, {w, h});
        bool const   hov = ImGui::IsItemHovered();
        dl->AddRectFilled(at, {at.x + w, at.y + h}, on ? ore::color::Green : hov ? ore::color::DarkHover : ore::color::Dark, ore::s(2));
        bool const  wide = std::any_of(label.begin(), label.end(), [](char c) { return (unsigned char)c >= 0x80; });
        float const lh   = ImGui::GetTextLineHeight();
        fonts::note(label);
        if (wide) {
            std::vector<std::string> chars;
            for (size_t i = 0; i < label.size();) {
                size_t n = (unsigned char)label[i] >= 0xF0 ? 4 : (unsigned char)label[i] >= 0xE0 ? 3 : (unsigned char)label[i] >= 0xC0 ? 2 : 1;
                chars.push_back(label.substr(i, n)), i += n;
            }
            float y = at.y + (h - lh * float(chars.size())) / 2;
            for (auto const& c : chars) {
                float const cw = ImGui::CalcTextSize(c.c_str()).x;
                dl->AddText({at.x + (w - cw) / 2, y}, ore::color::Text, c.c_str()), y += lh;
            }
        } else {
            int const    first = dl->VtxBuffer.Size;
            ImVec2 const sz    = ImGui::CalcTextSize(label.c_str());
            ImVec2 const c{at.x + w / 2, at.y + h / 2};
            // Written to the right of its middle, then turned round it: the letters left of the strip would be left out.
            dl->PushClipRectFullScreen();
            dl->AddText({c.x, c.y - sz.y / 2}, ore::color::Text, label.c_str());
            for (int i = first; i < dl->VtxBuffer.Size; ++i) {
                ImVec2&      p = dl->VtxBuffer[i].pos;
                ImVec2 const d{p.x - c.x - sz.x / 2, p.y - c.y};
                p = {c.x - d.y, c.y + d.x};
            }
            dl->PopClipRect();
        }
        return hit;
    }

    static constexpr char const* kMmBlocks = "###mm_blocks", *kMmTextures = "###mm_textures", *kMmModels = "###mm_models", *kMmView = "###mm_view", *kMmUv = "###mm_uv",
                                 *kMmParts = "###mm_parts";
    // The modelling layout: lists on the left, the 3D view in the middle with the UV editor under it, the parts on the right.
    void buildModelLayout(ImGuiID dock, ImVec2 size) {
        ImGui::DockBuilderRemoveNode(dock);
        ImGui::DockBuilderAddNode(dock, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dock, size);
        ImGuiID       centre = dock;
        ImGuiID const left   = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Left, 0.20f, nullptr, &centre);
        ImGuiID const right  = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Right, 0.28f, nullptr, &centre);
        ImGuiID const uv     = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Down, 0.38f, nullptr, &centre);
        ImGui::DockBuilderDockWindow(kMmBlocks, left);
        ImGui::DockBuilderDockWindow(kMmModels, left);
        ImGui::DockBuilderDockWindow(kMmTextures, left);
        ImGui::DockBuilderDockWindow(kMmView, centre);
        ImGui::DockBuilderDockWindow(kMmUv, uv);
        ImGui::DockBuilderDockWindow(kMmParts, right);
        ImGui::DockBuilderFinish(dock);
    }

    void modelPanels() {
        auto& t = T();
        focusRequests.clear();
        auto title = [](char const* name, char const* id) {
            fonts::note(name);
            return std::string(name) + id;
        };
        ImGuiWindowFlags const still = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
        // Another block chosen: its model is the one being shaped.
        if (bs && !pendingOpen && !javaBlock.empty() && javaBlock != mmBlock) {
            mmBlock = javaBlock;
            if (auto const pl = bs->placementsFor(jstate); !pl.empty() && normalName(pl.front().model) != editName) startEditing(pl.front().model);
            focusRequests.clear();
        }
        if (ImGui::Begin(title(panelName(Blocks), kMmBlocks).c_str())) blocksTab();
        ImGui::End();
        if (ImGui::Begin(title(panelName(Models), kMmModels).c_str())) modelsTab();
        ImGui::End();
        if (ImGui::Begin(title(panelName(Textures), kMmTextures).c_str())) texturesTab();
        ImGui::End();
        if (ImGui::Begin(title(t.preview, kMmView).c_str(), nullptr, still)) {
            if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) area = Preview;
            if (tool == 2) tool = 0; // painting belongs to the paint mode
            previewPanel();
        }
        ImGui::End();
        if (ImGui::Begin(title(t.mmParts, kMmParts).c_str())) {
            if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) area = Elements;
            if (ore::button("##newModel", t.newModel, ore::Variant::Secondary, {ImGui::GetContentRegionAvail().x, 0}, !editable())) newBlankModel();
            if (ImGui::IsItemHovered()) ore::tooltip(t.newModelTip);
            ImGui::Separator();
            elementsPanel();
        }
        ImGui::End();
        if (ImGui::Begin(title(t.mmUv, kMmUv).c_str(), nullptr, still)) {
            if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) area = Elements;
            uvPanel();
        }
        ImGui::End();
    }

    // A face's picture, through the model's texture variables.
    std::string faceTexture(Json const& face) const {
        std::string v = face.is_object() ? face.value("texture", std::string{}) : std::string{};
        for (int guard = 0; guard < 8 && v.starts_with("#"); ++guard) {
            auto const t = editJson.find("textures");
            if (t == editJson.end() || !t->is_object() || !t->contains(v.substr(1)) || !(*t)[v.substr(1)].is_string()) return {};
            v = (*t)[v.substr(1)].get<std::string>();
        }
        return v.empty() ? v : normalName(v);
    }
    // The area a face shows when it has no "uv": the box seen from that side (down, up, north, south, west, east).
    static std::array<float, 4> autoUv(Json const& el, int fi) {
        auto const  f = vec3(el.value("from", Json())), t = vec3(el.value("to", Json()));
        float const autos[6][4] = {{f[0], 16 - t[2], t[0], 16 - f[2]}, {f[0], f[2], t[0], t[2]}, {16 - t[0], 16 - t[1], 16 - f[0], 16 - f[1]},
                                   {f[0], 16 - t[1], t[0], 16 - f[1]}, {f[2], 16 - t[1], t[2], 16 - f[1]}, {16 - t[2], 16 - t[1], 16 - f[2], 16 - f[1]}};
        return {autos[fi][0], autos[fi][1], autos[fi][2], autos[fi][3]};
    }
    static std::array<float, 4> faceUv(Json const& el, int fi, Json const& face) {
        if (face.contains("uv") && face["uv"].is_array() && face["uv"].size() == 4 && face["uv"][0].is_number())
            return {face["uv"][0].get<float>(), face["uv"][1].get<float>(), face["uv"][2].get<float>(), face["uv"][3].get<float>()};
        return autoUv(el, fi);
    }

    // The UV editor: the chosen face's area of its picture, moved and sized by dragging.
    void uvPanel() {
        auto&              t        = T();
        static char const* names[6] = {"down", "up", "north", "south", "west", "east"};
        auto*              ps       = parts();
        if (!editOwn || !ps || selPart < 0 || selPart >= int(ps->size())) return ore::textWrapped(t.uvPick, ore::color::TextDim);
        Json& el = (*ps)[size_t(selPart)];
        if (!el.contains("faces") || !el["faces"].is_object()) el["faces"] = Json::object();
        // The picture on the left, as big as the panel allows; the controls beside it.
        ImVec2 const full = ImGui::GetContentRegionAvail();
        float const  S    = std::max(std::min(full.y - ore::s(4), full.x * 0.5f), 32.f);
        ImVec2 const p0   = ImGui::GetCursorScreenPos();
        float const  side = std::max(full.x - S - ore::s(14), ore::s(120));
        ImGui::SetCursorScreenPos({p0.x + S + ore::s(14), p0.y});
        ImGui::BeginGroup();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + side);
        struct GroupEnd {
            ~GroupEnd() { ImGui::PopTextWrapPos(), ImGui::EndGroup(); }
        } groupEnd;
        // Which face.
        std::string_view const all = t.uvFaceNames;
        std::array<std::string, 6> labels;
        for (size_t i = 0, from = 0; i < 6; ++i) {
            size_t const bar = all.find('|', from);
            labels[i]        = std::string(all.substr(from, bar == std::string_view::npos ? std::string_view::npos : bar - from));
            from             = bar == std::string_view::npos ? all.size() : bar + 1;
        }
        for (int i = 0; i < 6; ++i) {
            if (i % 3) ImGui::SameLine(0, ore::s(4));
            bool const has = el["faces"].contains(names[i]);
            std::string const id = labels[size_t(i)] + "##uvf" + std::to_string(i);
            fonts::note(id);
            if (ore::button(id.c_str(), labels[size_t(i)].c_str(), uvFace == i ? ore::Variant::Primary : has ? ore::Variant::Dark : ore::Variant::Secondary))
                uvFace = i, uvDrag = 0;
        }
        if (!el["faces"].contains(names[uvFace])) return ore::textWrapped(t.uvNoFace, ore::color::TextDim);
        Json&             face = el["faces"][names[uvFace]];
        std::string const tex  = faceTexture(face);
        java::Image const* img = tex.empty() ? nullptr : &store.get(tex).image;
        if (img && img->empty()) img = nullptr;
        int const   iw = img ? img->width : 16, ih = img ? (img->height > img->width ? img->width : img->height) : 16; // strips: the first frame
        float const su = 16.f / float(std::max(iw, 1)), sv = 16.f / float(std::max(ih, 1));
        auto snapU = [&](float v) { return std::round(v / su) * su; };
        auto snapV = [&](float v) { return std::round(v / sv) * sv; };
        auto round = [](float v) { return std::round(v * 1000.f) / 1000.f; };
        std::array<float, 4> uv = faceUv(el, uvFace, face);
        auto setUv = [&](std::array<float, 4> const& n, bool once) {
            if (n == uv) return;
            if (!once || !uvPushed) pushPartUndo();
            if (once) uvPushed = true;
            face["uv"] = {round(n[0]), round(n[1]), round(n[2]), round(n[3])};
            uv         = n;
            partsChanged();
        };
        // Numbers, the turn and the automatic area.
        ImGui::SetNextItemWidth(std::min(ore::s(260), side));
        std::array<float, 4> num = uv;
        if (ImGui::DragFloat4("##uvnum", num.data(), su * 0.25f, 0.f, 16.f, "%.3g")) setUv(num, true);
        if (ImGui::IsItemDeactivated()) uvPushed = false;
        ore::text(t.uvRotation, ore::color::TextDim);
        int const rot = face.value("rotation", 0);
        for (int r : {0, 90, 180, 270}) {
            ImGui::SameLine(0, ore::s(4));
            std::string const id = std::to_string(r) + "##uvr" + std::to_string(r);
            if (ore::button(id.c_str(), std::to_string(r).c_str(), rot == r ? ore::Variant::Primary : ore::Variant::Dark)) {
                pushPartUndo();
                if (r) face["rotation"] = r;
                else face.erase("rotation");
                partsChanged();
            }
        }
        if (ore::button("##uvauto", t.uvAuto, ore::Variant::Dark, {0, 0}, !face.contains("uv"))) {
            pushPartUndo();
            face.erase("uv");
            partsChanged();
            uv = faceUv(el, uvFace, face);
        }
        if (ImGui::IsItemHovered()) ore::tooltip(t.uvAutoTip);
        ore::textWrapped(tex.empty() ? "-" : tex.c_str(), ore::color::Text);
        hintMark(t.uvHint, true, "uv");

        // The picture, 0..16 across, with every face that uses it.
        auto* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p0, {p0.x + S, p0.y + S}, ore::color::Inset);
        if (img) {
            float const v = img->height > img->width ? float(img->width) / float(img->height) : 1.f;
            Preview3D::pixelArt(dl, true);
            dl->AddImage(preview.texture(img), p0, {p0.x + S, p0.y + S}, {0, 0}, {1, v});
            Preview3D::pixelArt(dl, false);
        }
        if (S / float(std::max(iw, 1)) >= 6.f) // the pixel grid when pixels are big enough
            for (int k = 1; k < std::max(iw, ih); ++k) {
                if (k < iw) dl->AddLine({p0.x + S * float(k) / float(iw), p0.y}, {p0.x + S * float(k) / float(iw), p0.y + S}, IM_COL32(255, 255, 255, 22));
                if (k < ih) dl->AddLine({p0.x, p0.y + S * float(k) / float(ih)}, {p0.x + S, p0.y + S * float(k) / float(ih)}, IM_COL32(255, 255, 255, 22));
            }
        auto box = [&](std::array<float, 4> const& u) {
            return std::pair<ImVec2, ImVec2>{{p0.x + std::min(u[0], u[2]) / 16 * S, p0.y + std::min(u[1], u[3]) / 16 * S},
                                             {p0.x + std::max(u[0], u[2]) / 16 * S, p0.y + std::max(u[1], u[3]) / 16 * S}};
        };
        int hitFace = -1;
        ImVec2 const mouse = ImGui::GetIO().MousePos;
        for (size_t pi = 0; pi < ps->size(); ++pi) {
            Json const& e = (*ps)[pi];
            if (!e.contains("faces") || !e["faces"].is_object()) continue;
            for (int fi = 0; fi < 6; ++fi) {
                if (!e["faces"].contains(names[fi]) || (int(pi) == selPart && fi == uvFace)) continue;
                Json const& f = e["faces"][names[fi]];
                if (faceTexture(f) != tex) continue;
                auto const [a, b] = box(faceUv(e, fi, f));
                bool const mine   = int(pi) == selPart;
                dl->AddRect(a, b, mine ? IM_COL32(120, 170, 255, 170) : IM_COL32(255, 255, 255, 60), 0, 0, mine ? 1.5f : 1.f);
                if (mine && mouse.x >= a.x && mouse.x <= b.x && mouse.y >= a.y && mouse.y <= b.y) hitFace = fi;
            }
        }
        auto const [a, b] = box(uv);
        dl->AddRectFilled(a, b, IM_COL32(255, 210, 60, 40));
        dl->AddRect(a, b, ore::color::Yellow, 0, 0, 2);
        float const grip = ore::s(7);
        dl->AddRectFilled({b.x - grip, b.y - grip}, {b.x + 1, b.y + 1}, ore::color::Yellow);

        ImVec2 const back = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(p0);
        ImGui::InvisibleButton("##uvcanvas", {S, S});
        if (ImGui::IsItemActivated()) {
            bool const onGrip = mouse.x >= b.x - grip * 1.6f && mouse.x <= b.x + grip && mouse.y >= b.y - grip * 1.6f && mouse.y <= b.y + grip;
            bool const inside = mouse.x >= a.x && mouse.x <= b.x && mouse.y >= a.y && mouse.y <= b.y;
            if (!onGrip && !inside && hitFace >= 0) { // another face of this part: show it and move it
                uvFace = hitFace;
                uv     = faceUv(el, uvFace, el["faces"][names[uvFace]]);
            }
            uvDrag      = onGrip ? 2 : inside || hitFace >= 0 ? 1 : 0;
            uvDragFrom  = mouse;
            uvDragStart = uv;
            uvPushed    = false;
        }
        if (uvDrag && ImGui::IsItemActive() && el["faces"].contains(names[uvFace])) {
            Json&       f  = el["faces"][names[uvFace]];
            float const dx = snapU((mouse.x - uvDragFrom.x) / S * 16), dy = snapV((mouse.y - uvDragFrom.y) / S * 16);
            std::array<float, 4> n = uvDragStart;
            if (uvDrag == 1) {
                float const w = std::abs(n[2] - n[0]), h = std::abs(n[3] - n[1]);
                float const lx = std::min(n[0], n[2]), ly = std::min(n[1], n[3]);
                float const mx = std::clamp(dx, -lx, 16 - w - lx), my = std::clamp(dy, -ly, 16 - h - ly); // stays on the picture
                n[0] += mx, n[2] += mx, n[1] += my, n[3] += my;
            } else {
                n[2] = std::clamp(snapU(n[2] + dx), 0.f, 16.f), n[3] = std::clamp(snapV(n[3] + dy), 0.f, 16.f);
                if (n[2] == n[0] || n[3] == n[1]) n = uv; // never an empty area
            }
            Json& keep = face;
            (void)keep;
            if (n != faceUv(el, uvFace, f)) {
                if (!uvPushed) pushPartUndo(), uvPushed = true;
                f["uv"] = {round(n[0]), round(n[1]), round(n[2]), round(n[3])};
                partsChanged();
            }
        }
        if (ImGui::IsItemDeactivated()) uvDrag = 0, uvPushed = false;
        ImGui::SetCursorScreenPos(back);
    }

    // A new model of one cube, given to the shown block state, ready for parts.
    void newBlankModel() {
        if (!editable()) return;
        std::string base = javaBlock.empty() ? std::string("custom") : javaBlock;
        if (auto const c = base.find(':'); c != std::string::npos) base = base.substr(c + 1);
        std::string name = std::format("block/{}_model", base);
        for (int k = 2; fs::exists(modelPath(name)) || std::find(packModels.begin(), packModels.end(), name) != packModels.end(); ++k)
            name = std::format("block/{}_model{}", base, k);
        std::string tex = !focusTexture.empty() ? focusTexture : painter.isOpen() ? painter.name() : std::string("block/stone");
        if (tex.starts_with("bedrock:")) tex = "block/stone";
        if (tex.find(':') == std::string::npos) tex = "minecraft:" + tex;
        Json faces = Json::object();
        for (char const* f : {"down", "up", "north", "south", "west", "east"}) faces[f] = {{"texture", "#all"}};
        Json const model = {{"textures", {{"particle", "#all"}, {"all", tex}}},
                            {"elements", Json::array({{{"from", {0, 0, 0}}, {"to", {16, 16, 16}}, {"faces", faces}}})}};
        if (!writeFile(modelPath(name), model.dump(2))) return;
        watcher.rebase();
        rescanPack();
        if (bs && !javaBlock.empty()) useModel(name);
        startEditing(name);
        selPart = 0;
        uvFace  = 1;
        focusRequests.clear();
        setMessage(tr(T().newModelDone, name), false);
    }

    // ---- connected textures mode ----
#include "CtmMode.inc"
    // ---- item icons mode ----
#include "CitMode.inc"
    // ---- what the linked game sends back ----
#include "GamePanel.inc"

#include "WebDialog.inc"

    // ---- light mode: shader maps (labPBR "_n" normal, "_s" specular) and the lit view ----

    static constexpr char const* kLmBlocks = "###lm_blocks", *kLmTextures = "###lm_textures", *kLmView = "###lm_view", *kLmPbr = "###lm_pbr";
    void buildLightLayout(ImGuiID dock, ImVec2 size) {
        ImGui::DockBuilderRemoveNode(dock);
        ImGui::DockBuilderAddNode(dock, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dock, size);
        ImGuiID       centre = dock;
        ImGuiID const left   = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Left, 0.20f, nullptr, &centre);
        ImGuiID const right  = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Right, 0.32f, nullptr, &centre);
        ImGui::DockBuilderDockWindow(kLmBlocks, left);
        ImGui::DockBuilderDockWindow(kLmTextures, left);
        ImGui::DockBuilderDockWindow(kLmView, centre);
        ImGui::DockBuilderDockWindow(kLmPbr, right);
        ImGui::DockBuilderFinish(dock);
    }

    void lightPanels() {
        auto& t = T();
        focusRequests.clear();
        auto title = [](char const* name, char const* id) {
            fonts::note(name);
            return std::string(name) + id;
        };
        // What the maps are for: the face last clicked in the view, or the picture last chosen in the list.
        if (picked != pbrLastPick) {
            pbrLastPick = picked;
            if (picked >= 0 && size_t(picked) < drawn.textures.size()) pbrTex = drawn.textures[size_t(picked)], pbrLoaded.clear();
        }
        if (focusTexture != pbrLastFocus) {
            pbrLastFocus = focusTexture;
            if (!focusTexture.empty()) pbrTex = focusTexture, pbrLoaded.clear();
        }
        if (ImGui::Begin(title(panelName(Blocks), kLmBlocks).c_str())) blocksTab();
        ImGui::End();
        if (ImGui::Begin(title(panelName(Textures), kLmTextures).c_str())) texturesTab();
        ImGui::End();
        if (ImGui::Begin(title(t.preview, kLmView).c_str(), nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) area = Preview;
            if (tool == 2) tool = 0;
            previewPanel();
        }
        ImGui::End();
        if (ImGui::Begin(title(t.pbrPanel, kLmPbr).c_str())) pbrPanel();
        ImGui::End();
    }

    // The maps of every picture on view, for the lit view.
    std::map<java::Image const*, std::pair<java::Image const*, java::Image const*>> pbrMaps() {
        std::map<java::Image const*, std::pair<java::Image const*, java::Image const*>> maps;
        for (size_t i = 0; i < drawn.quads.size() && i < drawn.textures.size(); ++i) {
            java::Image const* img = drawn.quads[i].tex;
            std::string const& n   = drawn.textures[i];
            if (!img || maps.contains(img) || n.empty() || n.starts_with("bedrock:")) continue;
            java::Image const& nm = store.get(n + "_n").image;
            java::Image const& sp = store.get(n + "_s").image;
            if (nm.empty() && sp.empty()) continue;
            maps[img] = {nm.empty() ? nullptr : &nm, sp.empty() ? nullptr : &sp};
        }
        return maps;
    }

    // A map of the picture, made (flat, rough, unlit) when it has none yet; nullptr if it cannot have one.
    java::Image* pbrMap(std::string const& tex, bool normal) {
        if (tex.empty() || tex.starts_with("bedrock:") || !editable()) return nullptr;
        java::Image const& colour = store.get(tex).image;
        if (colour.empty()) return nullptr;
        std::string const name = tex + (normal ? "_n" : "_s");
        java::Image*      img  = store.edit(name);
        if (!img) return nullptr;
        if (img->empty()) {
            java::Image fresh;
            fresh.width  = colour.width;
            fresh.height = colour.height;
            fresh.pixels.assign(size_t(colour.width) * size_t(colour.height), normal ? 0xFFFF8080u : 0xFF000A00u);
            store.put(name, std::move(fresh), TextureStore::New);
            img = store.edit(name);
        }
        return img;
    }
    // Which pixels a change reaches: all, or those brighter than the threshold.
    bool pbrInMask(java::Image const& colour, java::Image const& map, int x, int y) const {
        if (pbrMask == 0) return true;
        uint32_t const c = colour.at(x * colour.width / map.width, y * colour.height / map.height);
        if ((c >> 24) < 8) return false;
        float const lum = (0.299f * float(c & 0xFF) + 0.587f * float((c >> 8) & 0xFF) + 0.114f * float((c >> 16) & 0xFF)) / 255.f;
        return pbrMask == 1 ? lum >= pbrThreshold : lum < pbrThreshold;
    }
    void pbrBegin(std::initializer_list<bool> which) {
        std::vector<PbrStep> step;
        for (bool normal : which) {
            std::string const name = pbrTex + (normal ? "_n" : "_s");
            step.push_back({name, store.get(name).image, fs::exists(texturePath(pack->folder, name))});
        }
        pbrUndo.push_back(std::move(step));
        if (pbrUndo.size() > 60) pbrUndo.erase(pbrUndo.begin());
    }
    void pbrSave(std::string const& name) {
        java::Image* img = store.edit(name);
        if (!img || img->empty() || !writeFile(texturePath(pack->folder, name), java::encodePng(*img))) return setMessage(T().exportFailed, true);
        watcher.rebase();
        store.setSource(name, TextureStore::Pack);
        preview.refresh(img);
        pbrViewDirty = true;
        scheduleRebake();
    }
    void pbrUndoLast() {
        if (pbrUndo.empty()) return;
        for (auto& s : pbrUndo.back()) {
            fs::path const file = texturePath(pack->folder, s.name);
            std::error_code ec;
            if (s.existed && !s.before.empty()) {
                store.put(s.name, s.before, TextureStore::Pack);
                writeFile(file, java::encodePng(s.before));
            } else {
                fs::remove(file, ec);
                store.forget(s.name);
            }
            if (java::Image* img = store.edit(s.name)) preview.refresh(img);
        }
        pbrUndo.pop_back();
        watcher.rebase();
        pbrLoaded.clear();
        pbrViewDirty = true;
        scheduleRebake();
    }
    // The sliders show the map's values (the average over the pixels a change would reach).
    void pbrRead() {
        pbrLoaded = pbrTex;
        java::Image const& colour = store.get(pbrTex).image;
        java::Image const& sp     = store.get(pbrTex + "_s").image;
        pbrMetalV = 0, pbrRoughV = 1, pbrEmitV = 0;
        if (sp.empty() || colour.empty()) return;
        double metal = 0, rough = 0, emit = 0;
        int    n     = 0;
        for (int y = 0; y < sp.height; ++y)
            for (int x = 0; x < sp.width; ++x) {
                if (!pbrInMask(colour, sp, x, y)) continue;
                uint32_t const p = sp.at(x, y);
                float const    sm = float(p & 0xFF) / 255.f;
                metal += ((p >> 8) & 0xFF) >= 230 ? 1 : 0;
                rough += (1 - sm) * (1 - sm);
                emit += (p >> 24) == 255 ? 0 : float(p >> 24) / 254.f;
                ++n;
            }
        if (!n) return;
        pbrMetalV = metal / n > 0.5 ? 1.f : 0.f, pbrRoughV = float(rough / n), pbrEmitV = float(emit / n);
    }
    // One value of the specular map on the reached pixels: 0 metal, 1 roughness, 2 emission.
    void pbrApply(int what) {
        java::Image* sp = pbrMap(pbrTex, false);
        if (!sp) return;
        java::Image const& colour = store.get(pbrTex).image;
        for (int y = 0; y < sp->height; ++y)
            for (int x = 0; x < sp->width; ++x) {
                if (!pbrInMask(colour, *sp, x, y)) continue;
                uint32_t& p = sp->pixels[size_t(y) * size_t(sp->width) + size_t(x)];
                if (what == 0) p = (p & 0xFFFF00FFu) | (uint32_t(pbrMetalV > 0.5f ? 255 : 10) << 8);
                else if (what == 1) p = (p & 0xFFFFFF00u) | uint32_t(std::lround((1.f - std::sqrt(std::clamp(pbrRoughV, 0.f, 1.f))) * 255.f));
                else p = (p & 0x00FFFFFFu) | (uint32_t(pbrEmitV <= 0.001f ? 255 : std::lround(std::clamp(pbrEmitV, 0.f, 1.f) * 254.f)) << 24);
            }
        preview.refresh(sp);
        pbrViewDirty = true;
    }
    // Bumps from the picture's brightness (each frame of a strip on its own, wrapping like a tile).
    void pbrMakeNormal() {
        java::Image* nm = pbrMap(pbrTex, true);
        if (!nm) return;
        java::Image const& colour = store.get(pbrTex).image;
        int const          w = nm->width, fh = nm->height > nm->width ? nm->width : nm->height;
        auto height = [&](int x, int y) {
            uint32_t const c = colour.at(x * colour.width / w, y * colour.height / nm->height);
            return (c >> 24) < 8 ? 0.f : (0.299f * float(c & 0xFF) + 0.587f * float((c >> 8) & 0xFF) + 0.114f * float((c >> 16) & 0xFF)) / 255.f;
        };
        java::Image out = *nm;
        for (int y = 0; y < nm->height; ++y)
            for (int x = 0; x < w; ++x) {
                int const   top = y / fh * fh;
                float const dx  = (height((x + 1) % w, y) - height((x + w - 1) % w, y)) * pbrNormalStrength;
                float const dy  = (height(x, top + (y - top + 1) % fh) - height(x, top + (y - top + fh - 1) % fh)) * pbrNormalStrength;
                float       nx = -dx, ny = dy, nz = 1;
                float const l  = std::sqrt(nx * nx + ny * ny + nz * nz);
                nx /= l, ny /= l;
                auto ch = [](float v) { return uint32_t(std::clamp(std::lround((v * 0.5f + 0.5f) * 255.f), 0l, 255l)); };
                out.pixels[size_t(y) * size_t(w) + size_t(x)] = ch(nx) | (ch(ny) << 8) | (nm->at(x, y) & 0xFFFF0000u);
            }
        *nm = std::move(out);
        preview.refresh(nm);
    }
    // Grey pictures of the specular map's channels: metal, emission, roughness.
    void pbrViews() {
        if (!pbrViewDirty && pbrViewsOf == pbrTex) return;
        pbrViewDirty = false, pbrViewsOf = pbrTex;
        java::Image const& sp = store.get(pbrTex + "_s").image;
        for (int k = 0; k < 3; ++k) {
            java::Image& v = pbrView[size_t(k)];
            preview.refresh(&v);
            v.width = sp.width, v.height = sp.height;
            v.pixels.assign(sp.pixels.size(), 0);
            for (size_t i = 0; i < sp.pixels.size(); ++i) {
                uint32_t const p = sp.pixels[i];
                uint32_t       g = 0;
                if (k == 0) g = ((p >> 8) & 0xFF) >= 230 ? 255 : 0;
                else if (k == 1) g = (p >> 24) == 255 ? 0 : (p >> 24) * 255 / 254;
                else g = 255 - (p & 0xFF);
                v.pixels[i] = 0xFF000000u | g | (g << 8) | (g << 16);
            }
        }
    }
    void pbrImport() {
        if (auto dirs = pickPaths(window, Pick::Folder); !dirs.empty()) pbrImportFrom(dirs.front());
    }
    void pbrImportFrom(fs::path const& root) {
        if (!editable()) return;
        std::vector<fs::path> const dirs{root};
        int             copied = 0, kept = 0;
        std::error_code ec;
        for (auto it = fs::recursive_directory_iterator(dirs.front(), fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator();
             it.increment(ec)) {
            if (ec) break;
            if (!it->is_regular_file(ec)) continue;
            std::string const file = u8(it->path().filename());
            if (!file.ends_with("_n.png") && !file.ends_with("_s.png")) continue;
            // assets/minecraft/textures/<name>.png
            std::string const rel = u8(it->path().lexically_relative(dirs.front()));
            auto const        at  = rel.find("assets/minecraft/textures/");
            if (at == std::string::npos) continue;
            std::string const name = rel.substr(at + 26, rel.size() - at - 26 - 4);
            fs::path const    to   = texturePath(pack->folder, name);
            if (fs::exists(to)) {
                ++kept;
                continue;
            }
            fs::create_directories(to.parent_path(), ec);
            if (fs::copy_file(it->path(), to, ec)) ++copied, store.forget(name);
        }
        if (!copied) return setMessage(kept ? tr(T().pbrImportKept, kept) : std::string(T().pbrImportNone), !kept, kept > 0);
        watcher.rebase();
        rescanPack();
        viewDirty = true, pbrLoaded.clear(), pbrViewDirty = true;
        scheduleRebake();
        setMessage(kept ? tr(T().pbrImportedKept, copied, kept) : tr(T().pbrImported, copied), false);
    }

    void pbrPanel() {
        auto& t = T();
        ImGui::PushTextWrapPos(0);
        SideBySide cols("##pbrcols");
        // The light.
        ore::text(t.pbrSun, ore::color::Text, fonts::bold());
        hintMark(t.lightDragHint, true, "light");
        float const lw = ImGui::GetContentRegionAvail().x;
        ImGui::SetNextItemWidth(lw);
        int const hh = int(dayTime), mm = int((dayTime - float(hh)) * 60.f);
        ImGui::SliderFloat("##dayTime", &dayTime, 0.f, 23.99f, tr(t.lightTime, std::format("{:02}:{:02}", hh, mm)).c_str());
        {
            struct P {
                char const* n;
                float       h;
            } const ps[4] = {{t.lightSunrise, 6.3f}, {t.lightNoon, 12.f}, {t.lightSunset, 17.7f}, {t.lightMidnight, 0.f}};
            float const bw = (lw - ImGui::GetStyle().ItemSpacing.x * 3) / 4;
            for (int i = 0; i < 4; ++i) {
                if (i) ImGui::SameLine();
                if (ore::button(std::format("##tp{}", i).c_str(), ps[i].n, ore::Variant::Secondary, {bw, 0})) dayTime = ps[i].h;
            }
        }
        float yawDeg = sunYaw * 57.29578f;
        ImGui::SetNextItemWidth(lw);
        if (ImGui::SliderFloat("##sunYaw", &yawDeg, -180.f, 180.f, tr(t.lightAzimuth, "%.0f°").c_str())) sunYaw = yawDeg / 57.29578f;
        ImGui::SetNextItemWidth(lw);
        ImGui::SliderFloat("##sunPower", &sunPower, 0.2f, 3.f, tr(t.pbrSunPower, "%.1f").c_str());
        ImGui::TextUnformatted(t.lightWeather);
        ImGui::SameLine();
        ImGui::RadioButton(t.lightClear, &weather, 0);
        ImGui::SameLine();
        ImGui::RadioButton(t.lightRain, &weather, 1);
        ImGui::SameLine();
        ImGui::RadioButton(t.lightThunder, &weather, 2);
        ImGui::Separator();
        ore::text(t.lightLamps, ore::color::Text, fonts::bold());
        float const pw = ImGui::CalcTextSize(t.lightPlace).x + ImGui::GetStyle().FramePadding.x * 2 + ore::s(8);
        ImGui::SetNextItemWidth(std::max(lw - pw - ImGui::GetStyle().ItemSpacing.x, ore::s(80)));
        if (ImGui::BeginCombo("##lampKind", lampName(lampKind))) {
            for (int k = 0; k < kLampCount; ++k)
                if (ImGui::Selectable(lampName(k), k == lampKind)) lampKind = k;
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (ore::button("##lampPlace", t.lightPlace, ore::Variant::Secondary, {pw, 0}, lamps.size() >= 4)) {
            float const off = float(lamps.size()) * 0.35f;
            lamps.push_back({lampKind, lampLevel, {-1.1f, 0.1f + off, -off}});
        }
        if (lampKind == 0) {
            ImGui::SetNextItemWidth(lw);
            ImGui::SliderInt("##lampLevel", &lampLevel, 0, 15, tr(t.lampLevel, "%d").c_str());
        }
        if (lamps.empty()) ore::text(t.lightNoLamps, ore::color::TextDim);
        for (size_t i = 0; i < lamps.size(); ++i) {
            ImGui::PushID(int(i));
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(std::format("{}. {}", i + 1, lampName(lamps[i].kind)).c_str());
            if (lamps[i].kind == 0) {
                ImGui::SameLine();
                ImGui::SetNextItemWidth(std::max(lw - ImGui::GetCursorPosX() - ore::s(40), ore::s(60)));
                ImGui::SliderInt("##lv", &lamps[i].level, 0, 15, tr(t.lampLevel, "%d").c_str());
            }
            ImGui::SameLine(std::max(lw - ore::s(28), ore::s(120)));
            if (ImGui::SmallButton("×")) {
                lamps.erase(lamps.begin() + long(i));
                ImGui::PopID();
                break;
            }
            ImGui::PopID();
        }
        ImGui::Separator();
        if (ore::button("##pbrImport", t.pbrImport, ore::Variant::Secondary, {lw, 0}, !editable())) pbrImport();
        if (ImGui::IsItemHovered()) ore::tooltip(t.pbrImportTip);
        cols.next();
        if (pbrTex.empty()) {
            ore::textWrapped(t.pbrPick, ore::color::TextDim);
            ImGui::PopTextWrapPos();
            return;
        }
        ore::text(tr(t.pbrFor, pbrTex).c_str(), ore::color::Text, fonts::bold());
        if (pbrTex.starts_with("bedrock:") || !editable()) {
            ore::textWrapped(pbrTex.starts_with("bedrock:") ? t.pbrBedrock : t.needFolderPack, ore::color::Yellow);
            ImGui::PopTextWrapPos();
            return;
        }
        java::Image const& colour = store.get(pbrTex).image;
        java::Image const& nm     = store.get(pbrTex + "_n").image;
        java::Image const& sp     = store.get(pbrTex + "_s").image;
        if (nm.empty() && sp.empty()) ore::textWrapped(t.pbrNone, ore::color::TextDim);
        // The pictures: colour, normal, metal, emission, roughness.
        pbrViews();
        {
            std::string_view const names = t.pbrMaps;
            float const            th    = std::min(ore::s(56), (lw - ore::s(4) * 4) / 5);
            java::Image const*     pics[5] = {&colour, &nm, &pbrView[0], &pbrView[1], &pbrView[2]};
            size_t                 from    = 0;
            for (int i = 0; i < 5; ++i) {
                if (i) ImGui::SameLine(0, ore::s(4));
                size_t const bar   = names.find('|', from);
                std::string  label = std::string(names.substr(from, bar == std::string_view::npos ? std::string_view::npos : bar - from));
                from               = bar == std::string_view::npos ? names.size() : bar + 1;
                ImGui::BeginGroup();
                if (pics[i]->empty()) { // none yet
                    ImVec2 const p0 = ImGui::GetCursorScreenPos();
                    ImGui::GetWindowDrawList()->AddRectFilled(p0, {p0.x + th, p0.y + th}, ore::color::Inset);
                    ImVec2 const ds = ImGui::CalcTextSize("-");
                    ImGui::GetWindowDrawList()->AddText({p0.x + (th - ds.x) / 2, p0.y + (th - ds.y) / 2}, ore::color::TextDim, "-");
                    ImGui::Dummy({th, th});
                } else image(pics[i], th);
                fonts::note(label);
                ore::text(label.c_str(), ore::color::TextDim);
                ImGui::EndGroup();
            }
        }
        if (pbrLoaded != pbrTex) pbrRead();
        ImGui::Separator();
        // Which pixels.
        ore::text(t.pbrApplyTo, ore::color::TextDim);
        int mask = pbrMask;
        ImGui::RadioButton(t.pbrAll, &mask, 0);
        ImGui::SameLine(), ImGui::RadioButton(t.pbrBright, &mask, 1);
        ImGui::SameLine(), ImGui::RadioButton(t.pbrDark, &mask, 2);
        if (mask != pbrMask) pbrMask = mask, pbrLoaded.clear();
        if (pbrMask) {
            ImGui::SetNextItemWidth(lw);
            if (ImGui::SliderFloat("##thr", &pbrThreshold, 0.f, 1.f, tr(t.pbrThreshold, "%.2f").c_str())) pbrLoaded = pbrTex; // keep the values shown
            if (ImGui::IsItemDeactivatedAfterEdit()) pbrLoaded.clear();
        }
        // Metal / roughness / emission.
        int metal = pbrMetalV > 0.5f ? 1 : 0;
        if (ImGui::RadioButton(t.pbrNonMetal, &metal, 0) && pbrMetalV > 0.5f) pbrBegin({false}), pbrMetalV = 0, pbrApply(0), pbrSave(pbrTex + "_s");
        ImGui::SameLine();
        if (ImGui::RadioButton(t.pbrMetal, &metal, 1) && pbrMetalV <= 0.5f) pbrBegin({false}), pbrMetalV = 1, pbrApply(0), pbrSave(pbrTex + "_s");
        auto slider = [&](char const* id, char const* label, float& v, int what) {
            ImGui::SetNextItemWidth(lw);
            bool const changed = ImGui::SliderFloat(id, &v, 0.f, 1.f, tr(label, "%.2f").c_str());
            if (ImGui::IsItemActivated()) pbrBegin({false});
            if (changed) pbrApply(what);
            if (ImGui::IsItemDeactivatedAfterEdit()) pbrSave(pbrTex + "_s");
        };
        slider("##rough", t.pbrRough, pbrRoughV, 1);
        slider("##emit", t.pbrEmissive, pbrEmitV, 2);
        cols.next();
        // Bumps.
        ore::text(t.pbrNormal, ore::color::Text, fonts::bold());
        ImGui::SetNextItemWidth(lw);
        ImGui::SliderFloat("##nstr", &pbrNormalStrength, 0.2f, 8.f, tr(t.pbrNormalStrength, "%.1f").c_str());
        float const half = (lw - ImGui::GetStyle().ItemSpacing.x) / 2;
        if (ore::button("##nmake", t.pbrNormalMake, ore::Variant::Primary, {half, 0})) pbrBegin({true}), pbrMakeNormal(), pbrSave(pbrTex + "_n");
        ImGui::SameLine();
        if (ore::button("##nflat", t.pbrNormalFlat, ore::Variant::Dark, {half, 0}, nm.empty())) {
            pbrBegin({true});
            if (java::Image* n = pbrMap(pbrTex, true)) std::fill(n->pixels.begin(), n->pixels.end(), 0xFFFF8080u);
            pbrSave(pbrTex + "_n");
        }
        ImGui::Separator();
        // More.
        if (ore::button("##pbrUndo", t.undo, ore::Variant::Dark, {half, 0}, pbrUndo.empty())) pbrUndoLast();
        ImGui::SameLine();
        if (ore::button("##pbrDel", t.pbrDelete, ore::Variant::Destructive, {half, 0}, nm.empty() && sp.empty())) {
            pbrBegin({true, false});
            std::error_code ec;
            for (char const* end : {"_n", "_s"}) {
                fs::remove(texturePath(pack->folder, pbrTex + end), ec);
                if (java::Image* img = store.edit(pbrTex + end)) preview.refresh(img);
                store.forget(pbrTex + end);
            }
            watcher.rebase();
            pbrLoaded.clear(), pbrViewDirty = true;
            scheduleRebake();
        }
        auto paintMap = [&](char const* id, char const* label, bool normal) {
            if (ore::button(id, label, ore::Variant::Dark, {half, 0}, normal ? nm.empty() : sp.empty())) {
                std::string const name = pbrTex + (normal ? "_n" : "_s");
                setMode(2);
                openPainter(name);
            }
        };
        paintMap("##paintN", t.pbrPaintN, true);
        ImGui::SameLine();
        paintMap("##paintS", t.pbrPaintS, false);
        ImGui::Spacing();
        hintMark(t.pbrHint, false, "light");
        ImGui::PopTextWrapPos();
    }

    // Behind another tab? Such a panel is made without a close button, whose room its name then has.
    static bool behindTab(char const* name) {
        ImGuiWindow const* w = ImGui::FindWindowByName(name);
        return w && w->DockIsActive && !w->DockTabIsVisible;
    }

    void panels() {
        if (paintMode) return paintPanels();
        if (modelMode) return modelPanels();
        if (lightMode) return lightPanels();
        if (ctmMode) return ctmPanels();
        if (citMode) return citPanels();
        settings.panels[Preview] = true; // older settings may have it off
        for (int p = 0; p < PanelCount; ++p) {
            if (!settings.panels[size_t(p)]) continue;
            if (p == Canvas && !painter.isOpen()) continue; // its space goes to the 3D view until a texture is painted
            if (p == Code && codePath.empty()) continue;      // likewise until a JSON file is opened
            if (p == Files) continue;                         // its files are in the blocks, models and textures lists
            if (inDrawer(p) && settings.drawerShut) continue; // the drawer is closed: its space goes to the others
            // Panels newer than a saved layout join a neighbour the first time.
            if (p == Files || p == Code || p == Game)
                if (ImGuiWindow* nb = ImGui::FindWindowByName(panelId(p == Files ? Blocks : p == Game ? Check : Preview)); nb && nb->DockId)
                    ImGui::SetNextWindowDockID(nb->DockId, ImGuiCond_FirstUseEver);
            bool             open  = true;
            ImGuiWindowFlags flags = p == Preview || p == Canvas ? ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse : 0;
            // The 3D view is the heart of the editor: it can move anywhere but not be closed.
            bool const       shown = ImGui::Begin(panelTitle(p).c_str(), p == Preview || behindTab(panelTitle(p).c_str()) ? nullptr : &open, flags);
            if (shown) {
                if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) area = p;
                // Work starts (a click in the view or a panel beside it): the lists make room.
                if (settings.drawerAuto && !settings.drawerShut && !inDrawer(p) && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
                    ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows) && !ImGui::GetDragDropPayload())
                    settings.drawerShut = true, saveSettings(settings);
                if (p != Preview) frameBack(p);
                switch (p) {
                case Blocks: blocksTab(); break;
                case Models: modelsTab(); break;
                case Textures: texturesTab(); break;
                case Preview: previewPanel(); break;
                case Canvas: canvasPanel(); break;
                case Details: detailsPane(); break;
                case Paint: {
                    SideBySide cols("##paintcols");
                    auto const save = [&] { savePainter(); };
                    auto const ext  = [&] { openExternal(painter.name()); };
                    painter.toolPanel(save, ext, Painter::PartHeader | Painter::PartTools | Painter::PartActions | Painter::PartKeys);
                    if (painter.isOpen()) {
                        cols.next();
                        painter.toolPanel(save, ext, Painter::PartColors);
                        cols.next();
                        layersPanel();
                        ImGui::Spacing();
                        painter.framesPanel(preview, false);
                    }
                    break;
                }
                case Elements: elementsPanel(); break;
                case Files: break; // (its files are in the lists)
                case Code: codePanel(); break;
                case Game: gamePane(); break;
                default: checkPane();
                }
            }
            ImGui::End();
            if (!open) {
                if (p == Canvas || p == Paint) closePainter(); // closing the painter's panel ends painting
                if (p == Code) codePath.clear();
                settings.panels[size_t(p)] = false;          // (painting again opens it again)
                saveSettings(settings);
            }
        }
        // Each asked-for panel becomes the shown tab of its place; the last one also gets the focus.
        for (int p : focusRequests)
            if (ImGuiWindow* w = ImGui::FindWindowByName(panelId(p)); w && w->DockNode && w->DockNode->TabBar) w->DockNode->TabBar->NextSelectedTabId = w->TabId;
        if (!focusRequests.empty()) ImGui::SetWindowFocus(panelId(focusRequests.back()));
        focusRequests.clear();
    }

    void windowItems() {
        auto& t = T();
        if (paintMode) { // each panel: shown or not, in the layout or in the right drawer
            for (int i = 0; i < kPmCount; ++i) {
                if (!ImGui::BeginMenu(pmName(i))) continue;
                bool shown = i == 4 ? pmFramesWanted() : !((settings.pmHidden >> i) & 1);
                if (ImGui::MenuItem(t.pmShow, nullptr, &shown, i != 4 || (painter.isOpen() && painter.frameCount() <= 1))) {
                    if (i == 4) pmFramesOn = shown, pmFocusFrames = shown;
                    else pmSet(settings.pmHidden, i, !shown);
                }
                bool drawer = pmInDrawer(i);
                if (ImGui::MenuItem(t.pmToDrawer, nullptr, &drawer)) pmSet(settings.pmDrawer, i, drawer), pmDrawerOpen = -1;
                ImGui::EndMenu();
            }
            ImGui::Separator();
            if (ImGui::MenuItem(t.resetLayout)) paintLayoutReset = true, settings.pmHidden = settings.pmDrawer = 0, saveSettings(settings);
            hintMark(t.pmLayoutHint, false, "paint");
            return;
        }
        if (modelMode || lightMode || ctmMode || citMode) {
            if (ImGui::MenuItem(t.resetLayout)) (modelMode ? modelLayoutReset : lightMode ? lightLayoutReset : ctmMode ? ctmLayoutReset : citLayoutReset) = true;
            return;
        }
        auto  column = [&](char const* label, std::initializer_list<int> ps) {
            bool on = false;
            for (int p : ps) on |= settings.panels[size_t(p)];
            if (ImGui::MenuItem(label, nullptr, on)) {
                for (int p : ps) settings.panels[size_t(p)] = !on;
                saveSettings(settings);
            }
        };
        column(t.leftColumn, {Blocks, Models, Textures});
        column(t.rightColumn, {Details, Paint, Check});
        ImGui::Separator();
        for (int p = 0; p < PanelCount; ++p) {
            if (p == Preview || p == Files) continue;
            bool v = settings.panels[size_t(p)];
            if (ImGui::MenuItem(panelName(p), nullptr, &v)) {
                settings.panels[size_t(p)] = v;
                if (v) focusRequests.push_back(p);
                saveSettings(settings);
            }
        }
        ImGui::Separator();
        if (ImGui::MenuItem(t.resetLayout)) {
            settings.panels.fill(true);
            saveSettings(settings);
            layoutReset = true;
        }
        ImGui::Separator();
        hintMark(t.layoutHint, false, "layout");
    }

    // Big drop zones while a panel is dragged: the edge it lands on (left / right / top / bottom of the
    // panel under the mouse) or the middle (a tab beside it), shown with the area it will take.
    struct DockAim {
        ImGuiWindow*   payload = nullptr;
        ImGuiDockNode* node    = nullptr;
        ImGuiDir       dir     = ImGuiDir_None;
    } dockAim;
    void dockGuide() {
        ImGuiContext& g = *ImGui::GetCurrentContext();
        if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && dockAim.payload && dockAim.node && dockAim.node->HostWindow) {
            ImGui::DockContextQueueDock(&g, dockAim.node->HostWindow, dockAim.node, dockAim.payload, dockAim.dir, 0.4f, false);
            dockAim = {};
            return;
        }
        dockAim = {};
        ImGuiWindow* moving = g.MovingWindow ? g.MovingWindow->RootWindowDockTree : nullptr;
        if (!moving || moving->DockIsActive || ImGui::GetIO().KeyShift || !ImGui::IsMouseDown(ImGuiMouseButton_Left)) return;
        // Windows that never dock (the manual, dialogs) move freely, without the drop zones.
        if (moving->Flags & (ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_Popup | ImGuiWindowFlags_Modal | ImGuiWindowFlags_Tooltip)) return;
        ImVec2 const   mouse = ImGui::GetIO().MousePos;
        ImGuiDockNode* node  = nullptr;
        for (ImGuiWindow* w : g.Windows)
            if (w->DockNode && w->DockIsActive && w->Active && !w->Hidden && w->RootWindowDockTree != moving && w->DockNode->IsLeafNode() &&
                w->DockNode->Rect().Contains(mouse))
                node = w->DockNode;
        if (!node) return;
        ImRect const r  = node->Rect();
        float const  fx = (mouse.x - r.Min.x) / std::max(r.GetWidth(), 1.f), fy = (mouse.y - r.Min.y) / std::max(r.GetHeight(), 1.f);
        float const  edge = std::min({fx, 1 - fx, fy, 1 - fy});
        ImGuiDir     dir  = ImGuiDir_None;
        if (edge < 0.28f) dir = edge == fx ? ImGuiDir_Left : edge == 1 - fx ? ImGuiDir_Right : edge == fy ? ImGuiDir_Up : ImGuiDir_Down;
        dockAim = {moving, node, dir};
        // Where it goes.
        ImRect area = r;
        if (dir == ImGuiDir_Left) area.Max.x = r.Min.x + r.GetWidth() * 0.4f;
        if (dir == ImGuiDir_Right) area.Min.x = r.Max.x - r.GetWidth() * 0.4f;
        if (dir == ImGuiDir_Up) area.Max.y = r.Min.y + r.GetHeight() * 0.4f;
        if (dir == ImGuiDir_Down) area.Min.y = r.Max.y - r.GetHeight() * 0.4f;
        auto*       dl = ImGui::GetForegroundDrawList();
        ImU32 const green = ore::color::rgb(0x6CC349, 255);
        dl->AddRect(r.Min, r.Max, ore::color::rgb(0xFFFFFF, 90), 0, 0, ore::s(2));
        dl->AddRectFilled(area.Min, area.Max, ore::color::rgb(0x6CC349, 70));
        dl->AddRect(area.Min, area.Max, green, 0, 0, ore::s(3));
        // An arrow towards the edge (none for the middle) and what will happen.
        auto&        t   = T();
        char const*  say = dir == ImGuiDir_Left ? t.dockLeft : dir == ImGuiDir_Right ? t.dockRight : dir == ImGuiDir_Up ? t.dockUp : dir == ImGuiDir_Down ? t.dockDown : t.dockTab;
        ImVec2 const c   = area.GetCenter();
        if (dir != ImGuiDir_None) {
            ImVec2 const u = dir == ImGuiDir_Left ? ImVec2{-1, 0} : dir == ImGuiDir_Right ? ImVec2{1, 0} : dir == ImGuiDir_Up ? ImVec2{0, -1} : ImVec2{0, 1};
            ImVec2 const n{-u.y, u.x};
            float const  a = ore::s(26);
            ImVec2 const tip{c.x + u.x * a, c.y + u.y * a - ore::s(22)}, base{c.x - u.x * a * 0.2f, c.y - u.y * a * 0.2f - ore::s(22)};
            dl->AddTriangleFilled(tip, {base.x + n.x * a * 0.7f, base.y + n.y * a * 0.7f}, {base.x - n.x * a * 0.7f, base.y - n.y * a * 0.7f}, green);
        }
        fonts::note(say);
        ImVec2 const ts = fonts::bold()->CalcTextSizeA(fonts::bold()->FontSize, FLT_MAX, 0, say);
        ImVec2 const tp{c.x - ts.x / 2, c.y + ore::s(14)};
        dl->AddRectFilled({tp.x - ore::s(10), tp.y - ore::s(5)}, {tp.x + ts.x + ore::s(10), tp.y + ts.y + ore::s(5)}, ore::color::rgb(0x111214, 230), ore::s(4));
        dl->AddText(fonts::bold(), fonts::bold()->FontSize, tp, ore::color::Text, say);
    }

    void pickFace(float x, float y) {
        picked = preview.pick(x, y);
        preview.setHighlight(picked);
        if (picked >= 0) {
            focusTexture.clear();
            if (!lightMode && size_t(picked) < drawn.textures.size()) followPainter(drawn.textures[size_t(picked)]);
            show(Details);
        }
    }

    // ---- right ----

    void flow(char const* label) {
        float const w    = ImGui::CalcTextSize(label).x + ore::s(34);
        float const last = ImGui::GetItemRectMax().x;
        float const end  = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x; // the cell edge inside side-by-side sections
        if (last + ImGui::GetStyle().ItemSpacing.x + w <= end) ImGui::SameLine();
    }

    // One texture: its picture, where it comes from and what can be done with it.
    void textureCard(std::string const& name, float size) {
        auto& t = T();
        ImGui::PushID(name.c_str());
        auto const& e = store.get(name);
        image(e.image.empty() ? nullptr : &e.image, size, &name);
        ImGui::SameLine();
        ImGui::BeginGroup();
        fonts::note(name);
        ore::text(name.c_str(), ore::color::Text, fonts::bold());
        char const* src = inPack(name) || e.source == TextureStore::Pack ? t.inPack
                        : e.source == TextureStore::Jar                  ? t.fromJavaSrc
                        : e.source == TextureStore::Game                 ? t.fromGameSrc
                                                                         : t.missingTextures;
        ore::badge(ImGui::GetWindowDrawList(), ImGui::GetCursorScreenPos(), src, e.source == TextureStore::Pack || inPack(name) ? ore::color::Green : ore::color::Dark);
        ImGui::Dummy({ore::badgeWidth(src), ImGui::GetTextLineHeight() + ore::s(4)});
        if (!e.image.empty()) ore::text(std::format("{}: {}x{}", t.size, e.image.width, e.image.height).c_str(), ore::color::TextDim);
        ImGui::EndGroup();
        if (!name.starts_with("bedrock:")) {
            if (ore::button("##paint", t.paintThis, ore::Variant::Primary)) openPainter(name);
            if (editable()) {
                flow(t.replaceTexture);
                if (ore::button("##repl", t.replaceTexture)) replaceTexture(name);
                flow(t.openExternal);
                if (ore::button("##ext", t.openExternal, ore::Variant::Dark)) openExternal(name);
                if (inPack(name)) {
                    flow(t.revealFile);
                    if (ore::button("##reveal", t.revealFile, ore::Variant::Dark)) revealInExplorer(texturePath(pack->folder, name));
                }
            }
            if (!inPack(name) && editable()) ore::textWrapped(t.notInPack, ore::color::TextDim);
        }
        ImGui::PopID();
    }

    void usedByList(std::string const& name) {
        auto& t = T();
        ImGui::Spacing();
        ore::text(t.usedBy, ore::color::TextDim);
        auto it = usedBy.find(name);
        if (it == usedBy.end() || it->second.empty()) {
            ore::text(t.unused, ore::color::TextDim);
            return;
        }
        for (auto const& b : it->second) {
            std::string const label = displayName(b) + "##u" + b;
            if (ImGui::SmallButton(label.c_str())) {
                chooseBlock(b);
                go(Blocks);
            }
            ImGui::SameLine();
            if (ImGui::GetContentRegionAvail().x < ore::s(120)) ImGui::NewLine();
        }
        ImGui::NewLine();
    }

    // The model chooser for one placement.
    bool modelChooser(std::string& model) {
        auto&  t       = T();
        bool   changed = false;
        float const w  = ImGui::GetContentRegionAvail().x;
        std::string label = model.empty() ? std::string(t.chooseModel) : model;
        if (ore::button("##model", label.c_str(), ore::Variant::Dark, {w, 0})) ImGui::OpenPopup("##models");
        ImGui::SetNextWindowSize({ore::s(420), ore::s(420)});
        if (ImGui::BeginPopup("##models")) {
            static char filter[96]{};
            if (ImGui::IsWindowAppearing()) {
                std::snprintf(filter, sizeof(filter), "%s", "");
                ImGui::SetKeyboardFocusHere();
            }
            ore::searchField("##mf", filter, sizeof(filter), t.searchModels, ImGui::GetContentRegionAvail().x);
            if (ImGui::IsKeyPressed(ImGuiKey_Enter) && filter[0]) {
                model   = normalName(filter);
                changed = true;
                ImGui::CloseCurrentPopup();
            }
            ImGui::BeginChild("##ml");
            std::vector<std::string> list;
            for (auto const& m : packModels) list.push_back(m);
            for (auto const& m : jarModels) list.push_back("block/" + m);
            std::string const own = "block/" + javaBlock;
            if (std::find(list.begin(), list.end(), own) == list.end()) list.insert(list.begin(), own);
            std::vector<std::string const*> shown;
            for (auto const& m : list)
                if (containsNoCase(m, filter)) shown.push_back(&m);
            ImGuiListClipper clip;
            clip.Begin(int(shown.size()));
            while (clip.Step())
                for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
                    bool const ours = std::find(packModels.begin(), packModels.end(), *shown[size_t(i)]) != packModels.end();
                    if (ours) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ore::color::GreenEdge));
                    if (ImGui::Selectable(shown[size_t(i)]->c_str(), *shown[size_t(i)] == model)) {
                        model   = *shown[size_t(i)];
                        changed = true;
                        ImGui::CloseCurrentPopup();
                    }
                    if (ours) ImGui::PopStyleColor();
                }
            ImGui::EndChild();
            ImGui::EndPopup();
        }
        return changed;
    }

    bool placementsEditor(std::vector<Placement>& ps) {
        auto& t       = T();
        bool  changed = false;
        int   remove  = -1;
        for (size_t i = 0; i < ps.size(); ++i) {
            ImGui::PushID(int(i));
            auto& p = ps[i];
            ore::text(t.model, ore::color::TextDim);
            ImGui::SameLine();
            if (ImGui::SmallButton("{ } JSON##m")) openModelJson(p.model);
            if (ImGui::IsItemHovered()) ore::tooltip(t.openJsonTip);
            changed |= modelChooser(p.model);
            auto rot = [&](char const* id, char const* label, int& v) {
                ImGui::AlignTextToFramePadding();
                ore::text(label, ore::color::TextDim);
                ImGui::SameLine(ore::s(70));
                int idx = v / 90;
                if (segmented(id, {"0", "90", "180", "270"}, idx)) v = idx * 90, changed = true;
            };
            rot("rx", t.rotX, p.x);
            rot("ry", t.rotY, p.y);
            if (ImGui::Checkbox("uvlock", &p.uvlock)) changed = true;
            if (ImGui::IsItemHovered()) ore::tooltip(t.uvlockNote);
            if (ps.size() > 1) {
                ImGui::SameLine();
                ImGui::SetNextItemWidth(ore::s(90));
                if (ImGui::InputInt(t.weight, &p.weight)) p.weight = std::max(1, p.weight), changed = true;
                ImGui::SameLine();
                if (ore::button("##rm", t.remove, ore::Variant::Destructive)) remove = int(i);
            }
            ImGui::Separator();
            ImGui::PopID();
        }
        if (remove >= 0) ps.erase(ps.begin() + remove), changed = true;
        if (ore::button("##alt", t.addAlternative, ore::Variant::Dark)) {
            ps.push_back(ps.empty() ? Placement{"block/" + javaBlock} : ps.back());
            changed = true;
        }
        return changed;
    }

    // Blocks the game gives its own shape, whatever a pack says (null: the others).
    static char const* keptShapeNote(std::string const& b) {
        if (auto const why = java::blockSkipReason(b)) return why->starts_with("drawn") ? T().keepsDrawn : T().keepsNeighbours;
        return b.ends_with("_stairs") ? T().keepsStairs : nullptr;
    }

    void stateEditor() {
        auto& t = T();
        ImGui::Spacing();
        ore::text(t.blockstateTitle, ore::color::Text, fonts::bold());
        ImGui::SameLine();
        ore::text(bsFrom == 1 ? t.srcPack : bsFrom ? t.srcJava : "", ore::color::TextDim);
        if (bsFrom == 1) {
            ImGui::SameLine();
            if (ImGui::SmallButton("{ } JSON##bs")) openCode("assets/minecraft/blockstates/" + javaBlock + ".json");
            if (ImGui::IsItemHovered()) ore::tooltip(t.openJsonTip);
        }
        if (bsBroken) {
            ore::textWrapped(tr(t.stateBroken, javaBlock).c_str(), ore::color::Yellow);
            if (ore::button("##fixState", t.openStateJson, ore::Variant::Primary)) openCode(stateFile(javaBlock));
            return;
        }
        if (bsFrom != 1) {
            if (!drawn.placed.empty()) { // Studio's shape (or the game's model): its JSON, to read
                ImGui::SameLine();
                if (ImGui::SmallButton("{ } JSON##shape")) openModelJson(drawn.placed.front().model);
                if (ImGui::IsItemHovered()) ore::tooltip(t.openJsonTip);
            }
            if (bsFrom != 2) ore::textWrapped(bsFrom == 3 ? t.srcModels : t.srcNone, ore::color::TextDim);
            if (ore::button("##addToPack", t.addToPack, ore::Variant::Primary, {0, 0}, !editable())) {
                std::string note;
                if (!vanilla && writeShapeBlock()) {
                    setMessage(tr(t.addedToPack, displayName(javaBlock)), false);
                    selectAfterOpen = javaBlock, stateAfterOpen = jstate; // (the same state stays on view)
                    reload();
                } else if (startBlock(pack->folder, src, store, javaBlock, note)) {
                    setMessage(tr(t.addedToPack, displayName(javaBlock)), false);
                    selectAfterOpen = javaBlock, stateAfterOpen = jstate; // (the same state stays on view)
                    reload();
                } else setMessage(t.cannotStart, true);
            }
            return;
        }
        if (ore::button("##undoState", t.undo, ore::Variant::Dark, {0, 0}, stateUndo.empty() || stateUndo.back().block != javaBlock)) return stateStep(false);
        ImGui::SameLine();
        if (ore::button("##redoState", t.redo, ore::Variant::Dark, {0, 0}, stateRedo.empty() || stateRedo.back().block != javaBlock)) return stateStep(true);
        bool changed = false;
        if (!bs->multipart) {
            int const v = bs->variantFor(jstate);
            if (v < 0) {
                ore::text(t.noEntry, ore::color::Yellow);
                if (ore::button("##addEntry", t.addEntry, ore::Variant::Primary)) {
                    bs->variants.emplace_back(stateKey(jstate), std::vector<Placement>{Placement{"block/" + javaBlock}});
                    changed = true;
                }
            } else {
                std::string const key = bs->variants[size_t(v)].first.empty() ? std::string(t.allStates) : bs->variants[size_t(v)].first;
                ore::textWrapped(tr(t.usedEntry, key).c_str(), ore::color::TextDim);
                int n = 0;
                for (auto const& s : statesOf(javaBlock).all) n += bs->variantFor(s) == v;
                if (n > 1) ore::text(tr(t.affects, n).c_str(), ore::color::TextDim);
                ImGui::Spacing();
                changed |= placementsEditor(bs->variants[size_t(v)].second);
            }
        } else {
            for (int pi : bs->partsFor(jstate)) {
                ImGui::PushID(pi);
                ore::textWrapped(tr(t.partWhen, whenString(bs->parts[size_t(pi)].when)).c_str(), ore::color::TextDim);
                changed |= placementsEditor(bs->parts[size_t(pi)].apply);
                ImGui::PopID();
            }
            if (ore::button("##addPart", t.addPart, ore::Variant::Dark)) {
                Json when = Json::object();
                for (auto const& [k, val] : jstate) when[k] = val;
                bs->parts.push_back({when.empty() ? Json(nullptr) : when, {Placement{"block/" + javaBlock}}});
                changed = true;
            }
        }
        ImGui::Spacing();
        if (ore::button("##copyS", t.copySetting, ore::Variant::Dark)) copyPlacements();
        flow(t.pasteSetting);
        if (ore::button("##pasteS", t.pasteSetting, ore::Variant::Dark, {0, 0}, clipPlacements.empty())) pastePlacements();
        std::string const dirProp = directionProperty(statesOf(javaBlock));
        if (!dirProp.empty()) {
            flow(t.applyDirections);
            if (ore::button("##dirs", t.applyDirections, ore::Variant::Secondary)) {
                std::string error;
                int const   n = applyToDirections(*bs, javaBlock, jstate, dirProp, error);
                if (n > 0) {
                    setMessage(tr(t.appliedDirections, n), false);
                    changed = true;
                } else setMessage(t.applyFailed, true);
            }
        }
        if (!bs->multipart) {
            flow(t.split);
            if (ore::button("##split", t.split, ore::Variant::Dark) && splitVariants(*bs, javaBlock)) changed = true;
        }
        if (changed) saveState();
    }

    void modelDetails() {
        auto& t = T();
        Model const m = loadModel(src, modelPreview);
        ore::text(modelPreview.c_str(), ore::color::Text, fonts::bold());
        if (m.chain.size() > 1) {
            std::string chain;
            for (size_t i = 1; i < m.chain.size(); ++i) chain += (i > 1 ? " → " : "") + m.chain[i];
            fonts::note(chain);
            ore::textWrapped(std::format("{}: {}", t.parentChain, chain).c_str(), ore::color::TextDim);
        }
        ore::text(std::format("{}: {}", t.elements, m.elements.size()).c_str(), ore::color::TextDim);
        if (editable()) {
            if (ore::button("##parts", t.elEditThis, ore::Variant::Primary)) startEditing(modelPreview);
            flow(t.useInNewBlock);
            if (ore::button("##use", t.useInNewBlock, ore::Variant::Dark)) startAddBlock(modelPreview);
            flow(t.duplicate);
            if (ore::button("##dup", t.duplicate, ore::Variant::Dark)) duplicate(2, modelPreview);
            flow(t.revealFile);
            if (ore::button("##rev", t.revealFile, ore::Variant::Dark)) revealInExplorer(modelPath(modelPreview));
        }
        ImGui::Spacing();
        ore::text(t.textures, ore::color::TextDim);
        std::set<std::string> seen;
        for (auto const& [k, v] : m.textures) {
            std::string const n = m.resolve("#" + k);
            if (n.empty() || !seen.insert(n).second) continue;
            textureCard(n, ore::s(56));
            ImGui::Separator();
        }
    }

    void detailsPane() {
        auto& t = T();

        if (!focusTexture.empty()) {
            textureCard(focusTexture, ore::s(96));
            usedByList(focusTexture);
            return;
        }
        if (!modelPreview.empty()) {
            modelDetails();
            return;
        }
        if (javaBlock.empty()) {
            ore::textWrapped(t.pickBlock, ore::color::TextDim);
            return;
        }
        SideBySide cols("##detcols", 2);
        // The block.
        if (ImTextureID tex = icon(javaBlock)) {
            ImGui::Image(tex, {ore::s(40), ore::s(40)});
            ImGui::SameLine();
        }
        ImGui::BeginGroup();
        std::string const name = displayName(javaBlock);
        ore::text(name.c_str(), ore::color::Text, fonts::bold());
        ore::text(javaBlock.c_str(), ore::color::TextDim);
        ore::text(tr(t.bedrockName, bedrockNameOf(javaBlock)).c_str(), ore::color::TextDim);
        ImGui::EndGroup();
        if (char const* note = keptShapeNote(javaBlock)) ore::textWrapped(note, ore::color::Yellow);
        // The picked face.
        if (picked >= 0 && size_t(picked) < drawn.textures.size()) {
            Quad const&  q      = drawn.quads[size_t(picked)];
            char const*  dirs[] = {t.dirDown, t.dirUp, t.dirNorth, t.dirSouth, t.dirWest, t.dirEast};
            ImGui::Separator();
            ore::text(std::format("{} · {}", t.face, q.dir >= 0 && q.dir < 6 ? dirs[q.dir] : t.dirTilted).c_str(), ore::color::Yellow, fonts::bold());
            textureCard(drawn.textures[size_t(picked)], ore::s(72));
            // The picture is shared with other faces: this face can get a copy of its own.
            int sharing = 0;
            for (auto const& tn : drawn.textures) sharing += tn == drawn.textures[size_t(picked)];
            if (sharing > 1 && q.dir >= 0 && !gameView) {
                if (ore::button("##split", t.splitFace, ore::Variant::Primary, {0, 0}, !editable())) splitFace(picked);
                ore::tooltip(tr(t.splitFaceTip, sharing - 1).c_str());
            }
            usedByList(drawn.textures[size_t(picked)]);
        } else if (!gameView) ore::text(t.clickFaceShort, ore::color::TextDim), hintMark(t.clickFaceHint, true, "edit");
        cols.next();
        if (!gameView) stateEditor();
    }

#include "CheckPane.inc"

    void statusBar() {
        auto&       t = T();
        std::string s = pack ? pack->title + "  ·  " + u8(pack->path) : std::string(t.noPack);
        if (baked && pack) s += "  ·  " + tr(t.bakedIn, baked->ms);
        if (baking) s += std::string("  ·  ") + t.baking;
        if (editable() && settings.autoReload) s += std::string("  ·  ") + t.autoReloadOn;
        if (liveActive()) s += "  ·  " + tr(t.liveOn, u8(settings.liveGame.parent_path().parent_path().filename()));
        fonts::note(s);
        std::string const probs = baked && pack && problemCount() ? tr(t.statusProblems, problemCount()) : std::string{};
        fonts::note(probs);
        std::string v = game ? std::string(t.gameTextures) : std::string(t.noGameTextures);
        if (vanilla) v += "  ·  " + tr(t.vanillaJar, u8(vanillaJar.filename()));
        fonts::note(v);
        float const  rightW = ImGui::CalcTextSize(v.c_str()).x;
        float const  pad    = ImGui::GetStyle().WindowPadding.x;
        float const  lineH  = ImGui::GetTextLineHeight();
        ImVec2 const at     = ImGui::GetCursorScreenPos();
        float const  winR   = ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - pad;
        float const  probsW = probs.empty() ? 0.f : ImGui::CalcTextSize(probs.c_str()).x + ore::s(24);
        float const  leftEnd = winR - rightW - probsW - ore::s(24);
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(ore::color::TextDim));
        ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), at, {leftEnd, at.y + lineH}, leftEnd, leftEnd, s.c_str(), nullptr, nullptr);
        ImGui::PopStyleColor();
        if (!probs.empty()) {
            ImGui::SetCursorScreenPos({winR - rightW - probsW, at.y});
            ore::text(probs.c_str(), ore::color::Yellow);
            if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (ImGui::IsItemClicked()) {
                if (ctmMode || citMode || lightMode) setMode(0);
                go(Check);
            }
        }
        ImGui::SetCursorScreenPos({winR - rightW, at.y});
        ore::text(v.c_str(), game ? ore::color::TextDim : ore::color::Yellow);
        if (ImGui::IsItemHovered()) {
            std::string tip = game ? tr(t.gameTexturesHint, game->size(), u8(game->root())) : std::string(t.noGameTexturesHint);
            tip += "\n\n";
            tip += t.noVanillaHint;
            fonts::note(tip);
            ore::tooltip(tip.c_str());
        }
        ImGui::SetCursorScreenPos({at.x, at.y});
        ImGui::InvisibleButton("##statusLeft", {std::max(leftEnd - at.x, 1.f), lineH});
        if (ImGui::IsItemHovered() && pack) ore::tooltip(s.c_str());
    }

    // ---- dialogs ----

    bool beginDialog(char const* id, bool& open, float width, bool keepCentered = false) {
        if (open && !ImGui::IsPopupOpen(id)) ImGui::OpenPopup(id);
        ImGuiViewport const* vp   = ImGui::GetMainViewport();
        float const          room = vp->Size.y - ore::s(16); // a small window or a big scale: the dialog scrolls inside, its buttons stay reachable
        ImGui::SetNextWindowSizeConstraints({0, 0}, {std::max(ore::s(200), vp->Size.x - ore::s(16)), room});
        ImGui::SetNextWindowSize({ore::s(width), 0});
        // keepCentered: a dialog that changes height (the update one) stays in the middle instead of growing off the bottom
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), keepCentered ? ImGuiCond_Always : ImGuiCond_Appearing, {0.5f, 0.5f});
        if (!ImGui::BeginPopupModal(id, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize)) return false;
        if (!open) {
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            return false;
        }
        if (ImGui::IsWindowAppearing()) dialogSince = ImGui::GetTime();
        // One that grew past the lower edge (more choices, another block) moves up by just that much.
        ImVec2 const pos = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
        float const  low = vp->Pos.y + vp->Size.y - ore::s(8);
        if (pos.y + size.y > low) ImGui::SetWindowPos({pos.x, std::max(vp->Pos.y + ore::s(8), low - size.y)});
        // What went wrong is said here: the message line at the top lies under the dialog's shade.
        if ((messageError || messageWarn) && messageShown() && messageTime >= dialogSince) {
            ore::textWrapped(message.c_str(), messageColor());
            ImGui::Separator();
        }
        return true;
    }
    double dialogSince = 0;

    void closeDialog() {
        auto& t = T();
        bool asked = closeAsked || openAsked;
        if (!beginDialog("##close", asked, 460)) return;
        ore::textWrapped(openAsked ? t.saveAskOpen : t.saveAsk);
        for (auto const& u : unsaved()) {
            fonts::note(u);
            ore::textWrapped(("· " + u).c_str(), ore::color::TextDim);
        }
        ImGui::Spacing();
        bool const save = ore::button("##save", t.save, ore::Variant::Primary);
        ImGui::SameLine();
        bool const drop = ore::button("##nosave", t.dontSave, ore::Variant::Destructive);
        ImGui::SameLine();
        bool const stay = ore::button("##cancelClose", t.cancel) || ImGui::IsKeyPressed(ImGuiKey_Escape);
        if (drop || (save && saveUnsaved())) { // (what cannot be saved keeps everything open)
            if (openAsked) pendingOpen = *openAsked;
            else quitNow = true;
        }
        if (save || drop || stay) closeAsked = false, openAsked.reset();
        ImGui::EndPopup();
    }

    // PNG files named like pictures the pack has.
    bool                     importAsk = false;
    std::vector<fs::path>    importFiles;
    std::vector<std::string> importNames;
    void importDialog() {
        auto& t = T();
        if (!beginDialog("##importask", importAsk, 520)) return;
        ore::textWrapped(tr(t.importAsk, importNames.size()).c_str());
        for (size_t i = 0; i < importNames.size() && i < 8; ++i) ore::textWrapped(("· " + importNames[i]).c_str(), ore::color::TextDim);
        if (importNames.size() > 8) ore::text(std::format("… +{}", importNames.size() - 8).c_str(), ore::color::TextDim);
        ImGui::Spacing();
        bool const both = ore::button("##both", t.importBoth, ore::Variant::Primary);
        ImGui::SameLine();
        bool const over = ore::button("##over", t.importOver, ore::Variant::Destructive);
        ImGui::SameLine();
        bool const stay = ore::button("##cancelImport", t.cancel) || ImGui::IsKeyPressed(ImGuiKey_Escape);
        if (both || over) importNow(importFiles, both);
        if (both || over || stay) importAsk = false, importFiles.clear();
        ImGui::EndPopup();
    }

    void startUpdateCheck(bool manual) {
        if (manual) updManual = true, updOpen = true;
        if (upd->check == 1 || upd->phase == 1) return;
        upd->check = 1;
        std::thread([s = upd, feed = updFeed] {
            std::string err;
            auto        list = update::fetchReleases(feed, err);
            std::lock_guard lock(s->mu);
            s->checkOk = list.has_value();
            s->list    = list ? std::move(*list) : std::vector<update::Release>{};
            s->checkError = err;
            s->check   = 2;
        }).detach();
    }

    void updateTick() {
        if (upd->check != 2) return;
        std::lock_guard lock(upd->mu);
        upd->check = 0;
        updChecked = true;
        updMsg     = upd->checkOk ? std::string() : upd->checkError;
        if (upd->checkOk) updAvail = update::newestAbove(upd->list, settings.updatePre, updManual ? std::string() : settings.updateSkip);
    }

    void startInstall() {
        if (!updAvail || upd->phase == 1) return;
        upd->phase = 1, upd->done = 0, upd->total = 0;
        std::thread([s = upd, r = *updAvail] {
            std::string err;
            bool const  ok = update::install(r, [&](uint64_t d, uint64_t n) { s->done = d, s->total = n; }, err);
            {
                std::lock_guard lock(s->mu);
                s->error = err;
            }
            s->phase = ok ? 2 : 3;
        }).detach();
    }

    void restartForUpdate() {
        if (!savePartsNow() || !saveUnsaved()) return;
        if (update::restart()) quitNow = true;
        else setMessage(T().updRestartFailed, true);
    }

    void updateDialog() {
        auto& t = T();
        if (!beginDialog("##update", updOpen, 560, true)) return;
        int const phase = upd->phase;
        ore::text(t.updTitle, ore::color::Text, fonts::title());
        ImGui::Spacing();
        if (upd->check == 1 && phase == 0) {
            ore::text(t.updChecking, ore::color::TextDim);
        } else if (!updAvail) {
            std::string const msg = updMsg.empty() ? tr(t.updLatest, update::currentVersion()) : tr(t.updCheckFailed, updMsg);
            fonts::note(msg);
            ore::textWrapped(msg.c_str());
        } else {
            std::string const head = tr(t.updVersions, update::currentVersion(), updAvail->version);
            fonts::note(head);
            ore::textWrapped(head.c_str());
            if (updAvail->prerelease) ore::text(t.updPreNote, ore::color::Yellow);
            ImGui::Spacing();
            ore::text(t.updNotes, ore::color::TextDim);
            // the notes give way first when the window is short, so the buttons stay on screen
            float const notesH = std::clamp(ImGui::GetMainViewport()->WorkSize.y - ore::s(400), ore::s(60), ore::s(220));
            ImGui::BeginChild("##updNotes", {0, notesH}, ImGuiChildFlags_Borders);
            if (updAvail->notes.empty()) ImGui::TextUnformatted("-");
            else drawMarkdown(updAvail->notes, ImGui::GetContentRegionAvail().x - ore::s(4));
            ImGui::EndChild();
            ImGui::Spacing();
            if (phase == 1) {
                uint64_t const d = upd->done, n = upd->total;
                ImGui::ProgressBar(n ? float(double(d) / double(n)) : 0.f, {-1, 0}, tr(t.updDownloading, d / 1024, n / 1024).c_str());
            } else if (phase == 2) {
                ore::textWrapped(t.updDone);
                ImGui::Spacing();
                if (ore::button("##updRestart", t.updRestart, ore::Variant::Primary)) restartForUpdate();
                ImGui::SameLine();
                if (ore::button("##updLater2", t.updLater)) updOpen = false;
            } else {
                if (phase == 3) {
                    std::string err;
                    {
                        std::lock_guard lock(upd->mu);
                        err = upd->error;
                    }
                    std::string const msg = tr(t.updFailed, err);
                    fonts::note(msg);
                    ore::textWrapped(msg.c_str(), ore::color::Red);
                    ImGui::Spacing();
                }
                if (ore::button("##updDo", phase == 3 ? t.updRetry : t.updDo, ore::Variant::Primary)) startInstall();
                ImGui::SameLine();
                if (ore::button("##updLater", t.updLater)) updOpen = false;
                ImGui::SameLine();
                if (ore::button("##updSkip", t.updSkip)) {
                    settings.updateSkip = updAvail->tag;
                    saveSettings(settings);
                    updAvail.reset();
                    upd->phase = 0;
                    updOpen    = false;
                }
                if (!updAvail) {
                    ImGui::EndPopup();
                    return;
                }
                if (!updAvail->page.empty()) {
                    ImGui::SameLine();
                    if (ore::button("##updPage", t.updPage)) ShellExecuteW(nullptr, L"open", wide(updAvail->page).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                }
            }
        }

        if (!updAvail || upd->check == 1) {
            ImGui::Spacing();
            if (ore::button("##updClose", t.close) || ImGui::IsKeyPressed(ImGuiKey_Escape)) updOpen = false;
        } else if (phase != 1 && ImGui::IsKeyPressed(ImGuiKey_Escape)) updOpen = false;
        ImGui::EndPopup();
    }

    void newPackDialog() {
        auto& t = T();
        if (!beginDialog("##newpack", newPackOpen, 520)) return;
        ore::text(t.newPackTitle, ore::color::Text, fonts::title());
        ImGui::Spacing();
        ore::text(t.packName, ore::color::TextDim);
        ImGui::SetNextItemWidth(-1);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::InputText("##name", newName, sizeof(newName));
        ore::text(t.packDescription, ore::color::TextDim);
        ImGui::SetNextItemWidth(-1);
        ImGui::InputText("##desc", newDescription, sizeof(newDescription));
        ore::text(t.location, ore::color::TextDim);
        std::string folderName = newName;
        for (char& c : folderName)
            if (std::strchr("<>:\"/\\|?*", c)) c = '_';
        fs::path const    target = settings.newPackDir / pathOf(folderName);
        std::string const where  = u8(target);
        fonts::note(where);
        ore::textWrapped(where.c_str());
        std::error_code ec;
        bool const      there  = newName[0] && fs::exists(target, ec);
        bool const      isPack = there && (fs::exists(target / "manifest.json", ec) || fs::exists(target / "assets", ec));
        if (there) ore::textWrapped(isPack ? t.newPackExists : t.newPackFolderExists, ore::color::Yellow);
        if (ore::button("##where", t.change, ore::Variant::Dark))
            if (auto d = pickPath(window, Pick::Folder)) {
                settings.newPackDir = *d;
                saveSettings(settings);
            }
        ImGui::Spacing();
        if (isPack) { // opening it is a choice of its own, not what "create" does
            if (ore::button("##openthere", t.newPackOpen, ore::Variant::Secondary)) newPackOpen = false, open(target);
        } else if (ore::button("##create", t.create, ore::Variant::Primary, {0, 0}, !newName[0]) || (newName[0] && ImGui::IsKeyPressed(ImGuiKey_Enter, false))) {
            if (createPack(target, newName, newDescription)) {
                newPackOpen = false;
                open(target);
            } else setMessage(failText(t.createFailed), true);
        }
        ImGui::SameLine();
        if (ore::button("##cancel", t.cancel) || ImGui::IsKeyPressed(ImGuiKey_Escape)) newPackOpen = false;
        ImGui::EndPopup();
    }

    void newTextureDialog() {
        auto& t = T();
        if (!beginDialog("##newtex", newTexOpen, 440)) return;
        ore::text(t.newTextureTitle, ore::color::Text, fonts::title());
        ore::text(t.textureName, ore::color::TextDim);
        ImGui::SetNextItemWidth(-1);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::InputText("##tn", texName, sizeof(texName));
        ore::text(t.size, ore::color::TextDim);
        int idx = texSize == 64 ? 2 : texSize == 32 ? 1 : 0;
        if (segmented("ts", {"16", "32", "64"}, idx)) texSize = 16 << idx;
        ImGui::Spacing();
        std::string name = texName;
        if (name.find('/') == std::string::npos) name = "block/" + name;
        if (ore::button("##mk", t.create, ore::Variant::Primary, {0, 0}, name.size() < 7) || ImGui::IsKeyPressed(ImGuiKey_Enter, false)) {
            std::string clean;
            for (size_t i = 0, start = 0; i <= name.size(); ++i)
                if (i == name.size() || name[i] == '/') {
                    clean += (clean.empty() ? "" : "/") + resourceName(name.substr(start, i - start));
                    start = i + 1;
                }
            clean = freeName(clean, [&](std::string const& n) { return inPack(n); }); // never a blank one over a picture
            java::Image img;
            img.width = img.height = texSize;
            img.pixels.assign(size_t(texSize) * size_t(texSize), 0);
            if (writeFile(texturePath(pack->folder, clean), java::encodePng(img))) {
                setMessage(tr(t.created, clean), false);
                focusTexture   = clean;
                paintAfterOpen = clean;
                show(Textures);
                reload();
            }
            newTexOpen = false;
        }
        ImGui::SameLine();
        if (ore::button("##cn", t.cancel) || ImGui::IsKeyPressed(ImGuiKey_Escape)) newTexOpen = false;
        ImGui::EndPopup();
    }

    // Does the game draw this block with a shape of its own (a door, a bed, a torch)?
    bool ownShape(std::string const& b) {
        if (b != ownShapeOf) {
            auto const& all = statesOf(b).all;
            ownShapeOf      = b;
            ownShapeIs      = shapeOf(b, all.empty() ? State{} : all.front()).has_value();
        }
        return ownShapeIs;
    }
    std::string ownShapeOf;
    bool        ownShapeIs = false;

    void addBlockDialog() {
        auto& t = T();
        if (!beginDialog("##addblock", addOpen, 820)) return;
        ore::text(t.addBlockTitle, ore::color::Text, fonts::title());
        ImGui::Spacing();
        float const half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) / 2;
        ImGui::BeginGroup();
        ore::text(t.chooseBlock, ore::color::TextDim);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ore::searchField("##addsearch", addSearch, sizeof(addSearch), t.searchBlocks, half);
        ImGui::BeginChild("##javablocks", {half, ore::s(360)}, ImGuiChildFlags_Borders);
        std::string const               needle = addSearch;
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
                if (ImGui::Selectable("##jb", addJava == b, 0, {0, ore::s(26)})) {
                    addJava = b;
                    for (auto& s : addSlots)
                        if (s.empty() && std::find(ownTextures.begin(), ownTextures.end(), "block/" + b) != ownTextures.end()) s = "block/" + b;
                }
                auto* dl = ImGui::GetWindowDrawList();
                if (ImTextureID tex = icon(b)) dl->AddImage(tex, {at.x + 2, at.y + 2}, {at.x + ore::s(24), at.y + ore::s(24)});
                std::string const n = displayName(b);
                dl->AddText({at.x + ore::s(30), at.y + ore::s(4)}, ore::color::Text, n.c_str());
                dl->AddText({at.x + ore::s(38) + ImGui::CalcTextSize(n.c_str()).x, at.y + ore::s(4)}, ore::color::TextDim, b.c_str());
                ImGui::PopID();
            }
        ImGui::EndChild();
        ImGui::EndGroup();
        ImGui::SameLine();
        ImGui::BeginGroup();
        ImGui::PushItemWidth(half);
        if (!addJava.empty()) {
            ore::text(displayName(addJava).c_str(), ore::color::Text, fonts::bold());
            ore::text(tr(t.bedrockName, bedrockNameOf(addJava)).c_str(), ore::color::TextDim);
            if (hasBlockstate(*pack->assets, addJava)) ore::textWrapped(t.overwriteWarn, ore::color::Yellow);
            if (char const* note = keptShapeNote(addJava)) ore::textWrapped(note, ore::color::Yellow);
            else if (addKind == 0 && !addCustom && addShape != Shape::Cross && ownShape(addJava))
                ore::textWrapped(t.addBecomesCube, ore::color::Yellow); // (a door, a bed, a torch...)
        }
        ore::text(t.kindQuestion, ore::color::TextDim);
        if (segmented("kind", {t.kindBlock, t.kindFlat}, addKind)) {
            addCustom = false;
            addShape  = addKind == 1 ? Shape::Cross : Shape::All; // a flat thing takes one picture
            addSlots.resize(1);
        }
        ore::text(t.shape, ore::color::TextDim);
        if (addKind == 1) {
            char const* flats[] = {t.flatCross, t.flatPanel, t.flatFloor, t.flatWall};
            for (int i = 0; i < 4; ++i)
                if (ImGui::RadioButton(flats[i], addFlat == i)) addFlat = i;
        }
        struct S {
            Shape       s;
            char const* label;
        } const shapes[] = {{Shape::All, t.shapeAll}, {Shape::Column, t.shapeColumn}, {Shape::BottomTop, t.shapeBottomTop},
                            {Shape::Orientable, t.shapeOrientable}, {Shape::Cross, t.shapeCross}};
        for (auto const& s : shapes)
            if (addKind == 0 && ImGui::RadioButton(s.label, !addCustom && addShape == s.s)) {
                addCustom = false;
                addShape  = s.s;
                addSlots.resize(shapeInfo(addShape).slots.size());
            }
        if (addKind == 0 && ImGui::RadioButton(t.shapeCustom, addCustom)) addCustom = true;
        ImGui::Spacing();
        if (addCustom) {
            ImGui::PushID("custom");
            modelChooser(addModel);
            ImGui::PopID();
        } else {
            auto const info = shapeInfo(addShape);
            addSlots.resize(info.slots.size());
            if (ownTextures.empty()) ore::textWrapped(t.addNoTextures, ore::color::Yellow);
            std::map<std::string, char const*> const slotNames = {{"all", t.slotAll},     {"end", t.slotEnd},     {"side", t.slotSide},  {"top", t.slotTop},
                                                                  {"bottom", t.slotBottom}, {"front", t.slotFront}, {"cross", t.slotCross}};
            for (size_t i = 0; i < info.slots.size(); ++i) {
                ImGui::PushID(int(i));
                float const th = ore::s(36);
                auto const* img = addSlots[i].empty() ? nullptr : &store.get(addSlots[i]).image;
                image(img && !img->empty() ? img : nullptr, th);
                ImGui::SameLine();
                ImGui::BeginGroup();
                ore::text(slotNames.at(info.slots[i]), ore::color::TextDim);
                ImGui::SetNextItemWidth(half - th - ore::s(150));
                if (ImGui::BeginCombo("##slot", addSlots[i].empty() ? t.chooseTexture : addSlots[i].c_str())) {
                    for (auto const& n : ownTextures)
                        if (n.starts_with("block/") && ImGui::Selectable(n.c_str(), n == addSlots[i])) addSlots[i] = n;
                    ImGui::EndCombo();
                }
                ImGui::SameLine();
                if (ore::button("##imp", t.importImage, ore::Variant::Dark)) {
                    std::vector<std::string> failed;
                    auto made = importTextures(pack->folder, pickPaths(window, Pick::Images), false, failed, true); // (never over a picture the pack has)
                    if (!made.empty()) {
                        addSlots[i] = made.front();
                        for (auto const& n : made) {
                            if (std::find(ownTextures.begin(), ownTextures.end(), n) == ownTextures.end()) ownTextures.push_back(n);
                            if (auto d = readFile(texturePath(pack->folder, n)))
                                if (auto im = java::decodePng(*d)) store.put(n, std::move(*im), TextureStore::Pack);
                        }
                        std::sort(ownTextures.begin(), ownTextures.end());
                    }
                    if (!failed.empty()) setMessage(tr(t.importFailed, failed.front()), true);
                }
                ImGui::EndGroup();
                ImGui::PopID();
            }
        }
        ImGui::PopItemWidth();
        ImGui::EndGroup();
        ImGui::Spacing();
        bool const ready = !addJava.empty() && (addCustom && addKind == 0 ? !addModel.empty() : std::none_of(addSlots.begin(), addSlots.end(), [](auto const& s) { return s.empty(); }));
        if (ore::button("##add", t.add, ore::Variant::Primary, {0, 0}, !ready)) finishAddBlock();
        if (!ready && !addJava.empty()) {
            ImGui::SameLine();
            ore::text(t.needTextures, ore::color::TextDim);
        }
        ImGui::SameLine();
        if (ore::button("##cancelAdd", t.cancel) || ImGui::IsKeyPressed(ImGuiKey_Escape)) addOpen = false;
        ImGui::EndPopup();
    }

    void settingsDialog() {
        auto& t = T();
        if (!beginDialog("##settings", settingsOpen, 780)) return;
        bool changed = false, sources = false;
        ore::text(t.settingsTitle, ore::color::Text, fonts::title());
        ImGui::Spacing();
        float const labelW = ore::s(190);
        auto        row    = [&](char const* label) {
            ImGui::AlignTextToFramePadding();
            ore::text(label, ore::color::TextDim);
            ImGui::SameLine(labelW);
            ImGui::SetNextItemWidth(-1);
        };
        // Pages on the left, the page on the right (it scrolls), the buttons always below.
        char const* pages[] = {t.secGeneral, t.secPreview, t.secGizmo, t.secSources, t.secKeys};
        float const pageH   = std::min(ore::s(480), ImGui::GetMainViewport()->Size.y * 0.7f);
        ImGui::BeginChild("##pages", {ore::s(150), pageH}, ImGuiChildFlags_Borders);
        for (int i = 0; i < 5; ++i) {
            std::string const id = std::format("##page{}", i);
            if (ore::button(id.c_str(), pages[i], settingsPage == i ? ore::Variant::Primary : ore::Variant::Dark, {ImGui::GetContentRegionAvail().x, ore::s(36)})) settingsPage = i;
        }
        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("##page", {0, pageH}, ImGuiChildFlags_Borders);
        ore::text(pages[settingsPage], ore::color::Text, fonts::bold());
        ImGui::Separator();
        if (settingsPage == 0) {
        row(t.language);
        if (ImGui::BeginCombo("##lang", T().langName)) {
            for (Lang l : {Lang::Hant, Lang::Hans, Lang::En})
                if (ImGui::Selectable(textsFor(l).langName, l == language())) {
                    setLanguage(l);
                    fonts::setSimplified(l == Lang::Hans);
                    settings.lang = l;
                    loadNames();
                    changed = true;
                }
            ImGui::EndCombo();
        }
        row(t.uiScale);
        static int pct = 0;
        if (!ImGui::IsAnyItemActive() || pct == 0) pct = int(settings.uiScale * 100 + 0.5f);
        ImGui::SetNextItemWidth(ore::s(150));
        // Typed (or stepped with the buttons); applied when Enter is pressed or the field is left.
        ImGui::InputInt("##scale", &pct, 5, 25);
        if (ImGui::IsItemDeactivatedAfterEdit() || (ImGui::IsItemEdited() && !ImGui::IsItemActive())) {
            pct              = std::clamp(pct, 75, 200);
            settings.uiScale = float(pct) / 100.f;
            changed          = true;
        }
        ImGui::SameLine();
        ore::text(t.percent, ore::color::TextDim);
        changed |= ImGui::Checkbox(t.autoReload, &settings.autoReload);
        changed |= ImGui::Checkbox(t.drawerOnMode, &settings.drawerOnMode);
        changed |= ImGui::Checkbox(t.drawerAuto, &settings.drawerAuto);
        changed |= ImGui::Checkbox(t.autoSave, &settings.autoSave);
        changed |= ImGui::Checkbox(t.updCheckSetting, &settings.updateCheck);
        changed |= ImGui::Checkbox(t.updPreSetting, &settings.updatePre);
        row(t.externalEditor);
        std::string const ed = settings.editor.empty() ? std::string(t.systemDefault) : u8(settings.editor.filename());
        ImGui::AlignTextToFramePadding();
        ore::text(ed.c_str());
        ImGui::SameLine();
        if (ore::button("##ed", t.choose, ore::Variant::Dark))
            if (auto p = pickPath(window, Pick::Exe)) settings.editor = *p, changed = true;
        if (!settings.editor.empty()) {
            ImGui::SameLine();
            if (ore::button("##edd", t.useDefault, ore::Variant::Dark)) settings.editor.clear(), changed = true;
        }
        }
        if (settingsPage == 1) {
        row(t.background);
        changed |= ImGui::ColorEdit3("##bg", settings.background.data(), ImGuiColorEditFlags_NoInputs);
        changed |= ImGui::Checkbox(t.grid, &settings.grid);
        ImGui::SameLine(labelW);
        changed |= ImGui::Checkbox(t.outline, &settings.outline);
        changed |= ImGui::Checkbox(t.axes, &settings.axes);
        row(t.sensitivity);
        ImGui::SliderFloat("##sens", &settings.sensitivity, 0.2f, 3.f, "%.1fx");
        if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
        changed |= ImGui::Checkbox(t.invertX, &settings.invertX);
        ImGui::SameLine(labelW);
        changed |= ImGui::Checkbox(t.invertY, &settings.invertY);
        }
        if (settingsPage == 2) {
        row(t.gizmoStyle);
        char const* styles[] = {t.styleArrows, t.styleUnity, t.styleMinimal};
        if (ImGui::BeginCombo("##gstyle", styles[settings.gizmoStyle])) {
            for (int i = 0; i < 3; ++i)
                if (ImGui::Selectable(styles[i], settings.gizmoStyle == i)) settings.gizmoStyle = i, changed = true;
            ImGui::EndCombo();
        }
        row(t.gizmoSize);
        ImGui::SliderFloat("##gsize", &settings.gizmoSize, 0.5f, 2.5f, "%.1fx");
        if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
        row(t.gizmoSpaceDefault);
        int space = settings.gizmoLocal ? 1 : 0;
        if (segmented("gspace", {t.spaceWorld, t.spaceLocal}, space)) settings.gizmoLocal = space == 1, changed = true;
        row(t.step);
        float const steps[] = {1.f, 0.5f, 0.25f, 0.1f, 0.f};
        int         si      = 0;
        for (int i = 0; i < 5; ++i)
            if (std::abs(settings.moveStep - steps[i]) < 1e-4f) si = i;
        if (segmented("gstep", {"1", "0.5", "0.25", "0.1", t.stepFree}, si)) settings.moveStep = steps[si], changed = true;

        }
        if (settingsPage == 3) {
        if (ImGui::Checkbox(t.useJava, &settings.useJava)) changed = sources = true;
        row(t.bedrockFolder);
        std::string const bf = settings.bedrockFolder.empty() ? std::string(t.autoFind) : u8(settings.bedrockFolder);
        fonts::note(bf);
        ImGui::AlignTextToFramePadding();
        ore::textWrapped(bf.c_str());
        if (ore::button("##bf", t.choose, ore::Variant::Dark))
            if (auto p = pickPath(window, Pick::Folder)) settings.bedrockFolder = *p, changed = sources = true;
        if (!settings.bedrockFolder.empty()) {
            ImGui::SameLine();
            if (ore::button("##bfa", t.autoFind, ore::Variant::Dark)) settings.bedrockFolder.clear(), changed = sources = true;
        }
        }
        if (settingsPage == 4) {
        // Every shortcut: click its key to set a new one.
        if (capturing >= 0) {
            bool cancelled = false;
            if (auto c = captureChord(cancelled)) {
                keymap.set(Action(capturing), *c);
                settings.keys = keymap.save();
                changed       = true;
                capturing     = -1;
            } else if (cancelled) capturing = -1;
        }
        if (ImGui::BeginTable("##keys", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
            for (int i = 0; i < int(Action::Count); ++i) {
                ImGui::PushID(i);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                ore::text(actionLabel(Action(i)));
                ImGui::TableNextColumn();
                std::string const label = capturing == i ? std::string(t.keyPress) : chordText(keymap.get(Action(i)));
                fonts::note(label);
                if (ImGui::Button((label + "##k").c_str(), {ore::s(170), 0})) capturing = i;
                ImGui::TableNextColumn();
                if (ImGui::SmallButton(t.keyReset)) {
                    keymap.reset(Action(i));
                    settings.keys = keymap.save();
                    changed       = true;
                }
                ImGui::SameLine();
                if (ImGui::SmallButton(t.keyNone)) {
                    keymap.set(Action(i), Chord{});
                    settings.keys = keymap.save();
                    changed       = true;
                }
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        if (ore::button("##keysAll", t.keysAll, ore::Variant::Dark)) {
            keymap.resetAll();
            settings.keys = keymap.save();
            changed       = true;
        }
        ore::textWrapped(t.paintKeys, ore::color::TextDim);
        }
        ImGui::EndChild();
        ImGui::Spacing();
        if (ore::button("##close", t.close, ore::Variant::Primary) || (capturing < 0 && ImGui::IsKeyPressed(ImGuiKey_Escape))) settingsOpen = false;
        ImGui::SameLine();
        if (ore::button("##defaults", t.resetSettings, ore::Variant::Dark)) {
            Settings d   = defaultSettings();
            d.recent     = settings.recent;
            d.newPackDir = settings.newPackDir;
            d.lang       = settings.lang;
            d.swatches   = settings.swatches; // the packs' kept colours and the linked game are not preferences
            d.liveGame   = settings.liveGame;
            d.window     = settings.window, d.windowMax = settings.windowMax;
            sources      = d.useJava != settings.useJava || d.bedrockFolder != settings.bedrockFolder;
            settings     = d;
            changed      = true;
        }
        ImGui::EndPopup();
        if (changed) {
            watcher.enable(settings.autoReload);
            saveSettings(settings);
        }
        if (sources) {
            loadSources();
            reload();
        }
    }

};

// ---- StudioApp ----------------------------------------------------------------------------------

StudioApp::StudioApp() : m(std::make_unique<Impl>()) {}
StudioApp::~StudioApp() = default;

void StudioApp::init(HWND window, ID3D11Device* device, ID3D11DeviceContext* context) {
    m->window   = window;
    m->device   = device;
    m->context  = context;
    m->settings = loadSettings();
    update::cleanupOld();
    setLanguage(m->settings.lang.value_or(systemLanguage()));
    fonts::setSimplified(language() == Lang::Hans);
    m->preview.init(device, context);
    m->watcher.enable(m->settings.autoReload);
    m->keymap.load(m->settings.keys);
    m->loadSources();
    DragAcceptFiles(window, TRUE);
}

void StudioApp::shutdown() {
    m->savePartsNow();
    m->dropBake();
    m->oldBakes.clear(); // (waits for them)
    m->preview.shutdown();
}

void StudioApp::beforeFrame() {
    m->preview.flush();
    m->iconBudget = 6;
    if (m->pendingOpen) {
        auto p = *m->pendingOpen;
        m->pendingOpen.reset();
        m->performOpen(p);
    }
    m->takeBake();
    if (m->partSaveAt > 0 && ImGui::GetTime() > m->partSaveAt && m->gizmoAxis < 0 && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) m->savePartsNow();
    if (!m->baking && m->rebakeAgain) {
        m->rebakeAgain = false;
        m->startBake();
    }
    if (m->rebakeAt > 0 && ImGui::GetTime() > m->rebakeAt) {
        m->rebakeAt = 0;
        m->startBake();
    }
    if (!m->baking && m->watcher.takeChange() && m->pack) { // (a change during a bake waits for its end, it is not forgotten)
        m->performOpen(m->pack->path);
        m->setMessage(T().reloaded, false);
    }
    m->gameTick(); // between frames: it can let go of a picture the last frame drew
}

float StudioApp::uiScale() const { return m->settings.uiScale; }

void StudioApp::openPath(fs::path const& path) { m->open(path); }

void StudioApp::dropFiles(std::vector<fs::path> const& files) {
    bool assets = false;
    for (auto const& f : files) {
        std::wstring ext = f.extension().wstring();
        std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);
        assets |= ext == L".png" || ext == L".bbmodel" || ext == L".json";
    }
    if (assets) m->importImages(files);
    else if (!files.empty()) m->open(files.front());
}

void StudioApp::select(std::string const& block, int index) {
    m->chooseBlock(block);
    auto const& all = statesOf(block).all;
    if (!all.empty()) m->jstate = all[size_t(std::clamp(index, 0, int(all.size()) - 1))];
    m->viewDirty = true;
}

void StudioApp::reloadNames() { m->loadNames(); }

void StudioApp::showTab(std::string const& tab) {
    if (tab == "textures") m->show(Impl::Textures);
    else if (tab == "models") m->show(Impl::Models);
    else if (tab == "check") m->show(Impl::Check);
    else if (tab == "ingame") m->show(Impl::Game);
    else if (tab == "reset") m->layoutReset = true;
    else if (tab == "hide-left") m->settings.panels[0] = m->settings.panels[1] = m->settings.panels[2] = false;
    else if (tab == "game") m->gameView = true, m->viewDirty = true;
    else if (tab == "light") m->setMode(3);
    else if (tab == "ctm") m->setMode(5);
    else if (tab == "cit") m->setMode(6);
    else if (tab == "paint") m->setMode(2);
    else if (tab == "model") m->setMode(1);
    else m->show(Impl::Blocks);
}

void StudioApp::openDialog(std::string const& name) {
    if (name == "live") m->liveOpen = true;
    else if (name == "web") m->startWebExport();
    else if (name == "game-shot") m->takeGameShot();
    else if (name.starts_with("code:")) m->openCode(name.substr(5));
    else if (name.starts_with("model-json:")) m->openModelJson(name.substr(11));
    else if (name == "files") m->show(Impl::Textures);
    else if (name.starts_with("dump-texture:")) { // dump-texture:<game path>|<out.png>
        auto const bar = name.find('|');
        if (m->game && bar != std::string::npos)
            if (auto img = m->game->image(name.substr(13, bar - 13))) writeFile(pathOf(name.substr(bar + 1)), java::encodePng(*img));
    } else if (name.starts_with("list-textures:")) { // the game's picture paths
        std::ofstream out(pathOf(name.substr(14)));
        if (m->game)
            for (auto const& pth : m->game->paths()) out << pth << std::endl;
    } else if (name.starts_with("list-noshape:")) { // every block drawn as a plain cube, for finding missing shapes
        std::ofstream out(pathOf(name.substr(13)));
        for (auto const& b : javaBlocks()) {
            State st;
            for (auto const& [k, v] : statesOf(b).props) st[k] = v.front();
            if (!m->shapeOf(b, st)) out << b << std::endl;
        }
    } else if (name == "settings") m->settingsOpen = true;
    else if (name == "update") m->startUpdateCheck(true);
    else if (name == "manual" || name.starts_with("manual:")) openManual(name.size() > 7 ? name.c_str() + 7 : nullptr);
    else if (name == "addblock") m->startAddBlock();
    else if (name.starts_with("ctm:")) { // ctm:rule=<part of its path>,shape=<n>,wizard=<block>|<method>|<border>
        if (!m->ctmLoaded) m->loadCtmRules();
        std::string rest = name.substr(4);
        while (!rest.empty()) {
            auto const        comma = rest.find(',');
            std::string const kv    = rest.substr(0, comma);
            rest                    = comma == std::string::npos ? std::string{} : rest.substr(comma + 1);
            auto const        eq    = kv.find('=');
            if (eq == std::string::npos) continue;
            std::string const k = kv.substr(0, eq), v = kv.substr(eq + 1);
            if (k == "rule") {
                for (size_t i = 0; i < m->ctmRules.size(); ++i)
                    if (m->ctmRules[i].path.find(v) != std::string::npos) {
                        m->ctmSel = int(i), m->ctmDirty = true;
                        break;
                    }
            } else if (k == "shape") m->ctmShape = std::stoi(v), m->ctmDirty = true, m->ctmFrame = true;
            else if (k == "wizard") {
                m->startCtmWizard();
                auto const b1 = v.find('|'), b2 = v.find('|', b1 + 1);
                m->ctmWizBlock   = v.substr(0, b1);
                m->ctmWizTexture = m->blockTexture(m->ctmWizBlock);
                std::snprintf(m->ctmWizFolder, sizeof(m->ctmWizFolder), "%s", m->ctmWizBlock.c_str());
                if (b1 != std::string::npos) m->ctmWizMethod = std::stoi(v.substr(b1 + 1, b2 - b1 - 1));
                if (b2 != std::string::npos) m->ctmWizBorder = std::stoi(v.substr(b2 + 1));
            }
        }
    }
    else if (name.starts_with("cit:")) { // cit:rule=<part of its path>,item=<id>,name=<text>,damage=<n>,count=<n>,enchant=<id>:<lvl>,wizard=<item>|<kind>|<arg>
        if (!m->citLoaded) m->loadCitRules();
        std::string rest = name.substr(4);
        bool        stackSet = false;
        while (!rest.empty()) {
            auto const        comma = rest.find(',');
            std::string const kv    = rest.substr(0, comma);
            rest                    = comma == std::string::npos ? std::string{} : rest.substr(comma + 1);
            auto const        eq    = kv.find('=');
            if (eq == std::string::npos) continue;
            std::string const k = kv.substr(0, eq), v = kv.substr(eq + 1);
            if (k == "rule") {
                for (size_t i = 0; i < m->citRules.size(); ++i)
                    if (m->citRules[i].path.find(v) != std::string::npos) {
                        m->citSel = int(i);
                        break;
                    }
            } else if (k == "item" || k == "name" || k == "damage" || k == "count" || k == "enchant") {
                if (!stackSet) {
                    if (auto const* f = m->citRule(); f && f->rule) m->citStack = m->stackFor(*f->rule), m->citStackFor = f->path;
                    stackSet = true;
                }
                auto& st = m->citStack;
                if (k == "item") st.id = v;
                else if (k == "name") st.named = true, st.name = v;
                else if (k == "damage") st.damage = std::stoi(v);
                else if (k == "count") st.count = std::stoi(v);
                else if (auto c = v.find(':'); c != std::string::npos) st.enchants[v.substr(0, c)] = std::stoi(v.substr(c + 1));
            } else if (k == "make3d") { // the chosen rule's icon made into a 3D model
                if (auto const* f = m->citRule(); f && f->rule) m->citForm = citkit::formOf(f->text), m->citFormFor = f->path, m->makeCitModel(*f);
            } else if (k == "wizard") {
                m->startCitWizard();
                auto const b1 = v.find('|'), b2 = v.find('|', b1 + 1);
                m->citWizItem = v.substr(0, b1);
                if (m->citWizItem.starts_with("3d:")) m->citWizItem.erase(0, 3), m->citWiz3D = true, m->citWizDepth = 2.f; // test: 3D models
                std::snprintf(m->citWizFolder, sizeof(m->citWizFolder), "%s", m->citWizItem.c_str());
                if (b1 != std::string::npos) m->citWizKind = std::stoi(v.substr(b1 + 1, b2 - b1 - 1));
                if (b2 != std::string::npos) {
                    std::string const arg = v.substr(b2 + 1);
                    if (m->citWizKind == 0) std::snprintf(m->citWizName, sizeof(m->citWizName), "%s", arg.c_str());
                    else if (m->citWizKind == 1) m->citWizStages = std::stoi(arg);
                    else if (m->citWizKind == 2)
                        for (size_t a = 0; a < arg.size();) {
                            auto const plus = arg.find('+', a);
                            m->citWizEnchants.insert(arg.substr(a, plus - a));
                            a = plus == std::string::npos ? arg.size() : plus + 1;
                        }
                }
            }
        }
    }
    else if (name == "newpack") m->startNewPack();
    else if (name.starts_with("export:")) m->exportPackTo(pathOf(name.substr(7)));
    else if (name.starts_with("rename-texture:")) m->askRename(false, name.substr(15));
    else if (name.starts_with("rename-model:")) m->askRename(true, name.substr(13));
    else if (name.starts_with("take-out:")) m->takeOut(name.substr(9));
    else if (name.starts_with("paint:")) m->openPainter(name.substr(6));
    else if (name.starts_with("canvas:")) m->openPainter(name.substr(7));
    else if (name.starts_with("model:")) m->modelPreview = name.substr(6), m->javaBlock.clear(), m->viewDirty = true;
    else if (name.starts_with("parts:")) m->startEditing(name.substr(6));
    else if (name == "parts-own") m->makeEditable();
    else if (name.starts_with("select-part:")) m->selPart = std::stoi(name.substr(12)), m->tool = 0;
    else if (name == "resize") m->gizmoMode = 1;
    else if (name == "rotate") m->gizmoMode = 2;
    else if (name == "local") m->settings.gizmoLocal = true;
    else if (name == "flat") m->flatView = true;
    else if (name == "apply-directions" && m->bs) {
        std::string error;
        if (applyToDirections(*m->bs, m->javaBlock, m->jstate, directionProperty(statesOf(m->javaBlock)), error) > 0) m->saveState();
    } else if (name == "add-to-pack") {
        std::string note;
        if (startBlock(m->pack->folder, m->src, m->store, m->javaBlock, note)) m->selectAfterOpen = m->javaBlock, m->reload();
    }
}

void StudioApp::pickAt(float fx, float fy) { m->testPick = ImVec2(fx, fy); }

bool StudioApp::addBlockForTest(std::string const& javaBlock, std::string const& texture) {
    if (!m->editable()) return false;
    m->addJava = javaBlock;
    m->addKind = 0;
    if (texture.starts_with("flat:")) {
        m->addKind = 1, m->addFlat = 0, m->addCustom = false;
        m->addSlots = {texture.substr(5)};
    } else if (texture.starts_with("model:")) {
        m->addCustom = true;
        m->addModel  = texture.substr(6);
    } else {
        m->addCustom = false;
        m->addShape  = Shape::All;
        m->addSlots  = {texture};
        // "front:a,b,c", "column:a,b", "ends:a,b,c": the other shapes, a texture for each slot
        for (auto const& [word, shape] : {std::pair{"front:", Shape::Orientable}, {"column:", Shape::Column}, {"ends:", Shape::BottomTop}})
            if (texture.starts_with(word)) {
                m->addShape = shape, m->addSlots.clear();
                std::stringstream names(texture.substr(std::strlen(word)));
                for (std::string n; std::getline(names, n, ',');) m->addSlots.push_back(n);
            }
    }
    m->finishAddBlock();
    return true;
}

bool StudioApp::busy() const { return m->baking || m->pendingOpen.has_value() || m->webJob != nullptr; }

void StudioApp::importPbr(fs::path const& dir) { m->pbrImportFrom(dir); }

// Every vanilla block as the preview draws it, in every state: "<how> <block> <faces> <missing> <Bedrock name>"
// for the default state, then what is missing in any state (a picture's name, or a model's).
bool StudioApp::scanVanilla(fs::path const& out) {
    auto& a = *m;
    std::vector<std::string> blocks;
    for (auto const table = java::mappings(); auto const& [b, v] : *table) blocks.push_back(b);
    std::sort(blocks.begin(), blocks.end());
    std::string text;
    for (auto const& b : blocks) {
        std::string kind;
        auto        draw = [&](State const& s) {
            int from = 0;
            if (auto t = a.src.readBlockstate(b, &from); t && Blockstate::parse(*t)) {
                kind = from == 1 ? "pack" : from == 2 ? "java" : "models";
                return a.drawBlockstate(*Blockstate::parse(*t), from, b, s);
            }
            if (auto shape = a.shapeOf(b, s)) {
                kind = "shape";
                return drawPlacements(a.src, a.store, shape->placements, b, s);
            }
            kind = "cube";
            return drawBedrockCube(a.game.get(), a.store, b);
        };
        std::set<std::string> lost;
        auto                  missing = [&](Drawn const& d) {
            int n = int(d.missingModels.size());
            for (auto const& name : d.missingModels) lost.insert("model:" + name);
            for (size_t i = 0; i < d.quads.size(); ++i)
                if (!d.quads[i].tex || d.quads[i].tex->empty()) ++n, lost.insert(d.textures[i].empty() ? "(none)" : d.textures[i]);
            return n;
        };
        size_t states = 0, bad = 0, empty = 0;
        for (auto const& s : statesOf(b).all) {
            Drawn const d = draw(s);
            ++states, bad += missing(d) > 0, empty += d.quads.empty();
        }
        Drawn const d = draw(statesOf(b).defaults); // last: `kind` is the default state's
        text += std::format("{} {} {} {} {}", kind, b, d.quads.size(), missing(d), bedrockNameOf(b));
        if (bad) text += std::format(" | {} of {} states miss a picture:", bad, states);
        for (auto const& n : lost) text += " " + n;
        if (empty) text += std::format(" | {} of {} states draw nothing", empty, states);
        text += "\n";
    }
    return writeFile(out, text);
}

bool StudioApp::exportTo(fs::path const& out) {
    if (!m->editable()) return false;
    size_t files = 0;
    std::vector<std::string> unreadable;
    return exportMcpack(m->pack->folder, out, m->pack->title, files, unreadable);
}

bool StudioApp::exportWeb(fs::path const& out, std::string const& blocks, bool flatVanilla) {
    if (!m->pack || !m->baked) return false;
    WebOptions options;
    options.flatVanilla = flatVanilla;
    for (size_t i = 0; i < blocks.size();) {
        size_t const comma = std::min(blocks.find(',', i), blocks.size());
        options.blocks.insert(blocks.substr(i, comma - i));
        i = comma + 1;
    }
    auto const page = buildWebPage(m->webSource(), options);
    if (!page || (!page->blocks && !page->items) || !writeFile(out, page->html)) return false;
    tessera::ui::log::info("web page: {} bytes, {} blocks, {} looks, {} items, {} pictures, {} of the game's", page->html.size(), page->blocks, page->looks,
                           page->items, page->pictures, page->vanilla.size());
    return true;
}

void StudioApp::frame(float width, float height) {
    m->framePlace    = m->here();
    m->framePainting = m->painter.isOpen();
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize({width, height});
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::ColorConvertU32ToFloat4(ore::color::Panel));
    ImGui::Begin("##studio", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_MenuBar);
    ImGui::PopStyleColor();

    m->shortcuts();
    m->topBar(width);

    float const statusH = ImGui::GetTextLineHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y * 2;
    float const bodyH   = ImGui::GetContentRegionAvail().y - statusH;
    if (!m->pack) {
        ImGui::BeginChild("##start", {0, bodyH});
        m->startPage(ImGui::GetContentRegionAvail());
        ImGui::EndChild();
    } else {
        // Every panel docks here: tabs drag to rearrange, split or float, edges drag to resize.
        ImGuiID const dock  = ImGui::GetID("##dock");
        ImGuiID const pdock = ImGui::GetID("##dockPaint4"); // 4: colours 2 : layers 1 under the canvas
        ImGuiID const mdock = ImGui::GetID("##dockModel2");
        ImGuiID const ldock = ImGui::GetID("##dockLight");
        ImGuiID const cdock = ImGui::GetID("##dockCtm");
        ImGuiID const idock = ImGui::GetID("##dockCit");
        float const   strip = m->paintMode || m->modelMode || m->lightMode || m->ctmMode || m->citMode ? 0.f : m->drawerStrip(bodyH);
        float const   rstrip = m->paintMode ? m->pmStripWidth() : 0.f; // the paint layout's right drawer
        ImVec2 const  size{ImGui::GetContentRegionAvail().x - rstrip, bodyH};
        (void)strip;
        if (m->layoutReset || !ImGui::DockBuilderGetNode(dock)) {
            m->buildLayout(dock, size);
            m->layoutReset = false;
        }
        if (m->paintMode && (m->paintLayoutReset || !ImGui::DockBuilderGetNode(pdock))) {
            m->buildPaintLayout(pdock, size);
            m->paintLayoutReset = false;
        }
        if (m->modelMode && (m->modelLayoutReset || !ImGui::DockBuilderGetNode(mdock))) {
            m->buildModelLayout(mdock, size);
            m->modelLayoutReset = false;
        }
        if (m->lightMode && (m->lightLayoutReset || !ImGui::DockBuilderGetNode(ldock))) {
            m->buildLightLayout(ldock, size);
            m->lightLayoutReset = false;
        }
        if (m->ctmMode && (m->ctmLayoutReset || !ImGui::DockBuilderGetNode(cdock))) {
            m->buildCtmLayout(cdock, size);
            m->ctmLayoutReset = false;
        }
        if (m->citMode && (m->citLayoutReset || !ImGui::DockBuilderGetNode(idock))) {
            m->buildCitLayout(idock, size);
            m->citLayoutReset = false;
        }
        ImVec2 const  at     = ImGui::GetCursorPos();
        ImGuiID const active = m->paintMode ? pdock : m->modelMode ? mdock : m->lightMode ? ldock : m->ctmMode ? cdock : m->citMode ? idock : dock;
        // The other layouts stay as they were arranged (their windows are not shown meanwhile).
        for (ImGuiID d : {dock, pdock, mdock, ldock, cdock, idock})
            if (d != active && ImGui::DockBuilderGetNode(d)) ImGui::SetCursorPos(at), ImGui::DockSpace(d, size, ImGuiDockNodeFlags_KeepAliveOnly);
        ImGui::SetCursorPos(at);
        // Narrow edges on the tabs: five names beside each other keep their letters in a small window.
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {ore::s(4), ImGui::GetStyle().FramePadding.y});
        ImGui::DockSpace(active, size, ImGuiDockNodeFlags_None);
        ImGui::PopStyleVar();
        if (rstrip > 0) m->pmStrip(bodyH);
    }
    // Pictures changed by painting are uploaded again before the next frame.
    if (m->painter.takeChanged()) {
        m->preview.refresh(m->painter.image());
        if (auto const* f = m->painter.floating()) m->preview.refresh(f);
    }
    ImGui::Separator();
    m->statusBar();
    ImGui::End();
    if (m->pack) m->panels();
    if (m->pack) m->dockGuide();
    m->newPackDialog();
    m->newTextureDialog();
    m->addBlockDialog();
    m->settingsDialog();
    m->liveDialog();
    m->webDialog();
    m->closeDialog();
    m->importDialog();
    m->exportDialog();
    m->renameDialog();
    m->updateTick();
    m->updateDialog();
    drawManual();
    if (m->pack) m->liveTick();
    // Paintings save by themselves a moment after the last stroke, when chosen.
    if (m->painter.isOpen() && m->painter.dirty()) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) m->lastStroke = ImGui::GetTime();
        else if (m->settings.autoSave && !m->painter.floating() && ImGui::GetTime() - m->lastStroke > 2.0) m->savePainter();
    }
}

bool StudioApp::requestClose() {
    m->savePartsNow(); // (what fails is in the question)
    if (m->settings.autoSave && m->painter.isOpen() && m->painter.dirty()) m->savePainter();
    if (m->unsaved().empty()) return true;
    m->closeAsked = true;
    m->openAsked.reset();
    return false;
}

bool StudioApp::wantsQuit() const { return m->quitNow; }

int StudioApp::restFor() const {
    if (busy() || m->quitNow || !m->oldBakes.empty() || m->rebakeAt > 0 || m->partSaveAt > 0 || m->upd->phase == 1 || m->upd->check == 1) return 0;
    return m->viewMoves ? 45 : 100; // (animated pictures go at 20 steps a second)
}

void StudioApp::keepWindow(RECT const& normal, bool maximised) {
    std::array<int, 4> const now{int(normal.left), int(normal.top), int(normal.right), int(normal.bottom)};
    if (m->settings.window == now && m->settings.windowMax == maximised) return;
    m->settings.window = now, m->settings.windowMax = maximised;
    saveSettings(m->settings);
}

void StudioApp::checkForUpdates(std::string const& feed) {
    if (!feed.empty()) m->updFeed = feed;
    else if (!m->settings.updateCheck) return;
    m->startUpdateCheck(false);
}

void StudioApp::applyStyle(float scale) {
    tessera::ui::ore::applyStyle(scale);
    Impl::dockStyle(scale);
}

} // namespace tessera::studio
