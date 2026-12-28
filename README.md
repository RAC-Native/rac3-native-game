# rac3-native

A native port of **Ratchet & Clank: Up Your Arsenal** (Ratchet & Clank 3, PlayStation 2, 2004) in C++, for Linux and
Windows (Vulkan or OpenGL).

At setup, the game's code is translated from your own disc into C++: the boot program, the front end and every level. The
PS2's hardware is replaced at a high level, and the picture is drawn by your GPU. It is not an emulator: the game's code
runs as native code. Hand ports of single functions, checked against the original code, replace translated ones over time.
The parts the ports of the series share are in [rac-engine](https://github.com/RAC-Native/rac-engine) (`engine/`).

**Status: first release.** The game boots, saves, plays its movies and its sound, and its story has been played from the
start to the end (on Windows, by a tester). Expect bugs all the same. The known ones are in the
[issues](https://github.com/RAC-Native/rac3-native-game/issues); the technical state is in [Status](docs/status.md).

## Legal

- This repository contains **no game assets and none of the game's code**: no executable, no levels, textures, models,
  sounds or movies.
- To play, you need **your own copy** of the game, as an ISO image you made yourself: the North American PS2 disc
  `SCUS-97353`. The European disc (`SCES-52456`) is recognised but cannot run the game yet. Everything is extracted and
  generated from your disc on your machine; do not share what the setup writes in `assets/` and `build/`.
- *Ratchet & Clank* is a trademark of Sony Interactive Entertainment. This project is not affiliated with, authorised or
  endorsed by Sony Interactive Entertainment or Insomniac Games.

## Setup

One command checks your system (and says what to install), checks your disc, translates the game's code from it and builds
the game. The first run translates and compiles the whole game: about half an hour on a PC with 8 cores and 16 GB of memory
(8 GB works, more slowly). The setup picks how many jobs to run from your cores and memory (`-j N` to choose). The next runs
only build what changed.

**Linux** (a C++20 compiler, CMake, Python 3.8 or newer):

```bash
git clone --recurse-submodules https://github.com/RAC-Native/rac3-native-game.git
cd rac3-native-game
./setup.sh --iso /path/to/your/up-your-arsenal.iso
./build/rac3-native
```

**macOS** (Apple silicon; experimental): the same commands. The game draws with Vulkan through MoltenVK, from
[Homebrew](https://brew.sh): `brew install cmake shaderc vulkan-loader molten-vk ffmpeg`.

**Windows**: double-click `setup.cmd` and give it your disc image. It prepares its own tools in `.toolchain\` (a private
MSYS2). Then `play.cmd` starts the game.

After a `git pull`, run the setup again, or let it update the game itself: `./setup.sh --update` (the newest release; `--channel development` for the dev branch). It never overwrites your own changes, and keeps the previous program if anything fails. `./setup.sh --help` lists its options. The movies need FFmpeg's libavcodec;
without it the game is built without them.

## What it adds

All of it is optional, and the original look and controls stay available:

- widescreen and ultrawide formats, higher resolutions, a wider view, objects drawn from farther away;
- modern lighting and shadows ([Lighting](docs/lighting.md));
- the Modern control style, keyboard and mouse ([Input](docs/input.md));
- mods ([Mods](docs/mods.md)).

The settings are described in [Settings](docs/settings.md), and so is [bringing your PS2 saves over](docs/settings.md#ps2-saves).

## If the game crashes

A window says so and gives the path of a report: a text file in the `crash-reports` folder beside your saves. Attach it to an
[issue](https://github.com/RAC-Native/rac3-native-game/issues) and say what you were doing. It holds the versions, your graphics
card and driver, the level and where in the code the game stopped; your user name is taken out, and nothing is ever sent.

## Documentation

- [Overview](docs/overview.md): the approach, and how a port is proved.
- [Status](docs/status.md): where the port stands.
- [Architecture](docs/architecture.md): the source tree and the rules the code follows.
- [Rendering](docs/rendering.md), [Vulkan](docs/vulkan.md), [Performance](docs/performance.md): how the picture is
  drawn and how fast.
- [Audio](docs/audio.md), [Settings](docs/settings.md), [Bug fixes](docs/bug-fixes.md), [Input](docs/input.md), [Mods](docs/mods.md),
  [Skins](docs/skins.md),
  [online play](docs/online-mp.md) (a design): the other systems.
- [RAC3 Native](docs/native.md): the way to a game with no translated code left.
- [Decisions](docs/decisions.md): the architectural decisions.
- [Branches](docs/branches.md): the branches and the engine's pin.
- `docs/reversing/`: notes on how the game works.

To contribute, enable the hook that keeps the game's files out of the repository:

```bash
git config core.hooksPath tools/git-hooks
```

## How we use AI

RAC Native is a fan project led by people and built with heavy use of AI coding tools, mainly Claude. AI writes much of the code. We decide what to build, set the direction and playtest the games. The code is public, so you can judge it for yourself.

## Licence

The project's own code is under the [MIT licence](LICENSE) (RAC-Native contributors, see [CREDITS.md](CREDITS.md)). The third-party components are listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
