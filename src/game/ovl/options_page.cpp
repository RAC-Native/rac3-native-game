// Level 1's Options page's start, ported by hand (options_page.h). Its callees are the generated helpers, called by address as
// the original calls them (OrigRegs::tr: the registers it takes back at each call, regflow's, as the generated code reads them).
#include <game/ovl/options_page.h>

#include <game/common.h>
#include <game/level_map.h>
#include <game/ovl/gui_pages.h>

#include <bit>
#include <cstdlib>

namespace rac3 {

namespace {
uint32_t kRows() { return LV(0x002eb078); }   // the rows' table: 8 entries of 0xc bytes (text id, action, number)
uint32_t kCount() { return LV(0x001d8d90); }  // their count
bool g_trim = false;

float k(uint32_t u) { return std::bit_cast<float>(u); }
float lwf(uint32_t a) { return std::bit_cast<float>(lw(a)); }
void swf(uint32_t a, float v) { sw(a, std::bit_cast<uint32_t>(v)); }

// orig: (none) (M7) the table's Text and Voice rows (entries 6 and 7) moved up over 16:9 (WIDESCREEN, text 0x508) and
// PROGRESSIVE SCAN (0x509), entries 4 and 5; the count 6. False (the table left as it is) when it is not the one expected.
bool rows_trim() {
    if (lw(kRows() + 4 * 0xc) == 0x508 && lw(kRows() + 5 * 0xc) == 0x509) {
        for (uint32_t e = 0; e < 2; ++e)
            for (uint32_t o = 0; o < 0xc; o += 4) sw(kRows() + (4 + e) * 0xc + o, lw(kRows() + (6 + e) * 0xc + o));
        return true;
    }
    return lw(kRows() + 4 * 0xc) == 0x18e && lw(kRows() + 5 * 0xc) == 0x18d;  // (moved already: Text, Voice)
}
}  // namespace

void options_rows_trim(bool on) { g_trim = on; }
bool options_rows_trimmed() { return g_trim; }

// orig: 0x0048ce58
void options_page_start(OrigRegs& r) {
    const EeFrame frame(0x80);
    const uint32_t sp = frame.sp;
    frame.save(0x60, r.r[R_S0]);
    frame.save(0x68, r.r[R_RA]);
    float f20 = 0.0f, f21 = 0.0f;  // (the generated code's f20 / f21 on entry: its registers start at 0)
    swf(sp + 0x78, f21);
    swf(sp + 0x70, f20);
    const eer::Q128 s0_in = r.r[R_S0], ra_in = r.r[R_RA];
    // the rows' count: 8 (M7: 6, the game's own 16:9 and Progressive Scan left out; a page of ours shown on this screen: its rows,
    // gui_pages.h)
    const int ours = gui_page_rows();
    const uint32_t count = ours >= 0 ? static_cast<uint32_t>(ours) : g_trim && rows_trim() ? 6 : 8;
    r.set(R_S0, 8);
    sw(kCount(), count);
    r.tr(0x0047a280, LV(0x0048ce78), 0);
    r.set(R_AT, 0x3f000000);
    f21 = k(0x3f000000u);
    sw(sp + 0x0, r.w(R_V0));
    r.set(R_A0, 0);
    r.tr(0x0047a2d8, LV(0x0048ce8c), 0);
    // the list widget's description (on the stack): the rows, their places from the page's frame 0x1d8dac..0x1d8dc0
    r.set(R_AT, 0x3f513d53);
    f20 = k(0x3f513d53u);
    const float f6 = lwf(LV(0x001d8db8));
    r.set(R_A3, 0x14);
    const float f4 = lwf(LV(0x001d8dbc));
    r.set(R_A2, 2);
    const float f5 = lwf(LV(0x001d8dc0));
    r.set(R_A0, 0);
    float f0 = eer::fpu_sub(f4, f6);
    r.set(R_A1, lw(kCount()));
    r.set(R_AT, 0x3f800000);
    const float f1 = 1.0f;
    r.r[R_V1].lo = static_cast<int64_t>(r.r[R_A1].lo) < 9 ? 1 : 0;
    const float f3 = lwf(LV(0x001d8dac));
    f0 = eer::fpu_sub(f0, f5);
    const float f2 = lwf(LV(0x001d8db4));
    if (r.r[R_V1].lo != 0) r.r[R_S0].lo = r.r[R_A1].lo;
    sw(sp + 0x8, r.w(R_A3));
    sw(sp + 0x10, r.w(R_S0));
    sw(sp + 0x14, r.w(R_A2));
    sw(sp + 0xc, r.w(R_A1));
    sw(sp + 0x4, r.w(R_V0));
    // Eight visible centres, 0.19 .. 0.82, in place of the AV illustration.
    const bool full = gui_grouped_page();
    swf(sp + 0x1c, full ? 0.19f : f3);
    swf(sp + 0x20, full ? 0.09f : f2);
    swf(sp + 0x30, f1);
    swf(sp + 0x38, f0);
    swf(sp + 0x18, f1);
    swf(sp + 0x24, f6);
    swf(sp + 0x28, f4);
    swf(sp + 0x2c, f1);
    swf(sp + 0x34, f5);
    for (uint32_t o = 0x3c; o <= 0x50; o += 4) sw(sp + o, 0);
    r.f0 = f0;
    if (const char* e = std::getenv("RAC3_OPTIONS_DESC"))  // (testing: words of the list's description, <offset>=<hex>,..)
        for (const char* p = e; *p != '\0';) {
            char* q = nullptr;
            const uint32_t off = static_cast<uint32_t>(std::strtoul(p, &q, 16));
            if (q == p || *q != '=') break;
            p = q + 1;
            const uint32_t v = static_cast<uint32_t>(std::strtoul(p, &q, 16));
            sw(sp + off, v);
            p = *q == ',' ? q + 1 : q;
            if (q == p && *p != '\0') break;
        }
    r.tr(0x00494dd0, LV(0x0048cf28), 0x0000000au);
    r.set(R_A1, sp);
    r.move(R_A0, R_V0);
    r.tr(0x00494ee0, LV(0x0048cf34), 0x00000feau);  // the rows' list
    // the page's labels
    r.set(R_A0, 0);
    r.tr(0x00494dd0, LV(0x0048cf3c), 0x00000008u);
    r.set(R_AT, 0x3eb33333);
    r.fa[4] = k(0x3eb33333u);  // f16
    r.set(R_A1, 0);
    r.set(R_AT, 0x3d3851ec);
    r.fa[2] = k(0x3d3851ecu);  // f14
    r.fa[0] = f21;             // f12
    r.set(R_AT, 0x3d2e147b);
    r.fa[3] = k(0x3d2e147bu);  // f15
    r.fa[1] = f20;             // f13
    r.move(R_A0, R_V0);
    r.tr(0x00495f40, LV(0x0048cf74), 0);
    r.set(R_A0, 0);
    r.tr(0x00494dd0, LV(0x0048cf7c), 0x00000028u);
    r.set(R_AT, 0x3ee0d563);
    r.fa[3] = full ? 0.72f : k(0x3ee0d563u);
    r.fa[0] = f21;
    r.set(R_AT, 0x3f21d81f);
    r.fa[1] = full ? 0.505f : k(0x3f21d81fu);
    r.fa[2] = f20;
    r.move(R_A0, R_V0);
    r.tr(0x00495f60, LV(0x0048cfa4), 0);
    r.set(R_A0, 0);
    r.tr(0x00494dd0, LV(0x0048cfac), 0x00000008u);
    r.fa[0] = lwf(LV(0x001d8db0));
    r.move(R_A0, R_V0);
    r.set(R_AT, 0x3bda3c21);
    r.fa[1] = k(0x3bda3c21u);
    r.set(R_AT, 0x3cf5c28f);
    r.fa[2] = k(0x3cf5c28fu);
    r.set(R_A1, 1);
    r.tr(0x00495850, LV(0x0048cfd4), 0);
    r.set(R_A0, 0);
    r.tr(0x00494dd0, LV(0x0048cfdc), 0x0000000au);
    r.move(R_A0, R_V0);
    r.set(R_A1, 0);
    r.set(R_A2, 1);
    r.set(R_A3, 3);
    r.tr(0x00495648, LV(0x0048cff0), 0x00000fe8u);
    r.set(R_A0, 0);
    r.tr(0x00494dd0, LV(0x0048cff8), 0x0000000au);
    r.move(R_A0, R_V0);
    r.set(R_A1, 1);
    r.set(R_A2, 2);
    r.set(R_A3, 3);
    r.tr(0x00495648, LV(0x0048d00c), 0x00000ff8u);
    // the rows' values (0x48d1a8: each row's from the settings, by its text id)
    r.hook(0x0048d1a8, LV(0x0048d014), 0);  // (a hook point: our pages' rows, gui_pages.h)
    r.r[R_S0] = s0_in;
    r.r[R_RA] = ra_in;
}

}  // namespace rac3
