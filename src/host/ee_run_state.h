// What a stretch of the game's code changes beside EE memory, saved and put back (the host runs ported code twice: the hand
// ports' check, src/host/port_check.h; the widened view's two draw frames, src/render/view_widen.h): the register exchange, VU0,
// the hardware registers, the kernel's state, the stack pointer, SA, the SIF clients, the IOP's reads in flight. EE memory itself
// is the journal's (runtime/kernel/ee_journal.h): ee_run_undo puts a journal's runs back. Host code (`// orig: (none)`).
#ifndef RAC3_HOST_EE_RUN_STATE_H
#define RAC3_HOST_EE_RUN_STATE_H

#include <game/lib/ee_regs.h>
#include <runtime/iop/iop_modules.h>
#include <runtime/kernel/ee_hw.h>
#include <runtime/kernel/ee_journal.h>
#include <runtime/kernel/ee_kernel.h>
#include <runtime/vu/vu0.h>

#include <cstdint>
#include <map>
#include <memory>
#include <vector>

namespace rac3::host {

struct EeRunState {
    eer::Q128 xr[32];
    vu0::Vu0 vu0;
    HwState hw;
    uint32_t dma_silent = 0;  // (ee_hw_observe.h hw_dma_silent)
    std::shared_ptr<KernelState> kernel;
    uint32_t sp = 0;
    uint64_t sa = 0;
    std::map<uint32_t, uint32_t> sif;
    std::shared_ptr<IopState> iop;
};
// orig: (none)
void ee_run_save(EeRunState& s);
// orig: (none)
void ee_run_restore(const EeRunState& s);
// orig: (none) the bytes a journal's runs changed, their values before written back (RAM and the scratchpad)
void ee_run_undo(const std::vector<EeByteRun>& runs);

}  // namespace rac3::host

#endif
