// Tessera Studio - the editor window's contents.
#pragma once

#include <Windows.h>
#include <d3d11.h>

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace tessera::studio {

class StudioApp {
public:
    StudioApp();
    ~StudioApp();

    void init(HWND window, ID3D11Device* device, ID3D11DeviceContext* context);
    void shutdown();

    // Between frames (before ImGui::NewFrame): finished bakes and file changes are taken in here.
    void beforeFrame();
    // Builds the whole window with ImGui.
    void frame(float width, float height);

    void  openPath(std::filesystem::path const& path);
    void  dropFiles(std::vector<std::filesystem::path> const& files);
    float uiScale() const;
    void  applyStyle(float scale);
    // Closing the window: false when the person is asked first (an unsaved painting).
    bool requestClose();
    bool wantsQuit() const;
    // How long the window may sleep when nobody touches it, in ms (0: something is going on).
    int  restFor() const;
    // Where the window is, for the next start (not maximised: left, top, right, bottom).
    void keepWindow(RECT const& normal, bool maximised);

    // Test aids (command line).
    void select(std::string const& block, int index);
    void showTab(std::string const& tab);     // "blocks" | "textures" | "check"
    void reloadNames();                       // block names again, after the language changed outside the settings page
    void openDialog(std::string const& name); // "settings" | "addblock" | "newpack"
    void pickAt(float fx, float fy);          // a point of the preview, 0..1
    bool addBlockForTest(std::string const& javaBlock, std::string const& texture);
    bool busy() const;
    bool exportTo(std::filesystem::path const& out);
    // The web preview page (WebExport.h). blocks: Java names with commas, empty for all.
    bool exportWeb(std::filesystem::path const& out, std::string const& blocks, bool flatVanilla);
    // Every vanilla block's default state as the editor draws it, one line each (--scan).
    bool scanVanilla(std::filesystem::path const& out);
    void importPbr(std::filesystem::path const& dir); // (tests) copies a LabPBR folder's maps in
    // Looks for a newer version (when allowed in the settings); `feed` replaces the GitHub address (tests).
    void checkForUpdates(std::string const& feed = {});

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

} // namespace tessera::studio
