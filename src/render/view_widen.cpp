// The widened view (view_widen.h). Host code, and the hand port of RAC3's projection set-up 0x3ffac8.
#include <render/view_widen.h>
#include <render/hud_wide.h>
#include <render/stage_ends.h>
#include <render/view_lod.h>

#include <game/level_map.h>
#include <game/common.h>
#include <game/ovl/moby_draw.h>
#include <game/render/render_frame_window.h>
#include <host/ee_run_state.h>
#include <mrp/frame_hooks.h>
#include <runtime/kernel/ee_hw.h>
#include <runtime/kernel/ee_hw_observe.h>
#include <game/dispatch.h>
#include <game/lib/ee_regs.h>
#include <runtime/kernel/ee_journal.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/kernel/ee_read_watch.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>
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

#if !defined(_WIN32)
#include <sys/resource.h>
#endif
#include <platform/platform.h>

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
uint64_t g_widened = 0;  // (the draw frames drawn widened)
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
uint64_t g_host_frame = 0;  // (the host's frame: the notes)
int g_run = 0;  // the draw frame's run going on: 0 none, 1 the widened, 2 the game's own
uint64_t g_frames = 0, g_skipped = 0, g_segs = 0, g_segs_missing = 0, g_bytes = 0;

// What the draw frame drawn widened left in EE memory beside what the game's own run left: per 4 KB page where they differ, the
// page as the game's run left it (`own`) and as the widened run left it (`wide`: its bytes where it wrote, the bytes before the
// frame where only the game's run wrote); the scratchpad likewise
struct PageImg {
    uint8_t own[kPage], wide[kPage];
    std::vector<std::pair<uint16_t, uint16_t>> diffs;  // (the runs of bytes where they differ: offset, length)
};
// (M38) RAC3_PERF_PAGE_POOL: a dropped picture's page images kept for the next pictures (picture_make_pages), not freed and made
// again zero-filled (std::make_unique) each frame; =0 as before. Storage only: every byte of an image is written before it is read
std::vector<std::unique_ptr<PageImg>> g_page_spares;
bool page_pool_on() {
    static const bool on = std::getenv("RAC3_PERF_PAGE_POOL") == nullptr || std::atoi(std::getenv("RAC3_PERF_PAGE_POOL")) != 0;
    return on;
}
uint64_t g_pool_taken = 0, g_pool_made = 0;
std::unique_ptr<PageImg> page_img() {
    if (page_pool_on() && !g_page_spares.empty()) {
        std::unique_ptr<PageImg> p = std::move(g_page_spares.back());
        g_page_spares.pop_back();
        p->diffs.clear();
        ++g_pool_taken;
        return p;
    }
    ++g_pool_made;
    return std::make_unique<PageImg>();
}
struct Picture {
    Picture() = default;
    Picture(const Picture&) = delete;
    Picture& operator=(const Picture&) = delete;
    ~Picture() {
        if (!page_pool_on()) return;
        for (auto& [pn, img] : pages)
            if (img && g_page_spares.size() < 4096) g_page_spares.push_back(std::move(img));
    }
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

// (M24) bytes appended to a vector by resize and memcpy: vector<uint8_t>::insert of a pointer range compiles to a byte loop here
// (GCC 15, -O2), a tenth of the game thread's time on level 1 in the stream captures and the journal
[[maybe_unused]] inline void append_bytes(std::vector<uint8_t>& v, const uint8_t* b, const uint8_t* e) {
    const size_t at = v.size(), n = static_cast<size_t>(e - b);
    v.resize(at + n);
    if (n != 0) std::memcpy(v.data() + at, b, n);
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

// orig: (none) (M24) the runs of bytes where a and b differ in [b0, b1) (offsets in the page), appended to `out`: eight bytes at a
// time, the first and last differing byte of a word found from the bits of their xor (the same runs as a byte by byte scan)
void diff_runs(const uint8_t* a, const uint8_t* b, uint32_t b0, uint32_t b1, std::vector<std::pair<uint16_t, uint16_t>>& out) {
    constexpr uint64_t k7f = 0x7f7f7f7f7f7f7f7full;
    auto eq_mask = [](uint64_t d) { return ~(((d & k7f) + k7f) | d | k7f); };  // (0x80 in each byte where d is 0)
    // (M31, RAC3_PERF_VIEW_DIFF=0: as before) the range alike found at once by the C library's compare (most pages are), and alike
    // stretches 32 bytes at a time
    static const bool quick = std::getenv("RAC3_PERF_VIEW_DIFF") == nullptr || std::atoi(std::getenv("RAC3_PERF_VIEW_DIFF")) != 0;
    if (quick && b1 > b0 && std::memcmp(a + b0, b + b0, b1 - b0) == 0) return;
    uint32_t o = b0;
    while (o < b1) {
        if (quick && o + 32 <= b1) {
            uint64_t x[4], y[4];
            std::memcpy(x, a + o, 32);
            std::memcpy(y, b + o, 32);
            if (((x[0] ^ y[0]) | (x[1] ^ y[1]) | (x[2] ^ y[2]) | (x[3] ^ y[3])) == 0) {
                o += 32;
                continue;
            }
        }
        if (o + 8 <= b1) {
            uint64_t x, y;
            std::memcpy(&x, a + o, 8);
            std::memcpy(&y, b + o, 8);
            const uint64_t d = x ^ y;
            if (d == 0) {
                o += 8;
                continue;
            }
            o += static_cast<uint32_t>(__builtin_ctzll(d)) / 8;  // (the first byte that differs)
        } else if (a[o] == b[o]) {
            ++o;
            continue;
        }
        uint32_t e = o + 1;  // (the run's end: the first equal byte after it)
        while (e < b1) {
            if (e + 8 <= b1) {
                uint64_t x, y;
                std::memcpy(&x, a + e, 8);
                std::memcpy(&y, b + e, 8);
                const uint64_t m = eq_mask(x ^ y);
                if (m == 0) {
                    e += 8;
                    continue;
                }
                e += static_cast<uint32_t>(__builtin_ctzll(m)) / 8;
                break;
            }
            if (a[e] == b[e]) break;
            ++e;
        }
        out.emplace_back(static_cast<uint16_t>(o), static_cast<uint16_t>(e - o));
        o = e;
    }
}

// orig: (none) (M24) the picture from the two runs' pages (picture_make's result, without the byte runs): `w_pages` / `w_saved` the
// widened run's journal (its pages, their bytes before it), `w_after` those pages as it left them, `w_spr` the scratchpad as it left
// it; `o_pages` / `o_saved` the game's run's journal (memory is now the game's run's). A page's widened image is the widened run's
// page where that run's journal had it (the bytes it did not change are the bytes before it, which the game's run started from too),
// else the bytes before the game's run (the bytes before either); its own image is memory. The pages alike are dropped, but the one
// the game closes its packet in when either run changed a byte of it (picture_make makes a page for a byte changed only)
std::unique_ptr<Picture> picture_make_pages(const std::vector<uint32_t>& w_pages, const std::vector<uint8_t>& w_saved, const std::vector<uint8_t>& w_after,
                                            const std::vector<uint8_t>& w_spr, const std::vector<uint32_t>& o_pages, const std::vector<uint8_t>& o_saved,
                                            uint32_t own_end, uint32_t base, uint32_t wide_end, bool check_known) {
    auto pic = std::make_unique<Picture>();
    const uint8_t* ram = ee_get_ram_base();
    const uint8_t* spr = ee_get_scratchpad_base();
    constexpr uint32_t kRamPages = 0x02000000u / kPage;  // (the bytes above 32 MB: not the picture's, as picture_make's)
    const uint32_t end_page = own_end / kPage;
    const uint32_t lo = base & 0x01fffff0u, hi = wide_end & 0x01fffff0u;  // (part_send's packet span)
    static std::vector<int32_t> w_at, o_at;  // (per page: its index in the widened / the game's journal's bytes, -1 none)
    constexpr int32_t kKnown = -2;           // (M31: in the game's journal, its bytes before the widened journal's: ee_journal_known)
    if (w_at.empty()) w_at.assign(kRamPages, -1), o_at.assign(kRamPages, -1);
    for (size_t i = 0; i < w_pages.size(); ++i)
        if (w_pages[i] < kRamPages) w_at[w_pages[i]] = static_cast<int32_t>(i);
    for (size_t i = 0, d = 0; i < o_pages.size(); ++i) {
        const bool known = (o_pages[i] & 0xc0000000u) == 0x40000000u;
        const uint32_t pn = known ? o_pages[i] & 0x3fffffffu : o_pages[i];
        if (pn < kRamPages) o_at[pn] = known ? kKnown : static_cast<int32_t>(d);
        if (!known) ++d;
    }
    static uint64_t known_checked = 0, known_differ = 0;
    auto one = [&](uint32_t pn) {
        const int32_t wi = w_at[pn], oi = o_at[pn];
        if (wi < 0 && oi == -1) return;  // (done already)
        w_at[pn] = o_at[pn] = -1;
        const uint8_t* own = ram + static_cast<size_t>(pn) * kPage;
        // (the page's bytes before the game's run: its journal's, or the widened journal's - the same memory - where it noted it only)
        const uint8_t* o_before = oi >= 0 ? o_saved.data() + static_cast<size_t>(oi) * kPage
                                : oi == kKnown && wi >= 0 ? w_saved.data() + static_cast<size_t>(wi) * kPage : nullptr;
        if (oi == kKnown && wi < 0) std::abort();  // (noted only because the widened journal has it: cannot be)
        if (check_known && oi >= 0 && wi >= 0) {  // (RAC3_PERF_VIEW_KNOWN=2: those bytes are the same)
            ++known_checked;
            if (std::memcmp(o_before, w_saved.data() + static_cast<size_t>(wi) * kPage, kPage) != 0 && known_differ++ < 10)
                std::fprintf(stderr, "[view] known pages: page %05x's bytes before the game's run differ from the widened run's\n", pn * kPage);
            if (known_checked % 200000 == 0)
                std::fprintf(stderr, "[view] known pages: %llu pages checked, %llu differ\n", static_cast<unsigned long long>(known_checked),
                             static_cast<unsigned long long>(known_differ));
        }
        const uint8_t* wide = wi >= 0 ? w_after.data() + static_cast<size_t>(wi) * kPage : o_before;
        // the runs where the bytes differ, but inside the widened packet's span [lo, hi), which part_send copies whole and whose runs
        // it skips: there only whether they differ
        std::vector<std::pair<uint16_t, uint16_t>> diffs;
        const uint32_t a0 = pn * kPage, f0 = std::max(a0, lo), f1 = std::min(a0 + kPage, hi);
        bool inside = false;
        if (f0 < f1) {
            diff_runs(own, wide, 0, f0 - a0, diffs);
            inside = std::memcmp(own + (f0 - a0), wide + (f0 - a0), f1 - f0) != 0;
            diff_runs(own, wide, f1 - a0, kPage, diffs);
        } else {
            diff_runs(own, wide, 0, kPage, diffs);
        }
        bool keep = !diffs.empty() || inside;
        if (!keep && pn == end_page)  // (a byte of it changed by either run)
            keep = (o_before != nullptr && std::memcmp(own, o_before, kPage) != 0) ||
                   (wi >= 0 && std::memcmp(w_after.data() + static_cast<size_t>(wi) * kPage, w_saved.data() + static_cast<size_t>(wi) * kPage, kPage) != 0);
        if (!keep) return;
        std::unique_ptr<PageImg> img = page_img();
        std::memcpy(img->own, own, kPage);
        std::memcpy(img->wide, wide, kPage);
        img->diffs = std::move(diffs);
        pic->pages.emplace(pn, std::move(img));
    };
    for (const uint32_t pn : w_pages)
        if (pn < kRamPages) one(pn);
    for (const uint32_t p : o_pages) {
        const uint32_t pn = (p & 0xc0000000u) == 0x40000000u ? p & 0x3fffffffu : p;
        if (pn < kRamPages) one(pn);
    }
    if (std::memcmp(w_spr.data(), spr, kSpr) != 0) {
        pic->spr_own.assign(spr, spr + kSpr);
        pic->spr_wide.assign(w_spr.begin(), w_spr.begin() + kSpr);
    }
    return pic;
}

// ---- (M38) the double run's host work shared with a thread of its own ----

// RAC3_PERF_PICTURE_THREAD: the picture's pages made by the game's thread and a thread of its own (`rac3-view`), each page's image
// and runs by whichever thread takes it, the pictures' map filled in the pages' order after; the packets' parts walked (parts_of) by
// that thread beside the game's thread's copies (the widened run's pages) and pages (the game's run's). Every one of them only reads
// memory, the journals' pages and the scratchpad, as the one thread did, and nothing writes them until both are done. =0: one thread,
// as before, the default (M38 measured it slower on a quiet machine: docs/performance.md "M38"); =1 on; =2: both, the pictures and
// the parts compared (a summary at exit). Off while reads are watched (the access map, a read watch, the bridge guard:
// ee_ram_ptr_slow's notes belong to the game's thread). The game's thread's waits for the side thread are timed (at exit).
int picture_thread_mode() {
    static const int m = std::getenv("RAC3_PERF_PICTURE_THREAD") == nullptr ? 0 : std::atoi(std::getenv("RAC3_PERF_PICTURE_THREAD"));
    return m;
}
bool reads_plain() { return !ee_read_watch_any() && ee_detail::g_read_last >= 0x02000000u - 1u; }
struct SideThread {
    std::mutex m;
    std::condition_variable cv;
    std::function<void()> job;
    bool busy = false;
    SideThread() {
        std::thread([this] {
            platform::set_thread_name("rac3-view");
            platform::place_thread(platform::ThreadKind::Helper);  // (M39: its cores, RAC3_PERF_AFFINITY)
            for (;;) {
                std::function<void()> j;
                {
                    std::unique_lock<std::mutex> lk(m);
                    cv.wait(lk, [&] { return static_cast<bool>(job); });
                    j = std::move(job);
                    job = nullptr;
                }
                j();
                {
                    const std::lock_guard<std::mutex> lk(m);
                    busy = false;
                }
                cv.notify_all();
            }
        }).detach();
    }
    void start(std::function<void()> f) {
        {
            const std::lock_guard<std::mutex> lk(m);
            job = std::move(f);
            busy = true;
        }
        cv.notify_all();
    }
    double waited_ms = 0;
    uint64_t waits = 0;
    void wait() {
        const auto t0 = std::chrono::steady_clock::now();
        std::unique_lock<std::mutex> lk(m);
        cv.wait(lk, [&] { return !busy; });
        waited_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        ++waits;
    }
};
SideThread& side_thread() {
    static SideThread* s = new SideThread;  // (never destroyed: its thread waits for work until the process ends)
    return *s;
}
uint64_t g_pt_frames = 0, g_pt_checked = 0, g_pt_differ = 0;

// orig: (none) (M38) picture_make_pages's picture (the same pages, images and runs, the map filled in the same order) with the pages'
// work shared with the side thread, which first walks `own_parts_out`'s parts (parts_of(base, own_end)) when it is given
std::unique_ptr<Picture> picture_make_pages_shared(const std::vector<uint32_t>& w_pages, const std::vector<uint8_t>& w_saved, const std::vector<uint8_t>& w_after,
                                                   const std::vector<uint8_t>& w_spr, const std::vector<uint32_t>& o_pages, const std::vector<uint8_t>& o_saved,
                                                   uint32_t own_end, uint32_t base, uint32_t wide_end, std::vector<uint32_t>* own_parts_out) {
    auto pic = std::make_unique<Picture>();
    const uint8_t* ram = ee_get_ram_base();
    const uint8_t* spr = ee_get_scratchpad_base();
    constexpr uint32_t kRamPages = 0x02000000u / kPage;
    const uint32_t end_page = own_end / kPage;
    const uint32_t lo = base & 0x01fffff0u, hi = wide_end & 0x01fffff0u;
    static std::vector<int32_t> w_at, o_at;
    constexpr int32_t kKnown = -2;
    if (w_at.empty()) w_at.assign(kRamPages, -1), o_at.assign(kRamPages, -1);
    for (size_t i = 0; i < w_pages.size(); ++i)
        if (w_pages[i] < kRamPages) w_at[w_pages[i]] = static_cast<int32_t>(i);
    for (size_t i = 0, d = 0; i < o_pages.size(); ++i) {
        const bool known = (o_pages[i] & 0xc0000000u) == 0x40000000u;
        const uint32_t pn = known ? o_pages[i] & 0x3fffffffu : o_pages[i];
        if (pn < kRamPages) o_at[pn] = known ? kKnown : static_cast<int32_t>(d);
        if (!known) ++d;
    }
    // the pages in picture_make_pages's order (the widened journal's, then the game's not met yet), each once
    struct Item {
        uint32_t pn;
        int32_t wi, oi;
    };
    static std::vector<Item> items;
    items.clear();
    auto take = [&](uint32_t pn) {
        const int32_t wi = w_at[pn], oi = o_at[pn];
        if (wi < 0 && oi == -1) return;
        w_at[pn] = o_at[pn] = -1;
        if (oi == kKnown && wi < 0) std::abort();
        items.push_back({pn, wi, oi});
    };
    for (const uint32_t pn : w_pages)
        if (pn < kRamPages) take(pn);
    for (const uint32_t p : o_pages) {
        const uint32_t pn = (p & 0xc0000000u) == 0x40000000u ? p & 0x3fffffffu : p;
        if (pn < kRamPages) take(pn);
    }
    const size_t n = items.size();
    static std::vector<std::unique_ptr<PageImg>> res, pre;
    res.clear();
    res.resize(n);
    pre.clear();
    if (page_pool_on())
        while (pre.size() < n && !g_page_spares.empty()) {
            pre.push_back(std::move(g_page_spares.back()));
            g_page_spares.pop_back();
        }
    std::atomic<size_t> next{0}, pre_at{0};
    std::atomic<uint64_t> made{0};
    auto work = [&]() {
        for (;;) {
            const size_t i0 = next.fetch_add(8, std::memory_order_relaxed);
            if (i0 >= n) return;
            for (size_t i = i0; i < std::min(n, i0 + 8); ++i) {
                const Item& it = items[i];
                const uint8_t* own = ram + static_cast<size_t>(it.pn) * kPage;
                const uint8_t* o_before = it.oi >= 0 ? o_saved.data() + static_cast<size_t>(it.oi) * kPage
                                          : it.oi == kKnown && it.wi >= 0 ? w_saved.data() + static_cast<size_t>(it.wi) * kPage : nullptr;
                const uint8_t* wide = it.wi >= 0 ? w_after.data() + static_cast<size_t>(it.wi) * kPage : o_before;
                std::vector<std::pair<uint16_t, uint16_t>> diffs;
                const uint32_t a0 = it.pn * kPage, f0 = std::max(a0, lo), f1 = std::min(a0 + kPage, hi);
                bool inside = false;
                if (f0 < f1) {
                    diff_runs(own, wide, 0, f0 - a0, diffs);
                    inside = std::memcmp(own + (f0 - a0), wide + (f0 - a0), f1 - f0) != 0;
                    diff_runs(own, wide, f1 - a0, kPage, diffs);
                } else {
                    diff_runs(own, wide, 0, kPage, diffs);
                }
                bool keep = !diffs.empty() || inside;
                if (!keep && it.pn == end_page)
                    keep = (o_before != nullptr && std::memcmp(own, o_before, kPage) != 0) ||
                           (it.wi >= 0 && std::memcmp(w_after.data() + static_cast<size_t>(it.wi) * kPage, w_saved.data() + static_cast<size_t>(it.wi) * kPage, kPage) != 0);
                if (!keep) continue;
                const size_t k = pre_at.fetch_add(1, std::memory_order_relaxed);
                std::unique_ptr<PageImg> img;
                if (k < pre.size()) {
                    img = std::move(pre[k]);
                    img->diffs.clear();
                } else {
                    img = std::make_unique<PageImg>();
                    made.fetch_add(1, std::memory_order_relaxed);
                }
                std::memcpy(img->own, own, kPage);
                std::memcpy(img->wide, wide, kPage);
                img->diffs = std::move(diffs);
                res[i] = std::move(img);
            }
        }
    };
    SideThread& st = side_thread();
    st.start([&]() {
        if (own_parts_out != nullptr) *own_parts_out = parts_of(base, own_end);
        work();
    });
    work();
    st.wait();
    const size_t used = std::min(pre_at.load(), pre.size());
    g_pool_taken += used;
    g_pool_made += made.load();
    for (size_t k = used; k < pre.size(); ++k) g_page_spares.push_back(std::move(pre[k]));
    for (size_t i = 0; i < n; ++i)
        if (res[i]) pic->pages.emplace(items[i].pn, std::move(res[i]));
    if (std::memcmp(w_spr.data(), spr, kSpr) != 0) {
        pic->spr_own.assign(spr, spr + kSpr);
        pic->spr_wide.assign(w_spr.begin(), w_spr.begin() + kSpr);
    }
    return pic;
}

// (=2) whether two pictures are the same (pages, images, runs, the scratchpad's)
bool picture_same(const Picture& a, const Picture& b) {
    if (a.pages.size() != b.pages.size() || a.spr_own != b.spr_own || a.spr_wide != b.spr_wide) return false;
    for (const auto& [pn, img] : a.pages) {
        const auto it = b.pages.find(pn);
        if (it == b.pages.end()) return false;
        if (std::memcmp(img->own, it->second->own, kPage) != 0 || std::memcmp(img->wide, it->second->wide, kPage) != 0 || img->diffs != it->second->diffs) return false;
    }
    return true;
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
            append_bytes(tail, ram + t, ram + t + 16 + qwc * 16);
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

// orig: (none) (M24) m[i] = wide[i] where m[i] == own[i], for i < n: eight bytes at a time (the bytes equal found exactly, without
// a branch per byte)
void merge_where_own(uint8_t* m, const uint8_t* own, const uint8_t* wide, size_t n) {
    size_t i = 0;
    constexpr uint64_t k7f = 0x7f7f7f7f7f7f7f7full;
    for (; i + 8 <= n; i += 8) {
        uint64_t x, o, w;
        std::memcpy(&x, m + i, 8);
        std::memcpy(&o, own + i, 8);
        std::memcpy(&w, wide + i, 8);
        const uint64_t d = x ^ o;
        const uint64_t z = ~(((d & k7f) + k7f) | d | k7f);  // (0x80 in each byte where d is 0)
        const uint64_t mask = (z >> 7) * 0xffu;
        x = (x & ~mask) | (w & mask);
        std::memcpy(m + i, &x, 8);
    }
    for (; i < n; ++i)
        if (m[i] == own[i]) m[i] = wide[i];
}

// (testing, RAC3_PERF_VIEW_OVERLAY=2) a quick hash of EE memory and the scratchpad (eight bytes at a time)
uint64_t ram_hash_quick() {
    uint64_t h = 0x9e3779b97f4a7c15ull;
    auto mix = [&h](const uint8_t* p, size_t n) {
        for (size_t i = 0; i + 8 <= n; i += 8) {
            uint64_t w;
            std::memcpy(&w, p + i, 8);
            h = (h ^ w) * 0x100000001b3ull + (h >> 29);
        }
    };
    mix(ee_get_ram_base(), 0x02000000u);
    mix(ee_get_scratchpad_base(), kSpr);
    return h;
}

void part_walk_ram(Picture& pic, size_t k, uint32_t chcr, const std::vector<uint8_t>& tail, int lazy);
void part_walk_overlay(Picture& pic, size_t k, uint32_t chcr, const std::vector<uint8_t>& tail);

// orig: (none) part `k` of the picture's packet sent (its copy, to the sink and the observers) as the widened run left memory: the
// packet's bytes the widened run's (its closing tag after its own end), elsewhere the widened run's bytes where memory still holds
// what the game's run left there (what was written since stays); then memory as it was. (M9) The last part: what the game appended
// after the draw frame (packet_tail) after the widened packet's end, then the closing tag - before, the closing tag was put at the
// widened run's end and that was lost (the level-end cutscene's letterbox bars, missing in any widened view)
void part_send(Picture& pic, size_t k, uint32_t chcr) {
    // (M43, testing: RAC3_WALK_STATS=1) the parts' sends timed and their walks' bytes, a line every 600 frames
    static const bool stats = std::getenv("RAC3_WALK_STATS") != nullptr;
    struct Timed {
        bool on;
        std::chrono::steady_clock::time_point t0;
        uint64_t b0, c0;
        long f0;
        static long minflt() {
#if defined(RUSAGE_THREAD)
            rusage u{};
            getrusage(RUSAGE_THREAD, &u);
            return u.ru_minflt + u.ru_majflt;
#else
            return 0;  // (not counted there)
#endif
        }
        ~Timed() {
            if (!on) return;
            static double ns = 0;
            static uint64_t parts = 0, bytes = 0, from = 0, cns = 0, flt = 0;
            ns += static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
            bytes += hw_walk_stat_bytes() - b0;
            cns += hw_walk_stat_copy_ns() - c0;
            flt += static_cast<uint64_t>(minflt() - f0);
            ++parts;
            if (g_host_frame >= from + 600) {
                const double fr = static_cast<double>(g_host_frame - from);
                std::fprintf(stderr, "[view] (M43) frames %llu..%llu: %.1f parts a frame, their sends %.3f ms a frame (the page table's copies %.3f), %.3f MB walked a frame, %.1f page faults a frame\n",
                             static_cast<unsigned long long>(from), static_cast<unsigned long long>(g_host_frame), static_cast<double>(parts) / fr, ns / 1e6 / fr,
                             static_cast<double>(cns) / 1e6 / fr, static_cast<double>(bytes) / 1048576.0 / fr, static_cast<double>(flt) / fr);
                from = g_host_frame;
                ns = 0;
                parts = bytes = cns = flt = 0;
            }
        }
    } timed{stats, stats ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{}, stats ? hw_walk_stat_bytes() : 0,
            stats ? hw_walk_stat_copy_ns() : 0, stats ? Timed::minflt() : 0};
    pic.sent |= 1u << k;
    if (k >= pic.wide_parts.size()) {
        ++g_segs_missing;
        return;
    }
    // (the last part: the game's packet tail, read before the widened bytes go over it)
    std::vector<uint8_t> tail;
    if (k + 1 == pic.own_parts.size()) {
        tail = packet_tail(pic.own_end);
        if (tail.empty()) ++g_tails_not;
        else if (tail.size() > 16) ++g_tails, g_tail_bytes += tail.size() - 16;
    }
    // (M24) the picture's pages put in memory as the part's walk reads them (g_dma_read_hook), not all of them for every part:
    // RAC3_PERF_VIEW_LAZY=0 all first, as before; =2 both ways, the streams handed on compared
    static const int lazy = std::getenv("RAC3_PERF_VIEW_LAZY") == nullptr ? 1 : std::atoi(std::getenv("RAC3_PERF_VIEW_LAZY"));
    // (M31) RAC3_PERF_VIEW_OVERLAY: 1 (with the lazy pages) the picture's pages read by the walk from images merged beside memory, which
    // stays as it is (no page saved, put in and put back); 0 put in memory and back, as before; 2 both, the streams handed on compared
    static const int overlay = lazy != 1 ? 0 : std::getenv("RAC3_PERF_VIEW_OVERLAY") == nullptr ? 1 : std::atoi(std::getenv("RAC3_PERF_VIEW_OVERLAY"));
    if (overlay == 0 || ee_read_watch_any()) {
        part_walk_ram(pic, k, chcr, tail, lazy);
    } else if (overlay == 1) {
        part_walk_overlay(pic, k, chcr, tail);
    } else {  // (=2: memory's way first into a stream of its own, nothing shown; then the overlay's, handed on and compared)
        static std::vector<uint8_t>* s_into = nullptr;
        std::vector<uint8_t> ram_stream, got;
        s_into = &ram_stream;
        const DmaSink real = hw_dma_sink();
        const auto obs = g_vif1_stream_observer;
        g_vif1_stream_observer = nullptr;
        hw_set_dma_sink([](int ch, const uint8_t* b, size_t n) {
            s_into->push_back(static_cast<uint8_t>(ch));
            s_into->insert(s_into->end(), b, b + n);
        });
        const uint64_t before = ram_hash_quick();
        part_walk_ram(pic, k, chcr, tail, 1);
        g_vif1_stream_observer = obs;
        static std::vector<uint8_t>* s_got = nullptr;
        static DmaSink s_real = nullptr;
        s_got = &got;
        s_real = real;
        hw_set_dma_sink([](int ch, const uint8_t* b, size_t n) {
            s_got->push_back(static_cast<uint8_t>(ch));
            s_got->insert(s_got->end(), b, b + n);
            s_real(ch, b, n);
        });
        part_walk_overlay(pic, k, chcr, tail);
        hw_set_dma_sink(real);
        const uint64_t after = ram_hash_quick();
        static uint64_t parts = 0, differ = 0;
        ++parts;
        if ((got != ram_stream || before != after) && differ++ < 10)
            std::fprintf(stderr, "[view] overlay pages: part %zu of frame %llu: the stream differs (%zu / %zu bytes), memory %s\n", k,
                         static_cast<unsigned long long>(g_host_frame), got.size(), ram_stream.size(), before == after ? "the same" : "changed");
        if (parts % 2000 == 0)
            std::fprintf(stderr, "[view] overlay pages: %llu parts checked, %llu differ\n", static_cast<unsigned long long>(parts), static_cast<unsigned long long>(differ));
    }
    ++g_segs;
}

// orig: (none) part_send's walk with the picture's pages put in memory and back (as before M31; RAC3_PERF_VIEW_OVERLAY=0)
void part_walk_ram(Picture& pic, size_t k, uint32_t chcr, const std::vector<uint8_t>& tail, int lazy) {
    uint8_t* ram = ee_get_ram_base();
    uint8_t* spr = ee_get_scratchpad_base();
    const uint32_t lo = pic.base & 0x01fffff0u, hi = pic.wide_end & 0x01fffff0u;
    static std::vector<uint8_t> saved;  // the pages changed, as they were
    static std::vector<uint32_t> saved_pn;
    saved.clear();
    saved_pn.clear();
    auto save = [&](uint32_t pn) {
        for (const uint32_t s : saved_pn)
            if (s == pn) return;
        saved_pn.push_back(pn);
        append_bytes(saved, ram + pn * kPage, ram + (pn + 1) * kPage);
    };
    auto apply = [&](uint32_t pn, const PageImg* p) {
        saved_pn.push_back(pn);
        append_bytes(saved, ram + pn * kPage, ram + (pn + 1) * kPage);
        uint8_t* m = ram + pn * kPage;
        // the packet's bytes the widened run's; elsewhere where memory still holds what the game's run left there
        const uint32_t a0 = pn * kPage, f0 = std::max(a0, lo), f1 = std::min(a0 + kPage, hi);
        if (f0 < f1) std::memcpy(m + (f0 - a0), p->wide + (f0 - a0), f1 - f0);
        static const bool fast = std::getenv("RAC3_PERF_VIEW_MERGE") == nullptr || std::atoi(std::getenv("RAC3_PERF_VIEW_MERGE")) != 0;
        for (const auto& [o, n] : p->diffs) {
            if (!fast) {
                for (uint32_t b = o; b < static_cast<uint32_t>(o) + n; ++b) {
                    const uint32_t a = a0 + b;
                    if ((a < f0 || a >= f1) && m[b] == p->own[b]) m[b] = p->wide[b];
                }
                continue;
            }
            // (M24) the run's bytes outside the packet's [f0, f1), which is the widened run's whole already
            const uint32_t b0 = o, b1 = static_cast<uint32_t>(o) + n;
            const uint32_t p0 = f0 < f1 ? f0 - a0 : kPage, p1 = f0 < f1 ? f1 - a0 : kPage;  // (the packet's span in the page)
            if (b0 < std::min(b1, p0)) merge_where_own(m + b0, p->own + b0, p->wide + b0, std::min(b1, p0) - b0);
            if (std::max(b0, p1) < b1) merge_where_own(m + std::max(b0, p1), p->own + std::max(b0, p1), p->wide + std::max(b0, p1), b1 - std::max(b0, p1));
        }
        g_bytes += p->diffs.size();
    };
    // (the pages the closing tag or the tail is written into: put in first, the tail written over them as before)
    const uint32_t t0 = hi / kPage, t1 = (hi + static_cast<uint32_t>(std::max<size_t>(tail.size(), 16)) - 1) / kPage;
    static std::vector<uint8_t> done;  // (per page: looked at for this part)
    static std::vector<uint32_t> touched;  // (the pages marked in `done`)
    if (done.empty()) done.assign(0x02000000u / kPage, 0);
    for (const auto& [pn, p] : pic.pages) {
        if (lazy == 1 && (pn < t0 || pn > t1)) continue;
        apply(pn, p.get());
        done[pn] = 1;
        touched.push_back(pn);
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
        merge_where_own(spr, pic.spr_own.data(), pic.spr_wide.data(), kSpr);
    }
    static Picture* s_pic = nullptr;  // (the hook's: the picture, and the part's apply)
    static decltype(&apply) s_apply = nullptr;
    if (lazy == 1) {
        s_pic = &pic;
        s_apply = &apply;
        g_dma_read_hook = [](uint32_t a, uint32_t n) {
            for (uint32_t pn = a / kPage, e = (a + n - 1) / kPage; pn <= e && pn < 0x02000000u / kPage; ++pn) {
                if (done[pn] != 0) continue;
                done[pn] = 1;
                touched.push_back(pn);
                const auto it = s_pic->pages.find(pn);
                if (it != s_pic->pages.end()) (*s_apply)(pn, it->second.get());
            }
        };
    }
    std::vector<uint8_t> lazy_stream;  // (=2: the eager walk's stream, then the lazy one's compared with it)
    if (lazy == 2) {
        static std::vector<uint8_t>* s_into = nullptr;
        s_into = &lazy_stream;
        const DmaSink real = hw_dma_sink();
        const auto obs = g_vif1_stream_observer;
        g_vif1_stream_observer = nullptr;
        hw_set_dma_sink([](int ch, const uint8_t* b, size_t n) {
            s_into->push_back(static_cast<uint8_t>(ch));
            s_into->insert(s_into->end(), b, b + n);
        });
        hw_dma_walk_copy(1, pic.wide_parts[k], chcr & ~0x30u);
        hw_set_dma_sink(real);
        g_vif1_stream_observer = obs;
        // memory as the part found it, then the lazy walk from it
        for (size_t i = saved_pn.size(); i-- > 0;) std::memcpy(ram + saved_pn[i] * kPage, saved.data() + i * kPage, kPage);
        saved.clear();
        saved_pn.clear();
        for (const uint32_t pn : touched) done[pn] = 0;
        touched.clear();
        static std::vector<uint8_t> got;
        got.clear();
        for (const auto& [pn, p] : pic.pages) {
            if (pn < t0 || pn > t1) continue;
            apply(pn, p.get());
            done[pn] = 1;
            touched.push_back(pn);
        }
        if (!tail.empty() && hi + tail.size() <= 0x02000000u) {
            for (uint32_t pn = hi / kPage; pn <= (hi + static_cast<uint32_t>(tail.size()) - 1) / kPage; ++pn) save(pn);
            std::memcpy(ram + hi, tail.data(), tail.size());
        } else if (hi + 16 <= 0x02000000u) {
            save(hi / kPage);
            if (hi % kPage + 16 > kPage) save(hi / kPage + 1);
            const uint32_t tag[4] = {0x70000000u, 0, 0, 0};
            std::memcpy(ram + hi, tag, 16);
        }
        s_pic = &pic;
        s_apply = &apply;
        g_dma_read_hook = [](uint32_t a, uint32_t n) {
            for (uint32_t pn = a / kPage, e = (a + n - 1) / kPage; pn <= e && pn < 0x02000000u / kPage; ++pn) {
                if (done[pn] != 0) continue;
                done[pn] = 1;
                touched.push_back(pn);
                const auto it = s_pic->pages.find(pn);
                if (it != s_pic->pages.end()) (*s_apply)(pn, it->second.get());
            }
        };
        static std::vector<uint8_t>* s_got = nullptr;
        s_got = &got;
        static DmaSink s_real = nullptr;
        s_real = real;
        hw_set_dma_sink([](int ch, const uint8_t* b, size_t n) {
            s_got->push_back(static_cast<uint8_t>(ch));
            s_got->insert(s_got->end(), b, b + n);
            s_real(ch, b, n);
        });
        hw_dma_walk_copy(1, pic.wide_parts[k], chcr & ~0x30u);
        hw_set_dma_sink(real);
        g_dma_read_hook = nullptr;
        static uint64_t parts = 0, differ = 0;
        ++parts;
        if (got != lazy_stream && differ++ < 10)
            std::fprintf(stderr, "[view] lazy pages: part %zu of frame %llu: the stream differs (%zu / %zu bytes)\n", k, static_cast<unsigned long long>(g_host_frame), got.size(),
                         lazy_stream.size());
        if (parts % 2000 == 0) std::fprintf(stderr, "[view] lazy pages: %llu parts checked, %llu differ\n", static_cast<unsigned long long>(parts), static_cast<unsigned long long>(differ));
    } else {
        hw_dma_walk_copy(1, pic.wide_parts[k], chcr & ~0x30u);
    }
    g_dma_read_hook = nullptr;
    for (const uint32_t pn : touched) done[pn] = 0;
    touched.clear();
    if (!spr_saved.empty()) std::memcpy(spr, spr_saved.data(), kSpr);
    for (size_t i = saved_pn.size(); i-- > 0;) std::memcpy(ram + saved_pn[i] * kPage, saved.data() + i * kPage, kPage);
}

// orig: (none) (M31) part_send's walk with the picture's pages read beside memory: each page the walk reads (g_dma_read_hook, at its
// first read) gets the bytes the RAM way would have put in memory - the packet's span the widened run's, elsewhere the widened run's
// bytes where memory still holds the game's run's (merge_where_own) - in an image of its own (a packet page whose span covers it all is
// the picture's widened image itself), or memory's page; the pages the closing tag or the game's tail is written into likewise, with
// those bytes; the scratchpad merged in an image; the walk reads those (g_dma_page_table, g_dma_spr_view). Memory is not written.
void part_walk_overlay(Picture& pic, size_t k, uint32_t chcr, const std::vector<uint8_t>& tail) {
    const uint8_t* ram = ee_get_ram_base();
    const uint32_t lo = pic.base & 0x01fffff0u, hi = pic.wide_end & 0x01fffff0u;
    constexpr uint32_t kRamPages = 0x02000000u / kPage;
    static std::vector<const uint8_t*> view;  // (per page: the bytes the walk reads, nullptr not looked at yet)
    static std::vector<uint32_t> touched;
    static std::vector<std::unique_ptr<uint8_t[]>> scratch;  // (the merged images, kPage each, kept from part to part)
    static size_t used = 0;
    static std::unique_ptr<uint8_t[]> spr_img;
    static Picture* s_pic = nullptr;
    static uint32_t s_lo = 0, s_hi = 0;
    if (view.empty()) view.assign(kRamPages, nullptr);
    used = 0;
    s_pic = &pic;
    s_lo = lo;
    s_hi = hi;
    auto img = []() -> uint8_t* {
        if (used == scratch.size()) scratch.emplace_back(new uint8_t[kPage]);
        return scratch[used++].get();
    };
    // the page's bytes as part_walk_ram's apply leaves memory (`own_copy`: in an image of its own even where the widened image would do)
    static auto merged = [](uint32_t pn, const PageImg* p, bool own_copy, uint8_t* (*get)()) -> const uint8_t* {
        const uint8_t* m0 = ee_get_ram_base() + static_cast<size_t>(pn) * kPage;
        if (p == nullptr) {
            if (!own_copy) return m0;
            uint8_t* m = get();
            std::memcpy(m, m0, kPage);
            return m;
        }
        const uint32_t a0 = pn * kPage, f0 = std::max(a0, s_lo), f1 = std::min(a0 + kPage, s_hi);
        g_bytes += p->diffs.size();
        if (f0 == a0 && f1 == a0 + kPage && !own_copy) {  // (the span the whole page: no byte of memory's left)
            for (uint32_t o = 0; o < kPage; o += 64) __builtin_prefetch(p->wide + o);  // (read soon, a piece at a time)
            return p->wide;
        }
        uint8_t* m = get();
        std::memcpy(m, m0, kPage);
        if (f0 < f1) std::memcpy(m + (f0 - a0), p->wide + (f0 - a0), f1 - f0);
        static const bool fast = std::getenv("RAC3_PERF_VIEW_MERGE") == nullptr || std::atoi(std::getenv("RAC3_PERF_VIEW_MERGE")) != 0;
        for (const auto& [o, n] : p->diffs) {
            if (!fast) {
                for (uint32_t b = o; b < static_cast<uint32_t>(o) + n; ++b) {
                    const uint32_t a = a0 + b;
                    if ((a < f0 || a >= f1) && m[b] == p->own[b]) m[b] = p->wide[b];
                }
                continue;
            }
            const uint32_t b0 = o, b1 = static_cast<uint32_t>(o) + n;
            const uint32_t p0 = f0 < f1 ? f0 - a0 : kPage, p1 = f0 < f1 ? f1 - a0 : kPage;
            if (b0 < std::min(b1, p0)) merge_where_own(m + b0, p->own + b0, p->wide + b0, std::min(b1, p0) - b0);
            if (std::max(b0, p1) < b1) merge_where_own(m + std::max(b0, p1), p->own + std::max(b0, p1), p->wide + std::max(b0, p1), b1 - std::max(b0, p1));
        }
        return m;
    };
    static uint8_t* (*s_img)() = nullptr;
    s_img = +img;
    auto page_of = [](uint32_t pn) -> const PageImg* {
        const auto it = s_pic->pages.find(pn);
        return it == s_pic->pages.end() ? nullptr : it->second.get();
    };
    // (the pages the closing tag or the tail is written into: their images first, those bytes written over them, as part_walk_ram)
    auto write_at = [&](uint32_t a, const uint8_t* b, size_t n) {
        for (size_t o = 0; o < n;) {
            const uint32_t pn = (a + static_cast<uint32_t>(o)) / kPage, in = (a + static_cast<uint32_t>(o)) % kPage;
            const size_t len = std::min<size_t>(kPage - in, n - o);
            if (view[pn] == nullptr) {
                view[pn] = merged(pn, page_of(pn), true, s_img);
                touched.push_back(pn);
            }
            std::memcpy(const_cast<uint8_t*>(view[pn]) + in, b + o, len);
            o += len;
        }
    };
    if (!tail.empty() && hi + tail.size() <= 0x02000000u) {
        write_at(hi, tail.data(), tail.size());
    } else if (hi + 16 <= 0x02000000u) {
        const uint32_t tag[4] = {0x70000000u, 0, 0, 0};
        write_at(hi, reinterpret_cast<const uint8_t*>(tag), 16);
    }
    // (part_walk_ram's eager pages: the picture's in [t0, t1] - those not written above take their merged bytes now, as there)
    const uint32_t t0 = hi / kPage, t1 = (hi + static_cast<uint32_t>(std::max<size_t>(tail.size(), 16)) - 1) / kPage;
    for (uint32_t pn = t0; pn <= t1 && pn < kRamPages; ++pn)
        if (view[pn] == nullptr)
            if (const PageImg* p = page_of(pn)) {
                view[pn] = merged(pn, p, false, s_img);
                touched.push_back(pn);
            }
    if (!pic.spr_wide.empty()) {
        if (!spr_img) spr_img.reset(new uint8_t[kSpr]);
        std::memcpy(spr_img.get(), ee_get_scratchpad_base(), kSpr);
        merge_where_own(spr_img.get(), pic.spr_own.data(), pic.spr_wide.data(), kSpr);
        g_dma_spr_view = spr_img.get();
    }
    g_dma_page_fill = [](uint32_t pn) -> const uint8_t* {  // (a page the walk reads first: its bytes decided)
        const auto it = s_pic->pages.find(pn);
        const uint8_t* m = merged(pn, it == s_pic->pages.end() ? nullptr : it->second.get(), false, s_img);
        view[pn] = m;
        touched.push_back(pn);
        return m;
    };
    g_dma_page_table = view.data();
    hw_dma_walk_copy(1, pic.wide_parts[k], chcr & ~0x30u);
    g_dma_page_table = nullptr;
    g_dma_page_fill = nullptr;
    g_dma_spr_view = nullptr;
    for (const uint32_t pn : touched) view[pn] = nullptr;
    touched.clear();
    (void)ram;
}

// the once run's packets, sent as memory holds them: each buffer's first part and whether it has been sent since its draw frame (a
// second time: a packet no draw frame built)
struct OncePacket {
    uint32_t base;
    bool sent;
    float shape;  // (particle_shape's)
};
std::vector<OncePacket> g_once_packets;

// orig: (none) the particles' height over their width: their size comes from the x tangent alone (0x1da06c, the pass 0x45e810) and their
// program multiplies the height by a constant of its data, the 4:3 picture's (1.0625, 0x2eeee4; the packets refer to it, so it is read as
// they are sent): `shape` the widened view's x tangent's scale over its y's (1: the game's). Another value there is left as it is
void particle_shape(float shape) {
    static float last = 0.0f;  // (the value set last)
    constexpr float kGame = 1.0625f;
    if (!lv_here()) return;
    const float now = lwf(LV(0x002eeee4)), want = kGame * shape;
    if (now == want || (now != kGame && now != last)) return;
    swf(LV(0x002eeee4), want);
    last = want;
}

// orig: (none) the game starts a transfer (ee_hw_observe.h g_dma_kick_observer). A part of a widened frame's packet (0x4c1d30 at the
// next frame's start sends the first; the game's DMA handler the others, as the DMAC stops at each): its copy sent, the widened
// run's part, unless sent already; the game's own transfer silent. In the game's own run of a draw frame, every transfer silent.
void on_kick(int ch, uint32_t tadr) {
    static const bool dbg = std::getenv("RAC3_VIEW_DEBUG_ALL") != nullptr;
    if (dbg && ch == 1) {
        std::string l;
        for (const auto& p : g_pics) {
            char t[96];
            std::snprintf(t, sizeof t, " [%06x %s sent %x parts %zu]", p->base, p->plain ? "plain" : "pic", p->sent, p->own_parts.size());
            l += t;
        }
        std::fprintf(stderr, "[view-kick] frame %llu run %d journal %d tadr %06x pics:%s\n", static_cast<unsigned long long>(g_host_frame), g_run,
                     ee_journal_active() ? 1 : 0, tadr, l.c_str());
    }
    if (ch == 1 && !g_once_packets.empty() && !ee_journal_active()) {
        const uint32_t t = tadr & 0x01fffff0u;
        const auto it = std::find_if(g_once_packets.rbegin(), g_once_packets.rend(), [&](const OncePacket& p) { return p.base == t; });
        if (it != g_once_packets.rend()) {
            if (it->sent) {  // (the buffer sent again: a packet no draw frame built, as below)
                g_once_packets.clear();
                particle_shape(1.0f);
                hud_wide_packet_unnoted();
            } else {
                it->sent = true;
                particle_shape(it->shape);
            }
        }
    }
    if (ch == 1 && !g_pics.empty()) {
        const uint32_t t = tadr & 0x01fffff0u;
        // (the newest picture with that part first: an older one from the same buffer whose packet was not all sent - a level's
        // load stopped the parts after the first, M15: tour frame 9077 - is done)
        for (size_t j = g_pics.size(); j-- > 0;) {
            const size_t i = j;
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
            if ((p.sent >> k & 1u) == 0 && !(ee_journal_active() && g_run == 0)) part_send(p, k, hw_dma_chcr(1));
            hw_dma_silence(1u << 1);
            return;
        }
    }
    // (a transfer the draw frame starts itself: the game's run's not shown; the widened run's sent when that run ends)
    if (g_run == 2) hw_dma_silence(1u << ch);
}

// ---- the single run: the picture's world in memory, the game's own world beside it ----

// The single run (M15) draws each frame once, in the widened projection, and keeps the game's own world beside it. The draw frame
// is a sequence of steps: each pass at its hook point (g_rr: all of them, the moby pass too) and the frame's own code between them
// (render_frame.cpp's frame_step: its start, the markers and draw lists, the effects' and the HUD's blocks, the tints, the passes'
// lighting and ends, the mobys' textures' slots, the fog). Each step runs twice in a row (rerun_pass): first in the game's own world,
// quietly (own_view_run), then widened as it is. Memory holds the picture's world; the own world differs from it at the bytes of
// `g_own` (EE memory and the scratchpad, by byte: their own value and the picture's value it was taken beside), the frame packet's
// pages (g_pkt_own: the own runs' packet), the registers (g_own_regs), VU0 (g_own_vu) and the hardware's registers (g_own_hw). What
// runs once between the steps (the DMA waits, the VU0 programs' upload, the frame's time) is both worlds': a byte it writes is both
// worlds' after (own_refresh), the packet's write pointer carried by what it appended. At the draw frame's end the own world is put
// in memory (own_close) - the game's state as the double run's second run leaves it, its packet and write pointer included - and the
// picture's bytes kept apart as the double run keeps them (a Picture), sent with the packet's parts (on_kick, part_send). Each widened
// step starts from what the own world left at the frame before and from what the widened steps before it left: the double run's
// first run, its picture.

// (testing, RAC3_VIEW_PASS_PROF: the single run's own costs, seconds)
double g_t_save = 0, g_t_apply = 0, g_t_ownrun = 0, g_t_commit = 0, g_t_restore = 0, g_t_wide = 0, g_t_wcommit = 0, g_t_mark = 0, g_t_close = 0;
double t_now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
uint32_t g_own_cull[45] = {};  // (the game's own VU0 culling constants while the window is open: 0x1e76b0, 0x1e77f0; its camera, whether moved, the zones it sees)
bool g_window = false;          // (the window open: the frame drawing in the widened projection)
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

// The own world: per byte of RAM (index the address) and of the scratchpad (32 MB + its offset), the own value and the picture's value
// it was taken beside, for the bytes listed (in[] set). Dense, allocated at the first single run.
struct OwnWorld {
    static constexpr uint32_t kRam = 0x02000000u, kN = kRam + kSpr;
    std::vector<uint8_t> own, wide, in;
    std::vector<uint32_t> list;  // (may hold an index twice, or one no longer in)
    void init() {
        if (in.empty()) own.assign(kN, 0), wide.assign(kN, 0), in.assign(kN, 0);
    }
    static uint32_t idx(uint32_t a) { return a >= 0x70000000u ? kRam + ((a - 0x70000000u) & (kSpr - 1)) : (a & (kRam - 1)); }
    static uint8_t* mem(uint32_t i) { return i >= kRam ? ee_get_scratchpad_base() + (i - kRam) : ee_get_ram_base() + i; }
    void set(uint32_t i, uint8_t o, uint8_t w) {
        if (in[i] == 0) in[i] = 1, list.push_back(i);
        own[i] = o;
        wide[i] = w;
    }
    void clear() {
        for (const uint32_t i : list) in[i] = 0;
        list.clear();
    }
    void compact() {
        size_t k = 0;
        for (const uint32_t i : list)
            if (in[i] == 1) in[i] = 2, list[k++] = i;
        list.resize(k);
        for (const uint32_t i : list) in[i] = 1;
    }
};
OwnWorld g_own;
// the own world's registers where they differ from the picture's (the passes' registers the draw frame reads back: OrigRegs::call),
// with the picture's value they were taken beside
struct OwnReg {
    int r;
    eer::Q128 own, wide;
};
std::vector<OwnReg> g_own_regs;
bool q_eq(const eer::Q128& a, const eer::Q128& b) { return std::memcmp(&a, &b, sizeof a) == 0; }
// orig: (none) the own world's registers put in (where the picture's are still as they were taken)
void own_regs_apply() {
    for (const OwnReg& o : g_own_regs)
        if (q_eq(eer::g_xr[o.r], o.wide)) eer::g_xr[o.r] = o.own;
}
// the own world's VU0 (its registers, flags and 4 KB of data memory) where it differs from the picture's
constexpr size_t kVuData = 4096;
size_t vu_regs_size() {
    const vu0::Vu0& v = vu0::global();
    return static_cast<size_t>(reinterpret_cast<const uint8_t*>(v.st.mem.data()) - reinterpret_cast<const uint8_t*>(&v.st));
}
void vu_take(std::vector<uint8_t>& out) {
    const vu0::Vu0& v = vu0::global();
    const size_t n = vu_regs_size();
    out.resize(n + kVuData);
    std::memcpy(out.data(), &v.st, n);
    std::memcpy(out.data() + n, v.st.mem.data(), kVuData);
}
void vu_put(const std::vector<uint8_t>& in) {
    vu0::Vu0& v = vu0::global();
    const size_t n = vu_regs_size();
    std::memcpy(static_cast<void*>(&v.st), in.data(), n);
    std::memcpy(v.st.mem.data(), in.data() + n, kVuData);
}
struct OwnVuByte {
    uint32_t i;
    uint8_t own, wide;
};
std::vector<OwnVuByte> g_own_vu;
// orig: (none) the own world's VU0 bytes put in (where the picture's are still as they were taken)
void own_vu_apply() {
    if (g_own_vu.empty()) return;
    std::vector<uint8_t> v;
    vu_take(v);
    for (const OwnVuByte& o : g_own_vu)
        if (v[o.i] == o.wide) v[o.i] = o.own;
    vu_put(v);
}
// the own world's hardware registers (ee_hw.h HwState: the DMAC's, the VIFs' ..) where they differ from the picture's
struct OwnHw {
    uint32_t reg, own, wide;
    bool own_has, wide_has;
};
std::vector<OwnHw> g_own_hw;
void own_hw_apply() {
    if (g_own_hw.empty()) return;
    HwState h = hw_state_save();
    for (const OwnHw& o : g_own_hw) {
        const auto it = h.regs.find(o.reg);
        const bool has = it != h.regs.end();
        if (has != o.wide_has || (has && it->second != o.wide)) continue;  // (changed since: both worlds')
        if (o.own_has) h.regs[o.reg] = o.own;
        else h.regs.erase(o.reg);
    }
    hw_state_restore(h);
}
void own_hw_take(const HwState& own, const HwState& wide) {
    g_own_hw.clear();
    for (const auto& [k, v] : own.regs) {
        const auto it = wide.regs.find(k);
        if (it == wide.regs.end()) g_own_hw.push_back({k, v, 0, true, false});
        else if (it->second != v) g_own_hw.push_back({k, v, it->second, true, true});
    }
    for (const auto& [k, v] : wide.regs)
        if (own.regs.find(k) == own.regs.end()) g_own_hw.push_back({k, 0, v, false, true});
}
bool g_single = false;  // (the single run's frame going on: g_own kept)
bool g_once_frame = false;  // (the once run's frame going on)
bool g_in_own = false;  // (rerun_pass's run in the own world going on)
uint32_t g_rerun_label = 0;  // (the step being run: a hook's address, or 0x100 + a frame step's number; RAC3_VIEW_TRACE_ADDR)  // (RAC3_VIEW_RERUN=0, testing: every pass once, widened)


// the frame packets' buffers (the own runs' packets are not the game's state: never kept)
uint32_t g_b0 = 0, g_b1 = 0;  // (taken when the window opens)
bool in_packets(uint32_t i) { return (i >= g_b0 && i < g_b0 + 0x180000u) || (i >= g_b1 && i < g_b1 + 0x180000u); }

// The frame packet being written, in the own world: its pages where the own runs' packet differs from the picture's (the passes
// read back what they wrote: a tag's place, a block's start), kept apart; memory holds the picture's packet.
constexpr uint32_t kPktSize = 0x180000u, kPktMax = 0x400000u;
// orig: (none) the end of the packet buffer at `base`: never past the other buffer's start. The flight between planets has them 0x100000
// apart: its marks of the 2D after a frame reached into the other buffer, and that frame's later parts were drawn narrowed
uint32_t packet_end(uint32_t base) {
    uint32_t end = base + kPktSize;
    for (const uint32_t i : {0u, 1u}) {
        const uint32_t b = lw(kBuffers() + 4 * i) & 0x01fffff0u;
        if (b > base) end = std::min(end, b);
    }
    return end;
}
uint32_t g_pkt = 0, g_pkt_size = 0;    // (the two buffers' span - both: the skinning's records and vertex cache are in the other one -
                                       // or the one being written when they are apart; taken when the window opens; 0 none)
std::vector<uint8_t> g_pkt_own;        // its own world's bytes, valid in the pages flagged
std::vector<uint8_t> g_pkt_flag;       // per 4 KB page: the own world's bytes differ from memory's
std::vector<uint32_t> g_pkt_pages;     // (the pages flagged)
std::vector<std::pair<uint32_t, std::vector<uint8_t>>> g_pkt_swapped;  // (an own run: the picture's pages put aside)
void pkt_open() {
    for (const uint32_t pg : g_pkt_pages) g_pkt_flag[pg] = 0;
    g_pkt_pages.clear();
    const uint32_t b0 = lw(kBuffers()) & 0x01fffff0u, b1 = lw(kBuffers() + 4) & 0x01fffff0u;
    const uint32_t lo = std::min(b0, b1), hi = std::max(b0, b1) + kPktSize;
    if (b0 != 0 && b1 != 0 && hi - lo <= kPktMax) g_pkt = lo, g_pkt_size = hi - lo;
    else g_pkt = lw(kBuffers() + 4 * (lw(kCurrent()) & 1u)) & 0x01fffff0u, g_pkt_size = kPktSize;
    if (g_pkt == 0 || g_pkt + g_pkt_size > 0x02000000u || (g_pkt & (kPage - 1)) != 0) g_pkt = 0;
    if (g_pkt_own.empty()) g_pkt_own.assign(kPktMax, 0), g_pkt_flag.assign(kPktMax / kPage, 0);
}
void pkt_flag(uint32_t pg) {
    if (g_pkt_flag[pg] == 0) g_pkt_flag[pg] = 1, g_pkt_pages.push_back(pg);
}
// (the own run's journal, at its end: each page of the packet it wrote, its own bytes now in memory)
uint32_t trace_addr() {
    static const uint32_t t = std::getenv("RAC3_VIEW_TRACE_ADDR") != nullptr ? std::strtoul(std::getenv("RAC3_VIEW_TRACE_ADDR"), nullptr, 16) : 0xffffffffu;
    return t;
}
void pkt_own_page(uint32_t a, const uint8_t* before, void*) {
    if (trace_addr() - a < kPage)
        std::fprintf(stderr, "[view-trace] own run %06x wrote the packet's page %06x: %08x (before %08x)\n", g_rerun_label, a, lw(trace_addr()),
                     before != nullptr ? *reinterpret_cast<const uint32_t*>(before + (trace_addr() - a)) : 0u);
    if (a < g_pkt || a >= g_pkt + g_pkt_size) return;
    const uint32_t pg = (a - g_pkt) / kPage;
    std::memcpy(g_pkt_own.data() + pg * kPage, ee_get_ram_base() + a, kPage);
    pkt_flag(pg);
}
// (the widened run's journal, at its end: each page of the packet it wrote, its bytes before - the own world's, unless flagged)
void pkt_wide_page(uint32_t a, const uint8_t* before, void*) {
    if (trace_addr() - a < kPage)
        std::fprintf(stderr, "[view-trace] wide run %06x wrote the packet's page %06x: %08x (before %08x)\n", g_rerun_label, a, lw(trace_addr()),
                     before != nullptr ? *reinterpret_cast<const uint32_t*>(before + (trace_addr() - a)) : 0u);
    if (a < g_pkt || a >= g_pkt + g_pkt_size || before == nullptr) return;
    const uint32_t pg = (a - g_pkt) / kPage;
    if (g_pkt_flag[pg] != 0) return;
    std::memcpy(g_pkt_own.data() + pg * kPage, before, kPage);
    pkt_flag(pg);
}
// orig: (none) the own run's start: the packet's own pages put in memory (the picture's put aside); its journal hands back the pages it wrote
void pkt_own_begin() {
    g_pkt_swapped.clear();
    if (g_pkt == 0) return;
    uint8_t* m = ee_get_ram_base() + g_pkt;
    for (const uint32_t pg : g_pkt_pages) {
        g_pkt_swapped.emplace_back(pg, std::vector<uint8_t>(m + pg * kPage, m + (pg + 1) * kPage));
        std::memcpy(m + pg * kPage, g_pkt_own.data() + pg * kPage, kPage);
    }
    ee_journal_skip(g_pkt, g_pkt + g_pkt_size, true, &pkt_own_page, nullptr);
}
// orig: (none) the own run's end (after its journal's): the picture's pages back
void pkt_own_end() {
    uint8_t* m = ee_get_ram_base() + g_pkt;
    for (const auto& [pg, bytes] : g_pkt_swapped) std::memcpy(m + pg * kPage, bytes.data(), kPage);
    g_pkt_swapped.clear();
}
void pkt_wide_begin() {
    if (g_pkt != 0) ee_journal_skip(g_pkt, g_pkt + g_pkt_size, false, &pkt_wide_page, nullptr);
}

// orig: (none) the bytes of the own world that code run once wrote since they were taken: both worlds' now (dropped)
uint64_t g_own_dropped = 0;
uint32_t own_word(uint32_t a, bool own) {
    uint32_t w = 0;
    for (uint32_t k = 0; k < 4; ++k) {
        const uint32_t i = OwnWorld::idx(a + k);
        const uint8_t b = g_own.in[i] != 0 ? (own ? g_own.own[i] : g_own.wide[i]) : *OwnWorld::mem(i);
        w |= static_cast<uint32_t>(b) << (8 * k);
    }
    return w;
}
void own_refresh() {
    {  // the packet's write pointer: code run once appends the same bytes in both worlds, after each world's own end
        const uint32_t c = kCursor();
        bool in = false;
        for (uint32_t k = 0; k < 4; ++k) in = in || g_own.in[OwnWorld::idx(c + k)] != 0;
        const uint32_t now = lw(c), was = own_word(c, false);
        if (in && now != was) {
            const uint32_t own = own_word(c, true) + (now - was);
            for (uint32_t k = 0; k < 4; ++k) g_own.set(OwnWorld::idx(c + k), static_cast<uint8_t>(own >> (8 * k)), static_cast<uint8_t>(now >> (8 * k)));
        }
    }
    for (const uint32_t i : g_own.list)
        if (g_own.in[i] != 0 && *OwnWorld::mem(i) != g_own.wide[i]) g_own.in[i] = 0, ++g_own_dropped;
    g_own.compact();
}

// the bytes the widened set-up changed, with the game's own values (before) and the widened ones (after); empty when a journal was
// on (the double run's first run)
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
    if (g_run == 1) particle_shape(xs / ys);  // (the double run's picture; the once run's as its packet is sent)
    if (journal) {
        ee_journal_commit(g_setup_runs);
        std::erase_if(g_setup_runs, [](const EeByteRun& r) { return on_stack(r.addr); });
    }
    stack_restore();
    g_single = journal && !g_once_frame;  // (the once run keeps no own world)
    if (g_single) pkt_open();
    g_own_regs.clear();
    g_own_vu.clear();
    g_own_hw.clear();
    g_b0 = lw(kBuffers()) & 0x01fffff0u;
    g_b1 = lw(kBuffers() + 4) & 0x01fffff0u;
    if (g_debug && g_frames % 600 == 0)
        std::fprintf(stderr, "[view] single run: packet buffers %06x / %06x (at %06x), cursor %06x at %06x\n", g_b0, g_b1, kBuffers(), lw(kCursor()), kCursor());
    if (g_single) {  // (the own world: the game's projection)
        g_own.init();
        g_own.clear();
        for (const EeByteRun& r : g_setup_runs)
            for (size_t i = 0; i < r.after.size(); ++i) g_own.set(OwnWorld::idx(r.addr + static_cast<uint32_t>(i)), r.before[i], r.after[i]);
    }
    g_sx = xs;
    g_sy = ys;
    g_tx = lwf(P() + 0xb0);
    g_ty = lwf(P() + 0xb4);
    g_last = true;
    ++g_widened;
    g_window = true;
}

// orig: (none) the draw frame's end: the own world put in memory - the game's state as the double run's second run leaves it, the frame
// packet and its write pointer included - and the picture's bytes kept apart as the double run keeps them (Picture: the pages where
// the two differ, the packet's parts in each), for the packet's transfers (on_kick, part_send)
uint64_t g_own_frames = 0, g_own_bytes = 0;
void own_close() {
    struct T {
        double t0 = t_now();
        ~T() { g_t_close += t_now() - t0; }
    } tc;
    own_refresh();
    static const uint32_t trace = std::getenv("RAC3_VIEW_TRACE_ADDR") != nullptr ? std::strtoul(std::getenv("RAC3_VIEW_TRACE_ADDR"), nullptr, 16) : 0xffffffffu;
    if (trace != 0xffffffffu)
        std::fprintf(stderr, "[view-trace] frame %llu close: %06x in %d own %02x wide %02x mem %02x\n", static_cast<unsigned long long>(g_host_frame), trace,
                     g_own.in[OwnWorld::idx(trace)], g_own.own[OwnWorld::idx(trace)], g_own.wide[OwnWorld::idx(trace)], *OwnWorld::mem(OwnWorld::idx(trace)));
    auto pic = std::make_unique<Picture>();
    uint8_t* ram = ee_get_ram_base();
    uint8_t* spr = ee_get_scratchpad_base();
    const uint32_t base = lw(kBuffers() + 4 * lw(kCurrent())) & 0x01fffff0u;
    const uint32_t wide_end = lw(kCursor());
    pic->wide_parts = parts_of(base, wide_end);  // (memory still the picture's)
    auto page = [&](uint32_t pn) -> PageImg& {
        auto& slot = pic->pages[pn];
        if (!slot) {
            slot = std::make_unique<PageImg>();
            std::memcpy(slot->wide, ram + pn * kPage, kPage);
            std::memcpy(slot->own, slot->wide, kPage);
        }
        return *slot;
    };
    // the packet's pages, then the other bytes; memory then the own world's
    for (const uint32_t pg : g_pkt_pages) {
        const uint32_t pn = (g_pkt + pg * kPage) / kPage;
        PageImg& p = page(pn);
        std::memcpy(p.own, g_pkt_own.data() + pg * kPage, kPage);
        std::memcpy(ram + pn * kPage, p.own, kPage);
    }
    std::vector<uint8_t> spr_wide;
    uint64_t n = 0;
    for (const uint32_t i : g_own.list) {
        if (g_own.in[i] == 0) continue;
        uint8_t* m = OwnWorld::mem(i);
        if (*m == g_own.own[i]) continue;
        ++n;
        if (i >= OwnWorld::kRam) {
            if (spr_wide.empty()) spr_wide.assign(spr, spr + kSpr);
        } else {
            page(i / kPage).own[i % kPage] = g_own.own[i];
        }
        *m = g_own.own[i];
    }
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
        it = !p.diffs.empty() ? std::next(it) : pic->pages.erase(it);
    }
    if (!spr_wide.empty()) {
        pic->spr_own.assign(spr, spr + kSpr);
        pic->spr_wide = std::move(spr_wide);
    }
    const uint32_t own_end = lw(kCursor());
    if (pic->pages.find(own_end / kPage) == pic->pages.end()) page(own_end / kPage);  // (the page the game closes its packet in)
    pic->base = base;
    pic->own_end = own_end;
    pic->wide_end = wide_end;
    pic->own_parts = parts_of(base, own_end);
    for (uint32_t& a : pic->own_parts) a &= 0x01fffff0u;
    if (g_debug && (g_own_frames % 60 == 0 || std::getenv("RAC3_VIEW_DEBUG_ALL") != nullptr))
        std::fprintf(stderr, "[view] single run frame %llu: packet %06x own %06x (%zu parts) wide %06x (%zu parts), %zu pages differ, %zu packet pages, %llu bytes\n",
                     static_cast<unsigned long long>(g_host_frame), base, own_end, pic->own_parts.size(), wide_end, pic->wide_parts.size(), pic->pages.size(),
                     g_pkt_pages.size(), static_cast<unsigned long long>(n));
    while (g_pics.size() >= 2) g_pics.erase(g_pics.begin());
    g_pics.push_back(std::move(pic));
    ++g_own_frames;
    g_own_bytes += n;
    g_own.clear();
    g_single = false;
}

// orig: (none) the window closes (the draw frame's end): the own world put in memory; the game's own projection back - its x tangent
// (unless the frame wrote one of its own since) and the set-up 0x3ffac8 run from it (the 4:3 frame ends with the game's set-up from
// that tangent: the GUI's draw 0x433370 sets its projection up and back from +0xb0), the view's matrices the frame made at its start
// from the widened projection (render_view_setup 0x3fe8f8: 0x1e2900.., 0x1e7880..) made again from the game's own
void window_close() {
    g_window = false;
    if (g_single) {
        own_close();
        own_regs_apply();
        own_vu_apply();
        own_hw_apply();
        g_own_regs.clear();
        g_own_vu.clear();
        g_own_hw.clear();
    }
    if (lwf(P() + 0xb0) == g_tx) swf(P() + 0xb0, g_own_x);
    eer::Q128 xr[32];
    std::memcpy(xr, eer::g_xr, sizeof xr);
    std::vector<uint8_t> vu;
    vu_take(vu);
    stack_save();
    dispatch_tr(LV(0x003ffac8), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    dispatch_tr(LV(0x003fe8f8), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    stack_restore();
    if (!ee_journal_active()) {  // (the draw frame's registers and VU0, not the set-up's)
        std::memcpy(eer::g_xr, xr, sizeof xr);
        vu_put(vu);
    }
}

const uint32_t* own_cull() { return g_window ? g_own_cull : nullptr; }

// orig: (none) a pass of the draw frame run in the game's own world, quietly (the own bytes put in, the view's matrices made again from
// the game's projection: render_view_setup 0x3fe8f8; its transfers silent, the FIFOs' quadwords dropped, no observer), on a journal:
// what it wrote (its runs: the own world's bytes before, after); then memory - the picture's world -, the registers, VU0, the
// hardware's and the kernel's state put back
std::vector<EeByteRun> own_view_run(const std::function<void()>& run, eer::Q128* own_exit = nullptr, std::vector<uint8_t>* own_vu = nullptr,
                                    HwState* own_hw = nullptr) {
    if (hw_dma_pending() != 0) hw_dma_flush();  // (the frame's transfers started before: sent now, once)
    double t = t_now();
    host::EeRunState before;
    host::ee_run_save(before);
    g_t_save += t_now() - t;
    own_regs_apply();
    own_vu_apply();
    own_hw_apply();
    const auto spr_obs = g_spr_dma_observer;
    const auto moby_obs = g_moby_draw_observer;
    g_spr_dma_observer = nullptr;
    g_moby_draw_observer = nullptr;
    mrp::frame_hooks_quiet(true);
    hw_dma_quiet(true);
    std::vector<EeByteRun> runs;
    g_run = 2;  // (the transfers it starts silent: on_kick)
    t = t_now();
    for (const uint32_t i : g_own.list)
        if (g_own.in[i] != 0) *OwnWorld::mem(i) = g_own.own[i];
    g_t_apply += t_now() - t;
    t = t_now();
    pkt_own_begin();
    ee_journal_begin();
    stack_save();
    dispatch_tr(LV(0x003fe8f8), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    stack_restore();
    run();
    if (own_exit != nullptr) std::memcpy(own_exit, eer::g_xr, 32 * sizeof(eer::Q128));
    if (own_vu != nullptr) vu_take(*own_vu);
    if (own_hw != nullptr) *own_hw = hw_state_save();
    g_t_ownrun += t_now() - t;
    t = t_now();
    ee_journal_commit(runs);
    host::ee_run_undo(runs);
    pkt_own_end();
    for (const uint32_t i : g_own.list)
        if (g_own.in[i] != 0) *OwnWorld::mem(i) = g_own.wide[i];
    g_t_commit += t_now() - t;
    t = t_now();
    host::ee_run_restore(before);
    g_t_restore += t_now() - t;
    g_run = 0;
    hw_dma_quiet(false);
    mrp::frame_hooks_quiet(false);
    g_spr_dma_observer = spr_obs;
    g_moby_draw_observer = moby_obs;
    return runs;
}

// ---- the passes run in both worlds ----

bool g_rerun_on = true;
uint64_t g_reruns = 0;

// orig: (none) a pass of the draw frame in the single run: in the own world, then widened; the own world then holds the bytes either
// run wrote where the two differ
eer::TrRet rerun_pass(const std::function<eer::TrRet()>& run) {
    if (!g_window || !g_single || !g_rerun_on || ee_journal_active()) return run();
    own_refresh();
    eer::Q128 own_exit[32];
    static std::vector<uint8_t> own_vu, wide_vu;
    HwState own_hw;
    g_in_own = true;
    const std::vector<EeByteRun> own = own_view_run([&]() { run(); }, own_exit, &own_vu, &own_hw);
    g_in_own = false;
    // (the own run's bytes after; its bytes before are the own world's, which the widened run's journal does not see)
    std::vector<EeByteRun> wide;
    double t = t_now();
    pkt_wide_begin();
    ee_journal_begin();
    const eer::TrRet ret = run();
    g_t_wide += t_now() - t;
    t = t_now();
    ee_journal_commit(wide);
    g_t_wcommit += t_now() - t;
    t = t_now();
    g_own_regs.clear();
    for (int r = 1; r < 32; ++r)
        if (!q_eq(own_exit[r], eer::g_xr[r])) g_own_regs.push_back({r, own_exit[r], eer::g_xr[r]});
    own_hw_take(own_hw, hw_state_save());
    vu_take(wide_vu);
    g_own_vu.clear();
    for (uint32_t i = 0; i < wide_vu.size(); ++i)
        if (own_vu[i] != wide_vu[i]) g_own_vu.push_back({i, own_vu[i], wide_vu[i]});
    // the own world's value of each byte either wrote: the own run's after, else the own world's before (g_own's, else memory before
    // the widened run: its runs' before); the picture's now in memory
    static std::vector<uint8_t> own_after;   // (by index, valid where own_mark)
    static std::vector<uint8_t> own_mark;
    if (own_after.empty()) own_after.assign(OwnWorld::kN, 0), own_mark.assign(OwnWorld::kN, 0);
    std::vector<uint32_t> marked;
    for (const EeByteRun& r : own)
        for (size_t k = 0; k < r.after.size(); ++k) {
            const uint32_t i = OwnWorld::idx(r.addr + static_cast<uint32_t>(k));
            if (in_packets(i)) continue;
            own_after[i] = r.after[k];
            if (own_mark[i] == 0) own_mark[i] = 1, marked.push_back(i);
        }
    for (const EeByteRun& r : wide)
        for (size_t k = 0; k < r.after.size(); ++k) {
            const uint32_t i = OwnWorld::idx(r.addr + static_cast<uint32_t>(k));
            if (in_packets(i) || own_mark[i] != 0) continue;
            own_after[i] = g_own.in[i] != 0 ? g_own.own[i] : r.before[k];
            own_mark[i] = 1;
            marked.push_back(i);
        }
    static const uint32_t trace = std::getenv("RAC3_VIEW_TRACE_ADDR") != nullptr ? std::strtoul(std::getenv("RAC3_VIEW_TRACE_ADDR"), nullptr, 16) : 0xffffffffu;
    if (trace != 0xffffffffu && own_mark[OwnWorld::idx(trace)] != 0)
        std::fprintf(stderr, "[view-trace] frame %llu rerun %06x: %06x own %02x wide %02x (cursor own %08x wide %08x)\n", static_cast<unsigned long long>(g_host_frame), g_rerun_label, trace,
                     own_after[OwnWorld::idx(trace)], *OwnWorld::mem(OwnWorld::idx(trace)), own_word(kCursor(), true), lw(kCursor()));
    for (const uint32_t i : marked) {
        own_mark[i] = 0;
        const uint8_t w = *OwnWorld::mem(i);
        if (own_after[i] == w) g_own.in[i] = 0;
        else g_own.set(i, own_after[i], w);
    }
    g_own.compact();
    g_t_mark += t_now() - t;
    ++g_reruns;
    return ret;
}

// the passes run in both worlds: every pass of the draw frame but the moby pass (frame_hooks' points, render_frame.cpp)
struct Rerun {
    uint32_t addr;
    HookFn prev;
};
Rerun g_rr[] = {{0x00438120}, {0x004009b8}, {0x00405768}, {0x004adbc0}, {0x004af6d0}, {0x004a2198}, {0x003f4068}, {0x00402830}, {0x0045e810}, {0x003f4fe0},
                {0x00433370}, {0x004024e8}, {0x004025b0}, {0x00402628}, {0x004026f0}, {0x004027b8}};
template <int I>
eer::TrRet rr_hook(TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3,
                   float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    const HookFn prev = g_rr[I].prev;
    if (!ee_journal_active()) g_rerun_label = g_rr[I].addr;
    return rerun_pass([&]() {
        return prev != nullptr ? prev(orig, a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19)
                               : orig(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
    });
}
template <int... I>
void rr_install(std::integer_sequence<int, I...>) {
    ((g_rr[I].prev = dispatch_hook_of(g_rr[I].addr), dispatch_set_hook(g_rr[I].addr, &rr_hook<I>)), ...);
}

// orig: (none) the draw frame's steps not called through a hook point (render_frame_window.h g_frame_step_wrap: the world passes'
// lighting and end, the mobys' textures' slots), run in both worlds too
void step_wrap(int step, void (*run)(void*, int), void* ctx) {
    if (!ee_journal_active()) g_rerun_label = 0x100u + static_cast<uint32_t>(step);
    rerun_pass([&]() {
        run(ctx, g_in_own ? 1 : 0);  // (twice when rerun_pass reruns: in the own world, then widened; else once)
        return eer::TrRet{};
    });
}


// ---- (testing, RAC3_VIEW_PASS_PROF=1) the draw frame's passes' host time, by run ----
struct PassProf { uint32_t addr; const char* name; HookFn prev; double t[3]; uint64_t n[3]; };
PassProf g_pp[] = {{0x00405768, "sky"}, {0x004adbc0, "tfrag"}, {0x004af6d0, "tie"}, {0x004a2198, "shrub"}, {0x00438120, "moby"},
                   {0x004009b8, "moby2"}, {0x003f4068, "flare"}, {0x00402830, "decals"}, {0x0045e810, "particles"}, {0x003f4fe0, "screenfx"},
                   {0x00433370, "gui"}, {0x004aec50, "tfrag_end"}, {0x004b3368, "tie_end"}, {0x004a3d80, "shrub_end"}, {0x004024e8, "list500"},
                   {0x004025b0, "list900"}, {0x00402628, "listb00"}, {0x004026f0, "list700"}, {0x004027b8, "lista18"}, {0x004010d0, "FRAME"}};
int g_pp_run();
template <int I>
eer::TrRet pp_hook(TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3,
                   float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    PassProf& p = g_pp[I];
    const int k = g_pp_run();
    const auto t = std::chrono::steady_clock::now();
    const eer::TrRet r = p.prev != nullptr ? p.prev(orig, a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19)
                                           : orig(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
    p.t[k] += std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
    ++p.n[k];
    return r;
}
template <int... I>
void pp_install(std::integer_sequence<int, I...>) {
    ((g_pp[I].prev = dispatch_hook_of(g_pp[I].addr), dispatch_set_hook(g_pp[I].addr, &pp_hook<I>)), ...);
}
void pp_report() {
    for (const PassProf& p : g_pp)
        std::fprintf(stderr, "[pass-prof] %-10s run0 %8.3f s (%llu)  run1 %8.3f s (%llu)  run2 %8.3f s (%llu)\n", p.name, p.t[0],
                     static_cast<unsigned long long>(p.n[0]), p.t[1], static_cast<unsigned long long>(p.n[1]), p.t[2], static_cast<unsigned long long>(p.n[2]));
}

// ---- the oracle (RAC3_VIEW_RUNS=2): the double run, and what the single run leaves that the game's own does not ----

bool g_double = false, g_oracle = false;
uint64_t g_once_frames = 0;
bool g_once = false;                     // (the once run: view_widen.h)
std::atomic<bool> g_exact{false};        // (view_widen_exact: the double run whatever the default)
uint64_t g_oracle_every = 500;
struct DiffStat {
    uint64_t frames = 0, first = 0, last = 0;
};
std::map<uint32_t, DiffStat> g_diffs;  // (by 16-byte line: the frames the single run left it otherwise)
uint64_t g_oracle_frames = 0, g_oracle_dirty = 0, g_vu0_diff = 0;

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


// orig: (none) (testing, RAC3_VIEW_ORACLE=2) the single run's frame against the game's own run of it, from the same state, every frame:
// the single run's frame (memory then as it left it, kept apart), memory and the rest put back, the game's own run quietly (as the
// double run's second); the bytes that differ (the packet buffers, their write pointer and statistics left out) noted by 16-byte line.
// The game goes on from its own run's state: each frame's difference is its own. The picture is not the single run's (testing only).
bool g_oracle2 = false;
uint64_t g_o2_frames = 0, g_o2_dirty = 0, g_o2_spr = 0;
eer::TrRet oracle2_frame(const std::function<eer::TrRet()>& run, float xs, float ys) {
    static std::vector<uint8_t> ram0, spr0, ram1, spr1;
    uint8_t* ram = ee_get_ram_base();
    uint8_t* spr = ee_get_scratchpad_base();
    constexpr uint32_t kRam = 0x02000000u;
    host::EeRunState st0;
    host::ee_run_save(st0);
    const uint32_t pending = hw_dma_pending();
    ram0.assign(ram, ram + kRam);
    spr0.assign(spr, spr + kSpr);
    // the game's own run first, quietly (the transfers started before silent here: they run in the single run's frame)
    hw_dma_silence(pending);
    const auto spr_obs = g_spr_dma_observer;
    const auto moby_obs = g_moby_draw_observer;
    g_spr_dma_observer = nullptr;
    g_moby_draw_observer = nullptr;
    mrp::frame_hooks_quiet(true);
    hw_dma_quiet(true);
    g_run = 2;
    run();
    g_run = 0;
    hw_dma_quiet(false);
    mrp::frame_hooks_quiet(false);
    g_spr_dma_observer = spr_obs;
    g_moby_draw_observer = moby_obs;
    ram1.assign(ram, ram + kRam);  // (the own run's: below, `ram1` the own, memory the single run's)
    spr1.assign(spr, spr + kSpr);
    std::memcpy(ram, ram0.data(), kRam);
    std::memcpy(spr, spr0.data(), kSpr);
    host::ee_run_restore(st0);
    // the single run's frame, as it is
    window_open(xs, ys);
    const eer::TrRet ret = run();
    window_close();
    ++g_o2_frames;
    const uint32_t b0 = lw(kBuffers()) & 0x01fffff0u, b1 = lw(kBuffers() + 4) & 0x01fffff0u, c = kCursor(), st = LV(0x001e10f0);
    auto skip = [&](uint32_t a) {
        static const bool all = std::getenv("RAC3_VIEW_ORACLE_ALL") != nullptr;  // (the packets compared too)
        if (all) return (a & ~15u) == 0x140b00u || (a & ~15u) == 0x1d4be0u;
        return (a >= b0 && a < b0 + 0x180000u) || (a >= b1 && a < b1 + 0x180000u) || (a >= c && a < c + 4) || (a >= st && a < st + 0x10) ||
               (a & ~15u) == 0x140b00u || (a & ~15u) == 0x1d4be0u;
    };
    std::vector<std::pair<uint32_t, uint32_t>> runs;
    for (uint32_t pg = 0; pg < kRam; pg += kPage) {
        if (std::memcmp(ram + pg, ram1.data() + pg, kPage) == 0) continue;
        for (uint32_t a = pg; a < pg + kPage; ++a) {
            if (ram[a] == ram1[a] || skip(a)) continue;
            if (!runs.empty() && runs.back().first + runs.back().second + 8 >= a) runs.back().second = a + 1 - runs.back().first;
            else runs.emplace_back(a, 1);
        }
    }
    const bool spr_diff = std::memcmp(spr, spr1.data(), kSpr) != 0;
    if (spr_diff && ++g_o2_spr <= 20) {
        std::string l;
        int n = 0;
        for (uint32_t o = 0; o < kSpr && n < 24;) {
            if (spr[o] == spr1[o]) { ++o; continue; }
            uint32_t e = o;
            while (e < kSpr && spr[e] != spr1[e]) ++e;
            char t[48];
            std::snprintf(t, sizeof t, " %04x+%u", o, e - o);
            l += t;
            ++n;
            o = e;
        }
        std::fprintf(stderr, "[view-oracle2] frame %llu scratchpad differs:%s\n", static_cast<unsigned long long>(g_host_frame), l.c_str());
    }
    {  // (RAC3_VIEW_ORACLE_SHOW=<lo>-<hi>,..: the words differing there, single / own, the first 20 frames each range)
        static std::vector<std::array<uint32_t, 3>> show;
        static bool read = false;
        if (!read) {
            read = true;
            if (const char* e = std::getenv("RAC3_VIEW_ORACLE_SHOW"))
                for (const char* p = e; *p != '\0';) {
                    char* q = nullptr;
                    const uint32_t lo = static_cast<uint32_t>(std::strtoul(p, &q, 16));
                    if (q == p || *q != '-') break;
                    const uint32_t hi = static_cast<uint32_t>(std::strtoul(q + 1, &q, 16));
                    show.push_back({lo, hi, 0});
                    p = *q == ',' ? q + 1 : q;
                }
        }
        for (auto& sh : show) {
            if (sh[2] >= 20) continue;
            std::string l;
            for (uint32_t a = sh[0] & ~3u; a < sh[1]; a += 4) {
                uint32_t sw_, ow;
                std::memcpy(&sw_, ram + a, 4);
                std::memcpy(&ow, ram1.data() + a, 4);
                if (sw_ == ow) continue;
                char t[48];
                std::snprintf(t, sizeof t, " %06x: %08x/%08x", a, sw_, ow);
                l += t;
            }
            if (!l.empty()) {
                ++sh[2];
                std::fprintf(stderr, "[view-oracle2] show %llu (single/own):%s\n", static_cast<unsigned long long>(g_host_frame), l.c_str());
            }
        }
    }
    if (!runs.empty()) {
        for (const auto& [a, n] : runs)
            for (uint32_t l = a & ~15u; l < a + n; l += 16) {
                DiffStat& d = g_diffs[l];
                if (d.last == g_host_frame && d.frames != 0) continue;
                if (d.frames++ == 0) d.first = g_host_frame;
                d.last = g_host_frame;
            }
        if (++g_o2_dirty <= 60) {
            std::string l;
            char t[80];
            for (size_t i = 0; i < runs.size() && i < 16; ++i) {
                const uint32_t a = runs[i].first;
                std::snprintf(t, sizeof t, " %06x+%u(%02x/%02x)", a, runs[i].second, ram[a], ram1[a]);
                l += t;
            }
            std::fprintf(stderr, "[view-oracle2] frame %llu: %zu runs differ (single/own):%s%s\n", static_cast<unsigned long long>(g_host_frame), runs.size(),
                         l.c_str(), runs.size() > 16 ? " ..." : "");
        }
    }
    if (g_o2_frames % 500 == 0)
        std::fprintf(stderr, "[view-oracle2] %llu frames, %llu with RAM differing, %llu the scratchpad\n", static_cast<unsigned long long>(g_o2_frames),
                     static_cast<unsigned long long>(g_o2_dirty), static_cast<unsigned long long>(g_o2_spr));
    return ret;
}

// orig: (none) a draw frame whose packet is sent as memory holds it, after widened ones whose packets are not all sent yet
void plain_picture() {
    if (g_pics.empty()) return;
    auto pic = std::make_unique<Picture>();
    pic->plain = true;
    pic->base = lw(kBuffers() + 4 * lw(kCurrent()));
    pic->own_parts = {pic->base & 0x01fffff0u};
    while (g_pics.size() >= 2) g_pics.erase(g_pics.begin());
    g_pics.push_back(std::move(pic));
    if (g_pics.front()->plain) g_pics.clear();
}

StageCamera* g_stage = nullptr;  // (the once run's)
void zones_wrap(void (*make)()) {
    if (g_stage == nullptr) return make();
    g_stage->zones(make, g_own_cull + 13);
}

// orig: (none) the once run (view_widen.h): the draw frame run one time, widened, its Level of Detail's distances put back after it
template <class Run>
eer::TrRet once_frame(const Run& run, float xs, float ys, float lod) {
    static std::vector<EeByteRun> lod_runs;
    lod_runs.clear();
    g_once_frame = true;
    StageCamera stage(lwf(P() + 0xb0), xs);  // (the vid-comics' stages: their ends)
    g_stage = &stage;
    window_open(xs, ys);
    g_own_cull[12] = stage.own_place(g_own_cull + 8) ? 1 : 0;
    if (lod != 1.0f) {
        host::EeRunState before;
        host::ee_run_save(before);
        ee_journal_begin();
        view_lod_patch(lod);
        ee_journal_commit(lod_runs);
        host::ee_run_restore(before);
        uint8_t* ram = ee_get_ram_base();
        std::erase_if(lod_runs, [&](const EeByteRun& r) {  // (the stack's bytes: the patch's calls' frames, put back now)
            if (!on_stack(r.addr)) return false;
            std::memcpy(ram + (r.addr & (OwnWorld::kRam - 1)), r.before.data(), r.before.size());
            return true;
        });
    }
    const eer::TrRet ret = run();
    for (const EeByteRun& r : lod_runs)  // (a byte the frame wrote itself is the frame's)
        for (size_t i = 0; i < r.after.size(); ++i) {
            uint8_t* m = OwnWorld::mem(OwnWorld::idx(r.addr + static_cast<uint32_t>(i)));
            if (*m == r.after[i]) *m = r.before[i];
        }
    stage.back();
    g_stage = nullptr;
    g_own_cull[12] = 0;
    window_close();
    g_once_frame = false;
    const uint32_t base = lw(kBuffers() + 4 * lw(kCurrent())) & 0x01fffff0u;
    std::erase_if(g_once_packets, [&](const OncePacket& p) { return p.base == base; });
    g_once_packets.push_back({base, false, xs / ys});
    hud_wide_frame_end(packet_end(base));
    if (g_once_packets.size() > 2) g_once_packets.erase(g_once_packets.begin());
    ++g_once_frames;
    return ret;
}

// orig: (none) see view_widen.h. `run` draws with the projection set up here in place of the flight's own call of 0x3ffac8. The field of
// view is the flight's own (its camera is a scene's); the game's 16:9 option undone as in the draw frame
uint64_t g_flights = 0;
bool flight_frame(const std::function<void()>& run) {
    const float w = g_widen.load(std::memory_order_relaxed);
    static const bool on = std::getenv("RAC3_VIEW_FLIGHT") == nullptr || std::atoi(std::getenv("RAC3_VIEW_FLIGHT")) != 0;  // (testing: 0 as before)
    if (!on || w == 1.0f || !g_once || g_exact.load(std::memory_order_relaxed) || !lv_here() || ee_journal_active() || !(lwf(P() + 0xb0) > 0.0f)) return false;
    const float ys = lbu(0x001439fd) != 0 ? 4.0f / 3.0f : 1.0f;
    g_once_frame = true;
    window_open(w, ys);
    particle_shape(w / ys);  // (the menu's copy: no level's map when its packet is sent)
    run();
    window_close();
    g_once_frame = false;
    const uint32_t base = lw(kBuffers() + 4 * lw(kCurrent())) & 0x01fffff0u;
    std::erase_if(g_once_packets, [&](const OncePacket& p) { return p.base == base; });
    g_once_packets.push_back({base, false, w / ys});
    hud_wide_frame_end(packet_end(base));
    if (g_once_packets.size() > 2) g_once_packets.erase(g_once_packets.begin());
    if (g_flights++ == 0) std::printf("[view] the flight between planets in the widened view: x %.3f\n", static_cast<double>(w));
    return true;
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
    // (the double run: the oracle, RAC3_VIEW_RUNS=2, or Level of Detail other than Original - its distances scaled for the picture's
    // run only, which the single run's moby pass, run once, would draw with)
    const bool dbl = g_double || (lod != 1.0f && !g_oracle2);
    if ((w == 1.0f && f == 1.0f && !game_wide && !force && (lod == 1.0f || !dbl)) || !lv_here() || ee_journal_active() || !(lwf(P() + 0xb0) > 0.0f)) {
        if (g_debug && (w != 1.0f || f != 1.0f) && ++g_skipped % 60 == 1)
            std::fprintf(stderr, "[view] draw frame not widened (%llu): overlay %d, journal %d, tangent %g\n", static_cast<unsigned long long>(g_skipped),
                         dispatch_overlay(), ee_journal_active() ? 1 : 0, static_cast<double>(lwf(P() + 0xb0)));
        g_last = false;
        if (g_pics.empty() || !lv_here()) return run();
        // (the double run turned off: the packets of the widened draw frames before sent as their pictures, this one as it is)
        const eer::TrRet r = run();
        plain_picture();
        return r;
    }
    const float xs = w * f, ys = game_wide ? f * (4.0f / 3.0f) : f;
    if (g_once && !g_exact.load(std::memory_order_relaxed)) {
        if (g_frames++ == 0) std::printf("[view] the widened view: x %.3f, y %.3f (the draw frame drawn once, widened: RAC3_VIEW_RUNS=2 the exact double run)\n", xs, ys);
        const eer::TrRet r = once_frame(run, xs, ys, lod);
        plain_picture();
        return r;
    }
    if (!dbl && g_oracle2) return oracle2_frame(run, xs, ys);
    if (!dbl) {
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
    // (M24) the runs' journals ended as pages (ee_journal_end_pages), not as byte runs: the same memory and the same picture
    // (picture_make_pages), without a few thousand small runs made and freed each frame (RAC3_PERF_VIEW_PAGES=0: as before)
    static const bool by_pages = std::getenv("RAC3_PERF_VIEW_PAGES") == nullptr || std::atoi(std::getenv("RAC3_PERF_VIEW_PAGES")) != 0;
    static std::vector<uint32_t> w_pages, o_pages;
    static std::vector<uint8_t> w_saved, w_after, w_spr, w_spr_saved, o_saved, o_spr_saved;
    bool pages_ok = false;
    ee_journal_begin();
    g_run = 1;
    window_open(xs, ys);
    view_lod_patch(lod);  // (M8: the distances the passes read scaled, on the journal: put back with the rest)
    run();
    window_close();
    g_run = 0;
    if (hw_dma_pending() != 0) hw_dma_flush();  // (a transfer it started: sent now, with the picture; those before it silent)
    const uint32_t base = lw(kBuffers() + 4 * lw(kCurrent())), wide_end = lw(kCursor());
    // (M38, RAC3_PERF_PICTURE_THREAD) the widened packet's parts walked by the side thread while the game's thread copies the widened
    // run's pages out (both read memory as the widened run left it; memory is put back after both)
    const int pt = by_pages && !g_oracle && reads_plain() ? picture_thread_mode() : 0;
    std::vector<uint32_t> wide_parts;
    if (pt != 0) side_thread().start([&]() { wide_parts = parts_of(base, wide_end); });
    else wide_parts = parts_of(base, wide_end);
    if (by_pages && !g_oracle && ee_journal_end_pages(w_pages, w_saved, w_spr_saved)) {
        // the widened run's pages kept as it left them, then memory put back (ee_journal_restore's work, as ee_run_undo of its runs)
        uint8_t* ram = ee_get_ram_base();
        w_after.resize(w_pages.size() * kPage);
        if (pt != 0) {
            for (size_t i = 0; i < w_pages.size(); ++i) std::memcpy(w_after.data() + i * kPage, ram + static_cast<size_t>(w_pages[i]) * kPage, kPage);
            side_thread().wait();
            if (pt == 2) {
                ++g_pt_checked;
                if (parts_of(base, wide_end) != wide_parts && g_pt_differ++ < 10) std::fprintf(stderr, "[view] (M38) the widened packet's parts differ (side thread)\n");
            }
            for (size_t i = 0; i < w_pages.size(); ++i) std::memcpy(ram + static_cast<size_t>(w_pages[i]) * kPage, w_saved.data() + i * kPage, kPage);
        } else {
            for (size_t i = 0; i < w_pages.size(); ++i) {
                std::memcpy(w_after.data() + i * kPage, ram + static_cast<size_t>(w_pages[i]) * kPage, kPage);
                std::memcpy(ram + static_cast<size_t>(w_pages[i]) * kPage, w_saved.data() + i * kPage, kPage);
            }
        }
        w_spr.assign(ee_get_scratchpad_base(), ee_get_scratchpad_base() + kSpr);
        std::memcpy(ee_get_scratchpad_base(), w_spr_saved.data(), kSpr);
        pages_ok = true;
    } else {
        if (pt != 0) side_thread().wait();  // (the parts' walk done before memory is put back)
        ee_journal_commit(wide);
    }
    vu0::Vu0 vu_wide;
    if (g_oracle) vu_wide = vu0::global();
    if (!pages_ok) host::ee_run_undo(wide);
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
    // (M31) RAC3_PERF_VIEW_KNOWN: 1 the game's run's journal notes the pages the widened run's journal saved without saving them again
    // (their bytes before it are the same memory's: w_saved); 0 saved again, as before; 2 saved, and compared with the widened journal's
    static const int known = std::getenv("RAC3_PERF_VIEW_KNOWN") == nullptr ? 1 : std::atoi(std::getenv("RAC3_PERF_VIEW_KNOWN"));
    if (pages_ok && known == 1) ee_journal_known(w_pages);
    ee_journal_begin();
    const eer::TrRet ret = run();
    const uint32_t own_end = lw(kCursor());
    if (!pages_ok) ee_journal_commit(own);
    else if (!ee_journal_end_pages(o_pages, o_saved, o_spr_saved)) std::abort();  // (no skip in the double run: cannot fail)
    g_run = 0;
    hw_dma_quiet(false);
    mrp::frame_hooks_quiet(false);
    g_spr_dma_observer = spr_obs;
    g_moby_draw_observer = moby_obs;
    // the picture the packet is sent as (on_kick)
    std::unique_ptr<Picture> pic;
    std::vector<uint32_t> own_parts;
    if (pages_ok && pt != 0 && known != 2) {  // (M38: the pages and the game's packet's parts shared with the side thread)
        pic = picture_make_pages_shared(w_pages, w_saved, w_after, w_spr, o_pages, o_saved, own_end, base, wide_end, &own_parts);
        ++g_pt_frames;
        if (pt == 2) {
            const std::unique_ptr<Picture> one = picture_make_pages(w_pages, w_saved, w_after, w_spr, o_pages, o_saved, own_end, base, wide_end, false);
            ++g_pt_checked;
            if ((!picture_same(*one, *pic) || parts_of(base, own_end) != own_parts) && g_pt_differ++ < 10)
                std::fprintf(stderr, "[view] (M38) frame %llu: the picture made with the side thread differs\n", static_cast<unsigned long long>(g_host_frame));
        }
    } else {
        pic = pages_ok ? picture_make_pages(w_pages, w_saved, w_after, w_spr, o_pages, o_saved, own_end, base, wide_end, known == 2) : picture_make(wide, own, own_end);
        own_parts = parts_of(base, own_end);
    }
    pic->base = base;
    pic->own_end = own_end;
    pic->wide_end = wide_end;
    pic->own_parts = std::move(own_parts);
    for (uint32_t& a : pic->own_parts) a &= 0x01fffff0u;
    pic->wide_parts = std::move(wide_parts);
    if (g_oracle) oracle_note(*pic, g_host_frame, vu_wide, vu0::global());
    if (g_debug && g_frames % 60 == 0)
        std::fprintf(stderr, "[view] journals: %zu / %zu pages (widened / the game's)\n", w_pages.size(), o_pages.size());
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
int g_pp_run() { return g_run; }
}  // namespace

void view_widen_set(float widen, float fov) {
    g_widen.store(widen, std::memory_order_relaxed);
    g_fov.store(fov, std::memory_order_relaxed);
}

void view_widen_install() {
    g_debug = std::getenv("RAC3_VIEW_DEBUG") != nullptr;
    const char* runs = std::getenv("RAC3_VIEW_RUNS");
    g_oracle = std::getenv("RAC3_VIEW_ORACLE") != nullptr && std::atoi(std::getenv("RAC3_VIEW_ORACLE")) != 2;
    g_oracle2 = std::getenv("RAC3_VIEW_ORACLE") != nullptr && std::atoi(std::getenv("RAC3_VIEW_ORACLE")) == 2;
    // the once run is the default; RAC3_VIEW_RUNS=2 the double run, =1 the single run (M15: the game's state the same as at 4:3 but for bytes of the
    // frame packet buffers, the same pictures, not faster on the tour: settings.md "The single run")
    const int nruns = runs == nullptr ? 0 : std::atoi(runs);
    g_once = !g_oracle && !g_oracle2 && (runs == nullptr || nruns == 0);
    g_double = !g_oracle2 && (g_oracle || nruns != 1);
    if (const char* e = std::getenv("RAC3_VIEW_ORACLE_EVERY")) g_oracle_every = std::max<uint64_t>(1, std::strtoull(e, nullptr, 10));
    g_prev = dispatch_hook_of(kFrame);
    dispatch_set_hook(kFrame, &frame_hook);
    g_view_own_cull = &own_cull;
    g_zones_wrap = &zones_wrap;
    if (const char* e = std::getenv("RAC3_VIEW_RERUN")) g_rerun_on = std::atoi(e) != 0;  // (testing: 0 every pass once, widened)
    rr_install(std::make_integer_sequence<int, sizeof g_rr / sizeof g_rr[0]>{});
    g_frame_step_wrap = &step_wrap;
    g_dma_kick_observer = &on_kick;  // (the double run's packet parts; the transfers of the runs not shown silent)
    if (std::getenv("RAC3_VIEW_PASS_PROF") != nullptr) pp_install(std::make_integer_sequence<int, sizeof g_pp / sizeof g_pp[0]>{});
}

void view_widen_report() {
    if (g_pt_frames != 0 || g_pt_checked != 0)
        std::fprintf(stderr, "[view] (M38) the pictures made with the side thread: %llu; checked %llu, %llu differ; the game's thread waited %.1f ms in %llu waits (RAC3_PERF_PICTURE_THREAD)\n",
                     static_cast<unsigned long long>(g_pt_frames), static_cast<unsigned long long>(g_pt_checked), static_cast<unsigned long long>(g_pt_differ),
                     side_thread().waited_ms, static_cast<unsigned long long>(side_thread().waits));
    if (g_pool_made + g_pool_taken != 0)
        std::fprintf(stderr, "[view] (M38) the pictures' page images: %llu made, %llu taken again (RAC3_PERF_PAGE_POOL)\n",
                     static_cast<unsigned long long>(g_pool_made), static_cast<unsigned long long>(g_pool_taken));
    if (g_oracle || g_oracle2) oracle_print("at exit");
    if (g_oracle2)
        std::fprintf(stderr, "[view-oracle2] at exit: %llu frames, %llu with RAM differing, %llu the scratchpad\n", static_cast<unsigned long long>(g_o2_frames),
                     static_cast<unsigned long long>(g_o2_dirty), static_cast<unsigned long long>(g_o2_spr));
    if (g_once_frames != 0)
        std::fprintf(stderr, "[view] the once run: %llu draw frames\n", static_cast<unsigned long long>(g_once_frames));
    if (g_own_frames != 0)
        std::fprintf(stderr, "[view] the single run: %llu draw frames, %llu passes run in both worlds, %llu own bytes put in at the frames' ends, %llu dropped (written once)\n",
                     static_cast<unsigned long long>(g_own_frames), static_cast<unsigned long long>(g_reruns), static_cast<unsigned long long>(g_own_bytes),
                     static_cast<unsigned long long>(g_own_dropped));
    if (std::getenv("RAC3_VIEW_PASS_PROF") != nullptr) {
        pp_report();
        std::fprintf(stderr, "[pass-prof] single run: save %.3f apply %.3f own run %.3f own commit+undo %.3f restore %.3f wide run %.3f wide commit %.3f mark %.3f close %.3f\n",
                     g_t_save, g_t_apply, g_t_ownrun, g_t_commit, g_t_restore, g_t_wide, g_t_wcommit, g_t_mark, g_t_close);
    }
}

void view_widen_frame(uint64_t frame) {
    g_host_frame = frame;
    static const uint64_t stop = std::getenv("RAC3_ACCESS_MAP_TO") != nullptr ? std::strtoull(std::getenv("RAC3_ACCESS_MAP_TO"), nullptr, 10) : 0;
    if (stop != 0 && frame == stop) ee_read_watch_stop();
}

uint64_t view_widened_frames() { return g_widened; }

bool view_picture_scale(float& sx, float& sy) {
    if (!g_last) return false;
    sx = g_sx;
    sy = g_sy;
    return true;
}

int view_widen_run() { return g_run; }

bool view_widen_flight(const std::function<void()>& run) { return flight_frame(run); }
uint64_t view_flight_frames() { return g_flights; }

void view_widen_exact(bool on) { g_exact.store(on, std::memory_order_relaxed); }

// orig: (none) (view_widen.h) the once run and the double run's picture: there the window is open and nothing else is kept apart
bool g_inner = false;
bool view_inner_begin() {
    if (!g_window || !(g_once_frame || g_run == 1)) return false;
    swf(P() + 0xb0, g_own_x);
    projection_setup_scaled(1.0f, 1.0f);
    g_tx = lwf(P() + 0xb0);
    g_ty = lwf(P() + 0xb4);
    g_inner = true;
    return true;
}
bool view_inner_end() {
    if (!g_inner) return false;
    g_inner = false;
    swf(P() + 0xb0, g_own_x);
    projection_setup_scaled(g_sx, g_sy);
    g_tx = lwf(P() + 0xb0);
    g_ty = lwf(P() + 0xb4);
    return true;
}

bool view_window_tangents(float& tx, float& ty) {
    if (!g_last) return false;
    tx = g_tx;
    ty = g_ty;
    return true;
}

}  // namespace rac3::mrpw
