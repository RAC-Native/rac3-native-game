// VU1's EFU, the elementary function unit (M33): the P register's ops (ESADD, ERSADD, ELENG, ERLENG, EATANxy, EATANxz,
// ESUM, ESQRT, ERSQRT, ERCPR, ESIN, EATAN, EEXP), MFP and WAITP, as the VU interpreter (vu_interpreter.cpp) runs them and
// the build-time VU1 ports (tools/vu1local/gen_vu1l.py) call them. (Not the FDIV: DIV / SQRT / RSQRT and Q are
// vu_native.h's `vdiv` ..., which the older code calls "the EFU".)
//
// The model, from the VU manual's definitions (written for this project; PCSX2's source was read for the edge cases only):
//  - an EFU op issued at instruction index k (VuPipe::issued, the count of the run's instructions before it) puts its
//    result into P from instruction k + latency on (the convention of Q's 7 / 13: the instruction `latency` later sees it);
//  - the unit holds one op: an EFU op (or WAITP) issued while one is in flight waits for it (a stall the instruction count
//    does not show), so the earlier result is in P from the next instruction on;
//  - MFP does not wait: it reads P as it is at its own instruction;
//  - the EFU sets no flag (MAC, status);
//  - operands as the FMAC's (denormals 0, Inf / NaN the largest float), the result clamped the same way;
//  - a run's last result lands when the run ends (VuMicroRun::finish), as Q's does.
// The latencies: ESADD 11, ERSADD 18, ELENG 18, ERLENG 24, EATANxy / EATANxz 54, ESUM 12, ESQRT 12, ERSQRT 18, ERCPR 12,
// ESIN 29, EATAN 54, EEXP 44. RAC3 uses ESADD, ESUM and MFP only (the core's VU1 set at 0x116078, docs/performance.md
// "M33"); the others are the manual's mathematical definitions (sin, atan, exp of the operand in double, rounded once), not
// the hardware's own series bit for bit: nothing in the game runs them.
//
// This header is NOT reached by the level units (it must never be included from vu_interpreter.h, vu_native*.h, vu_cop2.h
// or ee_*.h: those would rebuild all 34 of them). The in-flight state lives outside VuPipe (whose layout the level units
// share): a small per-thread table keyed by the pipe, opened by an EFU op and closed by VuMicroRun::start / finish.
#ifndef RAC3_RUNTIME_VU_VU_EFU_H
#define RAC3_RUNTIME_VU_VU_EFU_H

#include <runtime/vu/vu_interpreter.h>

#include <cstdint>

namespace rac3::efu {

// the lower special2 op numbers ((lower & 3) | ((lower >> 4) & 0x7c)) of the EFU, MFP and WAITP
constexpr uint32_t kMfp = 0x64, kEsadd = 0x70, kErsadd = 0x71, kEleng = 0x72, kErleng = 0x73, kEatanxy = 0x74, kEatanxz = 0x75,
                   kEsum = 0x76, kEsqrt = 0x78, kErsqrt = 0x79, kErcpr = 0x7a, kWaitp = 0x7b, kEsin = 0x7c, kEatan = 0x7d, kEexp = 0x7e;
// true for an EFU op that computes into P (not MFP / WAITP)
bool is_op(uint32_t op2);
// the op's latency in instructions (0: not an EFU op)
int latency(uint32_t op2);
// the op's result (P's bits) from fs's four lanes and the field fsf (ESQRT ... EEXP: the one lane)
uint32_t compute(uint32_t op2, const VUVector& fs, uint32_t fsf);

// the op issued at instruction index `at` (the pipe's issued count at that instruction): its result into P later
void issue(VUState& s, VuPipe& p, uint64_t at, uint32_t op2, const VUVector& fs, uint32_t fsf);
// P's bits as MFP at instruction index `at` reads them
uint32_t mfp(VUState& s, VuPipe& p, uint64_t at);
// WAITP at instruction index `at`: the op in flight lands (P has its result from the next instruction on)
void waitp(VUState& s, VuPipe& p, uint64_t at);
// (VuMicroRun) a run starts on the pipe: anything left for that pipe forgotten; a run ends: its op in flight lands in P
void run_start(const VuPipe& p);
void run_finish(VUState& s, const VuPipe& p);

}  // namespace rac3::efu

#endif
