// The flight between two planets in the widened view (view_widen.h view_widen_flight; docs/rendering.md "The flight between planets").
// The game flies with code of its own, in every level (its loop 0x4d3e20) and in the front end (0x3bd798: a save loaded at the title),
// whose frames do not go through the draw frame 0x4010d0: a small one (0x4d3460, the front end's 0x3bcdd8) sets the projection up and
// draws the terrain (the stars), the mobys (the ship, the planets), the lists and the particles. Here that small frame by hand, its
// projection the widened one; the passes are the game's own.
#include <render/view_widen.h>

#include <game/common.h>
#include <game/dispatch.h>
#include <game/lib/ee_regs.h>
#include <game/level_map.h>
#include <game/render/render_frame_window.h>
#include <runtime/kernel/ee_memory.h>

#include <algorithm>
#include <iterator>

namespace rac3::mrpw {
namespace {
constexpr uint32_t kFlightDraw = 0x004d3460;  // (level 1's; the hook point's key)

// The boot module's copies of what the flight's frame and the projection's set-up use (the two codes the same but for addresses:
// paired instruction by instruction), by level 1's address
constexpr lvmap::Copy kCopies[] = {
    {0x003fe8f8, 0x003865a8, 4}, {0x003febc8, 0x00386878, 4}, {0x003ffac8, 0x00387778, 4}, {0x00401978, 0x003895c8, 4}, {0x00401aa8, 0x003896f8, 4},
    {0x004024e8, 0x0038a138, 4}, {0x004025b0, 0x0038a1b0, 4}, {0x004026f0, 0x0038a2f0, 4}, {0x0040bcb8, 0x0038cfb0, 4}, {0x0040c3c8, 0x0038d3c0, 4},
    {0x0040c490, 0x0038d488, 4}, {0x004379e0, 0x003c3450, 4}, {0x00438120, 0x003c3b00, 4}, {0x0045e810, 0x003cd628, 4}, {0x004ad818, 0x003cf048, 4},
    {0x004adb20, 0x003cf2a0, 4}, {0x004adbc0, 0x003cf340, 4}, {0x004aec50, 0x003d03d0, 4}, {0x004c1af0, 0x003a9200, 4}, {0x004c1e50, 0x003a9560, 4},
    {0x004c1fe8, 0x003a96b0, 4}, {0x004c2220, 0x003a98e8, 4}, {0x004c2280, 0x003a9948, 4}, {0x004c2a38, 0x003a9ee0, 4}, {0x004d36b8, 0x003bd030, 4},
    {0x004da990, 0x003d8810, 4}, {0x004daa10, 0x003d8890, 4}, {0x004db630, 0x003d94b0, 4},
};
constexpr lvmap::Pair kGlobals[] = {
    {0x001db904, 0x001d8d04},  // the passes' bits
    {0x001dbce0, 0x001d9388}, {0x001dbcfc, 0x001d93a4},
    {0x001dfa08, 0x001d9c88}, {0x001dfa0c, 0x001d9c8c}, {0x001dfa10, 0x001d9c90},  // the draw lists' counts
    {0x001dfbdc, 0x001d9d9c}, {0x0023c180, 0x002fdc80}, {0x002eeee4, 0x00335324}, {0x002efd50, 0x00335dd0}, {0x002f3cf0, 0x001d9a90},
};
constexpr lvmap::Segment kSegments[] = {
    {0x001d6694, 0x001d6698, -0xb00},    // the mode, its sub-state
    {0x001da060, 0x001da5d0, -0x2ac0},
    {0x001e10e0, 0x001e10f4, -0x7018},   // the packet's buffers, cursor, current one
    {0x001e7600, 0x001e7900, 0x3e380},   // the projection block and its copies
    {0x002eeb40, 0x002eede0, 0x46440},   // the passes' constants
};
constexpr lvmap::LevelTable kMap = {0, kCopies, std::size(kCopies), kGlobals, std::size(kGlobals), kSegments, std::size(kSegments)};

uint64_t call(uint32_t f, uint64_t a0 = 0, uint64_t a1 = 0) { return dispatch_tr(f, a0, a1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0).v0; }
// a hook point's callee on a level (the world renderer's notes of the passes); the front end has none of them
void pass(uint32_t l1, uint32_t here, uint64_t a0 = 0) {
    if (dispatch_front()) call(here, a0);
    else dispatch_hook_call(l1, a0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
}
void part(int p, bool after) {
    if (g_hud_part_observer != nullptr) g_hud_part_observer(p, after);
}
void packet_ad(uint64_t reg, uint64_t v) { call(LV(0x004c1fe8), reg, v); }

// orig: 0x004d3460 (the front end's 0x003bcdd8), but the projection's set-up 0x3ffac8 (the caller's) and two FlushCache
void flight_draw() {
    const auto bits = [] { return lw(LV(0x001db904)); };
    part(0, false);
    part(10, false);
    sw(LV(0x001dbce0), 0);
    call(LV(0x003fe8f8));
    if ((bits() & 1) != 0) call(LV(0x004d36b8));
    if ((bits() & 2) != 0) {
        pass(0x004adbc0, LV(0x004adbc0));
        call(LV(0x004c2a38), 0x2010000);
    }
    if (lw(LV(0x001dfa10)) != 0) {
        call(LV(0x004c2280));
        call(LV(0x00401978), 1);
        pass(0x004025b0, LV(0x004025b0));
        call(LV(0x00401aa8));
        call(LV(0x004c2220));
    }
    if ((bits() & 0xc) != 0) {
        pass(0x00438120, LV(0x00438120));
        call(LV(0x004c2a38), 0x2080000);
    }
    call(LV(0x00401978), 1);
    if (lw(LV(0x001dfa08)) != 0) pass(0x004024e8, LV(0x004024e8));
    call(LV(0x004c2280));
    packet_ad(8, 5);
    packet_ad(0x47, 0x53001);
    pass(0x0045e810, LV(0x0045e810));
    sw(LV(0x001dfbdc), 9);
    packet_ad(0x47, 0x5360b);
    call(LV(0x004c1af0), 0x100ae0);
    if ((bits() & 2) != 0) {
        call(LV(0x004c1e50), 2);
        pass(0x004aec50, LV(0x004aec50), LV(0x0023c180));
        call(LV(0x004adb20));
    }
    if ((bits() & 0xc) != 0) {
        call(LV(0x004c1e50), 0x10);
        call(LV(0x004379e0));
    }
    call(LV(0x00401aa8));
    if (lw(LV(0x001dfa0c)) != 0) {
        call(LV(0x00401978), 1);
        // (ZBUF_1: the Z buffer's page; its writes off, then on)
        const auto zbuf = [] { return static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>((static_cast<int32_t>(lw(0x001a1ed8)) >> 13) | 0x31000000))); };
        packet_ad(0x4e, zbuf() | 0x100000000ull);
        call(LV(0x004c2280));
        pass(0x004026f0, LV(0x004026f0));
        packet_ad(0x4e, zbuf());
        call(LV(0x00401aa8));
    }
    call(LV(0x003febc8), 0);
    part(10, true);
    if (lw(LV(0x001dbce0)) != 0) {
        call(LV(0x004da990), 0);
        call(LV(0x004daa10));
    }
    if (lw(LV(0x001dbcfc)) != 0) {
        call(LV(0x004db630), 0);
        sw(LV(0x001dbcfc), 0);
    }
}

eer::TrRet flight_hook(TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0,
                       float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    const bool front = dispatch_front();
    if (front) lv_front_map(&kMap);
    const bool done = view_widen_flight(flight_draw);
    if (front) lv_front_map(nullptr);
    if (done) return {0, 0.0f};
    return orig(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
}
}  // namespace

void view_flight_install() { dispatch_set_hook(kFlightDraw, &flight_hook); }

}  // namespace rac3::mrpw
