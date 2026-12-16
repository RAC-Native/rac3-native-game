#include <game/dispatch.h>
#include <game/dispatch_observe.h>
#include <game/level_map.h>

#include <game/port_stubs.h>
#include <runtime/ee/ee_thread.h>
#include <runtime/kernel/ee_callback.h>

#include <cstdio>
#include <unordered_map>

namespace rac3 {

namespace {
// the hardware layer's calls back into the game (an RPC's end function, an interrupt handler): through the dispatcher
[[maybe_unused]] const bool k_runner = [] {
    ee_set_call_runner([](uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2) {
        dispatch_tr(fn, a0, a1, a2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    });
    return true;
}();
}  // namespace

namespace {
std::unordered_map<int, std::unordered_map<uint32_t, PortedFn>>& registries() {
    static std::unordered_map<int, std::unordered_map<uint32_t, PortedFn>> r;
    return r;
}
PortedFn ported_find(uint32_t addr);
// the functions by overlay (kAnyOverlay: the core's), then by address
struct TrEntry {
    TrFn fn;
    uint32_t xmask;
};
std::unordered_map<int, std::unordered_map<uint32_t, TrEntry>>& tr_registries() {
    static std::unordered_map<int, std::unordered_map<uint32_t, TrEntry>> r;
    return r;
}
int g_overlay = 0;

// the function at `addr` in the overlay in memory, else the core's (nullptr: none)
const TrEntry* tr_find(uint32_t addr) {
    auto& all = tr_registries();
    for (int o : {g_overlay, kAnyOverlay}) {
        const auto t = all.find(o);
        if (t == all.end()) continue;
        if (const auto it = t->second.find(addr); it != t->second.end()) return &it->second;
    }
    return nullptr;
}
// the call, the registers it does not hand back restored in the exchange (its own calls may have used it)
eer::TrRet tr_call(const TrEntry& e, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2,
                   uint64_t t3, float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    eer::Q128 saved[32];
    for (int r = 0; r < 32; ++r) saved[r] = eer::g_xr[r];
    const eer::TrRet ret = e.fn(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
    for (int r = 0; r < 32; ++r)
        if ((e.xmask >> r & 1u) == 0) eer::g_xr[r] = saved[r];
    return ret;
}
PortedFn ported_find(uint32_t addr) {
    auto& all = registries();
    for (int o : {g_overlay, kAnyOverlay}) {
        const auto t = all.find(o);
        if (t == all.end()) continue;
        if (const auto it = t->second.find(addr); it != t->second.end()) return it->second;
    }
    return nullptr;
}
}  // namespace

void dispatch_register(uint32_t addr, PortedFn fn, int overlay) { registries()[overlay][addr] = fn; }

void dispatch_register_tr(uint32_t addr, TrFn fn, int overlay, uint32_t xmask) { tr_registries()[overlay][addr] = TrEntry{fn, xmask}; }

uint32_t dispatch_xmask(uint32_t addr) {
    const TrEntry* e = tr_find(addr);
    return e == nullptr ? 0u : e->xmask;
}

void dispatch_set_overlay(int overlay) {
    if (overlay != g_overlay) std::fprintf(stderr, "[dispatch] the code in memory: %s %d\n", overlay == 0 ? "the boot module" : overlay == kFrontAgain ? "the front end read back" : "level", overlay);
    g_overlay = overlay;
    lv_overlay_changed(overlay);  // (the host's level 1 addresses map to this level's: src/game/level_map.h)
}

int dispatch_overlay() { return g_overlay; }

namespace {
std::unordered_map<uint32_t, HookFn>& hooks() {
    static std::unordered_map<uint32_t, HookFn> h;
    return h;
}
}  // namespace

// orig: (none) the host's function at a hook point
void dispatch_set_hook(uint32_t addr, HookFn fn) {
    if (fn != nullptr) hooks()[addr] = fn;
    else hooks().erase(addr);
}

// orig: (none) the host's function at a hook point, nullptr when none
HookFn dispatch_hook_of(uint32_t addr) {
    const auto& h = hooks();
    const auto it = h.find(addr);
    return it == h.end() ? nullptr : it->second;
}

// orig: (helper) a call at a hook point (tools/codegen/gen/hooks.txt)
eer::TrRet dispatch_hook(uint32_t addr, TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2,
                         uint64_t t3, float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    const auto& h = hooks();
    if (!h.empty())
        if (const auto it = h.find(addr); it != h.end()) return it->second(orig, a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
    return orig(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
}

// orig: (helper) a hook point called from hand-written code
eer::TrRet dispatch_hook_call(uint32_t addr, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2,
                              uint64_t t3, float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    // (the hook's key is level 1's address; the function there, this level's copy: src/game/level_map.h)
    const TrEntry* e = tr_find(g_overlay > 1 ? lv_addr(addr) : addr);
    if (e == nullptr) {
        TODO_PORT(addr, "a hook point with no generated function");
        return eer::TrRet{0, 0.0f};
    }
    eer::Q128 saved[32];
    for (int r = 0; r < 32; ++r) saved[r] = eer::g_xr[r];
    const eer::TrRet ret = dispatch_hook(addr, e->fn, a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
    for (int r = 0; r < 32; ++r)
        if ((e->xmask >> r & 1u) == 0) eer::g_xr[r] = saved[r];
    return ret;
}

// orig: (helper) a jalr of the original, from generated code
TrCallObserver g_tr_call_observer = nullptr;

eer::TrRet dispatch_tr(uint32_t addr, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2,
                       uint64_t t3, float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    if (const TrEntry* e = tr_find(addr)) {
        if (g_tr_call_observer == nullptr) return tr_call(*e, a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
        g_tr_call_observer(addr, a0, false);
        const eer::TrRet r = tr_call(*e, a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
        if (g_tr_call_observer != nullptr) g_tr_call_observer(addr, a0, true);  // (the call itself can take it away: a pause ends the Modern aim)
        return r;
    }
    if (const PortedFn p = ported_find(addr)) {  // (a port of no arguments: it hands no register back)
        eer::Q128 saved[32];
        for (int r = 0; r < 32; ++r) saved[r] = eer::g_xr[r];
        p();
        for (int r = 0; r < 32; ++r) eer::g_xr[r] = saved[r];
        return {0, 0.0f};
    }
    TODO_PORT(addr, dispatch_front() ? "an indirect call" : "an indirect call in a level");
    return {0, 0.0f};
}

// orig: (helper) a jalr of the original
void dispatch_call(uint32_t addr) {
    if (const PortedFn p = ported_find(addr)) {
        p();
        return;
    }
    if (const TrEntry* e = tr_find(addr)) {
        tr_call(*e, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
        return;
    }
    TODO_PORT(addr, "an indirect call");
}

// orig: (helper) a jalr whose effects the code after it needs
void dispatch_call_ported(uint32_t addr) {
    if (const PortedFn p = ported_find(addr)) {
        p();
        return;
    }
    if (const TrEntry* e = tr_find(addr)) {
        tr_call(*e, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
        return;
    }
    port_frontier(addr, "an indirect call (its port is needed to go on)", __func__);
}

// orig: (helper) the port's frontier: the game stops at a call that decides what follows and is not ported
void port_frontier(uint32_t addr, const char* name, const char* caller) {
    PortStubHelper(addr, name, caller);
    if (!ee_thread_inside()) throw PortFrontier{addr};
    for (;;) ee_thread_vsync(EeVsyncFrame::Held);
}

}  // namespace rac3
