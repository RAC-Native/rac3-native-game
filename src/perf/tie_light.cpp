// See tie_light.h.
#include <perf/tie_light.h>
#include <render/view_widen.h>

#include <game/dispatch.h>
#include <game/dispatch_observe.h>
#include <game/level_map.h>
#include <perf/port_cmp.h>
#include <runtime/kernel/ee_memory.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

namespace rac3::perf::tie_light {

namespace {

constexpr uint32_t kLight = 0x004b3368u;  // (level 1's addresses: the level map's names)
constexpr uint32_t kWords = 0x1118u / 4;  // the routine's size (the level map's copies: the same on every level)
// FNV-1a (64) of level 1's routine's words in EE memory normalised (norm_hash: the hash of the code, not the code)
constexpr uint64_t kHash = 0x8362a4b1a5901119ull;
// the level's addresses the port reads (tie_light_hand.cpp: the two lists' sizes and the lists, the normals' table, the ties'
// table's pointer and its lights' and colours' pointers, the classes' table, the matrices, the point lights)
constexpr uint32_t kAddrs[] = {0x001e0f78u, 0x001e0f70u, 0x00242c80u, 0x00241880u, 0x002bf5a0u, 0x001e0f54u,
                               0x001e0f5cu, 0x001e0f64u, 0x0023c580u, 0x001f17c0u, 0x001f1bc0u};

int g_mode = 1;
uint64_t g_every = 1;
int g_check_level = -1;
bool g_log = false;
int g_notes = 0;
uint64_t g_calls = 0, g_hand = 0, g_old = 0, g_checked = 0, g_differ = 0;
bool g_blend_test = false;
uint64_t g_blend_checked = 0, g_blend_differ = 0, g_blend_ties = 0;
double g_cpu_ms = 0.0, g_cpu_max = 0.0;
double g_again_ms = 0.0;
uint64_t g_again = 0;  // (RAC3_PERF_TIE_LIGHT_AGAIN)
uint32_t g_gen = 0;
bool g_keep_reset = false;  // (RAC3_PERF_TIE_KEEP: another level in memory)
bool g_same = false;
uint32_t g_addr = 0, g_xmask = 0;  // (the level in memory's copy and its exchange mask, dispatch_xmask)
struct Level {
    uint64_t hash = 0, calls = 0, hand = 0, checked = 0, differ = 0;
};
Level g_level[40];

// The routine's words hashed with what a relink changes made the same (M29a's world_cull.cpp / M54's tfrag_light.cpp norm_hash):
// the jumps' targets as offsets from the routine's start, the lui immediates and the immediates of the instructions whose base is a
// lui-built register or gp (a level address's halves, its offsets from the core's gp).
uint64_t norm_hash(uint32_t a, uint32_t words) {
    const uint8_t* p = static_cast<const uint8_t*>(ee_ram_ptr_read(a));
    if (p == nullptr || a + words * 4 > 0x02000000u) return 0;
    bool lui[32] = {};
    uint64_t h = 0xcbf29ce484222325ull;
    for (uint32_t i = 0; i < words; ++i) {
        uint32_t w;
        std::memcpy(&w, p + 4 * i, 4);
        const uint32_t op = w >> 26, rs = (w >> 21) & 31, rt = (w >> 16) & 31;
        int dest = -1;
        bool addr = false;
        if (op == 2 || op == 3) {
            w = (w & 0xfc000000u) | ((((w & 0x03ffffffu) << 2) - (a & 0x0fffffffu)) & 0x03ffffffu);
            if (op == 3) dest = 31;
        } else if (op == 0x0f) {  // lui
            w &= 0xffff0000u;
            dest = static_cast<int>(rt);
            addr = true;
        } else if ((op >= 0x08 && op <= 0x0e) || op == 0x18 || op == 0x19 || (op >= 0x1a && op <= 0x2f) || op == 0x31 || op == 0x33 ||
                   op == 0x36 || op == 0x37 || op == 0x39 || op == 0x3e || op == 0x3f) {
            const bool store = (op >= 0x28 && op <= 0x2f) || op == 0x1f || op == 0x39 || op == 0x3e || op == 0x3f || op == 0x33 || op == 0x36 || op == 0x31;
            if (lui[rs] || rs == 28) {
                w &= 0xffff0000u;
                addr = op == 0x09 || op == 0x0d || op == 0x19;
            }
            if (!store) dest = static_cast<int>(rt);
        } else if (op == 0 || op == 0x1c) {
            dest = static_cast<int>((w >> 11) & 31);
        } else if (op == 0x12 && (rs == 1 || rs == 2)) {
            dest = static_cast<int>(rt);
        }
        if (dest > 0) lui[dest] = addr;
        for (int k = 0; k < 4; ++k) h = (h ^ ((w >> (8 * k)) & 0xffu)) * 0x100000001b3ull;
    }
    return h;
}

// whether the routine in memory is level 1's and its addresses are mapped (once a level change)
bool here() {
    const uint32_t g = lv_generation();
    if (g != g_gen) {
        g_gen = g;
        g_keep_reset = true;
        const int ov = dispatch_overlay();
        const uint32_t a = lv_here() ? (ov > 1 ? lv_addr(kLight) : kLight) : 0;
        const uint64_t h = a != 0 ? norm_hash(a, kWords) : 0;
        int missing = 0;
        for (const uint32_t x : kAddrs)
            if (lv_addr(x) == 0) ++missing;
        g_addr = a;
        g_xmask = a != 0 ? dispatch_xmask(a) : 0;
        g_same = a != 0 && missing == 0 && h == kHash && g_xmask != 0;
        if (ov >= 0 && ov < 40) g_level[ov].hash = h;
        std::fprintf(stderr, "[tielight] level %d: the routine at %08x, hash %016llx, xmask %08x, %d addresses missing: %s\n", ov, a,
                     static_cast<unsigned long long>(h), g_xmask, missing, g_same ? "by hand" : "as before");
    }
    return g_same;
}

double now_ms(clockid_t c) {
    timespec ts;
    clock_gettime(c, &ts);
    return static_cast<double>(ts.tv_sec) * 1e3 + static_cast<double>(ts.tv_nsec) / 1e6;
}

// (RAC3_PERF_TIE_KEEP) the widened run's colours kept: by instance and LOD, with everything the lighting made them of that can
// change in a level (the tie's source colours are taken to change only with its relight bit, which lights it again). A tie with a
// blend of two lights or with point lights is always lit by the routine.
int g_keep_mode = 0;
struct KeepKey {
    uint8_t matrix[64], light[64], sphere[16];
    uint32_t fields, flags, word, size;
    bool operator==(const KeepKey& o) const { return std::memcmp(this, &o, sizeof *this) == 0; }
};
static_assert(sizeof(KeepKey) == 160);
struct Kept {
    KeepKey key{};
    std::vector<uint8_t> colours;
    bool valid = false;
};
struct Pending {
    uint32_t id, slot;
    KeepKey key;
    bool check;
};
constexpr uint32_t kLods = 4, kInsts = 0x4000;
std::vector<Kept> g_kept;  // (instance * kLods + LOD, made as they come)
std::vector<Pending> g_pending;
uint64_t g_keep_hits = 0, g_keep_lit = 0, g_keep_relit = 0, g_keep_not = 0, g_keep_checked = 0, g_keep_differ = 0, g_keep_bytes = 0;

bool keep(uint32_t inst, uint32_t tie, uint32_t cls, uint32_t slot) {
    const uint32_t sel = lhu(tie + 0x18), pts = lhu(tie + 0x1a), lod = lbu(tie + 0x1f), fl = lbu(tie + 0x1e);
    const uint32_t size = 16u * lhu(tie + 0x16);
    if ((sel & 0xff00) != 0 || pts != 0xffff || lod >= kLods || inst >= kInsts || size == 0 || size > 0x4000) {
        ++g_keep_not;
        return false;
    }
    const uint32_t id = inst * kLods + lod;
    if (id >= g_kept.size()) g_kept.resize((inst + 1) * kLods);
    if ((fl & 1) != 0) {
        for (uint32_t k = 0; k < kLods; ++k) g_kept[inst * kLods + k].valid = false;
        ++g_keep_relit;
    }
    Pending p;
    p.id = id;
    p.slot = slot;
    std::memcpy(p.key.matrix, ee_ram_ptr_read(lw(lv_addr(0x001e0f5cu)) + 64u * inst), 64);
    std::memcpy(p.key.light, ee_ram_ptr_read(lv_addr(0x001f17c0u) + 64u * (sel & 0xf)), 64);
    std::memcpy(p.key.sphere, ee_ram_ptr_read(tie), 16);
    p.key.fields = sel;
    p.key.flags = fl & 2;
    p.key.word = (lhu(cls + 0x3c) & 0x10) != 0 ? lw(cls + 0x4c) : 0;
    p.key.size = size;
    Kept& k = g_kept[id];
    const bool hit = k.valid && k.key == p.key;
    if (hit && g_keep_mode == 1) {
        // (a page at a time: the journal looks at a write's first and last page only, one between them would not be put back)
        for (uint32_t at = 0; at < size;) {
            const uint32_t n = std::min(size - at, 0x1000u - ((slot + at) & 0xfffu));
            std::memcpy(ee_ram_ptr_write(slot + at, n), k.colours.data() + at, n);
            at += n;
        }
        ++g_keep_hits;
        g_keep_bytes += size;
        return true;
    }
    p.check = hit;
    g_pending.push_back(p);
    return false;
}

// the ties the routine lit: their colours taken (RAC3_PERF_TIE_KEEP=2: or compared with the kept ones)
void keep_done() {
    for (const Pending& p : g_pending) {
        const uint8_t* at = static_cast<const uint8_t*>(ee_ram_ptr_read(p.slot));
        Kept& k = g_kept[p.id];
        if (p.check) {
            ++g_keep_checked;
            if (std::memcmp(at, k.colours.data(), p.key.size) != 0 && g_keep_differ++ < 8)
                std::fprintf(stderr, "[tielight] kept colours differ: level %d instance %u LOD %u\n", dispatch_overlay(), p.id / kLods, p.id % kLods);
        }
        ++g_keep_lit;
        k.key = p.key;
        k.colours.assign(at, at + p.key.size);
        k.valid = true;
    }
    g_pending.clear();
}

// the port as dispatch_tr calls the generated routine (tr_call): the observer told before and after, the registers the routine does
// not hand back (its exchange mask) put back in the exchange
eer::TrRet hand_call(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0) {
    if (g_tr_call_observer != nullptr) g_tr_call_observer(g_addr, a0, false);
    eer::Q128 saved[32];
    for (int r = 0; r < 32; ++r) saved[r] = eer::g_xr[r];
    const eer::TrRet ret = tie_light_hand::run(a0, a1, a2, a3, t0, t1, t2, t3, f0);
    for (int r = 0; r < 32; ++r)
        if ((g_xmask >> r & 1u) == 0) eer::g_xr[r] = saved[r];
    if (g_tr_call_observer != nullptr) g_tr_call_observer(g_addr, a0, true);
    return ret;
}

// (testing, RAC3_PERF_TIE_LIGHT=2 with RAC3_PERF_TIE_LIGHT_BLEND=1) the blend of two matrices, which no level's run takes: before
// the call's own check, from the call's state, every listed tie's +0x18 given a blend (its high byte a weight 0x11..0xf0, its
// second nibble a second matrix), the generated routine and the port run from that state and compared, then the call's state put
// back whole (EE RAM, the scratchpad, the run state: the game never sees the forced blend)
template <class Gen, class Hand>
void blend_check(Gen gen, Hand hand, int ov) {
    host::EeRunState st0;
    host::ee_run_save(st0);
    const std::vector<uint8_t> ram0(ee_get_ram_base(), ee_get_ram_base() + 0x02000000u);
    const std::vector<uint8_t> spr0(ee_get_scratchpad_base(), ee_get_scratchpad_base() + 0x4000);
    uint8_t* const ram = ee_get_ram_base();
    auto rd32 = [&](uint32_t a) { uint32_t v; std::memcpy(&v, ram + (a & 0x01ffffffu), 4); return v; };
    const uint32_t ties = rd32(lv_addr(0x001e0f54u));
    int forced = 0;
    const uint32_t lists[2][2] = {{lv_addr(0x001e0f78u), lv_addr(0x00242c80u)}, {lv_addr(0x001e0f70u), lv_addr(0x00241880u)}};
    for (int k = 0; k < 2; ++k) {
        const uint32_t n = rd32(lists[k][0]) / 2;
        for (uint32_t i = 0; i < n && i < 4096; ++i) {
            uint16_t idx;
            std::memcpy(&idx, ram + ((lists[k][1] + 2 * i) & 0x01ffffffu), 2);
            idx &= 0x7fff;
            if (idx >= 0x4000) continue;
            const uint32_t at = (ties + 32u * idx + 0x18u) & 0x01ffffffu;
            uint16_t h;
            std::memcpy(&h, ram + at, 2);
            const uint16_t w = static_cast<uint16_t>(0x11u + (idx * 37u) % 0xe0u);
            h = static_cast<uint16_t>((w << 8) | (((h & 0xfu) + 1u + idx % 7u) & 0xfu) << 4 | (h & 0xfu));
            std::memcpy(ram + at, &h, 2);
            ++forced;
        }
    }
    if (forced != 0) {
        const uint64_t blends0 = tie_light_hand::g_paths.blend;
        eer::TrRet out;
        const std::string d = port_check(gen, hand, out);
        ++g_blend_checked;
        g_blend_ties += tie_light_hand::g_paths.blend - blends0;
        if (!d.empty()) {
            ++g_blend_differ;
            if (g_notes++ < 40) std::fprintf(stderr, "[tielight] level %d call %llu (forced blend) differs:%s\n", ov, static_cast<unsigned long long>(g_calls), d.c_str());
        }
    }
    std::memcpy(ee_get_ram_base(), ram0.data(), ram0.size());
    std::memcpy(ee_get_scratchpad_base(), spr0.data(), spr0.size());
    host::ee_run_restore(st0);
}

eer::TrRet light(OrigRegs& r) {
    const uint64_t a0 = r.r[R_A0].lo, a1 = r.r[R_A1].lo, a2 = r.r[R_A2].lo, a3 = r.r[R_A3].lo, t0 = r.r[R_T0].lo, t1 = r.r[R_T1].lo,
                   t2 = r.r[R_T2].lo, t3 = r.r[R_T3].lo;
    const float f0 = r.f0;
    auto gen = [&]() {
        return dispatch_tr(dispatch_overlay() > 1 ? lv_addr(kLight) : kLight, a0, a1, a2, a3, t0, t1, t2, t3, f0, r.fa[0], r.fa[1], r.fa[2],
                           r.fa[3], r.fa[4], r.fa[5], r.fa[6], r.fa[7]);
    };
    ++g_calls;
    if (g_mode == 0 || !here()) {
        ++g_old;
        return gen();
    }
    const int ov = dispatch_overlay();
    Level* lv = ov >= 0 && ov < 40 ? &g_level[ov] : nullptr;
    if (lv != nullptr) ++lv->calls;
    auto hand = [&]() {
        ++g_hand;
        if (lv != nullptr) ++lv->hand;
        return hand_call(a0, a1, a2, a3, t0, t1, t2, t3, f0);
    };
    // (testing, RAC3_PERF_TIE_LIGHT_AGAIN=n) the widened run's lighting made n times more from the same registers, the same colours
    // written again: what the frame loses to it, on the same picture. (Never leave it out to time it: the slots unlit hold other
    // data, the packet made of it stopped the GPU.)
    static const int again = std::getenv("RAC3_PERF_TIE_LIGHT_AGAIN") != nullptr ? std::atoi(std::getenv("RAC3_PERF_TIE_LIGHT_AGAIN")) : 0;
    if (again > 0 && g_mode == 1 && mrpw::view_widen_run() == 1) {
        const double c0 = now_ms(CLOCK_THREAD_CPUTIME_ID);
        host::EeRunState st;
        host::ee_run_save(st);
        for (int k = 0; k < again; ++k) {
            hand();
            host::ee_run_restore(st);
            ++g_again;
        }
        g_again_ms += now_ms(CLOCK_THREAD_CPUTIME_ID) - c0;
    }
    if (g_keep_mode != 0 && g_mode == 1 && mrpw::view_widen_run() == 1) {
        if (g_keep_reset) {
            g_kept.clear();
            g_keep_reset = false;
        }
        tie_light_hand::g_keep = keep;
        const eer::TrRet ret = hand();
        tie_light_hand::g_keep = nullptr;
        keep_done();
        return ret;
    }
    if (g_mode != 2 || g_calls % g_every != 0 || (g_check_level >= 0 && ov != g_check_level)) return hand();
    if (g_blend_test) blend_check(gen, [&]() { return hand_call(a0, a1, a2, a3, t0, t1, t2, t3, f0); }, ov);
    eer::TrRet out;
    const std::string d = port_check(gen, hand, out);
    ++g_checked;
    if (lv != nullptr) ++lv->checked;
    if (!d.empty()) {
        ++g_differ;
        if (lv != nullptr) ++lv->differ;
        if (g_notes++ < 40)
            std::fprintf(stderr, "[tielight] level %d call %llu differs:%s\n", ov, static_cast<unsigned long long>(g_calls), d.c_str());
    }
    return out;
}

}  // namespace

void install() {
    if (const char* e = std::getenv("RAC3_PERF_TIE_LIGHT")) g_mode = std::atoi(e);
    if (const char* e = std::getenv("RAC3_PERF_TIE_LIGHT_EVERY")) g_every = std::max<uint64_t>(1, std::strtoull(e, nullptr, 10));
    if (const char* e = std::getenv("RAC3_PERF_TIE_LIGHT_LEVEL")) g_check_level = std::atoi(e);
    if (const char* e = std::getenv("RAC3_PERF_TIE_KEEP")) g_keep_mode = std::atoi(e);
    if (const char* e = std::getenv("RAC3_LOAD_LOG")) g_log = std::atoi(e) != 0;
    if (const char* e = std::getenv("RAC3_PERF_TIE_LIGHT_BLEND")) g_blend_test = std::atoi(e) != 0;
    if (g_mode != 0)
        std::printf("[tielight] the ties' lighting 0x4b3368 by hand (%s)\n", g_mode == 2 ? "checked against the generated one" : "on");
}

eer::TrRet call(OrigRegs& r, uint32_t ra, uint32_t readback) {
    if (g_mode == 0 && !g_log) return r.tr(kLight, ra, readback);
    return r.call(ra, readback, [&] {
        if (!g_log) return light(r);
        const double w0 = now_ms(CLOCK_MONOTONIC), c0 = now_ms(CLOCK_THREAD_CPUTIME_ID);
        const eer::TrRet t = light(r);
        const double w = now_ms(CLOCK_MONOTONIC) - w0, c = now_ms(CLOCK_THREAD_CPUTIME_ID) - c0;
        g_cpu_ms += c;
        g_cpu_max = std::max(g_cpu_max, c);
        if (c > 0.2) std::printf("[load] tie_light a0 %08x wall %.3f cpu %.3f ms\n", static_cast<uint32_t>(r.r[R_A0].lo), w, c);
        return t;
    });
}

void report() {
    if (g_calls == 0) return;
    std::string per;
    for (int l = 0; l < 40; ++l)
        if (g_level[l].calls != 0) {
            char t[96];
            std::snprintf(t, sizeof t, " l%d %llu/%llu/%llu", l, static_cast<unsigned long long>(g_level[l].hand),
                          static_cast<unsigned long long>(g_level[l].checked), static_cast<unsigned long long>(g_level[l].differ));
            per += t;
        }
    std::fprintf(stderr, "[tielight] %llu calls: %llu by hand, %llu as before; %llu checked, %llu differ (per level hand/checked/differ:%s)\n",
                 static_cast<unsigned long long>(g_calls), static_cast<unsigned long long>(g_hand), static_cast<unsigned long long>(g_old),
                 static_cast<unsigned long long>(g_checked), static_cast<unsigned long long>(g_differ), per.empty() ? " -" : per.c_str());
    const tie_light_hand::Paths& p = tie_light_hand::g_paths;
    std::fprintf(stderr,
                 "[tielight] paths: ties %llu (no list %llu, skipped 0xffff %llu), class moves %llu, blends %llu, vertices %llu; lit by points "
                 "%llu (lights %llu, vertices %llu); 0xf90 %llu (bytes %llu); chunks %llu, tails copy %llu pairs %llu quads %llu triples %llu "
                 "zero %llu\n",
                 static_cast<unsigned long long>(p.ties), static_cast<unsigned long long>(p.empty), static_cast<unsigned long long>(p.skipped),
                 static_cast<unsigned long long>(p.class_moves), static_cast<unsigned long long>(p.blend),
                 static_cast<unsigned long long>(p.vertices), static_cast<unsigned long long>(p.lit), static_cast<unsigned long long>(p.lights),
                 static_cast<unsigned long long>(p.light_vertices), static_cast<unsigned long long>(p.f90),
                 static_cast<unsigned long long>(p.f90_bytes), static_cast<unsigned long long>(p.chunks),
                 static_cast<unsigned long long>(p.tail_copy), static_cast<unsigned long long>(p.tail_pairs),
                 static_cast<unsigned long long>(p.tail_quads), static_cast<unsigned long long>(p.tail_triples),
                 static_cast<unsigned long long>(p.tail_zero));
    if (g_blend_test)
        std::fprintf(stderr, "[tielight] forced blends: %llu calls checked (%llu ties blended), %llu differ\n",
                     static_cast<unsigned long long>(g_blend_checked), static_cast<unsigned long long>(g_blend_ties),
                     static_cast<unsigned long long>(g_blend_differ));
    if (g_keep_mode != 0)
        std::fprintf(stderr, "[tielight] kept colours: %llu ties put back (%.1f MB), %llu lit and kept, %llu with the relight bit, %llu not kept (blend, points, size); %llu checked, %llu differ\n",
                     static_cast<unsigned long long>(g_keep_hits), static_cast<double>(g_keep_bytes) / 1048576.0, static_cast<unsigned long long>(g_keep_lit),
                     static_cast<unsigned long long>(g_keep_relit), static_cast<unsigned long long>(g_keep_not),
                     static_cast<unsigned long long>(g_keep_checked), static_cast<unsigned long long>(g_keep_differ));
    if (g_again != 0) std::fprintf(stderr, "[tielight] %llu calls made again in the widened run (testing), %.3f ms of CPU each\n", static_cast<unsigned long long>(g_again), g_again_ms / static_cast<double>(g_again));
    if (g_log) std::fprintf(stderr, "[tielight] the calls' CPU time %.3f ms (max %.3f ms)\n", g_cpu_ms, g_cpu_max);
    for (int l = 0; l < 40; ++l)
        if (g_level[l].hash != 0) std::fprintf(stderr, "[tielight]   level %d: hash %016llx\n", l, static_cast<unsigned long long>(g_level[l].hash));
}

}  // namespace rac3::perf::tie_light
