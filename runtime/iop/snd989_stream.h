// The IOP side of 989snd's VAG streams on the host (the music and the dialogue): the stream commands of the EE library
// (0x2a init, 0x2c play, 0x2d pause, 0x2e continue, 0x2f stop, 0x30 / 0x31 / 0x32 elapsed / length / time left, 0x34
// stop all, 0x36 / 0x37 the reader, 0x38 a disc read for the game, 0x4f started; 0x13 / 0x14 / 0x15 / 0x19 / 0x21 on a
// stream handle), the stream read from the disc into an SPU double buffer played by an SPU voice of OpenGOAL's 989snd
// synth (third_party/989snd). A stereo stream (0x2c's second sector) plays its right channel on a second voice.
//
// From rac1-native-game's runtime/iop/snd989_stream.cpp (its IRX read by disassembly), with rac2-native-game's stereo
// streams; what RAC3's driver adds is in the .cpp's head.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace snd {
class Player;
}

namespace rac3 {

// One IOP's streams: the game's (`snd989_streams(false)`, the one the EE talks to), or a host mirror's
// (`snd989_streams(true)`, a new one: no writes to the EE, no log; decision 13).
struct Snd989Streams;
Snd989Streams* snd989_streams(bool mirror);

// A stream handle (type 4 in bits 24..28, as the IRX's handles)?
bool snd989_is_stream_handle(uint32_t h);
// The command `id` with its argument words `args` (copied from the EE's RPC buffer, at least 8) if it is a stream
// command (or one on a stream handle): true and its result in `result`. The caller holds the render lock.
bool snd989_stream_command(Snd989Streams* io, snd::Player& p, uint32_t id, const uint32_t* args, int32_t& result);
// The volumes of the streams in `groups` (bit g = group g) again: their group's master volume or duck changed.
void snd989_stream_group_volume(Snd989Streams* io, uint32_t groups);
// Pause (command 0x16) or continue (0x17) all streams whose volume group is in `mask` (bit g = group g).
void snd989_stream_group_pause(Snd989Streams* io, uint32_t mask, bool pause);
// The reader: the SPU halves the voices have left refilled from the disc, ended streams freed. After each command
// batch and each vsync's render, with the render lock held.
void snd989_stream_update(Snd989Streams* io);
// A vsync of the game (after its render): the streams started since the last one have their first buffer in (0x4f).
void snd989_stream_vsync(Snd989Streams* io);
void snd989_stream_reset(Snd989Streams* io);
int snd989_stream_active(Snd989Streams* io);  // a debug count
// (testing) the live streams as text, "group:sector" each ("p" when paused), in slot order
std::string snd989_stream_describe(Snd989Streams* io);

// The game's disc reads through the driver (0x38) in flight (decision 15): done when the IOP's time moves on.
bool snd989_game_read_pending();
void snd989_game_read_finish();
// (the oracle) the game's reads in flight and the status block's address, saved and put back (iop_state_save)
struct Snd989ReadState {
    uint32_t status_addr = 0;
    std::vector<std::array<uint32_t, 3>> reads;  // {sector, sectors, EE address}
};
Snd989ReadState snd989_read_state_save();
void snd989_read_state_restore(const Snd989ReadState& s);

}  // namespace rac3
