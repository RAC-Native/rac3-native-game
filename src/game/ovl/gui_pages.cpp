// The Options pages of ours (gui_pages.h): the hooks over level 1's Options list and Audio / Visual page.
#include <game/ovl/gui_pages.h>

#include <game/common.h>
#include <game/dispatch.h>
#include <game/level_map.h>
#include <game/lib/ee_regs.h>

#include <game/ovl/pause_list.h>
#include <game/ovl/menu_frame.h>
#include <game/ovl/menu_snapshot.h>
#include <game/ovl/menu_native.h>
#include <algorithm>
#include <bit>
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
constexpr uint32_t kL1 = 0x4, kR1 = 0x8, kBack = 0x10;
constexpr int kWindow = 6, kCapacity = 24;
constexpr const char* titles[] = {"CONTROLS",   "DISPLAY", "GRAPHICS", "SOUND", "LANGUAGE", "GAMEPLAY",
                                  "Controller", "Style",   "Buttons",  "Mouse", "Feedback"};
constexpr uint32_t kPauseText = 0x7e20;
constexpr uint32_t kPauseBlock = 0xf0200; // 0xf0800 starts the front end
constexpr uint32_t kTitleSlot = kPauseBlock + 7 * kSlot;
constexpr uint32_t kTitleElement = 0x000d0005;  // the frame's title (0x512fe8: its text)
constexpr uint32_t kCameraByte = 0x001439f4;    // the saved camera mode, put in force by 0x510530
PauseModel model = nullptr;
struct PauseState {
    Section section = Section::Controls;
    int returnRow = 0;
    int cameraRow = -1;
    bool resumeAfterCamera = false;
    int last = 0, lastFirst = 0; // the frame before's
    int title = -1;

    bool opening = true;
    bool resetPending = false;
    unsigned wide = 0;
    HintLine hint;
    int mode = -1;
    bool child() const { return section >= Section::Controller; }
};
PauseState ui;
int entries() { return model ? kSections - 1 : g_n; }

int g_swaps = 0;   // (the table swapped in: nested calls leave it)
uint8_t g_saved[(5 + kSections + 1) * kEntry];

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

uint32_t table_bytes() { return (5 + static_cast<uint32_t>(entries()) + 1) * kEntry; }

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
    if (model) {
        // Controls takes the camera entry's place and pad illustration.
        // Leave the original camera action in the restored table for the hub.
        sw(kTable() + 2 * kEntry, kPauseText);
        sw(kTable() + 2 * kEntry + 8, lw(av + 8));
    }
    for (int k = 0; k < entries(); ++k) { // ours: the Audio / Visual entry's action (it opens that page's screen) and picture
        const uint32_t e = kTable() + (kQuit + k) * kEntry;
        sw(e, (model ? kPauseText + 1 : kTextBase) + k);
        sw(e + 4, 1);
        sw(e + 8, lw(av + 8));
        sw(e + 0xc, lw(av + 0xc));
    }
    const uint32_t q = kTable() + (kQuit + entries()) * kEntry;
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
    if (model)
        for (uint32_t i = 2 * kEntry; i < 3 * kEntry; ++i) sb(kTable() + i, g_saved[i]);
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
    if (!level1() && !(dispatch_front() && g_n > 0)) return call_orig(orig, ORIG_ARGS);
    const uint32_t id = static_cast<uint32_t>(a0);
    if (model && !dispatch_front()) {
        if (id >= kPauseText && id < kPauseText + kSections) {
            const int i = id - kPauseText;
            return {put(kPauseBlock + i * kSlot, gui_text(section_title(static_cast<Section>(i))), kSlot), f0};
        }
        if (id == kTitleId && ui.mode >= 0) return {put(kTitleSlot, menu_title(ui.section), kSlot), f0};
    }
    if (id >= kTextBase && id < kTextBase + static_cast<uint32_t>(g_n)) {
        const int k = static_cast<int>(id - kTextBase);
        return {put(kBlock + k * kSlot, gui_text(g_pages[k]->name), kSlot), f0};
    }
    if (id == kTitleId && ui.mode >= 0 && !dispatch_front()) return {put(kBlock + kMaxPages * kSlot, gui_text(g_pages[ui.mode]->name), kSlot), f0};
    // (M20) German's R1 help on the Options screens (R1 BILDPOSITION ANPASSEN) is too wide for the NTSC layout: Cross's UMSCHALTEN runs
    // under the R1 box. The PAL build's own shorter text (its bank's 0x1ebd), as the PAL layout has it
    if (id == kAdjustScreenId && lbu(kLanguage) == 3) return {put(kBlock + (kMaxPages + 1) * kSlot, "\x15" "BILD. ANPASSEN", kSlot), f0};
    return call_orig(orig, ORIG_ARGS);
}

// orig: (none) The list clip and the two bevels belong to the screen.
// Move them together. The original picture and its border are separate
// elements. Addresses are resolved for the current player on every visit.
uint32_t element(uint32_t id) {
    const auto gui = LV(0x001e1660);
    if (!lw(gui + 4)) return 0;
    const auto bank = dispatch_hook_call(0x00511e28, gui).v0;
    return bank ? static_cast<uint32_t>(dispatch_hook_call(0x00511368, bank, id).v0) : 0;
}

void publish_root() {
    const int sel = static_cast<int>(lw(kList() + 4) + lw(kList() + 8));
    menu_publish({}, Section::Controls, sel, 0, false, true, false);
}

void full_frame(uint32_t picture, const PauseList* page = nullptr) {
    // The illustration stays hidden on our pages: the game's own picture
    // update for the selected row loads a texture into it and shows it.
    game(0x00512d70, picture, 0);
    game(0x00512d70, picture - 1, 1);
    const bool root = picture != kPicture;
    if (root) publish_root();
    menu_frame(element, kList(), picture, root ? 6 : 8, static_cast<int>(lw(kList() + 8)), root ? 0.12f : 0.09f, page);
}

// orig: (none) (M7) the Options list made (0x48e948, hook): with our entries; the Audio / Visual screen the game's own again
eer::TrRet options_list_hook(HOOK_PARAMS) {
    if (!level1()) return call_orig(orig, ORIG_ARGS);
    ui.mode = -1;
    if (!swap_in()) return call_orig(orig, ORIG_ARGS);
    // 0x494ee0 copies origin and pitch when it builds the animated labels.
    // Place six row centres in the full-height frame.
    const auto origin = LV(0x001d8e6c), pitch = LV(0x001d8e70);
    const auto oldOrigin = lw(origin), oldPitch = lw(pitch);
    if (model) {
        sw(origin, std::bit_cast<uint32_t>(0.20f));
        sw(pitch, std::bit_cast<uint32_t>(0.12f));
    }
    const eer::TrRet r = call_orig(orig, ORIG_ARGS);
    swap_out();
    if (model) {
        sw(origin, oldOrigin);
        sw(pitch, oldPitch);
        const XrKeep keep;
        full_frame(0x001c0003);
        // Keep the original localized labels, including the encoded accents.
        for (uint32_t i = 0; i < lw(kList() + 0xc); ++i) {
            const auto at = lw(kList() + 0xb0) + i * kCell;
            for (uint32_t j = 0; j + 3 < kCell - 4; ++j) {
                if (lbu(at + j)) continue;
                sb(at + j, ' ');
                sb(at + j + 1, ' ');
                sb(at + j + 2, '>');
                sb(at + j + 3, 0);
                break;
            }
        }
        return r;
    }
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
    if (model) {
        const XrKeep keep;
        full_frame(0x001c0003);
    }
    return r;
}

// orig: (none) (M7) the Options page's input (0x48e670, hook; a1 the presses): with our entries; Cross on one of ours shows its
// page on the Audio / Visual screen (the entry's action, that page's), on Audio / Visual the game's own
eer::TrRet options_input_hook(HOOK_PARAMS) {
    if (!level1() || !swap_in()) return call_orig(orig, ORIG_ARGS);
    // Camera's native Back opens Options. Once that screen owns the
    // widget again, use the normal Controls action to restore its parent.
    const int resume = ui.cameraRow;
    if (model && ui.resumeAfterCamera) {
        // The native Camera action always goes through Options. Forward
        // Start once so the parent performs its own resume action.
        ui.resumeAfterCamera = false;
        a1 = 0x800;
    } else if (model && resume >= 0) {
        ui.cameraRow = -1;
        sw(kList() + 4, 0);
        sw(kList() + 8, 2);
        a1 = kCross;
    }
    if (model && (a1 & (kLeft | kRight))) a1 &= ~(kLeft | kRight | kCross);
    const bool root = ui.mode < 0;
    if ((a1 & kCross) != 0) {
        const int sel = static_cast<int>(lw(kList() + 4) + lw(kList() + 8));
        ui = {};
        if (resume >= 0) ui.returnRow = resume;
        if (model && sel == 2)
            ui.mode = 0;
        else if (sel >= kQuit && sel < kQuit + entries())
            ui.mode = sel - kQuit + (model ? 1 : 0);
        if (model && ui.mode >= 0) ui.section = static_cast<Section>(ui.mode);
    }
    const eer::TrRet r = call_orig(orig, ORIG_ARGS);
    swap_out();
    // Runs every frame on the Options list: a picture the game shows after
    // its delay is hidden again before the frame is drawn.
    if (model && root && ui.mode < 0) {
        const XrKeep keep;
        game(0x00512d70, 0x001c0003, 0);
        publish_root();
    }
    return r;
}

uint32_t cell(int col, int row) {
    return lw(kList() + 0xb0) + (lw(kList() + 0x14) * static_cast<uint32_t>(row) + static_cast<uint32_t>(col)) * kCell;
}

// orig: (none) The native widget creates two columns of ten labels (eight
// bars and two for animation). Extend the left label across both columns
// only for non-interactive lines. No change to the frame geometry.
void width(int row, float w) {
    const auto id = dispatch_hook_call(0x004950c8, kList(), 0, row + 1).v0;
    dispatch_hook_call(0x00513ea8, id, 0, 0, 0, 0, 0, 0, 0, 0, w, std::bit_cast<float>(lw(kList() + 0x30)));
}

void select_row(int pos) {
    const int first = std::max(0, pos - kWindow + 1);
    sw(kList() + 4, first);
    sw(kList() + 8, pos - first);
    sw(kAvSel(), pos);
    ui.last = pos;
    ui.lastFirst = first;
}

void pause_values() {
    if (ui.opening) {
        select_row(ui.returnRow);
        ui.opening = false;
    }
    auto page = model(ui.section, -1, 0);
    const int n = std::min(static_cast<int>(page.rows.size()), kCapacity - 3);
    if (!n) return;
    int sel = static_cast<int>(lw(kAvSel()));
    // Down from the last bar of a longer list: the two status bars under it
    // are skipped by the widget (flag 4), the row behind them is the next one.
    // Its own slide by one row (+0x1c the state, +0x58 how far) is not for this.
    if (sel > ui.last && ui.last == ui.lastFirst + kWindow - 1) {
        sel = ui.last + 1;
        sw(kList() + 0x1c, 0);
        sw(kList() + 0x58, 0);
    }
    sel = std::clamp(sel, page.tab >= 0 && n > 1 ? 1 : 0, n - 1);
    const int first = std::clamp(static_cast<int>(lw(kList() + 4)), std::max(0, sel - kWindow + 1), std::min(sel, std::max(0, n - kWindow)));
    sw(kList() + 4, first);
    sw(kList() + 8, sel - first);
    sw(kAvSel(), sel);
    ui.last = sel;
    ui.lastFirst = first;
    // 0x495c98 skips a cell marked 4 in column zero, which is also drawn
    // muted: the status bars and the free ones. It needs a free cell to land
    // on past them, so a list that goes on has one more at its end.
    const int foot = first + kWindow;
    const bool more = foot < n;
    const int cells = std::max(n, kWindow) + 2 + (more ? 1 : 0);
    sw(kList() + 0xc, cells);
    for (int i = 0; i < cells; ++i)
        sw(cell(0, i) + 0x40, (i < n || (more && i == cells - 1)) && i != foot && i != foot + 1 ? 0 : 4);
    for (int i = 0; i < 8; ++i) {
        put(cell(0, first + i), "", 64);
        put(cell(1, first + i), "", 64);
    }
    const int title = static_cast<int>(ui.section);
    if (ui.title != title) {
        ui.title = title;
        game(0x00512fe8, kTitleElement, put(kTitleSlot, menu_title(ui.section), kSlot));
    }
    unsigned wide = 1u << 7;
    const auto& active = page.rows[sel];
    if (active.type != RowType::Reset) ui.resetPending = false;
    for (int i = first; i < std::min(n, first + kWindow); ++i) {
        const auto& r = page.rows[i];
        std::string name = r.name, value = r.label(i == sel);
        if (i == 0 && page.tab >= 0) {
            auto tab = [&](int k) {
                constexpr const char* labels[] = {"MODERN", "3rd", "Strafe", "1st"};
                const auto t = gui_text(labels[k]);
                return page.tab == k ? ">" + t + "<" : t;
            };
            wide |= 1;
            name = "\x14  " + tab(0) + "   " + tab(1) + "   " + tab(2) + "   " + tab(3) + "  \x15";
            value.clear();
        }
        put(cell(0, i), name, 64);
        put(cell(1, i), value, 64);
    }
    // The bars left free hold the page's guide, outside the cursor's range,
    // in the game's muted colour.
    if (!page.guide.empty()) {
        const int lines = static_cast<int>(page.guide.size());
        for (int i = 0, at = std::max(n + 1, kWindow - 1 - lines); i < lines && at + i < kWindow; ++i) {
            wide |= 1u << (at + i);
            put(cell(0, at + i), page.guide[i], 64);
        }
    }
    put(cell(0, foot), page.tab >= 0 ? page.rows[0].name + ": " + page.rows[0].value : "", 64);
    const std::string pos = (first > 0 ? "- " : "") + std::to_string(sel + 1) + "/" + std::to_string(n) + (more ? " +" : "");
    put(cell(1, foot), pos, 64);
    if (page.tab >= 0) wide |= 1u << 6;
    for (int i = 0; i < 8; ++i) {
        const unsigned bit = 1u << i;
        if ((ui.wide ^ wide) & bit) width(i, wide & bit ? (i == 6 ? 0.57f : 0.78f) : std::bit_cast<float>(lw(kList() + 0x40)));
    }
    ui.wide = wide;
    put(cell(0, foot + 1), ui.resetPending ? gui_text("Confirm reset") : ui.hint.line(active.help, 38), 64);
    full_frame(kPicture, &page);
    game(0x00512fe8, 0x000d0006, put(0x000f0400, row_prompt(active), kSlot));
    menu_publish(std::move(page), ui.section, sel, first, false, false, ui.resetPending);
}

// orig: (none) A row stepped. A camera mode chosen on Style is put in force as
// the game's own Camera page does as it closes (0x49cb48: the byte, 0x510530).
void step(int row, int direction) {
    const uint32_t before = lbu(kCameraByte);
    model(ui.section, row, direction);
    if (const uint32_t now = lbu(kCameraByte); now != before) game(0x00510530, now);
}

// orig: (none) The game moves its cursor before the input hook. Leave
// Start, Select and returning from a top-level page to the native menu.
bool pause_input(uint32_t keys, uint32_t screen) {
    const int sel = static_cast<int>(lw(kAvSel()));
    if (keys & 0x900) return false;
    if ((keys & kBack) && ui.resetPending) {
        ui.resetPending = false;
    } else if ((keys & kBack) && ui.child()) {
        ui.section = Section::Controls;
        select_row(ui.returnRow);
    } else if (ui.section == Section::Style && (keys & (kL1 | kR1))) {
        step(0, (keys & kL1) ? -1 : 1);
        const int n = static_cast<int>(model(ui.section, -1, 0).rows.size());
        select_row(std::clamp(sel, n > 1 ? 1 : 0, std::max(0, n - 1)));
    } else if (keys & (kLeft | kRight | kCross)) {
        const auto page = model(ui.section, -1, 0);
        if (sel < 0 || sel >= static_cast<int>(page.rows.size())) return true;
        const int dir = (keys & kLeft) ? -1 : (keys & kRight) ? 1 : 0;
        if (!page.rows[sel].accepts(dir)) return true;
        const int link = page.rows[sel].link;
        if (page.rows[sel].type == RowType::Reset && !ui.resetPending) {
            ui.resetPending = true;
        } else if (link == -1) {
            ui.resetPending = false;
            step(sel, dir);
        } else if (link == kLinkCamera) {
            // As in the original Camera action (0x48ef40), but close
            // the active Controls screen, not its Options parent.
            game(0x004a7368, 4);
            ui.cameraRow = sel;
            const auto camera = dispatch_hook_call(0x0049b908, 0);
            game(0x00513758, camera.v0);
            game(0x005120b8, screen);
            return true;
        } else {
            ui.returnRow = sel;
            ui.section = static_cast<Section>(link);
            select_row(0);
        }
    } else
        return false;
    game(0x004a7368, 4);
    return true;
}

// orig: (none) Camera keeps the game's diagram, explanations and values.
// Its first line reflects Style. Start at the first editable row, as for
// the game's own restricted camera list. No second mode selector.
HookFn prior_camera = nullptr;
HookFn prior_values = nullptr;
eer::TrRet camera_values_hook(HOOK_PARAMS) {
    // 0x49bf38 refreshes the values immediately after 0x49cbd0. That
    // handler gives changes priority, then opens Options for all three
    // exit keys. Only Triangle should restore the Controls row.
    if (level1() && ui.cameraRow >= 0) {
        const auto pad = lw(0x001d52fc);
        const uint32_t keys = pad ? lw(pad + 0x1c4) : 0;
        if (!(keys & 0xa040) && (keys & 0x900)) {
            ui.resumeAfterCamera = (keys & 0x800) != 0;
            ui.cameraRow = -1;
        }
    }
    return prior_values ? prior_values(orig, ORIG_ARGS) : call_orig(orig, ORIG_ARGS);
}
eer::TrRet camera_list_hook(HOOK_PARAMS) {
    const auto ret = prior_camera ? prior_camera(orig, ORIG_ARGS) : call_orig(orig, ORIG_ARGS);
    if (level1() && ui.mode == 0 && ui.section == Section::Controls && lw(kList() + 0xc) == 6) {
        const XrKeep keep;
        game(0x00495108, kList(), 0, 4);
        sw(kList() + 8, 1);
    }
    return ret;
}

// orig: (none) (M7) the Audio / Visual page's rows' texts and values (0x48d1a8, hook): ours while our page is shown; its picture
// as the original shows it (the selected row's, 30 frames after the cursor stops)
eer::TrRet av_values_hook(HOOK_PARAMS) {
    if (!level1() || ui.mode < 0) return call_orig(orig, ORIG_ARGS);
    const XrKeep keep;
    if (model) {
        pause_values();
        return {0, f0};
    }
    const GuiPage& p = *g_pages[ui.mode];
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
    if (model && level1() && ui.mode >= 0) {
        {
            const XrKeep keep;
            if (pause_input(static_cast<uint32_t>(a1), static_cast<uint32_t>(a0))) return {0, f0};
        }
        return call_orig(orig, ORIG_ARGS);
    }
    if (!level1() || ui.mode < 0 || (a1 & (kCross | kLeft | kRight)) == 0) return call_orig(orig, ORIG_ARGS);
    const XrKeep keep;
    const GuiPage& p = *g_pages[ui.mode];
    const int32_t sel = static_cast<int32_t>(lw(kAvSel()));
    if (sel >= 0 && sel < p.rows) {
        p.step(sel, (a1 & kLeft) != 0 ? -1 : (a1 & kRight) != 0 ? 1 : 0);
        game(0x004a7368, 4, 0, 0);
    }
    return {0, f0};
}

// orig: (none) (M7) the Audio / Visual page's volume sliders (0x48d720, hook): hidden while our page is shown
eer::TrRet av_sliders_hook(HOOK_PARAMS) {
    if (!level1() || ui.mode < 0) return call_orig(orig, ORIG_ARGS);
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

void gui_pause_set(PauseModel m) { model = m; }
PauseModel gui_pause_model() { return model; }

// Consumed on the game thread at frame handoff. No sticky "open" bit:
// leaving by Start, a native action or an overlay change stops publication.
static std::unique_ptr<MenuFrame> pending;
std::unique_ptr<MenuFrame> menu_take(bool hd) {
    auto m = std::move(pending);
    if (!hd || !model) return {};
    if (m || (!dispatch_front() && !level1())) return m;
    return NativeMenu(dispatch_front()).snapshot(int(lbu(kLanguage)), ui.mode);
}

void menu_publish(PauseList list, Section section, int selected, int first, bool front, bool root, bool confirming) {
    if (root) {
        // Several native callbacks may refresh the same root in one frame.
        if (pending && pending->root && pending->front == front && pending->selected == selected &&
            pending->language == static_cast<int>(lbu(kLanguage))) return;
        constexpr const char* names[] = {"Save", "Load", "CONTROLS", "Audio / Visual", "DISPLAY", "GRAPHICS",
                                         "SOUND", "LANGUAGE", "GAMEPLAY", "Quit Game"};
        constexpr const char* notes[] = {"Save progress", "Open a save", "Pad, aim and buttons", "Original options",
                                         "Window and resolution", "Quality and detail", "Mix and speakers",
                                         "Text and voices", "Game options", "Return to title"};
        constexpr const char* hints[] = {"Save your progress.", "Continue from a saved game.", "Set up your controller, aim and buttons.",
                                         "Open the game's audio and video settings.", "Choose the window size, resolution and field of view.",
                                         "Adjust lighting, shadows and effects.", "Choose the audio mix and output channels.",
                                         "Choose the languages for text and speech.", "Set up movies, fades and focus behaviour.",
                                         "Leave the game and return to the title screen."};
        list = {};
        for (int i = 0; i < 10; ++i) {
            if (front && (i < 2 || i == 3 || i == 9)) continue;
            list.rows.push_back({gui_text(names[i]), gui_text(notes[i]), gui_text(hints[i]), RowType::Choice, i});
        }
        first = 0;
    }
    if (selected < 0 || selected >= static_cast<int>(list.rows.size())) return;
    if (!pending) pending = std::make_unique<MenuFrame>();
    auto& screen = *pending;
    screen.list = std::move(list);
    screen.section = section;
    screen.selected = selected;
    screen.first = first;
    screen.front = front;
    screen.root = root;
    screen.confirming = confirming;
    screen.language = static_cast<int>(lbu(kLanguage));
}

std::string row_prompt(const PauseRow& row) {
    if (row.link != -1) return "\x10 " + gui_text("Open");
    if (row.type == RowType::Tab) return "\x14  \x15";
    if (row.type == RowType::Action || row.type == RowType::Reset) return "\x10 " + gui_text("Select");
    return (row.cross() ? "\x10  " : "") + std::string("< > ") + gui_text("Change");
}

std::string menu_title(Section section) {
    std::string title = gui_text("OPTIONS") + " > ";
    if (section >= Section::Controller) title += gui_text("CONTROLS") + " > ";
    return title + gui_text(section_title(section));
}
std::string HintLine::line(const std::string& help, size_t limit) {
    if (text != help) {
        text = help;
        ticks = 0;
    }
    if (help.size() <= limit) return help;
    std::vector<std::string> lines;
    for (size_t start = 0; start < help.size();) {
        size_t end = help.size();
        if (end - start > limit) {
            end = help.rfind(' ', start + limit);
            if (end == std::string::npos || end <= start) end = start + limit;
        }
        lines.push_back(help.substr(start, end - start));
        start = end;
        while (start < help.size() && help[start] == ' ') ++start;
    }
    return lines[(ticks++ / 180) % lines.size()];
}
const char* section_title(Section section) { return titles[static_cast<int>(section)]; }
bool gui_grouped_page() { return model && level1() && ui.mode >= 0; }
int gui_page_rows() {
    if (!level1() || ui.mode < 0) return -1;
    return model ? kCapacity : g_pages[ui.mode]->rows;
}

void gui_pages_set_translator(std::string (*tr)(const std::string&)) { g_tr = tr; }

std::string gui_text(const std::string& english) { return g_tr != nullptr && !english.empty() ? g_tr(english) : english; }

std::string menu_glyphs(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            out.push_back((c >= 0x20 && c < 0x7f) ? static_cast<uint32_t>(std::toupper(c)) : (c >= 0x10 && c <= 0x19) ? c : '?');  // (0x10..0x19: the font's pad glyphs)
            continue;
        }
        // (M20) a UTF-8 sequence: its code point, an accented letter as the font's pair
        int more = (c & 0xe0) == 0xc0 ? 1 : (c & 0xf0) == 0xe0 ? 2 : (c & 0xf8) == 0xf0 ? 3 : 0;
        uint32_t cp = more == 1 ? (c & 0x1fu) : more == 2 ? (c & 0x0fu) : (c & 0x07u);
        for (; more > 0 && i + 1 < s.size() && (static_cast<unsigned char>(s[i + 1]) & 0xc0) == 0x80; --more) cp = (cp << 6) | (static_cast<unsigned char>(s[++i]) & 0x3fu);
        const uint32_t f = more == 0 ? font_accent(cp) : 0;
        out.push_back(f ? static_cast<char>(0x7f + f) : '?');
    }
    return out;
}

uint32_t gui_put(uint32_t at, const std::string& s, uint32_t n) {
    uint32_t w = 0;
    for (unsigned char c : menu_glyphs(s)) {
        if (w + (c >= 0x80 ? 2 : 1) >= n) break;
        if (c >= 0x80) {
            sb(at + w++, 0x80);
            c -= 0x7f;
        }
        sb(at + w++, c);
    }
    sb(at + w, 0);
    return at;
}

void gui_pages_install() {
    if (model) {
        prior_values = dispatch_hook_of(0x0049cc58);
        dispatch_set_hook(0x0049cc58, &camera_values_hook);
        prior_camera = dispatch_hook_of(0x0049c590);
        dispatch_set_hook(0x0049c590, &camera_list_hook);
    }
    dispatch_set_hook(0x004181a0, &text_hook);
    dispatch_set_hook(0x0048e948, &options_list_hook);
    dispatch_set_hook(0x0048e830, &options_picture_hook);
    dispatch_set_hook(0x0048e670, &options_input_hook);
    dispatch_set_hook(0x0048d1a8, &av_values_hook);
    dispatch_set_hook(0x0048d0c8, &av_input_hook);
    dispatch_set_hook(0x0048d720, &av_sliders_hook);
}

}  // namespace rac3
