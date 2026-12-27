<div align="center">

<img src="docs/images/icon.png" width="112" alt="Tessera Studio icon">

# Tessera Studio

**Make Minecraft Bedrock blocks look like anything you want — and see it in 3D while you do.**

**English** · [繁體中文](#繁體中文)

<img src="docs/images/spin.gif" width="360" alt="A 3D crafting table model turning in Tessera Studio">

[**⬇ Download for Windows**](https://github.com/AFAlimru/Tessera-Studio/releases) · [Manual](docs/manual.en.md) · [Tessera](https://github.com/AFAlimru/Tessera)

</div>

> **0.1.0-alpha.4 — pre-release.** Expect rough edges and back up your packs.

Tessera Studio is a desktop editor for [Tessera](https://github.com/AFAlimru/Tessera) resource packs. Tessera lets a Bedrock resource pack give vanilla blocks real 3D models, connected textures and per-state rules. Tessera Studio is where you make those packs: open a pack, click a block, and shape it, paint it, light it and check it, with the result in 3D the whole time.

No JSON by hand, no guessing which file does what, no restarting the game to see a change.

## Why Tessera Studio?

Making a pack by hand means juggling block-state files, model files and textures, then starting the game to see if it worked. Tessera Studio keeps all of that in one window:

- **Every block, every state.** Pick a repeater and switch `facing`, `delay` and `powered` right above the view. You see the exact model, turn and textures each state gets.
- **What you see is what Tessera bakes.** The preview uses Tessera's own baking code and your installed game's vanilla textures, so it matches the game.
- **Model, paint and light in one place.** Move parts with handles, paint pixels on a canvas or right on the 3D model, and check how it looks at noon, at sunset or at night next to a light block.
- **Connected textures and item icons.** Make glass that joins up in a few clicks: Studio cuts the tiles from the block's texture and shows on a sample wall which tile goes where. Give items their own icon by name, wear, count or enchantment, and test which rule the game picks.
- **Straight into the game.** Export a `.mcpack` for the game's `mods/Tessera/resourcepacks/` folder, or link to a running game with Tessera and watch your changes appear as you save.
- **See it in the game without leaving Studio.** Look at a block in the world and press `F3+S` to pick it in Studio, take pictures of the game to compare, and read what the game loaded and complained about (Tessera 1.3.0 or newer).
- **Show it to anyone.** Export a web preview: one `.html` file with your blocks in 3D that opens in any browser, without Studio or the game.
- **Speaks your language.** 繁體中文, 简体中文 and English, with a searchable manual built in (`F1`).
- **Updates itself.** When a new version is out, one click installs it.

### How about Blockbench?

[Blockbench](https://www.blockbench.net/) is a great general-purpose model editor, and Tessera Studio can import its `.bbmodel` files. The two tools do different jobs:

| | Blockbench | Tessera Studio |
|---|---|---|
| Made for | Models of all kinds: entities, items, blocks, animations, many formats | Whole Tessera resource packs for Bedrock blocks |
| Block states | One model at a time; block-state files are written separately | Every state of every block in a list, with its model, turns and random alternatives |
| Preview | The model you're editing | The block as Tessera bakes it, with the game's vanilla textures |
| Getting it in game | Export the model files, then put them into a pack yourself | Export a `.mcpack` for `mods/Tessera/resourcepacks/`, or a live link that reloads a running game |
| Lighting | Model shading in the view | The game's sun and moon, time of day, weather and light blocks |

**Use Blockbench** for a complex model or an entity, then bring it in: export it as a Java Block/Item model, or import the `.bbmodel` (turned groups are left out). **Use Tessera Studio** for everything that makes it a working block: states, textures, lighting and the game link.

## A quick tour

### Edit — every block and state in 3D

Open a pack folder or `.mcpack`, or start an empty pack. Pick a block on the left to see it in 3D, then change its model, turns, random alternatives and per-face textures on the right.

![Edit mode: a 3D crafting table and its block-state settings](docs/images/edit.png)

### Model — shape it with handles

Click a part and drag the coloured handles to move, turn or resize it. Parts snap to pixel steps, and the UV editor shows which part of the picture each face uses. You can also extrude a picture into 3D, or start from an empty model.

![Model mode: a picked part with move handles and the UV editor](docs/images/model.png)

### Paint — pixels, layers and animations

Pixel tools, colours, layers and animated textures with onion skin. Click a face in the preview and the canvas opens on its texture, or paint right on the 3D model.

![Paint mode: a heart painted onto a planks texture](docs/images/paint.png)

### Light — see it at any time of day

Drag the game's own sun and moon around the block, choose noon, sunset or midnight, add rain, and place light blocks to see how your textures and shader maps look.

![Light mode at midnight: the moon and a light block lighting a crafting table](docs/images/light.png)

### In game — the final result

See the baked result, run the pack check, export a `.mcpack`, or link to a running game.

![In-game view: a repeater showing its delay as a pixel digit](docs/images/in-game.png)

### A manual that's always one key away

Press `F1` for the built-in manual, with search across every chapter. The `(?)` marks around the program open the matching chapter.

![The in-app manual with chapters and search](docs/images/manual.png)

## Get it

1. Download `TesseraStudio-…-win-x64.zip` from [Releases](https://github.com/AFAlimru/Tessera-Studio/releases) (Windows 10/11, x64).
2. Unzip it anywhere and run `TesseraStudio.exe`.
3. If Windows says a DLL is missing, install the [Microsoft Visual C++ Redistributable (x64)](https://aka.ms/vs/17/release/vc_redist.x64.exe). Most PCs already have it.

Vanilla textures are read from the Bedrock game installed on your PC (LeviLauncher or the Xbox app). To use packs in the game you need the [Tessera](https://github.com/AFAlimru/Tessera) mod.

From 0.1.0-alpha.2 on, the program tells you when a newer version is out and installs it with one click (**Help → Check for updates...**). Coming from 0.1.0-alpha.1? Download once by hand.

## More

- **Manual:** in the program (`F1`), or as documents: [English](docs/manual.en.md) · [繁體中文](docs/manual.zh_Hant.md) · [简体中文](docs/manual.zh_Hans.md)
- **Building from source, command line, releasing:** [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md)
- **License:** LGPL-3.0, like Tessera (`LICENSE`, `COPYING`). Third-party software: `THIRD_PARTY_NOTICES.md`.

---

<div align="center">

## 繁體中文

[English](#tessera-studio) · **繁體中文**

**讓基岩版的方塊變成你想要的樣子，而且邊做邊在 3D 裡看到結果。**

</div>

> **0.1.0-alpha.4 預發布版**：可能還有問題，請先備份材質包。

Tessera Studio 是製作 [Tessera](https://github.com/AFAlimru/Tessera) 材質包的桌面工具。Tessera 讓基岩版材質包也能替原版方塊換上真正的 3D 模型、連接材質，並依方塊狀態套用不同規則。Tessera Studio 就是做這種材質包的地方：打開材質包、點一個方塊，就能建模、畫圖、打光、檢查，全程看著 3D 結果。

不用手寫 JSON、不用猜哪個檔案管什麼，也不用為了看一個小改動重開遊戲。

## 為什麼要用 Tessera Studio？

手工做材質包，要在方塊狀態檔、模型檔和材質之間來回切換，改完還得進遊戲才知道對不對。Tessera Studio 把這些都放進同一個視窗：

- **每個方塊、每種狀態都看得到。** 選中繼器，直接在畫面上方切換 `facing`、`delay`、`powered`，每種狀態用哪個模型、怎麼轉、貼什麼材質，一目了然。
- **看到的就是 Tessera 烘焙出來的。** 預覽用的是 Tessera 自己的烘焙程式和你電腦上遊戲的原版材質，跟遊戲裡一致。
- **建模、繪圖、打光一次搞定。** 用把手移動部件，在畫布上或直接在 3D 模型上畫像素，再看看它在中午、黃昏、半夜或光源方塊旁邊長什麼樣子。
- **連接材質和物品圖示。** 點幾下就做出會連起來的玻璃：Studio 從方塊材質切出各格，並在示範牆上標出每格用在哪裡。物品可以依名稱、耐久、數量或附魔換圖示，還能測試遊戲會用哪條規則。
- **直接進遊戲。** 匯出 `.mcpack` 放進遊戲的 `mods/Tessera/resourcepacks/`，或連到正在跑 Tessera 的遊戲，存檔後馬上在遊戲裡看到變化。
- **不離開 Studio 就能對照遊戲。** 在世界裡看著方塊按 `F3+S`，Studio 就會選到它；還能擷取遊戲畫面比對，看遊戲載入了什麼、報了哪些錯（需要 Tessera 1.3.0 以上）。
- **給任何人看。** 匯出網頁預覽：一個 `.html` 檔，用瀏覽器就能看到你的方塊的 3D 樣子，不用裝 Studio 或遊戲。
- **三種語言。** 繁體中文、简体中文、English，還有可以搜尋的內建說明書（`F1`）。
- **自己會更新。** 有新版時按一下就裝好。

### 跟 Blockbench 有什麼不同？

[Blockbench](https://www.blockbench.net/) 是很棒的通用建模工具，Tessera Studio 也能匯入它的 `.bbmodel`。兩者負責的事情不一樣：

| | Blockbench | Tessera Studio |
|---|---|---|
| 用途 | 各種模型：生物、物品、方塊、動畫，支援很多格式 | 整個給基岩版方塊用的 Tessera 材質包 |
| 方塊狀態 | 一次編輯一個模型，方塊狀態檔要另外寫 | 列出每個方塊的每種狀態，以及它的模型、旋轉和隨機變化 |
| 預覽 | 正在編輯的模型 | Tessera 烘焙後的方塊，用遊戲的原版材質 |
| 放進遊戲 | 匯出模型檔，再自己放進材質包 | 匯出 `.mcpack` 放進 `mods/Tessera/resourcepacks/`，或即時連動正在執行的遊戲 |
| 光線 | 畫面裡的模型明暗 | 遊戲裡的太陽和月亮、時間、天氣、光源方塊 |

**複雜的模型或生物用 Blockbench 做**，再匯入：先在 Blockbench 匯出成 Java 方塊/物品模型最完整，也可以直接匯入 `.bbmodel`（群組的旋轉不會保留）；**讓它變成真正能用的方塊就交給 Tessera Studio**：狀態、材質、光影和遊戲連動。

## 功能一覽

### 編輯：每個方塊、每種狀態都是 3D

打開材質包資料夾或 `.mcpack`，或從空白材質包開始。在左邊選方塊就能看到 3D，右邊可以改模型、旋轉、隨機變化，以及每一面的材質。

![編輯模式：3D 工作台和它的方塊狀態設定](docs/images/edit.png)

### 建模：用把手調整形狀

點一個部件，拖彩色把手就能移動、旋轉、縮放，會對齊像素格；UV 編輯器顯示每一面用到圖片的哪一塊。也可以把圖片擠出成 3D，或從空模型開始。

![建模模式：選中部件的移動把手和 UV 編輯器](docs/images/model.png)

### 繪圖：像素、圖層、動圖

像素工具、調色盤、圖層，以及有洋蔥皮的動態材質。點預覽裡的面，畫布就會打開那一面的材質；也能直接畫在 3D 模型上。

![繪圖模式：在木板材質上畫一顆愛心](docs/images/paint.png)

### 光影：任何時間都看得到

拖動遊戲裡的太陽和月亮，選中午、黃昏或半夜，加上下雨，再放幾個光源方塊，看看材質和光影圖的效果。

![半夜的光影模式：月亮和光源方塊照著工作台](docs/images/light.png)

### 遊戲效果：最後的樣子

看烘焙後的結果、檢查材質包、匯出 `.mcpack`，或連到正在執行的遊戲。

![遊戲效果：中繼器用像素數字顯示延遲](docs/images/in-game.png)

### 說明書隨時在手邊

按 `F1` 打開內建說明書，可以搜尋所有章節；程式裡的 `(?)` 點一下就會跳到對應的章節。

![程式內的說明書，有章節和搜尋](docs/images/manual.png)

## 下載

1. 從 [Releases](https://github.com/AFAlimru/Tessera-Studio/releases) 下載 `TesseraStudio-…-win-x64.zip`（Windows 10/11，x64）。
2. 解壓到任何地方，執行 `TesseraStudio.exe`。
3. 如果 Windows 說缺少 DLL，請安裝 [Microsoft Visual C++ 可轉散發套件（x64）](https://aka.ms/vs/17/release/vc_redist.x64.exe)，大多數電腦已經有了。

原版材質會從電腦上已安裝的基岩版讀取（LeviLauncher 或 Xbox App）。要在遊戲裡使用材質包，需要 [Tessera](https://github.com/AFAlimru/Tessera) 模組。

從 0.1.0-alpha.2 起，有新版時程式會提醒你，按一下就會裝好（**說明 → 檢查更新…**）。如果你用的是 0.1.0-alpha.1，請手動下載這一次。

## 更多

- **說明書：** 在程式裡按 `F1`，或看文件：[繁體中文](docs/manual.zh_Hant.md) · [简体中文](docs/manual.zh_Hans.md) · [English](docs/manual.en.md)
- **從原始碼建置、命令列、發版流程：** [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md)（英文）
- **授權：** LGPL-3.0，與 Tessera 相同（`LICENSE`、`COPYING`）。第三方軟體：`THIRD_PARTY_NOTICES.md`。
