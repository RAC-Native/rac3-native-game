// See tfrag_mrp.h.
#include <mrp/tfrag_mrp.h>
#include <profiler/host_profiler.h>
#include <mrp/mrp_switches.h>

#include <mrp/mrp_asset_check.h>
#include <mrp/mrp_batch.h>
#include <mrp/world_mrp.h>
#include <game/vu/vu_programs.h>
#include <runtime/gs/gs_draw.h>
#include <runtime/gs/gs_emu.h>
#include <runtime/vu/vu1.h>
#include <runtime/vu/vu_native.h>

#include <glad/glad.h>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#ifndef GL_SHADER_STORAGE_BUFFER
#define GL_SHADER_STORAGE_BUFFER 0x90D2  // (GL 4.3; the loader here is 3.3's)
#endif

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace rac3::mrpf {

namespace {

using Q4 = std::array<uint32_t, 4>;

constexpr uint32_t kKind = 4;           // the batches' kind (gs_draw.h set_batch_drawer; the shrubs' 1, the mobys' 2, the ties' 3)
constexpr uint32_t kConsts = 0x290;     // the pass's constants (14 qwords: 0x290..0x29d)
constexpr uint32_t kNConsts = 14;
constexpr uint32_t kMaxVerts = 4096;    // the sent vertices of a draw the compute shader takes (its flags: a byte each)
constexpr uint32_t kOutWords = 8;       // a sent vertex: STQ (3), RGBA (bytes), XYZF2 (4)
// the poisoned tail (gs_state_after): what the vertex queue and the vertex in progress hold after a batch
constexpr uint32_t kPoisonS = 0x7fc0deadu;  // (STQ: a NaN no vertex has)
constexpr uint32_t kPoisonRgba[4] = {0x13, 0x57, 0x9b, 0xdf};

int g_mode = 0;
uint64_t g_hash_a = 0;
uint64_t g_hash_b = 0;  // (tfrag B: RAC3_MRP_ASSET_CHECK's only)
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
uint64_t mix(uint64_t h, uint64_t v) {
    h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
    return h * 0x100000001b3ull;
}
uint32_t bits(uint64_t v, int lo, int n) { return static_cast<uint32_t>((v >> lo) & ((1ull << n) - 1)); }

// The image as the start finds it: VU1 memory from the buffer base (the program's addresses are the base's offsets)
struct Img {
    const uint8_t* mem = nullptr;
    uint32_t base = 0;
    Q4 at(uint32_t a) const { return q4(mem, base + a); }
    uint32_t u16(uint32_t a, int l) const { return w32(mem, base + a, l) & 0xffffu; }
    int32_t i16(uint32_t a, int l) const { return static_cast<int16_t>(w32(mem, base + a, l) & 0xffffu); }
};

// ---- the templates ----

// The GS registers a group's drawing state is made of (Gs::host_group)
constexpr uint8_t kStateRegs[] = {0x00, 0x1a, 0x1b, 0x06, 0x07, 0x08, 0x09, 0x14, 0x15, 0x34, 0x35, 0x42, 0x43, 0x47, 0x48,
                                  0x40, 0x41, 0x4a, 0x4b, 0x4c, 0x4d, 0x4e, 0x4f, 0x3b, 0x46, 0x49, 0x3d, 0x45, 0x18, 0x19};

// A step of the program (world_mrp.cpp tf_transform / tf_morph / tf_fix): 0 T (records `a`, `n`), 1 M / 2 MS (vertex infos `a`,
// parent indices `b`, `n`, band `band`), 3 F (list `a`, second indices `b`, `n`, band `band`'s w the threshold). `serial`: an
// iteration reads what another writes (run in order).
struct Step {
    uint8_t kind = 0;
    bool serial = false;
    uint16_t a = 0, b = 0, n = 0, band = 0;
};
// A sent vertex: its vertex info, its position in its strip (0, 1, 2 = 2 or more), whether its clip flags count for ADC (not the
// first vertex after a strip change: the program's CLIPW in the branch's delay slot, cleared by the strip change's FCSET)
struct EV {
    uint16_t via = 0;
    uint8_t pos = 0;
    bool counts = false;
};
enum class OpKind : uint8_t { Tag, Ad, Vertex };
struct Op {
    OpKind kind = OpKind::Tag;
    bool first = false;  // the first qword of a kick
    uint16_t kv = 0;     // (Vertex) the sent vertex
    Q4 w{};              // (Tag / Ad) as kicked
};
struct Template {
    uint32_t start = 0;
    int form = 0;  // world_mrp.cpp tf_emit: 0 the morphed records, 1 the same with the guard band, 2 the raw records, 3 with the guard band
    uint32_t ext = 0;  // the image's qwords the program reads
    // the key: the structural qwords (image-relative) and their contents; the pass's tags
    std::vector<uint16_t> keyq;
    std::vector<Q4> keyw;
    Q4 c292{}, c294{};
    std::vector<Step> steps;
    std::vector<EV> ev;
    std::vector<Op> ops;
    uint32_t kicks = 0;
    bool ok = false;
    std::string why;
    struct Run {
        std::vector<std::pair<uint32_t, uint64_t>> writes;  // the register writes up to the run's triangles
        uint32_t first = 0, n = 0;                          // its triangles' corners (sent vertices) in the words
        std::vector<uint32_t> corners;
    };
    std::vector<Run> runs;
    std::vector<std::pair<uint32_t, uint64_t>> all_writes;
    uint32_t tail = 0;  // the vertices the stream leaves in the queue (its last strip's)
    uint32_t g_plan = 0;
    uint32_t triangles = 0;
    uint64_t used = 0;      // (g_clock's frame it was last drawn in)
    mrp::OwnedWords words;  // its words in g_words
};

mrp::GpuWords& g_words = *new mrp::GpuWords;  // (never destroyed: the batches of the last frame give their words back at the exit)
std::unordered_map<uint64_t, std::vector<std::shared_ptr<Template>>> g_templates;
mrp::TemplateClock g_clock;

struct Stats {
    std::map<uint32_t, uint64_t> starts;  // (micro address)
    uint64_t dropped = 0;
    uint64_t draws = 0, batched = 0, merged = 0, segments = 0, multi_run = 0, svs = 0, triangles = 0;
    uint64_t templates = 0, traced_fail = 0, lookups_missed = 0, serial_steps = 0, steps = 0;
    uint32_t max_ext = 0, max_verts = 0;
    std::map<std::string, uint64_t> fallback;
    // mode 2
    uint64_t checked = 0, ref_differ = 0, kick_qwords = 0, kick_differ = 0;
    uint64_t prims = 0, prim_differ = 0, prim_count_differ = 0;
    uint64_t state_starts_differ = 0, gs_state_checked = 0, gs_state_differ = 0, gs_tail_checked = 0, gs_tail_len_differ = 0;
    std::map<std::string, uint64_t> state_left;
    uint64_t prop_starts = 0, prop_kick_differ = 0, prop_batch_differ = 0, prop_cleared = 0, prop_kicks = 0;
    std::map<std::string, uint64_t> prop_left;
    std::map<uint32_t, uint64_t> prop_by_start;
    int notes = 0;
    // mode 3
    uint64_t gpu_vertices = 0, gpu_differ = 0, gpu_frames = 0, gpu_draws = 0, poison_frames = 0, poison_prims = 0, poison_read = 0;
};
Stats g_st;

// orig: (none)
void note(const std::string& s) {
    if (g_st.notes >= 40) return;
    ++g_st.notes;
    std::fprintf(stderr, "[mrp tfrag] %s\n", s.c_str());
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

// orig: (none) the steps of a start (world_mrp.cpp tfrag_kick) and whether a step's iterations depend on each other (an iteration
// reading what another writes: run in order; rac1-native-game's build_steps). False: a start the reference does not know.
bool build_steps(const Img& im, uint32_t start, Template& t) {
    auto H = [&](int q, int l) { return im.u16(static_cast<uint32_t>(q), l); };
    const uint32_t common = H(0, 0), lod01 = H(0, 2), lod0 = H(1, 0), recs = H(1, 2);
    auto T = [&](uint32_t n) { t.steps.push_back({0, false, static_cast<uint16_t>(recs), 0, static_cast<uint16_t>(n), 0}); };
    auto M = [&](uint32_t vi, uint32_t pi, uint32_t n, uint32_t band, bool subst) {
        Step s{static_cast<uint8_t>(subst ? 2 : 1), false, static_cast<uint16_t>(vi), static_cast<uint16_t>(pi), static_cast<uint16_t>(n), static_cast<uint16_t>(band)};
        // writes: each vertex's record (its vertex info's w) and, with substitutions, the vertex info; reads: the parents' records
        // and the parent vertex info
        std::set<uint32_t> written, vias;
        for (uint32_t k = 0; k < n; ++k) {
            written.insert(im.u16(vi + k, 3));
            written.insert(im.u16(vi + k, 3) + 1);
            vias.insert(vi + k);
        }
        for (uint32_t k = 0; k < n && !s.serial; ++k) {
            const uint32_t pvi = im.u16(pi + k / 4, static_cast<int>(k % 4));
            const uint32_t r1 = im.u16(pvi, 3), r2 = im.u16(vi + k, 2);
            if (vias.count(pvi) != 0 || written.count(r1) != 0 || written.count(r2) != 0 || written.count(r1 + 1) != 0 || written.count(r2 + 1) != 0) s.serial = true;
        }
        if (written.size() != 2u * n) s.serial = true;
        t.steps.push_back(s);
    };
    auto F = [&](uint32_t list, uint32_t idx2, uint32_t n, uint32_t band) {
        Step s{3, false, static_cast<uint16_t>(list), static_cast<uint16_t>(idx2), static_cast<uint16_t>(n), static_cast<uint16_t>(band)};
        for (uint32_t j = 0; j < n && !s.serial; ++j) {
            const uint32_t vi = im.u16(idx2 + j / 4, static_cast<int>(j % 4));
            if (vi >= list && vi < list + n) s.serial = true;
        }
        t.steps.push_back(s);
    };
    switch (start) {
    case 0x006: case 0x00c: case 0x014: t.form = 3; return true;
    case 0x004: t.form = 2; return true;
    case 0x008:
        T(common);
        M(H(2, 1), H(3, 2), lod01, 0x29a, true);
        F(H(2, 2), H(3, 3), H(0, 3), 0x29a);
        return true;
    case 0x00a:
        T(common);
        M(H(2, 1), H(3, 2), lod01, 0x29a, false);
        return true;
    case 0x00e:
        T(common);
        M(H(2, 1), H(3, 2), lod01, 0x29a, false);
        M(H(2, 3), H(4, 0), lod0, 0x29b, true);
        F(H(3, 0), H(4, 1), H(1, 1), 0x29b);
        return true;
    case 0x010: case 0x012:
        T(common + lod01);
        M(H(2, 3), H(4, 0), lod0, 0x29b, false);
        t.form = start == 0x012 ? 1 : 0;
        return true;
    default: return false;
    }
}

// orig: (none) the emission's static walk (world_mrp.cpp tf_emit, micro 0x45d / 0x382 / 0x51d / 0x652 and their strip change 0x332 /
// 0x5fd): per sent vertex its vertex info, strip position, whether its flags count; the GS stream's ops (the texture switches: the
// tag 0x294 and the prim's 5 A+D qwords; the strips' tags 0x292 with their NLOOP; EOP; the kicks). False (`why`): another shape.
bool build_emission(const Img& im, Template& t, std::set<uint32_t>& structural) {
    const uint32_t tex = im.u16(4, 3), strips = im.u16(4, 2), index = im.u16(3, 1);
    const Q4 c292 = q4(im.mem, 0x292), c294 = q4(im.mem, 0x294);
    bool first = true;
    auto texture = [&](uint32_t a) {
        Op o;
        o.kind = OpKind::Tag;
        o.first = first;
        first = false;
        o.w = c294;
        t.ops.push_back(o);
        for (uint32_t r = 0; r < 5; ++r) {
            Op d;
            d.kind = OpKind::Ad;
            d.w = im.at(a + r);
            structural.insert(a + r);
            t.ops.push_back(d);
        }
    };
    size_t tag_at = 0;
    auto strip_tag = [&](uint32_t n) {
        tag_at = t.ops.size();
        Op o;
        o.kind = OpKind::Tag;
        o.first = first;
        first = false;
        o.w = c292;
        o.w[0] = (o.w[0] & 0xffff0000u) | (n & 0xffff);
        t.ops.push_back(o);
    };
    uint32_t si = strips;
    structural.insert(si);
    int32_t n = im.i16(si, 0) + 0x80;  // (the first strip always switches the texture)
    const int32_t t0 = im.i16(si, 2);
    if (t0 < 0) {
        t.why = "a first strip with no texture";
        return false;
    }
    texture(tex + static_cast<uint32_t>(t0));
    strip_tag(static_cast<uint32_t>(n));
    ++si;
    uint32_t ix = 0;
    bool strip_first = false;
    for (int guard = 0; guard < 100000; ++guard) {
        if (n <= 0 || n >= 0x8000) {
            t.why = "a strip of no vertices";
            return false;
        }
        for (int32_t v = 0; v < n; ++v, ++ix) {
            structural.insert(index + ix / 4);
            const uint32_t via = im.u16(index + ix / 4, static_cast<int>(ix % 4));
            structural.insert(via);
            EV e;
            e.via = static_cast<uint16_t>(via);
            e.pos = static_cast<uint8_t>(std::min<int32_t>(v, 2));
            e.counts = !strip_first;
            strip_first = false;
            Op o;
            o.kind = OpKind::Vertex;
            o.kv = static_cast<uint16_t>(t.ev.size());
            t.ops.push_back(o);
            t.ev.push_back(e);
            if (t.ev.size() > kMaxVerts) {
                t.why = "too many vertices";
                return false;
            }
        }
        strip_first = true;
        structural.insert(si);
        const int32_t nx = im.i16(si, 0);
        if (nx > 0) {
            ++si;
            n = nx;
            strip_tag(static_cast<uint32_t>(n));
            continue;
        }
        const int32_t eop = im.i16(si, 1), tz = im.i16(si, 2);
        ++si;
        t.ops[tag_at].w[0] |= 0x8000u;  // (EOP on the last strip tag)
        if (nx == 0) return true;
        n = nx + 0x80;
        if (eop < 0) {
            first = true;
            if (tz >= 0) texture(tex + static_cast<uint32_t>(tz));
        } else {
            t.ops[tag_at].w[0] &= ~0x8000u;
            if (tz < 0) {
                t.why = "a texture switch of no texture";
                return false;
            }
            texture(tex + static_cast<uint32_t>(tz));
        }
        strip_tag(static_cast<uint32_t>(n));
    }
    t.why = "a strip table with no end";
    return false;
}

// orig: (none) the plan of a template: its stream read as Gs::gif / packed / vertex_kick read the kicks (PRIM of the tags with PRE,
// the A+D writes, the vertex queue of strips), the strips' triangles in runs of one state (each kept: the vertex shader drops the
// ones whose closing vertex has ADC)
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
    std::vector<uint16_t> queue;
    for (const Op& o : t.ops) {
        if (o.kind == OpKind::Tag) {
            const uint64_t lo = o.w[0] | (static_cast<uint64_t>(o.w[1]) << 32), hi = o.w[2] | (static_cast<uint64_t>(o.w[3]) << 32);
            const uint32_t flg = bits(lo, 58, 2), nreg = bits(lo, 60, 4) == 0 ? 16 : bits(lo, 60, 4);
            if (flg != 0) {
                t.why = "a GIF tag not PACKED";
                return false;
            }
            const bool ad = nreg == 1 && (hi & 0xf) == 0xe, vx = nreg == 3 && (hi & 0xfff) == 0x412;
            if (!ad && !vx) {
                t.why = "a GIF tag of other registers";
                return false;
            }
            if (bits(lo, 46, 1) != 0) {
                prim = bits(lo, 47, 11);
                prim_set = true;
                write(0x00, prim);
                queue.clear();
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
            }
        } else {
            const uint32_t type = prim & 7;
            if (!prim_set) {
                t.why = "a vertex before PRIM is set";
                return false;
            }
            if (type != 4) {
                t.why = "vertices of a primitive not a strip";
                return false;
            }
            queue.push_back(o.kv);
            if (queue.size() < 3) continue;
            if (run_version != version) {
                Template::Run r;
                r.writes = writes;
                t.runs.push_back(std::move(r));
                run_version = version;
            }
            auto& c = t.runs.back().corners;
            c.insert(c.end(), queue.end() - 3, queue.end());
            ++t.triangles;
            queue.erase(queue.begin());
        }
    }
    t.all_writes = writes;
    t.tail = static_cast<uint32_t>(queue.size());
    for (Template::Run& r : t.runs) {
        r.n = static_cast<uint32_t>(r.corners.size());
        r.first = t.words.append(g_words, r.corners.data(), r.corners.size());
    }
    if (t.runs.empty()) {
        t.why = "no triangles";
        return false;
    }
    return true;
}

// orig: (none) the kicks read into ops (tags, A+D, vertices: STQ RGBAQ XYZF2) as one stream; false: a stream of another shape
bool parse_kicks(const Kicks& kicks, std::vector<Op>& ops, std::vector<std::array<Q4, 3>>& verts, std::string& why) {
    for (const auto& pk : kicks) {
        size_t i = 0;
        while (i < pk.size()) {
            const Q4& t = pk[i];
            const uint64_t lo = t[0] | (static_cast<uint64_t>(t[1]) << 32), hi = t[2] | (static_cast<uint64_t>(t[3]) << 32);
            const uint32_t nloop = lo & 0x7fff, flg = bits(lo, 58, 2), nreg = bits(lo, 60, 4) == 0 ? 16 : bits(lo, 60, 4);
            Op o;
            o.kind = OpKind::Tag;
            o.w = t;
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

// orig: (none) two GIF tags / A+D qwords as the GS reads them: equal?
bool same_tag(const Q4& a, const Q4& b) {
    const uint64_t lo = a[0] | static_cast<uint64_t>(a[1]) << 32, hi = a[2] | static_cast<uint64_t>(a[3]) << 32;
    const uint64_t lo2 = b[0] | static_cast<uint64_t>(b[1]) << 32, hi2 = b[2] | static_cast<uint64_t>(b[3]) << 32;
    const uint32_t nreg = ((lo >> 60) & 0xf) == 0 ? 16 : (lo >> 60) & 0xf;
    const uint64_t hmask = nreg == 16 ? ~0ull : (1ull << (4 * nreg)) - 1;
    return ((lo ^ lo2) & 0xffffc0000000ffffull) == 0 && ((hi ^ hi2) & hmask) == 0;
}
bool same_ad(const Q4& a, const Q4& b) { return a[0] == b[0] && a[1] == b[1] && (a[2] & 0xff) == (b[2] & 0xff); }
// orig: (none) a vertex's qwords as the GS reads them (STQ, RGBAQ's bytes, XYZF2's fields): equal?
bool same_vertex(const std::array<Q4, 3>& x, const std::array<Q4, 3>& y) {
    const Q4 &s = x[0], &s2 = y[0], &c = x[1], &c2 = y[1], &p = x[2], &p2 = y[2];
    return s[0] == s2[0] && s[1] == s2[1] && s[2] == s2[2] && ((c[0] ^ c2[0]) & 0xff) == 0 && ((c[1] ^ c2[1]) & 0xff) == 0 && ((c[2] ^ c2[2]) & 0xff) == 0 &&
           ((c[3] ^ c2[3]) & 0xff) == 0 && ((p[0] ^ p2[0]) & 0xffff) == 0 && ((p[1] ^ p2[1]) & 0xffff) == 0 && ((p[2] ^ p2[2]) & 0xffffff0) == 0 &&
           ((p[3] ^ p2[3]) & 0x8ff0) == 0;
}

// orig: (none) the CPU reference's sent vertices of a draw (world_mrp.h tfrag_kick on the state at the start), in their order
bool ref_vertices(const VUState& st, uint32_t start, std::vector<std::array<Q4, 3>>& out) {
    std::vector<mrpw::Kicked> k;
    if (!mrpw::tfrag_kick(st.mem.data(), st.xtop & 0x3ff, start, k)) return false;
    out.clear();
    for (const mrpw::Kicked& p : k) {
        std::array<Q4, 3> v{};
        for (size_t i = 0; i < p.q.size(); ++i) {
            if (p.part[i] == 2) v[0] = p.q[i];
            else if (p.part[i] == 3) v[1] = p.q[i];
            else if (p.part[i] == 4) {
                v[2] = p.q[i];
                out.push_back(v);
            }
        }
    }
    return true;
}

// orig: (none) the template of the draw at `st` (start `start`): its steps, emission, key, plan; checked against a run of the
// program on a copy of the state (the stream's tags, A+D and vertex count; its vertices against the CPU reference's)
std::unique_ptr<Template> trace(const VUState& st, uint32_t start, vu1::ProgramFn fn) {
    auto t = std::make_unique<Template>();
    t->start = start;
    auto fail = [&](const std::string& w) {
        t->ok = false;
        t->why = w;
        return std::move(t);
    };
    const Img im{st.mem.data(), st.xtop & 0x3ffu};
    if (!build_steps(im, start, *t)) return fail("a start the reference does not know");
    std::set<uint32_t> structural = {0, 1, 2, 3, 4}, vias;
    if (!build_emission(im, *t, structural)) return fail(t->why);
    // the qwords the steps read: their lists, the vertex infos they name (whose copies the substitutions and fix-ups move)
    for (const Step& s : t->steps) {
        if (s.kind == 0) continue;
        for (uint32_t k = 0; k < s.n; ++k) {
            structural.insert(s.a + k);
            structural.insert(s.b + k / 4);
            structural.insert(im.u16(s.b + k / 4, static_cast<int>(k % 4)));
        }
    }
    // the records (data): every vertex info's w names one (position, colour); the z of the steps' own vertex infos (M's second
    // parent, F's test) and of the parents a substitution copies over them
    std::set<uint32_t> zs;
    for (const EV& e : t->ev) vias.insert(e.via);
    for (const Step& s : t->steps)
        if (s.kind != 0)
            for (uint32_t k = 0; k < s.n; ++k) {
                const uint32_t p = im.u16(s.b + k / 4, static_cast<int>(k % 4));
                vias.insert(s.a + k);
                vias.insert(p);
                zs.insert(s.a + k);
                if (s.kind == 2) zs.insert(p);
            }
    // (the program's addresses wrap in the 16 KB memory: an offset is the base's, modulo 0x400; the record a vertex info's
    // 0x1000 names is the image's qword 0)
    auto nrm = [&](uint32_t x) { return (((im.base + x) & 0x3ffu) - im.base) & 0x3ffu; };
    uint32_t top = 9;  // (the view, 5..8)
    for (uint32_t q : structural) top = std::max(top, nrm(q) + 1);
    for (uint32_t v : vias) top = std::max({top, nrm(v) + 1, nrm(im.u16(v, 3)) + 2u});
    for (uint32_t v : zs) top = std::max(top, nrm(im.u16(v, 2)) + 2u);
    for (const Step& s : t->steps)
        if (s.kind == 0) top = std::max(top, s.a + 2u * s.n);
    t->ext = top;
    if (t->ext > kConsts || im.base + t->ext > kConsts) {
        uint32_t sm = 0, vm = 0, rm = 0;
        for (uint32_t q : structural) sm = std::max(sm, nrm(q));
        for (uint32_t v : vias) {
            vm = std::max(vm, nrm(v));
            rm = std::max(rm, nrm(im.u16(v, 3)));
        }
        for (uint32_t v : zs) rm = std::max(rm, nrm(im.u16(v, 2)));
        char b[200];
        std::snprintf(b, sizeof b, "an image past the constants (base %03x, ext %03x: structure to %03x, vertex infos to %03x, records to %03x; header %04x %04x %04x %04x)", im.base,
                      t->ext, sm, vm, rm, im.u16(0, 0), im.u16(0, 2), im.u16(1, 0), im.u16(1, 2));
        return fail(b);
    }
    std::set<uint32_t> keys;
    for (uint32_t q : structural) keys.insert(nrm(q));
    for (uint32_t q : keys) {
        t->keyq.push_back(static_cast<uint16_t>(q));
        t->keyw.push_back(im.at(q));
    }
    t->c292 = q4(im.mem, 0x292);
    t->c294 = q4(im.mem, 0x294);
    for (const Step& s : t->steps) {
        ++g_st.steps;
        if (s.serial) ++g_st.serial_steps;
    }
    // the program's run on a copy: its stream against the template's
    Kicks kk;
    auto s1 = std::make_unique<VUState>(st);
    run_start(*s1, start, fn, nullptr, kk);
    std::vector<Op> ops;
    std::vector<std::array<Q4, 3>> verts, refv;
    std::string why;
    if (!parse_kicks(kk, ops, verts, why)) return fail(why);
    if (ops.size() != t->ops.size() || verts.size() != t->ev.size()) return fail("the program kicks another stream");
    for (size_t i = 0; i < ops.size(); ++i) {
        const Op &a = t->ops[i], &b = ops[i];
        if (a.kind != b.kind) return fail("the program kicks another stream");
        if ((a.kind == OpKind::Tag && !same_tag(a.w, b.w)) || (a.kind == OpKind::Ad && !same_ad(a.w, b.w))) return fail("the program kicks other tags or A+D");
    }
    if (!ref_vertices(st, start, refv) || refv.size() != verts.size()) return fail("the reference sends another count of vertices");
    for (size_t i = 0; i < verts.size(); ++i)
        if (!same_vertex(verts[i], refv[i])) {
            char b[120];
            std::snprintf(b, sizeof b, "the reference's vertex %zu not the program's", i);
            return fail(b);
        }
    t->kicks = static_cast<uint32_t>(kk.size());
    if (!plan_of(*t)) return t;
    // the plan's words: [0] steps | form << 8, [1] vertices; per step 3 (kind | serial << 8 | band << 16, a | b << 16, n); per vertex
    // its vertex info | strip position << 16 | counts << 18
    std::vector<uint32_t> w;
    w.push_back(static_cast<uint32_t>(t->steps.size()) | static_cast<uint32_t>(t->form) << 8);
    w.push_back(static_cast<uint32_t>(t->ev.size()));
    for (const Step& s : t->steps) {
        w.push_back(s.kind | (s.serial ? 0x100u : 0u) | static_cast<uint32_t>(s.band) << 16);
        w.push_back(s.a | static_cast<uint32_t>(s.b) << 16);
        w.push_back(s.n);
    }
    for (const EV& e : t->ev) w.push_back(e.via | static_cast<uint32_t>(e.pos) << 16 | (e.counts ? 1u << 18 : 0u));
    t->g_plan = t->words.append(g_words, w.data(), w.size());
    g_st.max_ext = std::max(g_st.max_ext, t->ext);
    g_st.max_verts = std::max(g_st.max_verts, static_cast<uint32_t>(t->ev.size()));
    t->ok = true;
    return t;
}

// orig: (none) the template of the draw (interned by its structure; traced when none is)
std::shared_ptr<const Template> template_for(const VUState& st, uint32_t start, vu1::ProgramFn fn) {
    const uint8_t* m = st.mem.data();
    const uint32_t base = st.xtop & 0x3ffu;
    uint64_t h = mix(0x2545f4914f6cdd1dull, start);
    for (uint32_t q = 0; q < 5; ++q)
        for (int l = 0; l < 4; ++l) h = mix(h, w32(m, base + q, l));
    for (int l = 0; l < 4; ++l) h = mix(mix(h, w32(m, 0x292, l)), w32(m, 0x294, l));
    auto& bucket = g_templates[h];
    for (const auto& t : bucket) {
        if (t->start != start || q4(m, 0x292) != t->c292 || q4(m, 0x294) != t->c294) continue;
        bool same = true;
        for (size_t k = 0; same && k < t->keyq.size(); ++k) same = std::memcmp(m + (((base + t->keyq[k]) & 0x3ff) << 4), t->keyw[k].data(), 16) == 0;
        if (same) {
            t->used = g_clock.now();
            return t;
        }
    }
    ++g_st.lookups_missed;
    if (bucket.size() >= 256) return nullptr;
    auto t = trace(st, start, fn);
    ++g_st.templates;
    if (!t->ok) {
        ++g_st.traced_fail;
        note("a template not traced: " + t->why);
        // (a failed one matches its header and tags only)
        t->keyq = {0, 1, 2, 3, 4};
        t->keyw.clear();
        for (uint32_t q = 0; q < 5; ++q) t->keyw.push_back(q4(m, base + q));
        t->c292 = q4(m, 0x292);
        t->c294 = q4(m, 0x294);
    }
    t->used = g_clock.now();
    bucket.push_back(std::move(t));
    return bucket.back();
}

// ---- a draw's batch ----

// The frame's draws for the compute shader (per draw 4 words: its record, the image's qwords | the buffer base << 16, its plan,
// its vertices' first word), dispatched once, at the first segment of the frame drawn; (mode 3) the CPU reference's vertices
struct FrameDraws {
    const mrp::FrameWords* rec = nullptr;
    std::vector<uint32_t> d;
    uint32_t nout = 0;  // sent vertices
    bool dispatched = false;
    std::vector<uint32_t> want;  // (mode 3) per sent vertex kOutWords words, 0xffffffff: no reference
    std::unordered_set<std::shared_ptr<const Template>> held;  // the draws' templates: their words stay while a batch has the frame's draws
};
std::shared_ptr<FrameDraws> g_fd;

struct TfragBatch : gs::HostBatch {
    std::shared_ptr<mrp::FrameWords> rec;
    std::shared_ptr<FrameDraws> fd;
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

// orig: (none) the groups and segments of a draw (the drawing state of each run of its stream, the GS's registers now before it)
// appended to `b`, its sent vertices from `out`; false (`why`): a state the batch does not draw
bool add_segments(gs::Gs& gs, const Template& T, uint32_t out, TfragBatch& b, const char*& why) {
    uint64_t regs0[0x80];
    std::memcpy(regs0, gs.regs(), sizeof regs0);
    std::vector<gs::HostBatch::Group> gr;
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
        gr.push_back(std::move(g));
    }
    for (size_t k = 0; k < T.runs.size(); ++k) {
        uint32_t gi = static_cast<uint32_t>(b.groups.size());
        for (uint32_t i = 0; i < b.groups.size(); ++i)
            if (same_group(b.groups[i], gr[k])) gi = i;
        if (gi == b.groups.size()) b.groups.push_back(std::move(gr[k]));
        b.segs.push_back({gi, out, 1, T.runs[k].first, T.runs[k].n});
    }
    if (T.runs.size() > 1) ++g_st.multi_run;
    return true;
}

// orig: (none) the draw's record: the image's qwords from the buffer base, the pass's constants; its compute entry
void add_draw(const VUState& st, const std::shared_ptr<const Template>& t, TfragBatch& b, uint32_t& out) {
    const Template& T = *t;
    b.rec = mrp::frame_words();
    if (!g_fd || g_fd->rec != b.rec.get()) {
        g_fd = std::make_shared<FrameDraws>();
        g_fd->rec = b.rec.get();
    }
    b.fd = g_fd;
    b.fd->held.insert(t);
    std::vector<uint32_t>& w = b.rec->words;
    const uint32_t at = static_cast<uint32_t>(w.size());
    w.resize(at + 4 * (T.ext + kNConsts));
    const uint32_t base = st.xtop & 0x3ffu;
    std::memcpy(&w[at], &st.mem[base << 4], 16 * T.ext);  // (base + ext <= 0x290: no wrap)
    std::memcpy(&w[at + 4 * T.ext], &st.mem[kConsts << 4], 16 * kNConsts);
    out = g_fd->nout;
    g_fd->d.insert(g_fd->d.end(), {at, T.ext | base << 16, T.g_plan, out * kOutWords});
    g_fd->nout += static_cast<uint32_t>(T.ev.size());
}

// orig: (none) the GS's registers as the kicks leave them (gif_state_only): the stream's register writes in order (PRIM by PRE and
// the A+D, as one A+D packet), then the vertex queue it leaves, its vertices poisoned (kPoisonS / kPoisonRgba: only the GPU works
// them out; mode 3 counts the primitives that read them)
void gs_state_after(gs::Gs& gs, const Template& t) {
    std::vector<Q4> s;
    s.reserve(t.all_writes.size() + 2 + 3 * t.tail);
    s.push_back({static_cast<uint32_t>(t.all_writes.size()), 1u << 28, 0xe, 0});
    for (const auto& [reg, v] : t.all_writes) s.push_back({static_cast<uint32_t>(v), static_cast<uint32_t>(v >> 32), reg, 0});
    s.push_back({t.tail | 0x8000u, 3u << 28, 0x412, 0});
    for (uint32_t k = 0; k < t.tail; ++k) {
        s.push_back({kPoisonS, kPoisonS, kPoisonS, 0});
        s.push_back({kPoisonRgba[0], kPoisonRgba[1], kPoisonRgba[2], kPoisonRgba[3]});
        s.push_back({0xfff0u, 0xfff0u, 0x10u, 0x8000u});
    }
    gs.gif_state_only(reinterpret_cast<const uint8_t*>(s.data()), static_cast<uint32_t>(s.size()));
}

// orig: (none) the replica's primitives of the draw (as Gs::vertex_kick makes them of the kicks) from sent vertices `v` (the CPU
// reference's) on the template's corners: the CPU expansion
// (u, v: the UV register's, which the kicks leave as it was and each vertex takes)
void expand(const Template& t, const TfragBatch& b, size_t seg0, const std::vector<std::array<Q4, 3>>& v, float u, float vv, std::vector<gs::Primitive>& out) {
    for (size_t si = seg0; si < b.segs.size(); ++si) {
        const auto& sg = b.segs[si];
        const gs::HostBatch::Group& g = b.groups[sg.group];
        const float ox = static_cast<float>(bits(g.st.xyoffset, 0, 16)), oy = static_cast<float>(bits(g.st.xyoffset, 32, 16));
        for (uint32_t c = 0; c + 2 < sg.d; c += 3) {
            const uint32_t* cw = g_words.data() + sg.c + c;
            if ((v[cw[2]][2][3] >> 15) & 1) continue;  // (ADC: no triangle)
            gs::Primitive p;
            p.type = 3;
            p.st = g.st;
            p.vu = true;
            for (uint32_t k = 0; k < 3; ++k) {
                const auto& x = v[cw[k]];
                gs::Vertex o;
                o.x = (static_cast<float>(x[2][0] & 0xffff) - ox) / 16.0f;
                o.y = (static_cast<float>(x[2][1] & 0xffff) - oy) / 16.0f;
                o.z = (x[2][2] >> 4) & 0xffffff;
                o.fog = static_cast<uint8_t>((x[2][3] >> 4) & 0xff);
                o.r = static_cast<uint8_t>(x[1][0] & 0xff);
                o.g = static_cast<uint8_t>(x[1][1] & 0xff);
                o.b = static_cast<uint8_t>(x[1][2] & 0xff);
                o.a = static_cast<uint8_t>(x[1][3] & 0xff);
                o.s = vun::f_of(x[0][0]);
                o.t = vun::f_of(x[0][1]);
                o.q = vun::f_of(x[0][2]);
                o.u = u;
                o.v = vv;
                p.v.push_back(o);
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
    (void)t;
}

// ---- the VU1 state the draw leaves ----

// orig: (none) what the draw leaves that later starts read, by hand (shown by mode 2): the clip flag cleared (the strip change's
// FCSET 0, the last thing the emission does; tfrag B's start 0x002 reads the flags it finds, a later program's pipeline starting
// from the flag register). The rest the program leaves (its registers' temporaries, the image it changed in place, its packets)
// no later start reads before setting it: mode 2 follows it through them.
void skip_state(VUState& st, const Template& t) {
    st.clipflag = 0;
    st.clip_visible = 0;
    (void)t;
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
    if (a.clipflag != b.clipflag) d.push_back("clip");
    if (a.clip_visible != b.clip_visible) d.push_back("clip (as FCxxx see it)");
    bool mo = false, mi = false;
    for (uint32_t q = 0; q < 0x400; ++q) {
        if (std::memcmp(&a.mem[q * 16], &b.mem[q * 16], 16) == 0) continue;
        bool in_out = false;
        for (const auto& [lo, n] : out) in_out = in_out || ((q - lo) & 0x3ff) < n;
        if (in_out) mo = true;
        else mi = true;
    }
    if (mi) d.push_back("mem (the image)");
    if (mo) d.push_back("mem (the kicks' packets)");
}

// orig: (none) two GIF streams as the GS reads them (the PACKED registers' bits it takes; the rest whole), past their EOPs: equal?
bool same_stream(const std::vector<Q4>& a, const std::vector<Q4>& b) {
    if (a.size() != b.size()) return false;
    size_t i = 0;
    while (i < a.size()) {
        if (!same_tag(a[i], b[i])) return false;
        const uint64_t lo = static_cast<uint64_t>(a[i][0]) | static_cast<uint64_t>(a[i][1]) << 32;
        const uint64_t hi = static_cast<uint64_t>(a[i][2]) | static_cast<uint64_t>(a[i][3]) << 32;
        ++i;
        const uint32_t nloop = lo & 0x7fff, flg = (lo >> 58) & 3, nreg = ((lo >> 60) & 0xf) == 0 ? 16 : (lo >> 60) & 0xf;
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
            else if (reg == 0xe) eq = same_ad(x, y);
            else if (reg == 0xf) eq = true;
            else eq = x == y;
            if (!eq) return false;
        }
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
void prop_start(uint32_t start, vu1::ProgramFn fn, const Kicks& real_kicks, uint64_t hash, const VUState& real_before) {
    ++g_st.prop_starts;
    Kicks ak;
    std::vector<std::string> before;
    state_diff(*g_prop.alt, real_before, {}, before);
    const auto alt0 = std::make_unique<VUState>(*g_prop.alt);
    run_start(*g_prop.alt, start, fn, nullptr, ak);
    g_st.prop_kicks += real_kicks.size();
    std::vector<Q4> a, b;
    for (const auto& k : ak) a.insert(a.end(), k.begin(), k.end());
    for (const auto& k : real_kicks) b.insert(b.end(), k.begin(), k.end());
    if (!same_stream(a, b)) {
        ++g_st.prop_kick_differ;
        ++g_st.prop_by_start[start];
        char buf[160];
        const char* name = "?";
        int np = 0;
        const Vu1Program* progs = vu1_programs(np);
        for (int i = 0; i < np; ++i)
            if (progs[i].hash == hash) name = progs[i].name;
        std::string d;
        for (size_t i = 0; i < before.size() && i < 60; ++i) d += " " + before[i];
        // (which of the differing registers decides it: each taken from the real state alone)
        auto stream = [](const Kicks& k) {
            std::vector<Q4> v;
            for (const auto& p : k) v.insert(v.end(), p.begin(), p.end());
            return v;
        };
        const std::vector<Q4> want = stream(real_kicks);
        std::string dec;
        for (int r = 0; r < 16 + 32 * 4 + 4 + 7; ++r) {
            auto t = std::make_unique<VUState>(*alt0);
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
                default: t->clipflag = real_before.clipflag; t->clip_visible = real_before.clip_visible; nm = "clip"; break;
                }
            }
            Kicks k2;
            run_start(*t, start, fn, nullptr, k2);
            if (same_stream(stream(k2), want)) dec += " " + nm;
        }
        note("  the register alone that makes the kicks the same:" + (dec.empty() ? std::string(" none") : dec));
        std::snprintf(buf, sizeof buf, "a later start (%s %03x) kicks otherwise from the state the batches leave: %zu kicks, %zu; the states differed in:", name, start, ak.size(),
                      real_kicks.size());
        note(buf + d);
    }
}

void report();

bool same_v(const gs::Vertex& a, const gs::Vertex& c) {
    return std::memcmp(&a.x, &c.x, 4) == 0 && std::memcmp(&a.y, &c.y, 4) == 0 && a.z == c.z && a.r == c.r && a.g == c.g && a.b == c.b && a.a == c.a &&
           std::memcmp(&a.q, &c.q, 4) == 0 && std::memcmp(&a.s, &c.s, 4) == 0 && std::memcmp(&a.t, &c.t, 4) == 0 && std::memcmp(&a.u, &c.u, 4) == 0 &&
           std::memcmp(&a.v, &c.v, 4) == 0 && a.fog == c.fog;
}

// orig: (none) (mode 2) a draw checked: the program runs (its kicks to the GS), the batch made of the same inputs compared
bool check_draw(vu1::Vu1& vu, uint32_t start, vu1::ProgramFn fn, const std::function<void(uint32_t)>& kick, const Template* T) {
    gs::Gs& gs = gs::gs_global();
    const auto pre = std::make_unique<VUState>(vu.st);
    TfragBatch b;
    const char* why = "";
    const bool batch_ok = T != nullptr && add_segments(gs, *T, 0, b, why);
    if (T != nullptr && !batch_ok) ++g_st.fallback[why];
    if (g_prop.on) {
        prop_merge(vu.st);
        if (batch_ok) {
            const std::shared_ptr<const Template> at = template_for(*g_prop.alt, start, fn);
            if (at.get() != T) {
                ++g_st.prop_batch_differ;
                note("a draw start's batch, from the state the batches leave, is another");
                Kicks ak;
                run_start(*g_prop.alt, start, fn, nullptr, ak);
            } else {
                skip_state(*g_prop.alt, *T);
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
    {  // the GS's state the batch leaves (its stream's writes, the queue's length; the queue's vertices poisoned) against the kicks'
        const gs::Gs::RegState real = gs.reg_state();
        gs.set_reg_state(gs_before);
        gs_state_after(gs, *T);
        const gs::Gs::RegState mine = gs.reg_state();
        gs.set_reg_state(real);
        bool same = mine.tag_left == real.tag_left && mine.tag_flg == real.tag_flg && mine.tag_nreg == real.tag_nreg && mine.tag_reg == real.tag_reg;
        int r = -1;
        for (int k = 0; k < 0x80; ++k)
            if (k != 0x01 && mine.regs[k] != real.regs[k]) {
                same = false;
                if (r < 0) r = k;
            }
        ++g_st.gs_state_checked;
        ++g_st.gs_tail_checked;
        if (mine.queue.size() != real.queue.size()) ++g_st.gs_tail_len_differ;
        if (!same) {
            ++g_st.gs_state_differ;
            char buf[160];
            std::snprintf(buf, sizeof buf, "the GS's state after a batch is not the kicks' (register %02x)", r);
            note(buf);
        }
    }
    // the kicks: the CPU reference's against the program's (one stream: the reference's kicks may split otherwise)
    std::vector<std::array<Q4, 3>> refv;
    std::vector<mrpw::Kicked> rk;
    mrpw::tfrag_kick(pre->mem.data(), pre->xtop & 0x3ff, start, rk);
    std::vector<Q4> want, got;
    for (const auto& k : rk) want.insert(want.end(), k.q.begin(), k.q.end());
    for (const auto& k : kicks) got.insert(got.end(), k.begin(), k.end());
    g_st.kick_qwords += got.size();
    if (!same_stream(want, got)) {
        ++g_st.kick_differ;
        char buf[160];
        std::snprintf(buf, sizeof buf, "draw %03x xtop %03x: the reference's stream (%zu qwords) not the program's (%zu)", start, pre->xtop, want.size(), got.size());
        note(buf);
    }
    if (!ref_vertices(*pre, start, refv) || refv.size() != T->ev.size()) {
        ++g_st.ref_differ;
        note("the reference's vertices not the template's count");
    } else {
        // the triangles: the batch's (the CPU expansion) against the replica's primitives of the kicks
        std::vector<gs::Primitive> mine;
        expand(*T, b, 0, refv, gs_before.cur.u, gs_before.cur.v, mine);
        g_st.prims += mine.size();
        if (mine.size() != n1 - n0) {
            ++g_st.prim_count_differ;
            char buf[120];
            std::snprintf(buf, sizeof buf, "draw %03x xtop %03x: %zu triangles, the replica %zu", start, pre->xtop, mine.size(), n1 - n0);
            note(buf);
        }
        for (size_t i = 0; i < mine.size() && n0 + i < n1; ++i) {
            const gs::Primitive& w = mine[i];
            const gs::Primitive& g = gs.primitives()[n0 + i];
            gs::HostBatch::Group gw, gg;
            gw.st = w.st;
            gg.st = g.st;
            bool same = g.type == 3 && same_group(gw, gg) && w.tex == g.tex && w.mip_lo == g.mip_lo && w.mip_n == g.mip_n && g.vu && g.v.size() == 3;
            for (int m = 0; same && m < w.mip_n; ++m) same = w.mip_tex0[m] == g.mip_tex0[m] && w.mip_tex[m] == g.mip_tex[m];
            for (size_t k = 0; same && k < 3; ++k) same = same_v(w.v[k], g.v[k]);
            if (!same) {
                ++g_st.prim_differ;
                {
                    std::string f;
                    if (g.type != 3) f += " type";
                    if (!same_group(gw, gg)) f += " state";
                    if (w.tex != g.tex) f += " tex";
                    if (w.mip_lo != g.mip_lo || w.mip_n != g.mip_n) f += " mip";
                    if (!g.vu) f += " vu";
                    for (size_t k = 0; k < 3 && k < g.v.size(); ++k) {
                        const gs::Vertex &a = w.v[k], &c = g.v[k];
                        if (std::memcmp(&a.x, &c.x, 4) || std::memcmp(&a.y, &c.y, 4)) f += " xy";
                        if (a.z != c.z) f += " z";
                        if (a.r != c.r || a.g != c.g || a.b != c.b || a.a != c.a) f += " rgba";
                        if (std::memcmp(&a.s, &c.s, 4) || std::memcmp(&a.t, &c.t, 4) || std::memcmp(&a.q, &c.q, 4)) f += " stq";
                        if (std::memcmp(&a.u, &c.u, 4) || std::memcmp(&a.v, &c.v, 4)) f += " uv";
                        if (a.fog != c.fog) f += " fog";
                    }
                    note("  differs in:" + f);
                }
                char buf[200];
                std::snprintf(buf, sizeof buf, "draw %03x: triangle %zu differs (the replica's at %.2f %.2f, the batch's %.2f %.2f)", start, i, g.v.empty() ? 0.0 : g.v[0].x,
                              g.v.empty() ? 0.0 : g.v[0].y, w.v[0].x, w.v[0].y);
                note(buf);
            }
        }
    }
    // the VU1 state: skip_state's against the program's
    skip_state(*pre, *T);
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

using PfnDispatchCompute = void(APIENTRYP)(GLuint, GLuint, GLuint);
using PfnMemoryBarrier = void(APIENTRYP)(GLbitfield);
PfnDispatchCompute p_dispatch = nullptr;
PfnMemoryBarrier p_barrier = nullptr;
constexpr GLenum kComputeShader = 0x91B9;
constexpr GLbitfield kSsboBarrier = 0x2000;

// The compute shader: a workgroup per draw. The image into shared memory, the steps (world_mrp.cpp tf_transform / tf_morph /
// tf_fix: their iterations over the workgroup unless the plan says they depend on each other), the emission in two phases (the
// guard band's flags; then each vertex: Q, STQ, F with its ADC, RGBA, XYZF2), every float operation the reference's in its order
// as the program computes it (kVuGlsl: toward zero, flushed). rac1-native-game's mrp_tfrag_gpu.cpp kCs.
const char* kCsHead = R"(#version 430 core
layout(local_size_x = 64) in;
layout(std430, binding = 0) readonly buffer MrpTemplates { uint tw[]; };
layout(std430, binding = 1) readonly buffer MrpRecords { uint rw[]; };
layout(std430, binding = 2) readonly buffer TfDraws { uint dw[]; };
layout(std430, binding = 3) writeonly buffer TfOut { uint ow[]; };
)";
const char* kCsMain = R"(
shared uvec4 vu[0x290];
shared uvec4 kc[14];
shared uint fl[1024];  // the guard band's flags, a byte per sent vertex
uint NQ, B;
// an offset from the base as the program's addresses wrap (modulo 0x400)
uint wrap(uint a) { return (((a + B) & 0x3ffu) - B) & 0x3ffu; }
uvec4 at(uint a) { a = wrap(a); return a < NQ ? vu[a] : uvec4(0u); }
float fa(uint a, uint l) { return uintBitsToFloat(at(a)[l]); }
float kf(uint c, uint l) { return uintBitsToFloat(kc[c - 0x290u][l]); }
uint u16(uint a, uint l) { return at(a)[l] & 0xffffu; }
vec4 ld(uint a) { return uintBitsToFloat(at(a)); }
void stu(uint a, uvec4 v) { a = wrap(a); if (a < NQ) vu[a] = v; }
void st(uint a, vec4 v) { stu(a, floatBitsToUint(v)); }
float A(float a, float b) { return uintBitsToFloat(vu_res(vu_add(vu_cop(floatBitsToUint(a)), vu_cop(floatBitsToUint(b))))); }
float Mu(float a, float b) { return uintBitsToFloat(vu_res(vu_mul(vu_cop(floatBitsToUint(a)), vu_cop(floatBitsToUint(b))))); }
vec4 A4(vec4 a, vec4 b) { return vec4(A(a.x, b.x), A(a.y, b.y), A(a.z, b.z), A(a.w, b.w)); }
vec4 M4(vec4 a, vec4 b) { return vec4(Mu(a.x, b.x), Mu(a.y, b.y), Mu(a.z, b.z), Mu(a.w, b.w)); }
vec4 M4s(vec4 a, float b) { return vec4(Mu(a.x, b), Mu(a.y, b), Mu(a.z, b), Mu(a.w, b)); }
// ITOF0 as the game's thread converts (toward zero: the bits below the float's 24 dropped)
float itofz(uint u) {
    int i = int(u);
    uint m = i < 0 ? uint(-i) : uint(i);
    int b = findMSB(m);
    if (b > 23) m &= ~((1u << uint(b - 23)) - 1u);
    float f = float(m);
    return i < 0 ? -f : f;
}
vec4 itof0(uint a) { uvec4 q = at(a); return vec4(itofz(q.x), itofz(q.y), itofz(q.z), itofz(q.w)); }
// p = T + R0 x + R1 y + R2 z (the FMAC chain's order), the view at 5..8
vec4 xform(vec4 p) {
    vec4 a = ld(8u);
    a = A4(a, M4s(ld(5u), p.x));
    a = A4(a, M4s(ld(6u), p.y));
    return A4(a, M4s(ld(7u), p.z));
}
float fmin_(float a, float b) { return b < a ? b : a; }
float fmax_(float a, float b) { return a < b ? b : a; }
uint ftoi0(float v) {
    if (isnan(v)) return 0x7fffffffu;
    if (!(v < 2147483648.0)) return 0x7fffffffu;
    if (!(v > -2147483648.0)) return 0x80000000u;
    return uint(int(v));
}
uint ftoi4(float f) { return ftoi0(Mu(f, 16.0)); }

void step_iter(uint kind, uint band, uint a, uint b, uint k) {
    if (kind == 0u) {  // T (micro 0x04f / 0x052): the record through the view, its colour ITOF0
        uint ad = a + 2u * k;
        vec4 p = xform(itof0(ad));
        vec4 c = itof0(ad + 1u);
        st(ad, p);
        st(ad + 1u, c);
    } else if (kind <= 2u) {  // M / MS (micro 0x093 / 0x08a, band A 0x29a; 0x156 / 0x160, band B 0x29b): f = clamp(c + k p.w), p' = (P1 + P2) f.x + p f.y
        float kx = kf(band, 0u), ky = kf(band, 1u), cx = kf(band + 2u, 0u), cy = kf(band + 2u, 1u), thr = kf(band, 3u);
        float mx = kf(0x291u, 0u), my = kf(0x291u, 1u);
        uint via = a + k;
        uint rec = u16(via, 3u);
        uint pvi = at(b + k / 4u)[k % 4u] & 0xffffu;
        uint r1 = u16(pvi, 3u), r2 = u16(via, 2u);
        vec4 p = xform(itof0(rec));
        vec4 c = itof0(rec + 1u);
        vec4 P1 = ld(r1), C1 = ld(r1 + 1u), P2 = ld(r2), C2 = ld(r2 + 1u);
        float fx = A(Mu(cx, 1.0), Mu(kx, p.w));
        float fy = A(Mu(cy, 1.0), Mu(ky, p.w));
        fx = fmax_(fmin_(fx, mx), 0.0);
        fy = fmax_(fmin_(fy, my), 0.0);
        vec4 S = A4(P1, P2);
        vec4 SC = A4(C1, C2);
        vec4 po = A4(M4s(S, fx), M4s(p, fy));
        vec4 co = A4(M4s(SC, fx), M4s(c, fy));
        if (kind == 2u && A(P1.w, -thr) < 0.0 && A(P2.w, -thr) < 0.0) {
            stu(via, at(pvi));
            return;
        }
        st(rec, po);
        st(rec + 1u, co);
    } else {  // F (micro 0x278 / 0x27d): the list entry takes the second index's vertex info when both records are past the threshold
        float thr = kf(band, 3u);
        uint la = a + k;
        uint vi = at(b + k / 4u)[k % 4u] & 0xffffu;
        uint ra = u16(la, 2u), rb = u16(vi, 3u);
        if (A(fa(ra, 3u), -thr) < 0.0 && A(fa(rb, 3u), -thr) < 0.0) stu(la, at(vi));
    }
}

void main() {
    uint di = gl_WorkGroupID.x;
    uint tid = gl_LocalInvocationID.x;
    uint R = dw[4u * di], ext = dw[4u * di + 1u] & 0xffffu, P = dw[4u * di + 2u], O = dw[4u * di + 3u];
    B = dw[4u * di + 1u] >> 16;
    NQ = min(ext, 0x290u);
    for (uint q = tid; q < NQ; q += 64u) vu[q] = uvec4(rw[R + 4u * q], rw[R + 4u * q + 1u], rw[R + 4u * q + 2u], rw[R + 4u * q + 3u]);
    if (tid < 14u) {
        uint c = R + 4u * ext + 4u * tid;
        kc[tid] = uvec4(rw[c], rw[c + 1u], rw[c + 2u], rw[c + 3u]);
    }
    for (uint j = tid; j < 1024u; j += 64u) fl[j] = 0u;
    memoryBarrierShared();
    barrier();
    uint hdr = tw[P];
    uint nsteps = min(hdr & 0xffu, 4u);
    int form = int((hdr >> 8) & 7u);
    uint nv = min(tw[P + 1u], 4096u);
    uint sp = P + 2u;
    for (uint si = 0u; si < nsteps; ++si) {
        uint w0 = tw[sp], w1 = tw[sp + 1u], n = min(tw[sp + 2u], 0x290u * 4u);
        sp += 3u;
        uint kind = w0 & 0xffu, band = w0 >> 16, a = w1 & 0xffffu, b = w1 >> 16;
        if ((w0 & 0x100u) != 0u) {
            if (tid == 0u)
                for (uint k = 0u; k < n; ++k) step_iter(kind, band, a, b, k);
        } else {
            for (uint k = tid; k < n; k += 64u) step_iter(kind, band, a, b, k);
        }
        memoryBarrierShared();
        barrier();
    }
    uint vp = sp;
    bool guard = form == 1 || form == 3;
    uint tex = u16(4u, 3u);
    float stoff = form == 1 ? fa(tex + 1u, 3u) : kf(0x291u, 2u);
    vec4 c0 = uintBitsToFloat(kc[0]), c4 = uintBitsToFloat(kc[8]), c5 = uintBitsToFloat(kc[5]), c6 = uintBitsToFloat(kc[6]);
    if (guard) {  // phase 1: the guard band's flags (0x382 / 0x652: CLIPW of P x C6 against its w)
        for (uint j = tid; j < nv; j += 64u) {
            uint rec = u16(tw[vp + j] & 0xffffu, 3u);
            vec4 Pj = form <= 1 ? ld(rec) : xform(itof0(rec));
            vec4 g = M4(Pj, c6);
            float w = abs(g.w);
            uint f = 0u;
            if (g.x > w) f |= 1u;
            if (g.x < -w) f |= 2u;
            if (g.y > w) f |= 4u;
            if (g.y < -w) f |= 8u;
            if (g.z > w) f |= 16u;
            if (g.z < -w) f |= 32u;
            if (f != 0u) atomicOr(fl[j >> 2], f << (8u * (j & 3u)));
        }
        memoryBarrierShared();
        barrier();
    }
    for (uint j = tid; j < nv; j += 64u) {  // phase 2: the vertices (0x45d / 0x382 / 0x51d / 0x652)
        uint v0 = tw[vp + j];
        uint via = v0 & 0xffffu, pos = (v0 >> 16) & 3u;
        uint rec = u16(via, 3u);
        vec4 Pj = form <= 1 ? ld(rec) : xform(itof0(rec));
        float s0 = A(fa(via, 0u), -stoff);
        float t0 = A(fa(via, 1u), -stoff);
        float q0 = A(A(1.0, stoff), -stoff);
        bool adc = false;
        if (guard) {
            uint h = 0u;
            if ((v0 & (1u << 18)) != 0u) h |= (fl[j >> 2] >> (8u * (j & 3u))) & 0xffu;
            if (pos >= 1u && (tw[vp + j - 1u] & (1u << 18)) != 0u) h |= (fl[(j - 1u) >> 2] >> (8u * ((j - 1u) & 3u))) & 0xffu;
            if (pos >= 2u && (tw[vp + j - 2u] & (1u << 18)) != 0u) h |= (fl[(j - 2u) >> 2] >> (8u * ((j - 2u) & 3u))) & 0xffu;
            adc = h != 0u;
        }
        float q = vu_div(floatBitsToUint(c0.x), floatBitsToUint(Pj.w));
        float px = Mu(Pj.x, q), py = Mu(Pj.y, q), pz = Mu(Pj.z, q);
        float ss = Mu(s0, q), tt = Mu(t0, q), qq = Mu(q0, q);
        px = A(px, c5.x);
        py = A(py, c5.y);
        pz = A(pz, c5.z);
        float fw = A(Pj.w, c5.w);
        if (form == 3) { fw = fmin_(fw, c0.z); fw = fmax_(fw, c0.y); }
        else { fw = fmax_(fw, c0.y); fw = fmin_(fw, c0.z); }
        if (adc) fw = A(fw, c0.w);
        uvec4 rgba;
        if (form <= 1) {
            vec4 C = M4(ld(rec + 1u), c4);
            rgba = uvec4(ftoi0(C.x), ftoi0(C.y), ftoi0(C.z), ftoi0(C.w));
        } else {
            rgba = at(rec + 1u);
        }
        uint o = O + 8u * j;
        ow[o] = floatBitsToUint(ss);
        ow[o + 1u] = floatBitsToUint(tt);
        ow[o + 2u] = floatBitsToUint(qq);
        ow[o + 3u] = (rgba.x & 0xffu) | (rgba.y & 0xffu) << 8 | (rgba.z & 0xffu) << 16 | (rgba.w & 0xffu) << 24;
        ow[o + 4u] = ftoi4(px);
        ow[o + 5u] = ftoi4(py);
        ow[o + 6u] = ftoi4(pz);
        ow[o + 7u] = ftoi4(fw);
    }
}
)";

// The segments' vertex shader: a corner's sent vertex (the compute shader's words) as the replica makes it of the kick (tie_mrp.cpp's
// conversion); a triangle whose closing vertex has ADC (XYZF2's bit 15) dropped
const char* kVsHead = R"(#version 430 core
layout(std430, binding = 0) readonly buffer MrpTemplates { uint tw[]; };
layout(std430, binding = 3) readonly buffer TfOut { uint ow[]; };
uniform int uOut, uFirst, uFlat;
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
void main() {
    uint kv = tw[gl_VertexID];
    int c0 = uFirst + (gl_VertexID - uFirst) / 3 * 3;  // (the triangle's first corner)
    uint kc = tw[c0 + 2];
    int o = uOut + int(kv) * 8, oc = uOut + int(kc) * 8;
    bool drop = ((ow[oc + 7] >> 15) & 1u) != 0u;
    uint s = ow[o], t = ow[o + 1], h = ow[o + 2];
    uint c = uFlat != 0 ? ow[oc + 3] : ow[o + 3];
    uint X = ow[o + 4], Y = ow[o + 5], Z = ow[o + 6], f = ow[o + 7];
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
    if (uDepthMode == 2) d = vu_rt_depth(uDepthAB.x, z24);
    else if (uDepthMode != 0) d = clamp((uDepthAB.x + uDepthAB.y) + (uDepthAB.z + uDepthAB.w) * float(z24), 0.0, 1.0);  // (a DepthMap: no caller gives one)
    vec2 aPos = vec2(uintBitsToFloat(floatBitsToUint(x) ^ uLaunder), uintBitsToFloat(floatBitsToUint(y) ^ uLaunder));
    float aDepth = uintBitsToFloat(floatBitsToUint(d) ^ uLaunder);
    float yy = uRt != 0 ? aPos.y / uFb.y * 2.0 - 1.0 : 1.0 - aPos.y / uFb.y * 2.0;
    gl_Position = vec4((aPos.x / uFb.x * 2.0 - 1.0) * uScaleX, yy, aDepth * 2.0 - 1.0, 1.0);
    if (drop) gl_Position = vec4(2.0, 2.0, 2.0, 1.0);  // (ADC: outside the clip volume, the triangle not drawn)
}
)";

struct ProgLocs {
    bool table = false;
    GLint out = -1, first = -1, flat = -1, off = -1, launder = -1, byte = -1, texwh = -1;
};
std::map<unsigned, ProgLocs> g_locs;
GLuint g_vao = 0, g_cs = 0, g_draw_buf = 0, g_out_buf = 0;
size_t g_out_cap = 0;

// orig: (none) (mode 3) the frame's primitives that read the poisoned tail a batch left (a later vertex continuing its queue, or
// taking its STQ / RGBAQ)
void poison_scan() {
    ++g_st.poison_frames;
    for (const gs::Primitive& p : gs::gs_global().primitives()) {
        bool hit = false;
        for (const gs::Vertex& v : p.v)
            hit = hit || vun::u_of(v.s) == kPoisonS || vun::u_of(v.t) == kPoisonS || vun::u_of(v.q) == kPoisonS ||
                  (v.r == kPoisonRgba[0] && v.g == kPoisonRgba[1] && v.b == kPoisonRgba[2] && v.a == kPoisonRgba[3]);
        ++g_st.poison_prims;
        if (hit) {
            ++g_st.poison_read;
            note("a primitive reads the poisoned tail of a batch");
        }
    }
}

// orig: (none) the frame's compute dispatch (at its first segment drawn): its draws, its vertices' buffer; (mode 3) read back
void dispatch(const TfragBatch& b, unsigned prog) {
    FrameDraws& fd = *b.fd;
    fd.dispatched = true;
    if (fd.d.empty()) return;
    mrp::bind_frame_words(b.rec, 1);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, g_words.buffer());
    if (g_draw_buf == 0) glGenBuffers(1, &g_draw_buf);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, g_draw_buf);
    glBufferData(GL_SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(fd.d.size() * 4), fd.d.data(), GL_STREAM_DRAW);
    if (g_out_buf == 0) glGenBuffers(1, &g_out_buf);
    const size_t need = std::max<size_t>(static_cast<size_t>(fd.nout) * kOutWords * 4, 16);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, g_out_buf);
    if (need > g_out_cap) {
        g_out_cap = need * 2;
        glBufferData(GL_SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(g_out_cap), nullptr, GL_DYNAMIC_COPY);
    }
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, g_draw_buf);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, g_out_buf);
    glUseProgram(g_cs);
    p_dispatch(static_cast<GLuint>(fd.d.size() / 4), 1, 1);
    p_barrier(kSsboBarrier);
    glUseProgram(prog);
    if (g_mode != 3) return;
    ++g_st.gpu_frames;
    std::vector<uint32_t> got(static_cast<size_t>(fd.nout) * kOutWords);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, g_out_buf);
    glGetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, static_cast<GLsizeiptr>(got.size() * 4), got.data());
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
    static const char* const kName[kOutWords] = {"s", "t", "q", "rgba", "x", "y", "z", "f"};
    for (uint32_t v = 0; v < fd.nout && (v + 1) * kOutWords <= fd.want.size(); ++v) {
        if (fd.want[v * kOutWords] == 0xffffffffu && fd.want[v * kOutWords + 7] == 0xffffffffu) continue;
        ++g_st.gpu_vertices;
        for (uint32_t k = 0; k < kOutWords; ++k)
            if (got[v * kOutWords + k] != fd.want[v * kOutWords + k]) {
                ++g_st.gpu_differ;
                char buf[200];
                std::snprintf(buf, sizeof buf, "GPU vertex %u: %s %08x, the CPU reference's %08x", v, kName[k], got[v * kOutWords + k], fd.want[v * kOutWords + k]);
                note(buf);
                break;
            }
    }
    poison_scan();
}

// orig: (none) the drawer of a segment (gs_draw.h BatchDrawer: its group's GS state set, its program in use)
void draw_segment(const gs::HostBatch& hb, size_t si, unsigned prog) {
    RAC3_PROF_ZONE(kMrpTfrag);  // (the profiler: this drawer's CPU side)
    if (!mrp::layer_shown(mrp::kLayerTfrag)) return;  // (the debug menu: this layer hidden)
    const TfragBatch& b = static_cast<const TfragBatch&>(hb);
    if (!b.fd->dispatched) dispatch(b, prog);
    const gs::HostBatch::Segment& sg = b.segs[si];
    const gs::HostBatch::Group& g = b.groups[sg.group];
    ProgLocs& L = g_locs[prog];
    if (!L.table) {
        mrp::set_byte_table(L.byte);
        L.table = true;
    }
    glBindVertexArray(g_vao);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, g_words.buffer());
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, g_out_buf);
    glUniform1i(L.out, static_cast<GLint>(sg.a * kOutWords));
    glUniform2f(L.off, static_cast<float>(bits(g.st.xyoffset, 0, 16)), static_cast<float>(bits(g.st.xyoffset, 32, 16)));
    const float tw = static_cast<float>(1 << std::min(10u, bits(g.st.tex0, 26, 4))), th = static_cast<float>(1 << std::min(10u, bits(g.st.tex0, 30, 4)));
    glUniform4f(L.texwh, tw, th, tw, th);
    glUniform1i(L.first, static_cast<GLint>(sg.c));
    glUniform1i(L.flat, g.flat ? 1 : 0);
    glDrawArrays(GL_TRIANGLES, static_cast<GLint>(sg.c), static_cast<GLsizei>(sg.d));
}

// orig: (none) a shader of `src` (`type`), 0 when it does not compile
GLuint compile(GLenum type, const std::string& src) {
    const GLuint s = glCreateShader(type);
    const char* p = src.c_str();
    glShaderSource(s, 1, &p, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (ok == 0) {
        char log[2048];
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        std::fprintf(stderr, "[mrp tfrag] shader: %s\n", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

// orig: (none) the compute program, the drawer's program and its uniforms
bool gl_init() {
    p_dispatch = reinterpret_cast<PfnDispatchCompute>(glfwGetProcAddress("glDispatchCompute"));
    p_barrier = reinterpret_cast<PfnMemoryBarrier>(glfwGetProcAddress("glMemoryBarrier"));
    if (p_dispatch == nullptr || p_barrier == nullptr) return false;
    const GLuint cs = compile(kComputeShader, std::string(kCsHead) + mrp::kVuGlsl + kCsMain);
    if (cs == 0) return false;
    g_cs = glCreateProgram();
    glAttachShader(g_cs, cs);
    glLinkProgram(g_cs);
    GLint ok = 0;
    glGetProgramiv(g_cs, GL_LINK_STATUS, &ok);
    glDeleteShader(cs);
    if (ok == 0) return false;
    const std::string vs = std::string(kVsHead) + mrp::kVuGlsl + kVsMain;
    gs::BatchDrawer d;
    d.program = gs::batch_program(vs.c_str());
    if (d.program == 0) return false;
    const GLuint p = d.program;
    ProgLocs& L = g_locs[p];
    L.out = glGetUniformLocation(p, "uOut");
    L.first = glGetUniformLocation(p, "uFirst");
    L.flat = glGetUniformLocation(p, "uFlat");
    L.off = glGetUniformLocation(p, "uOff");
    L.launder = glGetUniformLocation(p, "uLaunder");
    L.byte = glGetUniformLocation(p, "uByte");
    L.texwh = glGetUniformLocation(p, "uTexWH");
    glUseProgram(p);
    glUniform1ui(L.launder, 0u);
    glUniform1i(glGetUniformLocation(p, "uDepthMode"), 0);
    glUseProgram(0);
    glGenVertexArrays(1, &g_vao);
    d.draw = &draw_segment;
    gs::set_batch_drawer(kKind, d);
    return true;
}

// ---- the start hook ----

std::shared_ptr<TfragBatch> g_last;  // the batch the last draw made, while the next may join it (nothing kicked since)

// orig: (none) a draw (mode 1 / 3 / 4): drawn as a batch, the program not run; false: left to the program. A draw right after the
// last batch (nothing kicked since) joins it: its segments added.
bool draw_start(vu1::Vu1& vu, uint32_t start, const std::shared_ptr<const Template>& t, bool twin) {
    const Template& T = *t;
    gs::Gs& gs = gs::gs_global();
    const auto& prims = gs.primitives();
    const bool join = !twin && g_last && !prims.empty() && prims.back().type == 9 && prims.back().batch.get() == g_last.get() && !g_last->rec->sealed &&
                      g_fd && g_last->fd == g_fd && g_fd->rec == mrp::frame_words().get();
    std::shared_ptr<TfragBatch> b = join ? g_last : std::make_shared<TfragBatch>();
    b->kind = kKind;
    const size_t seg0 = b->segs.size(), grp0 = b->groups.size();
    const char* why = "";
    uint32_t out = g_fd && g_fd->rec == mrp::frame_words().get() ? g_fd->nout : 0;
    if (!add_segments(gs, T, out, *b, why)) {
        b->segs.resize(seg0);
        b->groups.resize(grp0);
        ++g_st.fallback[why];
        return false;
    }
    add_draw(vu.st, t, *b, out);
    for (size_t k = seg0; k < b->segs.size(); ++k) b->segs[k].a = out;
    ++g_st.batched;
    g_st.segments += b->segs.size() - seg0;
    g_st.svs += T.ev.size();
    g_st.triangles += T.triangles;
    if (g_mode == 3) {
        std::vector<std::array<Q4, 3>> refv;
        auto& w = b->fd->want;
        w.resize(static_cast<size_t>(b->fd->nout) * kOutWords, 0xffffffffu);
        if (ref_vertices(vu.st, start, refv) && refv.size() == T.ev.size()) {
            ++g_st.gpu_draws;
            for (size_t i = 0; i < refv.size(); ++i) {
                uint32_t* o = &w[(out + i) * kOutWords];
                const auto& x = refv[i];
                o[0] = x[0][0], o[1] = x[0][1], o[2] = x[0][2];
                o[3] = (x[1][0] & 0xff) | (x[1][1] & 0xff) << 8 | (x[1][2] & 0xff) << 16 | (x[1][3] & 0xff) << 24;
                o[4] = x[2][0], o[5] = x[2][1], o[6] = x[2][2], o[7] = x[2][3];
            }
        }
    }
    if (join) {
        ++g_st.merged;
    } else {
        gs.add_host_batch(b, twin);
        g_last = twin ? nullptr : b;
    }
    if (!twin) {
        gs_state_after(gs, T);
        skip_state(vu.st, T);
    }
    return true;
}

// orig: (none) the start hook (vu1::g_start_hook)
bool on_start(vu1::Vu1& vu, uint32_t start, uint64_t hash, vu1::ProgramFn fn, const std::function<void(uint32_t)>& kick) {
    if (g_clock.tick()) g_st.dropped += mrp::drop_unused(g_templates, g_clock.oldest());
    if (g_mode == 1 && !mrp::layer_batches(mrp::kLayerTfrag)) return g_prev ? g_prev(vu, start, hash, fn, kick) : false;  // (the debug menu: the program's own path)
    if (hash == g_hash_b && start == 0x002) mrpa::check_tfrag(vu.st.mem.data(), vu.st.xtop & 0x3ffu, start, true);  // (testing: RAC3_MRP_ASSET_CHECK)
    if (hash == g_hash_a) {
        ++g_st.starts[start];
        if (mrpw::tfrag_lod_of(false, start) >= 0) {
            ++g_st.draws;
            mrpa::check_tfrag(vu.st.mem.data(), vu.st.xtop & 0x3ffu, start);  // (testing: RAC3_MRP_ASSET_CHECK)
            const std::shared_ptr<const Template> T = template_for(vu.st, start, fn);
            const char* why = "";
            if (T == nullptr) why = "too many templates of one key";
            else if (!T->ok) why = T->why.c_str();
            const bool ok = T != nullptr && T->ok;
            if (!ok) ++g_st.fallback[why];
            if (g_mode == 2) return check_draw(vu, start, fn, kick, ok ? T.get() : nullptr);
            if (g_mode == 4) {
                if (ok && draw_start(vu, start, T, true)) {
                    gs::gs_global().set_twin_kicks(true);
                    fn(vu.st, start, kick);
                    gs::gs_global().set_twin_kicks(false);
                    return true;
                }
                return g_prev ? g_prev(vu, start, hash, fn, kick) : false;
            }
            if (ok && draw_start(vu, start, T, false)) return true;
            return g_prev ? g_prev(vu, start, hash, fn, kick) : false;
        }
    }
    if (g_mode == 2 && g_prop.on) {  // (a later start, on both states)
        prop_merge(vu.st);
        Kicks kicks;
        const auto before = std::make_unique<VUState>(vu.st);
        run_start(vu.st, start, fn, &kick, kicks);
        prop_start(start, fn, kicks, hash, *before);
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
        std::snprintf(b, sizeof b, " %03x:%llu", k, u(n));
        st += b;
    }
    std::fprintf(stderr, "[mrp tfrag] mode %d: tfrag A's starts (by micro address):%s\n", g_mode, st.c_str());
    std::fprintf(stderr,
                 "[mrp tfrag] %llu draws: %llu batched (%llu into the batch before; %llu segments, %llu with runs of several states; %llu sent vertices, %llu "
                 "triangles), %llu templates (%llu not traced, %llu lookups missed, %llu dropped unused; %llu steps, %llu run in order; images up to %u qwords, %u vertices); left "
                 "to the program:%s\n",
                 u(s.draws), u(s.batched), u(s.merged), u(s.segments), u(s.multi_run), u(s.svs), u(s.triangles), u(s.templates), u(s.traced_fail), u(s.lookups_missed), u(s.dropped),
                 u(s.steps), u(s.serial_steps), s.max_ext, s.max_verts, fb.empty() ? " none" : fb.c_str());
    if (g_mode == 2) {
        std::fprintf(stderr,
                     "[mrp tfrag] check: %llu draws; the CPU reference's stream against the program's: %llu qwords, %llu draws differ (%llu with another count of "
                     "vertices); triangles %llu: %llu differ, %llu draws with another count\n",
                     u(s.checked), u(s.kick_qwords), u(s.kick_differ), u(s.ref_differ), u(s.prims), u(s.prim_differ), u(s.prim_count_differ));
        std::fprintf(stderr,
                     "[mrp tfrag] check: the GS's state after the batch: %llu draws, the registers and the GIF's state differ after %llu; the vertex queue's length "
                     "after %llu (its vertices, RGBAQ, STQ: the poisoned tail)\n",
                     u(s.gs_state_checked), u(s.gs_state_differ), u(s.gs_tail_len_differ));
        std::string left;
        for (const auto& [k, n] : s.state_left) left += " " + k + " x" + std::to_string(n) + ";";
        std::fprintf(stderr, "[mrp tfrag] check: the VU1 state skip_state leaves differs from the program's after %llu draws:%s\n", u(s.state_starts_differ),
                     left.empty() ? " nowhere" : left.c_str());
        std::string pl;
        for (const auto& [k, n] : s.prop_left) pl += " " + k + " x" + std::to_string(n) + ";";
        std::string ps;
        for (const auto& [k, n] : s.prop_by_start) ps += " " + std::to_string(k) + " x" + std::to_string(n) + ";";
        std::fprintf(stderr,
                     "[mrp tfrag] check: followed through %llu later starts (%llu kicks): %llu kick differently (%s), %llu draws' batches another; the states the "
                     "same again %llu times; still differing after a start:%s\n",
                     u(s.prop_starts), u(s.prop_kicks), u(s.prop_kick_differ), ps.empty() ? "none" : ps.c_str(), u(s.prop_batch_differ), u(s.prop_cleared),
                     pl.empty() ? " nothing" : pl.c_str());
    }
    if (g_mode == 3)
        std::fprintf(stderr,
                     "[mrp tfrag] GPU check: %llu frames, %llu draws, %llu vertices: %llu differ from the CPU reference's; the poisoned tail: %llu frames' %llu "
                     "primitives, %llu read it\n",
                     u(s.gpu_frames), u(s.gpu_draws), u(s.gpu_vertices), u(s.gpu_differ), u(s.poison_frames), u(s.poison_prims), u(s.poison_read));
}

}  // namespace

// orig: (none)
void tfrag_mrp_install() {
    const char* e = std::getenv("RAC3_MRP_TFRAG");
    g_mode = e != nullptr ? std::atoi(e) : 1;
    if (g_mode < 1 || g_mode > 4) {
        g_mode = 0;
        return;
    }
    if (const char* ev = std::getenv("RAC3_MRP_TFRAG_EVERY")) g_every = std::strtoull(ev, nullptr, 10);
    int n = 0;
    const Vu1Program* progs = vu1_programs(n);
    for (int i = 0; i < n; ++i)
        if (std::strcmp(progs[i].name, "tfrag A") == 0) g_hash_a = progs[i].hash;
        else if (std::strcmp(progs[i].name, "tfrag B") == 0 && mrpa::asset_check_on()) g_hash_b = progs[i].hash;
    if (g_hash_a == 0) {
        g_mode = 0;
        return;
    }
    if (g_mode != 2 && !mrp::batch_drawers_available()) {
        g_mode = 0;
        return;
    }
    if (g_mode == 4) gs::g_mrp_dual = true;
    if (g_mode != 2 && !gl_init()) {
        std::fprintf(stderr, "[mrp tfrag] the shaders did not build: off\n");
        g_mode = 0;
        return;
    }
    g_prev = vu1::g_start_hook;
    vu1::g_start_hook = &on_start;
    if (g_mode == 1) mrp::layer_switch(mrp::kLayerTfrag).installed = true;
    std::fprintf(stderr, "[mrp tfrag] on (mode %d): tfrag A's draws drawn as batches%s\n", g_mode,
                 g_mode == 2 ? " (checked: the program runs and draws)" : g_mode == 3 ? " (the GPU's vertices checked)" : g_mode == 4 ? " (dual: with the program's kicks, both pictures compared)" : "");
}

// orig: (none)
void tfrag_mrp_report() {
    if (g_mode == 0) return;
    report();
    mrpa::asset_check_report();
}

}  // namespace rac3::mrpf
