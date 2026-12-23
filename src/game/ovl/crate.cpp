#include "crate_bridge.h"

namespace rac3::crate {

// L1 0x33a5c0. Unlike the other games, initialize before the range check.
void LocalCrate::update(Object m, Calls& c) const {
    const auto p = logic::Crate<Game>::vars(m);
    c.enter(m, p);
    if (m.kind() == 506) return c.retire_special(m);
    const auto mode = c.mode();
    if ((m.flags() & 0x80) && mode == 4) return c.skip_mode();
    if (!m.state()) c.init(m, p);
    if (!c.in_range(m, p)) return;
    active(m, c);
    c.finish(m, p);
}

void LocalCrate::start(Object m, Calls& calls) { initialize(m, calls); }

bool Game::Calls::breaks(Box m, LocalCrate::Hit h) {
    begin_break();
    if (m.kind() == 502 && !(h.kind() & 0x20000) && h.source().kind() != 505) {
        reject_hit();
        return false;
    }
    if (m.kind() != 504) return true;
    if (!h.source().address()) return false;
    const auto source = h.source().kind();
    remember_source(source);
    if (source != 71 && source != 0) return false;
    return weapon_state() == 9;
}

void Game::Calls::initial_state(Box) {} // only initialized on entry
void Game::Calls::prepare_respawn(Box m) { m.unknown_0x7f() = 0; }
uint16_t Game::Calls::visible_flags(Box m) { return m.class_flags() & 0x1000; }
void Game::Calls::clear_motion(uint32_t v) { ee_write(v, Quad{}); }
uint32_t Game::Calls::hero(uint32_t offset) { return ee_read<uint32_t>(0x1a4be0 + offset); }
void Game::Calls::invalid_link() {}

} // namespace rac3::crate
