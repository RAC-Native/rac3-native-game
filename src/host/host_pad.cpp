#include <host/host_pad.h>

#include <game/lib/libpad.h>
#include <host/host_input.h>

#include <GLFW/glfw3.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>

namespace rac3::host {

namespace {

namespace hi = host_input;

hi::Bindings g_bindings = hi::default_bindings();
bool g_ready = false;
// the Controls page's (controls_page): guarded by g_m, the game's thread reading and stepping, the host's feeding the rebinding
std::mutex g_m;
hi::Remapper g_remap;
hi::Device g_device = hi::Device::kPad;
hi::PadStyle g_style = hi::PadStyle::kPlayStation;
bool g_dirty = false;

// The standard game controller database (SDL's gamecontrollerdb.txt format, which GLFW reads): the copy bundled in
// third_party/gamecontrollerdb, then the player's own additions (next to controls.txt), then SDL_GAMECONTROLLERCONFIG
// (what Steam sets for its configured pads). GLFW's built-in mappings stay under them.
void load_controller_db() {
    auto load_file = [](const std::filesystem::path& p) {
        std::ifstream f(p);
        if (!f) return;
        std::stringstream ss;
        ss << f.rdbuf();
        const bool ok = glfwUpdateGamepadMappings(ss.str().c_str()) == GLFW_TRUE;
        std::printf("[controls] controller database %s%s\n", p.string().c_str(), ok ? "" : " (not read)");
    };
    load_file("third_party/gamecontrollerdb/gamecontrollerdb.txt");
    const std::filesystem::path cfg = std::filesystem::path(hi::controls_path()).parent_path();
    if (!cfg.empty() && std::filesystem::exists(cfg / "gamecontrollerdb.txt")) load_file(cfg / "gamecontrollerdb.txt");
    if (const char* env = std::getenv("SDL_GAMECONTROLLERCONFIG"); env != nullptr && *env != 0) glfwUpdateGamepadMappings(env);
}

// A joystick no mapping covers, on Linux, with the layout every controller of the kernel's Xbox driver (xpad) has: 11
// buttons, 6 axes and a hat. One is given the Xbox layout as its mapping, under its own GUID; any other unmapped
// joystick stays unused. RAC3_PAD_FALLBACK=force gives the layout to such a pad even when it is mapped,
// RAC3_PAD_FALLBACK=0 turns the fallback off.
std::array<std::string, GLFW_JOYSTICK_LAST + 1> g_joystick_seen;  // the GUID each slot was looked at with ("" none)
void joystick_check(int j) {
    if (!glfwJoystickPresent(j)) {
        g_joystick_seen[j].clear();
        return;
    }
    const char* guid = glfwGetJoystickGUID(j);
    if (guid == nullptr || g_joystick_seen[j] == guid) return;
    g_joystick_seen[j] = guid;
    const char* mode = std::getenv("RAC3_PAD_FALLBACK");
    const bool force = mode != nullptr && std::strcmp(mode, "force") == 0, off = mode != nullptr && std::strcmp(mode, "0") == 0;
    int buttons = 0, axes = 0, hats = 0;
    glfwGetJoystickButtons(j, &buttons);
    glfwGetJoystickAxes(j, &axes);
    glfwGetJoystickHats(j, &hats);
    buttons -= 4 * hats;  // (GLFW lists each hat's four directions after the buttons too: GLFW_JOYSTICK_HAT_BUTTONS)
    std::string name = glfwGetJoystickName(j) != nullptr ? glfwGetJoystickName(j) : "unknown controller";
#if defined(__linux__)
    const bool xpad_layout = (buttons == 11 || buttons == 12) && axes == 6 && hats == 1;  // (12: the Series pads' Share button, last)
#else
    const bool xpad_layout = false;  // (Windows: XInput pads have GLFW's own mappings)
#endif
    if (!off && xpad_layout && (force || !glfwJoystickIsGamepad(j))) {
        std::replace(name.begin(), name.end(), ',', ' ');  // (the mapping's separator)
        const std::string mapping = std::string(guid) + "," + name +
            ",a:b0,b:b1,x:b2,y:b3,leftshoulder:b4,rightshoulder:b5,back:b6,start:b7,guide:b8,leftstick:b9,rightstick:b10,"
            "leftx:a0,lefty:a1,lefttrigger:a2,rightx:a3,righty:a4,righttrigger:a5,dpup:h0.1,dpright:h0.2,dpdown:h0.4,dpleft:h0.8,"
            "platform:Linux,";
        glfwUpdateGamepadMappings(mapping.c_str());
        std::printf("[controls] joystick %d: %s (GUID %s): given the Xbox layout\n", j, name.c_str(), guid);
    } else if (glfwJoystickIsGamepad(j)) {
        std::printf("[controls] joystick %d: %s as %s\n", j, name.c_str(), glfwGetGamepadName(j));
    } else {
        std::printf("[controls] joystick %d: %s (GUID %s, %d buttons, %d axes, %d hats): no mapping, not used\n", j, name.c_str(),
                    guid, buttons, axes, hats);
    }
    std::fflush(stdout);
}

// What the window's keyboard and first mapped gamepad hold now (host_input.h's HostState; the mouse is not read yet)
hi::HostState host_state(GLFWwindow* win) {
    hi::HostState st;
    if (glfwGetWindowAttrib(win, GLFW_FOCUSED) != 0)
        for (int k = GLFW_KEY_SPACE; k <= GLFW_KEY_LAST; ++k) st.keys[k] = glfwGetKey(win, k) == GLFW_PRESS;
    GLFWgamepadstate s;
    for (int j = GLFW_JOYSTICK_1; j <= GLFW_JOYSTICK_LAST; ++j) {
        joystick_check(j);  // (a pad connected while the game runs)
        if (!glfwJoystickIsGamepad(j) || !glfwGetGamepadState(j, &s)) continue;
        st.pad_present = true;
        if (const char* n = glfwGetGamepadName(j)) g_style = hi::pad_style(n);
        for (int b = 0; b < static_cast<int>(st.pad_buttons.size()); ++b) st.pad_buttons[b] = s.buttons[b] == GLFW_PRESS;
        for (int a = 0; a < static_cast<int>(st.pad_axes.size()); ++a) st.pad_axes[a] = s.axes[a];
        break;
    }
    return st;
}

}  // namespace

void host_pad_init(GLFWwindow*, bool headless) {
    if (headless) return;  // (a headless run is deterministic: no devices, no player's files)
    load_controller_db();
    g_bindings = hi::load_or_create(hi::controls_path());
    for (int j = GLFW_JOYSTICK_1; j <= GLFW_JOYSTICK_LAST; ++j) joystick_check(j);
    g_ready = true;
}

void host_pad_frame(GLFWwindow* win, uint64_t frame, bool idle) {
    PadState s;
    if (g_ready) {
        std::lock_guard<std::mutex> lk(g_m);
        const hi::HostState st = host_state(win);
        if (g_remap.active()) {  // (the Controls page's rebinding: the game's pad idle until it ends and everything is let go)
            idle |= g_remap.frame(g_bindings, st);
            std::vector<int> swapped;
            if (g_remap.take_result(&swapped) == hi::Remapper::Result::kDone) g_dirty = true;
        }
        if (g_dirty) {
            g_dirty = false;
            if (!hi::save(g_bindings, hi::controls_path())) std::fprintf(stderr, "[controls] could not write %s\n", hi::controls_path().c_str());
        }
        if (!idle) {
            uint8_t p[6];
            hi::to_packet(hi::compute(g_bindings, st), p);
            s.buttons = static_cast<uint16_t>(~((p[0] << 8) | p[1]));
            s.rx = p[2];
            s.ry = p[3];
            s.lx = p[4];
            s.ly = p[5];
        }
    }
    pad_host_set(s);
    pad_host_frame(frame);
}

namespace {
// the Controls page's rows: the device, the remapping rows (host_input.h's 15), the look's inversion, the device's defaults
constexpr int kRowDevice = 0, kRowFirstRemap = 1, kRowInvert = kRowFirstRemap + hi::kRemapRowCount, kRowReset = kRowInvert + 1;
constexpr int kControlsRows = kRowReset + 1;
constexpr const char* kDirs[4] = {"Up", "Down", "Left", "Right"};

void controls_row(int i, std::string& name, std::string& value) {
    std::lock_guard<std::mutex> lk(g_m);
    const bool pad = g_device == hi::Device::kPad;
    if (i == kRowDevice) {
        name = "Device";
        value = pad ? "Gamepad" : "Keyboard / Mouse";
    } else if (i >= kRowFirstRemap && i < kRowInvert) {
        const int r = i - kRowFirstRemap;
        name = hi::remap_row(r).name;
        if (g_remap.waiting() && g_remap.row() == r)
            value = hi::remap_row(r).count == 4 && !pad ? std::string("Press ") + kDirs[g_remap.step() & 3] : pad ? "Press a button" : "Press a key";
        else value = hi::row_label(g_bindings, r, g_device, g_style);
    } else if (i == kRowInvert) {
        name = "Invert Look (Y)";
        value = g_bindings.invert_look_y ? "On" : "Off";
    } else if (i == kRowReset) {
        name = pad ? "Gamepad Defaults" : "Keyboard / Mouse Defaults";
        value = "Cross";
    }
}

void controls_step(int i, int dir) {
    std::lock_guard<std::mutex> lk(g_m);
    if (g_remap.active()) return;
    if (i == kRowDevice) {
        g_device = g_device == hi::Device::kPad ? hi::Device::kKeyboardMouse : hi::Device::kPad;
    } else if (i >= kRowFirstRemap && i < kRowInvert) {
        if (dir == 0 && g_ready) g_remap.begin(i - kRowFirstRemap, g_device);
    } else if (i == kRowInvert) {
        g_bindings.invert_look_y = !g_bindings.invert_look_y;
        g_dirty = true;
    } else if (i == kRowReset && dir == 0) {
        hi::reset_device(g_bindings, g_device);
        g_dirty = true;
    }
}

const GuiPage kControlsPage{"CONTROLS", kControlsRows, &controls_row, &controls_step, 3};
}  // namespace

const GuiPage& controls_page() { return kControlsPage; }

}  // namespace rac3::host
