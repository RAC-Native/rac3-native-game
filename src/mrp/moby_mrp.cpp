// See moby_mrp.h. skin_decode / skin_packet are rac2-native-game's (runtime/mrp/moby_mrp.cpp, itself rac1-native-game's
// src/formats/moby_mrp.cpp), their arithmetic plain floats: they run on the game's thread, whose rounding is the EE's
// (toward zero, runtime/ee/ps2_fpu.h), as the VU0 program's port does there. RAC3's: the w of the position (the vertex
// cache keeps it, a slot's 8-byte store may leave it in the padding), the vertex cache in EE RAM, the output layout.
#include <mrp/moby_mrp.h>

#include <game/vu/vu_programs.h>

#include <runtime/kernel/ee_hw_observe.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/vu/vu0.h>
#include <runtime/vu/vu1.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>

namespace rac3::mrpm {

namespace {

template <class T>
T rd(const uint8_t* b, size_t at) {
    T v;
    std::memcpy(&v, b + at, sizeof v);
    return v;
}

// orig: (none) VU FTOI0: toward zero, saturated
int32_t ftoi0(float f) {
    if (std::isnan(f)) return f > 0 ? INT32_MAX : INT32_MIN;
    if (f >= 2147483648.0f) return INT32_MAX;
    if (f <= -2147483648.0f) return INT32_MIN;
    return static_cast<int32_t>(f);
}

}  // namespace

// orig: (none) rac2-native-game's skin_decode (Going Commando's layout, RAC3's the same)
bool skin_decode(const uint8_t* vd, uint32_t qwc, SkinPacket& p) {
    p = SkinPacket{};
    const size_t size = static_cast<size_t>(qwc) * 16;
    if (size < 16) return false;
    const uint32_t n_mt = rd<uint16_t>(vd, 0), n2 = rd<uint16_t>(vd, 2), n3 = rd<uint16_t>(vd, 4), n1 = rd<uint16_t>(vd, 6);
    const uint32_t ndup = rd<uint16_t>(vd, 8), ntr = rd<uint16_t>(vd, 10), vto = rd<uint16_t>(vd, 12);
    const uint32_t n = n2 + n3 + n1;
    if (n + ndup != ntr || ntr > 512 || vto + 16 * static_cast<size_t>(n) > size) return false;
    p.n_slots = ntr;
    p.tail = std::min<uint32_t>(rd<uint16_t>(vd, 14), ntr);
    if (0x10 + 2 * static_cast<size_t>(n_mt) > size) return false;
    for (uint32_t m = 0; m < n_mt; ++m) p.matrix_transfers.push_back({vd[0x10 + 2 * m], vd[0x11 + 2 * m]});
    // (the EE: 0x10 + ((2 n_mt + 6) & 0xf8))
    const size_t dup_at = 0x10 + ((2 * n_mt + 6) & 0xf8u);
    if (dup_at + 2 * static_cast<size_t>(ndup) > size) return false;
    for (uint32_t d = 0; d < ndup; ++d) p.duplicates.push_back(static_cast<uint16_t>(rd<uint16_t>(vd, dup_at + 2 * d) >> 7));
    p.vertices.resize(n);
    for (uint32_t v = 0; v < n; ++v) {
        SkinVertex& sv = p.vertices[v];
        const size_t r = vto + 16 * static_cast<size_t>(v);
        const uint8_t* b = vd + r;
        const uint16_t h = rd<uint16_t>(vd, r);
        sv.joint = static_cast<uint8_t>(h >> 9);
        if (v < n2) {
            sv.kind = SkinKind::TwoWay;
            sv.src[0] = b[2], sv.src[1] = b[3];
            sv.weight[0] = b[4], sv.weight[1] = b[5];
            sv.store = b[6], sv.blend_store = b[7];
        } else if (v < n2 + n3) {
            sv.kind = SkinKind::ThreeWay;
            sv.src[0] = b[2], sv.src[1] = b[3], sv.src[2] = static_cast<uint8_t>((h >> 8) & 0xfe);
            sv.weight[0] = b[4], sv.weight[1] = b[5], sv.weight[2] = b[6];
            sv.blend_store = b[7];
        } else {
            sv.kind = SkinKind::Single;
            sv.src[0] = b[2], sv.store = b[3];
        }
        sv.normal[0] = b[8], sv.normal[1] = b[9];
        for (int a = 0; a < 3; ++a) sv.pos[a] = rd<int16_t>(vd, r + 10 + 2 * static_cast<size_t>(a));
        // the cache index: the low 9 bits of the record 7 places later (the skinning's pipeline)
        if (v + 7 < n) sv.cache_index = static_cast<uint16_t>(rd<uint16_t>(vd, vto + 16 * (static_cast<size_t>(v) + 7)) & 0x1ff);
    }
    if (n > 0) {
        // the tail (rac1-native-game's 0x1ef184; here 0x3f7930): the quadwords after the records; the first ones hold an
        // index in their first halfword like a record, the last one six in its halfwords 2..7
        const int ep = static_cast<int>((size - vto) / 16) - static_cast<int>(n);
        const int first = std::max(7 - static_cast<int>(n), 0);
        size_t q = vto + 16 * static_cast<size_t>(n) + 16 * static_cast<size_t>(first);
        for (int k = first; k < ep && q + 2 <= size; ++k, q += 16) {
            const int dest = static_cast<int>(n) + k - 7;
            if (dest >= 0 && dest < static_cast<int>(n)) p.vertices[static_cast<size_t>(dest)].cache_index = static_cast<uint16_t>(rd<uint16_t>(vd, q) & 0x1ff);
        }
        if (ep > 0) {
            const size_t last = vto + 16 * (static_cast<size_t>(n) + static_cast<size_t>(ep) - 1);
            const int start = std::max(7 - static_cast<int>(n) - ep, 0);
            for (int k = start; k < 6 && last + 4 + 2 * static_cast<size_t>(k) + 2 <= size; ++k) {
                const int dest = static_cast<int>(n) + ep + k - 7;
                if (dest >= 0 && dest < static_cast<int>(n))
                    p.vertices[static_cast<size_t>(dest)].cache_index = static_cast<uint16_t>(rd<uint16_t>(vd, last + 4 + 2 * static_cast<size_t>(k)) & 0x1ff);
            }
        }
    }
    return true;
}

// orig: (none) rac2-native-game's skin_packet, with the position's w and the RAM vertex cache
void skin_packet(const SkinPacket& p, const SkinInput& in, SkinState& st, std::vector<std::array<int16_t, 4>>& pos,
                 std::vector<std::array<uint8_t, 4>>& rgba) {
    auto store = [&](uint8_t at, const float* rows) {
        for (int r = 0; r < 4; ++r)
            for (int l = 0; l < 4; ++l) st.vu0[static_cast<uint8_t>(at + r)][static_cast<size_t>(l)] = rows[4 * r + l];
        for (int r = 0; r < 4; ++r) st.written[static_cast<uint8_t>(at + r)] = true;
    };
    auto joint = [&](uint32_t j) -> const float* {
        static const float zero[16] = {};
        return j < in.joint_count ? in.joints[j] : zero;
    };
    for (const auto& mt : p.matrix_transfers) store(mt[1], joint(mt[0]));
    pos.assign(p.n_slots, {0, 0, 0, 0});
    rgba.assign(p.n_slots, {0, 0, 0, 0});
    for (size_t v = 0; v < p.vertices.size(); ++v) {
        const SkinVertex& sv = p.vertices[v];
        float m[16];
        auto row = [&](uint8_t at, int r, int l) { return st.vu0[static_cast<uint8_t>(at + r)][static_cast<size_t>(l)]; };
        if (sv.kind == SkinKind::Single) {
            store(sv.store, joint(sv.joint));
            for (int r = 0; r < 4; ++r)
                for (int l = 0; l < 4; ++l) m[4 * r + l] = row(sv.src[0], r, l);
        } else {
            if (sv.kind == SkinKind::TwoWay) store(sv.store, joint(sv.joint));
            const int nw = sv.kind == SkinKind::TwoWay ? 2 : 3;
            float w[3];
            for (int k = 0; k < nw; ++k) w[k] = static_cast<float>(sv.weight[k]) * (1.0f / 4096.0f) * 16.0f;
            for (int r = 0; r < 4; ++r)
                for (int l = 0; l < 4; ++l) {
                    float a = row(sv.src[0], r, l) * w[0];
                    a = a + row(sv.src[1], r, l) * w[1];
                    if (nw == 3) a = a + row(sv.src[2], r, l) * w[2];
                    m[4 * r + l] = a;
                }
            store(sv.blend_store, m);
        }
        // the position: rows 0..2 by x, y, z plus row 3, truncated to integers (all four lanes: the w kept too)
        std::array<int16_t, 4> q{};
        for (int l = 0; l < 4; ++l) {
            float a = m[0 + l] * static_cast<float>(sv.pos[0]);
            a = a + m[4 + l] * static_cast<float>(sv.pos[1]);
            a = a + m[8 + l] * static_cast<float>(sv.pos[2]);
            q[static_cast<size_t>(l)] = static_cast<int16_t>(ftoi0(a + m[12 + l]));
        }
        pos[v] = q;
        // the lighting (rac1-native-game's: the normal from the table by the matrix's rows 0..2; per light d = L . n',
        // max(d, d * -|row 6|); rows 3..5 weighted by them, over |n'|, plus row 7; the float's low halfword (x 128), times
        // the vertex colour -- none in this data: 0x80 -- saturated, >> 7)
        {
            static const float zero2[2] = {0.0f, 0.0f};
            const float* ta = in.normal_table != nullptr ? in.normal_table[sv.normal[0]] : zero2;
            const float* te = in.normal_table != nullptr ? in.normal_table[sv.normal[1]] : zero2;
            const float nx = ta[0] * te[0], ny = ta[1] * te[0], nw = te[1];
            float n[4];
            for (int l = 0; l < 4; ++l) {
                float a = m[0 + l] * nx;
                a = a + m[4 + l] * ny;
                n[l] = a + m[8 + l] * nw;
            }
            float len2 = n[0] * n[0] + n[1] * n[1];
            len2 = len2 + n[2] * n[2];
            const float qn = len2 > 0.0f ? 1.0f / std::sqrt(len2) : 3.4028235e38f;
            float d[4], c[4];
            for (int l = 0; l < 4; ++l) {
                float a = in.light[0][l] * n[0];
                a = a + in.light[1][l] * n[1];
                d[l] = a + in.light[2][l] * n[2];
                const float k = -std::fabs(in.light[6][l]);
                d[l] = std::max(d[l], d[l] * k);
            }
            for (int l = 0; l < 4; ++l) {
                float a = in.light[3][l] * d[0];
                a = a + in.light[4][l] * d[1];
                a = a + in.light[5][l] * d[2];
                c[l] = (a == 0.0f ? 0.0f : a * qn) + in.light[7][l] * 1.0f;
            }
            std::array<uint8_t, 4> out{};
            for (int l = 0; l < 4; ++l) {
                uint32_t bits;
                std::memcpy(&bits, &c[l], 4);
                const int32_t h = static_cast<int16_t>(bits & 0xffff);
                int32_t pr = h * 0x80;
                pr = std::clamp(pr, -32768, 32767);
                out[static_cast<size_t>(l)] = static_cast<uint8_t>((pr >> 7) & 0xff);
            }
            rgba[v] = out;
        }
        st.cache_pos[sv.cache_index] = q;
        st.cache_rgba[sv.cache_index] = rgba[v];
        st.cache_written[sv.cache_index] = true;
    }
    for (size_t d = 0; d < p.duplicates.size(); ++d) {
        const size_t s = p.vertices.size() + d;
        if (s >= pos.size()) break;
        pos[s] = st.cache_pos[p.duplicates[d] & 0x1ff];
        rgba[s] = st.cache_rgba[p.duplicates[d] & 0x1ff];
    }
    // the tail: the EE fills the last colours with the record's flat one (0x3f8018)
    for (uint32_t s = p.n_slots - p.tail; s < p.n_slots; ++s) std::memcpy(rgba[s].data(), in.flat, 4);
}

// orig: (none) the part's scratchpad output (0x3f7d10's fromSPR): the colours, then the positions, each padded with zeros
// to a quadword. The positions' stores are 8 bytes wide, the w halfword after the position, but for the unique
// vertices whose position ends on a doubleword (6 bytes: sdr alone); the next slot's store covers it, the last slot's
// stays in the padding.
void pack_output(const std::vector<std::array<int16_t, 4>>& pos, const std::vector<std::array<uint8_t, 4>>& rgba, size_t uniques,
                 std::vector<uint8_t>& out) {
    const size_t n = pos.size();
    const size_t cb = (n * 4 + 15) & ~size_t{15}, pb = (n * 6 + 15) & ~size_t{15};
    out.assign(cb + pb, 0);
    for (size_t s = 0; s < n; ++s) std::memcpy(out.data() + 4 * s, rgba[s].data(), 4);
    uint8_t* p = out.data() + cb;
    for (size_t s = 0; s < n; ++s) {
        const size_t at = 6 * s;
        std::memcpy(p + at, pos[s].data(), 6);
        const bool wide = s >= uniques || ((at + 6) & 7) != 0;
        if (wide && at + 8 <= pb) std::memcpy(p + at + 6, &pos[s][3], 2);
    }
}

// ---- The check (RAC3_MRP_MOBY=2) ----

int moby_mode() {
    static const int mode = std::getenv("RAC3_MRP_MOBY") != nullptr ? std::atoi(std::getenv("RAC3_MRP_MOBY")) : 1;
    return mode;
}

namespace {

const uint8_t* ram(uint32_t a) { return ee_get_ram_base() + (a & 0x1ffffffu); }

struct Part {
    bool ok = false;      // decoded
    uint32_t w0 = 0, w1 = 0;
    SkinPacket pk;
    std::vector<std::array<int16_t, 4>> pos;
    std::vector<std::array<uint8_t, 4>> rgba;
    std::vector<uint8_t> out;  // the expected scratchpad output
};
struct Pending {
    bool on = false;
    uint32_t rec = 0, next = 0, work = 0, shadow_data = 0;
    bool shadow = false;
    std::vector<Part> parts;
    size_t seen = 0;  // parts whose fromSPR came
    SkinState st;     // the reference's state after the record
};
Pending g_p;

struct Counts {
    uint64_t records = 0, shadow_records = 0, incomplete = 0, vu0_running = 0, not_records = 0, entry_count_differ = 0;
    uint64_t parts = 0, parts_undecoded = 0, parts_differ = 0, transfer_differ = 0, shadow_transfers = 0, shadow_data = 0;
    uint64_t slots = 0, uniques = 0, dups = 0, tails = 0;
    uint64_t pos_diff = 0, dup_pos_diff = 0, col_diff = 0, dup_col_diff = 0, tail_col_diff = 0, pad_diff = 0;
    uint64_t records_differ = 0, vu0_records_differ = 0, vu0_qw_checked = 0, vu0_qw_differ = 0, vu0_other_differ = 0;
    uint64_t cache_checked = 0, cache_differ = 0, next_where = 0, next_other = 0, work_differ = 0;
};
Counts g_n;
int g_notes = 0;
std::map<std::string, uint64_t> g_pad_kinds;  // (the padding differences by their kind)
std::array<std::array<uint8_t, 16>, 256> g_vu0_start{};  // VU0's data memory at the record's start
int g_layout_shown = 0;
// (testing, RAC3_MRP_MOBY_LAYOUT=1) the parts checked lately (by their first three positions), looked for in VU1 memory at
// the moby program's starts
struct Seen {
    std::vector<std::array<int16_t, 4>> pos;
    std::vector<std::array<uint8_t, 4>> rgba;
};
std::unordered_map<uint64_t, Seen> g_seen;
uint64_t pos_key(int32_t a0, int32_t a1, int32_t a2, int32_t b0, int32_t b1, int32_t b2, int32_t c0, int32_t c1, int32_t c2) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (int32_t v : {a0, a1, a2, b0, b1, b2, c0, c1, c2}) h = (h ^ static_cast<uint32_t>(v)) * 0x100000001b3ull;
    return h;
}
struct LayoutCounts {
    uint64_t starts_found = 0, starts_not = 0;
    std::map<std::string, uint64_t> where;  // start, where the positions and colours are (relative to XTOP)
};
LayoutCounts g_lay;
std::map<uint32_t, uint64_t> g_moby_starts;  // the moby program's starts (micro address), counted
uint64_t g_moby_hash = 0;

// orig: (none) a difference: printed while fewer than 20 were
void note(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void note(const char* fmt, ...) {
    if (g_notes >= 20) return;
    ++g_notes;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    std::fprintf(stderr, "[mrp-moby] %s\n", buf);
}

// orig: (none) the record's end: VU0's matrices and the vertex cache the reference wrote against the game's
void finish_record() {
    Pending& p = g_p;
    if (!p.on) return;
    p.on = false;
    if (p.seen < p.parts.size()) {
        ++g_n.incomplete;
        note("record %08x: %zu of %zu parts sent", p.rec, p.seen, p.parts.size());
        return;
    }
    bool differ = false;
    const uint8_t* vm = vu0::global().st.mem.data();
    for (int q = 0; q < 256; ++q) {
        const uint8_t* got = vm + 16 * q;
        if (p.st.written[static_cast<size_t>(q)]) {
            ++g_n.vu0_qw_checked;
            if (std::memcmp(got, p.st.vu0[static_cast<size_t>(q)].data(), 16) != 0) {
                ++g_n.vu0_qw_differ;
                if (!differ) {
                    float g[4];
                    std::memcpy(g, got, 16);
                    const auto& w = p.st.vu0[static_cast<size_t>(q)];
                    note("record %08x: VU0 %02x: want %g %g %g %g got %g %g %g %g", p.rec, q, w[0], w[1], w[2], w[3], g[0], g[1], g[2], g[3]);
                }
                differ = true;
            }
        } else if (std::memcmp(got, g_vu0_start[static_cast<size_t>(q)].data(), 16) != 0) {
            ++g_n.vu0_other_differ;  // (the program's working memory, the light rows, 0xff: not the matrices)
        }
    }
    if (differ) ++g_n.vu0_records_differ;
    bool cdiff = false;
    for (int e = 0; e < 512; ++e) {
        if (!p.st.cache_written[static_cast<size_t>(e)]) continue;
        ++g_n.cache_checked;
        const uint8_t* c = ram(p.work + 16u * static_cast<uint32_t>(e));
        if (std::memcmp(c, p.st.cache_pos[static_cast<size_t>(e)].data(), 8) != 0 || std::memcmp(c + 8, p.st.cache_rgba[static_cast<size_t>(e)].data(), 4) != 0) {
            ++g_n.cache_differ;
            if (!cdiff) {
                const auto& w = p.st.cache_pos[static_cast<size_t>(e)];
                note("record %08x: vertex cache %03x: want %d %d %d %d / %08x got %d %d %d %d / %08x", p.rec, e, w[0], w[1], w[2], w[3],
                     rd<uint32_t>(p.st.cache_rgba[static_cast<size_t>(e)].data(), 0), rd<int16_t>(c, 0), rd<int16_t>(c, 2), rd<int16_t>(c, 4),
                     rd<int16_t>(c, 6), rd<uint32_t>(c, 8));
            }
            cdiff = true;
        }
    }
    if (differ || cdiff) ++g_n.records_differ;
}

// orig: (none) a record's start (its toSPR to 0x1c00, 0x3f7050): the reference worked out for all its parts
void begin_record(uint32_t rec) {
    Pending& p = g_p;
    const uint8_t* r = ram(rec);
    const uint8_t* spr = ee_get_scratchpad_base();
    const uint32_t count = rd<uint16_t>(r, 0);
    p.on = true;
    p.rec = rec;
    p.seen = 0;
    p.shadow = rd<uint32_t>(r, 0x14) != 0;
    if (p.next != 0) ++((rec & 0x1ffffff0u) == (p.next & 0x1ffffff0u) ? g_n.next_where : g_n.next_other);
    // the next record: after the record's quadwords, and after the shadow mesh's data when it has one (0x3f806c)
    const uint32_t after = rec + 0x40 + 16 * ((count >> 1) + 9);
    const bool continues = (rec & 0x1ffffff0u) == (p.next & 0x1ffffff0u) && p.next != 0;
    p.shadow_data = after;
    p.next = after + (p.shadow ? (rd<uint32_t>(r, 0x14) >> 16) << 4 : 0);
    // the vertex cache: the ring's start - 0x2000 (0x1dfbf8, set beside the ring's start 0x1dfbf0 at 8 KB); the same
    // through the loop (the next frame's may be set by then: the ring's first record tells)
    if (!continues) p.work = (rec - 0x2000) & ~0x1fffu;
    ++g_n.records;
    if (p.shadow) ++g_n.shadow_records;
    if (vu0::running()) ++g_n.vu0_running;
    // the inputs: the joints and the normal table on the scratchpad, the lights in the record, VU0, the vertex cache
    SkinInput in;
    in.joints = reinterpret_cast<const float(*)[16]>(spr);
    in.joint_count = 0x2000 / 0x40;
    std::memcpy(in.light, r + 0x40, sizeof in.light);
    in.normal_table = reinterpret_cast<const float(*)[2]>(spr + 0x3800);
    std::memcpy(in.flat, r + 0xac, 4);
    SkinState& st = p.st;
    const uint8_t* vm = vu0::global().st.mem.data();
    std::memcpy(g_vu0_start.data(), vm, sizeof g_vu0_start);
    std::memcpy(st.vu0.data(), vm, sizeof st.vu0);
    st.written.fill(false);
    for (int e = 0; e < 512; ++e) {
        const uint8_t* c = ram(p.work + 16u * static_cast<uint32_t>(e));
        std::memcpy(st.cache_pos[static_cast<size_t>(e)].data(), c, 8);
        std::memcpy(st.cache_rgba[static_cast<size_t>(e)].data(), c + 8, 4);
    }
    st.cache_written.fill(false);
    // the parts: to the first entry of 0 (the EE's loop, 0x3f7d40), their count +0 the transfer's
    p.parts.clear();
    for (uint32_t k = 0; k < 64; ++k) {
        const uint32_t w0 = rd<uint32_t>(r, 0xc0 + 8 * k), w1 = rd<uint32_t>(r, 0xc4 + 8 * k);
        if (w0 == 0) break;
        Part pt;
        pt.w0 = w0, pt.w1 = w1;
        const uint32_t vd = (w0 >> 8) << 4, qwc = w0 & 0xff;
        pt.ok = skin_decode(ram(vd), qwc, pt.pk);
        p.parts.push_back(std::move(pt));
    }
    if (p.parts.size() != count) {
        ++g_n.entry_count_differ;
        note("record %08x: %zu part entries, its count %u", rec, p.parts.size(), count);
    }
    for (Part& pt : p.parts) {
        if (!pt.ok) continue;
        skin_packet(pt.pk, in, st, pt.pos, pt.rgba);
        pack_output(pt.pos, pt.rgba, pt.pk.vertices.size(), pt.out);
    }
}

// orig: (none) a part's fromSPR (0x3f7d28): what the game's skinning built against the reference's
void check_part(uint32_t madr, uint32_t qwc, uint32_t sadr) {
    Pending& p = g_p;
    const size_t k = p.seen++;
    Part& pt = p.parts[k];
    ++g_n.parts;
    if (k == 0 && p.work != (rd<uint32_t>(ee_get_scratchpad_base(), 0x1fc4) & ~0x1fffu)) ++g_n.work_differ;
    if (!pt.ok) {
        ++g_n.parts_undecoded;
        note("record %08x part %zu: vertex data %08x (%u qw) not decoded", p.rec, k, (pt.w0 >> 8) << 4, pt.w0 & 0xff);
        return;
    }
    if ((madr & 0x1ffffff0u) != (pt.w1 & 0x1ffffff0u) || qwc * 16 != pt.out.size()) {
        ++g_n.transfer_differ;
        ++g_n.parts_differ;
        note("record %08x part %zu: fromSPR to %08x, %u qw; the reference's %08x, %zu qw", p.rec, k, madr, qwc, pt.w1, pt.out.size() / 16);
        return;
    }
    const uint8_t* spr = ee_get_scratchpad_base();
    std::vector<uint8_t> got(pt.out.size());
    for (size_t i = 0; i < got.size(); ++i) got[i] = spr[(sadr + i) & 0x3fffu];
    if (g_layout_shown < 2 && std::getenv("RAC3_MRP_MOBY_LAYOUT") != nullptr) {
        // (testing) the chain's quadwords before the part's data: its tags and VIF codes
        ++g_layout_shown;
        std::fprintf(stderr, "[mrp-moby] layout: record %08x part %zu (%u slots) at %08x; before it:\n", p.rec, k, pt.pk.n_slots, pt.w1);
        for (int q = -4; q < 0; ++q) {
            const uint8_t* c = ram(pt.w1 + static_cast<uint32_t>(16 * q));
            std::fprintf(stderr, "[mrp-moby]   %08x: %08x %08x %08x %08x\n", pt.w1 + static_cast<uint32_t>(16 * q), rd<uint32_t>(c, 0), rd<uint32_t>(c, 4),
                         rd<uint32_t>(c, 8), rd<uint32_t>(c, 12));
        }
        const uint8_t* c = ram(pt.w1 + static_cast<uint32_t>(pt.out.size()));
        std::fprintf(stderr, "[mrp-moby]   after: %08x %08x %08x %08x\n", rd<uint32_t>(c, 0), rd<uint32_t>(c, 4), rd<uint32_t>(c, 8), rd<uint32_t>(c, 12));
    }
    const size_t n = pt.pk.n_slots, nu = pt.pk.vertices.size();
    const size_t cb = (n * 4 + 15) & ~size_t{15};
    bool differ = false;
    g_n.slots += n;
    g_n.uniques += nu;
    g_n.dups += n - nu;
    g_n.tails += pt.pk.tail;
    for (size_t s = 0; s < n; ++s) {
        const bool dup = s >= nu, tail = s >= n - pt.pk.tail;
        const uint8_t* gp = got.data() + cb + 6 * s;
        const uint8_t* wp = pt.out.data() + cb + 6 * s;
        if (std::memcmp(gp, wp, 6) != 0) {
            differ = true;
            ++(dup ? g_n.dup_pos_diff : g_n.pos_diff);
            note("record %08x part %zu slot %zu (of %zu, %zu unique): position want %d %d %d got %d %d %d", p.rec, k, s, n, nu, rd<int16_t>(wp, 0),
                 rd<int16_t>(wp, 2), rd<int16_t>(wp, 4), rd<int16_t>(gp, 0), rd<int16_t>(gp, 2), rd<int16_t>(gp, 4));
        }
        const uint8_t* gc = got.data() + 4 * s;
        const uint8_t* wc = pt.out.data() + 4 * s;
        if (std::memcmp(gc, wc, 4) != 0) {
            differ = true;
            ++(tail ? g_n.tail_col_diff : dup ? g_n.dup_col_diff : g_n.col_diff);
            note("record %08x part %zu slot %zu (of %zu, %zu unique, tail %u): colour want %02x %02x %02x %02x got %02x %02x %02x %02x", p.rec, k, s, n, nu,
                 pt.pk.tail, wc[0], wc[1], wc[2], wc[3], gc[0], gc[1], gc[2], gc[3]);
        }
    }
    // the padding after each block
    const size_t pb = pt.out.size() - cb;
    bool pad = false;
    for (size_t i = n * 4; i < cb; ++i) pad = pad || got[i] != pt.out[i];
    bool ppad = false;
    for (size_t i = cb + n * 6; i < cb + pb; ++i) ppad = ppad || got[i] != pt.out[i];
    if (pad || ppad) {
        ++g_n.pad_diff;
        differ = true;
        char key[96];
        std::snprintf(key, sizeof key, "%s%s last %s, uniques %% 4 = %zu, end %% 8 = %zu", pad ? "colours" : "", ppad ? " positions" : "", n > nu ? "dup" : "unique", nu % 4,
                      (n * 6) % 8);
        ++g_pad_kinds[key];
        if (ppad) {
            std::string g, w;
            char b[8];
            for (size_t i = cb + n * 6; i < cb + pb; ++i) {
                std::snprintf(b, sizeof b, " %02x", got[i]);
                g += b;
                std::snprintf(b, sizeof b, " %02x", pt.out[i]);
                w += b;
            }
            note("record %08x part %zu (%zu slots, %zu unique): position padding want%s got%s", p.rec, k, n, nu, w.c_str(), g.c_str());
        }
    }
    if (differ) ++g_n.parts_differ;
    if (n >= 3 && g_moby_hash != 0) {
        if (g_seen.size() > 50000) g_seen.clear();
        const auto& q = pt.pos;
        g_seen[pos_key(q[0][0], q[0][1], q[0][2], q[1][0], q[1][1], q[1][2], q[2][0], q[2][1], q[2][2])] = Seen{pt.pos, pt.rgba};
    }
    if (p.seen == p.parts.size()) finish_record();
    else if (p.seen > p.parts.size()) p.on = false;
}

// orig: (none) the scratchpad DMA observer: the skinning's record and part transfers
void on_spr_dma(int ch, uint32_t madr, uint32_t qwc, uint32_t sadr) {
    Pending& p = g_p;
    if (ch == 9 && sadr == 0x1c00) {
        madr &= 0x1ffffff0u;
        if (p.on || p.next != 0) {
            // (the shadow mesh's data: right after the record, 0x3f8050)
            if (p.shadow && madr == (p.shadow_data & 0x1ffffff0u) && p.seen == p.parts.size()) {
                ++g_n.shadow_data;
                return;
            }
        }
        const uint32_t count = rd<uint16_t>(ram(madr - 0x40), 0);
        if (madr < 0x40 || qwc != (count >> 1) + 9) {
            ++g_n.not_records;
            static int shown = 0;
            if (shown < 4 && std::getenv("RAC3_MRP_MOBY_LAYOUT") != nullptr) {
                ++shown;
                std::fprintf(stderr, "[mrp-moby] layout: a toSPR to 0x1c00 not a record: from %08x, %u qw (the ring's last record %08x)\n", madr, qwc, p.rec);
            }
            return;
        }
        if (p.on) finish_record();
        begin_record(madr - 0x40);
        return;
    }
    if (ch == 8 && (sadr == 0x3000 || sadr == 0x3400)) {
        if (p.on && p.seen < p.parts.size()) check_part(madr, qwc, sadr);
        else if (p.shadow && p.seen == p.parts.size()) ++g_n.shadow_transfers;
    }
}

// orig: (none) (testing, RAC3_MRP_MOBY_LAYOUT=1) a VU1 start: the moby program's counted, and a checked part looked for
// in VU1 memory: its positions (V3-16: s32 x, y, z) from a few places by XTOP, then its colours (V4-8: u32 r, g, b, a)
bool on_vu1_start(vu1::Vu1& vu, uint32_t start, uint64_t hash, vu1::ProgramFn, const std::function<void(uint32_t)>&) {
    if (hash != g_moby_hash) return false;
    ++g_moby_starts[start];
    const uint8_t* m = vu.st.mem.data();
    auto w = [&](uint32_t q, int l) { return rd<int32_t>(m, 16 * static_cast<size_t>(q & 0x3ff) + 4 * static_cast<size_t>(l)); };
    for (uint32_t off : {0u, 1u, 2u, 3u, 4u, 8u}) {
        const uint32_t b = vu.st.xtop + off;
        const auto it = g_seen.find(pos_key(w(b, 0), w(b, 1), w(b, 2), w(b + 1, 0), w(b + 1, 1), w(b + 1, 2), w(b + 2, 0), w(b + 2, 1), w(b + 2, 2)));
        if (it == g_seen.end()) continue;
        const Seen& sp = it->second;
        const uint32_t n = static_cast<uint32_t>(sp.pos.size());
        bool all = true;
        for (uint32_t i = 0; i < n && all; ++i)
            for (int l = 0; l < 3; ++l) all = all && w(b + i, l) == sp.pos[i][static_cast<size_t>(l)];
        auto cols_at = [&](uint32_t at) {
            bool cols = true;
            for (uint32_t i = 0; i < n && cols; ++i)
                for (int l = 0; l < 4; ++l) cols = cols && static_cast<uint32_t>(w(b + at + i, l)) == sp.rgba[i][static_cast<size_t>(l)];
            return cols;
        };
        int at = -1;
        for (uint32_t k = n; k < 0x164 && at < 0; ++k)
            if (cols_at(k)) at = static_cast<int>(k);
        ++g_lay.starts_found;
        char key[128];
        std::snprintf(key, sizeof key, "start %03x: positions at XTOP+%u%s, colours at XTOP+%s%x", start, off, all ? "" : " (not all)", at < 0 ? "?" : "",
                      static_cast<uint32_t>(at < 0 ? 0 : at));
        ++g_lay.where[key];
        return false;
    }
    ++g_lay.starts_not;
    return false;
}

}  // namespace

// orig: (none) (testing) the check installed (moby_mrp.h)
void moby_check_install() {
    if (moby_mode() != 2) return;
    g_spr_dma_observer = &on_spr_dma;
    if (std::getenv("RAC3_MRP_MOBY_LAYOUT") != nullptr && !vu1::g_start_hook) {
        int n = 0;
        const Vu1Program* progs = vu1_programs(n);
        for (int i = 0; i < n; ++i)
            if (std::strcmp(progs[i].name, "mobys") == 0) g_moby_hash = progs[i].hash;
        vu1::g_start_hook = &on_vu1_start;
    }
    std::fprintf(stderr, "[mrp-moby] check on: every skinning record against the CPU reference\n");
}

// orig: (none) (testing) the summary at exit
void moby_check_report() {
    if (g_spr_dma_observer != &on_spr_dma) return;
    const Counts& n = g_n;
    auto u = [](uint64_t v) { return static_cast<unsigned long long>(v); };
    std::fprintf(stderr,
                 "[mrp-moby] %llu records (%llu with a shadow mesh, %llu not finished, VU0 still running at %llu starts; %llu toSPR to 0x1c00 not a record; "
                 "%llu whose part entries are not their count), %llu differ; the next record where expected %llu, elsewhere (a new ring) %llu\n",
                 u(n.records), u(n.shadow_records), u(n.incomplete), u(n.vu0_running), u(n.not_records), u(n.entry_count_differ), u(n.records_differ),
                 u(n.next_where), u(n.next_other));
    std::fprintf(stderr, "[mrp-moby] %llu parts (%llu not decoded), %llu differ (%llu transfers elsewhere); shadow mesh: %llu data, %llu output transfers (not checked)\n",
                 u(n.parts), u(n.parts_undecoded), u(n.parts_differ), u(n.transfer_differ), u(n.shadow_data), u(n.shadow_transfers));
    std::fprintf(stderr,
                 "[mrp-moby] %llu slots (%llu unique, %llu duplicates, %llu in tails): positions differing %llu (+%llu duplicates), colours %llu (+%llu "
                 "duplicates, %llu tails); parts with padding differing %llu\n",
                 u(n.slots), u(n.uniques), u(n.dups), u(n.tails), u(n.pos_diff), u(n.dup_pos_diff), u(n.col_diff), u(n.dup_col_diff), u(n.tail_col_diff),
                 u(n.pad_diff));
    std::fprintf(stderr,
                 "[mrp-moby] VU0's matrices: %llu quadwords checked, %llu differ (%llu records); its other quadwords changed %llu (working memory, light "
                 "rows); vertex cache: %llu entries checked, %llu differ; work buffer not the argument's %llu\n",
                 u(n.vu0_qw_checked), u(n.vu0_qw_differ), u(n.vu0_records_differ), u(n.vu0_other_differ), u(n.cache_checked), u(n.cache_differ), u(n.work_differ));
    for (const auto& [k, v] : g_moby_starts) std::fprintf(stderr, "[mrp-moby]   layout: the moby program started at %03x x%llu\n", k, u(v));
    if (g_moby_hash != 0)
        std::fprintf(stderr, "[mrp-moby]   layout: a checked part found in VU1 memory at %llu moby starts, at %llu not\n", u(g_lay.starts_found), u(g_lay.starts_not));
    for (const auto& [k, v] : g_lay.where) std::fprintf(stderr, "[mrp-moby]   layout: %s x%llu\n", k.c_str(), u(v));
    for (const auto& [k, v] : g_pad_kinds) std::fprintf(stderr, "[mrp-moby]   padding: %s x%llu\n", k.c_str(), u(v));
}

}  // namespace rac3::mrpm
