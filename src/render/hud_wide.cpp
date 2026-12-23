// A HUD wider than 4:3 (hud_wide.h). Host code.
#include <render/hud_wide.h>

#include <game/level_map.h>
#include <game/common.h>
#include <game/dispatch.h>
#include <game/render/render_frame_window.h>
#include <host/gs_display.h>
#include <mrp/frame_hooks.h>
#include <render/view_widen.h>
#include <runtime/gs/gs_emu.h>
#include <runtime/kernel/ee_hw.h>
#include <runtime/kernel/ee_hw_observe.h>

#include <algorithm>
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
    bool pass = false;  // (testing, RAC3_HUD_PASSES: a pass of the 3D section, preferred to the section's own note)
};
std::vector<Note> g_notes;
uint64_t g_ver = 1;  // (M38: the notes' version, for their index - on_stream: note(), the frame start's pruning, hud_wide_packet_unnoted)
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
// The GUI screens' list (0x4752b8, the HUD block's part 4): on level 1 the hand port calls it directly, so a screen's draw is the
// part's first call; on another level the port runs the level's copy by address, one call deeper (the list's call open)
constexpr uint32_t kScreenList = 0x004752b8;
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
    const bool top = g_open.size() == 1 || (g_open.size() == 2 && g_open[1].addr == LV(kScreenList));
    if (part == 4 && addr == LV(kScreenDraw) && top && a0 != 0 && a0 < 0x02000000u) return screen_side(a0);
    return 0;
}

void note(uint32_t first, uint32_t end, const Open& o) {
    if (end <= first || end - first >= 0x100000u) return;
    const uint8_t side = o.side != 0 ? o.side : 3;  // (the HUD block's: its middle)
    ++g_ver;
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

// orig: (none) rac/ps2/dispatch.h: a call by address inside the HUD block
void on_call(uint32_t addr, uint64_t a0, bool after) {
    if (g_open.empty() || view_widen_run() == 2) return;
    if (!after) open_element(g_open.back().part, addr, static_cast<uint32_t>(a0));
    else close_element();
}

// orig: (none) on_call set or taken away, the observer there before (src/enhance/control_style.cpp's) put back
void observe(bool on) {
    static TrCallObserver before = nullptr;
    if (on == (g_tr_call_observer == &on_call)) return;
    if (on) before = g_tr_call_observer;
    g_tr_call_observer = on ? &on_call : before;
}

// orig: (none) render_frame_window.h: the draw frame's start (part 0) and its HUD block's calls
void on_part(int part, bool after) {
    if (view_widen_run() == 2) return;  // (the game's own run: its drawing is not shown)
    if (part == 0) {
        g_open.clear();
        observe(false);
        if (!wanted()) {
            g_notes.clear();
            ++g_ver;
            return;
        }
        for (Note& n : g_notes)  // (another draw frame in the same packet: what was added after the one before ends here)
            if (n.gen == g_gen && cursor() > n.first && cursor() < n.end) n.end = cursor();
        ++g_gen;
        ++g_frames;
        static const bool every = std::getenv("RAC3_HUD_LOG") != nullptr && std::atoi(std::getenv("RAC3_HUD_LOG")) == 2;  // (every frame)
        g_log_frame = g_log && g_frames >= g_log_from && (every || (g_frames - g_log_from) % 60 == 0);
        size_t k = 0;  // (the notes of the two draw frames whose packets may still be sent)
        for (const Note& n : g_notes)
            if (n.gen + 1 >= g_gen) g_notes[k++] = n;
        g_notes.resize(k);
        ++g_ver;
        return;
    }
    if (!wanted()) return;
    if (!after) {
        open_element(part, 0, 0);
        observe(true);  // (the calls by address inside the block: only there)
    } else {
        close_element();
        if (g_open.empty()) observe(false);
    }
}

// orig: (none) the note a piece's tag lies in: the newest draw frame's; an element's before the frame's whole packet (the scan of
// every note, in their order)
const Note* note_scan(uint32_t tag) {
    const Note* hit = nullptr;
    for (const Note& nt : g_notes)
        if (tag >= nt.first && tag < nt.end &&
            (hit == nullptr || nt.gen > hit->gen || (nt.gen == hit->gen && hit->side == 0 && nt.side != 0) || (nt.gen == hit->gen && nt.pass && !hit->pass)))
            hit = &nt;
    return hit;
}

// (M38) RAC3_PERF_HUD_INDEX: the notes' bytes cut at every note's first and end into stretches, each stretch's note decided once (the
// scan's choice is a function of the notes that hold it: the newest draw frame's, of those the first one with a side, else the
// first: the largest (gen, side != 0, -index)); a piece's stretch found by a binary search. Made again when the notes change (g_ver).
// =0: every piece's scan of every note, as before; =2 both, the spans compared (a summary at exit)
struct NoteIndex {
    uint64_t ver = 0;
    std::vector<uint32_t> bounds;  // (sorted, unique: the stretches [bounds[i], bounds[i + 1]))
    std::vector<int32_t> winner;   // (per stretch: the note's index in g_notes, -1 none)
} g_index;
int hud_index_mode() {
    static const int m = std::getenv("RAC3_PERF_HUD_INDEX") == nullptr ? 1 : std::atoi(std::getenv("RAC3_PERF_HUD_INDEX"));
    return m;
}
uint64_t g_ix_calls = 0, g_ix_pieces = 0, g_ix_builds = 0, g_ix_notes = 0, g_ix_checked = 0, g_ix_differ = 0;
void index_build() {
    NoteIndex& x = g_index;
    x.ver = g_ver;
    ++g_ix_builds;
    g_ix_notes += g_notes.size();
    x.bounds.clear();
    for (const Note& nt : g_notes) {
        if (nt.end <= nt.first) continue;
        x.bounds.push_back(nt.first);
        x.bounds.push_back(nt.end);
    }
    std::sort(x.bounds.begin(), x.bounds.end());
    x.bounds.erase(std::unique(x.bounds.begin(), x.bounds.end()), x.bounds.end());
    x.winner.assign(x.bounds.empty() ? 0 : x.bounds.size() - 1, -1);
    auto better = [](const Note& a, int32_t ia, const Note& b, int32_t ib) {  // (a over b)
        if (a.gen != b.gen) return a.gen > b.gen;
        if ((a.side != 0) != (b.side != 0)) return a.side != 0;
        if (a.pass != b.pass) return a.pass;
        return ia < ib;
    };
    for (size_t i = 0; i < g_notes.size(); ++i) {
        const Note& nt = g_notes[i];
        if (nt.end <= nt.first) continue;
        const size_t s0 = static_cast<size_t>(std::lower_bound(x.bounds.begin(), x.bounds.end(), nt.first) - x.bounds.begin());
        const size_t s1 = static_cast<size_t>(std::lower_bound(x.bounds.begin(), x.bounds.end(), nt.end) - x.bounds.begin());
        for (size_t s = s0; s < s1; ++s) {
            int32_t& w = x.winner[s];
            if (w < 0 || better(nt, static_cast<int32_t>(i), g_notes[static_cast<size_t>(w)], w)) w = static_cast<int32_t>(i);
        }
    }
}
const Note* note_indexed(uint32_t tag) {
    const NoteIndex& x = g_index;
    const auto it = std::upper_bound(x.bounds.begin(), x.bounds.end(), tag);
    if (it == x.bounds.begin() || it == x.bounds.end()) return nullptr;
    const int32_t w = x.winner[static_cast<size_t>(it - x.bounds.begin()) - 1];
    return w < 0 ? nullptr : &g_notes[static_cast<size_t>(w)];
}
struct IndexReport {
    ~IndexReport() {
        if (g_ix_calls != 0)
            std::fprintf(stderr, "[hud] (M38) the notes' index: %llu streams, %llu pieces, %llu builds (%.1f notes each); checked %llu streams, %llu differ\n",
                         static_cast<unsigned long long>(g_ix_calls), static_cast<unsigned long long>(g_ix_pieces), static_cast<unsigned long long>(g_ix_builds),
                         g_ix_builds != 0 ? static_cast<double>(g_ix_notes) / static_cast<double>(g_ix_builds) : 0.0,
                         static_cast<unsigned long long>(g_ix_checked), static_cast<unsigned long long>(g_ix_differ));
    }
} g_index_report;

// the spans of a stream's pieces (by the scan or the index)
template <bool kIndexed>
void spans_of(const DmaSource* pieces, size_t np, size_t n, std::vector<gs::Gs::HudSpan>& spans) {
    for (size_t i = 0; i < np; ++i) {
        const uint32_t tag = pieces[i].tag & 0x01ffffffu;
        const Note* hit = kIndexed ? note_indexed(tag) : note_scan(tag);
        if (hit == nullptr) continue;
        const uint32_t first = pieces[i].offset, end = i + 1 < np ? pieces[i + 1].offset : static_cast<uint32_t>(n);
        if (end <= first) continue;
        if (!spans.empty() && spans.back().end == first && spans.back().id == hit->id) spans.back().end = end;
        else spans.push_back({first, end, hit->id, hit->side});
    }
}

// orig: (none) ee_hw_observe.h: a VIF1 stream about to be sent: its pieces whose tag is in a noted element's bytes handed to the GS
// replica with that element's side
void on_stream(const uint8_t* bytes, size_t n, const DmaSource* pieces, size_t np) {
    if (g_prev_stream != nullptr) g_prev_stream(bytes, n, pieces, np);
    if (g_notes.empty() || np == 0) return;
    std::vector<gs::Gs::HudSpan> spans;
    const int mode = hud_index_mode();
    if (mode == 0) {
        spans_of<false>(pieces, np, n, spans);
    } else {
        ++g_ix_calls;
        g_ix_pieces += np;
        if (g_index.ver != g_ver) index_build();
        spans_of<true>(pieces, np, n, spans);
        if (mode == 2) {
            std::vector<gs::Gs::HudSpan> old;
            spans_of<false>(pieces, np, n, old);
            ++g_ix_checked;
            bool same = old.size() == spans.size();
            for (size_t i = 0; same && i < old.size(); ++i)
                same = old[i].first == spans[i].first && old[i].end == spans[i].end && old[i].id == spans[i].id && old[i].side == spans[i].side;
            if (!same && g_ix_differ++ < 10) std::fprintf(stderr, "[hud] (M38) the notes' index: a stream's spans differ from the scan's (%zu / %zu spans)\n", spans.size(), old.size());
            spans = std::move(old);  // (the scan's: the check changes nothing)
        }
    }
    if (!spans.empty()) host::gs_display_vif1_hud(spans);
}
}  // namespace

// orig: (none) mrp/frame_hooks.h: a pass of the 3D section noted. The screen effects' pass (0x3f4fe0) draws the first person's reticle at
// the 4:3 frame's middle as EE quads, without a depth test: a note of its own with the HUD's middle side, so that it is narrowed as the 2D
// (in a widened view it was stretched to an oval with the 3D; what it draws over the frame's whole height, its tints, still goes with the
// 3D, gs_draw.cpp). Testing (RAC3_HUD_PASSES=1, with RAC3_HUD_LOG): every pass a note of its own, id 0xf0000000 + the pass, so that the
// replica's [hud-gs] lines and RAC3_GS_PROBE name the pass a primitive of the section came from
mrp::PassObserver g_prev_pass = nullptr;
bool g_all_passes = false;
void on_pass(int pass, uint32_t first, uint32_t end) {
    if (g_prev_pass != nullptr) g_prev_pass(pass, first, end);
    if (pass != mrp::kPassScreenFx && !g_all_passes) return;
    if (!wanted() || g_open.empty() || g_open.front().part != 10 || end <= first || end - first >= 0x100000u) return;
    ++g_ver;
    g_notes.push_back({first, end, 0xf0000000u + static_cast<uint32_t>(pass), static_cast<uint8_t>(pass == mrp::kPassScreenFx ? 3 : 5), g_gen, true});
    if (g_log && g_log_frame)
        std::fprintf(stderr, "[hud] frame %llu: pass %d (%s) %06x..%06x\n", static_cast<unsigned long long>(g_frames), pass, mrp::pass_name(pass), first, end);
}

void hud_wide_install() {
    const char* lg = std::getenv("RAC3_HUD_LOG");
    g_log = lg != nullptr && std::atoi(lg) != 0;
    if (const char* f = std::getenv("RAC3_HUD_LOG_FROM")) g_log_from = std::strtoull(f, nullptr, 10);
    g_hud_part_observer = &on_part;
    g_prev_stream = g_vif1_stream_observer;
    g_vif1_stream_observer = &on_stream;
    g_all_passes = std::getenv("RAC3_HUD_PASSES") != nullptr;
    g_prev_pass = mrp::g_pass_observer;
    mrp::g_pass_observer = &on_pass;
}

void hud_wide_set(bool on, bool wide) {
    g_on.store(on, std::memory_order_relaxed);
    g_wide.store(wide, std::memory_order_relaxed);
}

void hud_wide_frame_end(uint32_t limit) {
    if (!wanted()) return;
    const uint32_t now = cursor();
    if (limit <= now) return;
    ++g_ver;
    g_notes.push_back({now, limit, g_next_id++, 3, g_gen});
}

void hud_wide_packet_unnoted() {
    g_notes.clear();
    ++g_ver;
}

}  // namespace rac3::mrpw
