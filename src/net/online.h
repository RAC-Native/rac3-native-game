#pragma once
// src/net/online.h - RAC3 over the network: step A of docs/online-mp.md (section 7), the story program played in lockstep
// by two or more machines, one player each. Host code (`// orig: (none)`), compiled only with -DRAC3_NET=ON (an engine
// with rac::net: rac-engine's branch `net`, docs/online.md 9.23); without it nothing here exists and the frame is as before.
//
// For now scripted only, for unattended two-process runs on one PC (rac1's RAC1_NET_AUTO, its template):
//   RAC3_NET_AUTO=host[:port] | join:<address>[:port]   from host frame RAC3_NET_AUTO_AT (default 300) the game holds,
//                                                        hosts on the LAN or joins, marks itself ready
//   RAC3_NET_AUTO_PLAYERS=<n>   the host starts once n players are in and ready (default 2)
//   RAC3_NET_AUTO_DRIVER=host|copilot   who drives player 0's pad: the host's (default) or every machine's merged
// Then: the guests send their pages' hashes, the host answers with the pages that differ (the EE's 32 MB, then the
// scratchpad), each guest checks the state's hash; from there every machine plays the same ticks with the same records
// (rac::net PadRecord, online-mp.md 3), the state hashed every 60 ticks (a mismatch: "[net] out of sync"). `[net]` lines
// on stdout report the lobby, the phases, the transfer and every 600 ticks the tick, frames held and desyncs.
// While online the pipelined frame is off (the game frames on the main thread, between which the state may change) and a
// host frame runs one game frame at most (a held frame runs none: the Lockstep's records not all here yet).
#include <cstdint>

namespace rac3::online {

// RAC3_NET_AUTO set (read once): the main loop then keeps the pipelined frame off
bool online_wanted();

// the main loop, each host frame after host_pad_frame (the local pad set, as the game would read it) and before the game
// frame: false = run no game frame this host frame (the lobby, the transfer, or the others' records not here yet); true =
// run it, the pad and the PC's look and item keys set to the tick's (online) or left as they were (offline)
bool online_frame(uint64_t host_frame);

// the main loop's end (RAC3_FRAMES reached, the window closed): the session left, its members told at once (a scripted
// host that ends first otherwise goes silent and its guests time out 5 s later, which reads as a network fault)
void online_exit(uint64_t host_frame);

}  // namespace rac3::online
