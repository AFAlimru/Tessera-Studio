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

-- StructGen: the library behind Tessera's block tables, and the tables. Fetched once by Tessera's own script
-- (external/Tessera/tools/fetch_structgen.ps1); TESSERA_SG_ROOT points at another copy.
local function tesseraDir()
    local t = get_config("tessera") or "external/Tessera"
    return path.is_absolute(t) and t or path.join(os.projectdir(), t)
end

target("tessera_studio")
    set_kind("binary")
    set_basename("TesseraStudio")
    set_languages("c++20")
    add_cxflags("/utf-8", "/EHs")
    add_defines("NOMINMAX", "UNICODE", "_UNICODE", "TESSERA_STUDIO_VERSION=\"0.1.0-alpha.4\"")
    add_packages("nlohmann_json", "stb", "zlib", "imgui")
    add_syslinks("user32", "gdi32", "shell32", "ole32", "uuid", "d3d11", "dxgi", "d3dcompiler", "imm32", "dwmapi", "winhttp")
    add_ldflags("/SUBSYSTEM:WINDOWS", "/ENTRY:wWinMainCRTStartup", {force = true})
    add_files("src/*.cpp")
    add_files("src/app.rc") -- program icon
    on_load(function (target)
        import("core.base.bytes")
        local t  = tesseraDir()
        local sg = os.getenv("TESSERA_SG_ROOT") or path.join(t, "third_party", "StructGen")
        assert(os.isfile(path.join(sg, "StructGen.lib")), "StructGen is missing in " .. sg .. ": run tools/fetch_structgen.ps1 of Tessera")
        target:add("includedirs", path.join(sg, "include"))
        target:add("links", path.join(sg, "StructGen.lib"))

        -- The tables travel in the program: "<hash>\n", then "<size> <path>\n" and the bytes of each (src/Tables.cpp).
        local files = {{path.join(t, "versions", "java", "profiles.json"), "versions/java/profiles.json"}}
        local map   = path.join(sg, "data", "blockmap")
        table.insert(files, {path.join(map, "release_targets.json"), "versions/blockmap/release_targets.json"})
        local releases = os.files(path.join(map, "releases", "**"))
        table.sort(releases)
        for _, f in ipairs(releases) do
            table.insert(files, {f, "versions/blockmap/" .. path.relative(f, map):gsub("\\", "/")})
        end
        local parts = {}
        for _, f in ipairs(files) do
            local data = io.readfile(f[1], {encoding = "binary"})
            table.insert(parts, #data .. " " .. f[2] .. "\n" .. data)
        end
        local all = table.concat(parts)
        local key = hash.sha256(bytes(all)):sub(1, 16)
        local gen = target:autogendir()
        os.mkdir(gen)
        local function put(name, content)
            local out = path.join(gen, name)
            if not os.isfile(out) or io.readfile(out, {encoding = "binary"}) ~= content then
                io.writefile(out, content, {encoding = "binary"})
            end
            return out
        end
        local packed = put("tables-" .. key .. ".bin", key .. "\n" .. all)
        target:add("files", put("tables.rc", 'BLOCKTABLES RCDATA "' .. packed:gsub("\\", "/") .. '"\n'))
        put("TesseraBakeId.h", '#pragma once\n#define TESSERA_BAKE_ID "studio"\n') -- only the mod keeps bakes
        target:add("includedirs", gen)

        target:add("includedirs", path.join(t, "src"), path.join(t, "include"), path.join(t, "third_party"), "src")
        target:add("files", path.join(t, "src/core/java/*.cpp"), path.join(t, "src/core/item/*.cpp"),
            path.join(t, "src/core/ctm/*.cpp"), path.join(t, "src/ui/Fonts.cpp"), path.join(t, "src/ui/OreTheme.cpp"))
    end)
