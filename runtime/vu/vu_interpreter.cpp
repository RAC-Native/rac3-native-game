#include <runtime/vu/vu_interpreter.h>
#include <runtime/vu/vu_cop2.h>
#include <runtime/vu/vu_efu.h>
#include <runtime/vu/vu_native.h>
#include "vu_xgkick.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <iostream>

namespace rac3 {

// -------------------------------------------------------------------------
//  VU1's EFU: the P register (runtime/vu/vu_efu.h, M33)
// -------------------------------------------------------------------------

namespace efu {
namespace {

// a run's op in flight: P's next value and the instruction index from which it is P
struct Slot {
    const VuPipe* pipe = nullptr;
    bool pending = false;
    uint32_t next = 0;
    uint64_t ready = 0;
};
constexpr int kSlots = 8;  // (runs open at once on a thread with an EFU op issued: one in practice)
thread_local Slot t_slots[kSlots];
thread_local int t_open = 0;

Slot* find(const VuPipe& p) {
    if (t_open == 0) return nullptr;
    for (Slot& sl : t_slots)
        if (sl.pipe == &p) return &sl;
    return nullptr;
}
Slot& open(const VuPipe& p) {
    if (Slot* sl = find(p)) return *sl;
    for (Slot& sl : t_slots)
        if (sl.pipe == nullptr) {
            sl = Slot{&p};
            ++t_open;
            return sl;
        }
    static bool told = false;  // (a run left open without finish(): its slot taken over)
    if (!told) {
        told = true;
        std::fprintf(stderr, "[vu efu] more than %d runs with an EFU op in flight on a thread: the oldest slot reused\n", kSlots);
    }
    t_slots[0] = Slot{&p};
    return t_slots[0];
}
void close(Slot& sl) {
    sl = Slot{};
    --t_open;
}
void set_p(VUState& s, uint32_t bits) { std::memcpy(&s.p, &bits, 4); }
// the op in flight is P from instruction `at` on when its time has come
void land(VUState& s, Slot& sl, uint64_t at) {
    if (sl.pending && at >= sl.ready) {
        set_p(s, sl.next);
        sl.pending = false;
    }
}
// a result as the FMAC's (Inf / NaN the signed largest float, a denormal signed zero)
uint32_t res(float f) { return vun::u_of(vun::copf(f)); }
uint32_t res_d(double d) {
    if (d != d) return 0x7f7fffffu;
    if (d > 3.4028234663852886e38) return 0x7f7fffffu;
    if (d < -3.4028234663852886e38) return 0xff7fffffu;
    return res(static_cast<float>(d));
}
// a quotient by zero: the largest float of the quotient's sign (as DIV's, vu_native.h vdiv)
uint32_t big(bool neg) { return neg ? 0xff7fffffu : 0x7f7fffffu; }

}  // namespace

bool is_op(uint32_t op2) { return latency(op2) != 0; }

int latency(uint32_t op2) {
    switch (op2) {
    case kEsadd: return 11;
    case kErsadd: return 18;
    case kEleng: return 18;
    case kErleng: return 24;
    case kEatanxy: return 54;
    case kEatanxz: return 54;
    case kEsum: return 12;
    case kEsqrt: return 12;
    case kErsqrt: return 18;
    case kErcpr: return 12;
    case kEsin: return 29;
    case kEatan: return 54;
    case kEexp: return 44;
    default: return 0;
    }
}

// orig: (none) the EFU's arithmetic, the VU manual's definitions on the FMAC's operands, IEEE single rounding at each step
// (the sums and squares in the manual's order, left to right: x, y, z, w)
uint32_t compute(uint32_t op2, const VUVector& fs, uint32_t fsf) {
    const float x = vun::cop(fs.u[0]), y = vun::cop(fs.u[1]), z = vun::cop(fs.u[2]), w = vun::cop(fs.u[3]);
    const float f = vun::cop(fs.u[fsf & 3]);
    auto sadd = [&] {  // x*x + y*y + z*z (clamped: the largest float when it overflows)
        float r = x * x;
        r = r + y * y;
        r = r + z * z;
        return vun::copf(r);
    };
    switch (op2) {
    case kEsadd: return res(sadd());
    case kErsadd: {
        const float t = sadd();
        return t == 0.0f ? big(false) : res(1.0f / t);
    }
    case kEleng: return res(std::sqrt(sadd()));
    case kErleng: {
        const float t = std::sqrt(sadd());
        return t == 0.0f ? big(false) : res(1.0f / t);
    }
    case kEsum: {
        float r = x + y;
        r = r + z;
        r = r + w;
        return res(r);
    }
    case kEsqrt: return res(std::sqrt(std::fabs(f)));  // (a negative operand: its absolute value, as SQRT's)
    case kErsqrt: {
        const float t = std::sqrt(std::fabs(f));
        return t == 0.0f ? big(false) : res(1.0f / t);
    }
    case kErcpr: return f == 0.0f ? big(std::signbit(f)) : res(1.0f / f);
    case kEatanxy: return res_d(std::atan2(static_cast<double>(y), static_cast<double>(x)));  // arctan(y / x)
    case kEatanxz: return res_d(std::atan2(static_cast<double>(z), static_cast<double>(x)));  // arctan(z / x)
    case kEsin: return res_d(std::sin(static_cast<double>(f)));
    case kEatan: return res_d(std::atan(static_cast<double>(f)));
    case kEexp: return res_d(std::exp(-static_cast<double>(f)));  // e to the minus operand
    default: return 0;
    }
}

void issue(VUState& s, VuPipe& p, uint64_t at, uint32_t op2, const VUVector& fs, uint32_t fsf) {
    Slot& sl = open(p);
    if (sl.pending) set_p(s, sl.next);  // (the unit busy: the op waits for the one in flight, which is P from the next instruction on)
    sl.next = compute(op2, fs, fsf);
    sl.ready = at + static_cast<uint64_t>(latency(op2));
    sl.pending = true;
}

uint32_t mfp(VUState& s, VuPipe& p, uint64_t at) {
    if (Slot* sl = find(p)) land(s, *sl, at);
    uint32_t u;
    std::memcpy(&u, &s.p, 4);
    return u;
}

void waitp(VUState& s, VuPipe& p, uint64_t) {
    if (Slot* sl = find(p); sl != nullptr && sl->pending) {
        set_p(s, sl->next);
        sl->pending = false;
    }
}

void run_start(const VuPipe& p) {
    if (Slot* sl = find(p)) close(*sl);
}

void run_finish(VUState& s, const VuPipe& p) {
    if (Slot* sl = find(p)) {
        if (sl->pending) set_p(s, sl->next);
        close(*sl);
    }
}

}  // namespace efu

using namespace vu_cop2;  // (the COP2 instruction and its helpers: runtime/vu/vu_cop2.h)

// -------------------------------------------------------------------------
//  Main COP2 Instruction execution (runtime/vu/vu_cop2.h)
// -------------------------------------------------------------------------

void execute_cop2_instruction(VUState& state, uint32_t opcode, u128* ee_gprs, bool is_macro_mode) {
    cop2_execute(state, opcode, ee_gprs, is_macro_mode);
}

// -------------------------------------------------------------------------
//  VU Micro-Mode Execution Engine
// -------------------------------------------------------------------------

static void execute_lower2_instruction(VUState& state, uint32_t instr, uint32_t current_pc, uint32_t& branch_target, bool& branch_taken) {
    uint32_t op = (instr >> 25) & 0x7F;
    uint32_t dest = (instr >> 6) & 0x1f;
    uint32_t Is = (instr >> 11) & 0xf;
    uint32_t It = (instr >> 16) & 0xf;
    uint32_t fs = (instr >> 11) & 0x1f;
    uint32_t rt = (instr >> 16) & 0x1f;
    
    
    // Destination Write Mask (xyzw) for load/store
    bool dest_x = (instr >> 24) & 1;
    bool dest_y = (instr >> 23) & 1;
    bool dest_z = (instr >> 22) & 1;
    bool dest_w = (instr >> 21) & 1;

    int16_t imm11 = instr & 0x7ff;
    if (imm11 & 0x400) imm11 |= 0xf800; // Sign extend

    int16_t imm15 = instr & 0x7fff;
    if (imm15 & 0x4000) imm15 |= 0x8000;

    int32_t imm24 = instr & 0xffffff;
    if (imm24 & 0x800000) imm24 |= 0xff000000;

    switch (op) {
        case 0x00: { // LQ ft, imm11(is)
            uint32_t addr = (state.vi[Is] + imm11) & 0x3ff; // 10-bit wrap
            uint32_t byte_addr = addr * 16;
            if (rt != 0 && byte_addr < 16384) {
                float* mem_f = (float*)&state.mem[byte_addr];
                if (dest_x) state.vf[rt].f[0] = mem_f[0];
                if (dest_y) state.vf[rt].f[1] = mem_f[1];
                if (dest_z) state.vf[rt].f[2] = mem_f[2];
                if (dest_w) state.vf[rt].f[3] = mem_f[3];

            }
            break;
        }
        case 0x01: { // SQ fs, imm11(it) -> WAIT! syntax is SQ fs, imm11(is) where fs is in the ft field?
            // Actually 'ft' field in instruction format is the source register for store.
            uint32_t addr = (state.vi[It] + imm11) & 0x3ff;
            uint32_t byte_addr = addr * 16;
            if (byte_addr < 16384) {
                float* mem_f = (float*)&state.mem[byte_addr];
                if (dest_x) mem_f[0] = state.vf[fs].f[0];
                if (dest_y) mem_f[1] = state.vf[fs].f[1];
                if (dest_z) mem_f[2] = state.vf[fs].f[2];
                if (dest_w) mem_f[3] = state.vf[fs].f[3];
            }
            break;
        }
        case 0x04: { // ILW it, imm11(is)
            uint32_t addr = (state.vi[Is] + imm11) & 0x3ff;
            uint32_t byte_addr = addr * 16;
            if (It != 0 && byte_addr < 16384) {
                uint32_t* mem_u = (uint32_t*)&state.mem[byte_addr];
                uint32_t val = 0;
                if (dest_x) val = mem_u[0];
                else if (dest_y) val = mem_u[1];
                else if (dest_z) val = mem_u[2];
                else if (dest_w) val = mem_u[3];
                state.vi[It] = (int16_t)(val & 0xffff);
                
            }
            break;
        }
        case 0x05: { // ISW it, imm11(is)
            uint32_t addr = (state.vi[Is] + imm11) & 0x3ff;
            uint32_t byte_addr = addr * 16;
            if (byte_addr < 16384) {
                uint32_t* mem_u = (uint32_t*)&state.mem[byte_addr];
                uint32_t val = (uint32_t)(uint16_t)state.vi[It];
                if (dest_x) mem_u[0] = val;
                if (dest_y) mem_u[1] = val;
                if (dest_z) mem_u[2] = val;
                if (dest_w) mem_u[3] = val;
            }
            break;
        }
        case 0x08: { // IADDIU it, is, imm15
            if (It != 0) {
                const int32_t imm15_val = static_cast<int32_t>((instr & 0x7ff) | (((instr >> 21) & 0xf) << 11));  // unsigned
                state.vi[It] = static_cast<int16_t>(state.vi[Is] + imm15_val);
            }
            break;
        }
        case 0x09: { // ISUBIU it, is, imm15
            if (It != 0) {
                const int32_t imm15_val = static_cast<int32_t>((instr & 0x7ff) | (((instr >> 21) & 0xf) << 11));  // unsigned
                state.vi[It] = static_cast<int16_t>(state.vi[Is] - imm15_val);
            }
            break;
        }

        // Status flag tests (12-bit immediate: bit 11 from bit 21), on the flag as it was 4
        // instructions ago (the FMAC's latency, as the MAC flags).
        case 0x14: { // FSEQ it, imm12
            const uint32_t it = (instr >> 16) & 0xf, imm = ((instr >> 10) & 0x800) | (instr & 0x7ff);
            if (it != 0) state.vi[it] = (state.status_visible & 0xfff) == imm ? 1 : 0;
            break;
        }
        case 0x15: { // FSSET imm12 (the sticky bits)
            const uint32_t imm = ((instr >> 10) & 0x800) | (instr & 0x7ff);
            state.statusflag = (state.statusflag & 0x3f) | (imm & 0xfc0);
            break;
        }
        case 0x16: { // FSAND it, imm12
            const uint32_t it = (instr >> 16) & 0xf, imm = ((instr >> 10) & 0x800) | (instr & 0x7ff);
            if (it != 0) state.vi[it] = static_cast<int16_t>(state.status_visible & imm);
            break;
        }
        case 0x17: { // FSOR it, imm12
            const uint32_t it = (instr >> 16) & 0xf, imm = ((instr >> 10) & 0x800) | (instr & 0x7ff);
            if (it != 0) state.vi[it] = static_cast<int16_t>((state.status_visible & 0xfff) | imm);
            break;
        }
        // MAC flag tests. The MAC flag register reflects an FMAC instruction 4
        // instructions after it issues; execute_microprogram keeps that delayed
        // value in state.mac_visible. (Used e.g. by the VU0 Euler-matrix program
        // at micro address 0x1a3 to skip zero angles.)
        case 0x18: { // FMEQ it, is
            const uint32_t it = (instr >> 16) & 0xf, is = (instr >> 11) & 0xf;
            if (it != 0) state.vi[it] = ((static_cast<uint32_t>(static_cast<uint16_t>(state.vi[is])) & 0xffff) == (state.mac_visible & 0xffff)) ? 1 : 0;
            break;
        }
        case 0x1A: { // FMAND it, is
            const uint32_t it = (instr >> 16) & 0xf, is = (instr >> 11) & 0xf;
            if (it != 0) state.vi[it] = static_cast<int16_t>(static_cast<uint16_t>(state.vi[is]) & (state.mac_visible & 0xffff));
            break;
        }
        case 0x1B: { // FMOR it, is
            const uint32_t it = (instr >> 16) & 0xf, is = (instr >> 11) & 0xf;
            if (it != 0) state.vi[it] = static_cast<int16_t>(static_cast<uint16_t>(state.vi[is]) | (state.mac_visible & 0xffff));
            break;
        }
        // Clip flag tests, on the flag as it was 4 instructions ago (CLIP's latency): FCGET its
        // low 12 bits, FCEQ / FCAND / FCOR (vi1, the 24-bit immediate) equal, any of the masked
        // flags set, all the flags outside the mask set; FCSET writes it.
        case 0x1c: { // FCGET it
            const uint32_t it = (instr >> 16) & 0xf;
            if (it != 0) state.vi[it] = static_cast<int16_t>(state.clip_visible & 0xfff);
            break;
        }
        case 0x10: { // FCEQ vi1, imm24
            state.vi[1] = (state.clip_visible & 0xffffff) == (instr & 0xffffff) ? 1 : 0;
            break;
        }
        case 0x12: { // FCAND vi1, imm24
            state.vi[1] = (state.clip_visible & (instr & 0xffffff)) != 0 ? 1 : 0;
            break;
        }
        case 0x13: { // FCOR vi1, imm24
            state.vi[1] = ((state.clip_visible | (instr & 0xffffff)) & 0xffffff) == 0xffffff ? 1 : 0;
            break;
        }
        case 0x11: { // FCSET imm24
            state.clipflag = instr & 0xffffff;
            break;
        }
        case 0x20: { // B
            branch_taken = true;
            branch_target = current_pc + 1 + imm11;
            break;
        }
        case 0x21: { // BAL
            if (It != 0) state.vi[It] = current_pc + 2;
            branch_taken = true;
            branch_target = current_pc + 1 + imm11;
            break;
        }
        case 0x24: { // JR
            branch_taken = true;
            branch_target = state.vi[Is];
            break;
        }
        case 0x25: { // JALR
            if (It != 0) state.vi[It] = current_pc + 2;
            branch_taken = true;
            branch_target = state.vi[Is];
            break;
        }
        case 0x28: { // IBEQ
            if (state.vi[Is] == state.vi[It]) {
                branch_taken = true;
                branch_target = current_pc + 1 + imm11;
            }
            break;
        }
        case 0x29: { // IBNE
            if (state.vi[Is] != state.vi[It]) {
                branch_taken = true;
                branch_target = current_pc + 1 + imm11;
            }
            break;
        }
        case 0x2C: { // IBLTZ
            if (state.vi[Is] < 0) {
                branch_taken = true;
                branch_target = current_pc + 1 + imm11;
            }
            break;
        }
        case 0x2D: { // IBGTZ
            if (state.vi[Is] > 0) {
                branch_taken = true;
                branch_target = current_pc + 1 + imm11;
            }
            break;
        }
        case 0x2E: { // IBLEZ
            if (state.vi[Is] <= 0) {
                branch_taken = true;
                branch_target = current_pc + 1 + imm11;
            }
            break;
        }
        case 0x2F: { // IBGEZ
            if (state.vi[Is] >= 0) {
                branch_taken = true;
                branch_target = current_pc + 1 + imm11;
            }
            break;
        }
        default:
            break;
    }
}

void VuMicroRun::start(VUState& state, const uint64_t* micromem, size_t micromem_size, uint32_t start_pc, VuNativeStep native) {
    st_ = &state;
    mem_ = micromem;
    native_ = native;
    p_ = VuPipe{};
    p_.size = micromem_size;
    p_.pc = start_pc;
    p_.halted = false;
    state.vf[0].u[0] = state.vf[0].u[1] = state.vf[0].u[2] = 0;  // (hardwired: vf0 = (0, 0, 0, 1), vi0 = 0)
    state.vf[0].f[3] = 1.0f;
    state.vi[0] = 0;
    for (uint32_t& m : p_.mac_ring) m = state.macflag;
    for (uint32_t& m : p_.status_ring) m = state.statusflag;
    for (uint32_t& m : p_.clip_ring) m = state.clipflag;
    efu::run_start(p_);
}

bool VuMicroRun::step() {
    if (p_.halted || p_.pc >= p_.size) return false;
    if (native_ != nullptr) return native_(*st_, p_);
    VUState& state = *st_;
    const uint64_t* const micromem = mem_;
    uint32_t& pc = p_.pc;
    bool& branch_pending = p_.branch_pending;
    uint32_t& branch_target = p_.branch_target;
    bool& halt_pending = p_.halt_pending;
    int& halt_delay = p_.halt_delay;
    bool& halted = p_.halted;
    uint32_t* const mac_ring = p_.mac_ring;
    uint64_t& issued = p_.issued;
    bool& q_pending = p_.q_pending;
    float& q_next = p_.q_next;
    uint64_t& q_ready = p_.q_ready;
    int& kick_delay = p_.kick_delay;
    uint32_t& kick_addr = p_.kick_addr;
    auto do_kick = [&state](uint32_t addr) {
        if (state.xgkick_hook) state.xgkick_hook(addr);
        else vu_execute_xgkick(state, addr, state.xgkick_primitives);
    };
        state.mac_visible = mac_ring[issued & 3];  // value after instruction (issued - 4)
        state.status_visible = p_.status_ring[issued & 3];
        state.clip_visible = p_.clip_ring[issued & 3];
        if (q_pending && issued >= q_ready) {
            state.q = q_next;
            q_pending = false;
        }
        uint64_t instr = micromem[pc];
        static const bool pctrace = std::getenv("RAC3_VU_PCTRACE") != nullptr;
        if (pctrace)
            std::fprintf(stderr, "[vu] %03x vi1 %x vi2 %x vi9 %x vi10 %x vi11 %x vi12 %x vi13 %x vi15 %x\n", pc, static_cast<uint16_t>(state.vi[1]),
                         static_cast<uint16_t>(state.vi[2]), static_cast<uint16_t>(state.vi[9]), static_cast<uint16_t>(state.vi[10]),
                         static_cast<uint16_t>(state.vi[11]), static_cast<uint16_t>(state.vi[12]), static_cast<uint16_t>(state.vi[13]),
                         static_cast<uint16_t>(state.vi[15]));
        uint32_t upper = (uint32_t)(instr >> 32);
        uint32_t lower = (uint32_t)(instr & 0xFFFFFFFF);
        const uint32_t lower_special = (lower & 0x3) | ((lower >> 4) & 0x7c);
        const bool lower_is_efu = (upper & 0x80000000) == 0 && (lower & 0x80000000) != 0 && (lower & 0x3c) == 0x3c &&
                                  (lower_special == 0x38 || lower_special == 0x39 || lower_special == 0x3a || lower_special == 0x3b);
        if (lower_is_efu && q_pending) {  // the EFU busy: wait for the previous result
            state.q = q_next;
            q_pending = false;
        }
        const float q_before = state.q;
        // upper and lower both read the registers as they were before this instruction
        const std::array<VUVector, 32> vf_before = state.vf;
        // The integer branch hazard: a conditional branch (IBEQ ... IBGEZ) right after an instruction that wrote an integer register it
        // tests sees the register's value from before that write. Established by the world's shrub program (0x103570 ... the strip loop's
        // `mtir vi4, vf12w` / `ibltz vi4`: with the new value the last vertex of every strip is never written). Writers by class (RAC3_VU_HZ=<mask>
        // changes the set, testing): 1 integer ALU (IADD / ISUB / IADDI / IAND / IOR / IADDIU / ISUBIU: assumed, no program of the game has such a
        // pair), 2 MTIR (needed), 4 ILW / ILWR, 8 the pointer update of LQI / SQI / LQD / SQD, 16 the flag reads (FSEQ ... FCGET: 28 of them sit
        // right before a branch in the tfrag / tie programs, which need the new value). JR / JALR read the new value (the moby code: `iaddiu vi1,
        // vi3, 5` / `jalr vi15, vi1`).
        static const uint32_t hz_mask = std::getenv("RAC3_VU_HZ") != nullptr ? static_cast<uint32_t>(std::strtoul(std::getenv("RAC3_VU_HZ"), nullptr, 0)) : 3;
        const std::array<int16_t, 16> vi_before = state.vi;
        int hz_swapped = -1;
        if (hz_mask != 0 && p_.vi_hz_reg >= 0 && (upper & 0x80000000) == 0 && (lower & 0x80000000) == 0) {
            const uint32_t bop = (lower >> 25) & 0x7f;
            if (bop >= 0x28 && bop <= 0x2f) {
                const int bs = static_cast<int>((lower >> 11) & 15), bt = static_cast<int>((lower >> 16) & 15);
                if (bs == p_.vi_hz_reg || ((bop == 0x28 || bop == 0x29) && bt == p_.vi_hz_reg)) {
                    hz_swapped = p_.vi_hz_reg;
                    state.vi[static_cast<size_t>(hz_swapped)] = p_.vi_hz_old;
                }
            }
        }

        bool branch_taken_this_cycle = false;
        uint32_t new_branch_target = 0;

        // Check for E-bit (halts after the next instruction)
        if ((upper & 0x40000000) != 0 && !halt_pending) {
            halt_pending = true;
            halt_delay = 2;
        }

                        bool update_i_reg = false;
        uint32_t new_i_reg = 0;

        // I-bit check (LOI)
        if ((upper & 0x80000000) != 0) {
            // Lower 32 bits are immediate float for I register
            update_i_reg = true;
            new_i_reg = lower;
        } else {
            // Execute lower instruction

            if ((lower & 0x80000000) != 0 && (lower & 0x3c) == 0x3c) {  // lower special2 (funct 0x3c..0x3f); special1 (IADD, IAND...) below
                uint32_t op_special = (lower & 0x3) | ((lower >> 4) & 0x7c);
                if (op_special == 0x31) { // MR32 (rotated from a copy: fs may be ft)
                    const uint32_t fs = (lower >> 11) & 0x1f, ft = (lower >> 16) & 0x1f;
                    const VUVector src = state.vf[fs];
                    if (ft != 0)
                        for (int l = 0; l < 4; ++l)
                            if (((lower >> (24 - l)) & 1) != 0) state.vf[ft].u[l] = src.u[(l + 1) & 3];
                } else if (op_special == 0x6C) { // XGKICK
                    uint32_t Is = (lower >> 11) & 0xf;
                    if (kick_delay != 0) do_kick(kick_addr);
                    kick_addr = static_cast<uint16_t>(state.vi[Is]);
                    kick_delay = 2;
                } else if (op_special == efu::kMfp) { // MFP.dest ft, P (runtime/vu/vu_efu.h)
                    const uint32_t ft = (lower >> 16) & 0x1f;
                    const uint32_t pv = efu::mfp(state, p_, issued);
                    if (ft != 0)
                        for (int l = 0; l < 4; ++l)
                            if (((lower >> (24 - l)) & 1) != 0) state.vf[ft].u[l] = pv;
                } else if (efu::is_op(op_special)) { // ESADD ... EEXP: P later (runtime/vu/vu_efu.h)
                    efu::issue(state, p_, issued, op_special, state.vf[(lower >> 11) & 0x1f], (lower >> 21) & 3);
                } else if (op_special == efu::kWaitp) { // WAITP
                    efu::waitp(state, p_, issued);
                } else if (op_special == 0x68) { // XTOP it: VIF1's TOP
                    const uint32_t It = (lower >> 16) & 0xf;
                    if (It != 0) state.vi[It] = static_cast<int16_t>(state.xtop & 0x3ff);
                } else if (op_special >= 0x3C && op_special <= 0x43) {
                    uint32_t fs = (lower >> 11) & 0x1f;
                    uint32_t rt = (lower >> 16) & 0x1f;
                    uint32_t It = rt & 0xf;
                    uint32_t Is = fs & 0xf;
                    uint32_t Fsf = (lower >> 21) & 3;
                    bool dest_x = (lower >> 24) & 1;
                    bool dest_y = (lower >> 23) & 1;
                    bool dest_z = (lower >> 22) & 1;
                    bool dest_w = (lower >> 21) & 1;
                    
                    switch (op_special) {
                        case 0x3C: { // MTIR
                            if (It != 0) {
                                uint32_t raw_val = state.vf[fs].u[Fsf];
                                state.vi[It] = (int16_t)(raw_val & 0xffff);
                            }
                            break;
                        }
                        case 0x3D: { // MFIR
                            if (rt != 0) {
                                int32_t val = (int32_t)state.vi[Is];
                                uint32_t val_u; std::memcpy(&val_u, &val, 4);
                                if (dest_x) state.vf[rt].u[0] = val_u;
                                if (dest_y) state.vf[rt].u[1] = val_u;
                                if (dest_z) state.vf[rt].u[2] = val_u;
                                if (dest_w) state.vf[rt].u[3] = val_u;
                            }
                            break;
                        }
                        case 0x3E: { // ILWR
                            if (It != 0) {
                                uint32_t addr = (uint32_t)state.vi[Is] * 16;
                                uint16_t* ptr = (uint16_t*)&state.mem[addr & 0x3fff];
                                if (dest_x) state.vi[It] = (int16_t)ptr[0];
                                if (dest_y) state.vi[It] = (int16_t)ptr[2];
                                if (dest_z) state.vi[It] = (int16_t)ptr[4];
                                if (dest_w) state.vi[It] = (int16_t)ptr[6];
                            }
                            break;
                        }
                        case 0x3F: { // ISWR
                            uint32_t addr = (uint32_t)state.vi[Is] * 16;
                            uint16_t* ptr = (uint16_t*)&state.mem[addr & 0x3fff];
                            if (dest_x) { ptr[0] = (uint16_t)state.vi[It]; ptr[1] = 0; }
                            if (dest_y) { ptr[2] = (uint16_t)state.vi[It]; ptr[3] = 0; }
                            if (dest_z) { ptr[4] = (uint16_t)state.vi[It]; ptr[5] = 0; }
                            if (dest_w) { ptr[6] = (uint16_t)state.vi[It]; ptr[7] = 0; }
                            break;
                        }
                        case 0x40: { // RNEXT
                            if (rt != 0) {
                                advance_lfsr(state);
                                uint32_t r_u; std::memcpy(&r_u, &state.r, 4);
                                if (dest_x) state.vf[rt].u[0] = r_u;
                                if (dest_y) state.vf[rt].u[1] = r_u;
                                if (dest_z) state.vf[rt].u[2] = r_u;
                                if (dest_w) state.vf[rt].u[3] = r_u;
                            }
                            break;
                        }
                        case 0x41: { // RGET
                            if (rt != 0) {
                                uint32_t r_u; std::memcpy(&r_u, &state.r, 4);
                                if (dest_x) state.vf[rt].u[0] = r_u;
                                if (dest_y) state.vf[rt].u[1] = r_u;
                                if (dest_z) state.vf[rt].u[2] = r_u;
                                if (dest_w) state.vf[rt].u[3] = r_u;
                            }
                            break;
                        }
                        case 0x42: { // RINIT
                            state.r = ps2_clamp_operand(0x3f800000 | (state.vf[fs].u[Fsf] & 0x007fffff));
                            break;
                        }
                        case 0x43: { // RXOR
                            uint32_t r_u; std::memcpy(&r_u, &state.r, 4);
                            state.r = ps2_clamp_operand(0x3f800000 | ((r_u ^ state.vf[fs].u[Fsf]) & 0x007fffff));
                            break;
                        }
                    }
                } else {
                    // lower1: reuse execute_cop2_instruction by prepending 0x4A000000
                    execute_cop2_instruction(state, 0x4A000000 | (lower & 0x01FFFFFF), nullptr, false);
                }
            } else if ((lower & 0x80000000) != 0) {
                // lower special1: reuse execute_cop2_instruction by prepending 0x4A000000
                execute_cop2_instruction(state, 0x4A000000 | (lower & 0x01FFFFFF), nullptr, false);
            } else {

                // lower2: custom decode
                execute_lower2_instruction(state, lower, pc, new_branch_target, branch_taken_this_cycle);
            }
        }

        if (lower_is_efu) {  // its result lands later
            q_next = state.q;
            state.q = q_before;
            q_pending = lower_special != 0x3b;
            q_ready = issued + (lower_special == 0x3a ? 13 : 7);
            if (lower_special == 0x3b) state.q = q_before;  // WAITQ
        }
        if (hz_swapped >= 0) state.vi[static_cast<size_t>(hz_swapped)] = vi_before[static_cast<size_t>(hz_swapped)];
        if (hz_mask != 0) {  // (this instruction's own write, for the next instruction's branch)
            int wreg = -1;
            if ((upper & 0x80000000) == 0) {
                if ((lower & 0x80000000) != 0) {
                    const uint32_t fn = lower & 0x3f;
                    if ((fn & 0x3c) == 0x3c) {
                        const uint32_t o2 = (lower & 3) | ((lower >> 4) & 0x7c);
                        if (o2 == 0x3c && (hz_mask & 2)) wreg = static_cast<int>((lower >> 16) & 15);
                        else if (o2 == 0x3e && (hz_mask & 4)) wreg = static_cast<int>((lower >> 16) & 15);
                        else if ((o2 == 0x34 || o2 == 0x36) && (hz_mask & 8)) wreg = static_cast<int>((lower >> 11) & 15);
                        else if ((o2 == 0x35 || o2 == 0x37) && (hz_mask & 8)) wreg = static_cast<int>((lower >> 16) & 15);
                    } else if (hz_mask & 1) {
                        if (fn == 0x30 || fn == 0x31 || fn == 0x34 || fn == 0x35) wreg = static_cast<int>((lower >> 6) & 15);
                        else if (fn == 0x32) wreg = static_cast<int>((lower >> 16) & 15);
                    }
                } else {
                    const uint32_t lop = (lower >> 25) & 0x7f;
                    if ((lop == 0x08 || lop == 0x09) && (hz_mask & 1)) wreg = static_cast<int>((lower >> 16) & 15);
                    else if (lop == 0x04 && (hz_mask & 4)) wreg = static_cast<int>((lower >> 16) & 15);
                    else if ((lop == 0x14 || lop == 0x16 || lop == 0x17 || lop == 0x18 || lop == 0x1a || lop == 0x1b || lop == 0x1c) && (hz_mask & 16)) wreg = static_cast<int>((lower >> 16) & 15);
                }
            }
            if (wreg > 0) {
                p_.vi_hz_reg = wreg;
                p_.vi_hz_old = vi_before[static_cast<size_t>(wreg)];
            } else {
                p_.vi_hz_reg = -1;
            }
        }
        // Execute upper instruction (reusing COP2 macro logic) on the registers before the
        // lower's writes; a lane the lower wrote keeps the lower's value.
        // Bit 25-31 are discarded by using 0x01FFFFFF, then we add 0x4A000000 to set COP2 opcode + bit 25 (fmt >= 16)
        const std::array<VUVector, 32> vf_lower = state.vf;
        state.vf = vf_before;
        execute_cop2_instruction(state, 0x4A000000 | (upper & 0x01FFFFFF), nullptr, false);
        for (int r = 1; r < 32; ++r)
            for (int l = 0; l < 4; ++l)
                if (vf_lower[r].u[l] != vf_before[r].u[l]) state.vf[r].u[l] = vf_lower[r].u[l];
        mac_ring[issued & 3] = state.macflag;
        p_.status_ring[issued & 3] = state.statusflag;
        p_.clip_ring[issued & 3] = state.clipflag;
        ++issued;
        if (kick_delay != 0 && --kick_delay == 0) do_kick(kick_addr);

        if (update_i_reg) {
            std::memcpy(&state.i, &new_i_reg, 4);
        }

        if (branch_pending) {
            pc = branch_target;
            branch_pending = false;
        } else {
            pc++;
        }

        if (branch_taken_this_cycle) {
            branch_pending = true;
            branch_target = new_branch_target & p_.pc_mask;
        }

        if (halt_pending) {
            halt_delay--;
            if (halt_delay == 0) {
                halted = true;
            }
        }
        return !halted && pc < p_.size;
}

void VuMicroRun::finish() {
    if (st_ == nullptr) return;
    if (p_.kick_delay != 0) {
        if (st_->xgkick_hook) st_->xgkick_hook(p_.kick_addr);
        else vu_execute_xgkick(*st_, p_.kick_addr, st_->xgkick_primitives);
        p_.kick_delay = 0;
    }
    if (p_.q_pending) {
        st_->q = p_.q_next;
        p_.q_pending = false;
    }
    efu::run_finish(*st_, p_);  // (P: the op in flight lands)
    p_.halted = true;
}

void execute_microprogram(VUState& state, const uint64_t* micromem, size_t micromem_size, uint32_t start_pc,
                          uint64_t max_instructions, VuNativeStep native) {
    VuMicroRun run;
    run.start(state, micromem, micromem_size, start_pc, native);
    for (uint64_t executed = 0; ++executed <= max_instructions && run.step();) {
    }
    run.finish();
}

} // namespace rac3
