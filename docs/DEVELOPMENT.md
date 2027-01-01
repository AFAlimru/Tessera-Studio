# Tessera Studio — development notes

Technical notes for building, testing and releasing Tessera Studio. For using the program, see the [README](../README.md) and the manual ([English](manual.en.md) · [繁體中文](manual.zh_Hant.md) · [简体中文](manual.zh_Hans.md)).

## Build

Windows, Visual Studio 2022 build tools, LLVM (clang-cl) and [xmake](https://xmake.io).

```
git clone --recursive https://github.com/AFAlimru/Tessera-Studio.git
cd Tessera-Studio
powershell -ExecutionPolicy Bypass -File external/Tessera/tools/fetch_structgen.ps1
xmake f -a x64 -m release -p windows -y
xmake build -y tessera_studio
```

The program is `build/windows/x64/release/TesseraStudio.exe`. `xmake f --tessera=<dir>` builds against another Tessera checkout (by default the `external/Tessera` submodule).

The released program needs the Microsoft Visual C++ Redistributable (x64): `MSVCP140`, `VCRUNTIME140`, `VCRUNTIME140_1`, `MSVCP140_ATOMIC_WAIT`.

## Layout

| Path | What |
|---|---|
| `src/StudioApp.cpp` | the editor: modes, panels, dialogs |
| `src/Painter.cpp` | the pixel canvas, layers, animations |
| `src/Preview3D.cpp` | the D3D11 3D view and lighting |
| `src/BedrockVanilla.cpp` | reads vanilla textures from the installed Bedrock game |
| `src/Manual.*.inc` | the manual text, one file per language |
| `src/StudioStrings.inc` | interface strings (繁體中文, 简体中文, English) |
| `src/WebExport.cpp`, `src/WebDialog.inc` | the web preview: one `.html` made from the baked result, and its dialog |
| `src/web/viewer.html` | that page (its text, look and WebGL drawing); built into the program by `src/app.rc`. After changing it, touch `src/app.rc` |
| `src/Updater.cpp` | in-app updating from GitHub releases |
| `src/Tables.cpp` | the block tables (StructGen's, 870 KB): `xmake.lua` packs them into the program, this writes them to `%LOCALAPPDATA%\TesseraStudio\tables` once per version and loads them |
| `external/Tessera` | the Tessera mod (submodule): baking, pack formats, UI theme |

## Command line (also used for testing)

The full list is in the comment at the top of `src/main.cpp`. The most useful:

| Flag | Does |
|---|---|
| `<pack folder or .mcpack>` | open it |
| `--select <block>[:<n>]` | pick that block's n-th rule once baked |
| `--tab model\|paint\|light\|game\|textures\|models\|check` | switch mode / tab (default: Edit) |
| `--dialog settings\|manual[:<chapter>]\|update\|...` | open a dialog |
| `--pick <fx>,<fy>` | click a point of the preview (0..1) |
| `--lang zh_Hant\|zh_Hans\|en` | interface language |
| `--size <w>x<h>` | window client size |
| `--shot <file.png>` (`--delay <ms>`) | save the window once baked, then quit |
| `--script <file.txt>` | drive the program: `idle`, `wait <frames>`, `move x y`, `down l`, `up l`, `drag l x0 y0 x1 y1 [n]`, `wheel <d>`, `key <name> [ctrl\|shift]`, `type <text>`, `shot <file>`, `close` |
| `--export-web <file.html>` | write the web preview once baked, then quit without showing a window (exit code 1 if it failed or there was nothing to show). `--web-blocks <a,b,...>`: only these Java blocks; `--web-flat`: the game's own pictures as plain colours |
| `--dump-manual <folder>` | write the manual as Markdown (`manual.*.md`) |
| `--update-feed <file.json>` | check for updates against a local release list instead of GitHub |

Script and shot runs don't check for updates unless `--update-feed` is given. They go on while the window is minimized.

## Manual

The manual's text lives in `src/Manual.zh_Hant.inc`, `src/Manual.zh_Hans.inc` and `src/Manual.en.inc` (same chapter ids in each). After changing them, regenerate the documents:

```
build/windows/x64/release/TesseraStudio.exe --dump-manual docs
```

## Releasing

1. Set the version in `xmake.lua` (`TESSERA_STUDIO_VERSION`) and the note at the top of the README; build.
2. Zip `TesseraStudio-<version>-win-x64/` containing `TesseraStudio.exe`, `README.md`, `LICENSE`, `COPYING`, `THIRD_PARTY_NOTICES.md` and `docs/manual.*.md` as `TesseraStudio-<version>-win-x64.zip`.
3. Tag `v<version>`, push, and create the GitHub release with the zip attached (`--prerelease` for alpha/beta versions).

The in-app updater reads `https://api.github.com/repos/AFAlimru/Tessera-Studio/releases`, takes the newest release above the running version (prereleases only when the user allows them), downloads the asset ending in `-win-x64.zip`, replaces `TesseraStudio.exe` (the old file is renamed `TesseraStudio.old-*.exe` and removed on the next start) and refreshes `docs/` next to it. The release notes are shown in the update dialog with simple Markdown (`src/Markdown.cpp`): headings, lists, bold, code, quotes, links; tables and pictures are not drawn. Never test the updater with a byte-patched version string — build a real one, or the comparison won't match and it restarts forever.

## Screenshots

The README pictures in `docs/images/` were taken with `--shot` / `--script` on a copy of Tessera's example pack (`TesseraRedstoneInfo`) with the game's own vanilla textures.
