#include <runtime/kernel/ee_callback.h>

#include <cstdio>

namespace rac3 {

namespace {
EeCallRunner& runner() {
    static EeCallRunner r;
    return r;
}
}  // namespace

void ee_set_call_runner(EeCallRunner r) { runner() = std::move(r); }

const EeCallRunner& ee_call_runner() { return runner(); }

void ee_call_back(uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2) {
    if (runner()) runner()(fn, a0, a1, a2);
    else std::fprintf(stderr, "[ee] the game's function 0x%08x not called back (no runner)\n", fn);
}

}  // namespace rac3
