// Bug Fixes (bug_fixes.h; docs/bug-fixes.md). Host code.
#include <enhance/bug_fixes.h>

#include <game/dispatch.h>
#include <runtime/kernel/ee_memory.h>

#include <cstdint>

namespace rac3::enhance {

namespace {
constexpr rac::settings::BugFix kFixes[] = {
    {kFixComicObjects, "bugfix_comic_objects", "Fix: Comic Objects", "Qwark's carried objects stay visible."},
};

// orig: (none) fix 1: the object Qwark carries in the vid-comics is made with a draw distance of 32, on the later discs 255 (the
// farthest). It is written once, when the object is made, and read at each drawing; what lies there to be picked up has the
// looks of the same classes and a distance of its own, and is left alone
void fix_comic_objects() {
    constexpr uint32_t kCarried = 0x001a6704;  // the carried object, 0 none (the core's data: the same address in every level)
    constexpr uint32_t kMoby = 0x100, kState = 0x20, kDrawDistance = 0x32, kClass = 0xaa;
    constexpr uint16_t kShort = 0x20, kFar = 0xff;
    if (const int level = dispatch_overlay(); level < 30 || level > 36) return;
    const uint32_t m = ee_read<uint32_t>(kCarried);
    if (m == 0 || (m & 0xf) != 0 || !ee_is_valid_addr(m, kMoby) || ee_read<uint8_t>(m + kState) >= 0xfd) return;  // (0xfd on: being removed)
    const uint16_t c = ee_read<uint16_t>(m + kClass);
    if (c != 0x15d5 && c != 0x1c7c && c != 0x1c7d && c != 0x1c7e) return;
    if (ee_read<uint16_t>(m + kDrawDistance) == kShort) ee_write<uint16_t>(m + kDrawDistance, kFar);
}
}  // namespace

rac::settings::BugFixes& bug_fixes() {
    static rac::settings::BugFixes fixes(kFixes, "RAC3_BUG_FIXES");
    return fixes;
}

void bug_fixes_game_frame(bool allowed) {
    rac::settings::BugFixes& f = bug_fixes();
    f.enable(allowed);
    if (f.on(kFixComicObjects)) fix_comic_objects();
}

}  // namespace rac3::enhance
