// The PC's weapon actions (see controls.h). Host code, not a port: what it reads and calls is the game's (level 1's addresses, each
// level's through its map: src/game/level_map.h); the decompiled code it follows is quoted in docs/input.md.
#include <enhance/controls.h>

#include <enhance/advanced.h>
#include <game/dispatch.h>
#include <game/level_map.h>
#include <game/lib/ee_regs.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/vu/vu0.h>

#include <rac/control/quick_tap.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iterator>

namespace rac3::enhance {

namespace {

// ---- the game's memory (RAC3 NTSC-U, level 1's addresses; the core's, below 0x1d5680, are the same in every level) ----
constexpr uint32_t IN_HAND = 0x001a5e08;        // the item in Ratchet's hand (the player block 0x1a4be0 + 0x1228)
constexpr uint32_t ASKED = 0x001a71d8;          // the item asked for (the quick select's and 0x449ae8's request)
constexpr uint32_t HERO_MOBY = 0x001a71a0;      // his moby (0 before a level's hero exists)
constexpr uint32_t HERO_STATE = 0x001a71a4;     // his state
constexpr uint32_t HERO_KIND = 0x001a71c4;      // (byte) which quick select opens: 0 / 3 Ratchet's (0x41aac8), 1 Clank's (0x41be10)
constexpr uint32_t HEALTH = 0x001a7430;
constexpr uint32_t RINGS = 0x001d4c60;          // the quick select's two rings of 8 items (0x1d4c60, 0x1d4c80)
constexpr uint32_t VERSION = 0x001425c0;        // each item's version: its row in the items' table
constexpr uint32_t OWNED = 0x00142ca0;          // a byte an item: owned
constexpr uint32_t AMMO = 0x001427f0;           // each item's ammo (a word)
constexpr uint32_t BUSY = 0x001ccfd4;           // the quick select's release does nothing while it is set
constexpr uint32_t SWITCHES = 0x001a7d00;       // the switch counters the release keeps (0x1a7d00, 0x1a7d04, 0x1a7d08)
constexpr uint32_t LEVEL = 0x001d545c;
constexpr uint32_t PLAY_TIME = 0x001d4c38;
constexpr int ITEMS = 0x9c;
uint32_t MODE() { return LV(0x001d6694); }      // the game mode: 0 gameplay
uint32_t ITEM_ROWS() { return LV(0x002c5640); } // the items' table, 0xf0 a row: +0x10 the model, +0x84 ammo kind, +0x8a the most ammo
uint32_t HUD() { return LV(0x002e6110); }       // the HUD elements, 0x90 each: +0x34 the update, +0x71 the frames since the
                                                // selection moved, +0x74 the selection (the quick select: slot 3)
uint32_t QS_UPDATE() { return LV(0x0041ab20); } // the quick select's update (Ratchet's)
uint32_t QS_COUNT() { return LV(0x001dfde0); }  // its slots (8)
uint32_t QS_PAGES() { return LV(0x001dfde8); }  // its pages' slot arrays (0x1c a slot: +0 its icon, 0 empty; +0x18 the item)
uint32_t QS_PAGE() { return LV(0x001d680c); }   // the page shown
uint32_t FN_MODEL_LOADED() { return LV(0x00429fc8); }  // (model): loaded
uint32_t FN_MODEL_LOAD() { return LV(0x00429db0); }    // (model): load it
uint32_t FN_RECENT() { return LV(0x00503930); }        // (item): the recent items' list

int32_t r32(uint32_t a) { return ee_read<int32_t>(a); }
uint32_t ru(uint32_t a) { return ee_read<uint32_t>(a); }
uint8_t r8(uint32_t a) { return ee_read<uint8_t>(a); }
void w32(uint32_t a, uint32_t v) { ee_write<uint32_t>(a, v); }

// A game function called as the game's code calls it (dispatch_tr, the uniform ABI), between frames: the register exchange and
// VU0's registers the suspended frame left put back afterwards (as the debug menu's game_call)
uint64_t game_call(uint32_t addr, uint64_t a0) {
    std::array<eer::Q128, 32> xr;
    std::copy(std::begin(eer::g_xr), std::end(eer::g_xr), xr.begin());
    const VUState vu = vu0::global().st;
    const eer::TrRet r = dispatch_tr(addr, a0, 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
    std::copy(xr.begin(), xr.end(), std::begin(eer::g_xr));
    vu0::global().st = vu;
    return r.v0;
}

std::atomic<bool> g_held[2] = {};  // the actions held (next, previous): the host's thread writes, the game's reads
bool g_was[2] = {};                // held at the last game frame
int g_pending = 0;                 // an item waiting for its model to load (0 none)
int g_pending_frames = 0;
bool g_log = false;                // (testing) RAC3_HOST_INPUT_LOG

uint32_t row(int item) { return ITEM_ROWS() + static_cast<uint32_t>(r8(VERSION + static_cast<uint32_t>(item))) * 0xf0; }

// Where the game could open Ratchet's quick select this frame, Triangle aside: the conditions both its openers share, the hero's
// own (0x503b68, the quick select without the game's Quick Select pause) and the gameplay mode's (0x4b5368, with it: 0x143a06 set)
bool could_open() {
    if (r32(MODE()) != 0 || ru(HERO_MOBY) == 0 || r32(HEALTH) < 1) return false;
    const uint8_t kind = r8(HERO_KIND);  // (a byte: lbu 0x25e4 of the player block)
    if (kind != 0 && kind != 3) return false;
    if (r32(LV(0x002d1630)) != 0 || r32(LV(0x001dfbc8)) < 8 || r8(0x001a71d2) != 0 || r8(0x001a5dfc) == 2) return false;
    const int32_t state = r32(HERO_STATE);
    if (state == 0x58 || state == 0x74 || state == 0x39 || state == 0x1c || state == 0x31) return false;
    if (!(ee_read<float>(LV(0x001df9d0)) < 0.2f)) return false;
    const bool free = ee_read<int16_t>(0x001a4db2) != 0;  // (0x503b68: the locks below do not hold then)
    if (r8(0x001a71cd) != 0 && !free) return false;
    if (r8(0x001a71c8) != 0 && !free) return false;
    return true;
}

// The item put in Ratchet's hand as the quick select's release does (0x41ab20): false while its model is not loaded yet
bool equip(int item) {
    if (ru(BUSY) != 0) return true;  // (the release does nothing then)
    const uint32_t model = ru(row(item) + 0x10);
    if (game_call(FN_MODEL_LOADED(), model) == 0) {
        game_call(FN_MODEL_LOAD(), model);
        return false;
    }
    if (r32(IN_HAND) != item && r32(SWITCHES) != -1) w32(SWITCHES, ru(SWITCHES) + 1);
    if (r32(SWITCHES + 4) < r32(PLAY_TIME)) w32(SWITCHES + 4, ru(PLAY_TIME));
    w32(SWITCHES + 8, ru(SWITCHES + 8) | 1u << (r8(LEVEL) & 31) | 0x80000000u);
    w32(ASKED, static_cast<uint32_t>(item));
    game_call(FN_RECENT(), static_cast<uint64_t>(item));
    if (ee_read<int16_t>(row(item) + 0x84) != 0) {
        const int32_t most = ee_read<uint16_t>(row(item) + 0x8a);
        if (most < r32(AMMO + static_cast<uint32_t>(item) * 4)) w32(AMMO + static_cast<uint32_t>(item) * 4, static_cast<uint32_t>(most));
    }
    if (g_log) std::printf("[items] item 0x%x asked for (in hand 0x%x)\n", item, r32(IN_HAND));
    return true;
}

// The next (dir 1) / previous (-1) item: the open ring's selection moved, or the rings' next item put in hand (controls.h)
void item_cycle(int dir) {
    const uint32_t e = HUD() + 3 * 0x90;
    if (HUD() == 0) return;
    const uint32_t update = ru(e + 0x34);
    if (update != 0 && update == QS_UPDATE()) {  // the ring open
        const int32_t n = r32(QS_COUNT());
        const uint32_t pages = ru(QS_PAGES());
        if (n <= 0 || n > 16 || pages == 0) return;
        const uint32_t slots = ru(pages + ru(QS_PAGE()) * 4);
        if (slots == 0) return;
        const int32_t sel = r32(e + 0x74);
        const int32_t base = sel < 0 ? (dir > 0 ? -1 : n) : sel;
        for (int32_t k = 1; k <= n; ++k) {
            const int32_t t = ((base + dir * k) % n + n) % n;
            const uint32_t slot = slots + static_cast<uint32_t>(t) * 0x1c;
            if (ru(slot) != 0 && ru(slot + 0x18) != 0) {
                w32(e + 0x74, static_cast<uint32_t>(t));
                ee_write<uint8_t>(e + 0x71, 0);  // (the choice shown afresh, as the game's own move)
                if (g_log) std::printf("[items] ring open: selection %d -> %d (item 0x%x)\n", sel, t, ru(slot + 0x18));
                return;
            }
        }
        return;
    }
    if (update != 0 || g_pending != 0 || !could_open()) {
        if (g_log) std::printf("[items] not now (hud slot 3 %08x, pending 0x%x)\n", update, g_pending);
        return;
    }
    constexpr int n = 16;
    const int32_t now = r32(IN_HAND);
    auto item_at = [](int i) { return r32(RINGS + static_cast<uint32_t>(i) * 4); };
    int base = dir > 0 ? -1 : n;
    for (int i = 0; i < n; ++i)
        if (item_at(i) == now) { base = i; break; }
    for (int k = 1; k <= n; ++k) {
        const int t = ((base + dir * k) % n + n) % n;
        const int32_t item = item_at(t);
        if (item <= 0 || item >= ITEMS || item == now || (item >= 0x24 && item <= 0x26)) continue;
        if (!equip(item)) {
            g_pending = item;
            g_pending_frames = 0;
            if (g_log) std::printf("[items] item 0x%x: its model loading\n", item);
        }
        return;
    }
}

// ---- Tap Triangle (rac1's; the engine's rac/control/quick_tap.h; controls.h) ----
std::atomic<bool> g_triangle{false};  // held (the host's thread writes)
rac::control::RingTap g_tap;          // (the game's thread)

constexpr uint32_t WRENCH = 9;  // (a swing puts it in hand: no choice of the player's)
bool can_take(uint32_t item) {
    return item > 0 && item < static_cast<uint32_t>(ITEMS) && item != WRENCH && !(item >= 0x24 && item <= 0x26) && r8(OWNED + item) != 0;
}

void tap_frame(int slots) {
    if (slots == 0) return g_tap.reset();
    const uint32_t hud = HUD(), e = hud + 3 * 0x90, hand = ru(IN_HAND);
    const uint32_t update = hud != 0 ? ru(e + 0x34) : 0;
    const bool open = update != 0 && update == QS_UPDATE();
    if (!open && can_take(hand) && could_open()) g_tap.items.observe(hand);
    if (!g_tap.step(g_triangle.load(std::memory_order_relaxed), open, open && r32(e + 0x74) >= 0, ru(ASKED))) return;
    const uint32_t item = g_tap.items.choose(slots, can_take);
    if (g_log) std::printf("[items] tap: item 0x%x after 0x%x\n", item, hand);
    if (item == 0 || item == hand || g_pending != 0) return;
    if (!equip(static_cast<int>(item))) {
        g_pending = static_cast<int>(item);
        g_pending_frames = 0;
    }
}

// ---- (M22) the Direct mouse: the follow camera (rac1's advanced_mouse_camera on RAC3's cam0_turn; controls.h) ----
constexpr uint32_t kCamTurn = 0x003e7668;       // cam0_turn: the hook's key (level 1's; every level's copy)
uint32_t FN_ROTATE() { return LV(0x0040cca0); } // (a0 out, a1 vector, a2 axis, f12 angle): a vector turned about an axis
uint32_t PLAYERS() { return LV(0x001e2b20); }   // the players' blocks, 0x460 each: +0x20 the up axis (cam0_turn's)
const float CAM_PITCH_RANGE = eer::u2f(0x3f32b8c2u); // the stick's pitch target at full tilt (cam0_turn's 0.6982)
constexpr float CAM_PITCH_DEAD = 0.3f;          // its dead zone (cam0_turn's)
std::atomic<bool> g_follow_ran{false};          // player 0's follow camera turned in gameplay since the host last asked
std::atomic<bool> g_pitch_reset{false};         // (the host's thread: it did not; the mouse's pitch let go)
std::atomic<float> g_look[2] = {};              // the angles of the host frame (x, y), taken once by the camera
bool g_mouse_pitch_on = false;                  // the mouse holds the pitch (since its last movement, until the stick's)
float g_mouse_pitch = 0.0f;                     // its pitch target (the spring's units: -1..1)

// A game function as the game's code calls it, from a hook (in the middle of the game's frame): the register exchange and VU0's
// registers put back afterwards, the callee's work left in memory only
void game_call_v(uint32_t addr, uint64_t a0, uint64_t a1, uint64_t a2, float f12) {
    std::array<eer::Q128, 32> xr;
    std::copy(std::begin(eer::g_xr), std::end(eer::g_xr), xr.begin());
    const VUState vu = vu0::global().st;
    dispatch_tr(addr, a0, a1, a2, 0, 0, 0, 0, 0, 0.0f, f12, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
    std::copy(xr.begin(), xr.end(), std::begin(eer::g_xr));
    vu0::global().st = vu;
}

float heading(uint32_t v) { return std::atan2(ee_read<float>(v + 4), ee_read<float>(v)); }

// orig: (none) (M22) cam0_turn 0x3e7668 (hook; a0 the camera, f12 the yaw input, f13 the pitch input): with the Direct mouse's angles,
// rac1's advanced_mouse_camera (rac1-native-game's src/game/enhance/advanced.cpp) on RAC3's offsets, then the game's cam0_turn
eer::TrRet cam_turn_hook(TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3,
                         float f0, float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    const uint32_t cam = static_cast<uint32_t>(a0);
    if (lv_here() && cam != 0 && r32(cam + 0x94) == 0) {  // (player 0's camera: the host's mouse is port 0's)
        if (g_pitch_reset.exchange(false, std::memory_order_relaxed)) g_mouse_pitch_on = false;
        if (r32(MODE()) == 0) g_follow_ran.store(true, std::memory_order_relaxed);
        const float dx = g_look[0].exchange(0.0f, std::memory_order_relaxed), dy = g_look[1].exchange(0.0f, std::memory_order_relaxed);
        const uint32_t w = ru(cam + 0x70), s = w + 0x1e0, off = w + 0x180;
        const bool log = g_log && (dx != 0.0f || dy != 0.0f || f12 != 0.0f);  // (testing: the mouse's or the stick's turn)
        const float h0 = log ? heading(off) : 0.0f;
        const float b0 = f13;
        if (dx != 0.0f)  // (the offset turned by +a turns the view's heading by +a, as cam0_turn's yaw: the mouse's right is -a)
            game_call_v(FN_ROTATE(), off, off, PLAYERS() + 0x20, -dx);
        if ((r32(s + 0x10) & 2) != 0 || CAM_PITCH_DEAD < std::fabs(f13)) {  // a scripted pitch, or the stick's: theirs
            g_mouse_pitch_on = false;
        } else {
            if (dy != 0.0f) {  // (a positive pitch input raises the camera: the view looks down, as the mouse moved down)
                if (!g_mouse_pitch_on) g_mouse_pitch = ee_read<float>(s + 8);
                g_mouse_pitch_on = true;
                g_mouse_pitch = std::clamp(g_mouse_pitch + dy / CAM_PITCH_RANGE, -1.0f, 1.0f);
            }
            if (g_mouse_pitch_on) {  // the spring at the target, at rest, and the input that asks for it (cam0_turn: (b -+ 0.3) / 0.7)
                ee_write<float>(s + 8, g_mouse_pitch);
                ee_write<float>(s + 0xc, 0.0f);
                const float k = 1.0f - CAM_PITCH_DEAD;
                f13 = g_mouse_pitch == 0.0f ? 0.0f : (0.0f < g_mouse_pitch ? g_mouse_pitch * k + CAM_PITCH_DEAD : g_mouse_pitch * k - CAM_PITCH_DEAD);
            }
        }
        if (log) {
            const float h1 = heading(off);
            const eer::TrRet r = orig(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
            std::printf("[direct] view heading %.5f (the frame before); look %.5f %.5f: offset heading %.5f -> %.5f (turned %.5f) -> after cam0_turn %.5f; yaw input %.3f, pitch input "
                        "%.3f -> %.3f, spring %.4f (target %.4f rad)\n", heading(cam), dx, dy, h0, h1, std::remainder(h1 - h0, 6.2831853f), heading(off), f12,
                        b0, f13, ee_read<float>(s + 8), ee_read<float>(s + 8) * CAM_PITCH_RANGE);
            return r;
        }
    }
    return orig(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19);
}

}  // namespace

bool controls_mouse_direct() {
    const bool ran = g_follow_ran.exchange(false, std::memory_order_relaxed);
    if (!ran) g_pitch_reset.store(true, std::memory_order_relaxed);  // (another camera, a menu: the follow camera's own pitch when back)
    return ran;
}

void controls_host_look(float x, float y) {
    g_look[0].store(x, std::memory_order_relaxed);
    g_look[1].store(y, std::memory_order_relaxed);
}

void controls_camera_install() {
    g_log = std::getenv("RAC3_HOST_INPUT_LOG") != nullptr;
    dispatch_set_hook(kCamTurn, &cam_turn_hook);
}

void controls_host_items(bool next, bool prev) {
    g_held[0].store(next, std::memory_order_relaxed);
    g_held[1].store(prev, std::memory_order_relaxed);
}

void controls_host_triangle(bool held) { g_triangle.store(held, std::memory_order_relaxed); }

void controls_game_frame(bool tap) {
    static const bool log = [] {
        g_log = std::getenv("RAC3_HOST_INPUT_LOG") != nullptr;
        return g_log;
    }();
    (void)log;
    const bool held[2] = {g_held[0].load(std::memory_order_relaxed), g_held[1].load(std::memory_order_relaxed)};
    if (!lv_here()) {  // (the front end, a level without a map: the game's functions above are not there)
        g_was[0] = held[0];
        g_was[1] = held[1];
        g_pending = 0;
        if (dispatch_front()) g_tap.reset();  // (the next game's items are its own)
        return;
    }
    if (g_pending != 0) {  // (an item whose model was loading: put in hand once loaded, while the hand could still change)
        if (++g_pending_frames > 120 || !could_open() || ru(HUD() + 3 * 0x90 + 0x34) != 0) {
            if (g_log) std::printf("[items] item 0x%x dropped (%d frames)\n", g_pending, g_pending_frames);
            g_pending = 0;
        }
        else if (equip(g_pending)) g_pending = 0;
    }
    for (int i = 0; i < 2; ++i) {
        if (held[i] && !g_was[i]) item_cycle(i == 0 ? 1 : -1);
        g_was[i] = held[i];
    }
    tap_frame(tap ? advanced_quick_tap() : 0);
}

}  // namespace rac3::enhance
