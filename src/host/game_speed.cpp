// Game Speed: where it applies (game_speed.h).
#include <host/game_speed.h>

#include <enhance/graphics.h>
#include <game/level_map.h>
#include <runtime/kernel/ee_memory.h>

#include <cstdio>
#include <cstdlib>

namespace rac3::host {

double game_speed_now(uint64_t frame, bool off) {
    static PlayGate gate;
    static const bool log = std::getenv("RAC3_SPEED_LOG") != nullptr;
    static int last = 100;
    const int row = enhance::graphics().game_speed;
    int now = 100;
    if (row != 100 && !off) {
        const bool level = !dispatch_front() && lv_here();
        const uint32_t mode_at = level ? LV(0x001d6694) : 0, counter_at = level ? LV(0x001df9c8) : 0;  // (the game mode, the main loop's frame counter)
        const bool known = mode_at != 0 && counter_at != 0;
        if (gate.step(known, known ? ee_read<int32_t>(mode_at) : -1, known ? ee_read<uint32_t>(counter_at) : 0)) now = row;
    } else {
        gate = {};
    }
    if (log && now != last) std::printf("[speed] frame %llu: %d %%\n", static_cast<unsigned long long>(frame), now);
    last = now;
    return now / 100.0;
}

}  // namespace rac3::host
