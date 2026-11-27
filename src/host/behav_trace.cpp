// The behaviour trace (see behav_trace.h). rac1-native-game's recorder (native/1.0 at 9fa51610) on RAC3's addresses.
//
// The R1BT v1 file: a 16-byte header {"R1BT", u32 version 1, u32 flags 0, u32 game (3: R&C3)}, then per frame a 144-byte
// header, its moby records (48 bytes each) and its sound events (16 bytes each), little endian - rac1's layout, byte for byte
// (tools/behav_trace/verify_trace.py). What each field holds here (RAC3 NTSC-U; rac1's address after "rac1"; checked in runs,
// docs/native.md "The trace's fields"):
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
//   ui_menu_state / page   in the pause menu (mode 3) the GUI list widget's cursor and first row shown (LV(0x236868) +8 / +4),
//                   else -1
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

#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

namespace rac3 {

namespace {

constexpr uint8_t kMagic[4] = {'R', '1', 'B', 'T'};
constexpr uint32_t kVersion = 1;
constexpr uint32_t kGame = 3;  // (the header's last word: rac1's recorder writes 0)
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

struct AudioEvent {
    uint16_t kind = 0;
    uint16_t flags = 0;
    uint32_t id = 0;
    int16_t vol = 0;
    int16_t pan = 0;
    int16_t pm = 0;
    int16_t pb = 0;
};
static_assert(sizeof(AudioEvent) == 16);

struct MobySnap {
    int16_t class_id = 0;
    int16_t uid = -1;
    uint16_t slot_idx = 0;
    uint16_t mode_bits = 0;
    int8_t state = 0;
    int8_t group_id = -1;
    uint8_t anim_cur = 0;
    uint8_t anim_next = 0;
    uint8_t anim_frame = 0;
    uint8_t drawn = 0;
    float pos[3] = {};
    float rot[3] = {};
    float scale = 0.0f;
    float anim_pos = 0.0f;
};

FILE* g_file = nullptr;
bool g_active = false;
std::mutex g_audio_mutex;
std::vector<AudioEvent> g_audio_events;
std::vector<MobySnap> g_mobys;
std::vector<uint8_t> g_out;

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

inline void put_u8(uint8_t v) { g_out.push_back(v); }
inline void put_u16(uint16_t v) {
    g_out.push_back(static_cast<uint8_t>(v));
    g_out.push_back(static_cast<uint8_t>(v >> 8));
}
inline void put_u32(uint32_t v) {
    for (int i = 0; i < 4; ++i) g_out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}
inline void put_i32(int32_t v) { put_u32(static_cast<uint32_t>(v)); }
inline void put_f32(float v) { put_u32(std::bit_cast<uint32_t>(v)); }

inline int16_t clamp16(int32_t v) { return static_cast<int16_t>(std::clamp(v, -32768, 32767)); }

// the sound driver's commands (the game's IOP, the game's thread)
void on_command(uint32_t id, const uint32_t* a, int32_t reply) {
    if (!g_active || ee_journal_active()) return;
    AudioEvent ev{};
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
    std::scoped_lock lock(g_audio_mutex);
    g_audio_events.push_back(ev);
}

}  // namespace

void behav_trace_init() {
    if (g_file != nullptr) return;
    const char* path = std::getenv("RAC3_BEHAV_TRACE");
    if (path == nullptr || *path == '\0') return;
    g_file = std::fopen(path, "wb");
    if (g_file == nullptr) {
        std::fprintf(stderr, "[behav_trace] %s cannot be written\n", path);
        return;
    }
    g_out.clear();
    g_out.insert(g_out.end(), std::begin(kMagic), std::end(kMagic));
    put_u32(kVersion);
    put_u32(0);
    put_u32(kGame);
    std::fwrite(g_out.data(), 1, g_out.size(), g_file);
    std::fflush(g_file);
    g_mobys.reserve(1024);
    g_out.reserve(64 * 1024);
    g_active = true;
    snd989_set_command_hook(&on_command);
    std::printf("[behav_trace] recording R1BT v%u (game %u) to %s\n", kVersion, kGame, path);
}

void behav_trace_shutdown() {
    snd989_set_command_hook(nullptr);
    g_active = false;
    if (g_file != nullptr) {
        std::fflush(g_file);
        std::fclose(g_file);
        g_file = nullptr;
    }
}

bool behav_trace_active() { return g_active; }

void behav_trace_frame(uint64_t frame) {
    if (!g_active || g_file == nullptr) return;
    const uint32_t mode_at = LV(0x001d6694);
    const int32_t game_mode = mode_at != 0 ? r32(mode_at) : -1;
    const int32_t item = r32(IN_HAND);
    const uint32_t hero = rd<uint32_t>(HERO_MOBY);
    const bool has_hero = valid(hero, 0x100);
    const uint32_t cam = LV(0x001e2a40), fov = LV(0x001e76b0);
    const uint32_t list = game_mode == 3 ? LV(0x00236868) : 0;  // (looked up in the pause menu only, as the GUI pages do)
    const bool in_menu = list != 0;

    g_mobys.clear();
    const uint32_t start = LV(0x001e009c) != 0 ? rd<uint32_t>(LV(0x001e009c)) : 0;
    if (valid(start, 0x100)) {
        uint32_t slot = 0;
        for (uint32_t m = start; valid(m, 0x100) && slot < 8192; m += 0x100, ++slot) {
            const int8_t st = rd<int8_t>(m + M_STATE);
            if (st == -1) break;
            if (st < 0) continue;
            MobySnap s;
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
        std::sort(g_mobys.begin(), g_mobys.end(), [](const MobySnap& a, const MobySnap& b) {  // (rac1's order)
            const int ad = a.uid >= 0 ? 0 : 1, bd = b.uid >= 0 ? 0 : 1;
            if (ad != bd) return ad < bd;
            if (ad == 0 && a.uid != b.uid) return a.uid < b.uid;
            if (a.slot_idx != b.slot_idx) return a.slot_idx < b.slot_idx;
            return a.class_id < b.class_id;
        });
    }
    std::vector<AudioEvent> audio;
    {
        std::scoped_lock lock(g_audio_mutex);
        audio.swap(g_audio_events);
    }

    g_out.clear();
    put_u32(static_cast<uint32_t>(frame));
    put_u32(static_cast<uint32_t>(frame >> 32));
    put_i32(r32(LEVEL));
    put_i32(dispatch_overlay());
    put_i32(game_mode);
    put_u32(rd<uint32_t>(RAND_STATE));
    put_i32(r32(BOLTS));
    put_i32(r32(HERO_STATE));
    put_i32(r32(HERO_SUB));
    put_i32(r32(HEALTH));
    put_i32(item);
    put_i32(item >= 0 && item < ITEMS ? r32(AMMO + static_cast<uint32_t>(item) * 4) : 0);
    for (uint32_t o : {0x80u, 0x84u, 0x88u, 0x90u, 0x94u, 0x98u, 0xf0u, 0xf4u, 0xf8u}) put_f32(rf(P + o));
    put_f32(has_hero ? rf(hero + M_ANIM_POS) : 0.0f);
    put_u8(rd<uint8_t>(HERO_MODE));
    put_u8(has_hero ? rd<uint8_t>(hero + M_ANIM_CUR) : 0);
    put_u8(has_hero ? rd<uint8_t>(hero + M_ANIM_NEXT) : 0);
    put_u8(has_hero ? rd<uint8_t>(hero + M_ANIM_FRAME) : 0);
    put_i32(-1);  // cam_type
    for (uint32_t o : {0x0u, 0x4u, 0x8u, 0x10u, 0x14u, 0x18u}) put_f32(cam != 0 ? rf(cam + o) : 0.0f);
    put_f32(fov != 0 ? rf(fov) : 0.0f);
    put_i32(in_menu ? r32(list + 8) : -1);
    put_i32(in_menu ? r32(list + 4) : -1);
    put_u32(static_cast<uint32_t>(g_mobys.size()));
    put_u32(static_cast<uint32_t>(audio.size()));
    put_u32(0);
    for (const MobySnap& s : g_mobys) {
        put_u16(static_cast<uint16_t>(s.class_id));
        put_u16(static_cast<uint16_t>(s.uid));
        put_u16(s.slot_idx);
        put_u16(s.mode_bits);
        put_u8(static_cast<uint8_t>(s.state));
        put_u8(static_cast<uint8_t>(s.group_id));
        put_u8(s.anim_cur);
        put_u8(s.anim_next);
        put_u8(s.anim_frame);
        put_u8(s.drawn);
        put_u16(0);
        for (float v : s.pos) put_f32(v);
        for (float v : s.rot) put_f32(v);
        put_f32(s.scale);
        put_f32(s.anim_pos);
    }
    for (const AudioEvent& ev : audio) {
        put_u16(ev.kind);
        put_u16(ev.flags);
        put_u32(ev.id);
        put_u16(static_cast<uint16_t>(ev.vol));
        put_u16(static_cast<uint16_t>(ev.pan));
        put_u16(static_cast<uint16_t>(ev.pm));
        put_u16(static_cast<uint16_t>(ev.pb));
    }
    std::fwrite(g_out.data(), 1, g_out.size(), g_file);
    std::fflush(g_file);  // (a run cut short still leaves whole frames)
}

}  // namespace rac3
