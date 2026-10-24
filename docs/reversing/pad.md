# The pad

How the game reads its controllers, and where the port stands in (`src/game/lib/libpad.h`).

## The libraries

The core links Sony's libpad (the string `PsIIlibpad 3010`, 0x12ec90..0x12fd50) and libmtap (0x12ea38..0x12ec28). On
the PS2 libpad talks to the IOP's padman (SIF servers 0x80000100 and 0x80000101): `scePadPortOpen` gives padman a
64-byte aligned buffer in EE memory, padman writes the pad's state there by DMA every frame, and the library's calls read
it (0x12f2a0: the newer of the buffer's two frames). libmtap talks to mtapman (0x80000900), the multitap.

| Address | Function | Found from |
|---|---|---|
| 0x12ea38 | sceMtapInit | binds 0x80000900, the string "libmtap: bind failed" |
| 0x12eb40 | sceMtapPortOpen(port) | RPC function 1, "sceMtapPortOpen: rpc error" |
| 0x12ebb8 | sceMtapGetConnection(port) | RPC function 3, "sceMtapGetConnection: rpc error" |
| 0x12ec90 | scePadInit(mode) | binds 0x80000100 / 0x80000101, the version check ("libpad: Module version mismatch") |
| 0x12f0b8 | scePadPortOpen(port, slot, buffer) | "libpad: buffer addr is not 64 byte align", "pad port is already open" |
| 0x12f3f8 | scePadRead(port, slot, data) | copies the frame's data (its length the result) |
| 0x12f470 | scePadGetState(port, slot) | the frame's state byte (6 stable; 6 with 2 read as 5) |
| 0x12f5a8 | scePadGetReqState(port, slot) | the state machine below |
| 0x12f608 | scePadInfoAct(port, slot, actno, term) | the state machine below |
| 0x12f728 | scePadInfoMode(port, slot, term, offs) | the state machine below |
| 0x12f860 | scePadSetMainMode(port, slot, offs, lock) | the state machine below |
| 0x12f918 | scePadSetActDirect(port, slot, data) | the state machine below |
| 0x12f9e0 | scePadSetActAlign(port, slot, data) | the state machine below |
| 0x12fc18 | scePadInfoPressMode(port, slot) | the state machine below |
| 0x12fc78 | scePadEnterPressMode(port, slot) | the state machine below |

## The game's side

- **0x3a2e80** opens the pads: libmtap and libpad started, the multitap's two ports opened and asked whether a multitap
  is there, then 8 pad records of 0x5c0 bytes from 0x1cd0c0 (port 0 slots 0..3, then port 1's), each opened with
  `scePadPortOpen` on its own buffer (the record's start). +0x54c the port, +0x557 the slot, +0x550 the multitap's answer.
  The first port's record is at *(0x1d52fc); 0x1d5300 / 0x1d5304 point at the second port's.
- **0x3a3e30** reads them all, once a frame (0x3a3a00 on each record). The movie player's loop calls it too (0x3afce0).
- **0x3a3a00** is libpad's sample state machine on +0x198: state 0 waits for a stable pad (6, or 2) and asks its mode
  (`InfoMode` current ID: 4 digital → 0x28, 7 analog → 0x46, else 99); 0x28..0x2a set the analog mode and lock it,
  then back to 0; 0x46..0x4e align the actuators (`InfoAct`, `SetActAlign`), enter the pressure mode when the pad has
  one (`InfoPressMode`, `EnterPressMode`), each request waited on with `GetReqState`; 99 reads the pad (`scePadRead`):
  data +0 0 (success), +1 the mode (high nibble 7) and the data's half-words less 1 (low nibble), the length
  (low nibble * 2 + 2, up to 0x14) given to 0x3a3088 (and to a hook at +0x56c), then the motors (`SetActDirect`, +0x188).
  A pad not stable: 0x3a3088 gets an idle frame (gp - 0x5ac0, 0x20 bytes).
- **0x3a3088** builds the record's state from the frame: +0x1a0 the buttons held, +0x1a4 pressed this frame, the
  sticks, the pressures (as R&C1's 0x2671b0, `pad_build` in rac1-native-game).

## The movies

The movie player's loop (0x3afc70) reads the pads each picture (0x3a3e30) and skips the movie on START (0x800 of
+0x1a4) once 10 pictures were shown with nothing held, unless the front end's mode word (gp - 0x7b70 = 0x1d4d40) has
0x80 set or is 2 (bits 6 and 7 aside); in mode 0 a button held with nothing newly pressed skips too.

## The host

libpad's and libmtap's calls are host code (`src/game/lib/libpad.h`, as libmc's): port 0 slot 0 holds a DualShock 2 in
analog and pressure mode, every other port and slot is empty, there is no multitap. Its state comes from the host's
keyboard and gamepad (`src/host/host_pad.h`, the bindings of rac1-native-game's `host_input.h`), or from
`RAC3_PAD_SCRIPT` in a test.
