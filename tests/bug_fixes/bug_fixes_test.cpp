// tests/bug_fixes/bug_fixes_test.cpp: the Bug Fixes (src/enhance/bug_fixes.cpp, docs/bug-fixes.md) on a made-up memory: what each
// changes, what it leaves alone, and nothing at all while its switch is off. No game data. The overlay's number is the test's own:
//   cmake --build <build> --target rac3-bug-fixes-test && <build>/rac3-bug-fixes-test
#include <enhance/bug_fixes.h>
#include <game/dispatch.h>
#include <runtime/kernel/ee_memory.h>

#include <cstdio>

namespace rac3 {
static int g_level = 0;
int dispatch_overlay() { return g_level; }
}  // namespace rac3

using namespace rac3;

static int fails = 0, checks = 0;
static void eq(const char* what, uint32_t got, uint32_t want) {
    ++checks;
    if (got != want) {
        ++fails;
        std::printf("FAIL %s: %x, want %x\n", what, got, want);
    }
}

// fix 1: one frame with a carried object; its draw distance after it
static uint32_t comic(int level, uint32_t cls, uint32_t distance, uint32_t state = 1, bool allowed = true, uint32_t at = 0x00900000) {
    constexpr uint32_t kMoby = 0x00900000;
    g_level = level;
    ee_write<uint32_t>(0x001a6704, at);
    ee_write<uint8_t>(kMoby + 0x20, static_cast<uint8_t>(state));
    ee_write<uint16_t>(kMoby + 0x32, static_cast<uint16_t>(distance));
    ee_write<uint16_t>(kMoby + 0xaa, static_cast<uint16_t>(cls));
    enhance::bug_fixes_game_frame(allowed);
    return ee_read<uint16_t>(kMoby + 0x32);
}

int main() {
    init_memory();
    auto& f = enhance::bug_fixes();
    eq("off", comic(30, 0x15d5, 0x20), 0x20);
    f.set(enhance::kFixComicObjects, true);
    for (int level = 30; level <= 36; ++level)
        for (const uint32_t c : {0x15d5u, 0x1c7cu, 0x1c7du, 0x1c7eu}) eq("on", comic(level, c, 0x20), 0xff);
    eq("the level before", comic(29, 0x15d5, 0x20), 0x20);
    eq("the level after", comic(39, 0x15d5, 0x20), 0x20);
    eq("another class", comic(30, 0x1677, 0x20), 0x20);
    eq("another distance", comic(30, 0x15d5, 0x40), 0x40);
    eq("being removed", comic(30, 0x15d5, 0x20, 0xfd), 0x20);
    eq("nothing carried", comic(30, 0x15d5, 0x20, 1, true, 0), 0x20);
    eq("a pointer out of memory", comic(30, 0x15d5, 0x20, 1, true, 0xfffffff0), 0x20);
    eq("online, or headless", comic(30, 0x15d5, 0x20, 1, false), 0x20);
    eq("the file's line read", f.read("bugfix_comic_objects", "0") && !f.row(1), 1);
    eq("and written", f.text() == "bugfix_comic_objects 0\n", 1);
    std::printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
