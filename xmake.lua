add_rules("mode.debug", "mode.release")

set_project("Tessera Studio")
set_version("0.1.0")

-- Tessera itself (the baker, connected textures, item rules, the window theme) comes from the
-- submodule; point this at another checkout with `xmake f --tessera=<dir>`.
option("tessera")
    set_default("external/Tessera")
    set_showmenu(true)
    set_description("Path to the Tessera source tree")
option_end()

add_requires("nlohmann_json v3.12.0", "stb 2025.03.14", "zlib v1.3.2")
add_requires("imgui v1.91.9-docking", {configs = {shared = false, win32 = true, dx11 = true, freetype = false}})

if is_plat("windows") then
    set_runtimes("MD")
end

-- Same compiler as Tessera (clang-cl).
set_toolchains("clang-cl")

target("tessera_studio")
    set_kind("binary")
    set_basename("TesseraStudio")
    set_languages("c++20")
    add_cxflags("/utf-8", "/EHs")
    add_defines("NOMINMAX", "UNICODE", "_UNICODE", "TESSERA_STUDIO_VERSION=\"0.1.0-alpha.3\"")
    add_packages("nlohmann_json", "stb", "zlib", "imgui")
    add_syslinks("user32", "gdi32", "shell32", "ole32", "uuid", "d3d11", "dxgi", "d3dcompiler", "imm32", "dwmapi", "winhttp")
    add_ldflags("/SUBSYSTEM:WINDOWS", "/ENTRY:wWinMainCRTStartup", {force = true})
    add_files("src/*.cpp")
    add_files("src/app.rc") -- program icon
    on_load(function (target)
        local t = get_config("tessera") or "external/Tessera"
        if not path.is_absolute(t) then t = path.join(os.projectdir(), t) end
        target:add("includedirs", path.join(t, "src"), path.join(t, "include"), path.join(t, "third_party"), "src")
        target:add("files", path.join(t, "src/core/java/*.cpp"), path.join(t, "src/core/item/*.cpp"),
            path.join(t, "src/core/ctm/*.cpp"), path.join(t, "src/ui/Fonts.cpp"), path.join(t, "src/ui/OreTheme.cpp"))
    end)
