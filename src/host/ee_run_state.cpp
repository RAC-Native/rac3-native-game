// See ee_run_state.h.
#include <host/ee_run_state.h>

#include <game/common.h>
#include <runtime/kernel/ee_hw_observe.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/sif/sif_rpc.h>

#include <cstring>

namespace rac3::host {

void ee_run_save(EeRunState& s) {
    std::memcpy(s.xr, eer::g_xr, sizeof s.xr);
    s.vu0 = vu0::global();
    s.hw = hw_state_save();
    s.dma_silent = hw_dma_silent();
    s.kernel = kernel_state_save();
    s.sp = ee_stack_ptr();
    s.sa = eer::sa_reg();
    s.sif = sif_rpc_state_save();
    s.iop = iop_state_save();
}

void ee_run_restore(const EeRunState& s) {
    std::memcpy(eer::g_xr, s.xr, sizeof s.xr);
    vu0::global() = s.vu0;
    hw_state_restore(s.hw);
    hw_dma_silent_set(s.dma_silent);
    kernel_state_restore(s.kernel);
    ee_stack_ptr() = s.sp;
    eer::sa_reg() = s.sa;
    sif_rpc_state_restore(s.sif);
    iop_state_restore(s.iop);
}

void ee_run_undo(const std::vector<EeByteRun>& runs) {
    for (const EeByteRun& r : runs) {
        u8* p = r.addr >= 0x70000000u ? ee_get_scratchpad_base() + (r.addr - 0x70000000u) : ee_get_ram_base() + r.addr;
        std::memcpy(p, r.before.data(), r.before.size());
    }
}

}  // namespace rac3::host
