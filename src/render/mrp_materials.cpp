// The surface materials (mrp_materials.h; the engine's rac/look/material_table.h, light_glsl.h, material_glsl.h). Host code.
#include <render/mrp_materials.h>

#include <render/mrp_lighting.h>
#include <render/render_view.h>
#include <runtime/ee/ps2_fpu.h>

#include <rac/look/light_glsl.h>
#include <rac/look/look.h>
#include <rac/look/material_glsl.h>
#include <rac/look/material_table.h>

#include <glad/glad.h>
#ifndef GL_SHADER_STORAGE_BUFFER
#define GL_SHADER_STORAGE_BUFFER 0x90D2
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <vector>

namespace rac3::mrpw {

namespace {
struct Materials {
    bool on = false;
    uint32_t serial = 0;  // (the light file's, lighting_look_serial: the slots made again when it changes)
    int detail = -1;
    int pixel_light = -1;
    std::vector<std::vector<uint8_t>> slots;  // per texture table, per texture
    rac::look::SharedSlots shared;            // the lines' slots (lines that look the same share one), what the table is filled from
    rac::look::MatTable table;
    GLuint buf = 0;
    bool trying = false;     // (this frame: materials_try's line is the first of `list`: it has a slot however many lines there are)
    std::vector<rac::look::Surface> list;
} g;

// materials_try's, and the textures drawn with it: a bit each, set by whichever thread draws, taken at the next frame
struct Try {
    std::mutex m;
    bool on = false, flash = false;
    rac::look::Surface s;
    std::vector<rac::look::Surface> drawn;
} g_try;
constexpr int kSeenTables = 3 + 64, kSeenTex = 1024;
std::atomic<uint32_t> g_seen[kSeenTables][kSeenTex / 32];

// the texture table a line names: "tfrag", "tie", "shrub" the level's (the class is not looked at: RAC3's textures are the level's, not a
// class's); "moby" class 0 the level's mobys', class 1 + k armor file k's (the same file on every level: data/lights/classes.txt)
int table_of(const rac::look::Surface& s) {
    if (s.kind >= 0 && s.kind <= 2) return s.kind;
    if (s.kind == 3 && s.o_class >= 0 && s.o_class < 64) return 3 + s.o_class;
    return -1;
}

void make_slots(const std::vector<rac::look::Surface>& list, const rac::look::MatOptions& o) {
    g.slots.clear();
    g.shared = rac::look::share_slots(list);
    if (g.shared.dropped != 0 && !g.trying)
        std::printf("[materials] %zu lines not drawn: more than %d different looks on the level\n", g.shared.dropped, rac::look::kMatSlots);
    for (size_t n = 0; n < list.size(); ++n) {
        const size_t i = g.trying ? (n + 1) % list.size() : n;  // (the tried line after the level's: it wins)
        const rac::look::Surface& s = list[i];
        const int t = table_of(s);
        if (t < 0 || s.tex < 0 || s.tex > 0xffff || g.shared.slot[i] == 0 || !rac::look::surface_drawn(s, o)) continue;
        if (g.slots.size() <= static_cast<size_t>(t)) g.slots.resize(static_cast<size_t>(t) + 1);
        std::vector<uint8_t>& v = g.slots[static_cast<size_t>(t)];
        if (v.size() <= static_cast<size_t>(s.tex)) v.resize(static_cast<size_t>(s.tex) + 1, 0);
        v[static_cast<size_t>(s.tex)] = g.shared.slot[i];  // (the last line for a texture, as rac::look::surface_slot)
    }
}

// the frame's list with the tried line in it (g.list); false: none is tried
bool try_list(const std::vector<rac::look::Surface>& lines, uint32_t frame) {
    std::lock_guard<std::mutex> lock(g_try.m);
    g_try.drawn.clear();
    for (int t = 0; t < kSeenTables; ++t)
        for (int w = 0; w < kSeenTex / 32; ++w) {
            const uint32_t bits = g_seen[t][w].exchange(0, std::memory_order_relaxed);
            for (int b = 0; b < 32; ++b)
                if ((bits >> b & 1u) != 0) {
                    rac::look::Surface s;
                    s.kind = std::min(t, 3), s.o_class = std::max(t - 3, 0), s.tex = w * 32 + b;
                    g_try.drawn.push_back(s);
                }
        }
    if (!g_try.on) return false;
    rac::look::Surface s = g_try.s;
    if (g_try.flash) {
        s.type = rac::look::MAT_EMISSIVE;
        s.strength = frame / 20 % 2 == 0 ? 3.0f : 0.25f;
        s.threshold = 0.0f;
    }
    g.list.assign(1, s);
    g.list.insert(g.list.end(), lines.begin(), lines.end());
    return true;
}

// (testing, RAC3_MATERIALS_SHEET=<folder>) the levels' textures as numbered sheets, and how often the lit frames draw each: what a
// level's lines are chosen from (docs/materials.md)
const char* sheet_dir() {
    static const char* d = std::getenv("RAC3_MATERIALS_SHEET");
    return d != nullptr && d[0] != 0 ? d : nullptr;
}
struct Sheet {
    int level = -1;
    uint32_t frames = 0;
    std::vector<std::vector<std::atomic<uint32_t>>> drawn;  // per table, per texture: the batches drawn
} g_sheet;
const char* table_name(int t) {
    static const char* const names[4] = {"tfrag", "tie", "shrub", "moby"};
    return t < 4 ? names[t] : "armor";
}
void sheet_counts() {
    char name[64];
    std::snprintf(name, sizeof name, "level%02d_drawn.txt", g_sheet.level);
    FILE* f = std::fopen((std::filesystem::path(sheet_dir()) / name).string().c_str(), "w");
    if (f == nullptr) return;
    std::fprintf(f, "# level %d, %u lit frames: table class tex batches\n", g_sheet.level, g_sheet.frames);
    for (size_t t = 0; t < g_sheet.drawn.size(); ++t)
        for (size_t i = 0; i < g_sheet.drawn[t].size(); ++i)
            if (const uint32_t n = g_sheet.drawn[t][i].load(); n != 0)
                std::fprintf(f, "%s %d %zu %u\n", t < 3 ? table_name(static_cast<int>(t)) : "moby", std::max(static_cast<int>(t) - 3, 0), i, n);
    std::fclose(f);
}
}  // namespace

void materials_sheet(int level, const std::vector<std::vector<formats::Texture>>& tables) {
    if (sheet_dir() == nullptr) return;
    std::error_code ec;
    std::filesystem::create_directories(sheet_dir(), ec);
    g_sheet.level = level;
    g_sheet.frames = 0;
    g_sheet.drawn.clear();
    constexpr uint32_t kCols = 16, kCell = 128;
    for (size_t t = 0; t < tables.size(); ++t) {
        const std::vector<formats::Texture>& T = tables[t];
        g_sheet.drawn.emplace_back(T.size());
        if (T.empty()) continue;
        const uint32_t w = kCols * kCell, h = (static_cast<uint32_t>(T.size()) + kCols - 1) / kCols * kCell;
        std::vector<uint8_t> px(static_cast<size_t>(w) * h * 3, 0);
        for (size_t i = 0; i < T.size(); ++i) {
            const formats::Texture& x = T[i];
            if (x.width == 0 || x.height == 0 || x.mips.empty() || x.mips[0].size() < static_cast<size_t>(x.width) * x.height) continue;
            const uint32_t big = std::max<uint32_t>(x.width, x.height);
            for (uint32_t v = 0; v < kCell; ++v)
                for (uint32_t u = 0; u < kCell; ++u) {
                    const uint32_t sx = u * big / kCell, sy = v * big / kCell;
                    if (sx >= x.width || sy >= x.height) continue;
                    uint32_t c = x.mips[0][static_cast<size_t>(sy) * x.width + sx];
                    if (((c & 0x08) != 0) != ((c & 0x10) != 0)) c ^= 0x18u;  // (the palette's CSM1 order)
                    const uint32_t rgba = x.palette[c];
                    uint8_t* o = &px[((i / kCols * kCell + v) * static_cast<size_t>(w) + i % kCols * kCell + u) * 3];
                    for (uint32_t k = 0; k < 3; ++k) o[k] = static_cast<uint8_t>(rgba >> (8 * k));
                }
        }
        char name[64];
        if (t < 4) std::snprintf(name, sizeof name, "level%02d_%s.ppm", level, table_name(static_cast<int>(t)));
        else std::snprintf(name, sizeof name, "armor%02zu.ppm", t - 4);  // (the same on every level)
        if (FILE* f = std::fopen((std::filesystem::path(sheet_dir()) / name).string().c_str(), "wb")) {
            std::fprintf(f, "P6\n%u %u\n255\n", w, h);
            std::fwrite(px.data(), 1, px.size(), f);
            std::fclose(f);
        }
    }
    std::printf("[materials] level %d: %zu texture sheets in %s\n", level, tables.size(), sheet_dir());
}

void materials_try(const rac::look::Surface* s, bool flash) {
    std::lock_guard<std::mutex> lock(g_try.m);
    g_try.on = s != nullptr;
    g_try.flash = flash;
    if (s != nullptr) g_try.s = *s;
}
std::vector<rac::look::Surface> materials_drawn() {
    std::lock_guard<std::mutex> lock(g_try.m);
    return g_try.drawn;
}

bool materials_frame(const RenderView& v) {
    if (sheet_dir() != nullptr && g_sheet.level >= 0 && ++g_sheet.frames % 300 == 0) sheet_counts();
    const rac::look::Look& look = lighting_look(v.light.level);
    const int detail = lighting_settings().surface_detail;
    rac::look::MatOptions o;
    o.surface_detail = detail;
    o.pixel_light = lighting_settings().pixel_light != 0;  // (the mobys' "pixel" and "leather" numbers: their programs then have MRP_PX)
    o.grass = detail != 0 ? 1 : 0;  // (the ground's relief; rac1's shells of blades are not drawn here)
    o.rain = look.rain;
    o.seconds = static_cast<double>(v.light.frame % 60000u) / 60.0;  // (the game's frames: a pause holds the materials still)
    const bool was = g.trying;
    g.trying = try_list(look.surfaces, v.light.frame);
    const std::vector<rac::look::Surface>& lines = g.trying ? g.list : look.surfaces;
    if (g.serial != lighting_look_serial() || g.detail != detail || g.pixel_light != int{o.pixel_light} || g.trying || was) {
        g.serial = lighting_look_serial();
        g.detail = detail;
        g.pixel_light = o.pixel_light;
        make_slots(lines, o);
    }
    g.on = !g.slots.empty() || g.trying;
    if (!g.on) return false;
    const ps2fpu::NearestScope nearest;
    rac::look::fill_material_table(g.shared.list, o, g.table);
    // the grass: Ratchet's feet push it, the level's wind leans it (its particles' first line with one, else a breeze), and its distance
    const LightSnap& L = v.light;
    if (L.hero && std::isfinite(L.hero_pos[0] + L.hero_pos[1] + L.hero_pos[2])) {
        for (int i = 0; i < 3; ++i) g.table.mat2[0][i] = L.hero_pos[i];
        g.table.mat2[0][3] = 1.0f;
    }
    float wind[2] = {0.55f, 0.32f};
    for (const rac::look::Particles& p : look.particles)
        if (p.on && (p.wind[0] != 0.0f || p.wind[1] != 0.0f)) {
            const float l = std::hypot(p.wind[0], p.wind[1]), k = std::clamp(l, 0.3f, 3.0f) / l * 0.6f;
            wind[0] = p.wind[0] * k, wind[1] = p.wind[1] * k;
            break;
        }
    float* w = g.table.mat2[rac::look::kMatPreviewSlot];
    w[0] = wind[0], w[1] = wind[1], w[2] = 40.0f, w[3] = 0.0f;
    rac::look::reflection_sky(look.sky, g.table.mat2[250]);  // (kMatHead's uSsrSky)
    return true;
}

void materials_off() { g.on = false; }

int materials_slot(int table, int tex) {
    if (sheet_dir() != nullptr && table >= 0 && tex >= 0 && static_cast<size_t>(table) < g_sheet.drawn.size() &&
        static_cast<size_t>(tex) < g_sheet.drawn[static_cast<size_t>(table)].size())
        g_sheet.drawn[static_cast<size_t>(table)][static_cast<size_t>(tex)].fetch_add(1, std::memory_order_relaxed);
    if (g.on && g.trying && table >= 0 && table < kSeenTables && tex >= 0 && tex < kSeenTex)
        g_seen[table][tex / 32].fetch_or(1u << (tex % 32), std::memory_order_relaxed);
    if (!g.on || table < 0 || tex < 0 || static_cast<size_t>(table) >= g.slots.size()) return 0;
    const std::vector<uint8_t>& v = g.slots[static_cast<size_t>(table)];
    return static_cast<size_t>(tex) < v.size() ? v[static_cast<size_t>(tex)] : 0;
}

const void* materials_table(size_t* bytes) {
    *bytes = sizeof g.table;
    return g.on ? &g.table : nullptr;
}

void materials_upload_gl() {
    if (!g.on) return;
    if (g.buf == 0) glGenBuffers(1, &g.buf);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, g.buf);
    glBufferData(GL_SHADER_STORAGE_BUFFER, sizeof g.table, &g.table, GL_STREAM_DRAW);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
}
void materials_bind_gl() { glBindBufferBase(GL_SHADER_STORAGE_BUFFER, kMatBinding, g.buf); }

// ---- the GLSL --------------------------------------------------------------------------------------------------------------------
// What the engine's bodies need besides the lighting's part (kLitFs): the slots' table, the draw's slot, the reflections' sky
const char* const kMatHead = R"(
layout(std430, binding = 7) readonly buffer RacMatTable { vec4 uEmis[256]; vec4 uMat[256]; vec4 uMat2[256]; };
uniform int uMatSlot;
#define uSsrSky uMat2[250]
vec4 sh_ptv = vec4(1.0);
)";

std::string material_fs(std::string src) {
    namespace L = rac::look::glsl;
    // (what RAC3 has not: rac1's lights by screen tile and their aims, the sky grid, the last frame's picture. The generator's MAT_DEFINES)
    src.insert(src.find('\n') + 1,
               "#define MRP_MAT 1\n#define SH_POINTS 1\n#define RAC_LOOK_NO_TILES 1\n#define RAC_LOOK_NO_AIM 1\n#define RAC_LOOK_NO_SKY 1\n#define RAC_LOOK_NO_PICTURE 1\n");
    // (the lit mobys with their normals, Per-Pixel Lighting: what the bodies ask SH_MOBY and SH_PIXEL for - "pixel" metal, leather, glass)
    if (src.find("#define MRP_PX 1\n") != std::string::npos) src.insert(src.find('\n') + 1, "#define SH_MOBY 1\n#define SH_PIXEL 1\n");
    std::string body(kMatHead);
    for (const char* b : {L::kLightAim, L::kLightGlow, L::kMatCommon, L::kMatSky, L::kMatLight, L::kMatPicture, L::kMatWaterSky, L::kMatShimmer, L::kMatRelief,
                          L::kMatGrass, L::kMatSurface})
        body += b;
    src.insert(src.find("void main() {"), body);
    return src;
}

}  // namespace rac3::mrpw
