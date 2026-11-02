// The widened view (view_widen.h). Host code, and the hand port of RAC3's projection set-up 0x3ffac8.
#include <render/view_widen.h>

#include <game/common.h>
#include <game/dispatch.h>
#include <game/lib/ee_regs.h>
#include <runtime/kernel/ee_journal.h>
#include <runtime/kernel/ee_memory.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace rac3::mrpw {

namespace {
constexpr uint32_t P = 0x001e7600;  // the projection block (rac1's 0x16ca40)
float lwf(uint32_t a) { return std::bit_cast<float>(lw(a)); }
void swf(uint32_t a, float v) { sw(a, std::bit_cast<uint32_t>(v)); }
float k(uint32_t u) { return std::bit_cast<float>(u); }
using eer::fpu_add;
using eer::fpu_div;
using eer::fpu_mul;
using eer::fpu_sub;
// the callees, as the generated code calls them (their arguments in f12 / f13, a0..a2; the result in f0)
float atan2_f(float y, float x) { return dispatch_tr(0x0040c490, 0, 0, 0, 0, 0, 0, 0, 0, 0, y, x, 0, 0, 0, 0, 0, 0).f0; }
float cos_vu(float a) { return dispatch_tr(0x0040c3c8, 0, 0, 0, 0, 0, 0, 0, 0, 0, a, 0, 0, 0, 0, 0, 0, 0).f0; }
void mem_copy(uint32_t a0, uint32_t a1, uint32_t a2) { dispatch_tr(0x0040bcb8, a0, a1, a2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0); }
void lod_bands_set() { dispatch_tr(0x004ad818, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0); }

std::atomic<float> g_widen{1.0f}, g_fov{1.0f};
bool g_open = false;
std::vector<EeByteRun> g_runs;  // the bytes the widened set-up changed, put back at the frame's end
float g_tx = 0, g_ty = 0;
bool g_last = false;  // (the last draw frame's tangents were the window's)
uint64_t g_opened = 0;
uint32_t g_own_cull[8] = {};
float g_own_x = 0.0f;  // (the game's own x tangent when the window opened)  // (the game's own words of 0x1e76b0 and 0x1e77f0, from the journal's bytes before)
}  // namespace

// orig: 0x003ffac8 (hand port; see view_widen.h)
void projection_setup_scaled(float xs, float ys) {
    const float c22 = k(0xcafffbe0u);
    // the y tangent from the x one (the screen's pixel shape: 0.755, or 0.775 with 0x143950 0)
    const float ky = lw(0x00143950) == 0 ? k(0x3f466666u) : k(0x3f418937u);
    swf(P + 0xb4, fpu_mul(lwf(P + 0xb0), ky));
    // the game's 16:9 option (0x1439fd; or mode 1 with +0x268): the y tangent over 4/3 (a 16:9 TV's anamorphic picture)
    if (lbu(0x001439fd) != 0 || (lw(0x001d6698) == 1 && lw(P + 0x268) != 0)) swf(P + 0xb4, fpu_div(lwf(P + 0xb4), k(0x3faaaaaau)));
    if (xs != 1.0f) swf(P + 0xb0, lwf(P + 0xb0) * xs);  // (the port's change: the widened view's tangents)
    if (ys != 1.0f) swf(P + 0xb4, lwf(P + 0xb4) * ys);
    // the side scales: 1 / cos(atan2(1, tangent)), the tangents times +0xa8 / +0xac (the screen's over the view's sizes)
    float one = 1.0f;
    swf(P + 0xa8, fpu_div(lwf(P + 0x218), lwf(P + 0x210)));
    swf(P + 0xac, fpu_div(lwf(P + 0x21c), lwf(P + 0x214)));
    swf(P + 0xb8, fpu_div(one, cos_vu(atan2_f(one, lwf(P + 0xb0)))));
    swf(P + 0xbc, fpu_div(one, cos_vu(atan2_f(one, lwf(P + 0xb4)))));
    float f21 = fpu_div(one, cos_vu(atan2_f(one, fpu_mul(lwf(P + 0xb0), lwf(P + 0xa8)))));
    float f20 = fpu_div(one, cos_vu(atan2_f(one, fpu_mul(lwf(P + 0xb4), lwf(P + 0xac)))));
    f21 = fpu_div(f21, lwf(P + 0xb8));
    f20 = fpu_div(f20, lwf(P + 0xbc));
    f21 = fpu_mul(fpu_add(f21, f20), 0.5f);
    if (lw(0x001d6694) == 2 && lwf(P + 0xb0) < k(0x3f1eb852u)) f21 = fpu_mul(f21, k(0x3f933333u));  // (mode 2, a narrow view: x 1.15)
    one = 1.0f;
    {
        const float f7 = lwf(P + 0xa8), f6 = lwf(P + 0xac);
        const float f5 = fpu_div(one, f7), f4 = fpu_div(one, f6);
        const float f8 = fpu_add(lwf(P + 0x228), 1024.0f);
        const float f3 = lwf(P + 0xb8), f2 = lwf(P + 0xbc), a4 = lwf(P + 0xa4), a0 = lwf(P + 0xa0);
        swf(P + 0x200, a4);
        swf(P + 0x1e8, f5);
        swf(P + 0x1ec, f4);
        swf(P + 0x1f0, f3);
        swf(P + 0x1f4, f2);
        swf(P + 0x1f8, f21);
        swf(P + 0x204, a0);
        swf(P + 0x1e0, f7);
        swf(P + 0x1e4, f6);
        const bool further = lwf(P + 0x22c) < f8;
        const eer::Q128 v1 = eer::lq(P + 0xb0), q0 = eer::lq(P + 0x1e0), q1 = eer::lq(P + 0x1f0), v0 = eer::lq(P + 0x200);
        eer::sq(0x001e78c0, v1);
        eer::sq(0x001e78f0, v0);
        eer::sq(0x001e78d0, q0);
        eer::sq(0x001e78e0, q1);
        if (further) swf(P + 0x22c, f8);
    }
    {  // the depth range: near +0x228, far +0x22c, the fog's +0x238 / +0x23c
        const float f3 = lwf(P + 0x228), f2 = lwf(P + 0x22c), f6 = lwf(P + 0x238), f1 = lwf(P + 0x23c);
        const float f4 = fpu_sub(f2, f3), f8 = k(0x3a800000u);
        const float m2 = fpu_mul(f6, f2), f5a = fpu_sub(f1, f6), f7 = fpu_mul(f4, f8);
        const uint32_t a3 = lw(P + 0x23c);
        const float m1 = fpu_mul(f1, f3);
        const uint32_t a2 = lw(P + 0x238);
        const float m0 = fpu_mul(f5a, lwf(P + 0xa0));
        const float f5 = fpu_div(f5a, f7);
        sw(0x002eedc0, a3);
        const float d2 = fpu_sub(m2, m1);
        sw(0x002eedc4, a2);
        const float f0 = fpu_div(m0, f4);
        const float g3 = fpu_mul(f3, f8);
        const float e2 = fpu_div(d2, f4);
        sw(0x002eed6c, 0x437effffu);
        const float h3 = fpu_mul(g3, f5);
        swf(P + 0x220, f0);
        const float g6 = fpu_sub(f6, h3);
        swf(0x002f3cf0, f0);
        swf(P + 0x224, e2);
        const uint32_t v0 = lw(P + 0x220);
        swf(P + 0x234, g6);
        swf(0x002efd50, f0);
        sw(0x002eedb8, v0);
        sw(0x002eedbc, 0x437effffu);
        swf(P + 0x230, f5);
        swf(0x001da5d0, f0);
        sw(0x002eeb54, a3);
        sw(0x002eeb50, v0);
        sw(0x002eeb58, a2);
        sw(0x002eed70, a3);
        sw(0x002eed68, v0);
        sw(0x002eed74, a2);
        lod_bands_set();
    }
    {  // the projection matrix +0xc0 (copied to +0x100), its inverse's pieces
        const float a0 = lwf(P + 0xa0), a4 = lwf(P + 0xa4);
        const float f12a = fpu_div(one, a0);
        const float f3a = fpu_sub(a4, a0);
        const float f4a = lwf(P + 0xb0);
        const float f1a = fpu_mul(a0, -2.0f);
        const float f5a = lwf(P + 0xb4);
        const float f7a = fpu_add(a4, a0);
        const float f3 = fpu_mul(a0, f3a);
        const float f8a = lwf(P + 0x210);
        const float f6 = fpu_mul(f4a, k(0x484d1400u));
        const float f9a = lwf(P + 0x214);
        const float f1b = fpu_mul(f1a, a4);
        const float f13 = lwf(P + 0x220);
        const float f5 = fpu_mul(f5a, a0);
        const float f4 = fpu_mul(f4a, a0);
        const float f1 = fpu_div(f1b, f3);
        const float f7 = fpu_div(f7a, f3);
        sw(0x001da060, 0x361fc873u);
        const float g4 = fpu_div(f8a, f4);
        sw(0x001da064, 0xb61fc873u);
        const float g9 = fpu_div(f9a, f5);
        sw(0x001da068, 0x3f000000u);
        const float g8 = fpu_div(f8a, f6);
        sw(P + 0xc4, 0);
        const float g12 = fpu_mul(f12a, f13);
        const float g1 = fpu_mul(f1, c22);
        const float g7 = fpu_mul(f7, c22);
        swf(P + 0xc0, g4);
        swf(P + 0xd4, g9);
        swf(0x001da06c, g8);
        swf(P + 0xe8, g7);
        swf(P + 0xec, g12);
        swf(P + 0xf8, g1);
        for (const uint32_t o : {0xc8u, 0xccu, 0xd0u, 0xd8u, 0xdcu, 0xe0u, 0xe4u, 0xf0u, 0xf4u, 0xfcu}) sw(P + o, 0);
        mem_copy(P + 0x100, P + 0xc0, 0x40);
        swf(P + 0x12c, fpu_div(one, lwf(P + 0xa0)));
        mem_copy(P + 0x140, P + 0x100, 0x40);
    }
    {  // the screen's scales and offsets, the VU constants (+0x00.., +0x60..), their copies
        const float f10 = lwf(P + 0x21c);
        const float f16 = fpu_div(one, c22);
        const float f9 = lwf(P + 0x218);
        const float f14 = fpu_div(one, f10);
        const float f0 = fpu_div(lwf(P + 0x154), f10);
        const float f11 = lwf(P + 0x220);
        const float f13 = fpu_div(one, f9);
        const float f15 = fpu_div(one, f11);
        const float f3 = fpu_div(lwf(P + 0x140), f9);
        const float f1 = fpu_div(lwf(P + 0x168), c22);
        const float f2 = fpu_div(lwf(P + 0x178), c22);
        const float f4 = fpu_div(f9, lwf(P + 0xc0));
        const float f5 = fpu_div(f10, lwf(P + 0xd4));
        const float f6 = fpu_div(c22, lwf(P + 0xe8));
        const float f7 = fpu_div(f9, lwf(P + 0x210));
        swf(P + 0x154, f0);
        const float f8 = fpu_div(f10, lwf(P + 0x214));
        const float f12 = lwf(P + 0x224);
        swf(P + 0x140, f3);
        swf(P + 0x168, f1);
        swf(P + 0x178, f2);
        swf(P + 0x180, f13);
        const float r7 = fpu_div(one, f7);
        swf(P + 0x184, f14);
        const float r8 = fpu_div(one, f8);
        swf(P + 0x188, f16);
        swf(P + 0x18c, f15);
        swf(P + 0x1b0, f4);
        swf(P + 0x1b4, f5);
        swf(P + 0x1b8, f6);
        swf(P + 0x1bc, f11);
        sw(P + 0x1a8, 0x4afffc20u);
        swf(P + 0x1ac, f12);
        swf(P + 0x190, f9);
        swf(P + 0x194, f10);
        swf(P + 0x198, c22);
        swf(P + 0x19c, f11);
        swf(P + 0x1c0, f7);
        swf(P + 0x1c4, f8);
        swf(P + 0x1c8, one);
        const uint32_t v1 = lw(P + 0x220);
        sw(P + 0x6c, 0x303ec000u);
        swf(P + 0x1cc, one);
        sw(P + 0x60, v1);
        sw(P + 0x68, 0x412);
        sw(P + 0x64, 0x303e4000u);
        const uint32_t v0 = lw(P + 0x23c);
        const eer::Q128 a1 = eer::lq(P + 0x190), t4 = eer::lq(P + 0x180), a0 = eer::lq(P + 0x60), a2 = eer::lq(P + 0x1c0);
        sw(P + 0x0, v0);
        swf(P + 0x1d0, r7);
        swf(P + 0x1d4, r8);
        swf(P + 0x1dc, one);
        sw(P + 0x4, 0x103e4000u);
        sw(P + 0x8, 0xe);
        sw(P + 0x74, 0x302e4000u);
        sw(P + 0x78, 0x412);
        sw(P + 0x7c, 0x302ec000u);
        sw(P + 0x84, 0x20364000u);
        sw(P + 0x90, v1);
        sw(P + 0x94, 0x20264000u);
        sw(P + 0x98, 0x41);
        eer::sq(P + 0x10, a0);
        eer::sq(P + 0x20, a2);
        swf(P + 0x1d8, one);
        sw(P + 0x70, v1);
        sw(P + 0x80, v1);
        sw(P + 0x88, 0x41);
        sw(P + 0xc, 0);
        sw(P + 0x8c, 0);
        sw(P + 0x9c, 0);
        eer::sq(P + 0x30, t4);
        eer::sq(P + 0x40, a1);
        const uint32_t w1c4 = lw(P + 0x1c4);
        const eer::Q128 q1a0 = eer::lq(P + 0x1a0);
        const uint32_t w1c0 = lw(P + 0x1c0);
        sw(0x002eebe4, w1c4);
        eer::sq(0x002eede0, q1a0);
        eer::sq(0x002eebb0, t4);
        sw(0x002eebe0, w1c0);
        eer::sq(0x002eedd0, a1);
        eer::sq(P + 0x50, q1a0);
        eer::sq(0x002eeba0, q1a0);
        eer::sq(0x002eebc0, a1);
    }
}

namespace {
// the EE stack's bytes (the generated callees' frames below the stack pointer): not the set-up's results
bool on_stack(uint32_t a) {
    const uint32_t sp = ee_stack_ptr();
    return a + 0x10000u >= sp && a < sp + 0x100u;
}
void runs_restore(const std::vector<EeByteRun>& runs) {
    for (auto it = runs.rbegin(); it != runs.rend(); ++it)
        for (size_t i = 0; i < it->before.size(); ++i) ee_write<uint8_t>(it->addr + static_cast<uint32_t>(i), it->before[i]);
}
}  // namespace

bool projection_setup_check() {
    if (dispatch_overlay() != 1 || ee_journal_active()) return true;
    static uint64_t n = 0, bad = 0;
    std::vector<EeByteRun> port, orig;
    ee_journal_begin();
    projection_setup_scaled(1.0f, 1.0f);
    ee_journal_commit(port);
    runs_restore(port);
    ee_journal_begin();
    dispatch_tr(0x003ffac8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    ee_journal_commit(orig);
    // the bytes each changed (but on the EE stack): the same set, the same values
    auto flat = [](const std::vector<EeByteRun>& r) {
        std::vector<std::pair<uint32_t, uint8_t>> v;
        for (const EeByteRun& e : r)
            for (size_t i = 0; i < e.after.size(); ++i)
                if (!on_stack(e.addr + static_cast<uint32_t>(i))) v.emplace_back(e.addr + static_cast<uint32_t>(i), e.after[i]);
        std::sort(v.begin(), v.end());
        return v;
    };
    const auto a = flat(port), b = flat(orig);
    ++n;
    const bool same = a == b;
    if (!same) {
        ++bad;
        if (bad <= 5) {
            size_t i = 0;
            while (i < a.size() && i < b.size() && a[i] == b[i]) ++i;
            std::fprintf(stderr, "[view] projection set-up port differs (%zu / %zu bytes): first at %06x (port %02x, original %02x)\n", a.size(), b.size(),
                         i < a.size() ? a[i].first : 0, i < a.size() ? a[i].second : 0, i < b.size() ? b[i].second : 0);
        }
    }
    if (n % 1000 == 0 || !same) std::fprintf(stderr, "[view] projection set-up port checked %llu times, %llu differ\n", static_cast<unsigned long long>(n), static_cast<unsigned long long>(bad));
    return same;
}

void view_widen_set(float widen, float fov) {
    g_widen.store(widen, std::memory_order_relaxed);
    g_fov.store(fov, std::memory_order_relaxed);
}

void view_window_open() {
    static const bool check = std::getenv("RAC3_VIEW_PROJ_CHECK") != nullptr;
    if (check) projection_setup_check();
    g_last = false;
    const float w = g_widen.load(std::memory_order_relaxed), f = g_fov.load(std::memory_order_relaxed);
    // the game's own 16:9 option (0x1439fd, for a 16:9 TV: its y tangent over 4/3, an anamorphic picture) is not followed: the
    // Graphics page's Aspect Ratio makes the picture's shape; the byte is left as it is (the game's state), its crop undone here
    const bool game_wide = lbu(0x001439fd) != 0;
    if ((w == 1.0f && f == 1.0f && !game_wide) || g_open || dispatch_overlay() != 1 || ee_journal_active() || !(lwf(P + 0xb0) > 0.0f)) return;
    g_runs.clear();
    ee_journal_begin();
    projection_setup_scaled(w * f, game_wide ? f * (4.0f / 3.0f) : f);
    ee_journal_commit(g_runs);
    std::erase_if(g_runs, [](const EeByteRun& r) { return on_stack(r.addr); });
    g_own_x = 0.0f;  // (the game's own x tangent: the journal's bytes before at +0xb0, else the bytes now)
    {
        uint8_t xb[4];
        for (uint32_t k = 0; k < 4; ++k) xb[k] = ee_read<uint8_t>(P + 0xb0 + k);
        for (const EeByteRun& r : g_runs)
            for (size_t k = 0; k < r.before.size(); ++k) {
                const uint32_t a = r.addr + static_cast<uint32_t>(k);
                if (a >= P + 0xb0 && a < P + 0xb4) xb[a - (P + 0xb0)] = r.before[k];
            }
        std::memcpy(&g_own_x, xb, 4);
    }
    g_tx = lwf(P + 0xb0);
    g_ty = lwf(P + 0xb4);
    // the game's own culling constants: the bytes now, but where the widened set-up changed them, as they were
    uint8_t own[32];
    for (uint32_t i = 0; i < 16; ++i) own[i] = ee_read<uint8_t>(0x001e76b0 + i), own[16 + i] = ee_read<uint8_t>(0x001e77f0 + i);
    for (const EeByteRun& r : g_runs)
        for (size_t i = 0; i < r.before.size(); ++i) {
            const uint32_t a = r.addr + static_cast<uint32_t>(i);
            if (a >= 0x001e76b0 && a < 0x001e76c0) own[a - 0x001e76b0] = r.before[i];
            if (a >= 0x001e77f0 && a < 0x001e7800) own[16 + a - 0x001e77f0] = r.before[i];
        }
    std::memcpy(g_own_cull, own, 32);
    g_open = true;
    g_last = true;
    if (g_opened++ == 0) std::printf("[view] the widened view: x %.3f, y %.3f (the game's projection widened while it draws)\n", w * f, f);
}

void view_window_close() {
    if (!g_open) return;
    g_open = false;
    // the game's own projection back: its x tangent (unless the frame wrote one of its own since), and the set-up run again from it
    // (the game's 0x3ffac8: what the 4:3 frame ends with - the GUI's draw 0x433370 sets its projection up and back from +0xb0, so
    // the frame's last set-up is from that tangent; the bytes the widened set-up alone changed are its outputs, all made again)
    if (lwf(P + 0xb0) == g_tx) swf(P + 0xb0, g_own_x);
    if (dispatch_overlay() == 1) {
        dispatch_tr(0x003ffac8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
        // and the view's matrices the draw frame made at its start from the widened projection (render_view_setup 0x3fe8f8: the view
        // rows 0x1e2900.., 0x1e7880..; globals only), made again from the game's own
        dispatch_tr(0x003fe8f8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    }
    g_runs.clear();
}

const uint32_t* view_window_own_cull() { return g_open ? g_own_cull : nullptr; }

bool view_window_tangents(float& tx, float& ty) {
    if (!g_last) return false;
    tx = g_tx;
    ty = g_ty;
    return true;
}

}  // namespace rac3::mrpw
