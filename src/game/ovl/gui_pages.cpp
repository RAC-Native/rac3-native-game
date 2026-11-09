// The Options pages of ours (gui_pages.h): the hooks over level 1's Options list and Audio / Visual page.
#include <game/ovl/gui_pages.h>

#include <game/common.h>
#include <game/dispatch.h>
#include <game/level_map.h>
#include <game/lib/ee_regs.h>

#include <cctype>
#include <cstring>

namespace rac3 {

namespace {
// the pause menu's Options list (level 1's data): 5 entries of 0x10 bytes {text id, enabled (byte), action, picture}, then 0
uint32_t kTable() { return LV(0x002eb338); }
constexpr uint32_t kEntry = 0x10;
constexpr uint32_t kGameIds[5] = {0x143, 0x144, 0x18c8, 0xcbd, 0x14a};  // Save, Load, Controls / Camera, Audio / Visual, Quit Game
constexpr int kAudioVisual = 3, kQuit = 4;
constexpr int kMaxPages = 4;
// the GUI's list widget of the pages (0x494dd0(0): the first of its slots, 0x236868 + i * 0xb4): +4 / +8 the first row shown and
// the cursor in them, +0x14 the columns, +0xb0 the cells (0x44 bytes each: the text, then a word)
uint32_t kList() { return LV(0x00236868); }
constexpr uint32_t kCell = 0x44;
// the Audio / Visual page: its selected row (0x1d8d94, from the list each frame), the picture's row shown and its delay
uint32_t kAvSel() { return LV(0x001d8d94); }
uint32_t kAvPicRow() { return LV(0x001d8d98); }
uint32_t kAvPicDelay() { return LV(0x001d8de4); }
constexpr uint32_t kPicture = 0x001e0003;  // the page's picture element (0x5131a0: which picture; 0x512d70: shown)
constexpr uint32_t kTitleId = 0xcbd;       // AUDIO / VISUAL
// our texts: their ids after every id of the game's bank (which end at 0x1fcf), their strings in the EE RAM block
constexpr uint32_t kTextBase = 0x7e00;
constexpr uint32_t kBlock = 0x000f0000, kSlot = 0x40;  // slot k: our page k's name; kMaxPages: the title shown; + 1: (M20) 0x1ebd
constexpr uint32_t kAdjustScreenId = 0x1ebd;  // (M20) "R1 ADJUST SCREEN", the Options screens' help bar
constexpr uint32_t kLanguage = 0x00143a07;    // the game's text language (3 German)
// the pad's presses (the menu's word *(0x1d52fc) + 0x1c4)
constexpr uint32_t kCross = 0x40, kRight = 0x2000, kLeft = 0x8000;

const GuiPage* g_pages[kMaxPages] = {};
int g_n = 0;
int g_mode = -1;   // our page shown on the Audio / Visual screen (an index of g_pages), -1 the game's own
int g_swaps = 0;   // (the table swapped in: nested calls leave it)
uint8_t g_saved[(5 + kMaxPages + 1) * kEntry];

bool level1() { return lv_here() && g_n > 0; }  // (level 1, or a level with a map: src/game/level_map.h)

std::string (*g_tr)(const std::string&) = nullptr;

// (M20) the font's code of a Latin-1 letter, as its capital (0 none): the game's texts' pairs 0x80 xx
uint32_t font_accent(uint32_t cp) {
    if (cp >= 0xe0 && cp <= 0xfe && cp != 0xf7) cp -= 0x20;  // (the capital)
    switch (cp) {
    case 0xc0: return 0x0b;  // À
    case 0xc1: return 0x0c;  // Á
    case 0xc2: return 0x0d;  // Â
    case 0xc4: return 0x0e;  // Ä
    case 0xc7: return 0x0f;  // Ç
    case 0xc8: return 0x10;  // È
    case 0xc9: return 0x11;  // É
    case 0xca: return 0x12;  // Ê
    case 0xcc: return 0x13;  // Ì
    case 0xcd: return 0x14;  // Í
    case 0xce: return 0x15;  // Î
    case 0xcf: return 0x16;  // Ï
    case 0xd1: return 0x17;  // Ñ
    case 0xd3: return 0x18;  // Ó
    case 0xd4: return 0x19;  // Ô
    case 0xd6: return 0x1a;  // Ö
    case 0xd9: return 0x1b;  // Ù
    case 0xda: return 0x1c;  // Ú
    case 0xdb: return 0x1d;  // Û
    case 0xdc: return 0x1e;  // Ü
    case 0xdf: return 0x1f;  // ß (the game keeps it in its capitals: SCHLIEßEN)
    default: return 0;
    }
}

// a string into EE RAM (gui_put, gui_pages.h)
uint32_t put(uint32_t at, const std::string& s, uint32_t n) { return gui_put(at, s, n); }

uint32_t table_bytes() { return (5 + static_cast<uint32_t>(g_n) + 1) * kEntry; }

// orig: (none) (M7) the Options list's table with our entries put in place (after Audio / Visual, before Quit Game); false when the
// table is not level 1's
bool swap_in() {
    if (g_swaps > 0) {
        ++g_swaps;
        return true;
    }
    for (int i = 0; i < 5; ++i)
        if (lw(kTable() + i * kEntry) != kGameIds[i]) return false;
    if (lw(kTable() + 5 * kEntry) != 0) return false;
    const uint32_t n = table_bytes();
    for (uint32_t i = 0; i < n; ++i) g_saved[i] = static_cast<uint8_t>(lbu(kTable() + i));
    const uint32_t av = kTable() + kAudioVisual * kEntry;
    uint32_t quit[4];
    for (uint32_t o = 0; o < 4; ++o) quit[o] = lw(kTable() + kQuit * kEntry + o * 4);
    for (int k = 0; k < g_n; ++k) {  // ours: the Audio / Visual entry's action (it opens that page's screen) and picture
        const uint32_t e = kTable() + (kQuit + k) * kEntry;
        sw(e, kTextBase + k);
        sw(e + 4, 1);
        sw(e + 8, lw(av + 8));
        sw(e + 0xc, lw(av + 0xc));
    }
    const uint32_t q = kTable() + (kQuit + g_n) * kEntry;
    for (uint32_t o = 0; o < 4; ++o) {
        sw(q + o * 4, quit[o]);
        sw(q + kEntry + o * 4, 0);
    }
    g_swaps = 1;
    return true;
}
// orig: (none) (M7) the bytes after the game's first four entries put back (what the game wrote in those four kept)
void swap_out() {
    if (--g_swaps > 0) return;
    const uint32_t n = table_bytes();
    for (uint32_t i = kQuit * kEntry; i < n; ++i) sb(kTable() + i, g_saved[i]);
}

eer::TrRet call_orig(TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0,
                     float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    return orig(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
}
#define ORIG_ARGS a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19
#define HOOK_PARAMS                                                                                                                  \
    TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0, float f12, \
        float f13, float f14, float f15, float f16, float f17, float f18, float f19

// a game function called by address from the host: the exchange's registers as they were (the hook stands for a callee whose
// caller-saved registers its caller does not read, and the game's functions keep the s-registers)
struct XrKeep {
    eer::Q128 r[32];
    XrKeep() { std::memcpy(r, eer::g_xr, sizeof r); }
    ~XrKeep() { std::memcpy(eer::g_xr, r, sizeof r); }
};
void game(uint32_t addr, uint64_t a0 = 0, uint64_t a1 = 0, uint64_t a2 = 0) { dispatch_hook_call(addr, a0, a1, a2); }

// orig: (none) (M7) the text lookup 0x4181a0 (hook): our texts' ids, the title of our page
eer::TrRet text_hook(HOOK_PARAMS) {
    // (also the boot module's copy 0x3823f0: the main menu's Options shows our entries, src/game/front/fe_pages.h)
    if (!level1() && !(dispatch_overlay() == 0 && g_n > 0)) return call_orig(orig, ORIG_ARGS);
    const uint32_t id = static_cast<uint32_t>(a0);
    if (id >= kTextBase && id < kTextBase + static_cast<uint32_t>(g_n)) {
        const int k = static_cast<int>(id - kTextBase);
        return {put(kBlock + k * kSlot, gui_text(g_pages[k]->name), kSlot), f0};
    }
    if (id == kTitleId && g_mode >= 0 && dispatch_overlay() != 0) return {put(kBlock + kMaxPages * kSlot, gui_text(g_pages[g_mode]->name), kSlot), f0};
    // (M20) German's R1 help on the Options screens (R1 BILDPOSITION ANPASSEN) is too wide for the NTSC layout: Cross's UMSCHALTEN runs
    // under the R1 box. The PAL build's own shorter text (its bank's 0x1ebd), as the PAL layout has it
    if (id == kAdjustScreenId && lbu(kLanguage) == 3) return {put(kBlock + (kMaxPages + 1) * kSlot, "\x15" "BILD. ANPASSEN", kSlot), f0};
    return call_orig(orig, ORIG_ARGS);
}

// orig: (none) (M7) the Options list made (0x48e948, hook): with our entries; the Audio / Visual screen the game's own again
eer::TrRet options_list_hook(HOOK_PARAMS) {
    if (!level1()) return call_orig(orig, ORIG_ARGS);
    g_mode = -1;
    if (!swap_in()) return call_orig(orig, ORIG_ARGS);
    const eer::TrRet r = call_orig(orig, ORIG_ARGS);
    swap_out();
    // the rows shown at a time: the game's 5 (its frame has 5 bars; 0x48e948 shows up to 6, its sixth row is drawn under the
    // frame's edge), the list scrolling over the others
    if (lw(kList() + 0x10) > 5) sw(kList() + 0x10, 5);
    return r;
}

// orig: (none) (M7) the Options page's picture of the selected row (0x48e830, hook): with our entries
eer::TrRet options_picture_hook(HOOK_PARAMS) {
    if (!level1() || !swap_in()) return call_orig(orig, ORIG_ARGS);
    const eer::TrRet r = call_orig(orig, ORIG_ARGS);
    swap_out();
    return r;
}

// orig: (none) (M7) the Options page's input (0x48e670, hook; a1 the presses): with our entries; Cross on one of ours shows its
// page on the Audio / Visual screen (the entry's action, that page's), on Audio / Visual the game's own
eer::TrRet options_input_hook(HOOK_PARAMS) {
    if (!level1() || !swap_in()) return call_orig(orig, ORIG_ARGS);
    if ((a1 & kCross) != 0) {
        const int sel = static_cast<int>(lw(kList() + 4) + lw(kList() + 8));
        if (sel == kAudioVisual) g_mode = -1;
        else if (sel >= kQuit && sel < kQuit + g_n) g_mode = sel - kQuit;
    }
    const eer::TrRet r = call_orig(orig, ORIG_ARGS);
    swap_out();
    return r;
}

uint32_t cell(int col, int row) { return lw(kList() + 0xb0) + (lw(kList() + 0x14) * static_cast<uint32_t>(row) + static_cast<uint32_t>(col)) * kCell; }

// orig: (none) (M7) the Audio / Visual page's rows' texts and values (0x48d1a8, hook): ours while our page is shown; its picture
// as the original shows it (the selected row's, 30 frames after the cursor stops)
eer::TrRet av_values_hook(HOOK_PARAMS) {
    if (!level1() || g_mode < 0) return call_orig(orig, ORIG_ARGS);
    const XrKeep keep;
    const GuiPage& p = *g_pages[g_mode];
    std::string name, value;
    for (int i = 0; i < p.rows; ++i) {
        name.clear();
        value.clear();
        p.row(i, name, value);
        put(cell(0, i), gui_text(name) + ":", kCell - 4);
        put(cell(1, i), gui_text(value), kCell - 4);
    }
    const int32_t sel = static_cast<int32_t>(lw(kAvSel()));
    if (sel >= 0) {
        if (static_cast<int32_t>(lw(kAvPicRow())) != sel) sw(kAvPicDelay(), 0x1e);
        const int32_t d = static_cast<int32_t>(lw(kAvPicDelay()));
        if (d != 0) {
            sw(kAvPicDelay(), static_cast<uint32_t>(d - 1));
            if (d - 1 == 0) {
                game(0x005131a0, kPicture, static_cast<uint64_t>(p.picture));
                game(0x00512d70, kPicture, 1);
            }
        }
        sw(kAvPicRow(), static_cast<uint32_t>(sel));
    }
    return {0, f0};
}

// orig: (none) (M7) the Audio / Visual page's input (0x48d0c8, hook; a1 the presses): Left / Right / Cross step our selected row
// (the game's toggle sound); Triangle, Start, Select as the game's
eer::TrRet av_input_hook(HOOK_PARAMS) {
    if (!level1() || g_mode < 0 || (a1 & (kCross | kLeft | kRight)) == 0) return call_orig(orig, ORIG_ARGS);
    const XrKeep keep;
    const GuiPage& p = *g_pages[g_mode];
    const int32_t sel = static_cast<int32_t>(lw(kAvSel()));
    if (sel >= 0 && sel < p.rows) {
        p.step(sel, (a1 & kLeft) != 0 ? -1 : (a1 & kRight) != 0 ? 1 : 0);
        game(0x004a7368, 4, 0, 0);
    }
    return {0, f0};
}

// orig: (none) (M7) the Audio / Visual page's volume sliders (0x48d720, hook): hidden while our page is shown
eer::TrRet av_sliders_hook(HOOK_PARAMS) {
    if (!level1() || g_mode < 0) return call_orig(orig, ORIG_ARGS);
    const XrKeep keep;
    for (uint32_t id = 0x001e0007; id <= 0x001e000c; ++id) game(0x00512d70, id, 0);
    return {0, f0};
}
}  // namespace

void gui_pages_set(const GuiPage* const* pages, int n) {
    g_n = n < 0 ? 0 : n > kMaxPages ? kMaxPages : n;
    for (int i = 0; i < g_n; ++i) g_pages[i] = pages[i];
}

int gui_pages_count() { return g_n; }

const GuiPage* gui_page(int k) { return k >= 0 && k < g_n ? g_pages[k] : nullptr; }

int gui_page_rows() { return level1() && g_mode >= 0 ? g_pages[g_mode]->rows : -1; }

void gui_pages_set_translator(std::string (*tr)(const std::string&)) { g_tr = tr; }

std::string gui_text(const std::string& english) { return g_tr != nullptr && !english.empty() ? g_tr(english) : english; }

uint32_t gui_put(uint32_t at, const std::string& s, uint32_t n) {
    uint32_t w = 0;
    for (size_t i = 0; i < s.size() && w + 1 < n; ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            sb(at + w++, (c >= 0x20 && c < 0x7f) ? static_cast<uint32_t>(std::toupper(c)) : (c >= 0x10 && c <= 0x19) ? c : '?');  // (0x10..0x19: the font's pad glyphs)
            continue;
        }
        // (M20) a UTF-8 sequence: its code point, an accented letter as the font's pair
        int more = (c & 0xe0) == 0xc0 ? 1 : (c & 0xf0) == 0xe0 ? 2 : (c & 0xf8) == 0xf0 ? 3 : 0;
        uint32_t cp = more == 1 ? (c & 0x1fu) : more == 2 ? (c & 0x0fu) : (c & 0x07u);
        for (; more > 0 && i + 1 < s.size() && (static_cast<unsigned char>(s[i + 1]) & 0xc0) == 0x80; --more) cp = (cp << 6) | (static_cast<unsigned char>(s[++i]) & 0x3fu);
        const uint32_t f = more == 0 ? font_accent(cp) : 0;
        if (f != 0 && w + 2 < n) {
            sb(at + w++, 0x80);
            sb(at + w++, f);
        } else if (f == 0) {
            sb(at + w++, '?');
        } else {
            break;  // (the pair does not fit)
        }
    }
    sb(at + w, 0);
    return at;
}

void gui_pages_install() {
    dispatch_set_hook(0x004181a0, &text_hook);
    dispatch_set_hook(0x0048e948, &options_list_hook);
    dispatch_set_hook(0x0048e830, &options_picture_hook);
    dispatch_set_hook(0x0048e670, &options_input_hook);
    dispatch_set_hook(0x0048d1a8, &av_values_hook);
    dispatch_set_hook(0x0048d0c8, &av_input_hook);
    dispatch_set_hook(0x0048d720, &av_sliders_hook);
}

}  // namespace rac3
