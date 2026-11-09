#include <game/lib/libhw.h>
#include <game/lib/gs_vsync.h>

#include <cstdio>
#include <cstdlib>

#include <runtime/iop/iop_modules.h>
#include <runtime/ee/ee_thread.h>
#include <runtime/kernel/ee_hw.h>
#include <runtime/kernel/ee_kernel.h>
#include <runtime/kernel/ee_memory.h>

namespace rac3 {

// orig: 0x0012a950
void lib_reset_paths_hyp() {
    hw_write32(0x10003c10u, 1);  // VIF1_FBRST: reset
    hw_write32(0x10003c20u, 2);  // VIF1_ERR
    hw_write32(0x10003000u, 1);  // GIF_CTRL: reset
}

// orig: 0x0012a9f0
int32_t lib_sync_paths_hyp() {
    hw_dma_flush();
    return 0;
}

// orig: 0x00125090
void lib_kernel_store_hyp(uint32_t addr, uint32_t value) {
    if ((addr & 0xe0000000u) == 0xa0000000u && (addr & 0x1fff0000u) == 0x10000000u) hw_write32(addr & 0x1fffffffu, value);
    // (other kernel memory is the kernel's: not modelled)
}

// orig: 0x00124a80
void lib_kernel_patches_hyp() {}

namespace {
// orig: (helper) the EE lets time pass (decision 15): the IOP's work in flight done, the interrupts raised delivered
void time_passes() {
    hw_dma_flush();
    iop_advance();
    kernel_deliver_interrupts();
}
}  // namespace

// orig: 0x0038ce78
void lib_delay_hyp(int32_t) { time_passes(); }

// orig: 0x0011fc78
int32_t lib_delay_thread_hyp(uint32_t) {
    time_passes();
    return static_cast<int32_t>(0x80008008u);  // (interrupts off: the alarm cannot be set, as the generated code had it)
}

// (the time points, libhw.h)
void lib_time_passes_hyp() { time_passes(); }

namespace {
int g_vsync_hidden = 0;  // (M19, Fades: Fast: lib_gs_vsync_hidden, gs_vsync.h)
}  // namespace

void lib_gs_vsync_hidden(bool hidden) { g_vsync_hidden += hidden ? 1 : -1; }

// orig: 0x0012c908
int32_t lib_gs_sync_v_hyp(int32_t) {
    time_passes();
    iop_vsync();
    ee_thread_vsync(EeVsyncFrame::Kicked, g_vsync_hidden <= 0);
    const uint32_t field = hw_vsync_field_flip();
    kernel_raise_intc(2);  // VBLANK start
    kernel_raise_intc(3);  // VBLANK end
    kernel_deliver_interrupts();
    return ee_read<int16_t>(0x001414d0u) == 1 ? static_cast<int32_t>(field) : 1;
}

}  // namespace rac3
