# Skins

What Ratchet wears. A skin is a folder of a mod that gives a new look to some of his textures, through the engine's `rac::skin`
(its [docs/skins.md](https://github.com/RAC-Native/rac-engine/blob/main/docs/skins.md) has `skin.json`: a picture, or a recipe of
recolours and layers over the player's own texture). Off by default, and no skin is shipped: with none worn, or none found, nothing is
made or looked up and the picture is the game's.

**Options > Gameplay > Ratchet's Skin**: Original, then the skins found by name. The row is there only when there is at least one. The
choice is kept in `~/.config/rac3-native/skins.txt` (rac1's file: `player1 <id>`) and shows at once.

## Where the skins are

```
mods/<mod>/skins/<id>/skin.json    a mod's (a mod that is on; the mods in their order, mods.md; of two skins with one id the first counts)
data/skins/<id>/skin.json          the player's own
```

A skin needs no cooking: the mod's own folder is read, at the start of the game. `"game"` must be `"rac3"` or `"*"`, `"character"`
`"hero"` (or left out). Pictures are PNG, of any size up to 8192.

## Painting one

`RAC3_SKIN_DUMP=<folder> ./build/rac3-native`, then load a level: each of Ratchet's textures is written there as `<hash>.png`, and
`index.txt` says which armor file and which texture each one is. The hash is the name to use in `skin.json`. These are the game's
pictures, taken from your own disc: do not put them in a mod you share; share a recipe, or a picture of your own.

## How it works

`src/render/skins.{h,cpp}` finds the skins and makes the textures; `src/render/mrp_world_renderer.cpp` draws with them.

- Ratchet is always drawn from the armor files (`mrpm::kTableArmor` + k, the same on every level), in play and in the cutscenes, so
  only those tables are looked at. Their textures are hashed as rac1 does (FNV-1a 64 over width, height and level 0's texels): what a
  skin does not name keeps the game's texture. Any armor a skin should cover needs its textures named.
- When the worn skin or the level changes, `wear_skin` makes the skin's textures (once each; box mips) in arrays of their own, after
  the level's. `tex_ref` is the one place where a draw finds its texture: it gives the skin's when there is one.
- A skin's texture keeps its original's opacity (an opaque texture stays opaque whatever the picture's alpha) and never has more mips
  than it: the draws' sorting and the shadow casters' lists, made from the original, hold when the skin changes.
- The texture's table and number stay the original's for everything else (the materials of the light files, the checks).
- Only rac1's renderer (`RAC3_RENDERER=mrp1`) draws skins; the batch MRP and the GS replica draw the original.

Testing: `RAC3_SKIN=<id>` a skin for this run, headless too; `RAC3_SKINS=0` none; `RAC3_SKINS_DIR` another folder instead of `data`;
`RAC3_MODS=0` leaves the mods' out. `rac3-skins-test` (no disc needed) tries the finding, the choice and the making on made-up pictures.

## Not there yet

- **Multiplayer** (levels 40 and on) keeps the original look: more than one Ratchet is on the screen, and the draw does not say which
  player's it is. It needs the player of each hero moby kept with its draw (`src/render/mrp_world_scene.cpp`, where the moby's table
  is chosen), and the choice sent to the others.
- **Fur** (rac1's shells, the engine's docs/fur.md) needs drawing of its own on RAC3's model.
- Other characters: only `hero` is read.
