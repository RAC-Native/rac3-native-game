// VU1 behind VIF1 (see vu1.h). Hardware layer: no game logic; the programs are the game's own
// (uploaded by MPG from its packets) or their registered ports.
#include <runtime/vu/vu1.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <vector>
#if defined(__x86_64__) || defined(__i386__)
#include <smmintrin.h>
#endif

namespace rac3::vu1 {

namespace {

struct Registered {
    uint32_t addr, n;
    uint64_t hash;
    ProgramFn fn;
    const char* name;
};
std::vector<Registered>& registry() {
    static std::vector<Registered> r;
    return r;
}

uint32_t r32(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}

uint32_t* mem_word(VUState& st, uint32_t qw, uint32_t lane) {
    return reinterpret_cast<uint32_t*>(&st.mem[((qw & 0x3ff) << 4) + (lane << 2)]);
}

int perf_vif_unpack() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_VIF_UNPACK");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    return m;
}
std::atomic<uint64_t> g_unpack_fast_calls{0}, g_unpack_fast_qws{0};
std::atomic<uint64_t> g_unpack_chk{0}, g_unpack_bad{0};
struct TlsUnpackCounters {
    uint64_t calls = 0, qws = 0;
    ~TlsUnpackCounters() {
        if (calls != 0) {
            g_unpack_fast_calls.fetch_add(calls, std::memory_order_relaxed);
            g_unpack_fast_qws.fetch_add(qws, std::memory_order_relaxed);
        }
    }
    void add(uint32_t num) {
        ++calls;
        qws += num;
        if (calls >= 256) {
            g_unpack_fast_calls.fetch_add(calls, std::memory_order_relaxed);
            g_unpack_fast_qws.fetch_add(qws, std::memory_order_relaxed);
            calls = 0;
            qws = 0;
        }
    }
};
thread_local TlsUnpackCounters tls_unpack_cnt;

// UNPACK without mask, row mode or filling, one format: the same words as unpack()'s general loop
template <uint32_t VN, uint32_t EBYTES, bool USN>
void unpack_plain_t(Vu1& vu, uint32_t addr, uint32_t num, uint32_t wl, uint32_t cl, const uint8_t* d) {
    uint32_t pos = 0, row = addr;  // (dest = addr + (n / wl) * cl + n % wl, without the divisions)
    for (uint32_t n = 0; n < num; ++n) {
        const uint32_t dest = row + pos;
        if (++pos == wl) {
            pos = 0;
            row += cl;
        }
        uint8_t* out = &vu.st.mem[(dest & 0x3ff) << 4];
        const uint8_t* p = d + static_cast<size_t>(n) * (VN + 1) * EBYTES;
        uint32_t e[4];
        for (uint32_t k = 0; k <= VN; ++k) {
            if constexpr (EBYTES == 4) {
                std::memcpy(&e[k], p + 4 * k, 4);
            } else if constexpr (EBYTES == 2) {
                uint16_t h;
                std::memcpy(&h, p + 2 * k, 2);
                e[k] = USN ? h : static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(h)));
            } else {
                e[k] = USN ? p[k] : static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(p[k])));
            }
        }
        uint32_t val[4];
        if constexpr (VN == 0) val[0] = val[1] = val[2] = val[3] = e[0];
        else if constexpr (VN == 1) { val[0] = e[0]; val[1] = e[1]; val[2] = e[0]; val[3] = e[1]; }  // V2: (x, y, x, y)
        else if constexpr (VN == 2) { val[0] = e[0]; val[1] = e[1]; val[2] = e[2]; val[3] = e[0]; }  // V3: w (undefined) x
        else { val[0] = e[0]; val[1] = e[1]; val[2] = e[2]; val[3] = e[3]; }
        std::memcpy(out, val, 16);
    }
}
template <uint32_t VN, uint32_t EBYTES>
void unpack_plain_s(Vu1& vu, bool usn, uint32_t addr, uint32_t num, uint32_t wl, uint32_t cl, const uint8_t* d) {
    if (usn) unpack_plain_t<VN, EBYTES, true>(vu, addr, num, wl, cl, d);
    else unpack_plain_t<VN, EBYTES, false>(vu, addr, num, wl, cl, d);
}
template <uint32_t VN>
void unpack_plain_v(Vu1& vu, uint32_t vl, bool usn, uint32_t addr, uint32_t num, uint32_t wl, uint32_t cl, const uint8_t* d) {
    if (vl == 0) unpack_plain_s<VN, 4>(vu, usn, addr, num, wl, cl, d);
    else if (vl == 1) unpack_plain_s<VN, 2>(vu, usn, addr, num, wl, cl, d);
    else unpack_plain_s<VN, 1>(vu, usn, addr, num, wl, cl, d);
}
void unpack_plain(Vu1& vu, uint32_t vn, uint32_t vl, bool usn, uint32_t addr, uint32_t num, uint32_t wl, uint32_t cl, const uint8_t* d) {
    switch (vn) {
    case 0: unpack_plain_v<0>(vu, vl, usn, addr, num, wl, cl, d); break;
    case 1: unpack_plain_v<1>(vu, vl, usn, addr, num, wl, cl, d); break;
    case 2: unpack_plain_v<2>(vu, vl, usn, addr, num, wl, cl, d); break;
    default: unpack_plain_v<3>(vu, vl, usn, addr, num, wl, cl, d); break;
    }
}

#if defined(__GNUC__) && defined(__x86_64__)
bool has_sse41() {
    static const bool ok = __builtin_cpu_supports("sse4.1");
    return ok;
}

template <uint32_t VN, uint32_t EBYTES, bool USN>
__attribute__((target("sse4.1"))) inline __m128i unpack_one_sse41(const uint8_t* p) {
    if constexpr (VN == 3 && EBYTES == 4) {
        return _mm_loadu_si128(reinterpret_cast<const __m128i*>(p));
    } else if constexpr (VN == 2 && EBYTES == 4) {
        uint32_t x, y, z;
        std::memcpy(&x, p, 4);
        std::memcpy(&y, p + 4, 4);
        std::memcpy(&z, p + 8, 4);
        return _mm_set_epi32(static_cast<int>(x), static_cast<int>(z), static_cast<int>(y), static_cast<int>(x));
    } else if constexpr (VN == 1 && EBYTES == 4) {
        const __m128i v = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(p));
        return _mm_unpacklo_epi64(v, v);
    } else if constexpr (VN == 0 && EBYTES == 4) {
        return _mm_set1_epi32(static_cast<int>(r32(p)));
    } else if constexpr (VN == 3 && EBYTES == 2) {
        const __m128i v = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(p));
        return USN ? _mm_cvtepu16_epi32(v) : _mm_cvtepi16_epi32(v);
    } else if constexpr (VN == 2 && EBYTES == 2) {
        uint64_t t = 0;
        std::memcpy(&t, p, 6);
        const __m128i raw = _mm_cvtsi64_si128(static_cast<long long>(t));
        const __m128i ext = USN ? _mm_cvtepu16_epi32(raw) : _mm_cvtepi16_epi32(raw);
        return _mm_shuffle_epi32(ext, _MM_SHUFFLE(0, 2, 1, 0));
    } else if constexpr (VN == 1 && EBYTES == 2) {
        const __m128i raw = _mm_cvtsi32_si128(static_cast<int>(r32(p)));
        const __m128i ext = USN ? _mm_cvtepu16_epi32(raw) : _mm_cvtepi16_epi32(raw);
        return _mm_unpacklo_epi64(ext, ext);
    } else if constexpr (VN == 0 && EBYTES == 2) {
        uint16_t h;
        std::memcpy(&h, p, 2);
        const int32_t s = USN ? static_cast<int32_t>(h) : static_cast<int32_t>(static_cast<int16_t>(h));
        return _mm_set1_epi32(s);
    } else if constexpr (VN == 3 && EBYTES == 1) {
        const __m128i raw = _mm_cvtsi32_si128(static_cast<int>(r32(p)));
        return USN ? _mm_cvtepu8_epi32(raw) : _mm_cvtepi8_epi32(raw);
    } else if constexpr (VN == 2 && EBYTES == 1) {
        const uint32_t w = static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16);
        const __m128i raw = _mm_cvtsi32_si128(static_cast<int>(w));
        const __m128i ext = USN ? _mm_cvtepu8_epi32(raw) : _mm_cvtepi8_epi32(raw);
        return _mm_shuffle_epi32(ext, _MM_SHUFFLE(0, 2, 1, 0));
    } else if constexpr (VN == 1 && EBYTES == 1) {
        uint16_t h;
        std::memcpy(&h, p, 2);
        const __m128i raw = _mm_cvtsi32_si128(static_cast<int>(h));
        const __m128i ext = USN ? _mm_cvtepu8_epi32(raw) : _mm_cvtepi8_epi32(raw);
        return _mm_unpacklo_epi64(ext, ext);
    } else {
        const int32_t s = USN ? static_cast<int32_t>(p[0]) : static_cast<int32_t>(static_cast<int8_t>(p[0]));
        return _mm_set1_epi32(s);
    }
}

template <uint32_t VN, uint32_t EBYTES, bool USN, bool ADD_ROW>
__attribute__((target("sse4.1"))) void unpack_contig_sse41_t(uint8_t* out, const uint8_t* p, uint32_t count, __m128i row_v) {
    (void)row_v;
    constexpr uint32_t step = (VN + 1) * EBYTES;
    if constexpr (VN == 3 && EBYTES == 4 && !ADD_ROW) {
        std::memcpy(out, p, static_cast<size_t>(count) * 16);
        return;
    }
    uint32_t i = 0;
    if constexpr (VN == 3 && EBYTES == 2) {
        for (; i + 2 <= count; i += 2, p += 16, out += 32) {
            const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(p));
            __m128i lo = USN ? _mm_cvtepu16_epi32(v) : _mm_cvtepi16_epi32(v);
            __m128i hi = USN ? _mm_cvtepu16_epi32(_mm_srli_si128(v, 8)) : _mm_cvtepi16_epi32(_mm_srli_si128(v, 8));
            if constexpr (ADD_ROW) {
                lo = _mm_add_epi32(lo, row_v);
                hi = _mm_add_epi32(hi, row_v);
            }
            _mm_storeu_si128(reinterpret_cast<__m128i*>(out), lo);
            _mm_storeu_si128(reinterpret_cast<__m128i*>(out + 16), hi);
        }
    } else if constexpr (VN == 3 && EBYTES == 1) {
        for (; i + 4 <= count; i += 4, p += 16, out += 64) {
            const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(p));
            __m128i v0 = USN ? _mm_cvtepu8_epi32(v) : _mm_cvtepi8_epi32(v);
            __m128i v1 = USN ? _mm_cvtepu8_epi32(_mm_srli_si128(v, 4)) : _mm_cvtepi8_epi32(_mm_srli_si128(v, 4));
            __m128i v2 = USN ? _mm_cvtepu8_epi32(_mm_srli_si128(v, 8)) : _mm_cvtepi8_epi32(_mm_srli_si128(v, 8));
            __m128i v3 = USN ? _mm_cvtepu8_epi32(_mm_srli_si128(v, 12)) : _mm_cvtepi8_epi32(_mm_srli_si128(v, 12));
            if constexpr (ADD_ROW) {
                v0 = _mm_add_epi32(v0, row_v);
                v1 = _mm_add_epi32(v1, row_v);
                v2 = _mm_add_epi32(v2, row_v);
                v3 = _mm_add_epi32(v3, row_v);
            }
            _mm_storeu_si128(reinterpret_cast<__m128i*>(out), v0);
            _mm_storeu_si128(reinterpret_cast<__m128i*>(out + 16), v1);
            _mm_storeu_si128(reinterpret_cast<__m128i*>(out + 32), v2);
            _mm_storeu_si128(reinterpret_cast<__m128i*>(out + 48), v3);
        }
    } else if constexpr (VN == 2 && EBYTES == 2) {
        for (; i + 1 < count; ++i, p += 6, out += 16) {
            const __m128i raw = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(p));
            const __m128i ext = USN ? _mm_cvtepu16_epi32(raw) : _mm_cvtepi16_epi32(raw);
            __m128i v = _mm_shuffle_epi32(ext, _MM_SHUFFLE(0, 2, 1, 0));
            if constexpr (ADD_ROW) v = _mm_add_epi32(v, row_v);
            _mm_storeu_si128(reinterpret_cast<__m128i*>(out), v);
        }
    }
    for (; i < count; ++i, p += step, out += 16) {
        __m128i v = unpack_one_sse41<VN, EBYTES, USN>(p);
        if constexpr (ADD_ROW) v = _mm_add_epi32(v, row_v);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(out), v);
    }
}

template <uint32_t VN, uint32_t EBYTES, bool USN>
__attribute__((target("sse4.1"))) void unpack_strided_row_sse41_t(Vu1& vu, uint32_t addr, uint32_t num, uint32_t cl, const uint8_t* p) {
    constexpr uint32_t step = (VN + 1) * EBYTES;
    const __m128i row_v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(vu.row));
    uint32_t dst = addr;
    for (uint32_t i = 0; i < num; ++i, p += step, dst += cl) {
        const __m128i v = _mm_add_epi32(unpack_one_sse41<VN, EBYTES, USN>(p), row_v);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(&vu.st.mem[(dst & 0x3ff) << 4]), v);
    }
}

template <uint32_t VN, uint32_t EBYTES, bool USN>
__attribute__((target("sse4.1"))) void unpack_masked_contig_sse41_t(Vu1& vu, uint32_t addr, uint32_t num, uint32_t wl, const uint8_t* p) {
    constexpr uint32_t step = (VN + 1) * EBYTES;
    __m128i rc_v[4], dmask_v[4], kmask_v[4];
    bool has_keep[4] = {};
    for (uint32_t cyc = 0; cyc < wl; ++cyc) {
        uint32_t rc[4] = {}, dm[4] = {}, km[4] = {};
        for (uint32_t c = 0; c < 4; ++c) {
            const uint32_t mk = (vu.mask >> (cyc * 8 + c * 2)) & 3;
            if (mk == 0) dm[c] = 0xffffffffu;
            else if (mk == 1) rc[c] = vu.row[c];
            else if (mk == 2) rc[c] = vu.col[cyc];
            else {
                km[c] = 0xffffffffu;
                has_keep[cyc] = true;
            }
        }
        rc_v[cyc] = _mm_loadu_si128(reinterpret_cast<const __m128i*>(rc));
        dmask_v[cyc] = _mm_loadu_si128(reinterpret_cast<const __m128i*>(dm));
        kmask_v[cyc] = _mm_loadu_si128(reinterpret_cast<const __m128i*>(km));
    }
    uint32_t dst = addr, cyc = 0;
    for (uint32_t i = 0; i < num; ++i, p += step, ++dst) {
        uint8_t* out = &vu.st.mem[(dst & 0x3ff) << 4];
        const __m128i val = unpack_one_sse41<VN, EBYTES, USN>(p);
        __m128i res = _mm_blendv_epi8(rc_v[cyc], val, dmask_v[cyc]);
        if (has_keep[cyc]) res = _mm_blendv_epi8(res, _mm_loadu_si128(reinterpret_cast<const __m128i*>(out)), kmask_v[cyc]);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(out), res);
        if (++cyc == wl) cyc = 0;
    }
}

template <typename Fn>
__attribute__((target("sse4.1"))) void dispatch_unpack_fmt(uint32_t vn, uint32_t vl, bool usn, Fn&& fn) {
    auto s = [&](auto vn_c, auto eb_c) {
        if (usn) fn(vn_c, eb_c, std::true_type{});
        else fn(vn_c, eb_c, std::false_type{});
    };
    auto v = [&](auto vn_c) {
        if (vl == 0) s(vn_c, std::integral_constant<uint32_t, 4>{});
        else if (vl == 1) s(vn_c, std::integral_constant<uint32_t, 2>{});
        else s(vn_c, std::integral_constant<uint32_t, 1>{});
    };
    switch (vn) {
    case 0: v(std::integral_constant<uint32_t, 0>{}); break;
    case 1: v(std::integral_constant<uint32_t, 1>{}); break;
    case 2: v(std::integral_constant<uint32_t, 2>{}); break;
    default: v(std::integral_constant<uint32_t, 3>{}); break;
    }
}

__attribute__((target("sse4.1"))) void unpack_contig_wrap(Vu1& vu, uint32_t vn, uint32_t vl, bool usn, bool add_row, uint32_t addr,
                                                         uint32_t count, const uint8_t* p) {
    const __m128i row_v = add_row ? _mm_loadu_si128(reinterpret_cast<const __m128i*>(vu.row)) : _mm_setzero_si128();
    const uint32_t step = (vn + 1) * (4u >> vl);
    const uint32_t a = addr & 0x3ff;
    const uint32_t n1 = std::min(count, 0x400u - a);
    const uint32_t n2 = count - n1;
    dispatch_unpack_fmt(vn, vl, usn, [&](auto vn_c, auto eb_c, auto usn_c) {
        constexpr uint32_t VN = decltype(vn_c)::value, EB = decltype(eb_c)::value;
        constexpr bool USN = decltype(usn_c)::value;
        if (add_row) {
            unpack_contig_sse41_t<VN, EB, USN, true>(&vu.st.mem[a << 4], p, n1, row_v);
            if (n2 != 0) unpack_contig_sse41_t<VN, EB, USN, true>(vu.st.mem.data(), p + static_cast<size_t>(n1) * step, n2, row_v);
        } else {
            unpack_contig_sse41_t<VN, EB, USN, false>(&vu.st.mem[a << 4], p, n1, row_v);
            if (n2 != 0) unpack_contig_sse41_t<VN, EB, USN, false>(vu.st.mem.data(), p + static_cast<size_t>(n1) * step, n2, row_v);
        }
    });
}

__attribute__((target("sse4.1"))) void fill_row_wrap(Vu1& vu, uint32_t addr, uint32_t count) {
    const __m128i row_v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(vu.row));
    auto fill_span = [&](uint8_t* out, uint32_t n) {
        for (uint32_t i = 0; i < n; ++i, out += 16) _mm_storeu_si128(reinterpret_cast<__m128i*>(out), row_v);
    };
    const uint32_t a = addr & 0x3ff;
    const uint32_t n1 = std::min(count, 0x400u - a);
    const uint32_t n2 = count - n1;
    fill_span(&vu.st.mem[a << 4], n1);
    if (n2 != 0) fill_span(vu.st.mem.data(), n2);
}

bool can_unpack_fast(bool masked, uint32_t mode, uint32_t vl, uint32_t wl, uint32_t cl) {
    if (!has_sse41() || vl > 2) return false;
    if (!masked && mode == 0 && wl >= cl) return true;
    if (!masked && mode == 1 && (wl == cl || wl == 1)) return true;
    if (masked && mode == 0 && wl == cl && wl <= 4) return true;
    return false;
}

__attribute__((target("sse4.1"))) void unpack_fast_sse41(Vu1& vu, uint32_t vn, uint32_t vl, bool masked, bool usn, uint32_t addr,
                                                         uint32_t num, uint32_t wl, uint32_t cl, const uint8_t* d) {
    if (!masked && vu.mode == 0) {
        if (wl == cl) {
            unpack_contig_wrap(vu, vn, vl, usn, false, addr, num, d);
        } else {
            const uint32_t step = (vn + 1) * (4u >> vl);
            uint32_t cur = addr, rem = num;
            const uint8_t* p = d;
            while (rem > 0) {
                const uint32_t nd = std::min(cl, rem);
                if (nd != 0) {
                    unpack_contig_wrap(vu, vn, vl, usn, false, cur, nd, p);
                    cur += nd;
                    rem -= nd;
                    p += static_cast<size_t>(nd) * step;
                }
                const uint32_t nf = std::min(wl - cl, rem);
                if (nf != 0) {
                    fill_row_wrap(vu, cur, nf);
                    cur += nf;
                    rem -= nf;
                }
            }
        }
        return;
    }
    if (!masked && vu.mode == 1) {
        if (wl == cl) {
            unpack_contig_wrap(vu, vn, vl, usn, true, addr, num, d);
        } else {
            dispatch_unpack_fmt(vn, vl, usn, [&](auto vn_c, auto eb_c, auto usn_c) {
                unpack_strided_row_sse41_t<decltype(vn_c)::value, decltype(eb_c)::value, decltype(usn_c)::value>(vu, addr, num, cl, d);
            });
        }
        return;
    }
    dispatch_unpack_fmt(vn, vl, usn, [&](auto vn_c, auto eb_c, auto usn_c) {
        unpack_masked_contig_sse41_t<decltype(vn_c)::value, decltype(eb_c)::value, decltype(usn_c)::value>(vu, addr, num, wl, d);
    });
}
#else
bool can_unpack_fast(bool, uint32_t, uint32_t, uint32_t, uint32_t) { return false; }
void unpack_fast_sse41(Vu1&, uint32_t, uint32_t, bool, bool, uint32_t, uint32_t, uint32_t, uint32_t, const uint8_t*) {}
#endif

void unpack_legacy(Vu1& vu, uint32_t vn, uint32_t vl, bool masked, bool usn, uint32_t addr, uint32_t num, uint32_t wl, uint32_t cl,
                   const uint8_t* d) {
    // the common case: no mask, no row mode, no filling (every vector has data and is written whole): the same
    // words as the general loop below, without its per-lane decisions, one loop per format
    if (!masked && vu.mode == 0 && wl <= cl && vl != 3) {
        unpack_plain(vu, vn, vl, usn, addr, num, wl, cl, d);
        return;
    }
    const bool v45 = vn == 3 && vl == 3;
    const uint32_t ebits = 32u >> vl;
    uint64_t bitpos = 0;
    auto element = [&]() -> uint32_t {
        const uint32_t byte = static_cast<uint32_t>(bitpos >> 3);
        uint32_t v = 0;
        if (ebits == 32) v = r32(d + byte);
        else if (ebits == 16) {
            uint16_t h;
            std::memcpy(&h, d + byte, 2);
            v = usn ? h : static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(h)));
        } else {
            const uint8_t b = d[byte];
            v = usn ? b : static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(b)));
        }
        bitpos += ebits;
        return v;
    };
    for (uint32_t n = 0; n < num; ++n) {
        const uint32_t pos = n % wl;
        const uint32_t dest = wl <= cl ? addr + (n / wl) * cl + pos : addr + n;
        const bool has_data = wl <= cl || pos < cl;
        uint32_t val[4] = {0, 0, 0, 0};
        if (has_data) {
            if (v45) {
                uint16_t h;
                std::memcpy(&h, d + (bitpos >> 3), 2);
                bitpos += 16;
                val[0] = (h & 0x1fu) << 3;
                val[1] = ((h >> 5) & 0x1fu) << 3;
                val[2] = ((h >> 10) & 0x1fu) << 3;
                val[3] = (h >> 15) << 7;
            } else {
                uint32_t e[4] = {0, 0, 0, 0};
                for (uint32_t k = 0; k <= vn; ++k) e[k] = element();
                // S: x everywhere; V2: (x, y, x, y); V3: w undefined in hardware (here x)
                if (vn == 0) val[0] = val[1] = val[2] = val[3] = e[0];
                else if (vn == 1) { val[0] = e[0]; val[1] = e[1]; val[2] = e[0]; val[3] = e[1]; }
                else if (vn == 2) { val[0] = e[0]; val[1] = e[1]; val[2] = e[2]; val[3] = e[0]; }
                else for (int k = 0; k < 4; ++k) val[k] = e[k];
            }
        }
        const uint32_t cyc = std::min(pos, 3u);
        for (uint32_t c = 0; c < 4; ++c) {
            uint32_t mk = masked ? (vu.mask >> (cyc * 8 + c * 2)) & 3 : 0;
            if (!has_data && mk == 0) mk = 1;  // filling without data: the row
            uint32_t v;
            if (mk == 0) {
                v = val[c];
                if (vu.mode == 1) v += vu.row[c];
                else if (vu.mode == 2) v = vu.row[c] += val[c];
            } else if (mk == 1) v = vu.row[c];
            else if (mk == 2) v = vu.col[cyc];
            else continue;
            *mem_word(vu.st, dest, c) = v;
        }
    }
}

// UNPACK: `num` vectors (0 = 256) of the format vn / vl into data memory from `imm`'s address
// (+ TOPS with FLG), with the write cycle (CL / WL: skipping or filling), the mode (offset /
// difference with the row) and, with the M bit, the mask (data / row / column / protected).
void unpack(Vu1& vu, uint32_t code, const uint8_t* d) {
    const uint32_t cmd = (code >> 24) & 0x7f, imm = code & 0xffff;
    const uint32_t num = ((code >> 16) & 0xff) == 0 ? 256 : (code >> 16) & 0xff;
    const uint32_t vn = (cmd >> 2) & 3, vl = cmd & 3;
    const bool masked = (cmd & 0x10) != 0, usn = (imm & 0x4000) != 0;
    uint32_t addr = imm & 0x3ff;
    if ((imm & 0x8000) != 0) addr += vu.tops;
    const uint32_t cl = vu.cl, wl = vu.wl == 0 ? 1 : vu.wl;
    const int pmode = perf_vif_unpack();
    if (pmode != 0 && can_unpack_fast(masked, vu.mode, vl, wl, cl)) {
        tls_unpack_cnt.add(num);
        if (pmode == 2) {
            std::array<uint8_t, 0x4000> orig_mem = vu.st.mem;
            unpack_legacy(vu, vn, vl, masked, usn, addr, num, wl, cl, d);
            std::array<uint8_t, 0x4000> exp_mem = vu.st.mem;
            vu.st.mem = orig_mem;
            unpack_fast_sse41(vu, vn, vl, masked, usn, addr, num, wl, cl, d);
            g_unpack_chk.fetch_add(1, std::memory_order_relaxed);
            if (std::memcmp(vu.st.mem.data(), exp_mem.data(), 0x4000) != 0)
                g_unpack_bad.fetch_add(1, std::memory_order_relaxed);
        } else {
            unpack_fast_sse41(vu, vn, vl, masked, usn, addr, num, wl, cl, d);
        }
        return;
    }
    unpack_legacy(vu, vn, vl, masked, usn, addr, num, wl, cl, d);
}

// Testing (RAC3_VU1_CAPTURE=<dir>): the state a program starts on (registers, data and micro
// memory), the first few starts of each address, for the oracle's proof of the ported programs.
void capture(const Vu1& vu, uint32_t start, const char* dir) {
    static std::map<uint32_t, int> count;
    static int total = 0;
    // RAC3_VU1_CAPTURE_ALL=<n>: every program image (the whole micro memory's hash), n states per start of each, spread over the calls
    // (the world's tfrag / tie / shrub programs)
    static const char* const all_env = std::getenv("RAC3_VU1_CAPTURE_ALL");
    char path[512];
    if (all_env != nullptr) {
        static std::map<std::pair<uint64_t, uint32_t>, std::pair<int, int>> seen;  // (image, start) -> (calls, saved)
        const int per = std::max(1, std::atoi(all_env));
        if (start >= 0x800 || total >= 4000) return;  // (garbage starts of the loading screen)
        auto& e = seen[{code_hash(vu.micro.data(), static_cast<uint32_t>(vu.micro.size())), start}];
        if (e.second >= per || (e.first++ % 7) != 0) return;
        ++e.second;
        std::snprintf(path, sizeof path, "%s/vu1w_%016llx_%03x_%03d.bin", dir,
                      static_cast<unsigned long long>(code_hash(vu.micro.data(), static_cast<uint32_t>(vu.micro.size()))), start, total++);
    } else {
        if (start >= 0x508) return;  // (the moby programs only: the loading screen starts garbage addresses)
        if (total >= 600 || count[start] >= 40) return;
        static int frame_skip = 0;
        if (++frame_skip % 13 != 0) return;  // (spread over the frames)
        ++count[start];
        std::snprintf(path, sizeof path, "%s/vu1_%03x_%03d.bin", dir, start, total++);
    }
    FILE* f = std::fopen(path, "wb");
    if (f == nullptr) return;
    const VUState& st = vu.st;
    const uint32_t hdr[4] = {0x31555676u, start, st.xtop, 0};
    std::fwrite(hdr, 4, 4, f);
    std::fwrite(st.vf.data(), sizeof(VUVector), 32, f);
    std::fwrite(st.vi.data(), 2, 16, f);
    std::fwrite(&st.acc, sizeof(VUVector), 1, f);
    const float fr[4] = {st.q, st.i, st.r, st.p};
    std::fwrite(fr, 4, 4, f);
    const uint32_t fl[4] = {st.macflag, st.statusflag, st.clipflag, 0};
    std::fwrite(fl, 4, 4, f);
    std::fwrite(st.mem.data(), 1, st.mem.size(), f);
    std::fwrite(vu.micro.data(), 8, vu.micro.size(), f);
    std::fclose(f);
}

}  // namespace

bool g_force_interpreter = false;
thread_local uint32_t g_last_start = 0;
KickSink g_kick_tap;
StartHook g_start_hook;

namespace {
// (atomic, and the start memo below per thread: the MRP world's scene walker runs its private VU1 on a worker thread
// while the host runs the replica's)
std::atomic<uint64_t> g_micro_gen{1};  // counts the writes of the micro memory and the registered ports: the hash check of a program start holds until it changes
bool trace_on() {
    static const bool on = std::getenv("RAC3_VU1_TRACE") != nullptr;
    return on;
}
// testing (RAC3_VU_FALLBACK): (start, micro image hash) -> (starts, ns); the replica's VU1 and the MRP walker's private one
// run on two threads
std::map<std::pair<uint32_t, uint64_t>, std::pair<uint64_t, uint64_t>>& vu1_fallbacks() {
    static std::map<std::pair<uint32_t, uint64_t>, std::pair<uint64_t, uint64_t>> m;
    return m;
}
std::mutex g_fb_mutex;
}  // namespace

void fallback_report() {
    {
        const uint64_t calls = g_unpack_fast_calls.load(std::memory_order_relaxed);
        const uint64_t qws = g_unpack_fast_qws.load(std::memory_order_relaxed);
        const uint64_t chk = g_unpack_chk.load(std::memory_order_relaxed);
        const uint64_t bad = g_unpack_bad.load(std::memory_order_relaxed);
        std::fprintf(stderr, "[perf] VIF unpack (M48, RAC3_PERF_VIF_UNPACK=%d): %llu fast calls (%llu qwords); %llu checked, %llu differ\n",
                     perf_vif_unpack(), static_cast<unsigned long long>(calls), static_cast<unsigned long long>(qws),
                     static_cast<unsigned long long>(chk), static_cast<unsigned long long>(bad));
    }
    if (std::getenv("RAC3_VU_FALLBACK") == nullptr) return;
    std::lock_guard<std::mutex> lock(g_fb_mutex);
    for (const auto& kv : vu1_fallbacks())
        std::fprintf(stderr, "[vu-fallback] vu1 start %03x micro %016llx: %llu starts on the interpreter, %.1f ms\n", kv.first.first,
                     static_cast<unsigned long long>(kv.first.second), static_cast<unsigned long long>(kv.second.first),
                     static_cast<double>(kv.second.second) / 1e6);
    if (vu1_fallbacks().empty()) std::fprintf(stderr, "[vu-fallback] vu1: every program ran as a port\n");
}

Vu1& vu1_global() {
    static Vu1 vu = [] {
        Vu1 v;
        v.st.vf[0].f[3] = 1.0f;  // vf0 = (0, 0, 0, 1)
        return v;
    }();
    return vu;
}

uint64_t code_hash(const uint64_t* words, uint32_t n) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (uint32_t i = 0; i < n; ++i)
        for (int b = 0; b < 8; ++b) {
            h ^= (words[i] >> (8 * b)) & 0xff;
            h *= 0x100000001b3ull;
        }
    return h;
}

ProgramFn program_in(const uint64_t* micro, const char** name, uint64_t* hash) {
    for (const Registered& r : registry()) {
        if (r.addr + r.n > 2048) continue;
        const uint64_t h = code_hash(micro + r.addr, r.n);
        if (h != r.hash) continue;
        if (name != nullptr) *name = r.name;
        if (hash != nullptr) *hash = h;
        return r.fn;
    }
    return nullptr;
}

void register_program(uint32_t addr, uint32_t n, uint64_t hash, ProgramFn fn, const char* name) {
    registry().push_back({addr, n, hash, fn, name});
    ++g_micro_gen;
}

uint32_t vif_data_bytes(const Vu1& vu, uint32_t code) {
    const uint32_t cmd = (code >> 24) & 0x7f, num = (code >> 16) & 0xff;
    if (cmd == 0x20) return 4;                       // STMASK
    if (cmd == 0x30 || cmd == 0x31) return 16;       // STROW / STCOL
    if (cmd == 0x4a) return (num == 0 ? 256 : num) * 8;  // MPG
    if (cmd >= 0x60) {                               // UNPACK
        const uint32_t vn = (cmd >> 2) & 3, vl = cmd & 3;
        uint32_t cnt = num == 0 ? 256 : num;
        const uint32_t wl = vu.wl == 0 ? 1 : vu.wl;
        if (wl > vu.cl) cnt = vu.cl * (cnt / wl) + std::min(cnt % wl, vu.cl);
        const uint32_t bits = (vn == 3 && vl == 3) ? 16 : (32u >> vl) * (vn + 1);
        return ((cnt * bits + 31) / 32) * 4;
    }
    return 0;
}

uint32_t gif_packet_qwc(const VUState& st, uint32_t addr) {
    uint32_t total = 0;
    for (int guard = 0; guard < 1024; ++guard) {
        uint64_t tag;
        std::memcpy(&tag, &st.mem[((addr + total) & 0x3ff) << 4], 8);
        const uint32_t nloop = tag & 0x7fff, flg = (tag >> 58) & 3;
        const uint32_t nreg = ((tag >> 60) & 0xf) == 0 ? 16 : (tag >> 60) & 0xf;
        const uint32_t body = flg == 0 ? nloop * nreg : flg == 1 ? (nloop * nreg + 1) / 2 : nloop;
        if (trace_on() && guard < 40) std::fprintf(stderr, "[VU1]   tag @%03x %016llx\n", (addr + total) & 0x3ff, static_cast<unsigned long long>(tag));
        total += 1 + body;
        if (((tag >> 15) & 1) != 0 || total >= 0x400) break;
    }
    return std::min(total, 0x400u);
}

void run_interpreter(Vu1& vu, uint32_t start, const std::function<void(uint32_t)>& kick) {
    vu.st.xgkick_hook = kick;
    VuMicroRun run;  // (execute_microprogram, with VU1's wrap of branch targets in its 2048-instruction micro memory)
    run.start(vu.st, vu.micro.data(), vu.micro.size(), start);
    run.set_pc_mask(0x7ff);
    for (uint64_t executed = 0; ++executed <= 2000000 && run.step();) {
    }
    run.finish();
    vu.st.xgkick_hook = nullptr;
}

namespace {
// orig: (none) code_hash(words, n) == the registered program `ri`'s hash, its answers kept for the micro memory's last few contents
// of its range (the game uploads its sets of programs again and again: a range's content seen before is a memcmp, not a hash)
bool code_is(size_t ri, const uint64_t* words) {
    struct Seen {
        std::vector<uint64_t> words;
        bool match = false;
    };
    struct Entry {
        Seen seen[4];
        unsigned next = 0;
    };
    thread_local std::vector<Entry> cache;  // (by registry index)
    const Registered& r = registry()[ri];
    if (cache.size() < registry().size()) cache.resize(registry().size());
    Entry& e = cache[ri];
    for (const Seen& s : e.seen)
        if (s.words.size() == r.n && std::memcmp(s.words.data(), words, static_cast<size_t>(r.n) * 8) == 0) return s.match;
    Seen& s = e.seen[e.next++ & 3];
    s.words.assign(words, words + r.n);
    s.match = code_hash(words, r.n) == r.hash;
    return s.match;
}
}  // namespace

void start_program(Vu1& vu, uint32_t start, const KickSink& kick) {
    g_last_start = start;
    vu.top = vu.tops;
    vu.itop = vu.itops;
    vu.dbf = !vu.dbf;
    vu.tops = (vu.base + (vu.dbf ? vu.ofst : 0)) & 0x3ff;
    vu.st.xtop = vu.top;
    auto kick_at = [&vu, &kick, start](uint32_t addr) {
        const uint32_t qwc = gif_packet_qwc(vu.st, addr);
        if (trace_on()) std::fprintf(stderr, "[VU1] kick %03x qwc %u\n", addr, qwc);
        // (host, M8: rac1's RAC1_PERF_XGKICK) the packet read in place in the data memory when it does not wrap past its end (nearly
        // always), not copied to a vector allocated for each kick; RAC3_PERF_XGKICK=0: always copied, as before
        static const bool in_place = std::getenv("RAC3_PERF_XGKICK") == nullptr || std::atoi(std::getenv("RAC3_PERF_XGKICK")) != 0;
        const uint32_t a0 = addr & 0x3ffu;
        std::vector<uint8_t> copy;
        const uint8_t* pkt = &vu.st.mem[static_cast<size_t>(a0) << 4];
        if (!in_place || a0 + qwc > 0x400u) {
            copy.resize(static_cast<size_t>(qwc) * 16);
            for (uint32_t q = 0; q < qwc; ++q) std::memcpy(&copy[q * 16], &vu.st.mem[((addr + q) & 0x3ff) << 4], 16);
            pkt = copy.data();
        }
        static const char* const pkt_dir = std::getenv("RAC3_VU1_PKTDUMP");  // testing: kicks #20000. as files <dir>/pkt_<n>_s<start>_a<addr>.bin
        if (pkt_dir != nullptr) {
            static int kicks = 0;
            static const int from = std::getenv("RAC3_VU1_PKTFROM") != nullptr ? std::atoi(std::getenv("RAC3_VU1_PKTFROM")) : 20000;
            static const int only_start = std::getenv("RAC3_VU1_PKTSTART") != nullptr ? static_cast<int>(std::strtol(std::getenv("RAC3_VU1_PKTSTART"), nullptr, 16)) : -1;
            if (only_start >= 0 && static_cast<int>(start) != only_start) {
            } else if (qwc < static_cast<uint32_t>(std::getenv("RAC3_VU1_PKTMIN") != nullptr ? std::atoi(std::getenv("RAC3_VU1_PKTMIN")) : 0)) {
            } else if (++kicks >= from && kicks < from + 60) {
                char path[512];
                std::snprintf(path, sizeof path, "%s/pkt_%05d_s%03x_a%03x.bin", pkt_dir, kicks, start, addr);
                if (FILE* f = std::fopen(path, "wb")) { std::fwrite(pkt, 1, static_cast<size_t>(qwc) * 16, f); std::fclose(f); }
            }
        }
        if (g_kick_tap) g_kick_tap(pkt, qwc);
        if (kick) kick(pkt, qwc);
    };
    static const char* const capture_dir = std::getenv("RAC3_VU1_CAPTURE");
    if (capture_dir != nullptr) capture(vu, start, capture_dir);  // testing: the oracle's inputs
    static const bool skip = std::getenv("RAC3_VU1_SKIP") != nullptr;  // testing: nothing drawn by VU1
    if (skip) return;
    static const bool interp_env = std::getenv("RAC3_VU1_INTERP") != nullptr;
    const bool interp = interp_env || g_force_interpreter;
    if (trace_on()) std::fprintf(stderr, "[VU1] start %03x tops %03x\n", start, vu.tops);
    if (!interp) {
        // (the hash of a port's 0x508 instructions is not recomputed at every start: the answer holds until the micro memory is written)
        struct Memo {
            uint32_t start = 0;
            uint64_t gen = 0;
            const Registered* port = nullptr;
        };
        thread_local Memo memo[32];
        thread_local unsigned next = 0;
        const Registered* found = nullptr;
        bool hit = false;
        for (const Memo& e : memo)
            if (e.gen == g_micro_gen.load(std::memory_order_relaxed) && e.start == start) {
                found = e.port;
                hit = true;
                break;
            }
        if (!hit) {
            for (size_t ri = 0; ri < registry().size(); ++ri) {
                const Registered& r = registry()[ri];
                if (start >= r.addr && start < r.addr + r.n && r.addr + r.n <= vu.micro.size() && code_is(ri, vu.micro.data() + r.addr)) {
                    found = &r;
                    break;
                }
            }
            memo[next++ & 31] = Memo{start, g_micro_gen.load(std::memory_order_relaxed), found};
        }
        if (found != nullptr) {
            if (g_start_hook && g_start_hook(vu, start, found->hash, found->fn, kick_at)) return;
            found->fn(vu.st, start, kick_at);
            if (trace_on()) std::fprintf(stderr, "[VU1] ran %s start %03x: vi11 %d vi13 %d\n", found->name, start, vu.st.vi[11], vu.st.vi[13]);
            return;
        }
    }
    // A program no port stands for runs on the VU interpreter (decision 5: the game's own microcode, never skipped; until set 8
    // had its port, level 1's ships' exhausts and heat strips were left out). Said once per start address.
    if (!interp) {  // (M32: under g_fb_mutex - the sink's VU1 and the scene workers' own VU1s come here on their threads)
        static std::set<uint32_t> logged;
        std::lock_guard<std::mutex> lock(g_fb_mutex);
        if (logged.insert(start).second)
            std::fprintf(stderr, "[VU1] no port for the microprogram started at %03x: on the VU interpreter\n", start);
    }
    // testing (RAC3_VU_FALLBACK=1): the starts no port ran (on the interpreter), by start and micro image, printed at exit
    static const bool fb_on = std::getenv("RAC3_VU_FALLBACK") != nullptr;
    const auto t0 = fb_on ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    run_interpreter(vu, start, kick_at);
    if (fb_on) {
        const std::pair<uint32_t, uint64_t> key{start, code_hash(vu.micro.data(), static_cast<uint32_t>(vu.micro.size()))};
        const auto ns = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
        std::lock_guard<std::mutex> lock(g_fb_mutex);
        auto& e = vu1_fallbacks()[key];
        // testing (RAC3_VU1_DUMP_FALLBACK=<dir>, with RAC3_VU_FALLBACK): the micro memory of each (start, micro image) the first time
        // it runs on the interpreter, <dir>/micro_<start>_<hash>.bin (the census of the programs with no port)
        static const char* const fb_dir = std::getenv("RAC3_VU1_DUMP_FALLBACK");
        if (fb_dir != nullptr && e.first == 0) {
            char path[512];
            std::snprintf(path, sizeof path, "%s/micro_%03x_%016llx.bin", fb_dir, start, static_cast<unsigned long long>(key.second));
            if (FILE* f = std::fopen(path, "wb")) {
                std::fwrite(vu.micro.data(), 8, vu.micro.size(), f);
                std::fclose(f);
            }
        }
        ++e.first;
        e.second += ns;
    }
}

bool vif1_command(Vu1& vu, uint32_t code, const uint8_t* data, const KickSink& kick) {
    const uint32_t cmd = (code >> 24) & 0x7f, imm = code & 0xffff, num = (code >> 16) & 0xff;
    switch (cmd) {
    case 0x01: vu.cl = imm & 0xff; vu.wl = (imm >> 8) & 0xff; return true;  // STCYCL
    case 0x02: vu.ofst = imm & 0x3ff; vu.dbf = false; vu.tops = vu.base; return true;  // OFFSET
    case 0x03: vu.base = imm & 0x3ff; return true;                       // BASE
    case 0x04: vu.itops = imm & 0x3ff; return true;                      // ITOP
    case 0x05: vu.mode = imm & 3; return true;                           // STMOD
    case 0x14: case 0x15: start_program(vu, imm, kick); vu.next_pc = imm; return true;  // MSCAL / MSCALF
    case 0x17: start_program(vu, vu.next_pc, kick); return true;         // MSCNT
    case 0x20: vu.mask = r32(data); return true;                         // STMASK
    case 0x30: for (int i = 0; i < 4; ++i) vu.row[i] = r32(data + 4 * i); return true;  // STROW
    case 0x31: for (int i = 0; i < 4; ++i) vu.col[i] = r32(data + 4 * i); return true;  // STCOL
    case 0x4a: {                                                         // MPG
        const uint32_t n = num == 0 ? 256 : num;
        // testing (RAC3_VU1_DUMP_SETS=<dir>): the microprograms the game uploads, one file per distinct set (consecutive MPGs from address 0),
        // the generators' input: set_<n instructions>_<hash>.bin
        static const char* const dump_dir = std::getenv("RAC3_VU1_DUMP_SETS");
        if (dump_dir != nullptr) {
            struct Dump {
                std::vector<uint64_t> words;
                std::set<uint64_t> done;
                const char* dir = nullptr;
                void flush() {
                    if (words.size() < 16) { words.clear(); return; }
                    const uint64_t h = code_hash(words.data(), static_cast<uint32_t>(words.size()));
                    if (done.insert(h).second) {
                        char path[512];
                        std::snprintf(path, sizeof path, "%s/set_%04zx_%016llx.bin", dir, words.size(), static_cast<unsigned long long>(h));
                        if (FILE* f = std::fopen(path, "wb")) { std::fwrite(words.data(), 8, words.size(), f); std::fclose(f); }
                    }
                    words.clear();
                }
                ~Dump() { flush(); }
            };
            static Dump dump;
            dump.dir = dump_dir;
            if (imm == 0) dump.flush();
            if (dump.words.size() == imm && imm + n <= 0x800) {
                const uint64_t* w = reinterpret_cast<const uint64_t*>(data);
                dump.words.insert(dump.words.end(), w, w + n);
            }
        }
        if (trace_on()) std::fprintf(stderr, "[VU1] MPG at %03x n %u hash %016llx\n", imm, n, static_cast<unsigned long long>(code_hash(reinterpret_cast<const uint64_t*>(data), n)));
        for (uint32_t i = 0; i < n; ++i) std::memcpy(&vu.micro[(imm + i) & 0x7ff], data + 8 * i, 8);
        ++g_micro_gen;
        return true;
    }
    default:
        if (cmd >= 0x60) {
            unpack(vu, code, data);
            return true;
        }
        return false;
    }
}

}  // namespace rac3::vu1
