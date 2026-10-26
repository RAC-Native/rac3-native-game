// Testing: the in-game kick check of the world's CPU reference (RAC3_WORLD_MRP_CHECK=1). See mrp_world_check.h; the
// comparison is rac1-native-game's (src/game/render/mrp_world_check.cpp compare_draw), the packets found here in VU1
// memory instead of in an offline asset.
#include <mrp/mrp_world_check.h>

#include <mrp/world_mrp.h>
#include <game/vu/vu_programs.h>
#include <runtime/vu/vu1.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace rac3::mrpw {

namespace {

enum class Program : int { None = -1, TfragA = 0, TfragB = 1, ShrubA = 2, ShrubB = 3 };
constexpr const char* kNames[4] = {"tfrag A", "tfrag B", "shrub A", "shrub B"};

uint32_t w32(const uint8_t* mem, uint32_t qw, int lane) {
    uint32_t v;
    std::memcpy(&v, mem + (((qw & 0x3ff) << 4) + 4 * static_cast<uint32_t>(lane)), 4);
    return v;
}
float f32(const uint8_t* mem, uint32_t qw, int lane) {
    const uint32_t u = w32(mem, qw, lane);
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}
uint64_t mix(uint64_t h, uint64_t v) {
    h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
    return h * 0x100000001b3ull;
}

struct Stats {
    struct Kind {
        uint64_t starts = 0, draws_differ = 0, unknown = 0, kicks = 0, kick_count_differ = 0, qwords = 0, exact = 0, within = 0, differ = 0;
        // the clipping programs: the reference's triangles none of whose vertices the clip test flags, found among the kicked ones
        uint64_t tri_ref = 0, tri_found = 0, tri_flagged = 0, tri_kicked = 0, tri_kicked_unmatched = 0;
        uint64_t part_differ[5] = {};
    };
    Kind kind[4];
    uint64_t draws = 0;
    uint64_t traces = 0, trace_fail = 0;  // shrub packets traced (distinct), traces that failed
    uint64_t twice_base = 0;              // traced vertices whose colour index was based twice (kTwiceBase: RC1's shrub A)
    int notes = 0;                        // differences printed
    std::map<std::string, uint64_t> cover;  // what ran: per program and start
};
Stats g_stats;
uint64_t g_every = 5000;
uint64_t g_hash[4] = {};
VuNativeStep g_shrub_a = nullptr;
bool g_installed = false;

// orig: (none) a difference: printed while fewer than 20 were
void note(const std::string& s) {
    if (g_stats.notes >= 20) return;
    ++g_stats.notes;
    std::fprintf(stderr, "[world check] %s\n", s.c_str());
}

// orig: (none) the summary
void report() {
    const Stats& s = g_stats;
    std::string out = "[world check] starts:";
    for (const auto& [k, n] : s.cover) out += " " + k + " x" + std::to_string(n) + ";";
    std::fprintf(stderr, "%s\n", out.c_str());
    std::fprintf(stderr, "[world check] %llu draw starts checked; shrub packets traced %llu (%llu failed, %llu vertices with a colour based twice)\n",
                 static_cast<unsigned long long>(s.draws), static_cast<unsigned long long>(s.traces), static_cast<unsigned long long>(s.trace_fail),
                 static_cast<unsigned long long>(s.twice_base));
    for (int i = 0; i < 4; ++i) {
        const Stats::Kind& k = s.kind[i];
        if (k.starts == 0) continue;
        std::fprintf(stderr,
                     "[world check] %s: %llu starts, %llu differ (%llu not checked), %llu kicks (%llu with another count), %llu qwords: %llu exact, %llu within "
                     "tolerance, %llu differ (tag %llu, A+D %llu, STQ %llu, RGBA %llu, XYZF %llu)\n",
                     kNames[i], static_cast<unsigned long long>(k.starts), static_cast<unsigned long long>(k.draws_differ), static_cast<unsigned long long>(k.unknown),
                     static_cast<unsigned long long>(k.kicks), static_cast<unsigned long long>(k.kick_count_differ), static_cast<unsigned long long>(k.qwords),
                     static_cast<unsigned long long>(k.exact), static_cast<unsigned long long>(k.within), static_cast<unsigned long long>(k.differ),
                     static_cast<unsigned long long>(k.part_differ[0]), static_cast<unsigned long long>(k.part_differ[1]), static_cast<unsigned long long>(k.part_differ[2]),
                     static_cast<unsigned long long>(k.part_differ[3]), static_cast<unsigned long long>(k.part_differ[4]));
        if (k.tri_ref + k.tri_flagged != 0)
            std::fprintf(stderr,
                         "[world check]     clipping program: %llu reference triangles unflagged, %llu found whole among the kicked ones; %llu flagged (clipped); %llu "
                         "kicked, %llu not matched (the clipped pieces)\n",
                         static_cast<unsigned long long>(k.tri_ref), static_cast<unsigned long long>(k.tri_found), static_cast<unsigned long long>(k.tri_flagged),
                         static_cast<unsigned long long>(k.tri_kicked), static_cast<unsigned long long>(k.tri_kicked_unmatched));
    }
    std::fprintf(stderr, "[world check] tfrag reference: %llu vertices, %llu morphed, %llu substituted, %llu list entries fixed, %llu with ADC\n",
                 static_cast<unsigned long long>(g_tfrag_counts.vertices), static_cast<unsigned long long>(g_tfrag_counts.morphed),
                 static_cast<unsigned long long>(g_tfrag_counts.substituted), static_cast<unsigned long long>(g_tfrag_counts.fixed),
                 static_cast<unsigned long long>(g_tfrag_counts.adc));
}

using Packet = std::vector<std::array<uint32_t, 4>>;
using Packets = std::vector<Packet>;

// ---- the comparison (rac1-native-game's mrp_world_check.cpp) ----

// orig: (none) one qword compared: 0 exact, 1 within tolerance, 2 differ
int compare(uint8_t part, const std::array<uint32_t, 4>& want, const std::array<uint32_t, 4>& got) {
    int lanes = 4;
    if (part == 2) lanes = 3;  // (STQ's w: not read by the GS)
    bool exact = true;
    for (int l = 0; l < lanes; ++l) exact = exact && want[static_cast<size_t>(l)] == got[static_cast<size_t>(l)];
    if (exact) return 0;
    if (part == 2) {
        for (int l = 0; l < 3; ++l) {
            float a, b;
            std::memcpy(&a, &want[static_cast<size_t>(l)], 4);
            std::memcpy(&b, &got[static_cast<size_t>(l)], 4);
            if (!(std::fabs(a - b) <= 1e-5f * std::max(std::fabs(a), std::fabs(b)) + 1e-30f)) return 2;
        }
        return 1;
    }
    if (part == 4) {
        for (int l = 0; l < 4; ++l) {
            const int64_t a = static_cast<int32_t>(want[static_cast<size_t>(l)]), b = static_cast<int32_t>(got[static_cast<size_t>(l)]);
            const int64_t tol = l == 2 ? std::max<int64_t>(64, std::llabs(a) >> 16) : 1;
            if (std::llabs(a - b) > tol) return 2;
        }
        return 1;
    }
    return 2;
}

// orig: (none) one kick against the reference's, qword by qword; false when something differs
bool compare_kick(const Kicked& want, const Packet& got, Stats::Kind& k, const std::string& what) {
    bool same = true;
    const size_t n = std::min(want.q.size(), got.size());
    if (want.q.size() != got.size()) {
        ++k.kick_count_differ;
        same = false;
        note(what + ": kick of " + std::to_string(got.size()) + " qwords, the reference " + std::to_string(want.q.size()));
    }
    for (size_t i = 0; i < n; ++i) {
        ++k.qwords;
        const int r = compare(want.part[i], want.q[i], got[i]);
        if (r == 0) ++k.exact;
        else if (r == 1) ++k.within;
        else {
            same = false;
            ++k.differ;
            ++k.part_differ[want.part[i] < 5 ? want.part[i] : 0];
            char buf[300];
            std::snprintf(buf, sizeof buf, ": qword %zu (part %d): want %08x %08x %08x %08x got %08x %08x %08x %08x", i, want.part[i], want.q[i][0], want.q[i][1],
                          want.q[i][2], want.q[i][3], got[i][0], got[i][1], got[i][2], got[i][3]);
            note(what + buf);
        }
    }
    return same;
}

// The GS's triangles of a kicked GIF packet (PACKED: STQ / RGBAQ / XYZF2 loops and A+D; PRE or a PRIM write restart the
// primitive; strip, fan, list; an XYZF2 with ADC (bit 15 of its w) closes no triangle). `clip`: per qword (or null).
struct Tri {
    std::array<std::array<uint32_t, 4>, 3> stq{}, rgba{}, xyz{};
    bool flagged = false;
};
// orig: (none)
void gs_triangles(const Packet& pk, const std::vector<uint8_t>* clip, std::vector<Tri>& out) {
    struct V {
        std::array<uint32_t, 4> stq, rgba, xyz;
        bool flagged;
    };
    std::vector<V> queue;
    int type = 4;
    std::array<uint32_t, 4> stq{}, rgba{};
    size_t i = 0;
    while (i < pk.size()) {
        const uint64_t lo = static_cast<uint64_t>(pk[i][0]) | static_cast<uint64_t>(pk[i][1]) << 32;
        const uint64_t hi = static_cast<uint64_t>(pk[i][2]) | static_cast<uint64_t>(pk[i][3]) << 32;
        ++i;
        const uint32_t nloop = lo & 0x7fff, flg = (lo >> 58) & 3, nreg = ((lo >> 60) & 0xf) == 0 ? 16 : (lo >> 60) & 0xf;
        if (((lo >> 46) & 1) != 0) {
            type = static_cast<int>((lo >> 47) & 7);
            queue.clear();
        }
        if (flg != 0) break;
        for (uint32_t n = 0; n < nloop && i < pk.size(); ++n)
            for (uint32_t r = 0; r < nreg && i < pk.size(); ++r, ++i) {
                const uint32_t reg = static_cast<uint32_t>(hi >> (4 * r)) & 0xf;
                const auto& q = pk[i];
                if (reg == 0xe) {
                    if ((q[2] & 0xff) == 0x00) {
                        type = static_cast<int>(q[0] & 7);
                        queue.clear();
                    }
                } else if (reg == 2) {
                    stq = q;
                } else if (reg == 1) {
                    rgba = q;
                } else if (reg == 4) {
                    const bool adc = ((q[3] >> 15) & 1) != 0;
                    queue.push_back({stq, rgba, q, clip != nullptr && i < clip->size() && (*clip)[i] != 0});
                    const size_t need = (type == 3 || type == 4 || type == 5) ? 3 : 0;
                    if (need == 0) {
                        queue.clear();
                        continue;
                    }
                    if (queue.size() >= need) {
                        if (!adc) {
                            Tri t;
                            for (int k = 0; k < 3; ++k) {
                                const V& v = type == 5 && k == 0 ? queue.front() : queue[queue.size() - 3 + static_cast<size_t>(k)];
                                t.stq[static_cast<size_t>(k)] = v.stq;
                                t.rgba[static_cast<size_t>(k)] = v.rgba;
                                t.xyz[static_cast<size_t>(k)] = v.xyz;
                                t.flagged = t.flagged || v.flagged;
                            }
                            out.push_back(t);
                        }
                        if (type == 3) queue.clear();
                        else if (type == 4) queue.erase(queue.begin());
                        else queue.erase(queue.begin() + 1);
                    }
                }
            }
        if (((lo >> 15) & 1) != 0 && i >= pk.size()) break;
    }
}

// orig: (none)
bool same_vertex(const Tri& a, int ia, const Tri& b, int ib) {
    for (int l = 0; l < 3; ++l) {
        float x, y;
        std::memcpy(&x, &a.stq[static_cast<size_t>(ia)][static_cast<size_t>(l)], 4);
        std::memcpy(&y, &b.stq[static_cast<size_t>(ib)][static_cast<size_t>(l)], 4);
        if (!(std::fabs(x - y) <= 1e-4f * std::max(std::fabs(x), std::fabs(y)) + 1e-30f)) return false;
    }
    for (int l = 0; l < 4; ++l)
        if (a.rgba[static_cast<size_t>(ia)][static_cast<size_t>(l)] != b.rgba[static_cast<size_t>(ib)][static_cast<size_t>(l)]) return false;
    for (int l = 0; l < 3; ++l) {
        const int64_t u = static_cast<int32_t>(a.xyz[static_cast<size_t>(ia)][static_cast<size_t>(l)]), v = static_cast<int32_t>(b.xyz[static_cast<size_t>(ib)][static_cast<size_t>(l)]);
        const int64_t tol = l == 2 ? std::max<int64_t>(256, std::llabs(u) >> 12) : 2;
        if (std::llabs(u - v) > tol) return false;
    }
    return (a.xyz[static_cast<size_t>(ia)][3] & 0xff0) == (b.xyz[static_cast<size_t>(ib)][3] & 0xff0);
}

// orig: (none) the clipping programs: every reference triangle whose vertices the clip test leaves alone must be among
// the kicked ones (the program sends it whole); the others the program clips (counted). False when one is missing.
bool compare_triangles(const std::vector<Kicked>& want, const Packets& got, Stats::Kind& k, const std::string& what) {
    std::vector<Tri> rt, gt;
    for (const auto& w : want) gs_triangles(w.q, &w.clip, rt);
    for (const auto& g : got) gs_triangles(g, nullptr, gt);
    std::vector<uint8_t> used(gt.size(), 0);
    k.tri_kicked += gt.size();
    bool same = true;
    for (const Tri& t : rt) {
        if (t.flagged) {
            ++k.tri_flagged;
            continue;
        }
        ++k.tri_ref;
        bool found = false;
        for (size_t j = 0; j < gt.size() && !found; ++j) {
            if (used[j] != 0) continue;
            if (same_vertex(t, 0, gt[j], 0) && same_vertex(t, 1, gt[j], 1) && same_vertex(t, 2, gt[j], 2)) {
                used[j] = 1;
                found = true;
            }
        }
        if (found) {
            ++k.tri_found;
            continue;
        }
        same = false;
        char buf[300];
        std::snprintf(buf, sizeof buf, ": a whole triangle not kicked (xy %08x %08x / %08x %08x / %08x %08x)", t.xyz[0][0], t.xyz[0][1], t.xyz[1][0], t.xyz[1][1], t.xyz[2][0],
                      t.xyz[2][1]);
        note(what + buf);
    }
    for (uint8_t u : used) k.tri_kicked_unmatched += u == 0 ? 1 : 0;
    return same;
}

// ---- the shrub packets' kick programs, traced at their set-up starts ----

// orig: (none) a packet's content key: its header, GIF tags and vertex arrays as the set-up start finds them
uint64_t shrub_key(const uint8_t* mem, uint32_t base, const ShrubPacket& p) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (int l = 0; l < 4; ++l) h = mix(h, static_cast<uint32_t>(p.header[l]));
    for (int32_t t = 0; t < p.header[1]; ++t)
        for (int l = 0; l < 4; ++l) h = mix(h, w32(mem, base + 1 + static_cast<uint32_t>(t), l));
    for (size_t k = 0; k < p.pos.size(); ++k)
        for (int l = 0; l < 4; ++l) h = mix(h, (static_cast<uint64_t>(static_cast<uint16_t>(p.pos[k][static_cast<size_t>(l)])) << 16) | static_cast<uint16_t>(p.uv[k][static_cast<size_t>(l)]));
    return h;
}
std::unordered_map<uint64_t, std::unique_ptr<ShrubPacket>> g_plans;  // by content key
std::map<uint32_t, const ShrubPacket*> g_plan_at;                     // the packet the last set-up start found at a buffer base

// orig: (none) a set-up start (0x011 / 0x015): the packet it finds (world_mrp.h kShrubBufferSum), its kick program traced
// once per content (and set-up start: the two put the instances in different blocks)
void shrub_setup(const VUState& st, uint32_t start) {
    const uint32_t base = (kShrubBufferSum - static_cast<uint32_t>(st.vi[11])) & 0x3ff;
    ShrubPacket p;
    if (!shrub_packet_at(st.mem.data(), base, p)) {
        g_plan_at[base] = nullptr;
        return;
    }
    const uint64_t key = mix(shrub_key(st.mem.data(), base, p), start);
    auto it = g_plans.find(key);
    if (it == g_plans.end()) {
        ++g_stats.traces;
        if (!shrub_trace(st, start, base, g_shrub_a, p)) {
            ++g_stats.trace_fail;
            char buf[200];
            std::snprintf(buf, sizeof buf, "shrub packet at %03x (%d textures, %d tags, %d vertices): the trace failed: ", base, p.header[0], p.header[1], p.header[2]);
            note(buf + p.kick_note);
        }
        for (const ShrubKickVertex& v : p.verts) g_stats.twice_base += v.colour >= kTwiceBase ? 1 : 0;
        it = g_plans.emplace(key, std::make_unique<ShrubPacket>(std::move(p))).first;
    }
    g_plan_at[base] = it->second.get();
}

// orig: (none) a shrub draw start (0x063): each instance's kick against shrub_kick; false when something differs
bool check_shrub(const VUState& st, Program prog, uint32_t start, const Packets& got) {
    Stats::Kind& k = g_stats.kind[static_cast<int>(prog)];
    const uint8_t* mem = st.mem.data();
    const uint32_t base = static_cast<uint32_t>(st.vi[11]) & 0x3ff;
    char what[160];
    const ShrubPacket* p = nullptr;
    if (auto it = g_plan_at.find(base); it != g_plan_at.end()) p = it->second;
    if (p != nullptr)
        for (int l = 0; l < 4 && p != nullptr; ++l)
            if (static_cast<int32_t>(w32(mem, base, l)) != p->header[l]) p = nullptr;
    if (p == nullptr || !p->kick_ok) {
        ++k.unknown;
        std::snprintf(what, sizeof what, "%s start %03x base %03x: %s", kNames[static_cast<int>(prog)], start, base, p == nullptr ? "no traced packet there" : "its trace failed");
        note(what);
        return false;
    }
    const uint32_t block = (0x269u - (w32(mem, 1, 1) & 0xffff)) & 0x3ff;
    const uint32_t count = w32(mem, block, 0) & 0xffff;
    bool same = true;
    if (got.size() != count && prog == Program::ShrubA) {  // (shrub B: the clipped pieces in kicks of their own)
        ++k.kick_count_differ;
        same = false;
        std::snprintf(what, sizeof what, "%s start %03x base %03x block %03x: %zu kicks for %u instances", kNames[static_cast<int>(prog)], start, base, block, got.size(), count);
        note(what);
    }
    ShrubConsts c;
    if (prog == Program::ShrubB) {
        c.clip = true;
        for (int l = 0; l < 4; ++l) {
            c.scale[l] = st.vf[22].f[l];
            c.offset[l] = st.vf[23].f[l];
        }
    }
    c.fog_scale = st.vf[30].f[2];
    c.fog_offset = st.vf[30].f[3];
    c.fog_min = st.vf[29].f[0];
    c.fog_max = st.vf[29].f[1];
    std::vector<std::array<uint32_t, 4>> tex;
    const uint32_t ta = base + 1 + static_cast<uint32_t>(p->header[1]);
    for (uint32_t q = 0; q < 4 * static_cast<uint32_t>(p->header[0]); ++q) tex.push_back({w32(mem, ta + q, 0), w32(mem, ta + q, 1), w32(mem, ta + q, 2), w32(mem, ta + q, 3)});
    std::vector<Kicked> all;
    for (uint32_t i = 0; i < count; ++i) {
        ShrubInstance in;
        in.block = block + 0x1c * i;
        in.vu_mem = mem;
        for (int r = 0; r < 4; ++r)
            for (int l = 0; l < 4; ++l) in.rows[r][l] = f32(mem, in.block + 1 + static_cast<uint32_t>(r), l);
        for (uint32_t cc = 0; cc < 24; ++cc)
            for (int l = 0; l < 4; ++l) in.colour[cc][l] = static_cast<int32_t>(w32(mem, in.block + 5 + cc, l));
        in.alpha = static_cast<int32_t>(w32(mem, in.block + 5, 3));
        all.emplace_back();
        shrub_kick(*p, in, c, tex, all.back());
    }
    if (prog == Program::ShrubB) {
        // (the clipping program's kicks of all the start's instances against their references together)
        ++k.kicks;
        std::snprintf(what, sizeof what, "shrub B start %03x base %03x (%d vertices, %u instances)", start, base, p->header[2], count);
        return compare_triangles(all, got, k, what) && same;
    }
    for (uint32_t i = 0; i < count && i < got.size(); ++i) {
        ++k.kicks;
        std::snprintf(what, sizeof what, "shrub A start %03x base %03x (%d vertices) instance %u of %u, block %03x", start, base, p->header[2], i, count, block + 0x1c * i);
        same = compare_kick(all[i], got[i], k, what) && same;
    }
    return same;
}

// orig: (none) a tfrag draw start: its kicks against tfrag_kick / tfrag_b_kick; false when something differs
bool check_tfrag(const VUState& st, Program prog, uint32_t start, const Packets& got) {
    Stats::Kind& k = g_stats.kind[static_cast<int>(prog)];
    char what[160];
    std::vector<Kicked> want;
    if (prog == Program::TfragB) {
        tfrag_b_kick(st.mem.data(), st.xtop, want);
        ++k.kicks;
        std::snprintf(what, sizeof what, "tfrag B start %03x xtop %03x", start, st.xtop);
        return compare_triangles(want, got, k, what);
    }
    if (!tfrag_kick(st.mem.data(), st.xtop, start, want)) {
        ++k.unknown;
        return false;
    }
    bool same = true;
    if (want.size() != got.size()) {
        // (the same GS stream cut into other kicks: compared as one stream)
        ++k.kick_count_differ;
        std::snprintf(what, sizeof what, "tfrag A start %03x xtop %03x: %zu kicks, the reference %zu (compared as one stream)", start, st.xtop, got.size(), want.size());
        note(what);
        Kicked w1;
        Packet g1;
        for (const Kicked& x : want) {
            w1.q.insert(w1.q.end(), x.q.begin(), x.q.end());
            w1.part.insert(w1.part.end(), x.part.begin(), x.part.end());
        }
        for (const auto& x : got) g1.insert(g1.end(), x.begin(), x.end());
        ++k.kicks;
        std::snprintf(what, sizeof what, "tfrag A start %03x xtop %03x stream", start, st.xtop);
        compare_kick(w1, g1, k, what);
        return false;
    }
    for (size_t i = 0; i < want.size(); ++i) {
        ++k.kicks;
        std::snprintf(what, sizeof what, "tfrag A start %03x xtop %03x kick %zu of %zu", start, st.xtop, i, want.size());
        same = compare_kick(want[i], got[i], k, what) && same;
    }
    return same;
}

// orig: (none) the start hook: a world program's draw start run with its kicks captured, then checked
bool on_start(vu1::Vu1& vu, uint32_t start, uint64_t hash, vu1::ProgramFn fn, const std::function<void(uint32_t)>& kick) {
    Program prog = Program::None;
    for (int i = 0; i < 4; ++i)
        if (hash == g_hash[i]) prog = static_cast<Program>(i);
    if (prog == Program::None) return false;
    char key[48];
    std::snprintf(key, sizeof key, "%s %03x", kNames[static_cast<int>(prog)], start);
    ++g_stats.cover[key];
    const bool shrub = prog == Program::ShrubA || prog == Program::ShrubB;
    if (shrub && (start == 0x011 || start == 0x015)) {
        shrub_setup(vu.st, start);
        return false;
    }
    const bool draw = shrub ? start == 0x063 : tfrag_lod_of(prog == Program::TfragB, start) >= 0;
    if (!draw) return false;  // (the set-up starts kick nothing)
    const auto st0 = std::make_unique<VUState>(vu.st);
    st0->xgkick_hook = nullptr;
    Packets got;
    fn(vu.st, start, [&](uint32_t addr) {
        const uint32_t qwc = vu1::gif_packet_qwc(vu.st, addr);
        Packet pk(qwc);
        for (uint32_t q = 0; q < qwc; ++q) std::memcpy(pk[q].data(), &vu.st.mem[((addr + q) & 0x3ff) << 4], 16);
        got.push_back(std::move(pk));
        kick(addr);  // (the real kick: on to the GS)
    });
    ++g_stats.draws;
    Stats::Kind& k = g_stats.kind[static_cast<int>(prog)];
    ++k.starts;
    const bool same = shrub ? check_shrub(*st0, prog, start, got) : check_tfrag(*st0, prog, start, got);
    if (!same) ++k.draws_differ;
    if (g_every != 0 && g_stats.draws % g_every == 0) report();
    return true;
}

}  // namespace

// orig: (none) (testing) the check installed (mrp_world_check.h)
void world_check_install() {
    if (std::getenv("RAC3_WORLD_MRP_CHECK") == nullptr) return;
    if (const char* e = std::getenv("RAC3_WORLD_MRP_CHECK_EVERY")) g_every = std::strtoull(e, nullptr, 10);
    int n = 0;
    const Vu1Program* progs = vu1_programs(n);
    for (int i = 0; i < n; ++i) {
        const std::string name = progs[i].name;
        for (int j = 0; j < 4; ++j)
            if (name == kNames[j]) g_hash[j] = progs[i].hash;
        if (name == "shrub A") g_shrub_a = std::getenv("RAC3_VU_EXACT") != nullptr ? progs[i].exact : progs[i].fast;
    }
    vu1::g_start_hook = &on_start;
    g_installed = true;
    std::fprintf(stderr, "[world check] on: tfrag A / B, shrub A / B starts against the CPU reference\n");
}

// orig: (none) (testing) the summary at exit
void world_check_report() {
    if (!g_installed) return;  // (the start hook may be another's: the MRP's shrubs)
    report();
}

}  // namespace rac3::mrpw
