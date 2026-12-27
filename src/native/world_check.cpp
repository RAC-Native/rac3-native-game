#include <native/world_check.h>

#include <game/level_map.h>
#include <native/level_adapter.h>
#include <runtime/kernel/ee_memory.h>

#include <mrp/frame_hooks.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <unordered_map>

namespace rac3::native {
namespace {
using namespace rac::scene;
constexpr const char* names[] = {"terrain", "tie", "shrub"};
constexpr size_t index(WorldKind k) {
    return static_cast<size_t>(k == WorldKind::Terrain ? Pass::Ground : k == WorldKind::Tie ? Pass::Tie : Pass::Shrub);
}

// For game-only submissions, report whether any screen pixels could be lost.
// Test the support of the box along each plane normal in double precision.
// This is diagnostic only. Never feed these numbers into the visible set.
bool off_screen(const WorldLevel& world, const WorldClass& k, unsigned j, const View& view) {
    if (k.kind == WorldKind::Shrub) return false;
    const bool terrain = k.kind == WorldKind::Terrain;
    const Box& box = terrain ? world.boxes[k.first_box + (j - k.first_instance)] : k.box;
    const Placement p = terrain ? Placement{} : world.placements[j];
    std::array<double, 5> reach;
    reach.fill(-1e30);
    for (const Vec3& pt : box.corner) {
        const auto dot = [](Vec3 a, Vec3 b) { return double(a.x) * b.x + double(a.y) * b.y + double(a.z) * b.z; };
        const auto along = [&](Vec3 n) {
            return dot(p.pos, n) - dot(view.eye, n) + pt.x * dot(p.ax, n) + pt.y * dot(p.ay, n) + pt.z * dot(p.az, n);
        };
        const double x = along(view.right), y = along(view.up), z = along(view.forward);
        const double dx = z * view.tan_x, dy = z * view.tan_y;
        const double d[] = {dx + x, dx - x, dy + y, dy - y, z - view.near_z};
        for (size_t i = 0; i < reach.size(); ++i) reach[i] = std::max(reach[i], d[i]);
    }
    return *std::min_element(reach.begin(), reach.end()) < -1e-5;
}

struct Counts {
    unsigned unobserved = 0, frames = 0, same = 0, missing = 0, outside = 0, extra = 0, detail = 0, unknown = 0;
};
struct Check {
    Level level;
    std::array<Observed, 3> game;
    std::array<Counts, 3> totals;
    DrawList list;
    std::vector<uint8_t> want, got;
    std::unordered_map<uint32_t, uint32_t> instance;
    unsigned frames = 0, notes = 0;
    double ms = 0;

    void report() const {
        if (!frames) return;
        std::fprintf(stderr, "[native-world] level %d: %u frames, %.3f ms/frame refresh and cull\n", level.number, frames, ms / frames);
        for (size_t i = 0; i < totals.size(); ++i) {
            const auto& c = totals[i];
            std::fprintf(stderr, "[native-world] %s: %u frames observed, %u unavailable, %u same, %u game only, %u engine only, %u different detail, %u unknown records, %u game-only boxes outside the view\n",
                         names[i], c.frames, c.unobserved, c.same, c.missing, c.extra, c.detail, c.unknown, c.outside);
        }
    }

    void map_records(std::span<const uint8_t> ram) {
        const auto word = [&](uint32_t a) {
            uint32_t v = 0;
            if (size_t{a} + 4 <= ram.size()) std::memcpy(&v, ram.data() + a, 4);
            return v;
        };
        instance.clear();
        const auto& t = level.tables;
        uint32_t tie = t.tie_classes, shrub = t.shrub_classes;
        for (const auto& k : level.gc.classes) {
            uint32_t base;
            if (k.kind == WorldKind::Tie) {
                base = word(t.tie_instances) + 32 * word(word(tie) + 0x20);
                tie += 4;
            } else if (k.kind == WorldKind::Shrub) {
                base = word(word(shrub) + 0x18);
                shrub += 4;
            } else base = word(t.terrain);
            for (uint32_t j = 0; j < k.instance_count; ++j)
                instance.emplace(base + j * (k.kind == WorldKind::Terrain ? 64 : 32), k.first_instance + j);
        }
    }

    void compare_frame(std::span<const uint8_t> ram, unsigned passes) {
        const auto& gc = level.gc;
        const bool changed = level.generation != lv_generation() || gc.is_other(ram, level.tables);
        if (changed) {
            report();
            frames = notes = 0;
            totals = {};
            ms = 0;
        }
        if (!level.ready(ram)) return;
        if (changed) map_records(ram);
        const auto start = std::chrono::steady_clock::now();
        level.gc.refresh(ram, level.tables);
        const auto view = rac::level::read_view(ram, level.tables, gc);
        cull_world(gc.world(), view, list);
        ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        ++frames;
        // A shrub in transition can have both Detail0 and Far in a single frame.
        want.assign(gc.instances.size(), 0);
        got.assign(gc.instances.size(), 0);
        for (size_t i = 0; i < game.size(); ++i) {
            if (!game[i].ran) {
                if (passes & (1u << i)) ++totals[i].unobserved;
                continue;
            }
            ++totals[i].frames;
            for (const auto& choice : game[i].choices) {
                const auto it = instance.find(choice.record);
                if (it == instance.end() || choice.detail > 3) ++totals[i].unknown;
                else want[it->second] |= 1u << choice.detail;
            }
        }
        for (const auto& group : list.groups)
            for (unsigned j = 0; j < group.count; ++j)
                got[list.items[group.first + j].instance] |= 1u << static_cast<unsigned>(group.part);
        for (const auto& k : gc.classes) {
            const auto i = index(k.kind);
            if (!game[i].ran) continue;
            auto& c = totals[i];
            for (unsigned j = k.first_instance; j < k.first_instance + k.instance_count; ++j) {
                if (want[j] == got[j]) {
                    if (want[j]) ++c.same;
                    continue;
                }
                if (!got[j]) {
                    ++c.missing;
                    if (off_screen(gc.world(), k, j, view)) ++c.outside;
                } else if (!want[j]) ++c.extra;
                else ++c.detail;
                if (notes++ < 12)
                    std::fprintf(stderr, "[native-world] level %d frame %u %s instance %u detail masks game=%x engine=%x\n",
                                 level.number, frames, names[i], j, unsigned(want[j]), unsigned(got[j]));
            }
        }
    }
};
Check check;
}  // namespace

bool checking() {
    static const char* mode = std::getenv("RAC3_NATIVE_WORLD");
    static const bool enabled = mode && std::string_view(mode) == "check";
    return enabled;
}

void check_begin() {
    for (auto& pass : check.game) {
        pass.ran = false;
        pass.choices.clear();
    }
    observing = check.game.data();
}

void check_end() {
    observing = nullptr;
    const auto* ram = ee_get_ram_base();
    unsigned passes = 0;
    for (const auto& range : mrp::frame_passes())
        if (range.pass >= mrp::kPassTfrag && range.pass <= mrp::kPassShrub) passes |= 1u << range.pass;
    if (ram && passes) check.compare_frame({ram, 32u << 20}, passes);
}

void check_report() { check.report(); }

}  // namespace rac3::native
