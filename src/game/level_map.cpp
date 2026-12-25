// The levels' address maps (level_map.h).
#include <game/common.h>
#include <game/dispatch.h>
#include <game/level_load_notes.h>
#include <game/level_map.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <unordered_set>
#include <vector>

namespace rac3 {

namespace {
constexpr uint32_t kCoreEnd = 0x001d5680u;  // (the core: the same in every image)
std::atomic<uint32_t> g_gen{1};
std::atomic<int> g_overlay{0};
std::atomic<const lvmap::LevelTable*> g_table{nullptr};
std::atomic<int> g_missing{0};

bool maps_on() {
    static const bool on = [] {
        const char* e = std::getenv("RAC3_LEVEL_MAPS");
        return e == nullptr || e[0] != '0';
    }();
    return on;
}

const lvmap::LevelTable* table_of(int overlay) {
    for (int i = 0; i < lvmap::kLevelTableCount; ++i)
        if (lvmap::kLevelTables[i].level == overlay) return &lvmap::kLevelTables[i];
    return nullptr;
}

void missing(uint32_t a1, int overlay) {
    static std::mutex m;
    static std::unordered_set<uint64_t> said;
    std::lock_guard<std::mutex> l(m);
    if (said.insert(static_cast<uint64_t>(overlay) << 32 | a1).second) {
        g_missing.fetch_add(1, std::memory_order_relaxed);
        std::fprintf(stderr, "[level map] level %d: no address for level 1's 0x%08x\n", overlay, a1);
    }
}

uint32_t lookup(const lvmap::LevelTable& t, uint32_t a) {
    // inside a copy (the last one starting at or before a)
    const lvmap::Copy* c = std::upper_bound(t.copies, t.copies + t.ncopies, a,
                                            [](uint32_t v, const lvmap::Copy& x) { return v < x.a1; });
    if (c != t.copies && a < (c - 1)->a1 + (c - 1)->size) return (c - 1)->an + (a - (c - 1)->a1);
    const lvmap::Pair* p = std::lower_bound(t.globals, t.globals + t.nglobals, a,
                                            [](const lvmap::Pair& x, uint32_t v) { return x.a1 < v; });
    if (p != t.globals + t.nglobals && p->a1 == a) return p->an;
    const lvmap::Segment* s = std::upper_bound(t.segments, t.segments + t.nsegments, a,
                                               [](uint32_t v, const lvmap::Segment& x) { return v < x.lo; });
    if (s != t.segments && a <= (s - 1)->hi) return static_cast<uint32_t>(static_cast<int64_t>(a) + (s - 1)->d);
    return 0;
}
}  // namespace

// orig: (none) the host's address of level 1's thing in the level in memory
uint32_t lv_addr(uint32_t a1) {
    const int ov = g_overlay.load(std::memory_order_relaxed);
    if (a1 < kCoreEnd || ov == 1) return a1;
    const lvmap::LevelTable* t = g_table.load(std::memory_order_acquire);
    if (t == nullptr) return 0;
    const uint32_t r = lookup(*t, a1);
    if (r == 0) missing(a1, ov);
    return r;
}

bool dispatch_front() {
    const int ov = g_overlay.load(std::memory_order_relaxed);
    return ov == 0 || ov == kFrontAgain;
}

// orig: (none) the host's address of the boot module's thing in the front end in memory
uint32_t front_addr(uint32_t a) {
    if (a < kCoreEnd || g_overlay.load(std::memory_order_relaxed) != kFrontAgain) return a;
    const lvmap::LevelTable& t = lvmap::kFrontTable;
    if (const uint32_t r = lookup(t, a)) return r;
    // (a function too short to be paired by its code, reached by pointers only, as 0x3b6530: between two copies moved by the same amount)
    const lvmap::Copy* c = std::upper_bound(t.copies, t.copies + t.ncopies, a, [](uint32_t v, const lvmap::Copy& x) { return v < x.a1; });
    if (c != t.copies && c != t.copies + t.ncopies && c->an - c->a1 == (c - 1)->an - (c - 1)->a1) return a + (c->an - c->a1);
    missing(a, kFrontAgain);
    return 0;
}

// orig: (none) see level_map.h
uint32_t lv_addr_routine(uint32_t a1) {
    const int ov = g_overlay.load(std::memory_order_relaxed);
    if (a1 < kCoreEnd || ov == 1) return a1;
    const lvmap::LevelTable* t = ov > 1 && ov != kFrontAgain ? table_of(ov) : nullptr;
    if (t == nullptr) return 0;
    const uint32_t r = lookup(*t, a1);
    if (r == 0) missing(a1, ov);
    return r;
}

// orig: (none) the inverse
uint32_t lv_level1(uint32_t an) {
    const int ov = g_overlay.load(std::memory_order_relaxed);
    if (an < kCoreEnd || ov == 1) return an;
    const lvmap::LevelTable* t = g_table.load(std::memory_order_acquire);
    if (t == nullptr) return 0;
    for (int i = 0; i < t->ncopies; ++i)
        if (an >= t->copies[i].an && an < t->copies[i].an + t->copies[i].size) return t->copies[i].a1 + (an - t->copies[i].an);
    for (int i = 0; i < t->nglobals; ++i)
        if (t->globals[i].an == an) return t->globals[i].a1;
    for (int i = 0; i < t->nsegments; ++i) {
        const int64_t a1 = static_cast<int64_t>(an) - t->segments[i].d;
        if (a1 >= t->segments[i].lo && a1 <= t->segments[i].hi) return static_cast<uint32_t>(a1);
    }
    return 0;
}

bool lv_here() {
    const int ov = g_overlay.load(std::memory_order_relaxed);
    return ov == 1 || g_table.load(std::memory_order_relaxed) != nullptr;
}

uint32_t lv_generation() { return g_gen.load(std::memory_order_relaxed); }

void lv_overlay_changed(int overlay) {
    g_overlay.store(overlay, std::memory_order_relaxed);
    g_table.store(overlay > 1 && overlay != kFrontAgain && maps_on() ? table_of(overlay) : nullptr, std::memory_order_release);
    g_gen.fetch_add(1, std::memory_order_acq_rel);
}

// orig: (none) see level_map.h
void lv_front_map(const lvmap::LevelTable* t) {
    if (!dispatch_front()) return;
    static std::vector<lvmap::Copy> copies;  // (the front end read back's: the boot module's addresses taken to its own)
    static std::vector<lvmap::Pair> globals;
    static lvmap::LevelTable again{};
    static const lvmap::LevelTable* of = nullptr;
    if (t != nullptr && g_overlay.load(std::memory_order_relaxed) == kFrontAgain) {
        if (of != t) {
            of = t;
            copies.assign(t->copies, t->copies + t->ncopies);
            globals.assign(t->globals, t->globals + t->nglobals);
            for (lvmap::Copy& c : copies) c.an = front_addr(c.an);
            for (lvmap::Pair& p : globals) p.an = front_addr(p.an);
            again = *t;
            again.copies = copies.data();
            again.globals = globals.data();
        }
        t = &again;
    }
    g_table.store(t, std::memory_order_release);
    g_gen.fetch_add(1, std::memory_order_acq_rel);
}

int lv_missing() { return g_missing.load(std::memory_order_relaxed); }

#ifdef RAC3_LEVELS_FOLDED
void fold_select(int level);  // (the generated level/fold/fold.h: that level's table for the functions the levels share)
#endif

void (*g_note_overlay)(int overlay) = nullptr;  // (level_load_notes.h)

// orig: (none) what the engine's dispatcher asks (rac/ps2/dispatch.h)
const DispatchGame kDispatchGame{
    0, GP,
    [](int o) -> const char* { return o == 0 ? "the boot module" : o == kFrontAgain ? "the front end read back" : nullptr; },
    [](int o) {
#ifdef RAC3_LEVELS_FOLDED
        fold_select(o);
#endif
        lv_overlay_changed(o);  // (the host's level 1 addresses map to this level's)
        if (g_note_overlay != nullptr) g_note_overlay(o);
    },
    [](uint32_t a) { return dispatch_overlay() > 1 ? lv_addr(a) : a; },
    [](int o) { return o > 1 && lv_here(); }};

}  // namespace rac3
