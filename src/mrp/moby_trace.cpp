// See moby_trace.h (moved out of moby_draw_mrp.cpp, unchanged, for the setup's exporter to trace as the game does).
#include <mrp/moby_trace.h>

#include <algorithm>
#include <cstdio>
#include <memory>

namespace rac3::mrpm {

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

// orig: (none) the trace of the draw start at base `b`, on copies of the start's state `st`
bool moby_trace(const VUState& st, uint32_t start, uint32_t b, vu1::ProgramFn fn, MobyTrace& tr) {
    MobyTrace* const t = &tr;
    *t = MobyTrace{};
    t->start = start;
    auto fail = [&](const std::string& w) {
        t->ok = false;
        t->why = w;
        return false;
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
    t->ok = true;
    return true;
}

// orig: (none)
void moby_trace_record(const MobyTrace& t, mrp::Packet& p) {
    p.ops.clear();
    p.verts.clear();
    p.deps.clear();
    for (const Op& o : t.ops) {
        mrp::KickOp k;
        k.kind = o.kind == OpKind::Tag ? mrp::KickKind::Tag : o.kind == OpKind::Ad ? mrp::KickKind::Ad : mrp::KickKind::Vertex;
        k.first = o.first;
        k.vertex = o.kv;
        if (o.kind != OpKind::Vertex) k.qword = o.w;
        p.ops.push_back(k);
    }
    for (const KV& v : t.kv) {
        mrp::KickVertex k;
        k.pos = v.pos;
        k.pord = v.pord;
        k.q = v.q;
        k.qord = v.qord;
        k.col = v.col;
        k.uv = v.uv;
        k.q1 = v.q1;
        k.q1ord = v.q1ord;
        k.q2 = v.q2;
        k.q2ord = v.q2ord;
        k.two = v.two;
        k.adc = v.adc;
        p.verts.push_back(k);
    }
    for (const MobyTrace::Dep& d : t.deps) p.deps.push_back({d.qw, d.mask, d.w});
    p.kicks = t.kicks;
    p.endq = t.endq;
    p.endq_ord = t.endq_ord;
    p.kicks_ok = t.ok;
    p.kicks_note = t.why;
}

}  // namespace rac3::mrpm
