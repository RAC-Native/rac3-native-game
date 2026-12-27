// The Android window and the hardware/virtual pads belong to SDL. The host
// keeps its GLFW input ABI so the game and Vulkan renderer use desktop paths.
#include <volk.h>
#include <GLFW/glfw3.h>
#include <SDL3/SDL.h>
#include <rac/ui/sdl_touch.h>
#include <SDL3/SDL_vulkan.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <cstdlib>

struct GLFWwindow {
    SDL_Window* native;
    bool closed = false;
    int cursor = GLFW_CURSOR_NORMAL;
    GLFWscrollfun scroll = nullptr;
};
struct GLFWmonitor { GLFWvidmode video; };
static GLFWmonitor display{};
static GLFWmonitor* monitor = &display;
static GLFWwindow window{};
static bool headless = false;
static int api = GLFW_NO_API;
static SDL_Gamepad* pads[GLFW_JOYSTICK_LAST + 1]{};
static SDL_Gamepad* device(int id) { return id >= 0 && id <= GLFW_JOYSTICK_LAST ? pads[id] : nullptr; }

// Keep the SDL instance, not a pointer to a controller that may have left
// between polls. The virtual touch pad has no motors.
void android_pad_rumble(int slot, float low, float high) {
    static SDL_JoystickID last = 0;
    static Uint16 left = 0, right = 0;
    static Uint64 sent = 0;
    auto* pad = device(slot);
    const auto id = pad ? SDL_GetGamepadID(pad) : 0;
    if (last && last != id) {
        if (auto* old = SDL_GetGamepadFromID(last)) SDL_RumbleGamepad(old, 0, 0, 0);
        last = 0;
    }
    if (!pad || SDL_IsJoystickVirtual(id)) return;
    const auto l = static_cast<Uint16>(std::clamp(low, 0.f, 1.f) * 65535.f);
    const auto r = static_cast<Uint16>(std::clamp(high, 0.f, 1.f) * 65535.f);
    if (!last && !l && !r) return;
    const auto now = SDL_GetTicks();
    if (last == id && left == l && right == r && now - sent < 90) return;
    SDL_RumbleGamepad(pad, l, r, (l || r) ? 180 : 0);
    last = (l || r) ? id : 0;
    left = l;
    right = r;
    sent = now;
}

static void connect(SDL_JoystickID id) {
    for (auto* p : pads) if (p && SDL_GetGamepadID(p) == id) return;
    for (auto& p : pads) if (!p) { p = SDL_OpenGamepad(id); break; }
}

int glfwGetPlatform() { return GLFW_PLATFORM_NULL; }
int glfwInit() {
    // RAC3's test runner uses Vulkan offscreen with no Activity or surface.
    headless = std::getenv("RAC3_HEADLESS") != nullptr;
    if (headless) return GLFW_TRUE;
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) return GLFW_FALSE;
    const auto* mode = SDL_GetCurrentDisplayMode(SDL_GetPrimaryDisplay());
    if (!mode) return GLFW_FALSE;
    display.video = {mode->w, mode->h, 8, 8, 8, int(mode->refresh_rate + .5f)};
    int n = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&n);
    for (int i = 0; i < n; ++i) connect(ids[i]);
    SDL_free(ids);
    return GLFW_TRUE;
}
void glfwTerminate() {
    for (auto& p : pads) if (p) { SDL_CloseGamepad(p); p = nullptr; }
    if (!headless) SDL_Quit();
}
void glfwWindowHint(int hint, int value) { if (hint == GLFW_CLIENT_API) api = value; }
GLFWwindow* glfwCreateWindow(int w, int h, const char* title, GLFWmonitor*, GLFWwindow*) {
    if (api != GLFW_NO_API) return nullptr; // no desktop GL fallback
    if (headless) {
        display.video = {w, h, 8, 8, 8, 60};
        window = {};
        return &window;
    }
    window = {SDL_CreateWindow(title, w, h, SDL_WINDOW_VULKAN | SDL_WINDOW_FULLSCREEN)};
    return window.native ? &window : nullptr;
}
void glfwDestroyWindow(GLFWwindow* w) { if (w->native) SDL_DestroyWindow(w->native); w->native = nullptr; }
VkResult glfwCreateWindowSurface(VkInstance inst, GLFWwindow* w, const VkAllocationCallbacks* alloc, VkSurfaceKHR* out) {
    return SDL_Vulkan_CreateSurface(w->native, inst, alloc, out) ? VK_SUCCESS : VK_ERROR_SURFACE_LOST_KHR;
}
int glfwWindowShouldClose(GLFWwindow* w) { return w->closed; }
void glfwSetWindowShouldClose(GLFWwindow* w, int v) { w->closed = v; }
void glfwGetFramebufferSize(GLFWwindow* w, int* x, int* y) {
    if (headless) {
        if (x) *x = display.video.width;
        if (y) *y = display.video.height;
    } else SDL_GetWindowSizeInPixels(w->native, x, y);
}
void glfwGetWindowSize(GLFWwindow* w, int* x, int* y) { glfwGetFramebufferSize(w, x, y); }
int glfwGetWindowAttrib(GLFWwindow* w, int attr) {
    if (headless) return attr == GLFW_FOCUSED;
    auto flags = SDL_GetWindowFlags(w->native);
    if (attr == GLFW_FOCUSED) return !!(flags & SDL_WINDOW_INPUT_FOCUS);
    if (attr == GLFW_ICONIFIED) return !!(flags & SDL_WINDOW_MINIMIZED);
    return attr == GLFW_VISIBLE;
}
GLFWmonitor* glfwGetPrimaryMonitor() { return monitor; }
GLFWmonitor** glfwGetMonitors(int* count) { *count = 1; return &monitor; }
const char* glfwGetMonitorName(GLFWmonitor*) { return SDL_GetDisplayName(SDL_GetPrimaryDisplay()); }
const GLFWvidmode* glfwGetVideoMode(GLFWmonitor* m) { return &m->video; }
GLFWmonitor* glfwGetWindowMonitor(GLFWwindow*) { return monitor; }
void glfwGetWindowPos(GLFWwindow*, int* x, int* y) { if (x) *x = 0; if (y) *y = 0; }
void glfwGetMonitorPos(GLFWmonitor*, int* x, int* y) { glfwGetWindowPos(nullptr, x, y); }
void glfwSetWindowMonitor(GLFWwindow*, GLFWmonitor*, int, int, int, int, int) {}
double glfwGetTime() { return double(SDL_GetTicksNS()) / 1e9; }
static rac::ui::SdlTouch touch;
void glfwPollEvents() {
    if (headless) return;
    SDL_Event e;
    touch.begin_frame();
    while (SDL_PollEvent(&e)) {
        touch.event(e);
        if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) window.closed = true;
        if (e.type == SDL_EVENT_GAMEPAD_ADDED) connect(e.gdevice.which);
        if (e.type == SDL_EVENT_GAMEPAD_REMOVED)
            for (auto& p : pads) if (p && SDL_GetGamepadID(p) == e.gdevice.which) { SDL_CloseGamepad(p); p = nullptr; }
        if (e.type == SDL_EVENT_MOUSE_WHEEL && window.scroll) window.scroll(&window, e.wheel.x, e.wheel.y);
    }
}
void glfwWaitEventsTimeout(double t) { SDL_WaitEventTimeout(nullptr, int(t * 1000)); glfwPollEvents(); }
GLFWscrollfun glfwSetScrollCallback(GLFWwindow* w, GLFWscrollfun f) { auto old = w->scroll; w->scroll = f; return old; }
void glfwGetCursorPos(GLFWwindow*, double* x, double* y) {
    float a, b;
    const auto buttons = SDL_GetMouseState(&a, &b);
    touch.sample(buttons, a, b);
    if (x) *x = a;
    if (y) *y = b;
}
int glfwGetMouseButton(GLFWwindow*, int i) {
    if (i < 0 || i > GLFW_MOUSE_BUTTON_LAST) return 0;
    int button = i == 1 ? SDL_BUTTON_RIGHT : i == 2 ? SDL_BUTTON_MIDDLE : i + 1;
    float x, y;
    const auto buttons = SDL_GetMouseState(&x, &y);
    return !!(touch.sample(buttons, x, y) & SDL_BUTTON_MASK(button));
}
int glfwGetKey(GLFWwindow*, int key) {
    SDL_Scancode code = SDL_SCANCODE_UNKNOWN;
    if (key >= 32 && key <= 126) code = SDL_GetScancodeFromKey(SDL_tolower(key), nullptr);
    switch (key) {
        case GLFW_KEY_ENTER: code = SDL_SCANCODE_RETURN; break;
        case GLFW_KEY_ESCAPE: code = SDL_SCANCODE_ESCAPE; break;
        case GLFW_KEY_UP: code = SDL_SCANCODE_UP; break;
        case GLFW_KEY_DOWN: code = SDL_SCANCODE_DOWN; break;
        case GLFW_KEY_LEFT: code = SDL_SCANCODE_LEFT; break;
        case GLFW_KEY_RIGHT: code = SDL_SCANCODE_RIGHT; break;
        case GLFW_KEY_LEFT_SHIFT: code = SDL_SCANCODE_LSHIFT; break;
        case GLFW_KEY_LEFT_CONTROL: code = SDL_SCANCODE_LCTRL; break;
        case GLFW_KEY_TAB: code = SDL_SCANCODE_TAB; break;
    }
    return code != SDL_SCANCODE_UNKNOWN && SDL_GetKeyboardState(nullptr)[code];
}
int glfwGetInputMode(GLFWwindow* w, int mode) { return mode == GLFW_CURSOR ? w->cursor : 0; }
void glfwSetInputMode(GLFWwindow* w, int mode, int v) { if (mode == GLFW_CURSOR) w->cursor = v; }
int glfwRawMouseMotionSupported() { return 0; }
GLFWcursor* glfwCreateCursor(const GLFWimage*, int, int) { return nullptr; }
void glfwDestroyCursor(GLFWcursor*) {}
void glfwSetCursor(GLFWwindow*, GLFWcursor*) {}
int glfwJoystickPresent(int id) { return device(id) != nullptr; }
int glfwJoystickIsGamepad(int id) { return glfwJoystickPresent(id); }
const char* glfwGetGamepadName(int id) { return device(id) ? SDL_GetGamepadName(device(id)) : nullptr; }
const char* glfwGetJoystickName(int id) { return glfwGetGamepadName(id); }
const char* glfwGetJoystickGUID(int id) {
    static thread_local char guid[33];
    if (!device(id)) return nullptr;
    SDL_GUIDToString(SDL_GetGamepadGUIDForID(SDL_GetGamepadID(device(id))), guid, sizeof guid);
    return guid;
}
int glfwGetGamepadState(int id, GLFWgamepadstate* state) {
    if (!device(id)) return 0;
    constexpr int button[] = {0,1,2,3,9,10,4,6,5,7,8,11,14,12,13};
    for (int i = 0; i < 15; ++i) state->buttons[i] = SDL_GetGamepadButton(device(id), SDL_GamepadButton(button[i]));
    for (int i = 0; i < 6; ++i) {
        float a = SDL_GetGamepadAxis(device(id), SDL_GamepadAxis(i)) / 32767.f;
        state->axes[i] = i >= 4 ? 2 * a - 1 : std::max(-1.f, a);
    }
    return 1;
}
int glfwUpdateGamepadMappings(const char* mappings) {
    auto* stream = SDL_IOFromConstMem(mappings, std::strlen(mappings));
    return stream && SDL_AddGamepadMappingsFromIO(stream, true) >= 0;
}
// Unmapped joysticks and desktop GL contexts aren't exposed by this host.
const float* glfwGetJoystickAxes(int, int* n) { *n = 0; return nullptr; }
const unsigned char* glfwGetJoystickButtons(int, int* n) { *n = 0; return nullptr; }
const unsigned char* glfwGetJoystickHats(int, int* n) { *n = 0; return nullptr; }
void glfwMakeContextCurrent(GLFWwindow*) {}
GLFWglproc glfwGetProcAddress(const char*) { return nullptr; }
void glfwSwapBuffers(GLFWwindow*) {}
void glfwSwapInterval(int) {}
