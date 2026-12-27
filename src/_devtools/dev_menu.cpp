// _devtools/dev_menu.cpp — openly-invented debug menu for rac3-native (decision 3; not a port): rac1-native-game's
// src/_devtools/dev_menu.cpp carried over to RAC3. Everything here pokes the game's EE memory, calls the game's own functions
// through the dispatcher (src/game/dispatch.h, the generated code) between game frames, or sets the host's own knobs; the
// game's code is not changed by it. The EE addresses are RAC3's: rac1's mapped by tools/xmatch (assets/generated/xmatch,
// docs/reversing/xmatch.md), each checked in a run (src/_devtools/README.md lists them and how).

#include "dev_menu.h"
#include "dev_profiler.h"

#include <enhance/graphics.h>
#include <render/mrp_lighting.h>
#include <render/mrp_materials.h>
#include <render/mrp_world_renderer.h>
#include <render/mrp_world_scene.h>
#include <game/level_map.h>
#include <game/common.h>
#include <game/dispatch.h>
#include <game/lib/ee_regs.h>
#include <game/port_stubs.h>
#include <host/gs_display.h>
#include <mrp/mrp_switches.h>
#include <runtime/iop/snd989_iop.h>
#include <runtime/ipu/movie_hw.h>
#include <runtime/kernel/disc.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/vu/vu0.h>

#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_vulkan.h>
#include <runtime/vk/vk_context.h>
#if defined(RAC3_HAVE_D3D12)
#include <rac/vk/d3d12/d3d12_imgui.h>
#include <runtime/vk/vk_backend.h>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <chrono>
#include <cstdio>
#include <thread>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace rac3::devtools {

namespace {
// ---- the game's memory (RAC3 NTSC-U; rac1's address in the comment: tools/xmatch's map, checked in a run) ----
constexpr uint32_t P = 0x001a4be0;              // the player block (rac1 0x13f350)
constexpr uint32_t POS = P + 0x80;              // Ratchet's position (rac1 P + 0x80)
constexpr uint32_t ROT = P + 0x90;              // his angles, +8 the yaw (rac1 P + 0x90)
constexpr uint32_t VEL = P + 0xf0;              // his velocity (rac1 P + 0xe0)
constexpr uint32_t VEL_H = P + 0x110;           // his horizontal velocity (rac1 P + 0x100)
constexpr uint32_t HERO_MOBY = P + 0x25c0;      // his moby (rac1 P + 0x2080)
constexpr uint32_t HERO_STATE = P + 0x25c4;     // his state 0x1a71a4 (rac1 0x1413d4)
constexpr uint32_t HERO_SUB = P + 0x25cc;       // his sub-state (rac1 P + 0x208c; 0x14 dying, as rac1's)
constexpr uint32_t HERO_MODE = P + 0x25e4;      // his movement mode byte (rac1 P + 0x20a4)
constexpr uint32_t HEALTH = P + 0x2850;         // his health 0x1a7430 (rac1 P + 0x22a8)
constexpr uint32_t IN_HAND = P + 0x1228;        // the item in his hand 0x1a5e08 (main_loop.md, "The inventory")
constexpr uint32_t HEALTH_MAX = 0x00142668;     // (rac1 0x15eda0)
constexpr uint32_t BOLTS = 0x00142660;          // (rac1 0x15ed98; the game clamps it to 99 999 999)
constexpr int32_t BOLTS_MAX = 99999999;
constexpr uint32_t OWNED = 0x00142ca0;          // items owned, a byte each (rac1 0x13d4c0)
constexpr uint32_t AMMO = 0x001427f0;           // items' ammo, a word each (rac1 0x13d428)
constexpr uint32_t VERSION = 0x001425c0;        // items' current version: their row (main_loop.md)
uint32_t ITEM_ROWS() { return LV(0x002c5640); }      // the items' rows, 0xf0 each: +0 weapon, +1 version, +4 name text, +0x8a most ammo (rac1 0x179ac0)
constexpr uint32_t QUICK_SELECT = 0x001d4c60;   // the quick select's two rings of 8 (0x1d4c60, 0x1d4c80)
constexpr uint32_t CHALLENGE = 0x00142692;      // challenge mode (main_loop.md)
constexpr int ITEMS = 0x9c;
constexpr int WRENCH = 0x09;
constexpr uint32_t LEVEL = 0x001d545c;          // (rac1 0x15ed84)
uint32_t MODE() { return LV(0x001d6694); }           // the game mode (rac1 0x15f5c4): 0 gameplay, 3 pause menu, 6 leaving
uint32_t MODE_FRAME() { return LV(0x001dfbc0); }     // the frames in the mode (rac1 0x15f5cc)
uint32_t FRAME() { return LV(0x001df9c8); }          // the frame counter (rac1 0x15f3f8)
uint32_t NEXT_LEVEL() { return LV(0x001dfbc4); }     // the level the exit loads (main_loop.md, §4)
uint32_t LEVEL_EXIT() { return LV(0x001d6674); }     // the level exit flag the main loop tests (main_loop.md, §4)
uint32_t CAMERA() { return LV(0x001e2a40); }         // the game camera: +0 position, +0x10 angles (rac1 0x166dc0)
uint32_t MOBYS() { return LV(0x001e009c); }          // the moby list's start (rac1 0x15ffd8); 0x100 a moby, to the state 0xff
uint32_t MOBYS_STATIC_END() { return LV(0x001e00a0); }  // (rac1 0x15ffdc)
constexpr uint32_t LANGUAGE = 0x00143a07;       // the language byte (languages.md; xmatch's 0x1d7be0 lead was wrong)
uint32_t TEXT_BANK() { return LV(0x001dfd40); }      // the level's text table: 16 bytes an entry {string, id} (languages.md §5)
uint32_t TEXT_COUNT() { return LV(0x002e5f9c); }     // its entries (read by the level's text_find 0x418130)
// the moby record (RAC3's offsets: +0x50..+0x7c moved down by 0x10 from rac1's, +0xa4 / +0xa6 -> +0xa8 / +0xaa)
constexpr uint32_t M_POS = 0x10, M_STATE = 0x20, M_NEXT = 0x28, M_FLAGS = 0x34, M_UPDATE = 0x64, M_PVARS = 0x68, M_CLASS = 0xaa;
constexpr uint16_t M_FLAG_NO_UPDATE = 0x2;      // +0x34 bit 1: the moby update 0x45b2b8 skips its update function
// the game's functions, called through the dispatcher (the generated code) between game frames
uint32_t FN_GIVE_ITEM() { return LV(0x00416b38); }   // give_item(item): owned, ammo, quick select (rac1 item_give 0x260860)
uint32_t FN_EQUIP() { return LV(0x00449ae8); }       // the item in hand asked for (what level 1's vendor calls after give_item)
uint32_t FN_MOBY_RETIRE() { return LV(0x00436220); } // moby_retire(moby): state 0xfd / 0xfe, the grid (rac1 0x24eb68)
uint32_t FN_CHUNK_LOAD() { return LV(0x004282c0); }  // chunk_load(chunk, fade): its tfrags and collision over the last ones
uint32_t CHUNK() { return LV(0x001f3fc0); }          // the world piece in memory (levels 4, 7..10, 19, 24 have more than one)

DevSettings g_settings;
GLFWwindow* g_window = nullptr;
bool g_menu = false;  // the menu and the debug tools: only with --debug-tools / RAC3_DEBUG_TOOLS=1
bool g_imgui_vk = false;  // (M23) ImGui drawn with Vulkan
bool g_prev_toggle = false;
float g_speed_acc = 0.0f;

int32_t r32(uint32_t a) { return ee_read<int32_t>(a); }
uint32_t ru(uint32_t a) { return ee_read<uint32_t>(a); }
void w32(uint32_t a, int32_t v) { ee_write<int32_t>(a, v); }
float rf(uint32_t a) { return ee_read<float>(a); }
void wf(uint32_t a, float v) { ee_write<float>(a, v); }
uint8_t r8(uint32_t a) { return ee_read<uint8_t>(a); }

struct Vec3 { float x = 0, y = 0, z = 0; };
Vec3 rv(uint32_t a) { return {rf(a), rf(a + 4), rf(a + 8)}; }
void wv(uint32_t a, const Vec3& v) { wf(a, v.x); wf(a + 4, v.y); wf(a + 8, v.z); }
float dist(const Vec3& a, const Vec3& b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); }

// the levels whose code is generated (level 1, and those with a map: their copies by LV): the game's functions below are there only then
bool game_code_here() { return lv_here(); }  // (level 1, or a level with a map: src/game/level_map.h)
bool in_gameplay() { return game_code_here() && r32(MODE()) == 0 && ru(HERO_MOBY) != 0; }

// A game function called as the game's code calls it (dispatch_tr, the uniform ABI), on the game's thread between frames:
// the register exchange (eer::g_xr) and VU0's registers the suspended frame left are put back afterwards.
eer::TrRet game_call(uint32_t addr, uint64_t a0 = 0, uint64_t a1 = 0) {
    if (!game_code_here()) return {0, 0.0f};
    std::array<eer::Q128, 32> xr;
    std::copy(std::begin(eer::g_xr), std::end(eer::g_xr), xr.begin());
    const VUState vu = vu0::global().st;
    const eer::TrRet r = dispatch_tr(addr, a0, a1, 0, 0, 0, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
    std::copy(xr.begin(), xr.end(), std::begin(eer::g_xr));
    vu0::global().st = vu;
    return r;
}

// ---- the level's text (the item names): the level's own table, the language it was loaded in ----
std::string text_clean(uint32_t s) {
    std::string out;
    for (uint32_t i = 0; i < 64 && ee_is_valid_addr(s + i, 1); ++i) {
        const uint8_t c = r8(s + i);
        if (c == 0) break;
        if (c == 0x80) { ++i; continue; }  // (a font escape, languages.md §3)
        if (c >= 0x20 && c < 0x7f) out.push_back(static_cast<char>(c));
    }
    return out;
}
std::string text_get(int id) {
    static uint32_t cached_bank = 0;
    static std::map<int, uint32_t> ids;
    const uint32_t bank = ru(TEXT_BANK());
    const int32_t n = r32(TEXT_COUNT());
    if (bank == 0 || n <= 0 || n > 20000 || !ee_is_valid_addr(bank, static_cast<uint32_t>(n) * 16)) return {};
    if (bank != cached_bank) {
        ids.clear();
        for (int32_t k = 0; k < n; ++k) ids[r32(bank + static_cast<uint32_t>(k) * 16 + 4)] = ru(bank + static_cast<uint32_t>(k) * 16);
        cached_bank = bank;
    }
    const auto it = ids.find(id);
    return it != ids.end() ? text_clean(it->second) : std::string();
}

// ---- the items ----
uint32_t item_row(int id) { return ITEM_ROWS() + static_cast<uint32_t>(id) * 0xf0; }
bool item_owned(int id) { return r8(OWNED + static_cast<uint32_t>(id)) != 0; }
bool item_weapon(int id) { return r8(item_row(id)) == 1; }
int item_version(int id) { return r8(item_row(id) + 1); }  // (0: a base item; 1..7 its upgrades, rows of their own)
std::string item_name(int id) {
    if (id < 0 || id >= ITEMS) return {};
    std::string s = text_get(ee_read<uint16_t>(item_row(id) + 4));
    return s == "#" ? std::string() : s;
}
// the most ammo: the current version's row (+0x8a, what the vendor fills to)
int ammo_max(int id) {
    const int v = r8(VERSION + static_cast<uint32_t>(id));
    return std::max<int>(0, ee_read<int16_t>(item_row(v < ITEMS ? v : id) + 0x8a));
}

// ---- the mobys ----
template <typename F>
void for_each_moby(F&& f) {
    const uint32_t start = ru(MOBYS());
    if (start == 0 || !ee_is_valid_addr(start, 0x100)) return;
    int n = 0;
    for (uint32_t m = start; ee_is_valid_addr(m, 0x100) && r8(m + M_STATE) != 0xff && n < 8192; m += 0x100, ++n) f(m);
}
bool moby_live(uint32_t m) { return static_cast<int8_t>(r8(m + M_STATE)) >= 0; }
int moby_class(uint32_t m) { return ee_read<int16_t>(m + M_CLASS); }
bool hero_owned(uint32_t m) { return m == ru(HERO_MOBY); }
uint32_t g_selected = 0;  // the Mobys tab's inspected moby

struct Freeze {
    bool all = false;
    std::set<int> classes;
    std::set<uint32_t> mobys;
} g_freeze;
std::set<uint32_t> g_frozen_by_us;  // the mobys whose no-update flag the menu set (cleared again when unfrozen)
bool moby_frozen(uint32_t m) {
    if (hero_owned(m) || !moby_live(m)) return false;
    return g_freeze.all || g_freeze.mobys.count(m) != 0 || g_freeze.classes.count(moby_class(m)) != 0;
}
// the game's own flag (+0x34 bit 1: the moby update skips the update function), set on the frozen mobys and cleared on
// those the menu froze once they are not any more
void freeze_apply() {
    if (!game_code_here()) {
        g_frozen_by_us.clear();
        return;
    }
    for_each_moby([](uint32_t m) {
        const uint16_t fl = ee_read<uint16_t>(m + M_FLAGS);
        const bool want = moby_frozen(m), ours = g_frozen_by_us.count(m) != 0;
        if (want && (fl & M_FLAG_NO_UPDATE) == 0) {
            ee_write<uint16_t>(m + M_FLAGS, static_cast<uint16_t>(fl | M_FLAG_NO_UPDATE));
            g_frozen_by_us.insert(m);
        } else if (!want && ours) {
            ee_write<uint16_t>(m + M_FLAGS, static_cast<uint16_t>(fl & ~M_FLAG_NO_UPDATE));
            g_frozen_by_us.erase(m);
        }
    });
}

// ---- the hero ----
// a teleport: his position and his moby's, the velocities cleared; the game's next frame finds the ground (or he falls).
// Checked: one frame's write holds (RAC3_POKE of 0x1a4c64 and the moby's +0x14: he stands there, the next frames' states 6 then 0)
void hero_teleport(const Vec3& p, const float* yaw = nullptr) {
    wv(POS, p);
    wv(VEL, {});
    wv(VEL_H, {});
    if (yaw != nullptr) wf(ROT + 8, *yaw);
    const uint32_t hm = ru(HERO_MOBY);
    if (hm != 0 && ee_is_valid_addr(hm, 0x100)) wv(hm + M_POS, p);
}

struct SavedPos { bool set = false; Vec3 p; float yaw = 0; };
std::array<SavedPos, 8> g_saved_pos;
const char* POS_FILE = "devmenu_positions.txt";
void positions_save() {
    if (FILE* f = std::fopen(POS_FILE, "w")) {
        for (const SavedPos& s : g_saved_pos) std::fprintf(f, "%d %f %f %f %f\n", s.set ? 1 : 0, s.p.x, s.p.y, s.p.z, s.yaw);
        std::fclose(f);
    }
}
void positions_load() {
    if (FILE* f = std::fopen(POS_FILE, "r")) {
        for (SavedPos& s : g_saved_pos) {
            int set = 0;
            if (std::fscanf(f, "%d %f %f %f %f", &set, &s.p.x, &s.p.y, &s.p.z, &s.yaw) != 5) break;
            s.set = set != 0;
        }
        std::fclose(f);
    }
}

// moving Ratchet by hand (as rac1's, after the original's debug move): the stick moves him through the air and walls relative
// to the game camera, held there every game frame (no gravity); off, he falls
struct HeroMove {
    bool on = false;
    Vec3 pos;
    float yaw = 0;
    float speed = 10.0f;
    double last = 0;
    bool prev_key = false;
} g_move;

void hero_move_set(bool on) {
    if (on == g_move.on) return;
    if (on) {
        g_move.pos = rv(POS);
        g_move.yaw = rf(ROT + 8);
        g_move.last = glfwGetTime();
    }
    g_move.on = on;
}
// WASD / left stick move (camera relative), E / Q or R1 / L1 up / down, Shift / R2 faster
void hero_move_update(GLFWwindow* win) {
    const double now = glfwGetTime();
    const float dt = static_cast<float>(std::min(now - g_move.last, 0.1));
    g_move.last = now;
    float mx = 0, my = 0, mz = 0;
    const bool keys = !ImGui::GetIO().WantCaptureKeyboard;
    auto key = [&](int k) { return keys && glfwGetKey(win, k) == GLFW_PRESS; };
    if (key(GLFW_KEY_W)) my += 1;
    if (key(GLFW_KEY_S)) my -= 1;
    if (key(GLFW_KEY_D)) mx += 1;
    if (key(GLFW_KEY_A)) mx -= 1;
    if (key(GLFW_KEY_E)) mz += 1;
    if (key(GLFW_KEY_Q)) mz -= 1;
    float boost = key(GLFW_KEY_LEFT_SHIFT) ? 4.0f : 1.0f;
    GLFWgamepadstate gp;
    if (glfwJoystickIsGamepad(GLFW_JOYSTICK_1) && glfwGetGamepadState(GLFW_JOYSTICK_1, &gp)) {
        auto dz = [](float v) { return std::fabs(v) < 0.15f ? 0.0f : v; };
        mx += dz(gp.axes[GLFW_GAMEPAD_AXIS_LEFT_X]);
        my -= dz(gp.axes[GLFW_GAMEPAD_AXIS_LEFT_Y]);
        if (gp.buttons[GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER] == GLFW_PRESS) mz += 1;
        if (gp.buttons[GLFW_GAMEPAD_BUTTON_LEFT_BUMPER] == GLFW_PRESS) mz -= 1;
        if (gp.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] > 0.1f) boost = 4.0f;
    }
    // the camera's heading on the ground plane (the camera towards the hero)
    const Vec3 c = rv(CAMERA());
    float fx = g_move.pos.x - c.x, fy = g_move.pos.y - c.y;
    const float fl = std::sqrt(fx * fx + fy * fy);
    if (fl > 0.01f) { fx /= fl; fy /= fl; } else { fx = std::cos(g_move.yaw); fy = std::sin(g_move.yaw); }
    const float rx = fy, ry = -fx;
    const float v = g_move.speed * boost * dt;
    const float dx = (fx * my + rx * mx) * v, dy = (fy * my + ry * mx) * v;
    g_move.pos.x += dx;
    g_move.pos.y += dy;
    g_move.pos.z += mz * v;
    if (dx != 0.0f || dy != 0.0f) g_move.yaw = std::atan2(dy, dx);
    hero_teleport(g_move.pos, &g_move.yaw);
}

// ---- what the menu asks of the game's own code: done on the game's thread between frames (dev_menu_game_frame) ----
struct Requests {
    std::vector<int> give;            // give_item
    int equip = -1;                   // the item asked for in hand
    std::vector<uint32_t> retire;     // moby_retire
    int level = -1;                   // the level exit to this level
    int snapshot = 0;                 // 1 save, 2 load
} g_req;

// the state snapshot (EE RAM + scratchpad): the game's state lives there; the host's (the IOP's sounds, the GS replica, the
// MRP's caches) is not in it
std::vector<uint8_t> g_snap_ram, g_snap_spr;
constexpr size_t SNAP_RAM = 32u * 1024u * 1024u;

// The language, as the game keeps it (languages.md §1): 0 English, 2 French, 3 German, 4 Spanish, 5 Italian (all five on the
// NTSC disc). The level's text banks are chosen by the level setup (0x4252f0): a change shows at the next level load.
struct Language { int value; const char* name; };
constexpr Language LANGUAGES[] = {{0, "English"}, {2, "French"}, {3, "German"}, {4, "Spanish"}, {5, "Italian"}};

void tab_game() {
    DevSettings& s = g_settings;
    ImGui::Checkbox("Pause", &s.paused);
    ImGui::SameLine();
    if (ImGui::Button("Step one frame")) s.step_once = true;
    ImGui::Checkbox("Pause while the menu is open", &s.pause_when_open);
    ImGui::SliderFloat("Speed (game frames per 1/60 s)", &s.speed, 0.1f, 4.0f, "%.2f");
    ImGui::SameLine();
    if (ImGui::Button("1x")) s.speed = 1.0f;
    ImGui::Checkbox("The pad goes to the menu while it is open", &s.block_game_input);
    ImGui::Checkbox("Show stats", &s.show_stats);
    ImGui::Separator();
    ImGui::Text("Level %d   mode %d (frame %d in it)   frame %d   code: %s", r32(LEVEL), r32(MODE()), r32(MODE_FRAME()), r32(FRAME()),
                dispatch_overlay() == 0 ? "the boot module" : game_code_here() ? "level 1 (generated)" : "a level without generated code");
    ImGui::Text("Disc: %s (%s)%s", disc_path().c_str(), disc_boot_elf().c_str(), disc_other_region() ? ", another region" : "");
    const auto& data = disc_data_discs();
    ImGui::Text("Data discs: %zu", data.size());
    for (const auto& d : data) ImGui::BulletText("%s (%s)", d.path.c_str(), d.boot_elf.c_str());
    ImGui::Separator();
    const int lang = r8(LANGUAGE);
    int li = -1;
    for (int i = 0; i < static_cast<int>(std::size(LANGUAGES)); ++i)
        if (LANGUAGES[i].value == lang) li = i;
    ImGui::SetNextItemWidth(160);
    if (ImGui::BeginCombo("Language", li >= 0 ? LANGUAGES[li].name : "?")) {
        for (int i = 0; i < static_cast<int>(std::size(LANGUAGES)); ++i)
            if (ImGui::Selectable(LANGUAGES[i].name, i == li) && i != li) ee_write<uint8_t>(LANGUAGE, static_cast<uint8_t>(LANGUAGES[i].value));
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::TextDisabled("(0x143a07 = %d)", lang);
    ImGui::TextWrapped("The level's texts (menus, subtitles, help) are chosen by the level's setup in the language set then: they change "
                       "at the next level load (Levels: Reload this level). The voices and the movies' subtitles follow at once.");
    ImGui::Separator();
    ImGui::TextUnformatted("State snapshot (experimental: the EE RAM + scratchpad, in memory)");
    if (ImGui::Button("Save state")) g_req.snapshot = 1;
    ImGui::SameLine();
    ImGui::BeginDisabled(g_snap_ram.empty());
    if (ImGui::Button("Load state")) g_req.snapshot = 2;
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled(g_snap_ram.empty() ? "(none saved)" : "(one saved)");
    ImGui::TextWrapped("The IOP's sounds, the GS replica and the MRP's caches are the host's, not in the snapshot.");
}

void tab_player() {
    DevSettings& s = g_settings;
    if (!game_code_here()) {
        ImGui::TextDisabled("No level is running yet (the boot module: the title, the menus).");
        return;
    }
    int hp = r32(HEALTH), hpmax = r32(HEALTH_MAX), bolts = r32(BOLTS);
    if (ImGui::InputInt("Health", &hp)) w32(HEALTH, std::clamp(hp, 0, std::max(1, r32(HEALTH_MAX))));
    if (ImGui::InputInt("Health maximum", &hpmax)) w32(HEALTH_MAX, std::clamp(hpmax, 1, 200));
    if (ImGui::Button("Refill health")) w32(HEALTH, r32(HEALTH_MAX));
    ImGui::SameLine();
    if (ImGui::Button("Max health (200)")) { w32(HEALTH_MAX, 200); w32(HEALTH, 200); }
    if (ImGui::InputInt("Bolts", &bolts, 100, 1000)) w32(BOLTS, std::clamp(bolts, 0, BOLTS_MAX));
    if (ImGui::Button("+1000 bolts")) w32(BOLTS, std::min(r32(BOLTS) + 1000, BOLTS_MAX));
    ImGui::SameLine();
    if (ImGui::Button("+100000 bolts")) w32(BOLTS, std::min(r32(BOLTS) + 100000, BOLTS_MAX));
    ImGui::Checkbox("God mode (health held at its maximum)", &s.god_mode);
    ImGui::Checkbox("Infinite bolts", &s.infinite_bolts);
    ImGui::SameLine();
    ImGui::BeginDisabled(!in_gameplay() || r32(HEALTH) <= 0);
    if (ImGui::Button("Kill Ratchet")) { s.god_mode = false; w32(HEALTH, 0); }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("The game's own death: health 0, and the hero's own check puts him in his death state (0x39, sub-state 0x14);\n"
                          "the animation plays, then the game respawns him (as rac1's 0x3d).");
    ImGui::Separator();
    if (ru(HERO_MOBY) == 0) {
        ImGui::TextDisabled("No hero moby yet.");
        return;
    }
    bool mv = g_move.on;
    if (ImGui::Checkbox("Move Ratchet (F2 / L3)", &mv)) hero_move_set(mv);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(160);
    ImGui::SliderFloat("Move speed", &g_move.speed, 1.0f, 60.0f, "%.0f", ImGuiSliderFlags_Logarithmic);
    if (g_move.on) ImGui::TextDisabled("WASD / left stick move (from the camera), E Q / R1 L1 up / down, Shift / R2 faster; off: he falls.");
    ImGui::Text("State %d   sub-state %d   movement mode %d   in hand %d", r32(HERO_STATE), r32(HERO_SUB), r8(HERO_MODE), r32(IN_HAND));
    const Vec3 v = rv(VEL);
    ImGui::Text("Velocity %.3f %.3f %.3f", v.x, v.y, v.z);
    static Vec3 edit;
    static bool editing = false;
    if (!editing) edit = rv(POS);
    ImGui::SetNextItemWidth(300);
    ImGui::DragFloat3("Position", &edit.x, 0.1f, -10000.0f, 10000.0f, "%.2f");
    editing = ImGui::IsItemActive();
    if (ImGui::IsItemDeactivatedAfterEdit()) hero_teleport(edit);
    float yaw = rf(ROT + 8);
    ImGui::SetNextItemWidth(300);
    if (ImGui::SliderAngle("Facing", &yaw, -180.0f, 180.0f)) hero_teleport(rv(POS), &yaw);
    ImGui::TextUnformatted("Nudge:");
    static float step = 2.0f;
    const Vec3 p = rv(POS);
    ImGui::SameLine(); if (ImGui::Button("+X")) hero_teleport({p.x + step, p.y, p.z});
    ImGui::SameLine(); if (ImGui::Button("-X")) hero_teleport({p.x - step, p.y, p.z});
    ImGui::SameLine(); if (ImGui::Button("+Y")) hero_teleport({p.x, p.y + step, p.z});
    ImGui::SameLine(); if (ImGui::Button("-Y")) hero_teleport({p.x, p.y - step, p.z});
    ImGui::SameLine(); if (ImGui::Button("Up")) hero_teleport({p.x, p.y, p.z + step});
    ImGui::SameLine(); if (ImGui::Button("Down")) hero_teleport({p.x, p.y, p.z - step});
    ImGui::SameLine(); ImGui::SetNextItemWidth(90); ImGui::InputFloat("##step", &step, 0, 0, "%.1f");
    ImGui::SameLine();
    if (ImGui::Button("Forward")) {
        const float y = rf(ROT + 8);
        hero_teleport({p.x + std::cos(y) * step, p.y + std::sin(y) * step, p.z});
    }
    const Vec3 cam = rv(CAMERA());
    ImGui::Text("Camera %.1f %.1f %.1f", cam.x, cam.y, cam.z);
    ImGui::SameLine();
    if (ImGui::Button("Ratchet to the camera")) hero_teleport(cam);
    ImGui::TextDisabled("(rac1's checkpoint and Hoverboard anywhere: no RAC3 address / no board yet, src/_devtools/README.md)");
    ImGui::Separator();
    ImGui::TextUnformatted("Saved positions (kept in devmenu_positions.txt)");
    for (int i = 0; i < static_cast<int>(g_saved_pos.size()); ++i) {
        SavedPos& sp = g_saved_pos[static_cast<size_t>(i)];
        ImGui::PushID(i);
        if (ImGui::Button("Save")) { sp = {true, rv(POS), rf(ROT + 8)}; positions_save(); }
        ImGui::SameLine();
        ImGui::BeginDisabled(!sp.set);
        if (ImGui::Button("Go")) hero_teleport(sp.p, &sp.yaw);
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (sp.set) ImGui::Text("%d: %.1f %.1f %.1f", i + 1, sp.p.x, sp.p.y, sp.p.z);
        else ImGui::TextDisabled("%d: -", i + 1);
        ImGui::PopID();
    }
}

void tab_items() {
    DevSettings& s = g_settings;
    if (!game_code_here()) {
        ImGui::TextDisabled("No level is running yet (the boot module: the title, the menus).");
        return;
    }
    static bool upgrades = false;
    ImGui::Checkbox("Infinite ammo", &s.infinite_ammo);
    ImGui::SameLine();
    ImGui::Checkbox("Show the upgrades' rows (V2..V4, the mega / giga / omega)", &upgrades);
    ImGui::BeginDisabled(!in_gameplay());
    if (ImGui::Button("Give all weapons")) {
        for (int id = 1; id < ITEMS; ++id)
            if (item_weapon(id) && item_version(id) == 0 && !item_owned(id) && !item_name(id).empty()) g_req.give.push_back(id);
    }
    ImGui::SameLine();
    if (ImGui::Button("Give all gadgets")) {
        for (int id = 1; id < 0x24; ++id)
            if (!item_weapon(id) && !item_owned(id) && !item_name(id).empty()) g_req.give.push_back(id);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Refill ammo"))
        for (int id = 0; id < ITEMS; ++id)
            if (item_owned(id) && ammo_max(id) > 0) w32(AMMO + static_cast<uint32_t>(id) * 4, ammo_max(id));
    ImGui::SameLine();
    if (ImGui::Button("Take all weapons")) {
        for (int id = 1; id < ITEMS; ++id)
            if (id != WRENCH && item_weapon(id)) ee_write<uint8_t>(OWNED + static_cast<uint32_t>(id), 0);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Owned cleared (0x142ca0), the wrench kept; the quick select keeps its slots until it is changed.");
    const int in_hand = r32(IN_HAND);
    ImGui::Text("In hand %d %s   bolts %d   challenge mode %d", in_hand, item_name(in_hand).c_str(), r32(BOLTS), r8(CHALLENGE));
    std::string qs = "Quick select:";
    for (int k = 0; k < 8; ++k) {
        char b[16];
        std::snprintf(b, sizeof b, " %02x", r32(QUICK_SELECT + static_cast<uint32_t>(k) * 4) & 0xff);
        qs += b;
    }
    ImGui::TextUnformatted(qs.c_str());
    ImGui::TextDisabled("Give: the game's give_item (0x416b38: owned, ammo, the quick select), between game frames. Equip: then 0x449ae8 "
                        "(what level 1's vendor calls after giving).");
    if (ImGui::BeginTable("items", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, 380))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Item", ImGuiTableColumnFlags_WidthStretch, 3.0f);
        ImGui::TableSetupColumn("Kind", ImGuiTableColumnFlags_WidthStretch, 0.8f);
        ImGui::TableSetupColumn("Owned", ImGuiTableColumnFlags_WidthStretch, 0.7f);
        ImGui::TableSetupColumn("Version", ImGuiTableColumnFlags_WidthStretch, 0.8f);
        ImGui::TableSetupColumn("Ammo", ImGuiTableColumnFlags_WidthStretch, 1.6f);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthStretch, 0.8f);
        ImGui::TableHeadersRow();
        for (int id = 1; id < ITEMS; ++id) {
            const std::string name = item_name(id);
            if (name.empty()) continue;
            if (!upgrades && item_version(id) != 0) continue;
            ImGui::PushID(id);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (id == in_hand) ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1.0f), "0x%02x %s", id, name.c_str());
            else ImGui::Text("0x%02x %s", id, name.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(item_weapon(id) ? "weapon" : "item");
            ImGui::TableNextColumn();
            bool owned = item_owned(id);
            ImGui::BeginDisabled(!in_gameplay() && !owned);
            if (ImGui::Checkbox("##own", &owned)) {
                if (owned) g_req.give.push_back(id);
                else ee_write<uint8_t>(OWNED + static_cast<uint32_t>(id), 0);
            }
            ImGui::EndDisabled();
            ImGui::TableNextColumn();
            const int ver = r8(VERSION + static_cast<uint32_t>(id));
            if (ver != id) ImGui::Text("0x%02x", ver);
            else ImGui::TextDisabled("-");
            ImGui::TableNextColumn();
            if (ammo_max(id) > 0) {
                int a = r32(AMMO + static_cast<uint32_t>(id) * 4);
                ImGui::SetNextItemWidth(120);
                if (ImGui::SliderInt("##ammo", &a, 0, ammo_max(id))) w32(AMMO + static_cast<uint32_t>(id) * 4, a);
            }
            ImGui::TableNextColumn();
            ImGui::BeginDisabled(!in_gameplay());
            if (item_weapon(id) && ImGui::SmallButton("Equip")) {
                if (!item_owned(id)) g_req.give.push_back(id);
                g_req.equip = id;
            }
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
}

void moby_inspect(uint32_t m) {
    ImGui::Text("Moby %08x: class %d, state %d, update %06x, pvars %08x, flags +0x34 %04x%s", m, moby_class(m), static_cast<int8_t>(r8(m + M_STATE)),
                ru(m + M_UPDATE), ru(m + M_PVARS), ee_read<uint16_t>(m + M_FLAGS), hero_owned(m) ? "   (Ratchet's)" : "");
    const Vec3 p = rv(m + M_POS);
    ImGui::Text("Position %.2f %.2f %.2f   %.1f from Ratchet", p.x, p.y, p.z, dist(p, rv(POS)));
    if (ImGui::BeginChild("moby_mem", ImVec2(0, 170), true)) {
        for (uint32_t row = 0; row < 16; ++row) {
            const uint32_t a = m + row * 16;
            ImGui::Text("+%02x  %08x %08x %08x %08x", row * 16, ru(a), ru(a + 4), ru(a + 8), ru(a + 12));
        }
        const uint32_t pv = ru(m + M_PVARS);
        if (pv != 0 && ee_is_valid_addr(pv, 0x80)) {
            ImGui::Separator();
            ImGui::TextDisabled("pvars:");
            for (uint32_t row = 0; row < 8; ++row) {
                const uint32_t a = pv + row * 16;
                ImGui::Text("+%02x  %08x %08x %08x %08x", row * 16, ru(a), ru(a + 4), ru(a + 8), ru(a + 12));
            }
        }
    }
    ImGui::EndChild();
}

void tab_mobys() {
    if (!game_code_here()) {
        ImGui::TextDisabled("No level is running yet (the boot module: the title, the menus).");
        return;
    }
    Freeze& f = g_freeze;
    ImGui::Checkbox("Freeze all mobys (not Ratchet)", &f.all);
    ImGui::SameLine();
    if (ImGui::Button("Unfreeze")) f = {};
    ImGui::TextDisabled("Freezing sets the game's own flag (+0x34 bit 1) the moby update 0x45b2b8 skips an update function for; "
                        "retiring is the game's moby_retire (0x436220).");
    struct ClassInfo { int alive = 0; int all = 0; uint32_t fn = 0; };
    std::map<int, ClassInfo> classes;
    for_each_moby([&](uint32_t m) {
        ClassInfo& c = classes[moby_class(m)];
        ++c.all;
        if (moby_live(m)) ++c.alive;
        if (c.fn == 0) c.fn = ru(m + M_UPDATE);
    });
    ImGui::Text("Mobys %08x .. static end %08x, %zu classes", ru(MOBYS()), ru(MOBYS_STATIC_END()), classes.size());
    if (ImGui::CollapsingHeader("Classes")) {
        if (ImGui::BeginTable("classes", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, 200))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Class");
            ImGui::TableSetupColumn("Alive / all");
            ImGui::TableSetupColumn("Update");
            ImGui::TableSetupColumn("Frozen");
            ImGui::TableSetupColumn("");
            ImGui::TableHeadersRow();
            for (const auto& [cls, c] : classes) {
                ImGui::PushID(cls);
                ImGui::TableNextRow();
                ImGui::TableNextColumn(); ImGui::Text("%d (0x%x)%s", cls, cls, cls == 0 ? " (hero)" : "");
                ImGui::TableNextColumn(); ImGui::Text("%d / %d", c.alive, c.all);
                ImGui::TableNextColumn();
                if (c.fn == 0) ImGui::TextDisabled("-");
                else ImGui::Text("%06x", c.fn);
                ImGui::TableNextColumn();
                bool fr = f.classes.count(cls) != 0;
                if (ImGui::Checkbox("##fr", &fr)) { if (fr) f.classes.insert(cls); else f.classes.erase(cls); }
                ImGui::TableNextColumn();
                ImGui::BeginDisabled(!in_gameplay());
                if (cls != 0 && ImGui::SmallButton("Retire")) {
                    const int want = cls;
                    for_each_moby([want](uint32_t m) { if (moby_live(m) && moby_class(m) == want && !hero_owned(m)) g_req.retire.push_back(m); });
                }
                ImGui::EndDisabled();
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
    }
    static float radius = 30.0f;
    static bool only_live = true;
    uint32_t& selected = g_selected;
    ImGui::SetNextItemWidth(200);
    ImGui::SliderFloat("Within", &radius, 5.0f, 1000.0f, "%.0f", ImGuiSliderFlags_Logarithmic);
    ImGui::SameLine();
    ImGui::Checkbox("Alive only", &only_live);
    const Vec3 hp = rv(POS);
    struct Row { uint32_t m; float d; };
    std::vector<Row> rows;
    for_each_moby([&](uint32_t m) {
        if (only_live && !moby_live(m)) return;
        const float d = dist(rv(m + M_POS), hp);
        if (d <= radius) rows.push_back({m, d});
    });
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.d < b.d; });
    ImGui::Text("%zu mobys", rows.size());
    if (ImGui::BeginTable("mobys", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, 220))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Moby");
        ImGui::TableSetupColumn("Class");
        ImGui::TableSetupColumn("State");
        ImGui::TableSetupColumn("Dist");
        ImGui::TableSetupColumn("Frozen");
        ImGui::TableSetupColumn("");
        ImGui::TableHeadersRow();
        for (const Row& r : rows) {
            const uint32_t m = r.m;
            ImGui::PushID(static_cast<int>(m));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            char label[24];
            std::snprintf(label, sizeof label, "%08x%s", m, hero_owned(m) ? " *" : "");
            if (ImGui::Selectable(label, selected == m, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap)) selected = m;
            ImGui::TableNextColumn(); ImGui::Text("%d", moby_class(m));
            ImGui::TableNextColumn(); ImGui::Text("%d", static_cast<int8_t>(r8(m + M_STATE)));
            ImGui::TableNextColumn(); ImGui::Text("%.1f", r.d);
            ImGui::TableNextColumn();
            bool fr = f.mobys.count(m) != 0;
            if (!hero_owned(m) && ImGui::Checkbox("##fr", &fr)) { if (fr) f.mobys.insert(m); else f.mobys.erase(m); }
            ImGui::TableNextColumn();
            if (ImGui::SmallButton("Go to")) { Vec3 t = rv(m + M_POS); t.z += 2.0f; hero_teleport(t); }
            if (!hero_owned(m) && moby_live(m) && in_gameplay()) {
                ImGui::SameLine();
                if (ImGui::SmallButton("Retire")) g_req.retire.push_back(m);
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (selected != 0 && ee_is_valid_addr(selected, 0x100)) moby_inspect(selected);
    else ImGui::TextDisabled("(select a moby to inspect it)");
}

void tab_camera() {
    if (!game_code_here()) {
        ImGui::TextDisabled("No level is running yet.");
        return;
    }
    const Vec3 c = rv(CAMERA()), a = rv(CAMERA() + 0x10);
    ImGui::Text("Game camera (0x1e2a40): position %.2f %.2f %.2f", c.x, c.y, c.z);
    ImGui::Text("angles %.3f %.3f %.3f", a.x, a.y, a.z);
    for (uint32_t r = 0; r < 3; ++r) {
        const Vec3 m = rv(CAMERA() + 0x20 + r * 0x10);
        ImGui::Text("matrix row %u: %.3f %.3f %.3f", r, m.x, m.y, m.z);
    }
    ImGui::Text("%.1f from Ratchet", dist(c, rv(POS)));
    if (ImGui::Button("Ratchet to the camera")) hero_teleport(c);
    ImGui::Separator();
    ImGui::TextWrapped("rac1's free camera is not here yet. rac1 draws its world with its own view (the MRP's world renderer); here the MRP "
                       "draws what the VU1 programs are given, projected by the game's camera, which the game's camera update (0x3f3660, "
                       "called directly by the game update 0x4b5368) writes every frame before the draw. A free camera needs a hook "
                       "point after that call (tools/codegen/gen/hooks.txt, the generated code made again by the setup) to put the "
                       "free camera's view there: src/_devtools/README.md.");
}

// orig: (none) the Graphics settings (src/enhance/graphics.h, rac1's Options > Graphics rows; kept in graphics_options.txt): the
// basic rows until the in-game Graphics page exists (docs/settings.md)
void graphics_rows() {
    ImGui::SeparatorText("Graphics (the player's settings: graphics_options.txt)");
    enhance::Graphics g = enhance::graphics();
    auto combo = [](const char* label, int& v, const char* const* names, int n) {
        int i = std::clamp(v, 0, n - 1);
        if (ImGui::Combo(label, &i, names, n)) v = i;
    };
    auto list = [](const char* label, int& v, const int* vals, int n, const char* fmt) {
        int i = 0;
        for (int k = 0; k < n; ++k)
            if (vals[k] == v) i = k;
        char cur[32];
        std::snprintf(cur, sizeof cur, fmt, vals[i]);
        if (ImGui::BeginCombo(label, cur)) {
            for (int k = 0; k < n; ++k) {
                char t[32];
                std::snprintf(t, sizeof t, fmt, vals[k]);
                if (ImGui::Selectable(t, k == i)) v = vals[k];
            }
            ImGui::EndCombo();
        }
    };
    int disp = g.fullscreen ? 1 : 0;
    static const char* const kDisp[] = {"Window", "Fullscreen"};
    combo("Display", disp, kDisp, 2);
    g.fullscreen = disp != 0;
    {
        char cur[32];
        std::snprintf(cur, sizeof cur, "%dx%d", g.win_w, g.win_h);
        if (ImGui::BeginCombo("Window Size", cur)) {
            for (const enhance::Size& z : enhance::kSizes) {
                char t[32];
                std::snprintf(t, sizeof t, "%dx%d", z.w, z.h);
                if (ImGui::Selectable(t, z.w == g.win_w && z.h == g.win_h)) {
                    g.win_w = z.w;
                    g.win_h = z.h;
                }
            }
            ImGui::EndCombo();
        }
    }
    ImGui::Checkbox("V-Sync", &g.vsync);
    {
        int i = 0;
        for (int k = 0; k < 6; ++k)
            if (enhance::kCaps[k] == g.fps_cap) i = k;
        static const char* const kCapNames[] = {"30", "60", "120", "144", "240", "Unlimited"};
        if (ImGui::Combo("Frame Rate Cap", &i, kCapNames, 6)) g.fps_cap = enhance::kCaps[i];
    }
    {
        int i = 0;
        for (int k = 0; k < static_cast<int>(std::size(enhance::kScales)); ++k)
            if (enhance::kScales[k] == g.render_scale) i = k;
        static const char* const kScaleNames[] = {"Original (the GS's)", "x0.50", "x0.75", "x1.00", "x1.25", "x1.50", "x1.75", "x2.00"};
        if (ImGui::Combo("Render Resolution", &i, kScaleNames, 8)) g.render_scale = enhance::kScales[i];
    }
    static const char* const kAspects[] = {"4:3 Original", "16:9", "Fill Screen"};
    combo("Aspect Ratio", g.aspect, kAspects, 3);
    int fit = g.stretch ? 1 : 0;
    static const char* const kFit[] = {"Black Bars", "Stretch"};
    combo("Fit to Screen", fit, kFit, 2);
    g.stretch = fit != 0;
    static const char* const kHuds[] = {"4:3 Original", "16:9", "21:9", "32:9", "Fit Screen"};
    combo("HUD", g.hud, kHuds, 5);  // (M8: the ammo and bolts panels toward the view's edges, src/render/hud_wide.h)
    list("Field of View", g.fov, enhance::kFovs, 13, "x%d %%");
    {
        int i = 0;
        for (int k = 0; k < 5; ++k)
            if (enhance::kLods[k] == g.lod) i = k;
        static const char* const kLodNames[] = {"Original", "Low", "Medium", "High", "Maximum"};
        // (M8: the picture's run with the passes' distances scaled, src/render/view_lod.h)
        if (ImGui::Combo("Level of Detail", &i, kLodNames, 5)) g.lod = enhance::kLods[i];
    }
    int tex = g.texture_full ? 0 : 1;
    static const char* const kTex[] = {"Full", "Original (PS2)"};
    combo("Texture Detail", tex, kTex, 2);
    g.texture_full = tex == 0;
    ImGui::Checkbox("Anti-Aliasing (FXAA over the 3D)", &g.fxaa);
    {  // (M18) rac1's switch and preset (the rows under them: the in-game page, or gfx:<key>=<value>)
        int enh = g.enhanced ? 1 : 0;
        static const char* const kEnh[] = {"Original (the PS2's picture)", "Enhanced"};
        combo("Graphics", enh, kEnh, 2);
        g.enhanced = enh != 0;
        int p = enhance::graphics_preset_of(g);
        if (ImGui::Combo("Preset", &p, enhance::kPresetNames, 4) && p < enhance::kPresets) enhance::graphics_preset_set(g, p);
        static const char* const kLq[] = {"Low", "Medium", "High", "Original (no sun)"};
        combo("Lighting", g.lighting, kLq, 4);
        combo("Ambient Occlusion", g.ao, enhance::kAoNames, enhance::kAoModes);
        ImGui::Checkbox("Surface Detail (the light files' materials)", &g.surface_detail);
        ImGui::Checkbox("Per-Pixel Lighting (the models)", &g.pixel_light);
    }
    enhance::graphics_set(g);
    ImGui::TextDisabled("Kept in %s (not in a headless run). Every default is the original's picture.", enhance::graphics_prefs_path().c_str());
}

// A texture's material found, tried and written into the level's light file (docs/materials.md "Marking a surface")
void materials_rows() {
    using rac::look::Surface;
    static bool trying = false, flash = true;
    static Surface s = [] { Surface x; x.kind = 0; x.type = rac::look::MAT_METAL; return x; }();
    static int params_of = -1;  // (the type whose defaults are in s.p)
    static const char* said = "";
    if (!ImGui::CollapsingHeader("Materials (Surface Detail)")) {
        if (trying) mrpw::materials_try(nullptr, false);
        trying = false;
        return;
    }
    const enhance::Enhancements e = enhance::graphics_enhancements(enhance::graphics());
    if (!e.surface_detail) ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "Not drawn now: Graphics Enhanced, Lighting not Original and Surface Detail on are needed.");
    ImGui::Checkbox("Try the line below", &trying);
    ImGui::SameLine();
    ImGui::Checkbox("Flash its texture (to find it)", &flash);
    static const char* const kKinds[] = {"tfrag (the ground)", "tie (buildings)", "shrub (small things)", "moby (0 the level's, 1 + n armor n's)"};
    ImGui::Combo("Of", &s.kind, kKinds, 4);
    if (s.kind == 3 && ImGui::InputInt("Class", &s.o_class)) s.o_class = std::clamp(s.o_class, 0, 61);
    if (s.kind != 3) s.o_class = 0;
    if (ImGui::InputInt("Texture", &s.tex)) s.tex = std::clamp(s.tex, 0, 1023);
    // (the textures the last frame drew: only those are worth a look)
    std::vector<int> drawn;
    for (const Surface& d : mrpw::materials_drawn())
        if (d.kind == s.kind && d.o_class == s.o_class) drawn.push_back(d.tex);
    ImGui::BeginDisabled(drawn.empty());
    const auto next = std::upper_bound(drawn.begin(), drawn.end(), s.tex), here = std::lower_bound(drawn.begin(), drawn.end(), s.tex);
    if (ImGui::Button("Previous in the picture") && !drawn.empty()) s.tex = here == drawn.begin() ? drawn.back() : *(here - 1);
    ImGui::SameLine();
    if (ImGui::Button("Next in the picture") && !drawn.empty()) s.tex = next == drawn.end() ? drawn.front() : *next;
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("%zu drawn", drawn.size());
    if (ImGui::BeginCombo("Material", rac::look::material_name(s.type))) {
        for (int t = 0; t < rac::look::MAT_COUNT; ++t)
            if (ImGui::Selectable(rac::look::material_name(t), t == s.type)) s.type = t;
        ImGui::EndCombo();
    }
    if (s.type == rac::look::MAT_EMISSIVE) {
        ImGui::SliderFloat("Strength", &s.strength, 0.0f, 4.0f);
        ImGui::SliderFloat("From brightness", &s.threshold, 0.0f, 1.0f);
    } else {
        const rac::look::MatParam* m = rac::look::material_params(s.type);
        for (int i = 0; i < 3; ++i) {
            if (params_of != s.type) s.p[i] = m[i].def;
            if (m[i].name != nullptr) ImGui::SliderFloat(m[i].name, &s.p[i], m[i].lo, m[i].hi);
        }
        params_of = s.type;
        if (s.type == rac::look::MAT_METAL && s.kind == 3) {  // (with Per-Pixel Lighting: a polished metal's own numbers, or hide and straps)
            int form = s.px_rough >= 0.0f ? 1 : s.hide_rough >= 0.0f ? 2 : 0;
            if (ImGui::Combo("With Per-Pixel Lighting", &form, "the same\0polished (\"pixel\")\0leather\0")) {
                s.px_rough = form == 1 ? 0.3f : -1.0f, s.px_strength = form == 1 ? 1.0f : 0.0f, s.px_coat = 0.0f;
                s.hide_rough = form == 2 ? 0.42f : -1.0f, s.hide_strength = form == 2 ? 1.2f : 0.0f;
            }
            if (form != 0) {
                ImGui::SliderFloat("Its roughness", form == 1 ? &s.px_rough : &s.hide_rough, m[0].lo, m[0].hi);
                ImGui::SliderFloat("Its strength", form == 1 ? &s.px_strength : &s.hide_strength, m[1].lo, m[1].hi);
            }
            if (form == 1) ImGui::SliderFloat("Lacquer", &s.px_coat, 0.0f, 1.0f);
        }
        if (s.type == rac::look::MAT_GLASS && (s.kind != 3 || !e.pixel_light)) ImGui::TextDisabled("Glass: a moby's texture only, with Per-Pixel Lighting on.");
        ImGui::SliderFloat("Glow", &s.glow, 0.0f, 4.0f);
        if (s.glow > 0.0f) ImGui::SliderFloat("Glow from brightness", &s.glow_threshold, 0.0f, 1.0f);
    }
    mrpw::materials_try(trying ? &s : nullptr, flash);
    ImGui::Text("%s", rac::look::format(s).c_str());
    if (ImGui::Button("Write it into the light file")) said = mrpw::lighting_look_write(r32(LEVEL), s) ? "Written." : "Not written: see the log.";
    ImGui::SameLine();
    // (data/lights edited by hand while the game runs)
    if (ImGui::Button("Read the light files again")) mrpw::lighting_look_reload(), said = "Read again.";
    ImGui::SameLine();
    ImGui::TextDisabled("%s", said);
}

void tab_rendering() {
    graphics_rows();
    materials_rows();
    ImGui::SeparatorText("The world's renderer");
    if (!mrpw::scene_installed()) {
        ImGui::TextDisabled("rac1's world renderer is not installed (no world assets: ./setup.sh)");
    } else {
        int r = mrpw::g_world_renderer.load();
        ImGui::RadioButton("Batch MRP (src/mrp)", &r, 0);
        ImGui::SameLine();
        ImGui::RadioButton("rac1's world renderer (src/render, RAC3_RENDERER=mrp1)", &r, 1);
        mrpw::g_world_renderer.store(r);
        bool mobys = mrpw::g_moby_renderer.load() != 0;
        if (ImGui::Checkbox("The mobys too (RAC3_MRPM; off: the batch MRP's, as M4)", &mobys)) mrpw::g_moby_renderer.store(mobys ? 1 : 0);
        int pj = mrpw::g_mrp_world_projection;
        ImGui::RadioButton("Projection 0 (the host's GL projection of the game's view)", &pj, 0);
        ImGui::SameLine();
        ImGui::RadioButton("Projection 1 (the VU's onto the game's frame; RAC3_MRPW_PROJ=1)", &pj, 1);
        mrpw::g_mrp_world_projection = pj;
        ImGui::TextWrapped("rac1's: tfrag, tie, shrub and the mobys drawn from the setup's assets with the scene its private VU1 decodes from the "
                           "chain (the mobys' draw loops' ranges; a moby class the assets lack run on its program there, its textures the GS's); "
                           "the GS replica runs those ranges dry; the sky and the particles from its walk of their ranges, their textures the "
                           "replica's pictures (M6). The batch MRP's drawers below then see none of those starts.");
    }
    ImGui::SeparatorText("MRP drawers (src/mrp)");
    ImGui::TextWrapped("Each drawer turns its VU1 program's draw starts into GPU batches inside the GS replica's order. Off: the program "
                       "itself runs and its kicks go to the GS replica (the faithful reference, the same picture). Hidden: its batches "
                       "are not drawn (a debug view).");
    if (ImGui::BeginTable("mrp", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("Drawer");
        ImGui::TableSetupColumn("MRP batches");
        ImGui::TableSetupColumn("Drawn");
        ImGui::TableHeadersRow();
        for (int l = 0; l < mrp::kLayerCount; ++l) {
            mrp::LayerSwitch& sw = mrp::layer_switch(l);
            ImGui::PushID(l);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(mrp::layer_name(l));
            const bool inst = sw.installed.load();
            ImGui::TableNextColumn();
            if (!inst) {
                ImGui::TextDisabled("not installed (RAC3_MRP_*)");
            } else {
                bool b = sw.batches.load();
                if (ImGui::Checkbox("##b", &b)) sw.batches = b;
            }
            ImGui::TableNextColumn();
            if (inst) {
                bool s = sw.shown.load();
                if (ImGui::Checkbox("##s", &s)) sw.shown = s;
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::TextDisabled("Still on their programs whatever the switches: the clipping draws (tfrag B, shrub B, tie B), the particles, the sky.");
    ImGui::SeparatorText("GS replica (the frame's primitives)");
    host::DisplayFilter& f = host::gs_display_filter();
    ImGui::Checkbox("Hide the VU1 programs' own kicks", &f.hide_vu);
    ImGui::Checkbox("Hide the MRP's batches", &f.hide_batches);
    ImGui::Checkbox("Hide the rest (the EE's GS packets: the 2D, the HUD, the sky)", &f.hide_2d);
    const host::DisplayStats st = host::gs_display_stats();
    ImGui::Text("Last frame: %zu primitives (%zu MRP batches, %zu VU1 kicks, %zu others)%s", st.prims, st.batches, st.vu, st.other, st.movie ? ", a movie's picture" : "");
    ImGui::Text("Display: %dx%d, frame buffer page %u, width %u, format %u", st.w, st.h, st.fbp, st.fbw, st.psm);
    ImGui::TextDisabled("(the filter applies to the pipelined frame's drawing; RAC3_PIPELINE=0 draws everything)");
}

void tab_audio() {
    ImGui::SliderFloat("Output gain", &g_snd989_gain, 0.0f, 2.0f);
    ImGui::SameLine();
    if (ImGui::Button(g_snd989_gain == 0.0f ? "Unmute" : "Mute")) g_snd989_gain = g_snd989_gain == 0.0f ? 1.0f : 0.0f;
    ImGui::SliderFloat("Movie volume", &g_movie_volume, 0.0f, 2.0f);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("A factor on the movies' sound (1 = as the original's voices make it). Not part of the original.");
    ImGui::Checkbox("Trace 989snd commands (stderr)", &g_snd989_trace);
    ImGui::Text("Sounds playing: %d", snd989_iop_active_sounds());
    ImGui::TextDisabled("rac1's option volumes and its sound slots table: their RAC3 addresses are not known yet (xmatch found no "
                        "function using them): src/_devtools/README.md.");
}

// The level table has 51 levels on the NTSC disc (docs/reversing/level_load.md); level 1's code is generated, the others' are not.
void tab_levels() {
    const int32_t cur = r32(LEVEL);
    ImGui::Text("Level %d   game mode %d   next level %d", cur, r32(MODE()), r32(NEXT_LEVEL()));
    ImGui::TextWrapped("Going to a level runs the game's own level exit: the next level 0x1dfbc4 and the exit flag 0x1d6674, which the "
                       "main loop sees (as the game's own reload after a save / load, 0x4796b0): the level's save block written, "
                       "level_exit 0x4ac828 loads it behind the loading screen, main calls its entry. Only level 1's code is generated: "
                       "another level stops at its entry (TODO_PORT).");
    static int selected = 1;
    if (ImGui::BeginTable("levels", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY, ImVec2(0, 260))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 30);
        ImGui::TableSetupColumn("Level");
        ImGui::TableHeadersRow();
        for (int i = 1; i <= 55; ++i) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("%d", i);
            ImGui::TableNextColumn();
            char t[96];
            std::snprintf(t, sizeof t, "level %d%s%s", i, i == 1 ? " (Veldin: code generated)" : i >= 39 ? " (multiplayer's main loop)" : "",
                          i == cur ? "   <- here" : "");
            if (ImGui::Selectable(t, selected == i, ImGuiSelectableFlags_SpanAllColumns)) selected = i;
        }
        ImGui::EndTable();
    }
    ImGui::BeginDisabled(!in_gameplay() || r32(LEVEL_EXIT()) != 0);
    if (ImGui::Button(selected == cur ? "Reload this level" : "Go to this level")) g_req.level = selected;
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("(in gameplay only)");
}

void tab_engine() {
    ImGui::Text("Overlay %d   moby list %08x .. %08x   EE stack %08x", dispatch_overlay(), ru(MOBYS()), ru(MOBYS_STATIC_END()), ee_stack_ptr());
    ImGui::Text("Unported calls reached (%zu):", g_logged_port_stubs.size());
    if (ImGui::BeginChild("unported", ImVec2(0, 160), true)) {
        std::vector<std::pair<uint32_t, std::string>> v(g_logged_port_stubs.begin(), g_logged_port_stubs.end());
        std::sort(v.begin(), v.end());
        for (const auto& [a, c] : v) ImGui::Text("0x%08x  from %s", a, c.c_str());
    }
    ImGui::EndChild();
    ImGui::Separator();
    // an EE memory viewer: 32 rows of 4 words from an address, and a word written
    static char addr_text[16] = "001a4be0";
    ImGui::SetNextItemWidth(120);
    ImGui::InputText("EE address (hex)", addr_text, sizeof addr_text, ImGuiInputTextFlags_CharsHexadecimal);
    ImGui::SameLine();
    if (ImGui::SmallButton("player")) std::snprintf(addr_text, sizeof addr_text, "%08x", P);
    ImGui::SameLine();
    if (ImGui::SmallButton("items")) std::snprintf(addr_text, sizeof addr_text, "%08x", VERSION);
    ImGui::SameLine();
    if (ImGui::SmallButton("camera")) std::snprintf(addr_text, sizeof addr_text, "%08x", CAMERA());
    ImGui::SameLine();
    if (ImGui::SmallButton("mobys")) std::snprintf(addr_text, sizeof addr_text, "%08x", ru(MOBYS()));
    const uint32_t base = static_cast<uint32_t>(std::strtoul(addr_text, nullptr, 16)) & ~0xfu;
    static char poke_addr[16] = "", poke_val[16] = "";
    ImGui::SetNextItemWidth(120);
    ImGui::InputText("##pa", poke_addr, sizeof poke_addr, ImGuiInputTextFlags_CharsHexadecimal);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120);
    ImGui::InputText("##pv", poke_val, sizeof poke_val, ImGuiInputTextFlags_CharsHexadecimal);
    ImGui::SameLine();
    if (ImGui::Button("Write word (hex address, hex value)") && poke_addr[0] != 0) {
        const uint32_t a = static_cast<uint32_t>(std::strtoul(poke_addr, nullptr, 16)) & ~3u;
        if (ee_is_valid_addr(a, 4)) ee_write<uint32_t>(a, static_cast<uint32_t>(std::strtoul(poke_val, nullptr, 16)));
    }
    if (ImGui::BeginChild("memory", ImVec2(0, 0), true)) {
        for (uint32_t row = 0; row < 32; ++row) {
            const uint32_t a = base + row * 16;
            if (!ee_is_valid_addr(a, 16)) break;
            uint32_t w[4];
            for (int k = 0; k < 4; ++k) w[k] = ee_read<uint32_t>(a + 4u * static_cast<uint32_t>(k));
            char ascii[17];
            for (int k = 0; k < 16; ++k) {
                const auto c = static_cast<unsigned char>(w[k / 4] >> (8 * (k % 4)));
                ascii[k] = c >= 0x20 && c < 0x7f ? static_cast<char>(c) : '.';
            }
            ascii[16] = 0;
            ImGui::Text("%08x  %08x %08x %08x %08x  %s", a, w[0], w[1], w[2], w[3], ascii);
        }
    }
    ImGui::EndChild();
}

}  // namespace

DevSettings& dev_settings() { return g_settings; }

void dev_menu_init(GLFWwindow* window, bool with_menu) {
    g_window = window;
    g_menu = with_menu;
    if (!g_menu) return;
    positions_load();
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    ImGui::StyleColorsDark();
    ImGui::GetStyle().ScaleAllSizes(1.2f);
    io.FontGlobalScale = 1.2f;
    g_imgui_vk = vk::is_active();  // (M23: the debug menu drawn with the renderer's API, rac1's)
#if defined(RAC3_HAVE_D3D12)  // (the Vulkan renderer's code on Direct3D 12: ImGui's DX12 backend, drawn at the present)
    if (g_imgui_vk && vk::backend() == vk::Backend::kD3D12) {
        ImGui_ImplGlfw_InitForOther(window, true);
        rac::d3d12::imgui_init();
        return;
    }
#endif
    if (g_imgui_vk) {
        ImGui_ImplGlfw_InitForVulkan(window, true);
        ImGui_ImplVulkan_LoadFunctions([](const char* name, void* inst) { return vkGetInstanceProcAddr(static_cast<VkInstance>(inst), name); }, vk::instance());
        ImGui_ImplVulkan_InitInfo info{};
        info.Instance = vk::instance();
        info.PhysicalDevice = vk::physical_device();
        info.Device = vk::device();
        info.QueueFamily = vk::graphics_queue_family();
        info.Queue = vk::graphics_queue();
        info.DescriptorPool = vk::imgui_descriptor_pool();
        info.MinImageCount = 2;
        info.ImageCount = 2;
        info.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
        info.UseDynamicRendering = true;
        VkFormat col_fmt = vk::color_format();
        info.PipelineRenderingCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
        info.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
        info.PipelineRenderingCreateInfo.pColorAttachmentFormats = &col_fmt;
        ImGui_ImplVulkan_Init(&info);
        ImGui_ImplVulkan_CreateFontsTexture();
        return;
    }
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 330");
}

void dev_menu_shutdown() {
    g_move.on = false;
    if (!g_menu) return;
    if (g_imgui_vk) {
        vk::wait_idle();
#if defined(RAC3_HAVE_D3D12)
        if (vk::backend() == vk::Backend::kD3D12) rac::d3d12::imgui_shutdown();
        else
#endif
        ImGui_ImplVulkan_Shutdown();
    } else {
        ImGui_ImplOpenGL3_Shutdown();
    }
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    g_menu = false;
}

void dev_menu_poll(GLFWwindow* window) {
    if (!g_menu) return;
    bool toggle = glfwGetKey(window, GLFW_KEY_F1) == GLFW_PRESS;
    GLFWgamepadstate pad;
    const bool have_pad = glfwJoystickIsGamepad(GLFW_JOYSTICK_1) && glfwGetGamepadState(GLFW_JOYSTICK_1, &pad) == GLFW_TRUE;
    if (have_pad) toggle = toggle || pad.buttons[GLFW_GAMEPAD_BUTTON_RIGHT_THUMB] == GLFW_PRESS;
    if (toggle && !g_prev_toggle) g_settings.open = !g_settings.open;
    g_prev_toggle = toggle;
    bool mk = glfwGetKey(window, GLFW_KEY_F2) == GLFW_PRESS;
    if (have_pad) mk = mk || pad.buttons[GLFW_GAMEPAD_BUTTON_LEFT_THUMB] == GLFW_PRESS;
    if (mk && !g_move.prev_key && in_gameplay()) hero_move_set(!g_move.on);
    g_move.prev_key = mk;
    if (g_move.on && !in_gameplay()) g_move.on = false;
    if (g_move.on) hero_move_update(window);
}

bool dev_menu_owns_input() { return g_menu && ((g_settings.open && g_settings.block_game_input) || g_move.on); }

int dev_menu_game_frames() {
    if (!g_menu) return 1;
    if (g_settings.step_once) {
        g_settings.step_once = false;
        return 1;
    }
    if (g_settings.paused || (g_settings.open && g_settings.pause_when_open)) return 0;
    g_speed_acc += g_settings.speed;
    const int n = static_cast<int>(g_speed_acc);
    g_speed_acc -= static_cast<float>(n);
    return n;
}

namespace {
// Testing (RAC3_DEVMENU_DO=<frame>:<action>[,..]): the menu's buttons pressed at those game frames (this function's calls),
// for headless checks: give:<hex item>, equip:<hex item>, retire:<class>, freeze:<class>, unfreeze, kill, level:<n>,
// save, load (the snapshot), move:<x>/<y>/<z> (a teleport), near:<class>, bolts:<n>, chunk:<n>, scene:<hex flag>, mobys:0 and items:0 (their lists), select:<class> (the Mobys tab's inspected moby), mrpoff:<layer>, renderer:mrp1|batch (the world renderer)
// and hide:<layer> (mrp_switches.h's Layer: 0 tfrag, 1 tie, 2 shrub, 3 moby), filter:vu|batches|2d (the GS replica's), gfx:<key>=<value> (a
// Graphics setting: graphics_options.txt's keys, e.g. gfx:aspect=2)
void testing_actions() {
    struct Act { uint64_t frame; std::string what, arg; };
    static std::vector<Act> acts;
    static bool read = false;
    static uint64_t n = 0;
    if (!read) {
        read = true;
        if (const char* e = std::getenv("RAC3_DEVMENU_DO")) {
            std::string all = e;
            for (size_t at = 0; at < all.size();) {
                size_t end = all.find(',', at);
                if (end == std::string::npos) end = all.size();
                const std::string one = all.substr(at, end - at);
                const size_t c1 = one.find(':');
                if (c1 != std::string::npos) {
                    Act a{std::strtoull(one.c_str(), nullptr, 10), one.substr(c1 + 1), ""};
                    const size_t c2 = a.what.find(':');
                    if (c2 != std::string::npos) {
                        a.arg = a.what.substr(c2 + 1);
                        a.what = a.what.substr(0, c2);
                    }
                    acts.push_back(a);
                }
                at = end + 1;
            }
        }
    }
    ++n;
    for (const Act& a : acts) {
        if (a.frame != n) continue;
        std::fprintf(stderr, "[devmenu] frame %llu: %s %s\n", static_cast<unsigned long long>(n), a.what.c_str(), a.arg.c_str());
        const int hex = static_cast<int>(std::strtol(a.arg.c_str(), nullptr, 16)), dec = std::atoi(a.arg.c_str());
        if (a.what == "give") g_req.give.push_back(hex);
        else if (a.what == "equip") { g_req.give.push_back(hex); g_req.equip = hex; }
        else if (a.what == "retire") for_each_moby([dec](uint32_t m) { if (moby_live(m) && moby_class(m) == dec && !hero_owned(m)) g_req.retire.push_back(m); });
        else if (a.what == "freeze") g_freeze.classes.insert(dec);
        else if (a.what == "unfreeze") g_freeze = {};
        else if (a.what == "kill") w32(HEALTH, 0);
        else if (a.what == "sounds") std::fprintf(stderr, "[devmenu] sounds playing %d\n", snd989_iop_active_sounds());  // (sounds:0)
        else if (a.what == "health") { w32(HEALTH_MAX, static_cast<uint32_t>(dec)); w32(HEALTH, static_cast<uint32_t>(dec)); }  // (health:<n>: max and now)
        else if (a.what == "camera") ee_write<uint8_t>(0x001439f4, static_cast<uint8_t>(dec));  // (camera:<n>: the Camera Mode, 0 third person, 1 lock-strafe, 2 first person)
        else if (a.what == "stall") std::this_thread::sleep_for(std::chrono::milliseconds(dec));  // (stall:<ms>: the game's thread held, the sound's mirror plays alone)
        else if (a.what == "level") g_req.level = dec;
        else if (a.what == "save") g_req.snapshot = 1;
        else if (a.what == "load") g_req.snapshot = 2;
        else if (a.what == "select") for_each_moby([dec](uint32_t m) { if (g_selected == 0 && moby_class(m) == dec) g_selected = m; });
        else if (a.what == "mrpoff") mrp::layer_switch(dec).batches = false;
        else if (a.what == "renderer") mrpw::g_world_renderer.store(a.arg == "mrp1" ? 1 : 0);
        else if (a.what == "gfx") {  // (gfx:<key>=<value>: a Graphics setting, as RAC3_GRAPHICS's keys)
            enhance::Graphics g = enhance::graphics();
            enhance::graphics_apply(g, a.arg);
            enhance::graphics_set(g);
        }
        else if (a.what == "hide") mrp::layer_switch(dec).shown = false;
        else if (a.what == "filter") {
            host::DisplayFilter& f = host::gs_display_filter();
            if (a.arg == "vu") f.hide_vu = true;
            if (a.arg == "batches") f.hide_batches = true;
            if (a.arg == "2d") f.hide_2d = true;
        }
        else if (a.what == "move") {
            Vec3 p;
            if (std::sscanf(a.arg.c_str(), "%f/%f/%f", &p.x, &p.y, &p.z) == 3) hero_teleport(p);
        }
        else if (a.what == "near") {  // (near:<class>: beside the first live moby of that class)
            uint32_t at = 0;
            for_each_moby([&](uint32_t m) { if (at == 0 && moby_live(m) && moby_class(m) == dec && !hero_owned(m)) at = m; });
            if (at != 0) hero_teleport(Vec3{rf(at + 0x10) + 2.0f, rf(at + 0x14), rf(at + 0x18) + 1.0f});
        }
        else if (a.what == "chunk") {  // (chunk:<n>: the level's world piece n, as the missions load it; its place then with move:)
            game_call(FN_CHUNK_LOAD(), static_cast<uint64_t>(dec), 0);
            std::fprintf(stderr, "[devmenu] chunk %d in memory\n", r32(CHUNK()));
        }
        else if (a.what == "scene") {  // (scene:<hex flag>: queued and started as the level's triggers do it, main_loop.md)
            game_call(LV(0x00417ad0), LV(0x001ea840), static_cast<uint64_t>(hex));
            const uint64_t started = game_call(LV(0x00417c28), LV(0x001ea840)).v0;
            std::fprintf(stderr, "[devmenu] scene %x: %s\n", static_cast<unsigned>(hex), static_cast<uint32_t>(started) == 1 ? "started" : "refused");
        }
        else if (a.what == "bolts") w32(0x00142660, static_cast<uint32_t>(dec));  // (docs/reversing/main_loop.md)
        else if (a.what == "items") {  // (items:0: the items on stderr, the weapons' later versions left out)
            for (int i = 0; i < ITEMS; ++i)
                if (item_version(i) == 0)
                    std::fprintf(stderr, "[devmenu] item %02x%s%s %s\n", i, item_weapon(i) ? " weapon" : "", item_owned(i) ? " owned" : "", item_name(i).c_str());
        }
        else if (a.what == "mobys")  // (mobys:0: the live mobys on stderr: class, place, update)
            for_each_moby([](uint32_t m) {
                if (moby_live(m))
                    std::fprintf(stderr, "[devmenu] moby %08x class %04x (%d) at %.1f %.1f %.1f update %08x\n", m, moby_class(m), moby_class(m), rf(m + 0x10),
                                 rf(m + 0x14), rf(m + 0x18), ru(m + M_UPDATE));
            });
    }
}
}  // namespace

void dev_menu_game_frame() {
    if (!g_menu) return;
    const DevSettings& s = g_settings;
    testing_actions();
    // the snapshot (the whole of the game's state: before anything else here)
    if (g_req.snapshot == 1) {
        g_snap_ram.assign(ee_get_ram_base(), ee_get_ram_base() + SNAP_RAM);
        g_snap_spr.assign(ee_get_scratchpad_base(), ee_get_scratchpad_base() + SPR_SIZE);
    } else if (g_req.snapshot == 2 && !g_snap_ram.empty()) {
        std::memcpy(ee_get_ram_base(), g_snap_ram.data(), SNAP_RAM);
        std::memcpy(ee_get_scratchpad_base(), g_snap_spr.data(), SPR_SIZE);
        g_freeze.mobys.clear();  // (the spawned mobys may not be the same any more)
        g_frozen_by_us.clear();
        g_req = {};
    }
    g_req.snapshot = 0;
    if (in_gameplay()) {
        for (int id : g_req.give)
            if (!item_owned(id)) game_call(FN_GIVE_ITEM(), static_cast<uint64_t>(id));
        if (g_req.equip >= 0 && item_owned(g_req.equip)) game_call(FN_EQUIP(), static_cast<uint64_t>(g_req.equip));
        for (uint32_t m : g_req.retire)
            if (moby_live(m) && !hero_owned(m)) game_call(FN_MOBY_RETIRE(), m);
        if (g_req.level > 0 && r32(LEVEL_EXIT()) == 0) {  // (the main loop's exit, as the game's reload 0x4796b0 asks it)
            w32(NEXT_LEVEL(), g_req.level);
            w32(LEVEL_EXIT(), 1);
        }
    }
    g_req.give.clear();
    g_req.equip = -1;
    g_req.retire.clear();
    g_req.level = -1;
    if (!game_code_here()) return;
    freeze_apply();
    if (g_move.on) hero_teleport(g_move.pos, &g_move.yaw);
    if (s.god_mode && r32(HEALTH) > 0) w32(HEALTH, r32(HEALTH_MAX));
    if (s.infinite_bolts) w32(BOLTS, BOLTS_MAX);
    if (s.infinite_ammo)
        for (int id = 0; id < ITEMS; ++id)
            if (item_owned(id) && ammo_max(id) > 0) w32(AMMO + static_cast<uint32_t>(id) * 4, ammo_max(id));
}

void dev_menu_draw(double update_ms, double frame_ms) {
    if (!g_menu || (!g_settings.open && !g_settings.show_stats && !profiler_overlay_wanted())) return;
#if defined(RAC3_HAVE_D3D12)
    if (g_imgui_vk && vk::backend() == vk::Backend::kD3D12) rac::d3d12::imgui_new_frame();
    else
#endif
    if (g_imgui_vk) ImGui_ImplVulkan_NewFrame();
    else ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
    if (g_settings.show_stats) {
        ImGui::SetNextWindowPos(ImVec2(8, 8));
        ImGui::SetNextWindowBgAlpha(0.5f);
        ImGui::Begin("stats", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs);
        ImGui::Text("%.1f fps  frame %.2f ms  update %.2f ms", frame_ms > 0 ? 1000.0 / frame_ms : 0.0, frame_ms, update_ms);
        if (game_code_here()) {
            const Vec3 p = rv(POS);
            ImGui::Text("Ratchet %.1f %.1f %.1f  state %d  level %d  mode %d", p.x, p.y, p.z, r32(HERO_STATE), r32(LEVEL), r32(MODE()));
            ImGui::Text("health %d/%d  bolts %d  sounds %d", r32(HEALTH), r32(HEALTH_MAX), r32(BOLTS), snd989_iop_active_sounds());
        }
        ImGui::End();
    }
    profiler_overlay();
    if (g_settings.open) {
        ImGui::SetNextWindowSize(ImVec2(780, 640), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowPos(ImVec2(40, 60), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowBgAlpha(0.85f);
        if (ImGui::Begin("Debug menu (R3 / F1)", &g_settings.open)) {
            static const char* force = std::getenv("RAC3_DEVMENU_SHOT");  // testing: a tab shown
            auto tab = [](const char* name) {
                const bool sel = force != nullptr && std::strcmp(force, name) == 0;
                return ImGui::BeginTabItem(name, nullptr, sel ? ImGuiTabItemFlags_SetSelected : 0);
            };
            if (ImGui::BeginTabBar("tabs", ImGuiTabBarFlags_FittingPolicyScroll)) {
                if (tab("Game")) { tab_game(); ImGui::EndTabItem(); }
                if (tab("Player")) { tab_player(); ImGui::EndTabItem(); }
                if (tab("Items")) { tab_items(); ImGui::EndTabItem(); }
                if (tab("Mobys")) { tab_mobys(); ImGui::EndTabItem(); }
                if (tab("Camera")) { tab_camera(); ImGui::EndTabItem(); }
                if (tab("Rendering")) { tab_rendering(); ImGui::EndTabItem(); }
                if (tab("Audio")) { tab_audio(); ImGui::EndTabItem(); }
                if (tab("Levels")) { tab_levels(); ImGui::EndTabItem(); }
                if (tab("Engine")) { tab_engine(); ImGui::EndTabItem(); }
                if (tab("Profiler")) { tab_profiler(); ImGui::EndTabItem(); }
                ImGui::EndTabBar();
            }
        }
        ImGui::End();
    }
    ImGui::Render();
    if (g_imgui_vk) vk::render_imgui(ImGui::GetDrawData());
    else ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

}  // namespace rac3::devtools
