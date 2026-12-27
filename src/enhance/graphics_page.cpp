// The in-game Graphics page (graphics_page.h): each row a list of values, the current one found in the settings.
#include <rac/settings/graphics.h>

#include <enhance/graphics_page.h>

#include <enhance/graphics.h>

#include <rac/vk/gpu_name.h>

#include <algorithm>
#include <cstdio>
#include <iterator>

namespace rac3::enhance {

namespace {
enum Row : int {
    kRenderer,  // (M23: rac1's, first on its Display page)
    kGpu,       // (rac1's, below it)
    kDisplay, kMonitor,
    kWindow, kAspect, kFit, kScale,  // (the resolution, how the picture fills it, the 3D's multiplier: in this order in every game, the engine's docs/options-menu.md)
    kVsync, kFpsCap, kHud, kFov, kLod, kTexture,
    kFxaa,      // (rac1's Anti-Aliasing, the last of the Display page's)
    kGraphics, kPreset,  // (M18: rac1's switch and preset; the rows after them are the switch's)
    kLighting, kShadowStrength, kShadowDistance, kDynShadows, kSecondary, kAo, kAoIntensity, kSunRays,  // (M12: rac1's lighting rows; M17 AO Intensity)
    kParticles,  // (M14: rac1's ambient particles)
    kSurface,    // (rac1's Surface Detail: the surfaces' materials)
    kPixel,      // (rac1's Per-Pixel Lighting: the models')
    kRows
};
constexpr const char* kNames[kRows] = {"Renderer", "GPU", "Display", "Monitor", "Window Size", "Aspect Ratio", "Fit to Screen", "Render Resolution",
                                       "V-Sync", "Frame Rate Cap", "HUD", "Field of View", "Level of Detail", "Texture Detail", "Anti-Aliasing",
                                       "Graphics", "Preset", "Lighting", "Shadow Strength", "Shadow Distance", "Dynamic Shadows", "Secondary Lights",
                                       "Ambient Occlusion", "AO Intensity", "Sun Rays", "Ambient Particles", "Surface Detail",
                                       "Per-Pixel Lighting"};
constexpr const char* kLightingNames[] = {"Low", "Medium", "High", "Original"};  // (M18: rac1's lighting_quality)
constexpr const char* kDistanceNames[] = {"Low", "Medium", "High", "Maximum"};
constexpr const char* kSecondaryNames[] = {"Off", "Game's", "All"};
constexpr const char* kRaysNames[] = {"Off", "Low", "Medium", "High"};
constexpr const char* kParticlesNames[] = {"Off", "Low", "High"};
constexpr const char* kLodNames[] = {"Original", "Low", "Medium", "High", "Maximum"};
constexpr const char* kHudNames[] = {"4:3 Original", "16:9", "21:9", "32:9", "Fit Screen"};

template <size_t N>
int index_of(const int (&list)[N], int v) {
    for (size_t i = 0; i < N; ++i)
        if (list[i] == v) return static_cast<int>(i);
    return 0;
}
int window_index(const Graphics& g) {
    for (size_t i = 0; i < std::size(kSizes); ++i)
        if (kSizes[i].w == g.win_w && kSizes[i].h == g.win_h) return static_cast<int>(i);
    return -1;  // (a size of the player's own, from the file or RAC3_WINDOW)
}
std::string scale_text(int pct) {
    char t[16];
    std::snprintf(t, sizeof t, "x%d.%02d", pct / 100, pct % 100);
    return t;
}

// the Renderer row's values: OpenGL, Vulkan, and DirectX 12 where the build has it; the one chosen, the one running
constexpr const char* kRendererNames[] = {"OpenGL", "Vulkan", "DirectX 12"};
int renderer_chosen(const Graphics& g) { return !g.vulkan ? 0 : g.d3d12 ? 2 : 1; }
int renderer_running() { return !graphics_renderer_running_vulkan() ? 0 : graphics_renderer_running_d3d12() ? 2 : 1; }

// row i's values' count and the current one's index
int count(int i) {
    switch (i) {
    case kRenderer: return graphics_d3d12_offered() ? 3 : 2;
    case kGpu: return 1 + static_cast<int>(graphics_gpus().size());  // (Automatic, then the devices)
    case kMonitor: return 1 + static_cast<int>(graphics_monitors().size());  // (Primary, then the monitors by name)
    case kWindow: return static_cast<int>(std::size(kSizes));
    case kFpsCap: return static_cast<int>(std::size(kCaps));
    case kScale: return static_cast<int>(std::size(kScales));
    case kAspect: return 3;
    case kHud: return static_cast<int>(std::size(kHudNames));
    case kFov: return static_cast<int>(std::size(kFovs));
    case kLod: return static_cast<int>(std::size(kLods));
    case kLighting: return 4;
    case kShadowStrength: return static_cast<int>(std::size(kShadowStrengths));
    case kShadowDistance: return 4;
    case kSecondary: return 3;
    case kAo: return kAoModes;
    case kPreset: return kPresets;  // (Custom is shown, never chosen)
    case kAoIntensity: return static_cast<int>(std::size(kAoIntensities));
    case kSunRays: return 4;
    case kParticles: return 3;
    default: return 2;
    }
}
int current(const Graphics& g, int i) {
    switch (i) {
    case kRenderer: return g.renderer_auto ? renderer_running() : renderer_chosen(g);
    case kGpu: return g.gpu.empty() && g.gpu_uuid.empty() ? 0 : graphics_gpu_index(g) >= 0 ? graphics_gpu_index(g) + 1 : -1;  // (-1: not there now)
    case kDisplay: return g.fullscreen ? 1 : 0;
    case kMonitor: return g.monitor.empty() ? 0 : graphics_monitor_index(g) + 1;  // (a monitor not connected now: -1 + 1, Primary's place)
    case kWindow: return window_index(g);
    case kVsync: return g.vsync ? 1 : 0;
    case kFpsCap: return index_of(kCaps, g.fps_cap);
    case kScale: return index_of(kScales, g.render_scale);
    case kAspect: return g.aspect;
    case kFit: return g.stretch ? 1 : 0;
    case kHud: return g.hud >= 0 && g.hud < 5 ? g.hud : 0;
    case kFov: return index_of(kFovs, g.fov);
    case kLod: return index_of(kLods, g.lod);
    case kTexture: return g.texture_full ? 1 : 0;
    case kFxaa: return g.fxaa ? 1 : 0;
    case kGraphics: return g.enhanced ? 1 : 0;
    case kPreset: return graphics_preset_of(g);
    case kLighting: return g.lighting;
    case kShadowStrength: return index_of(kShadowStrengths, g.shadow_strength);
    case kShadowDistance: return g.shadow_distance;
    case kDynShadows: return g.dynamic_shadows ? 1 : 0;
    case kSecondary: return g.secondary_lights;
    case kAo: return g.ao;
    case kAoIntensity: return index_of(kAoIntensities, g.ao_intensity);
    case kSunRays: return g.sun_rays;
    case kParticles: return g.ambient_particles;
    case kSurface: return g.surface_detail ? 1 : 0;
    case kPixel: return g.pixel_light ? 1 : 0;
    default: return 0;
    }
}
void set(Graphics& g, int i, int v) {
    switch (i) {
    case kRenderer:
        g.vulkan = v != 0;
        g.d3d12 = v == 2;
        g.renderer_auto = false;
        break;
    case kGpu: {
        const std::vector<Gpu>& l = graphics_gpus();
        const bool one = v > 0 && v <= static_cast<int>(l.size());
        g.gpu = one ? l[static_cast<size_t>(v - 1)].name : std::string();
        g.gpu_uuid = one ? l[static_cast<size_t>(v - 1)].uuid : std::string();
        break;
    }
    case kDisplay: g.fullscreen = v != 0; break;
    case kMonitor: {
        const std::vector<std::string> m = graphics_monitors();
        g.monitor = v > 0 && v <= static_cast<int>(m.size()) ? m[static_cast<size_t>(v - 1)] : std::string();
        break;
    }
    case kWindow: g.win_w = kSizes[v].w, g.win_h = kSizes[v].h; break;
    case kVsync: g.vsync = v != 0; break;
    case kFpsCap: g.fps_cap = kCaps[v]; break;
    case kScale: g.render_scale = kScales[v]; break;
    case kAspect: g.aspect = v; break;
    case kFit: g.stretch = v != 0; break;
    case kHud: g.hud = v; break;
    case kFov: g.fov = kFovs[v]; break;
    case kLod: g.lod = kLods[v]; break;
    case kTexture: g.texture_full = v != 0; break;
    case kFxaa: g.fxaa = v != 0; break;
    case kGraphics: g.enhanced = v != 0; break;
    case kPreset: graphics_preset_set(g, v); break;
    case kLighting: g.lighting = v; break;
    case kShadowStrength: g.shadow_strength = kShadowStrengths[v]; break;
    case kShadowDistance: g.shadow_distance = v; break;
    case kDynShadows: g.dynamic_shadows = v != 0; break;
    case kSecondary: g.secondary_lights = v; break;
    case kAo: g.ao = v; break;
    case kAoIntensity: g.ao_intensity = kAoIntensities[v]; break;
    case kSunRays: g.sun_rays = v; break;
    case kParticles: g.ambient_particles = v; break;
    case kSurface: g.surface_detail = v != 0; break;
    case kPixel: g.pixel_light = v != 0; break;
    default: break;
    }
}

// (M18) a row under the switch shown and stepped only with Graphics Enhanced (rac1's: hidden, kept); the sun's rows not stepped with
// Lighting Original (rac1's: greyed, kept)
bool hidden(const Graphics& g, int i) { return i > kPreset && !g.enhanced; }
// the GPU row is Vulkan's: not stepped with the Renderer row on OpenGL (rac1's: greyed, kept)
bool needs_vulkan(const Graphics& g, int i) { return i == kGpu && !g.vulkan && !g.renderer_auto; }
bool needs_sun(int i) { return i == kShadowStrength || i == kShadowDistance || i == kDynShadows || i == kSunRays || i == kSurface || i == kPixel; }

void step(int i, int dir) {
    if (i < 0 || i >= kRows) return;
    Graphics g = graphics();
    if (hidden(g, i) || (needs_sun(i) && g.lighting == 3) || needs_vulkan(g, i)) return;
    const int n = count(i), cur = current(g, i);
    int v = cur;
    if (i == kPreset && cur >= kPresets) v = dir < 0 ? kPresets - 1 : 0;  // (from Custom: the first forward, the last back, rac1's)
    else if (i == kPreset) v = dir < 0 ? (cur + kPresets - 1) % kPresets : (cur + 1) % kPresets;  // (the presets in turn)
    else if (cur < 0) v = dir < 0 ? n - 1 : 0;  // (a size or a GPU not in the list: the list's ends)
    else if (dir == 0) v = (cur + 1) % n;
    else v = std::max(0, std::min(n - 1, cur + dir));
    if (v == cur) return;
    set(g, i, v);
    graphics_set(g);
}

const GuiPage kPage{"GRAPHICS", kRows, &graphics_page_row, &step, 5};
}  // namespace

void graphics_page_row(int i, std::string& name, std::string& value) {
    if (i < 0 || i >= kRows) return;
    const Graphics& g = graphics();
    if (hidden(g, i)) {  // (Graphics Original: the rows under the switch hidden - the game's list keeps its length, made at the page's start)
        name.clear();
        value.clear();
        return;
    }
    name = kNames[i];
    char t[32];
    switch (i) {
    case kRenderer: {  // (M23, rac1's: the choice, and the renderer running beside it when another; auto: the one running)
        const int run = renderer_running(), chosen = g.renderer_auto ? run : renderer_chosen(g);
        value = kRendererNames[chosen];
        if (run != chosen) value += std::string(" (") + kRendererNames[run] + ")";
        break;
    }
    case kGpu: {  // (a GPU not there now: its name)
        const int k = graphics_gpu_index(g);
        if (g.gpu.empty() && g.gpu_uuid.empty()) value = "Automatic";
        else value = k >= 0 ? graphics_gpus()[static_cast<size_t>(k)].label : rac::vk::gpu_short_name(g.gpu);
        break;
    }
    case kDisplay: value = g.fullscreen ? "Fullscreen" : "Window"; break;
    case kMonitor: value = g.monitor.empty() ? "Primary" : g.monitor; break;
    case kWindow:
        std::snprintf(t, sizeof t, "%d x %d", g.win_w, g.win_h);
        value = t;
        break;
    case kVsync: value = g.vsync ? "On" : "Off"; break;
    case kFpsCap:
        std::snprintf(t, sizeof t, "%d", g.fps_cap);
        value = g.fps_cap == 0 ? "Unlimited" : t;
        break;
    case kScale: {  // ("x1.50 (2160x1620)": the pixels the 3D is drawn at; Original the GS's own, whatever the view's shape)
        rac::settings::Size box;
        graphics_picture_box(box.w, box.h);
        rac::settings::Size drawn = rac::settings::render_size(g.render_scale, box);
        if (g.render_scale == 0 && drawn.w > 0) drawn = {512, rac::settings::kOriginalLines};
        value = rac::settings::render_scale_text(g.render_scale, drawn);
        break;
    }
    case kAspect: value = g.aspect == kAspect169 ? "16:9" : g.aspect == kAspectFill ? "Fill Screen" : "4:3 Original"; break;
    case kFit: value = g.stretch ? "Stretch" : "Black Bars"; break;
    case kHud: value = kHudNames[g.hud >= 0 && g.hud < 5 ? g.hud : 0]; break;
    case kFov: value = scale_text(g.fov); break;
    case kLod: value = kLodNames[index_of(kLods, g.lod)]; break;
    case kTexture: value = g.texture_full ? "Full" : "Original"; break;
    case kFxaa: value = g.fxaa ? "FXAA" : "Off"; break;
    case kGraphics: value = g.enhanced ? "Enhanced" : "Original"; break;
    case kPreset: value = kPresetNames[std::clamp(graphics_preset_of(g), 0, kPresetCustom)]; break;
    case kLighting: value = kLightingNames[std::clamp(g.lighting, 0, 3)]; break;
    case kShadowStrength:
        std::snprintf(t, sizeof t, "%d %%", g.shadow_strength);
        value = t;
        break;
    case kShadowDistance: value = kDistanceNames[std::clamp(g.shadow_distance, 0, 3)]; break;
    case kDynShadows: value = g.dynamic_shadows ? "On" : "Off"; break;
    case kSecondary: value = kSecondaryNames[std::clamp(g.secondary_lights, 0, 2)]; break;
    case kAo: value = kAoNames[std::clamp(g.ao, 0, kAoModes - 1)]; break;
    case kAoIntensity:
        std::snprintf(t, sizeof t, "%d %%", g.ao_intensity);
        value = t;
        break;
    case kSunRays: value = kRaysNames[std::clamp(g.sun_rays, 0, 3)]; break;
    case kSurface: value = g.surface_detail ? "On" : "Off"; break;
    case kPixel: value = g.pixel_light ? "On" : "Off"; break;
    case kParticles: value = kParticlesNames[std::clamp(g.ambient_particles, 0, 2)]; break;
    default: break;
    }
    if (needs_sun(i) && g.lighting == 3) value = "No Sun";  // (Lighting Original: kept, not stepped; rac1 greys them)
    if (needs_vulkan(g, i)) value = "Not with OpenGL";
}

const GuiPage& graphics_page() { return kPage; }

}  // namespace rac3::enhance
