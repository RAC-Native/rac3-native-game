// The control style (see control_style.h). Host code, not a port: what it reads, writes and calls is the game's (level 1's addresses).
#include <enhance/control_style.h>

#include <enhance/advanced.h>
#include <enhance/page_text.h>
#include <game/dispatch.h>
#include <game/level_map.h>
#include <game/lib/ee_regs.h>
#include <game/lib/libpad.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/vu/vu0.h>

#if defined(__ANDROID__)
#include <rac/control/android_touch.h>
#endif
#include <rac/control/shot.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>

namespace rac3::enhance {

namespace {

// ---- the game's memory (the core's, below 0x1d5680: the same in every level) ----
constexpr uint32_t CONTROL_MODE = 0x001439f4;  // (byte) the Camera Mode, saved: 0 third person, 1 lock-strafe, 2 first person
constexpr uint32_t VIEW_OFFSET = 0x001a61e0;   // the aim's view from its pivot, in the aim's frame: x ahead, y to the left, z up
constexpr uint32_t PIVOT = 0x001a6100;         // the point the aim's view turns about: over the hero's feet, for the next frame
constexpr uint32_t PIVOT_HEIGHT = 0x001a62ac;  // its height as the game springs it (its speed after it)
constexpr uint32_t CAMERA_ASKED = 0x001a73ec;  // the camera type the hero asks for (0x4de348: 0x20 in a mode other than 0)
constexpr uint32_t IN_HAND = 0x001a5e08;       // the item in Ratchet's hand
constexpr uint32_t HERO_MOBY = 0x001a71a0;
constexpr uint32_t HERO_STATE = 0x001a71a4;
constexpr uint32_t HERO_GROUP = 0x001a71ac;    // the kind of state
constexpr uint32_t HERO_KIND = 0x001a71c4;     // (byte) 0 Ratchet himself
constexpr uint32_t HEALTH = 0x001a7430;
constexpr int WRENCH = 9;
constexpr int CAMERA_AIM = 0x20, CAMERA_LOOK = 4;

// The pivot's height: rac1's (1.2, its view 0.1 over it). The game's lock-strafe has 2, for a view 6 behind: from ours, twice as
// near, Ratchet would stand at the picture's bottom edge, his legs under it. Centred he is under the reticle: a little higher, for
// his ears to stay below it
constexpr float GAME_HEIGHT = 2.0f, SHOULDER_HEIGHT = 1.3f, CENTRED_HEIGHT = 1.6f;
constexpr float CEILING_ROOM = 0.3f, RAISE_STEP = 0.1f;  // (a raised pivot under a ceiling: lower_pivot)
constexpr uint32_t RAY_HIT = 0x001eaaa0;     // 0x3f8448's point
constexpr uint32_t RAY_TO = 0x001a6110;      // (16 bytes of the hero's the ray's end is put in for the call)

constexpr uint32_t CAMERA_ZONE = 0x001a4e18;   // frames left of a hold on the modes: the level's camera zones (0x3ec0b0) set 10 each frame
constexpr int ZONE_FRAMES = 10;
constexpr uint32_t AMMO = 0x001427f0;          // each item's ammo (a word)

constexpr uint16_t L2 = 0x0001, R2 = 0x0002, L1 = 0x0004, CIRCLE = 0x0020;

std::atomic<bool> g_want{false};   // L2 held (the host's thread writes, the game's reads)
std::atomic<bool> g_ready{false};  // the aim can start (the game's thread writes, the host's reads)
std::atomic<bool> g_on{false};     // the aim is on
std::atomic<uint32_t> g_trigger_l2{0}, g_trigger_r2{0};  // the triggers' effects: kind, a, b, c (a byte each, the kind on top)
std::atomic<uint64_t> g_frames{0};                       // the game's frames that set them
bool g_aim_frame = false;          // (the game's thread) in the aim object's frame, with our aim
bool g_zone = false;               // (the game's thread) the hold on the modes is a camera zone's

int32_t r32(uint32_t a) { return ee_read<int32_t>(a); }
uint32_t ru(uint32_t a) { return ee_read<uint32_t>(a); }
uint8_t r8(uint32_t a) { return ee_read<uint8_t>(a); }

// (a line at each change, a press of L2: always printed, so that a player's log tells what the style did)
void say(const char* what, const char* why) {
    std::printf("[modern] %s (%s), item 0x%x, mode %d\n", what, why, r32(IN_HAND), r8(CONTROL_MODE));
    std::fflush(stdout);
}

// A function of the game's called by address, between its frames or inside a hook: the register exchange and VU0's registers put back
// afterwards (as controls.cpp's game_call)
eer::TrRet call(uint32_t fn, uint64_t a0 = 0, uint64_t a1 = 0, uint64_t a2 = 0, uint64_t a3 = 0, uint64_t t0 = 0) {
    std::array<eer::Q128, 32> xr;
    std::copy(std::begin(eer::g_xr), std::end(eer::g_xr), xr.begin());
    const VUState vu = vu0::global().st;
    const eer::TrRet r = dispatch_tr(lv_addr(fn), a0, a1, a2, a3, t0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
    std::copy(xr.begin(), xr.end(), std::begin(eer::g_xr));
    vu0::global().st = vu;
    return r;
}
// 0x510530(mode), the game's own change of mode (its Controls page calls it when left)
void set_mode(int mode) { call(0x00510530, static_cast<uint64_t>(mode)); }

// Where the game lets a mode other than third person act (0x50ff18's conditions), in plain gameplay, as Ratchet, with a weapon, the
// quick select closed
// (null: it can; else why not, for the log)
const char* why_not() {
    if (!lv_here()) return "the level has no map";
    if (r32(LV(0x001d6694)) != 0) return "not in gameplay";
    if (ru(HERO_MOBY) == 0 || r32(HEALTH) < 1) return "no hero";
    if (r8(HERO_KIND) != 0) return "not Ratchet";
    if (r32(CAMERA_ZONE) != 0 && !(g_zone && advanced_aim_fixed_cameras())) return "a camera zone of the level";
    if (r32(HERO_GROUP) == 0x14) return "the hero's kind of state 0x14";
    const uint32_t cam = ru(LV(0x001e2b10));  // (the player's active camera: +0x86 its type; 5 takes the modes away)
    if (cam == 0) return "no camera";
    if (ee_read<int16_t>(cam + 0x86) == 5) return "a fixed camera of the level";
    const int32_t s = r32(HERO_STATE);
    if (s == 0x74 || s == 0x31 || s == 0x1c || s == 0x91 || s == 0xb0 || s == 0x76) return "the hero's state";
    if (const uint32_t hud = LV(0x002e6110); hud != 0 && ru(hud + 3 * 0x90 + 0x34) != 0) return "the quick select";
    const int32_t item = r32(IN_HAND);
    if (item <= 0 || item == WRENCH) return "no weapon in hand";
    return nullptr;
}

// The view's offset (rac1's modern aim: 3 behind, 0.75 to the right; RAC3's lock-strafe: 6 behind). The game's 0x510000 puts x back
// to -6 at the end of its aim's frame, after using it: x is written each frame
void set_view() {
    ee_write<float>(VIEW_OFFSET, -advanced_aim_distance());
    ee_write<float>(VIEW_OFFSET + 4, advanced_aim_centred() ? 0.0f : -advanced_aim_side());
}

// A hold on the modes that a camera zone made: from a frame it set its 10 until it has run out (others' holds are 2 and 4 frames)
void zone_frame() {
    const int32_t left = r32(CAMERA_ZONE);
    if (left == 0) g_zone = false;  // (cleared by us or run out: the zone's camera sets it again in the frame)
    else if (left == ZONE_FRAMES) g_zone = true;
    else if (left > ZONE_FRAMES) g_zone = false;
}

// The triggers' effects (rac1's, src/game/enhance/vibration.cpp): L2 resists softly where it aims; while aiming R2 is stiff, then gives
// way, kicks at a shot, and rattles with a weapon that fires fast
uint32_t pack(uint32_t kind, uint32_t a, uint32_t b, uint32_t c) { return kind << 24 | a << 16 | b << 8 | c; }
void triggers_frame(bool ready, bool on) {
    static int32_t item = 0, ammo = 0, fired = 1000, apart = 1000;  // (the shots: frames since the last, between the last two)
    const int32_t i = r32(IN_HAND), n = i > 0 && i < 0x100 ? r32(AMMO + static_cast<uint32_t>(i) * 4) : 0;
    if (fired < 1000) ++fired;
    if (i != item) fired = apart = 1000;
    else if (n < ammo) {
        apart = fired;
        fired = 0;
    }
    item = i;
    ammo = n;
    uint32_t l2 = 0, r2 = 0;
    if (advanced_adaptive_triggers() && (ready || on)) {
        l2 = pack(1, 0x40, 0x50, 0);
        if (on && advanced_trigger_fire()) {
            const bool fast = apart < 15;
            if (fast && fired < 15) r2 = pack(3, 30, 0xa0, 0x30);
            else if (fired < 4) r2 = pack(3, 60, 0xff, 0x00);
            else r2 = pack(2, 0x40, 0x90, 0xa0);
        }
    }
    g_trigger_l2.store(l2, std::memory_order_release);
    g_trigger_r2.store(r2, std::memory_order_release);
    g_frames.fetch_add(1, std::memory_order_acq_rel);
}

// The pivot put at our height: the style's, and the player's Aim Height over it. Over the game's own 2 nothing of the game's has looked
// for a ceiling: the last free height under one, taken at once and left by a step a frame
float g_raise = 0.0f;  // (the game's thread) the Aim Height in force
// The hero's up: (0, 0, 1), but on the moons, where he stands on every side of the ground (the game puts its pivot along it, 0x510000)
constexpr uint32_t HERO_UP = 0x001a6080;
std::array<float, 3> hero_up() {
    const std::array<float, 3> u = {ee_read<float>(HERO_UP), ee_read<float>(HERO_UP + 4), ee_read<float>(HERO_UP + 8)};
    const float n = u[0] * u[0] + u[1] * u[1] + u[2] * u[2];
    return n > 0.9f && n < 1.1f ? u : std::array<float, 3>{0.0f, 0.0f, 1.0f};
}
void pivot_raise(const std::array<float, 3>& up, float by) {
    for (uint32_t i = 0; i < 3; ++i) ee_write<float>(PIVOT + i * 4, ee_read<float>(PIVOT + i * 4) + up[i] * by);
}
void lower_pivot(bool start = false) {
    const float height = advanced_aim_centred() ? CENTRED_HEIGHT : SHOULDER_HEIGHT, wanted = advanced_aim_height();
    const std::array<float, 3> up = hero_up();
    pivot_raise(up, height - GAME_HEIGHT);
    float raise = wanted;
    if (height + wanted > GAME_HEIGHT) {
        std::array<uint32_t, 4> kept;
        for (uint32_t i = 0; i < 4; ++i) kept[i] = ru(RAY_TO + i * 4);
        for (uint32_t i = 0; i < 4; ++i) ee_write<uint32_t>(RAY_TO + i * 4, ru(PIVOT + i * 4));
        for (uint32_t i = 0; i < 3; ++i) ee_write<float>(RAY_TO + i * 4, ee_read<float>(PIVOT + i * 4) + up[i] * (wanted + CEILING_ROOM));
        if (call(0x003f8448, PIVOT, RAY_TO, 0, ru(HERO_MOBY), 0).v0 != 0) {
            float over = 0.0f;
            for (uint32_t i = 0; i < 3; ++i) over += (ee_read<float>(LV(RAY_HIT) + i * 4) - ee_read<float>(PIVOT + i * 4)) * up[i];
            raise = std::clamp(over - CEILING_ROOM, 0.0f, wanted);
        }
        for (uint32_t i = 0; i < 4; ++i) ee_write<uint32_t>(RAY_TO + i * 4, kept[i]);
        if (!start && raise > g_raise) raise = std::min(raise, g_raise + RAISE_STEP);
    }
    g_raise = raise;
    pivot_raise(up, raise);
}

void aim_start() {
    set_mode(1);
    ee_write<float>(0x001a6288, 1.0f);  // (what 0x50ee90 sets when it takes a mode up)
    ee_write<uint32_t>(0x001a628c, 0);
    ee_write<uint32_t>(0x001a629c, 0);
    set_view();
    // (the first frame's pivot, made in third person's, at the height the spring would reach: lower, what stands behind the hero would
    // push the view near him at each start)
    pivot_raise(hero_up(), GAME_HEIGHT - ee_read<float>(PIVOT_HEIGHT));
    ee_write<float>(PIVOT_HEIGHT, GAME_HEIGHT);
    ee_write<float>(PIVOT_HEIGHT + 4, 0.0f);
    lower_pivot(true);
}

// ---- the hooks ----
#define STYLE_HOOK_PARAMS                                                                                                                     \
    TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0, float f12, \
        float f13, float f14, float f15, float f16, float f17, float f18, float f19
#define STYLE_ORIG() orig(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19)

// The aim object's frame (from the hero's tick 0x4de348) with the lock-strafe's mode, the player's own after it. Its inversions and
// its Rotation Speed are kept by mode (0x143a10, 0x143a70, 0x143ad0, 8 words a mode): those of third person, the mode the player set
eer::TrRet aim_frame_hook(STYLE_HOOK_PARAMS) {
    if (!g_on.load(std::memory_order_relaxed) || r8(CONTROL_MODE) != 0) return STYLE_ORIG();
    static constexpr uint32_t kByMode[3] = {0x00143a10, 0x00143a70, 0x00143ad0};
    uint32_t own[3];
    for (int i = 0; i < 3; ++i) {
        own[i] = ru(kByMode[i] + 0x20);
        ee_write<uint32_t>(kByMode[i] + 0x20, ru(kByMode[i]));
    }
    set_view();
    ee_write<uint8_t>(CONTROL_MODE, 1);
    g_aim_frame = true;
    const eer::TrRet r = STYLE_ORIG();
    g_aim_frame = false;
    ee_write<uint8_t>(CONTROL_MODE, 0);
    for (int i = 0; i < 3; ++i) ee_write<uint32_t>(kByMode[i] + 0x20, own[i]);
    return r;
}

// The pivot's place (0x510000, from the aim object's frame): the game's, its spring and its stillness in a jump, lower. In the water
// (the kind of state 0x19, the state 0x6b) it stays 0.75 over the surface, as the game keeps it
eer::TrRet pivot_hook(STYLE_HOOK_PARAMS) {
    const eer::TrRet r = STYLE_ORIG();
    if (!g_aim_frame) return r;
    lower_pivot();
    if (r32(HERO_GROUP) == 0x19 || r32(HERO_STATE) == 0x6b)
        ee_write<float>(PIVOT + 8, std::max(ee_read<float>(PIVOT + 8), ee_read<float>(0x001a4f34) + 0.75f));
    return r;
}

// The mode in force (26 callers): the lock-strafe while the aim is on, where the game would let it be
eer::TrRet mode_hook(STYLE_HOOK_PARAMS) {
    if (!g_on.load(std::memory_order_relaxed) || r8(CONTROL_MODE) != 0) return STYLE_ORIG();
    ee_write<uint8_t>(CONTROL_MODE, 1);
    const eer::TrRet r = STYLE_ORIG();
    ee_write<uint8_t>(CONTROL_MODE, 0);
    return r;
}

// ---- the game's Controls / Camera page (0x49b908; its screen's frame 0x49bf38 writes the values and the pad picture every frame) ----
constexpr uint32_t PAGE_MODE = 0x002ed780;       // the Camera Mode row's value: 0 third person, 1 first person, 2 lock-strafe
constexpr uint32_t PAD_L2 = 0x0054000a + 8, PAD_R2 = 0x0054000a + 12;  // the picture's elements (0x49cda8)
constexpr uint32_t PAD_TEXT = 0x001d95e0;        // two strings of 0x20 bytes the page makes at its start (0x49cf28): the same two
                                                 // buttons' with the other modes ("<L2> Look Mode", "<R2> Crouch")
std::array<uint8_t, 0x40> g_pad_text{};          // those, while ours are there
bool g_pad_ours = false;

bool page_modern() { return advanced_modern() && r32(LV(PAGE_MODE)) == 0; }
void put_text(uint32_t at, const std::string& t, size_t room) {
    const size_t n = std::min(t.size(), room - 1);
    for (size_t i = 0; i < n; ++i) ee_write<uint8_t>(at + static_cast<uint32_t>(i), static_cast<uint8_t>(t[i]));
    ee_write<uint8_t>(at + static_cast<uint32_t>(n), 0);
}
void style_set(rac::control::Style to) {
    Advanced a = advanced();
    a.control.style = to;
    advanced_set(a);
}

eer::TrRet page_texts_hook(STYLE_HOOK_PARAMS) {  // 0x49cf28: the page's start
    g_pad_ours = false;
    return STYLE_ORIG();
}

// 0x49c368: the selected row's value stepped (always forward, round). Camera Mode: THIRD-PERSON, ours, then the game's next
eer::TrRet page_step_hook(STYLE_HOOK_PARAMS) {
    const bool camera_row = r8(HERO_KIND) != 1 && static_cast<int32_t>(call(0x00494e58, call(0x00494dd0, 0).v0).v0) == 0;  // (as Clank: locked)
    if (camera_row) {
        if (r32(LV(PAGE_MODE)) == 0 && !advanced_modern()) {
            call(0x004a7368, 3, 0, 0);  // (the row's sound, as the game's step)
            style_set(rac::control::Style::kModern);
            return {0, 0.0f};
        }
        if (advanced_modern()) style_set(rac::control::Style::kThirdPerson);
    }
    return STYLE_ORIG();
}

eer::TrRet page_values_hook(STYLE_HOOK_PARAMS) {  // 0x49cc58: the rows' values written
    const eer::TrRet r = STYLE_ORIG();
    if (page_modern())
        if (const uint32_t at = static_cast<uint32_t>(call(0x004950a8, call(0x00494dd0, 0).v0, 1, 0).v0); at != 0) put_text(at, page_text("MODERN MODE"), 0x20);
    return r;
}

eer::TrRet page_pad_hook(STYLE_HOOK_PARAMS) {  // 0x49cda8: the pad picture's labels
    const eer::TrRet r = STYLE_ORIG();
    const uint32_t at = LV(PAD_TEXT);
    const bool modern = page_modern();
    if (modern != g_pad_ours) {
        for (uint32_t i = 0; i < g_pad_text.size(); ++i) {
            if (modern) g_pad_text[i] = r8(at + i);
            else ee_write<uint8_t>(at + i, g_pad_text[i]);
        }
        g_pad_ours = modern;
    }
    if (!modern) return r;
    // (the font's glyphs 0x16 and 0x17 are L2 and R2; Fire: the game's own word, 0x194b)
    std::string fire;
    for (uint32_t t = static_cast<uint32_t>(call(0x004181a0, 0x194b).v0); t != 0 && r8(t) != 0 && fire.size() < 0x1c; ++t) fire += static_cast<char>(r8(t));
    put_text(at, "\x16 " + page_text("Aim"), 0x20);
    call(0x00512fe8, PAD_L2, at);
    if (advanced_trigger_fire()) {
        put_text(at + 0x20, "\x17 " + fire, 0x20);
        call(0x00512fe8, PAD_R2, at + 0x20);
    }
    return r;
}

// ---- the shots ----
// In a mode other than third person a weapon fires from its own place along the camera's forward row (0x1e2a60) or the aim's
// (0x1e2e40): with the view beside the hand, parallel to the centre ray and beside the reticle up close. So both frames are turned, for
// the weapon's own update only (the moby's, by address: src/game/dispatch.h), from the weapon toward the point the centre ray
// meets. The RY3NO casts the camera's ray itself.
constexpr uint32_t WEAPON_MOBY = 0x001a5de0;
constexpr uint32_t VIEW_POS = 0x001e2a40, VIEW_FRAME = 0x001e2a60, AIM_FRAME = 0x001e2e40;
constexpr uint32_t RYNO_UPDATE = 0x003805b0;
constexpr float RAY = 120.0f;
std::array<uint32_t, 24> g_frames_kept{};    // the two frames, while a weapon's update runs
bool g_turned = false;

rac::control::Vec3 vec(uint32_t a) { return {ee_read<float>(a), ee_read<float>(a + 4), ee_read<float>(a + 8)}; }
void put(uint32_t a, rac::control::Vec3 v) {
    ee_write<float>(a, v.x);
    ee_write<float>(a + 4, v.y);
    ee_write<float>(a + 8, v.z);
}

void weapon_call(uint32_t addr, uint64_t a0, bool after) {
    const uint32_t w = ru(WEAPON_MOBY);
    if (w == 0 || static_cast<uint32_t>(a0) != w || addr != ru(w + 0x64) || addr == LV(RYNO_UPDATE)) return;
    const uint32_t view = LV(VIEW_FRAME), aim = LV(AIM_FRAME);
    if (after) {
        if (!g_turned) return;
        for (uint32_t i = 0; i < 12; ++i) {
            ee_write<uint32_t>(view + i * 4, g_frames_kept[i]);
            ee_write<uint32_t>(aim + i * 4, g_frames_kept[12 + i]);
        }
        g_turned = false;
        return;
    }
    if (g_turned || !g_on.load(std::memory_order_relaxed) || r32(LV(0x001d6694)) != 0) return;
    const rac::control::Vec3 eye = vec(LV(VIEW_POS)), fwd = vec(view), hand = vec(w + 0x10);
    std::array<uint32_t, 4> kept;
    for (uint32_t i = 0; i < 4; ++i) kept[i] = ru(RAY_TO + i * 4);
    put(RAY_TO, eye + fwd * RAY);
    const bool met = call(0x003f8448, LV(VIEW_POS), RAY_TO, 0, ru(HERO_MOBY), 0).v0 != 0;
    for (uint32_t i = 0; i < 4; ++i) ee_write<uint32_t>(RAY_TO + i * 4, kept[i]);
    const rac::control::Vec3 hit = vec(LV(RAY_HIT));
    // (what is between the view and the hero is not the target)
    const rac::control::Vec3 at = rac::control::aim_point(eye, fwd, RAY, met ? &hit : nullptr, rac::control::length(hand - eye) + 1.0f);
    rac::control::Vec3 f, s, u;
    if (!rac::control::frame_on(at - hand, f, s, u) || f.x * fwd.x + f.y * fwd.y + f.z * fwd.z < 0.7f) return;
    for (uint32_t i = 0; i < 12; ++i) {
        g_frames_kept[i] = ru(view + i * 4);
        g_frames_kept[12 + i] = ru(aim + i * 4);
    }
    g_turned = true;
    for (const uint32_t m : {view, aim}) {
        put(m, f);
        put(m + 0x10, s);
        put(m + 0x20, u);
    }
    static const bool log = std::getenv("RAC3_CONTROL_LOG") != nullptr;  // (testing)
    static int every = 0;
    if (log && every++ % 60 == 0)
        std::printf("[modern] shot: weapon 0x%x update 0x%x, the ray %s at %.1f, turned by %.2f degrees\n", r32(IN_HAND), addr, met ? "met" : "free",
                    static_cast<double>(rac::control::length(at - eye)),
                    static_cast<double>(std::acos(std::min(1.0f, f.x * fwd.x + f.y * fwd.y + f.z * fwd.z)) * 57.29578f));
}

void aim_end() {
    if (lv_here()) set_mode(0);
    if (r32(CAMERA_ASKED) == CAMERA_AIM) ee_write<uint32_t>(CAMERA_ASKED, 0);  // (as 0x4db748 does in mode 0)
}

}  // namespace

void control_style_install() {
    dispatch_set_hook(0x0050ee90, &aim_frame_hook);
    dispatch_set_hook(0x0050ff18, &mode_hook);
    dispatch_set_hook(0x00510000, &pivot_hook);
    dispatch_set_hook(0x0049cf28, &page_texts_hook);
    dispatch_set_hook(0x0049c368, &page_step_hook);
    dispatch_set_hook(0x0049cc58, &page_values_hook);
    dispatch_set_hook(0x0049cda8, &page_pad_hook);
}

uint16_t control_style_pad(uint16_t b) {
    if (!advanced_modern()) return b;
#if defined(__ANDROID__)
    g_want.store((b & L2) != 0 || rac::control::android_touch_dpad(b), std::memory_order_release);
#else
    g_want.store((b & L2) != 0, std::memory_order_release);
#endif
    const bool on = g_on.load(std::memory_order_acquire);
    if (!on && !g_ready.load(std::memory_order_acquire)) return b;
    const bool fire = advanced_trigger_fire() && (b & R2) != 0;
    b = static_cast<uint16_t>(b & ~(L2 | (advanced_trigger_fire() ? R2 : 0) | (on ? L1 : 0)));  // (L1: the look, which would leave the aim)
    return fire ? static_cast<uint16_t>(b | CIRCLE) : b;
}

void control_style_game_frame(bool allowed) {
    bool on = g_on.load(std::memory_order_relaxed);
    const bool modern = allowed && advanced_modern();
    if (!on && !modern) {
        g_ready.store(false, std::memory_order_release);
        g_trigger_l2.store(0, std::memory_order_release);
        g_trigger_r2.store(0, std::memory_order_release);
        return;
    }
    zone_frame();
    const char* const why = modern ? why_not() : "the style turned off";
    const bool can = why == nullptr;
    const bool want = g_want.load(std::memory_order_acquire);
    if (on && (!can || !want || r8(CONTROL_MODE) != 0)) {
        aim_end();
        on = false;
        say("aim off", !want ? "L2 let go" : !can ? why : "the game's mode");
        g_ready.store(false, std::memory_order_release);
    } else if (!on) {
        // (the player's own mode third person, not the first-person look or a scene's camera)
        const int32_t s = r32(HERO_STATE);
        const bool start = can && r8(CONTROL_MODE) == 0 && s != 1 && s != 0x1d && r32(CAMERA_ASKED) != CAMERA_LOOK;
        if (start && want) {
            aim_start();
            on = true;
            say("aim on", "L2");
        }
        static bool asked = false;  // (a press that does not aim: said once, with its reason)
        if (want && !asked && !start && lv_here() && ru(HERO_MOBY) != 0)
            say("no aim", why != nullptr ? why : r8(CONTROL_MODE) != 0 ? "Camera Mode is not Third-Person" : "the first-person look or a scene");
        asked = want;
        g_ready.store(start, std::memory_order_release);
    }
    // Aim in Fixed Cameras: the zone's hold taken away while the aim is on (the game's own test 0x50ff18 reads it next frame; nothing
    // else does), set again by the zone each frame
    if (on && g_zone && r32(CAMERA_ZONE) != 0) ee_write<uint32_t>(CAMERA_ZONE, 0);
    triggers_frame(can && r8(CONTROL_MODE) == 0, on);
    // (the weapon's calls watched only while the aim is on)
    if (on && g_tr_call_observer == nullptr) g_tr_call_observer = &weapon_call;
    else if (!on && g_tr_call_observer == &weapon_call) g_tr_call_observer = nullptr;
    g_on.store(on, std::memory_order_release);
}

bool control_style_aiming() { return g_on.load(std::memory_order_acquire); }

uint64_t control_style_triggers(uint32_t& l2, uint32_t& r2) {
    l2 = g_trigger_l2.load(std::memory_order_acquire);
    r2 = g_trigger_r2.load(std::memory_order_acquire);
    return g_frames.load(std::memory_order_acquire);
}

}  // namespace rac3::enhance
