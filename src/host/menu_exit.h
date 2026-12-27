#pragma once

#include <enhance/page_text.h>
#include <game/ovl/menu_snapshot.h>

#include <cstdint>
#include <mutex>

namespace rac3::host {

// One extra host row below the title list and Pause > Options. The native
// cursor stays at the end we entered from. Never give it a ninth index.
// The game thread publishes the list, the window thread processes input.
class MenuExit {
    enum class Page { None, Title, Pause };
    std::mutex mutex;
    Page page = Page::None;
    int cursor = 0, last = 0;
    bool focused = false, asking = false, yes = false;
    uint16_t previous = 0, consumed = 0;

  public:
    static constexpr int link = -2;
    void append(MenuFrame* m) {
        const auto next = m && m->front && m->page == MenuPage::Hub ? Page::Title
                        : m && !m->front && m->root ? Page::Pause : Page::None;
        std::lock_guard lock(mutex);
        if (page != next) focused = asking = yes = false;
        page = next;
        if (page == Page::None) return;
        cursor = m->selected;
        last = int(m->list.rows.size()) - 1;
        auto tr = [&](const char* text) { return enhance::page_text_in(text, m->language); };
        #if defined(__PROSPERO__)
        const char* const kName = "Exit to Launcher";
#else
        const char* const kName = "Exit to Desktop";
#endif
        PauseRow row{tr(kName), {}, {}, RowType::Choice, link};
        if (focused) {
            m->selected = last + 1;
            if (asking || !m->front) row.help = tr("Unsaved progress will be lost.");
            if (asking) {
                row.name = tr("Close the game?");
                row.value = tr(yes ? "Yes" : "No");
                row.type = RowType::Controller;
                row.link = -1;
            }
        }
        m->list.rows.push_back(std::move(row));
    }

    bool confirming() {
        std::lock_guard lock(mutex);
        return asking;
    }

    bool filter(uint16_t& buttons) {
        constexpr uint16_t up = 0x1000, down = 0x4000, left = 0x8000, right = 0x2000, cross = 0x40, back = 0x10;
        std::lock_guard lock(mutex);
        const uint16_t edge = buttons & ~previous;
        previous = buttons;
        consumed &= buttons;
        buttons &= ~consumed;
        if (page == Page::None) return false;
        bool close = false;
        if (!focused) {
            if (!((cursor == 0 && (edge & up)) || (cursor == last && (edge & down)))) return false;
            focused = true;
        } else if (edge & (up | down)) {
            focused = asking = false;
            // Going past the opposite end needs the game's own wrap.
            if ((edge & up ? cursor != last : cursor != 0)) return false;
        } else if (edge & back) {
            if (!asking) focused = false;
            asking = false;
        } else if (asking && (edge & (left | right))) {
            yes = !yes;
        } else if (edge & cross) {
            if (!asking) {
                asking = true;
                yes = false;
            } else {
                close = yes;
                asking = false;
            }
        }
        consumed |= buttons & (up | down | left | right | cross | back);
        buttons &= ~consumed;
        return close;
    }
};
inline MenuExit menu_exit;
}  // namespace rac3::host
