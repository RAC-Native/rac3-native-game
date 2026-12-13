# Online multiplayer: RAC3's split screen played over the network (design, 2026-12-10)

Status: **a design, no code.** It is about how RAC3's local multiplayer (2 to 4 players, split screen, levels 39..55) is played
over the network with rac-engine's `rac::net` (rac-engine `docs/online.md` section 9, `docs/online-n0.md`, `docs/online-ui.md`).
The input path it describes is already built and tested on rac1: rac1's branch `claude/project-thread-hm1caj`,
`src/_devtools/dev_net_play.h`, plays rac1 in lockstep from a lobby.

The user's decisions (2026-12-10) it follows:
- online and LAN, for every game;
- each online player sees their own full screen, so there is no split screen across the network;
- local split screen stays;
- anyone can host;
- no compatibility with the original's online service (Medius, DNAS).

## 1. Where RAC3's multiplayer stands

The multiplayer is a second program, `I5BOOTN.ELF`, with its own core and front end. It is not ported yet:
[reversing/multiplayer.md](reversing/multiplayer.md) §0 lists what must come first:
- LoadExecPS2 in the host;
- the multiplayer core and front end as generated units;
- the IOP answering as a PS2 with no network adapter;
- the levels' images.

The adapter below needs none of that to start. Its input part is the host's pad layer, which both programs share (libpad's
stand-in, `src/game/lib/libpad.h`). It can therefore be built and tested on the story program first, with one player, as
rac1's was (step A, section 7).

## 2. The model: lockstep, every machine runs the whole game

As rac1's, and online.md 9.11:
- every machine runs the whole simulation;
- only the players' input records travel;
- the host completes each frame's records (every player's) and every machine plays that frame with them;
- a deterministic game then stays the same everywhere;
- every 60 frames each machine hashes its state, and the host reports a mismatch (the frame and the machine).

Rollback (online.md 9.16) comes after lockstep works. It needs RAC3's incremental save, as rac1's `docs/rollback-state.md`
designs for rac1, with the same journal approach.

A local split-screen game is the same game with every record coming from this machine. An online game mixes the two:
- each machine contributes its local players' records (one or more pads);
- the others' records arrive from the network.

## 3. Players, pads and the record

**Slots.** The lobby's table gives each player a slot, 0..3 (rac::net `SessionPlayer::slot`, N0's `PlayerId`). Slot *s* is the
game's player *s*: the pad the game reads for that player, the hero, and the view (N0: "view v is player v's").
- Locally, a machine's players are its pads in order (local index 0, 1...).
- The multitap's mapping of the original game is kept for the game's side: libpad port 0, then libmtap's slots. The
  game reads every player through it.

**The record** (online-n0.md's shared layout, 15 bytes, the same as rac1's):

| bytes | what | RAC3 source |
|---|---|---|
| 0..1 | the buttons, `PadButton` bits, 1 = pressed (an idle pad is 0) | `PadState::buttons` |
| 2..5 | the sticks, each as its signed distance from 0x80 (lx, ly, rx, ry; centred is 0) | `PadState::lx..ry` |
| 6 | flags: bit 0 next item, bit 1 previous item (M7 / M21) | `host_pad_frame`'s `next`, `prev` |
| 7..10 | look x, look y as `int16` in 1/4096 rad (M22's Direct mouse look; 0 when off) | `controls_host_look` |
| 11..14 | aim x, aim y (rac1's modern aim; RAC3: 0) | none |

Every field reads 0 when idle. Lockstep's zero records (the frames before the first input, and a player who left) are
therefore an idle pad. While online, every machine plays the quantised look values, its own included, so all machines read
the same.

**The host side of the pad.** Today the host sets port 0's pad once a frame (`pad_host_set`) and the look once
(`controls_host_look`). The adapter needs each of these per player:
- `pad_host_set_slot(player, PadState)` and the multitap's ports answering `scePadRead` for players 1..3 (local
  multiplayer needs this anyway: multiplayer.md §2.7);
- `controls_host_look(player, x, y)`, with the look state of `src/enhance/controls.h` kept per player.

`host_pad_frame` becomes three steps:
1. read the local devices into one record per local player;
2. hand them to the adapter;
3. set every player's pad and look from the frame's complete records (all local, or from Lockstep).

## 4. Views: each online player gets a full screen

The split screen's draw frame (0x454b88, edited for these levels: multiplayer.md §2.4) draws the world once per view.
Online, a machine draws only its local players' views:
- **one local player**: that player's view drawn full screen, the viewport the whole window, widened as the story's
  widescreen is;
- **two or more local players on one machine**: the local split screen of those players only (2: halves; 3 or 4: quarters);
- **the other players' views are not drawn**. Their cameras still update, because the simulation computes them (they are
  state; the hash covers them). Only the drawing is skipped.

This needs a **view mask** in the hand port of the draw frame: the set of views this machine draws, and the layout. It
also needs the HUD per view (multiplayer.md §2.6). The mask is presentation only. It changes no game memory, so
machines drawing different views stay in sync. That must be checked: the same RAM hashes with any mask, as rac1 checks its
renderer switches.

## 5. The start: the same game on every machine

The multiplayer's own menus choose the setup:
- the level (39..55);
- the mode and rules;
- the players' characters and teams.

The adapter's lobby carries these choices. The lobby's settings envelope (online-ui.md section 5) holds a RAC3 multiplayer
block: level, mode, rule values, and per slot the character and the team.

At the start, every machine goes from its multiplayer front end to the level with those settings, at the same frame. Two
ways:
1. **Deterministic entry** (preferred, cheap): every machine applies the same settings to the front end's tables and
   starts the level load. The level load is the barrier (rac1's `sim_state` epoch). Lockstep starts at the level's first
   frame. A desync at the first checksum means the entry is not deterministic. The fix is then option 2.
2. **State transfer** (rac1's, built): the host sends the pages that differ from the guest's, after both have loaded the
   level. It is game-agnostic: section 7 proposes moving it into the engine.

A player joining a running game (drop-in) is a later step. It needs option 2 in the middle of a game.

## 6. Pause, leaving, desync

- **Pause**: the lobby's "Host can pause" option, on by default. The host's pause menu pauses every machine, and the others
  see "Paused by the host". The pause is a record bit: the host's Start opening the pause menu is in its record, so every
  machine opens the same menu on the same frame. Only the menu's drawing differs (the host's screen shows it; the others
  show the notice). Another player's Start is masked out of their record while the option is on, and the original's
  "any player pauses" is restored when it is off.
- **A player leaving**: Lockstep gives their slot zero records from the frame the host chose. Their character stands idle.
  Whether it then leaves the game is the mode's rule, applied by the game, not the network.
- **Desync**: shown, logged with the frame and the machine, and the game goes back to the lobby. A resync by state transfer
  can come later.

## 7. Steps, in order

A. **The adapter on the story program, one player per machine** (now possible). This is rac1's `dev_net_play` ported to
   RAC3's debug tools: the lobby page (rac-engine `LobbyModel`), Lockstep with the record above, the state transfer, and
   the scripted headless test (rac1's `RAC1_NET_AUTO`, `tools/net/ramhash_diff.py`). It proves RAC3's story determinism
   across machines: two copies on one PC, the same RAM hashes frame by frame. rac1's is the template.
B. **Moving the game-agnostic parts into the engine** (rac-engine `net`):
   - the N0 record's encode and decode (`rac::net::PadRecord`);
   - the state transfer by page hashes (`rac::net::StateSync`: a game gives its pages and its flush / import);
   - the scripted lobby.
   rac1 and RAC3 then share them, and so later do rac2 and Deadlocked.
C. **Per-player pads in the host** (section 3): `pad_host_set_slot`, the multitap's ports answering, and the look per
   player. Local multiplayer needs this too.
D. **After the multiplayer program is ported** (multiplayer.md §0 steps 1..4):
   - the lobby's multiplayer settings block;
   - the deterministic entry (section 5);
   - the view mask (section 4);
   - the pause rule (section 6);
   - tests: two and four headless processes on one machine, each with its scripted pads, RAM hashes compared.
E. **Rollback**: RAC3's incremental save (its EE memory journal, if it has rac1's), then rac-engine's `Rollback` in place of
   Lockstep.

## 8. What to check, and where

| Check | How |
|---|---|
| The record round-trips (idle is zero, the quantised look) | a unit test of the encode / decode (step B) |
| Two machines stay the same | the scripted two-process run, RAM hashes compared frame by frame |
| The view mask is presentation only | RAM hashes with the mask on and off, the same |
| The settings entry is deterministic | the first checksum after the level load, across machines |
| A player leaving | a scripted run where one process quits mid-game: the others go on, still in sync |

## 9. Built: step A, the story program in lockstep (2026-12-12)

`src/net/online.{h,cpp}`, compiled only with `-DRAC3_NET=ON` (a testing build). The option names the engine's modules RAC3
already had plus the opt-in `net`, so it needs an engine with `rac::net` (rac-engine's `net`, docs/online.md 9.23, merged
with the A5 groups RAC3 takes: until the chain's engine has `net`, `-DRAC_ENGINE_DIR=<such a checkout>`). Off, no module
list is named and nothing below is compiled: the program is as before.

It is rac1's first adapter (rac1 `src/_devtools/dev_net_play.cpp` and `dev_net_lobby.cpp` at a83d467) on the engine's
shared pieces, step B's, which landed first in the engine (`PadRecord`, `StateSync`, `CoopSlots`):
- **Scripted lobby** (`RAC3_NET_AUTO=host[:port] | join:<address>[:port]`, `RAC3_NET_AUTO_AT=<host frame>` default 300,
  `RAC3_NET_AUTO_PLAYERS` default 2, `RAC3_NET_AUTO_DRIVER=host|copilot`): from that host frame the game holds, hosts on the
  LAN or joins, marks itself ready; the host starts once everyone is in and ready. No menu page yet.
- **State transfer**: the guest sends its pages' hashes (the EE's 32 MB, then the scratchpad's 16 KB: `StateSource` without
  flush or import, as nothing outside the EE's memory is carried yet), the host the pages that differ, the guest checks the
  state's hash.
- **Records** (section 3): the pad as the game reads it (`pad_host_seen`: the host's devices, or RAC3_PAD_SCRIPT and
  RAC3_AUTOPILOT's), buttons as the packet's bytes, sticks in the packet's order (rx, ry, lx, ly) XOR 0x80 (RAC3's centre;
  rac1's is 0x7f, so its records XOR 0x7f: each game fills the record's stick bytes as its distance from its own centre),
  the PC's item keys and look (`host_pad_local`), the presence bit. Player 0 plays slot 0's (`CoopSlots`, lead 0), or every
  slot's merged (co-pilot).
- **The frame**: after `host_pad_frame`, `online_frame` gives the tick's pad to libpad (`pad_host_online`: what `seen()`
  returns while online) and the tick's look and item keys to `enhance::controls`; a host frame runs one game frame, none
  while held (the lobby, the transfer, the others' records not here). The pipelined frame is off while online (the state
  changes between the game's frames on the main thread). A held frame is still drawn and still counts as a host frame, so
  RAC3_RAMHASH's per-frame files of two machines are not aligned: the `[net]` lines and the desync check (every 60 ticks,
  the whole state's hash) are the comparison.
- `host_pad_frame` keeps its one call: it records its last item keys and look for the record (`host_pad_local`) instead of
  being split in three; the split comes with step C's per-player pads.

The run (two headless processes on one PC, the host's pad scripted):

    RAC3_NET_AUTO=host RAC3_PAD_SCRIPT=... rac3-native --headless ... > host.log
    RAC3_NET_AUTO=join:127.0.0.1 rac3-native --headless ... > guest.log

A guest that finds no host (started first, or the host still loading) joins again every second, up to 120 times
(`[net] ... no host yet ... joining again`). A held frame counts toward RAC3_FRAMES: the host waits in the lobby from
RAC3_NET_AUTO_AT, so give both runs enough frames past it (the chain's recipe: RAC3_NET_AUTO_AT=3100, RAC3_FRAMES=9000)
and start the guest once the host prints "hosting".

Pass: both reach "playing", the guest's transfer checks, `[net]` tick lines on both with `desyncs 0`. A desync names the
tick: then the state outside the EE's memory the transfer or the frame misses (VU memory, the GS replica, the IOP, host-side
statics of the native ports) is next, as rac1's `sim_state` did for rac1.

**First runs (b1-b3 on 1549e90, 2026-12-12).** The transfer works (b1: 7370 pages from the intro movie; b2: 446 pages in
level 1; both "playing"). Two findings:
- b1, joined in the intro movie: the guest aborted soon after ("Pointer resolution out of bounds: 0x10010000"): state outside
  the EE's memory the transfer does not carry (the movie's decoder, hardware registers). For now a join is supported in a
  level only (RAC3_NET_AUTO_AT past the level's load); a quiet-frame rule as rac1's (the host serves at a frame with no
  movie, no stream) comes next. Built (2026-12-13): while a movie is open (`movie_hw_is_open`) the guest does not send
  its hashes and the host does not serve; that machine plays on alone until the movie ends ("[net] ... a movie plays:
  the transfer waits for its end"). Other host-side state (the IOP's streams, the VU memories) is not checked yet.
- b2, b3: the guest timed out after the host had gone silent. A held frame counts toward RAC3_FRAMES, so the host (held
  while the guest is slower) reached its RAC3_FRAMES and ended, silently, at tick 599. Now the process leaves the session
  on its way out (`online_exit`: "[net] ... the process ends in phase ... at tick N", the guest sees the member leave), and
  a status line every 600 host frames ("[net] host frame F: playing, tick T, frames, held, desyncs") shows how far the play
  got. Give the host more frames than the guest.
  Correction (the chain's logs): b2/b3 had RAC3_FRAMES=400000 and both processes lived on; the guest played 509 / 582
  ticks in sync, then neither heard the other for 5 s. A game frame that runs for seconds (a load, a movie's start) keeps
  the main loop from calling online_frame, so that machine's session goes silent. Now a keepalive thread pumps the
  Lockstep (and the session) whenever no frame did for 100 ms, as rac1's does, and says once per stall "[net] keepalive: no
  game frame for 1 s (tick T ...)".


**Runs b4-b7 (4d74665, engine 4ae6150 = c1994bb + net 960a85a, 2026-12-13).** The keepalive holds: b4 played 4229 ticks,
b5 (copilot) 4560, b7 (Lockstep pacing isolated) as many, none stalled. But the checksums differ from tick 0 (71 / 76 / 68
out of sync), the same with and without the pacing. Suspect: the game's clock. sceCdReadClock answers with each machine's
own time (iop_modules.cpp, `cdvd_scmd`), and RAC3 keeps the BCD time it read in RAM (0x140b00, 0x1d4be0; RAC3_RAMHASH
skips them for that reason): two machines a second apart write different bytes. Built (2026-12-13): a session clock, as
rac1's kMsgClock. The host sends kMsgClock (i64, before kMsgDone) with its own local time written as UTC at the transfer;
every machine, from tick 0 on, makes sceCdReadClock answer that time plus tick/60 seconds (`g_iop_clock_net`, read back
with gmtime, so the time zone of each machine does not matter). The default build and the offline game are unchanged (the
value stays 0: the host's own clock or RAC3_CLOCK as before). If desyncs remain, the RAM dumps of runs d1/d2 (ticks 0, 1,
2, 60, 600, 1200) name the next bytes.
Moved (2026-12-13, with wip/a5-disc merged in): the chain's iop step put the IOP's modules in the engine (its rac3 iop form,
rac/ps2/forms/iop/rac3/iop_modules.cpp), so sceCdReadClock now asks the game's `iop_clock_net()` (src/host/session_clock.cpp,
always built, 0 offline) and the engine's side is a paired patch (/mnt/project-files/rac3-online/engine-a5-disc-iop-clock.patch,
the disc_read_ee pattern). Until it lands the online build needs an engine with it applied.

**Runs e1/e2 (db46151, 2026-12-13).** The clock holds (0x140b00 / 0x1d4be0 equal at every dumped tick). After tick 0 only
28 words differ, in three pages: the sound and stream slots 0x1a3170..0x1a3790 (the host's handles 0x66, 0x63, 0x5d...,
the guest's 0), the music manager (0x1ccfd0: 0x1cd028, 0x1cd050) and 0x160800 (follows 0x1cd050); 62 by tick 60, and
by 600 about 4000 (two 16 KB blocks near 0x5bc000 and 0x73c000, not named yet). e2 reached tick 1285 (22 out of sync);
e1's host used its 30000 frames up while held (the guest's first frame after the transfer was slow under load 22).

The sound state is the game's IOP's, not in EE memory: the game asks it whether a handle still plays, and each machine's
IOP has its own history. As rac1 did (rac1 docs/multi-hero.md 17): at tick 0 every machine resets its IOP to one state.
The host sends kMsgSound (snd989_iop_net_table: its banks, each by its bytes' FNV-1a hash, and the next bank handle)
before kMsgDone; the host resets after serving, each guest after applying the pages (snd989_iop_net_reset: the banks taken
under the host's handles, found by their bytes, the others unloaded; sounds, voices and streams stopped, the streams'
system left up; handles, clocks, the block registers, RAND_PLAY picks, global excite and the random numbers from their
start; the mirror the same by its record). "[net] the sound driver reset for tick 0 (N banks)". The game then finds its
sounds ended on every machine at once and starts again what it wants (the music restarts). The engine's side (the rac3 iop
form: the table, the reset, snd989_stream_stop_all) is a paired patch with the clock's:
/mnt/project-files/rac3-online/engine-a5-disc-iop-online.patch. The 989snd side is in third_party/989snd (README): the
block registers are now each player's, as in rac1 (one global shared by the game's IOP and the host's mirror let the
heard copy change what the game reads; headless runs, with no mirror, are unchanged).

Also: RAC3_FRAMES online counts the game frames (the host frames held, waiting for the transfer or the others' records,
are not counted), so a held machine does not use its frames up waiting.
