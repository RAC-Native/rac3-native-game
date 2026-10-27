// See moby_draw_mrp.h.
#include <mrp/moby_draw_mrp.h>
#include <profiler/host_profiler.h>
#include <mrp/mrp_switches.h>

#include <mrp/moby_mrp.h>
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

namespace rac3::mrpm {

namespace {

using Q4 = std::array<uint32_t, 4>;

constexpr uint32_t kKind = 2;  // the batches' kind (gs_draw.h set_batch_drawer; the shrubs' 1)
constexpr uint32_t kOne = 0x3f800000u;
constexpr uint32_t kSlots = 97;  // the program's slots (positions, colours and UVs 97 qwords apart)
// the buffer-relative qwords the program reads (moby_draw_mrp.h)
constexpr uint32_t kColours = 0x60, kUvs = 0xc1;  // + s
constexpr uint32_t kTagAd = 0x123, kTagV = 0x124, kOffset = 0x128, kRows = 0x129, kHeader = 0x12d, kList = 0x12f;
// a record: R0 R1 R2 T (16), the offset (x y z), the numerator, F, F with ADC, the Q found, the colours' word, then per slot
// its position (ITOF0'd x y z), then per slot its colour (RGBA bytes)
constexpr uint32_t kRecHead = 24;

int g_mode = 0;
uint64_t g_hash = 0;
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
uint32_t itof0(uint32_t v) { return vun::u_of(static_cast<float>(static_cast<int32_t>(v)) * 1.0f); }
uint32_t itof12(uint32_t v) { return vun::u_of(static_cast<float>(static_cast<int32_t>(v)) * (1.0f / 4096.0f)); }
uint32_t ftoi4(uint32_t v) { return vun::ftoi(v, 16.0f); }

// The draw's constants as the program reads them: rows R0 R1 R2 T, the offset, the numerator, the fog's floor; and what it
// makes of them once: the fog (vf30.w x 1, FTOI4) without and with ADC
struct Consts {
    uint32_t rows[16] = {};
    uint32_t off[4] = {};
    uint32_t proj = 0, floor = 0, startq = 0;
    uint32_t f = 0, f_adc = 0;
};
// orig: (none) the fog the program makes (0x288 ADD.w vf30 = T + offset, 0x28c MAX vf24.x, 0x290 MINI vf11.w = 1 + 254;
// per vertex MUL.w vf30 x vf0.w, with ADC ADD.w vf9.w = 1 + 3071, FTOI4)
void fog_of(Consts& k) {
    uint32_t f = addr_(k.rows[15], k.off[3]);
    f = vun::fmax_u(f, k.floor);
    f = vun::fmin_u(f, addr_(kOne, fb(254.0f)));
    const uint32_t v = mulr(f, kOne);
    k.f = ftoi4(v);
    k.f_adc = ftoi4(addr_(v, addr_(kOne, fb(3071.0f))));
}
// orig: (none) the constants at buffer base `b`
void consts_at(const VUState& st, uint32_t b, Consts& k) {
    const uint8_t* m = st.mem.data();
    for (uint32_t r = 0; r < 4; ++r)
        for (int l = 0; l < 4; ++l) k.rows[4 * r + static_cast<uint32_t>(l)] = w32(m, b + kRows + r, l);
    for (int l = 0; l < 4; ++l) k.off[l] = w32(m, b + kOffset, l);
    k.proj = w32(m, b + kTagV, 0);
    k.floor = w32(m, b + kTagAd, 0);
    k.startq = fb(st.q);
    fog_of(k);
}
// orig: (none) P = T + R0 x + R1 y + R2 z as the program sums it (MULAw T, then x y z, or z y x), `p` the ITOF0'd position
void xform(const uint32_t* rows, const uint32_t* p, int ord, uint32_t P[4]) {
    for (int l = 0; l < 4; ++l) {
        uint32_t acc = mulr(rows[12 + l], kOne);
        if (ord == 0) {
            acc = madd(acc, rows[l], p[0]);
            acc = madd(acc, rows[4 + l], p[1]);
            P[l] = madd(acc, rows[8 + l], p[2]);
        } else {
            acc = madd(acc, rows[8 + l], p[2]);
            acc = madd(acc, rows[4 + l], p[1]);
            P[l] = madd(acc, rows[l], p[0]);
        }
    }
}

// ---- the templates ----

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
struct Template {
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
    uint32_t g_kv = 0, g_uv = 0;
};

mrp::GpuWords g_words;
std::unordered_map<uint64_t, std::vector<std::unique_ptr<Template>>> g_templates;

struct Stats {
    uint64_t starts[16] = {};
    uint64_t draws = 0, batched = 0, segments = 0, multi_run = 0, kvs = 0, triangles = 0;
    uint64_t templates = 0, traced_fail = 0, lookups_missed = 0;
    std::map<std::string, uint64_t> fallback;
    // mode 3
    uint64_t checked = 0, kicks = 0, kick_qwords = 0, kick_differ = 0, kick_count_differ = 0, vertex_lanes_differ = 0;
    uint64_t prims = 0, prim_differ = 0, prim_count_differ = 0;
    uint64_t state_starts_differ = 0, gs_state_checked = 0, gs_state_differ = 0;
    std::map<std::string, uint64_t> state_left;
    uint64_t prop_starts = 0, prop_kick_differ = 0, prop_batch_differ = 0, prop_cleared = 0, prop_kicks = 0;
    std::map<std::string, uint64_t> prop_left;
    std::map<uint32_t, uint64_t> prop_by_start;
    int notes = 0;
    // mode 4
    uint64_t gpu_vertices = 0, gpu_differ = 0, gpu_frames = 0;
};
Stats g_st;

// orig: (none)
void note(const std::string& s) {
    if (g_st.notes >= 40) return;
    ++g_st.notes;
    std::fprintf(stderr, "[mrp moby] %s\n", s.c_str());
}

// ---- the trace ----

// the n-th prime (n >= 1)
uint32_t prime(uint32_t n) {
    static std::vector<uint32_t> p;
    if (p.empty())
        for (uint32_t v = 2; p.size() < 256; ++v) {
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

// the tagged inputs' constants (two runs: 1 names the slots, 2 shows the sums' order)
constexpr uint32_t kStartPrime = 1021, kStart2 = 7;
const float kFloorTag = 254.5f;  // (the fog: a value no slot's P.w gives, so a Q divided by it is seen)
void tag_consts(VUState& st, uint32_t b, int run) {
    const float r1[16] = {65536.0f, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1.0f, 0, 1048576.0f, 0, 1.0f};
    const float t24 = 16777216.0f;
    const float r2[16] = {t24, 0, -t24, t24, 1.0f, 0, t24, 1.0f, -t24, 0, 1.0f, -t24, 0, 1048576.0f, 0, 2.0f};
    const float* r = run == 1 ? r1 : r2;
    for (uint32_t k = 0; k < 4; ++k)
        for (int l = 0; l < 4; ++l) put(st, b + kRows + k, l, fb(r[4 * k + static_cast<uint32_t>(l)]));
    for (int l = 0; l < 4; ++l) put(st, b + kOffset, l, 0);
    put(st, b + kTagV, 0, kOne);
    put(st, b + kTagAd, 0, fb(kFloorTag));
    st.q = vun::f_of(divq(kOne, fb(static_cast<float>(run == 1 ? kStartPrime : kStart2))));
}
void tag_slots(VUState& st, uint32_t b, int run) {
    for (uint32_t s = 1; s <= kSlots; ++s) {
        const uint32_t p = b + s - 1;
        if (run == 1) {
            put(st, p, 0, s);
            put(st, p, 1, 0);
            put(st, p, 2, prime(s) - 1);
        } else {
            put(st, p, 0, 1);
            put(st, p, 1, 1);
            put(st, p, 2, 1);
        }
        put(st, p, 3, 0);
        const uint32_t c = b + kColours + s;
        put(st, c, 0, run == 1 ? s : 0x101u);
        put(st, c, 1, 0x41);
        put(st, c, 2, 0x42);
        put(st, c, 3, 0x43);
        const uint32_t u = b + kUvs + s;
        put(st, u, 0, run == 1 ? 4096 * s : 4096);
        put(st, u, 1, 0);
        put(st, u, 2, 4096);
    }
}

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
uint32_t q_of(const Consts& k, const SlotData& d, uint8_t slot, uint8_t ord) {
    if (slot == 0) return k.startq;
    uint32_t P[4];
    xform(k.rows, d.pos + 3 * (slot - 1u), ord, P);
    return divq(k.proj, P[3]);
}
// orig: (none) a kicked vertex as the program works it out (0x25c..: MULAw / MADDA / MADD, DIV, MULq, ADD, FTOI4; ITOF12, MULq)
void kick_vertex(const KV& v, const Consts& k, const SlotData& d, VOut& o) {
    uint32_t P[4];
    xform(k.rows, d.pos + 3 * (v.pos - 1u), v.pord, P);
    const uint32_t q = v.q == v.pos && v.qord == v.pord ? divq(k.proj, P[3]) : q_of(k, d, v.q, v.qord);
    for (int l = 0; l < 3; ++l) o.xyzf[l] = ftoi4(addr_(mulr(P[l], q), k.off[l]));
    o.xyzf[3] = v.adc ? k.f_adc : k.f;
    const uint32_t q1 = q_of(k, d, v.q1, v.q1ord);
    const uint32_t q2 = v.two ? q_of(k, d, v.q2, v.q2ord) : 0;
    const auto& uv = d.uv[v.uv - 1u];
    for (int l = 0; l < 3; ++l) {
        o.stq[l] = mulr(uv[static_cast<size_t>(l)], q1);
        if (v.two) o.stq[l] = mulr(o.stq[l], q2);
    }
    const Q4& c = d.col[v.col - 1u];
    for (int l = 0; l < 4; ++l) o.rgba[l] = c[static_cast<size_t>(l)];
}

// orig: (none) the kicks read into ops (tags, A+D, vertices: STQ RGBAQ XYZF2); false: a GS stream of another shape
bool parse_kicks(const Kicks& kicks, std::vector<Op>& ops, std::vector<std::array<Q4, 3>>& verts, std::string& why) {
    for (const auto& pk : kicks) {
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
    auto write = [&](uint32_t reg, uint64_t v) {
        writes.emplace_back(reg, v);
        const auto it = written.find(reg);
        if (it != written.end() && it->second == v) return;
        written[reg] = v;
        ++version;
    };
    uint64_t prim = 0;
    uint32_t run_version = ~0u;
    std::vector<uint16_t> queue, qops;  // (kicked vertices, their ops)
    size_t last_vertex_op = SIZE_MAX;
    for (size_t k = 0; k < t.ops.size(); ++k) {
        const Op& o = t.ops[k];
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
            write(reg, v);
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
        r.first = g_words.append(r.corners.data(), r.corners.size());
    }
    if (t.runs.empty()) {
        t.why = "no triangles";
        return false;
    }
    return true;
}

// orig: (none) the template of the draw start at base `b`, traced on copies of the start's state `st`
std::unique_ptr<Template> trace(const VUState& st, uint32_t start, uint32_t b, vu1::ProgramFn fn) {
    auto t = std::make_unique<Template>();
    t->start = start;
    auto fail = [&](const std::string& w) {
        t->ok = false;
        t->why = w;
        return std::move(t);
    };
    // the two tagged runs
    Kicks k1, k2;
    auto s1 = std::make_unique<VUState>(st);
    tag_slots(*s1, b, 1);
    tag_consts(*s1, b, 1);
    const auto pre1 = std::make_unique<VUState>(*s1);
    run_start(*s1, start, fn, nullptr, k1);
    auto s2 = std::make_unique<VUState>(st);
    tag_slots(*s2, b, 2);
    tag_consts(*s2, b, 2);
    const auto pre2 = std::make_unique<VUState>(*s2);
    run_start(*s2, start, fn, nullptr, k2);
    std::vector<std::array<Q4, 3>> v1, v2;
    std::vector<Op> ops2;
    std::string why;
    if (!parse_kicks(k1, t->ops, v1, why)) return fail(why);
    if (!parse_kicks(k2, ops2, v2, why)) return fail(why);
    if (ops2.size() != t->ops.size() || v1.size() != v2.size() || k1.size() != k2.size()) return fail("the two traces kick otherwise");
    for (size_t i = 0; i < ops2.size(); ++i) {
        const Op &a = t->ops[i], &c = ops2[i];
        // (the A+D tag's w and the qwords past its register the program leaves stale: as the GS reads them)
        if (a.kind != c.kind || (a.kind == OpKind::Tag && (a.w[0] != c.w[0] || a.w[1] != c.w[1] || a.w[2] != c.w[2])) || (a.kind == OpKind::Ad && a.w != c.w))
            return fail("the two traces' tags or A+D differ");
    }
    t->kicks = static_cast<uint32_t>(k1.size());
    // the slots' tags, as the program works them out (run 1: Q of slot s 1 / prime(s); run 2: the order's P)
    Consts c1, c2;
    consts_at(*pre1, b, c1);
    consts_at(*pre2, b, c2);
    std::vector<uint32_t> p1(3 * kSlots), p2(3 * kSlots);
    for (uint32_t s = 1; s <= kSlots; ++s)
        for (int l = 0; l < 3; ++l) {
            p1[3 * (s - 1) + static_cast<uint32_t>(l)] = itof0(w32(pre1->mem.data(), b + s - 1, l));
            p2[3 * (s - 1) + static_cast<uint32_t>(l)] = itof0(1);
        }
    SlotData d1{p1.data(), nullptr, nullptr}, d2{p2.data(), nullptr, nullptr};
    // Q candidates: (slot, order) -> Q; slot 0 the Q found
    auto qtab = [&](const Consts& k, const SlotData& d, uint8_t s, uint8_t o) { return q_of(k, d, s, o); };
    const uint32_t fog_q1 = divq(c1.proj, mulr(vun::fmin_u(vun::fmax_u(addr_(c1.rows[15], c1.off[3]), c1.floor), fb(255.0f)), kOne));
    for (size_t i = 0; i < v1.size(); ++i) {
        KV v;
        const auto& a = v1[i];
        const auto& c = v2[i];
        char buf[200];
        // run 1: Y = FTOI4(2^20 Q) names Q's slot; X = FTOI4(65536 s Q) the position's; STQ q = Q1 (x Q2), s = slot x Q1 (x Q2)
        const uint32_t Y = a[2][1], X = a[2][0];
        int qs = -1;
        for (uint32_t s = 0; s <= kSlots && qs < 0; ++s)
            if (ftoi4(addr_(mulr(fb(1048576.0f), qtab(c1, d1, static_cast<uint8_t>(s), 0)), 0)) == Y) qs = static_cast<int>(s);
        if (qs < 0) {
            std::snprintf(buf, sizeof buf, "kicked vertex %zu: no slot's Q gives its Y %08x%s", i, Y,
                          ftoi4(mulr(fb(1048576.0f), fog_q1)) == Y ? " (the fog's: a DIV of the fog)" : "");
            return fail(buf);
        }
        v.q = static_cast<uint8_t>(qs);
        const uint32_t Q = qtab(c1, d1, v.q, 0);
        int ps = -1;
        for (uint32_t s = 1; s <= kSlots && ps < 0; ++s)
            if (ftoi4(addr_(mulr(fb(65536.0f * static_cast<float>(s)), Q), 0)) == X) ps = static_cast<int>(s);
        if (ps < 0 || a[2][2] != 0) {
            std::snprintf(buf, sizeof buf, "kicked vertex %zu: no slot's position gives its X %08x (Z %08x)", i, X, a[2][2]);
            return fail(buf);
        }
        v.pos = static_cast<uint8_t>(ps);
        if (a[2][3] == c1.f) v.adc = false;
        else if (a[2][3] == c1.f_adc) v.adc = true;
        else {
            std::snprintf(buf, sizeof buf, "kicked vertex %zu: F %08x not the fog's (%08x / %08x)", i, a[2][3], c1.f, c1.f_adc);
            return fail(buf);
        }
        if (a[1][1] != 0x41 || a[1][2] != 0x42 || a[1][3] != 0x43 || a[1][0] < 1 || a[1][0] > kSlots) {
            std::snprintf(buf, sizeof buf, "kicked vertex %zu: its colour %08x %08x %08x %08x not a slot's", i, a[1][0], a[1][1], a[1][2], a[1][3]);
            return fail(buf);
        }
        v.col = static_cast<uint8_t>(a[1][0]);
        // STQ's Q: one slot's, or a product of two (the s lane decides their order)
        const uint32_t sq = a[0][2], ss = a[0][0];
        bool found = false;
        for (uint32_t s = 0; s <= kSlots && !found; ++s)
            if (mulr(kOne, qtab(c1, d1, static_cast<uint8_t>(s), 0)) == sq) {
                v.q1 = static_cast<uint8_t>(s);
                found = true;
            }
        if (!found)
            for (uint32_t s = 0; s <= kSlots && !found; ++s)
                for (uint32_t r = 0; r <= kSlots && !found; ++r)
                    if (mulr(mulr(kOne, qtab(c1, d1, static_cast<uint8_t>(s), 0)), qtab(c1, d1, static_cast<uint8_t>(r), 0)) == sq) {
                        v.q1 = static_cast<uint8_t>(s);
                        v.q2 = static_cast<uint8_t>(r);
                        v.two = true;
                        found = true;
                    }
        if (!found) {
            std::snprintf(buf, sizeof buf, "kicked vertex %zu: STQ's q %08x of no slot's Q", i, sq);
            return fail(buf);
        }
        int us = -1;
        for (uint32_t s = 1; s <= kSlots && us < 0; ++s) {
            uint32_t x = mulr(fb(static_cast<float>(s)), qtab(c1, d1, v.q1, 0));
            if (v.two) x = mulr(x, qtab(c1, d1, v.q2, 0));
            if (x == ss) us = static_cast<int>(s);
        }
        if (us < 0 || a[0][1] != 0) {
            std::snprintf(buf, sizeof buf, "kicked vertex %zu: STQ's s %08x (t %08x) of no slot's UV", i, ss, a[0][1]);
            return fail(buf);
        }
        v.uv = static_cast<uint8_t>(us);
        // run 2: the orders (Q's from Y, the position's from X and Z, STQ's Qs from its q)
        int qo = -1;
        for (uint8_t o = 0; o < 2 && qo < 0; ++o)
            if (ftoi4(addr_(mulr(fb(1048576.0f), qtab(c2, d2, v.q, o)), 0)) == c[2][1]) qo = o;
        if (qo < 0) return fail("a kicked vertex's Q of no order");
        v.qord = static_cast<uint8_t>(v.q == 0 ? 0 : qo);
        const uint32_t Q2 = qtab(c2, d2, v.q, v.qord);
        int po = -1;
        for (uint8_t o = 0; o < 2 && po < 0; ++o) {
            uint32_t P[4];
            xform(c2.rows, p2.data(), o, P);
            if (ftoi4(addr_(mulr(P[0], Q2), 0)) == c[2][0] && ftoi4(addr_(mulr(P[2], Q2), 0)) == c[2][2]) po = o;
        }
        if (po < 0) return fail("a kicked vertex's position of no order");
        v.pord = static_cast<uint8_t>(po);
        found = false;
        for (uint8_t o1 = 0; o1 < 2 && !found; ++o1)
            for (uint8_t o2 = 0; o2 < (v.two ? 2 : 1) && !found; ++o2) {
                uint32_t x = mulr(kOne, qtab(c2, d2, v.q1, o1));
                if (v.two) x = mulr(x, qtab(c2, d2, v.q2, o2));
                if (x == c[0][2]) {
                    v.q1ord = v.q1 == 0 ? 0 : o1;
                    v.q2ord = v.q2 == 0 ? 0 : o2;
                    found = true;
                }
            }
        if (!found) return fail("a kicked vertex's STQ Q of no order");
        t->kv.push_back(v);
    }
    // the Q the program leaves: its last DIV's (run 1: 1 / prime(slot), run 2: the order)
    {
        int es = -1, eo = 0;
        for (uint32_t s = 0; s <= kSlots && es < 0; ++s)
            if (qtab(c1, d1, static_cast<uint8_t>(s), 0) == fb(s1->q)) es = static_cast<int>(s);
        if (es < 0) return fail("the Q the program leaves of no slot");
        if (es != 0) {
            eo = -1;
            for (uint8_t o = 0; o < 2 && eo < 0; ++o)
                if (qtab(c2, d2, static_cast<uint8_t>(es), o) == fb(s2->q)) eo = o;
            if (eo < 0) return fail("the Q the program leaves of no order");
        }
        t->endq = static_cast<uint8_t>(es);
        t->endq_ord = static_cast<uint8_t>(eo);
    }
    for (const KV& v : t->kv) t->ns = std::max({t->ns, static_cast<uint32_t>(v.pos), static_cast<uint32_t>(v.q), static_cast<uint32_t>(v.col), static_cast<uint32_t>(v.uv),
                                               static_cast<uint32_t>(v.q1), static_cast<uint32_t>(v.q2)});
    t->ns = std::max<uint32_t>(t->ns, t->endq);
    // the words the program read: the header, the index list, the texture prims (to the furthest the index pointer, the prims'
    // pointer and the secret index's pointer reached), the UVs of the slots kicked (x y z), the tags
    {
        const uint32_t end8 = (static_cast<uint32_t>(static_cast<uint16_t>(s1->vi[8])) - b) & 0x3ff;
        const uint32_t end11 = (static_cast<uint32_t>(static_cast<uint16_t>(s1->vi[11])) - b) & 0x3ff;
        uint32_t end10 = ((s1->vf[10].u[3] & 0xffff) - b + 1) & 0x3ff;
        if (end10 > 0x200) end10 = 0;  // (not the secret index's pointer)
        const uint32_t end = std::max({end8, end11, end10, kList + 1});
        if (end > 0x200) return fail("the index list's reach out of range");
        for (uint32_t q = kHeader; q < end; ++q) t->deps.push_back({static_cast<uint16_t>(q), 0xf, q4(st.mem.data(), b + q)});
        std::vector<bool> uvs(kSlots + 1, false);
        for (const KV& v : t->kv) uvs[v.uv] = true;
        for (uint32_t s = 1; s <= kSlots; ++s)
            if (uvs[s]) t->deps.push_back({static_cast<uint16_t>(kUvs + s), 0x7, q4(st.mem.data(), b + kUvs + s)});
        // (the tags' y z: x the fog's floor and the numerator, overwritten in the kicks by NLOOP; w the REGS' high half, unread)
        t->deps.push_back({static_cast<uint16_t>(kTagAd), 0x6, q4(st.mem.data(), b + kTagAd)});
        t->deps.push_back({static_cast<uint16_t>(kTagV), 0x6, q4(st.mem.data(), b + kTagV)});
    }
    t->uvf.resize(t->ns);
    for (uint32_t s = 1; s <= t->ns; ++s)
        for (int l = 0; l < 3; ++l) t->uvf[s - 1][static_cast<size_t>(l)] = itof12(w32(st.mem.data(), b + kUvs + s, l));
    // the template checked on both traces: their vertices worked out from it as they were kicked
    for (int run = 1; run <= 2; ++run) {
        const VUState& pre = run == 1 ? *pre1 : *pre2;
        Consts k = run == 1 ? c1 : c2;
        std::vector<Q4> col(kSlots);
        std::vector<std::array<uint32_t, 3>> uv(kSlots);
        for (uint32_t s = 1; s <= kSlots; ++s) {
            col[s - 1] = q4(pre.mem.data(), b + kColours + s);
            for (int l = 0; l < 3; ++l) uv[s - 1][static_cast<size_t>(l)] = itof12(w32(pre.mem.data(), b + kUvs + s, l));
        }
        SlotData d{run == 1 ? p1.data() : p2.data(), col.data(), uv.data()};
        const auto& vv = run == 1 ? v1 : v2;
        for (size_t i = 0; i < vv.size(); ++i) {
            VOut o;
            kick_vertex(t->kv[i], k, d, o);
            bool same = true;
            for (int l = 0; l < 3; ++l) same = same && o.stq[l] == vv[i][0][static_cast<size_t>(l)];
            for (int l = 0; l < 4; ++l) same = same && o.rgba[l] == vv[i][1][static_cast<size_t>(l)] && o.xyzf[l] == vv[i][2][static_cast<size_t>(l)];
            if (!same) {
                char buf[120];
                std::snprintf(buf, sizeof buf, "trace %d: kicked vertex %zu not what its sources give", run, i);
                return fail(buf);
            }
        }
    }
    std::vector<uint32_t> w;
    for (const KV& v : t->kv) w.insert(w.end(), {v.w0(), v.w1()});
    t->g_kv = g_words.append(w.data(), w.size());
    w.clear();
    for (const auto& u : t->uvf) w.insert(w.end(), u.begin(), u.end());
    if (w.empty()) w.push_back(0);
    t->g_uv = g_words.append(w.data(), w.size());
    if (!plan_of(*t)) return t;
    t->ok = true;
    return t;
}

// orig: (none) the template of the draw start (interned by the words it read; traced when none is)
const Template* template_for(const VUState& st, uint32_t start, uint32_t b, vu1::ProgramFn fn) {
    const uint8_t* m = st.mem.data();
    uint64_t h = mix(0x2545f4914f6cdd1dull, start);
    for (uint32_t q = kHeader; q < kList + 3; ++q)
        for (int l = 0; l < 4; ++l) h = mix(h, w32(m, b + q, l));
    for (int l = 1; l < 3; ++l) h = mix(mix(h, w32(m, b + kTagAd, l)), w32(m, b + kTagV, l));
    auto& bucket = g_templates[h];
    for (const auto& t : bucket) {
        bool same = true;
        for (const Template::Dep& d : t->deps) {
            const uint8_t* p = m + (((b + d.qw) & 0x3ff) << 4);
            for (int l = 0; l < 4 && same; ++l)
                if ((d.mask >> l) & 1) same = std::memcmp(p + 4 * l, &d.w[static_cast<size_t>(l)], 4) == 0;
            if (!same) break;
        }
        if (same) return t.get();
    }
    ++g_st.lookups_missed;
    if (bucket.size() >= 256) return nullptr;
    auto t = trace(st, start, b, fn);
    ++g_st.templates;
    if (!t->ok) {
        ++g_st.traced_fail;
        note("a template not traced: " + t->why);
    }
    bucket.push_back(std::move(t));
    return bucket.back().get();
}

// ---- a draw start's inputs, its batch ----

struct Inputs {
    uint32_t start = 0, b = 0;
    const Template* t = nullptr;
    Consts k;
    std::vector<uint32_t> pos;  // 3 per slot
    std::vector<Q4> col;
    SlotData data() const { return SlotData{pos.data(), col.data(), t->uvf.data()}; }
};
// orig: (none) the draw start's inputs; false (`why`): left to the program
bool read_inputs(const VUState& st, uint32_t start, vu1::ProgramFn fn, Inputs& in, const char*& why) {
    in.start = start;
    in.b = start == 0x00c ? 0x164u : st.xtop & 0x3ff;
    in.t = template_for(st, start, in.b, fn);
    if (in.t == nullptr) {
        why = "too many templates of one key";
        return false;
    }
    if (!in.t->ok) {
        why = in.t->why.c_str();
        return false;
    }
    consts_at(st, in.b, in.k);
    const uint32_t ns = in.t->ns;
    const uint8_t* m = st.mem.data();
    in.pos.resize(3 * static_cast<size_t>(ns));
    in.col.resize(ns);
    for (uint32_t s = 1; s <= ns; ++s) {
        for (int l = 0; l < 3; ++l) in.pos[3 * (s - 1) + static_cast<uint32_t>(l)] = itof0(w32(m, in.b + s - 1, l));
        in.col[s - 1] = q4(m, in.b + kColours + s);
    }
    return true;
}

struct MobyBatch : gs::HostBatch {
    const Template* t = nullptr;
    std::shared_ptr<mrp::FrameWords> rec;
    uint32_t rec_off = 0;
    uint32_t verify_base = ~0u;  // (mode 4) its first vertex's slot in the check buffer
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

// orig: (none) the record: the constants, the slots' positions and colours
void make_record(const Inputs& in, std::vector<uint32_t>& r) {
    const uint32_t ns = in.t->ns;
    const size_t at = r.size();
    r.resize(at + kRecHead + 4 * static_cast<size_t>(ns));
    uint32_t* w = r.data() + at;
    std::memcpy(w, in.k.rows, 64);
    w[16] = in.k.off[0], w[17] = in.k.off[1], w[18] = in.k.off[2];
    w[19] = in.k.proj, w[20] = in.k.f, w[21] = in.k.f_adc, w[22] = in.k.startq, w[23] = kRecHead + 3 * ns;
    std::memcpy(w + kRecHead, in.pos.data(), 12 * static_cast<size_t>(ns));
    for (uint32_t s = 0; s < ns; ++s) {
        const Q4& c = in.col[s];
        w[kRecHead + 3 * ns + s] = (c[0] & 0xff) | ((c[1] & 0xff) << 8) | ((c[2] & 0xff) << 16) | ((c[3] & 0xff) << 24);
    }
}

// orig: (none) the batch of a draw start: its groups (the drawing state of each run), its segments in the kicks' order; false
// (`why`): a state the batch does not draw
bool make_batch(gs::Gs& gs, const Inputs& in, MobyBatch& b, const char*& why, bool records = true) {
    b.kind = kKind;
    b.t = in.t;
    const Template& T = *in.t;
    uint64_t regs0[0x80];
    std::memcpy(regs0, gs.regs(), sizeof regs0);
    for (const Template::Run& r : T.runs) {
        uint64_t regs[0x80];
        std::memcpy(regs, regs0, sizeof regs);
        for (const auto& [reg, v] : r.writes) regs[reg & 0x7f] = v;
        gs::HostBatch::Group g;
        if (!gs.host_group(regs, g)) {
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
    return true;
}

// orig: (none) the kicks of the draw start as the program sends them (the CPU's). `tail`: as one stream (for gif_state_only)
void build_kicks(const Inputs& in, std::vector<std::vector<Q4>>& out, bool tail = false) {
    out.clear();
    const Template& t = *in.t;
    const SlotData d = in.data();
    for (size_t k = 0; k < t.ops.size(); ++k) {
        const Op& o = t.ops[k];
        if (o.first || out.empty()) {
            if (!tail || out.empty()) out.emplace_back();
        }
        auto& pk = out.back();
        if (o.kind != OpKind::Vertex) {
            pk.push_back(o.w);
            continue;
        }
        VOut v{};
        kick_vertex(t.kv[o.kv], in.k, d, v);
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
    for (const auto& [reg, v] : t.all_writes) s.push_back({static_cast<uint32_t>(v), static_cast<uint32_t>(v >> 32), reg, 0});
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
void expand(const Inputs& in, const MobyBatch& b, std::vector<gs::Primitive>& out) {
    const Template& t = *in.t;
    const SlotData d = in.data();
    for (const auto& sg : b.segs) {
        const gs::HostBatch::Group& g = b.groups[sg.group];
        const float ox = static_cast<float>(bits(g.st.xyoffset, 0, 16)), oy = static_cast<float>(bits(g.st.xyoffset, 32, 16));
        for (uint32_t c = 0; c + 2 < sg.d; c += 3) {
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

// ---- the VU1 state the draw start leaves ----

// orig: (none) what the plain draw start (0x25c..) leaves that later starts read, by hand (shown by mode 3): vi13 the base
// - 356 (0x25c) and its copy at 0x3d0.x (0x281); the header's first index set to the secret one when it was 0 (0x26b); vf27,
// the output buffers, rotated once per kick (MR32); Q, the last DIV's.
void skip_state(VUState& st, const Inputs& in) {
    const uint32_t b = in.b;
    const uint16_t base = static_cast<uint16_t>(b - 356);
    st.vi[13] = static_cast<int16_t>(base);
    put(st, 0x3d0, 0, base);
    if ((w32(st.mem.data(), b + kHeader + 1, 0) & 0xffff) == 0) put(st, b + kHeader + 1, 0, w32(st.mem.data(), b + kHeader, 2) & 0xffff);
    for (uint32_t i = 0; i < in.t->kicks % 4; ++i) {
        const VUVector o = st.vf[27];
        st.vf[27].u[0] = o.u[1];
        st.vf[27].u[1] = o.u[2];
        st.vf[27].u[2] = o.u[3];
        st.vf[27].u[3] = o.u[0];
    }
    st.q = vun::f_of(q_of(in.k, in.data(), in.t->endq, in.t->endq_ord));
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

// The check (mode 3): the state mode 1 would leave, followed through the later starts while it differs from the real one.
struct Prop {
    bool on = false;
    std::unique_ptr<VUState> alt, sync;
} g_prop;

// orig: (none) (mode 3) before a start runs: the VIF's writes into the real state since the last compare copied to the other
void prop_merge(const VUState& real) {
    VUState& alt = *g_prop.alt;
    const VUState& sync = *g_prop.sync;
    for (uint32_t q = 0; q < 0x400; ++q)
        if (std::memcmp(&real.mem[q * 16], &sync.mem[q * 16], 16) != 0) std::memcpy(&alt.mem[q * 16], &real.mem[q * 16], 16);
    alt.xtop = real.xtop;
}
// orig: (none) (mode 3) after a start: the two states compared; the following stops when they are the same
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
// orig: (none) (mode 3) a later start on both states: its kicks compared
void prop_start(uint32_t start, vu1::ProgramFn fn, const Kicks& real_kicks) {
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
    }
}

void report();

// orig: (none) (mode 3) a draw start checked: the program runs (its kicks to the GS), the batch made of the same inputs compared
bool check_draw(vu1::Vu1& vu, uint32_t start, vu1::ProgramFn fn, const std::function<void(uint32_t)>& kick, const Inputs& in, bool inputs_ok) {
    gs::Gs& gs = gs::gs_global();
    const auto pre = std::make_unique<VUState>(vu.st);
    MobyBatch b;
    const char* why = "";
    const bool batch_ok = inputs_ok && make_batch(gs, in, b, why, false);
    if (inputs_ok && !batch_ok) ++g_st.fallback[why];
    if (g_prop.on) {
        prop_merge(vu.st);
        if (batch_ok) {
            Inputs ai;
            const char* awhy = "";
            if (!read_inputs(*g_prop.alt, start, fn, ai, awhy) || ai.t != in.t || ai.pos != in.pos || ai.col != in.col || std::memcmp(&ai.k, &in.k, sizeof ai.k) != 0) {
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
        std::snprintf(buf, sizeof buf, "draw start %03x base %03x: %zu kicks, the program %zu", start, in.b, mine.size(), kicks.size());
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
                    std::snprintf(buf, sizeof buf, "draw start %03x base %03x kick %zu qword %zu: %08x %08x %08x %08x, the program's %08x %08x %08x %08x", start, in.b, i, q,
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
        std::snprintf(buf, sizeof buf, "draw start %03x base %03x: %zu triangles, the replica %zu", start, in.b, want.size(), n1 - n0);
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
            std::snprintf(buf, sizeof buf, "draw start %03x base %03x: triangle %zu differs (the replica's at %.2f %.2f, the batch's %.2f %.2f)", start, in.b, i,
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
uniform int uKv, uUv, uRec;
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
uint vu_addr(uint a, uint b) { return vu_res(vu_add(vu_cop(a), vu_cop(b))); }
// P = T + R0 x + R1 y + R2 z of slot `s` (the record's ITOF0'd position) in the program's order (0: x y z, 1: z y x)
void xform(uint s, uint ord, out uint P[4]) {
    int a = uRec + 24 + int(s - 1u) * 3;
    uint x = rw[a], y = rw[a + 1], z = rw[a + 2];
    for (int l = 0; l < 4; ++l) {
        uint acc = vu_mulr(rw[uRec + 12 + l], 0x3f800000u);
        if (ord == 0u) {
            acc = vu_madd(acc, rw[uRec + l], x);
            acc = vu_madd(acc, rw[uRec + 4 + l], y);
            P[l] = vu_madd(acc, rw[uRec + 8 + l], z);
        } else {
            acc = vu_madd(acc, rw[uRec + 8 + l], z);
            acc = vu_madd(acc, rw[uRec + 4 + l], y);
            P[l] = vu_madd(acc, rw[uRec + l], x);
        }
    }
}
// Q of slot `s` (0: the Q the program found)
uint qof(uint s, uint ord) {
    if (s == 0u) return rw[uRec + 22];
    uint P[4];
    xform(s, ord, P);
    return floatBitsToUint(vu_div(rw[uRec + 19], P[3]));
}
void main() {
    uint kv = tw[gl_VertexID];
    uint d0 = tw[uKv + int(kv) * 2], d1 = tw[uKv + int(kv) * 2 + 1];
    uint pos = d0 & 0x7fu, pord = (d0 >> 7) & 1u, qs = (d0 >> 8) & 0x7fu, qord = (d0 >> 15) & 1u, uv = (d0 >> 24) & 0xffu;
    uint P[4];
    xform(pos, pord, P);
    uint q = (qs == pos && qord == pord) ? floatBitsToUint(vu_div(rw[uRec + 19], P[3])) : qof(qs, qord);
    uint X = vu_ftoi4(vu_addr(vu_mulr(P[0], q), rw[uRec + 16]));
    uint Y = vu_ftoi4(vu_addr(vu_mulr(P[1], q), rw[uRec + 17]));
    uint Z = vu_ftoi4(vu_addr(vu_mulr(P[2], q), rw[uRec + 18]));
    uint f = (d1 & (1u << 17)) != 0u ? rw[uRec + 21] : rw[uRec + 20];
    uint q1 = qof(d1 & 0x7fu, (d1 >> 7) & 1u);
    bool two = (d1 & (1u << 16)) != 0u;
    uint q2 = two ? qof((d1 >> 8) & 0x7fu, (d1 >> 15) & 1u) : 0u;
    int u = uUv + int(uv - 1u) * 3;
    uint s = vu_mulr(tw[u], q1), t = vu_mulr(tw[u + 1], q1), h = vu_mulr(tw[u + 2], q1);
    if (two) {
        s = vu_mulr(s, q2);
        t = vu_mulr(t, q2);
        h = vu_mulr(h, q2);
    }
    int c0 = uFirst + (gl_VertexID - uFirst) / 3 * 3;  // (the triangle's first corner)
    uint cs = uFlat != 0 ? (tw[uKv + int(tw[c0 + 2]) * 2] >> 16) & 0xffu : (d0 >> 16) & 0xffu;
    uint c = rw[uRec + int(rw[uRec + 23]) + int(cs - 1u)];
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
        int o = (uVbase + (gl_VertexID - uFirst)) * 15;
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
    }
    vec2 aPos = vec2(uintBitsToFloat(floatBitsToUint(x) ^ uLaunder), uintBitsToFloat(floatBitsToUint(y) ^ uLaunder));
    float aDepth = uintBitsToFloat(floatBitsToUint(d) ^ uLaunder);
    float yy = uRt != 0 ? aPos.y / uFb.y * 2.0 - 1.0 : 1.0 - aPos.y / uFb.y * 2.0;
    gl_Position = vec4((aPos.x / uFb.x * 2.0 - 1.0) * uScaleX, yy, aDepth * 2.0 - 1.0, 1.0);
}
)";

struct ProgLocs {
    bool table = false;
    GLint kv = -1, uv = -1, rec = -1, verify = -1, vbase = -1, first = -1, off = -1, launder = -1, byte = -1, texwh = -1, flat = -1;
};
std::map<unsigned, ProgLocs> g_locs;
GLuint g_vao = 0, g_verify_buf = 0;

constexpr uint32_t kVerifyWords = 15;
struct VerifyFrame {
    std::vector<uint32_t> want;
    uint32_t slots = 0;
} g_vf_make, g_vf_drawn;
bool g_vf_pending = false;

// orig: (none) the drawer of a segment (gs_draw.h BatchDrawer: its group's GS state set, its program in use)
void draw_segment(const gs::HostBatch& hb, size_t si, unsigned prog) {
    RAC3_PROF_ZONE(kMrpMoby);  // (the profiler: this drawer's CPU side)
    if (!mrp::layer_shown(mrp::kLayerMoby)) return;  // (the debug menu: this layer hidden)
    const MobyBatch& b = static_cast<const MobyBatch&>(hb);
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
    glUniform1i(L.uv, static_cast<GLint>(b.t->g_uv));
    glUniform1i(L.rec, static_cast<GLint>(b.rec_off));
    glUniform2f(L.off, static_cast<float>(bits(g.st.xyoffset, 0, 16)), static_cast<float>(bits(g.st.xyoffset, 32, 16)));
    const float tw = static_cast<float>(1 << std::min(10u, bits(g.st.tex0, 26, 4))), th = static_cast<float>(1 << std::min(10u, bits(g.st.tex0, 30, 4)));
    glUniform4f(L.texwh, tw, th, tw, th);
    glUniform1i(L.first, static_cast<GLint>(sg.c));
    glUniform1i(L.flat, g.flat ? 1 : 0);
    const bool verify = g_mode == 4 && b.verify_base != ~0u;
    glUniform1i(L.verify, verify ? 1 : 0);
    if (verify) {
        uint32_t slot = b.verify_base;
        for (size_t k = 0; k < si; ++k) slot += b.segs[k].d;
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, g_verify_buf);
        glUniform1i(L.vbase, static_cast<GLint>(slot));
    }
    glDrawArrays(GL_TRIANGLES, static_cast<GLint>(sg.c), static_cast<GLsizei>(sg.d));
}

// orig: (none) (mode 4) the last frame's vertices read back and compared with the CPU's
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

// orig: (none) (mode 4) the CPU's vertices of a batch for the check buffer, in its segments' order
void verify_add(const Inputs& in, MobyBatch& b) {
    std::vector<gs::Primitive> prims;
    expand(in, b, prims);
    b.verify_base = g_vf_make.slots;
    for (const gs::Primitive& p : prims) {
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
                                                         vun::u_of(v.t), vun::u_of(d)});
            ++g_vf_make.slots;
        }
    }
}

// orig: (none) (mode 4) the frame's check buffer ready (at the first batch drawn of a frame)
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
    if (g_mode == 4) verify_begin_frame(static_cast<const MobyBatch&>(hb).rec);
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
    L.uv = glGetUniformLocation(p, "uUv");
    L.rec = glGetUniformLocation(p, "uRec");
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


// orig: (none) a plain draw start (mode 1 / 4): drawn as a batch, the program not run; false: left to the program
bool draw_start(vu1::Vu1& vu, const Inputs& in) {
    gs::Gs& gs = gs::gs_global();
    auto b = std::make_shared<MobyBatch>();
    const char* why = "";
    if (!make_batch(gs, in, *b, why)) {
        ++g_st.fallback[why];
        return false;
    }
    ++g_st.batched;
    g_st.segments += b->segs.size();
    if (g_mode == 4) verify_add(in, *b);
    gs.add_host_batch(b);
    gs_state_after(gs, in);
    skip_state(vu.st, in);
    return true;
}

// orig: (none) the start hook (vu1::g_start_hook)
bool on_start(vu1::Vu1& vu, uint32_t start, uint64_t hash, vu1::ProgramFn fn, const std::function<void(uint32_t)>& kick) {
    if (g_mode == 1 && !mrp::layer_batches(mrp::kLayerMoby)) return g_prev ? g_prev(vu, start, hash, fn, kick) : false;  // (the debug menu: the program's own path)
    if (hash == g_hash) {
        ++g_st.starts[start < 0x10 ? start : 0xf];
        if (start == 0x00e || start == 0x00c) {
            ++g_st.draws;
            Inputs in;
            const char* why = "";
            const bool ok = read_inputs(vu.st, start, fn, in, why);
            if (!ok) ++g_st.fallback[why];
            if (g_mode == 3) return check_draw(vu, start, fn, kick, in, ok);
            if (ok) g_st.kvs += in.t->kv.size();
            if (g_mode == 5) {
                if (ok) {
                    auto b = std::make_shared<MobyBatch>();
                    if (make_batch(gs::gs_global(), in, *b, why)) {
                        ++g_st.batched;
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
    }
    if (g_mode == 3 && g_prop.on) {  // (a later start, on both states)
        prop_merge(vu.st);
        Kicks kicks;
        run_start(vu.st, start, fn, &kick, kicks);
        prop_start(start, fn, kicks);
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
    for (int i = 0; i < 16; ++i)
        if (s.starts[i] != 0) st += " " + std::to_string(i) + ":" + std::to_string(s.starts[i]);
    std::fprintf(stderr, "[mrp moby] mode %d: the moby program's starts (by micro address):%s\n", g_mode, st.c_str());
    std::fprintf(stderr,
                 "[mrp moby] %llu plain draw starts: %llu batched (%llu segments, %llu with runs of several states; %llu kicked vertices), %llu templates (%llu "
                 "not traced, %llu lookups missed); left to the program:%s\n",
                 u(s.draws), u(s.batched), u(s.segments), u(s.multi_run), u(s.kvs), u(s.templates), u(s.traced_fail), u(s.lookups_missed), fb.empty() ? " none" : fb.c_str());
    if (g_mode == 3) {
        std::fprintf(stderr, "[mrp moby] check: %llu draw starts; kicks %llu (%llu qwords): %llu differ, %llu starts with another count; triangles %llu: %llu differ, %llu starts with another count\n",
                     u(s.checked), u(s.kicks), u(s.kick_qwords), u(s.kick_differ), u(s.kick_count_differ), u(s.prims), u(s.prim_differ), u(s.prim_count_differ));
        std::fprintf(stderr, "[mrp moby] check: the GS's register state after the batch: %llu draw starts, %llu differ from the kicks'\n", u(s.gs_state_checked),
                     u(s.gs_state_differ));
        std::string left;
        for (const auto& [k, n] : s.state_left) left += " " + k + " x" + std::to_string(n) + ";";
        std::fprintf(stderr, "[mrp moby] check: the VU1 state skip_state leaves differs from the program's after %llu draw starts:%s\n", u(s.state_starts_differ),
                     left.empty() ? " nowhere" : left.c_str());
        std::string pl;
        for (const auto& [k, n] : s.prop_left) pl += " " + k + " x" + std::to_string(n) + ";";
        std::string ps;
        for (const auto& [k, n] : s.prop_by_start) ps += " " + std::to_string(k) + " x" + std::to_string(n) + ";";
        std::fprintf(stderr,
                     "[mrp moby] check: followed through %llu later starts (%llu kicks): %llu kick differently (%s), %llu draw starts' batches another; the states the "
                     "same again %llu times; still differing after a start:%s\n",
                     u(s.prop_starts), u(s.prop_kicks), u(s.prop_kick_differ), ps.empty() ? "none" : ps.c_str(), u(s.prop_batch_differ), u(s.prop_cleared),
                     pl.empty() ? " nothing" : pl.c_str());
    }
    if (g_mode == 4)
        std::fprintf(stderr, "[mrp moby] GPU check: %llu frames, %llu vertices, %llu differ from the CPU's\n", u(s.gpu_frames), u(s.gpu_vertices), u(s.gpu_differ));
}

}  // namespace

// orig: (none)
void moby_draw_install() {
    g_mode = moby_mode();
    if (g_mode != 1 && g_mode != 3 && g_mode != 4 && g_mode != 5) {
        g_mode = 0;
        return;
    }
    if (const char* ev = std::getenv("RAC3_MRP_MOBY_EVERY")) g_every = std::strtoull(ev, nullptr, 10);
    int n = 0;
    const Vu1Program* progs = vu1_programs(n);
    for (int i = 0; i < n; ++i)
        if (std::strcmp(progs[i].name, "mobys") == 0) g_hash = progs[i].hash;
    if (g_hash == 0) {
        g_mode = 0;
        return;
    }
    if (g_mode == 5) gs::g_mrp_dual = true;
    if (g_mode != 3 && !gl_init()) {
        std::fprintf(stderr, "[mrp moby] the vertex shader did not build: off\n");
        g_mode = 0;
        return;
    }
    g_prev = vu1::g_start_hook;
    vu1::g_start_hook = &on_start;
    if (g_mode == 1) mrp::layer_switch(mrp::kLayerMoby).installed = true;
    std::fprintf(stderr, "[mrp moby] on (mode %d): the moby program's plain draw starts drawn as batches%s\n", g_mode,
                 g_mode == 3 ? " (checked: the program runs and draws)" : g_mode == 4 ? " (the GPU's vertices checked)" : g_mode == 5 ? " (dual: with the program's kicks, both pictures compared)" : "");
}

// orig: (none)
void moby_draw_report() {
    if (g_mode == 0) return;
    if (g_mode == 4) verify_frame();
    report();
}

}  // namespace rac3::mrpm
