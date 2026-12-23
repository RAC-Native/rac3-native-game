# Changelog

What changed in each release. Releases are source only: you build the game with `./setup.sh` (`setup.cmd` on Windows)
from your own disc (the North American `SCUS-97353`). Issue numbers refer to this repository's issues. The engine's own
changes are in [engine/CHANGELOG.md](engine/CHANGELOG.md).

## 0.1.0 (not released yet)

The first public release. The whole story has been played from the start to the credits, and on into Challenge Mode, on
Windows with keyboard and mouse (issue #3, Test 8).

### The game
- The boot program, the front end and every level translated from your disc into C++ at setup and built as native code;
  hand ports of single functions, checked against the translated ones, where speed or the PC needs them.
- Saves on a memory card of files (`~/.local/share/rac3-native/memcard`, `%APPDATA%\rac3-native\memcard` on Windows); a save the
  computer cannot write is reported to the game as failed, not as saved.
- The movies (with FFmpeg's libavcodec) and the sound, with the IOP's mixer.
- The rewards for Ratchet & Clank 1's and 2's saves, read from rac1-native's and rac2-native's folders; rac2-native's card is
  also found in a folder beside this one, wherever RAC2 is played from.

### Graphics
- Vulkan (the default) or OpenGL; widescreen and ultrawide (16:9, 21:9 and wider) with the HUD placed for the wide picture and the
  first person's reticle kept round; higher resolutions, a wider view, objects drawn from farther away.
- Modern lighting and shadows beside the original look ([Lighting](docs/lighting.md)).

### Menus and controls
- HD menus and HUD (on by default; the original look in Options > Display > HD Menus): sharp type, amber panels and
  PlayStation button prompts, with the PC's pages: Controls, Display, Graphics, Audio and Language, Gameplay
  ([Settings](docs/settings.md)).
- Exit to Desktop on the title screen and in the pause menu, with a Yes / No question.
- The mouse in the menus; keyboard and mouse in play; gamepads chosen from a list; the Modern control style
  ([Input](docs/input.md)).
- Mods ([Mods](docs/mods.md)).

### Fixed since the testers' builds
- Qwark's Vid-Comic 2: the electric beams were drawn toward the bottom left corner (the code generator's stack, engine 0.1.12).
- Daxx: the taxi's trail no longer fills the screen (ten levels gained a function the generator had missed).
- The ultrawide reticle was stretched.
- RAC2's saves were not found on Windows when RAC2 runs from its own folder.
- Loading a save brought back the language it was made in, and kept it: the language chosen last in Options now wins.

### Setup
- `./setup.sh --update` fetches the new version itself (the newest release, or the dev branch with `--channel development`), never
  overwrites your changes, and keeps the previous program when anything fails. `--check` says what a setup would redo.
- On Linux the setup checks the build's tools first and prints the line that installs what is missing.
- After an update the game's code is generated again when the code generator changed (this release's does).

### Known issues
- Qwark's Hideout: the lasers before the PDA may still be invisible (being checked). The end of level Qwark logo's edges, the ninja-type enemy now and then stuck at the end of its flip, and the others in the
  [issues](https://github.com/RAC-Native/rac3-native-game/issues).
- The European disc (`SCES-52456`) is recognised but cannot run the game yet.
