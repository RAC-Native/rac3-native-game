// Fades: Original or Fast (fades.h): the hook at the screen fade. Host code.
#include <enhance/fades.h>

#include <enhance/advanced.h>
#include <game/dispatch.h>
#include <game/lib/ee_regs.h>
#include <game/lib/gs_vsync.h>

namespace rac3::enhance {

namespace {
constexpr uint32_t kScreenFade = 0x00402a10;  // the screen fade: level 1's (the hook's key; its copies in every level, the boot module's)

// orig: (none) (M19) the screen fade 0x402a10 (hook; a0 its frames n): with Fast its n + 2 vsyncs not shown, the loop whole inside
// the host frame; with Original (the default) the game's as it is
eer::TrRet fade_hook(TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0,
                     float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    const bool fast = advanced_fast_fades();
    if (fast) lib_gs_vsync_hidden(true);
    const eer::TrRet r = orig(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
    if (fast) lib_gs_vsync_hidden(false);
    return r;
}
}  // namespace

void fades_install() { dispatch_set_hook(kScreenFade, &fade_hook); }

}  // namespace rac3::enhance
