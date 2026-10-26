// The VU1 micro programs of the 3D, their registration with the VU1 backend: a started program runs as the generated
// C++ (the fast form by default; RAC3_VU_EXACT=1 the exact step-by-step port; RAC3_VU_SELFCHECK=1 each start run on the
// VU interpreter as well, on a copy, its end state and XGKICK packets compared with the port's), as rac1-native-game's
// world_vu1.cpp.
#include <game/vu/vu_programs.h>

#include <runtime/vu/vu0.h>
#include <runtime/vu/vu1.h>
#include <runtime/vu/vu_native.h>
#include <runtime/vu/vu_prof.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace rac3 {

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
void vu1_run_checked(const Vu1Program& prog, VUState& vu, uint32_t start, VuNativeStep step, const std::function<void(uint32_t)>& kick) {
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
        run.start(*ref, micro.data(), micro.size(), start);
        run.set_pc_mask(0x7ff);
        for (uint64_t executed = 0; ++executed <= 2000000 && run.step();) {
        }
        run.finish();
    }
    vu.xgkick_hook = [&](uint32_t addr) {
        tap(vu, pf, addr);
        kick(addr);
    };
    vu1_run(vu, start, step);
    static int shown = 0;
    std::string d;
    if (std::memcmp(ref->vf.data(), vu.vf.data(), sizeof(ref->vf)) != 0) d += "vf ";
    if (ref->vi != vu.vi) d += "vi ";
    if (std::memcmp(&ref->acc, &vu.acc, 16) != 0) d += "acc ";
    if (std::memcmp(&ref->q, &vu.q, 4) != 0 || std::memcmp(&ref->i, &vu.i, 4) != 0) d += "q/i ";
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
}

// orig: (none) a started program run to its end (E bit) on the port, its XGKICKs to the backend
template <int K>
void vu1_start(VUState& vu, uint32_t start, const std::function<void(uint32_t)>& kick) {
    static const bool exact = std::getenv("RAC3_VU_EXACT") != nullptr;  // testing: the exact step-by-step port
    static const bool check = std::getenv("RAC3_VU_SELFCHECK") != nullptr;
    const Vu1Program& prog = k_programs[K];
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

template <int... K>
void register_all(std::integer_sequence<int, K...>) {
    (vu1::register_program(0x000, k_programs[K].n, k_programs[K].hash, &vu1_start<K>, k_programs[K].name), ...);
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
    // VU0: the sets' ranges and hashes, tools/codegen/gen_world_vu.py VU0_SETS (the exact ports with RAC3_VU_EXACT=1)
    const bool exact = std::getenv("RAC3_VU_EXACT") != nullptr;
    vu0::register_program(0x000, 0x148, 0x007ee420f0ef0448ull, exact ? &vu0_skin_step : &vu0_skin_fast, "moby skinning");
    vu0::register_program(0x190, 0x060, 0xbb549d3698a11c93ull, exact ? &vu0_set190_step : &vu0_set190_fast, "set 0x190");
    vu0::register_program(0x000, 0x0c9, 0x0fd449c039e801a3ull, exact ? &vu0_set_c9_step : &vu0_set_c9_fast, "set 0x000 (0xc9)");
    vu0::register_program(0x000, 0x0d4, 0xe0596ddf212fec50ull, exact ? &vu0_set_d4_step : &vu0_set_d4_fast, "set 0x000 (0xd4)");
}

}  // namespace rac3
