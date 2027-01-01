# Changelog

What changed in each release. Releases are source only: you build the game with `./setup.sh` (`setup.cmd` on Windows)
from your own disc (the North American `SCUS-97353`). Issue numbers refer to this repository's issues. The engine's own
changes are in [engine/CHANGELOG.md](engine/CHANGELOG.md).

## Unreleased

- **The world is drawn by the shared engine.** On Vulkan, Options > Display > World Renderer is now Native unless you choose
  otherwise: terrain, buildings and plants are drawn by the renderer Ratchet & Clank 2 also uses, which takes less work from the
  processor and the graphics card. Classic is still there, and is what OpenGL and DirectX 12 use. Mods that change the world's
  textures work with both ([Settings](docs/settings.md#world-renderer)).
- **One shadow, not two.** With Graphics: Enhanced and the sun's shadows, the original game's shadows under the characters were drawn as
  well. Now they are hidden while the new ones are there, and back where there are none (indoors, or with Lighting: Original).
- **Shadows that stay.** With Graphics: Enhanced on Vulkan, the sun's shadows no longer come and go as the camera turns: buildings,
  terrain and objects out of the picture cast theirs too ([Lighting](docs/lighting.md)).
- **Less delay between the pad and the screen with V-Sync on**, above all on a 60 Hz display: the game reads the pad after the wait for
  the display and keeps one picture waiting to be shown, not all that fit
  (`RAC3_FRAME_QUEUE=0`: as before).
- **The right speed on a second monitor.** With V-Sync on, the game was paced for the monitor of Options > Display (or the main
  one) even when the window had been moved to another: on a 60 Hz monitor beside a 120 Hz one it could run at half speed. It
  follows the monitor the window is on now, also when it is moved while playing. On Wayland a window's place is not known:
  choose the monitor in Options > Display.
- **Bug fixes**: Options > Gameplay has a first switch for a bug of the original game, off by default. **Fix: Comic Objects**: in
  Qwark's vid-comics the object he carries no longer disappears when he is far from the camera, as on the later discs
  ([Bug fixes](docs/bug-fixes.md)).
- **When the game crashes, it says so.** A window tells you that the game had to close and where the report is: a text file in
  the `crash-reports` folder beside your saves, with the game's version, your graphics card and driver and where in the game it
  happened. Attach it to an issue to help us fix it. Your user name is taken out, and nothing is ever sent.
- **After a crash the game asks how to start.** Before, a crash with Vulkan or DirectX 12 sent every later start to OpenGL without a
  word, until you chose the renderer again. Now your renderer stays, and the next start asks: normally, or in safe mode (OpenGL, 4:3,
  low resolution, no added effect) for that time only, with your settings left as they are. Closing the game with Alt+F4 is not a
  crash ([Vulkan](docs/vulkan.md)).
- **First Agents** (Options, Gameplay; off by default): the Agents of Doom with the first robot they had, never used in the released
  game but still on the disc. Its model and code are read from your own disc. It takes effect from the next level; level 11
  keeps the released agents ([Settings](docs/settings.md)).
- **Making the save data again no longer erases your saves.** With the first save file missing, empty or cut short, the game said that
  there was no save data and offered to make it, and a yes put a new game over all four slots. Now the slots that hold a save stay.
- **Closing the game while a level loads** waits for the files being read (a fraction of a second) instead of ending under
  them, which could crash on the way out.

## 0.1.1

- **The setup no longer deletes a disc image kept in the game's own folder.** In 0.1.0, a disc image saved as a real file at
  `assets/iso/rac3-ntsc-u.iso` or `assets/iso/rac3-pal.iso` could be deleted by the setup, which makes a link with that name
  to the image you give it. Now that file is used as it is when it is the image you give, and kept beside the link under
  another name (`rac3-ntsc-u-1.iso`) when it is a different one. Images kept anywhere else were never touched.
- Nothing else changes: the same engine (v0.1.25) and the same game.

## 0.1.0

The first public release. The whole story has been played from the start to the credits, and on into Challenge Mode, on
Windows with keyboard and mouse (issue #3, Test 8).

### The game
- The boot program, the front end and every level translated from your disc into C++ at setup and built as native code;
  hand ports of single functions, checked against the translated ones, where speed or the PC needs them.
- Saves on a memory card of files (`~/.local/share/rac3-native/memcard`, `%APPDATA%\rac3-native\memcard` on Windows); a save the
  computer cannot write is reported to the game as failed, not as saved.
- The movies (with FFmpeg's libavcodec) and the sound, with the IOP's mixer.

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
- Loading a save brought back the language it was made in, and kept it: the language chosen last in Options now wins.

### Setup
- `./setup.sh --update` fetches the new version itself (the newest release, or the dev branch with `--channel development`), never
  overwrites your changes, and keeps the previous program when anything fails. `--check` says what a setup would redo.
- On Linux the setup checks the build's tools first and prints the line that installs what is missing.
- After an update the game's code is generated again when the code generator changed (this release's does).
- Much faster: the setup picks its jobs from your cores and memory, and the code's translation runs in one process. On a PC
  with 16 cores, generating the code takes 12 minutes and the build 20 (it was about two hours with 2 jobs). 16 GB of memory is
  recommended; 8 GB works, more slowly.

### Known issues
- Qwark's Hideout: the lasers before the PDA may still be invisible (not yet verified in play). The end of level Qwark logo's edges, the ninja-type enemy now and then stuck at the end of its flip, and the others in the
  [issues](https://github.com/RAC-Native/rac3-native-game/issues).
- The European disc (`SCES-52456`) is recognised but cannot run the game yet.
