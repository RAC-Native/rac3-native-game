// The EE's hardware registers (0x10000000..0x1000ffff) as the port reads and writes them: only the parts the
// ported code reaches are modelled; every other register keeps what was written and reads it back (0 until written).
//
// Modelled: the scratchpad DMA channels (fromSPR ch 8 at 0x1000d000, toSPR ch 9 at 0x1000d400) in normal mode,
// run to their end at the write that sets CHCR.STR, which is then cleared (the EE User's Manual, DMAC chapter:
// +0x00 CHCR, +0x10 MADR, +0x20 QWC, +0x80 SADR). The R5900 interpreter (runtime/ee/ee_interpreter.cpp) does the
// same for the original code, so a port and its original leave the same memory.
#pragma once

#include <cstdint>
#include <unordered_map>

namespace rac3 {

uint32_t hw_read32(uint32_t addr);
void hw_write32(uint32_t addr, uint32_t value);
// 64-bit accesses (ld / sd): the GS's privileged registers (0x12000000..0x12001fff) are 64 bits wide. They keep what was
// written (for the host's display); they read 0, as the interpreter has them (CSR's waits are host code).
uint64_t hw_read64(uint32_t addr);
void hw_write64(uint32_t addr, uint64_t value);
// The last value written to a GS privileged register (0x12000000 + offset), for the host's display.
uint64_t hw_gs_priv(uint32_t offset);
// Forgets every register written (a new run: the oracle's cases, a new boot).
void hw_reset();
// The registers as a whole (the oracle puts them back before each run of a case).
std::unordered_map<uint32_t, uint32_t> hw_state_save();
void hw_state_restore(const std::unordered_map<uint32_t, uint32_t>& s);

}  // namespace rac3
