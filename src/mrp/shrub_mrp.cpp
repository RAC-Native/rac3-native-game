// See shrub_mrp.h.
#include <mrp/shrub_mrp.h>
#include <mrp/mrp_asset_check.h>
#include <profiler/host_profiler.h>
#include <mrp/mrp_switches.h>

#include <mrp/mrp_batch.h>
#include <mrp/world_mrp.h>
#include <game/vu/vu_programs.h>
#include <runtime/gs/gs_draw.h>
#include <runtime/gs/gs_emu.h>
#include <runtime/vu/vu1.h>
#include <runtime/vu/vu_native.h>

#include <glad/glad.h>
#ifndef GL_SHADER_STORAGE_BUFFER
#define GL_SHADER_STORAGE_BUFFER 0x90D2  // (GL 4.3; the loader here is 3.3's)
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace rac3::mrps {

namespace {

using mrpw::Op;
using mrpw::OpKind;
using mrpw::ShrubPacket;
using Q4 = std::array<uint32_t, 4>;

constexpr uint32_t kKind = 1;        // the batches' kind (gs_draw.h set_batch_drawer)
constexpr uint32_t kRecWords = 44;   // an instance's record: rows R0 R1 R2 T (16), colours (24, RGBA bytes), the fog's F, padding
constexpr uint32_t kOne = 0x3f800000u;

int g_mode = 1;
uint64_t g_hash_a = 0;
uint64_t g_hash_b = 0;  // (shrub B: RAC3_MRP_ASSET_CHECK's set-ups only)
VuNativeStep g_step_a = nullptr;
vu1::StartHook g_prev;
uint64_t g_every = 5000;

uint32_t w32(const uint8_t* mem, uint32_t qw, int lane) {
    uint32_t v;
    std::memcpy(&v, mem + (((qw & 0x3ff) << 4) + 4 * static_cast<uint32_t>(lane)), 4);
    return v;
}
Q4 q4(const uint8_t* mem, uint32_t qw) {
    Q4 q;
    std::memcpy(q.data(), mem + ((qw & 0x3ff) << 4), 16);
    return q;
}
uint64_t mix(uint64_t h, uint64_t v) {
    h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
    return h * 0x100000001b3ull;
}
uint32_t bits(uint64_t v, int lo, int n) { return static_cast<uint32_t>((v >> lo) & ((1ull << n) - 1)); }

// ---- the VU's arithmetic on the CPU (the ports' helpers, vu_native.h, on the game's thread: toward zero, flushed) ----

// orig: (none) a result's value through the MAC flags (vun::macw without the flags)
uint32_t res(float f) {
    const uint32_t v = vun::u_of(f);
    if (f == 0.0f) return v;
    switch ((v >> 23) & 0xff) {
    case 0: return v & 0x80000000u;
    case 255: return (v & 0x80000000u) | 0x7f7fffffu;
    default: return v;
    }
}
uint32_t mulr(uint32_t a, uint32_t b) { return res(vun::cop(a) * vun::cop(b)); }
uint32_t madd(uint32_t acc, uint32_t a, uint32_t b) { return res(vun::cop(acc) + vun::cop(a) * vun::cop(b)); }
uint32_t divq(uint32_t fs, uint32_t ft) {
    vun::FlagRegs f;
    vun::vdiv(f, fs, ft);
    return vun::u_of(f.q);
}

// ---- templates, plans ----

// A packet's kick program as traced at its set-up start.
struct Trace : ShrubPacket {
    uint64_t used = 0;  // (g_clock's frame it was last set up or drawn in; so the template's and the plan's)
};
// A shrub packet as the draw start reads it: its vertex arrays after the set-up (positions x y z, the slot in w; s t h, the
// colour index | end flag in w) and its kick program (traced at the set-up start).
struct Template {
    std::shared_ptr<const Trace> trace;  // (held: the templates are keyed by its address)
    uint64_t used = 0;
    mrp::OwnedWords words;  // its words in g_words
    uint32_t n = 0, ntags = 0, ntex = 0;
    std::vector<Q4> pos, uv;
    std::vector<uint32_t> kv;  // per kicked vertex: its position's vertex | Q's << 8 | UV's << 16 | colour << 24
    uint32_t g_pos = 0, g_uv = 0, g_kv = 0;  // their words in the templates' buffer
};
// The kick program read as the GS replica reads the kicks, for a template and its texture prims' A+D values.
struct Plan {
    std::shared_ptr<const Template> t;  // (held: the plans are keyed by its address)
    uint64_t used = 0;
    mrp::OwnedWords words;  // its words in g_words
    std::vector<Q4> ad;
    struct Run {
        std::vector<std::pair<uint32_t, uint64_t>> writes;  // the register writes of an instance up to the run's triangles
        uint32_t first = 0, n = 0;                          // its triangles' corners (kicked vertices) in the templates' buffer
        std::vector<uint32_t> corners;
    };
    std::vector<Run> runs;
    std::vector<std::pair<uint32_t, uint64_t>> all_writes;  // an instance's (what the next instance starts from)
    bool ok = false;
    std::string why;
};

// templates and plans (GL: uploaded while drawing); never destroyed: the batches of the last frame give their words back at the exit
mrp::GpuWords& g_words = *new mrp::GpuWords;
std::unordered_map<uint64_t, std::vector<std::shared_ptr<Template>>> g_templates;
std::unordered_map<uint64_t, std::vector<std::shared_ptr<Plan>>> g_plans;
std::unordered_map<uint64_t, std::shared_ptr<Trace>> g_traces;  // by the packet's content before its set-up, and the set-up start
std::map<uint32_t, std::shared_ptr<Trace>> g_trace_at;          // the packet the last set-up start found at a buffer base
mrp::TemplateClock g_clock;

struct Stats {
    uint64_t setups = 0, traces = 0, trace_fail = 0;
    uint64_t draws = 0, batched = 0, instances = 0, segments = 0, multi_run = 0, inst0_differs = 0;
    std::map<std::string, uint64_t> fallback;
    uint64_t templates = 0, plans = 0, dropped = 0;
    // mode 2
    uint64_t checked = 0, kicks = 0, kick_qwords = 0, kick_differ = 0, kick_count_differ = 0;
    uint64_t prims = 0, prim_differ = 0, prim_count_differ = 0;
    uint64_t state_starts_differ = 0;
    uint64_t gs_state_checked = 0, gs_state_differ = 0;  // the GIF / GS register state the batch leaves (gif_state_only)
    std::map<std::string, uint64_t> state_left;  // registers skip_state leaves otherwise than the program (per draw start)
    uint64_t prop_starts = 0, prop_kick_differ = 0, prop_batch_differ = 0, prop_cleared = 0, prop_kicks = 0;
    std::map<std::string, uint64_t> prop_left;
    int notes = 0;
    // mode 3
    uint64_t gpu_vertices = 0, gpu_differ = 0, gpu_frames = 0;
};
Stats g_st;

// orig: (none)
void note(const std::string& s) {
    if (g_st.notes >= 30) return;
    ++g_st.notes;
    std::fprintf(stderr, "[mrp shrub] %s\n", s.c_str());
}

// orig: (none) the packet's content key before its set-up (header, GIF tags, vertex arrays)
uint64_t packet_key(const uint8_t* mem, uint32_t base, const ShrubPacket& p, uint32_t start) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (int l = 0; l < 4; ++l) h = mix(h, static_cast<uint32_t>(p.header[l]));
    for (int32_t t = 0; t < p.header[1]; ++t)
        for (int l = 0; l < 4; ++l) h = mix(h, w32(mem, base + 1 + static_cast<uint32_t>(t), l));
    for (size_t k = 0; k < p.pos.size(); ++k)
        for (int l = 0; l < 4; ++l) h = mix(h, (static_cast<uint64_t>(static_cast<uint16_t>(p.pos[k][static_cast<size_t>(l)])) << 16) | static_cast<uint16_t>(p.uv[k][static_cast<size_t>(l)]));
    return mix(h, start);
}

// orig: (none) a set-up start (0x011 / 0x015): the packet it finds traced once per content (as mrp_world_check.cpp shrub_setup)
void on_setup(const VUState& st, uint32_t start) {
    ++g_st.setups;
    const uint32_t base = (mrpw::kShrubBufferSum - static_cast<uint32_t>(st.vi[11])) & 0x3ff;
    ShrubPacket p;
    if (!mrpw::shrub_packet_at(st.mem.data(), base, p)) {
        g_trace_at[base] = nullptr;
        return;
    }
    const uint64_t key = packet_key(st.mem.data(), base, p, start);
    auto it = g_traces.find(key);
    if (it == g_traces.end()) {
        ++g_st.traces;
        if (!mrpw::shrub_trace(st, start, base, g_step_a, p)) {
            ++g_st.trace_fail;
            note("a packet's trace failed: " + p.kick_note);
        }
        auto t = std::make_shared<Trace>();
        static_cast<ShrubPacket&>(*t) = std::move(p);
        it = g_traces.emplace(key, std::move(t)).first;
        mrpa::check_shrub(st.mem.data(), base, start, *it->second);  // (testing: RAC3_MRP_ASSET_CHECK)
    }
    it->second->used = g_clock.now();
    g_trace_at[base] = it->second;
}

// orig: (none) the template of the packet at `base` the draw start reads (nullptr, `why` set: none)
std::shared_ptr<const Template> template_at(const uint8_t* mem, uint32_t base, const std::shared_ptr<const Trace>& tr, const char*& why) {
    const uint32_t n = static_cast<uint32_t>(tr->header[2]), voff = static_cast<uint32_t>(tr->header[3]);
    uint64_t h = mix(0x84222325cbf29ce4ull, reinterpret_cast<uintptr_t>(tr.get()));
    std::vector<Q4> pos(n), uv(n);
    for (uint32_t k = 0; k < n; ++k) {
        pos[k] = q4(mem, base + voff + k);
        uv[k] = q4(mem, base + voff + n + k);
        for (int l = 0; l < 4; ++l) h = mix(h, (static_cast<uint64_t>(pos[k][static_cast<size_t>(l)]) << 32) | uv[k][static_cast<size_t>(l)]);
    }
    auto& bucket = g_templates[h];
    for (const auto& t : bucket)
        if (t->trace == tr && t->pos == pos && t->uv == uv) {
            t->used = g_clock.now();
            return t;
        }
    auto t = std::make_unique<Template>();
    t->trace = tr;
    t->n = n;
    t->ntags = static_cast<uint32_t>(tr->header[1]);
    t->ntex = static_cast<uint32_t>(tr->header[0]);
    t->pos = std::move(pos);
    t->uv = std::move(uv);
    for (const mrpw::ShrubKickVertex& v : tr->verts) {
        if (v.colour >= 24 || v.pos >= n || v.q >= n || v.uv >= n) {
            why = "a kicked vertex's sources out of range (or a colour based twice)";
            return nullptr;
        }
        t->kv.push_back(v.pos | (static_cast<uint32_t>(v.q) << 8) | (static_cast<uint32_t>(v.uv) << 16) | (static_cast<uint32_t>(v.colour) << 24));
    }
    std::vector<uint32_t> w;
    for (const Q4& q : t->pos) w.insert(w.end(), q.begin(), q.end());
    t->g_pos = t->words.append(g_words, w.data(), w.size());
    w.clear();
    for (const Q4& q : t->uv) w.insert(w.end(), q.begin(), q.end());
    t->g_uv = t->words.append(g_words, w.data(), w.size());
    t->g_kv = t->words.append(g_words, t->kv.data(), t->kv.size());
    ++g_st.templates;
    t->used = g_clock.now();
    bucket.push_back(std::move(t));
    return bucket.back();
}

// orig: (none) the plan: the kick program read as Gs::gif / packed / vertex_kick would read the kicks (the PRIM of the tags
// with PRE, the A+D writes, the vertex queue of triangles, strips and fans), the triangles in runs of one register state
std::shared_ptr<const Plan> plan_for(const std::shared_ptr<const Template>& t, const std::vector<Q4>& ad) {
    uint64_t h = mix(0x1234567ull, reinterpret_cast<uintptr_t>(t.get()));
    for (const Q4& q : ad)
        for (uint32_t w : q) h = mix(h, w);
    auto& bucket = g_plans[h];
    for (const auto& p : bucket)
        if (p->t == t && p->ad == ad) {
            p->used = g_clock.now();
            return p;
        }
    auto pl = std::make_shared<Plan>();
    Plan& P = *pl;
    P.t = t;
    P.ad = ad;
    P.ok = true;
    auto fail = [&](const char* why) {
        if (P.ok) P.why = why;
        P.ok = false;
    };
    const auto& ops = t->trace->ops;
    uint32_t version = 0;
    bool prim_set = false;  // (an instance's vertices start a new primitive: its PRIM set before them, the queue empty)
    std::vector<std::pair<uint32_t, uint64_t>> writes;
    // the values the instance wrote (a write of the value already written changes no state: the strips' tags, PRE with the same PRIM)
    std::map<uint32_t, uint64_t> written;
    auto write = [&](uint32_t reg, uint64_t v) {
        writes.emplace_back(reg, v);
        const auto it = written.find(reg);
        if (it != written.end() && it->second == v) return;
        written[reg] = v;
        ++version;
    };
    uint64_t prim = 0;
    uint32_t run_version = ~0u;
    std::vector<uint32_t> queue;
    for (const Op& o : ops) {
        if (!P.ok) break;
        if (o.kind == OpKind::Tag) {
            const uint64_t lo = o.tag[0];
            if (bits(lo, 58, 2) != 0) fail("a tag not PACKED");
            if (bits(lo, 46, 1) != 0) {
                prim = bits(lo, 47, 11);
                prim_set = true;
                write(0x00, prim);
                queue.clear();
            }
        } else if (o.kind == OpKind::Texture) {
            for (uint32_t r = 0; r < 4; ++r) {
                const size_t at = static_cast<size_t>(o.index) * 4 + r;
                if (at >= ad.size()) {
                    fail("a texture prim out of range");
                    break;
                }
                const Q4& q = ad[at];
                const uint32_t reg = q[2] & 0x7f;
                const uint64_t v = static_cast<uint64_t>(q[0]) | (static_cast<uint64_t>(q[1]) << 32);
                // (registers that make vertices, move the vertex's values or start transfers: not a plain state)
                if (reg <= 0x05 && reg != 0x00) fail("an A+D write of a vertex register");
                if (reg == 0x0a || reg == 0x0c || reg == 0x0d || (reg >= 0x50 && reg <= 0x54) || reg >= 0x60) fail("an A+D write the plan does not take");
                write(reg, v);
                if (reg == 0x00) {
                    prim_set = true;
                    prim = v & 0x7ff;
                    queue.clear();
                }
            }
        } else if (o.kind == OpKind::Vertex) {
            const uint32_t type = prim & 7;
            if (!prim_set) {
                fail("a vertex before the kick sets PRIM");
                break;
            }
            if (type < 3 || type > 5) {
                fail("vertices of a primitive not a triangle, strip or fan");
                break;
            }
            queue.push_back(o.index);
            if (queue.size() < 3) continue;
            if (run_version != version) {
                Plan::Run r;
                r.writes = writes;
                P.runs.push_back(std::move(r));
                run_version = version;
            }
            auto& c = P.runs.back().corners;
            c.insert(c.end(), queue.end() - 3, queue.end());
            if (type == 3) queue.clear();
            else if (type == 4) queue.erase(queue.begin());
            else queue.erase(queue.begin() + 1);
        } else {
            fail("a qword the plan does not know");
        }
    }
    P.all_writes = writes;
    for (Plan::Run& r : P.runs) {
        r.n = static_cast<uint32_t>(r.corners.size());
        r.first = P.words.append(g_words, r.corners.data(), r.corners.size());
    }
    if (P.runs.empty()) fail("no triangles");
    ++g_st.plans;
    pl->used = g_clock.now();
    bucket.push_back(std::move(pl));
    return bucket.back();
}

// ---- the batch ----

struct ShrubBatch : gs::HostBatch {
    std::shared_ptr<const Template> t;
    std::shared_ptr<const Plan> plan;  // (its segments' corners are the plan's words)
    std::shared_ptr<mrp::FrameWords> rec;
    uint32_t rec_off = 0;
    uint32_t verify_base = ~0u;  // (mode 3) its first vertex's slot in the check buffer
};

// a kicked vertex as the program works it out (the CPU's; the vertex shader's the same)
struct KickV {
    uint32_t stq[3];
    uint32_t xyz[3];
};
// orig: (none) the instance's rows (record words 0..15) on a position (T + R0 x + R1 y + R2 z: MULA, MADDA, MADDA, MADD)
void transform(const uint32_t* rec, const Q4& v, uint32_t out[4]) {
    for (int l = 0; l < 4; ++l) {
        uint32_t acc = mulr(rec[12 + l], kOne);
        acc = madd(acc, rec[l], v[0]);
        acc = madd(acc, rec[4 + l], v[1]);
        out[l] = madd(acc, rec[8 + l], v[2]);
    }
}
// orig: (none) kicked vertex `kv` of the template for the instance's record (shrub A, 0x063's vertex loop)
void kick_vertex(const Template& t, uint32_t kv, const uint32_t* rec, KickV& o) {
    const uint32_t k = t.kv[kv];
    uint32_t P[4], W[4];
    transform(rec, t.pos[k & 0xff], P);
    transform(rec, t.pos[(k >> 8) & 0xff], W);
    const uint32_t q = divq(kOne, W[3]);
    const Q4& uv = t.uv[(k >> 16) & 0xff];
    for (int l = 0; l < 3; ++l) {
        o.stq[l] = mulr(uv[static_cast<size_t>(l)], q);
        o.xyz[l] = vun::ftoi(mulr(P[l], q), 16.0f);
    }
}

// The instances of a draw start (the program's records at `block`, 0x1c qwords apart) as the batch's records: rows,
// colours as bytes with the alpha, the fog's F; and per instance the fog's XYZF2 w and the colours as the kick holds them.
struct Inputs {
    uint32_t base = 0, block = 0, count = 0;
    std::shared_ptr<Trace> trace;
    std::shared_ptr<const Template> t;
    std::shared_ptr<const Plan> plan;
    std::vector<uint32_t> rec;  // count x kRecWords
    std::vector<uint32_t> fogw;  // per instance
    std::vector<std::array<Q4, 24>> col;  // per instance (the kick's RGBAQ: x y z the colour, w the alpha)
};
// orig: (none) the draw start's inputs as the program reads them; false (`why`): left to the program
bool read_inputs(const VUState& st, Inputs& in, const char*& why) {
    const uint8_t* mem = st.mem.data();
    in.base = static_cast<uint32_t>(st.vi[11]) & 0x3ff;
    const auto it = g_trace_at.find(in.base);
    in.trace = it != g_trace_at.end() ? it->second : nullptr;
    if (in.trace == nullptr) {
        why = "no traced packet at the base";
        return false;
    }
    in.trace->used = g_clock.now();
    for (int l = 0; l < 4; ++l)
        if (static_cast<int32_t>(w32(mem, in.base, l)) != in.trace->header[l]) {
            why = "the packet's header changed since its set-up";
            return false;
        }
    if (!in.trace->kick_ok) {
        why = "its trace failed";
        return false;
    }
    const uint32_t n = static_cast<uint32_t>(in.trace->header[2]);
    if (static_cast<uint32_t>(static_cast<uint16_t>(st.vi[12])) != n || (w32(mem, in.base, 3) & 0xffff) != (static_cast<uint32_t>(in.trace->header[3]) & 0xffff)) {
        why = "vi12 / the vertex offset not the packet's";
        return false;
    }
    in.block = (0x269u - (w32(mem, 1, 1) & 0xffff)) & 0x3ff;
    in.count = w32(mem, in.block, 0) & 0xffff;
    if (in.count == 0 || in.count > 32 || in.block + 0x1c * in.count + 5 >= 0x400) {
        why = "an instance count out of range";
        return false;
    }
    in.t = template_at(mem, in.base, in.trace, why);
    if (in.t == nullptr) return false;
    std::vector<Q4> ad(4 * in.t->ntex);
    for (uint32_t q = 0; q < ad.size(); ++q) ad[q] = q4(mem, in.base + 1 + in.t->ntags + q);
    in.plan = plan_for(in.t, ad);
    if (!in.plan->ok) {
        why = in.plan->why.c_str();  // (the plan's, kept with it)
        return false;
    }
    // the fog's constants (vf30.z / w: scale / offset, vf29.x / y: floor / ceiling)
    const uint32_t fz = st.vf[30].u[2], fw = st.vf[30].u[3], lo = st.vf[29].u[0], hi = st.vf[29].u[1];
    in.rec.assign(static_cast<size_t>(in.count) * kRecWords, 0);
    in.fogw.resize(in.count);
    in.col.resize(in.count);
    for (uint32_t i = 0; i < in.count; ++i) {
        const uint32_t b = in.block + 0x1c * i;
        uint32_t* r = &in.rec[static_cast<size_t>(i) * kRecWords];
        for (uint32_t k = 0; k < 4; ++k)
            for (int l = 0; l < 4; ++l) r[4 * k + static_cast<uint32_t>(l)] = w32(mem, b + 1 + k, l);
        const uint32_t alpha = w32(mem, b + 5, 3);
        for (uint32_t c = 0; c < 24; ++c) {
            const Q4 q = q4(mem, b + 5 + c);
            in.col[i][c] = {q[0], q[1], q[2], alpha};
            r[16 + c] = (q[0] & 0xff) | ((q[1] & 0xff) << 8) | ((q[2] & 0xff) << 16) | ((alpha & 0xff) << 24);
        }
        // the fog: T.w x vf30.z + vf30.w, MAX vf29.x, MINI vf29.y, FTOI4 (0x06e..0x078)
        uint32_t f = mulr(r[15], fz);
        f = madd(f, fw, kOne);
        f = vun::fmax_u(f, lo);
        f = vun::fmin_u(f, hi);
        f = vun::ftoi(f, 16.0f);
        if ((f >> 15) & 1) {  // (ADC: the instance's vertices draw nothing)
            why = "a fog with the ADC bit";
            return false;
        }
        in.fogw[i] = f;
        r[40] = (f >> 4) & 0xff;
    }
    return true;
}

// orig: (none) the kick of instance `i` as the program sends it (the CPU's): its tags, A+D, STQ RGBAQ XYZF2 per vertex.
// `tail`: only the vertices the GS's state keeps after it worked out (the last two, and the first after the last PRIM: what the
// vertex queue and the vertex in progress hold; the kick read for the state alone, gif_state_only), the others zero
void build_kick(const Inputs& in, uint32_t i, std::vector<Q4>& out, std::vector<uint8_t>* part = nullptr, bool tail = false) {
    out.clear();
    if (part != nullptr) part->clear();
    const Template& t = *in.t;
    const uint32_t* rec = &in.rec[static_cast<size_t>(i) * kRecWords];
    size_t keep_from = 0, keep_first = SIZE_MAX;  // (tail: the ops worked out)
    if (tail) {
        size_t nv = 0;
        const auto& ops = t.trace->ops;
        for (size_t k = ops.size(); k-- > 0;) {
            if (ops[k].kind == OpKind::Vertex) {
                if (nv < 2) keep_from = k;
                ++nv;
                keep_first = k;
            } else if (ops[k].kind == OpKind::Texture || (ops[k].kind == OpKind::Tag && bits(ops[k].tag[0], 46, 1) != 0)) {
                break;  // (the last PRE, or an A+D, which may write PRIM: the queue starts after it)
            }
        }
    }
    size_t at = 0;
    for (const Op& o : t.trace->ops) {
        const size_t k = at++;
        if (o.kind == OpKind::Tag || o.kind == OpKind::Other) {
            Q4 w;
            std::memcpy(w.data(), o.tag, 16);
            out.push_back(w);
            if (part != nullptr) part->push_back(0);
        } else if (o.kind == OpKind::Texture) {
            for (uint32_t r = 0; r < 4; ++r) {
                out.push_back(in.plan->ad[static_cast<size_t>(o.index) * 4 + r]);
                if (part != nullptr) part->push_back(1);
            }
        } else {
            KickV v{};
            if (!tail || k >= keep_from || k == keep_first) kick_vertex(t, o.index, rec, v);
            out.push_back({v.stq[0], v.stq[1], v.stq[2], 0});
            out.push_back(in.col[i][t.kv[o.index] >> 24]);
            out.push_back({v.xyz[0], v.xyz[1], v.xyz[2], in.fogw[i]});
            if (part != nullptr) part->insert(part->end(), {2, 3, 4});
        }
    }
}

bool same_group(const gs::HostBatch::Group& a, const gs::HostBatch::Group& b) {
    const gs::DrawState &x = a.st, &y = b.st;
    if (x.prim != y.prim || x.tex0 != y.tex0 || x.tex1 != y.tex1 || x.clamp != y.clamp || x.alpha != y.alpha || x.test != y.test || x.scissor != y.scissor ||
        x.texa != y.texa || x.fba != y.fba || x.frame != y.frame || x.zbuf != y.zbuf || x.colclamp != y.colclamp || x.pabe != y.pabe || x.fogcol != y.fogcol ||
        x.dthe != y.dthe || x.miptbp1 != y.miptbp1 || x.xyoffset != y.xyoffset)
        return false;
    if (a.tex != b.tex || a.mip_n != b.mip_n || a.flat != b.flat) return false;
    for (int m = 0; m < a.mip_n; ++m)
        if (a.mip_tex0[m] != b.mip_tex0[m] || a.mip_tex[m] != b.mip_tex[m]) return false;
    return true;
}

// orig: (none) (the drawer's clock, at every start) the plans, templates and traces no draw used for a while dropped. Each holds the one it
// was made of, and a batch its plan: nothing dropped is still read. A draw that needs one again makes it again of the same content
void sweep() {
    if (!g_clock.tick()) return;
    const uint64_t oldest = g_clock.oldest();
    g_st.dropped += mrp::drop_unused(g_plans, oldest);
    g_st.dropped += mrp::drop_unused(g_templates, oldest);
    std::erase_if(g_traces, [oldest](const auto& t) { return t.second->used < oldest; });
}

// orig: (none) the batch of a draw start: its groups (the drawing state of each run, instance 0's and the others'), its
// segments in the kicks' order; false (`why`): a state the batch does not draw
bool make_batch(gs::Gs& gs, const Inputs& in, ShrubBatch& b, const char*& why, bool records = true) {
    b.kind = kKind;
    b.t = in.t;
    b.plan = in.plan;
    const Plan& P = *in.plan;
    const size_t R = P.runs.size();
    uint64_t regs0[0x80], regs1[0x80];
    std::memcpy(regs0, gs.regs(), sizeof regs0);
    std::memcpy(regs1, regs0, sizeof regs1);
    for (const auto& [r, v] : P.all_writes) regs1[r & 0x7f] = v;
    std::vector<uint32_t> g0(R), g1(R);
    for (int pass = 0; pass < 2; ++pass)
        for (size_t r = 0; r < R; ++r) {
            uint64_t regs[0x80];
            std::memcpy(regs, pass == 0 ? regs0 : regs1, sizeof regs);
            for (const auto& [reg, v] : P.runs[r].writes) regs[reg & 0x7f] = v;
            gs::HostBatch::Group g;
            if (!gs.host_group(regs, g)) {
                why = "FST";
                return false;
            }
            // (the states the drawing cannot batch: the destination alpha test, the frame sampled)
            if (bits(g.st.test, 14, 1) != 0) {
                why = "DATE";
                return false;
            }
            if (bits(g.st.prim, 4, 1) != 0 && bits(g.st.tex0, 0, 14) == bits(g.st.frame, 0, 9) * 32) {
                why = "the frame sampled";
                return false;
            }
            uint32_t gi = static_cast<uint32_t>(b.groups.size());
            for (uint32_t k = 0; k < b.groups.size(); ++k)
                if (same_group(b.groups[k], g)) gi = k;
            if (gi == b.groups.size()) b.groups.push_back(std::move(g));
            (pass == 0 ? g0 : g1)[r] = gi;
        }
    if (g0 != g1) ++g_st.inst0_differs;
    if (R > 1) ++g_st.multi_run;
    // the segments: instance after instance, run after run; one run: the instances drawn together (instance 0 apart when its state is another)
    if (R == 1) {
        if (g0[0] == g1[0]) {
            b.segs.push_back({g0[0], 0, in.count, P.runs[0].first, P.runs[0].n});
        } else {
            b.segs.push_back({g0[0], 0, 1, P.runs[0].first, P.runs[0].n});
            if (in.count > 1) b.segs.push_back({g1[0], 1, in.count - 1, P.runs[0].first, P.runs[0].n});
        }
    } else {
        for (uint32_t i = 0; i < in.count; ++i)
            for (size_t r = 0; r < R; ++r) b.segs.push_back({(i == 0 ? g0 : g1)[r], i, 1, P.runs[r].first, P.runs[r].n});
    }
    if (!records) return true;
    b.rec = mrp::frame_words();
    b.rec_off = static_cast<uint32_t>(b.rec->words.size());
    b.rec->words.insert(b.rec->words.end(), in.rec.begin(), in.rec.end());
    return true;
}

// orig: (none) the replica's primitives of the batch (as Gs::vertex_kick makes them of the kicks): the CPU expansion
void expand(const Inputs& in, const ShrubBatch& b, std::vector<gs::Primitive>& out) {
    const Template& t = *in.t;
    for (const auto& sg : b.segs) {
        const gs::HostBatch::Group& g = b.groups[sg.group];
        for (uint32_t i = sg.a; i < sg.a + sg.b; ++i) {
            const uint32_t* rec = &in.rec[static_cast<size_t>(i) * kRecWords];
            const float ox = static_cast<float>(bits(g.st.xyoffset, 0, 16)), oy = static_cast<float>(bits(g.st.xyoffset, 32, 16));
            for (uint32_t c = 0; c + 2 < sg.d; c += 3) {
                gs::Primitive p;
                p.type = 3;
                p.st = g.st;
                p.vu = true;
                for (uint32_t k = 0; k < 3; ++k) {
                    const uint32_t kv = g_words.data()[sg.c + c + k];
                    KickV v;
                    kick_vertex(t, kv, rec, v);
                    const Q4& col = in.col[i][t.kv[kv] >> 24];
                    gs::Vertex x;
                    x.x = (static_cast<float>(v.xyz[0] & 0xffff) - ox) / 16.0f;
                    x.y = (static_cast<float>(v.xyz[1] & 0xffff) - oy) / 16.0f;
                    x.z = (v.xyz[2] >> 4) & 0xffffff;
                    x.fog = static_cast<uint8_t>((in.fogw[i] >> 4) & 0xff);
                    x.r = static_cast<uint8_t>(col[0] & 0xff);
                    x.g = static_cast<uint8_t>(col[1] & 0xff);
                    x.b = static_cast<uint8_t>(col[2] & 0xff);
                    x.a = static_cast<uint8_t>(col[3] & 0xff);
                    x.s = vun::f_of(v.stq[0]);
                    x.t = vun::f_of(v.stq[1]);
                    x.q = vun::f_of(v.stq[2]);
                    p.v.push_back(x);
                }
                if (g.flat)
                    for (gs::Vertex& w : p.v) {
                        w.r = p.v.back().r;
                        w.g = p.v.back().g;
                        w.b = p.v.back().b;
                        w.a = p.v.back().a;
                    }
                p.tex = g.tex;
                p.mip_n = g.mip_n;  // (all the levels, as vertex_kick reads them)
                for (int m = 0; m < g.mip_n; ++m) {
                    p.mip_tex0[m] = g.mip_tex0[m];
                    p.mip_tex[m] = g.mip_tex[m];
                }
                out.push_back(std::move(p));
            }
        }
    }
}

// ---- the VU1 state the draw start leaves ----

// orig: (none) what the draw start (0x063..) leaves that later starts read, by hand (shown by mode 2: what it leaves
// otherwise is never read before it is written): mem[1].y, the instance buffer it read (0x068's ISW); vf17, the output
// buffers' bases, rotated once per instance (MR32 at 0x0fb); vf28.x, the kick offset, vf28.y after the first instance; the
// pipeline's loads of the record after the last (vf18..21, vf22.w).
void skip_state(VUState& st, const Inputs& in) {
    uint32_t* m1 = reinterpret_cast<uint32_t*>(&st.mem[1 * 16]);
    m1[1] = static_cast<uint16_t>(in.block);
    for (uint32_t i = 0; i < in.count % 4; ++i) {
        const VUVector o = st.vf[17];
        st.vf[17].u[0] = o.u[1];
        st.vf[17].u[1] = o.u[2];
        st.vf[17].u[2] = o.u[3];
        st.vf[17].u[3] = o.u[0];
    }
    st.vf[28].u[0] = res(vun::cop(st.vf[0].u[0]) + vun::cop(st.vf[28].u[1]));
    const uint32_t r = in.block + 0x1c * in.count;
    for (int k = 0; k < 4; ++k)
        for (int l = 0; l < 4; ++l) st.vf[18 + k].u[l] = w32(st.mem.data(), r + 1 + static_cast<uint32_t>(k), l);
    st.vf[22].u[3] = w32(st.mem.data(), r + 5, 3);
}

// orig: (none) the registers and memory two VU states differ in (names), the memory in `out` (qword ranges) apart
void state_diff(const VUState& a, const VUState& b, const std::vector<std::pair<uint32_t, uint32_t>>& out, std::vector<std::string>& d) {
    char nm[32];
    for (int i = 0; i < 16; ++i)
        if (a.vi[static_cast<size_t>(i)] != b.vi[static_cast<size_t>(i)]) {
            std::snprintf(nm, sizeof nm, "vi%d", i);
            d.push_back(nm);
        }
    for (int i = 0; i < 32; ++i)
        for (int l = 0; l < 4; ++l)
            if (a.vf[static_cast<size_t>(i)].u[l] != b.vf[static_cast<size_t>(i)].u[l]) {
                std::snprintf(nm, sizeof nm, "vf%d.%c", i, "xyzw"[l]);
                d.push_back(nm);
            }
    for (int l = 0; l < 4; ++l)
        if (a.acc.u[l] != b.acc.u[l]) {
            std::snprintf(nm, sizeof nm, "acc.%c", "xyzw"[l]);
            d.push_back(nm);
        }
    if (vun::u_of(a.q) != vun::u_of(b.q)) d.push_back("q");
    if (vun::u_of(a.i) != vun::u_of(b.i)) d.push_back("i");
    if (vun::u_of(a.p) != vun::u_of(b.p)) d.push_back("p");
    if (vun::u_of(a.r) != vun::u_of(b.r)) d.push_back("r");
    if (a.macflag != b.macflag || a.mac_visible != b.mac_visible) d.push_back("mac");
    if (a.statusflag != b.statusflag || a.status_visible != b.status_visible) d.push_back("status");
    if (a.clipflag != b.clipflag || a.clip_visible != b.clip_visible) d.push_back("clip");
    bool mo = false, mm = false;
    for (uint32_t q = 0; q < 0x400; ++q) {
        if (std::memcmp(&a.mem[q * 16], &b.mem[q * 16], 16) == 0) continue;
        bool in_out = false;
        for (const auto& [lo, n] : out) in_out = in_out || ((q - lo) & 0x3ff) < n;
        if (in_out) mo = true;
        else {
            if (!mm) {
                std::snprintf(nm, sizeof nm, "mem %03x", q);
                d.push_back(nm);
            }
            mm = true;
        }
    }
    if (mo) d.push_back("mem (the kicks' packets)");
}

using Kicks = std::vector<std::vector<Q4>>;
// orig: (none) a program start run with its kicks captured (and handed on to `kick` when set)
void run_start(VUState& st, uint32_t start, vu1::ProgramFn fn, const std::function<void(uint32_t)>* kick, Kicks& kicks,
               std::vector<std::pair<uint32_t, uint32_t>>* ranges = nullptr) {
    st.xgkick_hook = nullptr;
    fn(st, start, [&](uint32_t addr) {
        const uint32_t qwc = vu1::gif_packet_qwc(st, addr);
        std::vector<Q4> pk(qwc);
        for (uint32_t q = 0; q < qwc; ++q) pk[q] = q4(st.mem.data(), addr + q);
        kicks.push_back(std::move(pk));
        if (ranges != nullptr) ranges->emplace_back(addr & 0x3ff, qwc);
        if (kick != nullptr) (*kick)(addr);
    });
}

// orig: (none) two kicks as the GS reads them (the PACKED registers' bits it takes; the rest whole): equal?
bool same_for_gs(const std::vector<Q4>& a, const std::vector<Q4>& b) {
    if (a.size() != b.size()) return false;
    size_t i = 0;
    while (i < a.size()) {
        // (the tag: NLOOP, EOP, PRE, PRIM, FLG, NREG and the NREG registers; the bits between and the registers past NREG unread)
        const uint64_t lo = static_cast<uint64_t>(a[i][0]) | static_cast<uint64_t>(a[i][1]) << 32;
        const uint64_t hi = static_cast<uint64_t>(a[i][2]) | static_cast<uint64_t>(a[i][3]) << 32;
        const uint64_t lo2 = static_cast<uint64_t>(b[i][0]) | static_cast<uint64_t>(b[i][1]) << 32;
        const uint64_t hi2 = static_cast<uint64_t>(b[i][2]) | static_cast<uint64_t>(b[i][3]) << 32;
        const uint32_t nreg0 = ((lo >> 60) & 0xf) == 0 ? 16 : (lo >> 60) & 0xf;
        const uint64_t hmask = nreg0 == 16 ? ~0ull : (1ull << (4 * nreg0)) - 1;
        if (((lo ^ lo2) & 0xffffc0000000ffffull) != 0 || ((hi ^ hi2) & hmask) != 0) return false;
        ++i;
        const uint32_t nloop = lo & 0x7fff, flg = (lo >> 58) & 3, nreg = nreg0;
        const uint32_t n = flg == 0 ? nloop * nreg : flg == 1 ? (nloop * nreg + 1) / 2 : nloop;
        for (uint32_t k = 0; k < n && i < a.size(); ++k, ++i) {
            const Q4 &x = a[i], &y = b[i];
            if (flg != 0) {
                if (x != y) return false;
                continue;
            }
            const uint32_t reg = static_cast<uint32_t>(hi >> (4 * (k % nreg))) & 0xf;
            bool eq;
            if (reg == 0x2) eq = x[0] == y[0] && x[1] == y[1] && x[2] == y[2];
            else if (reg == 0x1) eq = ((x[0] ^ y[0]) & 0xff) == 0 && ((x[1] ^ y[1]) & 0xff) == 0 && ((x[2] ^ y[2]) & 0xff) == 0 && ((x[3] ^ y[3]) & 0xff) == 0;
            else if (reg == 0x4 || reg == 0xc) eq = ((x[0] ^ y[0]) & 0xffff) == 0 && ((x[1] ^ y[1]) & 0xffff) == 0 && ((x[2] ^ y[2]) & 0xffffff0) == 0 && ((x[3] ^ y[3]) & 0x8ff0) == 0;
            else if (reg == 0xe) eq = x[0] == y[0] && x[1] == y[1] && (x[2] & 0xff) == (y[2] & 0xff);
            else if (reg == 0xf) eq = true;
            else eq = x == y;
            if (!eq) return false;
        }
        if (((lo >> 15) & 1) != 0) break;
    }
    return true;
}

// The check (mode 2): the state mode 1 would leave, followed through the later starts while it differs from the real one.
struct Prop {
    bool on = false;
    std::unique_ptr<VUState> alt, sync;  // the state mode 1 would have; the real one when they were last compared
    std::unique_ptr<VUState> before, real_before;  // (testing) the two at the start being followed
} g_prop;

// orig: (none) (mode 2) the later start on both states: the VIF's writes since the last compare taken into the other state too
// (the memory the real state's VIF wrote), the start run on it, the kicks compared, the states compared after
void prop_start(uint32_t start, uint64_t hash, vu1::ProgramFn fn, const Kicks& real_kicks) {
    ++g_st.prop_starts;
    VUState& alt = *g_prop.alt;
    Kicks ak;
    run_start(alt, start, fn, nullptr, ak);
    (void)0;
    g_st.prop_kicks += real_kicks.size();
    bool same = ak.size() == real_kicks.size();
    for (size_t k = 0; same && k < ak.size(); ++k) same = same_for_gs(ak[k], real_kicks[k]);
    if (!same) {
        ++g_st.prop_kick_differ;
        char buf[160];
        std::snprintf(buf, sizeof buf, "a later start (%03x) kicks otherwise from the state the batches leave: %zu kicks, %zu", start, ak.size(), real_kicks.size());
        note(buf);
        // (testing) which difference it reads: each put back alone (the real state's), the start run again
        static int culprits = 0;
        if (culprits++ < 6) {
            std::string fix;
            auto try_fix = [&](const char* what, auto&& put) {
                auto t = std::make_unique<VUState>(*g_prop.before);
                put(*t);
                Kicks tk;
                run_start(*t, start, fn, nullptr, tk);
                bool ok = tk.size() == real_kicks.size();
                for (size_t k = 0; ok && k < tk.size(); ++k) ok = same_for_gs(tk[k], real_kicks[k]);
                if (ok) fix += std::string(" ") + what;
            };
            const VUState& r = *g_prop.real_before;
            const VUState& b = *g_prop.before;
            char nm[32];
            for (int i = 0; i < 16; ++i)
                if (b.vi[static_cast<size_t>(i)] != r.vi[static_cast<size_t>(i)]) {
                    std::snprintf(nm, sizeof nm, "vi%d", i);
                    try_fix(nm, [&](VUState& t) { t.vi[static_cast<size_t>(i)] = r.vi[static_cast<size_t>(i)]; });
                }
            for (int i = 0; i < 32; ++i)
                if (std::memcmp(&b.vf[static_cast<size_t>(i)], &r.vf[static_cast<size_t>(i)], 16) != 0) {
                    std::snprintf(nm, sizeof nm, "vf%d", i);
                    try_fix(nm, [&](VUState& t) { t.vf[static_cast<size_t>(i)] = r.vf[static_cast<size_t>(i)]; });
                }
            try_fix("acc", [&](VUState& t) { t.acc = r.acc; });
            try_fix("q", [&](VUState& t) { t.q = r.q; });
            try_fix("flags", [&](VUState& t) {
                t.macflag = r.macflag, t.statusflag = r.statusflag, t.clipflag = r.clipflag;
                t.mac_visible = r.mac_visible, t.status_visible = r.status_visible, t.clip_visible = r.clip_visible;
            });
            for (uint32_t q = 0; q < 0x400; ++q)
                if (std::memcmp(&b.mem[q * 16], &r.mem[q * 16], 16) != 0) {
                    std::snprintf(nm, sizeof nm, "mem%03x", q);
                    try_fix(nm, [&](VUState& t) { std::memcpy(&t.mem[q * 16], &r.mem[q * 16], 16); });
                }
            note("  put back alone, these make its kicks the program's:" + (fix.empty() ? std::string(" none") : fix));
            // the first differing qword of the kicks, the program's and the hash's name
            int n = 0;
            const Vu1Program* progs = vu1_programs(n);
            const char* name = "?";
            for (int i = 0; i < n; ++i)
                if (progs[i].hash == hash) name = progs[i].name;
            note(std::string("  the program: ") + name);
            bool shown = false;
            for (size_t k = 0; !shown && k < ak.size() && k < real_kicks.size(); ++k)
                for (size_t q = 0; !shown && q < ak[k].size() && q < real_kicks[k].size(); ++q)
                    if (ak[k][q] != real_kicks[k][q]) {
                        char b2[400];
                        std::snprintf(b2, sizeof b2, "  kick %zu (of %zu qwords, tag %08x %08x %08x %08x) qword %zu: %08x %08x %08x %08x, the program's %08x %08x %08x %08x", k, ak[k].size(),
                                      ak[k][0][0], ak[k][0][1], ak[k][0][2], ak[k][0][3], q, ak[k][q][0], ak[k][q][1], ak[k][q][2], ak[k][q][3], real_kicks[k][q][0],
                                      real_kicks[k][q][1], real_kicks[k][q][2], real_kicks[k][q][3]);
                        note(b2);
                        shown = true;
                    }
        }
    }
}

// orig: (none) (mode 2) before a start runs: the VIF's writes into the real state since the last compare copied to the other
void prop_merge(const VUState& real) {
    VUState& alt = *g_prop.alt;
    const VUState& sync = *g_prop.sync;
    for (uint32_t q = 0; q < 0x400; ++q)
        if (std::memcmp(&real.mem[q * 16], &sync.mem[q * 16], 16) != 0) std::memcpy(&alt.mem[q * 16], &real.mem[q * 16], 16);
    alt.xtop = real.xtop;
}

// orig: (none) (mode 2) after a start: the two states compared; the following stops when they are the same
void prop_after(const VUState& real) {
    std::vector<std::string> d;
    state_diff(*g_prop.alt, real, {}, d);
    if (d.empty()) {
        g_prop.on = false;
        ++g_st.prop_cleared;
        return;
    }
    for (const std::string& s : d) ++g_st.prop_left[s];
    *g_prop.sync = real;
}

void report();

// orig: (none) (mode 2) a draw start checked: the program runs (its kicks to the GS), the batch made of the same inputs is compared
bool check_draw(vu1::Vu1& vu, uint32_t start, vu1::ProgramFn fn, const std::function<void(uint32_t)>& kick, const Inputs& in, bool inputs_ok) {
    gs::Gs& gs = gs::gs_global();
    const auto pre = std::make_unique<VUState>(vu.st);
    ShrubBatch b;
    const char* why = "";
    const bool batch_ok = inputs_ok && make_batch(gs, in, b, why, false);
    if (inputs_ok && !batch_ok) ++g_st.fallback[why];
    // the state mode 1 would have had: its own inputs (the batch it would draw) and its state after
    if (g_prop.on) {
        prop_merge(vu.st);
        if (batch_ok) {
            Inputs ai;
            const char* awhy = "";
            if (!read_inputs(*g_prop.alt, ai, awhy) || ai.t != in.t || ai.plan != in.plan || ai.rec != in.rec || ai.fogw != in.fogw) {
                ++g_st.prop_batch_differ;
                note("a draw start's batch, from the state the batches leave, is another");
            } else {
                skip_state(*g_prop.alt, ai);
            }
        } else {  // (a start mode 1 leaves to the program: the program on the other state too)
            Kicks ak;
            run_start(*g_prop.alt, start, fn, nullptr, ak);
        }
    }
    const size_t n0 = gs.primitives().size();
    const gs::Gs::RegState gs_before = gs.reg_state();
    Kicks kicks;
    std::vector<std::pair<uint32_t, uint32_t>> ranges;
    run_start(vu.st, start, fn, &kick, kicks, &ranges);
    const size_t n1 = gs.primitives().size();
    if (batch_ok) {  // the GS's state the batch leaves (the last instance's kick read for its writes) against the kicks'
        const gs::Gs::RegState real = gs.reg_state();
        gs.set_reg_state(gs_before);
        std::vector<Q4> pk;
        build_kick(in, in.count - 1, pk, nullptr, true);
        gs.gif_state_only(reinterpret_cast<const uint8_t*>(pk.data()), static_cast<uint32_t>(pk.size()));
        const gs::Gs::RegState mine = gs.reg_state();
        gs.set_reg_state(real);
        auto same_v = [](const gs::Vertex& a, const gs::Vertex& b) {
            return std::memcmp(&a.x, &b.x, 4) == 0 && std::memcmp(&a.y, &b.y, 4) == 0 && a.z == b.z && a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a &&
                   std::memcmp(&a.q, &b.q, 4) == 0 && std::memcmp(&a.s, &b.s, 4) == 0 && std::memcmp(&a.t, &b.t, 4) == 0 && std::memcmp(&a.u, &b.u, 4) == 0 &&
                   std::memcmp(&a.v, &b.v, 4) == 0 && a.fog == b.fog;
        };
        bool same = std::memcmp(mine.regs, real.regs, sizeof real.regs) == 0 && same_v(mine.cur, real.cur) && mine.queue.size() == real.queue.size() &&
                    mine.tag_left == real.tag_left && mine.tag_flg == real.tag_flg && mine.tag_nreg == real.tag_nreg && mine.tag_reg == real.tag_reg &&
                    mine.tag_regs == real.tag_regs;
        for (size_t q = 0; same && q < real.queue.size(); ++q) same = same_v(mine.queue[q], real.queue[q]);
        ++g_st.gs_state_checked;
        if (!same) {
            ++g_st.gs_state_differ;
            note("the GS's state after a batch is not the kicks'");
        }
    }
    if (!batch_ok) {
        if (g_prop.on) prop_after(vu.st);
        return true;
    }
    ++g_st.checked;
    // the kicks: the CPU's, qword by qword (STQ's w apart: the program's stale vf06.w / vf13.w, which the GS does not read)
    if (kicks.size() != in.count) {
        ++g_st.kick_count_differ;
        char buf[120];
        std::snprintf(buf, sizeof buf, "draw start base %03x: %zu kicks for %u instances", in.base, kicks.size(), in.count);
        note(buf);
    }
    std::vector<Q4> mine;
    std::vector<uint8_t> part;
    for (uint32_t i = 0; i < in.count && i < kicks.size(); ++i) {
        ++g_st.kicks;
        build_kick(in, i, mine, &part);
        bool same = mine.size() == kicks[i].size();
        for (size_t q = 0; same && q < mine.size(); ++q) {
            ++g_st.kick_qwords;
            const int lanes = part[q] == 2 ? 3 : 4;
            for (int l = 0; l < lanes; ++l) same = same && mine[q][static_cast<size_t>(l)] == kicks[i][q][static_cast<size_t>(l)];
            if (!same) {
                char buf[240];
                std::snprintf(buf, sizeof buf, "draw start base %03x instance %u: kick qword %zu (part %d) %08x %08x %08x %08x, the program's %08x %08x %08x %08x", in.base, i, q,
                              part[q], mine[q][0], mine[q][1], mine[q][2], mine[q][3], kicks[i][q][0], kicks[i][q][1], kicks[i][q][2], kicks[i][q][3]);
                note(buf);
            }
        }
        if (mine.size() != kicks[i].size()) note("a kick of another size");
        if (!same) ++g_st.kick_differ;
    }
    // the triangles: the batch's (the CPU expansion) against the replica's primitives of the kicks
    std::vector<gs::Primitive> want;
    expand(in, b, want);
    g_st.prims += want.size();
    if (want.size() != n1 - n0) {
        ++g_st.prim_count_differ;
        char buf[120];
        std::snprintf(buf, sizeof buf, "draw start base %03x: %zu triangles, the replica %zu", in.base, want.size(), n1 - n0);
        note(buf);
    }
    for (size_t i = 0; i < want.size() && n0 + i < n1; ++i) {
        const gs::Primitive& w = want[i];
        const gs::Primitive& g = gs.primitives()[n0 + i];
        gs::HostBatch::Group gw, gg;
        gw.st = w.st;
        gg.st = g.st;
        bool same = g.type == 3 && same_group(gw, gg) && w.tex == g.tex && w.mip_lo == g.mip_lo && w.mip_n == g.mip_n && g.vu && g.v.size() == 3;
        for (int m = 0; same && m < w.mip_n; ++m) same = w.mip_tex0[m] == g.mip_tex0[m] && w.mip_tex[m] == g.mip_tex[m];
        for (size_t k = 0; same && k < 3; ++k) {
            const gs::Vertex &a = w.v[k], &c = g.v[k];
            same = vun::u_of(a.x) == vun::u_of(c.x) && vun::u_of(a.y) == vun::u_of(c.y) && a.z == c.z && a.r == c.r && a.g == c.g && a.b == c.b && a.a == c.a &&
                   vun::u_of(a.s) == vun::u_of(c.s) && vun::u_of(a.t) == vun::u_of(c.t) && vun::u_of(a.q) == vun::u_of(c.q) && a.fog == c.fog;
        }
        if (!same) {
            ++g_st.prim_differ;
            char buf[200];
            std::snprintf(buf, sizeof buf, "draw start base %03x: triangle %zu differs (the replica's at %.2f %.2f, the batch's %.2f %.2f)", in.base, i, g.v.empty() ? 0.0 : g.v[0].x,
                          g.v.empty() ? 0.0 : g.v[0].y, w.v[0].x, w.v[0].y);
            note(buf);
        }
    }
    // the VU1 state: skip_state's against the program's
    skip_state(*pre, in);
    std::vector<std::string> d;
    state_diff(*pre, vu.st, ranges, d);
    if (!d.empty()) {
        ++g_st.state_starts_differ;
        for (const std::string& s : d) ++g_st.state_left[s];
        if (!g_prop.on) {  // (followed from here)
            g_prop.on = true;
            g_prop.alt = std::make_unique<VUState>(*pre);
            g_prop.sync = std::make_unique<VUState>(vu.st);
        }
    }
    if (g_prop.on) prop_after(vu.st);
    if (g_every != 0 && g_st.checked % g_every == 0) report();
    return true;
}

// ---- the drawing ----

const char* kVsHead = R"(#version 430 core
layout(std430, binding = 0) readonly buffer MrpTemplates { uint tw[]; };
layout(std430, binding = 1) readonly buffer MrpRecords { uint rw[]; };
layout(std430, binding = 2) writeonly buffer MrpVerify { uint vw[]; };
uniform int uPos, uUv, uKv, uRec;
uniform int uFlat;           // the group's triangles flat (PRIM IIP 0): the last corner's colour
uniform int uVerify, uVbase, uFirst, uCount;
uniform vec2 uOff;
uniform uint uLaunder;
uniform float uByte[256];
uniform int uDepthMode;
uniform vec4 uDepthAB;
uniform vec4 uTexWH;
uniform vec2 uFb;
uniform int uRt;
uniform float uScaleX;
out vec4 vColor;
out vec3 vTex;
out float vFog;
flat out vec4 vClamp;
invariant gl_Position;  // (the replica's vertex shader's too: the same position from the same values in both programs)
)";
const char* kVsMain = R"(
// the instance's rows (record words 0..15: R0 R1 R2 T) on vertex `v`'s position (0x07a..0x07d: MULA, MADDA, MADDA, MADD)
void xform(int rec, uint v, out uint o[4]) {
    int a = uPos + int(v) * 4;
    uint x = tw[a], y = tw[a + 1], z = tw[a + 2];
    for (int l = 0; l < 4; ++l) {
        uint acc = vu_mulr(rw[rec + 12 + l], 0x3f800000u);
        acc = vu_madd(acc, rw[rec + l], x);
        acc = vu_madd(acc, rw[rec + 4 + l], y);
        o[l] = vu_madd(acc, rw[rec + 8 + l], z);
    }
}
void main() {
    uint k = tw[uKv + int(tw[gl_VertexID])];
    int rec = uRec + gl_InstanceID * 44;
    uint P[4], W[4];
    xform(rec, k & 0xffu, P);
    xform(rec, (k >> 8) & 0xffu, W);
    uint q = floatBitsToUint(vu_div(0x3f800000u, W[3]));
    int u = uUv + int((k >> 16) & 0xffu) * 4;
    uint s = vu_mulr(tw[u], q), t = vu_mulr(tw[u + 1], q), h = vu_mulr(tw[u + 2], q);
    uint X = vu_ftoi4(vu_mulr(P[0], q)), Y = vu_ftoi4(vu_mulr(P[1], q)), Z = vu_ftoi4(vu_mulr(P[2], q));
    int c0 = uFirst + (gl_VertexID - uFirst) / 3 * 3;  // (the triangle's first corner)
    uint c = rw[rec + 16 + int((uFlat != 0 ? tw[uKv + int(tw[c0 + 2])] : k) >> 24)];
    uint f = rw[rec + 40];
    // the replica's vertex of the kick (Gs::packed, vertex_kick: the XYOFFSET off; gs_draw.cpp mk)
    precise float x = (float(X & 0xffffu) - uOff.x) / 16.0;
    precise float y = (float(Y & 0xffffu) - uOff.y) / 16.0;
    uint z24 = (Z >> 4) & 0xffffffu;
    float qq = uintBitsToFloat(h);
    if (qq == 0.0) qq = 1.0;
    vColor = vec4(uByte[c & 0xffu], uByte[(c >> 8) & 0xffu], uByte[(c >> 16) & 0xffu], uByte[c >> 24]);
    precise float ss = uintBitsToFloat(s) * uTexWH.x / uTexWH.z, tt = uintBitsToFloat(t) * uTexWH.y / uTexWH.w;
    vTex = vec3(ss, tt, qq);
    vFog = float(f);
    vClamp = vec4(1.0, 1.0, float(uLaunder), float(uLaunder));
    // the window depth (gs_draw.cpp mk: in double, then a float toward zero, the drawing thread's rounding)
    float d = 0.5;
    if (uDepthMode == 2) d = vu_rt_depth(uDepthAB.x, z24);
    else if (uDepthMode != 0) d = clamp((uDepthAB.x + uDepthAB.y) + (uDepthAB.z + uDepthAB.w) * float(z24), 0.0, 1.0);  // (a DepthMap: no caller gives one)
    if (uVerify != 0) {
        int o = (uVbase + gl_InstanceID * uCount + (gl_VertexID - uFirst)) * 15;
        vw[o] = floatBitsToUint(x);
        vw[o + 1] = floatBitsToUint(y);
        vw[o + 2] = z24;
        vw[o + 3] = c;
        vw[o + 4] = s;
        vw[o + 5] = t;
        vw[o + 6] = floatBitsToUint(qq);
        vw[o + 7] = f;
        vw[o + 8] = floatBitsToUint(vColor.r);
        vw[o + 9] = floatBitsToUint(vColor.g);
        vw[o + 10] = floatBitsToUint(vColor.b);
        vw[o + 11] = floatBitsToUint(vColor.a);
        vw[o + 12] = floatBitsToUint(ss);
        vw[o + 13] = floatBitsToUint(tt);
        vw[o + 14] = floatBitsToUint(d);
    }
    // (from here the replica's vertex shader, on values the compiler cannot see through: the same operations)
    vec2 aPos = vec2(uintBitsToFloat(floatBitsToUint(x) ^ uLaunder), uintBitsToFloat(floatBitsToUint(y) ^ uLaunder));
    float aDepth = uintBitsToFloat(floatBitsToUint(d) ^ uLaunder);
    float yy = uRt != 0 ? aPos.y / uFb.y * 2.0 - 1.0 : 1.0 - aPos.y / uFb.y * 2.0;
    gl_Position = vec4((aPos.x / uFb.x * 2.0 - 1.0) * uScaleX, yy, aDepth * 2.0 - 1.0, 1.0);
}
)";

struct ProgLocs {
    bool table = false;  // the byte table set (at the first draw: in the drawing's rounding, the replica's mk's)
    GLint pos = -1, uv = -1, kv = -1, rec = -1, verify = -1, vbase = -1, first = -1, count = -1, off = -1, launder = -1, byte = -1, texwh = -1;
    GLint flat = -1;
};
std::map<unsigned, ProgLocs> g_locs;
GLuint g_vao = 0, g_verify_buf = 0;

constexpr uint32_t kVerifyWords = 15;
// (mode 3) the vertices the shader writes, and the CPU's of them, compared a frame later
struct VerifyFrame {
    std::vector<uint32_t> want;  // kVerifyWords per vertex
    uint32_t slots = 0;
} g_vf_make, g_vf_drawn;
bool g_vf_pending = false;

// orig: (none) the drawer of a segment (gs_draw.h BatchDrawer: its group's GS state set, its program in use)
void draw_segment(const gs::HostBatch& hb, size_t si, unsigned prog) {
    RAC3_PROF_ZONE(kMrpShrub);  // (the profiler: this drawer's CPU side)
    if (!mrp::layer_shown(mrp::kLayerShrub)) return;  // (the debug menu: this layer hidden)
    const ShrubBatch& b = static_cast<const ShrubBatch&>(hb);
    const gs::HostBatch::Segment& sg = b.segs[si];
    const gs::HostBatch::Group& g = b.groups[sg.group];
    ProgLocs& L = g_locs[prog];
    if (!L.table) {
        mrp::set_byte_table(L.byte);
        L.table = true;
    }
    glBindVertexArray(g_vao);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, g_words.buffer());
    mrp::bind_frame_words(b.rec, 1);
    glUniform1i(L.pos, static_cast<GLint>(b.t->g_pos));
    glUniform1i(L.uv, static_cast<GLint>(b.t->g_uv));
    glUniform1i(L.kv, static_cast<GLint>(b.t->g_kv));
    glUniform1i(L.rec, static_cast<GLint>(b.rec_off + sg.a * kRecWords));
    glUniform2f(L.off, static_cast<float>(bits(g.st.xyoffset, 0, 16)), static_cast<float>(bits(g.st.xyoffset, 32, 16)));
    const float tw = static_cast<float>(1 << std::min(10u, bits(g.st.tex0, 26, 4))), th = static_cast<float>(1 << std::min(10u, bits(g.st.tex0, 30, 4)));
    glUniform4f(L.texwh, tw, th, tw, th);
    glUniform1i(L.first, static_cast<GLint>(sg.c));
    glUniform1i(L.flat, g.flat ? 1 : 0);
    const bool verify = g_mode == 3 && b.verify_base != ~0u;
    glUniform1i(L.verify, verify ? 1 : 0);
    if (verify) {
        uint32_t slot = b.verify_base;
        for (size_t k = 0; k < si; ++k) slot += b.segs[k].b * b.segs[k].d;
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, g_verify_buf);
        glUniform1i(L.vbase, static_cast<GLint>(slot));
        glUniform1i(L.count, static_cast<GLint>(sg.d));
    }
    glDrawArraysInstanced(GL_TRIANGLES, static_cast<GLint>(sg.c), static_cast<GLsizei>(sg.d), static_cast<GLsizei>(sg.b));
}

// orig: (none) (mode 3) the last frame's vertices read back and compared with the CPU's
void verify_frame() {
    if (!g_vf_pending) return;
    g_vf_pending = false;
    const VerifyFrame& f = g_vf_drawn;
    if (f.slots == 0) return;
    std::vector<uint32_t> got(static_cast<size_t>(f.slots) * kVerifyWords);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, g_verify_buf);
    glGetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, static_cast<GLsizeiptr>(got.size() * 4), got.data());
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
    ++g_st.gpu_frames;
    static const char* const kName[kVerifyWords] = {"x",          "y",          "z",          "rgba",       "s",          "t",          "q",           "fog",
                                                    "colour's r", "colour's g", "colour's b", "colour's a", "s (texels)", "t (texels)", "window depth"};
    for (uint32_t v = 0; v < f.slots; ++v) {
        ++g_st.gpu_vertices;
        bool same = true;
        uint32_t at = 0;
        for (uint32_t k = 0; k < kVerifyWords; ++k)
            if (got[v * kVerifyWords + k] != f.want[v * kVerifyWords + k]) {
                if (same) at = k;
                same = false;
            }
        if (!same) {
            ++g_st.gpu_differ;
            char buf[200];
            std::snprintf(buf, sizeof buf, "GPU vertex %u: %s %08x, the CPU's %08x", v, kName[at], got[v * kVerifyWords + at], f.want[v * kVerifyWords + at]);
            note(buf);
        }
    }
}

// orig: (none) (mode 3) the CPU's vertices of a batch for the check buffer, in its segments' order
void verify_add(const Inputs& in, ShrubBatch& b) {
    // (a new frame: the last one's handed to the readback)
    std::vector<gs::Primitive> prims;
    expand(in, b, prims);
    b.verify_base = g_vf_make.slots;
    for (const gs::Primitive& p : prims) {
        for (const gs::Vertex& v : p.v) {
            g_vf_make.want.insert(g_vf_make.want.end(), {vun::u_of(v.x), vun::u_of(v.y), v.z,
                                                         static_cast<uint32_t>(v.r) | (static_cast<uint32_t>(v.g) << 8) | (static_cast<uint32_t>(v.b) << 16) |
                                                             (static_cast<uint32_t>(v.a) << 24),
                                                         vun::u_of(v.s), vun::u_of(v.t), vun::u_of(v.q != 0.0f ? v.q : 1.0f), v.fog});
            // (what gs_draw.cpp mk makes of it: the colour as bytes / 255, s and t in the texture's units, the window depth of a
            // render target's Z test)
            const float d = bits(p.st.test, 16, 1) == 0 ? 0.5f
                                                         : static_cast<float>(std::clamp(1.0 - (bits(p.st.zbuf, 24, 4) == 0 ? 1.0 / 4294967296.0 : bits(p.st.zbuf, 24, 4) == 1 ? 1.0 / 16777216.0 : 1.0 / 65536.0) *
                                                                                                   static_cast<double>(v.z),
                                                                                           0.0, 1.0));
            g_vf_make.want.insert(g_vf_make.want.end(), {vun::u_of(static_cast<float>(v.r) / 255.0f), vun::u_of(static_cast<float>(v.g) / 255.0f),
                                                         vun::u_of(static_cast<float>(v.b) / 255.0f), vun::u_of(static_cast<float>(v.a) / 255.0f), vun::u_of(v.s),
                                                         vun::u_of(v.t), vun::u_of(d)});
            ++g_vf_make.slots;
        }
    }
}

// orig: (none) the frame's check buffer ready (mode 3: at the first batch drawn of a frame, the frame's vertices)
void verify_begin_frame(const std::shared_ptr<mrp::FrameWords>& rec) {
    static const mrp::FrameWords* last = nullptr;
    if (rec.get() == last) return;
    last = rec.get();
    verify_frame();
    g_vf_drawn = std::move(g_vf_make);
    g_vf_make = VerifyFrame{};
    if (g_verify_buf == 0) glGenBuffers(1, &g_verify_buf);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, g_verify_buf);
    glBufferData(GL_SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(std::max<size_t>(g_vf_drawn.slots, 1) * kVerifyWords * 4), nullptr, GL_STREAM_READ);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
    g_vf_pending = true;
}

void draw_segment_checked(const gs::HostBatch& hb, size_t si, unsigned prog) {
    if (g_mode == 3) verify_begin_frame(static_cast<const ShrubBatch&>(hb).rec);
    draw_segment(hb, si, prog);
}

// orig: (none) the drawer's programs and their uniforms
bool gl_init() {
    const std::string vs = std::string(kVsHead) + mrp::kVuGlsl + kVsMain;
    gs::BatchDrawer d;
    {
        d.program = gs::batch_program(vs.c_str());
        if (d.program == 0) return false;
        const GLuint p = d.program;
        ProgLocs& L = g_locs[p];
        L.pos = glGetUniformLocation(p, "uPos");
        L.uv = glGetUniformLocation(p, "uUv");
        L.kv = glGetUniformLocation(p, "uKv");
        L.rec = glGetUniformLocation(p, "uRec");
        L.verify = glGetUniformLocation(p, "uVerify");
        L.vbase = glGetUniformLocation(p, "uVbase");
        L.first = glGetUniformLocation(p, "uFirst");
        L.count = glGetUniformLocation(p, "uCount");
        L.off = glGetUniformLocation(p, "uOff");
        L.launder = glGetUniformLocation(p, "uLaunder");
        L.byte = glGetUniformLocation(p, "uByte");
        L.texwh = glGetUniformLocation(p, "uTexWH");
        L.flat = glGetUniformLocation(p, "uFlat");
        glUseProgram(p);
        glUniform1ui(L.launder, 0u);
        glUniform1i(L.verify, 0);
        glUniform1i(glGetUniformLocation(p, "uDepthMode"), 0);
    }
    glUseProgram(0);
    glGenVertexArrays(1, &g_vao);
    d.draw = &draw_segment_checked;
    gs::set_batch_drawer(kKind, d);
    return true;
}

// ---- the start hook ----

// orig: (none) a shrub A draw start (mode 1 / 3): drawn as a batch, the program not run; false: left to the program
bool draw_start(vu1::Vu1& vu, const Inputs& in) {
    gs::Gs& gs = gs::gs_global();
    auto b = std::make_shared<ShrubBatch>();
    const char* why = "";
    if (!make_batch(gs, in, *b, why)) {
        ++g_st.fallback[why];
        return false;
    }
    ++g_st.batched;
    g_st.instances += in.count;
    g_st.segments += b->segs.size();
    if (g_mode == 3) verify_add(in, *b);
    gs.add_host_batch(b);
    // the GS's registers as the last instance's kick leaves them
    std::vector<Q4> pk;
    build_kick(in, in.count - 1, pk, nullptr, true);
    gs.gif_state_only(reinterpret_cast<const uint8_t*>(pk.data()), static_cast<uint32_t>(pk.size()));
    skip_state(vu.st, in);
    return true;
}

// orig: (none) the start hook (vu1::g_start_hook)
bool on_start(vu1::Vu1& vu, uint32_t start, uint64_t hash, vu1::ProgramFn fn, const std::function<void(uint32_t)>& kick) {
    sweep();
    if (g_mode == 1 && !mrp::layer_batches(mrp::kLayerShrub)) return g_prev ? g_prev(vu, start, hash, fn, kick) : false;  // (the debug menu: the program's own path)
    const bool shrub_a = hash == g_hash_a;
    if (shrub_a && start == 0x063) {
        ++g_st.draws;
        Inputs in;
        const char* why = "";
        const bool ok = read_inputs(vu.st, in, why);
        if (!ok) ++g_st.fallback[why];
        if (g_mode == 2) return check_draw(vu, start, fn, kick, in, ok);
        if (g_mode == 4) {  // (the dual check: the batch, then the program's kicks as its twins)
            if (ok) {
                auto b = std::make_shared<ShrubBatch>();
                if (make_batch(gs::gs_global(), in, *b, why)) {
                    ++g_st.batched;
                    g_st.instances += in.count;
                    g_st.segments += b->segs.size();
                    gs::gs_global().add_host_batch(b, true);
                    gs::gs_global().set_twin_kicks(true);
                    fn(vu.st, start, kick);
                    gs::gs_global().set_twin_kicks(false);
                    return true;
                }
                ++g_st.fallback[why];
            }
            return g_prev ? g_prev(vu, start, hash, fn, kick) : false;
        }
        if (ok && draw_start(vu, in)) return true;
        return g_prev ? g_prev(vu, start, hash, fn, kick) : false;
    }
    if (shrub_a && (start == 0x011 || start == 0x015)) on_setup(vu.st, start);
    if (hash == g_hash_b && (start == 0x011 || start == 0x015)) mrpa::check_shrub_b(vu.st, start, g_step_a);  // (testing: RAC3_MRP_ASSET_CHECK)
    if (g_mode == 2 && g_prop.on) {  // (a later start, on both states)
        prop_merge(vu.st);
        g_prop.before = std::make_unique<VUState>(*g_prop.alt);
        g_prop.real_before = std::make_unique<VUState>(vu.st);
        Kicks kicks;
        run_start(vu.st, start, fn, &kick, kicks);
        prop_start(start, hash, fn, kicks);
        prop_after(vu.st);
        return true;
    }
    return g_prev ? g_prev(vu, start, hash, fn, kick) : false;
}

// orig: (none)
void report() {
    const Stats& s = g_st;
    std::string fb;
    for (const auto& [k, n] : s.fallback) fb += " " + k + " x" + std::to_string(n) + ";";
    std::fprintf(stderr,
                 "[mrp shrub] mode %d: %llu set-up starts (%llu packets traced, %llu failed), %llu draw starts: %llu batched (%llu instances, %llu segments; %llu with "
                 "runs of several states, %llu with instance 0's state another), %llu templates, %llu plans, %llu of them dropped unused; left to the program:%s\n",
                 g_mode, static_cast<unsigned long long>(s.setups), static_cast<unsigned long long>(s.traces), static_cast<unsigned long long>(s.trace_fail),
                 static_cast<unsigned long long>(s.draws), static_cast<unsigned long long>(s.batched), static_cast<unsigned long long>(s.instances),
                 static_cast<unsigned long long>(s.segments), static_cast<unsigned long long>(s.multi_run), static_cast<unsigned long long>(s.inst0_differs),
                 static_cast<unsigned long long>(s.templates), static_cast<unsigned long long>(s.plans), static_cast<unsigned long long>(s.dropped), fb.empty() ? " none" : fb.c_str());
    if (g_mode == 2) {
        std::fprintf(stderr,
                     "[mrp shrub] check: %llu draw starts; kicks %llu (%llu qwords): %llu differ, %llu starts with another count; triangles %llu: %llu differ, %llu starts "
                     "with another count\n",
                     static_cast<unsigned long long>(s.checked), static_cast<unsigned long long>(s.kicks), static_cast<unsigned long long>(s.kick_qwords),
                     static_cast<unsigned long long>(s.kick_differ), static_cast<unsigned long long>(s.kick_count_differ), static_cast<unsigned long long>(s.prims),
                     static_cast<unsigned long long>(s.prim_differ), static_cast<unsigned long long>(s.prim_count_differ));
        std::fprintf(stderr, "[mrp shrub] check: the GS's register state after the batch: %llu draw starts, %llu differ from the kicks'\n",
                     static_cast<unsigned long long>(s.gs_state_checked), static_cast<unsigned long long>(s.gs_state_differ));
        std::string left;
        for (const auto& [k, n] : s.state_left) left += " " + k + " x" + std::to_string(n) + ";";
        std::fprintf(stderr, "[mrp shrub] check: the VU1 state skip_state leaves differs from the program's after %llu draw starts:%s\n",
                     static_cast<unsigned long long>(s.state_starts_differ), left.empty() ? " nowhere" : left.c_str());
        std::string pl;
        for (const auto& [k, n] : s.prop_left) pl += " " + k + " x" + std::to_string(n) + ";";
        std::fprintf(stderr,
                     "[mrp shrub] check: followed through %llu later starts (%llu kicks): %llu kick differently, %llu draw starts' batches another; the states the same "
                     "again %llu times; still differing after a start:%s\n",
                     static_cast<unsigned long long>(s.prop_starts), static_cast<unsigned long long>(s.prop_kicks), static_cast<unsigned long long>(s.prop_kick_differ),
                     static_cast<unsigned long long>(s.prop_batch_differ), static_cast<unsigned long long>(s.prop_cleared), pl.empty() ? " nothing" : pl.c_str());
    }
    if (g_mode == 3)
        std::fprintf(stderr, "[mrp shrub] GPU check: %llu frames, %llu vertices, %llu differ from the CPU's\n", static_cast<unsigned long long>(s.gpu_frames),
                     static_cast<unsigned long long>(s.gpu_vertices), static_cast<unsigned long long>(s.gpu_differ));
}

}  // namespace

// orig: (none)
void shrub_mrp_install() {
    const char* e = std::getenv("RAC3_MRP_SHRUB");
    g_mode = e != nullptr ? std::atoi(e) : 1;
    if (g_mode <= 0) return;
    if (const char* ev = std::getenv("RAC3_MRP_SHRUB_EVERY")) g_every = std::strtoull(ev, nullptr, 10);
    int n = 0;
    const Vu1Program* progs = vu1_programs(n);
    for (int i = 0; i < n; ++i)
        if (std::string(progs[i].name) == "shrub A") {
            g_hash_a = progs[i].hash;
            g_step_a = std::getenv("RAC3_VU_EXACT") != nullptr ? progs[i].exact : progs[i].fast;
        } else if (std::string(progs[i].name) == "shrub B" && mrpa::asset_check_on())
            g_hash_b = progs[i].hash;
    if (g_hash_a == 0) return;
    if (g_mode != 2 && !mrp::batch_drawers_available()) {
        g_mode = 0;
        return;
    }
    gs::g_mrp_dual = g_mode == 4;
    if (g_mode != 2 && !gl_init()) {
        std::fprintf(stderr, "[mrp shrub] the vertex shader did not build: off\n");
        g_mode = 0;
        return;
    }
    g_prev = vu1::g_start_hook;
    vu1::g_start_hook = &on_start;
    if (g_mode == 1) mrp::layer_switch(mrp::kLayerShrub).installed = true;
    std::fprintf(stderr, "[mrp shrub] on (mode %d): shrub A's draw starts drawn as batches%s\n", g_mode,
                 g_mode == 2 ? " (checked: the program runs and draws)" : g_mode == 3 ? " (the GPU's vertices checked)" : g_mode == 4 ? " (dual: with the program's kicks, both pictures compared)" : "");
}

// orig: (none)
void shrub_mrp_report() {
    if (g_mode <= 0 || g_hash_a == 0) return;
    if (g_mode == 3) verify_frame();
    report();
    mrpa::asset_check_report();
}

}  // namespace rac3::mrps
