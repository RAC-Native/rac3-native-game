#include <game/dispatch.h>

#include <game/port_stubs.h>
#include <runtime/ee/ee_thread.h>
#include <runtime/kernel/ee_callback.h>

#include <unordered_map>

namespace rac3 {

namespace {
// the hardware layer's calls back into the game (an RPC's end function, an interrupt handler): through the dispatcher
[[maybe_unused]] const bool k_runner = [] {
    ee_set_call_runner([](uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2) {
        dispatch_tr(fn, a0, a1, a2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    });
    return true;
}();
}  // namespace

namespace {
std::unordered_map<uint32_t, PortedFn>& registry() {
    static std::unordered_map<uint32_t, PortedFn> r;
    return r;
}
std::unordered_map<uint32_t, TrFn>& tr_registry() {
    static std::unordered_map<uint32_t, TrFn> r;
    return r;
}
}  // namespace

void dispatch_register(uint32_t addr, PortedFn fn) { registry()[addr] = fn; }

void dispatch_register_tr(uint32_t addr, TrFn fn) { tr_registry()[addr] = fn; }

// orig: (helper) a jalr of the original, from generated code
eer::TrRet dispatch_tr(uint32_t addr, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2,
                       uint64_t t3, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    if (const auto it = tr_registry().find(addr); it != tr_registry().end())
        return it->second(a0, a1, a2, a3, t0, t1, t2, t3, f12, f13, f14, f15, f16, f17, f18, f19);
    if (const auto it = registry().find(addr); it != registry().end()) {
        it->second();
        return {0, 0.0f};
    }
    TODO_PORT(addr, "an indirect call");
    return {0, 0.0f};
}

// orig: (helper) a jalr of the original
void dispatch_call(uint32_t addr) {
    const auto it = registry().find(addr);
    if (it != registry().end()) {
        it->second();
        return;
    }
    if (const auto t = tr_registry().find(addr); t != tr_registry().end()) {
        t->second(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
        return;
    }
    TODO_PORT(addr, "an indirect call");
}

// orig: (helper) a jalr whose effects the code after it needs
void dispatch_call_ported(uint32_t addr) {
    if (const auto it = registry().find(addr); it != registry().end()) {
        it->second();
        return;
    }
    if (const auto t = tr_registry().find(addr); t != tr_registry().end()) {
        t->second(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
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
