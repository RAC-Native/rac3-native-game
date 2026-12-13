// The game's clock while online (docs/online-mp.md 9, "one game clock"): sceCdReadClock, in the engine's rac3 iop form
// (rac/ps2/forms/iop/rac3/iop_modules.cpp), asks iop_clock_net() first. 0: none, the host's own clock (or RAC3_CLOCK) as
// before; online (src/net/online.cpp, RAC3_NET) every machine sets the same value each tick: the host's local time at tick
// 0 written as UTC, plus the ticks at 60 a second. Always built: the default program defines it and it stays 0.
#include <atomic>
#include <cstdint>

namespace rac3 {

std::atomic<int64_t> g_iop_clock_net{0};

int64_t iop_clock_net() { return g_iop_clock_net.load(std::memory_order_relaxed); }

}  // namespace rac3
