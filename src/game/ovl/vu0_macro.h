// VU0's macro mode for the hand ports of hand-written EE code (rac1-native-game's vu0_macro.h, reworked): each operation
// by its name and its fields (destination lanes, registers, broadcast lane), run as the generated code runs it
// (src/game/lib/ee_regs.h cop2_k: the VU interpreter's own routine, the FMAC operations four lanes at once with the same
// results and flags; a running micro program drained first), so a port's VU0 state is the original's bit for bit.
//
//   vu0m::mulbc<XYZ, 24, 24, 1, x>()   vmulx.xyz vf24,vf24,vf1
//   vu0m::maddabc<XYZW, 26, 2, y>()    vmadday.xyzw ACC,vf26,vf2
//   vu0m::div<0, w, 4, w>()            vdiv Q,vf0w,vf4w
// Host helpers (no address of the game: not an input of the generators).
#ifndef RAC3_GAME_OVL_VU0_MACRO_H
#define RAC3_GAME_OVL_VU0_MACRO_H

#include <game/lib/ee_regs.h>

#include <cstdint>

namespace rac3::vu0m {

// destination lanes
inline constexpr unsigned X = 8, Y = 4, Z = 2, W = 1, XY = 12, XZ = 10, XW = 9, YZ = 6, ZW = 3, XYZ = 14, XYZW = 15;
// a broadcast or a field's lane
enum Lane : int { x = 0, y = 1, z = 2, w = 3 };

namespace detail {
constexpr uint32_t s1(unsigned d, int fd, int fs, int ft, uint32_t fn) {
    return 0x4a000000u | (d << 21) | (static_cast<uint32_t>(ft) << 16) | (static_cast<uint32_t>(fs) << 11) | (static_cast<uint32_t>(fd) << 6) | fn;
}
constexpr uint32_t s2(unsigned d, int fs, int ft, uint32_t op) {
    return 0x4a000000u | (d << 21) | (static_cast<uint32_t>(ft) << 16) | (static_cast<uint32_t>(fs) << 11) | ((op >> 2) << 6) | 0x3cu | (op & 3u);
}
template <uint32_t W_>
inline void op() {
    eer::Q128 none;
    eer::cop2_k<W_>(none);
}
}  // namespace detail

// ---- to a VF register: fd = fs <op> ft (bc: ft's lane L; q / i: Q / I) ----
template <unsigned D, int FD, int FS, int FT> inline void add() { detail::op<detail::s1(D, FD, FS, FT, 0x28)>(); }
template <unsigned D, int FD, int FS, int FT> inline void madd() { detail::op<detail::s1(D, FD, FS, FT, 0x29)>(); }
template <unsigned D, int FD, int FS, int FT> inline void mul() { detail::op<detail::s1(D, FD, FS, FT, 0x2a)>(); }
template <unsigned D, int FD, int FS, int FT> inline void max() { detail::op<detail::s1(D, FD, FS, FT, 0x2b)>(); }
template <unsigned D, int FD, int FS, int FT> inline void sub() { detail::op<detail::s1(D, FD, FS, FT, 0x2c)>(); }
template <unsigned D, int FD, int FS, int FT> inline void msub() { detail::op<detail::s1(D, FD, FS, FT, 0x2d)>(); }
template <int FD, int FS, int FT> inline void opmsub() { detail::op<detail::s1(XYZ, FD, FS, FT, 0x2e)>(); }
template <unsigned D, int FD, int FS, int FT> inline void mini() { detail::op<detail::s1(D, FD, FS, FT, 0x2f)>(); }
template <unsigned D, int FD, int FS, int FT, int L> inline void addbc() { detail::op<detail::s1(D, FD, FS, FT, 0x00 + L)>(); }
template <unsigned D, int FD, int FS, int FT, int L> inline void subbc() { detail::op<detail::s1(D, FD, FS, FT, 0x04 + L)>(); }
template <unsigned D, int FD, int FS, int FT, int L> inline void maddbc() { detail::op<detail::s1(D, FD, FS, FT, 0x08 + L)>(); }
template <unsigned D, int FD, int FS, int FT, int L> inline void msubbc() { detail::op<detail::s1(D, FD, FS, FT, 0x0c + L)>(); }
template <unsigned D, int FD, int FS, int FT, int L> inline void maxbc() { detail::op<detail::s1(D, FD, FS, FT, 0x10 + L)>(); }
template <unsigned D, int FD, int FS, int FT, int L> inline void minibc() { detail::op<detail::s1(D, FD, FS, FT, 0x14 + L)>(); }
template <unsigned D, int FD, int FS, int FT, int L> inline void mulbc() { detail::op<detail::s1(D, FD, FS, FT, 0x18 + L)>(); }
template <unsigned D, int FD, int FS> inline void mulq() { detail::op<detail::s1(D, FD, FS, 0, 0x1c)>(); }
template <unsigned D, int FD, int FS> inline void addq() { detail::op<detail::s1(D, FD, FS, 0, 0x20)>(); }
template <unsigned D, int FD, int FS> inline void subq() { detail::op<detail::s1(D, FD, FS, 0, 0x24)>(); }

// ---- to ACC ----
template <unsigned D, int FS, int FT, int L> inline void addabc() { detail::op<detail::s2(D, FS, FT, 0x00 + L)>(); }
template <unsigned D, int FS, int FT, int L> inline void subabc() { detail::op<detail::s2(D, FS, FT, 0x04 + L)>(); }
template <unsigned D, int FS, int FT, int L> inline void maddabc() { detail::op<detail::s2(D, FS, FT, 0x08 + L)>(); }
template <unsigned D, int FS, int FT, int L> inline void msubabc() { detail::op<detail::s2(D, FS, FT, 0x0c + L)>(); }
template <unsigned D, int FS, int FT, int L> inline void mulabc() { detail::op<detail::s2(D, FS, FT, 0x18 + L)>(); }
template <unsigned D, int FS> inline void mulaq() { detail::op<detail::s2(D, FS, 0, 0x1c)>(); }
template <unsigned D, int FS, int FT> inline void adda() { detail::op<detail::s2(D, FS, FT, 0x28)>(); }
template <unsigned D, int FS, int FT> inline void madda() { detail::op<detail::s2(D, FS, FT, 0x29)>(); }
template <unsigned D, int FS, int FT> inline void mula() { detail::op<detail::s2(D, FS, FT, 0x2a)>(); }
template <unsigned D, int FS, int FT> inline void suba() { detail::op<detail::s2(D, FS, FT, 0x2c)>(); }
template <int FS, int FT> inline void opmula() { detail::op<detail::s2(XYZ, FS, FT, 0x2e)>(); }

// ---- conversions and moves: ft = f(fs) ----
template <unsigned D, int FT, int FS> inline void itof0() { detail::op<detail::s2(D, FS, FT, 0x10)>(); }
template <unsigned D, int FT, int FS> inline void itof4() { detail::op<detail::s2(D, FS, FT, 0x11)>(); }
template <unsigned D, int FT, int FS> inline void itof12() { detail::op<detail::s2(D, FS, FT, 0x12)>(); }
template <unsigned D, int FT, int FS> inline void itof15() { detail::op<detail::s2(D, FS, FT, 0x13)>(); }
template <unsigned D, int FT, int FS> inline void ftoi0() { detail::op<detail::s2(D, FS, FT, 0x14)>(); }
template <unsigned D, int FT, int FS> inline void ftoi4() { detail::op<detail::s2(D, FS, FT, 0x15)>(); }
template <unsigned D, int FT, int FS> inline void abs() { detail::op<detail::s2(D, FS, FT, 0x1d)>(); }
template <unsigned D, int FT, int FS> inline void move() { detail::op<detail::s2(D, FS, FT, 0x30)>(); }
template <unsigned D, int FT, int FS> inline void mr32() { detail::op<detail::s2(D, FS, FT, 0x31)>(); }
// the clip flags of fs against +-|ft.w|
template <unsigned D, int FS, int FT> inline void clipw() { detail::op<detail::s2(D, FS, FT, 0x1f)>(); }

// ---- Q: fs.FSF / ft.FTF, sqrt ft.FTF, fs.FSF / sqrt ft.FTF ----
template <int FS, int FSF, int FT, int FTF>
inline void div() { detail::op<0x4a000000u | (static_cast<uint32_t>(FTF) << 23) | (static_cast<uint32_t>(FSF) << 21) | detail::s2(0, FS, FT, 0x38)>(); }
template <int FT, int FTF>
inline void sqrt() { detail::op<0x4a000000u | (static_cast<uint32_t>(FTF) << 23) | detail::s2(0, 0, FT, 0x39)>(); }
template <int FS, int FSF, int FT, int FTF>
inline void rsqrt() { detail::op<0x4a000000u | (static_cast<uint32_t>(FTF) << 23) | (static_cast<uint32_t>(FSF) << 21) | detail::s2(0, FS, FT, 0x3a)>(); }
inline void waitq() { detail::op<detail::s2(0, 0, 0, 0x3b)>(); }
inline void nop() { detail::op<detail::s2(0, 0, 0, 0x2f)>(); }

// ---- the EE's side: a GPR to / from a VF register, a control register; a VF register from / to EE memory ----
template <int VF> inline void qmfc2(eer::Q128& rt) { eer::cop2_k<0x48200000u | (1u << 16) | (static_cast<uint32_t>(VF) << 11)>(rt); }
template <int VF> inline void qmtc2(eer::Q128 rt) { eer::cop2_k<0x48a00000u | (1u << 16) | (static_cast<uint32_t>(VF) << 11)>(rt); }
template <int REG> inline void cfc2(eer::Q128& rt) { eer::cop2_k<0x48400000u | (1u << 16) | (static_cast<uint32_t>(REG) << 11)>(rt); }
inline void lqc2(int vf, uint32_t a) { eer::lqc2_(vf, a); }
inline void sqc2(uint32_t a, int vf) { eer::sqc2_(a, vf); }

// The words the helpers build, against instructions of the listing (tools/codegen/r5900dis.py's text)
static_assert(detail::s1(XYZ, 24, 24, 1, 0x18) == 0x4bc1c618u);         // vmulx.xyz vf24,vf24,vf1
static_assert(detail::s1(W, 2, 0, 0, 0x1c) == 0x4a20009cu);             // vmulq.w vf2,vf0,Q
static_assert(detail::s2(XYZW, 29, 15, 0x09) == 0x4befe8bdu);           // vmadday.xyzw ACC,vf29,vf15
static_assert(detail::s2(XZ, 9, 9, 0x12) == 0x4b49493eu);               // vitof12.xz vf9,vf9
static_assert((detail::s2(0, 0, 4, 0x38) | (3u << 23) | (3u << 21)) == 0x4be403bcu);  // vdiv Q,vf0w,vf4w
static_assert((detail::s2(0, 0, 5, 0x3a) | (0u << 23) | (3u << 21)) == 0x4a6503beu);  // vrsqrt Q,vf0w,vf5x

}  // namespace rac3::vu0m

#endif
