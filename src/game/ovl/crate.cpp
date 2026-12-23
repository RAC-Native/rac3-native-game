#include <array>
#include <game/ovl/crate.h>
#include <rac/logic/crate_fields.h>
#include <rac/ps2/dispatch_replace.h>

namespace rac3 {
namespace {
// The level's own copy of the class entry, before the pointer override.
std::array<TrFn, kFrontAgain> originals{};
eer::TrRet entry(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0,
                 float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    return dispatch_hook(kCrateUpdate, originals[dispatch_overlay()], a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16,
                         f17, f18, f19);
}

// L1 33a5c0, 33ae40 and 33b0d0. The links move to +d0, after the
// optional initializer at +b0 and the movement vector at +c0.
struct Game : logic::CrateFields {
    static constexpr moby::Field<uint16_t> top_flags{0x4e};
    static constexpr uint32_t kQuarterTurn = 0x3fc90fdb, kKill = 0x02000000;
    static constexpr uint32_t kLinks = 0xd0, kSlots = 0x1d4ca8, kPaths = 0x21f740;
    static uint32_t at(uint32_t ref) { return lv_addr(ref); }
    static uint32_t frame() { return ee_read<uint32_t>(LV(0x1dfbc0)); }
    static Path path(int i) { return {ee_read<uint32_t>(at(kPaths) + 4 * i)}; }
    struct Calls;
};
static_assert(Game::kSize == 0x100 && Game::kLinks + 0x24 == 0xf4 && Game::top_flags.offset == 0x4e);
using Box = moby::Moby<Game>;
using Vars = logic::Crate<Game>::Vars;
struct LocalCrate final : logic::CrateBehaviour<Game> {
    using logic::CrateBehaviour<Game>::Hit;
    void update(Object m, Calls& c) const override;
    static void start(Object m, Calls& calls) { initialize(m, calls); }
};

// Add xyz on the VU, preserving w, including the status and the two live
// vectors.
void add_xyz(uint32_t dst, uint32_t other) {
    eer::lqc2_(2, other);
    eer::lqc2_(1, dst);
    eer::cop2_fmac<1, 4, false>(1, 2, 1, 7);
    eer::sqc2_(dst, 1);
}

constexpr uint32_t kInit = 0x33ae40, kSettle = 0x33b0d0;
struct Game::Calls : logic::CrateStack<Game> {
    OrigRegs& r;
    uint32_t sp;
    explicit Calls(OrigRegs& regs) : r(regs), sp(ee_stack_ptr()) {}
    // Each adapter owns its transient EE frame. The behaviour itself is
    // stateless.
    struct Frame {
        Calls& c;
        EeFrame frame;
        uint32_t parent;
        int offset, count;
        Frame(Calls& calls, int size, int base, int n) : c(calls), frame(size), parent(c.sp), offset(base), count(n) {
            c.sp = frame.sp;
            for (int i = 0; i < n; ++i)
                frame.save(base + 8 * i, c.r.r[R_S0 + i]);
            frame.save(base + 8 * n, c.r.r[R_RA]);
        }
        ~Frame() {
            for (int i = 0; i < count; ++i)
                c.r.set64(R_S0 + i, ee_read<uint64_t>(c.sp + offset + 8 * i));
            c.r.set64(R_RA, ee_read<uint64_t>(c.sp + offset + 8 * count));
            c.sp = parent;
            c.r.set(R_SP, parent);
        }
    };
    void args(std::initializer_list<uint32_t> words) {
        int i = R_A0;
        for (auto word : words)
            r.set(i++, word);
    }
    // Return PCs are offsets from the containing routine. The masks are the
    // registers live across each helper call, as in the other level ports.
    uint32_t call(uint32_t fn, uint32_t off, uint32_t mask, std::initializer_list<uint32_t> words = {},
                  uint32_t base = kCrateUpdate) {
        args(words);
        const uint32_t ra = lv_addr(base) + off;
        const bool query = fn == 0x3f8448 || fn == 0x3fb1d0;
        if (base == kCrateUpdate) {
            if (query)
                r.hook(fn, ra, mask);
            else
                r.tr(fn, ra, mask);
        } else {
            // In the initializer and settlement, a0..t3 travel as arguments.
            // Their exchange slots stay live across native group iterators and
            // collision queries. OrigRegs::call would publish the local loop
            // constants there and then read them back as the helper's results.
            std::array<eer::Q128, 8> saved;
            for (int i = 0; i < 8; ++i) saved[i] = eer::g_xr[R_A0 + i];
            r.call(ra, mask, [&] {
                for (int i = 0; i < 8; ++i) eer::g_xr[R_A0 + i] = saved[i];
                const auto invoke = query ? dispatch_hook_call : dispatch_tr;
                return invoke(query ? fn : lv_addr(fn), r.r[R_A0].lo, r.r[R_A1].lo, r.r[R_A2].lo, r.r[R_A3].lo, r.r[R_T0].lo,
                              r.r[R_T1].lo, r.r[R_T2].lo, r.r[R_T3].lo, r.f0, r.fa[0], r.fa[1], r.fa[2], r.fa[3], r.fa[4],
                              r.fa[5], r.fa[6], r.fa[7]);
            });
        }
        return r.w(R_V0);
    }
    void init(Box m, Vars p) {
        r.set(R_A0, m.address());
        r.set(R_RA, LV(kCrateUpdate) + 0x74);
        r.as_callee(kInit, 0x03c6f00a, 0x0380ffea, [&] {
            Frame frame(*this, 0xe0, 0xa0, 7);
            r.set(R_S4, m.address());
            r.set(R_S3, p.address());
            r.set(R_A0, 0x19e1);
            if (ee_read<int32_t>(p.address() + 0xb0) > 0) {
                const auto fn = ee_read<uint32_t>(call(0x438468, 0x40, 0x40, {0x19e1, 0x6c}, kInit));
                ee_write<uint8_t>(p.address() + 0xbe, 7);
                ee_write<int32_t>(p.address() + 0xb0, -1);
                r.set(R_V1, -1);
                args({m.address(), fn});
                r.call(LV(kInit) + 0x5c, 0x03ffffff, [&] {
                    return dispatch_tr(fn, r.r[R_A0].lo, r.r[R_A1].lo, r.r[R_A2].lo, r.r[R_A3].lo, r.r[R_T0].lo, r.r[R_T1].lo,
                                       r.r[R_T2].lo, r.r[R_T3].lo, r.f0, r.fa[0], r.fa[1], r.fa[2], r.fa[3], r.fa[4], r.fa[5],
                                       r.fa[6], r.fa[7]);
                });
                return;
            }
            LocalCrate::start(m, *this);
            if (m.kind() == 511) r.set(R_V0, 100);
            if (!has_slot(m.kind()) && m.kind() != 506) r.set(R_V1, m.kind());
        });
    }
    void clear_motion(uint32_t v) { ee_write(v, Quad{}); }
    void place(Box m, Vars p) {
        r.set(R_S5, m.position());
        if (!ee_read<uint32_t>(LV(0x1d673c))) return;
        m.flags() = m.flags() | 0x100;
        r.set(R_S6, m.basis());
        call(0x44df40, 0xf8, 2, {m.position(), sp, 0}, kInit);
        r.set(R_S0, m.up());
        call(0x44e358, 0x10c, 0x48, {m.basis(), sp, sp + 16}, kInit);
        const auto from = sp + 0x40, to = sp + 0x50;
        r.set(R_S2, from);
        r.fa[0] = 0.5f;
        call(0x40c0f0, 0x124, 0, {from, m.up()}, kInit);
        r.set(R_S1, to);
        r.fa[0] = -4;
        call(0x40c0f0, 0x13c, 2, {to, m.up()}, kInit);
        add_xyz(from, m.position());
        add_xyz(to, m.position());
        if (call(0x3f8448, 0x170, 0x03feffe2, {from, to, 2, m.address(), 0}, kInit)) {
            r.set(R_S0, sp + 0x60);
            const auto point = ee_read<eer::Q128>(LV(0x1eaaa0));
            r.r[R_V1] = point;
            ee_write(m.position(), point);
            call(0x44df40, 0x198, 2, {m.position(), sp + 0x60, 0}, kInit);
            call(0x44e358, 0x1a8, 0x62, {m.basis(), sp + 0x60, sp + 0x70}, kInit);
        }
        p.unknown_2c() = 1;
    }
    uint32_t companion(Box m, bool alt) {
        const auto base = logic::Crate<Game>::vars(m).address();
        r.set(R_V1, m.kind());
        return call(
            0x3015f0, alt ? 0x24c : 0x224, 0x7fea,
            {m.address(), alt, ee_read<uint32_t>(base + 0x134), ee_read<uint32_t>(base + 0x138), ee_read<uint32_t>(base + 0x13c)},
            kInit);
    }
    void special_companion(Box m, Vars p) {
        r.set(R_V0, 506);
        r.set(R_V1, m.kind());
        if (m.kind() == 506) p.companion() = call(0x3d3150, 0x264, 0, {m.address()}, kInit);
    }
    void settle(Box m) {
        r.set(R_V1, 1);
        r.set(R_A0, m.address());
        r.set(R_RA, LV(kInit) + 0x1e4);
        r.as_callee(kSettle, 0x03f6f00a, 0x7fe2, [&] {
            Frame frame(*this, 0x90, 0x50, 6);
            settling = true;
            logic::Crate<Game>::crate_settle(m, *this);
            settling = false;
        });
    }
    bool settling = false, alone = false;
    int pass = 0;
    void begin_settle(Box m) {
        alone = m.group() == 0xff;
        stack_cursor(m.address());
        r.set(R_S0, logic::Crate<Game>::vars(m).address());
        call(0x438468, 0x34, 0x60, {0x19e1, 0x6c}, kSettle);
        r.set(R_S3, m.group());
        r.set(R_V1, 0xff);
    }
    void stack_cursor(uint32_t m) {
        ee_write(sp + 0x40, m);
        if (pass == 2 && m) r.set(R_S0, logic::Crate<Game>::vars(Box(m)).address());
        if (pass == 2 && !m) finish_walk();
    }
    int rand_mod(uint32_t n) { return call(0x440848, alone ? 0x68 : 0x284, 0x1f00, {n}, kSettle); }
    float angle_add(float a, float b) {
        r.set(R_AT, kQuarterTurn);
        r.fa[0] = a;
        r.fa[1] = b;
        call(0x40cec8, alone ? 0xb0 : 0x2cc, 2, {}, kSettle);
        return r.f0;
    }
    void retire(Box m) {
        if (settling)
            call(0x33ca98, alone ? 0x110 : 0x328, alone ? 0x0300fc44 : 0x0300ff0a, {m.address(), 1}, kSettle);
        else
            call(0x33ca98, 0x50c, 0x0300ffe4, {m.address(), 1});
    }
    bool is_crate(uint32_t a, logic::CrateCheck site) {
        using enum logic::CrateCheck;
        constexpr uint32_t returns[] = {0x78, 0x94, 0x1c8, 0x264, 0x3e0, 0x448, 0x490, 0x504, 0x7c0, 0x7f0};
        if (site == Member || site == Bottom) r.set(R_S0, logic::Crate<Game>::vars(Box(a)).address());
        if (site == Link) r.set(R_S0, logic::Crate<Game>::vars(Box(hit())).address());
        return call(0x447ca0, returns[static_cast<unsigned>(site)], site == GroupHit ? 0x10 : 0, {a}, settling ? kSettle : kInit);
    }
    bool platform_data(uint32_t a) { return call(0x449388, alone ? 0x1e8 : 0x590, 0, {a}, kSettle); }
    uint32_t hit() { return ee_read<uint32_t>(LV(0x1eaa80) + 0x18); }
    float hit_z() { return r.f0 = ee_read<float>(LV(0x1eaa80) + 0x28); }
    bool ray_down(Box m, float dz, bool second) {
        const auto from = sp + (second ? 32 : 0);
        ray(m, from, dz);
        r.set(R_AT, std::bit_cast<uint32_t>(0.1f));
        r.r[R_V0] = ee_read<eer::Q128>(m.position());
        if (!second) {
            r.r[R_V1] = r.r[R_V0];
            r.set(R_T1, m.address());
        } else
            r.set(R_V1, m.address());
        r.f0 = dz;
        const auto result = call(0x3f8448,
                                 second  ? 0x570
                                 : alone ? 0x190
                                         : 0x3ac,
                                 second  ? 0x03ffffea
                                 : alone ? 0x03cdffe2
                                         : 0x03fffffa,
                                 {from, from + 16, 2, 0, 0}, kSettle);
        if (result) {
            r.set(R_S1, LV(0x1eaa80));
            if (pass == 1) r.set(R_S2, LVHI(0x1eaa80));
        }
        return result;
    }
    void attach(Box m, uint32_t target, uint32_t pos, uint32_t angles, bool single) {
        call(0x4498a0, single ? 0x21c : 0x5c0, single ? 0xf70a : 0xf702,
             {ee_read<uint32_t>(sp + 0x44), target, m.position(), m.angles(), pos, angles}, kSettle);
    }
    void add_up(Box a, Box b) { add_xyz(a.position(), b.up()); }
    void invalid_link() {}
    void distance(Box a, Box b) { call(0x40bfb0, 0x808, 0, {a.position(), b.position()}, kSettle); }
    uint32_t cursor(int slot, uint32_t arg, bool start, uint32_t off, uint32_t mask) {
        const auto addr = sp + 0x40 + 4 * slot;
        call(start ? 0x442b10 : 0x442bf8, off, mask, {addr, arg, 0, 0}, kSettle);
        const auto a = ee_read<uint32_t>(addr);
        r.set(R_V1, a);
        return a;
    }
    uint32_t first(int slot, uint32_t group) {
        ++pass;
        r.set(R_S5, sp + 0x40);
        const auto a = cursor(slot, group, true,
                              pass == 1   ? 0x244
                              : pass == 2 ? 0x4e8
                                          : 0x7a8,
                              pass == 1   ? 0x72a
                              : pass == 2 ? 0x702
                                          : 0x722);
        r.set(R_S4, sp + 0x44);
        return a;
    }
    // The stack walk leaves its path sentinels in the register exchange.
    void finish_walk() {
        r.set(R_AT, 0x3f800000);
        r.set(R_T0, 0x11);
        r.set(R_T1, 0x111);
        r.set(R_T2, 3);
        r.set(R_T3, 1);
        r.set(R_T4, LVHI(0x21f740));
        r.set(R_T5, 512);
        r.set(R_T6, 501);
        r.set(R_T7, 0xff);
    }
    uint32_t next(int slot, uint32_t a) {
        if (pass == 1) return cursor(slot, a, false, 0x4c8, 0x702);
        if (pass == 2) {
            return cursor(slot, a, false, 0x788, 0x702);
        }
        if (slot == 0) return cursor(0, a, false, 0x83c, 0x702);
        const bool first_pair = ee_read<uint32_t>(sp + 0x40) == a;
        return cursor(slot, a, false, first_pair ? 0x7d8 : 0x81c, first_pair ? 0x70a : 0x702);
    }
    bool moving(uint32_t v) {
        call(0x40bef8, 0xb8, 0, {v, v});
        return r.f0 > 0;
    }
    void stack(Box m) { call(0x33c4d0, 0xd8, 0x03c0ff8a, {m.address()}); }
    uint32_t take_hit(Box m) { return call(0x444358, 0x100, 0x180, {m.address(), 0x0b030001, 0}); }
    void initial_state(Box) {} // only initialized on entry
    int state = 0;
    uint32_t damage = 0;
    void enter_state(Box m, uint32_t h, bool killed) {
        state = m.state();
        damage = h;
        r.set(R_S0, h);
        r.set(R_S4, killed);
        r.set(R_A0, state - 1);
        r.set(R_V0, LVHI(0x2bebf0));
        r.set(R_V1, 0);
        if (state < 1 || state > 6) return;
        const auto table = LV(0x2bebf0) + 4 * (state - 1);
        r.set(R_V1, table);
        r.set(R_A0, ee_read<uint32_t>(table));
        if (state == 2) {
            uint32_t timer = m.timer() - 1u;
            r.set(R_V0, (timer & 255) == 255 ? 1 : timer);
            r.set(R_A0, timer & 255);
            r.set(R_V1, 255);
        } else if (state == 3) {
            r.set(R_V1, m.kind());
            r.set(R_A0, m.address());
        } else if (state == 5) {
            r.set(R_A1, m.timer() ? m.timer() : 179);
        } else if (state == 6) {
            auto p = logic::Crate<Game>::vars(m);
            r.set(R_S0, 255);
            r.set(R_V1, p.delay());
            r.set(R_V0, p.age() + 1);
        }
    }
    bool reset_age(Box m) {
        const bool reset = call(0x452ec8, 0x158, 0, {m.address()});
        r.set(R_V0, 505);
        r.set(R_V1, m.kind());
        r.set(R_A1, uint16_t(m.kind()));
        return reset;
    }
    uint32_t hero(uint32_t offset) { return ee_read<uint32_t>(0x1a4be0 + offset); }
    bool hero_touches(Box m) {
        r.set(R_V1, 0x1a4be0);
        r.set(R_A0, 0x1a0000);
        r.set(R_V0, 0x1a4be0);
        return touches(m, 0x1a4be0, 0x290, 0x538);
    }
    int hero_substate() {
        const auto value = hero(0x25cc);
        r.set(R_V1, value);
        r.set(R_A0, state == 1 ? 15 : 22);
        if (state == 1) {
            damage = 0; // contact takes precedence over the pending hit
            r.set(R_V0, 5);
        }
        return value;
    }
    bool breaks(Box m, LocalCrate::Hit h) {
        r.set(R_V0, 255);
        r.f0 = 0;
        r.set(R_V1, 505);
        r.set(R_A0, 1);
        if (m.kind() == 502 && !(h.kind() & 0x20000) && h.source().kind() != 505) {
            r.set(R_A0, 0);
            return false;
        }
        if (m.kind() != 504) return true;
        if (!h.source().address()) return false;
        const auto source = h.source().kind();
        r.set(R_V1, source);
        if (source != 71 && source != 0) return false;
        r.set(R_V1, ee_read<uint32_t>(0x1a5e08));
        r.set(R_A0, 9);
        return r.w(R_V1) == 9;
    }
    void destroy(Box m, bool contact, uint32_t h, uint32_t off, uint32_t mask) {
        call(0x33be30, off, off == 0x810 ? 0x0300ffea : 0x0380ffea, {m.address(), contact, h});
        call(0x33b940, off + 8, mask, {m.address()});
        if (h) r.set(R_V0, 255);
    }
    void break_on_contact(Box m) { destroy(m, true, 0, 0x1e0, 0x0300ffe2); }
    void break_on_hit(Box m, uint32_t h) {
        if (m.kind() == 504)
            destroy(m, false, h, 0x30c, 0x0300ffaa);
        else
            destroy(m, false, h, 0x32c, 0x0300ffc2);
    }
    void blow_up(Box m) { destroy(m, true, 0, 0x810, 0xfe2); }
    void blast(Box m, Vars p) {
        const auto center = sp + 0x40, record = sp + 0x10;
        blast_record(m, record);
        r.set(R_S3, center);
        r.set(R_S0, record);
        r.set(R_AT, 0x3f000000);
        r.f0 = 2;
        r.fa[0] = 0.5f;
        call(0x40c0f0, 0x3b8, 0, {center, m.up()});
        add_xyz(center, m.position());
        r.set(R_AT, 0x41a00000);
        r.f0 = 20;
        r.set(R_V1, p.blast_age());
        const float radius = eer::fpu_div(float(p.blast_age()), 20);
        ee_write(record + 0x14, 0x30001u);
        r.fa[0] = radius + radius;
        call(0x3fb1d0, 0x410, 0x03feff00, {center, 16, m.address(), record});
        r.set(R_AT, 0x40400000);
        r.set(R_S0, 0x1a4be0);
        r.set(R_V1, 0x30000);
        ee_write(record + 0x14, 0x30000u);
        r.fa[0] = radius * 3;
        const auto count = call(0x3fb1d0, 0x440, 0x03ffff0a, {center, 16, hero(0x25c0), 0});
        r.set(R_A3, count);
        r.set(R_A2, LVHI(0x1eeb00));
        if (count) {
            ee_write<int32_t>(sp, -1);
            r.set(R_AT, 0x40800000);
            r.fa[0] = 4;
            r.fa[1] = r.fa[2] = 1;
            call(0x4445e0, 0x488, 0x8fca, {m.address(), center, LV(0x1eeb00), count, hero(0x25c0), 0x10000, 0, 0x30000});
        }
        r.set(R_V0, 255);
    }
    void hide(Box m) {
        r.set(R_V0, m.flags());
        call(0x4a6df8, 0x4c0, 0, {m.address(), 1});
        r.set(R_A0, 255);
        r.set(R_V1, logic::Crate<Game>::vars(m).delay());
        r.set(R_V0, 255);
    }
    uint8_t respawn_time() {
        const auto delay = call(0x440878, 0x4fc, 0x1f00, {30, 60});
        r.set(R_V0, 255);
        return delay;
    }
    bool off_screen(Box m) {
        r.r[R_V0] = ee_read<eer::Q128>(m.position());
        top(m, sp + 16);
        r.f0 = ee_read<float>(sp + 24);
        r.set(R_V1, m.radius());
        r.set(R_AT, 0x3f800000);
        r.fa[0] = m.radius();
        const auto result = call(0x40d0c0, 0x56c, 0x22, {sp + 16});
        r.set(R_V1, -1);
        r.set(R_V0, 255);
        return result == 0xffffffffu;
    }
    void prepare_respawn(Box m) { m.unknown_0x7f() = 0; }
    void show(Box m) {
        call(0x441fb8, 0x5a4, 0x80, {m.address(), 1, 0xffffffffu});
        r.set(R_V1, (m.flags() & 0xffbe) | visible_flags(m));
        r.set(R_A0, m.class_record());
        r.set(R_V0, m.class_collision());
    }
    uint16_t visible_flags(Box m) { return m.class_flags() & 0x1000; }
    uint32_t respawn_first(Box m) {
        r.set(R_S4, sp + 0x50);
        call(0x442b10, 0x63c, 0x700, {sp + 0x50, m.group(), 0, 0});
        r.set(R_S0, 1);
        r.set(R_V1, ee_read<uint32_t>(sp + 0x50));
        return r.w(R_V1);
    }
    uint32_t respawn_next(uint32_t a) {
        call(0x442bf8, 0x6ac, 0x702, {sp + 0x50, a, 0, 0});
        r.set(R_V1, ee_read<uint32_t>(sp + 0x50));
        return r.w(R_V1);
    }
    float distance_xy(Box a, Box b) {
        r.set(R_AT, 0x3dcccccd);
        call(0x40bfe8, 0x668, 0, {a.position(), b.position()});
        return r.f0;
    }
    float floor(Box m) {
        r.set(R_AT, 0x3f000000);
        r.fa[0] = 0.5f;
        call(0x443140, 0x6dc, 0x03a7ffe2, {m.position(), 0, 0});
        r.set(R_A0, m.class_record());
        r.set(R_V1, m.class_collision());
        r.set(R_V0, 255);
        return r.f0;
    }
    bool countdown(uint32_t addr) {
        const bool result = call(0x40baf0, state == 4 ? 0x838 : 0x580, state == 4 ? 0 : 2, {addr});
        if (state == 4) r.set(R_V1, 1);
        r.set(R_V0, 255);
        return result;
    }
    uint8_t short_fuse() {
        if (state == 1) {
            r.f0 = 0;
            r.set(R_A0, 0x20000);
            r.set(R_V1, 0);
        }
        r.set(R_AT, 0x41700000);
        r.fa[0] = 5;
        r.fa[1] = 15;
        call(0x4408c0, state == 1 ? 0x298 : 0x754, 0x1f02);
        const uint8_t timer = std::bit_cast<uint32_t>(eer::cvt_w(r.f0));
        if (state == 5) r.set(R_A1, timer);
        return timer;
    }
    void beep(Box m) {
        r.set(R_V1, 60);
        call(0x4a7200, 0x794, 0x1fe2, {1, 32, m.address()});
    }
    void flash(Box m) { call(0x438908, 0x7cc, 0xe0, {m.address(), 200, 64, 64}); }
};

void LocalCrate::update(Object m, Calls& c) const {
    auto& r = c.r;
    const auto p = logic::Crate<Game>::vars(m);
    r.set(R_S1, m.address());
    r.set(R_S2, p.address());
    r.set(R_V1, 506);
    if (m.kind() == 506) {
        c.call(0x436220, 0x3c, 0x0300ffe6, {m.address()});
        return;
    }
    r.set(R_V1, ee_read<uint32_t>(0x1d545c));
    if ((m.flags() & 0x80) && r.w(R_V1) == 4) {
        r.set(R_V0, 4);
        return;
    }
    if (!m.state()) c.init(m, p);
    r.set(R_S3, m.position());
    if (!c.call(0x448e90, 0x80, 0x6a, {m.position()})) return;
    r.set(R_S0, p.address() + 0x30);
    if (p.flags() & 12) r.set(R_V1, p.stack_frame());
    active(m, c);
    // The timer decrement and the discarded damage comparison are also
    // observable through the pointer caller's register exchange.
    if (c.state == 5) {
        r.set(R_V1, 255);
        r.set(R_V0, m.timer() == 255 ? 0xffffffffu : uint32_t(m.timer()));
    } else if (c.state == 6 && m.state() == 1 && p.below() && m.group() != 0xff) {
        r.set(R_AT, 0x3f800000);
        r.f0 = m.z();
        r.set(R_A0, m.class_record());
        r.set(R_A1, 0);
        r.set(R_V1, m.class_collision());
        r.set(R_V0, 255);
    } else if (c.state == 1 && c.damage) {
        if (m.state() == 5) {
            r.set(R_V0, 255);
            const auto immediate = ee_read<uint32_t>(c.damage + 0x24) & 0x20000;
            if (immediate) r.f0 = 0;
            r.set(R_V1, immediate);
            r.set(R_A0, 0);
        } else if (!(ee_read<float>(c.damage + 0x2c) > 0)) {
            r.f0 = 0;
            r.set(R_V0, uint32_t(m.kind()) << 16);
        }
    }
}

} // namespace

// orig: 0x0033a5c0
void crate_update(OrigRegs& regs) {
    static const LocalCrate behaviour;
    Game::Calls calls(regs);
    Game::Calls::Frame frame(calls, 0xa0, 0x60, 5);
    behaviour.update(Box(regs.w(R_A0)), calls);
}

void crate_install() {
    // The checker can wrap this hook after installation. Normal play enters it directly.
    dispatch_set_hook(kCrateUpdate, kCrateHook);
    auto install = [](uint32_t addr, int level) {
        originals.at(level) = dispatch_replace_tr(addr, level, entry);
        if (!originals[level]) std::abort();
    };
    install(kCrateUpdate, 1);
    for (int i = 0; i < lvmap::kLevelTableCount; ++i) {
        const auto& table = lvmap::kLevelTables[i];
        for (int j = 0; j < table.ncopies; ++j) {
            if (table.copies[j].a1 == kCrateUpdate) {
                install(table.copies[j].an, table.level);
                break;
            }
        }
    }
}
} // namespace rac3
