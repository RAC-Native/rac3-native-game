#include <host/host_pad.h>
#include <host/menu_mouse.h>
#include <host/menu_exit.h>

#include <enhance/advanced.h>
#include <enhance/page_text.h>
#include <enhance/control_style.h>
#include <enhance/controls.h>
#include <game/level_map.h>
#include <game/lib/libpad.h>
#include <host/game_input.h>
#include <rac/control/menu.h>
#include <rac/crash/crash.h>
#include <rac/pad/dualsense.h>
#include <rac/pad/rumble.h>
#include <runtime/kernel/ee_memory.h>
#if __has_include(<rac/pad/choose.h>)  // (the engine's gamepad choice, rac-engine docs/pad-choose.md; older engines: the first pad)
#include <rac/pad/choose.h>
#define RAC3_PAD_CHOOSE 1
#else
#define RAC3_PAD_CHOOSE 0
#endif

#include <GLFW/glfw3.h>
#include <rac/input/check_glfw.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#if defined(__ANDROID__)
void android_pad_rumble(int slot, float low, float high);
#endif

namespace rac3::host {

namespace {

namespace hi = rac::host_input;

hi::Bindings g_bindings = game_input_start();  // (the engine's controls told of the game before anything asks for a default)
bool g_ready = false;
bool g_headless = false;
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

// The mouse (M21, rac1's orig_main.cpp host_input_poll): with mouse_look on and a mouse movement bound, a left click in the window
// captures the cursor (raw motion where the system has it: no pointer acceleration); that click is not the game's. Losing the
// focus, the debug menu taking the input, or mouse_look turned off lets it go. Its movement is gathered for the next game frame;
// the wheel's notches are presses (host_input.h WheelPulse).
bool g_cursor_captured = false;
bool g_capture_click_held = false;
bool g_cursor_free = false;
double g_cursor_x = 0.0, g_cursor_y = 0.0;
float g_mouse_dx = 0.0f, g_mouse_dy = 0.0f;
hi::WheelPulse g_wheel;
GLFWscrollfun g_prev_scroll = nullptr;  // (the callback before ours, chained)
#if defined(__ANDROID__)
int g_motor_slot = -1;
#endif
std::string g_pad_guid;                 // the gamepad read (its rumble: rumble.h), "" none
std::atomic<bool> g_pad_dualsense{false};  // it is a DualSense (the Adaptive Triggers row)

void scroll_callback(GLFWwindow* win, double x, double y) {
    if (menu_mouse::open()) menu_mouse::wheel(y);  // (a menu's: one row a notch)
    else if (!g_cursor_free) g_wheel.scroll(y);
    if (g_prev_scroll != nullptr) g_prev_scroll(win, x, y);
}

void cursor_capture(GLFWwindow* win, bool on) {
    if (on == g_cursor_captured) return;
    glfwSetInputMode(win, GLFW_CURSOR, on ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
    glfwGetCursorPos(win, &g_cursor_x, &g_cursor_y);
    g_cursor_captured = on;
    g_mouse_dx = g_mouse_dy = 0.0f;
}

// The extended menus' pointer (menu_mouse.h): while one is open the cursor is let go and shown; when it closes, taken
// back if it was captured before or the mouse was used there.
bool g_menu_was = false, g_menu_resume = false;

void mouse_poll(GLFWwindow* win, bool cursor_free, uint64_t frame) {
    g_cursor_free = cursor_free;
    bool mouse_bound = false;
    for (const auto& v : g_bindings.map)
        for (const auto& in : v) mouse_bound |= in.kind == hi::InputKind::kMouseAxis;
    const bool focused = glfwGetWindowAttrib(win, GLFW_FOCUSED) != 0;
    const bool menu = menu_mouse::poll(win, g_bindings.menu_mouse, cursor_free, frame);
    if (menu && !g_menu_was) g_menu_resume = g_cursor_captured;
    if (g_cursor_captured && (!focused || cursor_free || menu || !g_bindings.mouse_look)) cursor_capture(win, false);
    if (g_menu_was && !menu && !cursor_free && (g_menu_resume || menu_mouse::used()) && focused && g_bindings.mouse_look && mouse_bound) {
        cursor_capture(win, true);
        g_capture_click_held = glfwGetMouseButton(win, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
    }
    g_menu_was = menu;
    if (!g_cursor_captured && focused && !cursor_free && !menu && g_bindings.mouse_look && mouse_bound &&
        glfwGetMouseButton(win, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS) {
        cursor_capture(win, true);
        g_capture_click_held = true;
    }
    if (g_capture_click_held && glfwGetMouseButton(win, GLFW_MOUSE_BUTTON_LEFT) != GLFW_PRESS) g_capture_click_held = false;
    if (g_cursor_captured) {
        double x = 0.0, y = 0.0;
        glfwGetCursorPos(win, &x, &y);
        g_mouse_dx += static_cast<float>(x - g_cursor_x);
        g_mouse_dy += static_cast<float>(y - g_cursor_y);
        g_cursor_x = x;
        g_cursor_y = y;
    }
}

// What the window's keyboard, mouse and the chosen gamepads hold now (host_input.h's HostState). `raw`: the mouse's buttons as
// they are (a rebinding takes any click). Which gamepads: the engine's chooser (rac/pad/choose.h, the Controls page's
// Controller row): Auto, every pad that has been used, the last pressed leading (its rumble, its labels); or the one pad
// chosen. Before it (an engine without the chooser) the first mapped gamepad GLFW lists, the others ignored: with an Xbox pad
// left on beside a DualSense only one of the two played (Daino, 2026-12-15).
#if RAC3_PAD_CHOOSE
rac::pad::Chooser g_chooser;
uint32_t g_chooser_saved = 0;  // (the chooser's revision written to pads.txt)
std::string pads_path() { return (std::filesystem::path(hi::controls_path()).parent_path() / "pads.txt").string(); }
#endif
hi::HostState host_state(GLFWwindow* win, bool raw) {
    hi::HostState st;
    const bool focused = glfwGetWindowAttrib(win, GLFW_FOCUSED) != 0;
    if (focused)
        for (int k = GLFW_KEY_SPACE; k <= GLFW_KEY_LAST; ++k) st.keys[k] = glfwGetKey(win, k) == GLFW_PRESS;
    if (focused && !g_cursor_free) {  // (the debug menu's clicks are not the game's)
        for (int m = 0; m < static_cast<int>(st.mouse_buttons.size()); ++m) st.mouse_buttons[m] = glfwGetMouseButton(win, m) == GLFW_PRESS;
        // (the click that captured the cursor is not the game's; nor a left click while the cursor is not captured)
        if (!raw && (g_capture_click_held || (g_bindings.mouse_look && !g_cursor_captured))) st.mouse_buttons[GLFW_MOUSE_BUTTON_LEFT] = false;
        if (!raw && menu_mouse::open())  // (a full-screen menu's clicks are the pointer's)
            for (auto& b : st.mouse_buttons) b = false;
    }
    st.mouse_dx = g_mouse_dx;
    st.mouse_dy = g_mouse_dy;
    g_mouse_dx = g_mouse_dy = 0.0f;
    g_wheel.frame(st);  // (a notch's press, or its release)
    GLFWgamepadstate s;
    g_pad_guid.clear();
#if defined(__ANDROID__)
    g_motor_slot = -1;
#endif
#if RAC3_PAD_CHOOSE
    std::vector<rac::pad::Present> present;
    for (int j = GLFW_JOYSTICK_1; j <= GLFW_JOYSTICK_LAST; ++j) {
        joystick_check(j);  // (a pad connected while the game runs)
        if (!glfwJoystickIsGamepad(j) || !glfwGetGamepadState(j, &s)) continue;
        rac::pad::Present p;
        p.handle = j;
        if (const char* g = glfwGetJoystickGUID(j)) p.guid = g;
        if (const char* n = glfwGetGamepadName(j)) p.name = n;
        for (int b = 0; b < rac::pad::kButtons; ++b) p.buttons[b] = s.buttons[b] == GLFW_PRESS;
        for (int a = 0; a < rac::pad::kAxes; ++a) p.axes[a] = s.axes[a];
        present.push_back(std::move(p));
    }
    g_chooser.update(present);
    st.pad_present = !g_chooser.pads(1).empty() || !present.empty();
    for (const int h : g_chooser.pads(1))
        for (const rac::pad::Present& p : present)
            if (p.handle == h) hi::merge_pad(st, p.buttons, p.axes);
    for (const rac::pad::Present& p : present)
        if (p.handle == g_chooser.lead(1)) {
            g_style = hi::pad_style(p.name);
            g_pad_guid = p.guid;
#if defined(__ANDROID__)
            g_motor_slot = p.handle;
#endif
        }
#else
    for (int j = GLFW_JOYSTICK_1; j <= GLFW_JOYSTICK_LAST; ++j) {
        joystick_check(j);  // (a pad connected while the game runs)
        if (!glfwJoystickIsGamepad(j) || !glfwGetGamepadState(j, &s)) continue;
        st.pad_present = true;
        if (const char* n = glfwGetGamepadName(j)) g_style = hi::pad_style(n);
        if (const char* g = glfwGetJoystickGUID(j)) g_pad_guid = g;
#if defined(__ANDROID__)
        g_motor_slot = j;
#endif
        for (int b = 0; b < static_cast<int>(st.pad_buttons.size()); ++b) st.pad_buttons[b] = s.buttons[b] == GLFW_PRESS;
        for (int a = 0; a < static_cast<int>(st.pad_axes.size()); ++a) st.pad_axes[a] = s.axes[a];
        break;
    }
#endif
    return st;
}

// (testing) RAC3_HOST_INPUT: the host's devices scripted in a headless run, through the same bindings, mouse and wheel handling as a
// window's: "<from>[-<to>]:<input>[+<input>..],..", each input held from host frame `from` to `to` (`to` = `from` when left out):
// key:<name>, mouse:left / right / ..., pad:<SDL name> / pad:+<axis> (a gamepad present), as controls.txt names them;
// mouse:wheelup / wheeldown a notch at `from`; move:<dx>/<dy> the mouse moved that many pixels each frame (the cursor taken as
// captured: counted only with mouse_look on, as a window's click would capture it). The bindings of a headless run: the defaults,
// then RAC3_CONTROLS_TEXT (controls.txt's lines, ';' between them; the vibration's strength too). RAC3_HOST_INPUT_LOG=1 prints
// the pad made and the game's pad record (*(0x1d52fc): +0x1a0 the buttons held, +0x100..+0x10c the sticks: right x, y, left x, y)
// when they change.
struct SimStep {
    uint64_t from = 0, to = 0;
    std::vector<hi::HostInput> held;
    float dx = 0.0f, dy = 0.0f;
};
std::vector<SimStep> g_sim;
bool g_sim_on = false;
bool g_input_log = false;

void sim_read() {
    if (const char* t = std::getenv("RAC3_CONTROLS_TEXT")) {
        std::string text(t);
        std::replace(text.begin(), text.end(), ';', '\n');
        std::vector<std::string> warnings;
        g_bindings = hi::bindings_from_text(text, &warnings);
        for (const std::string& w : warnings) std::fprintf(stderr, "[hostin] RAC3_CONTROLS_TEXT: %s\n", w.c_str());
    }
    const char* e = std::getenv("RAC3_HOST_INPUT");
    if (e == nullptr) return;
    g_sim_on = true;
    const std::string all(e);
    size_t i = 0;
    while (i < all.size()) {
        size_t j = all.find(',', i);
        if (j == std::string::npos) j = all.size();
        const std::string item = all.substr(i, j - i);
        i = j + 1;
        const size_t colon = item.find(':');
        if (colon == std::string::npos) continue;
        SimStep st;
        char* q = nullptr;
        st.from = std::strtoull(item.c_str(), &q, 10);
        st.to = *q == '-' ? std::strtoull(q + 1, nullptr, 10) : st.from;
        const std::string ins = item.substr(colon + 1);
        size_t k = 0;
        while (k < ins.size()) {
            size_t p = ins.find('+', k);
            if (p != std::string::npos && p > k && ins[p - 1] == ':') p = ins.find('+', p + 1);  // ("pad:+leftx": its sign)
            if (p == std::string::npos) p = ins.size();
            const std::string tok = ins.substr(k, p - k);
            k = p + 1;
            hi::HostInput in;
            if (tok.rfind("move:", 0) == 0) std::sscanf(tok.c_str() + 5, "%f/%f", &st.dx, &st.dy);
            else if (hi::input_from_string(tok, in)) st.held.push_back(in);
            else std::fprintf(stderr, "[hostin] RAC3_HOST_INPUT: no input '%s'\n", tok.c_str());
        }
        g_sim.push_back(st);
    }
    std::printf("[hostin] scripted host input: %zu steps, mouse_look %d, sensitivity %g, vibration %g\n", g_sim.size(),
                g_bindings.mouse_look ? 1 : 0, g_bindings.mouse_sensitivity, g_bindings.vibration);
}

hi::HostState sim_state(uint64_t frame) {
    hi::HostState st;
    for (const SimStep& s : g_sim) {
        if (frame == s.from)
            for (const hi::HostInput& in : s.held)
                if (in.kind == hi::InputKind::kMouseWheel) g_wheel.scroll(in.sign);
        if (frame < s.from || frame > s.to) continue;
        for (const hi::HostInput& in : s.held) {
            if (in.kind == hi::InputKind::kKey && in.code >= 0 && in.code < static_cast<int>(st.keys.size())) st.keys[in.code] = true;
            if (in.kind == hi::InputKind::kMouseButton && in.code >= 0 && in.code < 8) st.mouse_buttons[in.code] = true;
            if (in.kind == hi::InputKind::kPadButton && in.code >= 0 && in.code < 15) {
                st.pad_present = true;
                st.pad_buttons[in.code] = true;
            }
            if (in.kind == hi::InputKind::kPadAxis && in.code >= 0 && in.code < 6) {
                st.pad_present = true;
                st.pad_axes[in.code] = static_cast<float>(in.sign);
            }
        }
        if (g_bindings.mouse_look) {  // (the movement of a captured cursor)
            st.mouse_dx += s.dx;
            st.mouse_dy += s.dy;
        }
    }
    g_wheel.frame(st);
    return st;
}

// (testing) RAC3_HOST_INPUT_LOG: the pad made, and the game's pad record as its last frame built it, when they change
void input_log(uint64_t frame, const PadState& s, bool next, bool prev) {
    static PadState last;
    static bool nl = false, pl = false, first = true;
    if (first || s.buttons != last.buttons || s.lx != last.lx || s.ly != last.ly || s.rx != last.rx || s.ry != last.ry || next != nl || prev != pl)
        std::printf("[hostin] frame %llu: pad buttons %04x right %02x %02x left %02x %02x next %d prev %d\n",
                    static_cast<unsigned long long>(frame), s.buttons, s.rx, s.ry, s.lx, s.ly, next ? 1 : 0, prev ? 1 : 0);
    first = false;
    last = s;
    nl = next;
    pl = prev;
    const uint32_t rec = ee_read<uint32_t>(0x001d52fc);  // the game's first pad record
    if (rec == 0) return;
    static uint32_t held = 0;
    static float sticks[4] = {};
    float now[4];
    for (int i = 0; i < 4; ++i) now[i] = ee_read<float>(rec + 0x100 + 4 * static_cast<uint32_t>(i));
    const uint32_t h = ee_read<uint32_t>(rec + 0x1a0);
    if (h != held || std::memcmp(now, sticks, sizeof now) != 0)
        std::printf("[hostin] frame %llu: game pad held %04x right %.3f %.3f left %.3f %.3f\n", static_cast<unsigned long long>(frame), h,
                    now[0], now[1], now[2], now[3]);
    held = h;
    std::memcpy(sticks, now, sizeof now);
}

// The game's motors to the pad's (M21): RAC3's own vibration (its DualShock 2's small motor on / off and the big one's level, as the
// game sets them each frame with scePadSetActDirect: the game's own Vibration switch decides), scaled by the Controls page's
// Vibration (controls.txt `vibration_strength`): the big motor to the pad's low-frequency one, the small to its high-frequency one
// (a DualSense: the left and the right actuator). Stilled when the game has not set them for 150 ms (a load, the debug menu's
// pause, Pause on Focus Loss), as rac1's.
void vibration_frame(uint64_t frame) {
    using Clock = std::chrono::steady_clock;
    static uint64_t sets = 0;
    static Clock::time_point when{};
    static rac::rumble::Output last;
    const uint64_t n = pad_host_motor_sets();
    const Clock::time_point now = Clock::now();
    if (n != sets) {
        sets = n;
        when = now;
    }
    rac::rumble::Output out;
    if (n != 0 && (g_headless || now - when < std::chrono::milliseconds(150))) {  // (a headless run: not by the clock)
        const PadMotors m = pad_host_motors();
        out.low = g_bindings.vibration * static_cast<float>(m.big) / 255.0f;
        out.high = g_bindings.vibration * (m.small ? 1.0f : 0.0f);
        out.left = out.low;
        out.right = out.high;
    }
    // (Modern's Adaptive Triggers) the effects the game's last frames set; none while no game frame runs (a load, a pause of the host's)
    static uint64_t style_frames = 0;
    static Clock::time_point style_when{};
    uint32_t l2 = 0, r2 = 0;
    if (const uint64_t k = enhance::control_style_triggers(l2, r2); k != style_frames) {
        style_frames = k;
        style_when = now;
    }
    if ((l2 | r2) != 0 && (g_headless || now - style_when < std::chrono::milliseconds(150))) {
        auto effect = [](uint32_t v) {
            return rac::rumble::Trigger{static_cast<uint8_t>(v >> 24), static_cast<uint8_t>(v >> 16), static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v)};
        };
        out.dualsense = true;  // (the light bar stays the pad's own: health below 0)
        out.l2 = effect(l2);
        out.r2 = effect(r2);
    }
    static const bool vlog = std::getenv("RAC3_VIBRATION_LOG") != nullptr;  // (testing: the pad's rumble when it changes)
    if (vlog && (out.low != last.low || out.high != last.high))
        std::printf("[vibe] host frame %llu low %.3f high %.3f\n", static_cast<unsigned long long>(frame), out.low, out.high);
    static uint32_t last_l2 = 0, last_r2 = 0;
    if (vlog && (l2 != last_l2 || r2 != last_r2)) std::printf("[vibe] host frame %llu triggers l2 %08x r2 %08x\n", static_cast<unsigned long long>(frame), l2, r2);
    last_l2 = l2;
    last_r2 = r2;
    last = out;
    // (testing) RAC3_DUALSENSE_OUT in a headless run: a DualSense taken as connected, its output reports appended to that file
    static const bool fake_pad = g_headless && std::getenv("RAC3_DUALSENSE_OUT") != nullptr;
    g_pad_dualsense.store(fake_pad || (!g_pad_guid.empty() && rac::dualsense::is_dualsense(g_pad_guid)));
    if (fake_pad) rac::rumble::set("fake-dualsense", out);
#if defined(__ANDROID__)
    else if (g_ready) android_pad_rumble(g_motor_slot, out.low, out.high);
#else
    else if (g_ready) rac::rumble::set(g_pad_guid, out);
#endif
}

}  // namespace

void host_pad_mappings() { load_controller_db(); }

void host_pad_init(GLFWwindow* win, bool headless) {
    g_headless = headless;
    g_input_log = std::getenv("RAC3_HOST_INPUT_LOG") != nullptr;
    if (headless) {  // (a headless run is deterministic: no devices, no player's files; RAC3_HOST_INPUT scripts the devices)
        sim_read();
        return;
    }
    load_controller_db();
    g_bindings = hi::load_or_create(hi::controls_path());
#if RAC3_PAD_CHOOSE
    {  // the Controller row's choice (pads.txt beside controls.txt)
        std::ifstream f(pads_path());
        std::stringstream ss;
        if (f) ss << f.rdbuf();
        g_chooser.load(ss.str());
        g_chooser_saved = g_chooser.revision();
        const rac::pad::Choice c = g_chooser.choice(1);
        std::printf("[controls] controller: %s\n", c.kind == rac::pad::Choice::Kind::kPad ? (c.name + " (GUID " + c.guid + ")").c_str() : "auto");
    }
#endif
    for (int j = GLFW_JOYSTICK_1; j <= GLFW_JOYSTICK_LAST; ++j) joystick_check(j);
    if (glfwRawMouseMotionSupported()) glfwSetInputMode(win, GLFW_RAW_MOUSE_MOTION, GLFW_TRUE);
    std::printf("[controls] mouse: look %s, raw motion %s\n", g_bindings.mouse_look ? "on" : "off",
                glfwRawMouseMotionSupported() ? "on" : "not supported");
    g_prev_scroll = glfwSetScrollCallback(win, scroll_callback);
    g_ready = true;
}

void host_pad_shutdown() { rac::rumble::shutdown(); }

namespace {
bool g_local_next = false, g_local_prev = false;  // (host_pad_local: the last frame's, for the online record)
float g_local_look[2] = {};
}  // namespace

void host_pad_local(bool& next, bool& prev, float& look_x, float& look_y) {
    next = g_local_next;
    prev = g_local_prev;
    look_x = g_local_look[0];
    look_y = g_local_look[1];
}

void host_pad_frame(GLFWwindow* win, uint64_t frame, bool idle) {
    PadState s;
    bool next = false, prev = false;
    float look_x = 0.0f, look_y = 0.0f;
    // (M22) the Direct mouse when the game takes it this frame (player 0's follow camera turned in gameplay the frame before; asked
    // once a host frame): the right stick's mouse movement given to the camera as angles (src/enhance/controls.h)
    const bool game_direct = enhance::controls_mouse_direct();
    if (!g_ready) menu_mouse::poll(nullptr, g_bindings.menu_mouse, idle, frame);  // (no window: a test's pointer only, RAC3_MOUSE_SCRIPT)
    if (g_ready || g_sim_on) {
        std::lock_guard<std::mutex> lk(g_m);
        if (g_ready) mouse_poll(win, idle, frame);
        hi::HostState st = g_ready ? host_state(win, g_remap.active()) : sim_state(frame);
        if (g_remap.active()) {  // (the Controls page's rebinding: the game's pad idle until it ends and everything is let go)
            idle |= g_remap.frame(g_bindings, st);
            std::vector<int> swapped;
            if (g_remap.take_result(&swapped) == hi::Remapper::Result::kDone) g_dirty = true;
        }
#if RAC3_PAD_CHOOSE
        if (g_ready && g_chooser.revision() != g_chooser_saved) {
            g_chooser_saved = g_chooser.revision();
            std::ofstream f(pads_path());
            f << g_chooser.save();
            if (!f) std::fprintf(stderr, "[controls] could not write %s\n", pads_path().c_str());
        }
        if (g_chooser.listening() != 0) idle = true;  // ("press a button": that press is not the game's)
#endif
        if (g_dirty) {
            g_dirty = false;
            if (g_ready && !hi::save(g_bindings, hi::controls_path())) std::fprintf(stderr, "[controls] could not write %s\n", hi::controls_path().c_str());
        }
        if (!idle) {
            uint8_t p[6];
            const bool direct = game_direct && g_bindings.mouse_mode == hi::MouseMode::kDirect;
            // (the Modern aim is the game's own lock-strafe, turned by the stick: the mouse on that stick at the Aim Sensitivity)
            if (enhance::control_style_aiming()) st.mouse_dx *= g_bindings.aim_sensitivity, st.mouse_dy *= g_bindings.aim_sensitivity;
            const hi::PadOutput o = hi::compute(g_bindings, st, direct);
            hi::to_packet(o, p);
            s.buttons = static_cast<uint16_t>(~((p[0] << 8) | p[1]));
            // Enter and Escape normally share Start. Split them only
            // while answering, and swallow a held key on the way out.
            static bool captured = false;
            const bool ask = menu_mouse::question() || menu_exit.confirming();
            const bool cancel = st.keys[GLFW_KEY_ESCAPE];
            const bool accept = st.keys[GLFW_KEY_ENTER] || st.keys[GLFW_KEY_KP_ENTER];
            captured = (captured || ask) && (cancel || accept);
            if (captured) s.buttons &= ~0x800;
            if (ask) {
                if (cancel || accept) s.buttons |= cancel ? 0x10 : 0x40;
                if (st.keys[GLFW_KEY_LEFT] || st.keys[GLFW_KEY_UP]) s.buttons |= 0x8000;
                if (st.keys[GLFW_KEY_RIGHT] || st.keys[GLFW_KEY_DOWN]) s.buttons |= 0x2000;
            }
            s.rx = p[2];
            s.ry = p[3];
            s.lx = p[4];
            s.ly = p[5];
            next = o.next_item;
            prev = o.prev_item;
            look_x = o.look_x;
            look_y = o.look_y;
        }
    }
    // (testing) RAC3_PAD_SCRIPT's presses answer the HD menus' Yes / No too. The game reads the script's pad past menu_mouse::pad,
    // which turns the d-pad and cross into the original's answer, so a script could only cancel there (triangle). The script's own
    // d-pad and cross (what the game read last frame, less this pad's own share of it) go through it beside the host's.
    static const bool scripted = std::getenv("RAC3_PAD_SCRIPT") != nullptr;
    // A button the script already held as the question opened (the press that opened it) is left out until it is let go.
    static uint16_t last_host = 0, held_at_open = 0;
    static bool asked = false;
    if (scripted && !idle) {
        const bool ask = menu_mouse::question();
        const uint16_t from_script = static_cast<uint16_t>(pad_host_seen().buttons & ~last_host & 0xf040);
        if (ask && !asked) held_at_open = from_script;
        held_at_open &= from_script;
        asked = ask;
        if (ask) s.buttons = static_cast<uint16_t>(s.buttons | (from_script & ~held_at_open));
    }
    if (!idle) s.buttons = menu_mouse::pad(s.buttons);  // (the menus' pointer: its presses added)
    if (menu_exit.filter(s.buttons)) {
        std::fprintf(stderr, "[menu] Exit to Desktop chosen\n");
        rac::crash::closing();  // (an end asked for: a crash on the way out is none)
        glfwSetWindowShouldClose(win, GLFW_TRUE);
    }
    s.buttons = enhance::control_style_pad(s.buttons);  // (Modern: L2 the aim's, R2 the fire button while it is on)
    enhance::controls_host_items(next, prev);
    enhance::controls_host_triangle((s.buttons & 0x10) != 0);
    enhance::controls_host_look(look_x, look_y);
    g_local_next = next;
    g_local_prev = prev;
    g_local_look[0] = look_x;
    g_local_look[1] = look_y;
    if (g_input_log) input_log(frame, s, next, prev);
    last_host = s.buttons;
    pad_host_set(s);
    pad_host_frame(frame);
    vibration_frame(frame);
}

namespace {
// the Controls page's rows: the device, (2026-12-15) the controller, the control style's (kept in control_styles.txt), the remapping rows
// (host_input.h's 17: M21 adds the next / previous weapon), the look's inversion, (M21) the mouse's look and sensitivity, the gamepad's
// vibration, the device's defaults; (M22) the mouse's mode;
// (2026-12-21) the mouse in the menus
constexpr int kRowDevice = 0, kRowController = 1, kRowStyle = 2, kRowAimView = 3, kRowAimDistance = 4, kRowAimSide = 5, kRowAimHeight = 6,
              kRowTriggerFire = 7, kRowFixedCameras = 8, kRowAdaptive = 9, kRowFirstRemap = 10, kRowInvert = kRowFirstRemap + hi::kRemapRowCount, kRowMouseLook = kRowInvert + 1,
              kRowMouseMode = kRowMouseLook + 1, kRowMouseSens = kRowMouseMode + 1, kRowAimSens = kRowMouseSens + 1, kRowMenuMouse = kRowAimSens + 1, kRowVibration = kRowMenuMouse + 1, kRowReset = kRowVibration + 1;
constexpr int kControlsRows = kRowReset + 1;
// Mouse Sensitivity or Aim Sensitivity (g_m held)
float& mouse_row(int i) { return i == kRowAimSens ? g_bindings.aim_sensitivity : g_bindings.mouse_sensitivity; }
constexpr const char* kDirs[4] = {"Up", "Down", "Left", "Right"};

// the control style's rows (rac::control's, their order and values), all shown with Third Person too: they say what Modern does. Not its
// speed rows: the aim turns at the game's own Rotation Speed (its Camera page)
rac::control::Row style_row_of(int i) {
    using rac::control::Row;
    switch (i) {
    case kRowAimView: return Row::kAimView;
    case kRowAimDistance: return Row::kAimDistance;
    case kRowAimSide: return Row::kAimSide;
    case kRowAimHeight: return Row::kAimHeight;
    case kRowTriggerFire: return Row::kTriggerFire;
    case kRowFixedCameras: return Row::kFixedCameraAim;
    case kRowAdaptive: return Row::kAdaptiveTriggers;
    default: return Row::kStyle;
    }
}
// (English: the page's texts are put in the game's language where they are drawn, src/enhance/page_text.h)
void style_row(int i, std::string& name, std::string& value) {
    const rac::control::Settings& c = enhance::advanced().control;
    const rac::control::Row r = style_row_of(i);
    name = rac::control::row_name(r, rac::control::Lang::kEn);
    value = rac::control::row_value(r, c, rac::control::Lang::kEn);
    if (i == kRowAimSide && c.view == rac::control::AimView::kCentred) value = "0.00";
    // (the page's count of rows is the list's from its start on: a row always there, its value telling that the pad has none)
    if (i == kRowAdaptive && !g_pad_dualsense.load()) value = "DualSense only";
}
void style_step(int i, int dir) {
    enhance::Advanced a = enhance::advanced();
    if (i == kRowAimSide && a.control.view == rac::control::AimView::kCentred) return;
    if (i == kRowAdaptive && !g_pad_dualsense.load()) return;
    a.control = rac::control::step(style_row_of(i), a.control, dir == 0 ? 1 : dir, rac::control::GameRows{});
    enhance::advanced_set(a);
}
// the Controller row's value (g_m held): Auto and the pad it reads now, the pad chosen (not connected: said), or the wait for a press
std::string controller_value() {
#if RAC3_PAD_CHOOSE
    if (g_chooser.listening() != 0) return "Press a button";
    const rac::pad::Choice c = g_chooser.choice(1);
    if (c.kind == rac::pad::Choice::Kind::kPad)
        return g_chooser.present(c) ? g_chooser.label(c) : g_chooser.label(c) + " (" + gui_text("not connected") + ")";
    for (const rac::pad::Entry& e : g_chooser.list())
        if (e.handle == g_chooser.lead(1)) return "Auto (" + e.label + ")";
    return "Auto";
#else
    return "Auto";
#endif
}

void controls_row(int i, std::string& name, std::string& value) {
    if (i >= kRowStyle && i <= kRowAdaptive) {
        style_row(i, name, value);
        return;
    }
    std::lock_guard<std::mutex> lk(g_m);
    const bool pad = g_device == hi::Device::kPad;
    if (i == kRowDevice) {
        name = "Device";
        value = pad ? "Gamepad" : "Keyboard / Mouse";
    } else if (i == kRowController) {
        name = "Controller";
        value = controller_value();
    } else if (i >= kRowFirstRemap && i < kRowInvert) {
        const int r = i - kRowFirstRemap;
        name = hi::remap_row(r).name;
        if (g_remap.waiting() && g_remap.row() == r)
            value = hi::remap_row(r).count == 4 && !pad ? std::string("Press ") + kDirs[g_remap.step() & 3] : pad ? "Press a button" : "Press a key";
        else value = hi::row_label(g_bindings, r, g_device, g_style);
    } else if (i == kRowInvert) {
        name = "Invert Look (Y)";
        value = g_bindings.invert_look_y ? "On" : "Off";
    } else if (i == kRowMouseLook) {
        name = "Mouse Look";
        value = g_bindings.mouse_look ? "On" : "Off";
    } else if (i == kRowMouseMode) {  // (rac1's row: Direct, Stick)
        name = "Mouse Mode";
        value = g_bindings.mouse_mode == hi::MouseMode::kDirect ? "Direct" : "Stick";
    } else if (i == kRowMouseSens || i == kRowAimSens) {
        name = i == kRowMouseSens ? "Mouse Sensitivity" : "Aim Sensitivity";
        char b[16];
        std::snprintf(b, sizeof b, "%.2f", mouse_row(i));
        value = b;
    } else if (i == kRowMenuMouse) {
        name = "Mouse in Menus";
        value = g_bindings.menu_mouse ? "On" : "Off";
    } else if (i == kRowVibration) {
        name = "Vibration Strength";
        const int pct = static_cast<int>(std::lround(g_bindings.vibration * 100.0f));
        value = pct == 0 ? "Off" : std::to_string(pct) + "%";
    } else if (i == kRowReset) {
        name = pad ? "Gamepad Defaults" : "Keyboard / Mouse Defaults";
        value = "Cross";
    }
}

void controls_step(int i, int dir) {
    std::unique_lock<std::mutex> lk(g_m);
    if (g_remap.active()) return;
    if (i >= kRowStyle && i <= kRowAdaptive) {
        lk.unlock();
        style_step(i, dir);
        return;
    }
    if (i == kRowDevice) {
        g_device = g_device == hi::Device::kPad ? hi::Device::kKeyboardMouse : hi::Device::kPad;
    } else if (i == kRowController) {
#if RAC3_PAD_CHOOSE
        // left / right: Auto, each pad connected (the chosen one also while away); Cross: the next pad pressed
        if (!g_ready) return;
        if (dir == 0) g_chooser.listen(1);
        else g_chooser.set_choice(1, g_chooser.step(1, dir));
#endif
    } else if (i >= kRowFirstRemap && i < kRowInvert) {
        if (dir == 0 && g_ready) g_remap.begin(i - kRowFirstRemap, g_device);
    } else if (i == kRowInvert) {
        g_bindings.invert_look_y = !g_bindings.invert_look_y;
        g_dirty = true;
    } else if (i == kRowMouseLook) {
        g_bindings.mouse_look = !g_bindings.mouse_look;
        g_dirty = true;
    } else if (i == kRowMouseMode) {
        g_bindings.mouse_mode = g_bindings.mouse_mode == hi::MouseMode::kDirect ? hi::MouseMode::kStick : hi::MouseMode::kDirect;
        g_dirty = true;
    } else if (i == kRowMouseSens || i == kRowAimSens) {  // (rac1's: 0.25 to 4 by 0.25; Cross the next, round)
        const int v = static_cast<int>(std::lround(mouse_row(i) * 4.0f));
        const int n = dir == 0 ? (v >= 16 ? 1 : v + 1) : std::clamp(v + dir, 1, 16);
        mouse_row(i) = static_cast<float>(n) / 4.0f;
        g_dirty = true;
    } else if (i == kRowMenuMouse) {
        g_bindings.menu_mouse = !g_bindings.menu_mouse;
        g_dirty = true;
    } else if (i == kRowVibration) {  // (Off, 25 %, 50 %, 75 %, 100 %)
        const int v = ee_read<uint8_t>(0x1439fe) ? static_cast<int>(std::lround(g_bindings.vibration * 4.0f)) : 0;
        const int n = dir == 0 ? (v >= 4 ? 0 : v + 1) : std::clamp(v + dir, 0, 4);
        g_bindings.vibration = static_cast<float>(n) / 4.0f;
        ee_write<uint8_t>(0x1439fe, n != 0);
        g_dirty = true;
    } else if (i == kRowReset && dir == 0) {
        hi::reset_device(g_bindings, g_device);
        g_dirty = true;
    }
}

const GuiPage kControlsPage{"CONTROLS", kControlsRows, &controls_row, &controls_step, 3};
}  // namespace

const GuiPage& controls_page() { return kControlsPage; }

// orig: (none) The saved mode belongs to the game. Modern shares mode zero
// with Third Person, just as on the original camera screen. In the front end
// no save is loaded: the page chooses between those two, the others are each save's.
PauseList pause_controls(Section section, int action, int direction) {
    using namespace rac::control;
    constexpr uint32_t mode = 0x1439f4, hero = 0x1a71c4;
    const bool front = dispatch_front();
    const int language = ee_read<uint8_t>(0x143a07);
    const Lang lang = language >= 2 && language <= 5 ? static_cast<Lang>(language - 1) : Lang::kEn;
    const GameRows game{15, false, true, g_pad_dualsense.load()};
    constexpr Style tabs[] = {Style::kModern, Style::kThirdPerson, Style::kLockStrafe, Style::kFirstPerson};
    const int styles = front ? 2 : 4;
    Settings style;
    int tab = 0;
    auto read_style = [&] {
        style = enhance::advanced().control;
        const int camera = front ? 0 : ee_read<uint8_t>(mode);
        if (camera == 1) style.style = Style::kLockStrafe;
        else if (camera == 2) style.style = Style::kFirstPerson;
        else if (style.style != Style::kModern) style.style = Style::kThirdPerson;
        tab = static_cast<int>(std::find(std::begin(tabs), std::end(tabs), style.style) - tabs);
    };
    read_style();
    PauseList list;
    auto tr = enhance::page_text;
    auto style_name = [&] {
        if (style.style == Style::kModern) return tr("MODERN");
        if (style.style == Style::kLockStrafe) return tr("Lock-Strafe");
        return row_value(Row::kStyle, style, lang);
    };
    auto add = [&](int i, const char* hint, RowType type = RowType::Choice) {
        if (action == static_cast<int>(list.rows.size())) controls_step(i, direction);
        std::string name, value;
        controls_row(i, name, value);
        list.rows.push_back({tr(name), tr(value), tr(hint), type});
        if (type == RowType::Slider) {
            std::lock_guard<std::mutex> lk(g_m);
            list.rows.back().fraction = i == kRowVibration ? g_bindings.vibration : (mouse_row(i) - 0.25f) / 3.75f;
        }
    };
    auto option = [&](int i) {
        const Row row = style_row_of(i);
        if (!shown(row, style, game)) return;
        if (action == static_cast<int>(list.rows.size())) {
            controls_step(i, direction);
            read_style();
        }
        list.rows.push_back({tr(row_name(row, Lang::kEn)),
                             tr(row == Row::kAimView && style.view == AimView::kShoulder ? "SHOULDER" : row_value(row, style, Lang::kEn)),
                             row_help(row, lang),
                             row == Row::kTriggerFire || row == Row::kFixedCameraAim || row == Row::kAdaptiveTriggers
                                 ? RowType::Toggle : row == Row::kAimView ? RowType::Choice : RowType::Slider});
        if (row == Row::kAimDistance) list.rows.back().fraction = (style.aim_distance - 2.5f) / 3.5f;
        if (row == Row::kAimSide) list.rows.back().fraction = style.aim_side / 1.2f;
    };
    switch (section) {
    case Section::Controls: {
        auto link = [&](Section to, const char* name, const std::string& value, const char* hint) {
            list.rows.push_back({tr(name), tr(value), tr(hint), RowType::Choice, static_cast<int>(to)});
        };
        auto value_of = [](int i) {
            std::string name, value;
            controls_row(i, name, value);
            return value;
        };
        link(Section::Controller, "Controller", value_of(kRowController), "Choose the controller");
        link(Section::Style, "Style", style_name(), "Style and aim");
        if (!front) link(Section::Camera, "CAMERA", "", "Axes and rotation speed");
        link(Section::Buttons, "Buttons", value_of(kRowDevice), "Change the buttons");
        link(Section::Mouse, "Mouse", "", "Mouse settings");
        link(Section::Feedback, "Feedback", ee_read<uint8_t>(0x1439fe) ? value_of(kRowVibration) : tr("Off"), "Pad effects");
        break;
    }
    case Section::Controller:
        add(kRowController, "Cross, then press a button on the pad", RowType::Controller);
        list.guide = {tr("AUTO: every connected pad")};
        break;
    case Section::Style: {
        if (action == 0 && (front || ee_read<uint8_t>(hero) != 1)) {  // (Clank keeps the game's mode)
            const Style next = tabs[(tab + (direction < 0 ? styles - 1 : 1)) % styles];
            auto a = enhance::advanced();
            a.control.style = next == Style::kModern ? next : Style::kThirdPerson;
            enhance::advanced_set(a);
            // (a level: the page puts the mode in force, 0x510530, src/game/ovl/gui_pages.cpp)
            if (!front) ee_write<uint8_t>(mode, next == Style::kLockStrafe ? 1 : next == Style::kFirstPerson ? 2 : 0);
            read_style();
        }
        list.tab = tab;
        list.rows.push_back({tr("Camera mode"), style_name(), tab == 0 ? row_help(Row::kStyle, lang) : tr("Style and aim"), RowType::Tab});
        for (int i = kRowAimView; i <= kRowFixedCameras; ++i) option(i);
        if (!front) list.guide = {tr("Axes and rotation speed") + ":", "> " + tr("Controls / Camera")};
        break;
    }
    case Section::Buttons:
        add(kRowDevice, "Device to configure");
        for (int i = kRowFirstRemap; i < kRowInvert; ++i) add(i, "Press X to assign", RowType::Action);
        add(kRowReset, "Reset device", RowType::Reset);
        break;
    case Section::Mouse:
        add(kRowMouseLook, "Mouse settings", RowType::Toggle);
        add(kRowMouseMode, "Mouse input");
        add(kRowMouseSens, "Mouse speed", RowType::Slider);
        add(kRowAimSens, "Mouse speed while aiming in Modern", RowType::Slider);
        add(kRowInvert, "Vertical axis", RowType::Toggle);
        add(kRowMenuMouse, "Use the mouse in the menus", RowType::Toggle);
        break;
    case Section::Camera: {
        if (front) break;
        // The game's 0x49c368 and 0x49d6c8 update both the saved setting
        // and the live player-one copy. Each camera mode has its own axes.
        const unsigned m = std::min<unsigned>(ee_read<uint8_t>(mode), 2);
        for (int i = 0; i < 3; ++i) {
            const auto saved = 0x143964 + 0x10 * m + i * 0x30;
            const auto active = 0x143a10 + 0x20 * m + i * 0x60;
            int value = ee_read<uint32_t>(saved);
            if (action == i) {
                value = i == 2 ? std::clamp(value + 2 * direction, 0, 100) : int(!value);
                ee_write<uint32_t>(saved, value);
                ee_write<uint32_t>(active, value);
            }
            if (i == 2) {
                list.rows.push_back({tr("Rotation speed"), std::to_string(value) + "%", tr("Axes and rotation speed"), RowType::Slider});
                list.rows.back().fraction = value / 100.f;
            } else {
                list.rows.push_back({tr(i ? "Horizontal axis" : "Vertical axis"), tr(value ? "Inverted" : "Normal"),
                                     tr("Axes and rotation speed"), RowType::Choice});
            }
        }
        break;
    }
    case Section::Feedback:
        add(kRowVibration, "Pad effects", RowType::Slider);
        // Old saves may have the native motor gate off. One strength
        // control drives both settings, without changing a save on read.
        if (!ee_read<uint8_t>(0x1439fe)) {
            list.rows.front().fraction = 0;
            list.rows.front().value = tr("Off");
        }
        option(kRowAdaptive);
        if (list.rows.size() == 1) list.guide = {tr("Triggers") + ":", tr("Modern + DualSense")};
        break;
    default: break;
    }
    return list;
}

} // namespace rac3::host
