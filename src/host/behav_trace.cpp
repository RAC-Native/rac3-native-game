// The behaviour trace (see behav_trace.h). rac1-native-game's recorder (native/1.0 at 9fa51610) on RAC3's addresses.
//
// The R1BT v1 file is the engine's since stage A3 (engine/src/rac/verify/trace.{h,cpp}: the layout, the mobys' order, the writing; rac1's
// layout, byte for byte; engine/tools/behav_trace/verify_trace.py); its header's last word is the game's, RAC_GAME_TRACE_ID (3).
// What each field holds here (RAC3 NTSC-U; rac1's address after "rac1"; checked in runs, docs/native.md "The trace's fields"):
//   level_id        0x1d545c (rac1 0x15ed84)                  ovl_unit   the overlay in memory (dispatch_overlay)
//   game_mode       LV(0x1d6694) (rac1 0x15f5c4), -1 in the boot module (no level's data)
//   rng_seed        0x1d4d80: the libc rand's state (rand 0x13d3e0, which the game's random helpers 0x440848.. call)
//   bolts           0x142660
//   hero_state      0x1a71a4 (rac1 0x1413d4)  hero_substate P + 0x25cc  hero_health P + 0x2850  hero_item P + 0x1228 (in hand)
//   hero_ammo       0x1427f0 + 4 * item (items 0 .. 0x9b)
//   hero_pos / rot / vel   P + 0x80 / + 0x90 / + 0xf0 (P the player block 0x1a4be0, rac1 0x13f350)
//   hero_anim_*     the hero's moby (P + 0x25c0): +0x44 the animation's position, +0x42 / +0x43 / +0x40 its bytes
//   hero_mode       P + 0x25e4 (byte)
//   cam_type        -1 (not found yet: rac1's active camera's type has no checked RAC3 counterpart)
//   cam_pos / rot   LV(0x1e2a40) +0 / +0x10 (rac1 0x166dc0 / 0x166dd0)   cam_fov  LV(0x1e76b0) (rac1 0x16caf0)
//   ui_menu_state   in the pause menu (mode 3) its cursor LV(0x1d8318) (level 2's 0x1d81d8: 0, 1, 2 after two downs), else -1
//   ui_menu_page    -1 (not found yet)
//   mobys           the moby list LV(0x1e009c) to the state 0xff, the live ones (state >= 0), sorted as rac1's: class +0xaa, uid
//                   +0xb2, mode bits +0x34, state +0x20, group +0x21, animation +0x42 / +0x43 / +0x40 / +0x44, drawn +0x31,
//                   position +0x10, angles +0xf0, scale +0x2c (RAC3's record: rac1's +0x50..+0x7c moved down 0x10, the angles
//                   +0x40 -> +0xf0, the class +0xa6 -> +0xaa)
//   sound events    the commands the game's IOP is given: 1 a sound played (0x11: id the sound's index, vol, pan, pitch mod,
//                   pitch bend), 2 a stream played (0x2c: id its sector, vol, pan, pm 1 when queued, pb its group, flags its
//                   flags), 3 the streams stopped (0x34), 4 a sound stopped (0x15), 5 every sound stopped (0x18); none while a
//                   journal is on (the widened view's picture run)
// Every read goes to the RAM block itself (ee_get_ram_base), bounds checked: the recorder never stops the game, and the bridge
// guard never counts it.
#include <host/behav_trace.h>

#include <game/dispatch.h>
#include <game/level_map.h>
#include <runtime/iop/snd989_iop.h>
#include <runtime/kernel/ee_memory.h>

#include <rac/verify/trace.h>

#include <algorithm>
#include <cstring>
#include <vector>

namespace rac3 {

namespace {

namespace rv = ::rac::verify;

constexpr uint32_t kRamSize = 32u * 1024u * 1024u;

// ---- RAC3's addresses (level 1's for the level's data: LV()) ----
constexpr uint32_t P = 0x001a4be0;            // the player block
constexpr uint32_t HERO_MOBY = P + 0x25c0;    // 0x1a71a0
constexpr uint32_t HERO_STATE = P + 0x25c4;   // 0x1a71a4
constexpr uint32_t HERO_SUB = P + 0x25cc;
constexpr uint32_t HERO_MODE = P + 0x25e4;    // (byte)
constexpr uint32_t HEALTH = P + 0x2850;
constexpr uint32_t IN_HAND = P + 0x1228;
constexpr uint32_t AMMO = 0x001427f0;
constexpr int32_t ITEMS = 0x9c;
constexpr uint32_t BOLTS = 0x00142660;
constexpr uint32_t LEVEL = 0x001d545c;
constexpr uint32_t RAND_STATE = 0x001d4d80;
constexpr uint8_t M_STATE = 0x20, M_GROUP = 0x21, M_SCALE = 0x2c, M_DRAWN = 0x31, M_MODE = 0x34, M_ANIM_FRAME = 0x40, M_ANIM_CUR = 0x42,
                  M_ANIM_NEXT = 0x43, M_ANIM_POS = 0x44, M_CLASS = 0xaa, M_UID = 0xb2, M_ROT = 0xf0;

std::vector<rv::TraceMoby> g_mobys;

// EE memory read through the RAM block (0 outside it)
template <class T>
T rd(uint32_t a) {
    T v{};
    const uint8_t* ram = ee_get_ram_base();
    if (ram == nullptr || a == 0 || a >= kRamSize || sizeof(T) > kRamSize - a) return v;
    std::memcpy(&v, ram + a, sizeof(T));
    return v;
}
bool valid(uint32_t a, uint32_t bytes) { return a >= 0x00100000u && a < kRamSize && bytes <= kRamSize - a; }
int32_t r32(uint32_t a) { return rd<int32_t>(a); }
float rf(uint32_t a) { return rd<float>(a); }

inline int16_t clamp16(int32_t v) { return static_cast<int16_t>(std::clamp(v, -32768, 32767)); }

// the sound driver's commands (the game's IOP, the game's thread)
void on_command(uint32_t id, const uint32_t* a, int32_t reply) {
    if (!rv::trace_active() || ee_journal_active()) return;
    rv::TraceAudio ev{};
    switch (id) {
    case 0x11:  // a sound played (bank, sound, vol, pan, pitch mod, pitch bend)
        if (reply == 0) return;  // (none played)
        ev.kind = 1;
        ev.id = a[1];
        ev.vol = clamp16(static_cast<int32_t>(a[2]));
        ev.pan = clamp16(static_cast<int32_t>(a[3]));
        ev.pm = clamp16(static_cast<int32_t>(a[4]));
        ev.pb = clamp16(static_cast<int32_t>(a[5]));
        break;
    case 0x2c:  // a stream played or queued (sector, right sector, vol << 16, pan << 16, group, queue, flags)
        ev.kind = 2;
        ev.id = a[0];
        ev.flags = static_cast<uint16_t>(a[6]);
        ev.vol = static_cast<int16_t>(a[2] >> 16);
        ev.pan = static_cast<int16_t>(a[3] >> 16);
        ev.pm = a[5] != 0 ? 1 : 0;
        ev.pb = clamp16(static_cast<int32_t>(a[4]));
        break;
    case 0x34: ev.kind = 3; break;  // the streams stopped
    case 0x15: ev.kind = 4; break;  // a sound stopped (its handle not kept: the driver's numbering)
    case 0x18: ev.kind = 5; break;  // every sound stopped
    default: return;
    }
    rv::trace_audio(ev);
}

}  // namespace

void behav_trace_init() {
    if (rv::trace_active() || !rv::trace_open()) return;
    g_mobys.reserve(1024);
    snd989_set_command_hook(&on_command);
}

void behav_trace_shutdown() {
    snd989_set_command_hook(nullptr);
    rv::trace_close();
}

bool behav_trace_active() { return rv::trace_active(); }

void behav_trace_frame(uint64_t frame) {
    if (!rv::trace_active()) return;
    const uint32_t mode_at = LV(0x001d6694);
    const int32_t game_mode = mode_at != 0 ? r32(mode_at) : -1;
    const int32_t item = r32(IN_HAND);
    const uint32_t hero = rd<uint32_t>(HERO_MOBY);
    const bool has_hero = valid(hero, 0x100);
    const uint32_t cam = LV(0x001e2a40), fov = LV(0x001e76b0);
    const uint32_t cursor = game_mode == 3 ? LV(0x001d8318) : 0;  // (looked up in the pause menu only)

    g_mobys.clear();
    const uint32_t start = LV(0x001e009c) != 0 ? rd<uint32_t>(LV(0x001e009c)) : 0;
    if (valid(start, 0x100)) {
        uint32_t slot = 0;
        for (uint32_t m = start; valid(m, 0x100) && slot < 8192; m += 0x100, ++slot) {
            const int8_t st = rd<int8_t>(m + M_STATE);
            if (st == -1) break;
            if (st < 0) continue;
            rv::TraceMoby s;
            s.class_id = rd<int16_t>(m + M_CLASS);
            s.uid = rd<int16_t>(m + M_UID);
            s.slot_idx = static_cast<uint16_t>(slot);
            s.mode_bits = rd<uint16_t>(m + M_MODE);
            s.state = st;
            s.group_id = rd<int8_t>(m + M_GROUP);
            s.anim_cur = rd<uint8_t>(m + M_ANIM_CUR);
            s.anim_next = rd<uint8_t>(m + M_ANIM_NEXT);
            s.anim_frame = rd<uint8_t>(m + M_ANIM_FRAME);
            s.drawn = rd<uint8_t>(m + M_DRAWN);
            for (int k = 0; k < 3; ++k) {
                s.pos[k] = rf(m + 0x10 + 4 * k);
                s.rot[k] = rf(m + M_ROT + 4 * k);
            }
            s.scale = rf(m + M_SCALE);
            s.anim_pos = rf(m + M_ANIM_POS);
            g_mobys.push_back(s);
        }
    }

    rv::TraceFrame f;
    f.frame = frame;
    f.level_id = r32(LEVEL);
    f.ovl_unit = dispatch_overlay();
    f.game_mode = game_mode;
    f.rng_seed = rd<uint32_t>(RAND_STATE);
    f.bolts = r32(BOLTS);
    f.hero_state = r32(HERO_STATE);
    f.hero_substate = r32(HERO_SUB);
    f.hero_health = r32(HEALTH);
    f.hero_item = item;
    f.hero_ammo = item >= 0 && item < ITEMS ? r32(AMMO + static_cast<uint32_t>(item) * 4) : 0;
    for (uint32_t k = 0; k < 3; ++k) {
        f.hero_pos[k] = rf(P + 0x80 + 4 * k);
        f.hero_rot[k] = rf(P + 0x90 + 4 * k);
        f.hero_vel[k] = rf(P + 0xf0 + 4 * k);
        f.cam_pos[k] = cam != 0 ? rf(cam + 4 * k) : 0.0f;
        f.cam_rot[k] = cam != 0 ? rf(cam + 0x10 + 4 * k) : 0.0f;
    }
    f.hero_anim_pos = has_hero ? rf(hero + M_ANIM_POS) : 0.0f;
    f.hero_mode = rd<uint8_t>(HERO_MODE);
    f.hero_anim_cur = has_hero ? rd<uint8_t>(hero + M_ANIM_CUR) : 0;
    f.hero_anim_next = has_hero ? rd<uint8_t>(hero + M_ANIM_NEXT) : 0;
    f.hero_anim_frame = has_hero ? rd<uint8_t>(hero + M_ANIM_FRAME) : 0;
    f.cam_type = -1;  // not found yet
    f.cam_fov = fov != 0 ? rf(fov) : 0.0f;
    f.ui_menu_state = cursor != 0 ? r32(cursor) : -1;
    f.ui_menu_page = -1;  // not found yet
    rv::trace_frame(f, g_mobys);
}

}  // namespace rac3
