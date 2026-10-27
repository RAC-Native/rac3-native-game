// The moby program's draw start trace (milestone M3; M3d): which slot feeds each kicked vertex's position (and the order of its
// sums), Q, colour, UV and STQ's Q (or two), ADC, the words the program read. Traced on the ported program (the generated moby
// program) run on copies of a VU1 state whose inputs name their source (moby_draw_mrp.h has the model). Used by the batch MRP at
// run time (moby_draw_mrp.cpp: its templates) and by the setup's moby exporter on the VU1 state it builds from a class's packet
// (src/setup/moby_export.cpp), so that both trace the same way; the asset check compares them (mrp_asset_check.h). Host code
// (`// orig: (none)`).
#ifndef RAC3_MRP_MOBY_TRACE_H
#define RAC3_MRP_MOBY_TRACE_H

#include <formats/moby_mrp.h>
#include <runtime/vu/vu1.h>
#include <runtime/vu/vu_native.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace rac3::mrpm {

using Q4 = std::array<uint32_t, 4>;

constexpr uint32_t kOne = 0x3f800000u;
constexpr uint32_t kSlots = 97;  // the program's slots (positions, colours and UVs 97 qwords apart)
// the buffer-relative qwords the program reads (moby_draw_mrp.h)
constexpr uint32_t kColours = 0x60, kUvs = 0xc1;  // + s
constexpr uint32_t kTagAd = 0x123, kTagV = 0x124, kOffset = 0x128, kRows = 0x129, kHeader = 0x12d, kList = 0x12f;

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
uint32_t itof0(uint32_t v);
uint32_t itof12(uint32_t v);
uint32_t ftoi4(uint32_t v);

// The draw's constants as the program reads them: rows R0 R1 R2 T, the offset, the numerator, the fog's floor; and what it
// makes of them once: the fog (vf30.w x 1, FTOI4) without and with ADC
struct Consts {
    uint32_t rows[16] = {};
    uint32_t off[4] = {};
    uint32_t proj = 0, floor = 0, startq = 0;
    uint32_t f = 0, f_adc = 0;
};
void fog_of(Consts& k);
void consts_at(const VUState& st, uint32_t b, Consts& k);
void xform(const uint32_t* rows, const uint32_t* p, int ord, uint32_t P[4]);

// A kicked vertex's sources: the slot whose position it projects (and the order of its sums), the slot whose P.w its Q
// divides by (0: the Q the program found), its colour's and UV's slots, the Q (or two) its STQ is multiplied by, ADC.
struct KV {
    uint8_t pos = 0, pord = 0, q = 0, qord = 0, col = 0, uv = 0, q1 = 0, q1ord = 0, q2 = 0, q2ord = 0;
    bool two = false, adc = false;
    uint32_t w0() const {
        return pos | (static_cast<uint32_t>(pord) << 7) | (static_cast<uint32_t>(q) << 8) | (static_cast<uint32_t>(qord) << 15) | (static_cast<uint32_t>(col) << 16) |
               (static_cast<uint32_t>(uv) << 24);
    }
    uint32_t w1() const {
        return q1 | (static_cast<uint32_t>(q1ord) << 7) | (static_cast<uint32_t>(q2) << 8) | (static_cast<uint32_t>(q2ord) << 15) | (two ? 1u << 16 : 0u) |
               (adc ? 1u << 17 : 0u);
    }
};
enum class OpKind : uint8_t { Tag, Ad, Vertex };
struct Op {
    OpKind kind = OpKind::Tag;
    bool first = false;  // the first qword of a kick
    uint16_t kv = 0;
    Q4 w{};  // (Tag / Ad) as the trace kicked it
};

// What a trace makes of a draw start (moby_draw_mrp.cpp's template is one, with its plan and its words in the GPU's buffer)
struct MobyTrace {
    uint32_t start = 0;
    // the words the program read that decide what it kicks (buffer-relative qword, lane mask, words)
    struct Dep {
        uint16_t qw = 0;
        uint8_t mask = 0xf;
        Q4 w{};
    };
    std::vector<Dep> deps;
    std::vector<Op> ops;
    uint32_t kicks = 0;
    std::vector<KV> kv;
    uint32_t ns = 0;                          // the highest slot read
    std::vector<std::array<uint32_t, 3>> uvf;  // per slot 1..ns: its ITOF12'd UV
    uint8_t endq = 0, endq_ord = 0;          // the Q the program leaves (the slot of its last DIV, 0: the one found)
    bool ok = false;
    std::string why;
};

using Kicks = std::vector<std::vector<Q4>>;

// the tagged inputs' constants (two runs: 1 names the slots, 2 shows the sums' order)
constexpr uint32_t kStartPrime = 1021, kStart2 = 7;
constexpr float kFloorTag = 254.5f;  // (the fog: a value no slot's P.w gives, so a Q divided by it is seen)

// The inputs of a kicked vertex as the template and a draw's data give them: per slot the ITOF0'd position, the colour, the
// ITOF12'd UV
struct SlotData {
    const uint32_t* pos = nullptr;  // 3 per slot (slot s at 3 (s - 1))
    const Q4* col = nullptr;        // per slot
    const std::array<uint32_t, 3>* uv = nullptr;
};

struct VOut {
    uint32_t stq[3], rgba[4], xyzf[4];
};

uint32_t prime(uint32_t n);
void run_start(VUState& st, uint32_t start, vu1::ProgramFn fn, const std::function<void(uint32_t)>* kick, Kicks& kicks,
               std::vector<std::pair<uint32_t, uint32_t>>* ranges = nullptr);
void tag_consts(VUState& st, uint32_t b, int run);
void tag_slots(VUState& st, uint32_t b, int run);
uint32_t q_of(const Consts& k, const SlotData& d, uint8_t slot, uint8_t ord);
void kick_vertex(const KV& v, const Consts& k, const SlotData& d, VOut& o);
bool parse_kicks(const Kicks& kicks, std::vector<Op>& ops, std::vector<std::array<Q4, 3>>& verts, std::string& why);
// The trace of the draw start `start` (0x00e at XTOP, 0x00c at 0x164) at buffer base `b` on the VU1 state `st` before it runs,
// the program `fn`. False (`t.why`): not one the templates take (t.ok false).
bool moby_trace(const VUState& st, uint32_t start, uint32_t b, vu1::ProgramFn fn, MobyTrace& t);

// The moby asset's record of a trace (src/formats/moby_mrp.h Packet: its ops, kicked vertices, the words the program read, the
// Q left; M3d): what the exporter writes and what the asset check compares the game's traces with.
void moby_trace_record(const MobyTrace& t, mrp::Packet& p);

}  // namespace rac3::mrpm

#endif
