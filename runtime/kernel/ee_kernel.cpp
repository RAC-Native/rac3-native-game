#include <runtime/kernel/ee_kernel.h>

#include <runtime/kernel/disc.h>
#include <runtime/kernel/ee_callback.h>
#include <runtime/kernel/ee_hw.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/sif/sif_rpc.h>

#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>

namespace rac3 {

struct KernelState {
    struct Sema {
        int32_t count = 0, max = 0, init = 0;
        uint32_t attr = 0, option = 0;
        bool live = false;
    };
    struct Thread {
        uint32_t entry = 0, stack = 0, stack_size = 0, gp = 0, attr = 0, option = 0;
        int32_t priority = 0;
        bool started = false, live = false;
        uint32_t arg = 0;
    };
    struct Handler {
        int32_t cause = 0;
        uint32_t fn = 0, arg = 0;
        bool live = false;
    };
    std::vector<Sema> semas;          // id = index + 1
    std::vector<Thread> threads;      // id = index + 2 (1 is the main thread)
    std::vector<Handler> intc, dmac;  // id = index + 1
    uint32_t intc_mask = 0, dmac_mask = 0;
    uint32_t heap_start = 0, heap_size = 0;
    uint32_t gs_imr = 0x7f00;
    int32_t crt_interlace = 0, crt_mode = 0, crt_field = 0;
    std::map<uint32_t, uint32_t> sif_regs;
    uint32_t pending_intc = 0, pending_dmac = 0;  // the interrupts raised, not delivered yet (a bit per cause / channel)
    bool delivering = false;
    bool osd_set = false;  // SetOsdConfigParam's word, once the game has set it (before: the host's, kernel_set_osd)
    uint32_t osd_param = 0;
};

namespace {
KernelState g_k;
std::vector<std::string> g_extra_args;
int g_osd_language = 1, g_osd_screen = 0;

void log_once(int32_t n, const char* what) {
    static std::set<std::pair<int32_t, std::string>> seen;
    if (seen.insert({n, what}).second) std::fprintf(stderr, "[kernel] syscall %d: %s\n", n, what);
}

int32_t create_sema(uint32_t p) {
    KernelState::Sema s;
    s.max = ee_read<int32_t>(p + 4);
    s.init = ee_read<int32_t>(p + 8);
    s.count = s.init;
    s.attr = ee_read<uint32_t>(p + 0x10);
    s.option = ee_read<uint32_t>(p + 0x14);
    s.live = true;
    g_k.semas.push_back(s);
    return static_cast<int32_t>(g_k.semas.size());
}

KernelState::Sema* sema(uint32_t id) {
    if (id == 0 || id > g_k.semas.size() || !g_k.semas[id - 1].live) return nullptr;
    return &g_k.semas[id - 1];
}

int32_t add_handler(std::vector<KernelState::Handler>& v, uint32_t cause, uint32_t fn, uint32_t arg) {
    v.push_back({static_cast<int32_t>(cause), fn, arg, true});
    return static_cast<int32_t>(v.size());
}
}  // namespace

void kernel_raise_dmac(int channel) { g_k.pending_dmac |= 1u << (channel & 31); }
uint32_t kernel_dmac_mask() { return g_k.dmac_mask; }

void kernel_raise_intc(int cause) { g_k.pending_intc |= 1u << (cause & 31); }

void kernel_deliver_interrupts() {
    if (g_k.delivering) return;  // (a handler that lets time pass: no nesting)
    g_k.delivering = true;
    auto run = [](std::vector<KernelState::Handler>& hs, uint32_t& pending, uint32_t mask) {
        for (int c = 0; c < 32; ++c) {
            const uint32_t b = 1u << c;
            if ((pending & b) == 0 || (mask & b) == 0) continue;
            pending &= ~b;
            for (size_t i = 0; i < hs.size(); ++i) {  // (a copy of each: a handler may add or remove handlers)
                const KernelState::Handler h = hs[i];
                if (!h.live || h.cause != c) continue;
                static const bool log = std::getenv("RAC3_KERNEL_LOG") != nullptr && std::getenv("RAC3_KERNEL_LOG")[0] == '2';
                if (log) std::fprintf(stderr, "[kernel] interrupt %d: handler 0x%08x\n", c, h.fn);
                ee_call_back(h.fn, static_cast<uint32_t>(c), h.arg);
            }
        }
    };
    run(g_k.intc, g_k.pending_intc, g_k.intc_mask);
    run(g_k.dmac, g_k.pending_dmac, g_k.dmac_mask);
    g_k.delivering = false;
}

void kernel_set_boot_args(std::vector<std::string> args) { g_extra_args = std::move(args); }

void kernel_set_osd(int language, int screen_type) {
    g_osd_language = language;
    g_osd_screen = screen_type;
}

uint32_t kernel_setup_thread(uint32_t /*gp*/, uint32_t stack, uint32_t stack_size, uint32_t args, uint32_t /*root*/) {
    if (args != 0) {
        std::vector<std::string> argv{"cdrom0:\\" + disc_boot_elf() + ";1"};
        argv.insert(argv.end(), g_extra_args.begin(), g_extra_args.end());
        if (argv.size() > 16) argv.resize(16);
        uint32_t text = args + 4 + 16 * 4;  // the strings, after argc and argv[16]
        const uint32_t text_end = text + 256;
        uint32_t argc = 0;
        for (const std::string& a : argv) {
            if (text + a.size() + 1 > text_end) break;
            ee_write<uint32_t>(args + 4 + 4 * argc, text);
            for (char c : a) ee_write<uint8_t>(text++, static_cast<uint8_t>(c));
            ee_write<uint8_t>(text++, 0);
            ++argc;
        }
        ee_write<uint32_t>(args, argc);
    }
    return stack + stack_size;
}

uint32_t kernel_setup_heap(uint32_t heap, uint32_t heap_size) {
    g_k.heap_start = heap;
    g_k.heap_size = heap_size;
    return heap;
}

void kernel_flush_cache(int32_t /*mode*/) {}

int32_t kernel_syscall(int32_t n, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) {
    switch (n) {
    case 2:  // SetGsCrt(interlace, mode, field)
        g_k.crt_interlace = static_cast<int32_t>(a0);
        g_k.crt_mode = static_cast<int32_t>(a1);
        g_k.crt_field = static_cast<int32_t>(a2);
        return 0;
    case 16:  // AddIntcHandler(cause, handler, next, arg)
        if (std::getenv("RAC3_KERNEL_LOG") != nullptr) std::fprintf(stderr, "[kernel] AddIntcHandler cause %u: 0x%08x arg 0x%08x\n", a0, a1, a3);
        return add_handler(g_k.intc, a0, a1, a3);
    case 17:  // RemoveIntcHandler(cause, id)
        if (a1 != 0 && a1 <= g_k.intc.size()) g_k.intc[a1 - 1].live = false;
        return 0;
    case 18:  // AddDmacHandler(channel, handler, next, arg)
        if (std::getenv("RAC3_KERNEL_LOG") != nullptr) std::fprintf(stderr, "[kernel] AddDmacHandler channel %u: 0x%08x arg 0x%08x\n", a0, a1, a3);
        return add_handler(g_k.dmac, a0, a1, a3);
    case 19:
        if (a1 != 0 && a1 <= g_k.dmac.size()) g_k.dmac[a1 - 1].live = false;
        return 0;
    case 20: case -26: {  // EnableIntc(cause): 1 if it changed
        if (std::getenv("RAC3_KERNEL_LOG") != nullptr) std::fprintf(stderr, "[kernel] EnableIntc %u\n", a0);
        const uint32_t b = 1u << (a0 & 31), was = g_k.intc_mask & b;
        g_k.intc_mask |= b;
        return was ? 0 : 1;
    }
    case 21: case -27: {  // DisableIntc
        const uint32_t b = 1u << (a0 & 31), was = g_k.intc_mask & b;
        g_k.intc_mask &= ~b;
        return was ? 1 : 0;
    }
    case 22: case -28: {  // EnableDmac
        if (std::getenv("RAC3_KERNEL_LOG") != nullptr) std::fprintf(stderr, "[kernel] EnableDmac %u\n", a0);
        const uint32_t b = 1u << (a0 & 31), was = g_k.dmac_mask & b;
        g_k.dmac_mask |= b;
        return was ? 0 : 1;
    }
    case 23: case -29: {  // DisableDmac
        const uint32_t b = 1u << (a0 & 31), was = g_k.dmac_mask & b;
        g_k.dmac_mask &= ~b;
        return was ? 1 : 0;
    }
    case 32: {  // CreateThread(param): recorded, never run by the kernel here
        KernelState::Thread t;
        // the thread's parameters: status, entry, stack, stack size, gp, initial priority, current priority, attr, option
        t.entry = ee_read<uint32_t>(a0 + 4);
        t.stack = ee_read<uint32_t>(a0 + 8);
        t.stack_size = ee_read<uint32_t>(a0 + 0xc);
        t.gp = ee_read<uint32_t>(a0 + 0x10);
        t.priority = ee_read<int32_t>(a0 + 0x14);
        t.attr = ee_read<uint32_t>(a0 + 0x1c);
        t.option = ee_read<uint32_t>(a0 + 0x20);
        t.live = true;
        g_k.threads.push_back(t);
        if (std::getenv("RAC3_KERNEL_LOG") != nullptr)
            std::fprintf(stderr, "[kernel] CreateThread %zu: entry 0x%08x stack 0x%08x size 0x%x gp 0x%08x priority %d\n",
                         g_k.threads.size() + 1, t.entry, t.stack, t.stack_size, t.gp, t.priority);
        return static_cast<int32_t>(g_k.threads.size() + 1);
    }
    case 33: case 36: case 37: case -38:  // DeleteThread, ExitDeleteThread, TerminateThread
        if (a0 >= 2 && a0 - 2 < g_k.threads.size()) g_k.threads[a0 - 2].live = n == 37 || n == -38;
        return static_cast<int32_t>(a0);
    case 34:  // StartThread(id, arg)
        if (a0 >= 2 && a0 - 2 < g_k.threads.size()) {
            g_k.threads[a0 - 2].started = true;
            g_k.threads[a0 - 2].arg = a1;
            log_once(n, "StartThread: a thread of the game's libraries, not run by the host");
        }
        return static_cast<int32_t>(a0);
    case 41: case -42: {  // ChangeThreadPriority(id, priority): the old priority
        if (a0 >= 2 && a0 - 2 < g_k.threads.size()) {
            const int32_t old = g_k.threads[a0 - 2].priority;
            g_k.threads[a0 - 2].priority = static_cast<int32_t>(a1);
            return old;
        }
        return 0;
    }
    case 47:  // GetThreadId: the main thread
        return 1;
    case 60:
        return static_cast<int32_t>(kernel_setup_thread(a0, a1, a2, a3, t0));
    case 61:
        return static_cast<int32_t>(kernel_setup_heap(a0, a1));
    case 62:  // EndOfHeap
        return static_cast<int32_t>(g_k.heap_start + g_k.heap_size);
    case 64: {  // CreateSema(param)
        const int32_t id = create_sema(a0);
        if (std::getenv("RAC3_KERNEL_LOG") != nullptr)
            std::fprintf(stderr, "[kernel] CreateSema %d: count %d max %d\n", id, g_k.semas.back().count, g_k.semas.back().max);
        return id;
    }
    case 65:  // DeleteSema
        if (auto* s = sema(a0)) {
            s->live = false;
            return static_cast<int32_t>(a0);
        }
        return -1;
    case 66: case -67:  // SignalSema
        if (auto* s = sema(a0)) {
            if (s->count < s->max || s->max <= 0) s->count += 1;
            return static_cast<int32_t>(a0);
        }
        return -1;
    case 68:  // WaitSema
        if (auto* s = sema(a0)) {
            if (s->count > 0) s->count -= 1;
            else log_once(n, "WaitSema on a semaphore at 0: it would block (one thread on the host): returns");
            return static_cast<int32_t>(a0);
        }
        return -1;
    case 69: case -70:  // PollSema
        if (auto* s = sema(a0)) {
            if (s->count > 0) {
                s->count -= 1;
                return static_cast<int32_t>(a0);
            }
        }
        return -1;
    case 71: case -72:  // ReferSemaStatus(id, info)
        if (auto* s = sema(a0)) {
            ee_write<int32_t>(a1, s->count);
            ee_write<int32_t>(a1 + 4, s->max);
            ee_write<int32_t>(a1 + 8, s->init);
            ee_write<int32_t>(a1 + 0xc, 0);
            ee_write<uint32_t>(a1 + 0x10, s->attr);
            ee_write<uint32_t>(a1 + 0x14, s->option);
            return static_cast<int32_t>(a0);
        }
        return -1;
    // (The BIOS's handlers below: the kernel in a PCSX2 save state of the game, its syscall table at 0x80014e80.)
    case 74:  // SetOsdConfigParam(config): the word kept whole (the BIOS's 0x8000d558, field by field: all 32 bits); v0 its
        // upper half. libkernel's 0x124c50 sets the version field, reads it back and restores the word: kept, the kernel is
        // no old one, and 0x124cb8 installs no OSD patch (before: read back 0, the patch's syscalls made, doing nothing)
        g_k.osd_param = ee_read<uint32_t>(a0);
        g_k.osd_set = true;
        return static_cast<int32_t>(g_k.osd_param >> 16);
    case 75: {  // GetOsdConfigParam(config): spdif:1, screen type:2, video output:1, japanese:1, ps1drv:8, version:3, language:5
        // (the word SetOsdConfigParam kept, else the host's; v0 its upper half, as the BIOS's 0x8000d4a8: no caller reads it)
        const uint32_t v = g_k.osd_set ? g_k.osd_param
                                       : (static_cast<uint32_t>(g_osd_screen & 3) << 1) | (static_cast<uint32_t>(g_osd_language & 0x1f) << 16);
        ee_write<uint32_t>(a0, v);
        return static_cast<int32_t>(v >> 16);
    }
    case 100:
        kernel_flush_cache(static_cast<int32_t>(a0));
        return 0;
    case 112: case -112:  // GsGetIMR
        return static_cast<int32_t>(g_k.gs_imr);
    case 113: case -113: {  // GsPutIMR
        g_k.gs_imr = a0;
        return 0;
    }
    case 121:  // SifSetReg(reg, value)
        g_k.sif_regs[a0] = a1;
        return 0;
    case 122:  // SifGetReg(reg)
        // SMFLAG, the IOP's: booted, its SIF and its command layer up, as the IOP sets them at its start. The EE clears bits
        // there before an IOP reboot (sceSifRebootIop 0x124308) and waits for the IOP to set them again (sceSifSyncIop
        // 0x1242b8): the host's IOP reboots at once, so they read set
        if (a0 == 4) return 0x00070000;
        // SIF_SYSREG_RPCINIT: the RPC layer's handshake with the IOP (sceSifInitRpc 0x121fe8 sends command 0x80000002
        // and waits for the IOP's answer when it reads 0) taken as done: the host's IOP has no command layer to answer it.
        // *Hypothesis*: the EE's state after a real handshake differs only in what the answer's handler writes; to check
        // on a PCSX2 dump.
        // (also after an IOP reboot, which clears it: the host's IOP's RPC layer is up at once)
        if (a0 == 0x80000002u) return 1;
        return static_cast<int32_t>(g_k.sif_regs.count(a0) != 0 ? g_k.sif_regs[a0] : 0u);
    case 119: case -119:  // SifSetDma(transfers, count): into the host's IOP RAM, at once
        return static_cast<int32_t>(sif_set_dma(a0, static_cast<int32_t>(a1)));
    case 118: case -118:  // SifDmaStat: complete
        return -1;
    case 120: case -120:  // SifSetDChain: the EE's SIF0 receive channel set up; the host's IOP answers through host code
        return 0;
    case 107:  // SifStopDma: the BIOS's (0x80006380) stops SIF0 (D5_CHCR = 0, D5_QWC = 0) and returns D5_QWC read back
        // (sceSifRebootIop 0x124138 calls it before the reboot; the host's SIF0 transfers are complete at once)
        hw_write32(0x1000c000u, 0);
        hw_write32(0x1000c020u, 0);
        return static_cast<int32_t>(hw_read32(0x1000c020u));
    // 90, 91, 116: the SCE libkernel's kernel patches at its start (0x124488 the TLB calls 0x54..0x59, 0x124fb8 the alarms
    // 0xfc..0xff, 0x124cb8 the OSD config calls when 0x124c50 finds an old kernel): SetSyscall(0x5a, a user copy routine),
    // syscall 90 to copy the patch's code into the kernel's memory, SetSyscall(0x5b, the patch), syscall 91 (the patch's
    // entry lookup) for each call's handler, SetSyscall for each. 90 and 91 are then the game's own code, not the BIOS's; the
    // host's kernel has no handler table nor kernel code to patch (the patched calls are host code), so they do nothing and
    // return 0. 91's results go to SetSyscall, and one (91 of 3) to 0x13e020, read only by the LoadExecPS2 / ExecPS2
    // wrappers 0x124db8 / 0x124ed8 (leaving the game for another ELF, which the host does not do).
    case 90: case 91: case 116:
        return 0;
    case 124:  // Deci2Call (the debugger's DECI2, libkernel's tty 0x1204c0 / kputs 0x120010): no handler in the retail BIOS
        // (its table entry the undefined syscall's, 0x80001564: kprintf "# Syscall: undefined (%d)", whose vprintf
        // returns its loop's last byte, the format's NUL): v0 0. The tty takes 0 (not negative) as its socket.
        return 0;
    case 127:  // GetMemorySize
        return 0x02000000;
    case 128: {  // _GetGsDxDyOffset(mode, &dx, &dy, &dw, &dh)
        // The BIOS's (SCPH-30004R v6's kernel, its handler 0x8000ce08, read from a PCSX2 save state's kernel memory): with the
        // GS's CSR REV ((CSR >> 16) & 0xff) 0x19, dx = -4 for the modes its table 0x80015ec0 (modes 2..0x73) marks, else 0;
        // dy, dw, dh always 0; v0 left 0x19 (the caller, sceGsSetDefDispEnv 0x12c138, ignores it). The host's CSR reads REV
        // 0 (ee_hw.cpp), so dx is 0 too. The game calls it from sceGsSetDefDispEnv for a mode other than NTSC / PAL (its
        // 480p mode 0x50, `0x1d5520` set: level 1's 0x411d38) when the ROM's date (rom0:ROMVER, 0x12c088) is past
        // 2001-06-08; a mode it takes no offsets for, or an older ROM, gets the four zeroed by the caller itself. Before, it
        // returned without writing them: DISPLAY's DX / DY took the stack's leftovers.
        constexpr uint32_t kGsRev = 0;  // (the host's CSR: REV 0)
        static const uint8_t kMinus4[] = {0x02, 0x03, 0x1a, 0x1b, 0x1c, 0x1d, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e,
                                          0x3b, 0x3c, 0x3d, 0x3e, 0x4a, 0x4b, 0x50, 0x51, 0x52, 0x72, 0x73};
        int32_t dx = 0;
        if (kGsRev == 0x19)
            for (uint8_t m : kMinus4) dx = static_cast<uint32_t>(m) == a0 ? -4 : dx;
        ee_write<int32_t>(a1, dx);
        ee_write<int32_t>(a2, 0);
        ee_write<int32_t>(a3, 0);
        ee_write<int32_t>(t0, 0);
        return 0x19;
    }
    default:
        log_once(n, "not modelled (returns 0)");
        return 0;
    }
}

std::shared_ptr<KernelState> kernel_state_save() { return std::make_shared<KernelState>(g_k); }

void kernel_state_restore(const std::shared_ptr<KernelState>& s) { g_k = s ? *s : KernelState{}; }

void kernel_reset() { g_k = KernelState{}; }

}  // namespace rac3
