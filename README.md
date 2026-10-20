# rac3-native

> **Current state:** the very start. The PS2 hardware layer and the setup are in place; nothing of the
> game is ported yet, and the game shows a black screen. See [Status](docs/status.md).

A native PC port of **Ratchet & Clank: Up Your Arsenal** (Ratchet & Clank 3, PlayStation 2, 2004), for
Linux and, later, Windows.

The game's own code is ported to C++, function by function, from the original North American release
(`SCUS-97353`), and each port is proved against the original code. It is not an emulator: the game's
code runs as native C++, and a native OpenGL renderer draws the 3D from the game's own decisions.

It is the sister project of [rac1-native-game](https://github.com/RAC-Native/rac1-native-game), the
port of the first game, and follows the same approach, rules and engine.

## Legal

- This repository contains **no game assets and none of the game's code**: no executable, no levels,
  textures, models, sounds or movies.
- To play, you need **your own copy** of the game, as an ISO image you made yourself: the North
  American PS2 disc `SCUS-97353`, or the European PAL disc `SCES-52456`. Everything is extracted and
  generated from it on your machine.
- *Ratchet & Clank* is a trademark of Sony Interactive Entertainment. This project is not affiliated
  with, authorised or endorsed by Sony Interactive Entertainment or Insomniac Games.

## Quick start (developers)

You need Linux, CMake, a C++20 compiler (GCC or clang), Python 3.8+, a GPU with OpenGL 4.6, and your
ISO of the game.

```bash
./setup.sh --iso /path/to/your/up-your-arsenal.iso
RAC3_HEADLESS=1 ./build/rac3-native
```

Then enable the pre-commit hook, which keeps the game's files out of the repository:

```bash
git config core.hooksPath tools/git-hooks
```

## Documentation

- [Status](docs/status.md): where the port stands, and the plan.
- [Overview](docs/overview.md): the approach; how a port is proved.
- [Decisions](docs/decisions.md): the architectural decisions (shared with rac1-native-game, plus this project's own).
- [Architecture](docs/architecture.md): the source tree and the rules the code follows.
- `docs/reversing/`: notes on how the game works.

## Licence

The project's own code is under the [MIT licence](LICENSE). The third-party components it uses are
listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
