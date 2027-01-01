// Tessera Studio - a desktop editor for Tessera resource packs (Win32 + D3D11 + Dear ImGui).
//
// Command line (also for testing):
//   TesseraStudio.exe [pack folder or .mcpack]
//       --select <block>[:<n>]   pick that block's n-th rule once baked
//       --check                  show the Check tab
//       --lang zh_Hant|zh_Hans|en
//       --size <w>x<h>           window client size
//       --shot <file.png>        save the window once baked, then quit
//       --export <file.mcpack>   with --shot: also export the opened pack folder
//       --export-web <file.html> write the web preview once baked, then quit (exit code 1 if it failed);
//                                --web-blocks <a,b,...> only these Java blocks, --web-flat the game's own
//                                pictures as plain colours
//       --import <file.png>      import a texture (repeatable), then
//       --add-block <java>=<tex> add a block (one texture on every side), then
//       --delay <ms>             with --shot: wait at least this long first
//       --tab blocks|textures|check, --dialog settings|addblock|newpack, --pick <fx>,<fy> (a point of the preview)
#include "Manual.h"
#include "StudioApp.h"
#include "StudioText.h"
#include "Tables.h"
#include "BedrockVanilla.h"
#include "PackKit.h"
#include "Settings.h"

#include "core/java/JavaPack.h"
#include "ui/Fonts.h"
#include "ui/OreTheme.h"
#include "ui/UiCommon.h"

#include <Windows.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <dxgi.h>
#include <shellapi.h>

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include <algorithm>
#include <filesystem>
#include <map>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

#define STUDIO_WIDEN2(x) L##x
#define STUDIO_WIDEN(x) STUDIO_WIDEN2(x)

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {

using namespace tessera::studio;
namespace fs = std::filesystem;

ID3D11Device*           gDevice{};
ID3D11DeviceContext*    gContext{};
IDXGISwapChain*         gSwapChain{};
ID3D11RenderTargetView* gTarget{};
UINT                    gResizeW = 0, gResizeH = 0;
StudioApp*              gApp{};
bool                    gKeepWindow = false; // its place is remembered (not in test runs)

std::string toUtf8(std::wstring const& w) {
    if (w.empty()) return {};
    int const   n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

void createTarget() {
    ID3D11Texture2D* back{};
    gSwapChain->GetBuffer(0, IID_PPV_ARGS(&back));
    if (back) {
        gDevice->CreateRenderTargetView(back, nullptr, &gTarget);
        back->Release();
    }
}
void releaseTarget() {
    if (gTarget) gTarget->Release(), gTarget = nullptr;
}

bool createDevice(HWND hwnd) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount       = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage       = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow      = hwnd;
    sd.SampleDesc.Count  = 1;
    sd.Windowed          = TRUE;
    sd.SwapEffect        = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    D3D_FEATURE_LEVEL const levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    D3D_FEATURE_LEVEL       got{};
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2, D3D11_SDK_VERSION, &sd,
                                               &gSwapChain, &gDevice, &got, &gContext);
    if (hr == DXGI_ERROR_UNSUPPORTED)
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 2, D3D11_SDK_VERSION, &sd, &gSwapChain,
                                           &gDevice, &got, &gContext);
    if (FAILED(hr)) return false;
    createTarget();
    return true;
}

void destroyDevice() {
    releaseTarget();
    if (gSwapChain) gSwapChain->Release(), gSwapChain = nullptr;
    if (gContext) gContext->Release(), gContext = nullptr;
    if (gDevice) gDevice->Release(), gDevice = nullptr;
}

LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_CHAR && wParam >= 0x80 && (wParam < 0xD800 || wParam > 0xDFFF)) {
        wchar_t const w[2] = {wchar_t(wParam), 0};
        tessera::ui::fonts::note(toUtf8(w)); // typed CJK outside the preloaded set
    }
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam)) return 1;
    switch (msg) {
    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED) gResizeW = LOWORD(lParam), gResizeH = HIWORD(lParam);
        return 0;
    case WM_DROPFILES: {
        HDROP                 drop  = HDROP(wParam);
        UINT const            count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        std::vector<fs::path> files;
        for (UINT i = 0; i < count; ++i) {
            wchar_t path[MAX_PATH * 4]{};
            if (DragQueryFileW(drop, i, path, UINT(std::size(path)))) files.emplace_back(path);
        }
        DragFinish(drop);
        if (gApp) gApp->dropFiles(files);
        return 0;
    }
    case WM_GETMINMAXINFO: {
        auto* mm             = reinterpret_cast<MINMAXINFO*>(lParam);
        mm->ptMinTrackSize.x = 900;
        mm->ptMinTrackSize.y = 560;
        return 0;
    }
    case WM_SYSCOMMAND:
        if ((wParam & 0xFFF0) == SC_KEYMENU) return 0; // no Alt menu beep
        break;
    case WM_CLOSE:
        if (gApp && !gApp->requestClose()) return 0; // asked first
        break;
    case WM_DESTROY:
        if (WINDOWPLACEMENT wp{sizeof(wp)}; gApp && gKeepWindow && GetWindowPlacement(hwnd, &wp)) {
            // (counted from the work area, not the screen: a taskbar on the left or at the top moves it)
            if (MONITORINFO mi{sizeof(mi)}; GetMonitorInfoW(MonitorFromRect(&wp.rcNormalPosition, MONITOR_DEFAULTTONEAREST), &mi))
                OffsetRect(&wp.rcNormalPosition, mi.rcWork.left - mi.rcMonitor.left, mi.rcWork.top - mi.rcMonitor.top);
            gApp->keepWindow(wp.rcNormalPosition, wp.showCmd == SW_SHOWMAXIMIZED || (wp.showCmd == SW_SHOWMINIMIZED && (wp.flags & WPF_RESTORETOMAXIMIZED)));
        }
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool saveShot(fs::path const& file) {
    ID3D11Texture2D* back{};
    gSwapChain->GetBuffer(0, IID_PPV_ARGS(&back));
    if (!back) return false;
    D3D11_TEXTURE2D_DESC d{};
    back->GetDesc(&d);
    d.Usage          = D3D11_USAGE_STAGING;
    d.BindFlags      = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    d.MiscFlags      = 0;
    ID3D11Texture2D* staging{};
    gDevice->CreateTexture2D(&d, nullptr, &staging);
    bool ok = false;
    if (staging) {
        gContext->CopyResource(staging, back);
        D3D11_MAPPED_SUBRESOURCE map{};
        if (SUCCEEDED(gContext->Map(staging, 0, D3D11_MAP_READ, 0, &map))) {
            tessera::java::Image img;
            img.width  = int(d.Width);
            img.height = int(d.Height);
            img.pixels.resize(size_t(d.Width) * d.Height);
            for (UINT y = 0; y < d.Height; ++y) {
                auto const* row = reinterpret_cast<uint32_t const*>(static_cast<uint8_t const*>(map.pData) + size_t(y) * map.RowPitch);
                for (UINT x = 0; x < d.Width; ++x) img.pixels[size_t(y) * d.Width + x] = row[x] | 0xFF000000u;
            }
            gContext->Unmap(staging, 0);
            std::string const png = tessera::java::encodePng(img);
            std::ofstream     out(file, std::ios::binary);
            out << png;
            ok = bool(out);
        }
        staging->Release();
    }
    back->Release();
    return ok;
}

// A test script: input fed to ImGui frame by frame, with screenshots (--script <file>).
//   move x y | down l|r|m | up l|r|m | drag l|r|m x0 y0 x1 y1 [frames] | wheel d | key NAME [ctrl|shift]
//   wait frames | idle (until no bake or reload is pending) | shot file.png | type text
struct ScriptStep {
    std::string              op;
    std::vector<std::string> a;
};

std::vector<ScriptStep> loadScript(fs::path const& file) {
    std::vector<ScriptStep> out;
    std::ifstream           in(file);
    std::string             line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> w;
        size_t                   start = 0;
        while (start < line.size()) {
            size_t const sp = line.find(' ', start);
            w.push_back(line.substr(start, sp - start));
            if (sp == std::string::npos) break;
            start = sp + 1;
        }
        std::string const op = w[0];
        w.erase(w.begin());
        if (op == "drag" && w.size() >= 5) { // expands into moves, one per frame
            float const x0 = std::stof(w[1]), y0 = std::stof(w[2]), x1 = std::stof(w[3]), y1 = std::stof(w[4]);
            int const   n  = w.size() > 5 ? std::stoi(w[5]) : 20;
            out.push_back({"move", {w[1], w[2]}});
            out.push_back({"wait", {"1"}});
            out.push_back({"down", {w[0]}});
            out.push_back({"wait", {"1"}});
            for (int i = 1; i <= n; ++i) {
                out.push_back({"move", {std::to_string(x0 + (x1 - x0) * float(i) / float(n)), std::to_string(y0 + (y1 - y0) * float(i) / float(n))}});
                out.push_back({"wait", {"1"}});
            }
            out.push_back({"up", {w[0]}});
            out.push_back({"wait", {"2"}});
            continue;
        }
        out.push_back({op, w});
    }
    return out;
}

ImGuiKey keyNamed(std::string const& n) {
    static std::map<std::string, ImGuiKey> const keys = {
        {"Left", ImGuiKey_LeftArrow}, {"Right", ImGuiKey_RightArrow}, {"Up", ImGuiKey_UpArrow},   {"Down", ImGuiKey_DownArrow},
        {"Esc", ImGuiKey_Escape},     {"Enter", ImGuiKey_Enter},      {"Delete", ImGuiKey_Delete}, {"Home", ImGuiKey_Home},
        {"PageUp", ImGuiKey_PageUp},  {"PageDown", ImGuiKey_PageDown}, {"F5", ImGuiKey_F5},       {"Tab", ImGuiKey_Tab},
        {"F1", ImGuiKey_F1},          {"Backspace", ImGuiKey_Backspace}};
    if (auto it = keys.find(n); it != keys.end()) return it->second;
    if (n.size() == 1 && n[0] >= 'A' && n[0] <= 'Z') return ImGuiKey(ImGuiKey_A + (n[0] - 'A'));
    return ImGuiKey_None;
}

struct Args {
    std::optional<fs::path> open;
    std::optional<fs::path> shot;
    std::optional<fs::path> exportTo, exportWeb;
    std::string             webBlocks;
    bool                    webFlat = false;
    std::string             select;
    bool                    check = false;
    std::string             tab, dialog, addBlock;
    std::optional<std::pair<float, float>> pick;
    std::vector<fs::path>   import;
    int                     delayMs = 0;
    std::optional<fs::path> script;
    bool                    compare = false, noJava = false;
    std::optional<fs::path> rules; // --rules <report file>
    std::optional<fs::path> scan, pbrImport, dumpManual;
    std::string             lang, updateFeed;
    int                     w = 1440, h = 900;
    bool                    sized = false; // --size given
};

Args parseArgs() {
    Args   a;
    int    argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; i < argc; ++i) {
        std::wstring const s = argv[i];
        auto next            = [&]() -> std::wstring { return i + 1 < argc ? std::wstring(argv[++i]) : std::wstring(); };
        if (s == L"--shot") a.shot = fs::path(next());
        else if (s == L"--export") a.exportTo = fs::path(next());
        else if (s == L"--export-web") a.exportWeb = fs::path(next());
        else if (s == L"--web-blocks") a.webBlocks = toUtf8(next());
        else if (s == L"--web-flat") a.webFlat = true;
        else if (s == L"--select") a.select = toUtf8(next());
        else if (s == L"--check") a.check = true;
        else if (s == L"--tab") a.tab = toUtf8(next());
        else if (s == L"--delay") a.delayMs = _wtoi(next().c_str());
        else if (s == L"--script") a.script = fs::path(next());
        else if (s == L"--compare") a.compare = true;
        else if (s == L"--rules") a.rules = fs::path(next());
        else if (s == L"--scan") a.scan = fs::path(next());
        else if (s == L"--pbr-import") a.pbrImport = fs::path(next());
        else if (s == L"--dump-manual") a.dumpManual = fs::path(next());
        else if (s == L"--nojava") a.noJava = true;
        else if (s == L"--dialog") a.dialog = toUtf8(next());
        else if (s == L"--add-block") a.addBlock = toUtf8(next());
        else if (s == L"--import") a.import.push_back(fs::path(next()));
        else if (s == L"--pick") {
            std::wstring const v = next();
            float              x = 0.5f, y = 0.5f;
            swscanf_s(v.c_str(), L"%f,%f", &x, &y);
            a.pick = std::pair{x, y};
        }
        else if (s == L"--lang") a.lang = toUtf8(next());
        else if (s == L"--update-feed") a.updateFeed = toUtf8(next());
        else if (s == L"--size") {
            std::wstring const v = next();
            a.sized = swscanf_s(v.c_str(), L"%dx%d", &a.w, &a.h) == 2;
        } else if (!s.starts_with(L"--")) a.open = fs::path(s);
    }
    LocalFree(argv);
    return a;
}

} // namespace

namespace tessera::studio {
double compareWithBake(java::Assets const& pack, java::Assets const* jar, BedrockVanilla const* game);
size_t checkRuleFiles(java::Assets const& pack, std::string& report);
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    Args const args = parseArgs();
    if (args.dumpManual) { // --dump-manual <folder>: the manual as documents, one per language (the same words as the in-app one)
        std::error_code ec;
        fs::create_directories(*args.dumpManual, ec);
        bool ok = true;
        for (auto [lang, name] : {std::pair{Lang::Hant, "manual.zh_Hant.md"}, std::pair{Lang::Hans, "manual.zh_Hans.md"}, std::pair{Lang::En, "manual.en.md"}}) {
            std::ofstream out(*args.dumpManual / name, std::ios::binary);
            out << manualMarkdown(lang);
            ok = ok && bool(out);
        }
        return ok ? 0 : 1;
    }
    bool const tables = loadTables();
    if (args.rules) { // <pack> --rules <report file>: the settings forms of its rule files, read and written back
        OpenError     err{};
        auto          pack = args.open ? openPack(*args.open, err) : std::nullopt;
        std::string   report;
        size_t const  bad = pack ? checkRuleFiles(*pack->assets, report) : 1;
        std::ofstream(*args.rules, std::ios::binary) << report;
        return bad ? 1 : 0;
    }
    if (args.compare) { // --compare <pack> [--nojava]: the editor's drawing against the bake, to the log
        OpenError err{};
        auto      pack = openPack(*args.open, err);
        fs::path  jarPath;
        auto      jar  = args.noJava ? nullptr : openVanilla(jarPath);
        auto      game = BedrockVanilla::find();
        double const r = pack ? compareWithBake(*pack->assets, jar.get(), game.get()) : 0;
        return r >= 0.999 ? 0 : 1;
    }

    WNDCLASSEXW wc{sizeof(wc)};
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = wndProc;
    wc.hInstance     = instance;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon         = LoadIconW(instance, MAKEINTRESOURCEW(1)); // src/app.rc
    wc.hIconSm       = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                                  GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    wc.lpszClassName = L"TesseraStudio";
    RegisterClassExW(&wc);

    UINT const dpi   = GetDpiForSystem();
    float      scale = float(dpi) / 96.f;
    RECT       rc{0, 0, LONG(float(args.w) * (args.shot || args.script ? 1.f : scale)), LONG(float(args.h) * (args.shot || args.script ? 1.f : scale))};
    AdjustWindowRectExForDpi(&rc, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
    int  left = CW_USEDEFAULT, top = CW_USEDEFAULT;
    bool maximised = false;
    gKeepWindow    = !args.shot && !args.script && !args.exportWeb && !args.sized;
    if (gKeepWindow) {
        Settings const    kept = loadSettings();
        MONITORINFO       mi{sizeof(mi)};
        HMONITOR          on = nullptr;
        if (kept.window) {
            RECT const was{(*kept.window)[0], (*kept.window)[1], (*kept.window)[2], (*kept.window)[3]};
            if (was.right > was.left && was.bottom > was.top && (on = MonitorFromRect(&was, MONITOR_DEFAULTTONULL))) rc = was, maximised = kept.windowMax;
        }
        bool const same = on != nullptr; // (its screen may be gone: then as on the first start)
        if (!on) on = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
        if (GetMonitorInfoW(on, &mi)) { // never larger than the screen has room for, and wholly on it
            RECT const& a = mi.rcWork;
            LONG const  w = std::min(rc.right - rc.left, a.right - a.left), h = std::min(rc.bottom - rc.top, a.bottom - a.top);
            left = int(same ? std::clamp(rc.left, a.left, a.right - w) : a.left + (a.right - a.left - w) / 2);
            top  = int(same ? std::clamp(rc.top, a.top, a.bottom - h) : a.top + (a.bottom - a.top - h) / 2);
            rc   = {0, 0, w, h};
        }
    }
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"Tessera Studio " STUDIO_WIDEN(TESSERA_STUDIO_VERSION), WS_OVERLAPPEDWINDOW, left,
                                top, rc.right - rc.left, rc.bottom - rc.top, nullptr, nullptr, instance, nullptr);
    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
    if (!createDevice(hwnd)) {
        MessageBoxW(hwnd, L"Direct3D 11 could not start.", L"Tessera Studio", MB_ICONERROR);
        return 1;
    }
    bool const unseen = args.exportWeb && !args.shot && !args.script; // nothing to look at, and a minimised window would wait for ever
    if (maximised && (show == SW_SHOWNORMAL || show == SW_SHOWDEFAULT || show == SW_SHOW)) show = SW_SHOWMAXIMIZED;
    ShowWindow(hwnd, unseen ? SW_HIDE : args.shot || args.script ? SW_SHOWNOACTIVATE : show);
    if (!unseen) UpdateWindow(hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io    = ImGui::GetIO();
    // The panel layout is kept between runs.
    static std::string const layoutIni = [] {
        auto const s = (dataDir() / "layout.ini").u8string();
        return std::string(s.begin(), s.end());
    }();
    std::error_code mkdirError;
    fs::create_directories(dataDir(), mkdirError);
    io.IniFilename = args.shot || args.script || args.exportWeb ? nullptr : layoutIni.c_str();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.ConfigDockingTransparentPayload = false; // a dragged panel stays solid (see-through let the panels under it show through its picture)
    io.ConfigDockingWithShift          = true;  // plain drags use the studio's big drop zones; Shift shows ImGui's small targets
    // Arrow keys move the 3D view, so keyboard navigation of the window stays off.
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(gDevice, gContext);

    StudioApp app;
    gApp = &app;
    if (!tables && !args.shot && !args.script && !args.exportWeb) {
        Lang const l = language();
        MessageBoxW(hwnd, l == Lang::Hant ? L"方塊對照表讀不出來，方塊清單會是空的。原因在 %LOCALAPPDATA%\\TesseraStudio\\studio.log。"
                        : l == Lang::Hans ? L"方块对照表读不出来，方块列表会是空的。原因在 %LOCALAPPDATA%\\TesseraStudio\\studio.log。"
                                          : L"The block tables could not be read: no block can be listed. The reason is in %LOCALAPPDATA%\\TesseraStudio\\studio.log.",
                    L"Tessera Studio", MB_ICONWARNING);
    }
    app.init(hwnd, gDevice, gContext);
    if (args.lang == "zh_Hant") setLanguage(Lang::Hant);
    else if (args.lang == "zh_Hans") setLanguage(Lang::Hans);
    else if (args.lang == "en") setLanguage(Lang::En);
    tessera::ui::fonts::setSimplified(language() == Lang::Hans);
    if (!args.lang.empty()) app.reloadNames(); // init() loaded them in the settings' language
    if (args.open) app.openPath(*args.open);
    if (args.check) app.showTab("check");
    if (!args.updateFeed.empty() || (!args.shot && !args.script && !args.exportWeb)) app.checkForUpdates(args.updateFeed);

    ULONGLONG const started = GetTickCount64();
    std::vector<ScriptStep> script = args.script ? loadScript(*args.script) : std::vector<ScriptStep>{};
    size_t                  scriptAt = 0;
    int                     scriptWait = 0;
    ImVec2                  scriptMouse{-1, -1};
    float           styleScale = 0;
    RECT            lastClient{0, 0, args.w, args.h}; // the size before the window was minimized
    int   step       = 0; // test steps, each after the bake before it is done
    bool  selected   = args.select.empty() && args.import.empty() && args.addBlock.empty() && args.tab.empty() && args.dialog.empty() && !args.pick;
    int   settled    = 0;
    bool  done       = false;
    int   exitCode   = 0;
    ULONGLONG touchedAt = started; // the last message (mouse, keys, the window itself)
    while (!done) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            touchedAt = GetTickCount64();
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) done = true;
        }
        if (done) break;
        if (app.wantsQuit()) {
            DestroyWindow(hwnd);
            continue;
        }
        // Minimized: nothing to draw. A test run goes on at its last size instead: it must end by itself, and
        // whoever sits at the computer may well put its window away.
        bool const iconic = IsIconic(hwnd);
        if (iconic && !args.shot && !args.script) {
            Sleep(30);
            continue;
        }
        if (gResizeW && gResizeH) {
            releaseTarget();
            gSwapChain->ResizeBuffers(0, gResizeW, gResizeH, DXGI_FORMAT_UNKNOWN, 0);
            gResizeW = gResizeH = 0;
            createTarget();
        }

        scale = float(GetDpiForWindow(hwnd)) / 96.f;
        if (args.shot || args.script) scale = 1.f;
        scale *= app.uiScale();
        if (tessera::ui::fonts::update(scale)) ImGui_ImplDX11_InvalidateDeviceObjects();
        if (styleScale != scale) {
            app.applyStyle(scale);
            styleScale = scale;
        }
        app.beforeFrame();
        if (!selected && !app.busy()) {
            if (step == 0) {
                if (!args.import.empty()) app.dropFiles(args.import);
                step = 1;
            } else if (step == 1) {
                if (!args.addBlock.empty()) {
                    auto const eq = args.addBlock.find('=');
                    if (eq != std::string::npos) app.addBlockForTest(args.addBlock.substr(0, eq), args.addBlock.substr(eq + 1));
                }
                step = 2;
            } else {
                if (!args.select.empty()) {
                    std::string block = args.select;
                    int         index = 0;
                    if (auto c = block.rfind(':'); c != std::string::npos) {
                        index = std::atoi(block.c_str() + c + 1);
                        block.resize(c);
                    }
                    app.select(block, index);
                }
                if (!args.tab.empty()) app.showTab(args.tab);
                if (!args.dialog.empty()) app.openDialog(args.dialog);
                if (args.pick) app.pickAt(args.pick->first, args.pick->second);
                selected = true;
            }
        }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        if (iconic) ImGui::GetIO().DisplaySize = {float(lastClient.right), float(lastClient.bottom)};
        std::optional<fs::path> shotNow;
        if (!script.empty() && selected && !app.busy()) {
            ImGuiIO& sio = ImGui::GetIO();
            // The backend reads the real cursor while the window has focus: keep the script's position.
            if (scriptMouse.x >= 0) sio.AddMousePosEvent(scriptMouse.x, scriptMouse.y);
            if (scriptWait > 0) --scriptWait;
            while (scriptWait == 0 && scriptAt < script.size()) {
                auto const& st  = script[scriptAt++];
                auto        btn = [&](std::string const& b) { return b == "r" ? 1 : b == "m" ? 2 : 0; };
                if (st.op == "move") {
                    scriptMouse = {std::stof(st.a[0]), std::stof(st.a[1])};
                    sio.AddMousePosEvent(scriptMouse.x, scriptMouse.y);
                }
                else if (st.op == "down") sio.AddMouseButtonEvent(btn(st.a[0]), true);
                else if (st.op == "up") sio.AddMouseButtonEvent(btn(st.a[0]), false);
                else if (st.op == "wheel") sio.AddMouseWheelEvent(0, std::stof(st.a[0]));
                else if (st.op == "type") sio.AddInputCharactersUTF8(st.a.empty() ? "" : st.a[0].c_str());
                else if (st.op == "key") {
                    bool const ctrl = st.a.size() > 1 && st.a[1] == "ctrl", shift = st.a.size() > 1 && st.a[1] == "shift";
                    if (ctrl) sio.AddKeyEvent(ImGuiMod_Ctrl, true);
                    if (shift) sio.AddKeyEvent(ImGuiMod_Shift, true);
                    sio.AddKeyEvent(keyNamed(st.a[0]), true);
                    script.insert(script.begin() + long(scriptAt), {{"wait", {"2"}}, {"keyup", st.a}});
                } else if (st.op == "keyup") {
                    sio.AddKeyEvent(keyNamed(st.a[0]), false);
                    if (st.a.size() > 1) sio.AddKeyEvent(st.a[1] == "ctrl" ? ImGuiMod_Ctrl : ImGuiMod_Shift, false);
                } else if (st.op == "close") PostMessageW(hwnd, WM_CLOSE, 0, 0);
                else if (st.op == "wait") scriptWait = std::max(1, std::stoi(st.a[0]));
                else if (st.op == "idle") scriptWait = 3; // busy() holds the script until bakes and reloads are done
                else if (st.op == "shot") {
                    shotNow    = pathOf(st.a[0]);
                    scriptWait = 1;
                }
            }
            if (scriptAt >= script.size() && scriptWait == 0) done = true;
        }
        ImGui::NewFrame();
        RECT client{};
        GetClientRect(hwnd, &client);
        if (iconic) client = lastClient;
        else lastClient = client;
        app.frame(float(client.right), float(client.bottom));
        ImGui::Render();

        float const clear[4] = {0.19f, 0.196f, 0.2f, 1};
        gContext->OMSetRenderTargets(1, &gTarget, nullptr);
        gContext->ClearRenderTargetView(gTarget, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        if (shotNow) saveShot(*shotNow);

        if (args.scan && !app.busy() && selected) app.scanVanilla(*args.scan), done = true;
        if (static bool pbrDone = false; args.pbrImport && !pbrDone && !app.busy() && selected) app.importPbr(*args.pbrImport), pbrDone = true;
        if (args.shot && !app.busy() && selected && ++settled >= 6 && GetTickCount64() - started >= ULONGLONG(args.delayMs)) { // a few frames so fonts and layout settle
            saveShot(*args.shot);
            if (args.exportTo && !app.exportTo(*args.exportTo)) tessera::ui::log::error("export failed");
            done = true;
        }
        if (args.exportWeb && !app.busy() && selected && (!args.shot || done)) {
            if (!app.exportWeb(*args.exportWeb, args.webBlocks, args.webFlat)) tessera::ui::log::error("web export failed"), exitCode = 1;
            done = true;
        }
        gSwapChain->Present(1, 0);
        // Nobody at it and nothing going on: a few frames a second are enough. Any message wakes it at once.
        if (gKeepWindow && !done && GetTickCount64() - touchedAt > 1000)
            if (int const rest = app.restFor()) MsgWaitForMultipleObjectsEx(0, nullptr, DWORD(rest), QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    }

    app.shutdown();
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    destroyDevice();
    DestroyWindow(hwnd);
    CoUninitialize();
    return exitCode;
}
