#include <game/lib/libhw.h>

#include <runtime/iop/iop_modules.h>
#include <runtime/kernel/ee_hw.h>

namespace rac3 {

// orig: 0x0012a950
void lib_reset_paths_hyp() {
    hw_write32(0x10003c10u, 1);  // VIF1_FBRST: reset
    hw_write32(0x10003c20u, 2);  // VIF1_ERR
    hw_write32(0x10003000u, 1);  // GIF_CTRL: reset
}

// orig: 0x0012a9f0
int32_t lib_sync_paths_hyp() { return 0; }

// orig: 0x00125090
void lib_kernel_store_hyp(uint32_t addr, uint32_t value) {
    if ((addr & 0xe0000000u) == 0xa0000000u && (addr & 0x1fff0000u) == 0x10000000u) hw_write32(addr & 0x1fffffffu, value);
    // (other kernel memory is the kernel's: not modelled)
}

// orig: 0x00124a80
void lib_kernel_patches_hyp() {}

// orig: 0x0038ce78
void lib_delay_hyp(int32_t) { iop_advance(); }

// orig: 0x0011fc78
int32_t lib_delay_thread_hyp(uint32_t) {
    iop_advance();
    return static_cast<int32_t>(0x80008008u);  // (interrupts off: the alarm cannot be set, as the generated code had it)
}

}  // namespace rac3
