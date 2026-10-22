// The boot ELF's entry and its jump to the game (in a file of its own: the setup's rac3-unpack links the loader's
// unpacking only, not the game it jumps to).
#include <game/loader/loader.h>

#include <game/core/crt0.h>

#include <cstdio>

namespace rac3 {

// orig: 0x00800008
void loader_entry() {
    // (0x800008..0x800118: every GPR, FPR and fcsr cleared, sp = 0x1fff000, s8 = sp - 0x4000: the host's thread has its
    // own registers; the EE's float mode is set by the host, runtime/ee/ps2_fpu.h)
    const uint32_t v0 = stub_unpack();
    // jr v0 (0x800134): the game's own entry
    switch (v0) {
    case 0x0013ada8u:
        crt0_entry();
        break;
    default:
        std::fprintf(stderr, "[loader] unknown entry 0x%08x\n", v0);
        break;
    }
}

}  // namespace rac3
