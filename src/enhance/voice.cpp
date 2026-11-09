// The voice language apart from the text (voice.h): the hook on asset_lookup_by_id, the movies' track. Host code.
#include <enhance/voice.h>

#include <enhance/advanced.h>
#include <game/dispatch.h>
#include <game/lib/ee_regs.h>
#include <game/lib/movie_skip.h>
#include <runtime/kernel/ee_memory.h>

#include <cstdio>

namespace rac3::enhance {

namespace {
constexpr uint32_t kLanguage = 0x00143a07;      // the game's language (languages.md §1): the text's
constexpr uint32_t kAssetLookup = 0x0045b5a0;   // asset_lookup_by_id: level 1's (the hook's key; the boot module's 0x3a1630)

constexpr const char* kNames[6] = {"en", "ja", "fr", "de", "es", "it"};  // (the game's codes; 1 is in no menu)
constexpr const char* kTexts[6] = {"English", "", "French", "German", "Spanish", "Italian"};

// orig: (none) the voice language to play instead of the text's, or -1 (the same: the original)
int voice_other() {
    const int c = advanced_voice();
    if (c < 0) return -1;
    const int text = ee_read<uint8_t>(kLanguage);
    return c == text ? -1 : c;
}

// orig: (none) the ids whose lookup asset_lookup_by_id makes by the language (languages.md §4): the scenes (< 1000, 4000..4999)
// by `lang`, the voice lines (1000..2999, 6000 and up) by `lang'`; 3000..3999 and 5000..5999 by none
bool by_language(int32_t id) { return id < 3000 || (id >= 4000 && id < 5000) || id >= 6000; }

#define HOOK_PARAMS                                                                                                                  \
    TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0, float f12, \
        float f13, float f14, float f15, float f16, float f17, float f18, float f19
#define ORIG_ARGS a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19

// orig: (none) (M19) asset_lookup_by_id 0x45b5a0 / 0x3a1630 (hook; a0 the id, a1 / a2 where the two sectors go): a leaf of the
// game's, run with the language byte set to the voice language for the ids it looks up by the language, the byte put back; an
// empty entry there (the voice language lacks the line) looked up again in the text language
eer::TrRet asset_lookup_hook(HOOK_PARAMS) {
    const int v = voice_other();
    const int32_t id = static_cast<int32_t>(a0);
    if (v < 0 || !by_language(id)) return orig(ORIG_ARGS);
    const uint8_t text = ee_read<uint8_t>(kLanguage);
    ee_write<uint8_t>(kLanguage, static_cast<uint8_t>(v));
    const eer::TrRet r = orig(ORIG_ARGS);
    ee_write<uint8_t>(kLanguage, text);
    if (ee_read<uint32_t>(static_cast<uint32_t>(a1)) != 0) return r;
    return orig(ORIG_ARGS);  // (a line the voice language lacks: the text language's)
}

// orig: (none) (M19) the movie player's track (movie_open_hyp's third argument): the text language's track is the voice language's
uint32_t movie_track(uint32_t track) {
    const int v = voice_other();
    if (v < 0 || track != ee_read<uint8_t>(kLanguage)) return track;
    return static_cast<uint32_t>(v);
}
}  // namespace

const char* voice_choice_name(int choice) { return choice >= 0 && choice < 6 && choice != 1 ? kNames[choice] : "same"; }

int voice_choice_from_name(const std::string& name) {
    if (name == "same") return -1;
    for (int i = 0; i < 6; ++i)
        if (i != 1 && name == kNames[i]) return i;
    return -2;  // ("ja": rac1's Japanese data disc, not RAC3's)
}

const char* voice_choice_text(int choice) { return choice >= 0 && choice < 6 && choice != 1 ? kTexts[choice] : "Same as Text"; }

void voice_install() {
    dispatch_set_hook(kAssetLookup, &asset_lookup_hook);
    movie_set_track(&movie_track);
}

}  // namespace rac3::enhance
