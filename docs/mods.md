# Mods

**[PCSX2 texture packs](pcsx2-packs.md)** can be installed directly as folders or serial ZIPs.
Turn each one on in **Options > Mods** at the title, then restart. The setup and build instructions
below apply to native mods.


A mod changes what the game reads from your disc, without changing the disc. You keep the mod's sources in `mods/`; the
setup cooks them into the files the game reads; the game reads them in place of the disc's. With no mod cooked, or with
`RAC3_MODS=0`, the game reads exactly what it read before.

What a mod can change today: a level's gameplay file (where its mobys, ties and shrubs are: an edited level) and the
texture tables of the worlds and the mobys, with either World Renderer. The engine does the work (`engine/docs/modding.md`, step M8): its
`rac::content` cooks the sources and looks the files up; this game says where they are.

## A mod's folder

```
mods/<mod>/
  mod.json                     optional: its name and who made it (below)
  gameplay/<level>.json        a level's gameplay file as a document (engine/tools/cook/rac3_gameplay.py), edited
  look/level<NN>.txt           lines over the level's light file, data/lights (lamps, the sun, interiors: docs/lighting.md):
                               a line adds an entry, `was <x y z>` at its end replaces the lamp there, `remove ...` takes one away
  textures/<path>/             a texture table exported by engine/tools/cook/textures.py, its PNGs edited
                               (<path> as the game looks it up: mrp/world/level1/textures_tie)
```

`mod.json` is the same as in the other games, every field optional: `{"name": "...", "author": "...", "version": "...",
"description": "...", "priority": 0, "game": "rac3"}`. Without it the mod is named after its folder. When two mods change the same
thing the higher `priority` wins, then the first by folder name. A mod whose `game` is another's is not loaded. A folder whose name starts with `.` or
`_` is not a mod.

Make a level's document from your disc, edit it (by hand, or with the engine's editor, `engine/tools/editor`), and put it
in `gameplay/`:

```
python3 engine/tools/cook/rac3_gameplay.py to-json assets/iso/rac3-ntsc-u.iso <level> mods/<mod>/gameplay/<level>.json
```

A mod can also hold skins for Ratchet, `skins/<id>/skin.json`: nothing to cook, read from the mod's own folder ([skins.md](skins.md)).

## Cooking

```
./setup.sh --mods
```

builds `rac3-modcook` and cooks each folder of `mods/` into `assets/generated/mods/<mod>/` (a full `./setup.sh` does it
last). A mod whose sources have not changed since its last cook is not cooked again; a mod whose folder you removed has
its build removed. What a mod cooked to:

```
assets/generated/mods/<mod>/
  sectors/<first sector>.bin   the disc's sectors the edited level takes (packed as the disc's), with its .orig: the stamp
                               of the sectors it replaces, so a mod cooked from another disc (another region's) is refused
  textures/<path>.mrpt         the texture table
  rac3-gameplay.json, textures.json, *.log   the cook's records (what was cooked from which sources) and logs
```

## Playing

**Main menu > Options > Mods** lists the mods, with their author, version and description, and turns each on or off: the change
applies at the next start. The entry is there only when there are mods, and only in the main menu. A mod is on until you turn it
off. "Needs setup" means that it was not cooked, or that its files changed since: run `./setup.sh --mods`. "Not loaded" means that its
`mod.json` cannot be read, or that it is for another game. The choices are kept in `mods.txt` in the game's settings folder ([Settings](settings.md)).

The log names each mod and says why one is not on (`[mods] ...`). `RAC3_MODS=0` plays without them, `RAC3_MODS_DIR=<folder>`
reads every build of another folder. A run with `RAC3_HEADLESS` reads no choices (`RAC3_MODS_FILE=<file>` gives it some).

An edited level must stay the size the disc gives it: a level larger, packed, than the disc's is refused at the cook (the
log says by how much). Two mods that change the same level: the first one, by priority and then by name, is taken, and the log names the other.

## The code

The list, the choices and the page's words are the engine's `rac::mods` (`engine/docs/mods-menu.md`). Here:
`runtime/kernel/mods.cpp` (the folders, the builds over the disc's reads), `runtime/kernel/mod_steps.h` (what the setup cooks),
`src/enhance/mods_page.cpp` (the page). They are tried on made-up mods, with no disc:

```
cmake --build build --target rac3-mods-test && ./build/rac3-mods-test
```
