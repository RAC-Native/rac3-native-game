#include "oracle_env.h"

#include <game/lib/libhw.h>
#include <game/lib/libmc.h>
#include <game/lib/libpad.h>
#include <game/lib/libkernel.h>
#include <runtime/kernel/ee_hw.h>
#include <runtime/kernel/ee_callback.h>
#include <runtime/kernel/ee_kernel.h>
#include <runtime/iop/iop_modules.h>
#include <runtime/sif/sif_rpc.h>

#include <runtime/kernel/disc.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <unordered_set>

namespace rac3::oracle {

bool setup_boot() {
    if (disc_boot_elf() != kReferenceBootElf || !std::filesystem::exists(disc_boot_elf_path())) {
        std::printf("SKIP: game data missing (./setup.sh with the NTSC-U disc: the oracle runs on it only)\n");
        return false;
    }
    init_memory();  // the boot ELF, as the PS2's kernel loads it
    return true;
}

std::string dump_dir() {
    const char* d = std::getenv("RAC3_ORACLE_DUMPS");
    return d != nullptr && *d != 0 ? std::string(d) : std::string("assets/dumps/oracle");
}

std::string dump_path(const std::string& rel) { return dump_dir() + "/" + rel; }

// ORACLE_BAD_MAX: how many failing cases are described (default 2)
static const int bad_max = std::getenv("ORACLE_BAD_MAX") != nullptr ? std::atoi(std::getenv("ORACLE_BAD_MAX")) : 2;
std::vector<uint32_t> g_ignored_words;
std::vector<uint32_t> g_extra_noop_hooks;
bool g_ignore_lone_w_lanes = false;
std::vector<std::pair<uint32_t, std::function<void(EeCpu&)>>> g_extra_hooks;
std::function<void(EeInterpreter&)> g_pre_call;
static bool g_vu_contact_reset = false;
void oracle_vu_contact_reset() { g_vu_contact_reset = true; }

std::unordered_set<uint32_t> g_ee_cover;  // ORACLE_COVER_EE=<end address>: the pcs the original ran (printed by check_fn)
OrigResult call_original(uint32_t addr, const std::vector<uint32_t>& args, const std::vector<float>& fargs) {
    static EeInterpreter ee;
    static bool hooked = false;
    if (!hooked) {  // the hooks every check needs (the kernel's calls, the vsync wait...): RAC3's, as they are found
        // the kernel's calls: the wrappers of libkernel run the host's kernel, as the port's do (src/game/lib/libkernel.h)
        size_t nw = 0;
        const KernelWrapper* kw = libkernel_wrappers(&nw);
        for (size_t k = 0; k < nw; ++k) {
            const int32_t sc = kw[k].syscall;
            ee.set_hook(kw[k].addr, [sc](EeCpu& c) { c.set32(2, kernel_syscall(sc, c.r32(4), c.r32(5), c.r32(6), c.r32(7), c.r32(8))); });
        }
        // the SIF calls that talk to the IOP: the host's IOP, as the port's (src/game/lib/libsif.h); sceSifCallRpc's ninth
        // argument is at the caller's sp
        ee.set_hook(0x00122630u, [](EeCpu& c) { c.set32(2, sif_bind_rpc(c.r32(4), c.r32(5), c.r32(6))); });
        ee.set_hook(0x00122810u, [](EeCpu& c) {
            c.set32(2, sif_call_rpc(c.r32(4), c.r32(5), c.r32(6), c.r32(7), c.r32(8), c.r32(9), c.r32(10), c.r32(11),
                                    ee_read<uint32_t>(c.r32(29))));
        });
        ee.set_hook(0x00122a10u, [](EeCpu& c) { c.set32(2, sif_check_stat_rpc(c.r32(4))); });
        // the libraries' hardware routines: the same host code as the port's (src/game/lib/libhw.h)
        ee.set_hook(0x0012a950u, [](EeCpu&) { lib_reset_paths_hyp(); });
        ee.set_hook(0x0012a9f0u, [](EeCpu& c) { c.set32(2, lib_sync_paths_hyp()); });
        ee.set_hook(0x00125090u, [](EeCpu& c) { lib_kernel_store_hyp(c.r32(4), c.r32(5)); });
        ee.set_hook(0x00124a80u, [](EeCpu&) { lib_kernel_patches_hyp(); });
        ee.set_hook(0x0038ce78u, [](EeCpu& c) { lib_delay_hyp(static_cast<int32_t>(c.r32(4))); });
        ee.set_hook(0x0011fc78u, [](EeCpu& c) { c.set32(2, lib_delay_thread_hyp(c.r32(4))); });
        ee.set_probe(0x0013ce68u, [](EeCpu&) { lib_time_passes_hyp(); });  // (the time points, libhw.h)
        ee.set_hook(0x0012c908u, [](EeCpu& c) { c.set32(2, lib_gs_sync_v_hyp(static_cast<int32_t>(c.r32(4)))); });
        // libpad / libmtap: the host's pad, as the port's (src/game/lib/libpad.h)
        auto s32 = [](EeCpu& c, int r) { return static_cast<int32_t>(c.r32(r)); };
        ee.set_hook(0x0012ea38u, [](EeCpu& c) { c.set32(2, mtap_init()); });
        ee.set_hook(0x0012eb40u, [s32](EeCpu& c) { c.set32(2, mtap_port_open(s32(c, 4))); });
        ee.set_hook(0x0012ebb8u, [s32](EeCpu& c) { c.set32(2, mtap_get_connection(s32(c, 4))); });
        ee.set_hook(0x0012ec90u, [s32](EeCpu& c) { c.set32(2, pad_init(s32(c, 4))); });
        ee.set_hook(0x0012f0b8u, [s32](EeCpu& c) { c.set32(2, pad_port_open(s32(c, 4), s32(c, 5), c.r32(6))); });
        ee.set_hook(0x0012f470u, [s32](EeCpu& c) { c.set32(2, pad_get_state(s32(c, 4), s32(c, 5))); });
        ee.set_hook(0x0012f5a8u, [s32](EeCpu& c) { c.set32(2, pad_get_req_state(s32(c, 4), s32(c, 5))); });
        ee.set_hook(0x0012f728u, [s32](EeCpu& c) { c.set32(2, pad_info_mode(s32(c, 4), s32(c, 5), s32(c, 6), s32(c, 7))); });
        ee.set_hook(0x0012f860u, [s32](EeCpu& c) { c.set32(2, pad_set_main_mode(s32(c, 4), s32(c, 5), s32(c, 6), s32(c, 7))); });
        ee.set_hook(0x0012f608u, [s32](EeCpu& c) { c.set32(2, pad_info_act(s32(c, 4), s32(c, 5), s32(c, 6), s32(c, 7))); });
        ee.set_hook(0x0012f9e0u, [s32](EeCpu& c) { c.set32(2, pad_set_act_align(s32(c, 4), s32(c, 5), c.r32(6))); });
        ee.set_hook(0x0012fc18u, [s32](EeCpu& c) { c.set32(2, pad_info_press_mode(s32(c, 4), s32(c, 5))); });
        ee.set_hook(0x0012fc78u, [s32](EeCpu& c) { c.set32(2, pad_enter_press_mode(s32(c, 4), s32(c, 5))); });
        ee.set_hook(0x0012f3f8u, [s32](EeCpu& c) { c.set32(2, pad_read(s32(c, 4), s32(c, 5), c.r32(6))); });
        ee.set_hook(0x0012f918u, [s32](EeCpu& c) { c.set32(2, pad_set_act_direct(s32(c, 4), s32(c, 5), c.r32(6))); });
        // libmc: the host's virtual card, as the port's (src/game/lib/libmc.h)
        auto i = [](EeCpu& c, int r) { return static_cast<int32_t>(c.r32(r)); };
        ee.set_hook(0x0012da60u, [](EeCpu& c) { c.set32(2, mc_init()); });
        ee.set_hook(0x0012e400u, [i](EeCpu& c) { c.set32(2, mc_get_info(i(c, 4), i(c, 5), c.r32(6), c.r32(7), c.r32(8))); });
        ee.set_hook(0x0012dca0u, [i](EeCpu& c) { c.set32(2, mc_open(i(c, 4), i(c, 5), c.r32(6), i(c, 7))); });
        ee.set_hook(0x0012ddc8u, [i](EeCpu& c) { c.set32(2, mc_mkdir(i(c, 4), i(c, 5), c.r32(6))); });
        ee.set_hook(0x0012de00u, [i](EeCpu& c) { c.set32(2, mc_close(i(c, 4))); });
        ee.set_hook(0x0012dec0u, [i](EeCpu& c) { c.set32(2, mc_seek(i(c, 4), i(c, 5), i(c, 6))); });
        ee.set_hook(0x0012e050u, [i](EeCpu& c) { c.set32(2, mc_read(i(c, 4), c.r32(5), i(c, 6))); });
        ee.set_hook(0x0012e168u, [i](EeCpu& c) { c.set32(2, mc_write(i(c, 4), c.r32(5), i(c, 6))); });
        ee.set_hook(0x0012e580u, [i](EeCpu& c) { c.set32(2, mc_get_dir(i(c, 4), i(c, 5), c.r32(6), i(c, 7), i(c, 8), c.r32(9))); });
        ee.set_hook(0x0012e6d8u, [i](EeCpu& c) { c.set32(2, mc_format(i(c, 4), i(c, 5))); });
        ee.set_hook(0x0012e7a8u, [i](EeCpu& c) { c.set32(2, mc_delete(i(c, 4), i(c, 5), c.r32(6))); });
        ee.set_hook(0x0012e8d8u, [i](EeCpu& c) { c.set32(2, mc_unformat(i(c, 4), i(c, 5))); });
        ee.set_hook(0x0012e2e0u, [i](EeCpu& c) { c.set32(2, mc_sync(i(c, 4), c.r32(5), c.r32(6))); });
        if (const char* t = std::getenv("ORACLE_MEMTRACE")) {  // pc:reg:nwords,... (reg a number: 4 = a0): the words at *reg printed when the pc is reached
            for (const char* p = t; *p != 0;) {
                char* e;
                const uint32_t pc = static_cast<uint32_t>(std::strtoul(p, &e, 16));
                if (*e != ':') break;
                const int reg = static_cast<int>(std::strtol(e + 1, &e, 10));
                if (*e != ':') break;
                const int n = static_cast<int>(std::strtol(e + 1, &e, 10));
                ee.add_trace_mem(pc, reg, n);
                p = (*e == ',') ? e + 1 : e;
            }
        }
        if (const char* t = std::getenv("ORACLE_TRACE")) {  // pcs where the FPU registers are printed
            for (const char* p = t; *p != 0;) { char* e; ee.add_trace_pc(static_cast<uint32_t>(std::strtoul(p, &e, 16))); p = (*e == ',') ? e + 1 : e; if (e == p && *p != 0) break; }
        }
        hooked = true;
    }
    static std::vector<uint32_t> installed;
    if (installed != g_extra_noop_hooks) {  // per-batch no-op hooks (callees the port leaves TODO_PORT)
        for (uint32_t a : installed) ee.remove_hook(a);
        for (uint32_t a : g_extra_noop_hooks) ee.set_hook(a, [](EeCpu& c) { c.set32(2, 0); });
        installed = g_extra_noop_hooks;
    }
    static std::vector<uint32_t> installed_host;  // per-batch host hooks (set again each call)
    for (uint32_t a : installed_host) ee.remove_hook(a);
    installed_host.clear();
    for (const auto& [a, fn] : g_extra_hooks) {
        ee.set_hook(a, fn);
        installed_host.push_back(a);
    }
    OrigResult r;
    int f = 12;
    for (float v : fargs) ee.cpu().fpr[f++] = v;
    int reg = 4;
    for (size_t k = 0; k < args.size(); ++k) {
        if (k < 8) ee.cpu().set32(reg++, static_cast<int32_t>(args[k]));
        else ee_write<int64_t>(0x02000000u - 64 + static_cast<uint32_t>(k - 8) * 8, static_cast<int32_t>(args[k]));  // the 9th.. on the stack, 8-byte slots (the interpreter's sp: its stack top 32 MB less 64)
    }
    ee.cpu().gpr[29].lo = 0;
    if (g_vu_contact_reset) {  // vf25..vf29 as the port's collide_vu_reset() leaves its copy
        for (int i = 25; i <= 29; ++i) ee.vu0().vf[static_cast<size_t>(i)] = {};
        g_vu_contact_reset = false;
    }
    ee.set_vu0_coexec(false);  // (a check that needs VU0 beside the EE turns it on in g_pre_call)
    if (const char* pt = std::getenv("ORACLE_PCTRACE")) {  // lo:hi[:call]: every pc of the range of the call-th original call (0: the first)
        static int ncall = 0;
        char* e;
        const uint32_t lo = static_cast<uint32_t>(std::strtoul(pt, &e, 16));
        const uint32_t hi = (*e == ':') ? static_cast<uint32_t>(std::strtoul(e + 1, &e, 16)) : lo + 0x1000;
        const int which = (*e == ':') ? static_cast<int>(std::strtol(e + 1, nullptr, 10)) : 0;
        ee.set_pc_trace(lo, hi, ncall++ == which);
    } else {
        ee.set_pc_trace(0, 0, false);
    }
    ee.set_cover(std::getenv("ORACLE_COVER_EE") != nullptr ? &g_ee_cover : nullptr);
    if (g_pre_call) g_pre_call(ee);
    if (const char* w = std::getenv("ORACLE_WATCH")) ee.set_watch(static_cast<uint32_t>(std::strtoul(w, nullptr, 0)));  // who writes this word
    static const uint64_t max_steps = std::getenv("ORACLE_MAXSTEPS") != nullptr ? std::strtoull(std::getenv("ORACLE_MAXSTEPS"), nullptr, 0) : 2'000'000'000;
    // an RPC's end function, while the original runs: the original's own, in the interpreter (its state put back after)
    const EeCallRunner port_runner = ee_call_runner();
    ee_set_call_runner([](uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2) {
        const EeCpu saved = ee.cpu();
        ee.cpu().set32(29, static_cast<int32_t>(saved.r32(29) - 0x100));
        ee.call(fn, {a0, a1, a2}, GP, 100'000'000);
        ee.cpu() = saved;
    });
    r.ok = ee.call(addr, {}, GP, max_steps);
    ee_set_call_runner(port_runner);
    r.error = ee.error();
    if (!r.ok && std::getenv("ORACLE_STACK") != nullptr) {  // where the original was when it failed
        std::printf("  call stack:");
        for (uint32_t f : ee.call_stack()) std::printf(" %08x", f);
        std::printf("\n  recent:");
        for (uint32_t f : ee.recent_pcs()) std::printf(" %08x", f);
        std::printf("\n");
    }
    r.v0 = ee.cpu().gpr[2].lo;
    r.a3 = static_cast<uint32_t>(ee.cpu().gpr[7].lo);
    r.f0 = ee.cpu().fpr[0];
    return r;
}

OrigResult call_original(uint32_t addr, std::initializer_list<uint32_t> args, std::initializer_list<float> fargs) {
    return call_original(addr, std::vector<uint32_t>(args), std::vector<float>(fargs));
}

std::vector<uint8_t> save_range(uint32_t addr, uint32_t size) {
    std::vector<uint8_t> v(size);
    std::memcpy(v.data(), ee_ram_ptr(addr), size);
    return v;
}

void restore_range(uint32_t addr, const std::vector<uint8_t>& bytes) {
    std::memcpy(ee_ram_ptr(addr), bytes.data(), bytes.size());
}

size_t diff_words(const char* what, uint32_t base, const std::vector<uint8_t>& a, const std::vector<uint8_t>& b,
                  int max_print) {
    size_t n = 0;
    for (size_t i = 0; i + 4 <= a.size(); i += 4) {
        uint32_t x, y;
        std::memcpy(&x, &a[i], 4);
        std::memcpy(&y, &b[i], 4);
        if (x != y && g_ignore_lone_w_lanes && ((base + i) & 0xf) == 0xc && std::memcmp(&a[i - 12], &b[i - 12], 12) == 0) continue;  // (a lone w lane)
        if (x != y) {
            if (static_cast<int>(n) < max_print) {
                float fx, fy;
                std::memcpy(&fx, &x, 4);
                std::memcpy(&fy, &y, 4);
                std::printf("  %s: %08zx orig=%08x (%g) port=%08x (%g)\n", what, base + i, x, fx, y, fy);
            }
            ++n;
        }
    }
    return n;
}

namespace {
std::vector<uint8_t> g_baseline_ram, g_baseline_spr;
constexpr uint32_t RAM_SIZE = 32u << 20;
constexpr uint32_t STACK_LO = 0x01FE0000u;  // interpreter stack lives below 0x01FF0000

struct Full { std::vector<uint8_t> ram, spr; };
void save_full(Full& f) {  // reuses f's buffers: no per-case 32 MB allocations
    f.ram.assign(ee_get_ram_base(), ee_get_ram_base() + RAM_SIZE);
    f.spr.assign(ee_get_scratchpad_base(), ee_get_scratchpad_base() + SPR_SIZE);
}
void restore_full(const Full& f) {
    std::memcpy(ee_get_ram_base(), f.ram.data(), RAM_SIZE);
    std::memcpy(ee_get_scratchpad_base(), f.spr.data(), SPR_SIZE);
}
}  // namespace

void set_baseline_current() {
    g_baseline_ram.assign(ee_get_ram_base(), ee_get_ram_base() + RAM_SIZE);
    g_baseline_spr.assign(ee_get_scratchpad_base(), ee_get_scratchpad_base() + SPR_SIZE);
}

void restore_baseline() {
    std::memcpy(ee_get_ram_base(), g_baseline_ram.data(), RAM_SIZE);
    std::memcpy(ee_get_scratchpad_base(), g_baseline_spr.data(), SPR_SIZE);
}

bool check_fn(const char* name, uint32_t orig, int iters, Ret ret, const std::function<Args()>& gen,
              const std::function<uint64_t(const Args&)>& port, Scope scope, uint32_t ignore_word, uint32_t ignore_word2) {
    int bad = 0;
    // ORACLE_FOCUS=<name>[:<case>] (task 0392): every other check of the batch only runs its generators (the host's random
    // sequence as in the whole batch), so the focused check sees the very cases of a full run, quickly; with :<case>, that
    // case alone is run (the generator still runs for the others)
    static const char* focus = std::getenv("ORACLE_FOCUS");
    std::string focus_name;
    int focus_case = -1;
    if (focus != nullptr) {
        focus_name = focus;
        if (const size_t c = focus_name.find(':'); c != std::string::npos) { focus_case = std::atoi(focus_name.c_str() + c + 1); focus_name.resize(c); }
    }
    for (int it = 0; it < iters; ++it) {
        if (scope == Scope::FullRam) restore_baseline();
        const Args args = gen();
        if (focus != nullptr && (focus_name != name || (focus_case >= 0 && it != focus_case))) continue;
        std::vector<uint8_t> before_t, a_t, b_t;
        static Full before_f, a_f, b_f;
        if (scope == Scope::TestArea) before_t = save_range(TEST_AREA, TEST_AREA_SIZE);
        else save_full(before_f);
        // the host's kernel and hardware registers as the case starts: both sides start from them
        const auto kernel_before = kernel_state_save();
        const auto hw_before = hw_state_save();
        const auto sif_before = sif_rpc_state_save();
        const auto iop_before = iop_state_save();
        mc_snapshot_take();
        const OrigResult o = call_original(orig, args.i, args.f);
        kernel_state_restore(kernel_before);
        hw_state_restore(hw_before);
        sif_rpc_state_restore(sif_before);
        iop_state_restore(iop_before);
        mc_snapshot_restore();
        if (!o.ok) {
            std::printf("  [%s] interpreter: %s (case %d, a0..a3 %08x %08x %08x %08x)\n", name, o.error.c_str(), it,
                        args.i.size() > 0 ? args.i[0] : 0u, args.i.size() > 1 ? args.i[1] : 0u, args.i.size() > 2 ? args.i[2] : 0u, args.i.size() > 3 ? args.i[3] : 0u);
            ++bad;
            break;
        }
        uint64_t pr;
        size_t nd = 0;
        if (scope == Scope::TestArea) {
            a_t = save_range(TEST_AREA, TEST_AREA_SIZE);
            restore_range(TEST_AREA, before_t);
            try {
                pr = port(args);
            } catch (const std::exception& e) {  // a port fault is a failing case, not the end of the run
                std::printf("  [%s] port: %s (case %d, a0..a3 %08x %08x %08x %08x)\n", name, e.what(), it, args.i.size() > 0 ? args.i[0] : 0u,
                            args.i.size() > 1 ? args.i[1] : 0u, args.i.size() > 2 ? args.i[2] : 0u, args.i.size() > 3 ? args.i[3] : 0u);
                ++bad;
                break;
            }
            b_t = save_range(TEST_AREA, TEST_AREA_SIZE);
            if (ignore_word) { std::memset(&a_t[ignore_word - TEST_AREA], 0, 4); std::memset(&b_t[ignore_word - TEST_AREA], 0, 4); }
            nd = diff_words(name, TEST_AREA, a_t, b_t, bad < bad_max ? 4 : 0);
        } else {
            save_full(a_f);
            restore_full(before_f);
            try {
                pr = port(args);
            } catch (const std::exception& e) {  // a port fault is a failing case, not the end of the run
                std::printf("  [%s] port: %s (case %d, a0..a3 %08x %08x %08x %08x)\n", name, e.what(), it, args.i.size() > 0 ? args.i[0] : 0u,
                            args.i.size() > 1 ? args.i[1] : 0u, args.i.size() > 2 ? args.i[2] : 0u, args.i.size() > 3 ? args.i[3] : 0u);
                ++bad;
                break;
            }
            uint8_t* ram = ee_get_ram_base();
            for (uint32_t ig : {ignore_word, ignore_word2}) {
                if (ig >= SPR_BASE && ig < SPR_BASE + SPR_SIZE) {  // a scratchpad word
                    std::memset(&a_f.spr[ig - SPR_BASE], 0, 4); std::memset(ee_get_scratchpad_base() + (ig - SPR_BASE), 0, 4);
                } else if (ig) { std::memset(&a_f.ram[ig & 0x01ffffffu], 0, 4); std::memset(ram + (ig & 0x01ffffffu), 0, 4); }
            }
            for (uint32_t ig : g_ignored_words) {
                if (ig >= SPR_BASE && ig < SPR_BASE + SPR_SIZE) {  // (a scratchpad word)
                    std::memset(&a_f.spr[ig - SPR_BASE], 0, 4);
                    std::memset(ee_get_scratchpad_base() + (ig - SPR_BASE), 0, 4);
                } else {
                    std::memset(&a_f.ram[ig & 0x01ffffffu], 0, 4);
                    std::memset(ram + (ig & 0x01ffffffu), 0, 4);
                }
            }
            if (std::memcmp(a_f.ram.data(), ram, STACK_LO) != 0) {
                b_f.ram.assign(ram, ram + STACK_LO);
                a_f.ram.resize(STACK_LO);
                const char* nds = std::getenv("ORACLE_DIFFS");  // words shown per failing case
                nd += diff_words(name, 0, a_f.ram, b_f.ram, bad < bad_max ? (nds != nullptr ? std::atoi(nds) : 6) : 0);
            }
            if (std::memcmp(a_f.spr.data(), ee_get_scratchpad_base(), SPR_SIZE) != 0) {
                b_f.spr.assign(ee_get_scratchpad_base(), ee_get_scratchpad_base() + SPR_SIZE);
                nd += diff_words(name, SPR_BASE, a_f.spr, b_f.spr, bad < bad_max ? 4 : 0);
            }
        }
        bool ok = nd == 0;
        if (nd != 0 && bad < bad_max) std::printf("  [%s] (case %d)\n", name, it);
        switch (ret) {
            case Ret::None: break;
            case Ret::Int32:
                if (static_cast<uint32_t>(o.v0) != static_cast<uint32_t>(pr)) {
                    if (bad < bad_max) std::printf("  [%s] v0 orig=%08x port=%08x\n", name, static_cast<uint32_t>(o.v0), static_cast<uint32_t>(pr));
                    ok = false;
                }
                break;
            case Ret::Int64:
                if (o.v0 != pr) {
                    if (bad < bad_max) std::printf("  [%s] v0 orig=%016llx port=%016llx\n", name, (unsigned long long)o.v0, (unsigned long long)pr);
                    ok = false;
                }
                break;
            case Ret::A3:
                if (o.a3 != static_cast<uint32_t>(pr)) {
                    if (bad < bad_max) std::printf("  [%s] a3 orig=%08x port=%08x\n", name, o.a3, static_cast<uint32_t>(pr));
                    ok = false;
                }
                break;
            case Ret::Float: {
                if (fbits(o.f0) != static_cast<uint32_t>(pr)) {
                    float pf; uint32_t pb = static_cast<uint32_t>(pr); std::memcpy(&pf, &pb, 4);
                    if (bad < bad_max) std::printf("  [%s] f0 orig=%.9g port=%.9g\n", name, o.f0, pf);
                    ok = false;
                }
                break;
            }
        }
        if (!ok) ++bad;
    }
    std::printf("%-26s 0x%08x  %s (%d/%d)\n", name, orig, bad ? "FAIL" : "ok", iters - bad, iters);
    if (const char* ce = std::getenv("ORACLE_COVER_EE")) {  // the instructions of [orig, <end>) no case ran
        const uint32_t end = static_cast<uint32_t>(std::strtoul(ce, nullptr, 16));
        uint32_t total = 0, hit = 0, run_lo = 0;
        bool in_run = false;
        std::printf("  uncovered:");
        for (uint32_t pc = std::getenv("ORACLE_COVER_FROM") != nullptr ? static_cast<uint32_t>(std::strtoul(std::getenv("ORACLE_COVER_FROM"), nullptr, 16)) : orig; pc < end; pc += 4) {  // (task 0385: ORACLE_COVER_FROM=<hex>, a callee's range)
            ++total;
            if (g_ee_cover.count(pc) != 0) { ++hit; if (in_run) { std::printf(" %x-%x", run_lo, pc - 4); in_run = false; } }
            else if (!in_run) { in_run = true; run_lo = pc; }
        }
        if (in_run) std::printf(" %x-%x", run_lo, end - 4);
        std::printf("\n  covered %u / %u instructions\n", hit, total);
        g_ee_cover.clear();
    }
    return bad == 0;
}

}  // namespace rac3::oracle
