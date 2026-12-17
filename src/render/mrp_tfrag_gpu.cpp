// orig: (none) The MRP world's terrain on the GPU (see mrp_tfrag_gpu.h): rac1-native-game's src/game/render/mrp_tfrag_gpu.cpp,
// ported (tfrag A / B are RC1's programs word for word): the plans and the compute program as rac1's; the images from the world
// asset (src/mrp/world_assets.h), the lit colours per draw from VU1 memory, the vertices the GS's (projection 1); no host
// decisions, no Vulkan (the LOD / widescreen and the second backend come later: docs/renderer-port.md M7).
#include <render/mrp_tfrag_gpu.h>

#include <mrp/world_assets.h>
#include <mrp/world_mrp.h>

#include <runtime/vk/vk_context.h>
#include <runtime/vk/vk_shaders.h>
#include <profiler/host_profiler.h>

#include <glad/glad.h>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <unordered_map>

namespace rac3::mrpw {

namespace {

float f_of(uint32_t u) {
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}
uint32_t u_of(float f) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
}

// an image's qword lane (the header's fields are V4_16 unsigned: the low 16 bits of the lane's word)
uint32_t lane(const std::vector<uint8_t>& img, uint32_t q, int l) {
    if (16u * q + 16u > img.size()) return 0;
    uint32_t v;
    std::memcpy(&v, img.data() + 16u * q + 4u * static_cast<uint32_t>(l), 4);
    return v;
}
uint32_t u16l(const std::vector<uint8_t>& img, uint32_t q, int l) { return lane(img, q, l) & 0xffff; }
int32_t i16l(const std::vector<uint8_t>& img, uint32_t q, int l) { return static_cast<int16_t>(lane(img, q, l) & 0xffff); }

// orig: (host) the emission's static walk (world_mrp.cpp tf_emit, micro 0x45d / 0x382 / 0x51d / 0x652 and their strip change 0x332 /
// 0x5fd): per sent vertex its vertex info, its strip position, whether its clip flags count; the runs of strips between two texture
// switches (the GS state changes only there and at the strips' tags, whose PRIM is the same constant)
bool build_emission(const std::vector<uint8_t>& img, TfragPlan& p) {
    const uint32_t nq = static_cast<uint32_t>(img.size() / 16);
    if (nq < 5) return false;
    const uint32_t tex = u16l(img, 4, 3), strips = u16l(img, 4, 2), index = u16l(img, 3, 1);
    uint32_t si = strips;
    if (si >= nq) return false;
    int32_t n = i16l(img, si, 0) + 0x80;  // (the first strip always switches the texture)
    auto new_run = [&p](int32_t t) {
        p.events.push_back({0, static_cast<uint16_t>(t)});
        p.runs.push_back({p.ntris, 0});
    };
    const int32_t t0 = i16l(img, si, 2);
    if (t0 < 0) return false;
    new_run(static_cast<int32_t>(tex) + t0);
    ++si;
    uint32_t ix = 0;
    bool strip_first = false;
    for (int guard = 0; guard < 100000; ++guard) {
        if (n <= 0 || n > 0x400) return false;
        for (int32_t v = 0; v < n; ++v, ++ix) {
            if (index + ix / 4 >= nq) return false;
            const uint32_t via = u16l(img, index + ix / 4, static_cast<int>(ix % 4));
            if (via + 1 > nq) return false;
            TfragPlanVertex pv;
            pv.via = static_cast<uint16_t>(via);
            pv.pos = static_cast<uint8_t>(std::min<int32_t>(v, 2));
            pv.counts = !strip_first;
            strip_first = false;
            pv.run = static_cast<uint16_t>(p.runs.size() - 1);
            p.verts.push_back(pv);
            if (v >= 2) {
                ++p.ntris;
                ++p.runs.back().ntri;
            }
        }
        strip_first = true;
        if (si >= nq) return false;
        const int32_t nx = i16l(img, si, 0);
        if (nx > 0) {
            ++si;
            n = nx;
            continue;
        }
        const int32_t eop = i16l(img, si, 1), tz = i16l(img, si, 2);
        ++si;
        if (nx == 0) return p.verts.size() < 0x10000;
        n = nx + 0x80;
        if (eop < 0 && tz < 0) continue;  // (a new kick without a texture switch: the state goes on)
        if (tz < 0) return false;
        new_run(static_cast<int32_t>(tex) + tz);
    }
    return false;
}

// orig: (host) the steps of a start (world_mrp.cpp tfrag_kick: micro 0x008 / 0x00a / 0x00e / 0x010; the far strips and B: none), and
// whether a step's iterations depend on each other (a later iteration reading what an earlier one wrote, or the reverse): then run in
// order. The vertex infos are the image's (no step before a morph changes them).
void build_steps(const std::vector<uint8_t>& img, uint32_t code, TfragPlan& p, uint32_t& serial) {
    auto H = [&img](int q, int l) { return u16l(img, static_cast<uint32_t>(q), l); };
    const uint32_t common = H(0, 0), lod01 = H(0, 2), lod0 = H(1, 0), recs = H(1, 2);
    auto T = [&](uint32_t n) { p.steps.push_back({0, false, static_cast<uint16_t>(recs), 0, static_cast<uint16_t>(n), 0}); };
    auto M = [&](uint32_t vi, uint32_t pi, uint32_t n, uint32_t band, bool subst) {
        TfragStep s{static_cast<uint8_t>(subst ? 2 : 1), false, static_cast<uint16_t>(vi), static_cast<uint16_t>(pi), static_cast<uint16_t>(n), static_cast<uint16_t>(band)};
        // writes: each vertex's record (its vertex info's w) and, with substitutions, the vertex info; reads: the parents' records and
        // the parent vertex info
        std::set<uint32_t> written, vias;
        for (uint32_t k = 0; k < n; ++k) {
            written.insert(u16l(img, vi + k, 3));
            written.insert(u16l(img, vi + k, 3) + 1);
            vias.insert(vi + k);
        }
        for (uint32_t k = 0; k < n && !s.serial; ++k) {
            const uint32_t pvi = lane(img, pi + k / 4, static_cast<int>(k % 4)) & 0xffff;
            const uint32_t r1 = u16l(img, pvi, 3), r2 = u16l(img, vi + k, 2);
            if (vias.count(pvi) != 0 || written.count(r1) != 0 || written.count(r2) != 0 || written.count(r1 + 1) != 0 || written.count(r2 + 1) != 0) s.serial = true;
        }
        if (written.size() != 2u * n) s.serial = true;
        if (s.serial) ++serial;
        p.steps.push_back(s);
    };
    auto F = [&](uint32_t list, uint32_t idx2, uint32_t n, uint32_t band) {
        TfragStep s{3, false, static_cast<uint16_t>(list), static_cast<uint16_t>(idx2), static_cast<uint16_t>(n), static_cast<uint16_t>(band)};
        for (uint32_t j = 0; j < n && !s.serial; ++j) {
            const uint32_t vi = lane(img, idx2 + j / 4, static_cast<int>(j % 4)) & 0xffff;
            if (vi >= list && vi < list + n) s.serial = true;
        }
        if (s.serial) ++serial;
        p.steps.push_back(s);
    };
    switch (code) {
    case 0x008:
        T(common);
        M(H(2, 1), H(3, 2), lod01, 0x29a, true);
        F(H(2, 2), H(3, 3), H(0, 3), 0x29a);
        p.form = 0;
        break;
    case 0x00a:
        T(common);
        M(H(2, 1), H(3, 2), lod01, 0x29a, false);
        p.form = 0;
        break;
    case 0x00e:
        T(common);
        M(H(2, 1), H(3, 2), lod01, 0x29a, false);
        M(H(2, 3), H(4, 0), lod0, 0x29b, true);
        F(H(3, 0), H(4, 1), H(1, 1), 0x29b);
        p.form = 0;
        break;
    case 0x010:
        T(common + lod01);
        M(H(2, 3), H(4, 0), lod0, 0x29b, false);
        p.form = 0;
        break;
    case 0x006: case 0x014: p.form = 3; break;
    default: p.form = 4; break;  // (tfrag B's 0x002)
    }
}

// The plan's GPU words: [0] steps | form << 8, [1] vertices, [2] triangles; per step 3 words (kind | serial << 8 | band << 16, a | b << 16,
// n); per vertex 2 words (its vertex info | strip position << 16 | counts << 18, its run | its triangle << 16 when it closes one)
constexpr uint32_t kMaxPlanVerts = 8192;
void build_plan(const std::vector<uint8_t>& img, uint32_t code, TfragPlan& p, TfragLevel& L) {
    p = TfragPlan{};
    build_steps(img, code, p, L.serial_steps);
    p.ok = build_emission(img, p) && p.verts.size() <= kMaxPlanVerts && p.runs.size() < 0x10000;
    if (!p.ok) {
        ++L.plan_fail;
        return;
    }
    ++L.plans;
    p.gpu_first = static_cast<uint32_t>(L.plan_words.size());
    std::vector<uint32_t>& w = L.plan_words;
    w.push_back(static_cast<uint32_t>(p.steps.size()) | static_cast<uint32_t>(p.form) << 8);
    w.push_back(static_cast<uint32_t>(p.verts.size()));
    w.push_back(p.ntris);
    for (const TfragStep& s : p.steps) {
        w.push_back(s.kind | (s.serial ? 0x100u : 0u) | static_cast<uint32_t>(s.band) << 16);
        w.push_back(s.a | static_cast<uint32_t>(s.b) << 16);
        w.push_back(s.n);
    }
    uint32_t tri = 0;
    for (const TfragPlanVertex& v : p.verts) {
        w.push_back(v.via | static_cast<uint32_t>(v.pos) << 16 | (v.counts ? 1u << 18 : 0u));
        w.push_back(v.run | (v.pos >= 2 ? tri++ : 0u) << 16);
    }
}

}  // namespace

// orig: (host) see mrp_tfrag_gpu.h
const TfragPlan* TfragEntryGpu::plan(int lod, uint32_t code, bool b) const {
    const TfragPlan* p = nullptr;
    if (b) p = lod == 2 ? &nearb : nullptr;
    else if (lod == 0 && (code == 0x006 || code == 0x00c)) p = &far6;
    else if (lod == 1 && code == 0x008) p = &mid8;
    else if (lod == 1 && code == 0x00a) p = &mida;
    else if (lod == 2 && code == 0x00e) p = &neare;
    else if (lod == 2 && code == 0x010) p = &near10;
    else if (lod == 2 && code == 0x014) p = &near14;
    return p != nullptr && p->ok ? p : nullptr;
}

// orig: (host) see mrp_tfrag_gpu.h. The entry table *(0x160f4c) (0x40 bytes each, *(0x160f50) of them: world_cull.cpp 0x294368's t8 /
// t9); an entry's data at *(entry + 0x10) (t3), its lit colours at data + *(u16)(entry + 0x1e) (the chain's colour REF, 0x29477c..),
// the near image's colour count (entry +0x26 >> 2) x 4

// orig: (none) see mrp_tfrag_gpu.h: the asset's entries, their images (derived from the asset's data: the VU1 memory the chain
// leaves, but for the texture prims' A+D, which the frame rewrites, the colours and the view, which the draw brings)
bool tfrag_level_build(TfragLevel& L, const World& w) {
    static uint64_t generations = 0;
    L = TfragLevel{};
    L.generation = ++generations;
    L.entries.resize(w.tfrags.size());
    for (size_t i = 0; i < w.tfrags.size(); ++i) {
        const TfragEntry& te = w.tfrags[i];
        TfragEntryGpu& e = L.entries[i];
        for (int l = 0; l < 3; ++l) {
            e.image[static_cast<size_t>(l)] = te.lods[static_cast<size_t>(l)].image;
            e.colour_addr[static_cast<size_t>(l)] = te.lods[static_cast<size_t>(l)].colour_addr;
            e.colour_count[static_cast<size_t>(l)] = te.lods[static_cast<size_t>(l)].colour_count;
        }
        e.colour_n = std::max<uint32_t>({e.colour_count[0], e.colour_count[1], e.colour_count[2]});
        const auto& im0 = e.image[0];
        const auto& im1 = e.image[1];
        const auto& im2 = e.image[2];
        build_plan(im0, 0x006, e.far6, L);
        build_plan(im1, 0x008, e.mid8, L);
        build_plan(im1, 0x00a, e.mida, L);
        build_plan(im2, 0x00e, e.neare, L);
        build_plan(im2, 0x010, e.near10, L);
        build_plan(im2, 0x014, e.near14, L);
        build_plan(im2, 0x002, e.nearb, L);
        for (int l = 0; l < 3; ++l) {
            const auto& im = e.image[static_cast<size_t>(l)];
            e.gpu_image[static_cast<size_t>(l)] = static_cast<uint32_t>(L.images.size());
            for (size_t q = 0; q + 16 <= im.size(); q += 16) {
                std::array<uint32_t, 4> v;
                std::memcpy(v.data(), im.data() + q, 16);
                L.images.push_back(v);
            }
        }
        e.ok = true;
    }
    L.ok = true;
    std::printf("[mrpw tfrag] level entries %u; plans %u (%u failed), steps run in order %u\n", static_cast<uint32_t>(L.entries.size()), L.plans, L.plan_fail,
                L.serial_steps);
    return true;
}

// ---- the CPU form of the GPU program ----------------------------------------------------------------------------------------

namespace {

// The program's memory as the GPU program keeps it: the image (image-relative qwords), the constants 0x290..0x29d.
struct Mem {
    std::vector<std::array<uint32_t, 4>> q;
    std::array<std::array<uint32_t, 4>, 14> k{};
    std::array<uint32_t, 4> zero{};
    std::array<uint32_t, 4>& at(uint32_t a) {
        if (a < q.size()) return q[a];
        zero = {};
        return zero;
    }
    float f(uint32_t a, int l) { return f_of(at(a)[static_cast<size_t>(l)]); }
    float kf(uint32_t c, int l) const { return f_of(k[c - 0x290][static_cast<size_t>(l)]); }
    uint32_t u16(uint32_t a, int l) { return at(a)[static_cast<size_t>(l)] & 0xffff; }
};
struct V4 {
    float v[4] = {};
};
V4 ld(Mem& m, uint32_t a) {
    V4 r;
    for (int l = 0; l < 4; ++l) r.v[l] = m.f(a, l);
    return r;
}
V4 itof0(Mem& m, uint32_t a) {
    V4 r;
    for (int l = 0; l < 4; ++l) r.v[l] = static_cast<float>(static_cast<int32_t>(m.at(a)[static_cast<size_t>(l)]));
    return r;
}
void st(Mem& m, uint32_t a, const V4& v) {
    for (int l = 0; l < 4; ++l) m.at(a)[static_cast<size_t>(l)] = u_of(v.v[l]);
}
V4 xform(Mem& m, const V4& p) {
    V4 o;
    for (int l = 0; l < 4; ++l) {
        float a = m.f(8, l);
        a = a + m.f(5, l) * p.v[0];
        a = a + m.f(6, l) * p.v[1];
        o.v[l] = a + m.f(7, l) * p.v[2];
    }
    return o;
}
float fmin_(float a, float b) { return b < a ? b : a; }  // (std::min(a, b))
float fmax_(float a, float b) { return a < b ? b : a; }  // (std::max(a, b))
int32_t ftoi(float v) {
    if (std::isnan(v)) return 0x7fffffff;
    if (!(v < 2147483648.0f)) return 0x7fffffff;
    if (!(v > -2147483648.0f)) return static_cast<int32_t>(0x80000000u);
    return static_cast<int32_t>(v);
}

void run_step(Mem& m, const TfragStep& s) {
    switch (s.kind) {
    case 0:  // T (micro 0x04f / 0x052)
        for (uint32_t k = 0; k < s.n; ++k) {
            const uint32_t a = s.a + 2 * k;
            const V4 p = xform(m, itof0(m, a));
            const V4 c = itof0(m, a + 1);
            st(m, a, p);
            st(m, a + 1, c);
        }
        break;
    case 1: case 2: {  // M / MS (micro 0x093 / 0x08a / 0x156 / 0x160)
        const float kx = m.kf(s.band, 0), ky = m.kf(s.band, 1), cx = m.kf(s.band + 2, 0), cy = m.kf(s.band + 2, 1), thr = m.kf(s.band, 3);
        const float mx = m.kf(0x291, 0), my = m.kf(0x291, 1);
        for (uint32_t k = 0; k < s.n; ++k) {
            const uint32_t via = s.a + k;
            const uint32_t rec = m.u16(via, 3);
            const uint32_t pvi = m.at(s.b + k / 4)[k % 4] & 0xffff;
            const uint32_t r1 = m.u16(pvi, 3), r2 = m.u16(via, 2);
            const V4 p = xform(m, itof0(m, rec));
            const V4 c = itof0(m, rec + 1);
            const V4 P1 = ld(m, r1), C1 = ld(m, r1 + 1), P2 = ld(m, r2), C2 = ld(m, r2 + 1);
            float fx = cx * 1.0f + kx * p.v[3], fy = cy * 1.0f + ky * p.v[3];
            fx = fmax_(fmin_(fx, mx), 0.0f);
            fy = fmax_(fmin_(fy, my), 0.0f);
            V4 po, co;
            for (int l = 0; l < 4; ++l) {
                const float S = P1.v[l] + P2.v[l], SC = C1.v[l] + C2.v[l];
                po.v[l] = S * fx + p.v[l] * fy;
                co.v[l] = SC * fx + c.v[l] * fy;
            }
            if (s.kind == 2 && (P1.v[3] - thr) < 0.0f && (P2.v[3] - thr) < 0.0f) {
                m.at(via) = m.at(pvi);
                continue;
            }
            st(m, rec, po);
            st(m, rec + 1, co);
        }
        break;
    }
    default: {  // F (micro 0x278 / 0x27d)
        const float thr = m.kf(s.band, 3);
        for (uint32_t j = 0; j < s.n; ++j) {
            const uint32_t la = s.a + j;
            const uint32_t vi = m.at(s.b + j / 4)[j % 4] & 0xffff;
            const uint32_t ra = m.u16(la, 2), rb2 = m.u16(vi, 3);
            if ((m.f(ra, 3) - thr) < 0.0f && (m.f(rb2, 3) - thr) < 0.0f) m.at(la) = m.at(vi);
        }
        break;
    }
    }
}

}  // namespace

// orig: (host) see mrp_tfrag_gpu.h (the steps in their order; the emission per sent vertex as world_mrp.cpp tf_emit)
bool tfrag_exec_cpu(const TfragEntryGpu& e, const TfragPlan& p, int lod, const uint32_t* colours, const float view[16], const uint32_t consts[4 * 14],
                    std::vector<TfragCpuVertex>& out, std::vector<uint8_t>* adc_out) {
    out.clear();
    const std::vector<uint8_t>& img = e.image[static_cast<size_t>(lod)];
    Mem m;
    m.q.resize(img.size() / 16);
    std::memcpy(m.q.data(), img.data(), m.q.size() * 16);
    for (uint32_t r = 0; r < 4; ++r)
        for (int l = 0; l < 4; ++l) m.at(5 + r)[static_cast<size_t>(l)] = u_of(view[4 * r + static_cast<uint32_t>(l)]);
    for (uint32_t c = 0; c < 14; ++c)
        for (int l = 0; l < 4; ++l) m.k[c][static_cast<size_t>(l)] = consts[4 * c + static_cast<uint32_t>(l)];
    const uint32_t ca = e.colour_addr[static_cast<size_t>(lod)], cn = e.colour_count[static_cast<size_t>(lod)];
    for (uint32_t k = 0; k < cn; ++k) {
        const uint32_t w = colours != nullptr ? colours[k] : 0;
        m.at(ca + 2 * k) = {w & 0xff, (w >> 8) & 0xff, (w >> 16) & 0xff, w >> 24};
    }
    for (const TfragStep& s : p.steps) run_step(m, s);
    // the emission (tf_emit)
    const uint32_t tex = m.u16(4, 3);
    int form = p.form;
    const bool bform = form == 4;
    if (bform) form = 3;
    const float stoff = (form == 1 || bform) ? m.f(tex + 1, 3) : m.kf(0x291, 2);
    float c0[4], c4[4], c5[4], c6[4];
    for (int l = 0; l < 4; ++l) {
        c0[l] = m.kf(0x290, l);
        c4[l] = m.kf(0x298, l);
        c5[l] = m.kf(0x295, l);
        c6[l] = m.kf(0x296, l);
    }
    const size_t nv = p.verts.size();
    std::vector<V4> P(nv);
    std::vector<uint8_t> f6(nv, 0);
    for (size_t j = 0; j < nv; ++j) {  // phase 1: the positions and the guard band's flags
        const uint32_t rec = m.u16(p.verts[j].via, 3);
        P[j] = form <= 1 ? ld(m, rec) : xform(m, itof0(m, rec));
        if (form == 1 || form == 3) {
            V4 g;
            for (int l = 0; l < 4; ++l) g.v[l] = P[j].v[l] * c6[l];
            const float w = std::fabs(g.v[3]);
            uint8_t f = 0;
            if (g.v[0] > w) f |= 1;
            if (g.v[0] < -w) f |= 2;
            if (g.v[1] > w) f |= 4;
            if (g.v[1] < -w) f |= 8;
            if (g.v[2] > w) f |= 16;
            if (g.v[2] < -w) f |= 32;
            f6[j] = f;
        }
    }
    if (adc_out != nullptr) adc_out->assign(nv, 0);
    out.resize(nv);
    for (size_t j = 0; j < nv; ++j) {  // phase 2: the vertex
        const TfragPlanVertex& pv = p.verts[j];
        const uint32_t via = pv.via, rec = m.u16(via, 3);
        V4 Pj = P[j];
        TfragCpuVertex& o = out[j];
        o.hp = {Pj.v[0], Pj.v[1], Pj.v[2], Pj.v[3]};
        float stq[3] = {m.f(via, 0) - stoff, m.f(via, 1) - stoff, (1.0f + stoff) - stoff};
        bool adc = false;
        if ((form == 1 || form == 3) && !bform) {
            uint32_t h = pv.counts ? f6[j] : 0;
            if (pv.pos >= 1 && p.verts[j - 1].counts) h |= f6[j - 1];
            if (pv.pos >= 2 && p.verts[j - 2].counts) h |= f6[j - 2];
            adc = h != 0;
        }
        const float q = c0[0] / Pj.v[3];
        for (int l = 0; l < 3; ++l) {
            Pj.v[l] = Pj.v[l] * q;
            stq[l] = stq[l] * q;
        }
        for (int l = 0; l < 4; ++l) Pj.v[l] = Pj.v[l] + c5[l];
        if (form == 3) {
            Pj.v[3] = fmin_(Pj.v[3], c0[2]);
            Pj.v[3] = fmax_(Pj.v[3], c0[1]);
        } else {
            Pj.v[3] = fmax_(Pj.v[3], c0[1]);
            Pj.v[3] = fmin_(Pj.v[3], c0[2]);
        }
        if (adc) Pj.v[3] = Pj.v[3] + c0[3];
        if (adc_out != nullptr) (*adc_out)[j] = adc ? 1 : 0;
        o.stq = {u_of(stq[0]), u_of(stq[1]), u_of(stq[2]), 0};
        if (form <= 1) {
            const V4 C = ld(m, rec + 1);
            for (int l = 0; l < 4; ++l) o.rgba[static_cast<size_t>(l)] = static_cast<uint32_t>(ftoi(C.v[l] * c4[l]));
        } else {
            o.rgba = m.at(rec + 1);
        }
        for (int l = 0; l < 4; ++l) o.xyzf[static_cast<size_t>(l)] = static_cast<uint32_t>(ftoi(Pj.v[l] * 16.0f));
    }
    return true;
}

// orig: (host) see mrp_tfrag_gpu.h
uint32_t tfrag_selfcheck(const TfragEntryGpu& e, const TfragPlan& p, int lod, uint32_t code, bool b, const uint32_t* colours, const float view[16],
                         const uint32_t consts[4 * 14], uint64_t& compared, const uint8_t* vu_mem, uint32_t base) {
    std::vector<TfragCpuVertex> mine;
    tfrag_exec_cpu(e, p, lod, colours, view, consts, mine);
    std::vector<uint8_t> mem(0x4000, 0);
    const std::vector<uint8_t>& img = e.image[static_cast<size_t>(lod)];
    std::memcpy(mem.data(), img.data(), std::min<size_t>(img.size(), 0x290 * 16));
    std::memcpy(mem.data() + 5 * 16, view, 64);
    std::memcpy(mem.data() + 0x290 * 16, consts, 14 * 16);
    const uint32_t ca = e.colour_addr[static_cast<size_t>(lod)], cn = e.colour_count[static_cast<size_t>(lod)];
    for (uint32_t k = 0; k < cn; ++k) {
        const uint32_t w = colours != nullptr ? colours[k] : 0;
        const uint32_t q[4] = {w & 0xff, (w >> 8) & 0xff, (w >> 16) & 0xff, w >> 24};
        std::memcpy(mem.data() + 16 * (ca + 2 * k), q, 16);
    }
    if (vu_mem == nullptr) base = 0;
    else std::memcpy(mem.data(), vu_mem, 0x4000);
    std::vector<Kicked> ks;
    if (b) tfrag_b_kick(mem.data(), base, ks, true);
    else tfrag_kick(mem.data(), base, code, ks, true);
    uint32_t bad = 0;
    size_t j = 0;
    for (const Kicked& k : ks)
        for (size_t i = 0; i < k.q.size(); ++i) {
            if (k.part[i] != 4) continue;
            ++compared;
            if (j >= mine.size() || i < 2) {
                ++bad;
                ++j;
                continue;
            }
            const TfragCpuVertex& v = mine[j++];
            const bool same = k.q[i] == v.xyzf && k.q[i - 1] == v.rgba && k.q[i - 2][0] == v.stq[0] && k.q[i - 2][1] == v.stq[1] && k.q[i - 2][2] == v.stq[2] &&
                              (k.hp.empty() || std::memcmp(k.hp[i].data(), v.hp.data(), 16) == 0);
            if (!same) {
                ++bad;
                static int shown = 0;
                if (shown++ < 12)
                    std::printf("[mrpw tfrag] selfcheck code %x lod %d vertex %zu: xyzf %08x %08x %08x %08x / %08x %08x %08x %08x rgba %x %x %x %x / %x %x %x %x stq %08x %08x %08x / %08x %08x %08x\n",
                                code, lod, j - 1, k.q[i][0], k.q[i][1], k.q[i][2], k.q[i][3], v.xyzf[0], v.xyzf[1], v.xyzf[2], v.xyzf[3], k.q[i - 1][0], k.q[i - 1][1], k.q[i - 1][2],
                                k.q[i - 1][3], v.rgba[0], v.rgba[1], v.rgba[2], v.rgba[3], k.q[i - 2][0], k.q[i - 2][1], k.q[i - 2][2], v.stq[0], v.stq[1], v.stq[2]);
            }
        }
    if (j != mine.size()) bad += 1;
    return bad;
}


// ---- the GPU program --------------------------------------------------------------------------------------------------------

// orig: (none) see mrp_tfrag_gpu.h
bool tfrag_gpu_enabled() {
    static const bool on = [] {
        const char* e = std::getenv("RAC3_MRPW_TFRAG_GPU");
        return e == nullptr || std::atoi(e) != 0;
    }();
    return on;
}

namespace {

// The compute program: one workgroup per draw; the image in shared memory, the steps in their order (each step's iterations spread
// over the workgroup unless the plan says they depend on each other), the emission in two phases (the positions and the guard band's
// flags; then each vertex with its ADC, its triangle). Every float operation is the CPU reference's (world_mrp.cpp tf_transform /
// tf_morph / tf_fix / tf_emit), in its order, with the float rules the game's thread runs it with (ADR 0011: add / sub / mul / the
// division toward zero, denormals flushed: the GPU's nearest results corrected by error-free transforms), the world point in double
// toward zero as the renderer's GsFront::vertex makes it on that thread.
const char* kCs = R"(#version 460 core
layout(local_size_x = 64) in;
struct Draw { uint image, nq, plan, colour, col_addr, col_count, view, consts, vbase, ibase, rbase, flags, wview, p1, p2, p3; };
layout(std430, binding = 0) readonly buffer Draws { Draw draws[]; };
layout(std430, binding = 1) readonly buffer Images { uvec4 images[]; };
layout(std430, binding = 2) readonly buffer Plans { uint plans[]; };
layout(std430, binding = 3) readonly buffer Cols { uint cols[]; };
layout(std430, binding = 4) readonly buffer Views { double views[]; };
layout(std430, binding = 5) readonly buffer VuViews { float vuviews[]; };
layout(std430, binding = 6) readonly buffer Consts { uvec4 consts[]; };
layout(std430, binding = 7) readonly buffer Runs { uvec4 runs[]; };
struct V { float wp0, wp1, wp2, wp3, vu0, vu1, vu2, vu3, s, t, q, lodq; uint rgba; float fog; uint word, layer, st0, st1; };
layout(std430, binding = 8) writeonly buffer OutV { V outv[]; };
layout(std430, binding = 9) writeonly buffer OutI { uint outi[]; };

shared uvec4 vu[0x148];
shared uvec4 kc[14];
shared uint fl[2048];  // the guard band's flags, a byte per sent vertex (8192 at most)

// ---- the EE / VU float rules (ADR 0011): every add / sub / mul rounded toward zero, denormals flushed (operands and results). The GPU
// rounds to nearest: a sum's exact error is found by an error-free transform (two-sum) and the result stepped one ulp toward zero when the
// nearest one lies beyond the exact value; products and quotients are decided in integers.
float ftz(float x) {
    uint u = floatBitsToUint(x);
    return (u & 0x7f800000u) == 0u ? uintBitsToFloat(u & 0x80000000u) : x;
}
// `s` the nearest result, `e` the exact value less it: toward zero
float chop(float s, float e) {
    if (e == 0.0 || s == 0.0 || isinf(s) || isnan(s)) return ftz(s);
    if ((e < 0.0) != (s < 0.0)) s = uintBitsToFloat(floatBitsToUint(s) - 1u);
    return ftz(s);
}
float addz(float a, float b) {
    precise float x = ftz(a);
    precise float y = ftz(b);
    precise float s = x + y;
    precise float bb = s - x;
    precise float e = (x - (s - bb)) + (y - bb);
    return chop(s, e);
}
float subz(float a, float b) { return addz(a, -b); }
// (the product toward zero from the mantissas' exact 48 bits, not from an fma's residual: GLSL's fma need not be fused, and RADV's is
// not under `precise` - half the products came out a unit off on the Radeon 890M, none on NVIDIA; the integers are the same everywhere)
float mulz(float a, float b) {
    uint ua = floatBitsToUint(a), ub = floatBitsToUint(b), sg = (ua ^ ub) & 0x80000000u;
    int ea = int((ua >> 23) & 0xffu), eb = int((ub >> 23) & 0xffu);
    if (ea == 255 || eb == 255) return a * b;
    if (ea == 0 || eb == 0) return uintBitsToFloat(sg);
    uint hi, lo, m;
    umulExtended((ua & 0x7fffffu) | 0x800000u, (ub & 0x7fffffu) | 0x800000u, hi, lo);
    int e = ea + eb - 127;
    if ((hi & 0x8000u) != 0u) {  // (the product in [2, 4): bit 47)
        m = (hi << 8) | (lo >> 24);
        ++e;
    } else {
        m = (hi << 9) | (lo >> 23);
    }
    if (e >= 255) return uintBitsToFloat(sg | 0x7f7fffffu);
    if (e <= 0) return uintBitsToFloat(sg);
    return uintBitsToFloat(sg | (uint(e) << 23) | (m & 0x7fffffu));
}
// q d <= n, exactly (normal positive floats, q within a few units of n / d)
bool prod_le(float q, float d, float n) {
    uint uq = floatBitsToUint(q), ud = floatBitsToUint(d), un = floatBitsToUint(n);
    uint hi, lo;
    umulExtended((uq & 0x7fffffu) | 0x800000u, (ud & 0x7fffffu) | 0x800000u, hi, lo);
    int k = int(un >> 23) - int(uq >> 23) - int(ud >> 23) + 150;  // (n's mantissa x 2^k against the product: 22 .. 25)
    uint mn = (un & 0x7fffffu) | 0x800000u;
    uint nhi = mn >> (32 - k), nlo = mn << k;
    return hi < nhi || (hi == nhi && lo <= nlo);
}
vec4 add4(vec4 a, vec4 b) { return vec4(addz(a.x, b.x), addz(a.y, b.y), addz(a.z, b.z), addz(a.w, b.w)); }
vec4 mul4(vec4 a, vec4 b) { return vec4(mulz(a.x, b.x), mulz(a.y, b.y), mulz(a.z, b.z), mulz(a.w, b.w)); }
vec4 mul4s(vec4 a, float b) { return vec4(mulz(a.x, b), mulz(a.y, b), mulz(a.z, b), mulz(a.w, b)); }
// a / b toward zero (the CPU reference's `/` on the toward-zero thread: the VU's DIV rule there): the largest q with q |b| <= |a|, from the
// device's quotient (a few units off at most), decided exactly
float divz(float a, float b) {
    a = ftz(a);
    b = ftz(b);
    precise float q0 = a / b;
    if (isinf(q0) || isnan(q0) || q0 == 0.0 || isinf(b)) return ftz(q0);
    uint sg = (floatBitsToUint(a) ^ floatBitsToUint(b)) & 0x80000000u;
    float n = abs(a), d = abs(b), q = abs(q0);
    if (q < 1.17549435e-38) return uintBitsToFloat(sg);
    for (int i = 0; i < 4 && !prod_le(q, d, n); ++i) q = uintBitsToFloat(floatBitsToUint(q) - 1u);
    for (int i = 0; i < 4; ++i) {
        float q1 = uintBitsToFloat(floatBitsToUint(q) + 1u);
        if (isinf(q1) || !prod_le(q1, d, n)) break;
        q = q1;
    }
    return ftz(uintBitsToFloat(floatBitsToUint(q) | sg));
}
// the doubles of the renderer's world point (host code on the same thread: toward zero too)
double dstep(double s) {
    uvec2 u = unpackDouble2x32(s);
    if (u.x == 0u) { u.x = 0xffffffffu; u.y -= 1u; } else u.x -= 1u;
    return packDouble2x32(u);
}
double dchop(double s, double e) {
    if (e == 0.0LF || s == 0.0LF) return s;
    if ((e < 0.0LF) != (s < 0.0LF)) s = dstep(s);
    return s;
}
double daddz(double a, double b) {
    precise double s = a + b;
    precise double bb = s - a;
    precise double e = (a - (s - bb)) + (b - bb);
    return dchop(s, e);
}
// (the mantissas' exact 106 bits: as mulz)
double dmulz(double a, double b) {
    uvec2 x = unpackDouble2x32(a), y = unpackDouble2x32(b);
    uint sg = (x.y ^ y.y) & 0x80000000u;
    int ea = int((x.y >> 20) & 0x7ffu), eb = int((y.y >> 20) & 0x7ffu);
    if (ea == 0x7ff || eb == 0x7ff) return a * b;
    if (ea == 0 || eb == 0) return packDouble2x32(uvec2(0u, sg));
    uint xh = (x.y & 0xfffffu) | 0x100000u, yh = (y.y & 0xfffffu) | 0x100000u;
    uint h0, l0, h1, l1, h2, l2, h3, l3, c;
    umulExtended(x.x, y.x, h0, l0);
    umulExtended(xh, y.x, h1, l1);
    umulExtended(x.x, yh, h2, l2);
    umulExtended(xh, yh, h3, l3);
    uint m = uaddCarry(h0, l1, c); h1 += c;
    m = uaddCarry(m, l2, c); h2 += c;
    uint r = uaddCarry(l3, h1, c); h3 += c;
    r = uaddCarry(r, h2, c); h3 += c;   // (the product: h3 r m l0, 106 bits, the first 104 or 105)
    int e = ea + eb - 1023;
    if ((h3 & 0x200u) != 0u) ++e; else { h3 = (h3 << 1) | (r >> 31); r = (r << 1) | (m >> 31); m <<= 1; }
    if (e >= 0x7ff) return packDouble2x32(uvec2(0xffffffffu, sg | 0x7fefffffu));
    if (e <= 0) return packDouble2x32(uvec2(0u, sg));
    uint hi = (h3 << 11) | (r >> 21), lo = (r << 11) | (m >> 21);
    return packDouble2x32(uvec2(lo, sg | (uint(e) << 20) | (hi & 0xfffffu)));
}
// a double narrowed to a float toward zero (then flushed)
float d2fz(double d) {  // (by the bits: the mantissa's top 23 bits kept)
    uvec2 u = unpackDouble2x32(d);
    uint sign = u.y & 0x80000000u;
    int e = int((u.y >> 20) & 0x7ffu) - 1023 + 127;
    if (e <= 0) return uintBitsToFloat(sign);
    if (e >= 255) return uintBitsToFloat(sign | 0x7f7fffffu);
    return uintBitsToFloat(sign | uint(e) << 23 | (u.y & 0xfffffu) << 3 | u.x >> 29);
}

uvec4 at(uint a) { return a < 0x148u ? vu[a] : uvec4(0u); }
float fa(uint a, uint l) { return uintBitsToFloat(at(a)[l]); }
float kf(uint c, uint l) { return uintBitsToFloat(kc[c - 0x290u][l]); }
uint u16(uint a, uint l) { return at(a)[l] & 0xffffu; }
vec4 ld(uint a) { return uintBitsToFloat(at(a)); }
vec4 itof0(uint a) { return vec4(ivec4(at(a))); }  // (the records' s16 and the colours' bytes: exact)
void st(uint a, vec4 v) { if (a < 0x148u) vu[a] = floatBitsToUint(v); }
// p = T + R0 x + R1 y + R2 z (the FMAC chain's order), the view at 5..8
vec4 xform(vec4 p) {
    vec4 a = ld(8u);
    a = add4(a, mul4s(ld(5u), p.x));
    a = add4(a, mul4s(ld(6u), p.y));
    return add4(a, mul4s(ld(7u), p.z));
}
float fmin_(float a, float b) { return b < a ? b : a; }
float fmax_(float a, float b) { return a < b ? b : a; }
int ftoi(float v) {
    if (isnan(v)) return 0x7fffffff;
    if (!(v < 2147483648.0)) return 0x7fffffff;
    if (!(v > -2147483648.0)) return int(0x80000000u);
    return int(v);
}

void step_iter(uint kind, uint band, uint a, uint b, uint k) {
    if (kind == 0u) {  // T (micro 0x04f / 0x052): the record through the view at 5..8, its colour ITOF0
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
        float fx = addz(mulz(cx, 1.0), mulz(kx, p.w));
        float fy = addz(mulz(cy, 1.0), mulz(ky, p.w));
        fx = fmax_(fmin_(fx, mx), 0.0);
        fy = fmax_(fmin_(fy, my), 0.0);
        vec4 S = add4(P1, P2);
        vec4 SC = add4(C1, C2);
        vec4 po = add4(mul4s(S, fx), mul4s(p, fy));
        vec4 co = add4(mul4s(SC, fx), mul4s(c, fy));
        float d1 = subz(P1.w, thr);
        float d2 = subz(P2.w, thr);
        if (kind == 2u && d1 < 0.0 && d2 < 0.0) {
            vu[via] = at(pvi);
            return;
        }
        st(rec, po);
        st(rec + 1u, co);
    } else {  // F (micro 0x278 / 0x27d): the list entry takes the second index's vertex info when both records are past the threshold
        float thr = kf(band, 3u);
        uint la = a + k;
        uint vi = at(b + k / 4u)[k % 4u] & 0xffffu;
        uint ra = u16(la, 2u), rb = u16(vi, 3u);
        float d1 = subz(fa(ra, 3u), thr);
        float d2 = subz(fa(rb, 3u), thr);
        if (d1 < 0.0 && d2 < 0.0) vu[la] = at(vi);
    }
}

void main() {
    Draw d = draws[gl_WorkGroupID.x];
    uint tid = gl_LocalInvocationID.x;
    for (uint q = tid; q < 0x148u; q += 64u) vu[q] = q < d.nq ? images[d.image + q] : uvec4(0u);
    if (tid < 14u) kc[tid] = consts[d.consts * 14u + tid];
    for (uint j = tid; j < 2048u; j += 64u) fl[j] = 0u;
    barrier();
    if (tid < 16u) vu[5u + tid / 4u][tid % 4u] = floatBitsToUint(vuviews[d.view * 16u + tid]);
    barrier();
    for (uint k = tid; k < min(d.col_count, 0x148u); k += 64u) {
        uint w = d.colour != 0xffffffffu ? cols[d.colour + k] : 0u;
        if (d.col_addr + 2u * k < 0x148u) vu[d.col_addr + 2u * k] = uvec4(w & 0xffu, (w >> 8) & 0xffu, (w >> 16) & 0xffu, w >> 24);
    }
    barrier();
    uint P = d.plan;
    uint hdr = plans[P];
    uint nsteps = min(hdr & 0xffu, 4u);  // (the loops' bounds clamped - the CPU refuses such a plan before)
    int form = int((hdr >> 8) & 7u);
    uint nv = min(plans[P + 1u], 8192u);
    uint sp = P + 3u;
    for (uint si = 0u; si < nsteps; ++si) {
        uint w0 = plans[sp], w1 = plans[sp + 1u], n = min(plans[sp + 2u], 1312u);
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
    uint vp = sp;  // the vertices' words
    bool bform = form == 4;
    if (bform) form = 3;
    // (a caster draw of the modern lighting, flags bit 31, keeps every triangle: the guard band's ADC drops the ones off the
    // view, which still cast)
    bool guard = (form == 1 || form == 3) && (d.flags & 0x80000000u) == 0u;
    uint tex = u16(4u, 3u);
    float stoff = (form == 1 || bform) ? fa(tex + 1u, 3u) : kf(0x291u, 2u);
    vec4 c0 = uintBitsToFloat(kc[0]), c4 = uintBitsToFloat(kc[8]), c5 = uintBitsToFloat(kc[5]), c6 = uintBitsToFloat(kc[6]);
    if (guard) {  // phase 1: the guard band's flags (0x382 / 0x652: CLIPW of P x C6 against its w)
        for (uint j = tid; j < nv; j += 64u) {
            uint rec = u16(plans[vp + 2u * j] & 0xffffu, 3u);
            vec4 Pj = form <= 1 ? ld(rec) : xform(itof0(rec));
            vec4 g = mul4(Pj, c6);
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
    for (uint j = tid; j < nv; j += 64u) {  // phase 2: the vertices (0x45d / 0x382 / 0x51d / 0x652, strip change 0x332 / 0x5fd): Q = C0.x / P.w, STQ, F, RGBA, ADC
        uint v0 = plans[vp + 2u * j], v1 = plans[vp + 2u * j + 1u];
        uint via = v0 & 0xffffu, pos = (v0 >> 16) & 3u;
        uint rec = u16(via, 3u);
        vec4 Pj = form <= 1 ? ld(rec) : xform(itof0(rec));
        vec4 hp = Pj;
        float s0 = subz(fa(via, 0u), stoff);
        float t0 = subz(fa(via, 1u), stoff);
        float q0 = subz(addz(1.0, stoff), stoff);
        bool adc = false;
        if (guard && !bform) {
            uint h = 0u;
            if ((v0 & (1u << 18)) != 0u) h |= (fl[j >> 2] >> (8u * (j & 3u))) & 0xffu;
            if (pos >= 1u && (plans[vp + 2u * (j - 1u)] & (1u << 18)) != 0u) h |= (fl[(j - 1u) >> 2] >> (8u * ((j - 1u) & 3u))) & 0xffu;
            if (pos >= 2u && (plans[vp + 2u * (j - 2u)] & (1u << 18)) != 0u) h |= (fl[(j - 2u) >> 2] >> (8u * ((j - 2u) & 3u))) & 0xffu;
            adc = h != 0u;
        }
        float q = divz(c0.x, Pj.w);
        float qq = mulz(q0, q);
        float ss = mulz(s0, q);
        float tt = mulz(t0, q);
        float fw = addz(Pj.w, c5.w);
        if (form == 3) { fw = fmin_(fw, c0.z); fw = fmax_(fw, c0.y); }
        else { fw = fmax_(fw, c0.y); fw = fmin_(fw, c0.z); }
        if (adc) fw = addz(fw, c0.w);
        uvec4 rgba;
        if (form <= 1) {
            vec4 C = mul4(ld(rec + 1u), c4);
            rgba = uvec4(ftoi(C.x), ftoi(C.y), ftoi(C.z), ftoi(C.w));
        } else {
            rgba = at(rec + 1u);
        }
        uint xyzf3 = uint(ftoi(mulz(fw, 16.0)));
        // the vertex as the program kicks it (projection 1, the GS's frame: mrp_world_renderer.cpp makes the replica's vertex of
        // it): XYZF2's words (P.xyz Q + C5, x 16, FTOI; F above), STQ, RGBA
        uint X = uint(ftoi(mulz(addz(mulz(Pj.x, q), c5.x), 16.0)));
        uint Y = uint(ftoi(mulz(addz(mulz(Pj.y, q), c5.y), 16.0)));
        uint Z = uint(ftoi(mulz(addz(mulz(Pj.z, q), c5.z), 16.0)));
        V o;
        o.wp0 = hp.x; o.wp1 = hp.y; o.wp2 = hp.z; o.wp3 = hp.w;
        o.vu0 = uintBitsToFloat(X); o.vu1 = uintBitsToFloat(Y); o.vu2 = uintBitsToFloat(Z); o.vu3 = uintBitsToFloat(xyzf3);
        o.s = ss; o.t = tt; o.q = qq;
        o.lodq = qq;
        o.rgba = (rgba.x & 0xffu) | (rgba.y & 0xffu) << 8 | (rgba.z & 0xffu) << 16 | (rgba.w & 0xffu) << 24;
        o.fog = float((xyzf3 >> 4) & 0xffu);
        uvec4 run = runs[d.rbase + (v1 & 0xffffu)];
        o.word = run.x; o.layer = run.y; o.st0 = run.z; o.st1 = run.w;
        outv[d.vbase + j] = o;
        if (pos >= 2u) {
            uint t = d.ibase + 3u * (v1 >> 16);
            uint c = d.vbase + j;
            if (adc) { outi[t] = c; outi[t + 1u] = c; outi[t + 2u] = c; }
            else { outi[t] = c - 2u; outi[t + 1u] = c - 1u; outi[t + 2u] = c; }
        }
    }
}
)";

using PfnDispatchCompute = void(APIENTRYP)(GLuint, GLuint, GLuint);
using PfnMemoryBarrier = void(APIENTRYP)(GLbitfield);
PfnDispatchCompute p_dispatch = nullptr;
PfnMemoryBarrier p_barrier = nullptr;
constexpr GLenum kSsbo = 0x90D2, kComputeShader = 0x91B9;
constexpr GLbitfield kVertexAttribBarrier = 0x1, kElementBarrier = 0x2, kBufferUpdateBarrier = 0x200, kShaderStorageBarrier = 0x2000;

struct Gpu {
    bool tried = false, ok = false;
    GLuint prog = 0;
    GLuint buf[10] = {};  // draws, images, plans, colours, views, vu views, constants, runs, out vertices, out indices
    size_t cap[10] = {};
    uint64_t level_gen = 0;
    // what the static buffers hold, for the dispatch's validation: the images' qwords, the plans' words (a copy), each plan's first
    // word -> its runs
    size_t image_q = 0;
    std::vector<uint32_t> plan_words;
    std::unordered_map<uint32_t, uint32_t> plan_runs;
    uint64_t refused = 0;
} g_gpu;

// (M23) the Vulkan form (vk::is_active): the same program (tools/gen_vk_shaders_world.py: kCs in Vulkan's form), its ten storage
// buffers - the level's images and plans in buffers of their own, the frame's inputs in the frame's ring, the vertices and the
// triangles in device buffers the world renderer draws from (kept at the largest size seen)
struct GpuVk {
    VkShaderModule cs = VK_NULL_HANDLE;
    VkDescriptorSetLayout set = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipe = VK_NULL_HANDLE;
    vk::GpuBuffer images, plans, verts, idx;
} g_vk;
void vk_tfrag_shutdown() {
    const VkDevice d = vk::device();
    if (g_vk.pipe != VK_NULL_HANDLE) vkDestroyPipeline(d, g_vk.pipe, nullptr);
    if (g_vk.layout != VK_NULL_HANDLE) vkDestroyPipelineLayout(d, g_vk.layout, nullptr);
    if (g_vk.set != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(d, g_vk.set, nullptr);
    if (g_vk.cs != VK_NULL_HANDLE) vkDestroyShaderModule(d, g_vk.cs, nullptr);
    for (vk::GpuBuffer* b : {&g_vk.images, &g_vk.plans, &g_vk.verts, &g_vk.idx}) vk::destroy_buffer_now(*b);
    g_vk = GpuVk{};
    g_gpu = Gpu{};
}
bool vk_tfrag_init() {
    if (!vk::has_float64()) {
        std::fprintf(stderr, "[mrpw tfrag] the device has no shaderFloat64: no compute program (Vulkan)\n");
        return false;
    }
    const VkDevice d = vk::device();
    g_vk.cs = vk::create_shader_module(vk::shaders::kMrpwTfragCs, sizeof(vk::shaders::kMrpwTfragCs));
    VkDescriptorSetLayoutBinding b[10]{};
    for (uint32_t i = 0; i < 10; ++i) b[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo sci{};
    sci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    sci.bindingCount = 10;
    sci.pBindings = b;
    vkCreateDescriptorSetLayout(d, &sci, nullptr, &g_vk.set);
    VkPipelineLayoutCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pci.setLayoutCount = 1;
    pci.pSetLayouts = &g_vk.set;
    vkCreatePipelineLayout(d, &pci, nullptr, &g_vk.layout);
    g_vk.pipe = vk::create_compute_pipeline(g_vk.layout, g_vk.cs);
    if (g_vk.cs == VK_NULL_HANDLE || g_vk.pipe == VK_NULL_HANDLE) {
        std::fprintf(stderr, "[mrpw tfrag] compute pipeline (Vulkan) not made\n");
        return false;
    }
    vk::register_shutdown_callback(vk_tfrag_shutdown);
    return true;
}
// a device buffer of `bytes` at least (grown: made again, the old one freed once the frames using it are done)
void vk_grow(vk::GpuBuffer& b, size_t bytes, VkBufferUsageFlags usage) {
    bytes = std::max<size_t>(bytes, 256);
    if (b.buffer != VK_NULL_HANDLE && b.size >= bytes) return;
    vk::destroy_buffer(b);
    vk::create_buffer(std::max<size_t>(bytes, static_cast<size_t>(b.size) * 3 / 2), usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, b);
}
void vk_static(vk::GpuBuffer& b, const void* data, size_t bytes) {
    static const uint32_t zero[4] = {};
    if (bytes == 0) data = zero, bytes = sizeof zero;
    vk::upload_buffer(b, data, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
}
void vk_global_barrier(VkPipelineStageFlags src, VkAccessFlags sa, VkPipelineStageFlags dst, VkAccessFlags da) {
    VkMemoryBarrier mb{};
    mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    mb.srcAccessMask = sa;
    mb.dstAccessMask = da;
    vkCmdPipelineBarrier(vk::cmd(), src, dst, 0, 1, &mb, 0, nullptr, 0, nullptr);
    prof::count(prof::kCntBarrier);  // (M41)
}

// the bounds the program's loops run to (a plan holds at most 3 steps, kMaxPlanVerts vertices; a step's count is one of the image's)
constexpr uint32_t kMaxSteps = 4, kMaxStepN = 4 * 0x148, kImageQ = 0x148;

// orig: (none) a draw the compute program must not run (its words out of the buffers' bounds): why, nullptr none
const char* draw_refused(const TfragGpuDraw& d, const TfragGpuFrame& f) {
    const std::vector<uint32_t>& w = g_gpu.plan_words;
    if (d.nq == 0 || d.image > g_gpu.image_q || d.nq > g_gpu.image_q - d.image) return "image";
    const auto pr = g_gpu.plan_runs.find(d.plan);
    if (pr == g_gpu.plan_runs.end()) return "plan (not a plan's first word)";
    const size_t P = d.plan;
    if (P + 3 > w.size()) return "plan header";
    const uint32_t nsteps = w[P] & 0xff, form = (w[P] >> 8) & 0xff, nv = w[P + 1], ntri = w[P + 2];
    if (nsteps > kMaxSteps || form > 4 || nv > kMaxPlanVerts || ntri > nv) return "plan counts";
    if (P + 3 + 3 * static_cast<size_t>(nsteps) + 2 * static_cast<size_t>(nv) > w.size()) return "plan size";
    for (uint32_t s = 0; s < nsteps; ++s)
        if ((w[P + 3 + 3 * s] & 0xff) > 3 || w[P + 3 + 3 * s + 2] > kMaxStepN) return "plan step";
    if (d.vbase > f.nverts || nv > f.nverts - d.vbase) return "vertex slots";
    if (d.ibase > f.nidx || 3 * ntri > f.nidx - d.ibase) return "triangle slots";
    if ((static_cast<size_t>(d.view) + 1) * 16 > f.vu_views.size()) return "VU view";
    if ((static_cast<size_t>(d.consts) + 1) * 56 > f.consts.size()) return "constants";
    if (d.col_count > kImageQ || (d.colour != 0xffffffffu && static_cast<size_t>(d.colour) + d.col_count > f.colours.size())) return "colours";
    if (static_cast<size_t>(d.rbase) + pr->second > f.runs.size() / 4) return "runs";
    return nullptr;
}

// (a frame's buffer is specified anew each frame - the previous frame's storage orphaned, so that writing it never waits for the GPU
// still reading the previous one; its size kept at the largest seen)
void upload(int i, const void* data, size_t bytes, GLenum usage) {
    glBindBuffer(kSsbo, g_gpu.buf[i]);
    const size_t want = std::max<size_t>(bytes, 16);
    g_gpu.cap[i] = usage == GL_STATIC_DRAW ? want : std::max(g_gpu.cap[i], want);
    glBufferData(kSsbo, static_cast<GLsizeiptr>(g_gpu.cap[i]), nullptr, usage);
    if (bytes > 0 && data != nullptr) glBufferSubData(kSsbo, 0, static_cast<GLsizeiptr>(bytes), data);
}

}  // namespace

// orig: (none) see mrp_tfrag_gpu.h
bool tfrag_gpu_init() {
    if (g_gpu.tried) return g_gpu.ok;
    g_gpu.tried = true;
    if (vk::is_active()) {  // (M23)
        g_gpu.ok = vk_tfrag_init();
        return g_gpu.ok;
    }
    p_dispatch = reinterpret_cast<PfnDispatchCompute>(glfwGetProcAddress("glDispatchCompute"));
    p_barrier = reinterpret_cast<PfnMemoryBarrier>(glfwGetProcAddress("glMemoryBarrier"));
    if (p_dispatch == nullptr || p_barrier == nullptr) return false;
    const GLuint sh = glCreateShader(kComputeShader);
    glShaderSource(sh, 1, &kCs, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[4096];
        glGetShaderInfoLog(sh, sizeof log, nullptr, log);
        std::fprintf(stderr, "[mrpw tfrag] compute shader: %s\n", log);
        glDeleteShader(sh);
        return false;
    }
    g_gpu.prog = glCreateProgram();
    glAttachShader(g_gpu.prog, sh);
    glLinkProgram(g_gpu.prog);
    glDeleteShader(sh);
    glGetProgramiv(g_gpu.prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[4096];
        glGetProgramInfoLog(g_gpu.prog, sizeof log, nullptr, log);
        std::fprintf(stderr, "[mrpw tfrag] compute link: %s\n", log);
        return false;
    }
    glGenBuffers(10, g_gpu.buf);
    g_gpu.ok = true;
    return true;
}

// orig: (none) see mrp_tfrag_gpu.h
bool tfrag_gpu_ready() { return g_gpu.ok; }

// orig: (none) see mrp_tfrag_gpu.h
void tfrag_gpu_level(const TfragLevel& L) {
    // (by the build's generation, not the object's address - the renderer rebuilds the same object at a level change)
    if (!g_gpu.ok || g_gpu.level_gen == L.generation) return;
    g_gpu.level_gen = L.generation;
    if (vk::is_active()) {  // (M23)
        vk_static(g_vk.images, L.images.data(), L.images.size() * 16);
        vk_static(g_vk.plans, L.plan_words.data(), L.plan_words.size() * 4);
    } else {
        upload(1, L.images.data(), L.images.size() * 16, GL_STATIC_DRAW);
        upload(2, L.plan_words.data(), L.plan_words.size() * 4, GL_STATIC_DRAW);
        glBindBuffer(kSsbo, 0);
    }
    g_gpu.image_q = L.images.size();
    g_gpu.plan_words = L.plan_words;
    g_gpu.plan_runs.clear();
    for (const TfragEntryGpu& e : L.entries)
        for (const TfragPlan* p : {&e.far6, &e.mid8, &e.mida, &e.neare, &e.near10, &e.near14, &e.nearb})
            if (p->ok) g_gpu.plan_runs[p->gpu_first] = static_cast<uint32_t>(p->runs.size());
}

// orig: (none) see mrp_tfrag_gpu.h
uint32_t tfrag_gpu_vbo() { return g_gpu.buf[8]; }
// orig: (none) see mrp_tfrag_gpu.h
uint32_t tfrag_gpu_ibo() { return g_gpu.buf[9]; }
// orig: (none) see mrp_tfrag_gpu.h
uint64_t tfrag_gpu_vk_vbo() { return reinterpret_cast<uint64_t>(g_vk.verts.buffer); }
// orig: (none) see mrp_tfrag_gpu.h
uint64_t tfrag_gpu_vk_ibo() { return reinterpret_cast<uint64_t>(g_vk.idx.buffer); }
// orig: (none) see mrp_tfrag_gpu.h
uint64_t tfrag_gpu_vk_indices() { return g_vk.idx.buffer != VK_NULL_HANDLE ? static_cast<uint64_t>(g_vk.idx.size) / 4 : 0; }

// orig: (none) see mrp_tfrag_gpu.h
void tfrag_gpu_dispatch(const TfragGpuFrame& f, uint32_t vertex_bytes) {
    if (!g_gpu.ok || f.draws.empty()) return;
    // every draw checked before the GPU runs it; the refused ones are left out, their triangle slots zeroed (degenerate)
    static std::vector<TfragGpuDraw> kept;
    kept.clear();
    uint32_t refused = 0;
    for (const TfragGpuDraw& d : f.draws) {
        if (const char* why = draw_refused(d, f); why != nullptr) {
            if (g_gpu.refused++ < 8)
                std::fprintf(stderr, "[mrpw tfrag] GPU draw refused (%s): image %u nq %u plan %u view %u consts %u colour %u+%u runs %u vbase %u ibase %u\n", why, d.image, d.nq,
                             d.plan, d.view, d.consts, d.colour, d.col_count, d.rbase, d.vbase, d.ibase);
            ++refused;
            continue;
        }
        kept.push_back(d);
    }
    static const double zero_view[16] = {};
    if (vk::is_active()) {  // (M23) the same inputs, the frame's ring; the outputs' buffers (the triangles zeroed when draws were refused)
        vk_grow(g_vk.verts, static_cast<size_t>(f.nverts) * vertex_bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        vk_grow(g_vk.idx, static_cast<size_t>(f.nidx) * 4,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        if (g_vk.verts.buffer == VK_NULL_HANDLE || g_vk.idx.buffer == VK_NULL_HANDLE) return;
        vk::end_rendering();
        // (the frames before: their draws read these buffers - done before the program writes them)
        vk_global_barrier(VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                          VK_ACCESS_INDEX_READ_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT,
                          VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        if (refused != 0 && f.nidx != 0) {
            vkCmdFillBuffer(vk::cmd(), g_vk.idx.buffer, 0, static_cast<VkDeviceSize>(f.nidx) * 4, 0u);
            vk_global_barrier(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,
                              VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_INDEX_READ_BIT);
        }
        if (kept.empty()) return;
        VkDescriptorBufferInfo bi[10]{};
        auto ring = [&](int i, const void* data, size_t bytes) {
            const vk::RingAlloc ra = vk::alloc_ring(std::max<size_t>(bytes, 16), 16);
            if (bytes != 0) std::memcpy(ra.ptr, data, bytes);
            bi[i] = {ra.buffer, ra.offset, std::max<size_t>(bytes, 16)};
        };
        ring(0, kept.data(), kept.size() * sizeof(TfragGpuDraw));
        bi[1] = {g_vk.images.buffer, 0, VK_WHOLE_SIZE};
        bi[2] = {g_vk.plans.buffer, 0, VK_WHOLE_SIZE};
        ring(3, f.colours.data(), f.colours.size() * 4);
        ring(4, zero_view, sizeof zero_view);
        ring(5, f.vu_views.data(), f.vu_views.size() * 4);
        ring(6, f.consts.data(), f.consts.size() * 4);
        ring(7, f.runs.data(), f.runs.size() * 4);
        bi[8] = {g_vk.verts.buffer, 0, VK_WHOLE_SIZE};
        bi[9] = {g_vk.idx.buffer, 0, VK_WHOLE_SIZE};
        const VkDescriptorSet set = vk::alloc_descriptor_set(g_vk.set);
        VkWriteDescriptorSet w[10]{};
        for (uint32_t i = 0; i < 10; ++i) {
            w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[i].dstSet = set;
            w[i].dstBinding = i;
            w[i].descriptorCount = 1;
            w[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            w[i].pBufferInfo = &bi[i];
        }
        vkUpdateDescriptorSets(vk::device(), 10, w, 0, nullptr);
        const VkCommandBuffer cb = vk::cmd();
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g_vk.pipe);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g_vk.layout, 0, 1, &set, 0, nullptr);
        vkCmdDispatch(cb, static_cast<uint32_t>(kept.size()), 1, 1);
        vk_global_barrier(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                          VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                          VK_ACCESS_INDEX_READ_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT);
        return;
    }
    upload(0, kept.data(), kept.size() * sizeof(TfragGpuDraw), GL_STREAM_DRAW);
    upload(3, f.colours.data(), f.colours.size() * 4, GL_STREAM_DRAW);
    upload(4, zero_view, sizeof zero_view, GL_STREAM_DRAW);
    upload(5, f.vu_views.data(), f.vu_views.size() * 4, GL_STREAM_DRAW);
    upload(6, f.consts.data(), f.consts.size() * 4, GL_STREAM_DRAW);
    upload(7, f.runs.data(), f.runs.size() * 4, GL_STREAM_DRAW);
    upload(8, nullptr, static_cast<size_t>(f.nverts) * vertex_bytes, GL_STREAM_DRAW);
    if (refused == 0) {
        upload(9, nullptr, static_cast<size_t>(f.nidx) * 4, GL_STREAM_DRAW);
    } else {
        static std::vector<uint32_t> zero;
        zero.assign(f.nidx, 0);
        upload(9, zero.data(), zero.size() * 4, GL_STREAM_DRAW);
    }
    if (kept.empty()) return;
    for (GLuint i = 0; i < 10; ++i) glBindBufferBase(kSsbo, i, g_gpu.buf[i]);
    glUseProgram(g_gpu.prog);
    p_dispatch(static_cast<GLuint>(kept.size()), 1, 1);
    // (M28b) the world's vertex shaders read these vertices as a storage buffer (mrp_world_renderer.cpp's Tfv, binding 3), not as
    // vertex attributes: SHADER_STORAGE too, or a draw may read what the dispatch had not yet made visible (radeonsi: a stale line
    // now and then, a timing-dependent picture). RAC3_TFRAG_SSBO_BARRIER=0: the bits as before
    static const bool ssbo = [] {
        const char* e = std::getenv("RAC3_TFRAG_SSBO_BARRIER");
        return e == nullptr || std::atoi(e) != 0;
    }();
    p_barrier(kVertexAttribBarrier | kElementBarrier | kBufferUpdateBarrier | (ssbo ? kShaderStorageBarrier : 0));
    glUseProgram(0);
    for (GLuint i = 0; i < 10; ++i) glBindBufferBase(kSsbo, i, 0);
}

// orig: (none) see mrp_tfrag_gpu.h
void tfrag_gpu_readback(const TfragGpuFrame& f, uint32_t vertex_bytes, std::vector<uint8_t>& verts, std::vector<uint32_t>& idx) {
    verts.assign(static_cast<size_t>(f.nverts) * vertex_bytes, 0);
    idx.assign(f.nidx, 0);
    if (!g_gpu.ok) return;
    if (vk::is_active()) {  // (M23) through a staging buffer, waited for
        const size_t vb = verts.size(), ib = idx.size() * 4;
        if (g_vk.verts.buffer == VK_NULL_HANDLE || g_vk.idx.buffer == VK_NULL_HANDLE || vb + ib == 0) return;
        vk::GpuBuffer st;
        if (!vk::create_buffer(vb + ib + 16, VK_BUFFER_USAGE_TRANSFER_DST_BIT, vk::readback_memory_flags(), st, true)) return;
        vk::submit_immediate([&](VkCommandBuffer cb) {
            if (vb != 0) {
                const VkBufferCopy c{0, 0, vb};
                vkCmdCopyBuffer(cb, g_vk.verts.buffer, st.buffer, 1, &c);
            }
            if (ib != 0) {
                const VkBufferCopy c{0, vb, ib};
                vkCmdCopyBuffer(cb, g_vk.idx.buffer, st.buffer, 1, &c);
            }
        });
        const VkMappedMemoryRange mr{VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, nullptr, st.memory, 0, VK_WHOLE_SIZE};
        vkInvalidateMappedMemoryRanges(vk::device(), 1, &mr);
        if (vb != 0) std::memcpy(verts.data(), st.mapped, vb);
        if (ib != 0) std::memcpy(idx.data(), static_cast<const uint8_t*>(st.mapped) + vb, ib);
        vk::destroy_buffer_now(st);
        return;
    }
    glBindBuffer(kSsbo, g_gpu.buf[8]);
    if (!verts.empty()) glGetBufferSubData(kSsbo, 0, static_cast<GLsizeiptr>(verts.size()), verts.data());
    glBindBuffer(kSsbo, g_gpu.buf[9]);
    if (!idx.empty()) glGetBufferSubData(kSsbo, 0, static_cast<GLsizeiptr>(idx.size() * 4), idx.data());
    glBindBuffer(kSsbo, 0);
}

}  // namespace rac3::mrpw
