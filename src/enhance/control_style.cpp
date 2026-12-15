// The control style (see control_style.h). Host code, not a port: what it reads, writes and calls is the game's (level 1's addresses).
#include <enhance/control_style.h>

#include <enhance/advanced.h>
#include <game/dispatch.h>
#include <game/level_map.h>
#include <game/lib/ee_regs.h>
#include <game/lib/libpad.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/vu/vu0.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <iterator>

namespace rac3::enhance {

namespace {

// ---- the game's memory (the core's, below 0x1d5680: the same in every level) ----
constexpr uint32_t CONTROL_MODE = 0x001439f4;  // (byte) the Camera Mode, saved: 0 third person, 1 lock-strafe, 2 first person
constexpr uint32_t VIEW_OFFSET = 0x001a61e0;   // the aim's view from its pivot, in the aim's frame: x ahead, y to the left, z up
constexpr uint32_t CAMERA_ASKED = 0x001a73ec;  // the camera type the hero asks for (0x4de348: 0x20 in a mode other than 0)
constexpr uint32_t IN_HAND = 0x001a5e08;       // the item in Ratchet's hand
constexpr uint32_t HERO_MOBY = 0x001a71a0;
constexpr uint32_t HERO_STATE = 0x001a71a4;
constexpr uint32_t HERO_GROUP = 0x001a71ac;    // the kind of state
constexpr uint32_t HERO_KIND = 0x001a71c4;     // (byte) 0 Ratchet himself
constexpr uint32_t HEALTH = 0x001a7430;
constexpr int WRENCH = 9;
constexpr int CAMERA_AIM = 0x20, CAMERA_LOOK = 4;

constexpr uint32_t CAMERA_ZONE = 0x001a4e18;   // frames left of a hold on the modes: the level's camera zones (0x3ec0b0) set 10 each frame
constexpr int ZONE_FRAMES = 10;
constexpr uint32_t AMMO = 0x001427f0;          // each item's ammo (a word)

constexpr uint16_t L2 = 0x0001, R2 = 0x0002, R1 = 0x0008;

std::atomic<bool> g_want{false};   // L2 held (the host's thread writes, the game's reads)
std::atomic<bool> g_ready{false};  // the aim can start (the game's thread writes, the host's reads)
std::atomic<bool> g_on{false};     // the aim is on: CONTROL_MODE is ours
std::atomic<uint32_t> g_trigger_l2{0}, g_trigger_r2{0};  // the triggers' effects: kind, a, b, c (a byte each, the kind on top)
std::atomic<uint64_t> g_frames{0};                       // the game's frames that set them
bool g_zone = false;               // (the game's thread) the hold on the modes is a camera zone's

int32_t r32(uint32_t a) { return ee_read<int32_t>(a); }
uint32_t ru(uint32_t a) { return ee_read<uint32_t>(a); }
uint8_t r8(uint32_t a) { return ee_read<uint8_t>(a); }

// (a line at each change, a press of L2: always printed, so that a player's log tells what the style did)
void say(const char* what, const char* why) {
    std::printf("[modern] %s (%s), item 0x%x, mode %d\n", what, why, r32(IN_HAND), r8(CONTROL_MODE));
    std::fflush(stdout);
}

// 0x510530(mode), the game's own change of mode (its Controls page calls it when left), between frames: the register exchange and
// VU0's registers the suspended frame left put back afterwards (as controls.cpp's game_call)
void set_mode(int mode) {
    std::array<eer::Q128, 32> xr;
    std::copy(std::begin(eer::g_xr), std::end(eer::g_xr), xr.begin());
    const VUState vu = vu0::global().st;
    ee_write<uint8_t>(CONTROL_MODE, static_cast<uint8_t>(mode));
    dispatch_tr(LV(0x00510530), static_cast<uint64_t>(mode), 0, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
    std::copy(xr.begin(), xr.end(), std::begin(eer::g_xr));
    vu0::global().st = vu;
}

// Where the game lets a mode other than third person act (0x50ff18's conditions), in plain gameplay, as Ratchet, with a weapon, the
// quick select closed
// (null: it can; else why not, for the log)
const char* why_not() {
    if (!lv_here()) return "the level has no map";
    if (r32(LV(0x001d6694)) != 0) return "not in gameplay";
    if (r32(LV(0x001d673c)) != 0) return "split screen";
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
    ee_write<float>(VIEW_OFFSET + 4, advanced_aim_view() != 0 ? 0.0f : -advanced_aim_side());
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

void aim_start() {
    set_mode(1);
    ee_write<float>(0x001a6288, 1.0f);  // (what 0x50ee90 sets when it takes a mode up)
    ee_write<uint32_t>(0x001a628c, 0);
    ee_write<uint32_t>(0x001a629c, 0);
    set_view();
}

// The game's autosave (0x432cb0: a checkpoint, the end of a mission) copies the saved blocks to 0x1c5bd0 in the middle of gameplay and
// writes them to the card over the frames after: a copy taken while the aim is on holds our 1 in the Camera Mode. Put back to the
// player's 0 right after the frame that took it, before any of it is written, with the copy's checksum (0x432768) made again.
constexpr uint32_t SAVE_COPY = 0x001c5bd0;     // +0 the length, +4 the checksum, +8 the blocks: an id, a size, the bytes (to 4)
constexpr uint32_t SAVE_LIMIT = 0x6000;        // (0x432cb0 keeps the level's blocks from 0x1cbbd0)
constexpr uint32_t SAVE_ASKED = 0x00142594, SAVE_DOING = 0x0014258c;  // the card's jobs: asked (-1 none), being done (0 none)
constexpr int32_t OPTIONS_BLOCK = 0x26;        // 0x143950, 0xbc bytes
constexpr uint32_t MODE_IN_BLOCK = CONTROL_MODE - 0x00143950;

uint32_t save_checksum(uint32_t at, uint32_t n) {
    uint32_t c = 0xedb88320u;
    for (uint32_t i = 0; i < n; ++i) {
        c ^= static_cast<uint32_t>(r8(at + i)) << 8;
        for (int k = 0; k < 8; ++k) c = (c & 0x8000) != 0 ? c << 1 ^ 0x1f45 : c << 1;
    }
    return c & 0xffff;
}

void autosave_own_mode() {
    if (r32(SAVE_ASKED) < 0 && r32(SAVE_DOING) == 0) return;  // (0xf may already be 0x10, its file being opened, in that frame)
    const uint32_t n = ru(SAVE_COPY);
    if (n < 8 || n > SAVE_LIMIT - 8) return;
    for (uint32_t p = SAVE_COPY + 8; p + 8 <= SAVE_COPY + 8 + n;) {
        const int32_t id = r32(p);
        const uint32_t size = ru(p + 4);
        if (id == -1 || size > n) return;
        if (id == OPTIONS_BLOCK && size > MODE_IN_BLOCK) {
            if (r8(p + 8 + MODE_IN_BLOCK) != 1 || save_checksum(SAVE_COPY + 8, n) != ru(SAVE_COPY + 4)) return;
            ee_write<uint8_t>(p + 8 + MODE_IN_BLOCK, 0);
            ee_write<uint32_t>(SAVE_COPY + 4, save_checksum(SAVE_COPY + 8, n));
            say("autosave", "the player's Camera Mode put back in the copy");
            return;
        }
        p += 8 + ((size + 3) & ~3u);
    }
}

void aim_end() {
    if (r8(CONTROL_MODE) != 1) return;  // (the game wrote the mode itself meanwhile, a load or the quick select: its own stays)
    if (lv_here()) set_mode(0);
    else ee_write<uint8_t>(CONTROL_MODE, 0);
    if (r32(CAMERA_ASKED) == CAMERA_AIM) ee_write<uint32_t>(CAMERA_ASKED, 0);  // (as 0x4db748 does in mode 0)
}

}  // namespace

uint16_t control_style_pad(uint16_t b) {
    if (advanced_control_style() == 0) return b;
    const bool want = (b & L2) != 0;
    g_want.store(want, std::memory_order_release);
    const bool on = g_on.load(std::memory_order_acquire);
    if (on) {  // (until the game frame that ends it: R2 is the crouch in the lock-strafe's layout)
        if (!advanced_trigger_fire()) return static_cast<uint16_t>(b & ~L2);  // (R1 fires and R2 crouches, as in the lock-strafe)
        const bool fire = (b & R2) != 0;
        b = static_cast<uint16_t>(b & ~(L2 | R2));
        return fire ? static_cast<uint16_t>(b | R1) : b;
    }
    // (the frame before the aim is on: neither trigger is third person's strafe)
    if (want && g_ready.load(std::memory_order_acquire)) return static_cast<uint16_t>(b & ~(L2 | R2));
    return b;
}

void control_style_game_frame(bool allowed) {
    bool on = g_on.load(std::memory_order_relaxed);
    const bool modern = allowed && advanced_control_style() != 0;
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
    if (on) autosave_own_mode();
    if (on && (!can || !want || r8(CONTROL_MODE) != 1)) {
        aim_end();
        on = false;
        say("aim off", !want ? "L2 let go" : !can ? why : "the game's mode");
        g_ready.store(false, std::memory_order_release);
    } else if (on) {
        set_view();
    } else {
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
    g_on.store(on, std::memory_order_release);
}

uint64_t control_style_triggers(uint32_t& l2, uint32_t& r2) {
    l2 = g_trigger_l2.load(std::memory_order_acquire);
    r2 = g_trigger_r2.load(std::memory_order_acquire);
    return g_frames.load(std::memory_order_acquire);
}

}  // namespace rac3::enhance
