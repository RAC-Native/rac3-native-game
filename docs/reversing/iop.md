# The IOP: the modules the game talks to

The IOP is not emulated: its modules are host servers (`runtime/iop/iop_modules.cpp`) registered by server id with the
SIF RPC layer (`runtime/sif/sif_rpc.h`), and libkernel's calls that exchange packets with the IOP are host code
(`src/game/lib/libsif.h`). sceSifInitCmd 0x1218b8 and sceSifInitRpc 0x121fe8 run as the game's own code (generated); the
IOP's side of their handshake is in the SIF registers the host's kernel reports (`runtime/kernel/ee_kernel.cpp`,
SifGetReg). RAC3_SIF_LOG=1 prints every call.

## libkernel's SIF functions (NTSC-U)

| address | function | evidence |
|---|---|---|
| 0x1218b8 | sceSifInitCmd | waits for SMFLAG (SifGetReg(4)) bit 0x10000; sets the command buffers 0x153158.. |
| 0x121fe8 | sceSifInitRpc | matches rac1's 0x11ab20 relocation-insensitively; handshake through SIF_SYSREG_RPCINIT (0x80000002) |
| 0x122630 | sceSifBindRpc(client, sid, mode) | the binds below; its shape (client +0x24 the server, waited on) |
| 0x122810 | sceSifCallRpc(client, fno, mode, send, ssize, recv, rsize, end, end_param) | the ninth argument on the caller's stack (`lw v0,0xc0(sp)`, its frame 0xc0) |
| 0x122a10 | sceSifCheckStatRpc | matches rac1's 0x11b3b8 |
| 0x124308 / 0x1242b8 | sceSifRebootIop_hyp / sceSifSyncIop_hyp | boot_init step 4; SMFLAG bit 0x40000 |

## The servers the game binds

| id | module | the EE's side | modelled |
|---|---|---|---|
| 0x80000592 | cdvdfsv: init | sceCdInit 0x12b300 | the 16-byte answer (*hypothesis*: versions 0x200) |
| 0x80000593 | cdvdfsv: S-commands | 0x22 sceCdMmode | 0x22 |
| 0x80000595 | cdvdfsv: N-commands | 0x01 sceCdRead 0x12ba20, 0x0e sceCdGetDiskType 0x12b000 | both; the disc read at once, the end function 0x12ab88 run |
| 0x8000059a | cdvdfsv | | not called yet |
| 0x8000059c | cdvdfsv: disk ready | sceCdDiskReady 0x12b800 | answers 2 (ready) |
| 0x80000001 / 0x80000003 / 0x80000006 | fileio / iopheap / loadfile | the module package's load (boot_init step 8) | logged, answers left as they are |
| 0x80000100 / 0x80000101 | padman | libpad (0x12ec90..) | not reached: libpad's calls are host code ([pad.md](pad.md)); 0x12ef10 still sends function 1 |
| 0x80000400 | mcserv | libmc (0x12da60..) | not reached: libmc's calls are host code (`src/game/lib/libmc.h`) |
| 0x80000900 | mtapman | libmtap (0x12ea38..) | not reached: host code ([pad.md](pad.md)) |
| 0x123456 | 989snd's commands | the client 0x13c578 (batches, function 0x4d) | all the game sends (OpenGOAL's 989snd: [Audio](../audio.md)) |
| 0x123457 | 989snd's loader | | 0x57 from EE memory, 3 from the disc, 0x59 from IOP memory: loaded into the driver |
| 0x11 | the game's IOP_stash_daemon | 0x3a87b8 | function 2 |

### 989snd (0x123456)

The same framing as rac1's: function 0x4d is a batch (word 0 the count, then u16 id, u16 size and the data padded to
words); the reply is [-1, results..., -1], and the EE waits for both -1 (0x13b8b0, 0x13b818). The driver is
`runtime/iop/snd989_iop.cpp` on OpenGOAL's 989snd, rac1-native-game's, with what RAC3's driver adds; the commands,
the banks, the streams and what the game sends are on the [Audio](../audio.md) page. The IRX (the module
`989snd_Library` at 0x102fd00 of the package boot_init unpacks, 172 736 bytes) has its command table at 0x1d044 (107
handlers); its new commands read so far: 0x60 a ducker (0x17d8 -> 0x1bd48, ticked by 0x1bad8), 0x64 core 1's MMIX bits
0..1 (0x5bc -> 0xd278); its group volume 0x1b82c squares the master volume and the duck, not the voice's volume.
Commands of this build that matter to the boot:

- **0x00** the driver's start: its first word is the EE's status block (0x1d4980): +0 busy, +0x10 the error (0x13cdf0,
  0x13cef8).
- **0x2a** the driver's streams and disc reader started (0x13ca30, args {7, 0xa000, 0, 1}: 7 streams of 0xa000 bytes);
  its answer is the EE's flag 0x1d4dac (gp - 0x7b04): non-zero, the game's reads (cd_read_start 0x13cd28) go through
  the driver instead of libcdvd. *Hypothesis*: 1.
- **0x38** a read of the disc for the EE {sector, sectors, EE address}: done in the IOP's time (decision 15), then the
  status block's busy word cleared; the EE's poll (0x13b620 → 0x13cdf0) runs the callback set by 0x13cf40 (the
  front end's 0x3a2ab8). The movie's reads (0x3a8d80) wait in 0x13cdf0(0)'s loop instead, with no delay in it: its head
  0x13ce68 is a time point (decision 15).

### The stash (0x11)

The module (the IRX at 0x1059fc0 of the package boot_init unpacks at 0x1000000) allocates 0x89800 bytes at its start
when an option bit (0x20000000, its code +0x12c) is set; function 2 (+0x470) answers {buffer, 0x64000, buffer +
0x64000, 0}. *Hypothesis*: the option set.

## To check on a PCSX2 dump of the title screen

The hypotheses above (cdvdfsv's init answer, command 0x2a's answer, the stash's buffer) and SIF_SYSREG_RPCINIT: the
words at 0x140b00..0x140b10, 0x1d4dac, 0x1d4b00 / 0x1d4b04 / 0x1d4b38.
