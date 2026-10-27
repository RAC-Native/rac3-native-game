// The moby skinning's CPU reference (moved out of moby_mrp.cpp, unchanged, for the setup's moby exporter): see moby_mrp.h.
// skin_decode / skin_packet are rac2-native-game's (runtime/mrp/moby_mrp.cpp, itself rac1-native-game's src/formats/moby_mrp.cpp),
// their arithmetic plain floats: they run on the game's thread, whose rounding is the EE's (toward zero, runtime/ee/ps2_fpu.h),
// as the VU0 program's port does there. RAC3's: the w of the position (the vertex cache keeps it, a slot's 8-byte store may
// leave it in the padding), the vertex cache in EE RAM, the output layout.
#include <mrp/moby_mrp.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>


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

}  // namespace rac3::mrpm
