# Mods

A mod changes what the game reads from your disc, without changing the disc. You keep the mod's sources in `mods/`; the
setup cooks them into the files the game reads; the game reads them in place of the disc's. With no mod cooked, or with
`RAC3_MODS=0`, the game reads exactly what it read before.

What a mod can change today: a level's gameplay file (where its mobys, ties and shrubs are: an edited level) and the
texture tables of the worlds and the mobys. The engine does the work (`engine/docs/modding.md`, step M8): its
`rac::content` cooks the sources and looks the files up; this game says where they are.

## A mod's folder

```
mods/<mod>/
  gameplay/<level>.json        a level's gameplay file as a document (engine/tools/cook/rac3_gameplay.py), edited
  look/level<NN>.txt           lines over the level's light file, data/lights (lamps, the sun, interiors: docs/lighting.md):
                               a line adds an entry, `was <x y z>` at its end replaces the lamp there, `remove ...` takes one away
  textures/<path>/             a texture table exported by engine/tools/cook/textures.py, its PNGs edited
                               (<path> as the game looks it up: mrp/world/level1/textures_tie)
```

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

`./build/rac3-native` reads every mod in `assets/generated/mods/`, in the order of the folders' names; the log names each
(`[mods] ...`). `RAC3_MODS=0` plays without them, `RAC3_MODS_DIR=<folder>` reads the builds from another folder.

An edited level must stay the size the disc gives it: a level larger, packed, than the disc's is refused at the cook (the
log says by how much). Two mods that change the same level: the first one, by name, is taken, and the log names the other.
