# Input

How the PC's keyboard, mouse and gamepads reach RAC3's pad, and the PC's own controls (M21). The model is
rac1-native-game's ([its input.md](https://github.com/RAC-Native/rac1-native-game/blob/main/docs/input.md)); this page
says what RAC3 has of it and how it differs. How the game reads its pad: [reversing/pad.md](reversing/pad.md).

```
GLFW: keys, mouse buttons, the captured cursor's movement, the wheel, the first gamepad
  -> rac/input/host_input.h (the engine): controls.txt's bindings -> the DualShock 2's buttons and sticks (compute, to_packet)
  -> libpad's stand-in (src/game/lib/libpad.h): port 0's pad, read by the game's own 0x3a3a00 / 0x3a3088
  -> the pad record *(0x1d52fc): +0x1a0 buttons held, +0x100..+0x10c the sticks (right x, y, left x, y)
the PC's actions (next / previous weapon) -> src/enhance/controls.h, between game frames
(M22) Direct: the right stick's mouse movement as angles -> src/enhance/controls.h, the hook at cam0_turn 0x3e7668
the game's motors (scePadSetActDirect) -> host_pad.cpp vibration_frame -> rumble.h (engine: rac::rumble) -> the gamepad
```

Host code only: the engine's module `input` (`rac/input/host_input.h`: the bindings; RAC3's defaults in `src/host/game_input.h`), `src/host/host_pad.{h,cpp}` (the devices, the
Controls page), the rumble and the DualSense's report (rac1's, as they are), `src/enhance/controls.{h,cpp}` (the weapon
actions). Since stage A0 of the shared engine (2026-12-05) the rumble and the DualSense's report are the engine's:
`engine/src/rac/pad/{rumble,dualsense}.{h,cpp}` (target `rac::pad`, namespace `rac::rumble` / `rac::dualsense`; the same
code as M21's `src/host/rumble.*` / `dualsense.*`, which are gone). `host_pad.cpp` includes `<rac/pad/rumble.h>` and calls
`rac::rumble::` (since A1; A0's forwarding `src/host/rumble.h` is gone), and `RAC3_DUALSENSE_OUT` keeps its name (the engine's `RAC_ENV("DUALSENSE_OUT")`). Nothing under `src/game/` changes but libpad's stand-in (a host file: the motors' counter for the
host; since 2026-12-16 the stand-in itself is the engine's, `rac/ps2/padlib.h`); M21 needed no regeneration, M22's Direct mouse one hook point (below).

## The bindings, `controls.txt`

`~/.config/rac3-native/controls.txt` (`$XDG_CONFIG_HOME/rac3-native/`, or `RAC3_CONTROLS_FILE`), rac1's format and
keys: one `control = input, input, ...` line per PS2 control, then the PC's two actions `next_item` and `prev_item`.
Inputs: `key:<name>`, `mouse:left` / `right` / `middle` / `button4..8`, `mouse:+x` / `-x` / `+y` / `-y` (the captured
cursor's movement), `mouse:wheelup` / `wheeldown` (a notch is a press), `pad:<SDL name>`, `pad:+<axis>` / `-<axis>`.
A file written before M21 keeps its bindings; the new actions get their defaults.

| Setting | Values | Default | rac1 |
|---|---|---|---|
| `mouse_look` | 0, 1: a click in the window captures the cursor for the mouse's stick bindings | **0** (rac1: 1) | same key |
| `menu_mouse` | 0, 1: the mouse's pointer in the HD menus ([menu-mouse.md](menu-mouse.md)) | 1 | same key |
| `mouse_sensitivity` | 0.25 .. 4 on the page (the file: up to 100): 1.0 is 20 pixels in a game frame for a full tilt | 1 | same |
| `invert_look_y` | 0, 1 | 0 | same |
| `mouse_mode` | `stick`, `direct` (M22: the follow camera turned by the movement, below) | stick (rac1: direct) | same key |
| `aim_sensitivity` | 0.25 .. 4 on the page: a factor of `mouse_sensitivity` while the Modern style aims | 1 | same (rac1: Direct only) |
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

### Mouse: Direct (M22)

rac1's Direct mode: with **Mouse Mode** Direct (`mouse_mode direct`; the default stays Stick, as Mouse Look stays off) the mouse's
movement bound to the right stick turns the follow camera by an angle proportional to it (no stick, no speed cap): rac1's
`kDirectRadPerPixel` 0.0025 rad a pixel times Mouse Sensitivity, Invert Look applied (`host_input.h` `direct_look`). Everywhere
else (menus, the quick select, scenes, Clank, the ship, any other camera) the mouse stays a stick. The camera code is generated,
so the angles go in at a hook point (one regeneration, every level unit rebuilt once).

### Direct: how it is done

rac1 (`camera_follow.cpp` `cam0_place_frame` 0x2e9bb0): `cam0_stick(cam, a, b)` reads the right stick, then
`advanced_mouse_camera(cam, b)` turns the follow camera's offset by the mouse's yaw and holds the stick's pitch spring where the
mouse put it, then `cam0_turn(cam, a, b)`, the collision and the aim run as they are. RAC3's `cam0_place_frame` 0x3e87b0 is the same
sequence (the cross-game map, `assets/generated/xmatch/functions.txt`: `cam0_stick` 0x3e7478, `cam0_turn` 0x3e7668), so the hook
point is **`cam0_turn` 0x3e7668** (`tools/codegen/gen/hooks.txt`; every level's copy, keyed by level 1's address; the boot module
has none). RAC3's offsets against rac1's, read from the two listings:

| | rac1 | RAC3 (level 1) |
|---|---|---|
| the camera's work block | `*(cam + 0x70)` | the same |
| the stick's springs (yaw +0 / +4, pitch +8 value / +0xc speed, +0x10 flags: 2 a scripted pitch, +0x24 its value) | work + 0x1a8 | work + **0x1e0** |
| the offset turned by the yaw | work + 0x130 | work + **0x180** |
| the up axis | `0x166e30` | the player's block `0x1e2b20 + 0x460 * *(cam + 0x94)` + 0x20 |
| the pitch: dead zone, range | 0.3, 0.6982 (0x3f32b8c2) | the same |
| the stick's input | 0x13ca40 / 0x13ca44, options 0x15ede0 / 0x15eddc | the pad record `*(0x1e2c10 + 0x460 p + 0x134)` +0x100 / +0x104, options 0x143a70 / 0x143a10 (+0x20 a player) |
| the arguments | `a`, `b` | a0 the camera, f12 the yaw input, f13 the pitch input |

The hook (`src/enhance/controls.cpp` `cam_turn_hook`; player 0's camera only, `*(cam + 0x94)` 0): the offset turned about the up
axis by -yaw (the game's own rotation 0x40cca0, called with the register exchange and VU0 put back, as cam0_turn turns it by its
yaw input, which is minus the stick's x with the default option), the pitch rac1's way (a mouse movement moves the spring's target
by `dy / 0.6982`, clamped to -1..1, the spring at rest there, and f13 the input that asks for that target: `p * 0.7 +- 0.3`; a
scripted pitch or the stick past its dead zone take it back), then the game's cam0_turn with that f13. In gameplay (the mode
0x1d6694 0) it notes that the follow camera ran; the host (`host_pad_frame`, once a host frame) asks
(`enhance::controls_mouse_direct`) and gives the angles of that frame only then (`controls_host_look`), else the mouse's
movement goes into the stick as in Stick mode; a frame without the follow camera lets the mouse's pitch go. Nothing runs without
mouse movement: Stick, or Direct with the mouse still, call cam0_turn as it is. `RAC3_ADVANCED_HOOKS=0` leaves the hook out;
`RAC3_HOST_INPUT_LOG=1` prints a `[direct]` line for each turn (the mouse's or the stick's): the offset's heading before, after
the mouse's turn and after cam0_turn, the inputs, the pitch spring.

Aim Sensitivity (`aim_sensitivity`) is the mouse's while the Modern style (below) aims. That aim is the game's own lock-strafe,
turned by the right stick at its Rotation Speed, so the mouse moves the stick there in both modes, by Mouse Sensitivity times Aim
Sensitivity; past the stick's full tilt a faster movement turns no faster. The gamepad's stick and the keys are not changed.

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

**Tap Triangle** (Options > Gameplay: Off, 2, 3; `quick_tap` 0, 1, 2 in `advanced_options.txt`, rac1's option and key; Off by
default): a press of Triangle let go within 9 frames takes the item used before, the same way as the actions above, going round the
last two or three in hand (not the wrench, a swing puts it there; owned ones only, 0x142ca0). The rule is rac-engine's
`rac/control/quick_tap.h` (`RingTap`): Triangle and the ring stay the game's, and it is a tap only when the press opened the quick
select and it closed with no slot chosen. So the ring shows for those few frames, and a press that opens none (a vendor's) takes
nothing. Not in an online game. `RAC3_HOST_INPUT_LOG=1` prints each tap.

The addresses are level 1's, other levels' through their maps (`LV`); on a level without a map nothing is done.

## The Modern control style (off by default)

rac-engine's `docs/control-styles.md`, step R2 (`src/enhance/control_style.{h,cpp}`, the engine's `rac::control`). With Modern and a
weapon in hand (not the wrench), **L2 held aims, R2 fires**. It is picked in two places, the same setting:

- the game's own **Controls / Camera** page: Camera Mode has MODERN MODE after THIRD-PERSON MODE, and the pad's picture shows its
  buttons. (As Clank the game locks the row.)
- our **Controls > Style** page (Pause, or the main menu, > Options; settings.md "Pause Options, grouped pages"), with the rest of its
  settings (Adaptive Triggers on Controls > Feedback):

| Row | Values | Default | What it does |
|---|---|---|---|
| Control Style | Third Person, Modern | Third Person | Third Person: the hooks pass through, the game's memory is the original's |
| Aim View | Shoulder, Centred | Shoulder | Centred takes the side offset away |
| Aim Distance | 2.5 to 6.0 by 0.5 | 3.5 | the camera behind the aim's pivot; 6 is the game's lock-strafe |
| Aim Side Offset | 0.00 to 1.20 by 0.15 | 0.90 | the camera to the right; 0 with Centred |
| Aim Height | -0.5 to +1.5 by 0.1 | 0.0 | the pivot higher or lower than the style's own height, in both views |
| Trigger Fire | Off, On | On | Off: only Circle fires |
| Aim in Fixed Cameras | Off, On | Off | On: L2 aims in the level's camera zones too (below) |
| Adaptive Triggers | Off, On | On | a DualSense's trigger effects (below); "DualSense only" with another pad |

They are kept in `control_styles.txt`, beside `advanced_options.txt`, a line per player (`rac::control::Profiles`; RAC3 plays the first
one's). Without that file the keys the first builds wrote in `advanced_options.txt` are read (`control_style`, `aim_view`,
`aim_distance`, `aim_side`, `trigger_fire`, `aim_fixed_cameras`, `adaptive_triggers`). How fast the aim turns, and its inversions, are
the game's own on the Controls / Camera page, third person's.

- **The aim is the game's own lock-strafe**, on while L2 is held: 0x510530(1) is called between game frames, as the game's page does
  when it is left, and 0x510530(0) when L2 is let go; the camera the hero asks for (`0x1a73ec`) goes back from type 0x20. The strafe's
  animations, the camera's wall test and the pitch limits are the game's.
- **The mode's byte** `0x1439f4` stays 0, the player's Third-Person: it is 1 only inside the two functions that keep the aim, by
  hooks at 0x50ee90 (the aim object's frame) and 0x50ff18 (the mode in force, 26 callers). The byte is in the saves (block 0x26), so
  none ever holds it. And since 0x45e3b8 (96 callers) and 0x4faa68 read 0, the buttons stay third person's while aiming: Circle
  fires, Cross jumps, R1 crouches. The other readers of the byte are texts, hints and the follow camera's own settings.
- **The view**: the aim's offset `0x1a61e0` (x ahead, y to the left) is (-distance, -side), written before each frame of the aim:
  0x510000 puts x back to -6 at its end, after it was used.
- **The pivot** the view turns about (`0x1a6100`, made by 0x510000 for the next frame) is 1.3 over the hero's feet, rac1's (1.2, its
  view 0.1 over it), or 1.6 with Centred (his ears below the reticle), not the lock-strafe's 2.0, which is made for a view 6 behind:
  from 3.5 behind it left Ratchet at the picture's bottom edge, at every aspect ratio. The hook on 0x510000 lowers the game's own
  point by the difference, so its spring, its stillness in a jump and its wall test are kept; in the water it stays 0.75 over the
  surface. The game's Lock-Strafe Mode is as it was.
  Aim Height is added to ours; where that goes over 2 a ray from our height up looks for a ceiling, and the pivot stays 0.3 under it.
- **The shots**: a weapon fires from its place along the camera's forward row (`0x1e2a60`) or the aim's (`0x1e2e40`), which with the
  view beside the hand misses the reticle up close. For the weapon's own update only (its moby's, seen by `dispatch_observe.h`),
  both frames are turned from the weapon toward the point the ray through the screen's centre meets (0x3f8448, 120 units). The RY3NO
  casts the camera's ray itself and is left alone. `RAC3_CONTROL_LOG=1` says the angle.
- **The triggers** (`control_style_pad`, in `host_pad_frame`): where the aim can start R2 is given as Circle, aiming or not, and L2
  is not given (third person's strafe); while aiming nor is L1 (the look).
- **When**: the conditions of 0x50ff18 (where the game lets a mode other than 0 act), gameplay, Ratchet himself, the quick select
  closed, one player. Any of them gone ends the aim after that frame.
- **Where the game itself refuses it**: 0x50ff18 turns every mode off while `0x1a4e18` is set. The level's camera zones (0x3ec0b0) set it
  to 10 each frame: at Florana's arrival point L2 does nothing until the player has turned the view with the right stick (the zone
  lets go, and 10 frames later the aim starts by itself if L2 is still held) or walked out, as with the game's own lock-strafe. Aim in
  Fixed Cameras clears a zone's hold (not the others', 2 and 4 frames) after each frame while the aim is on.
- **A DualSense's triggers** (`control_style_triggers`, `vibration_frame`): L2 resists softly wherever it can aim; while aiming R2 is
  stiff, then gives way, kicks at a shot and rattles with a weapon that fires fast (rac1's effects). Nothing in menus, scenes and loads;
  the light bar is left alone.
- **Online** the style is off: it writes the game's memory, which every machine must keep the same.

Not done: the settings written in a save too, for each profile that played it (`rac::control::Profiles::save_block`).

The log always has a `[modern]` line with the settings at the start, one each time the aim goes on or off, and one with the reason
when L2 does not aim.

## Vibration

RAC3 vibrates its DualShock 2 itself: each frame 0x3a3a00 sends the record's motors (+0x188) with `scePadSetActDirect`
(the small motor on / off, the big one's level). The game's own Vibration switch (Controls / Camera) stays the game's: when
it is off the game sends zeros. libpad's stand-in keeps what the game sent (`pad_host_motors`, and how many times,
`pad_host_motor_sets`); once a host frame `host_pad.cpp` gives them to the gamepad last read through rac1's `rumble.h` (the engine's `rac::pad` since A0): the
big motor to the low-frequency (strong) motor, the small one to the high-frequency motor, each times **Vibration Strength**
(`vibration_strength`); a DualSense's left and right actuators take the same two. The pad is stilled when the game has not
set the motors for 150 ms (a load, the debug menu's pause, Pause on Focus Loss) and at the game's end. How the pad is
reached is rac1's: a DualSense's own output report (Linux hidraw, Windows HID), else the kernel's force feedback (Linux) or
XInput (Windows); macOS none. The trigger effects are the Modern control style's (above); RAC3 sets no light bar.

Testing: `RAC3_VIBRATION_LOG=1` prints the strengths when they change; `RAC3_DUALSENSE_OUT=<file>` (headless too) takes a
DualSense as connected and appends its output reports to the file.

## The Controls page

Pause > Options > Controls (and the main menu's): Device, the 7 rows of the Modern control style (above), the 17 remapping rows (rac1's: Cross .. Right Stick, **Next
Weapon**, **Previous Weapon**), Invert Look (Y), **Mouse Look** (Off, On), **Mouse Mode** (Stick, Direct: M22), **Mouse Sensitivity** (0.25 to 4 by 0.25), **Aim Sensitivity** (the same steps),
**Vibration Strength** (Off, 25 %, 50 %, 75 %, 100 %), the device's Defaults (the gamepad's put back the vibration's
strength, the keyboard and mouse's the sensitivity). Every row in the five languages (`src/enhance/page_text.cpp`).

**Controller** (2026-12-15; Controls > Controller): which gamepad plays. Until then the game read the first gamepad GLFW listed and
ignored the others: with an Xbox pad left on beside a DualSense only the Xbox one played (Daino). Now the engine's chooser
(rac-engine `rac/pad/choose.h`, docs/pad-choose.md) decides: **Auto** (the default: every pad that has been used, merged,
the last pressed leading its rumble and button labels; the value shows it, "Auto (DualSense)"), or one pad, by its GUID
and its place among pads of that model (left / right go through Auto and each pad connected). **Cross** on the row: "Press
a button", and the next pad pressed is chosen (that press is not the game's). A chosen pad that is not connected shows
"(not connected)" and the game reads the other pads until it comes back. The choice is kept in `pads.txt` beside
controls.txt. Needs an engine with the chooser (`__has_include`): with an older one the row shows Auto and the first pad
plays, as before.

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

## Proofs (M22, `scratch/m22/tests.sh`, headless)

The binary of the regeneration (the hook point at cam0_turn in every level unit) against main 73361d3's, fresh baselines.

| Run | What | Result |
|---|---|---|
| Defaults: reference run (4000 frames), tour (20000), levels 2, 3, 8, 20, 31 (the warp, 4500) | Stick, Mouse Look off | RAM hashes every frame and the screenshots the same as main's |
| `hookoff` | `RAC3_ADVANCED_HOOKS=0` (reference run, tour) | the same as main's |
| `still` | Mouse Look on, Mouse Mode Direct, the mouse still (reference run, tour) | the same as main's: the hook passes cam0_turn its own inputs |
| `direct` | Direct, sensitivity 1: `move:20/0` 10 frames, `-40/0` 10, `0/20` 5, `0/-40` 5, `20/10` + `key:w` 10, `400/0` once | the offset's heading turned -0.0500 rad a frame (20 px x 0.0025), +0.1000, the 400 px -1.0000 rad at once; the view's heading (`*(cam)`) follows the offset at the game's own camera springs: -0.08 rad after the 10 frames, the rest within about 20 frames (1.5708 -> 1.117, the offset at -2.071 + pi = 1.071); the heading decreasing is the view turned to the right (the far scenery moves left on the screen). The pitch: the spring's target moved by dy / 0.6982 a frame (0.0716 for 20 px; cam0_turn's input 0.350, 0.400 ..), the elevation following at cam0_turn's own rate (its cap: the spring held at the elevation reached) |
| | the same script with Stick (`stick`) | RAM the same as `direct` every frame up to 3100, different from 3101 (the first movement's next frame): only the camera and what follows from it |
| | Stick's turn, for the direction | the mouse's right is the stick's right, cam0_turn's yaw input +1 (RAC3's default camera option orbits: the offset's heading +0.050 a frame, the view against the stick); Direct turns the view with the mouse, rac1's choice (`mouse_yaw`: the game's Camera options are the stick's) |
| `direct2` | sensitivity 2, Invert Look | -0.1000 rad a frame for 20 px; `move:0/20` lowers the pitch target (inverted) |

Any scripted host input (`RAC3_HOST_INPUT`, M21's runs too) changes the core's megabyte 1 from frame 10 against a run without it
(the host pad present), so a scripted run is compared with another scripted run.

**Not verified here** (headless): Direct's feel in a window (the view follows the offset through the game's own springs, as the
stick's turn does: a lag of some frames), the lock-strafe with Direct (whether Ratchet's heading follows the turned camera), the
Mouse Mode row on screen.

