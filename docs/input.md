# Input

How the PC's keyboard, mouse and gamepads reach RAC3's pad, and the PC's own controls (M21). The model is
rac1-native-game's ([its input.md](https://github.com/RAC-Native/rac1-native-game/blob/main/docs/input.md)); this page
says what RAC3 has of it and how it differs. How the game reads its pad: [reversing/pad.md](reversing/pad.md).

```
GLFW: keys, mouse buttons, the captured cursor's movement, the wheel, the first gamepad
  -> host_input.h: controls.txt's bindings -> the DualShock 2's buttons and sticks (compute, to_packet)
  -> libpad's stand-in (src/game/lib/libpad.h): port 0's pad, read by the game's own 0x3a3a00 / 0x3a3088
  -> the pad record *(0x1d52fc): +0x1a0 buttons held, +0x100..+0x10c the sticks (right x, y, left x, y)
the PC's actions (next / previous weapon) -> src/enhance/controls.h, between game frames
the game's motors (scePadSetActDirect) -> host_pad.cpp vibration_frame -> rumble.h -> the gamepad
```

Host code only: `src/host/host_input.{h,cpp}` (the bindings, rac1's), `src/host/host_pad.{h,cpp}` (the devices, the
Controls page), `src/host/rumble.{h,cpp}` and `dualsense.{h,cpp}` (rac1's, as they are), `src/enhance/controls.{h,cpp}`
(the weapon actions). Nothing under `src/game/` changes but libpad's stand-in (a host file: the motors' counter for the
host, `libpad_host.h`); no regeneration.

## The bindings, `controls.txt`

`~/.config/rac3-native/controls.txt` (`$XDG_CONFIG_HOME/rac3-native/`, or `RAC3_CONTROLS_FILE`), rac1's format and
keys: one `control = input, input, ...` line per PS2 control, then the PC's two actions `next_item` and `prev_item`.
Inputs: `key:<name>`, `mouse:left` / `right` / `middle` / `button4..8`, `mouse:+x` / `-x` / `+y` / `-y` (the captured
cursor's movement), `mouse:wheelup` / `wheeldown` (a notch is a press), `pad:<SDL name>`, `pad:+<axis>` / `-<axis>`.
A file written before M21 keeps its bindings; the new actions get their defaults.

| Setting | Values | Default | rac1 |
|---|---|---|---|
| `mouse_look` | 0, 1: a click in the window captures the cursor for the mouse's stick bindings | **0** (rac1: 1) | same key |
| `mouse_sensitivity` | 0.25 .. 4 on the page (the file: up to 100): 1.0 is 20 pixels in a game frame for a full tilt | 1 | same |
| `invert_look_y` | 0, 1 | 0 | same |
| `mouse_mode` | `stick`; `direct` is read but taken as `stick` (below) | stick (rac1: direct) | same key |
| `aim_sensitivity` | kept for rac1's Direct; unused | 1 | same |
| `vibration_strength` | 0 .. 1: the game's motors scaled (the page: Off, 25 %, 50 %, 75 %, 100 %) | 1 | rac1's Vibration is its own pulses (Advanced, `vibration` Off / Low / High) |

Default bindings are rac1's where RAC3 had them (M7), plus the weapons: **Next Weapon** wheel down and X, **Previous
Weapon** wheel up (rac1's). The mouse's right button stays Square (RAC3's M7 binding; rac1 moved it to L2 for its modern
aim, which RAC3 does not have).

## The mouse (Stick mode)

With `mouse_look` on and a mouse movement bound (the right stick's, by default), a left click in the window captures the
cursor (GLFW's disabled cursor, raw motion where the system has it: no pointer acceleration); that click is not given to
the game, nor is a left click while the cursor is free. Losing the focus, the debug menu taking the input, or turning
`mouse_look` off lets the cursor go. Its movement since the last host frame is a stick deflection: `dx * sensitivity / 20`
of a full tilt, clamped (rac1's relative-analog way, `host_input.cpp` `input_value`), mapped with the other inputs to the
round-to-square stick and the packet. Invert Look swaps the right stick's up and down whatever drives it. The camera then
turns at the stick's speed with RAC3's own springs and Camera options, everywhere the right stick works.

### Mouse: Direct (designed, not built)

rac1's Direct mode turns the follow camera by an angle proportional to the movement (no stick, no speed cap): its hand-ported
camera code takes the angles beside the pad. In RAC3 the camera code is generated: the angles need a hook point in RAC3's follow
camera, so a regeneration (every level unit rebuilt once, as M19's). See "Direct: the design" below. Until then `mouse_mode
direct` is read as `stick` and the page offers no Mouse Mode row.

## The wheel and the weapon actions

The wheel's notches are presses (rac1's `WheelPulse`): one host frame held, one released, up to 4 waiting a direction.
**Next / Previous Weapon** (`next_item`, `prev_item`) are no PS2 button: on their press, between game frames
(`enhance::controls_game_frame`, on the game's thread after the host frame's game frames):

- **The quick select open** (Triangle held: the HUD element in slot 3 of the table `0x2e6110` has the update 0x41ab20): its
  selection (+0x74) moves to the next (previous) slot holding an item, the choice's fade (+0x71) restarted, as the D-pad
  moves it (0x41ab20's own D-pad branch uses the slots' neighbour fields). The game equips it when Triangle is let go.
- **Else**, where the hero's own code could open the quick select (0x503b68's conditions: gameplay mode, the hero there and
  alive, `0x1a71c4` 0 or 3, `0x1a5dfc` not 2, `0x2d1630` / `0x143a06` clear, `0x1dfbc8` over 7, the state not 0x58, the
  `0x1a71cd` / `0x1a71c8` locks), and the quick select's slot empty: the next (previous) item of the two rings (`0x1d4c60`,
  `0x1d4c80`, 16 slots in turn) after the one in hand (`0x1a5e08`) is put in hand as 0x41ab20 does on Triangle's release:
  the switch counters (`0x1a7d00` + 1 when the item changes, `0x1a7d04` the play time's max, `0x1a7d08` the level's bit),
  the item asked for `0x1a71d8`, the recent items `0x503930(item)`, the ammo clamped to the version's most (row +0x8a when
  +0x84 is set). The item's model is loaded first when it is not (`0x429fc8` / `0x429db0`, as the ring does while an item is
  selected), the switch done once it is (within 2 s). The vision items 0x24..0x26 (the ring's specials: they set
  `0x1439f4` and call `0x510530`, nothing in hand) are passed over.

The addresses are level 1's, other levels' through their maps (`LV`); on a level without a map nothing is done.

## Vibration

RAC3 vibrates its DualShock 2 itself: each frame 0x3a3a00 sends the record's motors (+0x188) with `scePadSetActDirect`
(the small motor on / off, the big one's level). The game's own Vibration switch (Controls / Camera) stays the game's: when
it is off the game sends zeros. libpad's stand-in keeps what the game sent (`pad_host_motors`, and how many times,
`pad_host_motor_sets`); once a host frame `host_pad.cpp` gives them to the gamepad last read through rac1's `rumble.h`: the
big motor to the low-frequency (strong) motor, the small one to the high-frequency motor, each times **Vibration Strength**
(`vibration_strength`); a DualSense's left and right actuators take the same two. The pad is stilled when the game has not
set the motors for 150 ms (a load, the debug menu's pause, Pause on Focus Loss) and at the game's end. How the pad is
reached is rac1's: a DualSense's own output report (Linux hidraw, Windows HID), else the kernel's force feedback (Linux) or
XInput (Windows); macOS none. RAC3 sets no trigger effect and no light bar (rac1's Adaptive Triggers are its own pulses).

Testing: `RAC3_VIBRATION_LOG=1` prints the strengths when they change; `RAC3_DUALSENSE_OUT=<file>` (headless too) takes a
DualSense as connected and appends its output reports to the file.

## The Controls page

Pause > Options > Controls (and the main menu's): Device, the 17 remapping rows (rac1's: Cross .. Right Stick, **Next
Weapon**, **Previous Weapon**), Invert Look (Y), **Mouse Look** (Off, On), **Mouse Sensitivity** (0.25 to 4 by 0.25),
**Vibration Strength** (Off, 25 %, 50 %, 75 %, 100 %), the device's Defaults (the gamepad's put back the vibration's
strength, the keyboard and mouse's the sensitivity). Every row in the five languages (`src/enhance/page_text.cpp`).

## Testing input headless

`RAC3_HOST_INPUT` scripts the host's devices in a headless run through the same bindings, mouse and wheel handling as a
window: `<from>[-<to>]:<input>[+<input>..],..` with controls.txt's input names (held from `from` to `to`),
`mouse:wheelup` / `wheeldown` (a notch at `from`), `move:<dx>/<dy>` (pixels a frame, as a captured cursor's: only with
`mouse_look` on). `RAC3_CONTROLS_TEXT` gives a headless run controls.txt lines (`;` between them). Beside a pad script
(`RAC3_PAD_SCRIPT`) the host's pad is merged into it while it holds anything (libpad's `seen`; an idle host pad, every other
headless run, leaves the script as it is). `RAC3_HOST_INPUT_LOG=1` prints the pad made and the game's pad record when they
change, and the weapon actions' choices (`[items]`).
