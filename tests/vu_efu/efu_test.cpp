// tests/vu_efu/efu_test.cpp (M33): VU1's EFU (runtime/vu/vu_efu.h) against the VU manual's definitions, and its timing on the VU interpreter
// (latency, the unit busy, MFP's lanes, WAITP, the landing at the run's end, an upper op in MFP's bundle). Not in the CMake build (a
// configure change is avoided); built against the runtime library:
//   g++ -std=c++20 -O2 -ffp-contract=off -I. tests/vu_efu/efu_test.cpp build/librac3_runtime.a -o <scratch>/efu_test && <scratch>/efu_test
#include <runtime/vu/vu_efu.h>
#include <runtime/vu/vu_interpreter.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace rac3;

static int fails = 0, checks = 0;
static float F(uint32_t u) { float f; std::memcpy(&f, &u, 4); return f; }
static uint32_t U(float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }
static VUVector V(float x, float y, float z, float w) { VUVector v; v.f[0] = x; v.f[1] = y; v.f[2] = z; v.f[3] = w; return v; }
static void eq(const char* what, uint32_t got, uint32_t want) {
    ++checks;
    if (got != want) { ++fails; std::printf("FAIL %s: %08x (%g) want %08x (%g)\n", what, got, F(got), want, F(want)); }
}
static void near(const char* what, uint32_t got, double want, double ulps = 1) {
    ++checks;
    const float g = F(got), w = static_cast<float>(want);
    const double d = std::fabs(static_cast<double>(g) - want), u = std::fabs(std::nextafter(w, 2 * w + 1) - w);
    if (!(d <= ulps * u)) { ++fails; std::printf("FAIL %s: %.9g want %.9g\n", what, g, want); }
}

// micro code: lower special2 op2 with fs / ft / dest / fsf
static uint32_t l2(uint32_t op2, uint32_t fs, uint32_t ft = 0, uint32_t dest = 0, uint32_t fsf = 0) {
    return 0x80000000u | (dest << 21) | (fsf << 21) | (ft << 16) | (fs << 11) | ((op2 >> 2) << 6) | 0x3cu | (op2 & 3);
}
constexpr uint32_t kUNop = 0x000002ffu, kLNop = 0x8000033cu, kE = 0x40000000u;
static uint64_t I(uint32_t up, uint32_t lo) { return (static_cast<uint64_t>(up) << 32) | lo; }
static uint32_t mfp(uint32_t ft, uint32_t dest) { return l2(efu::kMfp, 0, ft, dest); }

struct Prog {
    std::vector<uint64_t> w;
    void nop(int n = 1) { while (n-- > 0) w.push_back(I(kUNop, kLNop)); }
    void lo(uint32_t l) { w.push_back(I(kUNop, l)); }
    void end() { w.push_back(I(kUNop | kE, kLNop)); w.push_back(I(kUNop, kLNop)); }
};
static VUState run(const Prog& p, VUState s) {
    execute_microprogram(s, p.w.data(), p.w.size(), 0);
    return s;
}

int main() {
    using namespace efu;
    const VUVector a = V(3, 4, 12, 100);
    // ---- arithmetic (the manual's definitions)
    eq("ESADD 3 4 12", compute(kEsadd, a, 0), U(169));
    eq("ERSADD", compute(kErsadd, a, 0), U(1.0f / 169));
    eq("ELENG", compute(kEleng, a, 0), U(13));
    eq("ERLENG", compute(kErleng, a, 0), U(1.0f / 13));
    eq("ESUM", compute(kEsum, a, 0), U(119));
    eq("ESUM order x+y+z+w", compute(kEsum, V(1e8f, 1, -1e8f, 1), 0), U(((1e8f + 1.0f) + -1e8f) + 1.0f));
    eq("ESQRT z", compute(kEsqrt, a, 2), U(std::sqrt(12.0f)));
    eq("ESQRT negative: |x|", compute(kEsqrt, V(-16, 0, 0, 0), 0), U(4));
    eq("ERSQRT w", compute(kErsqrt, a, 3), U(0.1f));
    eq("ERCPR y", compute(kErcpr, a, 1), U(0.25f));
    eq("ERCPR 0", compute(kErcpr, V(0, 0, 0, 0), 0), 0x7f7fffffu);
    eq("ERCPR -0", compute(kErcpr, V(-0.0f, 0, 0, 0), 0), 0xff7fffffu);
    eq("ERSADD 0", compute(kErsadd, V(0, 0, 0, 5), 0), 0x7f7fffffu);
    near("EATANxy (1, 1)", compute(kEatanxy, V(1, 1, 0, 0), 0), M_PI / 4);
    near("EATANxz (2, 0, 1)", compute(kEatanxz, V(2, 0, 1, 0), 0), std::atan(0.5));
    near("EATAN 1", compute(kEatan, V(0, 1, 0, 0), 1), M_PI / 4);
    near("ESIN pi/6", compute(kEsin, V(0, 0, static_cast<float>(M_PI / 6), 0), 2), std::sin(static_cast<float>(M_PI / 6)));
    eq("EEXP 0", compute(kEexp, V(0, 0, 0, 0), 0), U(1));
    near("EEXP 1 = e^-1", compute(kEexp, V(1, 0, 0, 0), 0), std::exp(-1.0));
    eq("ESADD overflow: largest float", compute(kEsadd, V(3e38f, 0, 0, 0), 0), 0x7f7fffffu);
    eq("ESUM Inf operand clamped", compute(kEsum, V(F(0x7f800000u), 0, 0, 0), 0), 0x7f7fffffu);
    eq("ESADD denormal operand = 0", compute(kEsadd, V(F(0x00000001u), 0, 0, 0), 0), 0);
    // ---- latencies
    for (uint32_t op : {kEsadd, kErsadd, kEleng, kErleng, kEatanxy, kEatanxz, kEsum, kEsqrt, kErsqrt, kErcpr, kEsin, kEatan, kEexp}) {
        const int L = latency(op);
        for (int d : {L - 1, L}) {  // MFP d instructions after the op: the old P, then the result
            Prog p;
            p.lo(l2(op, 1, 0, 0, 0));
            p.nop(d - 1);
            p.lo(mfp(2, 0xf));
            p.end();
            VUState s{};
            s.vf[1] = V(0.5f, 0.25f, 2, 3);
            std::memcpy(&s.p, "\x11\x11\x11\x11", 4);
            const VUState r = run(p, s);
            char what[64];
            std::snprintf(what, sizeof what, "op %02x MFP at +%d", op, d);
            eq(what, r.vf[2].u[0], d < L ? 0x11111111u : compute(op, s.vf[1], 0));
            eq("P at the end", U(r.p), compute(op, s.vf[1], 0));
        }
    }
    // ---- the unit busy: a second op before the first's result: the first's result is P from the next instruction on
    {
        Prog p;
        p.lo(l2(kEsum, 1));       // 0: ESUM (12)
        p.nop(4);                 // 1..4
        p.lo(l2(kEsadd, 3));      // 5: ESADD (11), the unit busy
        p.lo(mfp(4, 0x8));        // 6: the ESUM's result (x)
        p.nop(8);                 // 7..14
        p.lo(mfp(5, 0x4));        // 15: still the ESUM's (y)
        p.lo(mfp(6, 0x2));        // 16 = 5 + 11: the ESADD's (z)
        p.end();
        VUState s{};
        s.vf[1] = V(1, 2, 3, 4);
        s.vf[3] = V(1, 1, 1, 0);
        s.vf[5].u[1] = s.vf[6].u[2] = 0xdeadbeefu;
        const VUState r = run(p, s);
        eq("busy: MFP after the 2nd op", r.vf[4].u[0], U(10));
        eq("busy: MFP 10 after the 2nd op: the 1st's", r.vf[5].u[1], U(10));
        eq("busy: MFP 11 after the 2nd op: the 2nd's", r.vf[6].u[2], U(3));
        eq("busy: MFP lanes (others untouched)", r.vf[4].u[1], 0);
    }
    // ---- WAITP: the result at once
    {
        Prog p;
        p.lo(l2(kEleng, 1));
        p.lo(l2(kWaitp, 0));
        p.lo(mfp(2, 0xf));
        p.end();
        VUState s{};
        s.vf[1] = V(3, 4, 0, 0);
        const VUState r = run(p, s);
        eq("WAITP then MFP", r.vf[2].u[3], U(5));
    }
    // ---- MFP into vf0: nothing; an upper op in MFP's bundle: reads the old register, MFP's lanes kept
    {
        Prog p;
        p.lo(l2(kEsum, 1));
        p.nop(12);
        p.lo(mfp(0, 0xf));
        p.w.push_back(I((0xfu << 21) | (3u << 16) | (2u << 11) | (2u << 6) | 0x28u, mfp(2, 0x1)));  // ADD.xyzw vf2, vf2, vf3 | MFP.w vf2, P
        p.end();
        VUState s{};
        s.vf[1] = V(1, 1, 1, 1);
        s.vf[2] = V(10, 20, 30, 40);
        s.vf[3] = V(1, 1, 1, 1);
        const VUState r = run(p, s);
        eq("vf0 untouched", r.vf[0].u[0], 0);
        eq("bundle: x from ADD", r.vf[2].u[0], U(11));
        eq("bundle: z from ADD", r.vf[2].u[2], U(31));
        eq("bundle: w from MFP", r.vf[2].u[3], U(4));
    }
    // ---- the run's last op lands at its end; a new run starts with that P (and nothing in flight)
    {
        Prog p;
        p.lo(l2(kEsadd, 1));
        p.end();  // (2 more instructions: the result not due yet)
        VUState s{};
        s.vf[1] = V(1, 2, 2, 0);
        VUState r = run(p, s);
        eq("landed at the run's end", U(r.p), U(9));
        Prog q;
        q.lo(mfp(2, 0xf));
        q.end();
        r = run(q, r);
        eq("next run's MFP", r.vf[2].u[1], U(9));
    }
    std::printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
