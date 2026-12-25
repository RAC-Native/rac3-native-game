// The earlier games' saves on the memory card (see earlier_saves.h). rac1-native and rac2-native keep their cards as plain files, a
// folder per disc as on a PS2 card. The engine finds those folders (rac/games/earlier_saves.h), and each is shown on this card, read
// only (rac/ps2/memcard.h, mc_card_show_files), when the card has none of its own by that name.
#include <host/earlier_saves.h>

#include <enhance/advanced.h>
#include <game/lib/libmc.h>

#include <rac/games/earlier_saves.h>
#include <rac/platform/platform.h>

#include <cstdio>
#include <cstdlib>
#include <vector>

namespace rac3::host {

void earlier_saves_show(bool headless) {
    namespace games = rac::games;
    static constexpr struct {
        games::Game game;
        const char* given;  // the variable that names the place, used alone
    } kEarlier[] = {{games::Game::kRac1, "RAC3_RC1_SAVES"}, {games::Game::kRac2, "RAC3_RC2_SAVES"}};
    for (const auto& e : kEarlier) {
        const bool named = std::getenv(e.given) != nullptr;
        if (!named && (headless || !enhance::advanced().earlier_saves)) continue;
        const auto given = rac::platform::environment_path(e.given);  // (named but empty: none shown)
        const auto folders = !named ? games::save_folders(e.game) : given ? games::save_folders_in(e.game, *given) : std::vector<games::SaveFolder>{};
        for (const games::SaveFolder& s : folders)
            if (mc_card_show_files(s.name, games::card_files(s)))
                std::fprintf(stderr, "[memcard] %s's saves (%s): %s (read only)\n", games::title(e.game), s.region.c_str(), s.path.string().c_str());
        if (folders.empty()) std::fprintf(stderr, "[memcard] no saves of %s found (%s=<folder> names them)\n", games::title(e.game), e.given);
    }
}

}  // namespace rac3::host
