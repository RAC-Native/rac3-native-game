# Settings

What a player can set, where it is kept, and the debug tools. rac3-native has no options pages of its own yet (rac1-native-game's
[Settings](https://github.com/RAC-Native/rac1-native-game/blob/main/docs/settings.md) come over as the port reaches them);
the controls' bindings are in `~/.config/rac3-native/controls.txt` ([`reversing/pad.md`](reversing/pad.md)), the memory card
in `~/.local/share/rac3-native/memcard` (another with `RAC3_MEMCARD_DIR`, a testing variable).

## Debug tools

The debug tools are for development and testing. They are off unless asked for with `--debug-tools` on the command line or
`RAC3_DEBUG_TOOLS=1` in the environment (the gate is `debug_tools_gate` in `src/host/main.cpp`, which runs before anything
else):

```bash
./build/rac3-native --debug-tools
```

| | Without the debug tools | With `--debug-tools` |
|---|---|---|
| The debug menu (F1, or R3 on the pad) | not available; R3 is the game's | open / close |
| Moving Ratchet by hand (F2, or L3) | not available; L3 is the game's | on / off |
| Pause, single step, the game's speed, the stats overlay, the language, a state snapshot | not available | the debug menu's Game tab |
| Health, bolts, god mode, infinite bolts, killing Ratchet, teleporting him, saved positions | not available | the Player tab |
| Giving, equipping and taking back items and weapons, their ammo, infinite ammo | not available | the Items tab (the game's own `give_item`) |
| The mobys: the list, inspecting one, freezing, retiring, going to one | not available | the Mobys tab |
| The game camera's numbers | not available | the Camera tab |
| The MRP's drawers on or off (the VU1 programs' own path instead), layers hidden, the GS replica's primitives by kind | the MRP, everything drawn | the Rendering tab |
| The sound's gain, the movies' volume, the 989snd trace | not available | the Audio tab |
| Reloading the level, going to another (only level 1's code is generated) | not available | the Levels tab |
| The unported calls reached, an EE memory viewer | not available | the Engine tab |
| The Profiler (frame time, CPU and GPU per stage, the workers, the threads, the memory, CSV and Chrome trace exports) | not available | the Profiler tab, and its overlay |
| `RAC3_*` testing variables | removed from the environment at start, with a message | honoured (the list: `src/host/main.cpp`'s header) |

What each tab does and the RAC3 addresses it uses (each checked in a run): [`src/_devtools/README.md`](../src/_devtools/README.md).
rac1's Lights, Sun, Textures and Unlocks tabs, its hoverboard and its free camera have no RAC3 counterpart yet; the README says
what each waits for.

The debug menu's code is in `src/_devtools/` and can be left out of the build entirely with `-DRAC3_DEVTOOLS=OFF`; the
profiler (`src/profiler/`) stays in the program, its zones one atomic load each while nothing records.

**Environment variables a player may use** (always honoured: `PLAYER_ENV` in `src/host/main.cpp`): `RAC3_ISO` (the disc
image's path), `RAC3_WINDOW`, `RAC3_FULLSCREEN`, `RAC3_VSYNC`, `RAC3_NO_AUDIO`, `RAC3_PIPELINE`,
`RAC3_SINK_THREAD`. `RAC3_HEADLESS` runs without a visible window for automated tests, and also allows the testing variables.
