// The original's indirect calls (jalr through a function pointer in EE memory: constructors, callbacks, the entry of a
// level's code): the ported function registered under the original's address, or a TODO_PORT naming it.
#pragma once

#include <game/lib/ee_regs.h>

#include <cstdint>

namespace rac3 {

using PortedFn = void (*)();
// Registers the port of the original function at `addr` (a function of no arguments the original calls by address).
void dispatch_register(uint32_t addr, PortedFn fn);
// The original's jalr to `addr`.
void dispatch_call(uint32_t addr);
// The same where what follows depends on the call having run (the front end, a level's code): an unported target is a
// PORT_FRONTIER, the game's thread stops there.
void dispatch_call_ported(uint32_t addr);

// A function in the generators' uniform ABI (tools/codegen/mkall.py): every argument register whole, v0 / f0 back.
using TrFn = eer::TrRet (*)(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2,
                            uint64_t t3, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19);
// Registers a function in the uniform ABI under the original's address (the generated units register theirs).
void dispatch_register_tr(uint32_t addr, TrFn fn);
// The original's jalr to `addr` from generated code: the registered function (uniform first, then a ported function of
// no arguments), else a TODO_PORT that returns 0.
eer::TrRet dispatch_tr(uint32_t addr, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2,
                       uint64_t t3, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19);

}  // namespace rac3
