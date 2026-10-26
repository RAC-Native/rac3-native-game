// The VU micro programs, ported (decision 5): VU0's (the mobys' skinning and the sets beside it) and VU1's: the world passes' (tfrag, tie, shrub), the mobys', the
// particles' and set 8 (the strips of some mobys' draws), translated from the microcode the game uploads (tools/codegen/gen_world_vu.py: assets/generated/src/game/
// vu/vu1_<name>.cpp, the exact step function, and vu1_<name>_fast.cpp, the fast form), registered with the VU1 backend
// by the hash of their instructions: a started program whose code is one of these runs as C++, the others on the VU
// interpreter (RAC3_VU1_INTERP=1: all of them).
#ifndef RAC3_GAME_VU_VU_PROGRAMS_H
#define RAC3_GAME_VU_VU_PROGRAMS_H

#include <runtime/vu/vu_interpreter.h>

#include <cstdint>

namespace rac3 {

struct Vu1Program {
    const char* name;
    uint32_t n;     // instructions, from micro address 0
    uint64_t hash;  // fnv1a64 of them (vu1::code_hash)
    VuNativeStep exact;
    VuNativeStep fast;
};

// (generated: tools/codegen/gen_world_vu.py)
bool vu1_particles_step(VUState& s, VuPipe& p);
bool vu1_particles_fast(VUState& s, VuPipe& p);
bool vu1_shrub_a_step(VUState& s, VuPipe& p);
bool vu1_shrub_a_fast(VUState& s, VuPipe& p);
bool vu1_shrub_b_step(VUState& s, VuPipe& p);
bool vu1_shrub_b_fast(VUState& s, VuPipe& p);
bool vu1_tfrag_a_step(VUState& s, VuPipe& p);
bool vu1_tfrag_a_fast(VUState& s, VuPipe& p);
bool vu1_tfrag_b_step(VUState& s, VuPipe& p);
bool vu1_tfrag_b_fast(VUState& s, VuPipe& p);
bool vu1_tie_a_step(VUState& s, VuPipe& p);
bool vu1_tie_a_fast(VUState& s, VuPipe& p);
bool vu1_tie_b_step(VUState& s, VuPipe& p);
bool vu1_tie_b_fast(VUState& s, VuPipe& p);
bool vu1_moby_step(VUState& s, VuPipe& p);
bool vu1_moby_fast(VUState& s, VuPipe& p);
bool vu1_set8_step(VUState& s, VuPipe& p);
bool vu1_set8_fast(VUState& s, VuPipe& p);

bool vu0_skin_step(VUState& s, VuPipe& p);
bool vu0_skin_fast(VUState& s, VuPipe& p);
bool vu0_set190_step(VUState& s, VuPipe& p);
bool vu0_set190_fast(VUState& s, VuPipe& p);
bool vu0_set_c9_step(VUState& s, VuPipe& p);
bool vu0_set_c9_fast(VUState& s, VuPipe& p);
bool vu0_set_d4_step(VUState& s, VuPipe& p);
bool vu0_set_d4_fast(VUState& s, VuPipe& p);

const Vu1Program* vu1_programs(int& count);
// The ports' registration with the VU0 and VU1 backends (the host, before the game starts).
void vu1_programs_register();

}  // namespace rac3

#endif
