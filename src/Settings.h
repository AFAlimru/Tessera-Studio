// Tessera Studio - the editor's own settings (%LOCALAPPDATA%\TesseraStudio\settings.json).
#pragma once

#include "StudioText.h"

#include <array>
#include <map>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace tessera::studio {

struct Settings {
    std::optional<Lang> lang;           // empty: the system's
    float               uiScale    = 1.0f;
    bool                autoReload = true;
    bool                autoSave   = false; // paintings saved by themselves (else asked on closing)
    std::filesystem::path editor;       // empty: the system's "edit" for PNG
    // preview
    std::array<float, 3> background{0.11f, 0.115f, 0.125f};
    bool                 grid        = true;
    bool                 outline     = true;
    bool                 axes        = true;
    // part handles
    int   gizmoStyle = 1;     // 0 arrows, 1 Unity style (arrows, plane handles, rings), 2 thin lines
    float gizmoSize  = 1.0f;
    bool  drawerShut = false;
    int   pmHidden = 0, pmDrawer = 0; // paint panels (bits): hidden, in the right drawer
    bool  drawerOnMode = true; // it closes when another mode (model, paint, light, game) or the canvas opens
    bool  drawerAuto = true;  // it closes by itself once work starts in the view or the panels on the right // the blocks / models / textures drawer is closed
    bool  gizmoLocal = false; // arrows follow the block's facing
    float moveStep   = 1.0f;  // pixels per drag step (0: free)
    std::map<std::string, std::string> keys; // changed shortcuts: action -> "Ctrl+N"
    // Which panels are shown: blocks, models, textures, preview, canvas, details, paint, check, elements, files, code, game.
    std::array<bool, 12> panels{true, true, true, true, true, true, true, true, true, true, true, true};
    float                sensitivity = 1.0f;
    bool                 invertX     = false;
    bool                 invertY     = false;
    // sources
    bool                  useJava = false; // an installed Java Edition, read for reference only when chosen
    std::filesystem::path bedrockFolder; // empty: find automatically
    std::filesystem::path liveGame;      // the game shown live (its mods/Tessera folder); empty: none
    bool                  updateCheck = true;  // look for a newer version on start
    bool                  updatePre   = true;  // offer test versions (prereleases) too
    std::string           updateSkip;          // a version the user chose to skip ("v0.1.0-alpha.2")
    std::map<std::string, std::vector<uint32_t>> swatches; // kept colours, by pack folder
    bool                  gameFollow   = true;  // F3+S in the game picks the block here
    bool                  gameAutoShot = false; // a picture of the game after each load
    bool                  liveAuto = false; // apply every save to the game at once (else on "Apply to the game")
    // the window as it was left: left, top, right, bottom (not maximised), and whether it was maximised
    std::optional<std::array<int, 4>> window;
    bool                              windowMax = false;
    // places
    std::vector<std::filesystem::path> recent;
    std::filesystem::path              newPackDir; // where new packs go

    void remember(std::filesystem::path const& pack);
};

Settings loadSettings();
void     saveSettings(Settings const& s);
Settings defaultSettings(); // keeps nothing of the user's places

} // namespace tessera::studio
