// (M24) skin_packet (moby_skin_ref.cpp) with its four-lane rows as SSE vectors: the same operations in the same order on each
// lane (IEEE single, the thread's rounding, no fused multiply-add), so the same bits; the scalar steps (the normal's length, the
// truncations, the colours' halfwords) as they are. See moby_mrp.h.
#include <mrp/moby_mrp.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#include <xmmintrin.h>

namespace rac3::mrpm {

namespace {

// orig: (none) VU FTOI0: toward zero, saturated (moby_skin_ref.cpp's)
int32_t ftoi0(float f) {
    if (std::isnan(f)) return f > 0 ? INT32_MAX : INT32_MIN;
    if (f >= 2147483648.0f) return INT32_MAX;
    if (f <= -2147483648.0f) return INT32_MIN;
    return static_cast<int32_t>(f);
}

}  // namespace

// orig: (none) skin_packet's work, the rows four lanes at once (moby_mrp.h skin_packet_simd)
void skin_packet_simd(const SkinPacket& p, const SkinInput& in, SkinState& st, std::vector<std::array<int16_t, 4>>& pos,
                      std::vector<std::array<uint8_t, 4>>& rgba) {
    auto store = [&](uint8_t at, const __m128* rows) {
        for (int r = 0; r < 4; ++r) {
            const uint8_t q = static_cast<uint8_t>(at + r);
            _mm_storeu_ps(st.vu0[q].data(), rows[r]);
            st.written[q] = true;
        }
    };
    static const float zero16[16] = {};
    auto joint = [&](uint32_t j, __m128* rows) {
        const float* s = j < in.joint_count ? in.joints[j] : zero16;
        for (int r = 0; r < 4; ++r) rows[r] = _mm_loadu_ps(s + 4 * r);
    };
    auto row = [&](uint8_t at, int r) { return _mm_loadu_ps(st.vu0[static_cast<uint8_t>(at + r)].data()); };
    __m128 tmp[4];
    for (const auto& mt : p.matrix_transfers) {
        joint(mt[0], tmp);
        store(mt[1], tmp);
    }
    pos.assign(p.n_slots, {0, 0, 0, 0});
    rgba.assign(p.n_slots, {0, 0, 0, 0});
    const __m128 l0 = _mm_loadu_ps(in.light[0]), l1 = _mm_loadu_ps(in.light[1]), l2 = _mm_loadu_ps(in.light[2]);
    const __m128 l3 = _mm_loadu_ps(in.light[3]), l4 = _mm_loadu_ps(in.light[4]), l5 = _mm_loadu_ps(in.light[5]), l7 = _mm_loadu_ps(in.light[7]);
    const __m128 k6 = _mm_or_ps(_mm_loadu_ps(in.light[6]), _mm_set1_ps(-0.0f));  // (-|row 6|)
    for (size_t v = 0; v < p.vertices.size(); ++v) {
        const SkinVertex& sv = p.vertices[v];
        __m128 m[4];
        if (sv.kind == SkinKind::Single) {
            joint(sv.joint, tmp);
            store(sv.store, tmp);
            for (int r = 0; r < 4; ++r) m[r] = row(sv.src[0], r);
        } else {
            if (sv.kind == SkinKind::TwoWay) {
                joint(sv.joint, tmp);
                store(sv.store, tmp);
            }
            const int nw = sv.kind == SkinKind::TwoWay ? 2 : 3;
            float w[3];
            for (int k = 0; k < nw; ++k) w[k] = static_cast<float>(sv.weight[k]) * (1.0f / 4096.0f) * 16.0f;
            const __m128 w0 = _mm_set1_ps(w[0]), w1 = _mm_set1_ps(w[1]);
            for (int r = 0; r < 4; ++r) {
                __m128 a = _mm_mul_ps(row(sv.src[0], r), w0);
                a = _mm_add_ps(a, _mm_mul_ps(row(sv.src[1], r), w1));
                if (nw == 3) a = _mm_add_ps(a, _mm_mul_ps(row(sv.src[2], r), _mm_set1_ps(w[2])));
                m[r] = a;
            }
            store(sv.blend_store, m);
        }
        // the position: rows 0..2 by x, y, z plus row 3, truncated
        __m128 a = _mm_mul_ps(m[0], _mm_set1_ps(static_cast<float>(sv.pos[0])));
        a = _mm_add_ps(a, _mm_mul_ps(m[1], _mm_set1_ps(static_cast<float>(sv.pos[1]))));
        a = _mm_add_ps(a, _mm_mul_ps(m[2], _mm_set1_ps(static_cast<float>(sv.pos[2]))));
        a = _mm_add_ps(a, m[3]);
        float af[4];
        _mm_storeu_ps(af, a);
        std::array<int16_t, 4> q{};
        for (int l = 0; l < 4; ++l) q[static_cast<size_t>(l)] = static_cast<int16_t>(ftoi0(af[l]));
        pos[v] = q;
        // the lighting
        static const float zero2[2] = {0.0f, 0.0f};
        const float* ta = in.normal_table != nullptr ? in.normal_table[sv.normal[0]] : zero2;
        const float* te = in.normal_table != nullptr ? in.normal_table[sv.normal[1]] : zero2;
        const float nx = ta[0] * te[0], ny = ta[1] * te[0], nwz = te[1];
        __m128 nv = _mm_mul_ps(m[0], _mm_set1_ps(nx));
        nv = _mm_add_ps(nv, _mm_mul_ps(m[1], _mm_set1_ps(ny)));
        nv = _mm_add_ps(nv, _mm_mul_ps(m[2], _mm_set1_ps(nwz)));
        float n[4];
        _mm_storeu_ps(n, nv);
        float len2 = n[0] * n[0] + n[1] * n[1];
        len2 = len2 + n[2] * n[2];
        const float qn = len2 > 0.0f ? 1.0f / std::sqrt(len2) : 3.4028235e38f;
        __m128 d = _mm_mul_ps(l0, _mm_set1_ps(n[0]));
        d = _mm_add_ps(d, _mm_mul_ps(l1, _mm_set1_ps(n[1])));
        d = _mm_add_ps(d, _mm_mul_ps(l2, _mm_set1_ps(n[2])));
        const __m128 dk = _mm_mul_ps(d, k6);
        const __m128 lt = _mm_cmplt_ps(d, dk);  // (std::max(d, dk): dk where d < dk)
        d = _mm_or_ps(_mm_and_ps(lt, dk), _mm_andnot_ps(lt, d));
        float dd[4];
        _mm_storeu_ps(dd, d);
        __m128 c = _mm_mul_ps(l3, _mm_set1_ps(dd[0]));
        c = _mm_add_ps(c, _mm_mul_ps(l4, _mm_set1_ps(dd[1])));
        c = _mm_add_ps(c, _mm_mul_ps(l5, _mm_set1_ps(dd[2])));
        const __m128 z = _mm_cmpeq_ps(c, _mm_setzero_ps());
        c = _mm_andnot_ps(z, _mm_mul_ps(c, _mm_set1_ps(qn)));  // (a == 0: 0, else a * qn)
        c = _mm_add_ps(c, _mm_mul_ps(l7, _mm_set1_ps(1.0f)));
        float cf[4];
        _mm_storeu_ps(cf, c);
        std::array<uint8_t, 4> out{};
        for (int l = 0; l < 4; ++l) {
            uint32_t bits;
            std::memcpy(&bits, &cf[l], 4);
            const int32_t h = static_cast<int16_t>(bits & 0xffff);
            int32_t pr = h * 0x80;
            pr = std::clamp(pr, -32768, 32767);
            out[static_cast<size_t>(l)] = static_cast<uint8_t>((pr >> 7) & 0xff);
        }
        rgba[v] = out;
        st.cache_pos[sv.cache_index] = q;
        st.cache_rgba[sv.cache_index] = rgba[v];
        st.cache_written[sv.cache_index] = true;
    }
    for (size_t dd = 0; dd < p.duplicates.size(); ++dd) {
        const size_t s = p.vertices.size() + dd;
        if (s >= pos.size()) break;
        pos[s] = st.cache_pos[p.duplicates[dd] & 0x1ff];
        rgba[s] = st.cache_rgba[p.duplicates[dd] & 0x1ff];
    }
    for (uint32_t s = p.n_slots - p.tail; s < p.n_slots; ++s) std::memcpy(rgba[s].data(), in.flat, 4);
}

}  // namespace rac3::mrpm
