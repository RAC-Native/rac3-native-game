// The Graphics settings (rac1-native-game's src/game/enhance/graphics.h, adapted; docs/settings.md): the PC version's picture and
// window settings, kept as the player's preferences (~/.config/rac3-native/graphics_options.txt, rac1's file and keys). Render side
// only: none of them changes the game's state. Not a port: host code, outside src/game/ (no regeneration).
//
// M7's first step: the basic rows (Display, Window Size, V-Sync, Frame Rate Cap, Render Resolution, Aspect Ratio, Fit to Screen,
// HUD, Field of View, Level of Detail, Texture Detail), set from the preferences file and the debug menu's Rendering tab; the
// in-game Graphics page (built from the game's own menu widgets, as rac1's) is a later step (docs/settings.md "The in-game pages").
// Every default is the original's picture ("Original") but the 3D's resolution, the window's.
#ifndef RAC3_ENHANCE_GRAPHICS_H
#define RAC3_ENHANCE_GRAPHICS_H

#include <cstdint>
#include <string>
#include <vector>

#include <rac/settings/graphics.h>

namespace rac3::enhance {

enum Aspect : int { kAspect43 = 0, kAspect169 = 1, kAspectFill = 2 };
enum Hud : int { kHud43 = 0, kHud169 = 1, kHud219 = 2, kHud329 = 3, kHudFit = 4 };

struct Graphics {
    // the window's (the machine's: preferences only)
    bool fullscreen = false;
    std::string monitor;  // (M17) the monitor chosen, by its name (GLFW's order is not stable); empty: the primary
    int win_w = 960, win_h = 720;  // the size in window mode
    bool win_known = false;  // (it is the player's: from the file or RAC3_WINDOW, or made for the first window; not kept)
    bool vsync = true;
    int fps_cap = 60;  // 30, 60, 120, 144, 240; 0 unlimited
    int game_speed = 100;  // Game Speed: percent, in play only (100 .. 50; src/host/game_speed.h)
    // the picture's
    int render_scale = 100;  // the 3D's resolution: 0 Original (the GS's, 512 x 448: the frame-sized render targets one pixel a GS pixel), else
                             // percent of the picture's on the window (50..200, steps of 25); the 2D always at the window's. x1.00 as
                             // in every game (the engine's docs/options-menu.md, "The resolution"); a headless run starts at Original
    int aspect = kAspect43;  // 4:3 Original, 16:9, Fill Screen (the window's shape, 4:3 .. 32:9)
    bool stretch = false;    // Fit to Screen: black bars (false) or stretched
    int hud = kHud43;
    int fov = 100;           // percent of the original's (75..150)
    int lod = 0;             // 0 Original, 25 Low, 50 Medium, 75 High, 100 Maximum
    bool hd_menus = true;  // Menus, HUD palette, type and prompts, independent of the 3D preset
    bool texture_full = false;  // Texture Detail: Full (the GPU's mip choice) or Original (PS2: the GS's), the default
    bool fxaa = false;          // Anti-Aliasing: FXAA over the 3D, before the effects and the 2D (src/render/mrp_fxaa.h)
    // (M18) Graphics: Original (the PS2's picture: every row below ignored, kept) or Enhanced (rac1's switch, key `graphics`). The rows
    // below are the preset High's by default (rac1's: what Enhanced first shows); none of them acts while Graphics is Original
    bool enhanced = false;
    // (M12) rac1's modern lighting (src/render/mrp_lighting.h, docs/lighting.md)
    int lighting = 2;           // Lighting (rac1's lighting_quality): 0 Low, 1 Medium, 2 High (the sun's cascaded shadows at 1024 / 2048 /
                                // 4096), 3 Original (M18: the game's own light, the sun off everywhere, the other rows on top)
    int shadow_strength = 70;   // percent of the key light a shadow hides (50..100, steps of 10)
    int shadow_distance = 3;    // how far the mobys cast into the sun's shadows: 0 Low (40), 1 Medium (80), 2 High (140), 3 Maximum
    bool dynamic_shadows = true;  // the point lights' cube shadows
    int secondary_lights = 2;   // 0 Off, 1 Game's (the game's dynamic point lights per pixel), 2 All (also the level's own point lights)
    int ao = 9;                 // Ambient Occlusion, rac1's values (kAoNames): 0 Off, 1 SSAO, 2 SSAO+, 3 HBAO, 4 GTAO, 5 GTAO 1/2,
                                // 6 SSAO 1/2, 7 SSAO+ 1/2, 8 HBAO 1/2, 9 MXAO, 10 MXAO 1/2 (M18: the modes after SSAO and SSAO 1/2)
    int ao_intensity = 75;      // (M17) AO Intensity: percent, 25..125 (75: the occlusion's weight in the picture before the row)
    int sun_rays = 1;           // 0 Off, 1 Low, 2 Medium, 3 High
    // (M14) rac1's ambient particles (src/render/mrp_particles.h, docs/particles.md)
    int ambient_particles = 2;  // 0 Off, 1 Low, 2 High
    bool surface_detail = false;  // Surface Detail (rac1's key): the surfaces' materials (src/render/mrp_materials.h, docs/materials.md); not in the presets
    bool pixel_light = false;     // Per-Pixel Lighting (rac1's key pixel_lighting): the sun and the lamps on the models' smooth normals (docs/lighting.md); not in the presets
    // (M23) the Renderer row (rac1's keys `renderer` opengl / vulkan / auto and `renderer_set`; docs/vulkan.md): read once, when the
    // host makes its window (a change takes effect at the next start). Never chosen (`renderer auto`, the default): Vulkan in a window
    // (OpenGL when it cannot start), OpenGL in a headless run; chosen by the player: `vulkan` 1 / 0, renderer_set
    bool vulkan = false;
    bool renderer_auto = true;
    bool renderer_set = false;
    // `renderer d3d12` (Windows): the Vulkan renderer's code on Direct3D 12, so `vulkan` is 1 too; never by auto (docs/vulkan.md)
    bool d3d12 = false;
    // the GPU row (rac1's keys `gpu`, its full name, and `gpu_uuid`; both empty: Automatic): the Vulkan device, read once as the Renderer
    // row is. A GPU not there at the start: the automatic choice (the engine's set_gpu_choice), this one kept
    std::string gpu, gpu_uuid;
    bool operator==(const Graphics&) const = default;
};

// (M23) Why the renderer running is OpenGL when Vulkan was asked for (rac1's RendererWhy: vk::InitFailure's kinds 1..6 in its order,
// then the safety net's markers, then RAC3_RENDERER's choice)
enum class RendererWhy { kNone, kNoShaders, kNoDriver, kNoVulkan13, kNoDevice, kMissing, kOther, kStartFailed, kDeviceLost, kEnv };
// The renderer the host runs, said once after making its window, and why it is not the one asked for
void graphics_set_renderer_running(bool vulkan, RendererWhy why, bool d3d12 = false);  // (d3d12: with `vulkan`, its code on Direct3D 12)
bool graphics_renderer_running_vulkan();
bool graphics_renderer_running_d3d12();
// The Renderer row's third value, DirectX 12: offered when the build has its shaders (Windows; the host says so before graphics_load).
// Not offered: `renderer d3d12` in a preferences file is Vulkan
void graphics_offer_d3d12(bool offered);
bool graphics_d3d12_offered();
RendererWhy graphics_renderer_why();
// The host's function called when the player chooses the Renderer row (the safety net's markers removed: the engine's rac/vk/vk_safety.h)
void graphics_set_renderer_chosen_hook(void (*fn)());

// The lists the rows step through (rac1's)
inline constexpr const auto& kScales = rac::settings::kRenderScales;  // (0, 50 .. 200: one list for every game)
inline constexpr int kFovs[] = {75, 80, 85, 90, 95, 100, 105, 110, 115, 120, 130, 140, 150};
inline constexpr int kLods[] = {0, 25, 50, 75, 100};
inline constexpr int kCaps[] = {30, 60, 120, 144, 240, 0};
inline constexpr int kSpeeds[] = {50, 60, 70, 80, 90, 100};  // (Game Speed)
inline constexpr int kShadowStrengths[] = {50, 60, 70, 80, 90, 100};
inline constexpr int kAoIntensities[] = {25, 50, 75, 100, 125};  // (rac1's AO_STRS)
inline constexpr int kAoModes = 11;  // (Ambient Occlusion's values, rac1's)
inline constexpr const char* kAoNames[kAoModes] = {"Off", "SSAO", "SSAO+", "HBAO", "GTAO", "GTAO 1/2", "SSAO 1/2", "SSAO+ 1/2", "HBAO 1/2", "MXAO", "MXAO 1/2"};

// (M18) The presets (rac1's: Low, Medium, High; Custom when the rows under the switch match none): they set every row under the switch
// (rac1's PRESET_ROWS that RAC3 has: Lighting, Shadow Strength, Shadow Distance, Dynamic Shadows, Secondary Lights, Ambient
// Occlusion, AO Intensity, Sun Rays, Ambient Particles), rac1's values. Not kept: the preset is what the rows match
inline constexpr int kPresets = 3;
inline constexpr int kPresetCustom = 3;
inline constexpr const char* kPresetNames[] = {"Low", "Medium", "High", "Custom"};

// The enhancements as they act now (M18): all off with Graphics Original, else the rows (Lighting Original: the modern lighting on with
// the sun off everywhere, so no sun's shadows, no point lights' shadows, no sun rays; rac1's "Lighting Original"). What the
// renderer reads (src/render/mrp_lighting.cpp, mrp_particles.cpp): the one gate, rac1's graphics_enhanced()
struct Enhancements {
    int lighting = 0;  // 0 the modern lighting off, 1 Low, 2 Medium, 3 High (the sun's maps)
    bool sun = false;  // the sun (off: Lighting Original)
    int shadow_strength = 70, shadow_distance = 3;
    bool dynamic_shadows = false;
    int secondary_lights = 0, ao = 0, ao_intensity = 75, sun_rays = 0, ambient_particles = 0;
    bool surface_detail = false, pixel_light = false;
};
struct Size {
    int w, h;
};
inline constexpr Size kSizes[] = {{640, 480},   {854, 480},   {800, 600},   {1024, 576},  {960, 720},   {1024, 768},  {1280, 720},  {1280, 960},
                                  {1366, 768},  {1600, 900},  {1600, 1200}, {1920, 1080}, {2560, 1080}, {2560, 1440}, {3440, 1440}, {3840, 2160}};
// the HUD's widths (Hud): 4:3 (0: the original), 16:9, 21:9 (64:27, an ultrawide 2560 x 1080's), 32:9, the view's whole width
inline constexpr float kHudAspects[] = {0.0f, 16.0f / 9.0f, 64.0f / 27.0f, 32.0f / 9.0f, 1.0e6f};

Enhancements graphics_enhancements(const Graphics& g);
inline Enhancements graphics_enhancements();
// (M18) The preset the rows under the switch match (0 Low, 1 Medium, 2 High, kPresetCustom none), and a preset's values set
int graphics_preset_of(const Graphics& g);
void graphics_preset_set(Graphics& g, int preset);

// The preferences read (once, at the start; nothing read or written while the enhancements are off - a headless run, which keeps
// every setting at its default), then RAC3_GRAPHICS (testing: "key value,key value": the preferences file's keys) applied
const Graphics& graphics();
void graphics_load(bool enhancements);
// A change (the debug menu): the settings replaced, the preferences written at the next graphics_frame; the serial bumped
void graphics_set(const Graphics& g);
uint32_t graphics_serial();
// Once a host frame: the preferences written when changed
void graphics_frame();
// A setting given as "key value" or "key=value" (the preferences file's keys) applied to `g`; false: not understood
bool graphics_apply(Graphics& g, const std::string& item);
// The preferences file's path ($RAC3_GRAPHICS_FILE, else the config directory's graphics_options.txt)
std::string graphics_prefs_path();
// (M17) The Monitor row's values: the monitors' names (the host's, at the start; none in a headless run)
void graphics_set_monitors(std::vector<std::string> names);
std::vector<std::string> graphics_monitors();
// The chosen monitor's index in that list, -1 the primary (none chosen, or not connected now: rac1's fallback)
int graphics_monitor_index(const Graphics& g);
// The GPU row's values after Automatic: the machine's Vulkan devices, asked of the host's function at the row's first use (none in a
// headless run) and kept; `label` the row's text (the engine's rac/vk/gpu_name.h)
struct Gpu {
    std::string name, uuid;
    std::string label;
};
void graphics_set_gpu_lister(std::vector<Gpu> (*fn)());
const std::vector<Gpu>& graphics_gpus();
// The chosen GPU's index in that list by its UUID, then by its name; -1 Automatic or not there now
int graphics_gpu_index(const Graphics& g);
// The view's shape for a window w x h: 4:3, 16:9, or the window's own (Fill Screen, 4:3 .. 32:9)
float graphics_view_aspect(int win_w, int win_h);
// The picture's box on the window as last drawn, in pixels (the display's, for the Render Resolution row; 0 x 0 before the first)
void graphics_set_picture_box(int w, int h);
void graphics_picture_box(int& w, int& h);

inline Enhancements graphics_enhancements() { return graphics_enhancements(graphics()); }

}  // namespace rac3::enhance

#endif
