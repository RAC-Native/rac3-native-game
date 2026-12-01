// The VU1 micro programs of the 3D, their registration with the VU1 backend: a started program runs as the generated
// C++ (the fast form by default; RAC3_VU_EXACT=1 the exact step-by-step port; RAC3_VU_SELFCHECK=1 each start run on the
// VU interpreter as well, on a copy, its end state and XGKICK packets compared with the port's), as rac1-native-game's
// world_vu1.cpp. (M28a) The programs that had no port are ported at build time (tools/vu1local/gen_vu1l.py) and registered here too.
#include <game/vu/vu_programs.h>

#include <perf/vu0d.h>
#include <runtime/vu/vu0.h>
#include <runtime/vu/vu1.h>
#include <runtime/vu/vu_native.h>
#include <runtime/vu/vu_prof.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace rac3 {

// (M28a, generated at build time: tools/vu1local/gen_vu1l.py) the VU1 programs that had no port: their table
const Vu1Program* vu1l_programs(int& count);
const uint64_t* vu1l_program_words(int k);  // (program k's instructions, as the build read them from the game image)

namespace {

// the sets' sizes and hashes: tools/codegen/gen_world_vu.py SETS
const Vu1Program k_programs[] = {
    {"particles", 0x0de, 0xfe3067f86e1fab03ull, &vu1_particles_step, &vu1_particles_fast},
    {"shrub A", 0x16d, 0xb7894574d3f166a7ull, &vu1_shrub_a_step, &vu1_shrub_a_fast},
    {"shrub B", 0x24d, 0x202c265b05300479ull, &vu1_shrub_b_step, &vu1_shrub_b_fast},
    {"tfrag A", 0x74c, 0x7af1655d8332d13dull, &vu1_tfrag_a_step, &vu1_tfrag_a_fast},
    {"tfrag B", 0x3ba, 0x2a1b011291666a63ull, &vu1_tfrag_b_step, &vu1_tfrag_b_fast},
    {"tie A", 0x479, 0x3d017741d48d1d9full, &vu1_tie_a_step, &vu1_tie_a_fast},
    {"tie B", 0x7c6, 0x9c77b64d8efe7250ull, &vu1_tie_b_step, &vu1_tie_b_fast},
    {"mobys", 0x537, 0x0e6e21c399bc24bbull, &vu1_moby_step, &vu1_moby_fast},
    {"set 8", 0x24c, 0x3dc739c28ad6ece5ull, &vu1_set8_step, &vu1_set8_fast},
};

// orig: (none) a program run from `start` to its end (E bit) or its instruction budget; the instruction count
uint64_t vu1_run(VUState& vu, uint32_t start, VuNativeStep step) {
    VuMicroRun run;
    run.start(vu, nullptr, 2048, start, step);
    run.limit_issue(2000000);
    while (run.pipe().issued < 2000000 && run.step()) {
    }
    run.finish();
    return run.pipe().issued;
}

// orig: (none) testing (RAC3_VU_SELFCHECK=1): the start run on the VU interpreter too, on a copy of the state, from the
// uploaded micro memory; the end states and the XGKICK packets compared with the port's (what differs goes to stderr)
// (M28a) ref_micro: the micro memory the interpreter runs (2048 words); null: VU1's (the replica's; a start on the scene walker's
// private VU1 then runs another thread's micro memory, so this check is the replica's only)
void vu1_run_checked(const Vu1Program& prog, VUState& vu, uint32_t start, VuNativeStep step, const std::function<void(uint32_t)>& kick,
                     const uint64_t* ref_micro = nullptr) {
    using Packets = std::vector<std::vector<uint8_t>>;
    auto tap = [](VUState& st, Packets& out, uint32_t addr) {
        const uint32_t qwc = vu1::gif_packet_qwc(st, addr);
        std::vector<uint8_t> pkt(static_cast<size_t>(qwc) * 16 + 4);
        std::memcpy(pkt.data(), &addr, 4);
        for (uint32_t q = 0; q < qwc; ++q) std::memcpy(&pkt[4 + q * 16], &st.mem[((addr + q) & 0x3ff) << 4], 16);
        out.push_back(std::move(pkt));
    };
    auto ref = std::make_unique<VUState>(vu);
    Packets pr, pf;
    ref->xgkick_hook = [&](uint32_t addr) { tap(*ref, pr, addr); };
    {
        const auto& micro = vu1::vu1_global().micro;
        VuMicroRun run;
        run.start(*ref, ref_micro != nullptr ? ref_micro : micro.data(), micro.size(), start);
        run.set_pc_mask(0x7ff);
        for (uint64_t executed = 0; ++executed <= 2000000 && run.step();) {
        }
        run.finish();
    }
    vu.xgkick_hook = [&](uint32_t addr) {
        tap(vu, pf, addr);
        kick(addr);
    };
    const uint64_t insns = vu1_run(vu, start, step);
    static int shown = 0;
    std::string d;
    if (std::memcmp(ref->vf.data(), vu.vf.data(), sizeof(ref->vf)) != 0) d += "vf ";
    if (ref->vi != vu.vi) d += "vi ";
    if (std::memcmp(&ref->acc, &vu.acc, 16) != 0) d += "acc ";
    if (std::memcmp(&ref->q, &vu.q, 4) != 0 || std::memcmp(&ref->i, &vu.i, 4) != 0) d += "q/i ";
    if (std::memcmp(&ref->p, &vu.p, 4) != 0) d += "p ";  // (M33: the EFU's P, its last op landed at the run's end)
    if (ref->macflag != vu.macflag || ref->statusflag != vu.statusflag || ref->clipflag != vu.clipflag) d += "flags ";
    if (ref->mem != vu.mem) d += "mem ";
    if (pr != pf) d += "kicks ";
    static int checked = 0, differ = 0;
    ++checked;
    if (!d.empty()) {
        ++differ;
        if (shown++ < 20) std::fprintf(stderr, "[vu1 selfcheck] %s start %03x: the port differs from the interpreter: %s\n", prog.name, start, d.c_str());
    }
    if (checked % 20000 == 0) std::fprintf(stderr, "[vu1 selfcheck] %d starts checked, %d differ\n", checked, differ);
    // (M28a) per program at exit: the starts checked, how many differed, the most instructions a start issued (the run's budget
    // is 2,000,000: a start near it would be cut short on both sides alike)
    struct Tally {
        uint64_t checked = 0, differ = 0, max_insns = 0;
    };
    struct Summary {
        std::mutex m;
        std::map<std::string, Tally> by;
        ~Summary() {
            for (const auto& kv : by)
                std::fprintf(stderr, "[vu1 selfcheck] %s: %llu starts checked, %llu differ, at most %llu instructions a start\n", kv.first.c_str(),
                             static_cast<unsigned long long>(kv.second.checked), static_cast<unsigned long long>(kv.second.differ),
                             static_cast<unsigned long long>(kv.second.max_insns));
        }
    };
    static Summary sum;
    std::lock_guard<std::mutex> lock(sum.m);
    Tally& t = sum.by[prog.name];
    ++t.checked;
    if (!d.empty()) ++t.differ;
    t.max_insns = std::max<uint64_t>(t.max_insns, insns);
}

// orig: (none) a started program run to its end (E bit) on the port, its XGKICKs to the backend
void vu1_start_prog(const Vu1Program& prog, VUState& vu, uint32_t start, const std::function<void(uint32_t)>& kick) {
    static const bool exact = std::getenv("RAC3_VU_EXACT") != nullptr;  // testing: the exact step-by-step port
    static const bool check = std::getenv("RAC3_VU_SELFCHECK") != nullptr;
    const VuNativeStep step = exact ? prog.exact : prog.fast;
    vuprof::Scope prof(1);
    if (check) {
        vu1_run_checked(prog, vu, start, step, kick);
    } else {
        vu.xgkick_hook = kick;
        prof.insns = vu1_run(vu, start, step);
    }
    vu.xgkick_hook = nullptr;
}

template <int K>
void vu1_start(VUState& vu, uint32_t start, const std::function<void(uint32_t)>& kick) {
    vu1_start_prog(k_programs[K], vu, start, kick);
}

// (M28a) the programs ported at build time (tools/vu1local/gen_vu1l.py: build/generated_vu1l/, never in the repository)
template <int K>
void vu1l_start(VUState& vu, uint32_t start, const std::function<void(uint32_t)>& kick) {
    static const bool skip = std::getenv("RAC3_VU1L_SKIP") != nullptr;  // testing: these programs run nothing (what they draw, by its absence)
    if (skip) return;
    int n = 0;
    const Vu1Program& prog = vu1l_programs(n)[K];
    // testing (RAC3_VU1L_CHECK=n): one start in n also run on the VU interpreter from the same state, its micro memory the program's
    // own instructions (the build's copy from the game image, zeros after them: a run leaving them differs), the end states and the
    // kicks compared (vu1_run_checked; the summary at exit)
    static const int every = std::getenv("RAC3_VU1L_CHECK") != nullptr ? std::max(1, std::atoi(std::getenv("RAC3_VU1L_CHECK"))) : 0;
    if (every != 0) {
        static const std::vector<uint64_t> image = [&] {
            std::vector<uint64_t> m(2048, 0);
            std::memcpy(m.data(), vu1l_program_words(K), static_cast<size_t>(prog.n) * 8);
            return m;
        }();
        static std::atomic<uint64_t> starts{0};
        if (starts++ % static_cast<uint64_t>(every) == 0) {
            vuprof::Scope prof(1);
            static const bool exact = std::getenv("RAC3_VU_EXACT") != nullptr;  // (M33: the exact step function checked instead)
            vu1_run_checked(prog, vu, start, exact ? prog.exact : prog.fast, kick, image.data());
            vu.xgkick_hook = nullptr;
            return;
        }
    }
    vu1_start_prog(prog, vu, start, kick);
}

// (M39) the VU0 sets ported at build time as clean runs (tools/vu0local/gen_vu0d.py, src/perf/vu0d.h): RAC3_PERF_VU0D=0 the generated
// fast forms as before; =2 testing: each call (RAC3_PERF_VU0D_EVERY=n: one in n) also run by the generated fast form from the same
// registers, data memory and pipe, the registers, the data memory, the pipe and the result compared (a summary at exit)
int vu0d_mode() {
    static const int m = std::getenv("RAC3_PERF_VU0D") == nullptr ? 1 : std::atoi(std::getenv("RAC3_PERF_VU0D"));
    return m;
}
struct Vu0dTally {
    std::atomic<uint64_t> calls{0}, checked{0}, differ{0};
};
Vu0dTally g_vu0d_tally[4];
struct Vu0dReport {
    ~Vu0dReport() {
        int n = 0;
        const Vu0dSet* sets = vu0d_sets(n);
        for (int k = 0; k < n && k < 4; ++k)
            if (g_vu0d_tally[k].calls != 0)
                std::fprintf(stderr, "[vu0d] (M39) %s at exit: %llu calls, %llu checked, %llu differ\n", sets[k].name,
                             static_cast<unsigned long long>(g_vu0d_tally[k].calls.load()), static_cast<unsigned long long>(g_vu0d_tally[k].checked.load()),
                             static_cast<unsigned long long>(g_vu0d_tally[k].differ.load()));
    }
} g_vu0d_report;
template <int K>
bool vu0d_checked(VUState& s, VuPipe& p) {
    int n = 0;
    const Vu0dSet& set = vu0d_sets(n)[K];
    Vu0dTally& t = g_vu0d_tally[K];
    static const uint64_t every = std::getenv("RAC3_PERF_VU0D_EVERY") != nullptr ? std::max(1, std::atoi(std::getenv("RAC3_PERF_VU0D_EVERY"))) : 1;
    if (t.calls++ % every != 0) return set.fast(s, p);
    static VUState* ref = new VUState{};  // (the game's thread only: VU0 is its)
    std::memcpy(ref->vf.data(), s.vf.data(), sizeof s.vf);
    ref->vi = s.vi;
    ref->acc = s.acc;
    ref->q = s.q;
    ref->i = s.i;
    ref->r = s.r;
    ref->p = s.p;
    ref->macflag = s.macflag;
    ref->statusflag = s.statusflag;
    ref->clipflag = s.clipflag;
    ref->mac_visible = s.mac_visible;
    ref->status_visible = s.status_visible;
    ref->clip_visible = s.clip_visible;
    std::memcpy(ref->mem.data(), s.mem.data(), 4096);
    VuPipe rp = p;
    const bool rr = set.before(*ref, rp);
    const bool r = set.fast(s, p);
    ++t.checked;
    bool same = r == rr && std::memcmp(ref->vf.data(), s.vf.data(), sizeof s.vf) == 0 && ref->vi == s.vi && std::memcmp(&ref->acc, &s.acc, 16) == 0 &&
                std::memcmp(&ref->q, &s.q, 16) == 0 && ref->macflag == s.macflag && ref->statusflag == s.statusflag && ref->clipflag == s.clipflag &&
                ref->mac_visible == s.mac_visible && ref->status_visible == s.status_visible && ref->clip_visible == s.clip_visible &&
                std::memcmp(ref->mem.data(), s.mem.data(), 4096) == 0;
    same = same && rp.pc == p.pc && rp.size == p.size && rp.branch_pending == p.branch_pending && rp.branch_target == p.branch_target &&
           rp.halt_pending == p.halt_pending && rp.halt_delay == p.halt_delay && rp.halted == p.halted && std::memcmp(rp.mac_ring, p.mac_ring, sizeof p.mac_ring) == 0 &&
           std::memcmp(rp.status_ring, p.status_ring, sizeof p.status_ring) == 0 && std::memcmp(rp.clip_ring, p.clip_ring, sizeof p.clip_ring) == 0 &&
           rp.issued == p.issued && rp.q_pending == p.q_pending && std::memcmp(&rp.q_next, &p.q_next, 4) == 0 && rp.q_ready == p.q_ready &&
           rp.kick_delay == p.kick_delay && rp.kick_addr == p.kick_addr && rp.back_jump == p.back_jump && rp.issue_limit == p.issue_limit &&
           rp.vi_hz_reg == p.vi_hz_reg && rp.vi_hz_old == p.vi_hz_old && rp.pc_mask == p.pc_mask;
    if (!same && t.differ++ < 10) std::fprintf(stderr, "[vu0d] (M39) %s: the clean run differs from the fast form at pc %03x\n", set.name, rp.pc);
    return r;
}
template <int K>
bool vu0d_counted(VUState& s, VuPipe& p) {
    int n = 0;
    ++g_vu0d_tally[K].calls;
    return vu0d_sets(n)[K].fast(s, p);
}

template <int... K>
void register_all(std::integer_sequence<int, K...>) {
    (vu1::register_program(0x000, k_programs[K].n, k_programs[K].hash, &vu1_start<K>, k_programs[K].name), ...);
}

constexpr int k_vu1l_max = 8;  // (the slots for gen_vu1l.py's SETS)

template <int... K>
void register_vu1l(std::integer_sequence<int, K...>) {
    int n = 0;
    const Vu1Program* p = vu1l_programs(n);
    if (n > k_vu1l_max) std::fprintf(stderr, "[vu1l] %d programs, %d registered: raise k_vu1l_max\n", n, k_vu1l_max);
    ((K < n ? vu1::register_program(0x000, p[K].n, p[K].hash, &vu1l_start<K>, p[K].name) : void()), ...);
}

}  // namespace

// orig: (none) the programs, for the oracle's proof
const Vu1Program* vu1_programs(int& count) {
    count = static_cast<int>(sizeof k_programs / sizeof k_programs[0]);
    return k_programs;
}

// orig: (none) the ports' registration with the VU1 backend (fnv1a64 of each program's instructions)
void vu1_programs_register() {
    register_all(std::make_integer_sequence<int, sizeof k_programs / sizeof k_programs[0]>{});
    // (M28a) the programs ported at build time; RAC3_VU1L=0: left to the VU interpreter, as before
    const char* const l_env = std::getenv("RAC3_VU1L");
    if (l_env == nullptr || std::atoi(l_env) != 0) register_vu1l(std::make_integer_sequence<int, k_vu1l_max>{});
    // VU0: the sets' ranges and hashes, tools/codegen/gen_world_vu.py VU0_SETS (the exact ports with RAC3_VU_EXACT=1)
    const bool exact = std::getenv("RAC3_VU_EXACT") != nullptr;
    // (M39) ahead of the generated fast forms (the first port whose range and hash match runs)
    if (!exact && vu0d_mode() != 0) {
        int n = 0;
        const Vu0dSet* d = vu0d_sets(n);
        static constexpr VuNativeStep checked[4] = {&vu0d_checked<0>, &vu0d_checked<1>, &vu0d_checked<2>, &vu0d_checked<3>};
        const bool count = std::getenv("RAC3_VU0D_COUNT") != nullptr;  // (testing: the calls counted, at exit)
        static constexpr VuNativeStep counted[4] = {&vu0d_counted<0>, &vu0d_counted<1>, &vu0d_counted<2>, &vu0d_counted<3>};
        for (int k = 0; k < n && k < 4; ++k)
            vu0::register_program(d[k].addr, d[k].n, d[k].hash, vu0d_mode() == 2 ? checked[k] : count ? counted[k] : d[k].fast, d[k].name);
        if (n > 4) std::fprintf(stderr, "[vu0d] %d sets, 4 registered: raise the tallies\n", n);
    }
    vu0::register_program(0x000, 0x148, 0x007ee420f0ef0448ull, exact ? &vu0_skin_step : &vu0_skin_fast, "moby skinning");
    vu0::register_program(0x190, 0x060, 0xbb549d3698a11c93ull, exact ? &vu0_set190_step : &vu0_set190_fast, "set 0x190");
    vu0::register_program(0x000, 0x0c9, 0x0fd449c039e801a3ull, exact ? &vu0_set_c9_step : &vu0_set_c9_fast, "set 0x000 (0xc9)");
    vu0::register_program(0x000, 0x0d4, 0xe0596ddf212fec50ull, exact ? &vu0_set_d4_step : &vu0_set_d4_fast, "set 0x000 (0xd4)");
}

}  // namespace rac3
