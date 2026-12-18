#pragma once

#include <game/common.h>

#include <game/ovl/pause_list.h>

#include <algorithm>
#include <bit>
#include <cstdint>

namespace rac3 {

// orig: (none) The list creates a clip, a pulsing selection and one flat
// quad per divider. Keep the existing animation and draw order. The dividers
// draw over the text, so use them as a slim focus rail beside each label.
// Look up by ID each frame: screens recycle the same element pool.
template <class Lookup>
void menu_frame(Lookup find, uint32_t list, uint32_t picture, int shown, int selected, float pitch, const PauseList* page = nullptr, bool front = false) {
    auto number = [](uint32_t at, float value) { sw(at, std::bit_cast<uint32_t>(value)); };
    // The old illustration's element is hidden by the caller each frame
    // (pause: 0x512d70, title: 0x3e7c70). It is not restyled into a
    // backdrop: once the game loads a row's picture into it (0x48e830,
    // 0x5131a0) it is a textured sprite, and showing it again put the old
    // artwork behind the rows. Nothing here may reach past the 4:3 frame
    // (x 0..1, the GS draws wider values into the wings of a wide view):
    // the label that frames the list keeps the list clip's width.
    const auto clip = find(0x004f00a8);
    float inner = clip ? std::bit_cast<float>(lw(clip + 0x18)) : 0.0f;
    if (!(inner > 0.2f && inner <= 1.0f)) inner = 0.84f;
    // The title screen has a label between its illustration and list.
    if (const auto outer = find(picture - 1)) {
        number(outer + 0x10, 0.50f);
        number(outer + 0x14, 0.50f);
        number(outer + 0x18, inner);
        number(outer + 0x1c, 0.735f);
    }
    if (const auto border = find(picture + (front ? 3 : 2))) {
        number(border + 0x14, 0.50f);
        number(border + 0x1c, 0.73f);
    }
    number(list + 0x80, 0.50f);
    number(list + 0x88, 0.72f);
    if (clip) {
        number(clip + 0x14, 0.50f);
        number(clip + 0x1c, 0.72f);
    }
    if (const auto highlight = find(0x004f00af)) number(highlight + 0x1c, pitch - 0.012f);
    const int slots = !page ? shown : front ? shown - 1 : shown - 2;
    for (int i = 0; i < shown; ++i) {
        const auto bar = find(0x004f0049 + i);
        const auto label = find(0x004f0001 + i);
        if (!bar || !label) continue;
        // Flat quads only. The bank may still contain the outgoing page.
        if (lw(bar + 0x48) || lw(bar + 0x4c) != 10 || lw(bar + 0x50)) continue;
        sw(bar + 0x14, lw(label + 0x14));
        number(bar + 0x10, 0.101f);
        number(bar + 0x18, 0.008f);
        number(bar + 0x1c, pitch - 0.016f);
        const auto row = lw(list + 4) + i;
        if (page && (row >= page->rows.size() || i >= slots)) {
            number(bar + 0x18, 0.0f);
            continue;
        }
        if (page && page->rows[row].fraction >= 0.0f) {
            const float fill = 0.005f + 0.22f * std::clamp(page->rows[row].fraction, 0.0f, 1.0f);
            number(bar + 0x10, 0.66f + fill * 0.5f);
            number(bar + 0x14, std::bit_cast<float>(lw(label + 0x14)) + 0.028f);
            number(bar + 0x18, fill);
            number(bar + 0x1c, 0.008f);
        }
        const bool active = i == selected;
        const auto top = active ? 0x80b1e6ffu : 0x381d63b7u;
        const auto bottom = active ? 0x801880ffu : 0x330d2548u;
        sw(bar + 0x44, bottom);
        sw(bar + 0x38, top);
        sw(bar + 0x3c, top);
        sw(bar + 0x40, bottom);
    }
}
} // namespace rac3
