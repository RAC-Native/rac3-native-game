// Batch 4: the libraries' start-up _InitSys 0x124b90 (the unit core_init) and the boot module's start, boot_init 0x3982e0 (the unit front_init, generated: docs/reversing/boot_sequence.md
// section 4), on the game unpacked by the loader and set up by the crt0 and main up to the front end.
// One case: the boot as the game runs it (the crt0 and main ported, then boot_init), the host's kernel, SIF and IOP the
// same on both sides (oracle_env.cpp's hooks). ORACLE_EXPLORE=1 runs the port alone, =2 the original alone.
#include "ovl_oracle.h"

#include <game/core/crt0.h>
#include <game/dispatch.h>
#include <game/front/front.h>
#include <game/loader/loader.h>
#include <runtime/kernel/ee_hw.h>
#include <runtime/kernel/ee_kernel.h>
#include <runtime/iop/iop_modules.h>
#include <runtime/sif/sif_rpc.h>
#include <game/port_stubs.h>

namespace rac3::oracle {

void batch_4() {
    if (g_only_batch != 0 && g_only_batch != 4) return;
    g_batch = 4;
    restore_baseline();
    hw_reset();
    kernel_reset();
    sif_rpc_reset();
    iop_modules_start();
    stub_unpack();
    // _InitSys 0x124b90 (the unit core_init), from the game as the loader leaves it and the crt0's kernel set-up
    kernel_syscall(60, 0x001dc8b0u, 0x01ffc000u, 0x4000, 0x0015c040u, 0x0013aff0u);
    kernel_syscall(61, 0x01ff8000u, 0x4000, 0, 0, 0);
    set_baseline_current();
    check("lib_init_sys", 0x00124b90, 1, Ret::None, []() { return Args{{}, {}}; },
          [](A) {
              lib_init_sys();
              return 0;
          });
    restore_baseline();
    kernel_reset();
    // the crt0 and main as the game runs them, up to the front end's entry (main's jalr 0x381280, a PORT_FRONTIER)
    dispatch_register(0x00381280u, [] { throw PortFrontier{0x00381280u}; }, 0);  // (the setup stops at the front end's entry)
    try {
        crt0_entry();
    } catch (const PortFrontier& f) {
        std::printf("the crt0 and main reach 0x%08x\n", f.addr);
    }
    dispatch_register(0x00381280u, boot_main, 0);
    sb(0x001d5bdcu, 1);  // (boot_main 0x381280 before its call of boot_init)
    if (const char* ex = std::getenv("ORACLE_EXPLORE"); ex != nullptr && std::atoi(ex) == 2) {  // the original, in the interpreter
        const OrigResult o = call_original(0x003982e0u, {});
        std::printf("the original boot_init: %s %s\n", o.ok ? "returned" : "stopped:", o.error.c_str());
        return;
    }
    if (std::getenv("ORACLE_EXPLORE") != nullptr) {
        boot_init();
        std::printf("boot_init returned\n");
        if (const char* f = std::getenv("ORACLE_EXPLORE_DUMP")) {  // the EE RAM after it
            std::FILE* o = std::fopen(f, "wb");
            if (o != nullptr) {
                std::fwrite(ee_get_ram_base(), 1, 32u << 20, o);
                std::fclose(o);
            }
        }
        return;
    }
    // the state at boot_main's call of boot_init: the baseline of the check
    set_baseline_current();
    check("boot_init", 0x003982e0, 1, Ret::None, []() { return Args{{}, {}}; },
          [](A) {
              boot_init();
              return 0;
          });
}

}  // namespace rac3::oracle
