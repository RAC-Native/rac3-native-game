// The original's indirect calls (jalr through a function pointer in EE memory: constructors, callbacks, the entry of a
// level's code): the ported function registered under the original's address, or a TODO_PORT naming it.
#pragma once

#include <cstdint>

namespace rac3 {

using PortedFn = void (*)();
// Registers the port of the original function at `addr` (a function of no arguments the original calls by address).
void dispatch_register(uint32_t addr, PortedFn fn);
// The original's jalr to `addr`.
void dispatch_call(uint32_t addr);

}  // namespace rac3
