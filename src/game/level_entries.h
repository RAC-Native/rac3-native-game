// Level 1's generated entries the hand ports call (tools/codegen/gen/mkall/level1.json), for any level: on level 1 the
// entry itself (a direct call, as before), on another level its copy there, a helper of that level's unit (the uniform ABI,
// through the dispatcher at its address by the level map, src/game/level_map.h). An entry keeps the ABI (no register of
// the exchange in or out, tools/codegen/README.md "A helper made an entry"), so its copy called with the same arguments
// (32-bit ones sign-extended, as the EE's registers hold them) does what the entry does.
//
// Host code: no `orig:` line (not an input of the generators). Written from level1.json's entries and their declarations
// (the headers below); a new entry the ports call gets its line here.
#ifndef RAC3_GAME_LEVEL_ENTRIES_H
#define RAC3_GAME_LEVEL_ENTRIES_H

#include <game/dispatch.h>
#include <game/level_map.h>
#include <game/math/vecmath.h>
#include <game/ovl/moby_pass.h>
#include <game/render/packet.h>
#include <game/render/render_frame.h>

#include <cstdint>

namespace rac3::lve {

inline bool one() { return dispatch_overlay() == 1; }
inline uint64_t ia(int32_t v) { return static_cast<uint64_t>(static_cast<int64_t>(v)); }
inline uint64_t ia(uint32_t v) { return static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(v))); }
inline uint64_t ia(int64_t v) { return static_cast<uint64_t>(v); }
inline uint64_t ia(uint64_t v) { return v; }
template <uint32_t A>
inline eer::TrRet tr(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3,
                     float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    return dispatch_tr(LV(A), a0, a1, a2, a3, t0, t1, t2, t3, 0.0f, f12, f13, f14, f15, f16, f17, f18, f19);
}

// 0x004c1e98 (src/game/render/packet.h)
inline void packet_ref(uint32_t addr, uint32_t qwc) { if (one()) ::rac3::packet_ref(addr, qwc); else tr<0x004c1e98u>(ia(addr), ia(qwc), 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x004c1fe8 (src/game/render/packet.h)
inline void packet_ad(uint32_t reg, uint64_t data) { if (one()) ::rac3::packet_ad(reg, data); else tr<0x004c1fe8u>(ia(reg), ia(data), 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x004c2a38 (src/game/render/packet.h)
inline void packet_marker_hyp(uint32_t marker) { if (one()) ::rac3::packet_marker_hyp(marker); else tr<0x004c2a38u>(ia(marker), 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x004c21c0 (src/game/render/packet.h)
inline void packet_ref_1da2f0() { if (one()) ::rac3::packet_ref_1da2f0(); else tr<0x004c21c0u>(0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x004c2220 (src/game/render/packet.h)
inline void packet_ref_1d9dc0() { if (one()) ::rac3::packet_ref_1d9dc0(); else tr<0x004c2220u>(0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x004c2280 (src/game/render/packet.h)
inline void packet_ref_1d9df0() { if (one()) ::rac3::packet_ref_1d9df0(); else tr<0x004c2280u>(0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x004130d8 (src/game/render/packet.h)
inline void packet_ref_1d0070() { if (one()) ::rac3::packet_ref_1d0070(); else tr<0x004130d8u>(0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x00412d40 (src/game/render/packet.h)
inline void packet_ref_1d07b0(int32_t alt) { if (one()) ::rac3::packet_ref_1d07b0(alt); else tr<0x00412d40u>(ia(alt), 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x004da990 (src/game/render/packet.h)
inline void packet_ref_1d0a50() { if (one()) ::rac3::packet_ref_1d0a50(); else tr<0x004da990u>(0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x004daa10 (src/game/render/packet.h)
inline void packet_ref_1d2a50() { if (one()) ::rac3::packet_ref_1d2a50(); else tr<0x004daa10u>(0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x004c1af0 (src/game/render/packet.h)
inline void vif0_send(uint32_t chain) { if (one()) ::rac3::vif0_send(chain); else tr<0x004c1af0u>(ia(chain), 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x004c1e50 (src/game/render/packet.h)
inline void dma_wait(uint32_t mask) { if (one()) ::rac3::dma_wait(mask); else tr<0x004c1e50u>(ia(mask), 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x003fe8f8 (src/game/render/render_frame.h)
inline void render_view_setup() { if (one()) ::rac3::render_view_setup(); else tr<0x003fe8f8u>(0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x00437500 (src/game/render/render_frame.h)
inline void sub_00437500() { if (one()) ::rac3::sub_00437500(); else tr<0x00437500u>(0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x003ff920 (src/game/render/render_frame.h)
inline void zones_update() { if (one()) ::rac3::zones_update(); else tr<0x003ff920u>(0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x004002a0 (src/game/render/render_frame.h)
inline void render_static_packets() { if (one()) ::rac3::render_static_packets(); else tr<0x004002a0u>(0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x00401978 (src/game/render/render_frame.h)
inline void texture_block_begin(int32_t keep) { if (one()) ::rac3::texture_block_begin(keep); else tr<0x00401978u>(ia(keep), 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x00401aa8 (src/game/render/render_frame.h)
inline void texture_block_end() { if (one()) ::rac3::texture_block_end(); else tr<0x00401aa8u>(0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x00403518 (src/game/render/render_frame.h)
inline void sub_00403518(int32_t a0) { if (one()) ::rac3::sub_00403518(a0); else tr<0x00403518u>(ia(a0), 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x004db630 (src/game/render/render_frame.h)
inline void sub_004db630() { if (one()) ::rac3::sub_004db630(); else tr<0x004db630u>(0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x00457270 (src/game/render/render_frame.h)
inline uint32_t mode_pending_is_hyp(int32_t mode) { return one() ? ::rac3::mode_pending_is_hyp(mode) : static_cast<uint32_t>(tr<0x00457270u>(ia(mode), 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f).v0); }
// 0x00403120 (src/game/render/render_frame.h)
inline void screen_bars() { if (one()) ::rac3::screen_bars(); else tr<0x00403120u>(0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x004c78d8 (src/game/render/render_frame.h)
inline void sub_004c78d8(uint32_t v) { if (one()) ::rac3::sub_004c78d8(v); else tr<0x004c78d8u>(ia(v), 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x0041d750 (src/game/render/render_frame.h)
inline void hud_draw() { if (one()) ::rac3::hud_draw(); else tr<0x0041d750u>(0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x00475248 (src/game/render/render_frame.h)
inline void sub_00475248() { if (one()) ::rac3::sub_00475248(); else tr<0x00475248u>(0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x004752b8 (src/game/render/render_frame.h)
inline void sub_004752b8(uint32_t a0) { if (one()) ::rac3::sub_004752b8(a0); else tr<0x004752b8u>(ia(a0), 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x00475280 (src/game/render/render_frame.h)
inline void sub_00475280() { if (one()) ::rac3::sub_00475280(); else tr<0x00475280u>(0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x00418f00 (src/game/render/render_frame.h)
inline void help_draw() { if (one()) ::rac3::help_draw(); else tr<0x00418f00u>(0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x00402d50 (src/game/render/render_frame.h)
inline void sub_00402d50() { if (one()) ::rac3::sub_00402d50(); else tr<0x00402d50u>(0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x004035f8 (src/game/render/render_frame.h)
inline void screen_tint(int64_t r, int64_t g, int64_t b, int64_t a) { if (one()) ::rac3::screen_tint(r, g, b, a); else tr<0x004035f8u>(ia(r), ia(g), ia(b), ia(a), 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x00403398 (src/game/render/render_frame.h)
inline void screen_flash() { if (one()) ::rac3::screen_flash(); else tr<0x00403398u>(0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x004adb20 (src/game/render/render_frame.h)
inline void world_tfrag_end() { if (one()) ::rac3::world_tfrag_end(); else tr<0x004adb20u>(0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x004af610 (src/game/render/render_frame.h)
inline void world_tie_end() { if (one()) ::rac3::world_tie_end(); else tr<0x004af610u>(0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x004a2090 (src/game/render/render_frame.h)
inline void world_shrub_end() { if (one()) ::rac3::world_shrub_end(); else tr<0x004a2090u>(0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x003febc8 (src/game/render/render_frame.h)
inline void fog_setup(uint32_t camera) { if (one()) ::rac3::fog_setup(camera); else tr<0x003febc8u>(ia(camera), 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x00437ef8 (src/game/ovl/moby_pass.h)
inline void spr_moby_fill() { if (one()) ::rac3::spr_moby_fill(); else tr<0x00437ef8u>(0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x00437f50 (src/game/ovl/moby_pass.h)
inline void spr_moby_load() { if (one()) ::rac3::spr_moby_load(); else tr<0x00437f50u>(0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x00437f20 (src/game/ovl/moby_pass.h)
inline void spr_moby_save() { if (one()) ::rac3::spr_moby_save(); else tr<0x00437f20u>(0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x00437c88 (src/game/ovl/moby_pass.h)
inline void sub_00437c88() { if (one()) ::rac3::sub_00437c88(); else tr<0x00437c88u>(0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }
// 0x0040bd58 (src/game/math/vecmath.h)
inline void mem_copy128(uint32_t dst, uint32_t src, int32_t n) { if (one()) ::rac3::mem_copy128(dst, src, n); else tr<0x0040bd58u>(ia(dst), ia(src), ia(n), 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f); }

}  // namespace rac3::lve

#endif
