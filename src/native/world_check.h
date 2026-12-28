#pragma once

#include <cstdint>
#include <vector>

namespace rac3::native {

// The hand ports only report decisions on the game thread, in the observed frame.
// Use record addresses so reordering or skipping a class cannot shift later comparisons.
enum class Pass { Ground, Tie, Shrub };
struct Choice {
    uint32_t record;
    unsigned detail;
};
struct Observed {
    bool ran = false;
    std::vector<Choice> choices;
};
inline Observed* observing = nullptr;
inline void observed(Pass pass) {
    if (observing) observing[static_cast<int>(pass)].ran = true;
}
inline void note(Pass pass, uint32_t record, unsigned detail) {
    if (observing) observing[static_cast<int>(pass)].choices.push_back({record, detail});
}

bool checking();
void check_begin();
void check_end();
void check_report();

}  // namespace rac3::native
