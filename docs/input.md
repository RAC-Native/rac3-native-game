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

### Direct: the design

rac1 (`camera_follow.cpp` `cam0_place_frame` 0x2e9bb0): `cam0_stick(cam, a, b)` reads the right stick, then
`advanced_mouse_camera(cam, b)` turns the follow camera's offset (`*(cam + 0x70) + 0x130`) by the mouse's yaw about the up
axis and holds the stick's pitch spring (`*(cam + 0x70) + 0x1a8`, its +8 target, +0xc speed) where the mouse put it, then
`cam0_turn(cam, a, b)`, the collision and the aim run as they are. The cross-game map pairs RAC3's follow camera with it
(`assets/generated/xmatch/functions.txt`, level 1): `cam0_place_frame` 0x3e87b0 (graph, high), `cam0_stick` 0x3e7478 (call,
0.71), **`cam0_turn` 0x3e7668** (fuzzy, 0.77), `camera_angle_spring` 0x3f1438. The port:

1. `cam0_turn` 0x3e7668 a hook point (`tools/codegen/gen/hooks.txt`, `+main`: the generated function still there, the hook
   calling it), as M19's asset lookup and screen fade: **a regeneration**, every level unit rebuilt once (M19: about 2 h of
   generation at `--jobs 2`, the level units about 215 s each at -j1).
2. The hook (host code, `src/enhance/controls.cpp`): when Direct is on and the mouse moved, the angles (`host_input.h`
   `direct_look`, rac1's 0.0025 rad a pixel at sensitivity 1) applied as rac1's `advanced_mouse_camera`, on RAC3's offsets
   (to read first from 0x3e7478 / 0x3e7668 against rac1's 0x2e89b0 / 0x2e8bb8: the offset vector, the pitch spring, the
   stick's dead zone and range), then the generated `cam0_turn`; the host asks for the angles only when the hook ran the frame
   before (rac1's `advanced_mouse_direct`), else the mouse stays a stick (menus, the ring, scenes, Clank, the ship).
3. Proofs: Direct off, RAM every frame and pictures the same as main's; Direct on with no movement, the same; a scripted
   movement (`RAC3_HOST_INPUT` `move:`), the camera's heading turned by the expected angle (`RAC3_WATCH` on the camera).
4. The page's Mouse Mode row (Direct, Stick) and Aim Sensitivity once RAC3 has an aim mode to give it (rac1's modern aim is
   its own; RAC3's lock-strafe aims with the stick).

Several items can share that regeneration (Corrected Texts' text hook is already a hook point; the Advanced page's gameplay
rows if any need one).

## The wheel and the weapon actions

The wheel's notches are presses (rac1's `WheelPulse`): one host frame held, one released, up to 4 waiting a direction.
**Next / Previous Weapon** (`next_item`, `prev_item`) are no PS2 button: on their press, between game frames
(`enhance::controls_game_frame`, on the game's thread after the host frame's game frames):

- **The quick select open** (Triangle held: the HUD element in slot 3 of the table `0x2e6110` has the update 0x41ab20): its
  selection (+0x74) moves to the next (previous) slot holding an item, the choice's fade (+0x71) restarted, as the D-pad
  moves it (0x41ab20's own D-pad branch uses the slots' neighbour fields). The game equips it when Triangle is let go.
- **Else**, where the game could open the quick select (the conditions its two openers share, the hero's 0x503b68 and, with
  the game's own Quick Select pause `0x143a06`, the gameplay mode's 0x4b5368: gameplay mode, the hero there and alive, the
  byte `0x1a71c4` 0 or 3 (Ratchet), `0x2d1630` clear (set at a level's start), `0x1dfbc8` 8 or more, `0x1a71d2` clear,
  `0x1a5dfc` not 2, the hero's state not 0x58 / 0x74 / 0x39 / 0x1c / 0x31, `0x1df9d0` under 0.2, the
  `0x1a71cd` / `0x1a71c8` locks), and the quick select's slot empty: the next (previous) item of the two rings (`0x1d4c60`,
  `0x1d4c80`, 16 slots in turn) after the one in hand (`0x1a5e08`) is put in hand as 0x41ab20 does on Triangle's release:
  the switch counters (`0x1a7d00` + 1 when the item changes, `0x1a7d04` the play time's max, `0x1a7d08` the level's bit),
  the item asked for `0x1a71d8`, the recent items `0x503930(item)`, the ammo clamped to the version's most (row +0x8a when
  +0x84 is set). The item's model is loaded first when it is not (`0x429fc8` / `0x429db0`, as the ring does while an item is
  selected), the switch done once it is (within 2 s). The special items 0x24..0x26 (the ring's specials: they set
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

## Proofs (M21, `scratch/m21/tests.sh`, headless)

| Run | What | Result |
|---|---|---|
| Defaults: reference run (4000 frames), tour (20000) | M21's binary against main 518e9c3's, fresh baselines | RAM hashes every frame and the screenshots the same |
| `mouse` | `mouse_look 1`; `move:10/0` | pad right x 0xbf (half tilt), the game's record +0x100 0.210 (after its dead zone) |
| | `move:-40/5` | right 0x00 / 0x9f: the game's -1.000 / 0 (0x1f inside the dead zone) |
| | `move:0/-15` + `key:w` | right y 0x1f, left y 0x00: the game's -0.631 and -1.000, held 0x1000 (its stick-as-D-pad bit) |
| | `key:space`, `key:d` | Cross 0x0040; left x 0xff, the game's 1.000, held 0x2000 |
| | two wheel notches a frame apart, X, wheel up | next on frames 3140 and 3142 (the second waited for the release), next, previous: one frame each |
| `mouse_off` | the same script, the defaults (`mouse_look 0`) | the mouse's movement gives nothing; keys and the wheel as above |
| `sens` | sensitivity 2, Invert Look; `move:5/5` | right 0xd9 / 0x25 (0.5, 0.5 inverted, taken to the square stick): the game's 0.552 / -0.552 |
| `items` | 0x27, 0x2f, 0x77 given, 0x27 in hand (the debug menu's actions); X, wheel up, wheel up | 0x27 -> 0x2f -> 0x27 -> 0x77 (its model loaded first): `0x1a71d8` the item asked, the hand 0 then the item 3 to 5 frames later, as the ring's own switch; a press while `0x2d1630` is set (the level's start) does nothing |
| | Triangle held (the ring open, game mode 4), two wheel notches | the selection -1 -> 0 -> 1; let go, 0x2f in hand (the game's own release) |
| `vibe` | the tour, `vibration_strength 0.5`, `RAC3_DUALSENSE_OUT` | the game's motors from frame 4242 (the Shock Blaster's shots): low 0.411 (the big motor's 210 / 255, halved), high 0.5; 336 DualSense reports (USB, flags 0x02 / 0x04, right 128, left 105); RAM and pictures the same as main's |

**Not verified here** (every run is headless): the cursor's capture and raw motion in a window, a real gamepad's rumble
(kernel force feedback, XInput, a DualSense's hidraw node), the Controls page's new rows on screen.
