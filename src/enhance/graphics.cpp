// The Graphics settings (graphics.h): the preferences file, rac1-native-game's format (a key and its value per line). Host code.
#include <enhance/graphics.h>

#include <platform/platform.h>
#include <rac/safe_start/kept_file.h>
#include <rac/vk/gpu_name.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>

namespace rac3::enhance {

namespace {
Graphics g_g;
std::mutex g_m;
std::atomic<uint32_t> g_serial{0};
bool g_enabled = false;  // (the preferences read and written: not in a headless run)
bool g_dirty = false;
bool g_rewrite = false;  // (M18: a file from before the switch, written again in the new form at the first frame, as rac1's)
std::vector<std::string> g_monitors;  // (the host's, at the start)
bool g_safe = false;                  // (graphics_set_safe_mode; g_kept: which rows the player changed since)
rac::safe_start::KeptFile g_kept;

template <size_t N>
int nearest(const int (&list)[N], int v) {
    int best = 0;
    for (size_t i = 1; i < N; ++i)
        if (std::abs(list[i] - v) < std::abs(list[best] - v)) best = static_cast<int>(i);
    return list[best];
}

bool g_d3d12_offered = false;  // (graphics_offer_d3d12)

// (M18) the keys of the switch seen in a preferences file, and the old Lighting key's value (read only without them)
struct Seen {
    bool graphics = false, quality = false;
    int old_lighting = -1;
};

// orig: (none) one key's value applied (the preferences file's and RAC3_GRAPHICS's); false: not a key of ours. `seen`: a file's
// reading (the old `lighting` key kept aside, rac1's "Before the switch"); none (RAC3_GRAPHICS): the old key applied at once
bool apply_key(Graphics& g, const char* key, const char* val, Seen* seen = nullptr) {
    int a = 0, b = 0;
    if (std::strcmp(key, "monitor") == 0) {  // (the name, the rest of the line: rac1's key; empty the primary)
        g.monitor = val;
        return true;
    }
    if (std::strcmp(key, "gpu") == 0) {  // (the name, the rest of the line, rac1's; its UUID the next key)
        g.gpu = val;
        g.gpu_uuid.clear();
        return true;
    }
    if (std::strcmp(key, "gpu_uuid") == 0) {
        g.gpu_uuid = val;
        return true;
    }
    if (std::strcmp(key, "renderer") == 0) {  // (M23: a name, rac1's: opengl / vulkan / auto)
        char name[32] = {};
        if (std::sscanf(val, "%31s", name) == 1) {
            g.d3d12 = std::strcmp(name, "d3d12") == 0 && graphics_d3d12_offered();
            g.vulkan = std::strcmp(name, "vulkan") == 0 || std::strcmp(name, "d3d12") == 0;
            g.renderer_auto = std::strcmp(name, "auto") == 0;
        }
        return true;
    }
    if (std::strcmp(key, "window") == 0) {
        if (std::sscanf(val, "%d %d", &a, &b) == 2 || std::sscanf(val, "%dx%d", &a, &b) == 2)
            if (a >= 320 && b >= 240 && a <= 16384 && b <= 16384) {
                g.win_w = a;
                g.win_h = b;
            }
        return true;
    }
    if (std::sscanf(val, "%d", &a) != 1) return false;
    if (std::strcmp(key, "display") == 0) g.fullscreen = a != 0;
    else if (std::strcmp(key, "renderer_set") == 0) g.renderer_set = a != 0;  // (M23)
    else if (std::strcmp(key, "vsync") == 0) g.vsync = a != 0;
    else if (std::strcmp(key, "fps_cap") == 0) g.fps_cap = nearest(kCaps, a);
    else if (std::strcmp(key, "game_speed") == 0) g.game_speed = nearest(kSpeeds, a);  // (rac1's and rac2's key: percent)
    else if (std::strcmp(key, "render_scale") == 0) g.render_scale = nearest(kScales, a);
    else if (std::strcmp(key, "aspect") == 0 && a >= 0 && a < 3) g.aspect = a;
    else if (std::strcmp(key, "fit") == 0) g.stretch = a != 0;
    else if (std::strcmp(key, "hud") == 0 && a >= 0 && a < 5) g.hud = a;
    else if (std::strcmp(key, "fov") == 0) g.fov = nearest(kFovs, a);
    else if (std::strcmp(key, "lod") == 0 && a >= 0 && a < 5) g.lod = kLods[a];
    else if (std::strcmp(key, "hd_menus") == 0) g.hd_menus = a != 0;
    else if (std::strcmp(key, "texture_detail") == 0) g.texture_full = a == 0;  // (rac1's: 0 full, 1 original)
    else if (std::strcmp(key, "world_renderer") == 0) g.native_world = a != 0;  // (a file without the key: Native)
    else if (std::strcmp(key, "fxaa") == 0) g.fxaa = a != 0;
    else if (std::strcmp(key, "lighting") == 0 && a >= 0 && a < 4) {  // (the key before the switch, rac1's: 0 Original, 1..3 Low..High)
        if (seen != nullptr) seen->old_lighting = a;
        else {
            g.enhanced = a != 0;
            if (a != 0) g.lighting = a - 1;
        }
    } else if (std::strcmp(key, "graphics") == 0) {  // (M18, rac1's: 0 Original, 1 Enhanced)
        g.enhanced = a != 0;
        if (seen != nullptr) seen->graphics = true;
    } else if (std::strcmp(key, "lighting_quality") == 0 && a >= 0 && a < 4) {  // (rac1's: 0 Low, 1 Medium, 2 High, 3 Original)
        g.lighting = a;
        if (seen != nullptr) seen->quality = true;
    }
    else if (std::strcmp(key, "shadow_strength") == 0) g.shadow_strength = nearest(kShadowStrengths, a);
    else if (std::strcmp(key, "shadow_distance") == 0 && a >= 0 && a < 4) g.shadow_distance = a;
    else if (std::strcmp(key, "dynamic_shadows") == 0) g.dynamic_shadows = a != 0;
    else if (std::strcmp(key, "secondary_lights") == 0 && a >= 0 && a < 3) g.secondary_lights = a;
    else if (std::strcmp(key, "ambient_occlusion") == 0 && a >= 0 && a < kAoModes) g.ao = a;  // (rac1's values; M18)
    else if (std::strcmp(key, "ao_intensity") == 0) g.ao_intensity = nearest(kAoIntensities, a);
    else if (std::strcmp(key, "sun_rays_quality") == 0 && a >= 0 && a < 4) g.sun_rays = a;
    else if (std::strcmp(key, "ambient_particles") == 0 && a >= 0 && a < 3) g.ambient_particles = a;  // (rac1's: 0 Off, 1 Low, 2 High)
    else if (std::strcmp(key, "surface_detail") == 0) g.surface_detail = a != 0;  // (rac1's 0 Off, 1 Low, 2 High: On)
    else if (std::strcmp(key, "pixel_lighting") == 0) g.pixel_light = a != 0;
    else return false;
    return true;
}

// orig: (none) the preferences read; false when there are none
bool prefs_read(const std::filesystem::path& path, Graphics& g) {
    std::FILE* f = platform::open_file(path, "r");
    if (f == nullptr) return false;
    Seen seen;
    char line[512];
    while (std::fgets(line, sizeof line, f) != nullptr) {
        char key[64] = {};
        int used = 0;
        if (std::sscanf(line, "%63s %n", key, &used) < 1) continue;
        std::string v = line + used;
        while (!v.empty() && (v.back() == '\n' || v.back() == '\r' || v.back() == ' ')) v.pop_back();
        apply_key(g, key, v.c_str(), &seen);  // (a key of a later version, or rac1's that RAC3 has not yet: ignored)
    }
    std::fclose(f);
    // (M18) a file from before the switch (rac1's "Before the switch: the preferences"): `lighting 0` Graphics Original, the Lighting
    // row at its default; 1..3 Graphics Enhanced, Lighting Low..High; every other row kept. RAC3's own files before M18 had Ambient
    // Occlusion 2 for SSAO 1/2 (rac1's 6)
    if (!seen.graphics) {
        if (seen.old_lighting >= 0) {
            g.enhanced = seen.old_lighting != 0;
            if (seen.old_lighting != 0 && !seen.quality) g.lighting = seen.old_lighting - 1;
        }
        if (g.ao == 2) g.ao = 6;
        g_rewrite = true;
    }
    // (M23) the Renderer row, rac1's: `vulkan` kept; `auto`, or a file whose row the player never chose (no `renderer_set`), auto
    if (!g.renderer_set && !g.vulkan) g.renderer_auto = true;
    if (g.renderer_auto) g.vulkan = g.d3d12 = false;
    return true;
}

// orig: (none) the preferences' text (rac1's keys and order, the rows RAC3 has; M18: `graphics` and `lighting_quality`, and the
// old `lighting` for the versions before the switch - 0 when Graphics or Lighting is Original, else the Lighting row + 1)
std::string prefs_text(const Graphics& g) {
    char text[2048];  // (the monitor's name, the one free text, comes from a line of 512)
    const int lod_i = static_cast<int>(std::find(std::begin(kLods), std::end(kLods), g.lod) - std::begin(kLods));
    std::snprintf(text, sizeof text, "display %d\nwindow %d %d\nrender_scale %d\naspect %d\nfit %d\nlod %d\nfov %d\nvsync %d\nfps_cap %d\nlighting %d\ndynamic_shadows %d\n"
                    "secondary_lights %d\nshadow_distance %d\nambient_occlusion %d\ntexture_detail %d\nshadow_strength %d\nsun_rays_quality %d\nambient_particles %d\n"
                    "hud %d\nao_intensity %d\nmonitor %s\ngraphics %d\nlighting_quality %d\nrenderer %s\nrenderer_set %d\n",
                 g.fullscreen ? 1 : 0, g.win_w, g.win_h, g.render_scale, g.aspect, g.stretch ? 1 : 0, lod_i < 5 ? lod_i : 0, g.fov, g.vsync ? 1 : 0, g.fps_cap,
                 (!g.enhanced || g.lighting == 3) ? 0 : g.lighting + 1, g.dynamic_shadows ? 1 : 0, g.secondary_lights, g.shadow_distance, g.ao, g.texture_full ? 0 : 1, g.shadow_strength, g.sun_rays, g.ambient_particles,
                 g.hud, g.ao_intensity, g.monitor.c_str(), g.enhanced ? 1 : 0, g.lighting, g.renderer_auto ? "auto" : g.d3d12 ? "d3d12" : g.vulkan ? "vulkan" : "opengl",
                 g.renderer_set ? 1 : 0);
    std::string all = text;
    if (g.game_speed != 100) all += "game_speed " + std::to_string(g.game_speed) + "\n";  // (written only when chosen, as the next)
    if (!g.hd_menus) all += "hd_menus 0\n";  // default files stay unchanged
    if (!g.gpu.empty()) all += "gpu " + g.gpu + "\n";
    if (!g.gpu_uuid.empty()) all += "gpu_uuid " + g.gpu_uuid + "\n";
    all += g.native_world ? "world_renderer 1\n" : "world_renderer 0\n";
    if (g.fxaa) all += "fxaa 1\n";
    if (g.surface_detail) all += "surface_detail 1\n";
    if (g.pixel_light) all += "pixel_lighting 1\n";
    return all;
}

// orig: (none) the preferences written
void prefs_write(const Graphics& g) {
    const std::filesystem::path path = graphics_prefs_path();
    std::string all = prefs_text(g);
    if (g_safe) {  // (safe mode: the player's file, with the rows changed in this run alone)
        std::string file;
        if (std::ifstream in(path, std::ios::binary); in) file.assign(std::istreambuf_iterator<char>(in), {});
        all = g_kept.merge(file, all);
        if (all == file) return;
    }
    std::error_code ec;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
    if (!platform::write_file_replace(path, all)) std::fprintf(stderr, "[graphics] could not write %s\n", path.string().c_str());
}
}  // namespace

const Graphics& graphics() { return g_g; }
void graphics_offer_d3d12(bool offered) { g_d3d12_offered = offered; }
bool graphics_d3d12_offered() { return g_d3d12_offered; }

bool graphics_apply(Graphics& g, const std::string& item) {
    const size_t sp = item.find_first_of(" =");
    if (sp == std::string::npos) return false;
    std::string v = item.substr(sp + 1);
    if (item.compare(0, sp, "window") == 0)
        for (char& c : v)
            if (c == 'x') c = ' ';
    return apply_key(g, item.substr(0, sp).c_str(), v.c_str());
}
uint32_t graphics_serial() { return g_serial.load(std::memory_order_acquire); }

std::string graphics_prefs_path() {
    if (const char* f = std::getenv("RAC3_GRAPHICS_FILE")) return f;
    if (const std::filesystem::path d = platform::config_dir(); !d.empty()) return (d / "graphics_options.txt").string();
    return "graphics_options.txt";
}

void graphics_load(bool enhancements) {
    std::lock_guard<std::mutex> lk(g_m);
    g_enabled = enhancements;
    if (enhancements) {
        if (prefs_read(graphics_prefs_path(), g_g)) std::printf("[graphics] preferences: %s\n", graphics_prefs_path().c_str());
    }
    // the player's environment variables over the file (RAC3_WINDOW, RAC3_FULLSCREEN, RAC3_VSYNC: their meaning before this module)
    if (const char* ws = std::getenv("RAC3_WINDOW")) apply_key(g_g, "window", ws);
    if (const char* e = std::getenv("RAC3_FULLSCREEN")) apply_key(g_g, "display", e);
    if (const char* e = std::getenv("RAC3_VSYNC")) apply_key(g_g, "vsync", e);
    // testing: RAC3_GRAPHICS="aspect 2,fov 120" (any of the file's keys), never written to the preferences
    if (const char* e = std::getenv("RAC3_GRAPHICS")) {
        std::string s = e;
        size_t p = 0;
        while (p <= s.size()) {
            const size_t q = std::min(s.find(',', p), s.size());
            const std::string item = s.substr(p, q - p);
            if (!item.empty() && !graphics_apply(g_g, item)) std::fprintf(stderr, "[graphics] RAC3_GRAPHICS: '%s' not understood\n", item.c_str());
            p = q + 1;
        }
    }
    g_serial.fetch_add(1, std::memory_order_release);
}

void graphics_set_safe_mode() {
    std::lock_guard<std::mutex> lk(g_m);
    if (g_safe) return;
    Graphics s;
    s.win_w = 640, s.win_h = 480;
    s.native_world = false;
    s.vulkan = g_g.vulkan, s.d3d12 = g_g.d3d12, s.renderer_auto = g_g.renderer_auto, s.renderer_set = g_g.renderer_set;
    s.gpu = g_g.gpu, s.gpu_uuid = g_g.gpu_uuid;
    g_g = s;
    g_safe = true;
    g_kept.begin(prefs_text(g_g));
    g_serial.fetch_add(1, std::memory_order_release);
}
bool graphics_safe_mode() { return g_safe; }

namespace {
bool g_run_known = false, g_run_vulkan = false, g_run_d3d12 = false;
RendererWhy g_run_why = RendererWhy::kNone;
}  // namespace

void graphics_set_renderer_running(bool vulkan, RendererWhy why, bool d3d12) {
    g_run_known = true;
    g_run_vulkan = vulkan;
    g_run_d3d12 = vulkan && d3d12;
    g_run_why = why;
}
bool graphics_renderer_running_vulkan() { return g_run_vulkan; }
bool graphics_renderer_running_d3d12() { return g_run_d3d12; }
RendererWhy graphics_renderer_why() { return g_run_why; }

void graphics_set(const Graphics& g) {
    std::lock_guard<std::mutex> lk(g_m);
    if (g == g_g) return;
    // (M23) the Renderer row chosen: auto no more, written as chosen
    const bool chosen = g.vulkan != g_g.vulkan || g.d3d12 != g_g.d3d12 || g.renderer_auto != g_g.renderer_auto;
    g_g = g;
    if (chosen) {
        g_g.renderer_auto = false;
        g_g.renderer_set = true;
    }
    g_dirty = true;
    g_serial.fetch_add(1, std::memory_order_release);
}

void graphics_frame() {
    std::lock_guard<std::mutex> lk(g_m);
    if (g_rewrite) g_dirty = true, g_rewrite = false;
    if (!g_dirty) return;
    g_dirty = false;
    if (g_enabled) prefs_write(g_g);
}

void graphics_set_monitors(std::vector<std::string> names) {
    std::lock_guard<std::mutex> lk(g_m);
    g_monitors = std::move(names);
}
std::vector<std::string> graphics_monitors() {
    std::lock_guard<std::mutex> lk(g_m);
    return g_monitors;
}
int graphics_monitor_index(const Graphics& g) {
    if (g.monitor.empty()) return -1;
    const std::vector<std::string> m = graphics_monitors();
    for (size_t i = 0; i < m.size(); ++i)
        if (m[i] == g.monitor) return static_cast<int>(i);
    return -1;
}

namespace {
constexpr size_t kGpuLabel = 18;  // (the row's value in characters, rac1's)
std::vector<Gpu> (*g_gpu_lister)() = nullptr;
}  // namespace

void graphics_set_gpu_lister(std::vector<Gpu> (*fn)()) { g_gpu_lister = fn; }
const std::vector<Gpu>& graphics_gpus() {
    static const std::vector<Gpu> list = [] {
        std::vector<Gpu> l;
        if (g_gpu_lister != nullptr) l = g_gpu_lister();
        std::vector<std::string> names;
        for (const Gpu& d : l) names.push_back(d.name);
        const std::vector<std::string> labels = rac::vk::gpu_labels(names, kGpuLabel);
        for (size_t i = 0; i < l.size(); ++i) l[i].label = labels[i];
        return l;
    }();
    return list;
}
int graphics_gpu_index(const Graphics& g) {
    const std::vector<Gpu>& l = graphics_gpus();
    if (!g.gpu_uuid.empty())
        for (size_t i = 0; i < l.size(); ++i)
            if (l[i].uuid == g.gpu_uuid) return static_cast<int>(i);
    if (!g.gpu.empty())
        for (size_t i = 0; i < l.size(); ++i)
            if (l[i].name == g.gpu) return static_cast<int>(i);
    return -1;
}

namespace {
// rac1's PRESETS, by the rows' values (rac1's table: light, strength, distance, dynamic, secondary, AO, AO intensity, rays,
// particles; its surface, grass and reflections RAC3 has not)
struct Preset {
    int lighting, shadow_strength, shadow_distance;
    bool dynamic_shadows;
    int secondary_lights, ao, ao_intensity, sun_rays, ambient_particles;
};
constexpr Preset kPresetRows[kPresets] = {
    {0, 70, 1, false, 1, 0, 75, 0, 1},  // Low: the maps at 1024, Shadow Distance Medium, Game's lights, no occlusion or rays, particles Low
    {1, 70, 2, false, 2, 5, 75, 1, 2},  // Medium: 2048, High, all the lights, GTAO 1/2, rays Low, particles High
    {2, 70, 3, true, 2, 9, 75, 1, 2},   // High: 4096, Maximum, dynamic shadows, all the lights, MXAO, rays Low, particles High
};
}  // namespace

int graphics_preset_of(const Graphics& g) {
    for (int p = 0; p < kPresets; ++p) {
        const Preset& r = kPresetRows[p];
        if (g.lighting == r.lighting && g.shadow_strength == r.shadow_strength && g.shadow_distance == r.shadow_distance &&
            g.dynamic_shadows == r.dynamic_shadows && g.secondary_lights == r.secondary_lights && g.ao == r.ao && g.ao_intensity == r.ao_intensity &&
            g.sun_rays == r.sun_rays && g.ambient_particles == r.ambient_particles)
            return p;
    }
    return kPresetCustom;
}

void graphics_preset_set(Graphics& g, int preset) {
    if (preset < 0 || preset >= kPresets) return;
    const Preset& r = kPresetRows[preset];
    g.lighting = r.lighting;
    g.shadow_strength = r.shadow_strength;
    g.shadow_distance = r.shadow_distance;
    g.dynamic_shadows = r.dynamic_shadows;
    g.secondary_lights = r.secondary_lights;
    g.ao = r.ao;
    g.ao_intensity = r.ao_intensity;
    g.sun_rays = r.sun_rays;
    g.ambient_particles = r.ambient_particles;
}

Enhancements graphics_enhancements(const Graphics& g) {
    Enhancements e;
    if (!g.enhanced) return e;  // (Graphics Original: the PS2's picture, every row ignored)
    const bool sun = g.lighting != 3;
    e.lighting = sun ? g.lighting + 1 : 1;
    e.sun = sun;
    e.shadow_strength = g.shadow_strength;
    e.shadow_distance = g.shadow_distance;
    e.dynamic_shadows = sun && g.dynamic_shadows;  // (Lighting Original: no point lights' shadows, no rays - they need the sun, rac1's)
    e.secondary_lights = g.secondary_lights;
    e.ao = g.ao;
    e.ao_intensity = g.ao_intensity;
    e.sun_rays = sun ? g.sun_rays : 0;
    e.ambient_particles = g.ambient_particles;
    e.surface_detail = sun && g.surface_detail;  // (Lighting Original: the surfaces as painted)
    e.pixel_light = sun && g.pixel_light;
    return e;
}

float graphics_view_aspect(int win_w, int win_h) {
    constexpr float k43 = 4.0f / 3.0f;
    const Graphics& g = g_g;
    if (g.aspect == kAspect169) return 16.0f / 9.0f;
    if (g.aspect == kAspectFill && win_w > 0 && win_h > 0)
        return std::clamp(static_cast<float>(win_w) / static_cast<float>(win_h), k43, 32.0f / 9.0f);
    return k43;
}

}  // namespace rac3::enhance
