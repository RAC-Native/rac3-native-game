// See tie_trace.h (moved out of tie_mrp.cpp, unchanged, for the setup's exporter to trace as the game does).
#include <mrp/tie_trace.h>

#include <algorithm>
#include <cstdio>
#include <memory>
#include <unordered_map>

namespace rac3::mrpt {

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
uint32_t ftoi4(uint32_t v) { return vun::ftoi(v, 16.0f); }

// orig: (none) the constants of the instance at `inst`
void consts_at(const VUState& st, uint32_t inst, Consts& k) {
    const uint8_t* mem = st.mem.data();
    for (uint32_t r = 0; r < 4; ++r)
        for (int l = 0; l < 4; ++l) k.rows[4 * r + static_cast<uint32_t>(l)] = w32(mem, inst + r, l);
    k.m = w32(mem, inst + 4, 0);
    k.f = ftoi4(w32(mem, inst + 5, 3));
    k.startq = fb(st.q);
    k.cs = w32(mem, inst + 5, 2) & 0xffff;
}
// orig: (none) P = T + R0 x + R1 y + R2 z as the program sums it (0x14b..: MULAw T, MADDAx, MADDAy, MADDz)
void xform(const uint32_t* rows, const uint32_t* p, uint32_t P[4]) {
    for (int l = 0; l < 4; ++l) {
        uint32_t acc = mulr(rows[12 + l], kOne);
        acc = madd(acc, rows[l], p[0]);
        acc = madd(acc, rows[4 + l], p[1]);
        P[l] = madd(acc, rows[8 + l], p[2]);
    }
}

// ---- the trace ----

// the n-th prime (n >= 1)
uint32_t prime(uint32_t n) {
    static std::vector<uint32_t> p;
    if (p.empty())
        for (uint32_t v = 2; p.size() < kMaxSrc + 8; ++v) {
            bool is = true;
            for (uint32_t d = 2; d * d <= v && is; ++d) is = v % d != 0;
            if (is) p.push_back(v);
        }
    return p[n - 1];
}

// orig: (none) a program start run with its kicks captured (and handed on to `kick` when set)
void run_start(VUState& st, uint32_t start, vu1::ProgramFn fn, const std::function<void(uint32_t)>* kick, Kicks& kicks,
               std::vector<std::pair<uint32_t, uint32_t>>* ranges) {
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

// orig: (none) the layout at the start; false (`why`): not one the templates take
bool layout_of(const VUState& st, Layout& L, const char*& why) {
    L.l0 = static_cast<uint16_t>(st.vi[2]) & 0x3ffu;
    L.inst = static_cast<uint16_t>(st.vi[3]) & 0x3ffu;
    L.buf = st.vf[21].u[1] & 0x3ffu;
    const uint32_t bounds[5] = {st.vf[22].u[0] & 0x3ffu, st.vf[22].u[1] & 0x3ffu, st.vf[21].u[0] & 0x3ffu, st.vf[21].u[1] & 0x3ffu, kTop};
    auto next = [&](uint32_t a) {
        uint32_t b = 0x400;
        for (uint32_t v : bounds)
            if (v > a && v < b) b = v;
        return b;
    };
    L.n = std::min(next(L.l0) - L.l0, kMaxSrc);
    const uint32_t ie = next(L.inst);
    L.ncol = ie > L.inst + kInstColours ? std::min<uint32_t>(ie - L.inst - kInstColours, 255) : 0;
    if (L.n < 2 || L.ncol == 0 || L.inst < L.l0 + 2) {
        why = "a layout of another shape";
        return false;
    }
    return true;
}

void tag_inputs(VUState& st, const Layout& L, int run) {
    for (uint32_t s = 1; s <= L.n; ++s) {
        const uint32_t q = L.l0 + s - 1;
        put(st, q, 0, fb(static_cast<float>(s)));
        put(st, q, 1, 0);
        put(st, q, 2, fb(static_cast<float>(prime(s) - 1)));
    }
    const float r[16] = {run == 1 ? 65536.0f : 4096.0f, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1.0f, 0, 67108864.0f, 0, 1.0f};
    for (uint32_t k = 0; k < 4; ++k)
        for (int l = 0; l < 4; ++l) put(st, L.inst + k, l, fb(r[4 * k + static_cast<uint32_t>(l)]));
    put(st, L.inst + 4, 0, run == 1 ? 0u : fb(4.0f));
    put(st, L.inst + 5, 3, fb(kFogTag));
    for (uint32_t c = 1; c <= L.ncol; ++c) {
        const uint32_t a = L.inst + kInstColours + c - 1;
        put(st, a, 0, c);
        put(st, a, 1, 0x41);
        put(st, a, 2, 0x42);
        put(st, a, 3, 0x43);
    }
    st.q = vun::f_of(divq(kOne, fb(static_cast<float>(kStartDen))));
}

// orig: (none) the position of source `s` (morphing: 0x226.. MULx.xyz A by m, ADD.xyz B)
void pos_of(const Consts& k, const SlotData& d, uint32_t s, bool morph, uint32_t p[3]) {
    const uint32_t* b = d.lw + 3 * (s - 1u);
    for (int l = 0; l < 3; ++l) p[l] = morph ? addr_(mulr(b[l - 3], k.m), b[l]) : b[l];
}
// orig: (none) Q of source `s` (0: the Q the program found): DIV Q, vf0w, P.w
uint32_t q_of(const Consts& k, const SlotData& d, uint32_t s, bool morph) {
    if (s == 0) return k.startq;
    uint32_t p[3], P[4];
    pos_of(k, d, s, morph, p);
    xform(k.rows, p, P);
    return divq(kOne, P[3]);
}
// orig: (none) a kicked vertex as the program works it out (0x14b..: MULAw / MADDA / MADD, DIV, MULq, FTOI4; MULq of the UV)
void kick_vertex(const KV& v, const Consts& k, const SlotData& d, VOut& o) {
    uint32_t p[3], P[4];
    pos_of(k, d, v.pos, v.pm, p);
    xform(k.rows, p, P);
    const uint32_t q = v.q == v.pos && v.qm == v.pm ? divq(kOne, P[3]) : q_of(k, d, v.q, v.qm);
    for (int l = 0; l < 3; ++l) o.xyzf[l] = ftoi4(mulr(P[l], q));
    o.xyzf[3] = k.f;
    const uint32_t q1 = v.q1 == v.q && v.q1m == v.qm ? q : q_of(k, d, v.q1, v.q1m);
    const uint32_t* uv = d.lw + 3 * (v.uv - 1u);
    for (int l = 0; l < 3; ++l) o.stq[l] = mulr(uv[l], q1);
    const Q4& c = d.col[v.col - 1u];
    for (int l = 0; l < 4; ++l) o.rgba[l] = c[static_cast<size_t>(l)];
}

// orig: (none) (0x002) the F the culling loop writes over a vertex's (0x3c4..0x3ca: the first strip's first vertex's F + 0x8000
// as 16 bits, MFIR'd: sign extended)
uint32_t adc_word(uint32_t f) {
    int16_t a = static_cast<int16_t>(f & 0xffff);
    a = static_cast<int16_t>(a + 1);
    a = static_cast<int16_t>(a + 32767);
    return static_cast<uint32_t>(static_cast<int32_t>(a));
}
// orig: (none) (0x002) the culling loop's test of a strip's triangle (0x3cb..0x3f8), as the program makes it from the three
// vertices' XYZF2 (ITOF4: P): the edges E1 = B - A, E2 = C - B (SUB, the later less the earlier); their cross product's z,
// OPMULA E1.x E2.y then OPMSUB - E2.x E1.y into vf0 for an even triangle of the strip (E2.x E1.y - E1.x E2.y for an odd one), is
// what the MAC flags the test reads four instructions late hold (an FMAC into vf0 sets them as any other); its sign and zero bits (0x22) against the strip's bits XOR the instance's (0x3dd..0x3e1):
// equal, the triangle's closing vertex gets ADC
uint32_t itof4w(uint32_t w) { return fb(static_cast<float>(static_cast<int32_t>(w)) * (1.0f / 16.0f)); }
uint32_t subw(uint32_t a, uint32_t b) { return res(vun::cop(a) - vun::cop(b)); }
bool cull_test(bool odd, uint32_t bits, uint32_t xa, uint32_t ya, uint32_t xb, uint32_t yb, uint32_t xc, uint32_t yc) {
    const uint32_t ax = itof4w(xa), ay = itof4w(ya), bx = itof4w(xb), by = itof4w(yb), cx = itof4w(xc), cy = itof4w(yc);
    const uint32_t e1x = subw(bx, ax), e1y = subw(by, ay), e2x = subw(cx, bx), e2y = subw(cy, by);
    const uint32_t ax2 = odd ? e2x : e1x, ay2 = odd ? e1y : e2y, sx = odd ? e1x : e2x, sy = odd ? e2y : e1y;
    const uint32_t acc = res(vun::cop(ax2) * vun::cop(ay2));
    const float pr = vun::cop(res(vun::cop(acc) - vun::cop(sx) * vun::cop(sy)));
    const uint32_t pat = ((fb(pr) & 0x80000000u) != 0 ? 0x20u : 0u) | (pr == 0.0f ? 0x02u : 0u);
    return pat == bits;
}
// orig: (none) (0x002) the bits a strip's test is equal to: (instance's | strip's) - (instance's & strip's), 16 bits
uint32_t cull_bits(uint32_t cs, uint32_t ew) {
    const int16_t a = static_cast<int16_t>(cs), b = static_cast<int16_t>(ew);
    return static_cast<uint16_t>(static_cast<int16_t>(static_cast<int16_t>(a | b) - static_cast<int16_t>(a & b)));
}

// orig: (none) the kicks (at `ranges`) read into ops (tags, A+D, vertices: STQ RGBAQ XYZF2); false: a GS stream of another shape
// (`xaddr`: each vertex's XYZF2 qword in VU memory)
bool parse_kicks(const Kicks& kicks, const std::vector<std::pair<uint32_t, uint32_t>>& ranges, std::vector<Op>& ops, std::vector<std::array<Q4, 3>>& verts, std::string& why,
                 std::vector<uint16_t>* xaddr) {
    for (size_t ki = 0; ki < kicks.size(); ++ki) {
        const auto& pk = kicks[ki];
        const uint32_t at = ranges[ki].first;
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
            o.addr = static_cast<uint16_t>((at + i) & 0x3ff);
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
                    a.addr = static_cast<uint16_t>((at + i) & 0x3ff);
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
                    if (xaddr != nullptr) xaddr->push_back(static_cast<uint16_t>((at + i + 2) & 0x3ff));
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


// orig: (none) the template key's registers: the start, vi2 (the list), the lists' ends (from the buffer before: vi15) and
// kinds. (A template is the buffer's: the kick, its slots, the skeleton from the buffer the start fills, either)
void key_regs(const VUState& st, uint32_t start, std::vector<uint32_t>& r) {
    const int16_t b = st.vi[15];
    r = {start, static_cast<uint16_t>(st.vi[2]), static_cast<uint16_t>(st.vi[5]), static_cast<uint16_t>(st.vi[14])};
    for (int i : {4, 6, 7, 8}) r.push_back(static_cast<uint16_t>(st.vi[static_cast<size_t>(i)] - b));
}

// orig: (none) the trace of an instance draw, on copies of the start's state `st` (layout `L`)
bool tie_trace(const VUState& st, uint32_t start, const Layout& L, vu1::ProgramFn fn, TieTrace& tr) {
    TieTrace* const t = &tr;
    *t = TieTrace{};
    t->start = start;
    key_regs(st, start, t->regs);
    t->l0 = L.l0;
    t->n = L.n;
    auto fail = [&](const std::string& w) {
        t->ok = false;
        t->why = w;
        return false;
    };
    char buf[240];
    // the two tagged runs, and the real one
    Kicks k1, k2, k3;
    std::vector<std::pair<uint32_t, uint32_t>> r1, r2, r3;
    auto s1 = std::make_unique<VUState>(st);
    tag_inputs(*s1, L, 1);
    const auto pre1 = std::make_unique<VUState>(*s1);
    run_start(*s1, start, fn, nullptr, k1, &r1);
    auto s2 = std::make_unique<VUState>(st);
    tag_inputs(*s2, L, 2);
    const auto pre2 = std::make_unique<VUState>(*s2);
    run_start(*s2, start, fn, nullptr, k2, &r2);
    auto s3 = std::make_unique<VUState>(st);
    run_start(*s3, start, fn, nullptr, k3, &r3);
    std::vector<std::array<Q4, 3>> v1, v2, v3;
    std::vector<Op> ops2, ops3;
    std::vector<uint16_t> xa3;
    std::string why;
    if (!parse_kicks(k1, r1, t->ops, v1, why)) return fail(why);
    if (!parse_kicks(k2, r2, ops2, v2, why) || !parse_kicks(k3, r3, ops3, v3, why, &xa3)) return fail(why);
    // (0x002: the culling's ADC words taken off the runs' vertices, the real run's kept to check the culling against)
    std::vector<uint32_t> f3(v3.size());
    for (size_t i = 0; i < v3.size(); ++i) f3[i] = v3[i][2][3];
    if (start == 0x002) {
        Consts kr;
        consts_at(st, L.inst, kr);
        const uint32_t ft = ftoi4(fb(kFogTag));
        for (auto* v : {&v1, &v2, &v3})
            for (auto& x : *v)
                if (x[2][3] == adc_word(v == &v3 ? kr.f : ft)) x[2][3] = v == &v3 ? kr.f : ft;
    }
    if (ops2.size() != t->ops.size() || ops3.size() != t->ops.size() || v1.size() != v2.size() || v1.size() != v3.size() || k1.size() != k2.size() ||
        k1.size() != k3.size())
        return fail("the traces kick otherwise");
    for (size_t i = 0; i < ops2.size(); ++i) {
        const Op &a = t->ops[i], &c = ops2[i], &e = ops3[i];
        if (a.kind != c.kind || a.kind != e.kind || (a.kind != OpKind::Vertex && (a.addr != c.addr || a.addr != e.addr))) return fail("the traces' packets differ");
        if (a.kind == OpKind::Vertex) continue;
        // (the tags and A+D: the skeleton's, as memory held them before the start, in lanes x y z)
        const Q4 m = q4(st.mem.data(), a.addr);
        for (int l = 0; l < 3; ++l)
            if (a.w[static_cast<size_t>(l)] != m[static_cast<size_t>(l)] || c.w[static_cast<size_t>(l)] != m[static_cast<size_t>(l)] ||
                e.w[static_cast<size_t>(l)] != m[static_cast<size_t>(l)])
                return fail("a tag or A+D the start writes");
    }
    t->kicks = static_cast<uint32_t>(k1.size());
    // the sources' tags as the program works them out (run 1: P.w of qword s prime(s), Q 1 / prime(s), P.x 65536 s)
    Consts c1, c2;
    consts_at(*pre1, L.inst, c1);
    consts_at(*pre2, L.inst, c2);
    std::vector<uint32_t> tw(3 * L.n);
    for (uint32_t s = 1; s <= L.n; ++s)
        for (int l = 0; l < 3; ++l) tw[3 * (s - 1) + static_cast<uint32_t>(l)] = w32(pre1->mem.data(), L.l0 + s - 1, l);
    const SlotData d1{tw.data(), nullptr};
    std::vector<uint32_t> qv(L.n + 1);  // run 1's Q per source (plain)
    std::unordered_map<uint32_t, uint32_t> by_y;
    for (uint32_t s = 0; s <= L.n; ++s) {
        qv[s] = q_of(c1, d1, s, false);
        const uint32_t y = ftoi4(mulr(fb(67108864.0f), qv[s]));
        if (by_y.count(y) != 0) return fail("two sources' Q alike");
        by_y[y] = s;
    }
    const uint32_t f1 = ftoi4(fb(kFogTag));
    for (size_t i = 0; i < v1.size(); ++i) {
        KV v;
        const auto& a = v1[i];
        // Y = FTOI4(2^26 Q) names Q's source; X = FTOI4(65536 s Q) the position's
        const auto it = by_y.find(a[2][1]);
        if (it == by_y.end()) {
            std::snprintf(buf, sizeof buf, "kicked vertex %zu: no source's Q gives its Y %08x", i, a[2][1]);
            return fail(buf);
        }
        v.q = static_cast<uint16_t>(it->second);
        const uint32_t Q = qv[v.q];
        const double est = static_cast<double>(static_cast<int32_t>(a[2][0])) / 16.0 / (65536.0 * static_cast<double>(vun::f_of(Q)));
        int ps = -1;
        for (int64_t s = std::max<int64_t>(1, static_cast<int64_t>(est) - 2); s <= static_cast<int64_t>(est) + 2 && s <= static_cast<int64_t>(L.n) && ps < 0; ++s)
            if (ftoi4(mulr(fb(65536.0f * static_cast<float>(s)), Q)) == a[2][0]) ps = static_cast<int>(s);
        if (ps < 0 || a[2][2] != ftoi4(mulr(0, Q))) {
            std::snprintf(buf, sizeof buf, "kicked vertex %zu: no source's position gives its X %08x (Z %08x)", i, a[2][0], a[2][2]);
            return fail(buf);
        }
        v.pos = static_cast<uint16_t>(ps);
        if (a[2][3] != f1) {
            std::snprintf(buf, sizeof buf, "kicked vertex %zu: F %08x not the fog's (%08x)", i, a[2][3], f1);
            return fail(buf);
        }
        if (a[1][1] != 0x41 || a[1][2] != 0x42 || a[1][3] != 0x43 || a[1][0] < 1 || a[1][0] > L.ncol) {
            std::snprintf(buf, sizeof buf, "kicked vertex %zu: its colour %08x %08x %08x %08x not the instance's", i, a[1][0], a[1][1], a[1][2], a[1][3]);
            return fail(buf);
        }
        v.col = static_cast<uint16_t>(a[1][0]);
        // STQ = UV Q1: s = s_uv Q1, t 0, q = (prime(s_uv) - 1) Q1 (Q1 tried the Q's first, then every source's)
        int us = -1, q1s = -1, found = 0;
        for (uint32_t k = 0; k <= L.n + 1 && found < 2; ++k) {
            const uint32_t qs = k == 0 ? v.q : k - 1;
            if (k != 0 && qs == v.q) continue;
            const double e = static_cast<double>(vun::f_of(a[0][0])) / static_cast<double>(vun::f_of(qv[qs]));
            if (!(e > 0.5 && e < static_cast<double>(L.n) + 1.5)) continue;
            for (int64_t s = std::max<int64_t>(1, static_cast<int64_t>(e) - 1); s <= static_cast<int64_t>(e) + 1 && s <= static_cast<int64_t>(L.n); ++s)
                if (mulr(fb(static_cast<float>(s)), qv[qs]) == a[0][0] && mulr(fb(static_cast<float>(prime(static_cast<uint32_t>(s)) - 1)), qv[qs]) == a[0][2]) {
                    if (found == 0 || k == 0) {
                        us = static_cast<int>(s);
                        q1s = static_cast<int>(qs);
                    }
                    ++found;
                }
            if (k == 0 && found != 0) break;  // (the Q's own: taken)
        }
        if (found == 0 || a[0][1] != mulr(0, qv[static_cast<size_t>(q1s)])) {
            std::snprintf(buf, sizeof buf, "kicked vertex %zu: STQ %08x %08x %08x of no source's UV and Q", i, a[0][0], a[0][1], a[0][2]);
            return fail(buf);
        }
        if (found > 1 && q1s != v.q) {
            std::snprintf(buf, sizeof buf, "kicked vertex %zu: STQ of two sources' UV and Q", i);
            return fail(buf);
        }
        v.uv = static_cast<uint16_t>(us);
        v.q1 = static_cast<uint16_t>(q1s);
        t->kv.push_back(v);
    }
    // run 2 (m 4): which sources morph (position A m + B, A the qword before), each vertex's three tried
    std::vector<int8_t> morph(L.n + 1, -1);
    morph[0] = 0;
    const SlotData d2{tw.data(), nullptr};
    for (size_t i = 0; i < v2.size(); ++i) {
        KV& v = t->kv[i];
        const auto& c = v2[i];
        int hits = 0;
        KV best = v;
        for (int h = 0; h < 8; ++h) {
            KV x = v;
            x.pm = (h & 1) != 0;
            x.qm = (h & 2) != 0;
            x.q1m = (h & 4) != 0;
            if ((x.pm && x.pos < 2) || (x.qm && x.q < 2) || (x.q1m && x.q1 < 2)) continue;
            if ((morph[x.pos] >= 0 && morph[x.pos] != x.pm) || (morph[x.q] >= 0 && morph[x.q] != x.qm) || (morph[x.q1] >= 0 && morph[x.q1] != x.q1m)) continue;
            if ((x.pos == x.q && x.pm != x.qm) || (x.pos == x.q1 && x.pm != x.q1m) || (x.q == x.q1 && x.qm != x.q1m)) continue;
            VOut o;
            const Q4 cc = {x.col, 0x41, 0x42, 0x43};
            std::vector<Q4> cv(x.col, cc);
            const SlotData dd{tw.data(), cv.data()};
            kick_vertex(x, c2, dd, o);
            bool same = true;
            for (int l = 0; l < 3; ++l) same = same && o.stq[l] == c[0][static_cast<size_t>(l)] && o.xyzf[l] == c[2][static_cast<size_t>(l)];
            if (same) {
                if (hits == 0) best = x;
                ++hits;
            }
        }
        if (hits == 0) {
            std::snprintf(buf, sizeof buf, "kicked vertex %zu: run 2's of no morphing", i);
            return fail(buf);
        }
        if (hits > 1 && (best.pm || best.qm || best.q1m)) {
            std::snprintf(buf, sizeof buf, "kicked vertex %zu: run 2's of two morphings", i);
            return fail(buf);
        }
        v = best;
        morph[v.pos] = v.pm;
        morph[v.q] = v.qm;
        morph[v.q1] = v.q1m;
    }
    // the Q the program leaves: its last DIV's
    {
        int es = -1;
        for (uint32_t s = 0; s <= L.n && es < 0; ++s)
            if (qv[s] == fb(s1->q)) es = static_cast<int>(s);
        if (es < 0) return fail("the Q the program leaves of no source");
        t->endq = static_cast<uint16_t>(es);
        t->endq_m = false;
        if (es >= 2 && q_of(c2, d2, static_cast<uint32_t>(es), false) != fb(s2->q)) {
            if (q_of(c2, d2, static_cast<uint32_t>(es), true) != fb(s2->q)) return fail("the Q the program leaves of no morphing");
            t->endq_m = true;
        }
    }
    uint32_t maxs = t->endq;
    for (const KV& v : t->kv) {
        maxs = std::max({maxs, static_cast<uint32_t>(v.pos), static_cast<uint32_t>(v.q), static_cast<uint32_t>(v.q1), static_cast<uint32_t>(v.uv)});
        t->ncol = std::max<uint32_t>(t->ncol, v.col);
    }
    // the list's qwords the kicks depend on: up to the highest source, unless poisoning the rest changes the kicks (then all)
    t->ext = maxs;
    if (t->ext < L.n) {
        auto s4 = std::make_unique<VUState>(*pre1);
        for (uint32_t q = L.l0 + t->ext; q < L.l0 + L.n; ++q)
            for (int l = 0; l < 4; ++l) put(*s4, q, l, 0x4b7f00f0u + static_cast<uint32_t>(l));
        Kicks k4;
        run_start(*s4, start, fn, nullptr, k4);
        bool same = k4.size() == k1.size();
        for (size_t i = 0; same && i < k1.size(); ++i) same = k4[i] == k1[i];
        if (!same) t->ext = L.n;
    }
    t->list.resize(16 * static_cast<size_t>(t->ext));
    for (uint32_t q = 0; q < t->ext; ++q) std::memcpy(&t->list[16 * q], &st.mem[((L.l0 + q) & 0x3ff) << 4], 16);
    for (const Op& o : t->ops)
        if (o.kind != OpKind::Vertex) t->skel.emplace_back(static_cast<uint16_t>((o.addr - L.buf) & 0x3ff), q4(st.mem.data(), o.addr));
    {  // (a vertex's three qwords follow its tag, or the vertex before it, in the kick: STQ RGBAQ XYZF2)
        uint32_t at = 0;
        for (const Op& o : t->ops) {
            if (o.kind != OpKind::Vertex) {
                at = o.addr + 1u;
                continue;
            }
            t->rgbaq.emplace_back(static_cast<uint16_t>((at + 1u - L.buf) & 0x3ff), t->kv[o.kv].col);
            at += 3;
        }
    }
    // the template's list (real), checked on the real run: its kicks worked out from the template as the program kicked them
    t->lw.resize(3 * static_cast<size_t>(maxs));
    for (uint32_t s = 1; s <= maxs; ++s)
        for (int l = 0; l < 3; ++l) t->lw[3 * (s - 1) + static_cast<uint32_t>(l)] = w32(st.mem.data(), L.l0 + s - 1, l);
    {
        Consts k;
        consts_at(st, L.inst, k);
        std::vector<Q4> col(t->ncol);
        for (uint32_t c = 0; c < t->ncol; ++c) col[c] = q4(st.mem.data(), L.inst + kInstColours + c);
        const SlotData d{t->lw.data(), col.data()};
        for (size_t i = 0; i < v3.size(); ++i) {
            VOut o;
            kick_vertex(t->kv[i], k, d, o);
            bool same = true;
            for (int l = 0; l < 3; ++l) same = same && o.stq[l] == v3[i][0][static_cast<size_t>(l)];
            for (int l = 0; l < 4; ++l) same = same && o.rgba[l] == v3[i][1][static_cast<size_t>(l)] && o.xyzf[l] == v3[i][2][static_cast<size_t>(l)];
            if (!same) {
                std::snprintf(buf, sizeof buf, "the real run: kicked vertex %zu not what its sources give", i);
                return fail(buf);
            }
        }
        if (q_of(k, d, t->endq, t->endq_m) != fb(s3->q)) return fail("the real run: the Q it leaves not the last DIV's");
        // (0x002) the culling's table (VU1 qwords 30..: the strips' count, per strip its end x, start z, bits w; the qword after
        // them the loop loads too), each strip's triangles' closing vertices; checked on the real run's ADC words
        t->cull.assign(t->kv.size(), {});
        if (start == 0x002) {
            const uint8_t* m = st.mem.data();
            const uint32_t cnt = w32(m, 30, 0) & 0xffff;
            if (cnt == 0 || cnt > 200) return fail("a culling table of no strips");
            for (uint32_t q = 30; q <= 31 + cnt; ++q) t->cullq.push_back(q4(m, q));
            std::unordered_map<uint32_t, uint16_t> at;  // (a kicked vertex's XYZF2, buffer-relative)
            for (size_t i = 0; i < xa3.size(); ++i) at[(xa3[i] - L.buf) & 0x3ff] = static_cast<uint16_t>(i);
            for (uint32_t j = 0; j < cnt; ++j) {
                const Q4& e = t->cullq[1 + j];
                const uint32_t x = e[0] & 0xffff, z = e[2] & 0xffff, ew = e[3] & 0xffff;
                if (x <= z + 9 || (x - z - 9) % 6 != 0) return fail("a culling strip of another length");
                const uint32_t ntri = (x - z - 9) / 3;
                for (uint32_t tr = 0; tr < ntri; ++tr) {
                    const uint32_t sa = z + 3 + 3 * tr;
                    const auto ia = at.find(sa), ib = at.find(sa + 3), ic = at.find(sa + 6);
                    if (ia == at.end() || ib == at.end() || ic == at.end()) return fail("a culled triangle's vertex not kicked");
                    TieTrace::Cull& c = t->cull[ic->second];
                    if (c.on) return fail("a vertex two strips' triangles close");
                    c.on = true;
                    c.odd = (tr & 1) != 0;
                    c.a = ia->second;
                    c.b = ib->second;
                    c.ew = static_cast<uint16_t>(ew);
                    ++t->culls;
                }
            }
            for (size_t i = 0; i < v3.size(); ++i) {
                const TieTrace::Cull& c = t->cull[i];
                bool adc = false;
                if (c.on) {
                    VOut a, b2, cc;
                    kick_vertex(t->kv[c.a], k, d, a);
                    kick_vertex(t->kv[c.b], k, d, b2);
                    kick_vertex(t->kv[i], k, d, cc);
                    adc = cull_test(c.odd, cull_bits(k.cs, c.ew), a.xyzf[0], a.xyzf[1], b2.xyzf[0], b2.xyzf[1], cc.xyzf[0], cc.xyzf[1]);
                }
                if (f3[i] != (adc ? adc_word(k.f) : k.f)) {
                    std::snprintf(buf, sizeof buf, "the real run: kicked vertex %zu's F %08x not the culling's (%s)", i, f3[i], adc ? "culled" : "kept");
                    return fail(buf);
                }
            }
        }
    }
    // what the kicks read of each qword's x y z
    t->role.assign(maxs + 1, 2);
    for (const KV& v : t->kv) t->role[v.uv] = 1;
    auto fixed = [&](uint32_t s, bool morph) {
        t->role[s] = 0;
        if (morph && s >= 2) t->role[s - 1] = 0;  // (A, the qword before)
    };
    for (const KV& v : t->kv) {
        fixed(v.pos, v.pm);
        fixed(v.q, v.qm);
        fixed(v.q1, v.q1m);
    }
    fixed(t->endq, t->endq_m);
    t->role[0] = 0;
    {  // (the qwords of no source: their x y z poisoned, the kicks the same, else such a qword is kept in the identity; all of
       // them at once, then one by one)
        auto poisoned = [&](uint32_t only) {
            auto s5 = std::make_unique<VUState>(*pre1);
            bool any = false;
            for (uint32_t s = 1; s <= maxs; ++s)
                if (t->role[s] == 2 && (only == 0 || s == only)) {
                    any = true;
                    for (int l = 0; l < 3; ++l) put(*s5, L.l0 + s - 1, l, 0x4b7f00f0u + static_cast<uint32_t>(l));
                }
            if (!any) return false;
            Kicks k5;
            run_start(*s5, start, fn, nullptr, k5);
            return k5 != k1;
        };
        if (poisoned(0)) {
            for (uint32_t s = 1; s <= maxs; ++s)
                if (t->role[s] == 2 && poisoned(s)) t->role[s] = 0;
        }
    }
    t->wonly.assign(t->ext + 1, 0);
    for (uint32_t s = 1; s <= maxs && s <= t->ext; ++s) t->wonly[s] = t->role[s] == 2;
    t->ok = true;
    return true;
}

// orig: (none)
void tie_draw_of(const TieTrace& t, uint16_t setup, uint32_t buf, mrpw::TieDraw& d) {
    d = mrpw::TieDraw{};
    d.setups = {setup};
    d.starts = t.start == 0x002 ? 2 : 1;
    d.regs = t.regs;
    d.l0 = t.l0;
    d.n = t.n;
    d.ext = t.ext;
    d.list = t.list;
    d.wonly = t.wonly;
    for (const auto& [off, q] : t.skel) d.skel.push_back({off, q});
    d.cullq.assign(t.cullq.begin(), t.cullq.end());
    for (const Op& o : t.ops) {
        mrpw::Op w;
        if (o.kind == OpKind::Vertex) {
            w.kind = mrpw::OpKind::Vertex;
            w.index = o.kv;
        } else {
            w.kind = o.kind == OpKind::Tag ? mrpw::OpKind::Tag : mrpw::OpKind::Texture;
            w.index = static_cast<uint16_t>(((o.addr - buf) & 0x3ffu) | (o.first ? 0x8000u : 0u));  // (bit 15: a kick's first qword)
            w.tag[0] = o.w[0] | static_cast<uint64_t>(o.w[1]) << 32;
            w.tag[1] = o.w[2] | static_cast<uint64_t>(o.w[3]) << 32;
        }
        d.ops.push_back(w);
    }
    for (size_t i = 0; i < t.kv.size(); ++i) {
        const KV& v = t.kv[i];
        mrpw::TieKickVertex k;
        k.pos = v.pos;
        k.q = v.q;
        k.q1 = v.q1;
        k.uv = v.uv;
        k.colour = v.col;
        k.morph = static_cast<uint8_t>((v.pm ? 1 : 0) | (v.qm ? 2 : 0) | (v.q1m ? 4 : 0));
        if (i < t.cull.size() && t.cull[i].on) {
            const TieTrace::Cull& c = t.cull[i];
            k.cull = static_cast<uint8_t>(1 | (c.odd ? 2 : 0));
            k.cull_a = c.a;
            k.cull_b = c.b;
            k.cull_bits = c.ew;
        }
        d.verts.push_back(k);
    }
    d.kicks = t.kicks;
    d.ncol = t.ncol;
    d.endq = t.endq;
    d.endq_morph = t.endq_m ? 1 : 0;
    d.kick_ok = t.ok;
    d.kick_note = t.why;
}

// orig: (none)
bool tie_same_but_start(const mrpw::TieDraw& a, const mrpw::TieDraw& b) {
    if (a.regs.size() != b.regs.size() || a.regs.empty() || !std::equal(a.regs.begin() + 1, a.regs.end(), b.regs.begin() + 1)) return false;
    if (a.l0 != b.l0 || a.n != b.n || a.ext != b.ext || a.chain != b.chain || a.list != b.list || a.wonly != b.wonly || a.kicks != b.kicks || a.ncol != b.ncol ||
        a.endq != b.endq || a.endq_morph != b.endq_morph || a.kick_ok != b.kick_ok || !a.kick_ok)
        return false;
    if (a.skel.size() != b.skel.size() || a.ops.size() != b.ops.size() || a.verts.size() != b.verts.size()) return false;
    for (size_t i = 0; i < a.skel.size(); ++i)
        if (a.skel[i].off != b.skel[i].off || a.skel[i].w != b.skel[i].w) return false;
    for (size_t i = 0; i < a.ops.size(); ++i)
        if (a.ops[i].kind != b.ops[i].kind || a.ops[i].index != b.ops[i].index || a.ops[i].tag[0] != b.ops[i].tag[0] || a.ops[i].tag[1] != b.ops[i].tag[1]) return false;
    for (size_t i = 0; i < a.verts.size(); ++i) {
        const auto &x = a.verts[i], &y = b.verts[i];
        if (x.pos != y.pos || x.q != y.q || x.q1 != y.q1 || x.uv != y.uv || x.colour != y.colour || x.morph != y.morph) return false;
    }
    return true;
}

// orig: (none)
mrpw::TieDraw tie_draw_as(const mrpw::TieDraw& d, uint32_t start) {
    mrpw::TieDraw v = d;
    v.starts = start == 0x002 ? 2 : 1;
    if (!v.regs.empty()) v.regs[0] = start;
    if (start != 0x002) {
        v.cullq.clear();
        for (auto& k : v.verts) k.cull = 0, k.cull_a = k.cull_b = k.cull_bits = 0;
    }
    return v;
}

}  // namespace rac3::mrpt
