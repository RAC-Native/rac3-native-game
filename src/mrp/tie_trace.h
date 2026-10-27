// The tie A instance draw's trace (milestones M4, M5; M3c): which list qword feeds each kicked vertex's position, Q, STQ's Q
// and UV, which colour, which positions morph, the culling's triangles (0x002), the words the kicks depend on. Traced on the
// ported program (the generated tie A) run on copies of a VU1 state whose inputs name their source (tie_mrp.h has the model).
// Used by the batch MRP at run time (tie_mrp.cpp: its templates) and by the setup's world exporter on the VU1 state it builds
// from a level's tie class (src/setup/world_trace.cpp), so that both trace the same way; the asset check compares them
// (mrp_asset_check.h). Host code (`// orig: (none)`).
#ifndef RAC3_MRP_TIE_TRACE_H
#define RAC3_MRP_TIE_TRACE_H

#include <formats/world_mrp.h>
#include <runtime/vu/vu1.h>
#include <runtime/vu/vu_native.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace rac3::mrpt {

using Q4 = std::array<uint32_t, 4>;

constexpr uint32_t kOne = 0x3f800000u;
constexpr uint32_t kMaxSrc = 1000;  // the list's qwords a template takes at most (the tags' primes)
// the instance's qwords (tie_mrp.h): 0..3 the rows, 4 the morph factor (x) and the alpha (y), 5 the fog (w), from 6 the colours
constexpr uint32_t kInstColours = 6;
constexpr uint32_t kTop = 966;  // (the program's constants, 966..: the regions below end there at most)

inline uint32_t w32(const uint8_t* mem, uint32_t qw, int lane) {
    uint32_t v;
    std::memcpy(&v, mem + (((qw & 0x3ff) << 4) + 4 * static_cast<uint32_t>(lane)), 4);
    return v;
}
inline Q4 q4(const uint8_t* mem, uint32_t qw) {
    Q4 q;
    std::memcpy(q.data(), mem + ((qw & 0x3ff) << 4), 16);
    return q;
}
inline void put(VUState& st, uint32_t qw, int lane, uint32_t v) { std::memcpy(&st.mem[((qw & 0x3ff) << 4) + 4 * static_cast<uint32_t>(lane)], &v, 4); }
inline uint64_t mix(uint64_t h, uint64_t v) {
    h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
    return h * 0x100000001b3ull;
}
inline uint32_t bits(uint64_t v, int lo, int n) { return static_cast<uint32_t>((v >> lo) & ((1ull << n) - 1)); }
inline uint32_t fb(float f) { return vun::u_of(f); }

// ---- the VU's arithmetic on the CPU (the ports' helpers, vu_native.h: toward zero, flushed) ----

uint32_t res(float f);
uint32_t mulr(uint32_t a, uint32_t b);
uint32_t addr_(uint32_t a, uint32_t b);
uint32_t madd(uint32_t acc, uint32_t a, uint32_t b);
uint32_t divq(uint32_t fs, uint32_t ft);
uint32_t ftoi4(uint32_t v);

// The instance's constants as the program reads them: the rows R0 R1 R2 T, the morph factor m; what it makes of them once: F
// (0x15b / 0x15c FTOI4.w of the fog), and the Q it found at the start
struct Consts {
    uint32_t rows[16] = {};
    uint32_t m = 0, f = 0, startq = 0;
    uint32_t cs = 0;  // (0x002) the culling's bits: the instance's qword 5's z, its low 16 bits (0x3de MTIR)
};
void consts_at(const VUState& st, uint32_t inst, Consts& k);
void xform(const uint32_t* rows, const uint32_t* p, uint32_t P[4]);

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

// What a trace makes of an instance draw (tie_mrp.cpp's template is one, with its plan and its words in the GPU's buffer)
struct TieTrace {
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
    // a UV only (STQ's s t q before Q), 2 nothing (no kicked vertex's source: shown by runs with them poisoned); of a qword the
    // kicks read no x y z of, the identity has its w only (`wonly`, per list qword to `ext`: a position's w is where the program
    // stores the vertex)
    std::vector<uint8_t> role;
    std::vector<uint8_t> wonly;
};

using Kicks = std::vector<std::vector<Q4>>;

// Where the instance draw finds its data (tie_mrp.h): the list from vi2, the instance at vi3 (its colours up to the next
// region), the buffer it fills (vf21.y: the start's MR32 makes it x)
struct Layout {
    uint32_t l0 = 0, n = 0, inst = 0, ncol = 0, buf = 0;
};

// the tagged inputs (run 1 names the sources: m 0; run 2 shows the morphing ones: m 4)
constexpr float kFogTag = 100.25f;
constexpr uint32_t kStartDen = 65537;  // (the Q found: 1 / 65537, no source's)

// The inputs of a kicked vertex: the list's x y z per qword (the template's), the instance's colours
struct SlotData {
    const uint32_t* lw = nullptr;  // 3 per list qword (qword s at 3 (s - 1))
    const Q4* col = nullptr;       // per colour
};

struct VOut {
    uint32_t stq[3], rgba[4], xyzf[4];
};

uint32_t prime(uint32_t n);
void run_start(VUState& st, uint32_t start, vu1::ProgramFn fn, const std::function<void(uint32_t)>* kick, Kicks& kicks,
               std::vector<std::pair<uint32_t, uint32_t>>* ranges = nullptr);
bool layout_of(const VUState& st, Layout& L, const char*& why);
void tag_inputs(VUState& st, const Layout& L, int run);
void pos_of(const Consts& k, const SlotData& d, uint32_t s, bool morph, uint32_t p[3]);
uint32_t q_of(const Consts& k, const SlotData& d, uint32_t s, bool morph);
void kick_vertex(const KV& v, const Consts& k, const SlotData& d, VOut& o);
uint32_t adc_word(uint32_t f);
uint32_t itof4w(uint32_t w);
uint32_t subw(uint32_t a, uint32_t b);
bool cull_test(bool odd, uint32_t bits, uint32_t xa, uint32_t ya, uint32_t xb, uint32_t yb, uint32_t xc, uint32_t yc);
uint32_t cull_bits(uint32_t cs, uint32_t ew);
bool parse_kicks(const Kicks& kicks, const std::vector<std::pair<uint32_t, uint32_t>>& ranges, std::vector<Op>& ops, std::vector<std::array<Q4, 3>>& verts, std::string& why,
                 std::vector<uint16_t>* xaddr = nullptr);
void key_regs(const VUState& st, uint32_t start, std::vector<uint32_t>& r);
// The trace of the instance draw `start` (0x000, 0x002) on the VU1 state `st` before it runs (layout `L`: layout_of), the
// program `fn`. False (`t.why`): not one the templates take (t.ok false).
bool tie_trace(const VUState& st, uint32_t start, const Layout& L, vu1::ProgramFn fn, TieTrace& t);

// The world asset's record of a trace (src/formats/world_mrp.h TieDraw; M3c): what the exporter writes and what the asset check
// compares the game's traces with. `setup` the set-up start before the draw, `buf` the output buffer it fills (Layout::buf).
void tie_draw_of(const TieTrace& t, uint16_t setup, uint32_t buf, mrpw::TieDraw& d);
// Whether two records are the same draw but for their starts and set-up starts (`regs`' start, the vertices' culling, the culling
// table): the exporter's one record of them.
bool tie_same_but_start(const mrpw::TieDraw& a, const mrpw::TieDraw& b);
// Record `d` as the draw start `start` (0x000 / 0x002) has it: its start in `regs`, the culling only for 0x002.
mrpw::TieDraw tie_draw_as(const mrpw::TieDraw& d, uint32_t start);

}  // namespace rac3::mrpt

#endif
