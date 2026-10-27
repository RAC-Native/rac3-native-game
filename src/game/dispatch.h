// The original's indirect calls (jalr through a function pointer in EE memory: constructors, callbacks, the entry of a
// level's code): the ported function registered under the original's address, or a TODO_PORT naming it.
#pragma once

#include <game/lib/ee_regs.h>

#include <cstdint>

namespace rac3 {

using PortedFn = void (*)();
constexpr int kAnyOverlay = -1;
// Registers the port of the original function at `addr` (a function of no arguments the original calls by address);
// `overlay` as dispatch_register_tr's.
void dispatch_register(uint32_t addr, PortedFn fn, int overlay = kAnyOverlay);
// The original's jalr to `addr`.
void dispatch_call(uint32_t addr);
// The same where what follows depends on the call having run (the front end, a level's code): an unported target is a
// PORT_FRONTIER, the game's thread stops there.
void dispatch_call_ported(uint32_t addr);

// A function in the generators' uniform ABI (tools/codegen/mkall.py): every argument register whole and f0 in, v0 / f0 back.
using TrFn = eer::TrRet (*)(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2,
                            uint64_t t3, float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19);
// Registers a function in the uniform ABI under the original's address (the generated units register theirs). `overlay`:
// the code it belongs to (docs/reversing/overlay_layout.md: the boot module and each level put their own code at the same
// addresses): 0 the boot module, N level N, kAnyOverlay the core (0x100000..0x1d5680, the same in every one).
// `xmask`: the registers (bit n: register n) the function hands back through the register exchange (eer::g_xr,
// tools/codegen/regflow.py); an indirect call gives the caller its own values back for the others, as the EE's one
// register file has them after a callee that leaves them alone.
void dispatch_register_tr(uint32_t addr, TrFn fn, int overlay = kAnyOverlay, uint32_t xmask = 0);
// The registers the function registered under `addr` (in the overlay in memory) hands back through the exchange (its
// `xmask`; 0 when none is registered): the host's check of a hand port compares those (src/host/port_check.h).
uint32_t dispatch_xmask(uint32_t addr);
// The overlay in EE memory now (0 the boot module, N level N): its functions are the ones an address calls.
void dispatch_set_overlay(int overlay);
int dispatch_overlay();
// The original's jalr to `addr` from generated code: the registered function (uniform first, then a ported function of
// no arguments), else a TODO_PORT that returns 0.
eer::TrRet dispatch_tr(uint32_t addr, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2,
                       uint64_t t3, float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19);

// The host's hook points in the generated code (tools/codegen/gen/hooks.txt): a call to such an address runs the host's
// function set for it, which gets the generated callee (`orig`) to run instead or as well, else the callee itself.
using HookFn = eer::TrRet (*)(TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2,
                              uint64_t t3, float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19);
void dispatch_set_hook(uint32_t addr, HookFn fn);
// The host's function set for `addr` (nullptr: none): a hook installed over another calls it in turn (the observers'
// chains, src/mrp/frame_hooks.h).
HookFn dispatch_hook_of(uint32_t addr);
eer::TrRet dispatch_hook(uint32_t addr, TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2,
                         uint64_t t3, float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19);
// A hook point called from hand-written code (a hand port calling a pass the host hooks): the hook set for `addr`, else
// the generated function registered under it in the overlay in memory (a TODO_PORT returning 0 when there is none), as a
// generated caller's call there runs it; the exchange's registers the callee does not hand back are left as they were.
eer::TrRet dispatch_hook_call(uint32_t addr, uint64_t a0 = 0, uint64_t a1 = 0, uint64_t a2 = 0, uint64_t a3 = 0, uint64_t t0 = 0, uint64_t t1 = 0,
                              uint64_t t2 = 0, uint64_t t3 = 0, float f0 = 0, float f12 = 0, float f13 = 0, float f14 = 0, float f15 = 0,
                              float f16 = 0, float f17 = 0, float f18 = 0, float f19 = 0);

}  // namespace rac3
