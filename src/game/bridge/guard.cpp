// The bridge guard (guard.h; docs/native.md "The bridge guard"): what the engine's core (rac::verify, engine/src/rac/verify/guard.h)
// needs of RAC3.
#include <game/bridge/guard.h>

#include <game/level_map.h>
#include <runtime/kernel/ee_guard.h>

#include <cstring>
#include <regex>
#include <string>

// (host) the census's reference point: its address in the run and in the binary's symbol table give the callers' addresses
extern "C" [[gnu::noinline, gnu::used]] void rac3_bridge_guard_anchor() { __asm__ volatile(""); }

namespace rac3 {

namespace {

namespace rv = ::rac::verify;

// ---- the built-in sets (RAC3 NTSC-U, the addresses the behaviour trace reads: checked in runs, docs/native.md) ----
const char* const kSetPlayer = "player! 0x1a4be0 0x1a74e0\n";  // the player block P .. P + 0x2900 (the core's data)
const char* const kSetItems = "items! 0x1425c0 0x142d40\n"     // the items' versions, ammo, owned (0x1425c0 / 0x1427f0 / 0x142ca0)
                              "bolts! 0x142660 0x14266c\n";
const char* const kSetRand = "rand! 0x1d4d80 0x1d4d84\n";      // the libc rand's state
const char* const kSetMobys = "moby_list 0x1e009c 0x1e00a8\n"; // the moby list's start, static end, end (level 1's: LV)
const char* const kSetCamera = "camera 0x1e2a40 0x1e2a70\n";   // the game camera (level 1's: LV)

std::string builtin_set(const std::string& name) {
    if (name == "player") return kSetPlayer;
    if (name == "items") return kSetItems;
    if (name == "rand") return kSetRand;
    if (name == "mobys") return kSetMobys;
    if (name == "camera") return kSetCamera;
    if (name == "all") return std::string(kSetPlayer) + kSetItems + kSetRand + kSetMobys + kSetCamera;
    return {};
}

// the memory accessors, by their mangled names: ee_read / ee_write / ee_ram_ptr*, the generated code's helpers in rac3::eer, the
// hand ports' lw / sw ...
bool accessor(const char* symbol) {
    static const std::regex kAccessor(
        "^_ZN4rac3(?:\\d+ee_ram_ptr\\w*|7ee_readI|8ee_writeI|3eer|3lbuE|2lbE|3lhuE|2lhE|2lwE|2ldE|2sbE|2shE|2swE|2sdE|3lwfE|3swfE)");
    return std::strncmp(symbol, "_ZN4rac3", 8) == 0 && std::regex_search(symbol, kAccessor);
}

static_assert(static_cast<int>(EeAccess::Read) == static_cast<int>(rv::GuardAccess::Read) &&
              static_cast<int>(EeAccess::Write) == static_cast<int>(rv::GuardAccess::Write) &&
              static_cast<int>(EeAccess::Pointer) == static_cast<int>(rv::GuardAccess::Pointer));

// an access ee_ram_ptr_slow resolved (runtime/kernel/ee_guard.h)
void on_access(u32 addr, u32 size, EeAccess kind, const void* caller, const void* cfa) {
    rv::guard_access(addr, size, static_cast<rv::GuardAccess>(kind), caller, cfa);
}

}  // namespace

bool bridge_guard_init() {
    const rv::GuardGame game{
        .default_ranges = "player",
        .set_names = "player, items, rand, mobys, camera, all",
        .set = &builtin_set,
        .address = &lv_addr,
        .generation = &lv_generation,
        .accessor = &accessor,
        .anchor_name = "rac3_bridge_guard_anchor",
        .anchor = reinterpret_cast<const void*>(&rac3_bridge_guard_anchor),
    };
    if (!rv::guard_init(game)) return false;
    ee_guard_install(&on_access);
    return true;
}

}  // namespace rac3
