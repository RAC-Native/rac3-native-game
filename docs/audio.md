# Audio

The game's sound runs through Sony's 989snd sound system: a client library on the EE (`989snd.c`, linked in the game)
that sends commands, and a driver on the IOP (the module `989snd_Library`) that mixes the voices on the SPU2. The
port runs the game's client code as it is (generated), runs the IOP side with OpenGOAL's reimplementation of the
989snd driver, as rac1-native-game adapted it, and plays the result with miniaudio. The design is rac1-native-game's
([its Audio page](https://github.com/RAC-Native/rac1-native-game/blob/main/docs/audio.md)); this page says what is
the same and what RAC3's driver changes.

```mermaid
flowchart LR
    subgraph GT["Game thread"]
        G["Game code: sounds, music,<br/>dialogue (generated)"] --> C["989snd EE client<br/>0x13c578 (batches, fn 0x4d)"]
        C -->|"SIF RPC 0x123456 / 0x123457"| IOP["The game's IOP<br/>runtime/iop/snd989_iop.cpp<br/>800 samples per vsync"]
        IOP -->|"replies, state"| C
        IOP --> WAV["RAC3_AUDIO_WAV"]
    end
    IOP -->|"record: commands, banks, vsyncs"| MIR
    subgraph AT["Audio threads"]
        MIR["The mirror<br/>(a second 989snd player)"] --> Q["Queue"] --> DEV["miniaudio device<br/>src/host/audio_out.cpp"]
    end
```

## The pieces

- `third_party/989snd/`: OpenGOAL's 989snd (ISC), rac1-native-game's copy with its changes (the SPU2's reverb, the
  cores, the volume ramps, the ADPCM fixes), and RAC3's driver's differences (below). Its README lists every change.
- `runtime/iop/snd989_iop.{h,cpp}`: the command server 0x123456 and the bank loader 0x123457, on the driver; the
  game's IOP and the host's mirror (decision 13).
- `runtime/iop/snd989_stream.{h,cpp}`: the VAG streams (music, dialogue) read from the disc into an SPU double buffer
  played by the synth's voices, and the game's own disc reads through the driver (command 0x38).
- `runtime/iop/iop_modules.cpp`: registers the servers; `iop_advance` (the EE lets time pass) finishes the driver's
  disc reads, `iop_vsync` (each vsync of the game, `src/game/lib/libhw.cpp`) renders the driver's 1/60 s.
- `src/host/audio_out.{h,cpp}`: the device and the WAV file.

## The commands

The command ids are the IRX's table (107 handlers at 0x1d044 of RAC3's `989snd_Library`, the module at 0x102fd00 of
the package the boot unpacks); those rac1's driver has carry the same ids. What the game sends, in the front end and in
level 1 (`RAC3_SND_TRACE=1` prints them, with the vsync):

| id | what | where |
|---|---|---|
| 0x00 | the driver's start: the EE's status block 0x1d4980 (+0 busy, +0x10 the error) | boot |
| 0x0b | playback mode (stereo) | boot |
| 0x64 | core 1's MMIX bits 0..1: core 0's output into core 1's reverb (new: the IRX's 0x5bc -> 0xd278) | boot, (1) |
| 0x4e | a group's voice range: groups 1, 2, 4, 5, 6 on voices 24..47 (core 1) | boot |
| 0x60 | a ducker (new: 0x17d8 -> 0x1bd48), see below | boot, (0, 6, 0x3b, 0x6666, 0x8000, 0x8000) |
| 0x2a | the streams: 7 of 0xa000 bytes; its answer non-zero is the EE's flag 0x1d4dac (the reads go through the driver) | boot |
| 0x38 | a disc read for the EE {sector, sectors, address}, done in the IOP's time (decision 15) | boot, front end, level loads |
| 0x09 | a group's master volume (fades: every frame while one runs) | everywhere |
| 0x50 / 0x51 | reverb (off: type 0) / pan mode | front end, level |
| 0x11 / 0x21 / 0x19 / 0x15 / 0x18 | play / set / still playing / stop / stop all | front end, level |
| 0x06 / 0x08 | unload a bank / resolve cross references | level load |
| 0x2c / 0x2d / 0x2e / 0x34 / 0x36 / 0x4f / 0x30..0x32 | the streams: play (stereo pairs: two sectors), pause, continue, stop all, the reader idle, started, time | level |

Nothing the game sent in this run is left unhandled.

### What RAC3's driver changes

- **The group volume.** The IRX's 0x1b82c (`AdjustVolToGroup`) squares the group's master volume and its duck, not
  the voice's volume: modifier = (master² / 0x400) × duck'  >> 16 (duck' = duck² >> 16), the voice volume × modifier
  / 0x400. OpenGOAL's (Jak's version) multiplies by master × duck, then squares the result. The streams' voices go
  through the same function (0x16e90).
- **The duckers** (command 0x60, ticked by 0x1bad8 every 4th tick of the driver's loop 0xffe8): four of them, each
  {source group, target group mask, level, attack, release}. While a voice of the source group sounds, the ducker
  moves down to its level by the attack step (else back up to 1.0 by the release step); each target group's duck is the
  lowest of the duckers on it, and the voices of a group whose duck moved get their volume again (0x1b8e0). The game
  sets one: group 6 ducks groups 0, 1, 3, 4, 5 to 0x6666 (0.4, squared: 0.16). Group 6 is the level's announcer
  stream (in level 1, "Greetings, client ... welcome back to the Solana Galaxy"). The voices counted are the sounds' and
  the streams' (a stream's voice is owned by its stream record in the IRX, 0x16e4c).
- **0x64**: core 0's output into core 1's reverb on its own (rac1 set it with the mixer mode, 0x0d, which RAC3 does
  not send).
- **LFOs**: a sound of level 1's bank has an LFO whose phase overflowed OpenGOAL's signed sum (a negative index into
  the sine table, an exception); the phase is kept as an unsigned 27-bit value.

## The banks

989snd banks (SBlk sound blocks, SPU2 ADPCM samples), loaded by the loader 0x123457:

- **0x57, from EE memory**: the front end's bank (180 552 bytes at 0xe73000, read by the driver's 0x38 with the front
  end's data), and the level's four small banks (35..49 KB at 0x7ec640.., from the level's data in EE memory).
- **3, from the disc** {sector, byte offset}: level 1's main bank, 1 610 916 bytes at sector 0x11bc44.
- **0x59, from IOP memory** (put there by SIF DMA), as rac2-native-game has it: not sent in level 1.

A bank is copied into the driver (the game's IOP and, recorded, the mirror); command 0x06 unloads it.

## The streams

The music and the dialogue are VAG files on the disc ("VAGp" header, big-endian size and rate), played through a
0xa000-byte SPU buffer per stream (two halves refilled as the voice leaves them). A stream with two sectors (0x2c's
second word) is a stereo pair: the left channel's VAG and the right channel's, on two voices (rac2-native-game found
it). In level 1: the music's 4.8 s intro (0xbc2d5 / 0xbc311, started paused, continued after the arrival dialogue), its
118 s main part queued after it (0xbc34d / 0xbc8fa), the dialogue in group 2 (0xae8fb) and the announcer in group 6
(0xb0ab3), all 44.1 or 22.05 kHz.

The time a stream reports (0x30 played, 0x32 left, in 1/1024 s) is the ADPCM bytes its voice has left behind since the
part's first block. 0x4f (started) answers 1 from the vsync after the play, as the first model had it.

## The game's disc reads (0x38)

In RAC3 the game's own reads go through the driver (0x2a's answer sets the EE's flag 0x1d4dac). A read is queued and
done when the IOP's time moves on (decision 15: the EE's delay loops, DelayThread, the vsyncs, the time points); then
the status block's busy word is cleared and its error word written. Never inside the call that asked for it.

## Timing and the mirror

Everything the game reads back from the sound depends only on the game's own time: the game's IOP advances 800
samples (1/60 s at 48 kHz) at each vsync of the game (`iop_vsync`, from 0x12c908's port), on the game's thread.

What is heard is the **mirror** (decision 13, as in rac1-native-game): the game's IOP records every command with its
reply, every bank and every vsync; a second 989snd on the host's IOP thread replays them, and its output goes to the
device. When the game's thread stalls (a frame that lasts more than 20 ms, or no vsync for longer than the host's
usual gaps) and the queue runs low, the mirror renders alone, so the music and the sounds already playing go on, as
on a PS2 whose IOP is a processor of its own. `RAC3_IOP_MIRROR=0` plays the game's IOP's own output instead;
`RAC3_IOP_VERIFY=1` compares the two every vsync.

**The device** (`audio_out_start`): miniaudio's default device, 48 kHz stereo s16 (M20: or 6 / 8 channels, or f32 with the
high-precision mix, below), three periods of 10 ms. The queue
between the threads keeps a target fill of 50 ms (raised when it runs dry), reads at 1 ± 0.5 % of the device's rate to
absorb the drift, ramps out and in over 2.5 ms when it runs dry, and skips the excess when far too much is queued (a
display faster than 60 Hz runs the game's frames faster than real time; the excess is dropped). `RAC3_NO_AUDIO=1`
opens no device. A headless run opens none (`RAC3_AUDIO_DEVICE=null`: miniaudio's null device, nothing heard, the
mirror and the queue running as a player's would). The player's variables (M18, rac1's; kept in a window without the debug tools):
`RAC3_AUDIO_PERIOD_MS` (1..200, default 10) and `RAC3_AUDIO_PERIODS` (2..16, default 3), the device's buffer, raised if the
sound crackles; `RAC3_MOVIE_VOLUME` (the movies' gain, default 1.0); `RAC3_AUDIO_DEVICE=null` (the null device,
also in a window). Not checked on a sound device here (every run headless).
**A device that goes away**: twice a second the host's thread looks whether the device stopped by itself, or has not asked for
sound for 2 s (unplugged, switched off), and opens the default one again; without any, also at the start, it tries again every
2 s, then less often (up to 30 s). The sound goes on unheard meanwhile.

**The WAV dump**: `RAC3_AUDIO_WAV=<file>` writes each vsync's mix of the game's IOP (the movie's sound included),
48 kHz stereo s16 (M20: 6 / 8 channels with 5.1 / 7.1, f32 with High Precision, as chosen at the start), in a headless run too. The header is rewritten every 2 s, so a run cut short leaves a valid file.

## The high-precision mix (M20)

Options > Sound > Mix: **High Precision** (rac1's row and key, `audio_mix 1` in `advanced_options.txt`; [settings.md](settings.md#sound-m20);
`RAC3_AUDIO_MIX=hp` / `original` for a test run). Original, the default, is the mix as before: the voices summed in 32 bits, the
sum clamped to 16 bits once, then the master volume (the SPU2's own output is 16-bit). High Precision is rac1's, taken whole:

- each voice's output also in float (`Voice::Run`'s `hp`: the four interpolation taps, the envelope and the volumes multiplied
  exactly, where the SPU2 truncates each product to 16 bits);
- the sums in float (`Synth::Tick`'s `hp` / `hpMulti`): core 0's output not clamped before core 1, the reverb run a second time in
  float on an effect area of its own (`StepReverb`'s `hpIn`), the reverb depth and the master volume in float; the 5.1 / 7.1
  speakers the same way; the movie's sound added in float (`movie_hw_audio_add_f`);
- at the end a look-ahead peak limiter (rac1's as it is; since stage A1 the engine's `engine/src/rac/audio/limiter.h`, `rac::audio::AudioLimiter`, once `src/host/audio_limiter.h`): untouched under -0.2 dBFS, above it the
  channels' gain lowered together over 1 ms of look-ahead, released over ~80 ms;
- the device in f32. RAC3's streams (the music, the dialogue, the announcer) are synth voices here, so they take the same path;
  RAC3's group volumes and duckers act on the voices' volumes, which both mixes read.

Only the samples heard change: every voice's state, the s16 mix and every reply to the game are computed as before (the floats
beside them, never fed back). The game's IOP renders the floats only when the WAV dump or the queue without the mirror wants them
(`snd989_set_extras`); the mirror when the device was opened for them. `RAC3_AUDIO_WAV` with it holds f32 samples (full scale 1.0,
after the limiter, 47 frames later); the exit's `[audio]` line gives the peak before the limiter and the frames it lowered.

Measured (headless, `scratch/m20`, `wav.py`):

| Run | Against | Result |
|---|---|---|
| the reference run to 4000 and the tour to 20,000, High Precision | Original | EE memory the same at every frame; the pictures the same |
| the reference run's sound (66.7 s) | Original's WAV | the same level (gain 1.00002); the difference 52 dB under the signal over the run, 59..71 dB in the menus and the movies, mostly a DC step: the SPU2's truncations put the mix's mean at -34 in level 1's fight, High Precision's at -23 (the rest, 3..4 LSB rms, 60 dB under) |
| the tour's sound (333 s) | Original's WAV | Original clips: the sum past 16 bits 1,072 times (32765 / 32766 after the master volume, in the fights at 80..160 s); High Precision peaks at +4.5 dBFS before the limiter and is limited there (its gain on average 0.15..0.22 dB lower over those 20 s windows); elsewhere the two differ by 47..74 dB under the signal |
| the null device (`RAC3_AUDIO_DEVICE=null`, `RAC3_IOP_VERIFY=1`), High Precision and 7.1, the reference run | - | the mirror and the IOP thread in f32 and 8 channels, the s16 mirror equal to the game's IOP on 3994 of 4000 vsyncs (the 6 others in the opening movie, as before M20); EE memory the same |

Not checked: a sound device (every run headless), the cost on a core (rac1: 1.4 % -> 1.8 %).

## Surround: 5.1 and 7.1 (M20)

Options > Sound > Speakers: **Stereo, 5.1, 7.1** (rac1's `audio_channels 6 / 8`; `RAC3_AUDIO_CHANNELS=6|8` for a test run). rac1 puts
them after Stereo on its game's Mono / Stereo row; RAC3's Sound page has a row of its own for them (the game's Mono / Stereo row is
the game's, in the main menu's page and the pause menu's Audio / Visual). The device is opened with 6 or 8 channels (the WAVE order:
FL FR FC LFE SL SR, or FL FR FC LFE BL BR SL SR); a device that cannot take them is opened in stereo, said in an `[audio]` line.
The mirror renders each voice on the speakers (`Synth::Tick`'s `multi`, rac1's; the stereo mix made as before, sample for sample):

- **the world's sounds** (a sound played or moved with a pan: `blocksound_handler`'s positional sounds) by their pan, an azimuth
  (0 ahead, 90 right, 180 behind): equal power between the two speakers either side (front at 30 degrees, 5.1's surrounds at 110,
  7.1's sides at 90 and backs at 150). RAC3's pans are such azimuths: in the tour the game played sounds at every angle (1,349 of
  2,443 within 30 degrees of ahead, the rest all round);
- **the speech on the centre**: the streams of group 2 (the dialogue) and, RAC3's, group 6 (the announcer, the ducker's key),
  spread towards the front left / right by a pan; the other streams (the music: stereo pairs), the menus' sounds and **the movies'
  sound** on the front left / right, their stereo mix;
- the reverb spread over its side's speakers at equal power, the LFE silent (the original has none); in the game's Mono mode every
  voice on the front.

Measured (`RAC3_AUDIO_WAV` writes the 6 / 8 channels; the energy is the channels' summed power over the stereo WAV's): the reference
run and the tour EE memory the same at every frame as Stereo's, the pictures the same; the reference run's 5.1 and 7.1 1.0002 of
the stereo energy (the front 89 %, the centre 11 %: the dialogue, 34 % of 40..50 s), nothing behind (level 1's first fight: its
sounds ahead); the tour's 7.1 0.992 (0.94..1.01 in 10 s windows: the speakers clamped one by one where the stereo sum clipped once),
the backs and sides 28 % (up to 50 % of a window in the fights), the centre 3.6 % (76 % of the cinematic at 320 s). With High
Precision the speakers are summed in float (`hpMulti`) and limited together.

## Movies

The movies' sound is the movie player's stand-in's (`runtime/ipu/movie_hw.cpp`, the PSS's SPU2 ADPCM track decoded
to 48 kHz): each vsync takes 800 frames of it and adds them to the mix, at the volume the driver gives a stream voice of
volume 127 in group 5 (rac1's IRX sets the movie's voices so; *hypothesis* for RAC3, whose movie player is host code
here and sends no sound command), times the stream voices' envelope (their ADSR holds at half the attack's level after
its first decay step, in the synth as on the SPU2: measured, a voice at volume 0x3fff gives 0.5). Group 5's master
volume is 0x320 in RAC3. (rac1-native-game's movie gain leaves the envelope out: its movies come out 6 dB louder than the
driver would make them.)

## Checked

A headless reference run (`RAC3_PAD_SCRIPT` of `scratch/pads2.txt`, 2800 frames) with `RAC3_AUDIO_WAV`:

| when (vsync) | what is heard | RMS (L / R) per second, peak |
|---|---|---|
| 0..360 | the splash: silence | 0 |
| 360..900 | the opening movies' sound | 330..2 400, peak 7 100 |
| 900..1500 | the front end: the menu's sounds only (bank 0, sounds 2 and 3), no music (see below) | 0..530, peak 5 700 |
| 1500..1900 | NEW GAME: the opening movie's sound | 170..2 700, peak 9 400 |
| 1900..2190 | the new game's cinematics, level 1's start | 1 200..4 600, peak 16 800 |
| 2192 | the dialogue (group 2): found in the mix at vsync 2192.0, correlation 0.988 with its VAG decoded on its own | |
| 2362 | the level's music, its intro (a stereo pair): found at vsync 2362, correlation 0.66 under the other sounds | |
| 2482 | the announcer (group 6): found at vsync 2482, correlation 0.76; the ducker takes groups 0, 1, 3, 4, 5 down over vsyncs 2483..2498 and back up over 2776..2790, after the line | |
| 2450..2800 | the fight: the blasters, the enemies, the music (ducked under the announcer) | 2 400..3 000, peak 12 700 |

The sound is deterministic: two runs of builds that differed only in the movies' gain give the same samples outside
the movies. Without the streams counted by the ducker the fight was twice as loud (peak 26 600) while the
announcer spoke.

No sample reaches full scale (0 % at ±32767). The screenshots at 2500 and 2800 are level 1's gameplay, as before.

## Open

- **The front end's music.** Between the logos and NEW GAME the front end plays no stream and no music sound: the
  game's music manager (0x3a21f0, called each frame by `boot_main` at 0x381a74; its state at 0x1ccfd0) has no track
  asked for (+0x24 = -1, +0x44 = 0 at frame 1250). What the boot module's code can do: a track is asked for by writing
  the request word +0x3c (0x1cd00c), which in level 1 a function of its own does (0x45be58: +0x3c / +0x3e, or +0x48);
  the boot module has no such function (its copy of the manager's module, 0x3a1000..0x3a2e80, goes from 0x3a1e00 to the
  reset 0x3a1ee8 = level 0x45bec8), and no other store to +0x3c but the reset's -1 (every store into 0x1cd000..0x1cd020
  of the image, through a register built by lui / addiu, listed). The tracks start only from the manager itself (from
  +0x3c, or again from +0x48 when +0x4c bit 0 is set, both 0 in the image's data and never written outside the module)
  and from 0x3a8cc8, which plays again the track 0x3a8bf0 saved before a movie. The stream slots (0x1a3170, 0x3a1890)
  are started from +0x24, which only the new game's cinematic player sets (0x3a71b0, via 0x3a2e28). The menu's own
  sounds (bank 0, sounds 2 and 3, 0x3a5608's callers) are all it plays, and with no input the front end loops its
  movies (logos 0x63444, intro 0x9d5, demo 0x5e3eb). So the front end's menu is silent by its own code in this flow;
  still to compare with PCSX2. (The sound slots' "still playing" answer, 0x3a5810, was not generated before; it is now,
  and changed nothing here.)
- **The movie's group** (above) and the time a stream reports while a queued part has started filling the buffer
  (the next part's time is reported early by up to half a buffer).
- **The duckers' speed**: they move every 4th tick of the IRX's loop, taken here as the handlers' 240 Hz tick (60 Hz);
  the attack and release of 0x8000 then take 15 ticks, a quarter of a second. Whether the IRX's loop ticks at 240 Hz is
  not checked.
- **The mirror's equality**: with `RAC3_AUDIO_DEVICE=null RAC3_IOP_VERIFY=1` the mirror matched the game's IOP on 2798
  of the 2800 vsyncs; the two others are in the opening movie (the first at vsync 637). *Hypothesis*: the movie's
  samples scaled in floats on the game's thread (the EE's rounding, decision 11) and on the IOP thread (the host's).
- **The oracle**: `iop_state_save` keeps the driver's reads in flight, not the 989snd players' voices and banks.
