// See tie_mrp.h.
#include <mrp/tie_mrp.h>
#include <profiler/host_profiler.h>
#include <mrp/mrp_switches.h>

#include <mrp/mrp_batch.h>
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
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace rac3::mrpt {

namespace {

using Q4 = std::array<uint32_t, 4>;

constexpr uint32_t kKind = 3;  // the batches' kind (gs_draw.h set_batch_drawer; the shrubs' 1, the mobys' 2)
constexpr uint32_t kOne = 0x3f800000u;
constexpr uint32_t kMaxSrc = 1000;  // the list's qwords a template takes at most (the tags' primes)
// the instance's qwords (tie_mrp.h): 0..3 the rows, 4 the morph factor (x) and the alpha (y), 5 the fog (w), from 6 the colours
constexpr uint32_t kInstColours = 6;
constexpr uint32_t kTop = 966;  // (the program's constants, 966..: the regions below end there at most)
// a record: R0 R1 R2 T (16), m, F, the Q found, (0), then per colour its RGBA bytes
constexpr uint32_t kRecHead = 20;

int g_mode = 0;
uint64_t g_hash_a = 0, g_hash_b = 0;
vu1::StartHook g_prev;
uint64_t g_every = 0;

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
void put(VUState& st, uint32_t qw, int lane, uint32_t v) { std::memcpy(&st.mem[((qw & 0x3ff) << 4) + 4 * static_cast<uint32_t>(lane)], &v, 4); }
uint64_t mix(uint64_t h, uint64_t v) {
    h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
    return h * 0x100000001b3ull;
}
uint32_t bits(uint64_t v, int lo, int n) { return static_cast<uint32_t>((v >> lo) & ((1ull << n) - 1)); }
uint32_t fb(float f) { return vun::u_of(f); }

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
uint32_t addr_(uint32_t a, uint32_t b) { return res(vun::cop(a) + vun::cop(b)); }
uint32_t madd(uint32_t acc, uint32_t a, uint32_t b) { return res(vun::cop(acc) + vun::cop(a) * vun::cop(b)); }
uint32_t divq(uint32_t fs, uint32_t ft) {
    vun::FlagRegs f;
    vun::vdiv(f, fs, ft);
    return vun::u_of(f.q);
}
// ITOF0 / ITOF12 (the port's: the int's float times the scale)
uint32_t ftoi4(uint32_t v) { return vun::ftoi(v, 16.0f); }

// The instance's constants as the program reads them: the rows R0 R1 R2 T, the morph factor m; what it makes of them once: F
// (0x15b / 0x15c FTOI4.w of the fog), and the Q it found at the start
struct Consts {
    uint32_t rows[16] = {};
    uint32_t m = 0, f = 0, startq = 0;
    uint32_t cs = 0;  // (0x002) the culling's bits: the instance's qword 5's z, its low 16 bits (0x3de MTIR)
};
// orig: (none) the constants of the instance at `inst`
void consts_at(const VUState& st, uint32_t inst, Consts& k) {
    const uint8_t* mem = st.mem.data();
    for (uint32_t r = 0; r < 4; ++r)
        for (int l = 0; l < 4; ++l) k.rows[4 * r + static_cast<uint32_t>(l)] = w32(mem, inst + r, l);
    k.m = w32(mem, inst + 4, 0);
    k.f = ftoi4(w32(mem, inst + 5, 3));
    k.startq = fb(st.q);
    k.cs = w32(mem, inst + 5, 2) & 0xffff;
}
// orig: (none) P = T + R0 x + R1 y + R2 z as the program sums it (0x14b..: MULAw T, MADDAx, MADDAy, MADDz)
void xform(const uint32_t* rows, const uint32_t* p, uint32_t P[4]) {
    for (int l = 0; l < 4; ++l) {
        uint32_t acc = mulr(rows[12 + l], kOne);
        acc = madd(acc, rows[l], p[0]);
        acc = madd(acc, rows[4 + l], p[1]);
        P[l] = madd(acc, rows[8 + l], p[2]);
    }
}

// ---- the templates ----

// The GS registers a group's drawing state is made of (Gs::host_group)
constexpr uint8_t kStateRegs[] = {0x00, 0x1a, 0x1b, 0x06, 0x07, 0x08, 0x09, 0x14, 0x15, 0x34, 0x35, 0x42, 0x43, 0x47, 0x48,
                                  0x40, 0x41, 0x4a, 0x4b, 0x4c, 0x4d, 0x4e, 0x4f, 0x3b, 0x46, 0x49, 0x3d, 0x45, 0x18, 0x19};
using RunState = std::array<uint64_t, sizeof kStateRegs>;

// A kicked vertex's sources (list qwords, 1-based from the list's start; 0: none): the qword whose position it projects
// (morphing: the qword before it A, this one B: A m + B), the one whose P.w its Q divides 1 by (0: the Q the program
// found), the one whose P.w STQ's Q divides by, the UV's, and its colour (1-based from the instance's first)
struct KV {
    uint16_t pos = 0, q = 0, q1 = 0, uv = 0, col = 0;
    bool pm = false, qm = false, q1m = false;
    bool adc = false;  // (never: the program sets no ADC here)
    uint32_t w0() const { return pos | (pm ? 1u << 15 : 0u) | (static_cast<uint32_t>(q) << 16) | (qm ? 1u << 31 : 0u); }
    uint32_t w1() const { return q1 | (q1m ? 1u << 15 : 0u) | (static_cast<uint32_t>(uv) << 16); }
    uint32_t w2() const { return col; }
};
enum class OpKind : uint8_t { Tag, Ad, Vertex };
struct Op {
    OpKind kind = OpKind::Tag;
    bool first = false;  // the first qword of a kick
    uint16_t kv = 0;
    uint16_t addr = 0;  // (Tag / Ad) its qword in VU memory
    Q4 w{};             // (Tag / Ad) as the trace kicked it
};
struct Template {
    uint32_t start = 0;
    // the key: the registers the kick's shape depends on, the list's first qwords read (all lanes), the packet's skeleton (the
    // tags and A+D the start kicks from memory: lanes x y z, the GS's)
    std::vector<uint32_t> regs;
    uint32_t l0 = 0, ext = 0;
    std::vector<uint8_t> list;  // ext qwords
    std::vector<std::pair<uint16_t, Q4>> skel;  // (qwords from the buffer)
    std::vector<std::pair<uint16_t, uint16_t>> rgbaq;  // per kicked vertex its RGBAQ qword (from the buffer) and its colour
    std::vector<Op> ops;
    uint32_t kicks = 0;
    std::vector<KV> kv;
    uint32_t n = 0;              // the list's qwords the sources index
    std::vector<uint32_t> lw;    // per list qword its x y z (as in memory)
    uint32_t ncol = 0;           // the colours read
    uint16_t endq = 0;           // the Q the program leaves (the qword of its last DIV, 0: the one found)
    bool endq_m = false;
    bool ok = false;
    std::string why;
    // the plan: the stream read as the GS reads it
    struct Run {
        std::vector<std::pair<uint32_t, uint64_t>> writes;  // the register writes up to the run's triangles
        uint32_t first = 0, n = 0;                          // its triangles' corners (kicked vertices) in the words
        std::vector<uint32_t> corners;
    };
    std::vector<Run> runs;
    std::vector<std::pair<uint32_t, uint64_t>> all_writes;
    // the GS state's tail: the vertex queue the stream leaves (its ops; the last of them the vertex in progress), worked out per
    // draw after the register writes; `tail_full`: the queue does not end with the last vertex (the whole stream read then)
    std::vector<uint16_t> tail;
    bool tail_full = false;
    uint32_t g_kv = 0, g_lw = 0;
    // (0x002) the culling loop's (0x3bd..0x3fb) table, VU1 qwords 30.. (absolute): the strips' count, then per strip its end (x)
    // and start (z) in the buffer and its winding bits (w); per kicked vertex its test when it closes one of the strips' triangles
    // (the two vertices before it in the strip, the triangle's parity, the strip's bits)
    std::vector<Q4> cullq;
    struct Cull {
        bool on = false, odd = false;
        uint16_t a = 0, b = 0, ew = 0;
    };
    std::vector<Cull> cull;
    uint32_t culls = 0;
    // per list qword (1-based, to the highest source) what the kicks read of its x y z: 0 a position or a Q (or the Q left), 1
    // a UV only (STQ's s t q before Q), 2 nothing (no kicked vertex's source: shown by runs with them poisoned). A class whose
    // draws change some of them (a morph target or UVs the game writes anew each frame) is one template more whose those qwords'
    // x y z (`dyn`, in order; `dyn_at` per list qword its index there, -1 none; `g_dmap` in g_words per list qword that index
    // + 1, 0 the template's) come from the record. Of such a qword, or one the kicks read no x y z of, the identity has its w
    // only (`wonly`, per list qword to `ext`: a position's w is where the program stores the vertex)
    std::vector<uint8_t> role;
    std::vector<uint16_t> dyn;
    std::vector<int16_t> dyn_at;
    std::vector<uint8_t> wonly;
    int32_t g_dmap = -1;
    // the skeleton's A+D whose data the draws change (a texture the game places anew in the GS's memory each frame: TEX0's and
    // MIPTBP1's base pointers): per skeleton entry its index among the draw's A+D values (-1 the template's), `nad` of them;
    // the stream's writes of such a value carry that index + 1 in their register's bits 16.. (wval); `dedup` per write whether
    // it rewrote its register's value (no new drawing state): the runs are the template's while a draw's values keep that
    std::vector<int16_t> skel_dyn;
    uint32_t nad = 0;
    std::vector<uint8_t> dedup;
    uint64_t used = 0;                                 // the frame (mrp::frame_serial) it was last drawn in
    std::vector<std::pair<uint32_t, uint32_t>> words;  // its words in g_words (offset, size): released when it is dropped
    uint32_t rec_words() const { return kRecHead + ncol + 3 * static_cast<uint32_t>(dyn.size()); }
};

mrp::GpuWords g_words;
std::unordered_map<uint64_t, std::vector<std::unique_ptr<Template>>> g_templates;
// orig: (none) `n` words of template `t` into g_words (their offset)
uint32_t put_words(Template& t, const uint32_t* w, size_t n) {
    const uint32_t at = g_words.append(w, n);
    t.words.emplace_back(at, static_cast<uint32_t>(n));
    return at;
}

struct Stats {
    std::map<std::pair<int, uint32_t>, uint64_t> starts;  // (program, micro address)
    uint64_t draws = 0, batched = 0, merged = 0, segments = 0, multi_run = 0, kvs = 0, triangles = 0;
    uint64_t templates = 0, traced_fail = 0, lookups_missed = 0, runs_culled = 0;
    uint64_t derived = 0, dropped = 0, live = 0, live_max = 0;
    std::map<std::string, uint64_t> fallback;
    // mode 2
    uint64_t checked = 0, kicks = 0, kick_qwords = 0, kick_differ = 0, kick_count_differ = 0, vertex_lanes_differ = 0;
    uint64_t prims = 0, prim_differ = 0, prim_count_differ = 0;
    uint64_t state_starts_differ = 0, gs_state_checked = 0, gs_state_differ = 0;
    std::map<std::string, uint64_t> state_left;
    uint64_t prop_starts = 0, prop_kick_differ = 0, prop_batch_differ = 0, prop_cleared = 0, prop_kicks = 0;
    std::map<std::string, uint64_t> prop_left;
    std::map<uint32_t, uint64_t> prop_by_start;
    int notes = 0;
    // mode 3
    uint64_t gpu_vertices = 0, gpu_differ = 0, gpu_frames = 0;
};
Stats g_st;

// orig: (none)
void note(const std::string& s) {
    if (g_st.notes >= 40) return;
    ++g_st.notes;
    std::fprintf(stderr, "[mrp tie] %s\n", s.c_str());
}

// ---- the trace ----

// the n-th prime (n >= 1)
uint32_t prime(uint32_t n) {
    static std::vector<uint32_t> p;
    if (p.empty())
        for (uint32_t v = 2; p.size() < kMaxSrc + 8; ++v) {
            bool is = true;
            for (uint32_t d = 2; d * d <= v && is; ++d) is = v % d != 0;
            if (is) p.push_back(v);
        }
    return p[n - 1];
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

// Where the instance draw finds its data (tie_mrp.h): the list from vi2, the instance at vi3 (its colours up to the next
// region), the buffer it fills (vf21.y: the start's MR32 makes it x)
struct Layout {
    uint32_t l0 = 0, n = 0, inst = 0, ncol = 0, buf = 0;
};
// orig: (none) the layout at the start; false (`why`): not one the templates take
bool layout_of(const VUState& st, Layout& L, const char*& why) {
    L.l0 = static_cast<uint16_t>(st.vi[2]) & 0x3ffu;
    L.inst = static_cast<uint16_t>(st.vi[3]) & 0x3ffu;
    L.buf = st.vf[21].u[1] & 0x3ffu;
    const uint32_t bounds[5] = {st.vf[22].u[0] & 0x3ffu, st.vf[22].u[1] & 0x3ffu, st.vf[21].u[0] & 0x3ffu, st.vf[21].u[1] & 0x3ffu, kTop};
    auto next = [&](uint32_t a) {
        uint32_t b = 0x400;
        for (uint32_t v : bounds)
            if (v > a && v < b) b = v;
        return b;
    };
    L.n = std::min(next(L.l0) - L.l0, kMaxSrc);
    const uint32_t ie = next(L.inst);
    L.ncol = ie > L.inst + kInstColours ? std::min<uint32_t>(ie - L.inst - kInstColours, 255) : 0;
    if (L.n < 2 || L.ncol == 0 || L.inst < L.l0 + 2) {
        why = "a layout of another shape";
        return false;
    }
    return true;
}

// the tagged inputs (run 1 names the sources: m 0; run 2 shows the morphing ones: m 4)
const float kFogTag = 100.25f;
constexpr uint32_t kStartDen = 65537;  // (the Q found: 1 / 65537, no source's)
void tag_inputs(VUState& st, const Layout& L, int run) {
    for (uint32_t s = 1; s <= L.n; ++s) {
        const uint32_t q = L.l0 + s - 1;
        put(st, q, 0, fb(static_cast<float>(s)));
        put(st, q, 1, 0);
        put(st, q, 2, fb(static_cast<float>(prime(s) - 1)));
    }
    const float r[16] = {run == 1 ? 65536.0f : 4096.0f, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1.0f, 0, 67108864.0f, 0, 1.0f};
    for (uint32_t k = 0; k < 4; ++k)
        for (int l = 0; l < 4; ++l) put(st, L.inst + k, l, fb(r[4 * k + static_cast<uint32_t>(l)]));
    put(st, L.inst + 4, 0, run == 1 ? 0u : fb(4.0f));
    put(st, L.inst + 5, 3, fb(kFogTag));
    for (uint32_t c = 1; c <= L.ncol; ++c) {
        const uint32_t a = L.inst + kInstColours + c - 1;
        put(st, a, 0, c);
        put(st, a, 1, 0x41);
        put(st, a, 2, 0x42);
        put(st, a, 3, 0x43);
    }
    st.q = vun::f_of(divq(kOne, fb(static_cast<float>(kStartDen))));
}

// The inputs of a kicked vertex: the list's x y z per qword (the template's), the instance's colours
struct SlotData {
    const uint32_t* lw = nullptr;  // 3 per list qword (qword s at 3 (s - 1))
    const Q4* col = nullptr;       // per colour
};
struct VOut {
    uint32_t stq[3], rgba[4], xyzf[4];
};
// orig: (none) the position of source `s` (morphing: 0x226.. MULx.xyz A by m, ADD.xyz B)
void pos_of(const Consts& k, const SlotData& d, uint32_t s, bool morph, uint32_t p[3]) {
    const uint32_t* b = d.lw + 3 * (s - 1u);
    for (int l = 0; l < 3; ++l) p[l] = morph ? addr_(mulr(b[l - 3], k.m), b[l]) : b[l];
}
// orig: (none) Q of source `s` (0: the Q the program found): DIV Q, vf0w, P.w
uint32_t q_of(const Consts& k, const SlotData& d, uint32_t s, bool morph) {
    if (s == 0) return k.startq;
    uint32_t p[3], P[4];
    pos_of(k, d, s, morph, p);
    xform(k.rows, p, P);
    return divq(kOne, P[3]);
}
// orig: (none) a kicked vertex as the program works it out (0x14b..: MULAw / MADDA / MADD, DIV, MULq, FTOI4; MULq of the UV)
void kick_vertex(const KV& v, const Consts& k, const SlotData& d, VOut& o) {
    uint32_t p[3], P[4];
    pos_of(k, d, v.pos, v.pm, p);
    xform(k.rows, p, P);
    const uint32_t q = v.q == v.pos && v.qm == v.pm ? divq(kOne, P[3]) : q_of(k, d, v.q, v.qm);
    for (int l = 0; l < 3; ++l) o.xyzf[l] = ftoi4(mulr(P[l], q));
    o.xyzf[3] = k.f;
    const uint32_t q1 = v.q1 == v.q && v.q1m == v.qm ? q : q_of(k, d, v.q1, v.q1m);
    const uint32_t* uv = d.lw + 3 * (v.uv - 1u);
    for (int l = 0; l < 3; ++l) o.stq[l] = mulr(uv[l], q1);
    const Q4& c = d.col[v.col - 1u];
    for (int l = 0; l < 4; ++l) o.rgba[l] = c[static_cast<size_t>(l)];
}

// orig: (none) (0x002) the F the culling loop writes over a vertex's (0x3c4..0x3ca: the first strip's first vertex's F + 0x8000
// as 16 bits, MFIR'd: sign extended)
uint32_t adc_word(uint32_t f) {
    int16_t a = static_cast<int16_t>(f & 0xffff);
    a = static_cast<int16_t>(a + 1);
    a = static_cast<int16_t>(a + 32767);
    return static_cast<uint32_t>(static_cast<int32_t>(a));
}
// orig: (none) (0x002) the culling loop's test of a strip's triangle (0x3cb..0x3f8), as the program makes it from the three
// vertices' XYZF2 (ITOF4: P): the edges E1 = B - A, E2 = C - B (SUB, the later less the earlier); OPMULA's z, E1.x E2.y for
// an even triangle of the strip, E2.x E1.y for an odd one, is what the MAC flags the test reads four instructions late hold (the
// OPMSUB to vf0 between sets none); its sign and zero bits (0x22) against the strip's bits XOR the instance's (0x3dd..0x3e1):
// equal, the triangle's closing vertex gets ADC
uint32_t itof4w(uint32_t w) { return fb(static_cast<float>(static_cast<int32_t>(w)) * (1.0f / 16.0f)); }
uint32_t subw(uint32_t a, uint32_t b) { return res(vun::cop(a) - vun::cop(b)); }
bool cull_test(bool odd, uint32_t bits, uint32_t xa, uint32_t ya, uint32_t xb, uint32_t yb, uint32_t xc, uint32_t yc) {
    const uint32_t ax = itof4w(xa), ay = itof4w(ya), bx = itof4w(xb), by = itof4w(yb), cx = itof4w(xc), cy = itof4w(yc);
    const uint32_t e1x = subw(bx, ax), e1y = subw(by, ay), e2x = subw(cx, bx), e2y = subw(cy, by);
    const float pr = odd ? vun::cop(e2x) * vun::cop(e1y) : vun::cop(e1x) * vun::cop(e2y);
    const uint32_t pat = ((fb(pr) & 0x80000000u) != 0 ? 0x20u : 0u) | (pr == 0.0f ? 0x02u : 0u);
    return pat == bits;
}
// orig: (none) (0x002) the bits a strip's test is equal to: (instance's | strip's) - (instance's & strip's), 16 bits
uint32_t cull_bits(uint32_t cs, uint32_t ew) {
    const int16_t a = static_cast<int16_t>(cs), b = static_cast<int16_t>(ew);
    return static_cast<uint16_t>(static_cast<int16_t>(static_cast<int16_t>(a | b) - static_cast<int16_t>(a & b)));
}

// orig: (none) the kicks (at `ranges`) read into ops (tags, A+D, vertices: STQ RGBAQ XYZF2); false: a GS stream of another shape
// (`xaddr`: each vertex's XYZF2 qword in VU memory)
bool parse_kicks(const Kicks& kicks, const std::vector<std::pair<uint32_t, uint32_t>>& ranges, std::vector<Op>& ops, std::vector<std::array<Q4, 3>>& verts, std::string& why,
                 std::vector<uint16_t>* xaddr = nullptr) {
    for (size_t ki = 0; ki < kicks.size(); ++ki) {
        const auto& pk = kicks[ki];
        const uint32_t at = ranges[ki].first;
        size_t i = 0;
        bool first = true;
        while (i < pk.size()) {
            const Q4& t = pk[i];
            const uint64_t lo = t[0] | (static_cast<uint64_t>(t[1]) << 32), hi = t[2] | (static_cast<uint64_t>(t[3]) << 32);
            const uint32_t nloop = lo & 0x7fff, flg = bits(lo, 58, 2), nreg = bits(lo, 60, 4) == 0 ? 16 : bits(lo, 60, 4);
            Op o;
            o.kind = OpKind::Tag;
            o.first = first;
            o.w = t;
            o.addr = static_cast<uint16_t>((at + i) & 0x3ff);
            first = false;
            ops.push_back(o);
            ++i;
            if (flg != 0) {
                why = "a GIF tag not PACKED";
                return false;
            }
            if (nreg == 1 && (hi & 0xf) == 0xe) {
                for (uint32_t k = 0; k < nloop; ++k, ++i) {
                    if (i >= pk.size()) {
                        why = "a kick shorter than its tags";
                        return false;
                    }
                    Op a;
                    a.kind = OpKind::Ad;
                    a.w = pk[i];
                    a.addr = static_cast<uint16_t>((at + i) & 0x3ff);
                    ops.push_back(a);
                }
            } else if (nreg == 3 && (hi & 0xfff) == 0x412) {
                for (uint32_t k = 0; k < nloop; ++k, i += 3) {
                    if (i + 3 > pk.size()) {
                        why = "a kick shorter than its tags";
                        return false;
                    }
                    Op v;
                    v.kind = OpKind::Vertex;
                    v.kv = static_cast<uint16_t>(verts.size());
                    ops.push_back(v);
                    verts.push_back({pk[i], pk[i + 1], pk[i + 2]});
                    if (xaddr != nullptr) xaddr->push_back(static_cast<uint16_t>((at + i + 2) & 0x3ff));
                }
            } else {
                why = "a GIF tag of other registers";
                return false;
            }
            if ((lo >> 15) & 1) break;
        }
        if (i != pk.size()) {
            why = "a kick longer than its tags";
            return false;
        }
    }
    return true;
}


// orig: (none) the plan of a template: its stream read as Gs::gif / packed / vertex_kick read the kicks (PRIM of the tags with
// PRE, the A+D writes, the vertex queue of strips, ADC vertices closing no triangle), the triangles in runs of one state
bool plan_of(Template& t) {
    uint32_t version = 0;
    bool prim_set = false;
    std::vector<std::pair<uint32_t, uint64_t>> writes;
    std::map<uint32_t, uint64_t> written;
    t.runs.clear();
    t.dedup.clear();
    auto write = [&](uint32_t reg, uint64_t v, int dyn = -1) {
        writes.emplace_back(reg | (dyn >= 0 ? static_cast<uint32_t>(dyn + 1) << 16 : 0u), v);
        const auto it = written.find(reg);
        t.dedup.push_back(it != written.end() && it->second == v ? 1 : 0);
        if (t.dedup.back() != 0) return;
        written[reg] = v;
        ++version;
    };
    size_t si = 0;  // (the skeleton's entry of a tag or A+D)
    uint64_t prim = 0;
    uint32_t run_version = ~0u;
    std::vector<uint16_t> queue, qops;  // (kicked vertices, their ops)
    size_t last_vertex_op = SIZE_MAX;
    for (size_t k = 0; k < t.ops.size(); ++k) {
        const Op& o = t.ops[k];
        const int dyn = o.kind != OpKind::Vertex && si < t.skel_dyn.size() ? t.skel_dyn[si] : -1;
        if (o.kind != OpKind::Vertex) ++si;
        if (o.kind == OpKind::Tag) {
            const uint64_t lo = o.w[0] | (static_cast<uint64_t>(o.w[1]) << 32);
            if (bits(lo, 46, 1) != 0) {
                prim = bits(lo, 47, 11);
                prim_set = true;
                write(0x00, prim);
                queue.clear();
                qops.clear();
            }
        } else if (o.kind == OpKind::Ad) {
            const uint32_t reg = o.w[2] & 0xff;
            const uint64_t v = o.w[0] | (static_cast<uint64_t>(o.w[1]) << 32);
            if (reg <= 0x05 && reg != 0x00) {
                t.why = "an A+D write of a vertex register";
                return false;
            }
            if (reg == 0x0a || reg == 0x0c || reg == 0x0d || (reg >= 0x50 && reg <= 0x54) || reg >= 0x60) {
                t.why = "an A+D write the plan does not take";
                return false;
            }
            write(reg, v, dyn);
            if (reg == 0x00) {
                prim_set = true;
                prim = v & 0x7ff;
                queue.clear();
                qops.clear();
            }
        } else {
            const uint32_t type = prim & 7;
            if (!prim_set) {
                t.why = "a vertex before PRIM is set";
                return false;
            }
            if (type < 3 || type > 5) {
                t.why = "vertices of a primitive not a triangle, strip or fan";
                return false;
            }
            queue.push_back(o.kv);
            qops.push_back(static_cast<uint16_t>(k));
            last_vertex_op = k;
            if (queue.size() < 3) continue;
            if (!t.kv[o.kv].adc) {
                if (run_version != version) {
                    Template::Run r;
                    r.writes = writes;
                    t.runs.push_back(std::move(r));
                    run_version = version;
                }
                auto& c = t.runs.back().corners;
                c.insert(c.end(), queue.end() - 3, queue.end());
            }
            if (type == 3) {
                queue.clear();
                qops.clear();
            } else if (type == 4) {
                queue.erase(queue.begin());
                qops.erase(qops.begin());
            } else {
                queue.erase(queue.begin() + 1);
                qops.erase(qops.begin() + 1);
            }
        }
    }
    t.all_writes = writes;
    t.tail = qops;
    t.tail_full = qops.empty() || qops.back() != last_vertex_op;
    for (Template::Run& r : t.runs) {
        r.n = static_cast<uint32_t>(r.corners.size());
        r.first = put_words(t, r.corners.data(), r.corners.size());
    }
    if (t.runs.empty()) {
        t.why = "no triangles";
        return false;
    }
    return true;
}


// orig: (none) the template's words per kicked vertex (5): its sources (w0 w1), its colour, (0x002) its culling: on | odd << 1 |
// the strip's bits << 16, the strip's two vertices before it
void put_kv_words(Template& t) {
    std::vector<uint32_t> w;
    for (size_t i = 0; i < t.kv.size(); ++i) {
        const KV& v = t.kv[i];
        const Template::Cull& c = t.cull[i];
        w.insert(w.end(), {v.w0(), v.w1(), v.w2(), (c.on ? 1u : 0u) | (c.odd ? 2u : 0u) | static_cast<uint32_t>(c.ew) << 16, c.a | static_cast<uint32_t>(c.b) << 16});
    }
    if (w.empty()) w.push_back(0);
    t.g_kv = put_words(t, w.data(), w.size());
}

// orig: (none) the template of the instance draw, traced on copies of the start's state `st` (layout `L`)
std::unique_ptr<Template> trace(const VUState& st, uint32_t start, const Layout& L, vu1::ProgramFn fn) {
    auto t = std::make_unique<Template>();
    t->start = start;
    t->l0 = L.l0;
    t->n = L.n;
    auto fail = [&](const std::string& w) {
        t->ok = false;
        t->why = w;
        return std::move(t);
    };
    char buf[240];
    // the two tagged runs, and the real one
    Kicks k1, k2, k3;
    std::vector<std::pair<uint32_t, uint32_t>> r1, r2, r3;
    auto s1 = std::make_unique<VUState>(st);
    tag_inputs(*s1, L, 1);
    const auto pre1 = std::make_unique<VUState>(*s1);
    run_start(*s1, start, fn, nullptr, k1, &r1);
    auto s2 = std::make_unique<VUState>(st);
    tag_inputs(*s2, L, 2);
    const auto pre2 = std::make_unique<VUState>(*s2);
    run_start(*s2, start, fn, nullptr, k2, &r2);
    auto s3 = std::make_unique<VUState>(st);
    run_start(*s3, start, fn, nullptr, k3, &r3);
    std::vector<std::array<Q4, 3>> v1, v2, v3;
    std::vector<Op> ops2, ops3;
    std::vector<uint16_t> xa3;
    std::string why;
    if (!parse_kicks(k1, r1, t->ops, v1, why)) return fail(why);
    if (!parse_kicks(k2, r2, ops2, v2, why) || !parse_kicks(k3, r3, ops3, v3, why, &xa3)) return fail(why);
    // (0x002: the culling's ADC words taken off the runs' vertices, the real run's kept to check the culling against)
    std::vector<uint32_t> f3(v3.size());
    for (size_t i = 0; i < v3.size(); ++i) f3[i] = v3[i][2][3];
    if (start == 0x002) {
        Consts kr;
        consts_at(st, L.inst, kr);
        const uint32_t ft = ftoi4(fb(kFogTag));
        for (auto* v : {&v1, &v2, &v3})
            for (auto& x : *v)
                if (x[2][3] == adc_word(v == &v3 ? kr.f : ft)) x[2][3] = v == &v3 ? kr.f : ft;
    }
    if (ops2.size() != t->ops.size() || ops3.size() != t->ops.size() || v1.size() != v2.size() || v1.size() != v3.size() || k1.size() != k2.size() ||
        k1.size() != k3.size())
        return fail("the traces kick otherwise");
    for (size_t i = 0; i < ops2.size(); ++i) {
        const Op &a = t->ops[i], &c = ops2[i], &e = ops3[i];
        if (a.kind != c.kind || a.kind != e.kind || (a.kind != OpKind::Vertex && (a.addr != c.addr || a.addr != e.addr))) return fail("the traces' packets differ");
        if (a.kind == OpKind::Vertex) continue;
        // (the tags and A+D: the skeleton's, as memory held them before the start, in lanes x y z)
        const Q4 m = q4(st.mem.data(), a.addr);
        for (int l = 0; l < 3; ++l)
            if (a.w[static_cast<size_t>(l)] != m[static_cast<size_t>(l)] || c.w[static_cast<size_t>(l)] != m[static_cast<size_t>(l)] ||
                e.w[static_cast<size_t>(l)] != m[static_cast<size_t>(l)])
                return fail("a tag or A+D the start writes");
    }
    t->kicks = static_cast<uint32_t>(k1.size());
    // the sources' tags as the program works them out (run 1: P.w of qword s prime(s), Q 1 / prime(s), P.x 65536 s)
    Consts c1, c2;
    consts_at(*pre1, L.inst, c1);
    consts_at(*pre2, L.inst, c2);
    std::vector<uint32_t> tw(3 * L.n);
    for (uint32_t s = 1; s <= L.n; ++s)
        for (int l = 0; l < 3; ++l) tw[3 * (s - 1) + static_cast<uint32_t>(l)] = w32(pre1->mem.data(), L.l0 + s - 1, l);
    const SlotData d1{tw.data(), nullptr};
    std::vector<uint32_t> qv(L.n + 1);  // run 1's Q per source (plain)
    std::unordered_map<uint32_t, uint32_t> by_y;
    for (uint32_t s = 0; s <= L.n; ++s) {
        qv[s] = q_of(c1, d1, s, false);
        const uint32_t y = ftoi4(mulr(fb(67108864.0f), qv[s]));
        if (by_y.count(y) != 0) return fail("two sources' Q alike");
        by_y[y] = s;
    }
    const uint32_t f1 = ftoi4(fb(kFogTag));
    for (size_t i = 0; i < v1.size(); ++i) {
        KV v;
        const auto& a = v1[i];
        // Y = FTOI4(2^26 Q) names Q's source; X = FTOI4(65536 s Q) the position's
        const auto it = by_y.find(a[2][1]);
        if (it == by_y.end()) {
            std::snprintf(buf, sizeof buf, "kicked vertex %zu: no source's Q gives its Y %08x", i, a[2][1]);
            return fail(buf);
        }
        v.q = static_cast<uint16_t>(it->second);
        const uint32_t Q = qv[v.q];
        const double est = static_cast<double>(static_cast<int32_t>(a[2][0])) / 16.0 / (65536.0 * static_cast<double>(vun::f_of(Q)));
        int ps = -1;
        for (int64_t s = std::max<int64_t>(1, static_cast<int64_t>(est) - 2); s <= static_cast<int64_t>(est) + 2 && s <= static_cast<int64_t>(L.n) && ps < 0; ++s)
            if (ftoi4(mulr(fb(65536.0f * static_cast<float>(s)), Q)) == a[2][0]) ps = static_cast<int>(s);
        if (ps < 0 || a[2][2] != ftoi4(mulr(0, Q))) {
            std::snprintf(buf, sizeof buf, "kicked vertex %zu: no source's position gives its X %08x (Z %08x)", i, a[2][0], a[2][2]);
            return fail(buf);
        }
        v.pos = static_cast<uint16_t>(ps);
        if (a[2][3] != f1) {
            std::snprintf(buf, sizeof buf, "kicked vertex %zu: F %08x not the fog's (%08x)", i, a[2][3], f1);
            return fail(buf);
        }
        if (a[1][1] != 0x41 || a[1][2] != 0x42 || a[1][3] != 0x43 || a[1][0] < 1 || a[1][0] > L.ncol) {
            std::snprintf(buf, sizeof buf, "kicked vertex %zu: its colour %08x %08x %08x %08x not the instance's", i, a[1][0], a[1][1], a[1][2], a[1][3]);
            return fail(buf);
        }
        v.col = static_cast<uint16_t>(a[1][0]);
        // STQ = UV Q1: s = s_uv Q1, t 0, q = (prime(s_uv) - 1) Q1 (Q1 tried the Q's first, then every source's)
        int us = -1, q1s = -1, found = 0;
        for (uint32_t k = 0; k <= L.n + 1 && found < 2; ++k) {
            const uint32_t qs = k == 0 ? v.q : k - 1;
            if (k != 0 && qs == v.q) continue;
            const double e = static_cast<double>(vun::f_of(a[0][0])) / static_cast<double>(vun::f_of(qv[qs]));
            if (!(e > 0.5 && e < static_cast<double>(L.n) + 1.5)) continue;
            for (int64_t s = std::max<int64_t>(1, static_cast<int64_t>(e) - 1); s <= static_cast<int64_t>(e) + 1 && s <= static_cast<int64_t>(L.n); ++s)
                if (mulr(fb(static_cast<float>(s)), qv[qs]) == a[0][0] && mulr(fb(static_cast<float>(prime(static_cast<uint32_t>(s)) - 1)), qv[qs]) == a[0][2]) {
                    if (found == 0 || k == 0) {
                        us = static_cast<int>(s);
                        q1s = static_cast<int>(qs);
                    }
                    ++found;
                }
            if (k == 0 && found != 0) break;  // (the Q's own: taken)
        }
        if (found == 0 || a[0][1] != mulr(0, qv[static_cast<size_t>(q1s)])) {
            std::snprintf(buf, sizeof buf, "kicked vertex %zu: STQ %08x %08x %08x of no source's UV and Q", i, a[0][0], a[0][1], a[0][2]);
            return fail(buf);
        }
        if (found > 1 && q1s != v.q) {
            std::snprintf(buf, sizeof buf, "kicked vertex %zu: STQ of two sources' UV and Q", i);
            return fail(buf);
        }
        v.uv = static_cast<uint16_t>(us);
        v.q1 = static_cast<uint16_t>(q1s);
        t->kv.push_back(v);
    }
    // run 2 (m 4): which sources morph (position A m + B, A the qword before), each vertex's three tried
    std::vector<int8_t> morph(L.n + 1, -1);
    morph[0] = 0;
    const SlotData d2{tw.data(), nullptr};
    for (size_t i = 0; i < v2.size(); ++i) {
        KV& v = t->kv[i];
        const auto& c = v2[i];
        int hits = 0;
        KV best = v;
        for (int h = 0; h < 8; ++h) {
            KV x = v;
            x.pm = (h & 1) != 0;
            x.qm = (h & 2) != 0;
            x.q1m = (h & 4) != 0;
            if ((x.pm && x.pos < 2) || (x.qm && x.q < 2) || (x.q1m && x.q1 < 2)) continue;
            if ((morph[x.pos] >= 0 && morph[x.pos] != x.pm) || (morph[x.q] >= 0 && morph[x.q] != x.qm) || (morph[x.q1] >= 0 && morph[x.q1] != x.q1m)) continue;
            if ((x.pos == x.q && x.pm != x.qm) || (x.pos == x.q1 && x.pm != x.q1m) || (x.q == x.q1 && x.qm != x.q1m)) continue;
            VOut o;
            const Q4 cc = {x.col, 0x41, 0x42, 0x43};
            std::vector<Q4> cv(x.col, cc);
            const SlotData dd{tw.data(), cv.data()};
            kick_vertex(x, c2, dd, o);
            bool same = true;
            for (int l = 0; l < 3; ++l) same = same && o.stq[l] == c[0][static_cast<size_t>(l)] && o.xyzf[l] == c[2][static_cast<size_t>(l)];
            if (same) {
                if (hits == 0) best = x;
                ++hits;
            }
        }
        if (hits == 0) {
            std::snprintf(buf, sizeof buf, "kicked vertex %zu: run 2's of no morphing", i);
            return fail(buf);
        }
        if (hits > 1 && (best.pm || best.qm || best.q1m)) {
            std::snprintf(buf, sizeof buf, "kicked vertex %zu: run 2's of two morphings", i);
            return fail(buf);
        }
        v = best;
        morph[v.pos] = v.pm;
        morph[v.q] = v.qm;
        morph[v.q1] = v.q1m;
    }
    // the Q the program leaves: its last DIV's
    {
        int es = -1;
        for (uint32_t s = 0; s <= L.n && es < 0; ++s)
            if (qv[s] == fb(s1->q)) es = static_cast<int>(s);
        if (es < 0) return fail("the Q the program leaves of no source");
        t->endq = static_cast<uint16_t>(es);
        t->endq_m = false;
        if (es >= 2 && q_of(c2, d2, static_cast<uint32_t>(es), false) != fb(s2->q)) {
            if (q_of(c2, d2, static_cast<uint32_t>(es), true) != fb(s2->q)) return fail("the Q the program leaves of no morphing");
            t->endq_m = true;
        }
    }
    uint32_t maxs = t->endq;
    for (const KV& v : t->kv) {
        maxs = std::max({maxs, static_cast<uint32_t>(v.pos), static_cast<uint32_t>(v.q), static_cast<uint32_t>(v.q1), static_cast<uint32_t>(v.uv)});
        t->ncol = std::max<uint32_t>(t->ncol, v.col);
    }
    // the list's qwords the kicks depend on: up to the highest source, unless poisoning the rest changes the kicks (then all)
    t->ext = maxs;
    if (t->ext < L.n) {
        auto s4 = std::make_unique<VUState>(*pre1);
        for (uint32_t q = L.l0 + t->ext; q < L.l0 + L.n; ++q)
            for (int l = 0; l < 4; ++l) put(*s4, q, l, 0x4b7f00f0u + static_cast<uint32_t>(l));
        Kicks k4;
        run_start(*s4, start, fn, nullptr, k4);
        bool same = k4.size() == k1.size();
        for (size_t i = 0; same && i < k1.size(); ++i) same = k4[i] == k1[i];
        if (!same) t->ext = L.n;
    }
    t->list.resize(16 * static_cast<size_t>(t->ext));
    for (uint32_t q = 0; q < t->ext; ++q) std::memcpy(&t->list[16 * q], &st.mem[((L.l0 + q) & 0x3ff) << 4], 16);
    for (const Op& o : t->ops)
        if (o.kind != OpKind::Vertex) t->skel.emplace_back(static_cast<uint16_t>((o.addr - L.buf) & 0x3ff), q4(st.mem.data(), o.addr));
    {  // (a vertex's three qwords follow its tag, or the vertex before it, in the kick: STQ RGBAQ XYZF2)
        uint32_t at = 0;
        for (const Op& o : t->ops) {
            if (o.kind != OpKind::Vertex) {
                at = o.addr + 1u;
                continue;
            }
            t->rgbaq.emplace_back(static_cast<uint16_t>((at + 1u - L.buf) & 0x3ff), t->kv[o.kv].col);
            at += 3;
        }
    }
    // the template's list (real), checked on the real run: its kicks worked out from the template as the program kicked them
    t->lw.resize(3 * static_cast<size_t>(maxs));
    for (uint32_t s = 1; s <= maxs; ++s)
        for (int l = 0; l < 3; ++l) t->lw[3 * (s - 1) + static_cast<uint32_t>(l)] = w32(st.mem.data(), L.l0 + s - 1, l);
    {
        Consts k;
        consts_at(st, L.inst, k);
        std::vector<Q4> col(t->ncol);
        for (uint32_t c = 0; c < t->ncol; ++c) col[c] = q4(st.mem.data(), L.inst + kInstColours + c);
        const SlotData d{t->lw.data(), col.data()};
        for (size_t i = 0; i < v3.size(); ++i) {
            VOut o;
            kick_vertex(t->kv[i], k, d, o);
            bool same = true;
            for (int l = 0; l < 3; ++l) same = same && o.stq[l] == v3[i][0][static_cast<size_t>(l)];
            for (int l = 0; l < 4; ++l) same = same && o.rgba[l] == v3[i][1][static_cast<size_t>(l)] && o.xyzf[l] == v3[i][2][static_cast<size_t>(l)];
            if (!same) {
                std::snprintf(buf, sizeof buf, "the real run: kicked vertex %zu not what its sources give", i);
                return fail(buf);
            }
        }
        if (q_of(k, d, t->endq, t->endq_m) != fb(s3->q)) return fail("the real run: the Q it leaves not the last DIV's");
        // (0x002) the culling's table (VU1 qwords 30..: the strips' count, per strip its end x, start z, bits w; the qword after
        // them the loop loads too), each strip's triangles' closing vertices; checked on the real run's ADC words
        t->cull.assign(t->kv.size(), {});
        if (start == 0x002) {
            const uint8_t* m = st.mem.data();
            const uint32_t cnt = w32(m, 30, 0) & 0xffff;
            if (cnt == 0 || cnt > 200) return fail("a culling table of no strips");
            for (uint32_t q = 30; q <= 31 + cnt; ++q) t->cullq.push_back(q4(m, q));
            std::unordered_map<uint32_t, uint16_t> at;  // (a kicked vertex's XYZF2, buffer-relative)
            for (size_t i = 0; i < xa3.size(); ++i) at[(xa3[i] - L.buf) & 0x3ff] = static_cast<uint16_t>(i);
            for (uint32_t j = 0; j < cnt; ++j) {
                const Q4& e = t->cullq[1 + j];
                const uint32_t x = e[0] & 0xffff, z = e[2] & 0xffff, ew = e[3] & 0xffff;
                if (x <= z + 9 || (x - z - 9) % 6 != 0) return fail("a culling strip of another length");
                const uint32_t ntri = (x - z - 9) / 3;
                for (uint32_t tr = 0; tr < ntri; ++tr) {
                    const uint32_t sa = z + 3 + 3 * tr;
                    const auto ia = at.find(sa), ib = at.find(sa + 3), ic = at.find(sa + 6);
                    if (ia == at.end() || ib == at.end() || ic == at.end()) return fail("a culled triangle's vertex not kicked");
                    Template::Cull& c = t->cull[ic->second];
                    if (c.on) return fail("a vertex two strips' triangles close");
                    c.on = true;
                    c.odd = (tr & 1) != 0;
                    c.a = ia->second;
                    c.b = ib->second;
                    c.ew = static_cast<uint16_t>(ew);
                    ++t->culls;
                }
            }
            for (size_t i = 0; i < v3.size(); ++i) {
                const Template::Cull& c = t->cull[i];
                bool adc = false;
                if (c.on) {
                    VOut a, b2, cc;
                    kick_vertex(t->kv[c.a], k, d, a);
                    kick_vertex(t->kv[c.b], k, d, b2);
                    kick_vertex(t->kv[i], k, d, cc);
                    adc = cull_test(c.odd, cull_bits(k.cs, c.ew), a.xyzf[0], a.xyzf[1], b2.xyzf[0], b2.xyzf[1], cc.xyzf[0], cc.xyzf[1]);
                }
                if (f3[i] != (adc ? adc_word(k.f) : k.f)) {
                    std::snprintf(buf, sizeof buf, "the real run: kicked vertex %zu's F %08x not the culling's (%s)", i, f3[i], adc ? "culled" : "kept");
                    return fail(buf);
                }
            }
        }
    }
    // what the kicks read of each qword's x y z
    t->role.assign(maxs + 1, 2);
    for (const KV& v : t->kv) t->role[v.uv] = 1;
    auto fixed = [&](uint32_t s, bool morph) {
        t->role[s] = 0;
        if (morph && s >= 2) t->role[s - 1] = 0;  // (A, the qword before)
    };
    for (const KV& v : t->kv) {
        fixed(v.pos, v.pm);
        fixed(v.q, v.qm);
        fixed(v.q1, v.q1m);
    }
    fixed(t->endq, t->endq_m);
    t->role[0] = 0;
    {  // (the qwords of no source: their x y z poisoned, the kicks the same, else such a qword is kept in the identity; all of
       // them at once, then one by one)
        auto poisoned = [&](uint32_t only) {
            auto s5 = std::make_unique<VUState>(*pre1);
            bool any = false;
            for (uint32_t s = 1; s <= maxs; ++s)
                if (t->role[s] == 2 && (only == 0 || s == only)) {
                    any = true;
                    for (int l = 0; l < 3; ++l) put(*s5, L.l0 + s - 1, l, 0x4b7f00f0u + static_cast<uint32_t>(l));
                }
            if (!any) return false;
            Kicks k5;
            run_start(*s5, start, fn, nullptr, k5);
            return k5 != k1;
        };
        if (poisoned(0)) {
            for (uint32_t s = 1; s <= maxs; ++s)
                if (t->role[s] == 2 && poisoned(s)) t->role[s] = 0;
        }
    }
    t->wonly.assign(t->ext + 1, 0);
    for (uint32_t s = 1; s <= maxs && s <= t->ext; ++s) t->wonly[s] = t->role[s] == 2;
    put_kv_words(*t);
    std::vector<uint32_t> w = t->lw;
    if (w.empty()) w.push_back(0);
    t->g_lw = put_words(*t, w.data(), w.size());
    if (!plan_of(*t)) return t;
    t->ok = true;
    return t;
}

// orig: (none) a template made from `base` whose list qwords `dyn` come from the record (its own words in g_words)
// (and the skeleton's entries `ad` A+D whose data come from the draw)
std::unique_ptr<Template> with_dyn(const Template& base, const std::vector<uint16_t>& dyn, const std::vector<uint16_t>& ad) {
    auto t = std::make_unique<Template>(base);
    t->words.clear();
    t->dyn = dyn;
    t->dyn_at.assign(t->role.size(), -1);
    for (size_t j = 0; j < dyn.size(); ++j) {
        t->dyn_at[dyn[j]] = static_cast<int16_t>(j);
        t->wonly[dyn[j]] = 1;
    }
    t->skel_dyn.assign(t->skel.size(), -1);
    t->nad = static_cast<uint32_t>(ad.size());
    for (size_t j = 0; j < ad.size(); ++j) t->skel_dyn[ad[j]] = static_cast<int16_t>(j);
    put_kv_words(*t);
    std::vector<uint32_t> w = t->lw;
    if (w.empty()) w.push_back(0);
    t->g_lw = put_words(*t, w.data(), w.size());
    w.assign(t->role.size(), 0);
    for (size_t j = 0; j < dyn.size(); ++j) w[dyn[j] - 1u] = static_cast<uint32_t>(j + 1);
    t->g_dmap = dyn.empty() ? -1 : static_cast<int32_t>(put_words(*t, w.data(), w.size()));
    if (!plan_of(*t)) return nullptr;  // (the base's plan, its writes of the draw's values marked)
    return t;
}

// orig: (none) a write's value: the template's, or the draw's (wval's register carrying its index)
uint64_t wval(uint32_t reg, uint64_t v, const std::vector<uint64_t>& ad) { return (reg >> 16) != 0 ? ad[(reg >> 16) - 1u] : v; }
// orig: (none) the draw's A+D values (`ad`) of template `t` from the buffer at `buf`
void ad_values(const Template& t, const uint8_t* m, uint32_t buf, std::vector<uint64_t>& ad) {
    ad.assign(t.nad, 0);
    for (size_t k = 0; k < t.skel_dyn.size(); ++k)
        if (t.skel_dyn[k] >= 0) {
            const uint32_t q = buf + t.skel[k].first;
            ad[static_cast<size_t>(t.skel_dyn[k])] = w32(m, q, 0) | static_cast<uint64_t>(w32(m, q, 1)) << 32;
        }
}
// orig: (none) whether the draw's A+D values rewrite their registers' values where the template's did (its runs then the draw's)
bool same_dedup(const Template& t, const std::vector<uint64_t>& ad) {
    uint64_t last[256];
    bool set[256] = {};
    for (size_t i = 0; i < t.all_writes.size(); ++i) {
        const auto& [r, v0] = t.all_writes[i];
        const uint32_t reg = r & 0xff;
        const uint64_t v = wval(r, v0, ad);
        const bool same = set[reg] && last[reg] == v;
        if (same != (t.dedup[i] != 0)) return false;
        last[reg] = v;
        set[reg] = true;
    }
    return true;
}

// orig: (none) the template key's registers: the start, vi2 (the list), the lists' ends (from the buffer before: vi15) and
// kinds. (A template is the buffer's: the kick, its slots, the skeleton from the buffer the start fills, either)
void key_regs(const VUState& st, uint32_t start, std::vector<uint32_t>& r) {
    const int16_t b = st.vi[15];
    r = {start, static_cast<uint16_t>(st.vi[2]), static_cast<uint16_t>(st.vi[5]), static_cast<uint16_t>(st.vi[14])};
    for (int i : {4, 6, 7, 8}) r.push_back(static_cast<uint16_t>(st.vi[static_cast<size_t>(i)] - b));
}

// orig: (none) whether the start's words are those template `t` was made of: the list's (of a qword from the record, or of one
// whose x y z the kicks do not read: its w only), the skeleton's (an A+D of the draw's data: its register), (0x002) the culling
// table's as the loop reads them (0x3bd ILW.x of qword 30, 0x3cb / 0x3dd / 0x3e2 MTIR of a strip's z w x: their low 16 bits; its
// y and the qword after the last strip, which the loop loads too, are not read)
bool same_words(const Template& t, const uint8_t* m, const Layout& L) {
    if (L.l0 + t.ext > 0x400) return false;
    for (uint32_t q = 0; q < t.ext;) {
        if (q + 1 < t.wonly.size() && t.wonly[q + 1] != 0) {
            if (std::memcmp(m + ((L.l0 + q) << 4) + 12, &t.list[16 * q + 12], 4) != 0) return false;
            ++q;
            continue;
        }
        uint32_t e = q + 1;  // (a run of qwords compared whole)
        while (e < t.ext && !(e + 1 < t.wonly.size() && t.wonly[e + 1] != 0)) ++e;
        if (std::memcmp(m + ((L.l0 + q) << 4), &t.list[16 * q], 16 * (e - q)) != 0) return false;
        q = e;
    }
    for (size_t k = 0; k < t.skel.size(); ++k) {
        const auto& [off, q] = t.skel[k];
        const bool d = k < t.skel_dyn.size() && t.skel_dyn[k] >= 0;  // (an A+D of the draw's data: its register)
        if (std::memcmp(m + (((L.buf + off) & 0x3ff) << 4) + (d ? 8 : 0), q.data() + (d ? 2 : 0), d ? 4 : 12) != 0) return false;
    }
    if (t.nad != 0) {
        std::vector<uint64_t> ad;
        ad_values(t, m, L.buf, ad);
        if (!same_dedup(t, ad)) return false;
    }
    if (!t.cullq.empty()) {
        if (((w32(m, 30, 0) ^ t.cullq[0][0]) & 0xffff) != 0) return false;
        for (size_t k = 1; k + 1 < t.cullq.size(); ++k)
            for (int l : {0, 2, 3})
                if (((w32(m, static_cast<uint32_t>(30 + k), l) ^ t.cullq[k][static_cast<size_t>(l)]) & 0xffff) != 0) return false;
    }
    return true;
}

// orig: (none) the list qwords (their x y z) and the skeleton's A+D (with `t`'s own from the draw) a start's words differ from
// `t`'s in, when they differ in nothing else (false: in something else: a qword's w, a tag, a register, a qword past the sources)
bool words_change(const Template& t, const uint8_t* m, const Layout& L, std::vector<uint16_t>& dyn, std::vector<uint16_t>& ad) {
    if (!t.ok || t.role.empty() || L.l0 + t.ext > 0x400) return false;
    Template probe;  // (the culling table compared as same_words compares it)
    probe.cullq = t.cullq;
    if (!same_words(probe, m, L)) return false;
    dyn = t.dyn;
    for (uint32_t q = 0; q < t.ext; ++q) {
        const uint32_t s = q + 1;
        if (std::memcmp(m + ((L.l0 + q) << 4), &t.list[16 * q], 16) == 0) continue;
        if (std::memcmp(m + ((L.l0 + q) << 4) + 12, &t.list[16 * q + 12], 4) != 0) return false;
        if (s < t.wonly.size() && t.wonly[s] != 0) continue;
        if (s >= t.role.size()) return false;
        dyn.push_back(static_cast<uint16_t>(s));
    }
    std::sort(dyn.begin(), dyn.end());
    ad.clear();
    size_t si = 0;
    for (const Op& o : t.ops) {
        if (o.kind == OpKind::Vertex) continue;
        const size_t k = si++;
        const bool was = k < t.skel_dyn.size() && t.skel_dyn[k] >= 0;
        const auto& [off, q] = t.skel[k];
        const uint8_t* at = m + (((L.buf + off) & 0x3ff) << 4);
        if (std::memcmp(at + 8, q.data() + 2, 4) != 0) return false;
        if (!was && std::memcmp(at, q.data(), 8) == 0) continue;
        if (o.kind != OpKind::Ad || (q[2] & 0xff) == 0x00) return false;  // (a tag, PRIM: the plan's own)
        ad.push_back(static_cast<uint16_t>(k));
    }
    return (dyn.size() != t.dyn.size() || ad.size() != t.nad) && dyn.size() <= 64 && ad.size() <= 64;
}

void reset_last();

// orig: (none) the templates not drawn for kKeep frames dropped (their words released); a batch the drawing may still draw is a
// frame or two old at most
constexpr uint64_t kKeep = 600, kSweepEvery = 120;
void sweep(uint64_t now) {
    for (auto it = g_templates.begin(); it != g_templates.end();) {
        auto& bucket = it->second;
        for (size_t i = 0; i < bucket.size();) {
            Template& t = *bucket[i];
            if (t.used + kKeep >= now) {
                ++i;
                continue;
            }
            for (const auto& [at, n] : t.words) g_words.release(at, n);
            reset_last();
            bucket.erase(bucket.begin() + static_cast<std::ptrdiff_t>(i));
            ++g_st.dropped;
            --g_st.live;
        }
        it = bucket.empty() ? g_templates.erase(it) : std::next(it);
    }
}

// orig: (none) the template of the instance draw (interned by the words it read; traced when none is, or made from one whose
// list qwords' x y z or A+D data alone differ: words_change)
const Template* template_for(const VUState& st, uint32_t start, const Layout& L, vu1::ProgramFn fn) {
    const uint8_t* m = st.mem.data();
    const uint64_t now = mrp::frame_serial();
    static uint64_t swept = 0;
    if (now >= swept + kSweepEvery) {
        swept = now;
        sweep(now);
    }
    std::vector<uint32_t> regs;
    key_regs(st, start, regs);
    // (the key: the registers, the list's first qword and the w of the next three: not the x y z a template may take from the
    // draw)
    uint64_t h = 0x2545f4914f6cdd1dull;
    for (uint32_t v : regs) h = mix(h, v);
    for (int l = 0; l < 4; ++l) h = mix(h, w32(m, L.l0, l));
    for (uint32_t q = 1; q < std::min<uint32_t>(L.n, 4); ++q) h = mix(h, w32(m, L.l0 + q, 3));
    auto& bucket = g_templates[h];
    for (const auto& t : bucket) {
        if (t->regs != regs || !same_words(*t, m, L)) continue;
        t->used = now;
        return t.get();
    }
    ++g_st.lookups_missed;
    if (bucket.size() >= 256) return nullptr;
    std::unique_ptr<Template> t;
    std::vector<uint16_t> dyn, ad;
    for (const auto& b : bucket)
        if (b->regs == regs && words_change(*b, m, L, dyn, ad)) {
            t = with_dyn(*b, dyn, ad);
            if (t) {  // (the draw's A+D values must keep the runs)
                std::vector<uint64_t> v;
                ad_values(*t, m, L.buf, v);
                if (!same_dedup(*t, v)) t.reset();
            }
            if (t) {
                ++g_st.derived;
                break;
            }
        }
    if (!t) {
        t = trace(st, start, L, fn);
        t->regs = regs;
        if (!t->ok) {
            ++g_st.traced_fail;
            note("a template not traced: " + t->why);
            // (a failed one matches its list and registers only: no skeleton known)
            t->ext = std::min<uint32_t>(L.n, 4);
            t->list.assign(m + (L.l0 << 4), m + ((L.l0 + t->ext) << 4));
            t->skel.clear();
            t->cullq.clear();
            t->dyn.clear();
            t->dyn_at.clear();
            t->wonly.clear();
            t->skel_dyn.clear();
            t->nad = 0;
        }
    }
    ++g_st.templates;
    g_st.live_max = std::max(g_st.live_max, ++g_st.live);
    t->used = now;
    bucket.push_back(std::move(t));
    return bucket.back().get();
}

// ---- an instance draw's inputs, its batch ----

struct Inputs {
    uint32_t start = 0, inst = 0;
    const Template* t = nullptr;
    Consts k;
    std::vector<Q4> col;
    std::vector<uint32_t> lw;  // (a template with list words from the record) its list's x y z, the draw's in them
    std::vector<uint64_t> ad;  // (a template with A+D values from the draw) those values
    SlotData data() const { return SlotData{lw.empty() ? t->lw.data() : lw.data(), col.data()}; }
};
// orig: (none) the instance draw's inputs; false (`why`): left to the program
bool read_inputs(const VUState& st, uint32_t start, vu1::ProgramFn fn, Inputs& in, const char*& why) {
    in.start = start;
    Layout L;
    if (!layout_of(st, L, why)) return false;
    in.inst = L.inst;
    const uint8_t* m = st.mem.data();
    if (w32(m, L.inst + 4, 1) != 0x80) {  // (0x15f: the colours rewritten with the alpha first, 0x43a)
        why = "an alpha not 0x80";
        return false;
    }
    in.t = template_for(st, start, L, fn);
    if (in.t == nullptr) {
        why = "too many templates of one key";
        return false;
    }
    if (!in.t->ok) {
        why = in.t->why.c_str();
        return false;
    }
    consts_at(st, L.inst, in.k);
    if ((in.k.f & 0x8000) != 0) {
        why = "a fog with ADC";
        return false;
    }
    in.col.resize(in.t->ncol);
    for (uint32_t c = 0; c < in.t->ncol; ++c) in.col[c] = q4(m, L.inst + kInstColours + c);
    if (in.t->nad != 0) ad_values(*in.t, m, L.buf, in.ad);
    if (!in.t->dyn.empty()) {
        in.lw = in.t->lw;
        for (uint16_t s : in.t->dyn)
            for (int l = 0; l < 3; ++l) in.lw[3 * (s - 1u) + static_cast<uint32_t>(l)] = w32(m, L.l0 + s - 1u, l);
    }
    return true;
}

struct TieBatch : gs::HostBatch {
    const Template* t = nullptr;
    std::shared_ptr<mrp::FrameWords> rec;
    uint32_t rec_off = 0;
    uint32_t verify_base = ~0u;  // (mode 3) its first vertex's slot in the check buffer
};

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


// orig: (none) the record: the constants, the colours, the x y z of the list qwords the draws change (dyn)
void make_record(const Inputs& in, std::vector<uint32_t>& r) {
    const uint32_t nc = in.t->ncol;
    const size_t at = r.size();
    r.resize(at + in.t->rec_words());
    uint32_t* w = r.data() + at;
    std::memcpy(w, in.k.rows, 64);
    w[16] = in.k.m, w[17] = in.k.f, w[18] = in.k.startq, w[19] = in.k.cs;
    for (uint32_t c = 0; c < nc; ++c) {
        const Q4& q = in.col[c];
        w[kRecHead + c] = (q[0] & 0xff) | ((q[1] & 0xff) << 8) | ((q[2] & 0xff) << 16) | ((q[3] & 0xff) << 24);
    }
    uint32_t* d = w + kRecHead + nc;
    for (uint16_t s : in.t->dyn)
        for (uint32_t l = 0; l < 3; ++l) *d++ = in.lw[3 * (s - 1u) + l];
}

// orig: (none) the registers of the drawing state of each run of the template's stream, the GS's registers now before it
void run_states(const gs::Gs& gs, const Inputs& in, std::vector<RunState>& out) {
    const Template& T = *in.t;
    out.resize(T.runs.size());
    const uint64_t* r0 = gs.regs();
    for (size_t k = 0; k < T.runs.size(); ++k) {
        RunState& o = out[k];
        for (size_t i = 0; i < sizeof kStateRegs; ++i) o[i] = r0[kStateRegs[i]];
        for (const auto& [reg, v] : T.runs[k].writes)
            for (size_t i = 0; i < sizeof kStateRegs; ++i)
                if (kStateRegs[i] == (reg & 0x7f)) o[i] = wval(reg, v, in.ad);
    }
}

// orig: (none) the batch of a draw start: its groups (the drawing state of each run), its segments in the kicks' order; false
// (`why`): a state the batch does not draw
bool make_batch(gs::Gs& gs, const Inputs& in, TieBatch& b, const char*& why, bool records = true) {
    b.kind = kKind;
    b.t = in.t;
    const Template& T = *in.t;
    uint64_t regs0[0x80];
    std::memcpy(regs0, gs.regs(), sizeof regs0);
    for (const Template::Run& r : T.runs) {
        uint64_t regs[0x80];
        std::memcpy(regs, regs0, sizeof regs);
        for (const auto& [reg, v] : r.writes) regs[reg & 0x7f] = wval(reg, v, in.ad);
        gs::HostBatch::Group g;
        const bool hg = gs.host_group(regs, g);
        if (!hg) {
            why = "FST";
            return false;
        }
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
        b.segs.push_back({gi, 0, 1, r.first, r.n});
    }
    if (T.runs.size() > 1) ++g_st.multi_run;
    if (!records) return true;
    b.rec = mrp::frame_words();
    b.rec_off = static_cast<uint32_t>(b.rec->words.size());
    make_record(in, b.rec->words);
    for (gs::HostBatch::Segment& sg : b.segs) sg.a = b.rec_off;
    return true;
}

// orig: (none) (0x002) a kicked vertex's XYZF2 X and Y (kick_vertex's), worked out once per draw (`xy`: per kicked vertex, ~0 not yet)
void xy_of(const Inputs& in, const SlotData& d, uint32_t kv, std::vector<uint64_t>& xy, uint32_t& x, uint32_t& y) {
    if (xy[kv] == ~0ull) {
        const KV& v = in.t->kv[kv];
        uint32_t p[3], P[4];
        pos_of(in.k, d, v.pos, v.pm, p);
        xform(in.k.rows, p, P);
        const uint32_t q = v.q == v.pos && v.qm == v.pm ? divq(kOne, P[3]) : q_of(in.k, d, v.q, v.qm);
        xy[kv] = ftoi4(mulr(P[0], q)) | static_cast<uint64_t>(ftoi4(mulr(P[1], q))) << 32;
    }
    x = static_cast<uint32_t>(xy[kv]);
    y = static_cast<uint32_t>(xy[kv] >> 32);
}
// orig: (none) (0x002) whether the culling loop gives kicked vertex `kv` ADC (cull_test on the vertices the program has; `xy`
// the draw's X / Y found so far, or null)
bool culled(const Inputs& in, uint32_t kv, std::vector<uint64_t>* xy = nullptr) {
    const Template& t = *in.t;
    if (t.cull.empty() || !t.cull[kv].on) return false;
    const Template::Cull& c = t.cull[kv];
    std::vector<uint64_t> own;
    if (xy == nullptr) {
        own.assign(t.kv.size(), ~0ull);
        xy = &own;
    }
    const SlotData d = in.data();
    uint32_t xa, ya, xb, yb, xc, yc;
    xy_of(in, d, c.a, *xy, xa, ya);
    xy_of(in, d, c.b, *xy, xb, yb);
    xy_of(in, d, kv, *xy, xc, yc);
    return cull_test(c.odd, cull_bits(in.k.cs, c.ew), xa, ya, xb, yb, xc, yc);
}

// orig: (none) the kicks of the draw start as the program sends them (the CPU's). `tail`: as one stream (for gif_state_only)
void build_kicks(const Inputs& in, std::vector<std::vector<Q4>>& out, bool tail = false) {
    out.clear();
    const Template& t = *in.t;
    const SlotData d = in.data();
    size_t si = 0;
    for (size_t k = 0; k < t.ops.size(); ++k) {
        const Op& o = t.ops[k];
        if (o.first || out.empty()) {
            if (!tail || out.empty()) out.emplace_back();
        }
        auto& pk = out.back();
        if (o.kind != OpKind::Vertex) {
            pk.push_back(o.w);
            const size_t sk = si++;
            if (sk < t.skel_dyn.size() && t.skel_dyn[sk] >= 0) {  // (the draw's A+D data)
                const uint64_t v = in.ad[static_cast<size_t>(t.skel_dyn[sk])];
                pk.back()[0] = static_cast<uint32_t>(v);
                pk.back()[1] = static_cast<uint32_t>(v >> 32);
            }
            continue;
        }
        VOut v{};
        kick_vertex(t.kv[o.kv], in.k, d, v);
        if (culled(in, o.kv)) v.xyzf[3] = adc_word(in.k.f);
        pk.push_back({v.stq[0], v.stq[1], v.stq[2], 0});
        pk.push_back({v.rgba[0], v.rgba[1], v.rgba[2], v.rgba[3]});
        pk.push_back({v.xyzf[0], v.xyzf[1], v.xyzf[2], v.xyzf[3]});
    }
}

// orig: (none) the GS's registers as the kicks leave them, read by the replica (gif_state_only): the stream's register writes in
// order (PRIM by PRE and the A+D, as one A+D packet), then the vertex queue it leaves (worked out); the whole stream when the
// queue does not end with its last vertex
void gs_state_after(gs::Gs& gs, const Inputs& in) {
    const Template& t = *in.t;
    if (t.tail_full) {
        Kicks pk;
        build_kicks(in, pk, true);
        gs.gif_state_only(reinterpret_cast<const uint8_t*>(pk[0].data()), static_cast<uint32_t>(pk[0].size()));
        return;
    }
    std::vector<Q4> s;
    s.reserve(t.all_writes.size() + 2 + 3 * t.tail.size());
    s.push_back({static_cast<uint32_t>(t.all_writes.size()), 1u << 28, 0xe, 0});
    for (const auto& [reg, v0] : t.all_writes) {
        const uint64_t v = wval(reg, v0, in.ad);
        s.push_back({static_cast<uint32_t>(v), static_cast<uint32_t>(v >> 32), reg & 0xff, 0});
    }
    s.push_back({static_cast<uint32_t>(t.tail.size()) | 0x8000u, 3u << 28, 0x412, 0});
    const SlotData d = in.data();
    for (uint16_t k : t.tail) {
        VOut v;
        kick_vertex(t.kv[t.ops[k].kv], in.k, d, v);
        s.push_back({v.stq[0], v.stq[1], v.stq[2], 0});
        s.push_back({v.rgba[0], v.rgba[1], v.rgba[2], v.rgba[3]});
        s.push_back({v.xyzf[0], v.xyzf[1], v.xyzf[2], v.xyzf[3]});
    }
    gs.gif_state_only(reinterpret_cast<const uint8_t*>(s.data()), static_cast<uint32_t>(s.size()));
}

// orig: (none) the replica's primitives of the batch (as Gs::vertex_kick makes them of the kicks): the CPU expansion
// (`culls`: the culled triangles too, flagged)
void expand(const Inputs& in, const TieBatch& b, std::vector<gs::Primitive>& out, std::vector<uint8_t>* culls = nullptr) {
    const Template& t = *in.t;
    const SlotData d = in.data();
    for (const auto& sg : b.segs) {
        const gs::HostBatch::Group& g = b.groups[sg.group];
        const float ox = static_cast<float>(bits(g.st.xyoffset, 0, 16)), oy = static_cast<float>(bits(g.st.xyoffset, 32, 16));
        for (uint32_t c = 0; c + 2 < sg.d; c += 3) {
            const bool cut = culled(in, g_words.data()[sg.c + c + 2]);  // (ADC on the closing vertex: no triangle)
            if (cut && culls == nullptr) continue;
            if (culls != nullptr) culls->push_back(cut ? 1 : 0);
            gs::Primitive p;
            p.type = 3;
            p.st = g.st;
            p.vu = true;
            for (uint32_t k = 0; k < 3; ++k) {
                const uint32_t kv = g_words.data()[sg.c + c + k];
                VOut v;
                kick_vertex(t.kv[kv], in.k, d, v);
                gs::Vertex x;
                x.x = (static_cast<float>(v.xyzf[0] & 0xffff) - ox) / 16.0f;
                x.y = (static_cast<float>(v.xyzf[1] & 0xffff) - oy) / 16.0f;
                x.z = (v.xyzf[2] >> 4) & 0xffffff;
                x.fog = static_cast<uint8_t>((v.xyzf[3] >> 4) & 0xff);
                x.r = static_cast<uint8_t>(v.rgba[0] & 0xff);
                x.g = static_cast<uint8_t>(v.rgba[1] & 0xff);
                x.b = static_cast<uint8_t>(v.rgba[2] & 0xff);
                x.a = static_cast<uint8_t>(v.rgba[3] & 0xff);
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
            p.mip_n = g.mip_n;
            for (int m = 0; m < g.mip_n; ++m) {
                p.mip_tex0[m] = g.mip_tex0[m];
                p.mip_tex[m] = g.mip_tex[m];
            }
            out.push_back(std::move(p));
        }
    }
}


// ---- the VU1 state the instance draw leaves ----

// orig: (none) what the plain instance draw (0x000 -> 0x141..) leaves that later starts read, by hand (shown by mode 2): vf21
// rotated (0x001 MR32); the lists' ends rebased on the buffer (0x150..0x158: vi1 = base - vi15, vi15 = base, vi4 vi6 vi7 vi8
// + vi1); vf27 the instance's qword 4, vf30.z its qword 5's z, vf30.w 0 (0x000, 0x143 FTOI0), vi9 the alpha; the end
// (0x3b4..0x3bc): vi12 = vf30.w, vi1 the buffer, vf22 rotated (MR32), vf23.y 0, vi2 48, vi3 the next instance; Q the last
// DIV's. In memory, the kicked vertices' RGBAQ (their colours, as the program stores them in the buffer): a later start reads
// such a qword where its own data is not unpacked anew (a shrub A start 0x063 after a tie's draw in level 1's end scene, its
// kick taking a colour the tie's buffer left; shown by mode 2). The STQ and XYZF2 qwords no later start was found reading.
void skip_state(VUState& st, const Inputs& in) {
    const uint32_t buf = st.vf[21].u[1] & 0x3ffu;
    for (const auto& [off, col] : in.t->rgbaq) std::memcpy(&st.mem[((buf + off) & 0x3ffu) << 4], in.col[col - 1u].data(), 16);
    const VUVector o21 = st.vf[21];
    st.vf[21].u[0] = o21.u[1];
    st.vf[21].u[1] = o21.u[2];
    st.vf[21].u[2] = o21.u[3];
    st.vf[21].u[3] = o21.u[0];
    const int16_t base = static_cast<int16_t>(st.vf[21].u[0] & 0xffff);
    const int16_t d = static_cast<int16_t>(base - st.vi[15]);
    st.vi[15] = base;
    for (int i : {4, 6, 7, 8}) st.vi[static_cast<size_t>(i)] = static_cast<int16_t>(st.vi[static_cast<size_t>(i)] + d);
    const uint8_t* m = st.mem.data();
    for (int l = 0; l < 4; ++l) st.vf[27].u[l] = w32(m, in.inst + 4, l);
    st.vf[30].u[2] = w32(m, in.inst + 5, 2);
    st.vf[30].u[3] = 0;
    st.vi[9] = static_cast<int16_t>(w32(m, in.inst + 4, 1));
    st.vi[12] = 0;
    st.vi[1] = base;
    const VUVector o22 = st.vf[22];
    st.vf[22].u[0] = o22.u[1];
    st.vf[22].u[1] = o22.u[2];
    st.vf[22].u[2] = o22.u[3];
    st.vf[22].u[3] = o22.u[0];
    st.vf[23].u[1] = 0;
    st.vi[2] = 48;
    st.vi[3] = static_cast<int16_t>(st.vf[22].u[0]);
    st.q = vun::f_of(q_of(in.k, in.data(), in.t->endq, in.t->endq_m));
    if (in.start == 0x002) {
        // the culling's (0x002: vf30.w FTOI0 of 1, 0x3b8 to the loop 0x3bd..0x3fb): its table walked (vi13 its end, vi12 one past,
        // vf9 the qword after the last strip), vi10 / vi11 the last strip's end, vi9 its bits, vf10 x the vi4 kept, w the ADC word
        const Template& t = *in.t;
        const uint32_t cnt = t.cullq[0][0] & 0xffff;
        const Q4& last = t.cullq[cnt];
        st.vf[30].u[3] = 1;
        st.vi[13] = static_cast<int16_t>(31 + cnt);
        st.vi[12] = static_cast<int16_t>(32 + cnt);
        for (int l = 0; l < 4; ++l) st.vf[9].u[l] = w32(m, 31 + cnt, l);
        st.vi[10] = st.vi[11] = static_cast<int16_t>(base + static_cast<int16_t>(last[0] & 0xffff));
        st.vi[9] = static_cast<int16_t>(cull_bits(in.k.cs, last[3] & 0xffff));
        st.vf[10].u[0] = static_cast<uint32_t>(static_cast<int32_t>(st.vi[4]));
        st.vf[10].u[3] = adc_word(in.k.f);
    }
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
    bool mo = false;
    int shown = 0;
    for (uint32_t q = 0; q < 0x400; ++q) {
        if (std::memcmp(&a.mem[q * 16], &b.mem[q * 16], 16) == 0) continue;
        bool in_out = false;
        for (const auto& [lo, n] : out) in_out = in_out || ((q - lo) & 0x3ff) < n;
        if (in_out) mo = true;
        else if (shown++ < 3) {
            std::snprintf(nm, sizeof nm, "mem %03x", q);
            d.push_back(nm);
        }
    }
    if (mo) d.push_back("mem (the kicks' packets)");
}

// orig: (none) two kicks as the GS reads them (the PACKED registers' bits it takes; the rest whole): equal?
bool same_for_gs(const std::vector<Q4>& a, const std::vector<Q4>& b) {
    if (a.size() != b.size()) return false;
    size_t i = 0;
    while (i < a.size()) {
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
    std::unique_ptr<VUState> alt, sync;
} g_prop;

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
// orig: (none) (mode 2) a later start on both states: its kicks compared
void prop_start(uint32_t start, vu1::ProgramFn fn, const Kicks& real_kicks, const VUState& real_before) {
    ++g_st.prop_starts;
    Kicks ak;
    const auto before = std::make_unique<VUState>(*g_prop.alt);
    run_start(*g_prop.alt, start, fn, nullptr, ak);
    g_st.prop_kicks += real_kicks.size();
    bool same = ak.size() == real_kicks.size();
    for (size_t k = 0; same && k < ak.size(); ++k) same = same_for_gs(ak[k], real_kicks[k]);
    if (!same) {
        ++g_st.prop_kick_differ;
        ++g_st.prop_by_start[start];
        char buf[160];
        std::snprintf(buf, sizeof buf, "a later start (%03x) kicks otherwise from the state the batches leave: %zu kicks, %zu", start, ak.size(), real_kicks.size());
        note(buf);
        // (which of the differing registers decides it: each taken from the real state alone)
        std::string dec;
        for (int r = 0; r < 16 + 32 * 4 + 4 + 8; ++r) {
            auto t = std::make_unique<VUState>(*before);
            std::string nm;
            if (r < 16) {
                if (t->vi[static_cast<size_t>(r)] == real_before.vi[static_cast<size_t>(r)]) continue;
                t->vi[static_cast<size_t>(r)] = real_before.vi[static_cast<size_t>(r)];
                nm = "vi" + std::to_string(r);
            } else if (r < 16 + 128) {
                const int f = (r - 16) / 4, l = (r - 16) % 4;
                if (t->vf[static_cast<size_t>(f)].u[l] == real_before.vf[static_cast<size_t>(f)].u[l]) continue;
                t->vf[static_cast<size_t>(f)].u[l] = real_before.vf[static_cast<size_t>(f)].u[l];
                nm = "vf" + std::to_string(f) + "." + "xyzw"[l];
            } else if (r < 16 + 128 + 4) {
                const int l = r - 144;
                if (t->acc.u[l] == real_before.acc.u[l]) continue;
                t->acc.u[l] = real_before.acc.u[l];
                nm = std::string("acc.") + "xyzw"[l];
            } else {
                switch (r - 148) {
                case 0: t->q = real_before.q; nm = "q"; break;
                case 1: t->i = real_before.i; nm = "i"; break;
                case 2: t->p = real_before.p; nm = "p"; break;
                case 3: t->r = real_before.r; nm = "r"; break;
                case 4: t->macflag = real_before.macflag; t->mac_visible = real_before.mac_visible; nm = "mac"; break;
                case 5: t->statusflag = real_before.statusflag; t->status_visible = real_before.status_visible; nm = "status"; break;
                case 6: t->clipflag = real_before.clipflag; nm = "clip"; break;
                default: t->clip_visible = real_before.clip_visible; nm = "clip (as FCxxx see it)"; break;
                }
            }
            Kicks k2;
            run_start(*t, start, fn, nullptr, k2);
            bool same2 = k2.size() == real_kicks.size();
            for (size_t k = 0; same2 && k < k2.size(); ++k) same2 = same_for_gs(k2[k], real_kicks[k]);
            if (same2) dec += " " + nm;
        }
        note("  the register alone that makes the kicks the same:" + (dec.empty() ? std::string(" none") : dec));
    }
}


void report();

// orig: (none) (mode 2) an instance draw checked: the program runs (its kicks to the GS), the batch made of the same inputs compared
bool check_draw(vu1::Vu1& vu, uint32_t start, vu1::ProgramFn fn, const std::function<void(uint32_t)>& kick, const Inputs& in, bool inputs_ok) {
    gs::Gs& gs = gs::gs_global();
    const auto pre = std::make_unique<VUState>(vu.st);
    TieBatch b;
    const char* why = "";
    const bool batch_ok = inputs_ok && make_batch(gs, in, b, why, false);
    if (inputs_ok && !batch_ok) ++g_st.fallback[why];
    if (g_prop.on) {
        prop_merge(vu.st);
        if (batch_ok) {
            Inputs ai;
            const char* awhy = "";
            if (!read_inputs(*g_prop.alt, start, fn, ai, awhy) || ai.t != in.t || ai.inst != in.inst || ai.col != in.col || std::memcmp(&ai.k, &in.k, sizeof ai.k) != 0) {
                ++g_st.prop_batch_differ;
                note("a draw start's batch, from the state the batches leave, is another");
                Kicks ak;
                run_start(*g_prop.alt, start, fn, nullptr, ak);
            } else {
                skip_state(*g_prop.alt, ai);
            }
        } else {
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
    if (!batch_ok) {
        if (g_prop.on) prop_after(vu.st);
        return true;
    }
    ++g_st.checked;
    {  // the GS's state the batch leaves (its stream read for its writes) against the kicks'
        const gs::Gs::RegState real = gs.reg_state();
        gs.set_reg_state(gs_before);
        gs_state_after(gs, in);
        const gs::Gs::RegState mine = gs.reg_state();
        gs.set_reg_state(real);
        auto same_v = [](const gs::Vertex& a, const gs::Vertex& c) {
            return std::memcmp(&a.x, &c.x, 4) == 0 && std::memcmp(&a.y, &c.y, 4) == 0 && a.z == c.z && a.r == c.r && a.g == c.g && a.b == c.b && a.a == c.a &&
                   std::memcmp(&a.q, &c.q, 4) == 0 && std::memcmp(&a.s, &c.s, 4) == 0 && std::memcmp(&a.t, &c.t, 4) == 0 && std::memcmp(&a.u, &c.u, 4) == 0 &&
                   std::memcmp(&a.v, &c.v, 4) == 0 && a.fog == c.fog;
        };
        bool same = std::memcmp(mine.regs, real.regs, sizeof real.regs) == 0 && same_v(mine.cur, real.cur) && mine.queue.size() == real.queue.size() &&
                    mine.tag_left == real.tag_left && mine.tag_flg == real.tag_flg && mine.tag_nreg == real.tag_nreg && mine.tag_reg == real.tag_reg;
        for (size_t q = 0; same && q < real.queue.size(); ++q) same = same_v(mine.queue[q], real.queue[q]);
        ++g_st.gs_state_checked;
        if (!same) {
            ++g_st.gs_state_differ;
            int r = -1;
            for (int k = 0; k < 0x80 && r < 0; ++k)
                if (mine.regs[k] != real.regs[k]) r = k;
            char buf[160];
            std::snprintf(buf, sizeof buf, "the GS's state after a batch is not the kicks' (register %02x; queue %zu / %zu)", r, mine.queue.size(), real.queue.size());
            note(buf);
        }
    }
    // the kicks: the CPU's against the program's
    Kicks mine;
    build_kicks(in, mine);
    if (mine.size() != kicks.size()) {
        ++g_st.kick_count_differ;
        char buf[120];
        std::snprintf(buf, sizeof buf, "instance draw %03x instance %03x: %zu kicks, the program %zu", start, in.inst, mine.size(), kicks.size());
        note(buf);
    }
    for (size_t i = 0; i < mine.size() && i < kicks.size(); ++i) {
        ++g_st.kicks;
        g_st.kick_qwords += kicks[i].size();
        if (!same_for_gs(mine[i], kicks[i])) {
            ++g_st.kick_differ;
            for (size_t q = 0; q < mine[i].size() && q < kicks[i].size(); ++q)
                if (mine[i][q] != kicks[i][q]) {
                    char buf[260];
                    std::snprintf(buf, sizeof buf, "instance draw %03x instance %03x kick %zu qword %zu: %08x %08x %08x %08x, the program's %08x %08x %08x %08x", start, in.inst, i, q,
                                  mine[i][q][0], mine[i][q][1], mine[i][q][2], mine[i][q][3], kicks[i][q][0], kicks[i][q][1], kicks[i][q][2], kicks[i][q][3]);
                    note(buf);
                    break;
                }
        }
    }
    // the triangles: the batch's (the CPU expansion) against the replica's primitives of the kicks
    std::vector<gs::Primitive> want;
    expand(in, b, want);
    g_st.prims += want.size();
    if (want.size() != n1 - n0) {
        ++g_st.prim_count_differ;
        char buf[120];
        std::snprintf(buf, sizeof buf, "instance draw %03x instance %03x: %zu triangles, the replica %zu", start, in.inst, want.size(), n1 - n0);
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
            std::snprintf(buf, sizeof buf, "instance draw %03x instance %03x: triangle %zu differs (the replica's at %.2f %.2f, the batch's %.2f %.2f)", start, in.inst, i,
                          g.v.empty() ? 0.0 : g.v[0].x, g.v.empty() ? 0.0 : g.v[0].y, w.v[0].x, w.v[0].y);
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
        if (!g_prop.on) {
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
uniform int uKv, uLw, uRec, uStride, uSegN, uDynAt, uDmap;
uniform int uFlat;
uniform int uVerify, uVbase, uFirst;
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
invariant gl_Position;
)";
const char* kVsMain = R"(
int R;  // the instance's record (an instanced segment: uRec + gl_InstanceID uStride)
uint vu_addr(uint a, uint b) { return vu_res(vu_add(vu_cop(a), vu_cop(b))); }
// lane `l` of list qword `s`: the template's, or the record's (a qword the draws change: uDmap's index)
uint lwv(uint s, int l) {
    if (uDmap >= 0) {
        uint j = tw[uDmap + int(s) - 1];
        if (j != 0u) return rw[R + uDynAt + int(j - 1u) * 3 + l];
    }
    return tw[uLw + int(s - 1u) * 3 + l];
}
// the position of list qword `s` (its x y z; morphing: the qword before times m, plus this one)
void pos_of(uint s, uint pm, out uint p[3]) {
    for (int l = 0; l < 3; ++l) p[l] = pm == 0u ? lwv(s, l) : vu_addr(vu_mulr(lwv(s - 1u, l), rw[R + 16]), lwv(s, l));
}
// P = T + R0 x + R1 y + R2 z in the program's order
void xform(uint p[3], out uint P[4]) {
    for (int l = 0; l < 4; ++l) {
        uint acc = vu_mulr(rw[R + 12 + l], 0x3f800000u);
        acc = vu_madd(acc, rw[R + l], p[0]);
        acc = vu_madd(acc, rw[R + 4 + l], p[1]);
        P[l] = vu_madd(acc, rw[R + 8 + l], p[2]);
    }
}
// Q of list qword `s` (0: the Q the program found)
uint qof(uint s, uint pm);
// (0x002) X, Y of kicked vertex `kv` (its XYZF2's)
void xy_of(uint kv, out uint X, out uint Y) {
    int ko = uKv + int(kv) * 5;
    uint d0 = tw[ko];
    uint pos = d0 & 0x7fffu, pm = (d0 >> 15) & 1u, qs = (d0 >> 16) & 0x7fffu, qm = d0 >> 31;
    uint p[3];
    pos_of(pos, pm, p);
    uint P[4];
    xform(p, P);
    uint q = (qs == pos && qm == pm) ? floatBitsToUint(vu_div(0x3f800000u, P[3])) : qof(qs, qm);
    X = vu_ftoi4(vu_mulr(P[0], q));
    Y = vu_ftoi4(vu_mulr(P[1], q));
}
// ITOF4 as the game's thread converts (toward zero), / 16
uint itof4w(uint w) {
    int i = int(w);
    uint m = i < 0 ? uint(-i) : uint(i);
    int b = findMSB(m);
    if (b > 23) m &= ~((1u << uint(b - 23)) - 1u);
    float f = float(m) * 0.0625;
    return floatBitsToUint(i < 0 ? -f : f);
}
uint subw(uint a, uint b) { return vu_res(vu_add(vu_cop(a), -vu_cop(b))); }
// (0x002) the culling loop's test of the strip triangle kicked vertex `kc` closes (tie_mrp.cpp cull_test): true, it has ADC
bool culled(uint kc) {
    int ko = uKv + int(kc) * 5;
    uint c3 = tw[ko + 3];
    if ((c3 & 1u) == 0u) return false;
    uint c4 = tw[ko + 4];
    uint xa, ya, xb, yb, xc, yc;
    xy_of(c4 & 0xffffu, xa, ya);
    xy_of(c4 >> 16, xb, yb);
    xy_of(kc, xc, yc);
    uint e1x = subw(itof4w(xb), itof4w(xa)), e1y = subw(itof4w(yb), itof4w(ya));
    uint e2x = subw(itof4w(xc), itof4w(xb)), e2y = subw(itof4w(yc), itof4w(yb));
    float pr = (c3 & 2u) != 0u ? vu_mul(vu_cop(e2x), vu_cop(e1y)) : vu_mul(vu_cop(e1x), vu_cop(e2y));
    uint pat = ((floatBitsToUint(pr) & 0x80000000u) != 0u ? 0x20u : 0u) | (pr == 0.0 ? 0x02u : 0u);
    uint cs = rw[R + 19], ew = c3 >> 16;
    return pat == ((((cs | ew) & 0xffffu) - ((cs & ew) & 0xffffu)) & 0xffffu);
}
uint qof(uint s, uint pm) {
    if (s == 0u) return rw[R + 18];
    uint p[3];
    pos_of(s, pm, p);
    uint P[4];
    xform(p, P);
    return floatBitsToUint(vu_div(0x3f800000u, P[3]));
}
void main() {
    R = uRec + gl_InstanceID * uStride;
    uint kv = tw[gl_VertexID];
    int ko = uKv + int(kv) * 5;
    uint d0 = tw[ko], d1 = tw[ko + 1];
    uint pos = d0 & 0x7fffu, pm = (d0 >> 15) & 1u, qs = (d0 >> 16) & 0x7fffu, qm = d0 >> 31;
    uint q1s = d1 & 0x7fffu, q1m = (d1 >> 15) & 1u, uv = d1 >> 16;
    uint p[3];
    pos_of(pos, pm, p);
    uint P[4];
    xform(p, P);
    uint q = (qs == pos && qm == pm) ? floatBitsToUint(vu_div(0x3f800000u, P[3])) : qof(qs, qm);
    uint X = vu_ftoi4(vu_mulr(P[0], q));
    uint Y = vu_ftoi4(vu_mulr(P[1], q));
    uint Z = vu_ftoi4(vu_mulr(P[2], q));
    uint f = rw[R + 17];
    uint q1 = (q1s == qs && q1m == qm) ? q : qof(q1s, q1m);
    uint s = vu_mulr(lwv(uv, 0), q1), t = vu_mulr(lwv(uv, 1), q1), h = vu_mulr(lwv(uv, 2), q1);
    int c0 = uFirst + (gl_VertexID - uFirst) / 3 * 3;  // (the triangle's first corner)
    uint cs = uFlat != 0 ? tw[uKv + int(tw[c0 + 2]) * 5 + 2] : tw[ko + 2];
    bool drop = culled(tw[c0 + 2]);
    uint c = rw[R + 20 + int(cs - 1u)];
    // the replica's vertex of the kick (Gs::packed, vertex_kick: the XYOFFSET off; gs_draw.cpp mk)
    precise float x = (float(X & 0xffffu) - uOff.x) / 16.0;
    precise float y = (float(Y & 0xffffu) - uOff.y) / 16.0;
    uint z24 = (Z >> 4) & 0xffffffu;
    uint fog = (f >> 4) & 0xffu;
    float qq = uintBitsToFloat(h);
    if (qq == 0.0) qq = 1.0;
    vColor = vec4(uByte[c & 0xffu], uByte[(c >> 8) & 0xffu], uByte[(c >> 16) & 0xffu], uByte[c >> 24]);
    precise float ss = uintBitsToFloat(s) * uTexWH.x / uTexWH.z, tt = uintBitsToFloat(t) * uTexWH.y / uTexWH.w;
    vTex = vec3(ss, tt, qq);
    vFog = float(fog);
    vClamp = vec4(1.0, 1.0, float(uLaunder), float(uLaunder));
    float d = 0.5;
    if (uDepthMode != 0) {
        double dd;
        if (uDepthMode == 2) {
            dd = clamp(1.0lf - double(uDepthAB.x) * double(z24), 0.0lf, 1.0lf);
        } else {
            double da = double(uDepthAB.x) + double(uDepthAB.y), db = double(uDepthAB.z) + double(uDepthAB.w);
            dd = clamp(da + db * double(z24), 0.0lf, 1.0lf);
        }
        d = float(dd);
        if (double(d) > dd) d = uintBitsToFloat(floatBitsToUint(d) - 1u);
    }
    if (uVerify != 0) {
        int o = (uVbase + gl_InstanceID * uSegN + (gl_VertexID - uFirst)) * 16;
        vw[o] = floatBitsToUint(x);
        vw[o + 1] = floatBitsToUint(y);
        vw[o + 2] = z24;
        vw[o + 3] = c;
        vw[o + 4] = s;
        vw[o + 5] = t;
        vw[o + 6] = floatBitsToUint(qq);
        vw[o + 7] = fog;
        vw[o + 8] = floatBitsToUint(vColor.r);
        vw[o + 9] = floatBitsToUint(vColor.g);
        vw[o + 10] = floatBitsToUint(vColor.b);
        vw[o + 11] = floatBitsToUint(vColor.a);
        vw[o + 12] = floatBitsToUint(ss);
        vw[o + 13] = floatBitsToUint(tt);
        vw[o + 14] = floatBitsToUint(d);
        vw[o + 15] = drop ? 1u : 0u;
    }
    vec2 aPos = vec2(uintBitsToFloat(floatBitsToUint(x) ^ uLaunder), uintBitsToFloat(floatBitsToUint(y) ^ uLaunder));
    float aDepth = uintBitsToFloat(floatBitsToUint(d) ^ uLaunder);
    float yy = uRt != 0 ? aPos.y / uFb.y * 2.0 - 1.0 : 1.0 - aPos.y / uFb.y * 2.0;
    gl_Position = vec4((aPos.x / uFb.x * 2.0 - 1.0) * uScaleX, yy, aDepth * 2.0 - 1.0, 1.0);
    if (drop) gl_Position = vec4(2.0, 2.0, 2.0, 1.0);  // (ADC: outside the clip volume, the triangle not drawn)
}
)";

struct ProgLocs {
    bool table = false;
    GLint kv = -1, lw = -1, rec = -1, stride = -1, dynat = -1, dmap = -1, segn = -1, verify = -1, vbase = -1, first = -1, off = -1, launder = -1, byte = -1, texwh = -1, flat = -1;
};
std::map<unsigned, ProgLocs> g_locs;
GLuint g_vao = 0, g_verify_buf = 0;

constexpr uint32_t kVerifyWords = 16;
struct VerifyFrame {
    std::vector<uint32_t> want;
    uint32_t slots = 0;
} g_vf_make, g_vf_drawn;
bool g_vf_pending = false;

// orig: (none) the drawer of a segment (gs_draw.h BatchDrawer: its group's GS state set, its program in use)
void draw_segment(const gs::HostBatch& hb, size_t si, unsigned prog) {
    RAC3_PROF_ZONE(kMrpTie);  // (the profiler: this drawer's CPU side)
    if (!mrp::layer_shown(mrp::kLayerTie)) return;  // (the debug menu: this layer hidden)
    const TieBatch& b = static_cast<const TieBatch&>(hb);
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
    glUniform1i(L.kv, static_cast<GLint>(b.t->g_kv));
    glUniform1i(L.lw, static_cast<GLint>(b.t->g_lw));
    glUniform1i(L.rec, static_cast<GLint>(sg.a));
    glUniform1i(L.stride, static_cast<GLint>(b.t->rec_words()));
    glUniform1i(L.dynat, static_cast<GLint>(kRecHead + b.t->ncol));
    glUniform1i(L.dmap, static_cast<GLint>(b.t->g_dmap));
    glUniform1i(L.segn, static_cast<GLint>(sg.d));
    glUniform2f(L.off, static_cast<float>(bits(g.st.xyoffset, 0, 16)), static_cast<float>(bits(g.st.xyoffset, 32, 16)));
    const float tw = static_cast<float>(1 << std::min(10u, bits(g.st.tex0, 26, 4))), th = static_cast<float>(1 << std::min(10u, bits(g.st.tex0, 30, 4)));
    glUniform4f(L.texwh, tw, th, tw, th);
    glUniform1i(L.first, static_cast<GLint>(sg.c));
    glUniform1i(L.flat, g.flat ? 1 : 0);
    const bool verify = g_mode == 3 && b.verify_base != ~0u;
    glUniform1i(L.verify, verify ? 1 : 0);
    if (verify) {
        uint32_t slot = b.verify_base;
        for (size_t k = 0; k < si; ++k) slot += b.segs[k].d * b.segs[k].b;
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, g_verify_buf);
        glUniform1i(L.vbase, static_cast<GLint>(slot));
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
                                                    "colour's r", "colour's g", "colour's b", "colour's a", "s (texels)", "t (texels)", "window depth", "culled"};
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

// orig: (none) (mode 3) the CPU's vertices of an instance's batch for the check buffer, in its segments' order (`b` the batch
// they start, or an instance's merged into the batch before)
void verify_add(const Inputs& in, TieBatch& b, bool starts = true) {
    std::vector<gs::Primitive> prims;
    std::vector<uint8_t> culls;
    expand(in, b, prims, &culls);
    if (starts) b.verify_base = g_vf_make.slots;
    for (size_t pi = 0; pi < prims.size(); ++pi) {
        const gs::Primitive& p = prims[pi];
        for (const gs::Vertex& v : p.v) {
            g_vf_make.want.insert(g_vf_make.want.end(), {vun::u_of(v.x), vun::u_of(v.y), v.z,
                                                         static_cast<uint32_t>(v.r) | (static_cast<uint32_t>(v.g) << 8) | (static_cast<uint32_t>(v.b) << 16) |
                                                             (static_cast<uint32_t>(v.a) << 24),
                                                         vun::u_of(v.s), vun::u_of(v.t), vun::u_of(v.q != 0.0f ? v.q : 1.0f), v.fog});
            const float d = bits(p.st.test, 16, 1) == 0 ? 0.5f
                                                         : static_cast<float>(std::clamp(1.0 - (bits(p.st.zbuf, 24, 4) == 0 ? 1.0 / 4294967296.0 : bits(p.st.zbuf, 24, 4) == 1 ? 1.0 / 16777216.0 : 1.0 / 65536.0) *
                                                                                                   static_cast<double>(v.z),
                                                                                           0.0, 1.0));
            g_vf_make.want.insert(g_vf_make.want.end(), {vun::u_of(static_cast<float>(v.r) / 255.0f), vun::u_of(static_cast<float>(v.g) / 255.0f),
                                                         vun::u_of(static_cast<float>(v.b) / 255.0f), vun::u_of(static_cast<float>(v.a) / 255.0f), vun::u_of(v.s),
                                                         vun::u_of(v.t), vun::u_of(d), culls[pi]});
            ++g_vf_make.slots;
        }
    }
}

// orig: (none) (mode 3) the frame's check buffer ready (at the first batch drawn of a frame)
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
    if (g_mode == 3) verify_begin_frame(static_cast<const TieBatch&>(hb).rec);
    draw_segment(hb, si, prog);
}

// orig: (none) the drawer's program and its uniforms
bool gl_init() {
    const std::string vs = std::string(kVsHead) + mrp::kVuGlsl + kVsMain;
    gs::BatchDrawer d;
    d.program = gs::batch_program(vs.c_str());
    if (d.program == 0) return false;
    const GLuint p = d.program;
    ProgLocs& L = g_locs[p];
    L.kv = glGetUniformLocation(p, "uKv");
    L.lw = glGetUniformLocation(p, "uLw");
    L.rec = glGetUniformLocation(p, "uRec");
    L.stride = glGetUniformLocation(p, "uStride");
    L.dynat = glGetUniformLocation(p, "uDynAt");
    L.dmap = glGetUniformLocation(p, "uDmap");
    L.segn = glGetUniformLocation(p, "uSegN");
    L.verify = glGetUniformLocation(p, "uVerify");
    L.vbase = glGetUniformLocation(p, "uVbase");
    L.first = glGetUniformLocation(p, "uFirst");
    L.off = glGetUniformLocation(p, "uOff");
    L.launder = glGetUniformLocation(p, "uLaunder");
    L.byte = glGetUniformLocation(p, "uByte");
    L.texwh = glGetUniformLocation(p, "uTexWH");
    L.flat = glGetUniformLocation(p, "uFlat");
    glUseProgram(p);
    glUniform1ui(L.launder, 0u);
    glUniform1i(L.verify, 0);
    glUniform1i(glGetUniformLocation(p, "uDepthMode"), 0);
    glUseProgram(0);
    glGenVertexArrays(1, &g_vao);
    d.draw = &draw_segment_checked;
    gs::set_batch_drawer(kKind, d);
    return true;
}


// ---- the start hook ----

// orig: (none) (0x002) per run of the template, whether the culling keeps any of its triangles. A run whose triangles it all
// drops is no segment: the replica's runs of one state (which the AFAIL split draws as one: the Z of all, then the colour) are
// then the kicks', in which such a run is not there (the dual check found one pixel otherwise). On the CPU, the run's triangles
// tested until one is kept.
void runs_alive(const Inputs& in, std::vector<uint8_t>& alive) {
    const Template& t = *in.t;
    alive.assign(t.runs.size(), 1);
    if (t.culls == 0) return;
    thread_local std::vector<uint64_t> xy;
    xy.assign(t.kv.size(), ~0ull);
    for (size_t k = 0; k < t.runs.size(); ++k) {
        const auto& c = t.runs[k].corners;
        bool any = false;
        for (size_t i = 2; i < c.size() && !any; i += 3) any = !culled(in, c[i], &xy);
        alive[k] = any ? 1 : 0;
        if (!any) ++g_st.runs_culled;
    }
}
// orig: (none) the segments of runs the culling drops all of taken out of a batch (its segments from `seg0` one per run)
void drop_dead(TieBatch& b, const std::vector<uint8_t>& alive, size_t seg0 = 0) {
    size_t o = seg0;
    for (size_t k = 0; k < alive.size() && seg0 + k < b.segs.size(); ++k)
        if (alive[k] != 0) b.segs[o++] = b.segs[seg0 + k];
    b.segs.resize(o);
}

// orig: (none) a plain instance draw (mode 1 / 3): drawn as a batch, the program not run; false: left to the program
// The batch the last instance draw made, while the next may join it: its template, the GS's drawing states of its runs, the
// local memory's generation (the textures), its groups' indices per run, where its records end
struct Last {
    std::shared_ptr<TieBatch> b;
    const Template* t = nullptr;
    std::vector<RunState> st;
    uint64_t gen = 0;
    std::vector<uint32_t> gi;
    size_t rec_end = 0;
} g_last;
// orig: (none) (a template dropped: the batch the next may join forgotten)
void reset_last() { g_last = Last{}; }

// orig: (none) a plain instance draw (mode 1 / 3): drawn as a batch, the program not run; false: left to the program. An
// instance of the template the last batch drew, nothing kicked since, the same drawing states (and textures), joins it: an
// instance more in its segment (instanced: its record the next) when the template has one run, else its segments added.
bool draw_start(vu1::Vu1& vu, const Inputs& in) {
    gs::Gs& gs = gs::gs_global();
    std::vector<RunState> st;
    run_states(gs, in, st);
    std::vector<uint8_t> alive;
    runs_alive(in, alive);
    const auto& prims = gs.primitives();
    if (g_last.b && g_last.t == in.t && g_last.gen == gs.generation() && !prims.empty() && prims.back().type == 9 && prims.back().batch.get() == g_last.b.get() &&
        g_last.st == st && !g_last.b->rec->sealed) {
        TieBatch& b = *g_last.b;
        std::vector<uint32_t>& rw = b.rec->words;
        const uint32_t at = static_cast<uint32_t>(rw.size());
        if (in.t->runs.size() == 1 && alive[0] == 0) {
            // (all of it culled: nothing drawn)
        } else if (in.t->runs.size() == 1 && at == g_last.rec_end) {
            ++b.segs.back().b;
            make_record(in, rw);
            g_last.rec_end = rw.size();
        } else {
            for (size_t k = 0; k < in.t->runs.size(); ++k)
                if (alive[k] != 0) {
                    b.segs.push_back({g_last.gi[k], at, 1, in.t->runs[k].first, in.t->runs[k].n});
                    ++g_st.segments;
                }
            make_record(in, rw);
            g_last.rec_end = rw.size();
        }
        ++g_st.batched;
        ++g_st.merged;
        if (g_mode == 3) {
            TieBatch one;
            const char* why = "";
            make_batch(gs, in, one, why, false);
            drop_dead(one, alive);
            verify_add(in, one, false);
        }
    } else {
        auto b = std::make_shared<TieBatch>();
        const char* why = "";
        if (!make_batch(gs, in, *b, why)) {
            ++g_st.fallback[why];
            return false;
        }
        ++g_st.batched;
        std::vector<uint32_t> gi;
        for (const auto& sg : b->segs) gi.push_back(sg.group);
        drop_dead(*b, alive);
        g_st.segments += b->segs.size();
        if (!b->segs.empty()) {  // (all of it culled: no batch)
            if (g_mode == 3) verify_add(in, *b);
            gs.add_host_batch(b);
            g_last.b = b;
            g_last.t = in.t;
            g_last.st = std::move(st);
            g_last.gen = gs.generation();
            g_last.gi = std::move(gi);
            g_last.rec_end = b->rec->words.size();
        }
    }
    gs_state_after(gs, in);
    skip_state(vu.st, in);
    return true;
}

// orig: (none) the start hook (vu1::g_start_hook)
bool on_start(vu1::Vu1& vu, uint32_t start, uint64_t hash, vu1::ProgramFn fn, const std::function<void(uint32_t)>& kick) {
    if (g_mode == 1 && !mrp::layer_batches(mrp::kLayerTie)) return g_prev ? g_prev(vu, start, hash, fn, kick) : false;  // (the debug menu: the program's own path)
    const int prog = hash == g_hash_a ? 1 : hash == g_hash_b ? 2 : 0;
    if (prog != 0) ++g_st.starts[{prog, start}];
    if (prog == 1 && (start == 0x000 || start == 0x002)) {
        ++g_st.draws;
        Inputs in;
        const char* why = "";
        const bool ok = read_inputs(vu.st, start, fn, in, why);
        if (!ok) ++g_st.fallback[why];
        if (g_mode == 2) return check_draw(vu, start, fn, kick, in, ok);
        if (ok) g_st.kvs += in.t->kv.size();
        if (g_mode == 4) {
            if (ok) {
                auto b = std::make_shared<TieBatch>();
                if (make_batch(gs::gs_global(), in, *b, why)) {
                    ++g_st.batched;
                    std::vector<uint8_t> alive;
                    runs_alive(in, alive);
                    drop_dead(*b, alive);
                    g_st.segments += b->segs.size();
                    if (!b->segs.empty()) gs::gs_global().add_host_batch(b, true);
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
    if (g_mode == 2 && g_prop.on) {  // (a later start, on both states)
        prop_merge(vu.st);
        Kicks kicks;
        const auto real_before = std::make_unique<VUState>(vu.st);
        run_start(vu.st, start, fn, &kick, kicks);
        prop_start(start, fn, kicks, *real_before);
        prop_after(vu.st);
        return true;
    }
    return g_prev ? g_prev(vu, start, hash, fn, kick) : false;
}

// orig: (none)
void report() {
    const Stats& s = g_st;
    auto u = [](uint64_t v) { return static_cast<unsigned long long>(v); };
    std::string fb;
    for (const auto& [k, n] : s.fallback) fb += " " + k + " x" + std::to_string(n) + ";";
    std::string st;
    char b[64];
    for (const auto& [k, n] : s.starts) {
        std::snprintf(b, sizeof b, " %c %03x:%llu", k.first == 1 ? 'A' : 'B', k.second, u(n));
        st += b;
    }
    std::fprintf(stderr, "[mrp tie] mode %d: the tie programs' starts (by micro address):%s\n", g_mode, st.c_str());
    std::fprintf(stderr,
                 "[mrp tie] %llu instance draws (0x000, 0x002 with the culling): %llu batched (%llu into the batch before; %llu segments, %llu with runs of several states, %llu "
                 "runs the culling drops all of; %llu kicked vertices), %llu templates (%llu not traced, %llu made of another with words from the draw, %llu lookups missed; %llu dropped unused, "
                 "%llu kept, %llu at most); left to the program:%s\n",
                 u(s.draws), u(s.batched), u(s.merged), u(s.segments), u(s.multi_run), u(s.runs_culled), u(s.kvs), u(s.templates), u(s.traced_fail), u(s.derived),
                 u(s.lookups_missed), u(s.dropped), u(s.live), u(s.live_max), fb.empty() ? " none" : fb.c_str());
    if (g_mode == 2) {
        std::fprintf(stderr, "[mrp tie] check: %llu instance draws; kicks %llu (%llu qwords): %llu differ, %llu draws with another count; triangles %llu: %llu differ, %llu draws with another count\n",
                     u(s.checked), u(s.kicks), u(s.kick_qwords), u(s.kick_differ), u(s.kick_count_differ), u(s.prims), u(s.prim_differ), u(s.prim_count_differ));
        std::fprintf(stderr, "[mrp tie] check: the GS's register state after the batch: %llu draws, %llu differ from the kicks'\n", u(s.gs_state_checked),
                     u(s.gs_state_differ));
        std::string left;
        for (const auto& [k, n] : s.state_left) left += " " + k + " x" + std::to_string(n) + ";";
        std::fprintf(stderr, "[mrp tie] check: the VU1 state skip_state leaves differs from the program's after %llu draws:%s\n", u(s.state_starts_differ),
                     left.empty() ? " nowhere" : left.c_str());
        std::string pl;
        for (const auto& [k, n] : s.prop_left) pl += " " + k + " x" + std::to_string(n) + ";";
        std::string ps;
        for (const auto& [k, n] : s.prop_by_start) ps += " " + std::to_string(k) + " x" + std::to_string(n) + ";";
        std::fprintf(stderr,
                     "[mrp tie] check: followed through %llu later starts (%llu kicks): %llu kick differently (%s), %llu draws' batches another; the states the "
                     "same again %llu times; still differing after a start:%s\n",
                     u(s.prop_starts), u(s.prop_kicks), u(s.prop_kick_differ), ps.empty() ? "none" : ps.c_str(), u(s.prop_batch_differ), u(s.prop_cleared),
                     pl.empty() ? " nothing" : pl.c_str());
    }
    if (g_mode == 3)
        std::fprintf(stderr, "[mrp tie] GPU check: %llu frames, %llu vertices, %llu differ from the CPU's\n", u(s.gpu_frames), u(s.gpu_vertices), u(s.gpu_differ));
}

}  // namespace

// orig: (none)
void tie_mrp_install() {
    const char* e = std::getenv("RAC3_MRP_TIE");
    g_mode = e != nullptr ? std::atoi(e) : 1;
    if (g_mode < 1 || g_mode > 4) {
        g_mode = 0;
        return;
    }
    if (const char* ev = std::getenv("RAC3_MRP_TIE_EVERY")) g_every = std::strtoull(ev, nullptr, 10);
    int n = 0;
    const Vu1Program* progs = vu1_programs(n);
    for (int i = 0; i < n; ++i) {
        if (std::strcmp(progs[i].name, "tie A") == 0) g_hash_a = progs[i].hash;
        if (std::strcmp(progs[i].name, "tie B") == 0) g_hash_b = progs[i].hash;
    }
    if (g_hash_a == 0) {
        g_mode = 0;
        return;
    }
    if (g_mode == 4) gs::g_mrp_dual = true;
    if (g_mode != 2 && !gl_init()) {
        std::fprintf(stderr, "[mrp tie] the vertex shader did not build: off\n");
        g_mode = 0;
        return;
    }
    g_prev = vu1::g_start_hook;
    vu1::g_start_hook = &on_start;
    if (g_mode == 1) mrp::layer_switch(mrp::kLayerTie).installed = true;
    std::fprintf(stderr, "[mrp tie] on (mode %d): tie A's instance draws (0x000, 0x002) drawn as batches%s\n", g_mode,
                 g_mode == 2 ? " (checked: the program runs and draws)" : g_mode == 3 ? " (the GPU's vertices checked)" : g_mode == 4 ? " (dual: with the program's kicks, both pictures compared)" : "");
}

// orig: (none)
void tie_mrp_report() {
    if (g_mode == 0) return;
    if (g_mode == 3) verify_frame();
    report();
}

}  // namespace rac3::mrpt
