#include "Settings.h"

#include "PackKit.h"

#include <Windows.h>
#include <shlobj.h>

#include <algorithm>

namespace tessera::studio {

namespace {

fs::path documents() {
    PWSTR    p = nullptr;
    fs::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &p))) out = fs::path(p);
    CoTaskMemFree(p);
    return out;
}

} // namespace

Settings defaultSettings() {
    Settings s;
    s.newPackDir = documents() / L"Tessera Studio";
    return s;
}

void Settings::remember(fs::path const& pack) {
    std::error_code ec;
    auto const      canon = fs::weakly_canonical(pack, ec);
    std::erase_if(recent, [&](fs::path const& p) { return fs::weakly_canonical(p, ec) == canon; });
    recent.insert(recent.begin(), pack);
    if (recent.size() > 10) recent.resize(10);
}

Settings loadSettings() {
    Settings s = defaultSettings();
    auto     text = readFile(dataDir() / "settings.json");
    if (!text) return s;
    auto j = Json::parse(*text, nullptr, false);
    if (!j.is_object()) return s;
    std::string const l = j.value("language", std::string{});
    if (l == "zh_Hant") s.lang = Lang::Hant;
    else if (l == "zh_Hans") s.lang = Lang::Hans;
    else if (l == "en") s.lang = Lang::En;
    s.uiScale    = std::clamp(j.value("uiScale", 1.0f), 0.75f, 2.0f);
    s.autoReload = j.value("autoReload", true);
    s.autoSave   = j.value("autoSave", false);
    s.editor     = pathOf(j.value("editor", std::string{}));
    if (auto b = j.find("background"); b != j.end() && b->is_array() && b->size() == 3)
        for (size_t i = 0; i < 3; ++i) s.background[i] = std::clamp((*b)[i].get<float>(), 0.f, 1.f);
    s.grid          = j.value("grid", true);
    s.outline       = j.value("outline", true);
    s.axes          = j.value("axes", true);
    s.gizmoStyle    = std::clamp(j.value("gizmoStyle", 1), 0, 2);
    s.gizmoSize     = std::clamp(j.value("gizmoSize", 1.0f), 0.5f, 2.5f);
    s.gizmoLocal    = j.value("gizmoLocal", false);
    s.drawerShut    = j.value("drawerShut", false);
    s.pmHidden      = j.value("pmHidden", 0);
    s.pmDrawer      = j.value("pmDrawer", 0);
    s.drawerAuto    = j.value("drawerAuto", true);
    s.drawerOnMode  = j.value("drawerOnMode", true);
    s.moveStep      = std::clamp(j.value("moveStep", 1.0f), 0.0f, 16.0f);
    if (auto k = j.find("keys"); k != j.end() && k->is_object())
        for (auto const& [a, c] : k->items())
            if (c.is_string()) s.keys[a] = c.get<std::string>();
    if (auto p = j.find("panels"); p != j.end() && p->is_array())
        for (size_t i = 0; i < s.panels.size() && i < p->size(); ++i) s.panels[i] = (*p)[i].get<bool>();
    s.sensitivity   = std::clamp(j.value("sensitivity", 1.0f), 0.2f, 3.0f);
    s.invertX       = j.value("invertX", false);
    s.invertY       = j.value("invertY", false);
    s.useJava       = j.value("settingsVersion", 1) >= 2 && j.value("useJava", false);
    s.bedrockFolder = pathOf(j.value("bedrockFolder", std::string{}));
    s.liveGame      = pathOf(j.value("liveGame", std::string{}));
    s.liveAuto      = j.value("liveAuto", false);
    s.gameFollow    = j.value("gameFollow", true);
    if (auto sw = j.find("swatches"); sw != j.end() && sw->is_object())
        for (auto const& [k, v] : sw->items())
            if (v.is_array())
                for (auto const& c : v)
                    if (c.is_number_unsigned()) s.swatches[k].push_back(c.get<uint32_t>());
    s.gameAutoShot  = j.value("gameAutoShot", false);
    s.updateCheck   = j.value("updateCheck", true);
    s.updatePre     = j.value("updatePre", true);
    s.updateSkip    = j.value("updateSkip", std::string{});
    if (auto w = j.find("window"); w != j.end() && w->is_array() && w->size() == 4 && std::all_of(w->begin(), w->end(), [](Json const& v) { return v.is_number_integer(); }))
        s.window = {(*w)[0].get<int>(), (*w)[1].get<int>(), (*w)[2].get<int>(), (*w)[3].get<int>()};
    s.windowMax     = j.value("windowMax", false);
    if (auto r = j.find("recent"); r != j.end() && r->is_array())
        for (auto const& p : *r)
            if (p.is_string()) s.recent.push_back(pathOf(p.get<std::string>()));
    if (std::string const d = j.value("newPackDir", std::string{}); !d.empty()) s.newPackDir = pathOf(d);
    return s;
}

void saveSettings(Settings const& s) {
    Json j = Json::object();
    if (s.lang) j["language"] = *s.lang == Lang::Hant ? "zh_Hant" : *s.lang == Lang::Hans ? "zh_Hans" : "en";
    j["uiScale"]       = s.uiScale;
    j["autoReload"]    = s.autoReload;
    j["autoSave"]      = s.autoSave;
    j["editor"]        = u8(s.editor);
    j["background"]    = {s.background[0], s.background[1], s.background[2]};
    j["grid"]          = s.grid;
    j["outline"]       = s.outline;
    j["axes"]          = s.axes;
    j["gizmoStyle"]    = s.gizmoStyle;
    j["gizmoSize"]     = s.gizmoSize;
    j["gizmoLocal"]    = s.gizmoLocal;
    j["drawerShut"]    = s.drawerShut;
    j["pmHidden"]      = s.pmHidden;
    j["pmDrawer"]      = s.pmDrawer;
    j["drawerAuto"]    = s.drawerAuto;
    j["drawerOnMode"]  = s.drawerOnMode;
    j["moveStep"]      = s.moveStep;
    j["keys"]          = s.keys;
    j["panels"]        = s.panels;
    j["sensitivity"]   = s.sensitivity;
    j["invertX"]       = s.invertX;
    j["invertY"]       = s.invertY;
    j["useJava"]       = s.useJava;
    j["settingsVersion"] = 2;
    j["bedrockFolder"] = u8(s.bedrockFolder);
    j["liveGame"]      = u8(s.liveGame);
    j["liveAuto"]      = s.liveAuto;
    j["gameFollow"]    = s.gameFollow;
    j["swatches"]      = s.swatches;
    j["gameAutoShot"]  = s.gameAutoShot;
    j["updateCheck"]   = s.updateCheck;
    j["updatePre"]     = s.updatePre;
    j["updateSkip"]    = s.updateSkip;
    if (s.window) j["window"] = *s.window, j["windowMax"] = s.windowMax;
    j["recent"]        = Json::array();
    for (auto const& p : s.recent) j["recent"].push_back(u8(p));
    j["newPackDir"] = u8(s.newPackDir);
    writeFile(dataDir() / "settings.json", j.dump(2));
}

} // namespace tessera::studio
