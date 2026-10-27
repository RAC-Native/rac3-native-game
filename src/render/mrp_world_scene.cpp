// orig: (none) The MRP world's scene: see mrp_world_scene.h. rac1-native-game's src/game/render/mrp_world_scene.cpp, ported: the
// walker (the private VU1, the set-up starts on the ported programs, the draws found in the asset), adapted to RAC3's frame (the
// capture at the DMA's kick, the replica's dry spans), its tie program (src/mrp/tie_trace.h) and its asset (world.mrpw v2).
#include <render/mrp_world_scene.h>

#include <host/gs_display.h>
#include <mrp/frame_hooks.h>
#include <mrp/tie_trace.h>
#include <mrp/world_assets.h>
#include <mrp/world_mrp.h>
#include <runtime/ee/ps2_fpu.h>
#include <runtime/gs/gs_emu.h>
#include <runtime/kernel/ee_hw.h>
#include <runtime/kernel/ee_hw_observe.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/vu/vu1.h>
#include <runtime/vu/vu_native.h>
#include <game/vu/vu_programs.h>
#include <platform/platform.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace rac3::mrpw {

std::atomic<int> g_world_renderer{0};

namespace {

using Q4 = std::array<uint32_t, 4>;
using mrpt::bits;
using mrpt::q4;
using mrpt::w32;

uint64_t mix(uint64_t h, uint64_t v) {
    h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
    return h * 0x100000001b3ull;
}
uint64_t r64(const uint8_t* p) {
    uint64_t v;
    std::memcpy(&v, p, 8);
    return v;
}
uint32_t r32(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}
uint64_t ad_data(const Q4& q) { return static_cast<uint64_t>(q[0]) | static_cast<uint64_t>(q[1]) << 32; }

bool g_installed = false;
constexpr uint32_t kLevelId = 0x1685e8;  // (the LEVEL header's level: src/mrp/mrp_asset_check.cpp)

// ---- the game's thread: the notes, the capture -------------------------------------------------------------------------------

struct Note {
    int pass = 0;
    uint32_t first = 0, end = 0;
    int range = -1;  // its CaptureRange in the capture being made
};
std::vector<Note> g_cur, g_pending;  // the draw frame's world ranges; those of the frame drawn last (its packet not sent yet)
std::shared_ptr<Capture> g_cap;      // the capture being made (the pending packet's)
// (RAC3_MRPW_SCENE_CHECK) the stream's world spans the start hook places the real starts in, and the capture they go to
const bool g_check_mode = std::getenv("RAC3_MRPW_SCENE_CHECK") != nullptr;
std::vector<std::pair<uint32_t, uint32_t>> g_check_spans;
std::shared_ptr<Capture> g_check_target;
uint64_t g_serial = 0;
std::deque<std::shared_ptr<WorldFrame>> g_ready;  // captured, not taken with a frame yet (the game's thread)

}  // namespace

const char* program_name(Program p) {
    static const char* n[6] = {"tfrag A", "tfrag B", "tie A", "tie B", "shrub A", "shrub B"};
    return p == Program::None ? "none" : n[static_cast<int>(p)];
}

uint32_t mark_of(uint64_t serial, int pass) { return static_cast<uint32_t>(((serial & 0x0fffffffu) << 2) | static_cast<uint64_t>(pass & 3)) | 0x40000000u; }

void scene_note_pass(int pass, uint32_t first, uint32_t end) {
    if (pass < mrp::kPassTfrag || pass > mrp::kPassShrub || end <= first) return;
    g_cur.push_back(Note{pass, first & 0x01fffff0u, end & 0x01fffff0u, -1});
}

namespace {
void start_build(std::shared_ptr<WorldFrame> wf);
// the capture made so far finished (the frame's world complete), its build started
void finish_capture() {
    if (!g_cap) return;
    auto wf = std::make_shared<WorldFrame>();
    wf->cap = std::move(g_cap);
    g_cap.reset();
    g_pending.clear();
    start_build(wf);
    g_ready.push_back(std::move(wf));
    while (g_ready.size() > 4) g_ready.pop_front();
}
}  // namespace

void scene_frame_drawn() {
    // (a packet noted but never sent: its notes dropped with the next draw frame's)
    if (g_cap) finish_capture();
    g_pending.swap(g_cur);
    g_cur.clear();
}

void scene_vif1_stream(const uint8_t* bytes, size_t n, const DmaSource* pieces, size_t npieces) {
    if (g_world_renderer.load(std::memory_order_relaxed) == 0 || g_pending.empty() || npieces == 0) return;
    std::vector<gs::Gs::DrySpan> spans;
    uint32_t max_end = 0;
    for (const Note& r : g_pending) max_end = std::max(max_end, r.end);
    bool past = false;
    for (size_t i = 0; i < npieces; ++i) {
        const uint32_t tag = pieces[i].tag & 0x01fffff0u;
        const uint32_t o0 = pieces[i].offset, o1 = i + 1 < npieces ? pieces[i + 1].offset : static_cast<uint32_t>(n);
        if (tag >= max_end) past = true;
        Note* hit = nullptr;
        for (Note& r : g_pending)
            if (tag >= r.first && tag < r.end) hit = &r;
        if (hit == nullptr || o1 <= o0) continue;
        if (!g_cap) {
            g_cap = std::make_shared<Capture>();
            g_cap->serial = ++g_serial;
            g_cap->level = static_cast<int>(ee_read<uint32_t>(kLevelId));
            if (g_cap->level == 1) {  // (level 1's class pointer tables: docs/formats/level-core.md)
                for (uint32_t k = 0; k < 78; ++k) g_cap->tie_class_ee.push_back(ee_read<uint32_t>(0x23c580 + 4 * k));
                for (uint32_t k = 0; k < 22; ++k) g_cap->shrub_class_ee.push_back(ee_read<uint32_t>(0x2384f0 + 4 * k));
            }
        }
        bool first = false;
        if (hit->range < 0) {
            hit->range = static_cast<int>(g_cap->ranges.size());
            CaptureRange cr;
            cr.pass = hit->pass;
            cr.first = hit->first;
            cr.end = hit->end;
            cr.mark = mark_of(g_cap->serial, hit->pass);
            g_cap->ranges.push_back(std::move(cr));
            first = true;
        }
        CaptureRange& cr = g_cap->ranges[static_cast<size_t>(hit->range)];
        {  // (a REF at the chain's own level: its data's EE address)
            const uint64_t t = static_cast<uint64_t>(ee_read<uint32_t>(tag)) | static_cast<uint64_t>(ee_read<uint32_t>(tag + 4)) << 32;
            const uint32_t id = static_cast<uint32_t>(t >> 28) & 7, qwc = static_cast<uint32_t>(t & 0xffff);
            const bool ref = (id == 3 || id == 4) && 16u + 16u * qwc == o1 - o0;
            cr.src.emplace_back(static_cast<uint32_t>(cr.bytes.size()), ref ? static_cast<uint32_t>(t >> 32) & 0x01fffff0u : 0u);
        }
        cr.bytes.insert(cr.bytes.end(), bytes + o0, bytes + o1);
        if (!first && !spans.empty() && spans.back().end == o0) spans.back().end = o1;
        else spans.push_back(gs::Gs::DrySpan{o0, o1, first ? cr.mark : 0u});
    }
    if (g_check_mode) {  // (the check: the replica runs the world's programs, their starts in these spans recorded)
        g_check_spans.clear();
        for (const auto& sp : spans) g_check_spans.emplace_back(sp.first, sp.end);
        g_check_target = g_cap;
    } else if (!spans.empty()) {
        host::gs_display_vif1_dry(spans);
    }
    if (past && g_cap) finish_capture();  // (the stream went past the last world range: the frame's world is complete)
}

std::string world_asset_dir() {
    const char* r = std::getenv("RAC3_MRPW_DIR");
    return r != nullptr ? r : "assets/generated/mrp/world";
}

namespace {
void check_compare(WorldFrame& wf);
}

std::shared_ptr<WorldFrame> scene_take() {
    if (g_cap) finish_capture();
    if (g_ready.empty()) return nullptr;
    auto wf = std::move(g_ready.front());
    g_ready.pop_front();
    if (g_check_mode) {
        wf->wait();
        check_compare(*wf);
    }
    return wf;
}

// ---- the assets ----------------------------------------------------------------------------------------------------------------

struct WorldAssets {
    int level = -1;
    bool ok = false;
    World w;
    TfragLevel tl;
    // the tfrag images by their first 5 qwords and lod
    std::unordered_multimap<uint64_t, std::pair<int, int>> tfrag_idx;
    // the shrub packets by their header, GIF tags, positions and UVs (as unpacked, before the set-up start)
    std::unordered_multimap<uint64_t, const ShrubPacket*> shrub_idx;
    // the tie draws (each one as each of its starts has it, mrpt::tie_draw_as) by their key (tie_key below), their class and packet
    std::deque<TieDraw> tie_views;
    std::unordered_multimap<uint64_t, const TieDraw*> tie_idx;
    std::unordered_map<const TieDraw*, std::pair<const TieClass*, const TiePacket*>> tie_of;
    // the GPU templates, made at their first draw (by the asset record they are of)
    std::unordered_map<const void*, std::unique_ptr<GpuTpl>> tpl;
    std::unordered_map<const ShrubPacket*, std::vector<uint8_t>> shrub_wr;  // the qwords each shrub packet's VIF list writes
    std::unordered_map<const ShrubPacket*, int> shrub_class_of;              // its class's position in the core's table
};

const TfragLevel& world_assets_tfrag(const WorldAssets* a) { return a->tl; }

namespace {

std::mutex g_assets_mu;
std::map<int, std::unique_ptr<WorldAssets>> g_assets;

uint64_t tfrag_key(const uint8_t* q5, int lod) {
    uint64_t h = 0x9e3779b97f4a7c15ull;
    for (int i = 0; i < 20; ++i) h = mix(h, r32(q5 + 4 * i));
    return mix(h, static_cast<uint64_t>(lod));
}
// a tie draw's key from what the start finds: its registers, the list's place and its first four qwords' w
uint64_t tie_key(const std::vector<uint32_t>& regs, uint32_t l0, const uint8_t* list4, uint32_t nq) {
    uint64_t h = 0x9ce484222325cbf2ull;
    for (uint32_t r : regs) h = mix(h, r);
    h = mix(h, l0);
    for (uint32_t q = 0; q < 4 && q < nq; ++q) h = mix(h, r32(list4 + 16 * q + 12));
    return h;
}
// a shrub packet's key: its header and GIF tags (not its texture prims, which the load and the frame rewrite)
uint64_t shrub_key(const uint8_t* img, size_t bytes) {
    uint64_t h = 0x84222325cbf29ce4ull;
    const uint32_t ntags = bytes >= 16 ? std::min<uint32_t>(r32(img + 4), 6) : 0;
    for (size_t o = 0; o + 4 <= bytes && o < 16 * (1 + static_cast<size_t>(ntags)); o += 4) h = mix(h, r32(img + o));
    return h;
}

}  // namespace

const WorldAssets* world_assets_for(int level) {
    std::lock_guard<std::mutex> lk(g_assets_mu);
    auto& slot = g_assets[level];
    if (slot) return slot->ok ? slot.get() : nullptr;
    slot = std::make_unique<WorldAssets>();
    WorldAssets& A = *slot;
    A.level = level;
    const auto t0 = std::chrono::steady_clock::now();
    if (!load_world(world_asset_dir(), level, A.w)) {
        std::fprintf(stderr, "[mrpw] no MRP world asset for level %d (%s/%s/world.mrpw): run setup.sh\n", level, world_asset_dir().c_str(), level_dir_name(level).c_str());
        return nullptr;
    }
    tfrag_level_build(A.tl, A.w);
    for (size_t c = 0; c < A.w.tfrags.size(); ++c)
        for (int l = 0; l < 3; ++l) {
            const auto& im = A.w.tfrags[c].lods[static_cast<size_t>(l)].image;
            if (im.size() >= 80) A.tfrag_idx.insert({tfrag_key(im.data(), l), {static_cast<int>(c), l}});
        }
    for (const ShrubClass& c : A.w.shrubs)
        for (const ShrubPacket& p : c.packets)
            if (!p.image.empty()) {
                A.shrub_idx.insert({shrub_key(p.image.data(), p.image.size()), &p});
                A.shrub_wr[&p] = shrub_written(p);
                A.shrub_class_of[&p] = static_cast<int>(c.index);
            }
    for (const TieClass& c : A.w.ties)
        for (const TiePacket& p : c.packets)
            for (const TieDraw& d : p.draws) {
                if (!d.kick_ok) continue;
                for (uint32_t start : {0x000u, 0x002u}) {
                    if ((d.starts & (start == 0 ? 1 : 2)) == 0) continue;
                    A.tie_views.push_back(mrpt::tie_draw_as(d, start));
                    const TieDraw* v = &A.tie_views.back();
                    A.tie_idx.insert({tie_key(v->regs, v->l0, v->list.data(), static_cast<uint32_t>(v->list.size() / 16)), v});
                    A.tie_of[v] = {&c, &p};
                }
            }
    A.ok = true;
    std::fprintf(stderr, "[mrpw] level %d's world asset: %zu tfrags, %zu shrub classes, %zu tie classes (%zu draws) in %.0f ms\n", level, A.w.tfrags.size(), A.w.shrubs.size(),
                 A.w.ties.size(), A.tie_views.size(), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    return &A;
}

namespace {

// ---- the GPU templates (shrub A, tie A: the asset's kick programs, as the GS reads their kicks) ----

mrp::GpuWords g_tw;  // their words (the renderer binds them)

// orig: (none) the template's runs: the kick program's stream read as the replica reads the kicks (PRIM of the tags with PRE, the
// A+D writes, the vertex queue of triangles, strips and fans), a run per stretch of triangles with no register write between
struct PlanBuild {
    explicit PlanBuild(GpuTpl& tp) : t(tp) {}
    GpuTpl& t;
    std::vector<GpuTpl::W> writes;
    uint64_t prim = 0;
    bool prim_set = false;
    std::vector<uint16_t> queue;
    std::vector<std::vector<uint32_t>> corners;
    bool fail = false;
    void write(const GpuTpl::W& w) {
        writes.push_back(w);
        if (w.reg == 0x00 && !w.ad) {
            prim = w.v & 0x7ff;
            prim_set = true;
            queue.clear();
        }
    }
    void vertex(uint16_t kv, bool adc) {
        const uint32_t type = prim & 7;
        if (!prim_set || type < 3 || type > 5) {
            fail = true;
            return;
        }
        queue.push_back(kv);
        if (queue.size() < 3) return;
        if (!adc) {
            if (corners.empty() || !writes.empty()) {
                t.writes.push_back(std::move(writes));
                writes.clear();
                corners.emplace_back();
            }
            corners.back().insert(corners.back().end(), queue.end() - 3, queue.end());
        }
        if (type == 3) queue.clear();
        else if (type == 4) queue.erase(queue.begin());
        else queue.erase(queue.begin() + 1);
    }
    void finish() {
        t.tail_writes = std::move(writes);
        for (auto& c : corners) {
            GpuTpl::Run r;
            r.n = static_cast<uint32_t>(c.size());
            r.first = c.empty() ? 0 : g_tw.append(c.data(), c.size());
            t.runs.push_back(r);
        }
        t.ok = !fail && !t.runs.empty();
    }
};

std::unique_ptr<GpuTpl> make_shrub_tpl(const ShrubPacket& p, const ShrubClass& c, const World& w) {
    auto t = std::make_unique<GpuTpl>();
    t->kind = 1;
    t->shrub = &p;
    const uint32_t n = static_cast<uint32_t>(p.pos.size());
    std::vector<uint32_t> words;
    for (uint32_t k = 0; k < n; ++k)
        for (int l = 0; l < 4; ++l) words.push_back(vun::u_of(static_cast<float>(p.pos[k][static_cast<size_t>(l)])));
    t->pos = g_tw.append(words.data(), words.size());
    words.clear();
    for (uint32_t k = 0; k < n; ++k) {
        for (int l = 0; l < 3; ++l) words.push_back(vun::u_of(static_cast<float>(p.uv[k][static_cast<size_t>(l)]) * (1.0f / 4096.0f)));
        words.push_back(static_cast<uint32_t>(static_cast<int32_t>(p.uv[k][3])));
    }
    t->uv = g_tw.append(words.data(), words.size());
    words.clear();
    for (const ShrubKickVertex& v : p.verts) {
        if (v.colour >= 24 || v.pos >= n || v.q >= n || v.uv >= n) return t;  // (not ok)
        words.push_back(v.pos | (static_cast<uint32_t>(v.q) << 8) | (static_cast<uint32_t>(v.uv) << 16) | (static_cast<uint32_t>(v.colour) << 24));
    }
    if (words.empty()) words.push_back(0);
    t->kv = g_tw.append(words.data(), words.size());
    t->nad = 4 * static_cast<uint32_t>(p.textures.size());
    for (size_t k = 0; k < p.textures.size(); ++k)
        for (int j = 0; j < 4; ++j) {
            int32_t tex = p.textures[k].texture;
            if (tex < 0 && p.textures[k].local_texture >= 0 && p.textures[k].local_texture < 16) {
                const uint8_t r = c.texture_remap[static_cast<size_t>(p.textures[k].local_texture)];
                tex = r == 0xff ? -1 : r;
            }
            t->slot_tex.push_back(tex == 0xff ? -1 : tex);
        }
    (void)w;
    PlanBuild pb(*t);
    for (const Op& o : p.ops) {
        if (o.kind == OpKind::Tag) {
            if (bits(o.tag[0], 46, 1) != 0) pb.write(GpuTpl::W{0x00, false, 0, bits(o.tag[0], 47, 11)});
        } else if (o.kind == OpKind::Texture) {
            for (uint32_t j = 0; j < 4; ++j) pb.write(GpuTpl::W{0xff, true, 4u * o.index + j, 0});
        } else if (o.kind == OpKind::Vertex) {
            pb.vertex(o.index, false);
        }
    }
    pb.finish();
    return t;
}

mrpt::KV kv_of(const TieKickVertex& v) {
    mrpt::KV k;
    k.pos = v.pos;
    k.q = v.q;
    k.q1 = v.q1;
    k.uv = v.uv;
    k.col = v.colour;
    k.pm = (v.morph & 1) != 0;
    k.qm = (v.morph & 2) != 0;
    k.q1m = (v.morph & 4) != 0;
    return k;
}

std::unique_ptr<GpuTpl> make_tie_tpl(const TieDraw& d, const TieClass& c, const TiePacket& p) {
    auto t = std::make_unique<GpuTpl>();
    t->kind = 2;
    t->tie = &d;
    std::vector<uint32_t> words;
    for (const TieKickVertex& v : d.verts) {
        mrpt::KV k;
        k.pos = v.pos;
        k.q = v.q;
        k.q1 = v.q1;
        k.uv = v.uv;
        k.col = v.colour;
        k.pm = (v.morph & 1) != 0;
        k.qm = (v.morph & 2) != 0;
        k.q1m = (v.morph & 4) != 0;
        words.insert(words.end(), {k.w0(), k.w1(), k.w2(), (v.cull & 1u) | (v.cull & 2u) | static_cast<uint32_t>(v.cull_bits) << 16,
                                   v.cull_a | static_cast<uint32_t>(v.cull_b) << 16});
    }
    if (words.empty()) words.push_back(0);
    t->kv = g_tw.append(words.data(), words.size());
    words.clear();
    const uint32_t ext = static_cast<uint32_t>(d.list.size() / 16);
    for (uint32_t q = 0; q < ext; ++q)
        for (int l = 0; l < 3; ++l) words.push_back(r32(d.list.data() + 16 * q + 4 * static_cast<uint32_t>(l)));
    if (words.empty()) words.push_back(0);
    t->lw = g_tw.append(words.data(), words.size());
    t->ext = ext;
    // the A+D slots: each A+D qword the kick sends from the buffer; a TEX0's texture by its prim (VU1 1 + 5 k, k the packet's texture)
    uint32_t at = 0;
    for (const Op& o : d.ops) {
        if (o.kind == OpKind::Vertex) {
            t->rgbaq.emplace_back(static_cast<uint16_t>((at + 1u) & 0x3ff), d.verts[o.index].colour);
            at += 3;
            continue;
        }
        at = (o.index & 0x3ffu) + 1u;
        if (o.kind == OpKind::Texture) t->ad_off.push_back(static_cast<uint16_t>(o.index & 0x3ffu));
    }
    t->nad = static_cast<uint32_t>(t->ad_off.size());
    t->slot_tex.assign(t->nad, -1);
    t->prim_tex.clear();
    for (size_t k = 0; k < p.prims.size(); ++k) {
        int32_t tex = -1;
        const int32_t ci = p.prims[k];
        if (ci >= 0 && static_cast<size_t>(ci) < c.textures.size()) {
            tex = c.textures[static_cast<size_t>(ci)].texture;
            const int32_t lt = c.textures[static_cast<size_t>(ci)].local_texture;
            if (tex < 0 && lt >= 0 && lt < 16) tex = c.texture_remap[static_cast<size_t>(lt)] == 0xff ? -1 : c.texture_remap[static_cast<size_t>(lt)];
        }
        t->prim_tex.push_back(tex == 0xff ? -1 : tex);
    }
    PlanBuild pb(*t);
    uint32_t slot = 0;
    for (const Op& o : d.ops) {
        if (o.kind == OpKind::Tag) {
            if (bits(o.tag[0], 46, 1) != 0) pb.write(GpuTpl::W{0x00, false, 0, bits(o.tag[0], 47, 11)});
        } else if (o.kind == OpKind::Texture) {
            pb.write(GpuTpl::W{static_cast<uint8_t>(o.tag[1] & 0xff), true, slot++, 0});
        } else {
            pb.vertex(o.index, false);
        }
    }
    pb.finish();
    return t;
}

// ---- the scene's worker ----------------------------------------------------------------------------------------------------------

// the walker's private VU1 (persistent: the chain's VIF state and the programs' constants carry over between frames, as on the real VU1)
struct Walker {
    vu1::Vu1 vu;
    bool micro_dirty = true;
    Program prog = Program::None;
    vu1::ProgramFn fn = nullptr;
    int level = -1;
    std::map<uint32_t, const ShrubPacket*> shrub_at;  // the packet the last shrub set-up start found at a buffer base
    std::unordered_map<uint64_t, int32_t> tie_tex;     // the tie A draws' TEX0s (TBP .. TH) -> their level textures
    std::array<uint32_t, 0x400> unpack_src{};          // per VU1 qword the EE address its last UNPACK read (0: not known), as rac1's walker
    struct Seen {  // the micro memories the programs were identified in (the passes upload theirs each frame)
        std::vector<uint64_t> micro;
        vu1::ProgramFn fn;
        Program prog;
    };
    std::vector<Seen> seen;
};
Walker* g_walker = nullptr;
std::map<uint64_t, Program> g_prog_hash;

Program program_of(uint64_t hash) {
    if (g_prog_hash.empty()) {
        int n = 0;
        const Vu1Program* progs = vu1_programs(n);
        const std::pair<const char*, Program> names[] = {{"tfrag A", Program::TfragA}, {"tfrag B", Program::TfragB}, {"tie A", Program::TieA},
                                                         {"tie B", Program::TieB},     {"shrub A", Program::ShrubA}, {"shrub B", Program::ShrubB}};
        for (int i = 0; i < n; ++i)
            for (const auto& [nm, p] : names)
                if (std::strcmp(progs[i].name, nm) == 0) g_prog_hash[progs[i].hash] = p;
    }
    const auto it = g_prog_hash.find(hash);
    return it != g_prog_hash.end() ? it->second : Program::None;
}

const bool g_check_on = std::getenv("RAC3_MRPW_SCENE_CHECK") != nullptr;
// (testing, RAC3_MRPW_RUN=1: every world draw start run on its program, its kicks the scene's: the walker's own reference)
const bool g_run_all = std::getenv("RAC3_MRPW_RUN") != nullptr && std::atoi(std::getenv("RAC3_MRPW_RUN")) != 0;

// The GS side of the kicks the walker's programs send (and of the ranges' DIRECT packets: their register writes): the replica's
// gs_emu.cpp Gs::gif / packed / write_reg / vertex_kick, its register writes into the scene's writes, its triangles into stream runs
struct GsSide {
    SceneFrame& f;
    // the texture of a TEX0 the stream writes: the draw's own prims (TEX0 data -> level texture), set by the draw start
    std::vector<std::pair<uint64_t, int32_t>> tex_of;
    uint8_t table = 0;
    // the vertex side
    struct V {
        uint32_t x, y, z, f;
        float s, t, q;
        uint32_t rgba;
    };
    std::vector<V> queue;
    float cs = 0, ct = 0, cq = 1.0f;
    uint32_t crgba = 0, cfog = 0;
    uint64_t prim = 0, prmodecont = 1, prmode = 0;
    bool open = false;  // a stream run takes triangles (no write since)
    uint32_t left = 0, flg = 0, nreg = 1, reg = 0;
    uint64_t regs = 0;
    bool draw = true;  // (a DIRECT's: its register writes only; the replica draws its vertices)

    explicit GsSide(SceneFrame& fr) : f(fr) {}
    int32_t tex_for(uint64_t tex0) const {
        for (const auto& [t, x] : tex_of)
            if ((t & 0x3fffffffffull) == (tex0 & 0x3fffffffffull)) return x;  // (TBP, TBW, PSM, TW, TH: the texture; not TCC / TFX / CLUT)
        return -1;
    }
    void write(uint32_t r, uint64_t v) {
        r &= 0x7f;
        SceneWrite w;
        w.reg = static_cast<uint8_t>(r);
        w.v = v;
        if (r == 0x06 || r == 0x07) {
            w.tex = tex_for(v);
            w.table = table;
        }
        f.writes.push_back(w);
        open = false;
        switch (r) {
        case 0x00: prim = v; queue.clear(); break;
        case 0x01: crgba = static_cast<uint32_t>(v); cq = vun::f_of(static_cast<uint32_t>(v >> 32)); break;
        case 0x02: cs = vun::f_of(static_cast<uint32_t>(v)); ct = vun::f_of(static_cast<uint32_t>(v >> 32)); break;
        case 0x1a: prmodecont = v; break;
        case 0x1b: prmode = v; break;
        case 0x0a: cfog = bits(v, 56, 8); break;
        case 0x04: case 0x0c: vertex(bits(v, 0, 16), bits(v, 16, 16), bits(v, 32, 24), bits(v, 56, 8), r == 0x04); break;
        case 0x05: case 0x0d: vertex(bits(v, 0, 16), bits(v, 16, 16), bits(v, 32, 32), cfog, r == 0x05); break;
        default: break;
        }
    }
    void vertex(uint32_t x, uint32_t y, uint32_t z, uint32_t fog, bool kick) {
        if (!draw) return;
        // (XYZF2's writes are vertices: not a state write, the run stays open)
        queue.push_back(V{x, y, z, fog, cs, ct, cq, crgba});
        const int type = static_cast<int>(prim & 7);
        size_t need = 0;
        switch (type) {
        case 0: need = 1; break;
        case 1: case 2: case 6: need = 2; break;
        case 3: case 4: case 5: need = 3; break;
        default: queue.clear(); return;
        }
        if (queue.size() < need) return;
        if (kick && need == 3) {
            if (!open) {
                SceneRun r;
                r.kind = RunKind::Stream;
                r.wend = static_cast<uint32_t>(f.writes.size());
                r.a = static_cast<uint32_t>(f.sverts.size());
                r.b = 0;
                f.runs.push_back(r);
                open = true;
            }
            const uint64_t p = bits(prmodecont, 0, 1) ? prim : ((prmode & ~7ull) | (prim & 7));
            const bool flat = bits(p, 3, 1) == 0;
            for (size_t k = queue.size() - 3; k < queue.size(); ++k) {
                const V& q = queue[k];
                StreamVertex sv;
                sv.x = q.x;
                sv.y = q.y;
                sv.z = q.z;
                sv.f = q.f;
                sv.s = q.s;
                sv.t = q.t;
                sv.q = q.q;
                sv.rgba = flat ? queue.back().rgba : q.rgba;
                f.sverts.push_back(sv);
            }
            f.runs.back().b += 3;
        } else if (kick) {
            ++f.stream_other;  // (points, lines, sprites in a world range: none seen)
        }
        switch (type) {
        case 2: queue.erase(queue.begin(), queue.end() - 1); break;
        case 4: queue.erase(queue.begin()); break;
        case 5: queue.erase(queue.begin() + 1); break;
        default: queue.clear(); break;
        }
    }
    void packed(const uint8_t* q, uint32_t d) {
        const uint32_t w0 = r32(q), w1 = r32(q + 4), w2 = r32(q + 8), w3 = r32(q + 12);
        switch (d) {
        case 0x0: write(0x00, w0 & 0x7ff); break;
        case 0x1: crgba = (w0 & 0xff) | ((w1 & 0xff) << 8) | ((w2 & 0xff) << 16) | ((w3 & 0xffu) << 24); break;
        case 0x2: cs = vun::f_of(w0); ct = vun::f_of(w1); cq = vun::f_of(w2); break;
        case 0x3: break;
        case 0x4: case 0xc: vertex(w0 & 0xffff, w1 & 0xffff, (w2 >> 4) & 0xffffff, (w3 >> 4) & 0xff, d == 0x4 && !((w3 >> 15) & 1)); break;
        case 0x5: case 0xd: vertex(w0 & 0xffff, w1 & 0xffff, w2, cfog, d == 0x5 && !((w3 >> 15) & 1)); break;
        case 0xa: cfog = (w3 >> 4) & 0xff; break;
        case 0xe: write(q[8], r64(q)); break;
        case 0xf: break;
        default: write(d, r64(q)); break;
        }
    }
    // GIF data (a kick's packet; a DIRECT's, its tag in progress kept across them)
    void gif(const uint8_t* p, uint32_t qwc) {
        for (uint32_t i = 0; i < qwc; ++i) {
            const uint8_t* q = p + 16 * i;
            if (left == 0) {
                const uint64_t lo = r64(q), hi = r64(q + 8);
                const uint32_t nloop = bits(lo, 0, 15);
                flg = bits(lo, 58, 2);
                nreg = bits(lo, 60, 4);
                if (nreg == 0) nreg = 16;
                regs = hi;
                reg = 0;
                if (flg == 0 && bits(lo, 46, 1)) write(0x00, bits(lo, 47, 11));
                left = flg == 0 ? nloop * nreg : flg == 1 ? nloop * nreg : nloop;
                continue;
            }
            if (flg == 0) {
                packed(q, bits(regs, static_cast<int>(4 * reg), 4));
                reg = (reg + 1) % nreg;
                --left;
            } else if (flg == 1) {
                for (int h = 0; h < 2 && left != 0; ++h) {
                    const uint32_t d = bits(regs, static_cast<int>(4 * reg), 4);
                    if (d != 0xe && d != 0xf) write(d, r64(q + 8 * h));
                    reg = (reg + 1) % nreg;
                    --left;
                }
            } else {  // (an IMAGE's data: the replica's upload, nothing of the scene's)
                const uint32_t take = std::min(left, qwc - i);
                left -= take;
                i += take - 1;
            }
        }
    }
};

struct Build {
    const WorldAssets* A = nullptr;
    SceneFrame& f;
    Walker& W;
    GsSide gs;
    int pass = 0;
    explicit Build(SceneFrame& fr, Walker& w) : f(fr), W(w), gs(fr) {}

    void check_draw(Program prog, uint32_t start, bool run) {
        if (!g_check_on) return;
        CheckDraw c;
        c.prog = prog;
        c.start = start;
        c.run = run;
        f.check.push_back(std::move(c));
    }
    // orig: (none) a start run on the program, its kicks the scene's GS stream (the walker's own kicks: what the replica would draw)
    void run(uint32_t start, bool kicks_drawn) {
        if (W.fn == nullptr) {
            ++f.unknown_program;
            return;
        }
        VUState& st = W.vu.st;
        bool any = false;
        uint32_t kicks = 0;
        const size_t ck = f.check.size();
        if (g_check_on) check_draw(W.prog, start, true);
        W.fn(st, start, [&](uint32_t addr) {
            const uint32_t qwc = vu1::gif_packet_qwc(st, addr);
            std::vector<uint8_t> buf(static_cast<size_t>(qwc) * 16);
            for (uint32_t q = 0; q < qwc; ++q) std::memcpy(&buf[q * 16], &st.mem[((addr + q) & 0x3ff) << 4], 16);
            any = true;
            if (g_check_on) {
                std::vector<Q4> k(qwc);
                std::memcpy(k.data(), buf.data(), buf.size());
                f.check[ck].kicks.push_back(std::move(k));
            }
            if (kicks_drawn) {
                gs.left = 0;  // (a PATH1 packet starts with its tag)
                gs.gif(buf.data(), qwc);
            }
            ++kicks;
        });
        st.xgkick_hook = nullptr;
        if (g_check_on && !any) f.check.resize(ck);  // (a start that kicks nothing: a set-up)
        (void)kicks;
        if (W.prog != Program::None) ++f.programs_run[static_cast<int>(W.prog)];
    }

    // the class (its position in the core's table) whose data holds EE address `a`, by the capture's pointer table; -1 not known
    static int class_at(const std::vector<uint32_t>& tbl, uint32_t a) {
        int best = -1;
        uint32_t lo = 0;
        for (size_t k = 0; k < tbl.size(); ++k)
            if (tbl[k] != 0 && tbl[k] <= a && tbl[k] >= lo) {
                lo = tbl[k];
                best = static_cast<int>(k);
            }
        return best;
    }
    const Capture* cap = nullptr;

    // ---- tfrag A ----
    bool find_tfrag(const uint8_t* mem, uint32_t base, int lod, int& cls) const {
        uint8_t q5[80];
        for (uint32_t q = 0; q < 5; ++q) std::memcpy(q5 + 16 * q, mem + (((base + q) & 0x3ff) << 4), 16);
        auto [a, b] = A->tfrag_idx.equal_range(tfrag_key(q5, lod));
        for (auto it = a; it != b; ++it) {
            if (it->second.second != lod) continue;
            const TfragEntry& te = A->w.tfrags[static_cast<size_t>(it->second.first)];
            const TfragImage& im = te.lods[static_cast<size_t>(lod)];
            const uint32_t texaddr = r32(im.image.data() + 16 * 4 + 12) & 0xffff;
            const size_t tex0 = texaddr, tex1 = tex0 + 5 * te.textures.size();
            bool same = true;
            for (size_t q = 0; q < im.written.size() && same; ++q) {
                if (im.written[q] == 0) continue;
                if (q >= tex0 && q < tex1) continue;  // (the texture prims' A+D: the frame rewrites them)
                if (q >= im.colour_addr && q < im.colour_addr + 2u * im.colour_count && ((q - im.colour_addr) & 1) == 0) continue;  // (the colours)
                if (q >= 5 && q <= 8) continue;  // (the view matrix)
                same = std::memcmp(im.image.data() + 16 * q, mem + (((base + q) & 0x3ff) << 4), 16) == 0;
            }
            if (same) {
                cls = it->second.first;
                return true;
            }
        }
        return false;
    }
    bool draw_tfrag(uint32_t start) {
        VUState& st = W.vu.st;
        const uint8_t* mem = st.mem.data();
        const int lod = tfrag_lod_of(false, start);
        const uint32_t base = st.xtop & 0x3ff;
        int cls = -1;
        if (lod < 0 || !find_tfrag(mem, base, lod, cls)) return false;
        const TfragEntryGpu& e = A->tl.entries[static_cast<size_t>(cls)];
        const TfragPlan* pl = e.ok ? e.plan(lod, start, false) : nullptr;
        if (pl == nullptr) return false;
        TfragFrame& T = f.tfrag;
        std::array<float, 16> view;
        for (uint32_t r = 0; r < 4; ++r)
            for (int l = 0; l < 4; ++l) view[4 * r + static_cast<uint32_t>(l)] = vun::f_of(w32(mem, base + 5 + r, l));
        std::array<uint32_t, 4 * 14> consts;
        for (uint32_t c = 0; c < 14; ++c)
            for (int l = 0; l < 4; ++l) consts[4 * c + static_cast<uint32_t>(l)] = w32(mem, 0x290 + c, l);
        {  // the GIF tags the plans assume: 0x292 the strips' (PACKED, PRE: PRIM, ST / RGBAQ / XYZF2), 0x294 the texture's (5 A+D)
            const uint64_t s0 = static_cast<uint64_t>(consts[8]) | static_cast<uint64_t>(consts[9]) << 32, s1 = static_cast<uint64_t>(consts[10]);
            const uint64_t t0 = static_cast<uint64_t>(consts[16]) | static_cast<uint64_t>(consts[17]) << 32, t1 = static_cast<uint64_t>(consts[18]);
            const bool strip_ok = ((s0 >> 58) & 3) == 0 && ((s0 >> 46) & 1) == 1 && ((s0 >> 60) & 0xf) == 3 && (s1 & 0xfff) == 0x412;
            const bool tex_ok = ((t0 >> 58) & 3) == 0 && ((t0 >> 46) & 1) == 0 && ((t0 >> 60) & 0xf) == 1 && (t1 & 0xf) == 0xe && (t0 & 0x7fff) == 5;
            if (!strip_ok || !tex_ok) return false;
        }
        const TfragEntry& te = A->w.tfrags[static_cast<size_t>(cls)];
        if (T.views.empty() || T.views.back() != view) T.views.push_back(view);
        if (T.consts.empty() || T.consts.back() != consts) T.consts.push_back(consts);
        TfragDraw d;
        d.entry = static_cast<uint32_t>(cls);
        d.lod = static_cast<uint8_t>(lod);
        d.code = static_cast<uint8_t>(start);
        d.view = static_cast<uint32_t>(T.views.size() - 1);
        d.consts = static_cast<uint32_t>(T.consts.size() - 1);
        d.colour = static_cast<uint32_t>(T.colours.size());
        const uint32_t ca = e.colour_addr[static_cast<size_t>(lod)], cn = e.colour_count[static_cast<size_t>(lod)];
        for (uint32_t k = 0; k < cn; ++k) {
            const uint32_t q = base + ca + 2 * k;
            T.colours.push_back((w32(mem, q, 0) & 0xff) | (w32(mem, q, 1) & 0xff) << 8 | (w32(mem, q, 2) & 0xff) << 16 | (w32(mem, q, 3) & 0xffu) << 24);
        }
        d.texaddr = r32(e.image[static_cast<size_t>(lod)].data() + 16 * 4 + 12) & 0xffff;
        d.ad = static_cast<uint32_t>(T.ad.size());
        d.nad = 5 * static_cast<uint32_t>(te.textures.size());
        for (uint32_t q = 0; q < d.nad; ++q) T.ad.push_back(q4(mem, base + d.texaddr + q));
        const uint32_t di = static_cast<uint32_t>(T.draws.size());
        T.draws.push_back(d);
        static const bool verify = std::getenv("RAC3_MRPW_TFRAG_VERIFY") != nullptr;
        std::vector<Kicked> ks;
        if (verify || g_check_on) tfrag_kick(mem, base, start, ks, false);
        if (verify) {  // (the CPU reference's vertices, in the plan's order: the j-th XYZF2 kicked)
            f.tf_expect_at.push_back(static_cast<uint32_t>(f.tf_expect.size()));
            for (const Kicked& k : ks)
                for (size_t i = 2; i < k.q.size(); ++i)
                    if (k.part[i] == 4) f.tf_expect.push_back({k.q[i - 2], k.q[i - 1], k.q[i]});
        }
        // the runs: a texture switch (its 5 A+D, then the strips' PRIM) before each
        const uint64_t tag = static_cast<uint64_t>(consts[8]) | static_cast<uint64_t>(consts[9]) << 32;
        const uint64_t prim = (tag >> 47) & 0x7ff;
        for (size_t r = 0; r < pl->runs.size(); ++r) {
            const uint32_t at = pl->events[r].at;
            const uint32_t k = at >= d.texaddr ? (at - d.texaddr) / 5 : 0;
            for (uint32_t j = 0; j < 5; ++j) {
                const Q4 q = at - d.texaddr + j < d.nad ? T.ad[d.ad + at - d.texaddr + j] : q4(mem, base + at + j);
                SceneWrite w;
                w.reg = static_cast<uint8_t>(q[2] & 0x7f);
                w.v = ad_data(q);
                if (w.reg == 0x06 || w.reg == 0x07) {
                    w.tex = k < te.textures.size() ? te.textures[k].texture : -1;
                    w.table = 0;
                }
                f.writes.push_back(w);
            }
            f.writes.push_back(SceneWrite{0x00, prim, -1, 0});
            if (pl->runs[r].ntri == 0) continue;
            SceneRun sr;
            sr.kind = RunKind::Tfrag;
            sr.wend = static_cast<uint32_t>(f.writes.size());
            sr.a = di;
            sr.b = pl->runs[r].first_tri;
            sr.c = pl->runs[r].ntri;
            f.runs.push_back(sr);
        }
        gs.open = false;
        gs.queue.clear();  // (the strips' last vertices: only the GPU knows them; every later packet sets PRIM)
        gs.prim = prim;
        // what the draw leaves (tfrag_mrp.cpp skip_state): the clip flag cleared (the strip change's FCSET 0)
        st.clipflag = 0;
        st.clip_visible = 0;
        if (g_check_on) {
            check_draw(Program::TfragA, start, false);
            for (const Kicked& k : ks) f.check.back().kicks.push_back(k.q);
        }
        return true;
    }

    // ---- shrub A ----
    void shrub_setup(uint32_t start) {
        // the packet the set-up start finds: at 122 - vi11 (world_mrp.h kShrubBufferSum), its image before the set-up converts it
        const VUState& st = W.vu.st;
        const uint32_t base = (kShrubBufferSum - static_cast<uint32_t>(static_cast<uint16_t>(st.vi[11]))) & 0x3ff;
        const uint8_t* mem = st.mem.data();
        uint8_t img[16 * 8];
        for (uint32_t q = 0; q < 8; ++q) std::memcpy(img + 16 * q, mem + (((base + q) & 0x3ff) << 4), 16);
        const ShrubPacket* hit = nullptr;
        const int want = cap != nullptr ? class_at(cap->shrub_class_ee, W.unpack_src[base]) : -1;
        auto [a, b] = A->shrub_idx.equal_range(shrub_key(img, sizeof img));
        for (auto it = a; it != b && (hit == nullptr || (want >= 0 && A->shrub_class_of.at(hit) != want)); ++it) {
            const ShrubPacket& p = *it->second;
            const std::vector<uint8_t>& wr = A->shrub_wr.at(&p);
            const uint32_t tex = 1 + static_cast<uint32_t>(p.header[1]);
            bool same = true;
            for (size_t q = 0; q < wr.size() && same; ++q) {
                if (wr[q] == 0) continue;
                if (q >= tex && q < tex + 4 * p.textures.size()) continue;  // (the texture prims' A+D: the load and the frame rewrite them)
                same = std::memcmp(p.image.data() + 16 * q, mem + (((base + q) & 0x3ff) << 4), 16) == 0;
            }
            if (same && (hit == nullptr || want < 0 || A->shrub_class_of.at(&p) == want)) hit = &p;
        }
        W.shrub_at[base] = hit;
        (void)start;
    }
    bool draw_shrub(uint32_t start) {
        VUState& st = W.vu.st;
        uint8_t* mem = st.mem.data();
        const uint32_t base = static_cast<uint32_t>(st.vi[11]) & 0x3ff;
        const auto it = W.shrub_at.find(base);
        const ShrubPacket* p = it != W.shrub_at.end() ? it->second : nullptr;
        if (p == nullptr || !p->kick_ok) return false;
        for (int l = 0; l < 4; ++l)
            if (static_cast<int32_t>(w32(mem, base, l)) != p->header[l]) return false;
        const uint32_t n = static_cast<uint32_t>(p->header[2]);
        if (static_cast<uint32_t>(static_cast<uint16_t>(st.vi[12])) != n) return false;
        const uint32_t block = (0x269u - (w32(mem, 1, 1) & 0xffff)) & 0x3ff;
        const uint32_t count = w32(mem, block, 0) & 0xffff;
        if (count == 0 || count > 32 || block + 0x1c * count + 5 >= 0x400) return false;
        const GpuTpl* t = tpl_for(p);
        if (t == nullptr || !t->ok) return false;
        // the texture prims' A+D as VU1 memory holds them; their TEX0's textures (the stream's of this draw, if any)
        GpuDraw gd;
        gd.tpl = t;
        gd.shrub = p;
        gd.ad = static_cast<uint32_t>(f.ad.size());
        gd.nad = t->nad;
        const uint32_t ntags = static_cast<uint32_t>(p->header[1]);
        for (uint32_t q = 0; q < t->nad; ++q) f.ad.push_back(q4(mem, base + 1 + ntags + q));
        const uint32_t fz = st.vf[30].u[2], fw = st.vf[30].u[3], lo = st.vf[29].u[0], hi = st.vf[29].u[1];
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t b = block + 0x1c * i;
            GpuDraw g = gd;
            g.rec = static_cast<uint32_t>(f.recs.size());
            g.nrec = kShrubRec;
            f.recs.resize(f.recs.size() + kShrubRec, 0);
            uint32_t* r = &f.recs[g.rec];
            for (uint32_t k = 0; k < 4; ++k)
                for (int l = 0; l < 4; ++l) r[4 * k + static_cast<uint32_t>(l)] = w32(mem, b + 1 + k, l);
            const uint32_t alpha = w32(mem, b + 5, 3);
            for (uint32_t c = 0; c < 24; ++c) {
                const Q4 q = q4(mem, b + 5 + c);
                r[16 + c] = (q[0] & 0xff) | ((q[1] & 0xff) << 8) | ((q[2] & 0xff) << 16) | ((alpha & 0xff) << 24);
            }
            // the fog: T.w x vf30.z + vf30.w, MAX vf29.x, MINI vf29.y, FTOI4 (0x06e..0x078)
            uint32_t fg = mrpt::mulr(r[15], fz);
            fg = mrpt::madd(fg, fw, mrpt::kOne);
            fg = vun::fmax_u(fg, lo);
            fg = vun::fmin_u(fg, hi);
            fg = vun::ftoi(fg, 16.0f);
            r[40] = (fg >> 4) & 0xff;
            r[41] = (fg >> 15) & 1;  // (ADC: the instance's vertices draw nothing)
            g.inst = i;
            const uint32_t gi = static_cast<uint32_t>(f.gdraws.size());
            f.gdraws.push_back(std::move(g));
            add_tpl_runs(*t, gi, RunKind::Shrub, 2);
        }
        if (g_check_on) {  // (the check: the CPU reference's kicks, world_mrp.h shrub_kick, per instance)
            check_draw(Program::ShrubA, start, false);
            ShrubConsts c;
            c.fog_scale = st.vf[30].f[2];
            c.fog_offset = st.vf[30].f[3];
            c.fog_min = st.vf[29].f[0];
            c.fog_max = st.vf[29].f[1];
            const std::vector<Q4> tex(f.ad.begin() + gd.ad, f.ad.begin() + gd.ad + gd.nad);
            for (uint32_t i = 0; i < count; ++i) {
                ShrubInstance in;
                in.block = block + 0x1c * i;
                in.vu_mem = mem;
                for (int r = 0; r < 4; ++r)
                    for (int l = 0; l < 4; ++l) in.rows[r][l] = vun::f_of(w32(mem, in.block + 1 + static_cast<uint32_t>(r), l));
                for (uint32_t cc = 0; cc < 24; ++cc)
                    for (int l = 0; l < 4; ++l) in.colour[cc][l] = static_cast<int32_t>(w32(mem, in.block + 5 + cc, l));
                in.alpha = static_cast<int32_t>(w32(mem, in.block + 5, 3));
                Kicked k;
                shrub_kick(*p, in, c, tex, k);
                f.check.back().kicks.push_back(std::move(k.q));
            }
        }
        // what the draw leaves (shrub_mrp.cpp skip_state)
        uint32_t* m1 = reinterpret_cast<uint32_t*>(&st.mem[1 * 16]);
        m1[1] = static_cast<uint16_t>(block);
        for (uint32_t i = 0; i < count % 4; ++i) {
            const VUVector o = st.vf[17];
            st.vf[17].u[0] = o.u[1];
            st.vf[17].u[1] = o.u[2];
            st.vf[17].u[2] = o.u[3];
            st.vf[17].u[3] = o.u[0];
        }
        st.vf[28].u[0] = mrpt::res(vun::cop(st.vf[0].u[0]) + vun::cop(st.vf[28].u[1]));
        const uint32_t rr = block + 0x1c * count;
        for (int k = 0; k < 4; ++k)
            for (int l = 0; l < 4; ++l) st.vf[18 + k].u[l] = w32(st.mem.data(), rr + 1 + static_cast<uint32_t>(k), l);
        st.vf[22].u[3] = w32(st.mem.data(), rr + 5, 3);
        return true;
    }

    // ---- tie A ----
    bool tie_matches(const TieDraw& d, const uint8_t* m, const mrpt::Layout& L, bool& dyn) const {
        dyn = false;
        if (d.l0 != L.l0 || d.n != L.n) return false;
        for (uint32_t q = 0; 16 * q < d.list.size(); ++q) {
            const uint8_t* a = d.list.data() + 16 * q;
            const uint8_t* b = m + (((L.l0 + q) & 0x3ff) << 4);
            if (std::memcmp(a, b, 16) == 0) continue;
            if (q >= d.chain) {  // (past the chain's: the packets' before; read by no kicked vertex but the Q the draw leaves)
                const uint32_t s = q + 1;
                for (const TieKickVertex& v : d.verts)
                    if (v.pos == s || v.q == s || v.q1 == s || v.uv == s || ((v.morph & 1) != 0 && v.pos == s + 1) || ((v.morph & 2) != 0 && v.q == s + 1) ||
                        ((v.morph & 4) != 0 && v.q1 == s + 1))
                        return false;
                continue;
            }
            if (std::memcmp(a + 12, b + 12, 4) != 0) return false;
            if (q + 1 < d.wonly.size() && d.wonly[q + 1] != 0) continue;  // (its x y z read by no kick)
            dyn = true;
        }
        for (const TieSkel& k : d.skel) {
            const Q4 v = q4(m, L.buf + k.off);
            if (v[2] != k.w[2] || v[3] != k.w[3]) return false;
            if (v[0] != k.w[0] || v[1] != k.w[1]) {
                bool ad = false;
                for (const Op& o : d.ops)
                    if (o.kind == OpKind::Texture && (o.index & 0x3ffu) == k.off) ad = true;
                if (!ad || (k.w[2] & 0xff) == 0x00) return false;
            }
        }
        for (size_t k = 0; k < d.cullq.size(); ++k)
            for (int l = 0; l < 4; ++l) {
                if ((k == 0 && l != 0) || (k + 1 == d.cullq.size() && k != 0) || l == 1) continue;  // (the words the loop reads)
                if (((w32(m, 30 + static_cast<uint32_t>(k), l) ^ d.cullq[k][static_cast<size_t>(l)]) & 0xffff) != 0) return false;
            }
        return true;
    }
    bool draw_tie(uint32_t start) {
        VUState& st = W.vu.st;
        const uint8_t* m = st.mem.data();
        mrpt::Layout L;
        const char* why = nullptr;
        if (!mrpt::layout_of(st, L, why)) return false;
        if (w32(m, L.inst + 4, 1) != 0x80) return false;  // (0x15f: the colours rewritten with the alpha first: the program's)
        std::vector<uint32_t> regs;
        mrpt::key_regs(st, start, regs);
        uint8_t l4[64] = {};
        for (uint32_t q = 0; q < 4; ++q) std::memcpy(l4 + 16 * q, m + (((L.l0 + q) & 0x3ff) << 4), 16);
        const TieDraw* hit = nullptr;
        bool dyn = false;
        auto [a, b] = A->tie_idx.equal_range(tie_key(regs, L.l0, l4, 4));
        // (the same draw in two classes, their textures apart: the class whose data the list's UNPACK read)
        const int want = cap != nullptr ? class_at(cap->tie_class_ee, W.unpack_src[L.l0 & 0x3ff]) : -1;
        for (auto it = a; it != b; ++it) {
            const TieDraw& d = *it->second;
            if (d.regs != regs || d.list.size() < 64) continue;
            bool dy = false;
            if (!tie_matches(d, m, L, dy)) continue;
            const bool right = want < 0 || static_cast<int>(A->tie_of.at(&d).first->index) == want;
            if (hit == nullptr || right) {
                hit = &d;
                dyn = dy;
            }
            if (right) break;
        }
        if (hit == nullptr) return false;
        const auto& [cls, pk] = A->tie_of.at(hit);
        const GpuTpl* t = tpl_for(hit, cls, pk);
        if (t == nullptr || !t->ok) return false;
        mrpt::Consts k;
        mrpt::consts_at(st, L.inst, k);
        if ((k.f & 0x8000) != 0) return false;  // (a fog with ADC: the program's)
        GpuDraw g;
        g.tpl = t;
        g.tie = hit;
        g.ad = static_cast<uint32_t>(f.ad.size());
        g.nad = t->nad;
        for (uint16_t off : t->ad_off) f.ad.push_back(q4(m, L.buf + off));
        // a TEX0's texture: the packet's prim whose TEX0 (VU1 1 + 5 k, as the chain sent it) it is
        g.tex.assign(t->nad, -1);
        for (uint32_t s = 0; s < t->nad; ++s) {
            const Q4& q = f.ad[g.ad + s];
            if ((q[2] & 0xff) != 0x06 && (q[2] & 0xff) != 0x07) continue;
            for (size_t kk = 0; kk < t->prim_tex.size(); ++kk)
                for (uint32_t j = 0; j < 5; ++j) {
                    const Q4 v = q4(m, 1 + 5 * static_cast<uint32_t>(kk) + j);
                    if (v[2] == q[2] && v[0] == q[0] && v[1] == q[1] && g.tex[s] < 0) g.tex[s] = t->prim_tex[kk];
                }
        }
        for (uint32_t s2 = 0; s2 < t->nad; ++s2)
            if (g.tex[s2] >= 0) W.tie_tex[ad_data(f.ad[g.ad + s2]) & 0x3fffffffffull] = g.tex[s2];
        g.rec = static_cast<uint32_t>(f.recs.size());
        const uint32_t ncol = hit->ncol;
        g.nrec = kTieRecHead + ncol + (dyn ? 3 * t->ext : 0);
        f.recs.resize(f.recs.size() + g.nrec, 0);
        uint32_t* r = &f.recs[g.rec];
        std::memcpy(r, k.rows, 64);
        r[16] = k.m, r[17] = k.f, r[18] = k.startq, r[19] = k.cs;
        thread_local std::vector<Q4> col;
        col.resize(ncol);
        for (uint32_t c = 0; c < ncol; ++c) {
            col[c] = q4(m, L.inst + mrpt::kInstColours + c);
            r[kTieRecHead + c] = (col[c][0] & 0xff) | ((col[c][1] & 0xff) << 8) | ((col[c][2] & 0xff) << 16) | ((col[c][3] & 0xffu) << 24);
        }
        // the list's x y z (the template's, or the draw's where the game wrote them anew)
        thread_local std::vector<uint32_t> lw;
        lw.clear();
        if (dyn || g_check_on) {
            lw.resize(3 * t->ext);
            for (uint32_t q = 0; q < t->ext; ++q)
                for (int l = 0; l < 3; ++l) lw[3 * q + static_cast<uint32_t>(l)] = dyn ? w32(m, L.l0 + q, l) : r32(hit->list.data() + 16 * q + 4 * static_cast<uint32_t>(l));
        }
        if (dyn) std::memcpy(r + kTieRecHead + ncol, lw.data(), lw.size() * 4);
        g.dyn = dyn;
        const uint32_t gi = static_cast<uint32_t>(f.gdraws.size());
        f.gdraws.push_back(std::move(g));
        add_tpl_runs(*t, gi, RunKind::Tie, 1);
        if (g_check_on) {  // (the check: the kicks the template makes, as tie_mrp.cpp build_kicks)
            check_draw(Program::TieA, start, false);
            auto& out = f.check.back().kicks;
            const mrpt::SlotData sd{lw.data(), col.data()};
            std::vector<uint64_t> xy(hit->verts.size(), ~0ull);
            auto xy_of = [&](uint32_t kv, uint32_t& x, uint32_t& y) {
                if (xy[kv] == ~0ull) {
                    const mrpt::KV v = kv_of(hit->verts[kv]);
                    uint32_t pp[3], P[4];
                    mrpt::pos_of(k, sd, v.pos, v.pm, pp);
                    mrpt::xform(k.rows, pp, P);
                    const uint32_t q = v.q == v.pos && v.qm == v.pm ? mrpt::divq(mrpt::kOne, P[3]) : mrpt::q_of(k, sd, v.q, v.qm);
                    xy[kv] = mrpt::ftoi4(mrpt::mulr(P[0], q)) | static_cast<uint64_t>(mrpt::ftoi4(mrpt::mulr(P[1], q))) << 32;
                }
                x = static_cast<uint32_t>(xy[kv]);
                y = static_cast<uint32_t>(xy[kv] >> 32);
            };
            for (const Op& o : hit->ops) {
                if (o.kind != OpKind::Vertex) {
                    if ((o.index & 0x8000u) != 0 || out.empty()) out.emplace_back();
                    out.back().push_back(q4(m, L.buf + (o.index & 0x3ffu)));
                    continue;
                }
                const TieKickVertex& tv = hit->verts[o.index];
                mrpt::VOut v{};
                mrpt::kick_vertex(kv_of(tv), k, sd, v);
                if (start == 0x002 && (tv.cull & 1) != 0) {
                    uint32_t xa, ya, xb, yb, xc, yc;
                    xy_of(tv.cull_a, xa, ya);
                    xy_of(tv.cull_b, xb, yb);
                    xy_of(o.index, xc, yc);
                    if (mrpt::cull_test((tv.cull & 2) != 0, mrpt::cull_bits(k.cs, tv.cull_bits), xa, ya, xb, yb, xc, yc)) v.xyzf[3] = mrpt::adc_word(k.f);
                }
                if (out.empty()) out.emplace_back();
                out.back().push_back({v.stq[0], v.stq[1], v.stq[2], 0});
                out.back().push_back({v.rgba[0], v.rgba[1], v.rgba[2], v.rgba[3]});
                out.back().push_back({v.xyzf[0], v.xyzf[1], v.xyzf[2], v.xyzf[3]});
            }
        }
        // what the draw leaves (tie_mrp.cpp skip_state)
        const uint32_t buf = st.vf[21].u[1] & 0x3ffu;
        for (const auto& [off, c] : t->rgbaq)
            if (c >= 1 && c <= ncol) std::memcpy(&st.mem[((buf + off) & 0x3ffu) << 4], col[c - 1u].data(), 16);
        const VUVector o21 = st.vf[21];
        st.vf[21].u[0] = o21.u[1];
        st.vf[21].u[1] = o21.u[2];
        st.vf[21].u[2] = o21.u[3];
        st.vf[21].u[3] = o21.u[0];
        const int16_t bas = static_cast<int16_t>(st.vf[21].u[0] & 0xffff);
        const int16_t dd = static_cast<int16_t>(bas - st.vi[15]);
        st.vi[15] = bas;
        for (int i : {4, 6, 7, 8}) st.vi[static_cast<size_t>(i)] = static_cast<int16_t>(st.vi[static_cast<size_t>(i)] + dd);
        for (int l = 0; l < 4; ++l) st.vf[27].u[l] = w32(m, L.inst + 4, l);
        st.vf[30].u[2] = w32(m, L.inst + 5, 2);
        st.vf[30].u[3] = 0;
        st.vi[9] = static_cast<int16_t>(w32(m, L.inst + 4, 1));
        st.vi[12] = 0;
        st.vi[1] = bas;
        const VUVector o22 = st.vf[22];
        st.vf[22].u[0] = o22.u[1];
        st.vf[22].u[1] = o22.u[2];
        st.vf[22].u[2] = o22.u[3];
        st.vf[22].u[3] = o22.u[0];
        st.vf[23].u[1] = 0;
        st.vi[2] = 48;
        st.vi[3] = static_cast<int16_t>(st.vf[22].u[0]);
        {
            // the Q the draw leaves (its last DIV's): of the list as VU1 memory has it (past the chain's too)
            thread_local std::vector<uint32_t> lwm;
            lwm.assign(3 * (static_cast<size_t>(hit->endq) + 1), 0);
            for (uint32_t q = hit->endq >= 2 ? hit->endq - 2 : 0; 3 * q < lwm.size(); ++q)
                for (int l = 0; l < 3; ++l) lwm[3 * q + static_cast<uint32_t>(l)] = w32(m, L.l0 + q, l);
            const mrpt::SlotData sd{lwm.data(), col.data()};
            st.q = vun::f_of(mrpt::q_of(k, sd, hit->endq, hit->endq_morph != 0));
        }
        if (start == 0x002) {
            const uint32_t cnt = hit->cullq.empty() ? 0 : hit->cullq[0][0] & 0xffff;
            const Q4 last = cnt < hit->cullq.size() ? hit->cullq[cnt] : Q4{};
            st.vf[30].u[3] = 1;
            st.vi[13] = static_cast<int16_t>(31 + cnt);
            st.vi[12] = static_cast<int16_t>(32 + cnt);
            for (int l = 0; l < 4; ++l) st.vf[9].u[l] = w32(m, 31 + cnt, l);
            st.vi[10] = st.vi[11] = static_cast<int16_t>(bas + static_cast<int16_t>(last[0] & 0xffff));
            st.vi[9] = static_cast<int16_t>(mrpt::cull_bits(k.cs, last[3] & 0xffff));
            st.vf[10].u[0] = static_cast<uint32_t>(static_cast<int32_t>(st.vi[4]));
            st.vf[10].u[3] = mrpt::adc_word(k.f);
        }
        return true;
    }

    const GpuTpl* tpl_for(const ShrubPacket* p) {
        WorldAssets& WA = const_cast<WorldAssets&>(*A);
        auto& slot = WA.tpl[p];
        if (!slot) {
            const ShrubClass* cls = nullptr;
            for (const ShrubClass& c : WA.w.shrubs)
                for (const ShrubPacket& q : c.packets)
                    if (&q == p) cls = &c;
            slot = make_shrub_tpl(*p, *cls, WA.w);
        }
        return slot.get();
    }
    const GpuTpl* tpl_for(const TieDraw* d, const TieClass* c, const TiePacket* p) {
        WorldAssets& WA = const_cast<WorldAssets&>(*A);
        auto& slot = WA.tpl[d];
        if (!slot) slot = make_tie_tpl(*d, *c, *p);
        return slot.get();
    }
    // the draw's runs: per template run its writes (the draw's A+D values) then its triangles
    void add_tpl_runs(const GpuTpl& t, uint32_t gi, RunKind kind, uint8_t table) {
        const GpuDraw& g = f.gdraws[gi];
        for (size_t r = 0; r < t.runs.size(); ++r) {
            SceneRun sr;
            sr.kind = kind;
            for (const GpuTpl::W& w : t.writes[r]) put_write(t, g, w, table);
            sr.wend = static_cast<uint32_t>(f.writes.size());
            sr.a = gi;
            sr.b = static_cast<uint32_t>(r);
            f.runs.push_back(sr);
        }
        for (const GpuTpl::W& w : t.tail_writes) put_write(t, g, w, table);
        gs.open = false;
        gs.queue.clear();
    }
    void put_write(const GpuTpl& t, const GpuDraw& g, const GpuTpl::W& w, uint8_t table) {
        SceneWrite o;
        if (!w.ad) {
            o.reg = w.reg;
            o.v = w.v;
            gs.prim = w.v;
        } else {
            const Q4& q = f.ad[g.ad + w.slot];
            o.reg = static_cast<uint8_t>(q[2] & 0x7f);
            o.v = ad_data(q);
            if (o.reg == 0x06 || o.reg == 0x07) {
                o.tex = !g.tex.empty() ? g.tex[w.slot] : (w.slot < t.slot_tex.size() ? t.slot_tex[w.slot] : -1);
                o.table = table;
            }
        }
        f.writes.push_back(o);
    }
    // the TEX0 values of the packet the draw start finds (its prims as VU1 memory holds them) -> the level texture, for its kicks
    void stream_textures(uint32_t start) {
        gs.tex_of.clear();
        const VUState& st = W.vu.st;
        const uint8_t* m = st.mem.data();
        if (W.prog == Program::TfragA || W.prog == Program::TfragB) {
            gs.table = 0;
            const uint32_t base = st.xtop & 0x3ff;
            const int lod = W.prog == Program::TfragB ? 2 : tfrag_lod_of(false, start);
            int cls = -1;
            if (lod >= 0 && find_tfrag(m, base, lod, cls)) {
                const TfragEntry& te = A->w.tfrags[static_cast<size_t>(cls)];
                const uint32_t texaddr = r32(te.lods[static_cast<size_t>(lod)].image.data() + 16 * 4 + 12) & 0xffff;
                for (size_t k = 0; k < te.textures.size(); ++k)
                    for (uint32_t j = 0; j < 5; ++j) {
                        const Q4 q = q4(m, base + texaddr + 5 * static_cast<uint32_t>(k) + j);
                        if ((q[2] & 0xff) == 0x06) gs.tex_of.emplace_back(ad_data(q), te.textures[k].texture);
                    }
            }
        } else if (W.prog == Program::ShrubA || W.prog == Program::ShrubB) {
            gs.table = 2;
            const uint32_t base = static_cast<uint32_t>(st.vi[11]) & 0x3ff;
            const auto it = W.shrub_at.find(base);
            const ShrubPacket* p = it != W.shrub_at.end() ? it->second : nullptr;
            if (p != nullptr) {
                const GpuTpl* t = tpl_for(p);
                const uint32_t ntags = static_cast<uint32_t>(p->header[1]);
                for (uint32_t q = 0; t != nullptr && q < t->nad; ++q) {
                    const Q4 v = q4(m, base + 1 + ntags + q);
                    if ((v[2] & 0xff) == 0x06) gs.tex_of.emplace_back(ad_data(v), t->slot_tex[q]);
                }
            }
        } else if (W.prog == Program::TieA || W.prog == Program::TieB) {
            gs.table = 1;
            // (the packet's prims the chain sent, VU1 1 + 5 k: their TEX0s as the walker's tie A draws found them, this frame or before;
            // a texture's TEX0 is where the game placed it, the same for every draw of its class meanwhile)
            // first by the packet itself: the class whose data the vertices' UNPACK (VU1 48) read, the packet there (the class's LOD
            // table + the packet's entry), its prims' textures
            const TiePacket* pk = nullptr;
            const TieClass* tc = nullptr;
            const int ci = cap != nullptr ? class_at(cap->tie_class_ee, W.unpack_src[48]) : -1;
            if (ci >= 0)
                for (const TieClass& c : A->w.ties)
                    if (static_cast<int>(c.index) == ci && c.header.size() >= 12) {
                        tc = &c;
                        const uint32_t off = W.unpack_src[48] - cap->tie_class_ee[static_cast<size_t>(ci)];
                        for (const TiePacket& p2 : c.packets) {
                            const uint32_t base = r32(c.header.data() + 4 * (p2.lod % 3)) + r32(p2.entry.data()) + 16u * p2.entry[8];
                            if (off == base) pk = &p2;
                        }
                    }
            for (uint32_t k = 0; k < 16; ++k)
                for (uint32_t j = 0; j < 5; ++j) {
                    const Q4 q = q4(m, 1 + 5 * k + j);
                    if ((q[2] & 0xff) != 0x06) continue;
                    if (pk != nullptr && k < pk->prims.size()) {
                        const int32_t pi2 = pk->prims[k];
                        int32_t tex = -1;
                        if (pi2 >= 0 && static_cast<size_t>(pi2) < tc->textures.size()) tex = tc->textures[static_cast<size_t>(pi2)].texture;
                        if (tex == 0xff) tex = -1;
                        gs.tex_of.emplace_back(ad_data(q), tex);
                        continue;
                    }
                    const auto it = W.tie_tex.find(ad_data(q) & 0x3fffffffffull);
                    if (it != W.tie_tex.end()) gs.tex_of.emplace_back(ad_data(q), it->second);
                }
        }
    }
    const GpuTpl* last_tie = nullptr;

    // orig: (none) a VU1 program start on the private VU1 (vu1.cpp start_program's double buffer), as the scene takes it
    void on_start(uint32_t start) {
        vu1::Vu1& vu = W.vu;
        vu.top = vu.tops;
        vu.itop = vu.itops;
        vu.dbf = !vu.dbf;
        vu.tops = (vu.base + (vu.dbf ? vu.ofst : 0)) & 0x3ff;
        vu.st.xtop = vu.top;
        if (W.micro_dirty) {  // (the passes upload their program each frame: the same code, known again by its bytes)
            bool known = false;
            for (const Walker::Seen& sn : W.seen)
                if (std::memcmp(sn.micro.data(), vu.micro.data(), vu.micro.size() * 8) == 0) {
                    W.fn = sn.fn;
                    W.prog = sn.prog;
                    known = true;
                    break;
                }
            if (!known) {
                uint64_t hash = 0;
                W.fn = vu1::program_in(vu.micro.data(), nullptr, &hash);
                W.prog = W.fn != nullptr ? program_of(hash) : Program::None;
                if (W.seen.size() >= 8) W.seen.erase(W.seen.begin());
                W.seen.push_back(Walker::Seen{std::vector<uint64_t>(vu.micro.begin(), vu.micro.end()), W.fn, W.prog});
            }
            W.micro_dirty = false;
        }
        const int pi = static_cast<int>(W.prog);
        const size_t runs0 = f.runs.size(), checks0 = f.check.size();
        struct TagRuns {  // (the check: the runs this start made, with its draw start)
            SceneFrame& f;
            size_t r0, c0;
            ~TagRuns() {
                if (f.check.size() > c0)
                    for (size_t i = r0; i < f.runs.size(); ++i) f.runs[i].check = static_cast<uint32_t>(f.check.size() - 1);
            }
        } tag_runs{f, runs0, checks0};
        bool done = false;
        if (!g_run_all) switch (W.prog) {
            case Program::TfragA:
                if (tfrag_lod_of(false, start) >= 0 && tfrag_gpu_enabled()) done = draw_tfrag(start);
                break;
            case Program::ShrubA:
                if (start == 0x063) done = draw_shrub(start);
                break;
            case Program::TieA:
                if (start == 0x000 || start == 0x002) {
                    done = draw_tie(start);
                    if (done) last_tie = static_cast<const GpuTpl*>(f.gdraws.back().tpl);
                }
                break;
            default: break;
            }
        if (done) {
            ++f.draws[pi];
            ++f.draw_starts;
            return;
        }
        if (W.prog == Program::ShrubA || W.prog == Program::ShrubB)
            if (start == 0x011 || start == 0x015) shrub_setup(start);
        const bool draw_start = W.prog != Program::None &&
                                (((W.prog == Program::TfragA || W.prog == Program::TfragB) && tfrag_lod_of(W.prog == Program::TfragB, start) >= 0) ||
                                 ((W.prog == Program::ShrubA || W.prog == Program::ShrubB) && start == 0x063) ||
                                 ((W.prog == Program::TieA || W.prog == Program::TieB) && (start == 0x000 || start == 0x002 || start == 0x012 || start == 0x014)));
        if (draw_start) {
            ++f.unknown[pi];  // (left to the program: its kicks drawn as the replica would)
            stream_textures(start);
            ++f.draw_starts;
        } else if (W.prog != Program::None) {
            ++f.setups;
        }
        gs.draw = true;
        run(start, true);
        gs.open = false;
    }

    // orig: (none) a range's VIF codes (rac1's walk, on the bytes the DMA sent)
    void walk(const CaptureRange& cr) {
        vu1::Vu1& vu = W.vu;
        const uint8_t* p = cr.bytes.data();
        const uint32_t n = static_cast<uint32_t>(cr.bytes.size());
        GsSide direct(f);  // (the DIRECT packets: their register writes; their vertices the replica's)
        size_t sp = 0;     // (the piece the code is in: cr.src)
        for (uint32_t i = 0; i + 4 <= n;) {
            const uint32_t code = r32(p + i);
            i += 4;
            const uint32_t cmd = (code >> 24) & 0x7f, imm = code & 0xffff;
            if (cmd == 0x50 || cmd == 0x51) {
                const uint32_t q = imm == 0 ? 65536 : imm;
                i = (i + 15) & ~15u;
                const uint32_t take = std::min(q * 16, n - std::min(n, i));
                direct.draw = false;
                direct.gif(p + i, take / 16);
                gs.open = false;
                i += q * 16;
                continue;
            }
            const uint32_t nb = vu1::vif_data_bytes(vu, code);
            if (nb != 0 && i + nb > n) break;
            if (cmd == 0x14 || cmd == 0x15) {
                on_start(imm);
                vu.next_pc = imm;
            } else if (cmd == 0x17) {
                on_start(vu.next_pc);
            } else {
                if (cmd == 0x4a) W.micro_dirty = true;
                if (cmd >= 0x60) {  // (the EE address the data came from, per destination qword: the class data's)
                    while (sp + 1 < cr.src.size() && cr.src[sp + 1].first <= i) ++sp;
                    const auto& [po, pa] = sp < cr.src.size() ? cr.src[sp] : std::pair<uint32_t, uint32_t>{0, 0};
                    const uint32_t d = ((imm & 0x3ff) + ((imm & 0x8000) != 0 ? vu.tops : 0)) & 0x3ff;
                    W.unpack_src[d] = pa != 0 && i >= po + 16 ? pa + (i - po - 16) : 0;
                }
                vu1::vif1_command(vu, code, p + i, nullptr);
            }
            i += nb;
        }
    }
};

// ---- the worker ----

struct Worker {
    std::thread th;
    std::mutex m;
    std::condition_variable cv;
    std::deque<std::shared_ptr<WorldFrame>> q;
    bool busy = false, quit = false;
};
Worker* g_worker = nullptr;
std::mutex g_done_m;
std::condition_variable g_done_cv;

struct Totals {
    uint64_t frames = 0, draws[6] = {}, unknown[6] = {}, programs_run[6] = {}, setups = 0, unknown_program = 0, runs = 0, writes = 0, svert = 0, other = 0;
    double ms = 0, ms_max = 0;
};
Totals g_tot;
std::mutex g_tot_m;

void build(WorldFrame& wf) {
    const auto t0 = std::chrono::steady_clock::now();
    SceneFrame& f = wf.scene;
    f.serial = wf.cap->serial;
    const WorldAssets* A = world_assets_for(wf.cap->level);
    if (A == nullptr) return;
    if (g_walker == nullptr || g_walker->level != wf.cap->level) {
        delete g_walker;
        g_walker = new Walker();
        g_walker->vu.st.vf[0].f[3] = 1.0f;  // (vf0 = (0, 0, 0, 1), as the hardware's)
        g_walker->level = wf.cap->level;
    }
    Build b(f, *g_walker);
    b.A = A;
    b.cap = wf.cap.get();
    for (const CaptureRange& cr : wf.cap->ranges) {
        ScenePass sp;
        sp.pass = cr.pass;
        sp.mark = cr.mark;
        sp.run_first = static_cast<uint32_t>(f.runs.size());
        sp.wfirst = static_cast<uint32_t>(f.writes.size());
        b.pass = cr.pass;
        b.gs.open = false;
        b.walk(cr);
        sp.run_count = static_cast<uint32_t>(f.runs.size()) - sp.run_first;
        f.passes.push_back(sp);
    }
    f.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    f.ok = true;
    std::lock_guard<std::mutex> lk(g_tot_m);
    ++g_tot.frames;
    for (int k = 0; k < 6; ++k) {
        g_tot.draws[k] += f.draws[k];
        g_tot.unknown[k] += f.unknown[k];
        g_tot.programs_run[k] += f.programs_run[k];
    }
    g_tot.setups += f.setups;
    g_tot.unknown_program += f.unknown_program;
    g_tot.runs += f.runs.size();
    g_tot.writes += f.writes.size();
    g_tot.svert += f.sverts.size();
    g_tot.other += f.stream_other;
    g_tot.ms += f.ms;
    g_tot.ms_max = std::max(g_tot.ms_max, f.ms);
}

void worker_loop() {
    platform::set_thread_name("rac3-wscene");
    ps2fpu::enter_ee_rounding();  // (the ported programs and the CPU references round as the game's thread)
    Worker& w = *g_worker;
    for (;;) {
        std::shared_ptr<WorldFrame> wf;
        {
            std::unique_lock<std::mutex> lk(w.m);
            w.cv.wait(lk, [&w] { return w.quit || !w.q.empty(); });
            if (w.q.empty()) return;
            wf = std::move(w.q.front());
            w.q.pop_front();
            w.busy = true;
        }
        try {
            build(*wf);
        } catch (...) {
            std::fprintf(stderr, "[mrpw] the scene's build failed\n");
        }
        {
            std::lock_guard<std::mutex> lk(g_done_m);
            wf->done.store(true);
        }
        g_done_cv.notify_all();
        {
            std::lock_guard<std::mutex> lk(w.m);
            w.busy = false;
        }
        w.cv.notify_all();
    }
}

void start_build(std::shared_ptr<WorldFrame> wf) {
    if (g_worker == nullptr) {
        g_worker = new Worker;
        g_worker->th = std::thread(worker_loop);
    }
    {
        std::lock_guard<std::mutex> lk(g_worker->m);
        g_worker->q.push_back(std::move(wf));
    }
    g_worker->cv.notify_all();
}

}  // namespace

void WorldFrame::wait() const {
    std::unique_lock<std::mutex> lk(g_done_m);
    g_done_cv.wait(lk, [this] { return done.load(); });
}

mrp::GpuWords& tpl_words() { return g_tw; }

void scene_sync() {
    if (g_worker == nullptr) return;
    std::unique_lock<std::mutex> lk(g_worker->m);
    g_worker->cv.wait(lk, [] { return g_worker->q.empty() && !g_worker->busy; });
}

namespace {
struct CheckTotals {
    uint64_t frames = 0, frames_count_differ = 0, draws = 0, gpu = 0, run = 0, differ = 0, qwords = 0, qwords_differ = 0, out_of_step = 0;
    uint64_t by_prog[6] = {}, differ_by_prog[6] = {};
    int notes = 0;
} g_ck;
vu1::StartHook g_prev_start;

bool check_start(vu1::Vu1& vu, uint32_t start, uint64_t hash, vu1::ProgramFn fn, const std::function<void(uint32_t)>& kick) {
    const Program pr = program_of(hash);
    const int64_t at = gs::gs_global().vif1_code_at();
    bool in = false;
    if (pr != Program::None && at >= 0 && g_check_target)
        for (const auto& [a, b] : g_check_spans)
            if (static_cast<uint32_t>(at) >= a && static_cast<uint32_t>(at) < b) in = true;
    if (!in) return g_prev_start ? g_prev_start(vu, start, hash, fn, kick) : false;
    CheckDraw d;
    d.prog = pr;
    d.start = start;
    d.prim_first = static_cast<uint32_t>(gs::gs_global().primitives().size());
    const std::function<void(uint32_t)> tap = [&](uint32_t addr) {
        const uint32_t qwc = vu1::gif_packet_qwc(vu.st, addr);
        std::vector<Q4> k(qwc);
        for (uint32_t q = 0; q < qwc; ++q) k[q] = q4(vu.st.mem.data(), addr + q);
        d.kicks.push_back(std::move(k));
        kick(addr);
    };
    bool r = true;
    if (g_prev_start && g_prev_start(vu, start, hash, fn, tap)) r = true;
    else fn(vu.st, start, tap);
    d.prim_end = static_cast<uint32_t>(gs::gs_global().primitives().size());
    if (!d.kicks.empty()) g_check_target->real.push_back(std::move(d));
    return r;
}

// orig: (none) a kicked packet as the GS reads it: per PACKED qword the bits its register takes (RGBA's bytes, STQ's S T Q, XYZF2's
// X Y Z F and ADC, XYZ2's X Y Z, A+D's data and register), the tags whole
void gs_view(const std::vector<Q4>& pk, std::vector<Q4>& out) {
    size_t i = 0;
    while (i < pk.size()) {
        const Q4& t = pk[i];
        out.push_back(t);
        ++i;
        const uint64_t lo = t[0] | static_cast<uint64_t>(t[1]) << 32, hi = t[2] | static_cast<uint64_t>(t[3]) << 32;
        const uint32_t nloop = bits(lo, 0, 15), flg = bits(lo, 58, 2), nreg = bits(lo, 60, 4) == 0 ? 16 : bits(lo, 60, 4);
        const size_t n = flg == 0 ? static_cast<size_t>(nloop) * nreg : flg == 1 ? (static_cast<size_t>(nloop) * nreg + 1) / 2 : nloop;
        for (size_t k = 0; k < n && i < pk.size(); ++k, ++i) {
            Q4 q = pk[i];
            if (flg == 0) {
                switch (bits(hi, static_cast<int>(4 * (k % nreg)), 4)) {
                case 0x1: for (auto& w : q) w &= 0xff; break;
                case 0x2: q[3] = 0; break;
                case 0x4: q = {q[0] & 0xffff, q[1] & 0xffff, (q[2] >> 4) & 0xffffff, ((q[3] >> 4) & 0xff) | (q[3] & 0x8000)}; break;
                case 0x5: q = {q[0] & 0xffff, q[1] & 0xffff, q[2], q[3] & 0x8000}; break;
                case 0xe: q[2] &= 0xff; q[3] = 0; break;
                default: break;
                }
            }
            out.push_back(q);
        }
        if (bits(lo, 15, 1) != 0) break;
    }
    for (; i < pk.size(); ++i) out.push_back(pk[i]);
}

void check_compare(WorldFrame& wf) {
    const std::vector<CheckDraw>& real = wf.cap->real;
    const std::vector<CheckDraw>& mine = wf.scene.check;
    CheckTotals& c = g_ck;
    ++c.frames;
    if (real.size() != mine.size()) {
        ++c.frames_count_differ;
        if (c.notes++ < 20) std::fprintf(stderr, "[mrpw check] frame %llu: %zu real draw starts, the scene %zu\n", static_cast<unsigned long long>(wf.cap->serial), real.size(), mine.size());
    }
    const size_t n = std::min(real.size(), mine.size());
    for (size_t i = 0; i < n; ++i) {
        const CheckDraw &a = real[i], &b = mine[i];
        if (a.prog != b.prog || a.start != b.start) {
            ++c.out_of_step;
            if (c.notes++ < 20)
                std::fprintf(stderr, "[mrpw check] frame %llu draw %zu: real %s %03x, the scene %s %03x\n", static_cast<unsigned long long>(wf.cap->serial), i, program_name(a.prog),
                             a.start, program_name(b.prog), b.start);
            break;
        }
        ++c.draws;
        ++(b.run ? c.run : c.gpu);
        const int pi = static_cast<int>(a.prog);
        ++c.by_prog[pi];
        std::vector<Q4> qa, qb;
        for (const auto& k : a.kicks) gs_view(k, qa);
        for (const auto& k : b.kicks) gs_view(k, qb);
        c.qwords += qa.size();
        uint64_t bad = qa.size() != qb.size() ? 1 : 0;
        for (size_t q = 0; q < std::min(qa.size(), qb.size()); ++q) bad += qa[q] != qb[q] ? 1 : 0;
        if (bad != 0) {
            ++c.differ;
            ++c.differ_by_prog[pi];
            c.qwords_differ += bad;
            if (c.notes++ < 20) {
                size_t q = 0;
                while (q < std::min(qa.size(), qb.size()) && qa[q] == qb[q]) ++q;
                const Q4 x = q < qa.size() ? qa[q] : Q4{}, y = q < qb.size() ? qb[q] : Q4{};
                std::fprintf(stderr, "[mrpw check] frame %llu draw %zu (%s %03x, %s): %zu / %zu qwords, %llu differ; first at %zu: real %08x %08x %08x %08x scene %08x %08x %08x %08x\n",
                             static_cast<unsigned long long>(wf.cap->serial), i, program_name(a.prog), a.start, b.run ? "run" : "asset", qa.size(), qb.size(),
                             static_cast<unsigned long long>(bad), q, x[0], x[1], x[2], x[3], y[0], y[1], y[2], y[3]);
            }
        }
    }
}
}  // namespace

bool scene_install() {
    if (const char* e = std::getenv("RAC3_RENDERER")) g_world_renderer.store(std::strcmp(e, "mrp1") == 0 ? 1 : 0);
    g_vif1_stream_observer = &scene_vif1_stream;
    if (g_check_mode) {
        g_prev_start = vu1::g_start_hook;
        vu1::g_start_hook = &check_start;
        g_world_renderer.store(1);
    }
    g_installed = true;
    std::fprintf(stderr, "[mrpw] the world renderer installed (%s)\n", g_world_renderer.load() != 0 ? "on: RAC3_RENDERER=mrp1" : "off: the batch MRP draws the world");
    return true;
}
bool scene_installed() { return g_installed; }

void scene_report() {
    if (!g_installed) return;
    scene_sync();
    if (g_check_mode) {
        const CheckTotals& c = g_ck;
        std::fprintf(stderr, "[mrpw check] %llu frames (%llu with another count of draw starts, %llu out of step): %llu draw starts compared (%llu drawn from the "
                             "assets, %llu run on their program), %llu qwords: %llu draws differ (%llu qwords); by program: tfrag A %llu/%llu, tfrag B %llu/%llu, tie A "
                             "%llu/%llu, tie B %llu/%llu, shrub A %llu/%llu, shrub B %llu/%llu (differ / compared)\n",
                     static_cast<unsigned long long>(c.frames), static_cast<unsigned long long>(c.frames_count_differ), static_cast<unsigned long long>(c.out_of_step),
                     static_cast<unsigned long long>(c.draws), static_cast<unsigned long long>(c.gpu), static_cast<unsigned long long>(c.run),
                     static_cast<unsigned long long>(c.qwords), static_cast<unsigned long long>(c.differ), static_cast<unsigned long long>(c.qwords_differ),
                     static_cast<unsigned long long>(c.differ_by_prog[0]), static_cast<unsigned long long>(c.by_prog[0]), static_cast<unsigned long long>(c.differ_by_prog[1]),
                     static_cast<unsigned long long>(c.by_prog[1]), static_cast<unsigned long long>(c.differ_by_prog[2]), static_cast<unsigned long long>(c.by_prog[2]),
                     static_cast<unsigned long long>(c.differ_by_prog[3]), static_cast<unsigned long long>(c.by_prog[3]), static_cast<unsigned long long>(c.differ_by_prog[4]),
                     static_cast<unsigned long long>(c.by_prog[4]), static_cast<unsigned long long>(c.differ_by_prog[5]), static_cast<unsigned long long>(c.by_prog[5]));
    }
    std::lock_guard<std::mutex> lk(g_tot_m);
    const Totals& t = g_tot;
    if (t.frames == 0) return;
    std::fprintf(stderr, "[mrpw] scene: %llu frames built (%.2f ms a frame, the longest %.2f); draws by the assets: tfrag A %llu, tie A %llu, shrub A %llu; draw starts "
                         "left to their program: tfrag A %llu, tfrag B %llu, tie A %llu, tie B %llu, shrub A %llu, shrub B %llu; starts run (set-ups included): tfrag A %llu, "
                         "tfrag B %llu, tie A %llu, tie B %llu, shrub A %llu, shrub B %llu; %llu runs, %llu writes, %llu stream vertices a frame; unknown program %llu, other "
                         "primitives %llu\n",
                 static_cast<unsigned long long>(t.frames), t.ms / static_cast<double>(t.frames), t.ms_max, static_cast<unsigned long long>(t.draws[0]),
                 static_cast<unsigned long long>(t.draws[2]), static_cast<unsigned long long>(t.draws[4]), static_cast<unsigned long long>(t.unknown[0]),
                 static_cast<unsigned long long>(t.unknown[1]), static_cast<unsigned long long>(t.unknown[2]), static_cast<unsigned long long>(t.unknown[3]),
                 static_cast<unsigned long long>(t.unknown[4]), static_cast<unsigned long long>(t.unknown[5]), static_cast<unsigned long long>(t.programs_run[0]),
                 static_cast<unsigned long long>(t.programs_run[1]), static_cast<unsigned long long>(t.programs_run[2]), static_cast<unsigned long long>(t.programs_run[3]),
                 static_cast<unsigned long long>(t.programs_run[4]), static_cast<unsigned long long>(t.programs_run[5]), static_cast<unsigned long long>(t.runs / t.frames),
                 static_cast<unsigned long long>(t.writes / t.frames), static_cast<unsigned long long>(t.svert / t.frames), static_cast<unsigned long long>(t.unknown_program),
                 static_cast<unsigned long long>(t.other));
}

}  // namespace rac3::mrpw
