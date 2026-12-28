// Game Speed's gate (src/host/game_speed.h): in play, and only there. No game, no disc: tests/game_speed/run.sh
#include <host/game_speed.h>

#include <cstdio>
#include <initializer_list>

using rac3::host::PlayGate;

namespace {
int g_failed = 0;
void check(bool ok, const char* what) {
    if (!ok) ++g_failed;
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
}
}  // namespace

int main() {
    PlayGate g;
    uint32_t n = 100;
    check(!g.step(true, 0, n), "the first look at a level: not yet");
    check(g.step(true, 0, ++n), "its counter moves: play");
    bool all = true;
    for (int i = 0; i < 600; ++i) all = g.step(true, 0, ++n) && all;
    check(all, "play stays play");
    check(g.step(true, 0, n) && g.step(true, 0, n + 1), "one vsync without a turn of the main loop: still play");
    n += 1;
    for (const int mode : {1, 2, 3, 4, 5, 6, 9}) {
        const bool out = g.step(true, mode, ++n);
        const bool first = g.step(true, 0, ++n), second = g.step(true, 0, ++n);
        check(!out && !first && second, "another mode: full speed at once, play again when it is over");
    }
    int slow = 0;
    for (int i = 0; i < 60; ++i) slow += g.step(true, 0, n) ? 1 : 0;
    check(slow == PlayGate::kStill - 1, "a load in the game's own loop: full speed after a few frames, and it stays");
    check(g.step(true, 0, ++n), "the main loop goes on: play");
    check(!g.step(false, -1, 0), "no level in memory: full speed");
    check(!g.step(true, 0, 5000) && g.step(true, 0, 5001), "another level: its counter must move first");
    std::printf(g_failed == 0 ? "game_speed: all passed\n" : "game_speed: %d failed\n", g_failed);
    return g_failed != 0;
}
