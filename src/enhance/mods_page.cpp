// The Mods page (mods_page.h).
#include <enhance/mods_page.h>

#include <enhance/page_text.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/kernel/mods.h>

#include <rac/mods/library.h>
#include <rac/mods/menu.h>

#include <algorithm>
#include <string>

namespace rac3::enhance {

namespace {
constexpr uint32_t kLanguage = 0x00143a07;  // the game's text language (src/enhance/language.cpp)
constexpr int kPage = 20;  // the mods of a page: the main menu's list holds 22 rows (src/game/front/fe_pages.cpp)
}  // namespace

PauseList mods_page(int action, int direction) {
    static rac::mods::LibrarySource source(mods_library());
    static rac::mods::Menu menu(source, kPage);
    static int first = 0;  // the first mod shown: more than kPage of them are in pages
    const int count = source.count();
    const bool paged = count > kPage;
    if (action >= 0) {
        const int shown = std::min(kPage, count - first);
        if (action < shown) menu.step(first + action);
        else if (paged && action == shown) first = first + kPage < count ? first + kPage : 0;
    }
    (void)direction;  // (two values: either way the other)
    const rac::mods::Lang lang = rac::mods::lang_of_game(ee_read<uint8_t>(kLanguage));
    PauseList list;
    for (int i = first; i < std::min(first + kPage, count); ++i)
        list.rows.push_back({menu.name(i), menu.value(i, lang), menu.help(i, lang), RowType::Toggle});
    if (paged)
        list.rows.push_back({page_text("More mods"), std::to_string(first / kPage + 1) + "/" + std::to_string((count - 1) / kPage + 1),
                             page_text("Show the next mods."), RowType::Action});
    return list;
}

}  // namespace rac3::enhance
