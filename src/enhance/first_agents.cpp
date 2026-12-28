// First Agents (docs/first_agents.md). Load-time asset substitution only.
#include <enhance/first_agents.h>

#include <enhance/advanced.h>
#include <formats/level_container.h>
#include <game/common.h>
#include <game/level_load_notes.h>
#include <game/level_map.h>
#include <runtime/kernel/disc.h>
#include <runtime/kernel/ee_memory.h>

#include <algorithm>
#include <array>
#include <climits>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace rac3::enhance {

namespace {
using formats::PrimaryRange;
using formats::read_u32;

constexpr int kRobotLevel = 7, kRoundWorld = 11;
constexpr uint32_t kRobotClass = 6228, kAgentClass = 6874;
constexpr uint32_t kPrimary = 0x001d4b50;  // (core) primary file as read

// ---- level 7's, on the disc ----
constexpr uint32_t kCode = 0x0035a4f8, kCodeSize = 0x1fd8;       // class 6228's functions, its update first
constexpr uint32_t kCodeSum = 0x7ce46afe, kModelSum = 0xf8819253;  // (FNV-1a 32)
constexpr uint32_t kModelSize = 0x1f3c0, kAgentSize = 173696, kAgentSum = 0x7026ab11;
constexpr uint32_t kSide = 128, kPixels = kSide * kSide, kPalette = 1024;
constexpr uint32_t kTextureSum = 0xe5949e36, kPaletteSum = 0xdc6d6110;

uint32_t fnv(const uint8_t* p, size_t n) {
    uint32_t h = 0x811c9dc5u;
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 0x01000193u;
    return h;
}

// ---- the robot, read once ----
struct Robot {
    std::vector<uint8_t> model, texels, palette;
};

// the record of moby class `c` in an index (its offset in it; 0: none), read by `at(offset)`
template <typename Read>
uint32_t class_record(Read at, uint32_t c) {
    const uint32_t n = at(0x18), table = at(0x1c);
    for (uint32_t i = 0; i < n; ++i)
        if (at(table + 0x20 * i + 4) == c) return table + 0x20 * i;
    return 0;
}

// Adapt only the asset. The level's generated maker, update, effects, damage and cleanup
// stay together, including the guard slot allocator and weapon version tests.
void prepare_model(std::vector<uint8_t>& model, const std::vector<uint8_t>& data, uint32_t agent) {
    // Both input layouts have been checked by size and checksum. All offsets are still
    // model-relative here. The game's loader (LV 0x424048) will relocate them once.
    auto put = [&](uint32_t at, uint32_t value) { std::memcpy(model.data() + at, &value, sizeof value); };
    auto append = [&](const uint8_t* src, uint32_t size) {
        const uint32_t at = static_cast<uint32_t>((model.size() + 15) & ~size_t{15});
        model.resize(at + size);
        std::memcpy(model.data() + at, src, size);
        return at;
    };
    model.reserve(kAgentSize);  // append also copies from within the same model

    // Use the released texture streaming distance (LV 0x424418). The cut model
    // drops its base image much earlier, while MRP's fallback still samples it.
    model[0x2d] = data[agent + 0x2d];

    // Keep the five matching sound records and supply the released shot, flight and
    // animation sounds from this disc. The robot's sound table has no space after it.
    const uint32_t sounds = read_u32(model, 0x28);
    model[0x0d] = data[agent + 0x0d];
    const uint32_t table = append(data.data() + agent + read_u32(data, agent + 0x28), model[0x0d] * 0x20u);
    std::memcpy(model.data() + table, model.data() + sounds, 5 * 0x20);
    put(0x28, table);

    // Keep the robot's four joint paths. The two released shot origins use the paired
    // lights (also used by both draw routines), with one of the pair for single shots.
    const uint32_t paths = read_u32(model, 0x1c);
    const uint32_t expanded = static_cast<uint32_t>(model.size());
    constexpr uint32_t source[] = {0, 1, 2, 3, 0, 1, 2, 3, 2, 3};
    model.resize(expanded + 4 + sizeof source);
    put(0x1c, expanded);
    put(expanded, sizeof source / sizeof source[0]);
    for (uint32_t i = 0; i < sizeof source / sizeof source[0]; ++i)
        put(expanded + 4 + 4 * i, read_u32(model, paths + 4 + 4 * source[i]));

    // Each sequence needs its own header: relocation rewrites every frame pointer.
    // Share frame data. Slot 9 fits in the padding before the first sequence.
    // Use the airborne loop for guards. Carry the released sound events across to
    // sequences 2 and 3 at the same fractions of the robot's longer cycles.
    model[0x0c] = data[agent + 0x0c];
    for (uint32_t id : {2u, 3u, 9u}) {
        const uint32_t slot = 0x48 + 4 * id;
        const uint32_t original = read_u32(model, id == 9 ? 0x48 + 4 * 7 : slot);
        const uint32_t donor = agent + read_u32(data, agent + slot);
        const uint32_t frames = model[original + 0x10], old_frames = data[donor + 0x10];
        const uint32_t header = 0x1c + 4 * frames;
        const uint32_t seq = append(model.data() + original, header);
        put(slot, seq);
        const uint32_t count = data[donor + 0x12];
        model[seq + 0x12] = static_cast<uint8_t>(count);
        model.resize(seq + header + 4 * count);
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t event = read_u32(data, donor + 0x1c + 4 * (old_frames + i));
            const uint32_t time = ((event >> 16) * frames + old_frames / 2) / old_frames;
            put(seq + header + 4 * i, (time << 16) | (event & 0xffff));
        }
    }
}

bool robot_read(Robot& r, std::string& error) {
    formats::Disc disc;
    formats::LevelFiles files;
    std::vector<uint8_t> overlay, index, gs_ram, data;
    if (disc_other_region()) return error = "the disc is not the North American one", false;
    if (!disc.open(disc_path(), error) || !formats::read_level_files(disc, kRobotLevel, files, error) ||
        !formats::primary_range(files, PrimaryRange::Overlay, overlay, error) || !formats::primary_range(files, PrimaryRange::CoreIndex, index, error) ||
        !formats::primary_range(files, PrimaryRange::GsRam, gs_ram, error) || !formats::primary_range(files, PrimaryRange::CoreData, data, error))
        return false;
    // Check the cut code as a disc signature. No guest code is injected or patched.
    bool known = false;
    for (size_t p = 0; p + 16 <= overlay.size();) {
        const uint32_t dest = read_u32(overlay, p), size = read_u32(overlay, p + 4);
        p += 16;
        if (size > overlay.size() - p) break;
        if (kCode >= dest && size >= kCodeSize && kCode - dest <= size - kCodeSize) {
            known = fnv(overlay.data() + p + (kCode - dest), kCodeSize) == kCodeSum;
            break;
        }
        p += size;
    }
    auto at = [&](uint32_t a) { return read_u32(index, a); };
    const uint32_t rec = class_record(at, kRobotClass), released = class_record(at, kAgentClass);
    if (!known || rec == 0 || released == 0 || rec + 0x20 > index.size()) return error = "level 7 does not have the known robot", false;
    const uint32_t agent = at(released);
    const uint32_t model = read_u32(index, rec), tex = read_u32(index, 0x3c) + 16u * index[rec + 0x10];
    const uint32_t texels = read_u32(index, 0x60) + read_u32(index, tex), palette = (read_u32(index, tex + 8) >> 16) * 256u;
    auto cut = [](const std::vector<uint8_t>& from, uint32_t at, uint32_t n, std::vector<uint8_t>& out) {
        if (at > from.size() || n > from.size() - at) return false;
        out.assign(from.begin() + at, from.begin() + at + n);
        return true;
    };
    if (read_u32(index, tex + 4) != (kSide << 16 | kSide) || !cut(data, model, kModelSize, r.model) || !cut(data, texels, kPixels, r.texels) ||
        !cut(gs_ram, palette, kPalette, r.palette))
        return error = "level 7's robot is not as expected", false;
    if (agent > data.size() || kAgentSize > data.size() - agent || fnv(data.data() + agent, kAgentSize) != kAgentSum ||
        fnv(r.model.data(), kModelSize) != kModelSum || fnv(r.texels.data(), kPixels) != kTextureSum || fnv(r.palette.data(), kPalette) != kPaletteSum)
        return error = "level 7's robot is not the one known", false;
    prepare_model(r.model, data, agent);
    if (r.model.size() > kAgentSize) return error = "the adapted robot does not fit", false;
    return true;
}

const Robot* robot() {
    static Robot r;
    static const bool ok = [] {
        std::string error;
        const bool read = robot_read(r, error);
        if (!read) std::fprintf(stderr, "[first agents] %s: the released agents stay\n", error.c_str());
        return read;
    }();
    return ok ? &r : nullptr;
}

// ---- a level ----
struct Level {
    int level = 0;
    uint32_t core = 0, model = 0, texels = 0;
    std::vector<uint8_t> texture;
};
Level g_level;

// T8 indices address CT32 colours in CSM1 order (swap bits 3 and 4).
struct Colour {
    uint8_t r, g, b, a;
};
static_assert(sizeof(Colour) == 4);
using Palette = std::array<Colour, 256>;

Palette decode(const uint8_t* bytes) {
    Palette colours;
    for (unsigned i = 0; i < colours.size(); ++i) {
        const unsigned slot = (i & ~24u) | ((i & 8) << 1) | ((i & 16) >> 1);
        std::memcpy(&colours[i], bytes + 4 * slot, 4);
    }
    return colours;
}

// All used robot colours are opaque. Preserve alpha exactly, including on the mips.
int nearest(const Palette& palette, Colour c, uint8_t& index) {
    int best = INT_MAX;
    for (unsigned i = 0; i < palette.size(); ++i) {
        const Colour p = palette[i];
        if (p.a != c.a) continue;
        const int r = p.r - c.r, g = p.g - c.g, b = p.b - c.b;
        const int error = r * r + g * g + b * b;
        if (error < best) {
            best = error;
            index = static_cast<uint8_t>(i);
            if (!error) break;
        }
    }
    return best;
}

// Do not touch shared palettes. Find the resident palette with least squared
// RGB error over the full image, then downsample from the original colours.
bool texture(const Robot& r, uint32_t index, uint32_t gs, uint32_t size, uint32_t mip2, uint32_t tex, Level& l) {
    const Palette source = decode(r.palette.data());
    std::array<unsigned, 256> uses{};
    for (uint8_t pixel : r.texels) ++uses[pixel];
    Palette best{};
    std::array<uint8_t, 256> remap{};
    uint64_t score = UINT64_MAX;
    const uint8_t alpha = source[r.texels.front()].a;
    uint32_t page = 0;
    bool upload = false;
    for (uint32_t i = 0; i < lw(index); ++i) {
        const uint32_t e = index + lw(index + 4) + 16 * i;
        const uint32_t at = lw(e + 8);
        if (at > size || size - at < kPalette || lw(e + 12) != at) continue;
        if (at == mip2 && lw(e) == 0x13 && lhu(e + 4) == kSide / 4 && lhu(e + 6) == kSide / 4) upload = true;
        if (lw(e) != 0 || lw(e + 4) != 0 || at % 256 != 0 || !score) continue;
        const Palette candidate = decode(static_cast<const uint8_t*>(ee_ram_ptr_read(gs + at)));
        std::array<uint8_t, 256> map{};
        uint64_t error = 0;
        for (unsigned j = 0; j < uses.size() && error < score; ++j) {
            if (!uses[j]) continue;
            const int d = nearest(candidate, source[j], map[j]);
            if (d == INT_MAX) {
                error = UINT64_MAX;
                break;
            }
            error += static_cast<uint64_t>(d) * uses[j];
        }
        if (error < score) {
            score = error;
            page = at / 256;
            best = candidate;
            remap = map;
        }
    }
    if (!upload || score == UINT64_MAX) return false;

    l.texture.resize(kPixels + kPixels / 4);
    std::transform(r.texels.begin(), r.texels.end(), l.texture.begin(), [&](uint8_t p) { return remap[p]; });
    std::array<uint8_t, kPixels / 16> small{};
    for (unsigned block : {2u, 4u}) {
        uint8_t* out = block == 2 ? l.texture.data() + kPixels : small.data();
        for (unsigned y = 0; y < kSide; y += block) {
            for (unsigned x = 0; x < kSide; x += block) {
                unsigned red = 0, green = 0, blue = 0;
                for (unsigned dy = 0; dy < block; ++dy)
                    for (unsigned dx = 0; dx < block; ++dx) {
                        const Colour c = source[r.texels[(y + dy) * kSide + x + dx]];
                        red += c.r;
                        green += c.g;
                        blue += c.b;
                    }
                const unsigned n = block * block;
                auto mean = [n](unsigned v) { return static_cast<uint8_t>((v + n / 2) / n); };
                nearest(best, {mean(red), mean(green), mean(blue), alpha}, *out++);
            }
        }
    }
    sh(tex + 10, static_cast<uint16_t>(page));
    ee_copy_in(gs + mip2, small.data(), small.size());
    return true;
}

void overlay_note(int level) {
    g_level = Level{};
    if (level < 1 || level == kRoundWorld || level == kFrontAgain || !advanced_first_agents() || !lv_here()) return;
    const uint32_t file = lw(kPrimary);
    if (file == 0 || file >= 0x02000000u) return;
    auto range = [&](PrimaryRange r) { return file + lw(file + 8 * static_cast<uint32_t>(r)); };
    const uint32_t index = range(PrimaryRange::CoreIndex), gs_ram = range(PrimaryRange::GsRam);
    const uint32_t rec = class_record([&](uint32_t a) { return lw(index + a); }, kAgentClass);
    if (rec == 0) return;  // (a multiplayer level: no agents)
    Level l;
    l.level = level;
    l.core = range(PrimaryRange::CoreData);
    l.model = lw(index + rec);
    // the room: to the next thing in core_data
    uint32_t end = lw(index + 0x8c);  // (core_data's size)
    auto next = [&](uint32_t at) {
        if (at > l.model) end = std::min(end, at);
    };
    for (uint32_t a : {0x08u, 0x0cu, 0x10u, 0x14u, 0x60u, 0x64u, 0x68u}) next(lw(index + a));
    constexpr uint32_t kClasses[][2] = {{0x18, 0x20}, {0x20, 0x20}, {0x28, 0x30}};  // (mobys, ties, shrubs: their records' size)
    for (const auto& k : kClasses)
        for (uint32_t i = 0; i < lw(index + k[0]); ++i) next(lw(index + lw(index + k[0] + 4) + k[1] * i));
    const uint32_t tex = index + lw(index + 0x3c) + 16u * lbu(index + rec + 0x10);
    const uint32_t mip2 = lhu(tex + 12) * 256u;
    l.texels = lw(index + 0x60) + lw(tex);
    const uint32_t size = lw(index + 0x8c);
    const uint32_t gs_size = lw(file + 8 * static_cast<uint32_t>(PrimaryRange::GsRam) + 4);
    if (!l.model || end <= l.model || end - l.model < kAgentSize || l.texels > size || size - l.texels < kPixels + kPixels / 4 ||
        lhu(tex + 4) != kSide || lhu(tex + 6) != kSide || lhu(tex + 8) != 3) {
        std::fprintf(stderr, "[first agents] level %d: unexpected layout, the released agents stay\n", level);
        return;
    }
    const Robot* r = robot();
    if (!r) return;
    if (!texture(*r, index, gs_ram, gs_size, mip2, tex, l)) {
        std::fprintf(stderr, "[first agents] level %d: no matching texture space, the released agents stay\n", level);
        return;
    }
    g_level = std::move(l);
}

void unpacked_note(uint32_t src, uint32_t dst) {
    if (!g_level.core || src != g_level.core) return;
    const Robot& r = *robot();
    ee_copy_in(dst + g_level.model, r.model.data(), r.model.size());
    ee_copy_in(dst + g_level.texels, g_level.texture.data(), g_level.texture.size());
    std::printf("[first agents] level %d: the robot is in (model 0x%08x)\n", g_level.level, dst + g_level.model);
    g_level = Level{};
}
}  // namespace

void first_agents_install() {
    g_note_overlay = &overlay_note;
    g_note_unpacked = &unpacked_note;
}

}  // namespace rac3::enhance
