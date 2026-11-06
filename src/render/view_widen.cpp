// The widened view (view_widen.h). Host code, and the hand port of RAC3's projection set-up 0x3ffac8.
#include <render/view_widen.h>
#include <render/hud_wide.h>
#include <render/view_lod.h>

#include <game/level_map.h>
#include <game/common.h>
#include <game/ovl/moby_draw.h>
#include <game/render/render_frame_window.h>
#include <host/ee_run_state.h>
#include <host/gs_display.h>
#include <mrp/frame_hooks.h>
#include <runtime/kernel/ee_hw.h>
#include <runtime/kernel/ee_hw_observe.h>
#include <game/dispatch.h>
#include <game/lib/ee_regs.h>
#include <runtime/kernel/ee_journal.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/kernel/ee_read_watch.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace rac3::mrpw {

namespace {
uint32_t P() { return LV(0x001e7600); }  // the projection block (rac1's 0x16ca40; the level in memory's, src/game/level_map.h)
float lwf(uint32_t a) { return std::bit_cast<float>(lw(a)); }
void swf(uint32_t a, float v) { sw(a, std::bit_cast<uint32_t>(v)); }
float k(uint32_t u) { return std::bit_cast<float>(u); }
using eer::fpu_add;
using eer::fpu_div;
using eer::fpu_mul;
using eer::fpu_sub;
// the callees, as the generated code calls them (their arguments in f12 / f13, a0..a2; the result in f0)
float atan2_f(float y, float x) { return dispatch_tr(LV(0x0040c490), 0, 0, 0, 0, 0, 0, 0, 0, 0, y, x, 0, 0, 0, 0, 0, 0).f0; }
float cos_vu(float a) { return dispatch_tr(LV(0x0040c3c8), 0, 0, 0, 0, 0, 0, 0, 0, 0, a, 0, 0, 0, 0, 0, 0, 0).f0; }
void mem_copy(uint32_t a0, uint32_t a1, uint32_t a2) { dispatch_tr(LV(0x0040bcb8), a0, a1, a2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0); }
void lod_bands_set() { dispatch_tr(LV(0x004ad818), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0); }

std::atomic<float> g_widen{1.0f}, g_fov{1.0f};
float g_tx = 0, g_ty = 0;
float g_sx = 1, g_sy = 1;  // (the last widened draw frame's tangents over the game's: view_picture_scale)
bool g_last = false;  // (the last draw frame was drawn widened: its tangents g_tx / g_ty)
}  // namespace

// orig: 0x003ffac8 (hand port; see view_widen.h)
void projection_setup_scaled(float xs, float ys) {
    const float c22 = k(0xcafffbe0u);
    // the y tangent from the x one (the screen's pixel shape: 0.755, or 0.775 with 0x143950 0)
    const float ky = lw(0x00143950) == 0 ? k(0x3f466666u) : k(0x3f418937u);
    swf(P() + 0xb4, fpu_mul(lwf(P() + 0xb0), ky));
    // the game's 16:9 option (0x1439fd; or mode 1 with +0x268): the y tangent over 4/3 (a 16:9 TV's anamorphic picture)
    if (lbu(0x001439fd) != 0 || (lw(LV(0x001d6698)) == 1 && lw(P() + 0x268) != 0)) swf(P() + 0xb4, fpu_div(lwf(P() + 0xb4), k(0x3faaaaaau)));
    if (xs != 1.0f) swf(P() + 0xb0, lwf(P() + 0xb0) * xs);  // (the port's change: the widened view's tangents)
    if (ys != 1.0f) swf(P() + 0xb4, lwf(P() + 0xb4) * ys);
    // the side scales: 1 / cos(atan2(1, tangent)), the tangents times +0xa8 / +0xac (the screen's over the view's sizes)
    float one = 1.0f;
    swf(P() + 0xa8, fpu_div(lwf(P() + 0x218), lwf(P() + 0x210)));
    swf(P() + 0xac, fpu_div(lwf(P() + 0x21c), lwf(P() + 0x214)));
    swf(P() + 0xb8, fpu_div(one, cos_vu(atan2_f(one, lwf(P() + 0xb0)))));
    swf(P() + 0xbc, fpu_div(one, cos_vu(atan2_f(one, lwf(P() + 0xb4)))));
    float f21 = fpu_div(one, cos_vu(atan2_f(one, fpu_mul(lwf(P() + 0xb0), lwf(P() + 0xa8)))));
    float f20 = fpu_div(one, cos_vu(atan2_f(one, fpu_mul(lwf(P() + 0xb4), lwf(P() + 0xac)))));
    f21 = fpu_div(f21, lwf(P() + 0xb8));
    f20 = fpu_div(f20, lwf(P() + 0xbc));
    f21 = fpu_mul(fpu_add(f21, f20), 0.5f);
    if (lw(LV(0x001d6694)) == 2 && lwf(P() + 0xb0) < k(0x3f1eb852u)) f21 = fpu_mul(f21, k(0x3f933333u));  // (mode 2, a narrow view: x 1.15)
    one = 1.0f;
    {
        const float f7 = lwf(P() + 0xa8), f6 = lwf(P() + 0xac);
        const float f5 = fpu_div(one, f7), f4 = fpu_div(one, f6);
        const float f8 = fpu_add(lwf(P() + 0x228), 1024.0f);
        const float f3 = lwf(P() + 0xb8), f2 = lwf(P() + 0xbc), a4 = lwf(P() + 0xa4), a0 = lwf(P() + 0xa0);
        swf(P() + 0x200, a4);
        swf(P() + 0x1e8, f5);
        swf(P() + 0x1ec, f4);
        swf(P() + 0x1f0, f3);
        swf(P() + 0x1f4, f2);
        swf(P() + 0x1f8, f21);
        swf(P() + 0x204, a0);
        swf(P() + 0x1e0, f7);
        swf(P() + 0x1e4, f6);
        const bool further = lwf(P() + 0x22c) < f8;
        const eer::Q128 v1 = eer::lq(P() + 0xb0), q0 = eer::lq(P() + 0x1e0), q1 = eer::lq(P() + 0x1f0), v0 = eer::lq(P() + 0x200);
        eer::sq(LV(0x001e78c0), v1);
        eer::sq(LV(0x001e78f0), v0);
        eer::sq(LV(0x001e78d0), q0);
        eer::sq(LV(0x001e78e0), q1);
        if (further) swf(P() + 0x22c, f8);
    }
    {  // the depth range: near +0x228, far +0x22c, the fog's +0x238 / +0x23c
        const float f3 = lwf(P() + 0x228), f2 = lwf(P() + 0x22c), f6 = lwf(P() + 0x238), f1 = lwf(P() + 0x23c);
        const float f4 = fpu_sub(f2, f3), f8 = k(0x3a800000u);
        const float m2 = fpu_mul(f6, f2), f5a = fpu_sub(f1, f6), f7 = fpu_mul(f4, f8);
        const uint32_t a3 = lw(P() + 0x23c);
        const float m1 = fpu_mul(f1, f3);
        const uint32_t a2 = lw(P() + 0x238);
        const float m0 = fpu_mul(f5a, lwf(P() + 0xa0));
        const float f5 = fpu_div(f5a, f7);
        sw(LV(0x002eedc0), a3);
        const float d2 = fpu_sub(m2, m1);
        sw(LV(0x002eedc4), a2);
        const float f0 = fpu_div(m0, f4);
        const float g3 = fpu_mul(f3, f8);
        const float e2 = fpu_div(d2, f4);
        sw(LV(0x002eed6c), 0x437effffu);
        const float h3 = fpu_mul(g3, f5);
        swf(P() + 0x220, f0);
        const float g6 = fpu_sub(f6, h3);
        swf(LV(0x002f3cf0), f0);
        swf(P() + 0x224, e2);
        const uint32_t v0 = lw(P() + 0x220);
        swf(P() + 0x234, g6);
        swf(LV(0x002efd50), f0);
        sw(LV(0x002eedb8), v0);
        sw(LV(0x002eedbc), 0x437effffu);
        swf(P() + 0x230, f5);
        swf(LV(0x001da5d0), f0);
        sw(LV(0x002eeb54), a3);
        sw(LV(0x002eeb50), v0);
        sw(LV(0x002eeb58), a2);
        sw(LV(0x002eed70), a3);
        sw(LV(0x002eed68), v0);
        sw(LV(0x002eed74), a2);
        lod_bands_set();
    }
    {  // the projection matrix +0xc0 (copied to +0x100), its inverse's pieces
        const float a0 = lwf(P() + 0xa0), a4 = lwf(P() + 0xa4);
        const float f12a = fpu_div(one, a0);
        const float f3a = fpu_sub(a4, a0);
        const float f4a = lwf(P() + 0xb0);
        const float f1a = fpu_mul(a0, -2.0f);
        const float f5a = lwf(P() + 0xb4);
        const float f7a = fpu_add(a4, a0);
        const float f3 = fpu_mul(a0, f3a);
        const float f8a = lwf(P() + 0x210);
        const float f6 = fpu_mul(f4a, k(0x484d1400u));
        const float f9a = lwf(P() + 0x214);
        const float f1b = fpu_mul(f1a, a4);
        const float f13 = lwf(P() + 0x220);
        const float f5 = fpu_mul(f5a, a0);
        const float f4 = fpu_mul(f4a, a0);
        const float f1 = fpu_div(f1b, f3);
        const float f7 = fpu_div(f7a, f3);
        sw(LV(0x001da060), 0x361fc873u);
        const float g4 = fpu_div(f8a, f4);
        sw(LV(0x001da064), 0xb61fc873u);
        const float g9 = fpu_div(f9a, f5);
        sw(LV(0x001da068), 0x3f000000u);
        const float g8 = fpu_div(f8a, f6);
        sw(P() + 0xc4, 0);
        const float g12 = fpu_mul(f12a, f13);
        const float g1 = fpu_mul(f1, c22);
        const float g7 = fpu_mul(f7, c22);
        swf(P() + 0xc0, g4);
        swf(P() + 0xd4, g9);
        swf(LV(0x001da06c), g8);
        swf(P() + 0xe8, g7);
        swf(P() + 0xec, g12);
        swf(P() + 0xf8, g1);
        for (const uint32_t o : {0xc8u, 0xccu, 0xd0u, 0xd8u, 0xdcu, 0xe0u, 0xe4u, 0xf0u, 0xf4u, 0xfcu}) sw(P() + o, 0);
        mem_copy(P() + 0x100, P() + 0xc0, 0x40);
        swf(P() + 0x12c, fpu_div(one, lwf(P() + 0xa0)));
        mem_copy(P() + 0x140, P() + 0x100, 0x40);
    }
    {  // the screen's scales and offsets, the VU constants (+0x00.., +0x60..), their copies
        const float f10 = lwf(P() + 0x21c);
        const float f16 = fpu_div(one, c22);
        const float f9 = lwf(P() + 0x218);
        const float f14 = fpu_div(one, f10);
        const float f0 = fpu_div(lwf(P() + 0x154), f10);
        const float f11 = lwf(P() + 0x220);
        const float f13 = fpu_div(one, f9);
        const float f15 = fpu_div(one, f11);
        const float f3 = fpu_div(lwf(P() + 0x140), f9);
        const float f1 = fpu_div(lwf(P() + 0x168), c22);
        const float f2 = fpu_div(lwf(P() + 0x178), c22);
        const float f4 = fpu_div(f9, lwf(P() + 0xc0));
        const float f5 = fpu_div(f10, lwf(P() + 0xd4));
        const float f6 = fpu_div(c22, lwf(P() + 0xe8));
        const float f7 = fpu_div(f9, lwf(P() + 0x210));
        swf(P() + 0x154, f0);
        const float f8 = fpu_div(f10, lwf(P() + 0x214));
        const float f12 = lwf(P() + 0x224);
        swf(P() + 0x140, f3);
        swf(P() + 0x168, f1);
        swf(P() + 0x178, f2);
        swf(P() + 0x180, f13);
        const float r7 = fpu_div(one, f7);
        swf(P() + 0x184, f14);
        const float r8 = fpu_div(one, f8);
        swf(P() + 0x188, f16);
        swf(P() + 0x18c, f15);
        swf(P() + 0x1b0, f4);
        swf(P() + 0x1b4, f5);
        swf(P() + 0x1b8, f6);
        swf(P() + 0x1bc, f11);
        sw(P() + 0x1a8, 0x4afffc20u);
        swf(P() + 0x1ac, f12);
        swf(P() + 0x190, f9);
        swf(P() + 0x194, f10);
        swf(P() + 0x198, c22);
        swf(P() + 0x19c, f11);
        swf(P() + 0x1c0, f7);
        swf(P() + 0x1c4, f8);
        swf(P() + 0x1c8, one);
        const uint32_t v1 = lw(P() + 0x220);
        sw(P() + 0x6c, 0x303ec000u);
        swf(P() + 0x1cc, one);
        sw(P() + 0x60, v1);
        sw(P() + 0x68, 0x412);
        sw(P() + 0x64, 0x303e4000u);
        const uint32_t v0 = lw(P() + 0x23c);
        const eer::Q128 a1 = eer::lq(P() + 0x190), t4 = eer::lq(P() + 0x180), a0 = eer::lq(P() + 0x60), a2 = eer::lq(P() + 0x1c0);
        sw(P() + 0x0, v0);
        swf(P() + 0x1d0, r7);
        swf(P() + 0x1d4, r8);
        swf(P() + 0x1dc, one);
        sw(P() + 0x4, 0x103e4000u);
        sw(P() + 0x8, 0xe);
        sw(P() + 0x74, 0x302e4000u);
        sw(P() + 0x78, 0x412);
        sw(P() + 0x7c, 0x302ec000u);
        sw(P() + 0x84, 0x20364000u);
        sw(P() + 0x90, v1);
        sw(P() + 0x94, 0x20264000u);
        sw(P() + 0x98, 0x41);
        eer::sq(P() + 0x10, a0);
        eer::sq(P() + 0x20, a2);
        swf(P() + 0x1d8, one);
        sw(P() + 0x70, v1);
        sw(P() + 0x80, v1);
        sw(P() + 0x88, 0x41);
        sw(P() + 0xc, 0);
        sw(P() + 0x8c, 0);
        sw(P() + 0x9c, 0);
        eer::sq(P() + 0x30, t4);
        eer::sq(P() + 0x40, a1);
        const uint32_t w1c4 = lw(P() + 0x1c4);
        const eer::Q128 q1a0 = eer::lq(P() + 0x1a0);
        const uint32_t w1c0 = lw(P() + 0x1c0);
        sw(LV(0x002eebe4), w1c4);
        eer::sq(LV(0x002eede0), q1a0);
        eer::sq(LV(0x002eebb0), t4);
        sw(LV(0x002eebe0), w1c0);
        eer::sq(LV(0x002eedd0), a1);
        eer::sq(P() + 0x50, q1a0);
        eer::sq(LV(0x002eeba0), q1a0);
        eer::sq(LV(0x002eebc0), a1);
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
    if (!lv_here() || ee_journal_active()) return true;
    static uint64_t n = 0, bad = 0;
    std::vector<EeByteRun> port, orig;
    ee_journal_begin();
    projection_setup_scaled(1.0f, 1.0f);
    ee_journal_commit(port);
    runs_restore(port);
    ee_journal_begin();
    dispatch_tr(LV(0x003ffac8), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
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


// ---- the two draw frames, and the picture the frame's packet is sent as ----

namespace {

constexpr uint32_t kFrame = 0x004010d0;    // the draw frame
uint32_t kCursor() { return LV(0x001e10e8); }   // the frame packet's write pointer
uint32_t kBuffers() { return LV(0x001e10e0); }  // the two packet buffers' starts (main_loop.md §3, 0x4c1cb0)
uint32_t kCurrent() { return LV(0x001e10f4); }  // the one being written
constexpr uint32_t kPage = 4096;
constexpr uint32_t kSpr = 0x4000;

HookFn g_prev = nullptr;
bool g_debug = false;
int g_run = 0;  // the draw frame's run going on: 0 none, 1 the widened, 2 the game's own
uint64_t g_frames = 0, g_skipped = 0, g_segs = 0, g_segs_missing = 0, g_bytes = 0;

// What the draw frame drawn widened left in EE memory beside what the game's own run left: per 4 KB page where they differ, the
// page as the game's run left it (`own`) and as the widened run left it (`wide`: its bytes where it wrote, the bytes before the
// frame where only the game's run wrote); the scratchpad likewise
struct PageImg {
    uint8_t own[kPage], wide[kPage];
    std::vector<std::pair<uint16_t, uint16_t>> diffs;  // (the runs of bytes where they differ: offset, length)
};
struct Picture {
    std::unordered_map<uint32_t, std::unique_ptr<PageImg>> pages;  // by page number
    std::vector<uint8_t> spr_own, spr_wide;                        // (empty: alike)
    uint32_t base = 0;                                             // the frame packet's buffer
    uint32_t own_end = 0, wide_end = 0;                            // the packet's write pointer after each run
    // the packet is sent in parts (its tags with IRQ stop the DMAC; the game's DMA handler starts it again): where each part
    // starts in the game's packet and in the widened one, and the parts sent
    std::vector<uint32_t> own_parts, wide_parts;
    uint32_t sent = 0;  // (bit k: part k)
    bool plain = false;  // (a draw frame not widened: its packet as it is)
};
std::vector<std::unique_ptr<Picture>> g_pics;  // the draw frames' pictures whose packets are not all sent (the latest last)

// orig: (none) where the packet's parts start: the tags from `base` walked as the DMAC walks a source chain with TIE (channel 1,
// 0x4c1d30's), each tag with IRQ ending a part; the walk ends at an END / REFE tag or at `end` (the packet's end: its closing tag)
std::vector<uint32_t> parts_of(uint32_t base, uint32_t end) {
    std::vector<uint32_t> parts{base};
    uint32_t tadr = base, asr[2] = {0, 0};
    int asp = 0;
    for (int guard = 0; guard < 0x40000; ++guard) {
        if ((tadr & 0x01fffff0u) == (end & 0x01fffff0u) && asp == 0) break;
        const uint64_t tag = ee_read<uint64_t>(tadr & 0x01fffff0u);
        const uint32_t qwc = static_cast<uint32_t>(tag & 0xffff), id = static_cast<uint32_t>(tag >> 28) & 7;
        const uint32_t addr = static_cast<uint32_t>(tag >> 32) & 0xfffffff0u;
        uint32_t next = tadr + 16;
        bool stop = false;
        switch (id) {
        case 0: case 7: stop = true; break;
        case 1: next = tadr + 16 + qwc * 16; break;
        case 2: next = addr; break;
        case 3: case 4: break;
        case 5:
            if (asp < 2) asr[asp++] = tadr + 16 + qwc * 16;
            next = addr;
            break;
        case 6:
            if (asp > 0) next = asr[--asp];
            else stop = true;
            break;
        default: break;
        }
        if (stop) break;
        tadr = next;
        if ((tag >> 31) & 1) {
            if (asp != 0) break;  // (a part ending inside a CALL: not met; the rest sent as one part)
            parts.push_back(tadr);
        }
    }
    return parts;
}

// orig: (none) the picture from the two runs' journals (memory is now the game's run's)
std::unique_ptr<Picture> picture_make(const std::vector<EeByteRun>& wide, const std::vector<EeByteRun>& own, uint32_t own_end) {
    auto pic = std::make_unique<Picture>();
    const uint8_t* ram = ee_get_ram_base();
    const uint8_t* spr = ee_get_scratchpad_base();
    std::vector<uint8_t> spr_wide(spr, spr + kSpr);
    auto page = [&](uint32_t a) -> PageImg& {
        auto& slot = pic->pages[a / kPage];
        if (!slot) {
            slot = std::make_unique<PageImg>();
            std::memcpy(slot->own, ram + (a & ~(kPage - 1)), kPage);
            std::memcpy(slot->wide, slot->own, kPage);
        }
        return *slot;
    };
    // the bytes the game's run wrote were, before it, as before the widened run; then the widened run's own bytes
    auto apply = [&](const std::vector<EeByteRun>& runs, bool after) {
        for (const EeByteRun& r : runs) {
            const std::vector<u8>& v = after ? r.after : r.before;
            if (r.addr >= 0x70000000u) {
                const uint32_t o = r.addr - 0x70000000u;
                if (o < kSpr) std::memcpy(spr_wide.data() + o, v.data(), std::min<size_t>(v.size(), kSpr - o));
                continue;
            }
            if (r.addr >= 0x02000000u) continue;
            for (uint32_t k = 0; k < v.size();) {
                const uint32_t a = r.addr + k, o = a % kPage, len = std::min<uint32_t>(kPage - o, static_cast<uint32_t>(v.size()) - k);
                std::memcpy(page(a).wide + o, v.data() + k, len);
                k += len;
            }
        }
    };
    apply(own, false);
    apply(wide, true);
    // the pages alike dropped (but the one the game closes its packet in: its closing tag is read over with the widened bytes)
    for (auto it = pic->pages.begin(); it != pic->pages.end();) {
        PageImg& p = *it->second;
        for (uint32_t o = 0; o < kPage;) {
            if (p.own[o] == p.wide[o]) {
                ++o;
                continue;
            }
            uint32_t e = o + 1;
            while (e < kPage && p.own[e] != p.wide[e]) ++e;
            p.diffs.emplace_back(static_cast<uint16_t>(o), static_cast<uint16_t>(e - o));
            o = e;
        }
        const bool keep = !p.diffs.empty() || it->first == own_end / kPage;
        it = keep ? std::next(it) : pic->pages.erase(it);
    }
    if (std::memcmp(spr_wide.data(), spr, kSpr) != 0) {
        pic->spr_own.assign(spr, spr + kSpr);
        pic->spr_wide = std::move(spr_wide);
    }
    return pic;
}

// orig: (none) (M9) what the game appended to the frame packet after the draw frame, to its closing tag (0x4c1d30's END), as memory
// holds it now: the level-end cutscene's letterbox bars - in mode 2 the main loop's draw (0x3eef48..) calls the bars 0x403120 after
// the draw frame 0x401848; the draw frame's own call is the HUD block's, off there. Tags that carry their data or point elsewhere
// (CNT, REF, REFS) up to the END; empty when another tag comes (NEXT, CALL, RET: not relocatable) or no END is met
std::vector<uint8_t> packet_tail(uint32_t at) {
    std::vector<uint8_t> tail;
    const uint8_t* ram = ee_get_ram_base();
    uint32_t t = at & 0x01fffff0u;
    for (int guard = 0; guard < 4096 && t + 16 <= 0x02000000u; ++guard) {
        uint64_t tag;
        std::memcpy(&tag, ram + t, 8);
        const uint32_t qwc = static_cast<uint32_t>(tag & 0xffff), id = static_cast<uint32_t>(tag >> 28) & 7;
        if (id == 7 && qwc == 0) {  // (the closing END)
            tail.insert(tail.end(), ram + t, ram + t + 16);
            return tail;
        }
        if (id == 1) {
            if (t + 16 + qwc * 16 > 0x02000000u) break;
            tail.insert(tail.end(), ram + t, ram + t + 16 + qwc * 16);
            t += 16 + qwc * 16;
        } else if (id == 3 || id == 4) {
            tail.insert(tail.end(), ram + t, ram + t + 16);
            t += 16;
        } else {
            break;
        }
    }
    tail.clear();
    return tail;
}
uint64_t g_tails = 0, g_tail_bytes = 0, g_tails_not = 0;  // (the report: the packets' tails sent after the widened packet)

// orig: (none) part `k` of the picture's packet sent (its copy, to the sink and the observers) as the widened run left memory: the
// packet's bytes the widened run's (its closing tag after its own end), elsewhere the widened run's bytes where memory still holds
// what the game's run left there (what was written since stays); then memory as it was. (M9) The last part: what the game appended
// after the draw frame (packet_tail) after the widened packet's end, then the closing tag - before, the closing tag was put at the
// widened run's end and that was lost (the level-end cutscene's letterbox bars, missing in any widened view)
void part_send(Picture& pic, size_t k, uint32_t chcr) {
    pic.sent |= 1u << k;
    if (k >= pic.wide_parts.size()) {
        ++g_segs_missing;
        return;
    }
    uint8_t* ram = ee_get_ram_base();
    uint8_t* spr = ee_get_scratchpad_base();
    const uint32_t lo = pic.base & 0x01fffff0u, hi = pic.wide_end & 0x01fffff0u;
    // (the last part: the game's packet tail, read before the widened bytes go over it)
    std::vector<uint8_t> tail;
    if (k + 1 == pic.own_parts.size()) {
        tail = packet_tail(pic.own_end);
        if (tail.empty()) ++g_tails_not;
        else if (tail.size() > 16) ++g_tails, g_tail_bytes += tail.size() - 16;
    }
    std::vector<uint8_t> saved;  // the pages changed, as they were
    std::vector<uint32_t> saved_pn;
    saved.reserve((pic.pages.size() + 2) * kPage);
    auto save = [&](uint32_t pn) {
        for (const uint32_t s : saved_pn)
            if (s == pn) return;
        saved_pn.push_back(pn);
        saved.insert(saved.end(), ram + pn * kPage, ram + (pn + 1) * kPage);
    };
    for (const auto& [pn, p] : pic.pages) {
        saved_pn.push_back(pn);
        saved.insert(saved.end(), ram + pn * kPage, ram + (pn + 1) * kPage);
        uint8_t* m = ram + pn * kPage;
        // the packet's bytes the widened run's; elsewhere where memory still holds what the game's run left there
        const uint32_t a0 = pn * kPage, f0 = std::max(a0, lo), f1 = std::min(a0 + kPage, hi);
        if (f0 < f1) std::memcpy(m + (f0 - a0), p->wide + (f0 - a0), f1 - f0);
        for (const auto& [o, n] : p->diffs)
            for (uint32_t b = o; b < static_cast<uint32_t>(o) + n; ++b) {
                const uint32_t a = a0 + b;
                if ((a < f0 || a >= f1) && m[b] == p->own[b]) m[b] = p->wide[b];
            }
        g_bytes += p->diffs.size();
    }
    if (!tail.empty() && hi + tail.size() <= 0x02000000u) {  // the game's tail and its closing tag
        for (uint32_t pn = hi / kPage; pn <= (hi + static_cast<uint32_t>(tail.size()) - 1) / kPage; ++pn) save(pn);
        std::memcpy(ram + hi, tail.data(), tail.size());
    } else if (hi + 16 <= 0x02000000u) {  // the closing tag (0x4c1d30's: END, qwc 0)
        save(hi / kPage);
        if (hi % kPage + 16 > kPage) save(hi / kPage + 1);
        const uint32_t tag[4] = {0x70000000u, 0, 0, 0};
        std::memcpy(ram + hi, tag, 16);
    }
    std::vector<uint8_t> spr_saved;
    if (!pic.spr_wide.empty()) {
        spr_saved.assign(spr, spr + kSpr);
        for (uint32_t o = 0; o < kSpr; ++o)
            if (spr[o] == pic.spr_own[o]) spr[o] = pic.spr_wide[o];
    }
    hw_dma_walk_copy(1, pic.wide_parts[k], chcr & ~0x30u);
    if (!spr_saved.empty()) std::memcpy(spr, spr_saved.data(), kSpr);
    for (size_t i = 0; i < saved_pn.size(); ++i) std::memcpy(ram + saved_pn[i] * kPage, saved.data() + i * kPage, kPage);
    ++g_segs;
}

// orig: (none) the game starts a transfer (ee_hw_observe.h g_dma_kick_observer). A part of a widened frame's packet (0x4c1d30 at the
// next frame's start sends the first; the game's DMA handler the others, as the DMAC stops at each): its copy sent, the widened
// run's part, unless sent already; the game's own transfer silent. In the game's own run of a draw frame, every transfer silent.
bool tie_send(int ch, uint32_t tadr);
void on_kick(int ch, uint32_t tadr) {
    if (tie_send(ch, tadr)) return;
    if (ch == 1 && !g_pics.empty()) {
        const uint32_t t = tadr & 0x01fffff0u;
        for (size_t i = 0; i < g_pics.size(); ++i) {
            Picture& pic = *g_pics[i];
            const auto it = std::find(pic.own_parts.begin(), pic.own_parts.end(), t);
            if (it == pic.own_parts.end()) continue;
            const size_t k = static_cast<size_t>(it - pic.own_parts.begin());
            if (k == 0 && (pic.sent & 1u) != 0 && g_run == 0 && !ee_journal_active()) {
                // the frame start (0x4c1d30) sends a packet from this buffer again, the picture's sent already: a packet no draw frame
                // built (the pause menu's, mode 3's 0x401918 draws without 0x4010d0): this picture and the earlier ones are done, the
                // transfer goes as it is
                g_pics.erase(g_pics.begin(), g_pics.begin() + static_cast<std::ptrdiff_t>(i) + 1);
                hud_wide_packet_unnoted();  // (the HUD's notes were taken for the draw frames' packets: not this one's)
                return;
            }
            if (k == 0) g_pics.erase(g_pics.begin(), g_pics.begin() + static_cast<std::ptrdiff_t>(i));  // (the earlier ones' packets are done)
            Picture& p = *g_pics[k == 0 ? 0 : i];
            if (p.plain) return;  // (a packet drawn in the game's view: as it is)
            if ((p.sent >> k & 1u) == 0 && !(ee_journal_active() && g_run == 0)) {
                host::gs_display_log_skip(true);
                part_send(p, k, hw_dma_chcr(1));
                host::gs_display_log_skip(false);
                host::gs_display_log_walk(t, hw_dma_chcr(1) & ~0x30u);  // (M11: the game's own part logged for a read back at 4:3)
            }
            hw_dma_silence(1u << 1);
            return;
        }
    }
    // (a transfer the draw frame starts itself: the game's run's not shown; the widened run's sent when that run ends)
    if (g_run == 2) hw_dma_silence(1u << ch);
}

// ---- the single run (the default): the targeted fixes ----

uint32_t g_own_cull[8] = {};   // (the game's own VU0 culling constants while the window is open: 0x1e76b0, 0x1e77f0)
bool g_window = false;          // (the window open: the frame drawing in the widened projection)
// (the tie pass's two histories: tie_hook)
std::unordered_map<uint32_t, uint8_t> g_tie_pic;      // the bytes the widened runs left, their values (the picture's history)
std::unordered_map<uint32_t, uint8_t> g_tie_own_end;  // the game's own values put in at the last frame's end
std::unordered_map<uint32_t, uint8_t> g_tie_own;      // this frame: the game's own run's values (its writes, and the bytes before)
std::unordered_map<uint32_t, uint8_t> g_tie_after;    // this frame: the values the widened run left
struct TieSwap {
    uint32_t a;
    uint8_t own, pic;
};
std::vector<TieSwap> g_tie_send;  // the last frame's packet: the bytes its transfers read as the widened run left them
uint32_t g_tie_lo = 0, g_tie_hi = 0;  // (the tie instances: *(0x1e0f54) .. *(0x1e0f58), records of 0x20 bytes)
bool tie_lasting(uint32_t a) { return a >= g_tie_lo && a < g_tie_hi; }
float g_own_x = 0.0f;           // (the game's own x tangent when the window opened)
constexpr uint32_t kStackSave = 0x4000;  // (the EE stack's bytes below sp the host's calls of the game's functions use)
std::vector<uint8_t> g_stack;

// the EE stack below sp kept across the host's calls of the game's functions (their frames' bytes: a 4:3 frame has none of them)
void stack_save() {
    const uint32_t sp = ee_stack_ptr() & 0x01fffff0u;
    g_stack.assign(ee_get_ram_base() + (sp - kStackSave), ee_get_ram_base() + sp);
}
void stack_restore() {
    const uint32_t sp = ee_stack_ptr() & 0x01fffff0u;
    std::memcpy(ee_get_ram_base() + (sp - kStackSave), g_stack.data(), kStackSave);
}

// the bytes the widened set-up changed, with the game's own values (before) and the widened ones (after): the tie pass's run in the
// game's own view puts the game's back for its time (tie_hook); empty when a journal was on (the double run's first run)
std::vector<EeByteRun> g_setup_runs;

// orig: (none) the window opens (the draw frame's start): the game's own values kept, the projection set up widened
void window_open(float xs, float ys) {
    g_own_x = lwf(P() + 0xb0);
    for (uint32_t i = 0; i < 4; ++i) g_own_cull[i] = lw(LV(0x001e76b0) + 4 * i), g_own_cull[4 + i] = lw(LV(0x001e77f0) + 4 * i);
    stack_save();
    g_setup_runs.clear();
    const bool journal = !ee_journal_active();
    if (journal) ee_journal_begin();
    projection_setup_scaled(xs, ys);
    if (journal) {
        ee_journal_commit(g_setup_runs);
        std::erase_if(g_setup_runs, [](const EeByteRun& r) { return on_stack(r.addr); });
    }
    stack_restore();
    g_sx = xs;
    g_sy = ys;
    g_tx = lwf(P() + 0xb0);
    g_ty = lwf(P() + 0xb4);
    g_last = true;
    g_window = true;
}

// orig: (none) the window closes (the draw frame's end): the game's own projection back - its x tangent (unless the frame wrote one
// of its own since) and the set-up 0x3ffac8 run from it (the 4:3 frame ends with the game's set-up from that tangent: the GUI's draw
// 0x433370 sets its projection up and back from +0xb0), the view's matrices the frame made at its start from the widened projection
// (render_view_setup 0x3fe8f8: 0x1e2900.., 0x1e7880..) made again from the game's own
void tie_own_apply();
void part_own_apply();

void window_close() {
    g_window = false;
    tie_own_apply();
    part_own_apply();
    if (lwf(P() + 0xb0) == g_tx) swf(P() + 0xb0, g_own_x);
    stack_save();
    dispatch_tr(LV(0x003ffac8), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    dispatch_tr(LV(0x003fe8f8), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    stack_restore();
}

const uint32_t* own_cull() { return g_window ? g_own_cull : nullptr; }

// orig: (none) a pass of the draw frame run in the game's own view, quietly, on a journal (the projection's bytes the game's, the
// view's matrices made again from them: render_view_setup 0x3fe8f8; its transfers silent, the FIFOs' quadwords dropped, no observer):
// what it wrote (its runs, the bytes before and after); then memory, the registers, VU0, the hardware's and the kernel's state put back
std::vector<EeByteRun> own_view_run(const std::function<void()>& run) {
    if (hw_dma_pending() != 0) hw_dma_flush();  // (the frame's transfers started before: sent now, once)
    host::EeRunState before;
    host::ee_run_save(before);
    const auto spr_obs = g_spr_dma_observer;
    const auto moby_obs = g_moby_draw_observer;
    g_spr_dma_observer = nullptr;
    g_moby_draw_observer = nullptr;
    mrp::frame_hooks_quiet(true);
    hw_dma_quiet(true);
    std::vector<EeByteRun> runs;
    g_run = 2;  // (the transfers it starts silent: on_kick)
    ee_journal_begin();
    for (const EeByteRun& r : g_setup_runs)
        for (size_t i = 0; i < r.before.size(); ++i) ee_write<uint8_t>(r.addr + static_cast<uint32_t>(i), r.before[i]);
    stack_save();
    dispatch_tr(LV(0x003fe8f8), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    stack_restore();
    run();
    ee_journal_commit(runs);
    host::ee_run_undo(runs);
    host::ee_run_restore(before);
    g_run = 0;
    hw_dma_quiet(false);
    mrp::frame_hooks_quiet(false);
    g_spr_dma_observer = spr_obs;
    g_moby_draw_observer = moby_obs;
    return runs;
}

// ---- the particles: their systems' drawn flag, the game's own view's ----

// The particle pass (0x45e810) sets bit 0x20 of byte +1 of each particle system it draws (the records of 0x40 bytes from the level's
// region 0x1eaa24 to 0x1eaa28: 0x1dfccc0 on level 1; 0x45ef20), and the systems' updates read it (0x4b5368, 0x46cbe8, 0x4a9f80,
// 0x46de20: rac2's "particles spawned only when drawn"). The pass is run first in the game's own view (own_view_run), then widened;
// at the draw frame's end each byte either run wrote has that bit as the game's own run left it.
HookFn g_prev_part = nullptr;
bool g_tie_rerun = true;  // (RAC3_VIEW_TIE_RERUN=0, testing: the tie and particle passes run once, widened)
std::vector<std::pair<uint32_t, uint8_t>> g_part_own;  // (the bytes, the game's own run's values: the bit taken at the frame's end)

eer::TrRet part_hook(TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3,
                     float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    auto run = [&]() {
        return g_prev_part != nullptr ? g_prev_part(orig, a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19)
                                      : orig(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
    };
    const uint32_t lo = lw(LV(0x001eaa24)), hi = lw(LV(0x001eaa28));
    if (!g_window || !g_tie_rerun || g_setup_runs.empty() || ee_journal_active() || lo == 0 || hi <= lo || hi > 0x02000000u) return run();
    const std::vector<EeByteRun> own = own_view_run([&]() { run(); });
    std::vector<EeByteRun> wide;
    ee_journal_begin();
    const eer::TrRet ret = run();
    ee_journal_commit(wide);
    std::unordered_map<uint32_t, uint8_t> vals;  // (+1 of the records either run wrote: the game's own value)
    auto take = [&](const std::vector<EeByteRun>& runs, bool after) {
        for (const EeByteRun& r : runs)
            for (size_t i = 0; i < r.after.size(); ++i) {
                const uint32_t a = r.addr + static_cast<uint32_t>(i);
                if (a < lo || a >= hi || (a - lo) % 0x40 != 1) continue;
                if (after) vals[a] = r.after[i];
                else vals.emplace(a, r.before[i]);
            }
    };
    take(own, true);
    take(wide, false);
    for (const auto& [a, v] : vals) g_part_own.emplace_back(a, v);
    return ret;
}

void part_own_apply() {
    uint8_t* m = ee_get_ram_base();
    for (const auto& [a, v] : g_part_own) m[a] = static_cast<uint8_t>((m[a] & ~0x20u) | (v & 0x20u));
    g_part_own.clear();
}

// ---- the tie pass: what it leaves in the tie instances, the game's own view's ----

// The tie pass (0x4af6d0; its loop 0x4afa28 and 0x4b2aa0) writes into each tie instance it draws (the records of 0x20 bytes from
// *(0x1e0f54) to *(0x1e0f58)) its +0x14 / +0x16 / +0x1f (values from the instance's projected size), and the game's update reads
// them (0x319aa8). In the widened view more instances are drawn and the values differ: the pass is run first in the game's own view
// on a journal, quietly (the projection's bytes the game's, the view's matrices made again from them: render_view_setup 0x3fe8f8),
// the instances' bytes kept, everything else put back; then widened for the picture; then the instances' bytes as the game's own
// view left them.
HookFn g_prev_tie = nullptr;
uint64_t g_tie_runs = 0;

eer::TrRet tie_hook(TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3,
                    float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    auto run = [&]() {
        return g_prev_tie != nullptr ? g_prev_tie(orig, a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19)
                                     : orig(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
    };
    const uint32_t lo = lw(LV(0x001e0f54)), hi = lw(LV(0x001e0f58));
    if (!g_window || !g_tie_rerun || g_setup_runs.empty() || ee_journal_active() || lo == 0 || hi <= lo || hi > 0x02000000u) return run();
    g_tie_send.clear();  // (the last frame's packet sent)
    if (lo != g_tie_lo || hi != g_tie_hi) {  // (another level's instances: no history)
        g_tie_pic.clear();
        g_tie_own_end.clear();
        g_tie_lo = lo;
        g_tie_hi = hi;
    }
    {  // (a byte the game wrote since the last frame's end: the game's, in both histories)
        const uint8_t* m = ee_get_ram_base();
        for (auto& [a, v] : g_tie_pic) {
            const auto it = g_tie_own_end.find(a);
            if (it != g_tie_own_end.end() && m[a] != it->second) v = m[a];
        }
    }
    const std::vector<EeByteRun> runs = own_view_run([&]() { run(); });
    static const bool trace = std::getenv("RAC3_VIEW_TIE_TRACE") != nullptr;
    if (trace) std::fprintf(stderr, "[tie] quiet run done: %zu runs\n", runs.size());
    // the game's own run's lasting bytes (and the picture's ones it did not write, as they were before: the game's)
    g_tie_own.clear();
    for (const EeByteRun& r : runs)
        for (size_t i = 0; i < r.after.size(); ++i)
            if (tie_lasting(r.addr + static_cast<uint32_t>(i))) g_tie_own[r.addr + static_cast<uint32_t>(i)] = r.after[i];
    // the widened run from the picture's history
    uint8_t* m = ee_get_ram_base();
    for (const auto& [a, v] : g_tie_pic) {
        g_tie_own.emplace(a, m[a]);
        m[a] = v;
    }
    std::vector<EeByteRun> wide;
    if (trace) std::fprintf(stderr, "[tie] own %zu bytes, picture %zu; the widened run\n", g_tie_own.size(), g_tie_pic.size());
    ee_journal_begin();
    const eer::TrRet ret = run();
    ee_journal_commit(wide);
    if (trace) std::fprintf(stderr, "[tie] widened run done: %zu runs\n", wide.size());
    // (the values right after it: a byte the frame writes again later is the frame's, tie_own_apply)
    for (const EeByteRun& r : wide)
        for (size_t i = 0; i < r.after.size(); ++i) {
            const uint32_t a = r.addr + static_cast<uint32_t>(i);
            if (!tie_lasting(a)) continue;
            g_tie_own.emplace(a, r.before[i]);
            g_tie_pic[a] = 0;  // (its value taken at the frame's end)
        }
    g_tie_after.clear();
    for (const auto& [a, v] : g_tie_own) g_tie_after[a] = m[a];
    if (g_debug && g_tie_runs % 60 == 0)
        std::fprintf(stderr, "[view] tie pass run in the game's own view (%llu): %zu runs, instances %06x..%06x\n", static_cast<unsigned long long>(g_tie_runs), runs.size(), lo, hi);
    ++g_tie_runs;
    return ret;
}

// orig: (none) the draw frame's end: the picture's history taken from memory, the game's own values put in; the bytes where they differ
// kept for the packet's transfers (tie_send)
void tie_own_apply() {
    if (g_tie_own.empty()) return;
    static const bool trace = std::getenv("RAC3_VIEW_TIE_TRACE") != nullptr;
    if (trace) std::fprintf(stderr, "[tie] the frame's end: %zu bytes\n", g_tie_own.size());
    uint8_t* m = ee_get_ram_base();
    g_tie_send.clear();
    g_tie_own_end.clear();
    for (const auto& [a, own] : g_tie_own) {
        const uint8_t pic = m[a];
        if (pic != g_tie_after[a]) {  // (written since by the frame: the frame's, in both histories)
            if (g_tie_pic.count(a) != 0) g_tie_pic[a] = pic;
            g_tie_own_end[a] = pic;
            continue;
        }
        if (g_tie_pic.count(a) != 0) g_tie_pic[a] = pic;
        m[a] = own;
        g_tie_own_end[a] = own;
        if (own != pic) g_tie_send.push_back({a, own, pic});
    }
    g_tie_own.clear();
}

// orig: (none) a transfer of the frame packet (VIF1) started while the last frame's tie bytes differ: walked now (its copy to the sink)
// with the widened run's bytes where memory still holds the game's, then memory as it was; the transfer itself silent
bool tie_send(int ch, uint32_t tadr) {
    if (ch != 1 || g_tie_send.empty() || g_run != 0 || ee_journal_active()) return false;
    const uint32_t t = tadr & 0x01fffff0u, chcr = hw_dma_chcr(1);
    if (((chcr >> 2) & 3u) != 1u || t < std::min(lw(kBuffers()), lw(kBuffers() + 4)) || t >= 0x0089e000u) return false;  // (a source chain in the frame packets only)
    uint8_t* m = ee_get_ram_base();
    std::vector<const TieSwap*> swapped;
    for (const TieSwap& t : g_tie_send)
        if (m[t.a] == t.own) {
            m[t.a] = t.pic;
            swapped.push_back(&t);
        }
    static const bool trace = std::getenv("RAC3_VIEW_TIE_TRACE") != nullptr;
    if (trace) std::fprintf(stderr, "[tie] send %06x: %zu bytes swapped\n", t, swapped.size());
    hw_dma_walk_copy(1, tadr, chcr & ~0x30u);
    for (const TieSwap* t : swapped) m[t->a] = t->own;
    hw_dma_silence(1u << 1);
    return true;
}

// ---- the oracle (RAC3_VIEW_RUNS=2): the double run, and what the single run leaves that the game's own does not ----

bool g_double = false, g_oracle = false;
uint64_t g_oracle_every = 500;
struct DiffStat {
    uint64_t frames = 0, first = 0, last = 0;
};
std::map<uint32_t, DiffStat> g_diffs;  // (by 16-byte line: the frames the single run left it otherwise)
uint64_t g_oracle_frames = 0, g_oracle_dirty = 0, g_vu0_diff = 0;
uint64_t g_host_frame = 0;

void oracle_print(const char* why) {
    // the lines merged into ranges (contiguous lines with the same counts)
    std::fprintf(stderr, "[view-oracle] %s: %llu draw frames, %llu with bytes differing outside the packets, VU0 differing %llu; ranges:\n", why,
                 static_cast<unsigned long long>(g_oracle_frames), static_cast<unsigned long long>(g_oracle_dirty), static_cast<unsigned long long>(g_vu0_diff));
    uint32_t lo = 0, hi = 0;
    DiffStat cur{};
    int n = 0;
    auto flush = [&]() {
        if (hi != 0 && n < 4000)
            std::fprintf(stderr, "[view-oracle]   %06x..%06x frames %llu (first %llu, last %llu)\n", lo, hi, static_cast<unsigned long long>(cur.frames),
                         static_cast<unsigned long long>(cur.first), static_cast<unsigned long long>(cur.last));
        ++n;
    };
    for (const auto& [a, d] : g_diffs) {
        if (hi != 0 && a <= hi + 0x40) {  // (lines close together: one range, its counts the most of them)
            hi = a + 16;
            cur.frames = std::max(cur.frames, d.frames);
            cur.first = std::min(cur.first, d.first);
            cur.last = std::max(cur.last, d.last);
            continue;
        }
        flush();
        lo = a;
        hi = a + 16;
        cur = d;
    }
    flush();
}

// orig: (none) the single run's memory (`pic` wide) against the game's own run's (`pic` own): the lines that differ, the packet buffers
// left out (the drawing's own output, sent to the GS)
void oracle_note(const Picture& pic, uint64_t frame, const vu0::Vu0& vw, const vu0::Vu0& vo) {
    ++g_oracle_frames;
    const uint32_t b0 = lw(kBuffers()), b1 = lw(kBuffers() + 4), bs = 0x180000;
    auto in_packets = [&](uint32_t a) { return (a >= b0 && a < b0 + bs) || (a >= b1 && a < b1 + bs); };
    bool dirty = false;
    std::vector<std::pair<uint32_t, uint32_t>> first;
    for (const auto& [pn, p] : pic.pages)
        for (const auto& [o, n] : p->diffs) {
            const uint32_t a = pn * kPage + o;
            if (in_packets(a)) continue;
            dirty = true;
            first.emplace_back(a, n);
            for (uint32_t l = a & ~15u; l < a + n; l += 16) {
                DiffStat& d = g_diffs[l];
                if (d.last == frame && d.frames != 0) continue;
                if (d.frames++ == 0) d.first = frame;
                d.last = frame;
            }
        }
    const bool vu = std::memcmp(vw.st.mem.data(), vo.st.mem.data(), 4096) != 0 || std::memcmp(vw.st.vf.data(), vo.st.vf.data(), sizeof vw.st.vf) != 0 ||
                    std::memcmp(vw.st.vi.data(), vo.st.vi.data(), sizeof vw.st.vi) != 0;
    if (vu) ++g_vu0_diff;
    if (dirty) {
        if (++g_oracle_dirty <= 40) {
            std::sort(first.begin(), first.end());
            std::string l;
            char t[40];
            for (size_t i = 0; i < first.size() && i < 24; ++i) {
                std::snprintf(t, sizeof t, " %06x+%u", first[i].first, first[i].second);
                l += t;
            }
            std::fprintf(stderr, "[view-oracle] frame %llu: %zu runs differ:%s%s\n", static_cast<unsigned long long>(frame), first.size(), l.c_str(),
                         first.size() > 24 ? " ..." : "");
        }
    }
    // (RAC3_VIEW_ORACLE_SHOW=<lo>-<hi>,..: the words that differ there, both runs' values, the first 30 frames each range)
    static std::vector<std::pair<uint32_t, uint32_t>> show;
    static std::vector<int> shown;
    static bool read = false;
    if (!read) {
        read = true;
        if (const char* e = std::getenv("RAC3_VIEW_ORACLE_SHOW"))
            for (const char* p = e; *p != '\0';) {
                char* q = nullptr;
                const uint32_t lo = static_cast<uint32_t>(std::strtoul(p, &q, 16));
                if (q == p || *q != '-') break;
                p = q + 1;
                const uint32_t hi = static_cast<uint32_t>(std::strtoul(p, &q, 16));
                show.emplace_back(lo, hi);
                p = *q == ',' ? q + 1 : q;
                if (q == p && *p != '\0') break;
            }
        shown.assign(show.size(), 0);
    }
    for (size_t i = 0; i < show.size(); ++i) {
        if (shown[i] >= 30) continue;
        std::string l;
        for (uint32_t a = show[i].first & ~3u; a < show[i].second; a += 4) {
            const auto it = pic.pages.find(a / kPage);
            if (it == pic.pages.end()) continue;
            uint32_t ow, ww;
            std::memcpy(&ow, it->second->own + a % kPage, 4);
            std::memcpy(&ww, it->second->wide + a % kPage, 4);
            if (ow == ww) continue;
            char t[64];
            std::snprintf(t, sizeof t, " %06x: %08x/%08x", a, ow, ww);
            l += t;
        }
        if (!l.empty()) {
            ++shown[i];
            std::fprintf(stderr, "[view-oracle] show %llu (own/wide):%s\n", static_cast<unsigned long long>(frame), l.c_str());
        }
    }
    if (g_oracle_frames % g_oracle_every == 0) oracle_print("so far");
}

// orig: (none) the draw frame 0x4010d0 (the outermost hook): with the defaults as it is; widened, once with the targeted fixes (or
// twice: the oracle, view_widen.h)
eer::TrRet frame_hook(TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3,
                      float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    struct Phase {
        Phase() { ee_read_watch_phase(1); }
        ~Phase() { ee_read_watch_phase(0); }
    } phase;
    auto run = [&]() {
        return g_prev != nullptr ? g_prev(orig, a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19)
                                 : orig(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
    };
    static const bool check = std::getenv("RAC3_VIEW_PROJ_CHECK") != nullptr;
    if (check) projection_setup_check();
    const float w = g_widen.load(std::memory_order_relaxed), f = g_fov.load(std::memory_order_relaxed);
    // the game's own 16:9 option (0x1439fd, for a 16:9 TV: its y tangent over 4/3, an anamorphic picture) is not followed: the
    // Graphics page's Aspect Ratio makes the picture's shape; the byte is left as it is (the game's state), its crop undone here
    const bool game_wide = lbu(0x001439fd) != 0;
    static const bool force = std::getenv("RAC3_VIEW_FORCE") != nullptr;  // (testing: the widened view's code at 4:3 too)
    const float lod = view_lod();  // (M8: Level of Detail, the picture's run only: view_lod.h; the double run at 4:3 too)
    if ((w == 1.0f && f == 1.0f && !game_wide && !force && (lod == 1.0f || !g_double)) || !lv_here() || ee_journal_active() || !(lwf(P() + 0xb0) > 0.0f)) {
        if (g_debug && (w != 1.0f || f != 1.0f) && ++g_skipped % 60 == 1)
            std::fprintf(stderr, "[view] draw frame not widened (%llu): overlay %d, journal %d, tangent %g\n", static_cast<unsigned long long>(g_skipped),
                         dispatch_overlay(), ee_journal_active() ? 1 : 0, static_cast<double>(lwf(P() + 0xb0)));
        g_last = false;
        if (g_pics.empty() || !lv_here()) return run();
        // (the double run turned off: the packets of the widened draw frames before sent as their pictures, this one as it is)
        const eer::TrRet r = run();
        auto pic = std::make_unique<Picture>();
        pic->plain = true;
        pic->base = lw(kBuffers() + 4 * lw(kCurrent()));
        pic->own_parts = {pic->base & 0x01fffff0u};
        while (g_pics.size() >= 2) g_pics.erase(g_pics.begin());
        g_pics.push_back(std::move(pic));
        if (g_pics.front()->plain) g_pics.clear();
        return r;
    }
    const float xs = w * f, ys = game_wide ? f * (4.0f / 3.0f) : f;
    if (!g_double) {
        // the single run: the frame drawn in the widened projection, the game's own put back where the game reads it
        if (g_frames++ == 0) std::printf("[view] the widened view: x %.3f, y %.3f (the draw frame drawn widened, the game's state kept)\n", xs, ys);
        window_open(xs, ys);
        const eer::TrRet ret = run();
        window_close();
        return ret;
    }
    host::EeRunState before;
    host::ee_run_save(before);
    // 1. the picture: the single run's frame (the widened projection, the targeted fixes), on a journal; the transfers started before
    // it are silent if it makes them run (they run in the game's own run or after it, as at 4:3); what it changed then put back,
    // memory and the rest
    hw_dma_silence(hw_dma_pending());
    std::vector<EeByteRun> wide, own;
    ee_journal_begin();
    g_run = 1;
    window_open(xs, ys);
    view_lod_patch(lod);  // (M8: the distances the passes read scaled, on the journal: put back with the rest)
    run();
    window_close();
    g_run = 0;
    if (hw_dma_pending() != 0) hw_dma_flush();  // (a transfer it started: sent now, with the picture; those before it silent)
    const uint32_t base = lw(kBuffers() + 4 * lw(kCurrent())), wide_end = lw(kCursor());
    std::vector<uint32_t> wide_parts = parts_of(base, wide_end);
    ee_journal_commit(wide);
    vu0::Vu0 vu_wide;
    if (g_oracle) vu_wide = vu0::global();
    host::ee_run_undo(wide);
    host::ee_run_restore(before);
    // 2. the game's own: the same frame from the same state in its own projection, nothing of it shown (the transfers it starts
    // silent, the FIFOs' quadwords dropped, no observer of its drawing); what it leaves is the game's state, as at 4:3
    const auto spr_obs = g_spr_dma_observer;
    const auto moby_obs = g_moby_draw_observer;
    g_spr_dma_observer = nullptr;
    g_moby_draw_observer = nullptr;
    mrp::frame_hooks_quiet(true);
    hw_dma_quiet(true);
    g_run = 2;
    ee_journal_begin();
    const eer::TrRet ret = run();
    const uint32_t own_end = lw(kCursor());
    ee_journal_commit(own);
    g_run = 0;
    hw_dma_quiet(false);
    mrp::frame_hooks_quiet(false);
    g_spr_dma_observer = spr_obs;
    g_moby_draw_observer = moby_obs;
    // the picture the packet is sent as (on_kick)
    std::unique_ptr<Picture> pic = picture_make(wide, own, own_end);
    pic->base = base;
    pic->own_end = own_end;
    pic->wide_end = wide_end;
    pic->own_parts = parts_of(base, own_end);
    for (uint32_t& a : pic->own_parts) a &= 0x01fffff0u;
    pic->wide_parts = std::move(wide_parts);
    if (g_oracle) oracle_note(*pic, g_host_frame, vu_wide, vu0::global());
    if (g_debug && g_frames % 60 == 0)
        std::fprintf(stderr, "[view] frame %llu: %zu / %zu runs, %zu pages differ, packet %06x..%06x own (%zu parts) / %06x widened (%zu parts); parts sent %llu, missing %llu, runs swapped %llu; tails after the frame %llu (%llu bytes), not relocatable %llu\n",
                     static_cast<unsigned long long>(g_frames), wide.size(), own.size(), pic->pages.size(), base, own_end, pic->own_parts.size(), wide_end,
                     pic->wide_parts.size(), static_cast<unsigned long long>(g_segs), static_cast<unsigned long long>(g_segs_missing), static_cast<unsigned long long>(g_bytes),
                     static_cast<unsigned long long>(g_tails), static_cast<unsigned long long>(g_tail_bytes), static_cast<unsigned long long>(g_tails_not));
    while (g_pics.size() >= 2) g_pics.erase(g_pics.begin());
    g_pics.push_back(std::move(pic));
    if (g_frames++ == 0) std::printf("[view] the widened view: x %.3f, y %.3f (the draw frame drawn widened for the picture, then in the game's own view)\n", xs, ys);
    return ret;
}
}  // namespace

void view_widen_set(float widen, float fov) {
    g_widen.store(widen, std::memory_order_relaxed);
    g_fov.store(fov, std::memory_order_relaxed);
}

void view_widen_install() {
    g_debug = std::getenv("RAC3_VIEW_DEBUG") != nullptr;
    const char* runs = std::getenv("RAC3_VIEW_RUNS");
    g_oracle = std::getenv("RAC3_VIEW_ORACLE") != nullptr;
    // the double run is the default (the game's state proved the same as at 4:3); RAC3_VIEW_RUNS=1 the single run (testing)
    g_double = g_oracle || runs == nullptr || std::atoi(runs) != 1;
    if (const char* e = std::getenv("RAC3_VIEW_ORACLE_EVERY")) g_oracle_every = std::max<uint64_t>(1, std::strtoull(e, nullptr, 10));
    g_prev = dispatch_hook_of(kFrame);
    dispatch_set_hook(kFrame, &frame_hook);
    g_view_own_cull = &own_cull;
    if (const char* e = std::getenv("RAC3_VIEW_TIE_RERUN")) g_tie_rerun = std::atoi(e) != 0;  // (testing: 0 the tie pass once, widened)
    g_prev_tie = dispatch_hook_of(0x004af6d0);
    dispatch_set_hook(0x004af6d0, &tie_hook);
    g_prev_part = dispatch_hook_of(0x0045e810);
    dispatch_set_hook(0x0045e810, &part_hook);
    g_dma_kick_observer = &on_kick;  // (the double run's packet parts; the transfers of the runs not shown silent)
}

void view_widen_report() {
    if (g_oracle) oracle_print("at exit");
}

void view_widen_frame(uint64_t frame) {
    g_host_frame = frame;
    static const uint64_t stop = std::getenv("RAC3_ACCESS_MAP_TO") != nullptr ? std::strtoull(std::getenv("RAC3_ACCESS_MAP_TO"), nullptr, 10) : 0;
    if (stop != 0 && frame == stop) ee_read_watch_stop();
}

bool view_picture_scale(float& sx, float& sy) {
    if (!g_last) return false;
    sx = g_sx;
    sy = g_sy;
    return true;
}

int view_widen_run() { return g_run; }

bool view_window_tangents(float& tx, float& ty) {
    if (!g_last) return false;
    tx = g_tx;
    ty = g_ty;
    return true;
}

}  // namespace rac3::mrpw
