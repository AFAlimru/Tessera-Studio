# Tessera Studio

A desktop editor for [Tessera](https://github.com/AFAlimru/Tessera) resource packs: block models, connected textures and item rules for Minecraft Bedrock.

製作 [Tessera](https://github.com/AFAlimru/Tessera) 材質包的桌面工具。

> **0.1.0-alpha.2 — pre-release.** Expect rough edges; back up your packs. 預發布版，請先備份材質包。

## Download / 下載

Windows 10/11 x64. Get `TesseraStudio-…-win-x64.zip` from [Releases](https://github.com/AFAlimru/Tessera-Studio/releases), unzip and run `TesseraStudio.exe`. It needs the [Microsoft Visual C++ Redistributable (x64)](https://aka.ms/vs/17/release/vc_redist.x64.exe), which most PCs already have. Vanilla pictures are read from your installed Bedrock game (LeviLauncher or the Xbox app).

從 [Releases](https://github.com/AFAlimru/Tessera-Studio/releases) 下載 zip，解壓後執行 `TesseraStudio.exe`。需要 Microsoft Visual C++ 可轉散發套件（x64，多數電腦已經有）。原版材質從電腦上已安裝的基岩版讀取。

From 0.1.0-alpha.2 on, the program updates itself: it tells you when a newer version is out and swaps itself in with one click (Help → Check for updates...).

從 0.1.0-alpha.2 起可以在程式內更新：有新版時會提醒，按一下就會下載並換成新版（說明 → 檢查更新…）。

## What it does / 功能

- **Edit / 編輯** — open a pack folder or `.mcpack`, or start a new one (New pack → Import textures → Add block); every block state in 3D as Tessera bakes it; block-state settings (model, turns, random alternatives, copy/paste, apply to other directions); textures by face (edit, replace, copy just for one face); JSON panel; drag pictures and models onto the view. 開啟或新建材質包、3D 看每個方塊狀態、改狀態設定與材質。
- **Model / 建模** — parts with move / rotate / resize handles, step snapping with step dots, quick placing, UV editor, new empty models, extrude a picture into 3D, import Blockbench `.bbmodel`. 部件把手、步距、快速對齊、UV 編輯、從圖片擠出 3D。
- **Paint / 繪圖** — pixel canvas that follows the picked face, tools, colours, layers, animations (frames, interpolation, onion skin), paint right on the 3D model; panels can be rearranged, hidden or put in a side drawer. 像素畫布、圖層、動圖，可直接畫在 3D 模型上。
- **Light / 光影** — LabPBR maps (metal, roughness, emission, normals from colours), import from a shader pack, lit preview with the game's sun and moon, time, weather and light blocks. 光影圖與打光預覽：太陽、時間、天氣、光源方塊。
- **In game / 遊戲效果** — the baked result, a check tab, export `.mcpack`, and a live link that reloads the pack in a running game with Tessera. 烘焙結果、檢查、匯出，以及連到遊戲即時預覽。
- Dockable panels with remembered layouts per mode, 繁體中文 / 简体中文 / English, a searchable in-app manual (`F1`). 面板可自由停靠，三種語言，內建可搜尋的說明書。

## Manual / 說明書

The in-app manual opens from **說明 → 說明書** or `F1`; the same text is in [docs/](docs/) (`manual.en.md`, `manual.zh_Hant.md`, `manual.zh_Hans.md`), written by `TesseraStudio.exe --dump-manual docs` from `src/Manual.*.inc`.
程式內的說明書從上方「說明 → 說明書」或 `F1` 打開；同樣的內容在 [docs/manual.zh_Hant.md](docs/manual.zh_Hant.md)（简体：[docs/manual.zh_Hans.md](docs/manual.zh_Hans.md)）。

## Build / 建置

Windows, Visual Studio 2022 build tools, LLVM (clang-cl) and [xmake](https://xmake.io).

```
git clone --recursive https://github.com/AFAlimru/Tessera-Studio.git
cd Tessera-Studio
xmake f -a x64 -m release -p windows -y
xmake build -y tessera_studio
```

The program is `build/windows/x64/release/TesseraStudio.exe`. `xmake f --tessera=<dir>` builds against another Tessera checkout.

Command line (also used for testing): see the comment at the top of `src/main.cpp` (`--select`, `--import`, `--add-block`, `--tab`, `--dialog`, `--pick`, `--shot`, ...).

## License

LGPL-3.0, like Tessera (`LICENSE`, `COPYING`). Third-party software: `THIRD_PARTY_NOTICES.md`.
