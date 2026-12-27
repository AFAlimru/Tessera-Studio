# Tessera Studio manual

> The same text as the in-app manual (Help menu or F1), written by `TesseraStudio.exe --dump-manual`.

## Contents

1. [Getting started](#start)
2. [The window and layouts](#layout)
3. [The 3D view](#preview)
4. [Edit: blocks and textures](#edit)
5. [Block states](#states)
6. [Model](#model)
7. [UV editor](#uv)
8. [Paint](#paint)
9. [Layers](#layers)
10. [Animations](#anim)
11. [Connected textures](#ctm)
12. [Item icons](#cit)
13. [Light](#light)
14. [In game and the live link](#game)
15. [Check](#check)
16. [Settings](#settings)
17. [Keyboard shortcuts](#keys)

<a id="start"></a>

## Getting started

Tessera Studio makes Tessera resource packs: block models, connected textures, item rules and shader maps, exported as a `.mcpack` for Bedrock.

### Start from nothing
- File → New pack (`Ctrl+N`): give it a name, a description and a place.
- **+ Import textures** (`Ctrl+I`) puts PNG files in the pack; you can also drop PNG files on the window.
- If the pack already has a different picture of the same name, Studio asks whether to keep both or replace it. Names in other scripts become `texture`, `texture_2`… (the game only takes lower-case letters, digits and underscores).
- **+ Add block** (`Ctrl+B`): pick a vanilla block, a shape (same on all sides, column, top/bottom/side, with a front, cross for plants, or a custom model) and a texture for each slot.

### Open a pack
- File → Open folder (`Ctrl+O`) or Open .mcpack; folders, `.mcpack` and `.zip` files can also be dropped on the window.
- A `.mcpack` can only be viewed; to edit it, use File → Unpack to a folder… first.
- Opening another pack while something is unsaved asks first whether to save it.
- The start page lists recent packs.

### Saving and exporting
- Changes to models, states and paintings are saved into the pack folder's files. Paintings can save by themselves (Settings).
- When another program changes the pack's files, Studio reloads by itself (can be turned off in Settings; `F5` reloads by hand).
- If another program changes a model you also changed in Studio, the version from outside is kept; `Ctrl+Z` brings yours back.
- File → Export .mcpack (`Ctrl+E`) puts the pack into one file. It needs the Tessera mod: put it in the game's `mods/Tessera/resourcepacks/` folder and reload the packs. Importing it with a double click does nothing, and anyone you share it with needs Tessera too.
- Changes that are not saved are not exported; they are listed afterwards. If a file cannot be read nothing is exported, and an older exported file stays as it was.

> No vanilla files need preparing: Studio reads vanilla pictures from the installed Bedrock game (LeviLauncher or the Xbox app). If it is not found, set its folder in Settings → Vanilla assets.

### Exporting a web preview

File → Export web preview… makes one `.html` file of the blocks the pack changes. Anyone can open it in Chrome, Edge or Firefox, without Studio, the mod or the internet.

- On the page you can search the blocks, switch their states, turn them and zoom, and see the item icons the pack changes. Its text comes in 繁體中文, 简体中文 and English.
- Include every block, only the one shown, or tick the ones you want. The file's size is shown before you save.
- Faces the pack has no picture for use the game's own; the dialog lists them. To leave those out, tick "Replace the game's own pictures with a plain colour".
- Anyone with the file can take the pictures out of it, so share only packs you may share.
- The page does not show connected textures, light maps or rules from `state_textures.json`; an animated texture shows its first frame. Grass and leaves have fixed colours.

<a id="layout"></a>

## The window and layouts

### Modes
The top right holds three groups; resting the mouse on Make or Extras opens a menu of their modes, so one click changes the mode. The menu closes when the mouse leaves or with `Esc`; clicking the group keeps it open. With one menu open, moving over the other group switches to it. Each mode has its own layout, remembered separately:
- **Make**: Edit, Model, Paint.
- **Extras**: Connected, Item icons, Light.
- **In game**: one click.
- **Edit**: choose blocks, see them in 3D, change state settings and textures.
- **Model**: a big 3D view, the parts list and the UV editor.
- **Paint**: a big canvas, tools, colours and layers.
- **Connected**: OptiFine connected-texture rules, seen on sample builds.
- **Item icons**: OptiFine custom item icon rules; set up an item to see which icon the game uses and why each rule matches.
- **Light**: each picture's metalness, roughness, emission and normals, lit by the sun and light blocks.
- **In game**: what Tessera bakes for the game.

### Moving panels
- Drag a panel's tab to move it. While dragging, big drop zones show where it will go: near the left, right, top or bottom edge of a panel it docks on that side; in the middle it joins that panel as a tab; over empty space it floats.
- Drag the edges between panels to resize them.
- The Windows menu reopens closed panels; Reset layout puts everything back.

### The left drawer
- The blocks, models and textures lists live in a drawer on the left. Click one of its upright tabs to open it, click the open tab again to close it.
- In Settings it can close by itself when you switch to Model, Paint, Connected, Item icons, Light or In game, when the canvas opens, or once you start working in the view.

### (?) and the manual
- Hover a "(?)" on a panel for an explanation; clicking some of them opens the matching chapter of this manual.
- Open the manual from the Help menu or with `F1`; choose a chapter on the left, search at the top.

<a id="preview"></a>

## The 3D view

### Controls
- Left drag: turn.
- Middle drag or `Shift`+left drag: pan.
- Wheel or `PageUp` / `PageDown`: zoom.
- Arrow keys: move the view; `Home`: reset it.
- Click: pick that face; its texture shows on the right. `Esc` clears the pick.

### Buttons at the top right
- **3D / Unfolded**: Unfolded lays the block's face textures out flat; animated textures play there too.
- **Camera**: front, side, top, angle.
- Hover the "?" at the bottom right for the controls; click it to open this chapter.

### Dropping things on the view
- Drag a picture from the textures list onto a face to make that face use it. One of Bedrock's vanilla pictures is first copied into the pack's `block/` folder.
- Drag a model from the models list onto the view to make the shown block state use it.

> The View menu switches 3D / Unfolded and cameras and shows or hides the XYZ axes and compass; the ground grid and block outline are in Settings → Preview.

<a id="edit"></a>

## Edit: blocks and textures

### The blocks list
- Blocks on the left lists the pack's blocks; you can also search every vanilla block. A green dot means the pack has settings for it.
- A block's state (facing, powered and so on) is chosen with the drop-downs above the view.

### Textures
- Click a face in the view: Details on the right shows its texture, where it comes from (this pack or vanilla) and which blocks use it.
- **Edit** opens it in your image editor; **Replace…** swaps in another PNG; **Show in Explorer**; **Delete** (to the Recycle Bin).
- Right-click a texture or model in its list and choose **Rename** to give it another name; the files that use it change with it. Vanilla models know the old name only, so do not rename a picture that replaces a vanilla one.
- Editing or replacing a vanilla picture first puts the pack's own copy in the pack; the game itself is never changed.
- When several faces share a picture, **Change only this face** gives this face a copy of its own.
- The textures list starts with the shown block's pictures (vanilla ones too); the rest are grouped as blocks, items, entities, connected textures and item icons, Bedrock pictures and other, each folding away. Each picture says which block it belongs to and whether it is a normal map, specular map or vanilla; the search also finds block names.
- Faces of vanilla blocks (stone, say) can be painted too: the picture is saved as the pack's Bedrock texture `textures/blocks/….png`, which the game uses by itself.
- **+ New texture** in the textures list makes a blank picture. Double-click a picture in the list to open it on the canvas; its right-click menu has Paint, Open in another program, Open .mcmeta (animation) and more.

### JSON
- The "{} JSON" buttons next to state settings and models, and JSON files in Folder, open in the JSON panel to read or change. Errors point at the line; fix them to save.
- If the file changes elsewhere while you are typing, Studio asks: Keep mine or Load the new one.

<a id="states"></a>

## Block states

With a block chosen, Block states in Details decides which model each state uses and how it is turned.
Undo or `Ctrl+Z` takes a change back.

- **Model**: the model of this state; click to choose another.
- **X turn / Y turn**: 0, 90, 180 or 270 degrees.
- **uvlock**: the textures keep their direction in the world while the model turns, as in Java. Stairs use it so their planks all run the same way.
- **+ Random alternative**: several models for one state, picked at random by the game; a bigger **Weight** shows up more often.
- **Copy setting / Paste setting**: moves this state's setting to another state.
- **Apply to other directions**: a setting for one facing, turned to fit the other facings.
- Right-click a block in the list and choose **Take out of the pack**: its state file goes to the Recycle Bin and the vanilla block is back; models and textures stay. `Ctrl+Z` undoes it.
- **One entry per state**: when one entry covers many states, splits it so each can be changed.
- For a vanilla block not yet in the pack, press **Add to the pack to edit**.

<a id="model"></a>

## Model

Model mode is for making models: a big 3D view, the parts list and the UV editor. Choosing another block starts editing its model.

### Parts
- The Parts panel lists every part (cube) of the model; click one to pick it, or click it in the view.
- Units are pixels; a block is 16. Position and Size, or From and To, can be typed in.
- **+ Add part / Duplicate / Delete**; `Ctrl+Z` / `Ctrl+Y` undo and redo.
- **+ New empty model**: a new model with one cube, given to the shown state; add parts from there.
- For a model that is not in the pack (a vanilla one), press **Put a copy in the pack to edit** first.

### Handles
- The picked part gets coloured handles: red = X (east), green = Y (up), blue = Z (south), each labelled.
- Drag an arrow to move along it; drag the small square between two axes to move on that plane; drag a ring to turn; drag the size handles to resize.
- `W` move, `E` rotate, `R` resize; `X` switches world / local axes; `Alt`+arrow keys or `Alt+PageUp` / `Alt+PageDown` nudge one step.
- The handle style (arrows, Unity style, thin lines) and size are in Settings → Move handles.

### Steps
- **Step** above the view sets how many pixels a drag moves at a time. With a step chosen, dots along the axis (or across the plane) show where the part can stop while dragging; the yellow dot is the next one.
- Hold `Shift` while dragging for a quarter step, `Ctrl` for no snapping.

### Quick placing
- **Quick placing** in the Parts panel: for each axis, To west / Middle / To east (Y: To bottom / Middle / To top; Z: To north / Middle / To south) puts the part against that side of the block or in its middle in one click; the pivot moves with it.

### Rotation
- A part turns around one axis at a time. The buttons and the ring go in 22.5-degree steps; type any other angle in the Parts panel.
- Tessera draws any angle. If the pack is for Java Edition too, angles between the 22.5 steps need 1.21.6, and more than 45 degrees needs 1.21.11.
- **Rescale with the angle** enlarges a turned part to fill its original extent.

### Extrude a picture into 3D
- Choose a picture and a thickness: every opaque pixel becomes a small block with depth, like a held item, which you can adjust afterwards.

<a id="uv"></a>

## UV editor

The UV says which area of the picture each face of a part shows.

- Choose a part in the view or the parts list: the UV editor shows its picture and the box each face uses.
- Down / Up / North / South / West / East at the top choose the face.
- Drag a box to move it; drag its lower right corner to size it; it snaps to pixels. One drag is one undo step.
- **Picture turn**: turns this face's picture by 0 / 90 / 180 / 270 degrees.
- **Automatic UV**: removes this face's uv so it follows the part's size.

> UVs can also be moved while painting: with the Move tool, drag the yellow box on the canvas to move the area this face uses (the model changes, the picture does not).

<a id="paint"></a>

## Paint

Paint mode: a big canvas, tools, colours, layers, the textures list and a small view.

### Starting to paint
- Click a picture in Textures, or a face in the view, to open it on the canvas.
- The canvas follows what you pick: choose another block or click another face in any mode and the canvas switches to that face's picture (saving the one before).
- You can also paint right on the model in the 3D view: left button paints, right drag turns.

### The canvas
- Left button paints, right button picks a colour, the wheel zooms, the middle button pans. The "(?)" in the canvas's lower left corner shows this.

### Tools
- **Pencil** (`B`), **Eraser** (`E`), **Fill** (`G`), **Picker** (`I`), **Select** (`M`), **Move** (`V`).
- **Brush** size (`[` `]`), **Mirror**.
- **Whole picture / Selection**: Flip H, Flip V, Rotate 90°, Copy, Cut, Paste, Select all.
- Pictures copied in other programs can be pasted; drag the paste into place and press `Enter`.
- `Ctrl+S` saves, `Ctrl+Z` / `Ctrl+Y` undo and redo, `Delete` clears the selection. Moving the face's area and changes to the layers are undone here too, in the order you made them.
- **Open in another program** hands the picture to your usual image editor.

### Colours
- On the left a colour picker, with HEX, RGB (0–255, with alpha) and HSV values to type in below it. HEX takes `#RRGGBB`, `#RRGGBBAA` and the short `#RGB`; anything else leaves the colour as it was.
- On the right the **swatches** (+ Add this colour keeps it for the pack; right-click a swatch to take it out), the 16 **recent** colours and the **colours in this picture**.
- They sit side by side when the panel is wide enough.

### Arranging the panels
- Every panel's tab can be dragged elsewhere, joined with others as tabs or floated.
- Right-click a panel's empty space: **Into the right drawer** or **Hide this panel**. Panels in the drawer become upright buttons on the right edge; click one to pull it out.
- The Windows menu shows, hides or drawers each panel; Reset layout puts everything back.
- The Frames panel only shows for animated pictures; to animate one, press **Make it move…** in the tools.

<a id="layers"></a>

## Layers

A layer is a see-through picture over a face, painted on its own; the picture below is not changed.

- **+ Layer on this face**: a new PNG in the pack, and a part with just this face on top in the model.
- **+ Layer on the whole part**: every face of the part gets a layer, lined up with the picture below.
- **Up / Down**, rename, hide in Studio only (the pack is unchanged).
- **Merge down**: paints this layer into the picture below (only where it shows), then removes the layer. Everything else using that picture changes too.
- **Make it a part of its own**: no longer a layer but an ordinary part you can move separately. The list then shows that part's own picture, with the part's name beside it.
- **Delete layer**: removes it from the model; its PNG stays in the pack.
- **Show the other layers on the canvas** lets you paint while seeing what is below.
- `Ctrl+Z` undoes each of these; undoing a merge also gives the picture below its old look back.

<a id="anim"></a>

## Animations

An animation is a column of frames, top to bottom, in one picture, plus a `.mcmeta` with the timing.

- Only square pictures can be animated. **Make it move…** adds a second frame and opens the Frames panel. Bedrock's own pictures (`textures/blocks/…`) cannot be animated here: the game reads no `.mcmeta` for them.
- **+ Blank frame / Duplicate / Earlier / Later / Delete frame**.
- **Each frame** is in game ticks (20 per second).
- **Interpolate**: the game blends smoothly from frame to frame; playing here shows it too.
- **Onion skin**: shows the previous (red) and next (blue) frames faintly, to line things up.
- `,` `.` step to the previous / next frame; **Play** shows it moving.

<a id="ctm"></a>

## Connected textures

Connected mode makes OptiFine connected textures (CTM): blocks of a kind side by side change to look joined, such as glass running into one pane or bookshelves keeping only an outer frame. The rule files sit under the pack's `assets/minecraft/optifine/ctm/`, and Tessera draws them in the game.

### From scratch: glass that joins up
While the pack has no connected textures, the middle shows these steps with pictures.
1. Press **Add connected texture** at the top left and pick Glass in the first column.
2. Pick **Full** (47 tiles) in the second column. Each method has a small wall beside it showing how it joins.
3. Leave the third column as it is and press **Create**. Studio cuts 47 tiles from the glass texture, one for each case of what is beside the block, such as "glass only left and right" or "glass all around".
4. **Tiles to paint** on the right lists where each tile is used and whether it is painted yet. The cut tiles work as they are; to change the look, click one and paint it in Paint mode, and the view follows once it is saved.
5. Click a face in the view and the list scrolls to the tile that face uses.


### Rules
- The left lists every `.properties` rule file of the pack with its method and blocks. Files that cannot be read show red, files with problems yellow.
- The search box finds file and block names.

### The view
- The buttons on top switch the sample build: **Wall** (a gap and ragged edges), **Floor**, **Pillar**, **Cube** (a corner missing, so inner corners show) and **Row**.
- The sample picks tiles the way Tessera does in the game: it looks at the blocks up, down, left, right and on the four diagonals of the same face; a neighbour covered in front does not count.
- Overlay rules get a few blocks of another kind in the sample, so the edges show.
- With "Show tile numbers" on (off by default), every face shows the number of its tile; a compact face is drawn in four and shows one number per quarter. Overlay numbers are orange.
- Clicking a face outlines the whole face and shows two pictures below:
  - The 3 × 3 squares on the left say why it got that tile: the white middle is the block, green squares the blocks of the same kind it joins on that face (up, down, left, right and the four corners). A corner only counts when both sides beside it join, so it is left out otherwise. Overlays use orange: another kind of block is there.
  - On the right is the face as drawn; a compact face shows which tile each quarter uses.
- Double-click it, or press "Paint this tile", to paint it in Paint mode (for a compact face, the quarter you clicked).
- Drag to turn, `Shift`-drag or the middle button to move, the wheel to zoom.

### Rule
- **Settings**: the method, the tiles, the blocks or textures, the faces, what it joins with, the priority, and each method's own fields (the repeat size, the random weights, an overlay's neighbours). Biomes and heights are under "More conditions". "Save" writes the file and keeps the lines it does not know.
- **File**: the `.properties` text itself.
- At the top is **Tiles to paint**: one row per tile, saying where it is used ("same block on the left, right side", for example) and its state (missing, cut by Studio and not painted yet, painted), with the count painted in the heading. In the 3 × 3 squares the white middle is this block and green (orange for overlays) the sides that join. Click a row to paint that tile.
- **Make the missing ones from the block's texture**, **Cut all tiles again…** (the old ones go to the Recycle Bin) and **Delete rule…** (the rule and the tiles in its folder go to the Recycle Bin).

### Add a connected texture
1. Pick a block.
2. Pick a method; each says how many tiles it needs: full 47, compact 5, horizontal and vertical 4, horizontal + vertical 7, top 1; random and repeat take as many as you choose. Beside each method is a small wall made from your texture; random, repeat and top start with identical tiles, so the picture gives each tile its own colour.
3. Pick the texture to cut (the block's own by default) and the **border width**: on a side that joins, a border this wide is taken away and filled from inside the texture; where both sides join but the diagonal does not, the inner corner stays. An overlay is the other way round: only the border on its side, the rest see-through.
4. Name the folder and press "Create". The tiles are saved as `0.png`, `1.png`… and the rule file is named after the folder.

> The tiles are a start; touch them up in Paint mode. Textures with a clear border, like glass, work best.

<a id="cit"></a>

## Item icons

Item icons mode makes OptiFine custom item icons (CIT): an item gets another icon by its name, wear, count, enchantments or potion, such as a sword named Excalibur, a pickaxe that looks older as it wears, or enchanted books coloured by enchantment. The rule files sit under the pack's `assets/minecraft/optifine/cit/`, and Tessera swaps the icons in the game.

### The rules
- The list on the left is in **the order the game checks them**: higher priority (weight) first, equal ones by file name. The game goes down the list and the first rule that fully matches sets the icon.
- Each shows its items and conditions; red ones cannot be read, yellow ones have problems. Search by file name, item or condition.

### Test
- At the top, set up an item: the item, a name (given on an anvil), wear, count, enchantments, and a potion for potion items. **Fill in from the rule** sets it up to meet the chosen rule.
- Below, two slots side by side: **Vanilla** is the icon with no rule, **In game** the icon Tessera shows, with the rule file it comes from; with no rule fully matching, the vanilla icon stays. A rule with a 3D model also shows the model beside them, to turn and look at.
- **Wear bar** (when a rule of the item looks at wear): left is new, right nearly broken; each stretch's colour and icon show which rule it gets, grey is the vanilla icon. Drag it to change the wear.
- **Rules for this item** lists every rule that names the item, in checking order. Each condition is a tag: a green tick is met, a red cross is not. The rule the game uses is marked; rules after it that also match are marked yellow because they are never reached. Raise a rule's priority to put it first.
- Studio cannot test the conditions marked "?" (the off hand or the item's lore, for example); check those in the game.

### The rule's settings
- At the top is the rule's icon; **Paint icon** opens it in Paint mode, starting from the vanilla icon when the picture does not exist yet. The icon is a **Picture** or a **3D model**: a 3D model is solid in the hand, and its slot icon is drawn from the model the way the game draws it. For a 3D model, pick one of the pack's models, type its name, or press **Make 3D from the icon** to turn the current icon into a model one pixel deep, then **Edit in Model mode** to shape it further.
- **Settings** tab: items, icon picture, name (any / exact / pattern / regex; the last two can ignore case), wear, count, enchantments and levels, potions, priority. Grey "e.g. …" text in a field is only an example, not a value. Save changes only the lines whose value changed and leaves the rest as written. Changes you have not saved are kept when you look at another rule; its name then has a `*`.
- Wear can be points or a share: `0-50` is 0 to 50 points worn, `50%-100%` half worn or more, `100-` 100 points and up. 0 is new.
- **Raw** tab: edit the `.properties` text.
- **Delete rule…**: the rule file and its icon go to the Recycle Bin; an icon other rules use stays.

### Add an item icon
1. Pick the item.
2. Pick when the icon changes; each kind has a picture: **By name**, **By wear** (2 to 6 stages, items that wear only), **By enchantment** (tick enchantments, one rule each), **Always**.
3. Fill in the details (the name and how it matches, the stages or the enchantments) and the folder; the rules to be made are listed with their conditions, with a warning when files of the same name would be overwritten.
4. Press Create. Each rule's icon starts as a copy of the vanilla icon; press Paint icon on the right to change it. With **3D model** chosen under "The icon is", the vanilla icon is made into a 3D model of the chosen thickness instead; shape it afterwards with Edit in Model mode.

<a id="light"></a>

## Light

Light mode sets each picture's shader maps and lights the view with the game's sun, moon and light blocks.

### Shader maps
- Click a face in the view or choose a picture in the textures list; **Shader maps** then works on that picture.
- The five small pictures at the top: colour, normal, metal, glow, rough.
- **Apply to**: all, bright pixels or dark pixels (split by **Threshold**), e.g. to make only the bright parts glow.
- **Metal / Not metal**, **Roughness**, **Emission**: set the values.
- **Normals (bumps)**: **From the colours** makes bumps from light and dark, **Strength** sets their depth; **Flat again** clears them.
- **Paint normals / Paint the specular map** open the maps on the canvas to paint by hand.
- **Delete the maps**; `Ctrl+Z` undoes.
- **Import from a shader pack…**: choose a LabPBR pack folder (unzipped first); its `*_n.png` and `*_s.png` maps are copied in, ones already here are kept.

> Saved as LabPBR: `name_n.png` (normal) and `name_s.png` (specular). In game Tessera turns them into Bedrock texture sets, seen with Vibrant Visuals and other graphics that support them.

### Sun, time and weather
- The view shows the game's sun (the moon at night) and its path across the sky. Drag the sun to change the time and facing.
- The **Time** slider, or **Sunrise / Noon / Sunset / Midnight**. From 6 to 18 it is the sun, otherwise the moon.
- **Facing**: where the sun rises; **Strength**: how strong the light is overall.
- **Weather**: clear, rain (darker, surfaces wet and shiny), thunder (darker still, with lightning).
- The background turns the colour of the sky for the time and weather.

### Light blocks
- Choose **Light block**, set its **Light level** (0–15) and press **+ Place**. Torches, lanterns, glowstone, sea lanterns, soul torches and redstone torches are there too, each with its in-game brightness and colour.
- Up to 4. Each one's level can be changed in the list; × removes it.
- Drag a light block in the view to move it across; hold `Shift` while dragging to move it up and down. The line below it points at the ground.

<a id="game"></a>

## In game and the live link

### In game
- In game mode shows what Tessera bakes for the game, updated after saving. It can only be looked at, not changed.
- A block the pack only gives new textures (stairs, leaves, grass) keeps its vanilla shape in the game and gets the biome's colour; it is drawn that way here. An animated texture shows only its first frame on these blocks here; in the game it moves (Tessera 1.3.2 or newer).

### Preview in the game
- File → Preview in the game: choose a game with Tessera (a LeviLauncher instance with `mods/Tessera`). The pack is linked into that game's Tessera pack folder (not copied).
- Saved changes go to the game when you press **Apply to the game** at the top; it reloads in the world within a few seconds and pauses meanwhile.
- **Apply every save at once** is possible, but each save reloads everything, which is less stable.
- An older Tessera does not reload by itself: update it, or press `F3+R` in the world.

### Game check
Once a game is linked, the Game check panel shows what happens there (Tessera 1.3.0 or newer).
- At the top: whether the game is running, in the menus, in a world or loading. Reload has the game reload the packs now.
- **Follow the block in the game**: look at a block in the world and press `F3+S`; Studio picks that block in the state it is in (facing, powered and so on), ready to edit. Turn it off to stay where you are.
- **The game's picture**: Take a picture captures the game's window; After every load takes one after each reload. Drag the panel beside the 3D view to compare. The game's window must not be minimized; while the game is loading and does not answer, the picture comes once it does.
- **Last load**: how many rules, connected textures and item icons the game took in, and the warnings and errors it logged while loading. They come from every pack switched on in the game, not only the one being edited, and are listed as the game wrote them. When a message names a file of this pack, Open shows it in the JSON panel.

<a id="check"></a>

## Check

The Check tab lists problems in the blocks, rules and item definitions; look at it before exporting. The lower right corner also says how many there are; click it to open this tab.

- At the top: how many rules, blocks and textures there are.
- **Problems in the blocks**: mistakes in settings, missing models and anything else the bake found.
- **Problems in rules and other files**: mistakes in connected textures, item icon rules and item definitions, or pictures and models they cannot find. Click a file name to open it.
- **Blocks that keep the game's shape**: fences, walls, bars, chorus plants and a few more. The game draws them with its own shape and texture, so changes here have no effect (connected textures still work).
- Mob models (`optifine/cem`) and sounds are not checked.
- **Textures not found**: pictures neither the pack nor the game has; they show as magenta checks in the view. Click a name to show that texture in Details.

<a id="settings"></a>

## Settings

Settings is in the menu bar at the top.

### General
- **Language**: 繁體中文, 简体中文, English.
- **Interface size**.
- **Closing the left drawer by itself**: when switching modes or opening the canvas, or once you start working in the view.
- **Auto reload**, **saving paintings by themselves** (2 s after the last stroke).
- **Image editor**: the system default (Paint etc.) or another program.
- **Look for a newer version on start**, **Include test versions**.

### Updating
- When a newer version is out, a green "New version …" appears in the menu bar; click it to see what changed.
- **Download and update** puts the new program in place; **Restart** to use it, or choose Later and it starts the next time.
- **Skip this version** stops the reminder for that version (later ones are still offered).
- Help → Check for updates... looks any time; the bottom of that menu shows your version.
- Updating only replaces `TesseraStudio.exe` (and the manual in `docs`); your settings and packs stay as they are.

### Preview
- Background, ground grid, block outline, turn speed, inverted left/right or up/down drag.

### Move handles
- Handle style (arrows, Unity style, thin lines), size and default axes (world / local).

### Vanilla assets
- Bedrock game folder: found automatically or set by hand.

### Shortcuts
- Every action's key can be changed: click it and press the new key (`Esc` cancels); keys can also be cleared or reset.

<a id="keys"></a>

## Keyboard shortcuts

### General
- `Ctrl+N` new pack · `Ctrl+O` open folder · `Ctrl+I` import textures · `Ctrl+B` add block · `Ctrl+E` export · `F5` reload · `F1` manual
- `Ctrl+C` / `Ctrl+V` copy and paste (textures, models, state settings, canvas)

### The view
- Arrow keys move the view · `PageUp` / `PageDown` zoom · `Home` reset view · `Esc` clear the pick · `Backspace` back
- `Q` pick faces · `P` paint

### Model
- `W` move · `E` rotate · `R` resize · `X` world / local axes
- `Alt`+arrow keys, `Alt+PageUp` / `Alt+PageDown` nudge the part one step
- While dragging: `Shift` quarter steps, `Ctrl` no snapping · `Ctrl+Z` / `Ctrl+Y` undo and redo

### Paint
- `B` pencil · `E` eraser · `G` fill · `I` picker · `M` select · `V` move
- `[` `]` brush size · `,` `.` previous / next frame
- `Ctrl+Z` / `Ctrl+Y` undo and redo · `Ctrl+C` / `Ctrl+X` / `Ctrl+V` copy, cut, paste · `Ctrl+A` select all · `Delete` clear · `Enter` drop a paste · `Ctrl+S` save
- Move tool: arrow keys nudge pixels (`Shift`: 4 at a time)

> Keys can be changed in Settings → Shortcuts; these are the defaults.
