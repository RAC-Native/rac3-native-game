// A HUD wider than 4:3 (hud_wide.h). Host code.
#include <render/hud_wide.h>

#include <game/level_map.h>
#include <game/common.h>
#include <game/dispatch.h>
#include <game/dispatch_observe.h>
#include <game/render/render_frame_window.h>
#include <host/gs_display.h>
#include <render/view_widen.h>
#include <runtime/gs/gs_emu.h>
#include <runtime/kernel/ee_hw.h>
#include <runtime/kernel/ee_hw_observe.h>

#include <atomic>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace rac3::mrpw {

namespace {
constexpr uint32_t kCursor = 0x001e10e8;  // the frame packet's write pointer

// An element's bytes in the frame's packet: [first, end), its side (the HUD block's: 1 its left, 2 its right, 3 its middle; 5 the
// frame's 3D section, gs_draw.cpp), its note's id, the draw frame it was drawn in
struct Note {
    uint32_t first = 0, end = 0, id = 0;
    uint8_t side = 0;
    uint64_t gen = 0;
};
std::vector<Note> g_notes;
uint64_t g_gen = 0;  // (the draw frames noted in: the packet of frame N is sent during frame N + 1, its last part after N + 1's draw)
std::atomic<bool> g_on{false};    // (side elements wanted: a HUD wider than 4:3)
std::atomic<bool> g_wide{false};  // (the HUD block's bytes wanted: a widened view)
bool g_log = false;
uint64_t g_log_from = 0, g_frames = 0;
bool g_log_frame = false;

// The elements being drawn, outermost first (the HUD block's part, the calls by address inside it): each one's bytes are those the
// packet gained while it was the innermost (a child's are its own); a child takes its parent's side when the parent has one
struct Open {
    uint32_t addr = 0, a0 = 0;
    int part = 0;
    uint8_t side = 0;
    uint32_t id = 0;
    uint32_t seg = 0;  // (where its current stretch of bytes starts)
};
std::vector<Open> g_open;
uint32_t g_next_id = 1;
Vif1StreamObserver g_prev_stream = nullptr;

uint32_t cursor() { return lw(LV(kCursor)) & 0x01ffffffu; }
bool wanted() {
    return (g_wide.load(std::memory_order_relaxed) || g_log) && view_widen_run() != 2 && lv_here();  // (level 1, or a level with a map: src/game/level_map.h)
}

// The GUI screens' draw (0x519d48, called by address for each screen the GUI screens' list 0x4752b8 draws: the HUD's panels among
// them) and the draw of a screen's 3D model element (0x51d658, its record's +8 -> +0x1c; level 1's addresses, the level in memory's by LV)
constexpr uint32_t kScreenDraw = 0x00519d48;
constexpr uint32_t kModelDraw = 0x0051d658;
float lwf(uint32_t a) { return std::bit_cast<float>(lw(a)); }

// orig: (none) the side a GUI screen is anchored to, from its elements' places (+0x10 x, +0x14 y: fractions of the 4:3 frame; the
// elements at the screen's +0x64.., their count +0xac): a HUD panel whose elements all lie in the frame's top band (y < 0.3) and its
// left part (x < 0.4) is the left corner's (the ammo panel), its right part (x > 0.6) the right corner's (the bolts); the rest (the
// health in the middle, the menus' pages) stays. The 3D model elements (the panels' frames) are placed by their models, not by
// +0x10 / +0x14: not counted.
uint8_t screen_side(uint32_t screen) {
    const uint32_t n = lw(screen + 0xac);
    if (n == 0 || n > 32) return 0;
    int left = 0, right = 0, other = 0;
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t e = lw(screen + 0x64 + 4 * i);
        if (e == 0 || e >= 0x02000000u) continue;
        const uint32_t vt = lw(e + 8);
        if (vt != 0 && vt < 0x02000000u && lw(vt + 0x1c) == LV(kModelDraw)) continue;
        const float x = lwf(e + 0x10), y = lwf(e + 0x14);
        if (!(y >= 0.0f && y < 0.3f)) ++other;
        else if (x >= 0.0f && x < 0.4f) ++left;
        else if (x > 0.6f && x <= 1.0f) ++right;
        else ++other;
    }
    return other != 0 ? 0 : left != 0 && right == 0 ? 1 : right != 0 && left == 0 ? 2 : 0;
}

// orig: (none) the side of an element by what it is (0: none, its parent's or the HUD's middle): a GUI screen drawn by the GUI
// screens' list (part 4) by its place (screen_side)
uint8_t element_side(int part, uint32_t addr, uint32_t a0) {
    if (part == 10 && addr == 0) return 5;  // (the frame's 3D section, the sky and the passes to the HUD block: never the 2D, gs_draw.cpp)
    if (!g_on.load(std::memory_order_relaxed)) return 0;
    if (part == 4 && addr == LV(kScreenDraw) && g_open.size() == 1 && a0 != 0 && a0 < 0x02000000u) return screen_side(a0);
    return 0;
}

void note(uint32_t first, uint32_t end, const Open& o) {
    if (end <= first || end - first >= 0x100000u) return;
    const uint8_t side = o.side != 0 ? o.side : 3;  // (the HUD block's: its middle)
    if (!g_notes.empty() && g_notes.back().id == o.id && g_notes.back().end == first) {
        g_notes.back().end = end;
        return;
    }
    g_notes.push_back({first, end, o.id, side, g_gen});
}

void open_element(int part, uint32_t addr, uint32_t a0) {
    const uint32_t now = cursor();
    uint8_t side = element_side(part, addr, a0);
    if (!g_open.empty()) {
        Open& p = g_open.back();
        note(p.seg, now, p);
        if (p.side != 0) side = p.side;
    }
    if (g_open.size() >= 32) g_open.clear();  // (unbalanced: never expected)
    Open o{addr, a0, part, side, g_next_id++, now};
    if (g_log && g_log_frame)
        std::fprintf(stderr, "[hud] frame %llu: %*s#%u part %d call %06x a0 %08x side %u at %06x\n", static_cast<unsigned long long>(g_frames),
                     static_cast<int>(2 * g_open.size()), "", o.id, part, addr, a0, side, now);
    g_open.push_back(o);
}

void close_element() {
    if (g_open.empty()) return;
    const uint32_t now = cursor();
    const Open o = g_open.back();
    g_open.pop_back();
    note(o.seg, now, o);
    if (g_log && g_log_frame && now != o.seg)
        std::fprintf(stderr, "[hud] frame %llu: %*s#%u end at %06x\n", static_cast<unsigned long long>(g_frames), static_cast<int>(2 * g_open.size()), "", o.id, now);
    if (!g_open.empty()) g_open.back().seg = now;
}

// orig: (none) dispatch_observe.h: a call by address inside the HUD block
void on_call(uint32_t addr, uint64_t a0, bool after) {
    if (g_open.empty() || view_widen_run() == 2) return;
    if (!after) open_element(g_open.back().part, addr, static_cast<uint32_t>(a0));
    else close_element();
}

// orig: (none) render_frame_window.h: the draw frame's start (part 0) and its HUD block's calls
void on_part(int part, bool after) {
    if (view_widen_run() == 2) return;  // (the game's own run: its drawing is not shown)
    if (part == 0) {
        g_open.clear();
        g_tr_call_observer = nullptr;
        if (!wanted()) {
            g_notes.clear();
            return;
        }
        ++g_gen;
        ++g_frames;
        static const bool every = std::getenv("RAC3_HUD_LOG") != nullptr && std::atoi(std::getenv("RAC3_HUD_LOG")) == 2;  // (every frame)
        g_log_frame = g_log && g_frames >= g_log_from && (every || (g_frames - g_log_from) % 60 == 0);
        size_t k = 0;  // (the notes of the two draw frames whose packets may still be sent)
        for (const Note& n : g_notes)
            if (n.gen + 1 >= g_gen) g_notes[k++] = n;
        g_notes.resize(k);
        return;
    }
    if (!wanted()) return;
    if (!after) {
        open_element(part, 0, 0);
        g_tr_call_observer = &on_call;  // (the calls by address inside the block: only there)
    } else {
        close_element();
        if (g_open.empty()) g_tr_call_observer = nullptr;
    }
}

// orig: (none) ee_hw_observe.h: a VIF1 stream about to be sent: its pieces whose tag is in a noted element's bytes handed to the GS
// replica with that element's side
void on_stream(const uint8_t* bytes, size_t n, const DmaSource* pieces, size_t np) {
    if (g_prev_stream != nullptr) g_prev_stream(bytes, n, pieces, np);
    if (g_notes.empty() || np == 0) return;
    std::vector<gs::Gs::HudSpan> spans;
    for (size_t i = 0; i < np; ++i) {
        const uint32_t tag = pieces[i].tag & 0x01ffffffu;
        const Note* hit = nullptr;  // (the newest draw frame's; an element's before the frame's whole packet)
        for (const Note& nt : g_notes)
            if (tag >= nt.first && tag < nt.end &&
                (hit == nullptr || nt.gen > hit->gen || (nt.gen == hit->gen && hit->side == 0 && nt.side != 0)))
                hit = &nt;
        if (hit == nullptr) continue;
        const uint32_t first = pieces[i].offset, end = i + 1 < np ? pieces[i + 1].offset : static_cast<uint32_t>(n);
        if (end <= first) continue;
        if (!spans.empty() && spans.back().end == first && spans.back().id == hit->id) spans.back().end = end;
        else spans.push_back({first, end, hit->id, hit->side});
    }
    if (!spans.empty()) host::gs_display_vif1_hud(spans);
}
}  // namespace

void hud_wide_install() {
    const char* lg = std::getenv("RAC3_HUD_LOG");
    g_log = lg != nullptr && std::atoi(lg) != 0;
    if (const char* f = std::getenv("RAC3_HUD_LOG_FROM")) g_log_from = std::strtoull(f, nullptr, 10);
    g_hud_part_observer = &on_part;
    g_prev_stream = g_vif1_stream_observer;
    g_vif1_stream_observer = &on_stream;
}

void hud_wide_set(bool on, bool wide) {
    g_on.store(on, std::memory_order_relaxed);
    g_wide.store(wide, std::memory_order_relaxed);
}

void hud_wide_packet_unnoted() { g_notes.clear(); }

}  // namespace rac3::mrpw
