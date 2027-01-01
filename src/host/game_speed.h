// Options > Display > Game Speed (rac1's and rac2's row): the game in play at x1.00 (the default), down to x0.50 or up to x1.20.
// Fewer or more of the game's vsyncs a second: nothing of the game's code or state changes, the host only gives it its frames less or more often
// (src/host/main.cpp Pacer). The menus, the map, the vendor, the cutscenes, the movies, the travels and the loads stay at full speed.
// docs/settings.md "Game Speed". Host code.
#ifndef RAC3_HOST_GAME_SPEED_H
#define RAC3_HOST_GAME_SPEED_H

#include <cstdint>

namespace rac3::host {

// Whether the game is in play, from what is read between two game frames: a level's code in memory, its game mode 0, and its main
// loop going round (its frame counter moves). The counter stands still where the game waits in a loop of its own (a load, a level's
// start, a fade); the loop's catch-up can give a vsync without a turn, so only a longer stand counts.
class PlayGate {
public:
    static constexpr int kStill = 4;  // host frames
    bool step(bool level, int32_t mode, uint32_t counter) {
        if (!level || mode != 0) {
            still_ = kStill;  // (play is seen again when the counter moves)
            seen_ = false;
            return false;
        }
        if (seen_ && counter != last_) still_ = 0;
        else if (still_ < kStill) ++still_;
        seen_ = true;
        last_ = counter;
        return still_ < kStill;
    }

private:
    uint32_t last_ = 0;
    int still_ = kStill;
    bool seen_ = false;
};

// The game's speed for the next host frame, 0.5 .. 1.2: once a turn of the host's loop, the game's thread between frames. `off`: not
// now, whatever the row says (the game ended, online play: the machines keep one pace). RAC3_SPEED_LOG=1: each change printed.
double game_speed_now(uint64_t frame, bool off);

}  // namespace rac3::host

#endif
