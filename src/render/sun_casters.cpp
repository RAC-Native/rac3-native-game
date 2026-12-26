// See sun_casters.h. Host code.
#include <render/sun_casters.h>

#if RAC3_HAS_NATIVE_CASTERS

#include <formats/generated_pack.h>
#include <formats/moby_mrp.h>
#include <formats/mrp_textures.h>
#include <formats/world_mrp.h>
#include <game/level_map.h>
#include <mrp/moby_assets.h>
#include <mrp/world_assets.h>
#include <render/mrp_lighting.h>
#include <render/mrp_moby_renderer.h>
#include <render/mrp_scene.h>
#include <render/mrp_world_scene.h>
#include <render/render_view.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/vk/vk_context.h>

#include <rac/facade/gpu_device.h>
#include <rac/level/casters.h>
#include <rac/level/gc_casters.h>
#include <rac/scene/shaders.h>
#include <rac/vk/gpu_vk_device.h>
#include <rac/vk/vk_backend.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace rac3::mrpw {

namespace {

namespace L = rac::level;
constexpr rac::gpu::ShaderId kFirst = 1;
constexpr float kReach = 400.0f;  // (mrp_lighting.cpp's kBack)

int env_int(const char* name, int otherwise) {
    const char* e = std::getenv(name);
    return e == nullptr ? otherwise : std::atoi(e);
}
int mode() {
    static const int m = env_int("RAC3_SUN_CASTERS", 1);
    return m;
}
// Which cascades' maps begin from one kept between frames (a bit each: LevelCaster::keep)
int kept_maps() {
    static const int m = env_int("RAC3_SUN_KEPT", 0);
    return m;
}

L::CastFrames& frames() {
    static auto* f = new L::CastFrames;
    return *f;
}
std::atomic<bool> g_want{false};

// ---- the game's thread ------------------------------------------------------------------------------------------------------------

// The EE's memory from address 0
std::span<const uint8_t> memory() {
    const uint8_t* ram = ee_get_ram_base();
    if (ram == nullptr) return {};
    return {ram, size_t{32} << 20};
}

// Level 1's addresses, the level's through its map (the engine's docs/native-level.md, "Ratchet & Clank 3")
L::GcTables tables_here() {
    L::GcTables t;
    t.tie_count = lv_addr(0x1e0f50), t.tie_classes = lv_addr(0x23c580), t.tie_places = lv_addr(0x1e0f5c), t.tie_most = lv_addr(0x1e0f94);
    t.tie_instances = lv_addr(0x1e0f54), t.tie_colours = lv_addr(0x1e0f64);
    t.shrub_count = lv_addr(0x1e0e40), t.shrub_classes = lv_addr(0x2384f0), t.shrub_places = lv_addr(0x1e0e50), t.shrub_colours = lv_addr(0x1e0e54);
    t.shrub_most = lv_addr(0x1e0e58), t.shrub_corners = lv_addr(0x2eee60);
    t.terrain = lv_addr(0x1e0f10), t.terrain_count = lv_addr(0x1e0f14), t.terrain_lods = lv_addr(0x1e0f30), t.terrain_most = lv_addr(0x1e0f40);
    t.zones = lv_addr(0x1ea8c0), t.camera = lv_addr(0x1e2900), t.projection = lv_addr(0x1e7600);
    t.fog_colour = lv_addr(0x1e7850), t.fog_step = 4, t.fog_range = lv_addr(0x1e7828), t.fog_clear = lv_addr(0x1e7838);
    return t;
}
constexpr uint32_t kMobyList = 0x1e009c;  // -> the mobys

// What the setup's assets give, read on a thread of its own: nothing of it is in the game's memory
struct Files {
    L::GcSource source;
    std::shared_ptr<const L::MobyModels> mobys;
    size_t moby_classes = 0, moby_read = 0;
    std::string error;  // (the level's: the frame's own draws cast)
    double ms = 0;
};
bool textures_at(const std::string& path, std::vector<rac::formats::Texture>& out, std::string& error) {
    std::vector<uint8_t> bytes;
    if (!generated::read(path, bytes)) return error = path + " is not there", false;
    if (!rac::formats::read_textures(bytes.data(), bytes.size(), path, out, error)) return false;
    for (size_t i = 0; i < out.size(); ++i) out[i].index = static_cast<uint32_t>(i);
    return true;
}
std::shared_ptr<Files> read_files(int level) {
    const auto from = std::chrono::steady_clock::now();
    auto f = std::make_shared<Files>();
    const std::string dir = world_asset_dir() + "/" + level_dir_name(level);
    std::vector<uint8_t> bytes;
    World world;
    if (!generated::read(dir + "/world.mrpw", bytes) || !load_world(bytes, world)) {
        f->error = dir + "/world.mrpw cannot be read";
        return f;
    }
    L::names_of(world, f->source);
    f->source.textures = std::make_shared<L::OwnTextures>();
    auto& of = f->source.textures->of;
    if (!textures_at(dir + "/textures_tfrag.mrpt", of[L::kTerrain], f->error) || !textures_at(dir + "/textures_tie.mrpt", of[L::kTies], f->error) ||
        !textures_at(dir + "/textures_shrub.mrpt", of[L::kShrubs], f->error))
        return f;

    // (the level's classes; the hero's armors are not among them: he casts while he is drawn)
    const std::filesystem::path mobys = std::filesystem::path(mrpm::moby_asset_dir()) / mrp::moby_level_dir(level);
    std::vector<rac::formats::Texture> textures;
    std::string why;
    if (textures_at((mobys / "textures.mrpt").string(), textures, why)) {
        std::vector<L::MobySource> sources;
        for (const auto& [number, path] : generated::numbered(mobys, ".mrpm")) {
            mrp::MobyClass c;
            if (!mrp::read_class(path.string(), c) || c.header.size() < 0x40) continue;
            ++f->moby_classes;
            L::MobyPackets of_class;
            of_class.high = c.lod_count[0], of_class.low = c.lod_count[1], of_class.joints = c.header[8], of_class.scale = c.scale, of_class.bounds = c.bsphere;
            for (const mrp::Packet& p : c.packets) of_class.packets.push_back({p.lod, p.vif, p.vdata});
            L::MobySource s;
            if (L::moby_source(static_cast<uint32_t>(c.o_class), of_class, c.texture_remap, s, why)) sources.push_back(std::move(s));
        }
        f->moby_read = sources.size();
        f->mobys = L::casting_mobys(std::move(sources), std::move(textures));
    } else {
        std::fprintf(stderr, "[sun] the mobys cast only while the game draws them: %s\n", why.c_str());
    }
    f->ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
    return f;
}

struct Game {
    int level = -1;       // whose files these are
    bool bad = false;     // (it could not be read: not tried again)
    std::future<std::shared_ptr<Files>> reading;
    std::shared_ptr<Files> files;
    L::GcTables tables;
    uint32_t moby_list = 0;
    L::GcLevel gc;
    bool loaded = false;
    L::GcMobyCasters mobys;
    uint32_t id = 0;
};
Game& game() {
    static auto* g = new Game;
    return *g;
}

// The level in memory, read when it is another: true when it is there to cast
bool level_ready(Game& g, int level, std::span<const uint8_t> ram) {
    if (g.level != level) {
        if (g.reading.valid() && g.reading.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;  // (the level before's, still being read)
        g.level = level, g.bad = g.loaded = false;
        g.files.reset(), g.mobys.load(nullptr), frames().clear();
        g.reading = std::async(std::launch::async, read_files, level);
        return false;
    }
    if (g.bad) return false;
    if (g.files == nullptr) {
        if (!g.reading.valid() || g.reading.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        g.files = g.reading.get();
    }
    if (g.loaded && !g.gc.is_other(ram, g.tables)) return true;
    const auto from = std::chrono::steady_clock::now();
    g.loaded = false;
    frames().clear();
    g.tables = tables_here(), g.moby_list = lv_addr(kMobyList);
    std::string error = g.files->error;
    if (!error.empty() || !g.gc.load(ram, g.tables, g.files->source, error)) {
        g.bad = true;
        std::fprintf(stderr, "[sun] level %d: only what the game draws casts: %s\n", level, error.c_str());
        return false;
    }
    const auto [light, merged] = L::make_casting(g.gc);
    g.mobys.load(g.files->mobys);
    g.loaded = true;
    std::fprintf(stderr, "[sun] level %d casts: %zu classes, %zu instances, %zu left out, %zu triangles that are light or let it through, %zu ranges in %zu, %zu textures of %zu; %zu moby classes of %zu; files %.0f ms, level %.0f ms\n",
                 level, g.gc.classes.size(), g.gc.instances.size(), g.gc.left_out.size(), light, merged.before, merged.after, merged.layers_after, merged.layers_before,
                 g.files->moby_read, g.files->moby_classes, g.files->ms, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
    return true;
}

}  // namespace

void sun_casters_drawn(uint32_t moby) {
    if (g_want.load(std::memory_order_relaxed)) game().mobys.drawn(moby);
}

void sun_casters_posed(uint32_t rec, uint32_t moby, uint32_t class_ptr) {
    Game& g = game();
    if (!g_want.load(std::memory_order_relaxed) || !g.mobys.noting()) return;
    const int count = ee_read<int16_t>(rec + 0x10);  // (0: nothing posed)
    if (count <= 0) return;
    static std::vector<float> joints;
    joints.resize(16 * static_cast<size_t>(std::min(count, 0x100)));
    for (size_t i = 0; i < joints.size(); ++i) joints[i] = ee_read<float>(SPR_BASE + 4 * static_cast<uint32_t>(i));
    g.mobys.posed(moby, class_ptr, joints);
}

uint32_t sun_casters_put(int level, const RenderView& v) {
    if (mode() == 0 || !g_want.load(std::memory_order_relaxed) || !v.ok || !lv_here()) return 0;
    Game& g = game();
    const auto ram = memory();
    if (ram.empty() || !level_ready(g, level, ram)) return 0;
    g.gc.refresh(ram, g.tables);
    L::WorldFrame world;
    world.model = g.gc.model;
    world.view = L::read_view(ram, g.tables, g.gc);  // (the Level of Detail's distances are the records' now: view_widen.h)
    world.view.tan_x = v.tx, world.view.tan_y = v.ty;
    if (++g.id == 0) ++g.id;
    L::CastFrame f;
    f.id = g.id, f.classes = g.gc.classes, f.instances = g.gc.instances;
    L::MobyRules rules;
    rules.clipped = false;  // (its draws are whole models)
    rules.all = mode() > 1;
    const float far_mobys = lighting_moby_distance_of(lighting_settings().distance);
    rules.reach = far_mobys > 0.0f ? std::min(far_mobys, kReach) : kReach;
    rules.wears = [](uint32_t cls, uint32_t own) { return static_cast<uint32_t>(mrpm::mrp_model_class(cls, static_cast<int16_t>(own))); };
    g.mobys.put(ram, ee_read<uint32_t>(g.moby_list), world.view, rules, f);
    frames().put(std::move(f), std::move(world), g.gc);
    g.mobys.begin();  // (the next draw frame's)
    return g.id;
}

// ---- the drawing's thread ---------------------------------------------------------------------------------------------------------

namespace {

struct Drawing {
    std::mutex queue;  // (the engine's device takes it to wait for the GPU at its end; nobody else submits then)
    std::unique_ptr<rac::gpu::Device> device;
    std::unique_ptr<L::LevelCaster> caster;  // (goes before the device)
    bool tried = false, casts = false;
    uint64_t frame = ~uint64_t{0};
    uint32_t id = 0;
    struct Cost {
        uint32_t maps = 0;
        L::LevelCaster::Stats sum;
    };
    std::array<Cost, 3> costs;
    int frames = 0;
};
Drawing* g_drawing = nullptr;

void drawing_end() {
    delete g_drawing;
    g_drawing = nullptr;
}

Drawing* drawing() {
    if (g_drawing == nullptr) {
        g_drawing = new Drawing;
        vk::register_shutdown_callback(drawing_end);
    }
    Drawing& d = *g_drawing;
    if (!d.tried) {
        d.tried = true;
        if (!vk::is_active() || vk::backend() != vk::Backend::kVulkan) return &d;
        d.device = rac::vk::create_gpu_device(rac::vk::gpu_context_from_rac_vk(&d.queue));
        const std::vector<rac::gpu::ShaderBlob> shaders = rac::scene::scene_shaders(kFirst);
        rac::gpu::ShaderTable table;
        table.blobs = shaders.data(), table.count = static_cast<uint32_t>(shaders.size());
        std::string error = "no device";
        if (d.device == nullptr || !d.device->init(table, static_cast<int>(vk::kFramesInFlight), error)) {
            std::fprintf(stderr, "[sun] only what the game draws casts: %s\n", error.c_str());
            d.device.reset();
            return &d;
        }
        d.caster = std::make_unique<L::LevelCaster>(*d.device, kFirst, static_cast<int>(vk::kFramesInFlight), frames());
    }
    return &d;
}

void report(Drawing& d) {
    static const int every = [] {
        const int n = env_int("RAC3_SUN_STATS", 0);
        return n == 1 ? 300 : n;
    }();
    if (every <= 0 || ++d.frames < every) return;
    for (size_t k = 0; k < d.costs.size(); ++k) {
        const auto& s = d.costs[k].sum;
        const uint64_t n = std::max(d.costs[k].maps, 1u);
        std::fprintf(stderr, "[sun] map %zu, drawn in %u of %d frames, each time: %llu things of the level and %llu mobys, %llu draws, %llu triangles; %u begun from a kept map, drawn %u times\n", k, d.costs[k].maps, d.frames,
                     static_cast<unsigned long long>(s.things / n), static_cast<unsigned long long>(s.mobys / n), static_cast<unsigned long long>(s.draws / n), static_cast<unsigned long long>(s.triangles / n),
                     s.kept, s.kept_drawn);
    }
    d.costs = {}, d.frames = 0;
}

void count(Drawing& d, int k) {
    const auto s = d.caster->take_stats();
    auto& cost = d.costs[static_cast<size_t>(k)];
    cost.maps += s.maps, cost.sum.things += s.things, cost.sum.mobys += s.mobys, cost.sum.draws += s.draws, cost.sum.triangles += s.triangles;
    cost.sum.kept += s.kept, cost.sum.kept_drawn += s.kept_drawn;
}

}  // namespace

void sun_casters_want(bool shadows) { g_want.store(shadows && vk::is_active() && vk::backend() == vk::Backend::kVulkan, std::memory_order_relaxed); }

bool sun_casters_begin(uint32_t id) {
    if (mode() == 0 || id == 0 || !vk::is_active()) return false;
    Drawing& d = *drawing();
    if (d.caster == nullptr) return false;
    const uint64_t now = vk::frame_number();
    if (d.frame == now && d.id == id) return d.casts;  // (the same frame's again)
    vk::end_rendering();
    std::string why;
    d.casts = d.caster->begin(vk::cmd(), static_cast<int>(vk::frame_index()), d.frame != now, id, why);
    d.frame = now, d.id = id;
    if (!why.empty()) std::fprintf(stderr, "[sun] does not cast: %s\n", why.c_str());
    report(d);
    rac::look::Cascade c;
    uint32_t format = 0;
    for (int k = 0; d.casts && k < static_cast<int>(d.costs.size()); ++k)
        if ((kept_maps() >> k & 1) != 0 && lighting_cascade_box(k, c, format)) {
            d.caster->keep(vk::cmd(), static_cast<int>(vk::frame_index()), k, c);
            count(d, k);
        }
    return d.casts;
}

void sun_casters_draw(int k) {
    Drawing& d = *drawing();
    rac::look::Cascade c;
    uint32_t format = 0;
    if (d.caster == nullptr || !lighting_cascade_box(k, c, format)) return;
    vk::ensure_rendering();
    d.caster->draw(vk::cmd(), static_cast<int>(vk::frame_index()), format, c, k);
    count(d, k);
}

}  // namespace rac3::mrpw

#endif
