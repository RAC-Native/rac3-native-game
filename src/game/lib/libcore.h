// Library functions of the core that several generated units call (tools/codegen: two units must not transliterate the
// same function), generated once in the unit core_lib: newlib's memset, libkernel's interrupt guards, a cache operation
// and the alarms' timer. Declared here so that the other units call them through these declarations.
#ifndef RAC3_GAME_LIB_LIBCORE_H
#define RAC3_GAME_LIB_LIBCORE_H

#include <cstdint>

namespace rac3 {

// orig: 0x0011a264 — memset(dst, byte, n): dst
uint32_t libc_memset(uint32_t dst, uint32_t c, uint32_t n);
// orig: 0x0011f8d8 — a data-cache operation on the line of an address (libkernel; the host has no cache)
int64_t lib_dcache_line_hyp(uint32_t addr);
// orig: 0x00124920 — DIntr_hyp: interrupts off; whether they were on
int32_t lib_di_hyp();
// orig: 0x00124970 — EIntr_hyp: interrupts on
int32_t lib_ei_hyp();
// orig: 0x00125110 — timer 2's mode register written (in kernel mode, 0xb0001010)
void lib_alarm_timer_mode_hyp(uint32_t mode);
// orig: 0x00125120 — timer 2's compare register written (in kernel mode, 0xb0001020)
void lib_alarm_timer_compare_hyp(uint32_t value);
// orig: 0x00125328 — the alarms' next compare value set from their list
void lib_alarm_reschedule_hyp(int64_t now);
// orig: 0x00125820 — the alarms' clock: timer 2's count widened by its overflow count
int64_t lib_alarm_clock_hyp();

}  // namespace rac3

#endif
