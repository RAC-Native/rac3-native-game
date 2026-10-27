// The CPU reference of the world's VU1 programs (tfrag A / B, shrub A / B), as rac1-native-game's
// src/formats/world_mrp.cpp; and the shrub packets' kick program, traced at run time. See world_mrp.h.
#include <mrp/world_mrp.h>

#include <runtime/vu/vu1.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>

namespace rac3::mrpw {

namespace {
// FTOI4: x 16 to an integer, saturated as the VU does
int32_t ftoi4(float f) {
    const float v = f * 16.0f;
    if (std::isnan(v)) return 0x7fffffff;
    if (!(v < 2147483648.0f)) return 0x7fffffff;
    if (!(v > -2147483648.0f)) return static_cast<int32_t>(0x80000000u);
    return static_cast<int32_t>(v);
}
uint32_t bits(float f) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
}
}  // namespace

// orig: (none) the shrub A draw (micro 0x063) for one instance, as its kick program says (world_mrp.h)
void shrub_kick(const ShrubPacket& p, const ShrubInstance& in, const ShrubConsts& k, std::span<const std::array<uint32_t, 4>> tex_ad, Kicked& out) {
    out.q.clear();
    out.part.clear();
    out.clip.clear();
    out.hp.clear();
    // the instance's fog: clamp(T.w x scale + offset, floor, ceiling)
    float fog = in.rows[3][3] * k.fog_scale;
    fog = fog + k.fog_offset;
    fog = std::max(fog, k.fog_min);
    fog = std::min(fog, k.fog_max);
    const int32_t f = ftoi4(fog);
    // per input vertex: its transformed position (T + R0 x + R1 y + R2 z) and Q = 1 / w
    const size_t n = p.pos.size();
    std::vector<std::array<float, 4>> pp(n);
    std::vector<float> q(n);
    for (size_t i = 0; i < n; ++i) {
        const float x = static_cast<float>(p.pos[i][0]), y = static_cast<float>(p.pos[i][1]), z = static_cast<float>(p.pos[i][2]);
        for (int l = 0; l < 4; ++l) {
            float a = in.rows[3][l];
            a = a + in.rows[0][l] * x;
            a = a + in.rows[1][l] * y;
            pp[i][static_cast<size_t>(l)] = a + in.rows[2][l] * z;
        }
        q[i] = 1.0f / pp[i][3];
    }
    for (const Op& o : p.ops) {
        if (o.kind == OpKind::Tag || o.kind == OpKind::Other) {
            std::array<uint32_t, 4> w;
            std::memcpy(w.data(), o.tag, 16);
            out.q.push_back(w);
            out.part.push_back(0);
        } else if (o.kind == OpKind::Texture) {
            for (uint32_t r = 0; r < 4; ++r) {
                const size_t at = static_cast<size_t>(o.index) * 4 + r;
                out.q.push_back(at < tex_ad.size() ? tex_ad[at] : std::array<uint32_t, 4>{});
                out.part.push_back(1);
            }
        } else {
            const ShrubKickVertex& v = p.verts[o.index];
            const float qq = q[v.q];
            const auto& uv = p.uv[v.uv];
            const float s = static_cast<float>(uv[0]) * (1.0f / 4096.0f), t = static_cast<float>(uv[1]) * (1.0f / 4096.0f), h = static_cast<float>(uv[2]) * (1.0f / 4096.0f);
            out.q.push_back({bits(s * qq), bits(t * qq), bits(h * qq), 0});
            out.part.push_back(2);
            int32_t mc[4] = {};
            if (v.colour >= kTwiceBase && in.vu_mem != nullptr) std::memcpy(mc, in.vu_mem + (((2 * (in.block + 5) + (v.colour - kTwiceBase)) & 0x3ff) << 4), 16);
            const int32_t* c = v.colour >= kTwiceBase ? mc : in.colour[v.colour < 24 ? v.colour : 0];
            out.q.push_back({static_cast<uint32_t>(c[0]), static_cast<uint32_t>(c[1]), static_cast<uint32_t>(c[2]), static_cast<uint32_t>(in.alpha)});
            out.part.push_back(3);
            const auto& P = pp[v.pos];
            if (!k.clip) {
                out.q.push_back({static_cast<uint32_t>(ftoi4(P[0] * qq)), static_cast<uint32_t>(ftoi4(P[1] * qq)), static_cast<uint32_t>(ftoi4(P[2] * qq)), static_cast<uint32_t>(f)});
            } else {
                // (shrub B: STQ was (s, t) x (h Q), h Q; the screen ((p x h Q) x scale) + offset)
                const float hq = h * qq;
                out.q[out.q.size() - 2] = {bits(s * hq), bits(t * hq), bits(hq), 0};
                uint32_t xyz[3];
                for (int l = 0; l < 3; ++l) xyz[l] = static_cast<uint32_t>(ftoi4((P[static_cast<size_t>(l)] * hq) * k.scale[l] + k.offset[l]));
                out.q.push_back({xyz[0], xyz[1], xyz[2], static_cast<uint32_t>(f)});
            }
            out.part.push_back(4);
            out.clip.resize(out.q.size(), 0);
            const float aw = std::fabs(P[3]);
            out.clip.back() = (std::fabs(P[0]) > aw || std::fabs(P[1]) > aw || std::fabs(P[2]) > aw) ? 1 : 0;
            if (out.want_hp) {
                out.hp.resize(out.q.size(), std::array<float, 4>{});
                out.hp.back() = P;
            }
        }
    }
    if (out.want_hp) out.hp.resize(out.q.size(), std::array<float, 4>{});
}

namespace {
float f32(uint32_t u) {
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}
}  // namespace
TfragCounts g_tfrag_counts;

namespace {

// The VU1 data memory as the tfrag reference sees it (a copy it modifies as the program does).
struct VuMem {
    std::vector<std::array<uint32_t, 4>> q = std::vector<std::array<uint32_t, 4>>(0x400);
    std::array<uint32_t, 4>& at(uint32_t a) { return q[a & 0x3ff]; }
    float f(uint32_t a, int l) { return f32(at(a)[static_cast<size_t>(l)]); }
    void setf(uint32_t a, int l, float v) { at(a)[static_cast<size_t>(l)] = bits(v); }
    int16_t i16(uint32_t a, int l) { return static_cast<int16_t>(at(a)[static_cast<size_t>(l)] & 0xffff); }  // (ILW / ILWR: the low 16 bits)
    uint16_t u16(uint32_t a, int l) { return static_cast<uint16_t>(at(a)[static_cast<size_t>(l)] & 0xffff); }
};
struct V4 {
    float v[4] = {};
};
V4 ld(VuMem& m, uint32_t a) {
    V4 r;
    for (int l = 0; l < 4; ++l) r.v[l] = m.f(a, l);
    return r;
}
V4 itof0(VuMem& m, uint32_t a) {
    V4 r;
    for (int l = 0; l < 4; ++l) r.v[l] = static_cast<float>(static_cast<int32_t>(m.at(a)[static_cast<size_t>(l)]));
    return r;
}
void st(VuMem& m, uint32_t a, const V4& v) {
    for (int l = 0; l < 4; ++l) m.setf(a, l, v.v[l]);
}
// p = T + R0 x + R1 y + R2 z (the FMAC chain's order), the matrix rows at r0..r0 + 3 (R0, R1, R2, T)
V4 xform(VuMem& m, uint32_t r0, const V4& p) {
    V4 o;
    for (int l = 0; l < 4; ++l) {
        float a = m.f(r0 + 3, l);
        a = a + m.f(r0, l) * p.v[0];
        a = a + m.f(r0 + 1, l) * p.v[1];
        o.v[l] = a + m.f(r0 + 2, l) * p.v[2];
    }
    return o;
}
int32_t ftoi0(float f) {
    if (std::isnan(f)) return 0x7fffffff;
    if (!(f < 2147483648.0f)) return 0x7fffffff;
    if (!(f > -2147483648.0f)) return static_cast<int32_t>(0x80000000u);
    return static_cast<int32_t>(f);
}

// the header (5 qwords at the buffer base, unpacked V4_16 unsigned): its fields by (qword, lane)
uint32_t hdr(VuMem& m, uint32_t base, int q, int l) { return m.u16(base + static_cast<uint32_t>(q), l); }

// T (micro 0x04f / 0x052): `count` records from `rec` (buffer-relative): position and colour converted, the position through
// the view matrix
void tf_transform(VuMem& m, uint32_t base, uint32_t rec, uint32_t count) {
    for (uint32_t k = 0; k < count; ++k) {
        const uint32_t a = base + rec + 2 * k;
        const V4 p = xform(m, base + 5, itof0(m, a));
        const V4 c = itof0(m, a + 1);
        st(m, a, p);
        st(m, a + 1, c);
    }
}

// M / MS (micro 0x093 / 0x08a / 0x156 / 0x160): `count` vertices of a vertex-info list `vi`, each morphed toward its two
// parents (the record of the vertex info its parent index names; the record its own z names) by the band at `band`
// (0x29a / 0x29b: k, offsets 0x29c / 0x29d); with `subst`, a vertex whose two parents are past the band's threshold (w)
// takes its parent's vertex info instead (its record left as it was)
void tf_morph(VuMem& m, uint32_t base, uint32_t vi, uint32_t pi, uint32_t count, uint32_t band, bool subst) {
    const float kx = m.f(band, 0), ky = m.f(band, 1), cx = m.f(band + 2, 0), cy = m.f(band + 2, 1), thr = m.f(band, 3);
    const float mx = m.f(0x291, 0), my = m.f(0x291, 1);
    for (uint32_t k = 0; k < count; ++k) {
        const uint32_t via = base + vi + k;
        const uint32_t rec = base + m.u16(via, 3);
        const uint32_t pvi = base + static_cast<uint32_t>(m.at(base + pi + k / 4)[k % 4] & 0xffff);
        const uint32_t r1 = base + m.u16(pvi, 3), r2 = base + m.u16(via, 2);
        const V4 p = xform(m, base + 5, itof0(m, rec));
        const V4 c = itof0(m, rec + 1);
        const V4 P1 = ld(m, r1), C1 = ld(m, r1 + 1), P2 = ld(m, r2), C2 = ld(m, r2 + 1);
        float fx = cx * 1.0f + kx * p.v[3], fy = cy * 1.0f + ky * p.v[3];
        fx = std::max(std::min(fx, mx), 0.0f);
        fy = std::max(std::min(fy, my), 0.0f);
        V4 S, SC, po, co;
        for (int l = 0; l < 4; ++l) {
            S.v[l] = P1.v[l] + P2.v[l];
            SC.v[l] = C1.v[l] + C2.v[l];
            po.v[l] = S.v[l] * fx + p.v[l] * fy;
            co.v[l] = SC.v[l] * fx + c.v[l] * fy;
        }
        ++g_tfrag_counts.morphed;
        if (subst && (P1.v[3] - thr) < 0.0f && (P2.v[3] - thr) < 0.0f) {
            m.at(via) = m.at(pvi);
            ++g_tfrag_counts.substituted;
            continue;
        }
        st(m, rec, po);
        st(m, rec + 1, co);
    }
}

// F (micro 0x278 / 0x27d): `count` entries of the list `list`: an entry whose record (its z) and the record of the vertex
// info the second index list names are both past the threshold takes that vertex info
void tf_fix(VuMem& m, uint32_t base, uint32_t list, uint32_t idx2, uint32_t count, float thr) {
    for (uint32_t j = 0; j < count; ++j) {
        const uint32_t la = base + list + j;
        const uint32_t vi = base + static_cast<uint32_t>(m.at(base + idx2 + j / 4)[j % 4] & 0xffff);
        const uint32_t ra = base + m.u16(la, 2), rb = base + m.u16(vi, 3);
        if ((m.f(ra, 3) - thr) < 0.0f && (m.f(rb, 3) - thr) < 0.0f) {
            m.at(la) = m.at(vi);
            ++g_tfrag_counts.fixed;
        }
    }
}

// The strips' GIF packets (micro 0x45d / 0x382 / 0x51d / 0x652 and their strip change 0x332 / 0x5fd). `form`: 0 the
// morphed records (0x45d), 1 the morphed records with the guard band (0x382), 2 the records transformed here (0x51d),
// 3 the records transformed here with the guard band (0x652).
void tf_emit(VuMem& m, uint32_t base, int form, std::vector<Kicked>& out, bool want_hp) {
    // (form 4: tfrag B, see bform)
    const uint32_t tex = base + hdr(m, base, 4, 3), strips = base + hdr(m, base, 4, 2), index = base + hdr(m, base, 3, 1);
    const V4 c0 = ld(m, 0x290), c4 = ld(m, 0x298), c5 = ld(m, 0x295), c6 = ld(m, 0x296);
    // the S / T offset (the vertex info's s, t are 2048 + value floats): the band constant's z (0x45d, 0x51d, 0x652) or the
    // first texture prim's second qword's w (0x382)
    const bool bform = form == 4;  // (tfrag B: 0x652's math, the first prim's offset, the clip test flags instead of ADC)
    if (bform) form = 3;
    const float stoff = (form == 1 || bform) ? m.f(tex + 1, 3) : m.f(0x291, 2);
    Kicked cur;
    cur.want_hp = want_hp;
    uint8_t cur_clip = 0;
    std::array<float, 4> cur_hp{};
    auto put = [&](const std::array<uint32_t, 4>& q, uint8_t part) {
        cur.q.push_back(q);
        cur.part.push_back(part);
        cur.clip.push_back(part == 4 ? cur_clip : 0);
        if (want_hp) cur.hp.push_back(part == 4 ? cur_hp : std::array<float, 4>{});
    };
    auto texture = [&](uint32_t t) {
        put(m.at(0x294), 0);
        for (uint32_t r = 0; r < 5; ++r) put(m.at(t + r), 1);
    };
    size_t tag_at = 0;
    auto strip_tag = [&](uint32_t n) {
        tag_at = cur.q.size();
        std::array<uint32_t, 4> t = m.at(0x292);
        t[0] = (t[0] & 0xffff0000u) | (n & 0xffff);
        put(t, 0);
    };
    uint32_t si = strips;
    int32_t n = m.i16(si, 0) + 0x80;  // (the first strip always switches the texture)
    texture(tex + static_cast<uint32_t>(m.i16(si, 2)));
    strip_tag(static_cast<uint32_t>(n));
    ++si;
    uint32_t ix = 0;  // the index byte
    uint32_t clip_hist = 0;  // the last clip tests (6 bits per vertex)
    bool strip_first = false;  // the next vertex follows a strip change
    for (int guard = 0; guard < 100000; ++guard) {
        for (int32_t v = 0; v < n; ++v, ++ix) {
            const uint32_t via = base + static_cast<uint32_t>(m.at(index + ix / 4)[ix % 4] & 0xffff);
            const uint32_t rec = base + m.u16(via, 3);
            V4 P, C;
            if (form <= 1) {
                P = ld(m, rec);
                C = ld(m, rec + 1);
            } else {
                P = xform(m, base + 5, itof0(m, rec));
            }
            V4 stq;
            stq.v[0] = m.f(via, 0) - stoff;
            stq.v[1] = m.f(via, 1) - stoff;
            stq.v[2] = (1.0f + stoff) - stoff;
            bool adc = false;
            if (form == 1 || form == 3) {
                // the guard band: clipw of P x the scale (6) against its w; ADC when this or one of the two vertices before is outside
                V4 g;
                for (int l = 0; l < 4; ++l) g.v[l] = P.v[l] * c6.v[l];
                const float w = std::fabs(g.v[3]);
                uint32_t f6 = 0;
                if (g.v[0] > w) f6 |= 1;
                if (g.v[0] < -w) f6 |= 2;
                if (g.v[1] > w) f6 |= 4;
                if (g.v[1] < -w) f6 |= 8;
                if (g.v[2] > w) f6 |= 16;
                if (g.v[2] < -w) f6 |= 32;
                // (the first vertex after a strip change: the program ran its CLIPW in the delay slot of the branch to the strip
                // change, whose FCSET then cleared it -- its flags never count)
                clip_hist = ((clip_hist << 6) | (strip_first ? 0u : f6)) & 0xffffff;
                strip_first = false;
                adc = (clip_hist & 0x3ffff) != 0;
                cur_clip = f6 != 0 ? 1 : 0;
                if (bform) adc = false;
            }
            cur_hp = {P.v[0], P.v[1], P.v[2], P.v[3]};
            const float q = c0.v[0] / P.v[3];
            for (int l = 0; l < 3; ++l) {
                P.v[l] = P.v[l] * q;
                stq.v[l] = stq.v[l] * q;
            }
            for (int l = 0; l < 4; ++l) P.v[l] = P.v[l] + c5.v[l];
            if (form == 3) {
                P.v[3] = std::min(P.v[3], c0.v[2]);
                P.v[3] = std::max(P.v[3], c0.v[1]);
            } else {
                P.v[3] = std::max(P.v[3], c0.v[1]);
                P.v[3] = std::min(P.v[3], c0.v[2]);
            }
            if (adc) {
                P.v[3] = P.v[3] + c0.v[3];
                ++g_tfrag_counts.adc;
            }
            ++g_tfrag_counts.vertices;
            put({bits(stq.v[0]), bits(stq.v[1]), bits(stq.v[2]), 0}, 2);
            if (form <= 1) {
                std::array<uint32_t, 4> rgba;
                for (int l = 0; l < 4; ++l) rgba[static_cast<size_t>(l)] = static_cast<uint32_t>(ftoi0(C.v[l] * c4.v[l]));
                put(rgba, 3);
            } else {
                put(m.at(rec + 1), 3);
            }
            put({static_cast<uint32_t>(ftoi4(P.v[0])), static_cast<uint32_t>(ftoi4(P.v[1])), static_cast<uint32_t>(ftoi4(P.v[2])), static_cast<uint32_t>(ftoi4(P.v[3]))},
                4);
        }
        // the strip change (0x332): the next strip entry (count, end of packet, texture)
        clip_hist = 0;
        strip_first = true;
        const int32_t nx = m.i16(si, 0);
        if (nx > 0) {
            ++si;
            n = nx;
            strip_tag(static_cast<uint32_t>(n));
            continue;
        }
        const int32_t eop = m.i16(si, 1), tz = m.i16(si, 2);
        ++si;
        cur.q[tag_at][0] |= 0x8000u;  // (EOP on the last strip tag)
        if (nx == 0) {
            out.push_back(std::move(cur));
            return;
        }
        n = nx + 0x80;
        if (eop < 0) {
            out.push_back(std::move(cur));
            cur = Kicked{};
            cur.want_hp = want_hp;
            if (tz >= 0) texture(tex + static_cast<uint32_t>(tz));
        } else {
            cur.q[tag_at][0] &= ~0x8000u;
            texture(tex + static_cast<uint32_t>(tz));
        }
        strip_tag(static_cast<uint32_t>(n));
    }
}

}  // namespace

// orig: (none) the tfrag B program's start 0x002, as far as its unclipped triangles go (world_mrp.h)
bool tfrag_b_kick(const uint8_t* vu_mem, uint32_t base, std::vector<Kicked>& out, bool want_hp) {
    out.clear();
    VuMem m;
    for (uint32_t a = 0; a < 0x400; ++a) std::memcpy(m.q[a].data(), vu_mem + 16 * a, 16);
    tf_emit(m, base, 4, out, want_hp);
    return true;
}

// orig: (none) the tfrag A program for one start, re-implemented (world_mrp.h)
bool tfrag_kick(const uint8_t* vu_mem, uint32_t base, uint32_t start, std::vector<Kicked>& out, bool want_hp) {
    out.clear();
    VuMem m;
    for (uint32_t a = 0; a < 0x400; ++a) std::memcpy(m.q[a].data(), vu_mem + 16 * a, 16);
    auto H = [&](int q, int l) { return hdr(m, base, q, l); };
    const uint32_t common = H(0, 0), lod01 = H(0, 2), lod0 = H(1, 0), recs = H(1, 2);
    switch (start) {
    case 0x006: case 0x00c: case 0x014:  // far: the strips from the raw records, the guard band
        tf_emit(m, base, 3, out, want_hp);
        return true;
    case 0x004:  // the raw records, no guard band
        tf_emit(m, base, 2, out, want_hp);
        return true;
    case 0x008:  // common; lod 0 morphed with substitutions (band A); the list fix-up (band A)
        tf_transform(m, base, recs, common);
        tf_morph(m, base, H(2, 1), H(3, 2), lod01, 0x29a, true);
        tf_fix(m, base, H(2, 2), H(3, 3), H(0, 3), m.f(0x29a, 3));
        tf_emit(m, base, 0, out, want_hp);
        return true;
    case 0x00a:  // common; lod 01 morphed (band A)
        tf_transform(m, base, recs, common);
        tf_morph(m, base, H(2, 1), H(3, 2), lod01, 0x29a, false);
        tf_emit(m, base, 0, out, want_hp);
        return true;
    case 0x00e:  // common; lod 01 morphed (band A); lod 0 morphed with substitutions (band B); the list fix-up (band B)
        tf_transform(m, base, recs, common);
        tf_morph(m, base, H(2, 1), H(3, 2), lod01, 0x29a, false);
        tf_morph(m, base, H(2, 3), H(4, 0), lod0, 0x29b, true);
        tf_fix(m, base, H(3, 0), H(4, 1), H(1, 1), m.f(0x29b, 3));
        tf_emit(m, base, 0, out, want_hp);
        return true;
    case 0x010:  // common + lod 01; lod 0 morphed (band B)
        tf_transform(m, base, recs, common + lod01);
        tf_morph(m, base, H(2, 3), H(4, 0), lod0, 0x29b, false);
        tf_emit(m, base, 0, out, want_hp);
        return true;
    case 0x012:  // the same, the strips with the guard band
        tf_transform(m, base, recs, common + lod01);
        tf_morph(m, base, H(2, 3), H(4, 0), lod0, 0x29b, false);
        tf_emit(m, base, 1, out, want_hp);
        return true;
    default:
        return false;
    }
}

// orig: (none) the LOD image a tfrag start draws (world_mrp.h)
int tfrag_lod_of(bool tfrag_b, uint32_t start) {
    if (tfrag_b) return start == 0x002 ? 2 : -1;
    switch (start) {
    case 0x006: case 0x00c: return 0;
    case 0x008: case 0x00a: return 1;
    // (0x014, the raw records with the guard band as 0x006 / 0x00c, is sent with the near image: RAC3_MRP_ASSET_CHECK finds
    // its 5,751 draws of the reference run, 9 entries, the near images, not the far)
    case 0x004: case 0x00e: case 0x010: case 0x012: case 0x014: return 2;
    default: return -1;
    }
}

// ---- the shrub packets' kick program ----

namespace {

uint32_t get(const uint8_t* mem, uint32_t qw, int lane) {
    uint32_t v;
    std::memcpy(&v, mem + (((qw & 0x3ff) << 4) + 4 * static_cast<uint32_t>(lane)), 4);
    return v;
}
void put(VUState& st, uint32_t qw, int lane, uint32_t v) { std::memcpy(&st.mem[((qw & 0x3ff) << 4) + 4 * static_cast<uint32_t>(lane)], &v, 4); }
void putf(VUState& st, uint32_t qw, int lane, float f) { put(st, qw, lane, bits(f)); }

uint64_t run(VUState& st, uint32_t start, VuNativeStep step) {
    VuMicroRun r;
    r.start(st, nullptr, 2048, start, step);
    r.limit_issue(4000000);
    while (r.pipe().issued < 4000000 && r.step()) {
    }
    r.finish();
    return r.pipe().issued;
}

// the n-th prime (n >= 1)
uint32_t prime(uint32_t n) {
    static std::vector<uint32_t> p;
    if (p.empty())
        for (uint32_t v = 2; p.size() < 4096; ++v) {
            bool is = true;
            for (uint32_t d = 2; d * d <= v && is; ++d) is = v % d != 0;
            if (is) p.push_back(v);
        }
    return p[n - 1];
}

}  // namespace

// orig: (none) the packet at a buffer base before the set-up start (world_mrp.h)
bool shrub_packet_at(const uint8_t* vu_mem, uint32_t base, ShrubPacket& p) {
    p = ShrubPacket{};
    for (int l = 0; l < 4; ++l) p.header[l] = static_cast<int32_t>(get(vu_mem, base, l));
    const int32_t ntex = p.header[0], ntags = p.header[1], nv = p.header[2], voff = p.header[3];
    if (ntex < 0 || ntex > 16 || ntags < 0 || ntags > 64 || nv <= 0 || nv > 256 || voff <= 0 || voff + 2 * nv > 0x3f0) return false;
    for (int32_t k = 0; k < nv; ++k) {
        std::array<int16_t, 4> a{}, u{};
        for (int l = 0; l < 4; ++l) {
            a[static_cast<size_t>(l)] = static_cast<int16_t>(get(vu_mem, base + static_cast<uint32_t>(voff + k), l));
            u[static_cast<size_t>(l)] = static_cast<int16_t>(get(vu_mem, base + static_cast<uint32_t>(voff + nv + k), l));
        }
        p.pos.push_back(a);
        p.uv.push_back(u);
    }
    return true;
}

// orig: (none) the packet's kick program, traced on tagged inputs (world_mrp.h; rac1-native-game's
// src/setup/world_trace.cpp trace_shrub_packet, on the game's own VU1 state instead of a made-up one)
bool shrub_trace(const VUState& at_setup, uint32_t setup, uint32_t base, VuNativeStep shrub_a, ShrubPacket& p) {
    p.ops.clear();
    p.verts.clear();
    p.kick_ok = false;
    std::string& note = p.kick_note;
    note.clear();
    const uint32_t n = static_cast<uint32_t>(p.pos.size());
    if (n == 0) {
        note = "no vertices";
        return false;
    }
    auto st = std::make_unique<VUState>(at_setup);
    st->xgkick_hook = nullptr;
    // tagged inputs: vertex k (1-based) position (k, 0, prime(k) - 1), (s, t, h) = (16 k, 0, 4096); its slot offset and n | stop kept
    const uint32_t voff = static_cast<uint32_t>(p.header[3]);
    for (uint32_t k = 1; k <= n; ++k) {
        const uint32_t a = base + voff + k - 1;
        put(*st, a, 0, k);
        put(*st, a, 1, 0);
        put(*st, a, 2, prime(k) - 1);
        put(*st, a + n, 0, 16 * k);
        put(*st, a + n, 1, 0);
        put(*st, a + n, 2, 4096);
    }
    // the texture prims' data name their prim and qword
    const uint32_t ntags = static_cast<uint32_t>(p.header[1]);
    for (uint32_t t = 0; t < static_cast<uint32_t>(p.header[0]); ++t)
        for (uint32_t r = 0; r < 4; ++r) put(*st, base + 1 + ntags + t * 4 + r, 0, 0x5a000000u + t * 4 + r);
    run(*st, setup, shrub_a);
    // one instance at the block the draw start reads (0x269 - the low half of qword 1's y, which the set-up wrote: 0xee
    // or 0x17b, the two instance buffers): rows giving p = (65536 x, 0, z, 1 + z), the lit colour c = (c + 1, 0x40, 0x20) as integers, alpha 0x33
    const uint32_t inst = (0x269u - (get(st->mem.data(), 1, 1) & 0xffff)) & 0x3ff;
    put(*st, inst, 0, 1);
    for (int r = 0; r < 4; ++r)
        for (int l = 0; l < 4; ++l) putf(*st, inst + 1 + static_cast<uint32_t>(r), l, 0.0f);
    putf(*st, inst + 1, 0, 65536.0f);
    putf(*st, inst + 3, 2, 1.0f);
    putf(*st, inst + 3, 3, 1.0f);
    putf(*st, inst + 4, 3, 1.0f);
    for (uint32_t c = 0; c < 24; ++c) {
        put(*st, inst + 5 + c, 0, c + 1);
        put(*st, inst + 5 + c, 1, 0x40);
        put(*st, inst + 5 + c, 2, 0x20);
        put(*st, inst + 5 + c, 3, c == 0 ? 0x33 : 0x11);
    }
    // the qwords at 2 x (block + 5) up to the second output buffer (0x208) name their address (kTwiceBase colours)
    for (uint32_t a = 2 * (inst + 5); a < 0x208; ++a) {
        put(*st, a, 0, 0x10000u + a);
        put(*st, a, 1, 0x40);
        put(*st, a, 2, 0x20);
    }
    // the next instance's block (0x1c qwords on) tagged too: a vertex after a mid-list end flag reads its colour there
    for (uint32_t c = 0; c < 0x1c; ++c) {
        put(*st, inst + 0x1c + 5 + c, 0, 0x100 + c);
        put(*st, inst + 0x1c + 5 + c, 1, 0x40);
        put(*st, inst + 0x1c + 5 + c, 2, 0x20);
    }
    std::vector<std::vector<uint8_t>> kicks;
    st->xgkick_hook = [&](uint32_t addr) {
        const uint32_t qwc = vu1::gif_packet_qwc(*st, addr);
        std::vector<uint8_t> b(static_cast<size_t>(qwc) * 16);
        for (uint32_t q = 0; q < qwc; ++q) std::memcpy(&b[q * 16], &st->mem[((addr + q) & 0x3ff) << 4], 16);
        kicks.push_back(std::move(b));
    };
    run(*st, 0x063, shrub_a);
    st->xgkick_hook = nullptr;
    char buf[200];
    if (kicks.size() != 1) {
        std::snprintf(buf, sizeof buf, "%zu kicks", kicks.size());
        note = buf;
        return false;
    }
    const auto& pk = kicks[0];
    bool ok = true;
    auto fail = [&](const char* what) {
        if (ok) note = what;
        ok = false;
    };
    size_t at = 0;
    while (at + 16 <= pk.size()) {
        uint64_t lo, hi;
        std::memcpy(&lo, &pk[at], 8);
        std::memcpy(&hi, &pk[at + 8], 8);
        Op tag;
        tag.kind = OpKind::Tag;
        tag.tag[0] = lo;
        tag.tag[1] = hi;
        p.ops.push_back(tag);
        at += 16;
        const uint32_t nloop = lo & 0x7fff, flg = (lo >> 58) & 3, nreg = ((lo >> 60) & 0xf) == 0 ? 16 : (lo >> 60) & 0xf;
        if (flg != 0) {
            fail("a GIF tag not PACKED");
            break;
        }
        for (uint32_t i = 0; i < nloop; ++i)
            for (uint32_t r = 0; r < nreg && at + 16 <= pk.size(); ++r) {
                const uint32_t reg = static_cast<uint32_t>(hi >> (4 * r)) & 0xf;
                uint32_t w[4];
                std::memcpy(w, &pk[at], 16);
                if (reg == 0xe) {  // A+D: the prims' data name themselves
                    if ((w[0] & 0xff000000u) != 0x5a000000u || (w[0] & 3) != (i * nreg + r) % 4) {
                        std::snprintf(buf, sizeof buf, "an A+D qword not from a prim (%08x)", w[0]);
                        fail(buf);
                    } else if ((i * nreg + r) % 4 == 0) {
                        Op t;
                        t.kind = OpKind::Texture;
                        t.index = static_cast<uint16_t>((w[0] & 0xffffffu) / 4);
                        p.ops.push_back(t);
                    }
                    at += 16;
                    continue;
                }
                if (nreg == 3 && r == 0 && (hi & 0xfff) == 0x412 && at + 48 <= pk.size()) {  // STQ, RGBAQ, XYZF2
                    float s, q;
                    std::memcpy(&s, &pk[at], 4);
                    std::memcpy(&q, &pk[at + 8], 4);
                    int32_t c[4], x;
                    std::memcpy(c, &pk[at + 16], 16);
                    std::memcpy(&x, &pk[at + 32], 4);
                    ShrubKickVertex v;
                    // Q names the vertex whose w (its prime) the projection took
                    int qs = -1;
                    for (uint32_t k = 1; k <= n; ++k)
                        if (std::fabs(q * static_cast<float>(prime(k)) - 1.0f) < 1e-5f) {
                            qs = static_cast<int>(k);
                            break;
                        }
                    // UV: s = 16 u / 4096 x Q;  position: X = ftoi4(65536 k Q)
                    const double u = static_cast<double>(s) / q * 256.0;
                    const double kp = static_cast<double>(x) / 16.0 / 65536.0 / q;
                    const long ui = std::lround(u), ki = std::lround(kp);
                    int col = c[0] - 1;
                    if (c[0] >= 0x10000 + 2 * static_cast<int32_t>(inst + 5) && c[0] < 0x10000 + 2 * static_cast<int32_t>(inst + 5) + 0x7fff)
                        col = kTwiceBase + (c[0] - 0x10000 - 2 * static_cast<int32_t>(inst + 5));
                    else if (c[0] < 1 || c[0] > 24) col = -1;
                    if (qs < 0 || std::fabs(u - static_cast<double>(ui)) > 1e-3 || std::fabs(kp - static_cast<double>(ki)) > 2e-3 || ui < 1 || ki < 1 ||
                        ui > static_cast<long>(n) || ki > static_cast<long>(n) || col < 0 || c[1] != 0x40 || c[2] != 0x20) {
                        std::snprintf(buf, sizeof buf, "a vertex it could not attribute (q %g s %g x %d rgba %d %d %d %d)", static_cast<double>(q), static_cast<double>(s), x, c[0],
                                      c[1], c[2], c[3]);
                        fail(buf);
                    } else {
                        v.pos = static_cast<uint16_t>(ki - 1);
                        v.q = static_cast<uint16_t>(qs - 1);
                        v.uv = static_cast<uint16_t>(ui - 1);
                        v.colour = static_cast<uint16_t>(col);
                    }
                    if (c[3] != 0x33) fail("an alpha not the instance's");
                    Op o;
                    o.kind = OpKind::Vertex;
                    o.index = static_cast<uint16_t>(p.verts.size());
                    p.verts.push_back(v);
                    p.ops.push_back(o);
                    at += 48;
                    r = nreg;  // (the three registers taken)
                    continue;
                }
                Op o;
                o.kind = OpKind::Other;
                std::memcpy(o.tag, &pk[at], 16);
                p.ops.push_back(o);
                fail("a GIF register the trace does not know");
                at += 16;
            }
        if (((lo >> 15) & 1) != 0) break;  // EOP
    }
    p.kick_ok = ok;
    return ok;
}

}  // namespace rac3::mrpw
