// See collision.h.
#include <perf/collision.h>
#include <game/hand_ports.h>

#include <game/common.h>
#include <game/dispatch.h>
#include <game/level_map.h>
#include <rac/collision/collide.h>
#include <rac/ps2/vu0.h>

#include <cstdlib>
#include <cstring>

namespace rac3::perf::collision {

namespace {

// RAC3's layout: level 1's addresses, on each level its own; the joints posed by the game's own routine
struct Layout : rac3::collision::Rac3 {
    using B = rac3::collision::Rac3;
    static uint32_t at(uint32_t a) {
        switch (a) {
        case B::kHit: return LV(B::kHit);
        case B::kMobyList: return LV(B::kMobyList);
        case B::kContacts: return LV(B::kContacts);
        case B::kGrid: return LV(B::kGrid);
        case B::kMobysPtr: return LV(B::kMobysPtr);
        case B::kHeroMeshPtr: return LV(B::kHeroMeshPtr);
        case B::kTriListPtr: return LV(B::kTriListPtr);
        default: return lv_addr(a);
        }
    }
    static uint32_t pose(uint32_t moby, int32_t count, uint32_t to, uint32_t cursor) {
        eer::Q128 kept[32];  // (the registers a generated caller gets back: as they were, but $a3)
        std::memcpy(kept, eer::g_xr, sizeof kept);
        dispatch_hook_call(0x0043c028, moby, static_cast<uint64_t>(static_cast<int64_t>(count)), to, cursor);
        const uint32_t a3 = eer::g_xr[7].w();
        std::memcpy(static_cast<void*>(eer::g_xr), kept, sizeof kept);
        return a3;
    }
};
using Collide = rac3::collision::Collide<Layout>;

// The nearest contact is VU0's vf25 .. vf29 from one query to the next, as the originals keep it: there, it goes where the game's state
// goes (an online game's frames put back, the check's runs)
class Contact {
public:
    Contact() {
        for (int i = 0; i < 5; ++i) std::memcpy(lane(i), &vf(i), 12);
    }
    ~Contact() {
        for (int i = 0; i < 5; ++i) std::memcpy(&vf(i), lane(i), 12);
    }
    Contact(const Contact&) = delete;
    Contact& operator=(const Contact&) = delete;

private:
    static VUVector& vf(int i) { return vu0::global().st.vf[static_cast<std::size_t>(25 + i)]; }
    static void* lane(int i) {
        auto& c = Collide::contact_registers();
        rac3::collision::vu::L3* const l[5] = {&c.point, &c.normal, &c.a, &c.b, &c.c};
        return l[i];
    }
};

struct Point {
    float v[4];
    explicit Point(uint64_t a) {
        for (uint32_t i = 0; i < 4; ++i) v[i] = ee_read<float>(static_cast<uint32_t>(a) + 4 * i);
    }
};
struct Record {
    uint32_t w[11];
    const uint32_t* at = nullptr;
    explicit Record(uint64_t a) {
        if (static_cast<uint32_t>(a) == 0) return;
        for (uint32_t i = 0; i < 11; ++i) w[i] = ee_read<uint32_t>(static_cast<uint32_t>(a) + 4 * i);
        at = w;
    }
};
uint32_t u(uint64_t v) { return static_cast<uint32_t>(v); }

#define RAC3_HOOK_PARAMS                                                                                                                     \
    TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0, float f12,  \
        float f13, float f14, float f15, float f16, float f17, float f18, float f19
#define RAC3_HOOK_ARGS a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19

// `F(a0.., f12, f13)`: the query on the arguments it has; the boot module's code at the same address is run as it is
template <int32_t (*F)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, float, float)>
eer::TrRet hook(RAC3_HOOK_PARAMS) {
    if (!lv_here()) return orig(RAC3_HOOK_ARGS);
    const Contact contact;
    return {static_cast<uint64_t>(static_cast<int64_t>(F(a0, a1, a2, a3, t0, f12, f13))), f0};
}
int32_t segment(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, float, float) {
    return Collide::segment(Point(a0).v, Point(a1).v, u(a2), u(a3), Record(t0).at);
}
int32_t sphere(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t, uint64_t, float f12, float) { return Collide::sphere(Point(a0).v, f12, u(a1), u(a2)); }
int32_t capsule(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t, uint64_t, float f12, float f13) { return Collide::capsule(Point(a0).v, f12, f13, u(a1), u(a2)); }
int32_t mobys(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t, float f12, float) {
    return Collide::mobys_in_sphere(Point(a0).v, f12, u(a1), u(a2), Record(a3).at);
}
int32_t mesh(uint64_t a0, uint64_t a1, uint64_t, uint64_t, uint64_t, float f12, float) { return Collide::sphere_mesh(Point(a0).v, f12, u(a1)); }

constexpr Query kQueries[] = {
    {0x003f8448, "segment", &hook<&segment>}, {0x003f9498, "sphere", &hook<&sphere>},   {0x003fa2d8, "capsule", &hook<&capsule>},
    {0x003fb1d0, "mobys", &hook<&mobys>},     {0x003fbaf8, "hero_mesh", &hook<&mesh>},
};

}  // namespace

const Query* queries(int* count) {
    *count = static_cast<int>(std::size(kQueries));
    return kQueries;
}

void install() {
    const char* e = std::getenv("RAC3_PERF_COLLISION");
    if (e != nullptr && e[0] == '0') return;
    for (const Query& q : kQueries)
        if (!hand_ports::generated(q.name)) dispatch_set_hook(q.addr, q.hook);
}

}  // namespace rac3::perf::collision
