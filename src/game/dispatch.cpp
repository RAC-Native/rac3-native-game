#include <game/dispatch.h>

#include <game/port_stubs.h>
#include <runtime/ee/ee_thread.h>

#include <unordered_map>

namespace rac3 {

namespace {
std::unordered_map<uint32_t, PortedFn>& registry() {
    static std::unordered_map<uint32_t, PortedFn> r;
    return r;
}
}  // namespace

void dispatch_register(uint32_t addr, PortedFn fn) { registry()[addr] = fn; }

// orig: (helper) a jalr of the original
void dispatch_call(uint32_t addr) {
    const auto it = registry().find(addr);
    if (it != registry().end()) {
        it->second();
        return;
    }
    TODO_PORT(addr, "an indirect call");
}

// orig: (helper) a jalr whose effects the code after it needs
void dispatch_call_ported(uint32_t addr) {
    const auto it = registry().find(addr);
    if (it == registry().end()) port_frontier(addr, "an indirect call (its port is needed to go on)", __func__);
    it->second();
}

// orig: (helper) the port's frontier: the game stops at a call that decides what follows and is not ported
void port_frontier(uint32_t addr, const char* name, const char* caller) {
    PortStubHelper(addr, name, caller);
    if (!ee_thread_inside()) throw PortFrontier{addr};
    for (;;) ee_thread_vsync(EeVsyncFrame::Held);
}

}  // namespace rac3
