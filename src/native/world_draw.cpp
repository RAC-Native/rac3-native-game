#include <native/world_draw.h>

#include <enhance/graphics.h>
#include <game/dispatch.h>
#include <game/level_map.h>
#include <mrp/frame_hooks.h>
#include <native/level_adapter.h>
#include <native/world_bindings.h>
#include <render/mrp_lighting.h>
#include <rac/scene/keep_casters.h>
#include <render/mrp_world_scene.h>
#include <render/render_view.h>
#include <runtime/gs/gs_draw.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/vk/vk_context.h>
#include <rac/vk/vk_backend.h>

#include <rac/level/level_drawer.h>
#include <rac/level/world_frames.h>
#include <rac/scene/shaders.h>
#include <rac/scene/shadow_renderer.h>
#include <native/scene_device.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

namespace rac3::native {
namespace {
bool enabled() {
    static const char* mode = std::getenv("RAC3_NATIVE_WORLD");
    static const bool draw = mode && std::string_view(mode) == "draw";
    return mode ? draw : enhance::graphics().native_world;
}

#if RAC3_HAS_NATIVE_CASTERS
rac::level::WorldFrames frames;
Level level;
std::atomic<uint32_t> drawn_generation{0};
using rac::scene::WorldKind;

// Two wind vectors and the clock copied to the scratchpad by the shrub and tie culls.
rac::scene::Wind wind() {
    const auto a = LV(0x001da980), b = LV(0x001da990);
    rac::scene::Wind w;
    w.time = float(ee_read<uint32_t>(LV(0x001df9c8)) & 511);
    w.lean = ee_read<float>(a);
    w.flutter = -ee_read<float>(a + 4);
    w.gust_x = ee_read<float>(a + 8);
    w.gust_y = ee_read<float>(a + 12);
    w.gusts = ee_read<float>(b);
    w.reach = std::sqrt(std::max(0.0f, ee_read<float>(b + 4)));
    w.stiff = ee_read<float>(b + 12);
    return w;
}

struct Drawing {
    std::shared_ptr<rac::gpu::Device> device;
    std::unique_ptr<WorldBindings> bindings;
    std::unique_ptr<rac::level::LevelDrawer> drawer;
    rac::scene::DrawList casters;
    std::vector<rac::scene::Sphere> bounds;
    const rac::level::LevelModel* loaded = nullptr;
    std::optional<rac::level::WorldFrames::Taken> current;
    uint64_t frame = ~uint64_t{0};
    uint32_t prepared = 0;
    float light_scale = 1;
    int last_lighting = -1;

    rac::gpu::ShaderId shadow = 0;

    // RAC3 counts the faces of the drop-shadow volumes in destination alpha, starting
    // at 0x80 (gs_draw.cpp, alpha_count). The scene leaves opacity there instead.
    // Raise it to at least 0x80 nearer than clear depth. Keep values above
    // 0x80 for the bloom packet, leaving colour and Z untouched.
    bool shadow_alpha() {
        rac::gpu::PipeKey key;
        key.vs = shadow + rac::scene::kShadowCoverVert;
        key.fs = shadow + rac::scene::kShadowFrag;
        key.write_mask = VK_COLOR_COMPONENT_A_BIT;
        key.blend = 1;
        key.blend_op = VK_BLEND_OP_MAX;
        key.depth_test = VK_COMPARE_OP_GREATER + 1;
        float push[20]{};  // shadow.frag: matrix, then colour
        push[19] = 128.0f / 255.0f;
        rac::gpu::Bindings bindings;
        bindings.push_size = sizeof push;
        std::memcpy(bindings.push, push, sizeof push);
        return device->draw(key, bindings, 0, 3);
    }

    void init() {
        device = scene_device();
        if (!device) return;
        const auto ids = rac::scene::scene_shader_ids(kFirstShader);
        bindings = std::make_unique<WorldBindings>(*device);
        drawer = std::make_unique<rac::level::LevelDrawer>(bindings->device(), ids.world, vk::kFramesInFlight);
        shadow = ids.shadow;
        drawer->renderer().set_shine(ids.shine);
        std::fprintf(stderr, "[native-world] Vulkan, anisotropy %s\n", vk::has_anisotropy() ? "on" : "off");
    }
};
Drawing* drawing = nullptr;
#endif
}  // namespace

bool can_omit_chains() {
#if RAC3_HAS_NATIVE_CASTERS
    // Keep the complete packet until the drawing thread has actually drawn this load.
    if (!enabled() || !vk::is_active() || vk::backend() != vk::Backend::kVulkan ||
        !mrpw::g_world_renderer.load() || !lv_here() || dispatch_front()) return false;
    const auto* ram = ee_get_ram_base();
    return ram && level.gc.model && level.number == dispatch_overlay() && level.generation == lv_generation() &&
           drawn_generation.load() == level.generation && !level.gc.is_other({ram, 32u << 20}, level.tables);
#else
    return false;
#endif
}

World put_world(int number, const mrpw::RenderView& view, unsigned passes) {
    if (!passes || !enabled()) return {};
#if RAC3_HAS_NATIVE_CASTERS
    const char* reason = nullptr;
    if (!vk::is_active()) reason = "OpenGL";
    else if (vk::backend() != vk::Backend::kVulkan) reason = "Direct3D 12";
    else if (!mrpw::g_world_renderer.load()) reason = "batch renderer";
    else if (!view.ok || !lv_here() || number != dispatch_overlay()) reason = "no active level view";
    static const char* last = nullptr;
    if (reason && reason != last) std::fprintf(stderr, "[native-world] Classic: %s\n", reason);
    last = reason;
    if (reason) return {};

    const auto* base = ee_get_ram_base();
    if (!base) return {};
    const std::span<const uint8_t> ram(base, 32u << 20);
    const auto previous = level.gc.model;
    if (!level.ready(ram)) return {};
    auto& gc = level.gc;
    if (previous != gc.model) frames.clear();
    const auto& t = level.tables;
    // The projection's Z and W columns and screen offset. The GS divides by W in
    // 1024ths of a world unit. Its ZBUF format is known only at the mark.
    const auto p = [&](uint32_t off) { return double(ee_read<float>(t.projection + off)); };
    if (!(p(0x12c) > 0)) return {};
    World result;
    result.z = p(0x1a8) + p(0x128) / p(0x12c);
    result.inverse = p(0x138) / (1024.0 * p(0x12c));
    if (!std::isfinite(result.z) || !(result.inverse > 0) || !std::isfinite(result.inverse)) return {};
    // sh_vertex reconstructs a point using the VU's |W|. Relative to the
    // scene's Z numerator above, its numerator is |num| * projection[3].z
    // (the same num as the moby records, from view_widen.cpp).
    result.light_scale = float(std::abs(p(0x1bc)) * 1024.0 * p(0x12c));
    if (!(result.light_scale > 0) || !std::isfinite(result.light_scale)) return {};
    result.centre_x = view.offx;
    result.centre_y = view.offy;
    result.wind = wind();
    result.generation = level.generation;
    result.marker_only = marker_only;

    gc.refresh(ram, t);
    gc.read_lit(ram, t);  // includes ties lit before Native was enabled
    gc.colours.update(ram);
    rac::level::WorldFrame f;
    f.model = gc.model;
    f.view = rac::level::read_view(ram, t, gc);
    f.view.tan_x = view.tx;
    f.view.tan_y = view.ty;
    for (auto& c : gc.classes) {
        const auto pass = c.kind == WorldKind::Terrain ? mrp::kPassTfrag : c.kind == WorldKind::Tie ? mrp::kPassTie : mrp::kPassShrub;
        if (!(passes & (1u << pass))) c.hidden = true;
    }
    rac::scene::cull_world(gc.world(), f.view, f.list);
    const size_t unlit = gc.leave_unlit(f.list);
    for (const auto& group : f.list.groups)
        if (gc.classes[group.cls].kind == WorldKind::Terrain) {
            result.terrain = true;
            break;
        }
    static uint32_t id = 0;
    if (++id == 0) ++id;
    result.id = f.id = id;
    if (previous != gc.model || id % 600 == 0)
        std::fprintf(stderr, "[native-world] level %d frame %u: %zu items, %zu unlit ties omitted\n", number, id, f.list.items.size(), unlit);
    frames.put(std::move(f), gc);
    return result;
#else
    (void)number;
    (void)view;
    static const bool told = [] { std::fprintf(stderr, "[native-world] Classic: built without scene shaders\n"); return true; }();
    (void)told;
    return {};
#endif
}

#if RAC3_HAS_NATIVE_CASTERS
bool prepare_world(const World& world, bool sun_started) {
    if (!world.id || !vk::is_active() || vk::backend() != vk::Backend::kVulkan) return false;
    if (!drawing) {
        drawing = new Drawing;
        vk::register_shutdown_callback([] { delete drawing; drawing = nullptr; });
        drawing->init();
    }
    auto& d = *drawing;
    if (!d.drawer) return false;
    const auto now = vk::frame_number();
    const int slot = static_cast<int>(vk::frame_index());
    if (d.frame == now && d.prepared != world.id) return false;  // don't recycle buffers still being recorded
    if (d.frame == now) return true;
    const bool repeat = d.current && d.current->frame.id == world.id;
    if (!repeat) d.current = frames.take(world.id);
    if (!d.current) return false;
    const auto& f = d.current->frame;
    vk::end_rendering();
    d.frame = now;
    d.prepared = 0;
    // LevelCaster and LevelDrawer share a descriptor pool. Only the first
    // user of this slot may reset it, before recording any shadow draws.
    d.device->begin_external(vk::cmd(), slot, !sun_started);
    d.bindings->begin(*f.model);
    std::string error;
    const bool ok = d.drawer->begin_frame(slot, f.model, d.current->relit(), world.wind, error, d.current->moved);
    d.device->end_external();
    if (!ok) {
        if (!error.empty()) std::fprintf(stderr, "[native-world] Classic: %s\n", error.c_str());
        return false;
    }
    d.light_scale = world.light_scale;
    d.prepared = world.id;
    if (d.loaded != f.model.get()) {
        d.loaded = f.model.get();
        d.bounds.clear();
        for (const auto& item : f.model->instances) d.bounds.push_back(item.bounds);
    }
    for (const auto& move : d.current->moved) d.bounds[move.instance] = move.bounds;
    return true;
}

// The same visible geometry that supplied the game's fallback sun maps
// and local shadows. A distant shrub picture never casts a second shadow.
void cast_world(const float* light) {
    auto& d = *drawing;
    const auto& f = d.current->frame;
    // Match the visible VU casters and receivers, including on cube faces.
    // Compose the scale about the camera before extracting the cull planes.
    const auto& eye = f.view.eye;
    const float s = d.light_scale;
    float vp[16];
    for (int i = 0; i < 4; ++i) {
        for (int j = i; j < 12; j += 4) vp[j] = light[j] * s;
        vp[i+12] = light[i+12] + (1-s) * (light[i]*eye.x + light[i+4]*eye.y + light[i+8]*eye.z);
    }
    // Cull each face separately. A lamp can have six faces, each covering
    // only a few of the chunks in the view. vp has GL's -W .. W depth.
    struct Plane { float x, y, z, w, length; };
    Plane planes[6];
    for (int i = 0; i < 6; ++i) {
        const auto row = [&](int j) { return vp[j + 3] + (i & 1 ? -vp[j + i / 2] : vp[j + i / 2]); };
        auto& p = planes[i];
        p = {row(0), row(4), row(8), row(12), 0};
        p.length = std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z);
    }
    d.casters = f.list;
    rac::scene::keep_items(d.casters, [&](const auto& item, const auto& group) {
        if (group.part == rac::scene::Part::Far) return false;
        const auto& b = d.bounds[item.instance];
        const auto& c = b.centre;
        for (const auto& p : planes)
            if (p.x * c.x + p.y * c.y + p.z * c.z + p.w < -p.length * b.radius) return false;
        return true;
    });
    if (d.casters.items.empty()) return;
    vk::ensure_rendering();
    d.device->begin_external(vk::cmd(), static_cast<int>(vk::frame_index()), false);
    bool ok = d.device->join_rendering(0, vk::current_target().depth_format, 0);
    if (ok) {
        rac::scene::CastView map;
        map.towards = 1;
        d.bindings->caster_matrix(vp);
        ok = d.drawer->renderer().cast(map, f.view, d.casters, rac::scene::scene_shader_ids(kFirstShader).cast);
        d.bindings->caster_matrix(nullptr);
        d.device->leave_rendering();
    }
    d.device->end_external();
    if (!ok) std::fprintf(stderr, "[native-world] could not cast world shadows\n");
}

bool draw_world(const World& world, const mrpw::RenderView& camera, const gs::HostDrawCtx& ctx, const gs::DrawState& state, gs::HostState& target) {
    if (!gs::host_bind(ctx, state, target) || target.depth_mode != 2) {
        static bool warned = false;
        if (!warned) std::fprintf(stderr, "[native-world] Classic: no GS depth target at first mark\n");
        warned = true;
        return false;
    }
    if (!prepare_world(world, false)) return false;
    auto& d = *drawing;
    const auto& f = d.current->frame;
    const int slot = static_cast<int>(vk::frame_index());
    auto view = f.view;
    double a, b;
    mrpw::render_gs_depth(gs::field(state.zbuf, 24, 4), a, b);
    view.depth = {false, float(a + b * world.z), float(b * world.inverse)};
    const bool lit = mrpw::lighting_active();
    if (d.last_lighting != int(lit)) {
        d.last_lighting = int(lit);
        std::fprintf(stderr, "[native-world] Vulkan world, %s\n", lit ? "Enhanced lighting" : "original colours");
    }
    const rac::gpu::Image* sun = nullptr;
    if (!d.bindings->receivers(slot, camera, lit, world.light_scale, sun)) {
        std::fprintf(stderr, "[native-world] Classic: no receiver buffers\n");
        drawn_generation.store(0);
        return false;
    }
    if (lit) {
        rac::scene::SunLight light;
        light.on = true;
        d.drawer->renderer().set_light(light, rac::scene::scene_shader_ids(kFirstShader).lit, sun);
    }
    vk::ensure_rendering();
    const auto& rt = vk::current_target();
    d.device->begin_external(vk::cmd(), slot, false);
    bool drawn = false;
    if (d.device->join_rendering(rt.color_format, rt.depth_format, rt.stencil_view ? rt.depth_format : VK_FORMAT_UNDEFINED)) {
        // The game projects into 512 x 416 GS pixels, even on a taller render target.
        // Match the VU transform and the mark's XYOFFSET, including fractional offsets.
        const float x = world.centre_x - float(gs::field(state.xyoffset, 0, 16)) / 16.0f;
        const float y = world.centre_y - float(gs::field(state.xyoffset, 32, 16)) / 16.0f;
        const float kx = float(rt.width) / target.fbw, ky = float(rt.height) / target.fbh;
        const float half_x = std::max(256.0f, x), half_y = std::max(208.0f, y);
        view.tan_x *= half_x / 256.0f;
        view.tan_y *= half_y / 208.0f;
        d.device->set_viewport((x - half_x) * kx, (y - half_y) * ky, 2 * half_x * kx, 2 * half_y * ky, 0, 1);
        drawn = d.drawer->draw(view, f.list);
        if (drawn) {
            d.device->set_viewport(0, 0, float(rt.width), float(rt.height), 1, 1);
            if (!d.shadow_alpha()) std::fprintf(stderr, "[native-world] failed to initialise drop shadow alpha\n");
        }
        d.device->leave_rendering();
    }
    d.device->end_external();
    vk::end_rendering();  // the GS must rebind its own pipeline and descriptors
    drawn_generation.store(drawn ? world.generation : 0);
    if (drawn) gs::zread_copy_note_zwrite();
    else std::fprintf(stderr, "[native-world] Classic: cannot draw the world into the GS target\n");
    return drawn;
}
#else
bool prepare_world(const World&, bool) { return false; }
void cast_world(const float*) {}
bool draw_world(const World&, const mrpw::RenderView&, const gs::HostDrawCtx&, const gs::DrawState&, gs::HostState&) { return false; }
#endif

}  // namespace rac3::native
