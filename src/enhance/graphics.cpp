// The Graphics settings (graphics.h): the preferences file, rac1-native-game's format (a key and its value per line). Host code.
#include <enhance/graphics.h>

#include <platform/platform.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>

namespace rac3::enhance {

namespace {
Graphics g_g;
std::mutex g_m;
std::atomic<uint32_t> g_serial{0};
bool g_enabled = false;  // (the preferences read and written: not in a headless run)
bool g_dirty = false;
std::vector<std::string> g_monitors;  // (the host's, at the start)

template <size_t N>
int nearest(const int (&list)[N], int v) {
    int best = 0;
    for (size_t i = 1; i < N; ++i)
        if (std::abs(list[i] - v) < std::abs(list[best] - v)) best = static_cast<int>(i);
    return list[best];
}

// orig: (none) one key's value applied (the preferences file's and RAC3_GRAPHICS's); false: not a key of ours
bool apply_key(Graphics& g, const char* key, const char* val) {
    int a = 0, b = 0;
    if (std::strcmp(key, "monitor") == 0) {  // (the name, the rest of the line: rac1's key; empty the primary)
        g.monitor = val;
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
    else if (std::strcmp(key, "vsync") == 0) g.vsync = a != 0;
    else if (std::strcmp(key, "fps_cap") == 0) g.fps_cap = nearest(kCaps, a);
    else if (std::strcmp(key, "render_scale") == 0) g.render_scale = nearest(kScales, a);
    else if (std::strcmp(key, "aspect") == 0 && a >= 0 && a < 3) g.aspect = a;
    else if (std::strcmp(key, "fit") == 0) g.stretch = a != 0;
    else if (std::strcmp(key, "hud") == 0 && a >= 0 && a < 5) g.hud = a;
    else if (std::strcmp(key, "fov") == 0) g.fov = nearest(kFovs, a);
    else if (std::strcmp(key, "lod") == 0 && a >= 0 && a < 5) g.lod = kLods[a];
    else if (std::strcmp(key, "texture_detail") == 0) g.texture_full = a == 0;  // (rac1's: 0 full, 1 original)
    else if (std::strcmp(key, "lighting") == 0 && a >= 0 && a < 4) g.lighting = a;  // (rac1's: 0 Original, 1..3 Low..High)
    else if (std::strcmp(key, "shadow_strength") == 0) g.shadow_strength = nearest(kShadowStrengths, a);
    else if (std::strcmp(key, "shadow_distance") == 0 && a >= 0 && a < 4) g.shadow_distance = a;
    else if (std::strcmp(key, "dynamic_shadows") == 0) g.dynamic_shadows = a != 0;
    else if (std::strcmp(key, "secondary_lights") == 0 && a >= 0 && a < 3) g.secondary_lights = a;
    else if (std::strcmp(key, "ambient_occlusion") == 0 && a >= 0 && a < 3) g.ao = a;
    else if (std::strcmp(key, "ao_intensity") == 0) g.ao_intensity = nearest(kAoIntensities, a);
    else if (std::strcmp(key, "sun_rays_quality") == 0 && a >= 0 && a < 4) g.sun_rays = a;
    else if (std::strcmp(key, "ambient_particles") == 0 && a >= 0 && a < 3) g.ambient_particles = a;  // (rac1's: 0 Off, 1 Low, 2 High)
    else return false;
    return true;
}

// orig: (none) the preferences read; false when there are none
bool prefs_read(const std::filesystem::path& path, Graphics& g) {
    std::FILE* f = platform::open_file(path, "r");
    if (f == nullptr) return false;
    char line[512];
    while (std::fgets(line, sizeof line, f) != nullptr) {
        char key[64] = {};
        int used = 0;
        if (std::sscanf(line, "%63s %n", key, &used) < 1) continue;
        std::string v = line + used;
        while (!v.empty() && (v.back() == '\n' || v.back() == '\r' || v.back() == ' ')) v.pop_back();
        apply_key(g, key, v.c_str());  // (a key of a later version, or rac1's that RAC3 has not yet: ignored)
    }
    std::fclose(f);
    return true;
}

// orig: (none) the preferences written (rac1's keys and order, the rows RAC3 has)
void prefs_write(const Graphics& g) {
    const std::filesystem::path path = graphics_prefs_path();
    std::error_code ec;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
    std::FILE* f = platform::open_file(path, "w");
    if (f == nullptr) {
        std::fprintf(stderr, "[graphics] could not write %s\n", path.string().c_str());
        return;
    }
    const int lod_i = static_cast<int>(std::find(std::begin(kLods), std::end(kLods), g.lod) - std::begin(kLods));
    std::fprintf(f, "display %d\nwindow %d %d\nrender_scale %d\naspect %d\nfit %d\nlod %d\nfov %d\nvsync %d\nfps_cap %d\nlighting %d\ndynamic_shadows %d\n"
                    "secondary_lights %d\nshadow_distance %d\nambient_occlusion %d\ntexture_detail %d\nshadow_strength %d\nsun_rays_quality %d\nambient_particles %d\n"
                    "hud %d\nao_intensity %d\nmonitor %s\n",
                 g.fullscreen ? 1 : 0, g.win_w, g.win_h, g.render_scale, g.aspect, g.stretch ? 1 : 0, lod_i < 5 ? lod_i : 0, g.fov, g.vsync ? 1 : 0, g.fps_cap,
                 g.lighting, g.dynamic_shadows ? 1 : 0, g.secondary_lights, g.shadow_distance, g.ao, g.texture_full ? 0 : 1, g.shadow_strength, g.sun_rays, g.ambient_particles,
                 g.hud, g.ao_intensity, g.monitor.c_str());
    std::fclose(f);
}
}  // namespace

const Graphics& graphics() { return g_g; }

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

void graphics_set(const Graphics& g) {
    std::lock_guard<std::mutex> lk(g_m);
    if (g == g_g) return;
    g_g = g;
    g_dirty = true;
    g_serial.fetch_add(1, std::memory_order_release);
}

void graphics_frame() {
    std::lock_guard<std::mutex> lk(g_m);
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

float graphics_view_aspect(int win_w, int win_h) {
    constexpr float k43 = 4.0f / 3.0f;
    const Graphics& g = g_g;
    if (g.aspect == kAspect169) return 16.0f / 9.0f;
    if (g.aspect == kAspectFill && win_w > 0 && win_h > 0)
        return std::clamp(static_cast<float>(win_w) / static_cast<float>(win_h), k43, 32.0f / 9.0f);
    return k43;
}

}  // namespace rac3::enhance
