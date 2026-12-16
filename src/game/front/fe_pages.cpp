// The main menu's Options with our pages (fe_pages.h): hooks over the front end's Options screen, and its list made again with
// our rows' count.
#include <game/front/fe_pages.h>

#include <game/common.h>
#include <game/dispatch.h>
#include <game/level_map.h>
#include <game/lib/ee_regs.h>
#include <game/lib/orig_regs.h>
#include <game/ovl/gui_pages.h>

#include <cctype>
#include <cstring>
#include <string>

namespace rac3 {

namespace {
// the Options list's table (the boot module's data): 5 entries of 0x10 bytes, ended by a 0 text id
constexpr uint32_t kBootTable = 0x0037f8b0;  // (at its own address in the front end read back: table())
constexpr uint32_t kEntry = 0x10;
constexpr uint32_t kGameIds[5] = {0x508, 0x509, 0x148, 0x146, 0x14f};  // 16:9, Progressive Scan, 0x148, 0x146, the language
constexpr int kMaxOurs = 4;  // our entries: in the places of the first four (16:9, Progressive Scan, Subtitles: M17, Sound: M20)
constexpr int kLangEntry = 4;  // the language's entry (its handler ours with the five languages: M17)
// the presses (the menu's pad word *(0x1d52fc) + 0x1c4, the frame 0x3b5978's s0)
constexpr uint32_t kCross = 0x40, kTriangle = 0x10, kRight = 0x2000, kLeft = 0x8000;
// our entries' handler (Cross: the table's +8, called by address): an address no code of the game has, in the PS2 kernel's
// first megabyte (beside gui_pages.cpp's strings at 0xf0000)
constexpr uint32_t kHandler = 0x000f0f00;
constexpr uint32_t kLangHandler = 0x000f0f08;  // (M17) the language's, when the host gives one
constexpr uint32_t kTextBase = 0x7e00;           // our pages' names (gui_pages.cpp's text ids)
constexpr uint32_t kBlock = 0x000f0800, kSlot = 0x40;  // our strings here: the page's title
constexpr uint32_t kTitle = 0x001c0004;           // the screen's title element (0x3e7ee8: its text)

uint32_t table() { return front_addr(kBootTable); }

int g_mode = -1;      // our page shown in the list (gui_pages' index), -1 the game's list
int g_pending = -1;   // the page Cross chose (the handler ran inside the input's original)
int g_swaps = 0;
uint8_t g_saved[(kLangEntry + 1) * kEntry];
const GuiPage* g_fe[kMaxOurs] = {};
int g_fe_n = 0;
PortedFn g_lang = nullptr;

bool on() { return dispatch_front() && g_fe_n > 0; }
const GuiPage* fe_page(int k) { return k >= 0 && k < g_fe_n ? g_fe[k] : nullptr; }

uint32_t put(uint32_t at, const std::string& s, uint32_t n) { return gui_put(at, s, n); }  // (M20: the accents, gui_pages.h)

// orig: (none) (M10) the table with our entries in the places of 16:9 and Progressive Scan (their handlers ours, their help kept)
bool swap_in() {
    if (g_swaps > 0) {
        ++g_swaps;
        return true;
    }
    for (int i = 0; i < 5; ++i)
        if (lw(table() + i * kEntry) != kGameIds[i]) return false;
    for (uint32_t i = 0; i < sizeof g_saved; ++i) g_saved[i] = static_cast<uint8_t>(lbu(table() + i));
    for (int k = 0; k < g_fe_n; ++k) {
        sw(table() + k * kEntry, kTextBase + static_cast<uint32_t>(k));
        sw(table() + k * kEntry + 8, kHandler);
    }
    if (g_lang != nullptr) sw(table() + kLangEntry * kEntry + 8, kLangHandler);
    g_swaps = 1;
    return true;
}
void swap_out() {
    if (--g_swaps > 0) return;
    for (uint32_t i = 0; i < sizeof g_saved; ++i) sb(table() + i, g_saved[i]);
}

#define HOOK_PARAMS                                                                                                                  \
    TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0, float f12, \
        float f13, float f14, float f15, float f16, float f17, float f18, float f19
#define ORIG_ARGS a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19

struct XrKeep {
    eer::Q128 r[32];
    XrKeep() { std::memcpy(r, eer::g_xr, sizeof r); }
    ~XrKeep() { std::memcpy(eer::g_xr, r, sizeof r); }
};
// a function of the boot module called by address (its copy in the front end read back)
eer::TrRet game(uint32_t addr, uint64_t a0 = 0, uint64_t a1 = 0, uint64_t a2 = 0, uint64_t a3 = 0, float f12 = 0, float f13 = 0,
                float f14 = 0, float f15 = 0, float f16 = 0) {
    return dispatch_tr(front_addr(addr), a0, a1, a2, a3, 0, 0, 0, 0, 0.0f, f12, f13, f14, f15, f16, 0.0f, 0.0f, 0.0f);
}
float bits(uint32_t w) {
    float f;
    std::memcpy(&f, &w, 4);
    return f;
}
float lwf(uint32_t a) { return bits(lw(a)); }
void swf(uint32_t a, float f) {
    uint32_t w;
    std::memcpy(&w, &f, 4);
    sw(a, w);
}
uint32_t list() { return static_cast<uint32_t>(game(0x003b9eb0, 0).v0); }

// orig: 0x003b5f78 — the Options screen's list made, its rows' count `count` (the original counts the table's entries), the
// rows' first column empty (the refresh writes it)
void list_make(int32_t count) {
    const EeFrame frame(0xa0);
    const uint32_t sp = frame.sp;
    const uint32_t gp = GP;
    sw(gp - 0x3ebc, 0xffffffffu);
    sw(gp - 0x3eb8, 0xffffffffu);
    sw(gp - 0x3eb4, 0xffffffffu);
    sw(gp - 0x3ec0, 0xffffffffu);
    sw(sp + 0, 0x9000);
    const uint32_t buf = static_cast<uint32_t>(game(0x003b5250, 4).v0);
    const float f21 = bits(0x3f00182f), f6 = lwf(gp - 0x3ea8), f4 = lwf(gp - 0x3ea4), f5 = lwf(gp - 0x3ea0);
    // (the original shows up to 6 rows for its own 5; the frame has 5 bars and a sixth row is drawn under its edge, as on the pause
    // menu's page (gui_pages.cpp): a page of ours with 6 rows or more shows 5, the list scrolling over the others)
    const int32_t shown = count < 6 ? count : 5;
    const float f2 = (f4 - f6) - f5;
    sw(sp + 0x08, 0x14);
    sw(sp + 0x14, 2);
    sw(sp + 0x04, buf);
    sw(sp + 0x10, static_cast<uint32_t>(shown));
    swf(sp + 0x1c, bits(0x3f126e98));
    swf(sp + 0x20, bits(0x3d822bbf));
    swf(sp + 0x30, 1.0f);
    swf(sp + 0x38, f2);
    sw(sp + 0x0c, static_cast<uint32_t>(count));
    swf(sp + 0x18, 1.0f);
    swf(sp + 0x24, f6);
    swf(sp + 0x28, f4);
    swf(sp + 0x2c, 1.0f);
    swf(sp + 0x34, f5);
    for (uint32_t o = 0x3c; o <= 0x50; o += 4) sw(sp + o, 0);
    game(0x003b9f48, list(), sp);
    const float f20 = bits(0x3f510881);
    game(0x003bae90, list(), 0, 0, 0, f21, f20, bits(0x3d3851ec), bits(0x3d2e147b), bits(0x3eb33333));
    game(0x003baeb0, list(), 0, 0, 0, f21, bits(0x3f32de33), f20, bits(0x3ea12125));
    game(0x003ba7c0, list(), 1, 0, 0, bits(0x3d072b02), bits(0x3bda3c21), bits(0x3cf5c28f));
    game(0x003ba638, list(), 0, 1, 3);
    game(0x003ba638, list(), 1, 2, 3);
    for (int32_t i = 0; i < count; ++i) put(static_cast<uint32_t>(game(0x003ba110, list(), 0, static_cast<uint64_t>(i)).v0), "", 2);
}

// orig: (none) (M10) our page shown in the list (k >= 0), or the game's list again (-1)
void show(int k) {
    g_mode = k;
    if (k >= 0) {
        list_make(fe_page(k)->rows);
    } else {
        swap_in();
        game(0x003b5f78);  // (the original, through the hook: the table has our entries)
        swap_out();
    }
}

// orig: (none) (M10) our entries' handler (Cross on one, called by the input's original through the table)
void handler() {
    const int sel = static_cast<int>(lw(GP - 0x3ec8));
    if (sel >= 0 && sel < g_fe_n) g_pending = sel;
}
// orig: (none) (M17) the language's handler (Cross on its entry): the host's (the five languages)
void lang_handler() {
    if (g_lang != nullptr) g_lang();
}

// orig: (none) (M10) the list made (0x3b5f78, hook): the game's with our entries, or our page's
eer::TrRet list_hook(HOOK_PARAMS) {
    if (!on()) return orig(ORIG_ARGS);
    g_mode = -1;  // (the screen opened: the game's list; our page is made by show, not through here)
    if (!swap_in()) return orig(ORIG_ARGS);
    const eer::TrRet r = orig(ORIG_ARGS);
    swap_out();
    return r;
}

uint32_t cell(int col, int row) { return static_cast<uint32_t>(game(0x003ba110, list(), static_cast<uint64_t>(col), static_cast<uint64_t>(row)).v0); }

// orig: (none) (M10) the list's texts and values (0x3b6220, hook): the game's with our entries (no value), or our rows
eer::TrRet refresh_hook(HOOK_PARAMS) {
    if (!on()) return orig(ORIG_ARGS);
    if (g_mode < 0) {
        if (!swap_in()) return orig(ORIG_ARGS);
        const eer::TrRet r = orig(ORIG_ARGS);
        swap_out();
        const XrKeep keep;
        for (int k = 0; k < g_fe_n; ++k) put(cell(1, k), "", 2);  // (the values the original wrote for 16:9, Progressive Scan, Subtitles, Sound)
        return r;
    }
    const XrKeep keep;
    const GuiPage& p = *fe_page(g_mode);
    std::string name, value;
    for (int i = 0; i < p.rows; ++i) {
        name.clear();
        value.clear();
        p.row(i, name, value);
        put(cell(0, i), gui_text(name), 0x30);
        put(cell(1, i), gui_text(value), 0x30);
    }
    game(0x003e7ee8, kTitle, put(kBlock, gui_text(p.name), kSlot));
    return {0, f0};
}

// orig: (none) (M10) the selected row and its help (0x3b5ee0, hook): ours, the selection only (our rows have no help)
eer::TrRet update_hook(HOOK_PARAMS) {
    if (!on()) return orig(ORIG_ARGS);
    if (g_mode < 0) {
        if (!swap_in()) return orig(ORIG_ARGS);
        const eer::TrRet r = orig(ORIG_ARGS);
        swap_out();
        return r;
    }
    const XrKeep keep;
    const int32_t sel = static_cast<int32_t>(game(0x003b9f38, list()).v0);
    if (sel >= 0) sw(GP - 0x3ec8, static_cast<uint32_t>(sel));
    return {0, f0};
}

// orig: (none) (M10) the input (0x3b5dc8, hook; a1 the presses): the game's with our entries (Cross on one shows its page); on our
// page Left / Right / Cross step the selected row (the game's toggle sound), Triangle the list again
eer::TrRet input_hook(HOOK_PARAMS) {
    if (!on()) return orig(ORIG_ARGS);
    if (g_mode < 0) {
        if (!swap_in()) return orig(ORIG_ARGS);
        g_pending = -1;
        const eer::TrRet r = orig(ORIG_ARGS);
        swap_out();
        if (g_pending >= 0) {
            const XrKeep keep;
            show(g_pending);
            g_pending = -1;
        }
        return r;
    }
    const XrKeep keep;
    if ((a1 & kTriangle) != 0) {
        game(0x003a5608, 4, 0, 0);
        show(-1);
        return {0, f0};
    }
    if ((a1 & (kCross | kLeft | kRight)) != 0) {
        const GuiPage& p = *fe_page(g_mode);
        const int32_t sel = static_cast<int32_t>(lw(GP - 0x3ec8));
        if (sel >= 0 && sel < p.rows) {
            p.step(sel, (a1 & kLeft) != 0 ? -1 : (a1 & kRight) != 0 ? 1 : 0);
            game(0x003a5608, 4, 0, 0);
        }
    }
    return {0, f0};
}
}  // namespace

void fe_pages_set(const GuiPage* const* pages, int n, PortedFn language) {
    g_fe_n = n < kMaxOurs ? n : kMaxOurs;
    for (int k = 0; k < g_fe_n; ++k) g_fe[k] = pages[k];
    g_lang = language;
}

void fe_pages_install() {
    dispatch_register(kHandler, &handler, 0);
    dispatch_register(kLangHandler, &lang_handler, 0);
    dispatch_set_hook(0x003b5f78, &list_hook);
    dispatch_set_hook(0x003b6220, &refresh_hook);
    dispatch_set_hook(0x003b5ee0, &update_hook);
    dispatch_set_hook(0x003b5dc8, &input_hook);
}

}  // namespace rac3
