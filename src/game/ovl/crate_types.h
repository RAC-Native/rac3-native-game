#pragma once
#include <game/level_map.h>
#include <rac/logic/crate_fields.h>

namespace rac3::crate {

// L1 33a5c0, 33ae40 and 33b0d0. The links move to +d0, after the
// optional initializer at +b0 and the movement vector at +c0.
struct Game : logic::CrateFields {
    static constexpr moby::Field<uint16_t> top_flags{0x4e};
    static constexpr uint32_t kQuarterTurn = 0x3fc90fdb, kKill = 0x02000000;
    static constexpr uint32_t kLinks = 0xd0, kSlots = 0x1d4ca8, kPaths = 0x21f740;
    static uint32_t at(uint32_t ref) { return lv_addr(ref); }
    static uint32_t frame() { return ee_read<uint32_t>(LV(0x1dfbc0)); }
    static Path path(int i) { return {ee_read<uint32_t>(at(kPaths) + 4 * i)}; }
    struct Calls;
};
static_assert(Game::kSize == 0x100 && Game::kLinks + 0x24 == 0xf4 && Game::top_flags.offset == 0x4e);
using Box = moby::Moby<Game>;
using Vars = logic::Crate<Game>::Vars;
struct LocalCrate final : logic::CrateBehaviour<Game> {
    using logic::CrateBehaviour<Game>::Hit;
    void update(Object m, Calls& c) const override;
    static void start(Object m, Calls& calls);
};

} // namespace rac3::crate
