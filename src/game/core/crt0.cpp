// The game's crt0 and main (docs/reversing/boot_sequence.md). The kernel's calls (SetupThread, SetupHeap, FlushCache)
// are host code (runtime/kernel/ee_kernel.h): the kernel is not part of the game.
#include <game/core/crt0.h>

#include <game/common.h>
#include <game/dispatch.h>
#include <game/level_map.h>
#include <game/front/front.h>
#include <game/level/level.h>
#include <game/lib/libkernel.h>
#include <game/lib/libc.h>
#include <game/port_stubs.h>
#include <runtime/kernel/ee_kernel.h>

namespace rac3 {

namespace {
[[maybe_unused]] const bool registered = [] {
    dispatch_register(0x0012a940u, lib_init);
    dispatch_register(0x0012a948u, lib_fini);
    dispatch_register(0x00381280u, boot_main, 0);  // (main's first jalr: the front end, in the boot module)
    dispatch_register(0x003ee988u, level1_main, 1);  // (level 1's entry, which load_overlay returns)
    return true;
}();
}  // namespace

// orig: 0x0012a940
void lib_init() {}

// orig: 0x0012a948
void lib_fini() {}

// orig: 0x00116fd0
int32_t lib_atexit(uint32_t fn) {
    const uint32_t s0 = 0x0013d770u;  // the C library's reentrancy pointer
    uint32_t v0 = lw(s0);
    uint32_t a2 = lw(v0 + 0x148);
    if (a2 == 0) {  // the first list: the static one at +0x14c
        a2 = v0 + 0x14c;
        sw(v0 + 0x148, a2);
    }
    uint32_t v1 = a2 + 4;
    if (!(static_cast<int32_t>(lw(a2 + 4)) < 0x20)) {  // full (32 functions): a new list block, first in the chain
        a2 = TODO_PORT(0x001194e8, "malloc_hyp");  // (malloc(0x88))
        if (a2 == 0) return -1;
        v1 = lw(s0);
        sw(a2 + 4, 0);
        sw(a2, lw(v1 + 0x148));
        sw(v1 + 0x148, a2);
        v1 = a2 + 4;
    }
    const uint32_t n = lw(v1);
    sw(v1, n + 1);
    sw(a2 + (n << 2) + 8, fn);
    return 0;
}

// orig: 0x00126020
void lib_do_global_ctors() {
    const uint32_t list = 0x001d48c8u;  // a count (or -1: count the entries), then the constructors
    int32_t a1 = static_cast<int32_t>(lw(list));
    if (a1 == -1) {
        a1 = 0;
        if (lw(list + 4) != 0) {
            a1 = 1;
            while (lw(list + static_cast<uint32_t>(a1 + 1) * 4) != 0) a1 += 1;
        }
    }
    for (int32_t s1 = a1; s1 != 0; --s1) dispatch_call(lw(list + static_cast<uint32_t>(s1) * 4));
}

// orig: 0x001260d0
void lib_main_init() {
    if (lw(0x0015a0c8u) != 0) return;
    sw(0x0015a0c8u, 1);
    lib_do_global_ctors();
}

// orig: 0x0013b208
void parse_bopt(uint32_t a0) {
    const uint32_t buf = ee_stack_alloc(0x10);  // (the 8 bytes on its stack; fewer than 16 digits leave the rest as they were)
    uint32_t a3 = buf;
    auto hex = [](uint32_t c) -> int32_t {
        if (c - 0x30u < 10u) return static_cast<int32_t>(c) - 0x30;
        if (c - 0x41u < 6u) return static_cast<int32_t>(c) - 0x37;
        return -1;
    };
    for (uint32_t v1 = lbu(a0); v1 != 0;) {
        const int32_t a1 = hex(v1);
        const int32_t a2 = hex(lbu(a0 + 1));
        a0 += 2;
        v1 = lbu(a0);
        sb(a3, static_cast<uint32_t>((a1 << 4) + a2));
        a3 += 1;
    }
    const uint64_t v0 = ld(buf);
    // each field: (v0 << k) >> 32 (dsll, dsra32), masked
    auto field = [v0](int k) { return static_cast<uint32_t>(static_cast<int64_t>(v0 << k) >> 32); };
    sw(0x001d5520u, field(31) & 1);        // bit 1
    sb(0x00143a07u, field(7) & 7);         // bits 25..27: the language (docs/reversing/languages.md)
    sb(0x001439fdu, lw(buf) & 1);          // bit 0
    sw(0x00143958u, field(30) & 1);        // bit 2
    sw(0x0014395cu, field(29) & 0x7ff);    // bits 3..13
    sw(0x00143960u, field(18) & 0x7ff);    // bits 14..24
    sw(0x001d4d08u, lhu(buf + 4));
    sw(0x001d4d0cu, lhu(buf + 6));
    ee_stack_free(0x10);
}

// orig: 0x0013aff8
uint32_t load_overlay() {
    const uint32_t file = lw(0x001d4b50u);
    uint32_t rec = lw(file) + file;  // t0
    uint32_t entry = 0;              // t1
    for (;;) {
        const uint32_t data = rec + 0x10, dest = lw(rec), size = lw(rec + 4);
        if (entry == 0) entry = lw(rec + 0xc);
        else if (entry != lw(rec + 0xc)) return entry;
        if ((size & 7) == 0 && (data & 7) == 0 && (dest & 7) == 0) {
            for (uint32_t s = data, d = dest; d != dest + size; s += 8, d += 8) ee_write<uint64_t>(d, ee_read<uint64_t>(s));
        } else {
            for (uint32_t s = data, d = dest; d != dest + size; s += 4, d += 4) sw(d, lw(s));
        }
        rec = data + size;
    }
}

// orig: 0x0013b330
int32_t game_main(int32_t argc, uint32_t argv) {
    lib_main_init();
    sb(GP - 0x7393, 0);  // 0x1d551d: the boot options recognised
    // the arguments: "BOPT=<hex>" (the boot options) and "gooey", each counted in 0x1d551d
    for (int32_t s1 = argc; s1 > 0; --s1, argv += 4) {
        if (libc_strncmp(lw(argv), 0x001d4d90u, 5) == 0) {  // "BOPT="
            parse_bopt(lw(argv) + 5);
        } else if (libc_strcmp(lw(argv), 0x001d4d98u) != 0) {  // not "gooey"
            continue;
        }
        sb(GP - 0x7393, lbu(GP - 0x7393) + 1);
    }
    // forever: the front end (0x381280) or a level's code, then the next one loaded by load_overlay 0x13aff8
    for (uint32_t s0 = 0x00381280u;;) {
        // (the host: the code now in EE memory, for the indirect calls: the boot module's entry, the front end's
        // read back for the title, else the level 0x1d545c's)
        dispatch_set_overlay(s0 == 0x00381280u ? 0 : s0 == 0x0037d200u ? kFrontAgain : static_cast<int>(lw(0x001d545cu)));
        dispatch_call_ported(s0);
        s0 = load_overlay();
        sys_flush_cache(0, 0, 0, 0, 0);
        sys_flush_cache(2, 0, 0, 0, 0);
    }
}

// orig: 0x0013ada8
void crt0_entry() {
    // (0x13ada8..0x13aeb8: every register and fcsr cleared: the host's thread has its own; the EE's float mode is set
    // by the host, runtime/ee/ps2_fpu.h)
    // the bss 0x152400..0x1d4d70: bytes up to a 16-byte boundary, quadwords, bytes
    uint32_t v0 = 0x00152400u;
    const uint32_t v1 = 0x001d4d70u;
    while ((v0 & 0xf) != 0) {
        sb(v0, 0);
        v0 += 1;
    }
    for (const uint32_t a0 = v1 & 0xfffffff0u; v0 != a0; v0 += 0x10) {  // sq zero
        sd(v0, 0);
        sd(v0 + 8, 0);
    }
    while (v0 != v1) {
        sb(v0, 0);
        v0 += 1;
    }
    // SetupThread (gp, the stack 0x1ffc000 / 0x4000, the arguments' block 0x15c040, the root 0x13aff0); sp = its result
    kernel_syscall(60, GP, 0x01ffc000u, 0x4000, 0x0015c040u, 0x0013aff0u);
    kernel_syscall(61, 0x01ff8000u, 0x4000, 0, 0, 0);  // SetupHeap
    lib_init_sys();
    sys_flush_cache(0, 0, 0, 0, 0);
    lib_init();             // (jalr 0x12a940, the address non-zero)
    lib_atexit(0x0012a948u);
    // ei: the host models no interrupts
    const int32_t r = game_main(static_cast<int32_t>(lw(0x0015c040u)), 0x0015c044u);
    TODO_PORT(0x00118670, "exit_hyp")(r);
}

}  // namespace rac3
