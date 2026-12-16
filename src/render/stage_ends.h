// The vid-comics' stages (levels 30..36) in the widened view: a stage ends where the 4:3 picture no longer looks, so near its ends a
// wide picture shows nothing (black, or the clear colour). There the drawn camera goes along the stage, as a side-scroller's does at the
// edge of its map: the picture's side stops at the stage's end, the hero off the middle; a stage narrower than the picture is in its middle,
// black beside it. The game's own camera is as it was once the
// frame is drawn. Host code.
#pragma once

#include <cstdint>

namespace rac3::mrpw {

// The draw frame's camera (0x1e2a40) put where the widened picture stays in the stage: `tx` the game's x tangent, `widen` its widening.
// The object's end puts it back.
class StageCamera {
public:
    StageCamera(float tx, float widen);
    ~StageCamera();
    StageCamera(const StageCamera&) = delete;
    StageCamera& operator=(const StageCamera&) = delete;
    void back();  // (before the view's matrices are made again from the game's projection)

private:
    bool moved_ = false;
    struct Word {
        uint32_t at = 0, own = 0, set = 0;
    };
    void put(int i, uint32_t at, uint32_t value);
    Word words_[6];  // (the camera's place, the background's colour)
};

}  // namespace rac3::mrpw
