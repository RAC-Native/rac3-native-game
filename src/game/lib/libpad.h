// libpad and libmtap, the controllers: host stand-ins, as libmc's (libmc.h) and rac2-native-game's (its rc_pad.h). On the
// PS2 the core's libpad ("PsIIlibpad 3010", 0x12ec90..0x12fd50) talks to the IOP's padman (servers 0x80000100 /
// 0x80000101), which writes each port's state by DMA into a 256-byte buffer the EE gave scePadPortOpen; libmtap
// (0x12ea38..0x12ec28) to mtapman (0x80000900), the multitap. The host stands in at the calls: port 0 slot 0 holds a
// DualShock 2 whose state the host sets (pad_host_set), every other port and slot is empty, and there is no multitap.
//
// The game's use of them (docs/reversing/pad.md): 0x3a2e80 opens the 8 ports (2 ports x 4 slots, a 0x5c0-byte record each
// from 0x1cd0c0); 0x3a3a00, once a frame per record, runs libpad's sample state machine (the pad's mode set to analog and
// locked, its actuators aligned, the pressure mode entered), then reads the pad (scePadRead) into 0x3a3088.
#ifndef RAC3_GAME_LIB_LIBPAD_H
#define RAC3_GAME_LIB_LIBPAD_H

#include <cstdint>

namespace rac3 {

// orig: 0x0012ea38 — sceMtapInit(): 1
int32_t mtap_init();
// orig: 0x0012eb40 — sceMtapPortOpen(port): 1
int32_t mtap_port_open(int32_t port);
// orig: 0x0012ebb8 — sceMtapGetConnection(port): 1 when a multitap is plugged in the port; 0 (none)
int32_t mtap_get_connection(int32_t port);

// orig: 0x0012ec90 — scePadInit(mode): 1
int32_t pad_init(int32_t mode);
// orig: 0x0012f0b8 — scePadPortOpen(port, slot, buffer): 1 (the buffer, 64-byte aligned, is padman's: not written)
int32_t pad_port_open(int32_t port, int32_t slot, uint32_t buffer);
// orig: 0x0012f470 — scePadGetState(port, slot): 6 (stable) for the host's pad, 0 (disconnected) elsewhere
int32_t pad_get_state(int32_t port, int32_t slot);
// orig: 0x0012f5a8 — scePadGetReqState(port, slot): 0 (complete: the host's requests are done at once)
int32_t pad_get_req_state(int32_t port, int32_t slot);
// orig: 0x0012f728 — scePadInfoMode(port, slot, term, offs): term 1 (the current ID) and 2 (the current extended ID): 7,
// a DualShock 2 in analog mode; term 3 (the extended offset): 0; term 4 (the ID table): 2 entries with offs -1, then
// 4 (digital), 7 (analog)
int32_t pad_info_mode(int32_t port, int32_t slot, int32_t term, int32_t offs);
// orig: 0x0012f860 — scePadSetMainMode(port, slot, offs, lock): 1
int32_t pad_set_main_mode(int32_t port, int32_t slot, int32_t offs, int32_t lock);
// orig: 0x0012f608 — scePadInfoAct(port, slot, actno, term): actno -1: 2 actuators (the small motor, the big one);
// else term 0..3 of that motor (a DualShock 2's: small 0/1/1/1, big 1/1/1/2 as libpad's table)
int32_t pad_info_act(int32_t port, int32_t slot, int32_t actno, int32_t term);
// orig: 0x0012f9e0 — scePadSetActAlign(port, slot, data[6]): 1
int32_t pad_set_act_align(int32_t port, int32_t slot, uint32_t data);
// orig: 0x0012fc18 — scePadInfoPressMode(port, slot): 1 (the pad has pressure-sensitive buttons)
int32_t pad_info_press_mode(int32_t port, int32_t slot);
// orig: 0x0012fc78 — scePadEnterPressMode(port, slot): 1
int32_t pad_enter_press_mode(int32_t port, int32_t slot);
// orig: 0x0012f3f8 — scePadRead(port, slot, data): the pad's last state, 32 bytes to `data` (0 when the port is closed or
// empty): +0 0 (success), +1 0x79 (a DualShock 2 in pressure mode, 9 half-words follow), +2 / +3 the buttons (active low),
// +4..+7 the sticks (right x, y, left x, y), +8..+19 the pressures (right left up down triangle circle cross square
// l1 r1 l2 r2: 0xff pressed, 0 not), the rest 0. Returns 32.
int32_t pad_read(int32_t port, int32_t slot, uint32_t data);
// orig: 0x0012f918 — scePadSetActDirect(port, slot, data[6]): the motors' values (byte 0 the small one, on / off; byte 1
// the big one's level) kept for the host (pad_host_motors); 1
int32_t pad_set_act_direct(int32_t port, int32_t slot, uint32_t data);

// --- the host's side ---
// The game's button bits (libpad's, as the game reads them: 1 = pressed)
enum PadButton : uint16_t {
    kPadL2 = 0x0001, kPadR2 = 0x0002, kPadL1 = 0x0004, kPadR1 = 0x0008,
    kPadTriangle = 0x0010, kPadCircle = 0x0020, kPadCross = 0x0040, kPadSquare = 0x0080,
    kPadSelect = 0x0100, kPadL3 = 0x0200, kPadR3 = 0x0400, kPadStart = 0x0800,
    kPadUp = 0x1000, kPadRight = 0x2000, kPadDown = 0x4000, kPadLeft = 0x8000,
};
struct PadState {
    uint16_t buttons = 0;                                // PadButton bits
    uint8_t lx = 0x80, ly = 0x80, rx = 0x80, ry = 0x80;  // the sticks, 0x80 centred
};
// The state of port 0's pad from now on (the host sets it once a frame). Testing: RAC3_PAD_SCRIPT="<frame>:<buttons>,..."
// presses buttons from a host frame on instead (names: start select cross circle square triangle up down left right
// l1 l2 r1 r2 l3 r3; lu ld ll lr / ru rd rl rr a stick pushed fully; '+' joined; '-' none), e.g. "600:start,610:-":
// pad_host_frame applies it.
void pad_host_set(const PadState& s);
void pad_host_frame(uint64_t frame);
// What the game reads now
PadState pad_host_seen();
// (online, src/net/online.h) what the game reads from now on: the tick's record, in place of the host's pad and the script;
// nullptr: the host's again
void pad_host_online(const PadState* s);
// The motors as the game last set them: the small one on / off, the big one's level
struct PadMotors {
    bool small = false;
    uint8_t big = 0;
};
PadMotors pad_host_motors();

}  // namespace rac3

#endif
