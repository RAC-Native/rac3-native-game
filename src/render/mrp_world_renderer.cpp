// orig: (none) The MRP world renderer (see mrp_world_renderer.h): rac1-native-game's src/game/render/mrp_world_renderer.cpp, ported
// for its projection 1 (the VU's onto the game's frame) inside the GS replica's order: the level's textures in arrays, the frame's
// GPU data uploaded at its first world place, each world pass drawn at its WorldMark in runs of one GS state (rac1's batches with its
// AFAIL second pass by GS state), the GS's GL state the replica's (gs_draw.h host_bind).
#include <rac/texture_packs/packs.h>
#include <render/mrp_world_renderer.h>

#include <enhance/graphics.h>

#include <formats/mrp_textures.h>
#include <formats/generated_pack.h>
#include <game/ovl/moby_pass.h>
#include <mrp/frame_hooks.h>
#include <mrp/mrp_batch.h>
#include <mrp/world_assets.h>
#include <profiler/host_profiler.h>
#include <render/mrp_fxaa.h>
#include <render/mrp_lighting.h>
#include <render/mrp_materials.h>
#include <render/mrp_moby_renderer.h>
#include <render/mrp_particles.h>
#include <render/mrp_tfrag_gpu.h>
#include <render/mrp_world_scene.h>
#include <render/skins.h>
#include <render/sun_casters.h>
#include <runtime/gs/gs_draw.h>
#include <runtime/gs/gs_draw_vk.h>
#include <runtime/vk/vk_context.h>
#include <runtime/vk/vk_shaders.h>
#include <rac/vk/vk_backend.h>
#include <runtime/gs/gs_emu.h>
#include <runtime/vu/vu_native.h>
#include <runtime/kernel/mods.h>

#include <rac/facade/index_range.h>
#include <rac/look/light_glsl.h>

#include <glad/glad.h>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#ifndef GL_SHADER_STORAGE_BUFFER
#define GL_SHADER_STORAGE_BUFFER 0x90D2
#endif
#ifndef GL_DRAW_INDIRECT_BUFFER
#define GL_DRAW_INDIRECT_BUFFER 0x8F3F
#endif
#ifndef GL_SHADER_STORAGE_BARRIER_BIT
#define GL_SHADER_STORAGE_BARRIER_BIT 0x00002000
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <array>
#include <atomic>
#include <mutex>
#include <map>
#include <set>
#include <unordered_map>
#include <string>
#include <vector>

namespace rac3::mrpw {

int g_mrp_world_projection = 0;
int g_mrp_world_fog = 1;

namespace {

uint32_t fld(uint64_t v, int lo, int n) { return static_cast<uint32_t>((v >> lo) & ((1ull << n) - 1)); }

// ---- the level: the textures ---------------------------------------------------------------------------------------------------

struct Bucket {
    uint32_t w = 0, h = 0, levels = 0;
    GLuint tex = 0;
    vk::GpuImage img;  // (M23, Vulkan: the array image, every level)
    std::vector<std::pair<int, int>> textures;  // (table, index) per layer
};
struct TexRef {
    int bucket = -1;
    uint32_t layer = 0, mips = 1;
    bool opaque = false;  // (host, RAC3_PERF_OPAQUE) every texel of the levels it is sampled at (0 .. mips - 1) has an alpha >= 0x80
};
struct Level {
    int id = -1;
    bool loaded = false;
    // per table: 0..2 tfrag, tie, shrub; mrpm::kTableMoby the level's mobys; mrpm::kTableArmor + k armor file k's
    std::vector<std::vector<formats::Texture>> tex;
    std::vector<std::vector<TexRef>> ref;
    std::vector<Bucket> buckets;
    double ms_read = 0, ms_upload = 0;
    bool preloaded = false;
    // the skin Ratchet wears (skins.h; -1 none): its textures' arrays after the level's own in `buckets`, and their places
    int skin = -1;
    size_t own_buckets = 0;
    std::map<std::pair<int, int>, TexRef> skin_ref;  // (table, index)
};
Level g_level;

// orig: (none) a run's texture in the level's arrays: the worn skin's in its place when it changes it; null when it is not known
const TexRef* tex_ref(uint32_t table, int32_t tex) {
    if (tex < 0 || table >= g_level.ref.size() || static_cast<size_t>(tex) >= g_level.ref[table].size()) return nullptr;
    if (!g_level.skin_ref.empty() && table >= static_cast<uint32_t>(mrpm::kTableArmor)) {
        const auto it = g_level.skin_ref.find({static_cast<int>(table), tex});
        if (it != g_level.skin_ref.end()) return &it->second;
    }
    const TexRef& r = g_level.ref[table][static_cast<size_t>(tex)];
    return r.bucket >= 0 ? &r : nullptr;
}

}  // namespace

// orig: (none) the texture tables' files of a level: the world's (textures_<kind>.mrpt) and the mobys' (mrp_moby_renderer.h)
std::vector<std::pair<int, std::string>> level_texture_files(int level) {
    static const char* names[3] = {"tfrag", "tie", "shrub"};
    std::vector<std::pair<int, std::string>> out;
    for (int k = 0; k < 3; ++k) {
        const std::string file = level_dir_name(level) + "/textures_" + names[k] + ".mrpt";
        out.emplace_back(k, mods_file("textures", "mrp/world/" + file, world_asset_dir() + "/" + file));  // (a mod's table first)
    }
    if (const std::shared_ptr<const mrpm::MobyAssets> MA = mrpm::moby_assets_for(level))
        for (const auto& t : MA->textures) out.push_back(t);
    return out;
}
// orig: (none) the files read (the level's load, on the preload's thread; or at its first frame drawn)
std::shared_ptr<PreloadedTextures> read_level_textures(int level) {
    const auto t0 = std::chrono::steady_clock::now();
    auto pt = std::make_shared<PreloadedTextures>();
    pt->level = level;
    for (const auto& [table, path] : level_texture_files(level)) {
        if (pt->tables.size() <= static_cast<size_t>(table)) pt->tables.resize(static_cast<size_t>(table) + 1);
        std::string err;
        std::vector<uint8_t> bytes;  // (loose, or the setup's pack: formats/generated_pack.h)
        if (!generated::read(path, bytes)) err = "cannot read " + path;
        else if (formats::read_textures(bytes.data(), bytes.size(), path, pt->tables[static_cast<size_t>(table)], err)) continue;
            std::fprintf(stderr, "[mrpw] no textures %s (table %d: %s)\n", path.c_str(), table, err.c_str());
    }
    pt->ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return pt;
}

namespace {

// orig: (none) (M23) a bucket's texels (load_textures's: palette[CSM1 index] per layer and level) into its Vulkan array image, by one
// copy from the frame's ring
using PackLayers = std::map<std::pair<int, int>, rac::packs::Picture>;
void vk_upload_bucket(const Level& L, Bucket& b, uint32_t layers, const PackLayers& packs) {
    vk::create_image(b.w, b.h, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT, b.img,
                     std::max(1u, layers), 0, VK_IMAGE_VIEW_TYPE_2D_ARRAY, b.levels);
    if (b.img.image == VK_NULL_HANDLE) return;
    size_t total = 0;
    for (uint32_t l = 0; l < b.levels; ++l) total += static_cast<size_t>(std::max(1u, b.w >> l)) * std::max(1u, b.h >> l) * 4 * layers;
    const vk::RingAlloc ra = vk::alloc_ring(std::max<size_t>(total, 16), 16);
    auto csm1 = [](uint32_t i) { return ((i & 0x08) != 0) != ((i & 0x10) != 0) ? i ^ 0x18u : i; };
    std::vector<VkBufferImageCopy> regions;
    size_t at = 0;
    for (size_t layer = 0; layer < b.textures.size(); ++layer) {
        const formats::Texture& t = L.tex[b.textures[layer].first][static_cast<size_t>(b.textures[layer].second)];
        uint32_t pal[256];
        for (uint32_t i = 0; i < 256; ++i) pal[i] = t.palette[csm1(i)];
        for (uint32_t l = 0; l < b.levels; ++l) {
            const uint32_t w = std::max(1u, b.w >> l), h = std::max(1u, b.h >> l);
            uint32_t* px = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(ra.ptr) + at);
            const size_t n = static_cast<size_t>(w) * h;
            if (auto it = packs.find(b.textures[layer]); it != packs.end())
                rac::packs::copy(*it->second, l, w, h, px, false);
            else if (l < t.mips.size() && t.mips[l].size() >= n)
                for (size_t q = 0; q < n; ++q) px[q] = pal[t.mips[l][q]];
            else
                std::memset(px, 0, n * 4);
            VkBufferImageCopy c{};
            c.bufferOffset = ra.offset + at;
            c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, l, static_cast<uint32_t>(layer), 1};
            c.imageExtent = {w, h, 1};
            regions.push_back(c);
            at += n * 4;
        }
    }
    vk::end_rendering();
    vk::transition_image(vk::cmd(), b.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    if (!regions.empty())
        vkCmdCopyBufferToImage(vk::cmd(), ra.buffer, b.img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, static_cast<uint32_t>(regions.size()), regions.data());
    vk::transition_image(vk::cmd(), b.img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

// orig: (none) each texture of the armor files' tables (Ratchet's) that is drawn, its level 0 as RGBA with the GS's alpha
template <typename F>
void armor_textures(const Level& L, F&& each) {
    auto csm1 = [](uint32_t i) { return ((i & 0x08) != 0) != ((i & 0x10) != 0) ? i ^ 0x18u : i; };
    std::vector<uint32_t> px;
    for (size_t k = static_cast<size_t>(mrpm::kTableArmor); k < L.tex.size(); ++k)
        for (size_t i = 0; i < L.tex[k].size(); ++i) {
            if (L.ref[k][i].bucket < 0) continue;
            const formats::Texture& t = L.tex[k][i];
            px.resize(static_cast<size_t>(t.width) * t.height);
            for (size_t q = 0; q < px.size(); ++q) px[q] = t.palette[csm1(t.mips[0][q])];
            each(static_cast<int>(k), static_cast<int>(i), t, px);
        }
}

// orig: (none) the level's textures (the world's, the mobys': read ahead by the level's load, else now) to RGBA (palette[CSM1 index],
// the GS's 0..0x80 alpha kept) in one texture array per size, every mip (rac1's load_textures)
void load_textures(Level& L) {
    std::map<std::pair<uint32_t, uint32_t>, int> by_size;
    std::shared_ptr<PreloadedTextures> pt = scene_preloaded_textures(L.id);
    L.preloaded = pt != nullptr;
    if (!pt) pt = read_level_textures(L.id);
    L.ms_read = pt->ms;
    const auto t0 = std::chrono::steady_clock::now();
    L.tex = std::move(pt->tables);
    if (L.tex.size() < 3) L.tex.resize(3);
    materials_sheet(L.id, L.tex);
    PackLayers packs;
    rac::packs::Batch batch("scene", L.id, 96u << 20, 100);
    if (batch)
        for (const auto& table : L.tex)
            for (const auto& t : table) batch.add(t);
    L.ref.assign(L.tex.size(), {});
    for (size_t k = 0; k < L.tex.size(); ++k) {
        L.ref[k].assign(L.tex[k].size(), TexRef{});
        for (size_t i = 0; i < L.tex[k].size(); ++i) {
            const formats::Texture& t = L.tex[k][i];
            if (t.width == 0 || t.height == 0 || t.mips.empty() || t.mips[0].size() < static_cast<size_t>(t.width) * t.height) continue;
            auto rep = batch.get(t);
            if (rep) packs[{static_cast<int>(k), static_cast<int>(i)}] = rep;
            const auto width = rep ? rep->w : t.width, height = rep ? rep->h : t.height;
            auto [it, fresh] = by_size.insert({{width, height}, static_cast<int>(L.buckets.size())});
            if (fresh) {
                Bucket b;
                b.w = width;
                b.h = height;
                L.buckets.push_back(b);
            }
            Bucket& b = L.buckets[static_cast<size_t>(it->second)];
            L.ref[k][i].bucket = it->second;
            L.ref[k][i].layer = static_cast<uint32_t>(b.textures.size());
            L.ref[k][i].mips = static_cast<uint32_t>(std::min<size_t>(t.mips.size(), 4));
            {  // (host, RAC3_PERF_OPAQUE: rac1's) every texel of the levels sampled (the palette's CSM1 entries, as uploaded below) with alpha >= 0x80
                auto csm1 = [](uint32_t c) { return ((c & 0x08) != 0) != ((c & 0x10) != 0) ? c ^ 0x18u : c; };
                bool pal_opq[256];
                for (uint32_t c = 0; c < 256; ++c) pal_opq[c] = (t.palette[csm1(c)] >> 24) >= 0x80u;
                bool opq = true;
                for (uint32_t l = 0; opq && l < L.ref[k][i].mips; ++l) {
                    const size_t n = static_cast<size_t>(std::max(1u, t.width >> l)) * std::max(1u, t.height >> l);
                    if (l >= t.mips.size() || t.mips[l].size() < n) {
                        opq = false;
                        break;
                    }
                    const uint8_t* mip = t.mips[l].data();
                    for (size_t q = 0; q < n && opq; ++q) opq = pal_opq[mip[q]];
                }
                L.ref[k][i].opaque = opq;
            }
            if (rep) {
                L.ref[k][i].opaque = rep->opaque;
                L.ref[k][i].mips = static_cast<uint32_t>(std::min<size_t>(rep->mips.size(), 4));
            }
            b.textures.push_back({static_cast<int>(k), static_cast<int>(i)});
            b.levels = std::max<uint32_t>(b.levels, L.ref[k][i].mips);
        }
    }
    auto csm1 = [](uint32_t i) { return ((i & 0x08) != 0) != ((i & 0x10) != 0) ? i ^ 0x18u : i; };
    std::vector<uint32_t> px;
    for (Bucket& b : L.buckets) {
        uint32_t maxl = 1;
        while ((b.w >> maxl) > 0 && (b.h >> maxl) > 0 && maxl < b.levels) ++maxl;
        b.levels = std::max(1u, std::min(b.levels, maxl));
        const uint32_t layers = static_cast<uint32_t>(b.textures.size());
        if (vk::is_active()) {  // (M23) the same texels into an array image
            vk_upload_bucket(L, b, layers, packs);
            continue;
        }
        glGenTextures(1, &b.tex);
        glBindTexture(GL_TEXTURE_2D_ARRAY, b.tex);
        for (uint32_t l = 0; l < b.levels; ++l)
            glTexImage3D(GL_TEXTURE_2D_ARRAY, static_cast<GLint>(l), GL_RGBA8, static_cast<GLsizei>(std::max(1u, b.w >> l)), static_cast<GLsizei>(std::max(1u, b.h >> l)),
                         static_cast<GLsizei>(layers), 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_BASE_LEVEL, 0);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, static_cast<GLint>(b.levels) - 1);
        for (size_t layer = 0; layer < b.textures.size(); ++layer) {
            const formats::Texture& t = L.tex[b.textures[layer].first][static_cast<size_t>(b.textures[layer].second)];
            uint32_t pal[256];
            for (uint32_t i = 0; i < 256; ++i) pal[i] = t.palette[csm1(i)];
            for (uint32_t l = 0; l < b.levels; ++l) {
                const uint32_t w = std::max(1u, b.w >> l), h = std::max(1u, b.h >> l);
                px.assign(static_cast<size_t>(w) * h, 0u);
                if (auto it = packs.find(b.textures[layer]); it != packs.end())
                    rac::packs::copy(*it->second, l, w, h, px.data(), false);
                else if (l < t.mips.size() && t.mips[l].size() >= static_cast<size_t>(w) * h)
                    for (size_t q = 0; q < px.size(); ++q) px[q] = pal[t.mips[l][q]];
                glTexSubImage3D(GL_TEXTURE_2D_ARRAY, static_cast<GLint>(l), 0, 0, static_cast<GLint>(layer), static_cast<GLsizei>(w), static_cast<GLsizei>(h), 1, GL_RGBA,
                                GL_UNSIGNED_BYTE, px.data());
            }
        }
    }
    if (!vk::is_active()) glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    L.own_buckets = L.buckets.size();
    if (skins::dumping())  // (testing, skins.h)
        armor_textures(L, [](int table, int i, const formats::Texture& t, const std::vector<uint32_t>& px) { skins::dump(table - mrpm::kTableArmor, i, t.width, t.height, px.data()); });
    L.ms_upload = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::fprintf(stderr, "[mrpw] level %d's textures: %zu tables, %zu arrays; read in %.0f ms (%s), made and uploaded in %.0f ms\n", L.id, L.tex.size(), L.buckets.size(),
                 L.ms_read, L.preloaded ? "ahead, at the level's load" : "now", L.ms_upload);
}

void free_buckets(Level& L, size_t from) {
    for (size_t i = from; i < L.buckets.size(); ++i) {
        Bucket& b = L.buckets[i];
        if (b.img.image != VK_NULL_HANDLE) vk::destroy_image(b.img);  // (M23)
        if (b.tex != 0) glDeleteTextures(1, &b.tex);
    }
    L.buckets.resize(std::min(from, L.buckets.size()));
}
void free_level(Level& L) {
    free_buckets(L, 0);
    L = Level{};
}

// orig: (none) the array of a skin's textures of one size, every mip the draws can ask for. False: no memory for it
bool upload_skin_bucket(Bucket& b, const std::vector<std::shared_ptr<const skins::Texture>>& layers) {
    const uint32_t n = static_cast<uint32_t>(layers.size());
    if (vk::is_active()) {
        vk::create_image(b.w, b.h, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT, b.img, n, 0,
                         VK_IMAGE_VIEW_TYPE_2D_ARRAY, b.levels);
        if (b.img.image == VK_NULL_HANDLE) return false;
        size_t total = 0;
        for (uint32_t l = 0; l < b.levels; ++l) total += layers[0]->mips[l].size() * 4 * n;
        const vk::RingAlloc ra = vk::alloc_ring(std::max<size_t>(total, 16), 16);
        if (ra.ptr == nullptr) return vk::destroy_image(b.img), false;
        std::vector<VkBufferImageCopy> regions;
        size_t at = 0;
        for (uint32_t layer = 0; layer < n; ++layer)
            for (uint32_t l = 0; l < b.levels; ++l) {
                const std::vector<uint32_t>& px = layers[layer]->mips[l];
                std::memcpy(static_cast<uint8_t*>(ra.ptr) + at, px.data(), px.size() * 4);
                VkBufferImageCopy c{};
                c.bufferOffset = ra.offset + at;
                c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, l, layer, 1};
                c.imageExtent = {std::max(1u, b.w >> l), std::max(1u, b.h >> l), 1};
                regions.push_back(c);
                at += px.size() * 4;
            }
        vk::end_rendering();
        vk::transition_image(vk::cmd(), b.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        vkCmdCopyBufferToImage(vk::cmd(), ra.buffer, b.img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, static_cast<uint32_t>(regions.size()), regions.data());
        vk::transition_image(vk::cmd(), b.img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        return true;
    }
    glGenTextures(1, &b.tex);
    glBindTexture(GL_TEXTURE_2D_ARRAY, b.tex);
    for (uint32_t l = 0; l < b.levels; ++l) {
        const GLsizei w = static_cast<GLsizei>(std::max(1u, b.w >> l)), h = static_cast<GLsizei>(std::max(1u, b.h >> l));
        glTexImage3D(GL_TEXTURE_2D_ARRAY, static_cast<GLint>(l), GL_RGBA8, w, h, static_cast<GLsizei>(n), 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        for (uint32_t layer = 0; layer < n; ++layer)
            glTexSubImage3D(GL_TEXTURE_2D_ARRAY, static_cast<GLint>(l), 0, 0, static_cast<GLint>(layer), w, h, 1, GL_RGBA, GL_UNSIGNED_BYTE, layers[layer]->mips[l].data());
    }
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, static_cast<GLint>(b.levels) - 1);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    return true;
}

// orig: (none) once a frame, before its draws: the worn skin's textures made and uploaded when it or the level changed, the one
// before let go. A skin's texture keeps its original's `opaque` and never more mips than it, so what the scene sorted and kept by
// them holds. The campaign's levels and the vid-comics only: the multiplayer's (40 and on) have more than one Ratchet
void wear_skin(Level& L) {
    const int skin = L.id < 40 ? skins::worn() : -1;
    if (skin == L.skin) return;
    L.skin = skin;
    L.skin_ref.clear();
    free_buckets(L, L.own_buckets);
    if (skin < 0) return;
    std::map<std::pair<uint32_t, uint32_t>, std::vector<std::pair<std::pair<int, int>, std::shared_ptr<const skins::Texture>>>> by_size;
    armor_textures(L, [&](int table, int i, const formats::Texture& t, const std::vector<uint32_t>& px) {
        const bool opaque = L.ref[static_cast<size_t>(table)][static_cast<size_t>(i)].opaque;
        if (auto s = skins::texture(skin, t.width, t.height, px.data(), opaque)) by_size[{s->w, s->h}].push_back({{table, i}, std::move(s)});
    });
    for (auto& [size, list] : by_size) {
        Bucket b;
        b.w = size.first;
        b.h = size.second;
        std::vector<std::shared_ptr<const skins::Texture>> layers;
        std::map<std::pair<int, int>, TexRef> refs;
        for (const auto& [at, t] : list) {
            // (the same picture in several armor files: one layer)
            const auto same = std::find(layers.begin(), layers.end(), t);
            TexRef r = L.ref[static_cast<size_t>(at.first)][static_cast<size_t>(at.second)];
            r.bucket = static_cast<int>(L.buckets.size());
            r.layer = static_cast<uint32_t>(same - layers.begin());
            r.mips = std::min<uint32_t>(r.mips, static_cast<uint32_t>(t->mips.size()));
            b.levels = std::max(b.levels, r.mips);
            if (same == layers.end()) layers.push_back(t);
            refs[at] = r;
        }
        if (!upload_skin_bucket(b, layers)) continue;  // (the original's stay)
        L.buckets.push_back(std::move(b));
        L.skin_ref.merge(refs);
    }
    std::fprintf(stderr, "[skins] level %d: %s changes %zu of Ratchet's textures\n", L.id, skins::name(skin).c_str(), L.skin_ref.size());
}

// ---- the shaders ---------------------------------------------------------------------------------------------------------------

// The replica's vertex of a kicked one (gs_emu.cpp packed / vertex_kick: the XYOFFSET off; gs_draw.cpp mk: the colour's bytes / 255
// in the drawing thread's rounding, the window depth in double then a float toward zero; the replica's vertex shader on values the
// compiler cannot see through: the same position) - as the batch MRP's programs (src/mrp/shrub_mrp.cpp) make it.
const char* kVsHead = R"(#version 460 core
layout(std430, binding = 0) readonly buffer Tpl { uint tw[]; };
layout(std430, binding = 1) readonly buffer Rec { uint rw[]; };
layout(std430, binding = 2) readonly buffer Strm { uint sv[]; };
layout(std430, binding = 3) readonly buffer Tfv { uint tv[]; };
uniform vec2 uOff;
uniform uint uLaunder;
uniform float uByte[256];
uniform int uDepthMode;
uniform vec4 uDepthAB;
uniform vec2 uFb;
uniform int uRt;
uniform float uScaleX;
uniform int uFlat;
// (M6) projection 0 (render_view.h): the GL projection the host builds from the game's view; its NDC over the VU's, and the vertex's w
uniform int uProj;
uniform vec2 uNdc;
float gW = 1.0;
// a draw command's own words (per run: the command's baseInstance names them): the template's words, the record, the run's first corner
layout(std430, binding = 4) readonly buffer Desc { uvec4 dsc[]; };
int uKv, uLw, uPos, uUv, uRec, uFirst, uDyn, uDynAt;
#ifdef MRP_CAST
// (M34, RAC3_PERF_CASTER_REPLAY) the casters' vertices of the frame (shrub, tie, moby runs): per vertex four words of four (sh_store) -
// written by the frame's first caster pass, read by the others and by the world's lit passes (kVsReplay, kVsReplayW); the run's first
// slot its command's word b.w
layout(std430, binding = 5) buffer Wpc { uvec4 wpc[]; };
int uSlot;
#endif
void load_desc() {
    uvec4 a = dsc[2 * gl_BaseInstance], b = dsc[2 * gl_BaseInstance + 1];
    uKv = int(a.x);
    uLw = int(a.y);
    uPos = int(a.y);
    uUv = int(a.z);
    uRec = int(a.w);
    uFirst = int(b.x);
    uDyn = int(b.y);
    uDynAt = int(b.z);
#ifdef MRP_CAST
    uSlot = int(b.w);
#endif
}
noperspective out vec4 vColor;
noperspective out vec3 vTex;
noperspective out float vFog;
flat out vec4 vClamp;
invariant gl_Position;
)";
const char* kVsEmit = R"(
void emit(uint X, uint Y, uint z, uint fog, uint c, float s, float t, float q) {
    precise float x = (float(X & 0xffffu) - uOff.x) / 16.0;
    precise float y = (float(Y & 0xffffu) - uOff.y) / 16.0;
    if (q == 0.0) q = 1.0;
    vColor = vec4(uByte[c & 0xffu], uByte[(c >> 8) & 0xffu], uByte[(c >> 16) & 0xffu], uByte[c >> 24]);
    vTex = vec3(s, t, q);
    vFog = float(fog);
    vClamp = vec4(1.0, 1.0, float(uLaunder), float(uLaunder));
    float d = 0.5;
    if (uDepthMode == 2) d = vu_rt_depth(uDepthAB.x, z);
    else if (uDepthMode != 0) d = clamp((uDepthAB.x + uDepthAB.y) + (uDepthAB.z + uDepthAB.w) * float(z), 0.0, 1.0);  // (a DepthMap: no caller gives one)
    vec2 aPos = vec2(uintBitsToFloat(floatBitsToUint(x) ^ uLaunder), uintBitsToFloat(floatBitsToUint(y) ^ uLaunder));
    float aDepth = uintBitsToFloat(floatBitsToUint(d) ^ uLaunder);
    float yy = uRt != 0 ? aPos.y / uFb.y * 2.0 - 1.0 : 1.0 - aPos.y / uFb.y * 2.0;
    vec4 p = vec4((aPos.x / uFb.x * 2.0 - 1.0) * uScaleX, yy, aDepth * 2.0 - 1.0, 1.0);
    if (uProj == 0) {  // (projection 0: the host's projection of the view point, its w the vertex's view depth; the GS's interpolation kept)
        // (w a power of two: x w / w, z w / w exact, the screen point and the shared depth the very values the replica's own 3D has)
        float w = (gW > 1e-30 && gW < 1e30) ? exp2(round(log2(gW))) : 1.0;
        p = vec4(p.x * uNdc.x * w, p.y * uNdc.y * w, p.z * w, w);
    }
#ifdef MRP_LIT
    sh_vertex(X, Y, z, p);  // (M12, the lit programs: mrp_lighting.h)
#endif
    gl_Position = p;
}
#if defined(MRP_CAST) && !defined(MRP_REPLAY)
// (M34) the vertex kept for the frame's other caster passes (kVsReplay) and the world's lit passes (kVsReplayW): its world point,
// whether its triangle is dropped; its colour word both ways (its own, its triangle's first corner's: uFlat's two choices), S T Q's
// words; emit's X Y Z F; gW
void sh_store(uint drop, uint c_own, uint c_flat, uint s, uint t, uint q, uint X, uint Y, uint z, uint f) {
    int i = 4 * (uSlot + gl_VertexID - uFirst);
    wpc[i] = uvec4(floatBitsToUint(gShWp), drop);
    wpc[i + 1] = uvec4(c_own, c_flat, s, t);
    wpc[i + 2] = uvec4(q, X, Y, z);
    wpc[i + 3] = uvec4(f, floatBitsToUint(gW), 0u, 0u);
}
#endif
)";
// a GS stream's vertex (SceneFrame::sverts: X Y Z F, S T Q, RGBA; the flat triangles' colours made by the CPU)
const char* kVsStream = R"(
void main() {
    int b = gl_VertexID * 8;
#ifdef MRP_LIT
#endif
    emit(sv[b], sv[b + 1], sv[b + 2], sv[b + 3], sv[b + 7], uintBitsToFloat(sv[b + 4]), uintBitsToFloat(sv[b + 5]), uintBitsToFloat(sv[b + 6]));
}
)";
// the compute program's vertex (mrp_tfrag_gpu.h TfragGpuVertex: XYZF2's words at 4..7, S T Q at 8..10, RGBA at 12)
const char* kVsTfrag = R"(
void main() {
    int b = gl_VertexID * 18;
    gW = abs(uintBitsToFloat(tv[b + 3]));
    emit(tv[b + 4], tv[b + 5], (tv[b + 6] >> 4) & 0xffffffu, (tv[b + 7] >> 4) & 0xffu, tv[b + 12], uintBitsToFloat(tv[b + 8]), uintBitsToFloat(tv[b + 9]),
         uintBitsToFloat(tv[b + 10]));
}
)";
// shrub A's instance draw (micro 0x063; shrub_mrp.cpp's model): the rows on the position (0x07a..0x07d), Q from its vertex's w,
// STQ = (s t h) Q, XYZF2 = FTOI4(P Q), F the instance's; the colour the instance's (its alpha the instance's)
const char* kVsShrub = R"(
void xform(int rec, uint v, out uint o[4]) {
    int a = uPos + int(v) * 4;
    uint x = tw[a], y = tw[a + 1], z = tw[a + 2];
    for (int l = 0; l < 4; ++l) {
        uint acc = vu_mulr(rw[rec + 12 + l], 0x3f800000u);
        acc = vu_madd(acc, rw[rec + l], x);
        acc = vu_madd(acc, rw[rec + 4 + l], y);
        o[l] = vu_madd(acc, rw[rec + 8 + l], z);
    }
}
void main() {
    load_desc();
    uint k = tw[uKv + int(tw[gl_VertexID])];
    int rec = uRec;
    uint P[4], W[4];
    xform(rec, k & 0xffu, P);
    xform(rec, (k >> 8) & 0xffu, W);
    uint q = floatBitsToUint(vu_div(0x3f800000u, W[3]));
    int u = uUv + int((k >> 16) & 0xffu) * 4;
    uint s = vu_mulr(tw[u], q), t = vu_mulr(tw[u + 1], q), h = vu_mulr(tw[u + 2], q);
    uint X = vu_ftoi4(vu_mulr(P[0], q)), Y = vu_ftoi4(vu_mulr(P[1], q)), Z = vu_ftoi4(vu_mulr(P[2], q));
    gW = abs(uintBitsToFloat(W[3]));
    int c0 = uFirst + (gl_VertexID - uFirst) / 3 * 3;  // (the triangle's first corner)
    uint c = rw[rec + 16 + int((uFlat != 0 ? tw[uKv + int(tw[c0 + 2])] : k) >> 24)];
    emit(X, Y, (Z >> 4) & 0xffffffu, rw[rec + 40], c, uintBitsToFloat(s), uintBitsToFloat(t), uintBitsToFloat(h));
#ifdef MRP_CAST
    sh_store(0u, rw[rec + 16 + int(k >> 24)], rw[rec + 16 + int(tw[uKv + int(tw[c0 + 2])] >> 24)], s, t, h, X, Y, (Z >> 4) & 0xffffffu, rw[rec + 40]);
#endif
}
)";
// tie A's instance draw (RAC3's program: tie_mrp.cpp's model, its culling 0x002 in the vertex shader)
const char* kVsTie = R"(
int R;
uint vu_addr(uint a, uint b) { return vu_res(vu_add(vu_cop(a), vu_cop(b))); }
uint lwv(uint s, int l) {
    if (uDyn != 0) return rw[R + uDynAt + int(s - 1u) * 3 + l];
    return tw[uLw + int(s - 1u) * 3 + l];
}
void pos_of(uint s, uint pm, out uint p[3]) {
    for (int l = 0; l < 3; ++l) p[l] = pm == 0u ? lwv(s, l) : vu_addr(vu_mulr(lwv(s - 1u, l), rw[R + 16]), lwv(s, l));
}
void xform(uint p[3], out uint P[4]) {
    for (int l = 0; l < 4; ++l) {
        uint acc = vu_mulr(rw[R + 12 + l], 0x3f800000u);
        acc = vu_madd(acc, rw[R + l], p[0]);
        acc = vu_madd(acc, rw[R + 4 + l], p[1]);
        P[l] = vu_madd(acc, rw[R + 8 + l], p[2]);
    }
}
uint qof(uint s, uint pm);
void xy_of(uint kv, out uint X, out uint Y) {
    int ko = uKv + int(kv) * 5;
    uint d0 = tw[ko];
    uint pos = d0 & 0x7fffu, pm = (d0 >> 15) & 1u, qs = (d0 >> 16) & 0x7fffu, qm = d0 >> 31;
    uint p[3];
    pos_of(pos, pm, p);
    uint P[4];
    xform(p, P);
    uint q = (qs == pos && qm == pm) ? floatBitsToUint(vu_div(0x3f800000u, P[3])) : qof(qs, qm);
    X = vu_ftoi4(vu_mulr(P[0], q));
    Y = vu_ftoi4(vu_mulr(P[1], q));
}
uint itof4w(uint w) {
    int i = int(w);
    uint m = i < 0 ? uint(-i) : uint(i);
    int b = findMSB(m);
    if (b > 23) m &= ~((1u << uint(b - 23)) - 1u);
    float f = float(m) * 0.0625;
    return floatBitsToUint(i < 0 ? -f : f);
}
uint subw(uint a, uint b) { return vu_res(vu_add(vu_cop(a), -vu_cop(b))); }
bool culled(uint kc) {
    int ko = uKv + int(kc) * 5;
    uint c3 = tw[ko + 3];
    if ((c3 & 1u) == 0u) return false;
    uint c4 = tw[ko + 4];
    uint xa, ya, xb, yb, xc, yc;
    xy_of(c4 & 0xffffu, xa, ya);
    xy_of(c4 >> 16, xb, yb);
    xy_of(kc, xc, yc);
    uint e1x = subw(itof4w(xb), itof4w(xa)), e1y = subw(itof4w(yb), itof4w(ya));
    uint e2x = subw(itof4w(xc), itof4w(xb)), e2y = subw(itof4w(yc), itof4w(yb));
    float m1 = vu_mul(vu_cop(e1x), vu_cop(e2y)), m2 = vu_mul(vu_cop(e2x), vu_cop(e1y));
    float pr = (c3 & 2u) != 0u ? vu_add(m2, -m1) : vu_add(m1, -m2);  // (the cross product's z: OPMULA, OPMSUB)
    uint pat = ((floatBitsToUint(pr) & 0x80000000u) != 0u ? 0x20u : 0u) | (pr == 0.0 ? 0x02u : 0u);
    uint cs = rw[R + 19], ew = c3 >> 16;
    return pat == ((((cs | ew) & 0xffffu) - ((cs & ew) & 0xffffu)) & 0xffffu);
}
uint qof(uint s, uint pm) {
    if (s == 0u) return rw[R + 18];
    uint p[3];
    pos_of(s, pm, p);
    uint P[4];
    xform(p, P);
    return floatBitsToUint(vu_div(0x3f800000u, P[3]));
}
void main() {
    load_desc();
    R = uRec;
    uint kv = tw[gl_VertexID];
    int ko = uKv + int(kv) * 5;
    uint d0 = tw[ko], d1 = tw[ko + 1];
    uint pos = d0 & 0x7fffu, pm = (d0 >> 15) & 1u, qs = (d0 >> 16) & 0x7fffu, qm = d0 >> 31;
    uint q1s = d1 & 0x7fffu, q1m = (d1 >> 15) & 1u, uv = d1 >> 16;
    uint p[3];
    pos_of(pos, pm, p);
    uint P[4];
    xform(p, P);
    uint q = (qs == pos && qm == pm) ? floatBitsToUint(vu_div(0x3f800000u, P[3])) : qof(qs, qm);
    uint X = vu_ftoi4(vu_mulr(P[0], q));
    uint Y = vu_ftoi4(vu_mulr(P[1], q));
    uint Z = vu_ftoi4(vu_mulr(P[2], q));
    gW = abs(uintBitsToFloat(P[3]));
    uint f = rw[R + 17];
    uint q1 = (q1s == qs && q1m == qm) ? q : qof(q1s, q1m);
    uint s = vu_mulr(lwv(uv, 0), q1), t = vu_mulr(lwv(uv, 1), q1), h = vu_mulr(lwv(uv, 2), q1);
    int c0 = uFirst + (gl_VertexID - uFirst) / 3 * 3;
    uint cs = uFlat != 0 ? tw[uKv + int(tw[c0 + 2]) * 5 + 2] : tw[ko + 2];
    bool drop = culled(tw[c0 + 2]);
    uint c = rw[R + 20 + int(cs - 1u)];
    emit(X, Y, (Z >> 4) & 0xffffffu, (f >> 4) & 0xffu, c, uintBitsToFloat(s), uintBitsToFloat(t), uintBitsToFloat(h));
    if (drop) gl_Position = vec4(2.0, 2.0, 2.0, 1.0);  // (ADC: outside the clip volume, the triangle not drawn)
#ifdef MRP_CAST
    sh_store(drop ? 1u : 0u, rw[R + 20 + int(tw[ko + 2] - 1u)], rw[R + 20 + int(tw[uKv + int(tw[c0 + 2]) * 5 + 2] - 1u)], s, t, h, X, Y, (Z >> 4) & 0xffffffu,
             (f >> 4) & 0xffu);
#endif
}
)";

// (M34, RAC3_PERF_CASTER_REPLAY) a caster pass after the frame's first: a shrub / tie / moby vertex from what the first pass kept
// (sh_store) - its world point into the light's clip space as sh_vertex puts it (1 a cascade, 2 a cube face: the same product), its
// triangle dropped as the first pass dropped it, the moby's Shadow Distance as kMobyVsMain tests it; the alpha-tested casters' fragment
// inputs (the colour, S T Q, the clamp) as emit makes them. No VU arithmetic: the expensive part of the casters' vertices done once
const char* kVsReplay = R"(
void main() {
    load_desc();
    int i = 4 * (uSlot + gl_VertexID - uFirst);
    uvec4 a = wpc[i], b = wpc[i + 1], e = wpc[i + 2];
    vec3 wp = uintBitsToFloat(a.xyz);
    uint c = uFlat != 0 ? b.y : b.x;
    float q = uintBitsToFloat(e.x);
    if (q == 0.0) q = 1.0;
    vColor = vec4(uByte[c & 0xffu], uByte[(c >> 8) & 0xffu], uByte[(c >> 16) & 0xffu], uByte[c >> 24]);
    vTex = vec3(uintBitsToFloat(b.z), uintBitsToFloat(b.w), q);
    vFog = 0.0;
    vClamp = vec4(1.0, 1.0, float(uLaunder), float(uLaunder));
    vShW = vec4(wp, 1.0);
    vShKind = MRP_KIND;
    vec4 p = uShLight * vec4(wp, 1.0);
    if (a.w != 0u) p = vec4(2.0, 2.0, 2.0, 1.0);
#if MRP_KIND == 4
    if (uShPass == 1 && uShMobyDist > 0.0 && abs(uintBitsToFloat(rw[uRec + 15])) > uShMobyDist) p = vec4(2.0, 2.0, 2.0, 1.0);
#endif
    gl_Position = p;
}
)";
// (M34, RAC3_PERF_CASTER_REPLAY) the world's lit passes (Graphics Enhanced) of a shrub / tie / moby run the frame's first caster pass
// drew: its vertices as that pass kept them (sh_store), through emit as the kind's own main hands them over - the same values, the same
// emit and sh_vertex - and the tie's culling's drop; no VU arithmetic (each split batch draws its runs twice: the Z, then the colour)
const char* kVsReplayW = R"(
void main() {
    load_desc();
    int i = 4 * (uSlot + gl_VertexID - uFirst);
    uvec4 a = wpc[i], b = wpc[i + 1], e = wpc[i + 2], g = wpc[i + 3];
    gW = uintBitsToFloat(g.y);
    emit(e.y, e.z, e.w, g.x, uFlat != 0 ? b.y : b.x, uintBitsToFloat(b.z), uintBitsToFloat(b.w), uintBitsToFloat(e.x));
    if (a.w != 0u) gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
}
)";

// (M41, Vulkan, RAC3_PERF_MERGE_DRAWS) kVsReplay (shrub, tie: no record read) for a subrange's runs drawn as one draw: the slot the
// vertex index, as kVsReplayWM's
const char* kVsReplayM = R"(
void main() {
    int i = 4 * gl_VertexID;
    uvec4 a = wpc[i], b = wpc[i + 1], e = wpc[i + 2];
    vec3 wp = uintBitsToFloat(a.xyz);
    uint c = uFlat != 0 ? b.y : b.x;
    float q = uintBitsToFloat(e.x);
    if (q == 0.0) q = 1.0;
    vColor = vec4(uByte[c & 0xffu], uByte[(c >> 8) & 0xffu], uByte[(c >> 16) & 0xffu], uByte[c >> 24]);
    vTex = vec3(uintBitsToFloat(b.z), uintBitsToFloat(b.w), q);
    vFog = 0.0;
    vClamp = vec4(1.0, 1.0, float(uLaunder), float(uLaunder));
    vShW = vec4(wp, 1.0);
    vShKind = MRP_KIND;
    vec4 p = uShLight * vec4(wp, 1.0);
    if (a.w != 0u) p = vec4(2.0, 2.0, 2.0, 1.0);
    gl_Position = p;
}
)";
// (M41, Vulkan, RAC3_PERF_MERGE_DRAWS) kVsReplayW for a subrange's runs drawn as one draw: the runs' kept vertices are consecutive
// slots (assign_slots: a run's first slot the one after the run before's last), so the merged draw's vertex index - from the first
// run's slot - is the slot itself. The same words read, the same emit: the same vertices, the triangles in the same order
const char* kVsReplayWM = R"(
void main() {
    int i = 4 * gl_VertexID;
    uvec4 a = wpc[i], b = wpc[i + 1], e = wpc[i + 2], g = wpc[i + 3];
    gW = uintBitsToFloat(g.y);
    emit(e.y, e.z, e.w, g.x, uFlat != 0 ? b.y : b.x, uintBitsToFloat(b.z), uintBitsToFloat(b.w), uintBitsToFloat(e.x));
    if (a.w != 0u) gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
}
)";

// The GS's fragment side: the replica's fragment shader (gs_draw.cpp FS: the texture functions, the alpha test and its fail modes
// by two passes - uPass 0 the colour, 1 the Z -, the GS's mip level from Q, the fog, the render target's raw alpha and the blend's
// source alpha), its texture the level's (an array layer, the level the GS picks sampled with MMAG's filter at level 0 and MMIN's
// below, as the replica's level textures)
const char* kFs = R"(#version 460 core
noperspective in vec4 vColor;
noperspective in vec3 vTex;
noperspective in float vFog;
flat in vec4 vClamp;
uniform sampler2DArray uArr;
uniform float uLayer;
uniform int uWhite;
uniform int uFge;
uniform vec3 uFogCol;
uniform int uTme, uTfx, uTcc, uAte, uAtst, uAref, uAfail, uRt;
uniform int uPass;
uniform int uCheck;  // (host, RAC3_PERF_OPAQUE=2) the alpha test's failing pixels only (counted)
uniform int uMipN, uMipLcm, uMipMxl;
uniform float uMipK, uMipL;
uniform int uMipFull;  // (M7, Options > Graphics > Texture Detail: Full) the GPU's own mip choice (its LOD from the derivatives), over the
                       // levels the texture has (uMipN: the array's levels past them are another texture's or none)
layout(location = 0, index = 0) out vec4 FragColor;
layout(location = 0, index = 1) out vec4 FragFactor;
void main() {
#ifdef MRP_LIT
    sh_prepare();  // (M12, the lit programs: mrp_lighting.h; in uniform control flow, the derivatives)
#endif
#ifdef MRP_PX
    vShNormal = vShNormalP / vShW.w;  // (Per-Pixel Lighting: the engine's, on the face's normal and point of sh_prepare)
    px_world();
#endif
    vec4 c = vColor;
#ifdef MRP_MAT
    vec3 c_game = c.rgb;  // (the game's vertex colour: what the materials, mrp_materials.h, take as the original's light)
#endif
#ifdef MRP_LIT
    if (uShPass == 0) c.rgb = sh_apply(c.rgb);
#endif
    vec4 o = c;
    if (uTme != 0) {
        vec2 st = vTex.xy / vTex.z;
        vec4 t;
        if (uWhite != 0) {
            t = vec4(128.0 / 255.0);
        } else {
            int idx = 0;
            if (uMipN > 0) {
                float lod = uMipLcm != 0 ? uMipK : log2(1.0 / max(abs(vTex.z), 1e-20)) * uMipL + uMipK;
                int level = lod <= 0.0 ? 0 : min(int(floor(lod + 0.5)), uMipMxl);
                idx = clamp(level, 0, uMipN);
            }
#ifdef MRP_MAT
            st = sh_mat_uv(st, uint(uMatSlot));
#endif
            if (vClamp.x <= vClamp.z) st = clamp(st, vClamp.xy, vClamp.zw);
            if (uMipFull != 0) t = textureLod(uArr, vec3(st, uLayer), clamp(textureQueryLod(uArr, st).y, 0.0, float(uMipN)));
            else t = textureLod(uArr, vec3(st, uLayer), float(idx));
        }
        if (uTfx == 0) { o.rgb = t.rgb * c.rgb * (255.0 / 128.0); o.a = uTcc != 0 ? t.a * c.a * (255.0 / 128.0) : c.a; }
        else if (uTfx == 1) { o.rgb = t.rgb; o.a = uTcc != 0 ? t.a : c.a; }
        else if (uTfx == 2) { o.rgb = t.rgb * c.rgb * (255.0 / 128.0) + c.a; o.a = uTcc != 0 ? t.a + c.a : c.a; }
        else { o.rgb = t.rgb * c.rgb * (255.0 / 128.0) + c.a; o.a = uTcc != 0 ? t.a : c.a; }
#ifdef MRP_MAT
        {   // (rac1's: the glow, then the material, on the texel lit; orig: the texel as the original's lighting shows it)
            uint slot = uint(uMatSlot);
            vec3 orig = uTfx == 1 ? t.rgb : t.rgb * c_game * (255.0 / 128.0) + (uTfx >= 2 ? c.a : 0.0);
            o.rgb = sh_emissive(o.rgb, orig, t.rgb, slot);
            o.rgb = sh_material(o.rgb, orig, t.rgb, uTfx == 1 ? vec3(1.0) : c.rgb * (255.0 / 128.0), slot);
            o = sh_glass(o, slot);
        }
#endif
    }
    o = clamp(o, 0.0, 1.0);
#ifdef MRP_LIT
    if (sh_dbg.x >= 0.0) o = sh_dbg;
#endif
    if (uFge != 0) {
        float f = vFog / 255.0;
        o.rgb = o.rgb * f + uFogCol * (1.0 - f);
    }
    float a = o.a * 255.0;
    bool pass = true;
    if (uAte != 0) {
        if (uAtst == 0) pass = false;
        else if (uAtst == 2) pass = a < float(uAref);
        else if (uAtst == 3) pass = a <= float(uAref);
        else if (uAtst == 4) pass = abs(a - float(uAref)) < 0.5;
        else if (uAtst == 5) pass = a >= float(uAref);
        else if (uAtst == 6) pass = a > float(uAref);
        else if (uAtst == 7) pass = abs(a - float(uAref)) >= 0.5;
        if (!pass && uPass == 0 && (uAfail == 0 || uAfail == 2)) discard;
        if (!pass && uPass == 1 && uAfail != 2) discard;
    }
    if (uCheck != 0 && pass) discard;
#ifdef MRP_LIT
    if (uShPass != 0) {  // (a caster: its alpha test's cut-outs, depth only)
        if (!pass) discard;
        FragColor = vec4(0.0);
        FragFactor = vec4(0.0);
        return;
    }
#endif
    FragColor = uRt != 0 ? o : vec4(o.rgb, min(o.a * (255.0 / 128.0), 1.0));
    FragFactor = vec4(min(o.a * (255.0 / 128.0), 1.0));
}
)";

enum Prog { kProgStream = 0, kProgTfrag = 1, kProgShrub = 2, kProgTie = 3, kProgMoby = 4, kProgs = 5 };
struct Locs {
    GLint off, launder, byte, depth_mode, depth_ab, fb, rt, scale_x, flat, proj, ndc;
    GLint layer, white, fge, fog_col, tme, tfx, tcc, ate, atst, aref, afail, pass, mip_n, mip_lcm, mip_mxl, mip_k, mip_l, mip_full, check;
};
// (GL 4.3: the loader here is 3.3's)
using PfnMultiDrawArraysIndirect = void(APIENTRYP)(GLenum, const void*, GLsizei, GLsizei);
using PfnMultiDrawElementsIndirect = void(APIENTRYP)(GLenum, GLenum, const void*, GLsizei, GLsizei);
PfnMultiDrawArraysIndirect p_mdai = nullptr;
PfnMultiDrawElementsIndirect p_mdei = nullptr;
// (host, RAC3_PERF_OPAQUE) each program twice: [kProgs + i] the same with the early fragment tests (the runs no pixel of which the
// shader's alpha test discards: mrp_world_draw_mark)
// (M12) and [2 kProgs + i] the lit variants of the same (mrp_lighting.h: MRP_LIT defined, the lighting's GLSL spliced in)
constexpr int kAllProgs = 4 * kProgs;
// (M34, RAC3_PERF_CASTER_DEPTH) and [kDepthProgs + i] the lit vertex program alone, no fragment program: the casters that cannot discard
// (their alpha test off), depth only - the rasteriser's depth, the same as the lit program's, which writes none of its own.
// (M34, RAC3_PERF_CASTER_REPLAY) the shrub, tie and moby casters' passes: the frame's first keeps its vertices ([kStore* + i], MRP_CAST:
// the lit vertex program and sh_store; D depth only, F with the lit fragment program), the others take them ([kRepl* + i]: kVsReplay)
// and the world's lit passes of those runs ([kWRepl / kWReplE + i]: kVsReplayW with the lit fragment program, late / early tests)
constexpr int kDepthProgs = kAllProgs, kStoreD = kAllProgs + kProgs, kStoreF = kAllProgs + 2 * kProgs, kReplD = kAllProgs + 3 * kProgs,
              kReplF = kAllProgs + 4 * kProgs, kWRepl = kAllProgs + 5 * kProgs, kWReplE = kAllProgs + 6 * kProgs;
// (M41, Vulkan, RAC3_PERF_MERGE_DRAWS) [kWReplM / kWReplME + i]: kVsReplayWM, a subrange's runs drawn as one draw (late / early tests)
constexpr int kWReplM = kAllProgs + 7 * kProgs, kWReplME = kAllProgs + 8 * kProgs;
// (M41, Vulkan, RAC3_PERF_MERGE_DRAWS) [kReplMD / kReplMF + i]: kVsReplayM, the casters' later passes' subrange as one draw (shrub, tie)
constexpr int kReplMD = kAllProgs + 9 * kProgs, kReplMF = kAllProgs + 10 * kProgs;
// (M42, Vulkan, RAC3_PERF_ORIG_REPLAY) Original's world (no lighting): [kOStore + i] the store pass's program (the kind's own main
// keeping its vertices, sh_store, nothing rasterised), [kOWRepl / kOWReplE + i] the world's passes from them (kVsReplayW without the
// lighting; late / early tests), [kOWReplM / kOWReplME + i] the same a subrange as one draw (kVsReplayWM); shrub, tie, moby
constexpr int kOStore = kAllProgs + 11 * kProgs, kOWRepl = kAllProgs + 12 * kProgs, kOWReplE = kAllProgs + 13 * kProgs, kOWReplM = kAllProgs + 14 * kProgs,
              kOWReplME = kAllProgs + 15 * kProgs;
constexpr int kCastSolidProg = kAllProgs + 16 * kProgs;  // (M51) RAC3_PERF_CASTER_OPT: solid casters from 16B wpc_pos
// (Per-Pixel Lighting, docs/lighting.md) the lit mobys' with their vertices' normals (MRP_PX; late / early tests): in OpenGL made at their
// first batch (form_prog)
constexpr int kPxProgs = kCastSolidProg + 1;
constexpr int kDropProgs = kPxProgs + 2;  // (M59, Vulkan, RAC3_PERF_FX_DROP) [kDropProgs + d - 1]: the stream's, its fragment program gen_vk_shaders_world.py's world_fs with drop d (1, 2)
constexpr int kProgSlots = kDropProgs + 2;
static_assert(kProgSlots <= 128, "VkPipeKey::packed keeps the program in 7 bits (the eighth is the depth clamp's)");
GLuint g_prog[kProgSlots] = {};
Locs g_loc[kProgSlots];
LitLocs g_lit_loc[kProgSlots];
bool g_lit_now = false;  // (M12) the mark being drawn is lit (the world and the mobys of a lit frame): the lit variants bound
PostTarget g_post_target;  // (M12) the 3D's target as its last lit batch was drawn into it (the post pass's)
bool g_part_now = false;
bool g_fxaa_now = false;  // (Anti-Aliasing) the mark being drawn is the world or the mobys of a frame FXAA smooths: its target kept
bool g_part_frame = false;  // (M14) this frame has ambient particles (particles_wanted at its first place)   // (M14) the mark being drawn is the world or the mobys of a frame with ambient particles: its target kept
GLuint g_samplers[16] = {};
GLuint g_vao = 0, g_tfrag_vao = 0;
GLuint g_rec_buf = 0, g_sv_buf = 0, g_desc_buf = 0, g_cmda_buf = 0, g_cmde_buf = 0;
size_t g_rec_cap = 0, g_sv_cap = 0, g_desc_cap = 0, g_cmda_cap = 0, g_cmde_cap = 0;
bool g_gl_tried = false, g_gl_ok = false;

// (OpenGL) the lit programs' other forms, made at their first batch, none before: [1] by the lit program's own index its material form
// (mrp_materials.h; the same vertex programs), [0] and [1] of kPxProgs the mobys' per pixel, without and with a material
struct FormProg {
    GLuint prog = 0;
    bool tried = false;
    uint64_t frame = 0;  // (the lit frame, g_lit_frames, its receivers' uniforms were set for)
    GLint slot = -1;
    Locs loc;
    LitLocs lit;
} g_form_prog[2][kProgSlots];
uint64_t g_lit_frames = 0;  // (lit_frame's count)

bool vk_world_init();  // (M23, below)

GLuint compile(GLenum type, const std::string& src) {
    const GLuint sh = glCreateShader(type);
    const char* p = src.c_str();
    glShaderSource(sh, 1, &p, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[4096];
        glGetShaderInfoLog(sh, sizeof log, nullptr, log);
        std::fprintf(stderr, "[mrpw] shader: %s\n", log);
    }
    return sh;
}

// the world's fragment program with the early tests (RAC3_PERF_OPAQUE: the same shader, its depth test and write before it)
std::string early_fs() {
    std::string src(kFs);
    src.insert(src.find('\n') + 1, "layout(early_fragment_tests) in;\n");
    return src;
}
// (M12) the lit variants: MRP_LIT defined after the version line, the lighting's fragment part before main
std::string lit_fs(std::string src) {
    src.insert(src.find('\n') + 1, "#define MRP_LIT 1\n");
    src.insert(src.find("void main() {"), kLitFs);
    return src;
}
// program slot i's vertex program
std::string world_vs(int i) {
    if (i >= kPxProgs && i < kDropProgs) {  // (the lit moby's, MRP_PX defined)
        std::string vs = world_vs(2 * kProgs + kProgMoby);
        return vs.insert(vs.find('\n') + 1, "#define MRP_PX 1\n");
    }
    const char* mains[kProgs] = {kVsStream, kVsTfrag, kVsShrub, kVsTie, mrpm::kMobyVsMain};
    const int var = i < kAllProgs ? -1 : (i - kAllProgs) / kProgs;
    const bool lit = i >= 2 * kProgs, cast = var >= 1, replay = var >= 3;
    std::string vs = std::string(kVsHead) + (lit ? kLitVs : "") + mrp::kVuGlsl + kVsEmit + (var >= 5 ? kVsReplayW : replay ? kVsReplay : mains[i % kProgs]);
    if (lit)
        vs.insert(vs.find('\n') + 1, "#define MRP_LIT 1\n#define MRP_KIND " + std::to_string(i % kProgs) + "\n" + (cast ? "#define MRP_CAST 1\n" : "") +
                                          (replay ? "#define MRP_REPLAY 1\n" : ""));
    return vs;
}
// a linked program's locations, its constant uniforms set (the program left bound)
Locs world_locs(GLuint p) {
    auto u = [p](const char* n) { return glGetUniformLocation(p, n); };
    const Locs L{u("uOff"), u("uLaunder"), u("uByte"), u("uDepthMode"), u("uDepthAB"), u("uFb"), u("uRt"), u("uScaleX"), u("uFlat"), u("uProj"), u("uNdc"),
             u("uLayer"), u("uWhite"), u("uFge"), u("uFogCol"), u("uTme"),
             u("uTfx"), u("uTcc"), u("uAte"), u("uAtst"), u("uAref"), u("uAfail"), u("uPass"), u("uMipN"), u("uMipLcm"), u("uMipMxl"), u("uMipK"), u("uMipL"), u("uMipFull"), u("uCheck")};
    glUseProgram(p);
    glUniform1ui(L.launder, 0u);
    glUniform1i(L.check, 0);
    glUniform1i(u("uArr"), 0);
    mrp::set_byte_table(L.byte);  // (in the drawing's rounding: the replica's mk's)
    return L;
}

bool init_gl() {
    if (g_gl_tried) return g_gl_ok;
    g_gl_tried = true;
    if (vk::is_active()) {  // (M23)
        g_gl_ok = vk_world_init() && (tfrag_gpu_init() || !tfrag_gpu_enabled());
        if (!g_gl_ok) std::fprintf(stderr, "[mrpw] the Vulkan programs or the tfrag compute program not made\n");
        return g_gl_ok;
    }
    p_mdai = reinterpret_cast<PfnMultiDrawArraysIndirect>(glfwGetProcAddress("glMultiDrawArraysIndirect"));
    p_mdei = reinterpret_cast<PfnMultiDrawElementsIndirect>(glfwGetProcAddress("glMultiDrawElementsIndirect"));
    if (p_mdai == nullptr || p_mdei == nullptr) return false;
    const GLuint fs = compile(GL_FRAGMENT_SHADER, kFs);
    const std::string fs_early_src = early_fs();
    const GLuint fs_early = compile(GL_FRAGMENT_SHADER, fs_early_src);
    const GLuint fs_lit = compile(GL_FRAGMENT_SHADER, lit_fs(kFs));
    const GLuint fs_lit_early = compile(GL_FRAGMENT_SHADER, lit_fs(fs_early_src));
    for (int i = 0; i < kProgSlots; ++i) {
        // (M34) the casters' variants past kAllProgs: v 0 depth only, 1 / 2 the first pass's (kept: depth only / with the lit fragment
        // program), 3 / 4 the others' (kVsReplay), 5 / 6 the world's lit passes from them (kVsReplayW; late / early tests); 1..6 for the
        // shrub, tie and moby only
        const int var = i < kAllProgs ? -1 : (i - kAllProgs) / kProgs;
        if (var >= 1 && i % kProgs < kProgShrub) continue;
        if (var >= 7) continue;  // (M41, M42: Vulkan's only)
        const bool lit = i >= 2 * kProgs, early = var == 6 || (var < 0 && (i / kProgs) % 2 == 1), depth_only = var == 0 || var == 1 || var == 3;
        const GLuint v = compile(GL_VERTEX_SHADER, world_vs(i));
        const GLuint p = glCreateProgram();
        glAttachShader(p, v);
        if (!depth_only) glAttachShader(p, lit ? (early ? fs_lit_early : fs_lit) : (early ? fs_early : fs));
        glLinkProgram(p);
        GLint ok = 0;
        glGetProgramiv(p, GL_LINK_STATUS, &ok);
        if (!ok) {
            char log[4096];
            glGetProgramInfoLog(p, sizeof log, nullptr, log);
            std::fprintf(stderr, "[mrpw] program %d: %s\n", i, log);
            return false;
        }
        g_prog[i] = p;
        g_loc[i] = world_locs(p);
        if (lit) g_lit_loc[i] = lighting_locs(p);
    }
    glUseProgram(0);
    for (uint32_t s = 0; s < 16; ++s) {
        GLuint& sm = g_samplers[s];
        glGenSamplers(1, &sm);
        const bool mag = (s & 1) != 0, mn = (s & 2) != 0;
        glSamplerParameteri(sm, GL_TEXTURE_MAG_FILTER, mag ? GL_LINEAR : GL_NEAREST);
        glSamplerParameteri(sm, GL_TEXTURE_MIN_FILTER, mn ? GL_LINEAR_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_NEAREST);
        glSamplerParameteri(sm, GL_TEXTURE_WRAP_S, (s & 4) != 0 ? GL_REPEAT : GL_CLAMP_TO_EDGE);
        glSamplerParameteri(sm, GL_TEXTURE_WRAP_T, (s & 8) != 0 ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    }
    glGenVertexArrays(1, &g_vao);
    glGenVertexArrays(1, &g_tfrag_vao);
    glGenBuffers(1, &g_rec_buf);
    glGenBuffers(1, &g_sv_buf);
    glGenBuffers(1, &g_desc_buf);
    glGenBuffers(1, &g_cmda_buf);
    glGenBuffers(1, &g_cmde_buf);
    g_gl_ok = tfrag_gpu_init() || !tfrag_gpu_enabled();
    if (!g_gl_ok) std::fprintf(stderr, "[mrpw] the tfrag compute program did not build\n");
    return g_gl_ok;
}

// the engine's src/rac/scene/shaders/model_light.glsl (made a string by CMakeLists.txt): model_normal, that px_world calls
const char* const kModelLight =
#include <model_light_glsl.inc>
    ;
// orig: (none) a lit fragment program for normals between the vertices: the engine's px_world and what it needs
std::string pixel_fs(std::string src) {
    src.insert(src.find('\n') + 1, "#define MRP_PX 1\n");
    src.insert(src.find("void main() {"), std::string(kModelLight) + rac::look::glsl::kLightWorldNormal);
    return src;
}

// orig: (none) (OpenGL) the form of lit program `pi` asked for (a material's, the mobys' per pixel: FormProg; null: it did not build -
// the batch drawn as without them), its receivers' uniforms set for this lit frame
FormProg* form_prog(int pi, bool mat, const RenderView& v) {
    FormProg& m = g_form_prog[mat ? 1 : 0][pi];
    if (!m.tried) {
        m.tried = true;
        const bool px = pi >= kPxProgs;
        const int var = pi < kAllProgs ? -1 : (pi - kAllProgs) / kProgs;
        const bool early = px ? pi > kPxProgs : var == 6 || (var < 0 && (pi / kProgs) % 2 == 1);
        std::string fs = lit_fs(early ? early_fs() : std::string(kFs));
        if (px) fs = pixel_fs(std::move(fs));
        if (mat) fs = material_fs(std::move(fs));
        const GLuint p = glCreateProgram();
        glAttachShader(p, compile(GL_VERTEX_SHADER, world_vs(pi)));
        glAttachShader(p, compile(GL_FRAGMENT_SHADER, fs));
        glLinkProgram(p);
        GLint ok = 0;
        glGetProgramiv(p, GL_LINK_STATUS, &ok);
        if (!ok) {
            char log[4096];
            glGetProgramInfoLog(p, sizeof log, nullptr, log);
            std::fprintf(stderr, "[mrpw] program %d%s: %s\n", pi, mat ? " with a material" : "", log);
        } else {
            m.loc = world_locs(p);
            m.lit = lighting_locs(p);
            m.slot = glGetUniformLocation(p, "uMatSlot");
            m.prog = p;
        }
    }
    if (m.prog == 0) return nullptr;
    if (m.frame != g_lit_frames) {
        m.frame = g_lit_frames;
        glUseProgram(m.prog);
        lighting_bind_receiver(m.lit, v);
    }
    return &m;
}

// ---- (M23) the Vulkan form (vk::is_active; docs/vulkan.md) ---------------------------------------------------------------------
// The same programs (tools/gen_vk_shaders_world.py: the GLSL above in Vulkan's form): set 0 the five storage buffers (the template
// words, the records, the stream vertices, the tfrag compute's vertices, the draw commands' words), set 1 a batch's uniforms (a std140
// block in the frame's ring: vk_shaders.h ubo::kWorld_*) and its texture, set 2 the lit programs' (the lighting's block and maps);
// uPass / uCheck push constants. A pipeline per program and GL state the GL path sets (host_bind's blend, mask, depth; the AFAIL
// split's and RGB_ONLY's changes, as draw_batch makes them), and the bound target's formats. The frame's words in the frame's ring,
// the draw commands drawn by vkCmdDraw(Indexed)Indirect with the commands the GL multi-draws (their baseInstance: gl_InstanceIndex)
struct VkPipeKey {
    int prog = 0, mask = 0, zt = 0, zw = 0, cmp = 0, blend = 0, sf = 0, df = 0, op = 0, cfmt = 0, dfmt = 0, sten = 0, bias = 0, clamp = 0, mat = 0;
    // (the fields packed into one word: a hash map's key, looked up for every run of every batch - a std::map of tuples cost 7 % of
    // the drawing thread)
    uint64_t packed() const {
        auto f = [](int v) { return static_cast<uint64_t>(static_cast<uint32_t>(v)); };
        return f(prog) | f(mask) << 8 | f(zt) << 12 | f(zw) << 13 | f(cmp) << 14 | f(blend) << 17 | f(sf) << 18 | f(df) << 23 | (f(op) & 7) << 28 | f(mat) << 31 |
               (f(cfmt) & 0xffff) << 32 | (f(dfmt) & 0x3fff) << 48 | f(sten) << 62 | f(bias) << 63 | (f(clamp) != 0 ? 0x80ull : 0);
    }
};
struct CasterAlphaKey {
    int32_t tex = -1;
    uint8_t table = 0;
    uint8_t tme = 0;
    uint8_t flat = 0;
    uint8_t fst = 0;
    uint8_t kind_bucket = 0;  // 0: kept Tie/Shrub/Moby, 1: Tfrag, 2: Stream, 3..7: non-kept
    uint64_t tex0 = 0;
    uint64_t clamp = 0;
    uint64_t tex1 = 0;
    uint32_t test = 0;
    gs::DrawState rep_st{};
    bool operator==(const CasterAlphaKey& o) const {
        return tex == o.tex && table == o.table && tme == o.tme && flat == o.flat &&
               fst == o.fst && kind_bucket == o.kind_bucket && tex0 == o.tex0 &&
               clamp == o.clamp && tex1 == o.tex1 && test == o.test;
    }
};
struct CasterAlphaKeyHash {
    size_t operator()(const CasterAlphaKey& k) const {
        uint64_t h = 0xcbf29ce484222325ull;
        auto mix = [&](uint64_t x) { h = (h ^ x) * 0x100000001b3ull; };
        mix(static_cast<uint32_t>(k.tex));
        mix(static_cast<uint64_t>(k.table) | (static_cast<uint64_t>(k.tme) << 8) |
            (static_cast<uint64_t>(k.flat) << 16) | (static_cast<uint64_t>(k.fst) << 24) |
            (static_cast<uint64_t>(k.kind_bucket) << 32));
        mix(k.tex0);
        mix(k.clamp);
        mix(k.tex1);
        mix(k.test);
        return static_cast<size_t>(h);
    }
};
struct CasterOptPlan {
    bool valid = false;
    uint64_t serial = 0;
    uint64_t vk_frame = ~0ull;
    const SceneFrame* scene = nullptr;
    bool mobys_only = false;
    bool is_cube = false;
    float moby_dist = 0.0f;
    uint64_t regs0[0x80] = {};
    uint64_t skipped = 0;

    uint32_t solid_count = 0;
    uint32_t alpha_cmd_count = 0;
    uint32_t total_chunks = 0;
    uint32_t solid_runs_count = 0;
    VkDescriptorBufferInfo chunks_bi{};
    vk::GpuBuffer aabbs;
    bool aabb_ready = false;

    struct Range {
        RunKind kind = RunKind::Stream;
        uint32_t first = 0, count = 0;
    };
    std::vector<Range> solid_tfrag_ranges;
    std::vector<Range> solid_other_ranges;
    gs::DrawState solid_rep_st{};

    struct AlphaGroup {
        CasterAlphaKey key;
        uint32_t cmd_first = 0, cmd_count = 0;
        uint32_t run_count = 0;
        std::vector<Range> ranges;
    };
    std::vector<AlphaGroup> alpha_groups;
};
struct VkWorld {
    bool tried = false, ok = false;
    VkShaderModule vs[2][kProgs] = {}, fs[13] = {};  // vs [lit][kind]; fs: plain, early, lit, lit early; (M59) plain with drop 1, 2; the materials' (mrp_materials.h) lit, lit early; the mobys' per pixel lit, lit early, the same with a material; the lit one for a target of depth alone
    VkShaderModule cast_vs[kProgs] = {}, repl_vs[kProgs] = {}, wrepl_vs[kProgs] = {}, wreplm_vs[kProgs] = {}, replm_vs[kProgs] = {};  // (M34) the casters' first pass's / the others' / the world's (shrub, tie, moby)
    VkShaderModule ostore_vs[kProgs] = {}, owrepl_vs[kProgs] = {}, owreplm_vs[kProgs] = {};  // (M42) Original's store pass's, its world replays (shrub, tie, moby)
    VkShaderModule keep_cs[2][kProgs] = {};  // (M49) RAC3_PERF_KEEP_CS: compute vertex-keep [lit][kind] (shrub, tie, moby)
    VkPipeline keep_pipe[2][kProgs] = {};
    VkDescriptorSetLayout keep_set = VK_NULL_HANDLE;
    VkPipelineLayout keep_layout = VK_NULL_HANDLE;
    VkShaderModule keep_cmp_cs = VK_NULL_HANDLE;
    VkPipeline keep_cmp_pipe = VK_NULL_HANDLE;
    VkDescriptorSetLayout keep_cmp_set = VK_NULL_HANDLE;
    VkPipelineLayout keep_cmp_layout = VK_NULL_HANDLE;
    VkShaderModule cast_solid_vs = VK_NULL_HANDLE;  // (M51) RAC3_PERF_CASTER_OPT
    VkShaderModule moby_px_vs = VK_NULL_HANDLE;     // (Per-Pixel Lighting)
    VkShaderModule cast_aabb_cs = VK_NULL_HANDLE, cast_cull_cs = VK_NULL_HANDLE;
    VkPipeline cast_aabb_pipe = VK_NULL_HANDLE, cast_cull_pipe = VK_NULL_HANDLE;
    VkDescriptorSetLayout cast_aabb_set = VK_NULL_HANDLE, cast_cull_set = VK_NULL_HANDLE;
    VkPipelineLayout cast_aabb_layout = VK_NULL_HANDLE, cast_cull_layout = VK_NULL_HANDLE;
    vk::GpuBuffer wpc;      // (M34) the casters' kept vertices (set 0's binding 5)
    vk::GpuBuffer wpc_pos;  // (M51) 16-byte (wp, drop) kept vertices (set 0's binding 6)
    uint64_t wpc_pos_serial = 0;
    vk::GpuBuffer cast_solid_cmds, cast_solid_cnt, cast_alpha_cmds, cast_diag_cnt;
    CasterOptPlan cast_plans[3];
    vk::GpuBuffer wpc_cmp, keep_cmp_cnt;  // (M49) RAC3_PERF_KEEP_CS=2 live verification buffers
    VkDescriptorSetLayout set0 = VK_NULL_HANDLE, set1 = VK_NULL_HANDLE, set2 = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    std::unordered_map<uint64_t, VkPipeline> pipes;
    std::unordered_map<uint64_t, VkPipeline> dpipes;  // (M44) the same with the depth's write and test and the colour writes dynamic
    struct PipeSlot {
        uint64_t pk = ~0ull;
        VkPipeline pipe = VK_NULL_HANDLE;
    };
    PipeSlot pipe_cache[2][32]{};  // (M49) direct-mapped pipeline lookup cache, cleared on shutdown
    vk::GpuBuffer dummy;  // (a storage buffer standing for one not made: the tfrag compute's vertices without the program)
    // the frame's words (prepare's; put in the ring again when a mark of the same scene is drawn in a later Vulkan frame)
    uint64_t frame = ~0ull;
    std::vector<uint32_t> cmda, cmde, desc;
    VkDescriptorBufferInfo rec{}, sv{}, dsc{};
    VkBuffer cmda_buf = VK_NULL_HANDLE, cmde_buf = VK_NULL_HANDLE;
    bool tri_bound = false;  // (the tfrag triangles' index buffer: none, no draw of theirs)
    VkDeviceSize cmda_off = 0, cmde_off = 0;
    // bind_run_texture's choice
    VkImageView tex = VK_NULL_HANDLE;
    VkSampler smp = VK_NULL_HANDLE;
    VkDescriptorSet lit_set = VK_NULL_HANDLE;  // (the lit programs' set 2 of the frame: the receivers')
    uint64_t lit_frame = ~0ull;                // (the Vulkan frame it was made in: its pool's)
} g_vkw;

void release_world_images();

void vk_world_shutdown() {
    tpl_words().vk_shutdown();
    release_world_images();
    const VkDevice d = vk::device();
    for (auto& [k, p] : g_vkw.pipes) vkDestroyPipeline(d, p, nullptr);
    for (auto& [k, p] : g_vkw.dpipes) vkDestroyPipeline(d, p, nullptr);  // (M44)
    g_vkw.dpipes.clear();
    for (auto& a : g_vkw.keep_pipe)
        for (VkPipeline p : a)
            if (p != VK_NULL_HANDLE) vkDestroyPipeline(d, p, nullptr);
    if (g_vkw.keep_cmp_pipe != VK_NULL_HANDLE) vkDestroyPipeline(d, g_vkw.keep_cmp_pipe, nullptr);
    if (g_vkw.cast_aabb_pipe != VK_NULL_HANDLE) vkDestroyPipeline(d, g_vkw.cast_aabb_pipe, nullptr);
    if (g_vkw.cast_cull_pipe != VK_NULL_HANDLE) vkDestroyPipeline(d, g_vkw.cast_cull_pipe, nullptr);
    for (auto& v : g_vkw.vs)
        for (VkShaderModule m : v)
            if (m != VK_NULL_HANDLE) vkDestroyShaderModule(d, m, nullptr);
    for (VkShaderModule m : g_vkw.fs)
        if (m != VK_NULL_HANDLE) vkDestroyShaderModule(d, m, nullptr);
    for (const VkShaderModule* v : {g_vkw.cast_vs, g_vkw.repl_vs, g_vkw.wrepl_vs, g_vkw.wreplm_vs, g_vkw.replm_vs,
                                    g_vkw.ostore_vs, g_vkw.owrepl_vs, g_vkw.owreplm_vs, g_vkw.keep_cs[0], g_vkw.keep_cs[1]})
        for (int k = 0; k < kProgs; ++k)
            if (v[k] != VK_NULL_HANDLE) vkDestroyShaderModule(d, v[k], nullptr);
    if (g_vkw.keep_cmp_cs != VK_NULL_HANDLE) vkDestroyShaderModule(d, g_vkw.keep_cmp_cs, nullptr);
    if (g_vkw.cast_solid_vs != VK_NULL_HANDLE) vkDestroyShaderModule(d, g_vkw.cast_solid_vs, nullptr);
    if (g_vkw.moby_px_vs != VK_NULL_HANDLE) vkDestroyShaderModule(d, g_vkw.moby_px_vs, nullptr);
    if (g_vkw.cast_aabb_cs != VK_NULL_HANDLE) vkDestroyShaderModule(d, g_vkw.cast_aabb_cs, nullptr);
    if (g_vkw.cast_cull_cs != VK_NULL_HANDLE) vkDestroyShaderModule(d, g_vkw.cast_cull_cs, nullptr);
    vk::destroy_buffer_now(g_vkw.wpc);
    vk::destroy_buffer_now(g_vkw.wpc_pos);
    vk::destroy_buffer_now(g_vkw.cast_solid_cmds);
    vk::destroy_buffer_now(g_vkw.cast_solid_cnt);
    vk::destroy_buffer_now(g_vkw.cast_alpha_cmds);
    vk::destroy_buffer_now(g_vkw.cast_diag_cnt);
    for (CasterOptPlan& cp : g_vkw.cast_plans) vk::destroy_buffer_now(cp.aabbs);
    vk::destroy_buffer_now(g_vkw.wpc_cmp);
    vk::destroy_buffer_now(g_vkw.keep_cmp_cnt);
    if (g_vkw.layout != VK_NULL_HANDLE) vkDestroyPipelineLayout(d, g_vkw.layout, nullptr);
    if (g_vkw.keep_layout != VK_NULL_HANDLE) vkDestroyPipelineLayout(d, g_vkw.keep_layout, nullptr);
    if (g_vkw.keep_cmp_layout != VK_NULL_HANDLE) vkDestroyPipelineLayout(d, g_vkw.keep_cmp_layout, nullptr);
    if (g_vkw.cast_aabb_layout != VK_NULL_HANDLE) vkDestroyPipelineLayout(d, g_vkw.cast_aabb_layout, nullptr);
    if (g_vkw.cast_cull_layout != VK_NULL_HANDLE) vkDestroyPipelineLayout(d, g_vkw.cast_cull_layout, nullptr);
    for (VkDescriptorSetLayout l : {g_vkw.set0, g_vkw.set1, g_vkw.set2, g_vkw.keep_set, g_vkw.keep_cmp_set, g_vkw.cast_aabb_set, g_vkw.cast_cull_set})
        if (l != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(d, l, nullptr);
    vk::destroy_buffer_now(g_vkw.dummy);
    g_vkw = VkWorld{};
}

VkDescriptorSetLayout vk_set_layout(const std::vector<std::pair<VkDescriptorType, VkShaderStageFlags>>& b) {
    std::vector<VkDescriptorSetLayoutBinding> v(b.size());
    for (size_t i = 0; i < b.size(); ++i) v[i] = {static_cast<uint32_t>(i), b[i].first, 1, b[i].second, nullptr};
    VkDescriptorSetLayoutCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    ci.bindingCount = static_cast<uint32_t>(v.size());
    ci.pBindings = v.data();
    VkDescriptorSetLayout l = VK_NULL_HANDLE;
    vkCreateDescriptorSetLayout(vk::device(), &ci, nullptr, &l);
    return l;
}

// orig: (none) init_gl's Vulkan form: the shader modules, the sets' and the pipelines' layouts
bool vk_world_init() {
    namespace sh = vk::shaders;
    auto mod = [](const uint32_t* c, size_t n) { return vk::create_shader_module(c, n); };
#define RAC3_MRPW_VS(i, N) g_vkw.vs[0][i] = mod(sh::kMrpw##N##Vs, sizeof sh::kMrpw##N##Vs), g_vkw.vs[1][i] = mod(sh::kMrpw##N##LitVs, sizeof sh::kMrpw##N##LitVs)
    RAC3_MRPW_VS(kProgStream, Stream);
    RAC3_MRPW_VS(kProgTfrag, Tfrag);
    RAC3_MRPW_VS(kProgShrub, Shrub);
    RAC3_MRPW_VS(kProgTie, Tie);
    RAC3_MRPW_VS(kProgMoby, Moby);
#undef RAC3_MRPW_VS
#define RAC3_MRPW_CVS(i, N)                                                                                                                  \
    g_vkw.cast_vs[i] = mod(sh::kMrpw##N##CastVs, sizeof sh::kMrpw##N##CastVs), g_vkw.repl_vs[i] = mod(sh::kMrpw##N##ReplVs, sizeof sh::kMrpw##N##ReplVs), \
    g_vkw.wrepl_vs[i] = mod(sh::kMrpw##N##WReplVs, sizeof sh::kMrpw##N##WReplVs), g_vkw.wreplm_vs[i] = mod(sh::kMrpw##N##WReplMVs, sizeof sh::kMrpw##N##WReplMVs)
    RAC3_MRPW_CVS(kProgShrub, Shrub);  // (M34)
    RAC3_MRPW_CVS(kProgTie, Tie);
    RAC3_MRPW_CVS(kProgMoby, Moby);
#undef RAC3_MRPW_CVS
#define RAC3_MRPW_OVS(i, N)                                                                                                                  \
    g_vkw.ostore_vs[i] = mod(sh::kMrpw##N##OStoreVs, sizeof sh::kMrpw##N##OStoreVs), g_vkw.owrepl_vs[i] = mod(sh::kMrpw##N##OWReplVs, sizeof sh::kMrpw##N##OWReplVs), \
    g_vkw.owreplm_vs[i] = mod(sh::kMrpw##N##OWReplMVs, sizeof sh::kMrpw##N##OWReplMVs)
    RAC3_MRPW_OVS(kProgShrub, Shrub);  // (M42)
    RAC3_MRPW_OVS(kProgTie, Tie);
    RAC3_MRPW_OVS(kProgMoby, Moby);
#undef RAC3_MRPW_OVS
    g_vkw.replm_vs[kProgShrub] = mod(sh::kMrpwShrubReplMVs, sizeof sh::kMrpwShrubReplMVs);  // (M41; the moby's reads its record: none)
    g_vkw.replm_vs[kProgTie] = mod(sh::kMrpwTieReplMVs, sizeof sh::kMrpwTieReplMVs);
    g_vkw.fs[0] = mod(sh::kMrpwFs, sizeof sh::kMrpwFs);
    g_vkw.fs[1] = mod(sh::kMrpwEarlyFs, sizeof sh::kMrpwEarlyFs);
    g_vkw.fs[2] = mod(sh::kMrpwLitFs, sizeof sh::kMrpwLitFs);
    g_vkw.fs[3] = mod(sh::kMrpwLitEarlyFs, sizeof sh::kMrpwLitEarlyFs);
    g_vkw.fs[4] = mod(sh::kMrpwDropFs, sizeof sh::kMrpwDropFs);  // (M59)
    g_vkw.fs[5] = mod(sh::kMrpwDropAddFs, sizeof sh::kMrpwDropAddFs);
    g_vkw.fs[6] = mod(sh::kMrpwMatFs, sizeof sh::kMrpwMatFs);  // (mrp_materials.h)
    g_vkw.fs[7] = mod(sh::kMrpwMatEarlyFs, sizeof sh::kMrpwMatEarlyFs);
    g_vkw.moby_px_vs = mod(sh::kMrpwMobyPxVs, sizeof sh::kMrpwMobyPxVs);  // (Per-Pixel Lighting)
    g_vkw.fs[8] = mod(sh::kMrpwPxFs, sizeof sh::kMrpwPxFs);
    g_vkw.fs[9] = mod(sh::kMrpwPxEarlyFs, sizeof sh::kMrpwPxEarlyFs);
    g_vkw.fs[10] = mod(sh::kMrpwPxMatFs, sizeof sh::kMrpwPxMatFs);
    g_vkw.fs[11] = mod(sh::kMrpwPxMatEarlyFs, sizeof sh::kMrpwPxMatEarlyFs);
    g_vkw.fs[12] = mod(sh::kMrpwLitCastFs, sizeof sh::kMrpwLitCastFs);
    g_vkw.cast_solid_vs = mod(sh::kMrpwCastSolidVs, sizeof sh::kMrpwCastSolidVs);
    const VkShaderStageFlags vs = VK_SHADER_STAGE_VERTEX_BIT, fs = VK_SHADER_STAGE_FRAGMENT_BIT;
    const VkDescriptorType sb = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, ub = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, ci = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    g_vkw.set0 = vk_set_layout({{sb, vs}, {sb, vs}, {sb, vs}, {sb, vs}, {sb, vs}, {sb, vs}, {sb, vs}});  // (M34: 5 wpc; M51: 6 wpc_pos)
    g_vkw.set1 = vk_set_layout({{ub, vs | fs}, {ci, fs}});
    g_vkw.set2 = vk_set_layout({{ub, vs | fs}, {ci, fs}, {ci, fs}, {sb, fs}});  // (3: the materials' table)
    const VkDescriptorSetLayout sets[3] = {g_vkw.set0, g_vkw.set1, g_vkw.set2};
    const VkPushConstantRange pcr{vs | fs, 0, 12};  // (uPass, uCheck; the materials' uMatSlot)
    VkPipelineLayoutCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pci.setLayoutCount = 3;
    pci.pSetLayouts = sets;
    pci.pushConstantRangeCount = 1;
    pci.pPushConstantRanges = &pcr;
    vkCreatePipelineLayout(vk::device(), &pci, nullptr, &g_vkw.layout);
    const VkShaderStageFlags cs = VK_SHADER_STAGE_COMPUTE_BIT;
    g_vkw.keep_set = vk_set_layout({{sb, cs}, {sb, cs}, {sb, cs}, {sb, cs}, {sb, cs}, {sb, cs}, {ub, cs}, {sb, cs}});
    const VkPushConstantRange cpcr{cs, 0, 8};
    VkPipelineLayoutCreateInfo kpci{};
    kpci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    kpci.setLayoutCount = 1;
    kpci.pSetLayouts = &g_vkw.keep_set;
    kpci.pushConstantRangeCount = 1;
    kpci.pPushConstantRanges = &cpcr;
    vkCreatePipelineLayout(vk::device(), &kpci, nullptr, &g_vkw.keep_layout);
#define RAC3_MRPW_KCS(i, N)                                                                                            \
    g_vkw.keep_cs[0][i] = mod(sh::kMrpw##N##KeepCs, sizeof sh::kMrpw##N##KeepCs),                                      \
    g_vkw.keep_cs[1][i] = mod(sh::kMrpw##N##KeepLitCs, sizeof sh::kMrpw##N##KeepLitCs),                                \
    g_vkw.keep_pipe[0][i] = vk::create_compute_pipeline(g_vkw.keep_layout, g_vkw.keep_cs[0][i]),                       \
    g_vkw.keep_pipe[1][i] = vk::create_compute_pipeline(g_vkw.keep_layout, g_vkw.keep_cs[1][i])
    RAC3_MRPW_KCS(kProgShrub, Shrub);  // (M49)
    RAC3_MRPW_KCS(kProgTie, Tie);
    RAC3_MRPW_KCS(kProgMoby, Moby);
#undef RAC3_MRPW_KCS
    g_vkw.keep_cmp_set = vk_set_layout({{sb, cs}, {sb, cs}, {sb, cs}, {sb, cs}, {sb, cs}, {sb, cs}});
    kpci.pSetLayouts = &g_vkw.keep_cmp_set;
    vkCreatePipelineLayout(vk::device(), &kpci, nullptr, &g_vkw.keep_cmp_layout);
    g_vkw.keep_cmp_cs = mod(sh::kMrpwKeepCmpCs, sizeof sh::kMrpwKeepCmpCs);
    g_vkw.keep_cmp_pipe = vk::create_compute_pipeline(g_vkw.keep_cmp_layout, g_vkw.keep_cmp_cs);
    g_vkw.cast_aabb_set = vk_set_layout({{sb, cs}, {sb, cs}, {sb, cs}});
    const VkPushConstantRange apcr{cs, 0, 4};
    VkPipelineLayoutCreateInfo apci{};
    apci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    apci.setLayoutCount = 1;
    apci.pSetLayouts = &g_vkw.cast_aabb_set;
    apci.pushConstantRangeCount = 1;
    apci.pPushConstantRanges = &apcr;
    vkCreatePipelineLayout(vk::device(), &apci, nullptr, &g_vkw.cast_aabb_layout);
    g_vkw.cast_aabb_cs = mod(sh::kMrpwCastAabbCs, sizeof sh::kMrpwCastAabbCs);
    g_vkw.cast_aabb_pipe = vk::create_compute_pipeline(g_vkw.cast_aabb_layout, g_vkw.cast_aabb_cs);
    g_vkw.cast_cull_set = vk_set_layout({{sb, cs}, {sb, cs}, {sb, cs}, {sb, cs}, {sb, cs}, {ub, cs}, {sb, cs}});
    VkPipelineLayoutCreateInfo cpci{};
    cpci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    cpci.setLayoutCount = 1;
    cpci.pSetLayouts = &g_vkw.cast_cull_set;
    vkCreatePipelineLayout(vk::device(), &cpci, nullptr, &g_vkw.cast_cull_layout);
    g_vkw.cast_cull_cs = mod(sh::kMrpwCastCullCs, sizeof sh::kMrpwCastCullCs);
    g_vkw.cast_cull_pipe = vk::create_compute_pipeline(g_vkw.cast_cull_layout, g_vkw.cast_cull_cs);
    vk::create_buffer(256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, g_vkw.dummy);
    vk::register_shutdown_callback(vk_world_shutdown);
    for (const auto& v : g_vkw.vs)
        for (VkShaderModule m : v)
            if (m == VK_NULL_HANDLE) return false;
    for (VkShaderModule m : g_vkw.fs)
        if (m == VK_NULL_HANDLE) return false;
    for (int i : {kProgShrub, kProgTie, kProgMoby})
        if (g_vkw.keep_pipe[0][i] == VK_NULL_HANDLE || g_vkw.keep_pipe[1][i] == VK_NULL_HANDLE) return false;
    return g_vkw.layout != VK_NULL_HANDLE && g_vkw.keep_layout != VK_NULL_HANDLE && g_vkw.keep_cmp_layout != VK_NULL_HANDLE &&
           g_vkw.keep_cmp_pipe != VK_NULL_HANDLE && g_vkw.cast_solid_vs != VK_NULL_HANDLE && g_vkw.moby_px_vs != VK_NULL_HANDLE &&
           g_vkw.cast_aabb_pipe != VK_NULL_HANDLE && g_vkw.cast_cull_pipe != VK_NULL_HANDLE;
}

// orig: (none) the pipeline of program `pi` (g_prog's index) in the GL state `d` names (vk_pipeline_state's, the pass's changes), for
// the target bound now
// (M44) `dyn`: the depth's write and compare and the colour writes' enable dynamic (set by the caller before each draw): d's depth_write
// and depth_compare not in the key - a pipeline of its own map
// `mat`: a lit program's material form (mrp_materials.h: the same vertex program)
VkPipeline vk_world_pipe(int pi, const vk::GraphicsPipelineDesc& d, bool dyn = false, bool mat = false) {
    const vk::RenderTarget& t = vk::current_target();
    VkPipeKey k;
    k.prog = pi;
    k.mask = static_cast<int>(d.color_write_mask);
    k.zt = d.depth_test ? 1 : 0;
    k.zw = d.depth_write && !dyn ? 1 : 0;
    k.cmp = dyn ? 0 : static_cast<int>(d.depth_compare);
    k.blend = d.blend_enable ? 1 : 0;
    k.sf = static_cast<int>(d.src_color_blend);
    k.df = static_cast<int>(d.dst_color_blend);
    k.op = static_cast<int>(d.color_blend_op);
    k.cfmt = static_cast<int>(t.color_format);
    k.dfmt = t.depth_view != VK_NULL_HANDLE ? static_cast<int>(t.depth_format) : 0;
    k.sten = t.stencil_view != VK_NULL_HANDLE ? 1 : 0;
    k.bias = d.depth_bias_enable ? 1 : 0;
    k.clamp = d.depth_clamp ? 1 : 0;
    k.mat = mat ? 1 : 0;
    const uint64_t pk = k.packed();
    const size_t cidx = vk::state_cache_enabled() ? static_cast<size_t>((pk ^ (pk >> 17)) & 31u) : 0u;
    VkWorld::PipeSlot& csl = g_vkw.pipe_cache[dyn ? 1 : 0][cidx];
    if (pk == csl.pk && csl.pipe != VK_NULL_HANDLE) return csl.pipe;
    auto& pipes = dyn ? g_vkw.dpipes : g_vkw.pipes;
    const auto it = pipes.find(pk);
    if (it != pipes.end()) {
        csl = {pk, it->second};
        return it->second;
    }
    vk::GraphicsPipelineDesc x = d;
    if (dyn) {
        x.depth_write = true;  // (set per draw)
        x.depth_compare = VK_COMPARE_OP_ALWAYS;
        x.extra_dynamic_states.push_back(VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE);
        x.extra_dynamic_states.push_back(VK_DYNAMIC_STATE_DEPTH_COMPARE_OP);
        x.extra_dynamic_states.push_back(VK_DYNAMIC_STATE_COLOR_WRITE_ENABLE_EXT);
    }
    x.layout = g_vkw.layout;
    // (M34) past kAllProgs the casters' variants (init_gl's `var`): depth only (no fragment stage), the first pass's, the others'
    const int var = pi < kAllProgs ? -1 : (pi - kAllProgs) / kProgs, kind = pi % kProgs;
    const bool lit = pi >= 2 * kProgs, early = var == 6 || var == 8 || (var < 0 && (pi / kProgs) % 2 == 1);
    if (pi == kCastSolidProg) {
        x.vs = g_vkw.cast_solid_vs;
        x.fs = VK_NULL_HANDLE;
    } else if (pi >= kPxProgs && pi < kDropProgs) {
        x.vs = g_vkw.moby_px_vs;
        x.fs = g_vkw.fs[8 + (mat ? 2 : 0) + pi - kPxProgs];
    } else if (pi >= kDropProgs) {  // (M59)
        x.vs = g_vkw.vs[0][kProgStream];
        x.fs = g_vkw.fs[4 + pi - kDropProgs];
    } else if (var >= 11) {  // (M42) Original's: the store pass's (no fragment stage), the world's replays with the plain fragment program
        const bool oearly = var == 13 || var == 15;
        x.vs = var >= 14 ? g_vkw.owreplm_vs[kind] : var >= 12 ? g_vkw.owrepl_vs[kind] : g_vkw.ostore_vs[kind];
        x.fs = var == 11 ? VK_NULL_HANDLE : g_vkw.fs[oearly ? 1 : 0];
    } else {
    x.vs = var >= 9 ? g_vkw.replm_vs[kind] : var >= 7 ? g_vkw.wreplm_vs[kind] : var >= 5 ? g_vkw.wrepl_vs[kind] : var >= 3 ? g_vkw.repl_vs[kind] : var >= 1 ? g_vkw.cast_vs[kind] : g_vkw.vs[lit ? 1 : 0][kind];
    x.fs = var == 0 || var == 1 || var == 3 || var == 9 ? VK_NULL_HANDLE : var == 10 ? g_vkw.fs[2] : var >= 5 ? g_vkw.fs[early ? 3 : 2] : var >= 2 ? g_vkw.fs[2] : g_vkw.fs[(lit ? 2 : 0) + (early ? 1 : 0)];
    }
    if (mat && pi < kPxProgs) x.fs = g_vkw.fs[early ? 7 : 6];
    // (the shadow maps' cut-outs: the same tests and no colour written, which a target without one does not take. Direct3D 12 keeps the
    // whole program: its stages must agree on every input's register)
    if (x.fs == g_vkw.fs[2] && t.color_view == VK_NULL_HANDLE && vk::backend() == vk::Backend::kVulkan) x.fs = g_vkw.fs[12];
    if (x.vs == VK_NULL_HANDLE) return VK_NULL_HANDLE;
    x.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    x.cull_mode = VK_CULL_MODE_NONE;
    x.vertex_bindings.clear();
    x.vertex_attribs.clear();
    const VkPipeline p = vk::create_graphics_pipeline(x);
    pipes[pk] = p;
    csl = {pk, p};
    return p;
}
// orig: (none) (M44, RAC3_PERF_WORLD_DYN) a batch's two passes (the AFAIL split: the Z, then the colour) with one pipeline: the Z pass's
// and the colour pass's differ only in the colour writes (none / the mask), the depth's write and its compare (draw_batch's zd / cd), set
// per draw as dynamic state (core Vulkan 1.3 and VK_EXT_color_write_enable) - the same states for every draw, the same pictures. Before,
// every draw bound the other pass's pipeline (about 3,300 a frame), which the driver emits whole at the draw: a fifth to a third of the
// main thread on levels 12, 17, 26, 29. Consecutive batches of one program and blend now share the pipeline too. `=0`: two pipelines.
bool world_dyn_on() {
    static const bool on = [] {
        const char* e = std::getenv("RAC3_PERF_WORLD_DYN");
        return (e == nullptr || std::atoi(e) != 0) && vk::has_color_write_enable();
    }();
    return on;
}

// orig: (none) (M23) the frame's words in the Vulkan frame's ring (prepare's, or again for a mark of the same scene in a later frame)
void vk_frame_words(const SceneFrame& S) {
    auto put = [](const void* data, size_t bytes, VkDescriptorBufferInfo& bi) {
        const vk::RingAlloc ra = vk::alloc_ring(std::max<size_t>(bytes, 16), 16);
        if (bytes != 0) std::memcpy(ra.ptr, data, bytes);
        bi = {ra.buffer, ra.offset, std::max<size_t>(bytes, 16)};
    };
    put(g_vkw.desc.data(), g_vkw.desc.size() * 4, g_vkw.dsc);
    put(S.recs.data(), S.recs.size() * 4, g_vkw.rec);
    put(S.sverts.data(), S.sverts.size() * sizeof(StreamVertex), g_vkw.sv);
    VkDescriptorBufferInfo a{}, e{};
    put(g_vkw.cmda.data(), g_vkw.cmda.size() * 4, a);
    put(g_vkw.cmde.data(), g_vkw.cmde.size() * 4, e);
    g_vkw.cmda_buf = a.buffer, g_vkw.cmda_off = a.offset;
    g_vkw.cmde_buf = e.buffer, g_vkw.cmde_off = e.offset;
    g_vkw.frame = vk::frame_number();
}

// orig: (none) (M23) set 0 (the storage buffers: glBindBufferBase 0..4's) and the tfrag triangles' index buffer bound for the draws
void vk_bind_words() {
    VkDescriptorBufferInfo bi[7];
    const VkBuffer tw = reinterpret_cast<VkBuffer>(tpl_words().vk_buffer(vk::frame_index()));
    const VkBuffer tv = reinterpret_cast<VkBuffer>(tfrag_gpu_vk_vbo()), ti = reinterpret_cast<VkBuffer>(tfrag_gpu_vk_ibo());
    bi[0] = {tw != VK_NULL_HANDLE ? tw : g_vkw.dummy.buffer, 0, VK_WHOLE_SIZE};
    bi[1] = g_vkw.rec;
    bi[2] = g_vkw.sv;
    bi[3] = {tv != VK_NULL_HANDLE ? tv : g_vkw.dummy.buffer, 0, VK_WHOLE_SIZE};
    bi[4] = g_vkw.dsc;
    bi[5] = {g_vkw.wpc.buffer != VK_NULL_HANDLE ? g_vkw.wpc.buffer : g_vkw.dummy.buffer, 0, VK_WHOLE_SIZE};  // (M34)
    bi[6] = {g_vkw.wpc_pos.buffer != VK_NULL_HANDLE ? g_vkw.wpc_pos.buffer : g_vkw.dummy.buffer, 0, VK_WHOLE_SIZE};  // (M51)
    const VkDescriptorSet set = vk::alloc_descriptor_set(g_vkw.set0);
    VkWriteDescriptorSet w[7]{};
    for (uint32_t i = 0; i < 7; ++i) {
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = set;
        w[i].dstBinding = i;
        w[i].descriptorCount = 1;
        w[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        w[i].pBufferInfo = &bi[i];
    }
    vkUpdateDescriptorSets(vk::device(), 7, w, 0, nullptr);
    const VkCommandBuffer cb = vk::cmd();
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_vkw.layout, 0, 1, &set, 0, nullptr);
    g_vkw.tri_bound = ti != VK_NULL_HANDLE;
    if (g_vkw.tri_bound) vkCmdBindIndexBuffer(cb, ti, 0, VK_INDEX_TYPE_UINT32);
}

// orig: (none) the tfrag runs [first, first + n)'s draws (none without their index buffer)
void vk_draw_tfrag_runs(VkCommandBuffer cb, uint32_t first, uint32_t n) {
    if (g_vkw.tri_bound) vkCmdDrawIndexedIndirect(cb, g_vkw.cmde_buf, g_vkw.cmde_off + static_cast<VkDeviceSize>(first) * 20, n, 20);
}

// orig: (none) (M23) a batch's set 1: its uniforms' block (filled by `fill`, ubo::kWorld_* offsets) and its texture (bind_run_texture's;
// none: a white one), bound
// (M28b, RAC3_PERF_SET_CACHE) a frame's sets 1 kept by what they hold (the block's bytes, the texture's view and sampler): a batch
// whose block and texture another batch of the frame already had binds that set again, without a new block in the ring, a new set
// and its writes (the casters' batches, the same states pass after pass). The same descriptors, so the same draws. Per Vulkan frame
// (its pools are reset at its start); `=0` a set a batch as before.
struct SetKey {
    uint8_t b[vk::shaders::ubo::kWorld_size];
    VkImageView view;
    VkSampler smp;
    bool operator==(const SetKey& o) const { return view == o.view && smp == o.smp && std::memcmp(b, o.b, sizeof b) == 0; }
};
struct SetKeyHash {
    size_t operator()(const SetKey& k) const {
        uint64_t h = 0xcbf29ce484222325ull ^ reinterpret_cast<uintptr_t>(k.view) ^ (reinterpret_cast<uintptr_t>(k.smp) << 1);
        for (uint8_t c : k.b) h = (h ^ c) * 0x100000001b3ull;
        return static_cast<size_t>(h);
    }
};
// (M44, RAC3_PERF_SET_FLAT) the same cache as one flat table of the frame's keys: open addressing (linear probing) in a power-of-two
// array kept from frame to frame, a slot of another frame free (its frame number; nothing cleared or freed), the key hashed eight
// bytes at a time. The map's (M28b) cost was its byte-wise hash of the 160-byte key, a node made per miss and the frame's nodes freed
// at the next frame: 5 to 12 % of the main thread. The same keys found, so the same sets bound; `=0` the map as before.
struct SetSlot {
    uint64_t frame = ~0ull;  // (the frame that filled it: a slot of another frame is free)
    uint64_t hash = 0;
    SetKey key;
    VkDescriptorSet set = VK_NULL_HANDLE;
};
struct SetCache {
    uint64_t frame = ~0ull;
    std::unordered_map<SetKey, VkDescriptorSet, SetKeyHash> sets;
    std::vector<SetSlot> flat;  // (M44)
    size_t flat_used = 0;       // (this frame's slots)
    uint64_t hits = 0, misses = 0;
} g_set_cache;
bool set_cache_on() {
    static const bool on = [] {
        const char* e = std::getenv("RAC3_PERF_SET_CACHE");
        return e == nullptr || std::atoi(e) != 0;
    }();
    return on;
}
int set_flat_mode() {  // (1 the flat table, 0 the map, 2 testing: both, each lookup's set compared - a summary at exit)
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_SET_FLAT");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    return m;
}
bool set_flat_on() { return set_flat_mode() != 0; }
uint64_t g_set_flat_chk[2] = {0, 0};  // (=2: lookups compared, differing)
uint64_t set_key_hash(const SetKey& k) {  // (four lanes of four bytes: no long dependency chain, loads of the fill's own 4-byte writes)
    static_assert(sizeof k.b % 16 == 0);
    uint64_t h[4] = {0x9e3779b97f4a7c15ull ^ reinterpret_cast<uintptr_t>(k.view), 0xbf58476d1ce4e5b9ull ^ reinterpret_cast<uintptr_t>(k.smp),
                     0x94d049bb133111ebull, 0x2545f4914f6cdd1dull};
    for (size_t i = 0; i < sizeof k.b; i += 16)
        for (int l = 0; l < 4; ++l) {
            uint32_t w;
            std::memcpy(&w, k.b + i + 4 * l, 4);
            h[l] = (h[l] ^ w) * 0x100000001b3ull;
        }
    uint64_t r = h[0] ^ (h[1] >> 7) ^ (h[2] << 11) ^ (h[3] >> 17);
    r = (r ^ (r >> 31)) * 0xbf58476d1ce4e5b9ull;
    return r ^ (r >> 29);
}
// the frame's slot of `k`: its set (found: true), or the free slot to fill (false)
SetSlot* set_flat_find(const SetKey& k, uint64_t frame, bool& found) {
    SetCache& c = g_set_cache;
    if (c.flat.empty() || 2 * (c.flat_used + 1) > c.flat.size()) {  // (at most half full: grown, this frame's slots put again)
        std::vector<SetSlot> old = std::move(c.flat);
        c.flat.assign(std::max<size_t>(4096, 2 * old.size()), SetSlot{});
        c.flat_used = 0;
        for (const SetSlot& o : old)
            if (o.frame == frame) {
                size_t i = o.hash & (c.flat.size() - 1);
                while (c.flat[i].frame == frame) i = (i + 1) & (c.flat.size() - 1);
                c.flat[i] = o;
                ++c.flat_used;
            }
    }
    const uint64_t h = set_key_hash(k);
    for (size_t i = h & (c.flat.size() - 1);; i = (i + 1) & (c.flat.size() - 1)) {
        SetSlot& sl = c.flat[i];
        if (sl.frame != frame) {
            found = false;
            sl.hash = h;
            return &sl;
        }
        if (sl.hash == h && sl.key == k) {
            found = true;
            return &sl;
        }
    }
}
struct VkStateCacheStats {
    uint64_t pipe_skip = 0, pipe_emit = 0, set1_skip = 0, set1_emit = 0;
    uint64_t set2_skip = 0, set2_emit = 0, dyn_skip = 0, dyn_emit = 0;
    uint64_t push_skip = 0, push_emit = 0;
} g_vk_sc;
struct VkDrawState {
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    uint64_t rpid = 0;
    VkDescriptorSet set1 = VK_NULL_HANDLE, set2 = VK_NULL_HANDLE;
    VkPipeline pipe = VK_NULL_HANDLE;
    bool dyn_valid = false;
    int push_pass = -1, depth_write = -1, depth_cmp = -1, color_write = -1;
    void sync_cmd(VkCommandBuffer cb) {
        if (cmd != cb) {
            cmd = cb;
            rpid = 0;
            set1 = VK_NULL_HANDLE;
            set2 = VK_NULL_HANDLE;
            pipe = VK_NULL_HANDLE;
            dyn_valid = false;
            push_pass = -1;
            depth_write = -1;
            depth_cmp = -1;
            color_write = -1;
        }
    }
    void sync_pass(VkCommandBuffer cb, uint64_t id) {
        sync_cmd(cb);
        if (rpid != id) {
            rpid = id;
            pipe = VK_NULL_HANDLE;
            dyn_valid = false;
            push_pass = -1;
            depth_write = -1;
            depth_cmp = -1;
            color_write = -1;
        }
    }
};
void vk_bind_set1(VkDescriptorSet set, VkDrawState* ds) {
    const VkCommandBuffer cb = vk::cmd();
    if (ds != nullptr && vk::state_cache_enabled()) {
        ds->sync_cmd(cb);
        if (ds->set1 == set) {
            ++g_vk_sc.set1_skip;
            return;
        }
        ds->set1 = set;
    }
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_vkw.layout, 1, 1, &set, 0, nullptr);
    if (ds != nullptr) ++g_vk_sc.set1_emit;
}
void vk_bind_set2(VkDescriptorSet set, VkDrawState* ds) {
    const VkCommandBuffer cb = vk::cmd();
    if (ds != nullptr && vk::state_cache_enabled()) {
        ds->sync_cmd(cb);
        if (ds->set2 == set) {
            ++g_vk_sc.set2_skip;
            return;
        }
        ds->set2 = set;
    }
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_vkw.layout, 2, 1, &set, 0, nullptr);
    if (ds != nullptr) ++g_vk_sc.set2_emit;
}
void vk_bind_pipe(VkCommandBuffer cb, VkPipeline pipe, bool is_dyn, VkDrawState* ds) {
    if (ds != nullptr && vk::state_cache_enabled()) {
        ds->sync_pass(cb, vk::render_pass_id());
        if (ds->pipe == pipe) {
            ++g_vk_sc.pipe_skip;
            return;
        }
        ds->pipe = pipe;
        if (!is_dyn) {
            ds->dyn_valid = false;
            ds->depth_write = -1;
            ds->depth_cmp = -1;
            ds->color_write = -1;
        }
    }
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    if (ds != nullptr) ++g_vk_sc.pipe_emit;
}
void vk_push_pass(VkCommandBuffer cb, int pass, VkDrawState* ds) {
    if (ds != nullptr && vk::state_cache_enabled()) {
        ds->sync_pass(cb, vk::render_pass_id());
        if (ds->push_pass == pass) {
            ++g_vk_sc.push_skip;
            return;
        }
        ds->push_pass = pass;
    }
    const int32_t push[2] = {pass, 0};
    vkCmdPushConstants(cb, g_vkw.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push, push);
    if (ds != nullptr) ++g_vk_sc.push_emit;
}
void vk_set_dyn_state(VkCommandBuffer cb, bool dw, VkCompareOp cmp, bool cw, VkDrawState* ds) {
    const int dwi = dw ? 1 : 0, cmpi = static_cast<int>(cmp), cwi = cw ? 1 : 0;
    if (ds != nullptr && vk::state_cache_enabled()) {
        ds->sync_pass(cb, vk::render_pass_id());
        if (!ds->dyn_valid || ds->depth_write != dwi) {
            vkCmdSetDepthWriteEnable(cb, dw ? VK_TRUE : VK_FALSE);
            ds->depth_write = dwi;
            ++g_vk_sc.dyn_emit;
        } else {
            ++g_vk_sc.dyn_skip;
        }
        if (!ds->dyn_valid || ds->depth_cmp != cmpi) {
            vkCmdSetDepthCompareOp(cb, cmp);
            ds->depth_cmp = cmpi;
            ++g_vk_sc.dyn_emit;
        } else {
            ++g_vk_sc.dyn_skip;
        }
        if (!ds->dyn_valid || ds->color_write != cwi) {
            const VkBool32 bcw = cw ? VK_TRUE : VK_FALSE;
            vkCmdSetColorWriteEnableEXT(cb, 1, &bcw);
            ds->color_write = cwi;
            ++g_vk_sc.dyn_emit;
        } else {
            ++g_vk_sc.dyn_skip;
        }
        ds->dyn_valid = true;
        return;
    }
    const VkBool32 bcw = cw ? VK_TRUE : VK_FALSE;
    vkCmdSetDepthWriteEnable(cb, dw ? VK_TRUE : VK_FALSE);
    vkCmdSetDepthCompareOp(cb, cmp);
    vkCmdSetColorWriteEnableEXT(cb, 1, &bcw);
    if (ds != nullptr) g_vk_sc.dyn_emit += 3;
}
template <typename F>
void vk_bind_batch(F&& fill, VkDrawState* ds = nullptr) {
    SetKey key;
    VkSampler def_smp = VK_NULL_HANDLE;
    SetSlot* flat_slot = nullptr;
    if (set_cache_on()) {
        std::memset(key.b, 0, sizeof key.b);
        fill(key.b);
        key.view = g_vkw.tex != VK_NULL_HANDLE ? g_vkw.tex : vk::white_texture_array().view;
        key.smp = g_vkw.smp != VK_NULL_HANDLE ? g_vkw.smp
                                              : (def_smp = vk::get_sampler(VK_FILTER_NEAREST, VK_FILTER_NEAREST, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                                                           VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE));
        if (g_set_cache.frame != vk::frame_number()) {
            g_set_cache.frame = vk::frame_number();
            g_set_cache.sets.clear();
            g_set_cache.flat_used = 0;
        }
        if (set_flat_on()) {  // (M44)
            bool found = false;
            SetSlot* sl = set_flat_find(key, g_set_cache.frame, found);
            if (set_flat_mode() == 2) {  // (the map's answer for the same key)
                const auto it = g_set_cache.sets.find(key);
                ++g_set_flat_chk[0];
                if ((it != g_set_cache.sets.end()) != found || (found && it->second != sl->set)) ++g_set_flat_chk[1];
            }
            if (found) {
                ++g_set_cache.hits;
                vk_bind_set1(sl->set, ds);
                return;
            }
            flat_slot = sl;
        } else {
        const auto it = g_set_cache.sets.find(key);
        if (it != g_set_cache.sets.end()) {
            ++g_set_cache.hits;
            vk_bind_set1(it->second, ds);
            return;
        }
        }
        ++g_set_cache.misses;
    }
    const vk::RingAlloc ra = vk::alloc_ring(vk::shaders::ubo::kWorld_size, 256);
    std::memset(ra.ptr, 0, vk::shaders::ubo::kWorld_size);
    if (set_cache_on()) std::memcpy(ra.ptr, key.b, sizeof key.b);
    else fill(static_cast<uint8_t*>(ra.ptr));
    const VkDescriptorSet set = vk::alloc_descriptor_set(g_vkw.set1);
    if (flat_slot != nullptr) {  // (M44: the free slot found above, filled)
        flat_slot->frame = g_set_cache.frame;
        flat_slot->key = key;
        flat_slot->set = set;
        ++g_set_cache.flat_used;
        if (set_flat_mode() == 2) g_set_cache.sets.emplace(key, set);
    } else if (set_cache_on()) {
        g_set_cache.sets.emplace(key, set);
    }
    const VkDescriptorBufferInfo bi{ra.buffer, ra.offset, vk::shaders::ubo::kWorld_size};
    VkDescriptorImageInfo ii{};
    ii.imageView = g_vkw.tex != VK_NULL_HANDLE ? g_vkw.tex : vk::white_texture_array().view;
    ii.sampler = g_vkw.smp != VK_NULL_HANDLE ? g_vkw.smp
                 : def_smp != VK_NULL_HANDLE ? def_smp
                                              : vk::get_sampler(VK_FILTER_NEAREST, VK_FILTER_NEAREST, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    ii.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet w[2]{};
    for (int i = 0; i < 2; ++i) {
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = set;
        w[i].dstBinding = static_cast<uint32_t>(i);
        w[i].descriptorCount = 1;
    }
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    w[0].pBufferInfo = &bi;
    w[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[1].pImageInfo = &ii;
    vkUpdateDescriptorSets(vk::device(), 2, w, 0, nullptr);
    vk_bind_set1(set, ds);
}
// orig: (none) (M23) a lit programs' set 2: the lighting's block (mrp_lighting.h lighting_vk_block: the receivers' with `vp` null, else
// a caster pass's) and the maps (the cascades' and the cubes', compared LEQUAL with a linear filter, as the GL's textures)
VkDescriptorSet vk_lit_set(const RenderView& v, const float* vp, const float* cube) {
    const uint32_t n = vk::shaders::ubo::kLit_size;
    const vk::RingAlloc ra = vk::alloc_ring(n, 256);
    std::memset(ra.ptr, 0, n);
    lighting_vk_block(static_cast<uint8_t*>(ra.ptr), v, vp, cube);
    uint64_t map = 0, cmap = 0;
    lighting_vk_maps(&map, &cmap);
    if (vp != nullptr) {  // (M58) a caster pass: its programs do not sample the maps (uShPass), and one of them is the target drawn into
        map = reinterpret_cast<uint64_t>(vk::dummy_depth_array().view);
        cmap = reinterpret_cast<uint64_t>(vk::dummy_depth_cube_array().view);
    }
    const VkDescriptorSet set = vk::alloc_descriptor_set(g_vkw.set2);
    const VkDescriptorBufferInfo bi{ra.buffer, ra.offset, n};
    const VkSampler cmp = vk::get_sampler(VK_FILTER_LINEAR, VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, true,
                                          VK_COMPARE_OP_LESS_OR_EQUAL, 1.0f, VK_SAMPLER_MIPMAP_MODE_NEAREST, 0.0f);
    VkDescriptorImageInfo ii[2]{};
    ii[0] = {cmp, reinterpret_cast<VkImageView>(map), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    ii[1] = {cmp, reinterpret_cast<VkImageView>(cmap), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    // (the materials' table, the receivers' set on a level with some: else a buffer standing for it, read by no program drawn)
    VkDescriptorBufferInfo mi{g_vkw.dummy.buffer, 0, VK_WHOLE_SIZE};
    size_t mat_bytes = 0;
    if (const void* mat = vp == nullptr ? materials_table(&mat_bytes) : nullptr) {
        const vk::RingAlloc ma = vk::alloc_ring(mat_bytes, 256);
        std::memcpy(ma.ptr, mat, mat_bytes);
        mi = {ma.buffer, ma.offset, mat_bytes};
    }
    VkWriteDescriptorSet w[4]{};
    for (uint32_t i = 0; i < 4; ++i) {
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = set;
        w[i].dstBinding = i;
        w[i].descriptorCount = 1;
        w[i].descriptorType = i == 0 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : i == 3 ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        if (i == 0) w[i].pBufferInfo = &bi;
        else if (i == 3) w[i].pBufferInfo = &mi;
        else w[i].pImageInfo = &ii[i - 1];
    }
    vkUpdateDescriptorSets(vk::device(), 4, w, 0, nullptr);
    return set;
}
// the block's fields by their offsets
struct UboW {
    uint8_t* p;
    void f(uint32_t o, float v) const { std::memcpy(p + o, &v, 4); }
    void i(uint32_t o, int32_t v) const { std::memcpy(p + o, &v, 4); }
    void u(uint32_t o, uint32_t v) const { std::memcpy(p + o, &v, 4); }
    void fv(uint32_t o, const float* v, int n) const { std::memcpy(p + o, v, static_cast<size_t>(n) * 4); }
};
// the GS's sampler of MMAG / MMIN / the wrap (g_samplers' index `s`), its levels sampled by textureLod
VkSampler vk_sampler(uint32_t s) {
    const VkFilter mag = (s & 1) != 0 ? VK_FILTER_LINEAR : VK_FILTER_NEAREST, mn = (s & 2) != 0 ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    return vk::get_sampler(mn, mag, (s & 4) != 0 ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                           (s & 8) != 0 ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, false, VK_COMPARE_OP_LESS_OR_EQUAL, 1.0f,
                           VK_SAMPLER_MIPMAP_MODE_NEAREST, 16.0f);
}

// ---- the frame -----------------------------------------------------------------------------------------------------------------

struct Stats {
    uint64_t frames = 0, marks = 0, marks_missed = 0, batches = 0, segs = 0, triangles = 0, tex_missing = 0, splits = 0, draw_calls = 0;
    uint64_t opq_nosplit_batches = 0, opq_nosplit_runs = 0;  // (M47/M48) opaque AFAIL splits skipped
    uint64_t opq_noblend_batches = 0, opq_noblend_runs = 0;  // (M48) opaque blend disabled on no_split batches
    uint64_t merged_subs = 0, merged_runs = 0;  // (M41) the subranges drawn as one draw, their runs
    uint64_t omerged_subs = 0, omerged_runs = 0;  // (M42) Original's: the same
    uint64_t mat_batches = 0;  // (the batches drawn with a material, mrp_materials.h)
    uint64_t px_subs = 0;      // (the mobys' draws lit per pixel)
    uint64_t ostore_frames = 0, ostore_draws = 0, ostore_runs = 0, orepl_subs = 0, ofull_subs = 0;  // (M42) the store passes, their draws and runs; the world's keepable subranges replayed / in full
    uint64_t keep_cs_frames = 0, keep_cs_dispatches = 0, keep_cs_runs = 0, keep_cs_chk_frames = 0, keep_cs_chk_verts = 0, keep_cs_chk_bad = 0;  // (M49)
    uint64_t gs_tex_batches = 0, gs_tex_mipmapped = 0, gs_tex_uploads = 0, moby_marks = 0;
    uint64_t tv_frames = 0, tv_verts = 0, tv_vbad = 0, tv_tris = 0, tv_tbad = 0;
    double ms_prep = 0, ms_draw = 0;
    int notes = 0;
    uint64_t opq_runs[3] = {};                        // (RAC3_PERF_OPAQUE) the runs drawn by their alpha state (alpha_state)
    uint64_t opq_chk_runs = 0, opq_chk_bad = 0, opq_chk_px = 0;  // (=2) the early runs drawn again, those with failing pixels, the pixels
    uint64_t memo_gdraws = 0, memo_hits = 0, memo_checked = 0, memo_bad = 0;  // (RAC3_PERF_PKT_MEMO)
};
Stats g_st;

std::shared_ptr<WorldFrame> g_wf;  // the frame being drawn's
float g_ndc[2] = {1.0f, 1.0f};     // (projection 0) the host's NDC over the VU's, the frame's view (render_view_ndc_scale)
uint64_t g_prepared = 0;           // its serial once its GPU data is up
bool g_prepared_ok = false;        // ... and whether it is: the frame's later marks draw nothing either when it could not be made
TfragGpuFrame g_tf;
std::vector<uint32_t> g_tf_ntri;  // per tfrag draw its triangles
std::vector<uint8_t> g_tfrag_alpha1;  // (M48) per tfrag draw: form >= 2 (no morph/scale drop below 0x80)

void upload(GLuint buf, size_t& cap, const void* data, size_t bytes) {
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf);
    const size_t want = std::max<size_t>(bytes, 16);
    if (want > cap) cap = std::max(want, cap * 3 / 2);
    glBufferData(GL_SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(cap), nullptr, GL_STREAM_DRAW);
    if (bytes != 0) glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, static_cast<GLsizeiptr>(bytes), data);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
}

// orig: (none) RAC3_MRPW_TFRAG_VERIFY: the compute program's vertices read back, compared with the CPU reference's (the scene's)
void tfrag_verify(const SceneFrame& S) {
    std::vector<uint8_t> verts;
    std::vector<uint32_t> idx;
    tfrag_gpu_readback(g_tf, sizeof(TfragGpuVertex), verts, idx);
    ++g_st.tv_frames;
    for (size_t d = 0; d < g_tf.draws.size() && d < S.tf_expect_at.size(); ++d) {
        const TfragGpuDraw& gd = g_tf.draws[d];
        const uint32_t e0 = S.tf_expect_at[d], e1 = d + 1 < S.tf_expect_at.size() ? S.tf_expect_at[d + 1] : static_cast<uint32_t>(S.tf_expect.size());
        const uint32_t nv = (d + 1 < g_tf.draws.size() ? g_tf.draws[d + 1].vbase : g_tf.nverts) - gd.vbase;
        if (nv != e1 - e0) {
            g_st.tv_vbad += std::max(nv, e1 - e0);
            continue;
        }
        for (uint32_t j = 0; j < nv; ++j) {
            ++g_st.tv_verts;
            TfragGpuVertex v;
            std::memcpy(&v, verts.data() + static_cast<size_t>(gd.vbase + j) * sizeof v, sizeof v);
            const auto& x = S.tf_expect[e0 + j];
            uint32_t rgba[4] = {v.rgba & 0xff, (v.rgba >> 8) & 0xff, (v.rgba >> 16) & 0xff, v.rgba >> 24};
            const bool same = x[2][0] == v.xyzf[0] && x[2][1] == v.xyzf[1] && x[2][2] == v.xyzf[2] && x[2][3] == v.xyzf[3] && x[0][0] == vun::u_of(v.s) &&
                              x[0][1] == vun::u_of(v.t) && x[0][2] == vun::u_of(v.q) && (x[1][0] & 0xff) == rgba[0] && (x[1][1] & 0xff) == rgba[1] &&
                              (x[1][2] & 0xff) == rgba[2] && (x[1][3] & 0xff) == rgba[3];
            if (!same) {
                ++g_st.tv_vbad;
                if (g_st.notes++ < 10)
                    std::fprintf(stderr, "[mrpw tfrag verify] draw %zu vertex %u: GPU xyzf %08x %08x %08x %08x stq %08x %08x %08x, CPU %08x %08x %08x %08x stq %08x %08x %08x\n", d, j,
                                 v.xyzf[0], v.xyzf[1], v.xyzf[2], v.xyzf[3], vun::u_of(v.s), vun::u_of(v.t), vun::u_of(v.q), x[2][0], x[2][1], x[2][2], x[2][3], x[0][0], x[0][1],
                                 x[0][2]);
            }
        }
        // the triangles: (c - 2, c - 1, c) closing a strip, or (c, c, c) where the reference's closing vertex has ADC (F bit 15)
        for (uint32_t t = 0; t < g_tf_ntri[d]; ++t) {
            ++g_st.tv_tris;
            const uint32_t* tr = idx.data() + gd.ibase + 3 * t;
            const uint32_t c = tr[2];
            if (c < gd.vbase || c >= gd.vbase + nv) {
                ++g_st.tv_tbad;
                continue;
            }
            const bool adc = ((S.tf_expect[e0 + c - gd.vbase][2][3] >> 15) & 1) != 0;
            const bool ok = adc ? (tr[0] == c && tr[1] == c) : (c >= gd.vbase + 2 && tr[0] == c - 2 && tr[1] == c - 1);
            if (!ok) ++g_st.tv_tbad;
        }
    }
}

}  // namespace

namespace {

// orig: (none) the frame's GPU data, at its first world place: the scene waited for, the level's textures (re)loaded, the
// templates' new words, the records, the stream vertices, the tfrag draws dispatched (their vertices before any pass draws)
// (testing, M28b: RAC3_MRPW_INHASH=1) the frame's inputs to the GPU hashed, a line a frame: what prepare uploads, the batches' states
uint64_t inh_mix(uint64_t h, const void* p, size_t n) {
    const auto* b = static_cast<const uint8_t*>(p);
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 0x100000001b3ull;
    return h;
}
bool inhash_on() {
    static const bool on = std::getenv("RAC3_MRPW_INHASH") != nullptr;
    return on;
}
uint64_t g_inh_batches = 0xcbf29ce484222325ull, g_inh_tex = 0xcbf29ce484222325ull;
uint64_t g_inh_nb = 0;
std::vector<uint32_t>& desc_dbg() {
    static std::vector<uint32_t> d;
    return d;
}

// The GS state a run is drawn with (the replica's DrawState of its kick: gs_emu.cpp vertex_kick / host_group) and its level texture
struct RunKey {
    gs::DrawState st;
    int32_t tex = -1;
    uint8_t table = 0;
    bool operator==(const RunKey& o) const {
        const gs::DrawState &x = st, &y = o.st;
        return x.prim == y.prim && x.tex0 == y.tex0 && x.tex1 == y.tex1 && x.clamp == y.clamp && x.alpha == y.alpha && x.test == y.test && x.scissor == y.scissor &&
               x.texa == y.texa && x.fba == y.fba && x.frame == y.frame && x.zbuf == y.zbuf && x.colclamp == y.colclamp && x.pabe == y.pabe && x.fogcol == y.fogcol &&
               x.dthe == y.dthe && x.miptbp1 == y.miptbp1 && x.xyoffset == y.xyoffset && tex == o.tex && table == o.table;
    }
};
gs::DrawState state_of(const uint64_t* r) {
    const uint64_t prim = fld(r[0x1a], 0, 1) ? r[0x00] : (r[0x1b] & ~7ull) | (r[0x00] & 7);
    const int ctx = static_cast<int>(fld(prim, 9, 1));
    gs::DrawState s;
    s.prim = prim;
    s.tex0 = r[0x06 + ctx];
    s.clamp = r[0x08 + ctx];
    s.tex1 = r[0x14 + ctx];
    s.miptbp1 = r[0x34 + ctx];
    s.alpha = r[0x42 + ctx];
    s.test = r[0x47 + ctx];
    s.scissor = r[0x40 + ctx];
    s.fba = r[0x4a + ctx];
    s.frame = r[0x4c + ctx];
    s.zbuf = r[0x4e + ctx];
    s.texa = r[0x3b];
    s.colclamp = r[0x46];
    s.pabe = r[0x49];
    s.fogcol = r[0x3d];
    s.dthe = r[0x45];
    s.xyoffset = r[0x18 + ctx];
    return s;
}

// ---- (M5) the moby textures the assets do not name: the pictures the dry moby pieces' prims had in the GS replica's memory
// (gs_emu.h WorldMark::textures), the frame's so far; GL textures of them kept while they are used
std::vector<std::pair<uint64_t, std::shared_ptr<const gs::TexImage>>> g_frame_gs_tex;
struct GsTexGl {
    GLuint tex = 0;
    uint64_t used = 0;
    vk::GpuImage img;  // (M23, Vulkan: a one-layer array image)
};
std::unordered_map<uint64_t, GsTexGl> g_gs_tex_gl;  // by the picture's id
const gs::TexImage* gs_texture(uint64_t tex0) {
    for (size_t i = g_frame_gs_tex.size(); i-- > 0;)
        if (g_frame_gs_tex[i].first == tex0 && g_frame_gs_tex[i].second) return g_frame_gs_tex[i].second.get();
    for (size_t i = g_frame_gs_tex.size(); i-- > 0;)  // (the texture's registers, not TCC / TFX / the CLUT's)
        if ((g_frame_gs_tex[i].first & 0x3fffffffffull) == (tex0 & 0x3fffffffffull) && g_frame_gs_tex[i].second) return g_frame_gs_tex[i].second.get();
    return nullptr;
}
// orig: (none) (M23) gs_texture_gl's Vulkan form
vk::GpuImage& gs_texture_vk(const gs::TexImage& img) {
    GsTexGl& e = g_gs_tex_gl[img.id];
    e.used = g_st.frames;
    if (e.img.image != VK_NULL_HANDLE) return e.img;
    vk::create_image(static_cast<uint32_t>(img.w), static_cast<uint32_t>(img.h), VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                     VK_IMAGE_ASPECT_COLOR_BIT, e.img, 1, 0, VK_IMAGE_VIEW_TYPE_2D_ARRAY, 1);
    vk::upload_image_2d(e.img, img.px.data(), img.px.size() * 4, 0, 0, img.w, img.h);
    ++g_st.gs_tex_uploads;
    return e.img;
}
GLuint gs_texture_gl(const gs::TexImage& img) {
    GsTexGl& e = g_gs_tex_gl[img.id];
    e.used = g_st.frames;
    if (e.tex != 0) return e.tex;
    glGenTextures(1, &e.tex);
    glBindTexture(GL_TEXTURE_2D_ARRAY, e.tex);
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, img.w, img.h, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, img.px.data());
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, 0);
    ++g_st.gs_tex_uploads;
    return e.tex;
}
void gs_texture_frame() {  // (a frame's start: the old GL textures dropped)
    g_frame_gs_tex.clear();
    for (auto it = g_gs_tex_gl.begin(); it != g_gs_tex_gl.end();)
        if (it->second.used + 120 < g_st.frames) {
            if (it->second.img.image != VK_NULL_HANDLE) vk::destroy_image(it->second.img);  // (M23)
            if (it->second.tex != 0) glDeleteTextures(1, &it->second.tex);
            it = g_gs_tex_gl.erase(it);
        } else {
            ++it;
        }
}

// ---- (host) the alpha test's discard left out where no pixel can fail it (rac1's RAC1_PERF_OPAQUE, found while profiling a low-end
// target; its docs/performance.md) --------------------------------------------------------------------------------------------------
// Every world draw runs the replica's fragment shader, whose alpha test discards: so no draw had the GPU's early depth test (a
// discard puts the depth test after the shader). The world passes draw with the test on (TEST 0x5360b: GEQUAL 0x60, AFAIL RGB_ONLY,
// two passes: the Z, then the colour), and most of their runs cannot fail it: every texel they sample (TexRef::opaque) and every
// vertex colour have an alpha >= 0x80 and the test is GEQUAL / GREATER below 0x80; a run with the test off cannot either. Those runs
// are drawn with the same shader declaring the early fragment tests (g_prog[kProgs + i]): the same pixels, the discard never taken.
// rac1 also left its runs out of its second pass (the failing pixels'); RAC3's two passes are the replica's AFAIL split (Z, then the
// colour with LEQUAL), both kept: the same depth and colour as before, in the same order. 1 on (default), 0 off, 2 also a check: each
// such run drawn again, its failing pixels counted (an occlusion query, nothing written) - the report's count must be 0.
// orig: (none)
// (M47/M48) RAC3_PERF_OPAQUE_NOSPLIT: skip the AFAIL two-pass Z-only + colour-only split for batches that cannot fail the alpha test
// (`early` on every run), with opaque GS blending, !rgb_only, and ZTST ALWAYS or LEQUAL (not LESS, whose pass 2 switches to LEQUAL)
int perf_opaque_nosplit() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_OPAQUE_NOSPLIT");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    return m;
}
// (M48) RAC3_PERF_OPAQUE_NOBLEND: disable GPU blending on no_split batches whose GS blend equation evaluates to Cv = Cs
int perf_opaque_noblend() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_OPAQUE_NOBLEND");
        return e == nullptr ? 0 : std::atoi(e);
    }();
    return m;
}
bool g_fx_now = false;  // (M59) the mark being drawn is an effects' place (the sky, the particles, set 8: fx_range)
// (M59) RAC3_PERF_FAIL_ZPASS (with Graphics Original; gs_draw.h perf_original_on's values, default 1): whether the AFAIL split's Z pass of an
// effects' batch is left out (and then counted): its alpha test (TEST ATST) is NEVER and its fail mode (AFAIL) not ZB_ONLY, so every pixel of
// that pass is discarded. The effects' alone: the replica's own draws of that kind keep theirs - without it one of them (the first layer of
// a surface in two, level 29) now and then left 2 x 2 pixels of the target as they were, with the same commands each time (docs/rendering.md "M59")
bool fail_zpass_none(int atst, int afail) {
    static const int m = std::getenv("RAC3_PERF_FAIL_ZPASS") != nullptr ? std::atoi(std::getenv("RAC3_PERF_FAIL_ZPASS")) : 1;
    if (!g_fx_now || atst != 0 || afail == 2 || !gs::perf_original_on(m)) return false;
    ++gs::fx_counts().zpass;
    return true;
}
// (M59) RAC3_PERF_FX_DROP (Vulkan, with Graphics Original): the effects' blended pixels that leave the target as it is are discarded: on level
// 29's explosions 8 to 9 of 10 (the textures' empty borders), each read and written back, which the uncompressed targets of Graphics
// Original (M58) pay in full. Exact: only where the batch writes no alpha (its colour mask), no Z, and the blend's factors are the source's
// alpha F for the source and 1 or 1 - F for the target: with F = 0 the target's colour is Cd x 1 +- Cs x 0 = Cd; with the factor 1 (2) also
// where the source is black. With Graphics Enhanced the stream's own program, as before. The values: gs_draw.h perf_original_on (default 1)
int perf_fx_drop() {
    static const int m = std::getenv("RAC3_PERF_FX_DROP") != nullptr ? std::atoi(std::getenv("RAC3_PERF_FX_DROP")) : 1;
    return m;
}
int drop_of(const vk::GraphicsPipelineDesc& d) {
    if (!d.blend_enable || (d.color_write_mask & VK_COLOR_COMPONENT_A_BIT) != 0 || d.depth_write) return 0;
    if (d.color_blend_op != VK_BLEND_OP_ADD && d.color_blend_op != VK_BLEND_OP_REVERSE_SUBTRACT) return 0;
    if (d.src_color_blend != VK_BLEND_FACTOR_SRC_ALPHA && d.src_color_blend != VK_BLEND_FACTOR_SRC1_ALPHA) return 0;
    if (d.dst_color_blend == VK_BLEND_FACTOR_ONE) return 2;
    return d.dst_color_blend == VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA || d.dst_color_blend == VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA ? 1 : 0;
}
// (M48) true when GS blending evaluates to Cv = Cs (output alpha = FragColor.a), independent of Cd/Ad.
// `alpha_is_1` holds only when every pixel in the batch has min(o.a * (255/128), 1.0f) == 1.0f.
bool blend_is_opaque(const gs::DrawState& st, bool alpha_is_1) {
    if (fld(st.prim, 6, 1) == 0) return true;  // ABE == 0
    const uint32_t a = fld(st.alpha, 0, 2), b = fld(st.alpha, 2, 2), c = fld(st.alpha, 4, 2), d = fld(st.alpha, 6, 2);
    const uint32_t fix = fld(st.alpha, 32, 8);
    const bool c_is_1 = (c == 0 && alpha_is_1) || (c == 2 && fix >= 0x80u);
    if (a == 0 && b == 1 && d == 1) return c_is_1;                      // (Cs - Cd) * C + Cd
    if (a == b && d == 0) return true;                                  // (A - A) * C + Cs = Cs
    if (a == 0 && b == 2 && d == 2) return c_is_1;                      // (Cs - 0) * C + 0 = Cs
    if (a == 1 && b == 0 && d == 0 && c == 2 && fix == 0) return true;  // (Cd - Cs) * 0 + Cs = Cs
    return false;
}
int perf_opaque() {
    static const int m = std::getenv("RAC3_PERF_OPAQUE") != nullptr ? std::atoi(std::getenv("RAC3_PERF_OPAQUE")) : 1;
    return m;
}
// orig: (none) whether a run's pixels can fail its alpha test (rac1's alpha_state, on the run's GS state): 0 the test off, 1 on but no
// pixel can fail (the texel's and the vertex colour's alpha >= 0x80 where the texture function uses them), 2 they can; `vert_opq` every
// vertex colour the run draws with has an alpha >= 0x80
uint8_t alpha_state(const RunKey& k, bool vert_opq) {
    const gs::DrawState& st = k.st;
    if (fld(st.test, 0, 1) == 0) return 0;
    const uint32_t atst = fld(st.test, 1, 3), aref = fld(st.test, 4, 8);
    if (!((atst == 5u && aref <= 0x7fu) || (atst == 6u && aref < 0x7fu))) return 2;
    const bool tme = fld(st.prim, 4, 1) != 0;
    const uint32_t tfx = fld(st.tex0, 35, 2), tcc = fld(st.tex0, 34, 1);
    bool tex_opq = false;  // (a level texture's; a texture not known is drawn white, 0x80; a moby texture the assets do not name: not known here)
    if (tme) {
        if (const TexRef* r = tex_ref(k.table, k.tex)) tex_opq = r->opaque;
        else if (k.tex != mrpm::kSpecialTexture)
            tex_opq = true;
    }
    bool opq;
    if (!tme || tcc == 0u) opq = vert_opq;           // (the alpha the vertex colour's)
    else if (tfx == 1u || tfx == 3u) opq = tex_opq;  // (DECAL / HIGHLIGHT2: the texel's)
    else opq = tex_opq && vert_opq;                  // (MODULATE: the product x 2; HIGHLIGHT: the sum)
    return opq ? 1 : 2;
}
// orig: (none) whether alpha_state reads `vert_opq` for this state (else the vertices' colours need not be looked at)
bool alpha_state_needs_vert(const RunKey& k) {
    const gs::DrawState& st = k.st;
    if (fld(st.test, 0, 1) == 0) return false;
    const uint32_t atst = fld(st.test, 1, 3), aref = fld(st.test, 4, 8);
    if (!((atst == 5u && aref <= 0x7fu) || (atst == 6u && aref < 0x7fu))) return false;
    const uint32_t tfx = fld(st.tex0, 35, 2);
    return fld(st.prim, 4, 1) == 0 || fld(st.tex0, 34, 1) == 0 || tfx == 0u || tfx == 2u;
}
// orig: (none) whether every vertex colour a run draws with has an alpha >= 0x80: a tfrag draw's lit colours (TfragDraw::vopq), a
// shrub instance's alpha (its record's colours), a tie instance's colours (the record's, the vertex shader picks one per triangle);
// the mobys' and the streams' not looked at
bool run_vert_opaque(const SceneFrame& S, const SceneRun& r) {
    switch (r.kind) {
    case RunKind::Tfrag:
        return r.a < S.tfrag.draws.size() && S.tfrag.draws[r.a].vopq;
    case RunKind::Shrub:
        return (S.recs[S.gdraws[r.a].rec + 16] >> 24) >= 0x80u;
    case RunKind::Tie: {
        static thread_local const SceneFrame* last_s = nullptr;
        static thread_local uint32_t last_a = ~0u;
        static thread_local bool last_v = false;
        if (last_s == &S && last_a == r.a) return last_v;
        const GpuDraw& g = S.gdraws[r.a];
        const uint32_t ncol = g.tie != nullptr ? g.tie->ncol : 0;
        bool v = ncol != 0;
        for (uint32_t c = 0; c < ncol && v; ++c) v = (S.recs[g.rec + kTieRecHead + c] >> 24) >= 0x80u;
        last_s = &S, last_a = r.a, last_v = v;
        return v;
    }
    default:
        return false;
    }
}

// ---- (host) a tie / shrub instance's runs' states taken from the instance before it (rac1's RAC1_PERF_PKT_MEMO, found while profiling
// a low-end target) -----------------------------------------------------------------------------------------------------------------
// A shrub packet's instances, and a tie class's draws in a row, are drawn by one template with the same A+D values: the same writes
// before each run, so - from the same GS registers - the same states. Each run's state is made from the registers (state_of) and
// compared with the batch's (RunKey ==); an instance whose registers as it starts (its first writes before) and whose writes are the
// instance before's takes that one's run states and their sameness to the run before, instead: the same batches (the states are a
// function of those inputs). 1 on (default), 0 off, 2 a check: every state taken compared with the one made (the report: 0 differ).
// orig: (none)
int pkt_memo_mode() {
    static const int m = std::getenv("RAC3_PERF_PKT_MEMO") != nullptr ? std::atoi(std::getenv("RAC3_PERF_PKT_MEMO")) : 1;
    return m;
}
struct DrawMemo {
    bool valid = false;
    const GpuTpl* tpl = nullptr;
    RunKind kind = RunKind::Stream;
    uint32_t n = 0, w0 = 0, w1 = 0;  // its runs; its writes [w0, w1) in the frame's (from the end of the run before its first)
    uint64_t regs[0x80] = {};        // the registers as it started
    int32_t tex[2] = {-1, -1};
    uint8_t table[2] = {0, 0};
    std::vector<RunKey> keys;        // per template run its state
    std::vector<uint8_t> eqprev;     // per template run: its state the run before's
};
bool writes_same(const SceneFrame& S, uint32_t a, uint32_t b, uint32_t n) {
    for (uint32_t i = 0; i < n; ++i) {
        const SceneWrite &x = S.writes[a + i], &y = S.writes[b + i];
        if (x.reg != y.reg || x.v != y.v || x.tex != y.tex || x.table != y.table) return false;
    }
    return true;
}

// ---- (M28c) the frame's batches and draw commands made on the scene's workers (rac1's build_triangles there, RAC1_MRPW_BUILD_THREAD) --
// A place's batches are a function of the scene and of the GS's registers as its range starts (the replica's, WorldMark::regs): the
// workers plan each place from the registers the same place had the frame before (its pass, its order among them), and the drawing
// takes the plan only where the place's own registers are those (a 1 KB compare), else it makes the batches as before. The draw
// commands (per run: its arrays / elements command and its words) and the tfrag GPU frame are the scene's and the asset's alone.
// The run's alpha state (alpha_state: the level's textures, the drawing's) stays the drawing's; the vertex colours' part
// (run_vert_opaque: the scene's) is planned. 1 on (default), 0 off (the batches and commands made on the main thread, as before),
// 2 a check: the plans made and the batches and commands made as before too, compared (the report: 0 differ), the old ones drawn.
// orig: (none)
int plan_mode() {
    static const int m = std::getenv("RAC3_PERF_PLAN_THREAD") != nullptr ? std::atoi(std::getenv("RAC3_PERF_PLAN_THREAD")) : 1;
    return m;
}
// the places' registers last drawn with (the drawing's, the plans' guess for the next frame), by (pass, order among the scene's
// passes of that pass)
std::mutex g_pred_mu;
std::map<std::pair<int, int>, std::array<uint64_t, 0x80>> g_pred;
// the registers state_of reads (both contexts'): a place's batches depend on these of its registers alone (the instances' memo
// compares them all, but takes the same states either way: only its hit count may differ)
constexpr uint8_t kStateRegs[] = {0x00, 0x1a, 0x1b, 0x06, 0x07, 0x08, 0x09, 0x14, 0x15, 0x34, 0x35, 0x42, 0x43, 0x47, 0x48,
                                  0x40, 0x41, 0x4a, 0x4b, 0x4c, 0x4d, 0x4e, 0x4f, 0x3b, 0x46, 0x49, 0x3d, 0x45, 0x18, 0x19};
bool state_regs_same(const uint64_t* a, const uint64_t* b) {
    for (const uint8_t r : kStateRegs)
        if (a[r] != b[r]) return false;
    return true;
}
int pass_order(const SceneFrame& S, size_t idx) {
    int ord = 0;
    for (size_t i = 0; i < idx; ++i) ord += S.passes[i].pass == S.passes[idx].pass ? 1 : 0;
    return ord;
}
}  // namespace

struct WorldPlan {
    struct Batch {
        RunKey key;
        uint32_t first = 0, n = 0;  // its runs in `runs`
    };
    struct Pass {
        bool ok = false;
        uint64_t regs[0x80] = {};  // the registers it was planned from
        std::vector<Batch> batches;
        std::vector<uint32_t> runs;  // the batches' runs (the scene's indices), in order
        std::vector<uint8_t> vopq;   // per run: its vertex colours' alpha all >= 0x80 (run_vert_opaque; where alpha_state reads it)
        uint64_t triangles = 0, memo_gdraws = 0, memo_hits = 0, memo_checked = 0, memo_bad = 0;
    };
    std::vector<Pass> passes;  // by the scene's pass index (the world's and the mobys'; the effects' not planned)
    // the draw commands of the runs [0, cmd_runs) (the effects' runs, merged at the drawing, after them: made there)
    bool cmds = false;
    size_t cmd_runs = 0;
    TfragGpuFrame tf;
    std::vector<uint32_t> tf_ntri, cmda, cmde, desc;
    // (M56, RAC3_PERF_SCENE_TAIL) the runs [0, cmd_runs)' kept-vertex slots (assign_slots', in desc's word 7) made too, their count
    bool slots = false;
    uint32_t wpc_slots = 0;
};

namespace {
// orig: (none) a place's batches from the registers `regs0`: mrp_world_draw_mark's loop without the drawing (the same states, the
// same instances' memo, the same batches)
void plan_pass(const SceneFrame& S, const ScenePass& sp, const uint64_t* regs0, WorldPlan::Pass& P) {
    std::memcpy(P.regs, regs0, sizeof P.regs);
    uint64_t regs[0x80];
    std::memcpy(regs, regs0, sizeof regs);
    int32_t tex[2] = {-1, -1};
    uint8_t table[2] = {0, 0};
    uint32_t w = sp.wfirst;
    RunKey cur;
    bool have = false;
    uint32_t bfirst = 0;
    const int opq = perf_opaque(), memo = pkt_memo_mode();
    static thread_local DrawMemo M;
    M.valid = false;
    bool blk = false, blk_hit = false;
    uint32_t blk_a = 0, blk_n = 0;
    int32_t blk_last = -1;
    RunKey made;
    // run_vert_opaque, its tie instance's answer kept for this place only (its own keeps it by the scene's address, which a later
    // frame's scene may have)
    uint32_t lc_a = ~0u;
    bool lc_v = false;
    auto vopq_of = [&](const SceneRun& r) {
        if (r.kind != RunKind::Tie) return run_vert_opaque(S, r);
        if (r.a == lc_a) return lc_v;
        const GpuDraw& g = S.gdraws[r.a];
        const uint32_t ncol = g.tie != nullptr ? g.tie->ncol : 0;
        bool v = ncol != 0;
        for (uint32_t c = 0; c < ncol && v; ++c) v = (S.recs[g.rec + kTieRecHead + c] >> 24) >= 0x80u;
        lc_a = r.a, lc_v = v;
        return v;
    };
    auto flush = [&] {
        const uint32_t n = static_cast<uint32_t>(P.runs.size()) - bfirst;
        if (n != 0) P.batches.push_back({cur, bfirst, n});
        bfirst = static_cast<uint32_t>(P.runs.size());
    };
    for (uint32_t ri = sp.run_first; ri < sp.run_first + sp.run_count; ++ri) {
        const SceneRun& r = S.runs[ri];
        if (memo != 0 && (r.kind == RunKind::Tie || r.kind == RunKind::Shrub) && r.b == 0) {
            const GpuDraw& gd = S.gdraws[r.a];
            const uint32_t n = static_cast<uint32_t>(gd.tpl->runs.size()), end = sp.run_first + sp.run_count;
            blk = n != 0 && ri + n <= end && S.runs[ri + n - 1].a == r.a && S.runs[ri + n - 1].kind == r.kind && S.runs[ri + n - 1].b == n - 1;
            blk_hit = false;
            if (blk) {
                ++P.memo_gdraws;
                const uint32_t w1 = std::min<uint32_t>(S.runs[ri + n - 1].wend, static_cast<uint32_t>(S.writes.size()));
                const uint32_t w0 = std::min(w, w1);
                blk_hit = M.valid && M.tpl == gd.tpl && M.kind == r.kind && M.n == n && M.w1 - M.w0 == w1 - w0 && tex[0] == M.tex[0] && tex[1] == M.tex[1] &&
                          table[0] == M.table[0] && table[1] == M.table[1] && std::memcmp(regs, M.regs, sizeof regs) == 0 && writes_same(S, M.w0, w0, w1 - w0);
                if (blk_hit) {
                    ++P.memo_hits;
                } else {
                    M.valid = false;
                    M.tpl = gd.tpl, M.kind = r.kind, M.n = n, M.w0 = w0, M.w1 = w1;
                    std::memcpy(M.regs, regs, sizeof regs);
                    M.tex[0] = tex[0], M.tex[1] = tex[1], M.table[0] = table[0], M.table[1] = table[1];
                    M.keys.resize(n);
                    M.eqprev.resize(n);
                }
                blk_a = r.a, blk_n = n, blk_last = -1;
            }
        }
        for (; w < r.wend && w < S.writes.size(); ++w) {
            const SceneWrite& sw = S.writes[w];
            regs[sw.reg & 0x7f] = sw.v;
            if (sw.reg == 0x06 || sw.reg == 0x07) {
                tex[sw.reg - 0x06] = sw.tex;
                table[sw.reg - 0x06] = sw.table;
            }
        }
        const bool in_blk = blk && r.a == blk_a && (r.kind == RunKind::Tie || r.kind == RunKind::Shrub);
        const RunKey* kp = nullptr;
        if (in_blk) {
            if (!blk_hit) {
                RunKey& k = M.keys[r.b];
                k.st = state_of(regs);
                const int ctx = static_cast<int>(fld(k.st.prim, 9, 1));
                k.tex = tex[ctx];
                k.table = table[ctx];
                M.eqprev[r.b] = r.b > 0 && k == M.keys[r.b - 1] ? 1 : 0;
                if (r.b + 1 == blk_n) M.valid = true;
            }
            kp = &M.keys[r.b];
            if (r.b + 1 == blk_n) blk = false;
        }
        if ((r.kind == RunKind::Stream && r.b == 0) || (r.kind == RunKind::Tfrag && r.c == 0)) continue;
        if (r.kind == RunKind::Shrub && S.recs[S.gdraws[r.a].rec + 41] != 0) continue;
        if (r.kind == RunKind::Tfrag) P.triangles += r.c;
        else if (r.kind == RunKind::Stream) P.triangles += r.b / 3;
        else P.triangles += S.gdraws[r.a].tpl->runs[r.b].n / 3;
        if (kp == nullptr || (blk_hit && in_blk && memo == 2)) {
            made.st = state_of(regs);
            const int ctx = static_cast<int>(fld(made.st.prim, 9, 1));
            made.tex = tex[ctx];
            made.table = table[ctx];
            if (kp != nullptr) {
                ++P.memo_checked;
                if (!(made == *kp)) ++P.memo_bad;
            }
            kp = &made;
        }
        const bool same = in_blk && blk_last >= 0 && static_cast<uint32_t>(blk_last) + 1 == r.b ? M.eqprev[r.b] != 0 : have && *kp == cur;
        if (in_blk) blk_last = static_cast<int32_t>(r.b);
        if (!same) {
            flush();
            cur = *kp;
            have = true;
        }
        P.runs.push_back(ri);
        P.vopq.push_back(opq != 0 && alpha_state_needs_vert(cur) && vopq_of(r) ? 1 : 0);
    }
    flush();
    P.ok = true;
}

// orig: (none) the tfrag GPU frame of the scene's tfrag draws (their slots, the plans' runs: prepare's, before M28c there)
void make_tfrag_frame(const SceneFrame& S, const TfragLevel& tl, TfragGpuFrame& tf, std::vector<uint32_t>& ntri) {
    tf = TfragGpuFrame{};
    ntri.clear();
    const TfragFrame& T = S.tfrag;
    for (const TfragDraw& d : T.draws) {
        const TfragEntryGpu& e = tl.entries[d.entry];
        const TfragPlan* pl = e.plan(d.lod, d.code, d.b);
        TfragGpuDraw gd{};
        gd.image = e.gpu_image[d.lod];
        gd.nq = static_cast<uint32_t>(e.image[d.lod].size() / 16);
        gd.plan = pl != nullptr ? pl->gpu_first : 0;
        gd.colour = d.colour;
        gd.col_addr = e.colour_addr[d.lod];
        gd.col_count = e.colour_count[d.lod];
        gd.view = d.view;
        gd.consts = d.consts;
        gd.vbase = tf.nverts;
        gd.ibase = tf.nidx;
        gd.rbase = static_cast<uint32_t>(tf.runs.size() / 4);
        const uint32_t nv = pl != nullptr ? static_cast<uint32_t>(pl->verts.size()) : 0, nt = pl != nullptr ? pl->ntris : 0;
        tf.nverts += nv;
        tf.nidx += 3 * nt;
        if (pl != nullptr) tf.runs.resize(tf.runs.size() + 4 * pl->runs.size(), 0);
        tf.draws.push_back(gd);
        ntri.push_back(nt);
    }
    for (const auto& v : T.views) tf.vu_views.insert(tf.vu_views.end(), v.begin(), v.end());
    for (const auto& c : T.consts) tf.consts.insert(tf.consts.end(), c.begin(), c.end());
    tf.colours = T.colours;
}
// orig: (none) the tfrag draws reading past the frame's triangles emptied (rac/facade/index_range.h: a Radeon RX 5000 can hang on one)
void refuse_tfrag_commands(std::vector<uint32_t>& cmde, const TfragGpuFrame& tf) {
    const uint64_t have = vk::is_active() ? std::min<uint64_t>(tf.nidx, tfrag_gpu_vk_indices()) : tf.nidx;
    const size_t bad = rac::gpu::refuse_indexed_commands(cmde.data(), cmde.size() / 5, 20, have);
    static int said = 0;
    if (bad != 0 && said++ < 8) std::fprintf(stderr, "[mrpw tfrag] %zu draws past the %llu indices of the frame refused\n", bad, static_cast<unsigned long long>(have));
}

// orig: (none) (M56) make_commands' loop alone: the runs [from, to)'s words (the vectors already at their sizes, the range's words zero)
void make_commands_runs(const SceneFrame& S, const TfragGpuFrame& tf, size_t from, size_t to, std::vector<uint32_t>& cmda, std::vector<uint32_t>& cmde,
                        std::vector<uint32_t>& desc) {
    for (size_t i = from; i < to; ++i) {
        const SceneRun& r = S.runs[i];
        uint32_t* a = &cmda[4 * i];
        uint32_t* e = &cmde[5 * i];
        uint32_t* d = &desc[8 * i];
        a[1] = e[1] = 1;
        a[3] = e[4] = static_cast<uint32_t>(i);
        switch (r.kind) {
        case RunKind::Stream: a[0] = r.b; a[2] = r.a; break;
        case RunKind::Tfrag: e[0] = 3 * r.c; e[2] = tf.draws[r.a].ibase + 3 * r.b; break;
        case RunKind::Moby: {
            const GpuDraw& g = S.gdraws[r.a];
            const GpuTpl& t = *g.tpl;
            const GpuTpl::Run& tr = t.runs[r.b];
            a[0] = tr.n;
            a[2] = tr.first;
            d[0] = t.kv;
            d[2] = t.uv;
            d[3] = g.rec;
            d[4] = tr.first;
            break;
        }
        case RunKind::Shrub:
        case RunKind::Tie: {
            const GpuDraw& g = S.gdraws[r.a];
            const GpuTpl& t = *g.tpl;
            const GpuTpl::Run& tr = t.runs[r.b];
            const bool tie = r.kind == RunKind::Tie;
            if (!tie && S.recs[g.rec + 41] != 0) break;
            a[0] = tr.n;
            a[2] = tr.first;
            d[0] = t.kv;
            d[1] = tie ? t.lw : t.pos;
            d[2] = t.uv;
            d[3] = g.rec;
            d[4] = tr.first;
            d[5] = g.dyn ? 1 : 0;
            d[6] = tie ? kTieRecHead + g.tie->ncol : 0;
            break;
        }
        }
    }
}
// orig: (none) the draw commands and words of the runs [from, to) (arrays: stream / shrub / tie / moby; elements: tfrag; the run's
// index its baseInstance), the vectors at their sizes for `to` runs (prepare's, before M28c there)
void make_commands(const SceneFrame& S, const TfragGpuFrame& tf, size_t from, size_t to, std::vector<uint32_t>& cmda, std::vector<uint32_t>& cmde,
                   std::vector<uint32_t>& desc) {
    cmda.resize(4 * to, 0);
    cmde.resize(5 * to, 0);
    desc.resize(8 * to, 0);
    std::fill(cmda.begin() + static_cast<std::ptrdiff_t>(4 * from), cmda.end(), 0u);
    std::fill(cmde.begin() + static_cast<std::ptrdiff_t>(5 * from), cmde.end(), 0u);
    std::fill(desc.begin() + static_cast<std::ptrdiff_t>(8 * from), desc.end(), 0u);
    make_commands_runs(S, tf, from, to, cmda, cmde, desc);
}
// orig: (none) (M34, RAC3_PERF_CASTER_REPLAY) each shrub / tie / moby run's first slot of the casters' kept vertices (its command's word
// b.w, desc's 7: a prefix sum of the runs' vertex counts in run order); the frame's count of slots
uint32_t g_wpc_slots = 0;
void assign_slots(const SceneFrame& S, const std::vector<uint32_t>& cmda, std::vector<uint32_t>& desc) {
    uint32_t n = 0;
    const size_t m = std::min({S.runs.size(), cmda.size() / 4, desc.size() / 8});
    for (size_t i = 0; i < m; ++i) {
        const RunKind k = S.runs[i].kind;
        if (k != RunKind::Shrub && k != RunKind::Tie && k != RunKind::Moby) continue;
        desc[8 * i + 7] = n;
        n += cmda[4 * i];
    }
    g_wpc_slots = n;
}
struct PlanStats {
    std::atomic<uint64_t> planned{0}, used{0}, other_regs{0}, none{0}, cmds_used{0}, chk_places{0}, chk_bad{0}, chk_cmds{0}, chk_cmds_bad{0};
    std::atomic<uint64_t> chk_slots{0}, chk_slots_bad{0};  // (M56, RAC3_PERF_SCENE_TAIL=2) the workers' slots against assign_slots'
} g_plan_st;
}  // namespace

bool mrp_world_plan_on() { return plan_mode() != 0 && std::getenv("RAC3_MRPW_TFRAG_VERIFY") == nullptr; }
std::shared_ptr<WorldPlan> mrp_world_plan_new() { return std::make_shared<WorldPlan>(); }
void mrp_world_plan_passes(WorldPlan& P, const SceneFrame& S, size_t lo, size_t hi) {
    if (P.passes.size() < hi) P.passes.resize(hi);
    for (size_t i = lo; i < hi; ++i) {
        const ScenePass& sp = S.passes[i];
        if (fx_range(sp.pass)) continue;
        std::array<uint64_t, 0x80> regs;
        {
            const std::lock_guard<std::mutex> lk(g_pred_mu);
            const auto it = g_pred.find({sp.pass, pass_order(S, i)});
            if (it == g_pred.end()) continue;  // (no place of it drawn yet: the drawing makes it)
            regs = it->second;
        }
        plan_pass(S, sp, regs.data(), P.passes[i]);
        ++g_plan_st.planned;
    }
}
void mrp_world_plan_size(WorldPlan& P, size_t n) { P.passes.resize(n); }
void mrp_world_plan_move(WorldPlan& P, WorldPlan&& from, size_t at, size_t n, uint32_t run_shift) {
    for (size_t k = 0; k < n && k < from.passes.size() && at + k < P.passes.size(); ++k) {
        WorldPlan::Pass& x = from.passes[k];
        for (uint32_t& r : x.runs) r += run_shift;
        P.passes[at + k] = std::move(x);
    }
}
void mrp_world_plan_append(WorldPlan& P, WorldPlan&& from, size_t at, uint32_t run_shift) {
    P.passes.resize(at);
    for (WorldPlan::Pass& x : from.passes) {
        for (uint32_t& r : x.runs) r += run_shift;
        P.passes.push_back(std::move(x));
    }
}
void mrp_world_plan_commands(WorldPlan& P, const SceneFrame& S, int level) {
    const std::shared_ptr<const WorldAssets> A = world_assets_for(level);
    if (A == nullptr) return;
    make_tfrag_frame(S, world_assets_tfrag(*A), P.tf, P.tf_ntri);
    make_commands(S, P.tf, 0, S.runs.size(), P.cmda, P.cmde, P.desc);
    P.cmd_runs = S.runs.size();
    P.cmds = true;
}

// (M56, RAC3_PERF_SCENE_TAIL) mrp_world_plan_commands in parts: the tfrag frame and the vectors at their sizes (zeroed), then the
// runs' commands by ranges (each range's words its own: the workers make them side by side), then the plan marked as having them
bool mrp_world_plan_commands_begin(WorldPlan& P, const SceneFrame& S, int level) {
    const std::shared_ptr<const WorldAssets> A = world_assets_for(level);
    if (A == nullptr) return false;
    make_tfrag_frame(S, world_assets_tfrag(*A), P.tf, P.tf_ntri);
    const size_t n = S.runs.size();
    P.cmda.assign(4 * n, 0u);
    P.cmde.assign(5 * n, 0u);
    P.desc.assign(8 * n, 0u);
    return true;
}
void mrp_world_plan_commands_range(WorldPlan& P, const SceneFrame& S, size_t from, size_t to) {
    make_commands_runs(S, P.tf, from, to, P.cmda, P.cmde, P.desc);
}
void mrp_world_plan_commands_end(WorldPlan& P, const SceneFrame& S) {
    P.cmd_runs = S.runs.size();
    P.cmds = true;
    // (assign_slots' loop on these runs: the drawing takes it when the effects' runs merged after them have no slots - their kinds)
    uint32_t n = 0;
    for (size_t i = 0; i < P.cmd_runs; ++i) {
        const RunKind k = S.runs[i].kind;
        if (k != RunKind::Shrub && k != RunKind::Tie && k != RunKind::Moby) continue;
        P.desc[8 * i + 7] = n;
        n += P.cmda[4 * i];
    }
    P.wpc_slots = n;
    P.slots = true;
}
// (M56, RAC3_PERF_SCENE_TAIL=2) two plans' passes [lo, hi) the same (those planned from the same registers; the others counted apart)
int mrp_world_plans_same(const WorldPlan& a, const WorldPlan& b, size_t lo, size_t hi, uint64_t& compared, uint64_t& other_regs) {
    int differ = 0;
    for (size_t i = lo; i < hi; ++i) {
        const bool ia = i < a.passes.size(), ib = i < b.passes.size();
        if (!ia || !ib) {
            differ += ia != ib ? 1 : 0;
            continue;
        }
        const WorldPlan::Pass &x = a.passes[i], &y = b.passes[i];
        if (x.ok != y.ok) { ++other_regs; continue; }  // (planned or not by the registers known then: g_pred's first entry of a place)
        if (!x.ok) continue;
        if (std::memcmp(x.regs, y.regs, sizeof x.regs) != 0) { ++other_regs; continue; }
        ++compared;
        bool same = x.runs == y.runs && x.vopq == y.vopq && x.batches.size() == y.batches.size() && x.triangles == y.triangles;
        for (size_t k = 0; same && k < x.batches.size(); ++k)
            same = x.batches[k].key == y.batches[k].key && x.batches[k].first == y.batches[k].first && x.batches[k].n == y.batches[k].n;
        differ += same ? 0 : 1;
    }
    return differ;
}
bool mrp_world_plan_cmds_same(const WorldPlan& a, const WorldPlan& b) {
    // (the slots' words, desc's 7, made by mrp_world_plan_commands_end alone: checked at the drawing, prepare)
    if (!(a.cmds == b.cmds && a.cmd_runs == b.cmd_runs && a.cmda == b.cmda && a.cmde == b.cmde && a.tf_ntri == b.tf_ntri && a.desc.size() == b.desc.size()))
        return false;
    for (size_t i = 0; i < a.desc.size(); ++i)
        if ((i & 7) != 7 && a.desc[i] != b.desc[i]) return false;
    return true;
}

namespace {

// orig: (none) the frame's GPU data (once a scene): the tfrag frame dispatched, the commands and words uploaded (M28c: the workers' when planned)
bool prepare_new(WorldFrame& wf);
bool prepare(WorldFrame& wf) {
    // (M32: by the capture's serial - the scene's is the worker's to write until ready() below, ThreadSanitizer's data race; the scene
    // takes the capture's at its build's start, so the same frames are skipped)
    if (g_prepared == wf.cap->serial && g_prepared != 0) return g_prepared_ok && wf.scene.ok;
    g_prepared_ok = false;
    g_prepared_ok = prepare_new(wf);
    return g_prepared_ok;
}
bool prepare_new(WorldFrame& wf) {
    const auto t0 = std::chrono::steady_clock::now();
    {
        const prof::Zone wait_zone(prof::kSceneWait);  // (M28b: the wait for the scene's workers, apart from the drawing's own work)
        wf.ready();
    }
    g_prepared = wf.scene.serial;
    SceneFrame& S = wf.scene;
    if (!S.ok || !init_gl()) return false;
    const int level = wf.cap->level;
    const WorldAssets* const A = wf.assets.get();  // (the build's: the scene's tfrag draws are its entries')
    if (A == nullptr) return false;
    if (!g_level.loaded || g_level.id != level) {
        free_level(g_level);
        g_level.id = level;
        load_textures(g_level);
        g_level.loaded = true;
    }
    wear_skin(g_level);
    ++g_st.frames;
    WorldPlan* const P = plan_mode() != 0 && wf.plan && wf.plan->cmds && wf.plan->cmd_runs <= S.runs.size() ? wf.plan.get() : nullptr;
    const TfragLevel& tl = world_assets_tfrag(*A);
    const TfragFrame& T = S.tfrag;
    g_tfrag_alpha1.resize(T.draws.size());
    for (size_t d = 0; d < T.draws.size(); ++d) {
        const TfragDraw& td = T.draws[d];
        const TfragPlan* pl = td.entry < tl.entries.size() ? tl.entries[td.entry].plan(td.lod, td.code, td.b) : nullptr;
        g_tfrag_alpha1[d] = (pl != nullptr && pl->form >= 2) ? 1 : 0;
    }
    if (P != nullptr && plan_mode() == 1) {  // (M28c) the tfrag frame and the commands the scene's workers made; the effects' runs' here
        ++g_plan_st.cmds_used;
        g_tf = std::move(P->tf);
        g_tf_ntri = std::move(P->tf_ntri);
        if (!T.draws.empty() && tfrag_gpu_ready()) {
            tfrag_gpu_level(tl);
            tfrag_gpu_dispatch(g_tf, sizeof(TfragGpuVertex));
        }
        std::vector<uint32_t>& desc = desc_dbg();
        desc = std::move(P->desc);
        static std::vector<uint32_t> cmda, cmde;
        cmda = std::move(P->cmda);
        cmde = std::move(P->cmde);
        make_commands(S, g_tf, P->cmd_runs, S.runs.size(), cmda, cmde, desc);
        refuse_tfrag_commands(cmde, g_tf);
        // (M34) the slots; (M56, RAC3_PERF_SCENE_TAIL) the workers' for the runs they made the commands of, when the effects' runs after
        // them take none (assign_slots skips their kinds: the same words and count)
        bool slots = P->slots;
        for (size_t i = P->cmd_runs; slots && i < S.runs.size(); ++i) {
            const RunKind k = S.runs[i].kind;
            slots = k != RunKind::Shrub && k != RunKind::Tie && k != RunKind::Moby;
        }
        if (slots) {
            g_wpc_slots = P->wpc_slots;
            static const bool chk = std::getenv("RAC3_PERF_SCENE_TAIL") != nullptr && std::atoi(std::getenv("RAC3_PERF_SCENE_TAIL")) == 2;
            if (chk) {  // (testing, =2: assign_slots on a copy, compared)
                static std::vector<uint32_t> d2;
                d2 = desc;
                assign_slots(S, cmda, d2);
                ++g_plan_st.chk_slots;
                if (d2 != desc || g_wpc_slots != P->wpc_slots) ++g_plan_st.chk_slots_bad;
                g_wpc_slots = P->wpc_slots;
            }
        } else {
            assign_slots(S, cmda, desc);
        }
        if (vk::is_active()) {
            g_vkw.cmda.swap(cmda);
            g_vkw.cmde.swap(cmde);
            g_vkw.desc.swap(desc);
        } else {
            upload(g_desc_buf, g_desc_cap, desc.data(), desc.size() * 4);
            glBindBuffer(GL_DRAW_INDIRECT_BUFFER, g_cmda_buf);
            if (cmda.size() * 4 > g_cmda_cap) g_cmda_cap = std::max(cmda.size() * 4, g_cmda_cap * 3 / 2);
            glBufferData(GL_DRAW_INDIRECT_BUFFER, static_cast<GLsizeiptr>(std::max<size_t>(g_cmda_cap, 16)), nullptr, GL_STREAM_DRAW);
            if (!cmda.empty()) glBufferSubData(GL_DRAW_INDIRECT_BUFFER, 0, static_cast<GLsizeiptr>(cmda.size() * 4), cmda.data());
            glBindBuffer(GL_DRAW_INDIRECT_BUFFER, g_cmde_buf);
            if (cmde.size() * 4 > g_cmde_cap) g_cmde_cap = std::max(cmde.size() * 4, g_cmde_cap * 3 / 2);
            glBufferData(GL_DRAW_INDIRECT_BUFFER, static_cast<GLsizeiptr>(std::max<size_t>(g_cmde_cap, 16)), nullptr, GL_STREAM_DRAW);
            if (!cmde.empty()) glBufferSubData(GL_DRAW_INDIRECT_BUFFER, 0, static_cast<GLsizeiptr>(cmde.size() * 4), cmde.data());
            glBindBuffer(GL_DRAW_INDIRECT_BUFFER, 0);
        }
    } else {
    // the tfrag draws: their slots (vertices, triangles), the plan's runs
    g_tf = TfragGpuFrame{};
    g_tf_ntri.clear();
    for (const TfragDraw& d : T.draws) {
        const TfragEntryGpu& e = tl.entries[d.entry];
        const TfragPlan* pl = e.plan(d.lod, d.code, d.b);
        TfragGpuDraw gd{};
        gd.image = e.gpu_image[d.lod];
        gd.nq = static_cast<uint32_t>(e.image[d.lod].size() / 16);
        gd.plan = pl != nullptr ? pl->gpu_first : 0;
        gd.colour = d.colour;
        gd.col_addr = e.colour_addr[d.lod];
        gd.col_count = e.colour_count[d.lod];
        gd.view = d.view;
        gd.consts = d.consts;
        gd.vbase = g_tf.nverts;
        gd.ibase = g_tf.nidx;
        gd.rbase = static_cast<uint32_t>(g_tf.runs.size() / 4);
        const uint32_t nv = pl != nullptr ? static_cast<uint32_t>(pl->verts.size()) : 0, nt = pl != nullptr ? pl->ntris : 0;
        g_tf.nverts += nv;
        g_tf.nidx += 3 * nt;
        if (pl != nullptr) g_tf.runs.resize(g_tf.runs.size() + 4 * pl->runs.size(), 0);
        g_tf.draws.push_back(gd);
        g_tf_ntri.push_back(nt);
    }
    for (const auto& v : T.views) g_tf.vu_views.insert(g_tf.vu_views.end(), v.begin(), v.end());
    for (const auto& c : T.consts) g_tf.consts.insert(g_tf.consts.end(), c.begin(), c.end());
    g_tf.colours = T.colours;
    if (!T.draws.empty() && tfrag_gpu_ready()) {
        tfrag_gpu_level(tl);
        tfrag_gpu_dispatch(g_tf, sizeof(TfragGpuVertex));
        static const bool verify = std::getenv("RAC3_MRPW_TFRAG_VERIFY") != nullptr;
        if (verify) tfrag_verify(S);
    }
    // per run its draw command (arrays: stream / shrub / tie; elements: tfrag) and words, the run's index its baseInstance
    {
        std::vector<uint32_t>& desc = desc_dbg();
        static std::vector<uint32_t> cmda, cmde;
        const size_t n = S.runs.size();
        cmda.assign(4 * n, 0);
        cmde.assign(5 * n, 0);
        desc.assign(8 * n, 0);
        for (size_t i = 0; i < n; ++i) {
            const SceneRun& r = S.runs[i];
            uint32_t* a = &cmda[4 * i];
            uint32_t* e = &cmde[5 * i];
            uint32_t* d = &desc[8 * i];
            a[1] = e[1] = 1;
            a[3] = e[4] = static_cast<uint32_t>(i);
            switch (r.kind) {
            case RunKind::Stream: a[0] = r.b; a[2] = r.a; break;
            case RunKind::Tfrag: e[0] = 3 * r.c; e[2] = g_tf.draws[r.a].ibase + 3 * r.b; break;
            case RunKind::Moby: {
                const GpuDraw& g = S.gdraws[r.a];
                const GpuTpl& t = *g.tpl;
                const GpuTpl::Run& tr = t.runs[r.b];
                a[0] = tr.n;
                a[2] = tr.first;
                d[0] = t.kv;
                d[2] = t.uv;
                d[3] = g.rec;
                d[4] = tr.first;
                break;
            }
            case RunKind::Shrub:
            case RunKind::Tie: {
                const GpuDraw& g = S.gdraws[r.a];
                const GpuTpl& t = *g.tpl;
                const GpuTpl::Run& tr = t.runs[r.b];
                const bool tie = r.kind == RunKind::Tie;
                if (!tie && S.recs[g.rec + 41] != 0) break;  // (an instance whose F has ADC: none of its vertices drawn)
                a[0] = tr.n;
                a[2] = tr.first;
                d[0] = t.kv;
                d[1] = tie ? t.lw : t.pos;
                d[2] = t.uv;
                d[3] = g.rec;
                d[4] = tr.first;
                d[5] = g.dyn ? 1 : 0;
                d[6] = tie ? kTieRecHead + g.tie->ncol : 0;
                break;
            }
            }
        }
        if (P != nullptr && plan_mode() == 2) assign_slots(S, P->cmda, P->desc);  // (M34; the check below: the workers' commands with the same slots)
        assign_slots(S, cmda, desc);  // (M34)
        refuse_tfrag_commands(cmde, g_tf);
        if (vk::is_active()) {  // (M23: kept for the frame's ring, vk_frame_words)
            g_vkw.cmda.swap(cmda);
            g_vkw.cmde.swap(cmde);
            g_vkw.desc.swap(desc);
        } else {
        upload(g_desc_buf, g_desc_cap, desc.data(), desc.size() * 4);
        glBindBuffer(GL_DRAW_INDIRECT_BUFFER, g_cmda_buf);
        if (cmda.size() * 4 > g_cmda_cap) g_cmda_cap = std::max(cmda.size() * 4, g_cmda_cap * 3 / 2);
        glBufferData(GL_DRAW_INDIRECT_BUFFER, static_cast<GLsizeiptr>(std::max<size_t>(g_cmda_cap, 16)), nullptr, GL_STREAM_DRAW);
        if (!cmda.empty()) glBufferSubData(GL_DRAW_INDIRECT_BUFFER, 0, static_cast<GLsizeiptr>(cmda.size() * 4), cmda.data());
        glBindBuffer(GL_DRAW_INDIRECT_BUFFER, g_cmde_buf);
        if (cmde.size() * 4 > g_cmde_cap) g_cmde_cap = std::max(cmde.size() * 4, g_cmde_cap * 3 / 2);
        glBufferData(GL_DRAW_INDIRECT_BUFFER, static_cast<GLsizeiptr>(std::max<size_t>(g_cmde_cap, 16)), nullptr, GL_STREAM_DRAW);
        if (!cmde.empty()) glBufferSubData(GL_DRAW_INDIRECT_BUFFER, 0, static_cast<GLsizeiptr>(cmde.size() * 4), cmde.data());
        glBindBuffer(GL_DRAW_INDIRECT_BUFFER, 0);
        }
        if (P != nullptr && plan_mode() == 2) {  // (M28c, the check: the workers' commands and tfrag frame those made here)
            ++g_plan_st.chk_cmds;
            const size_t m = P->cmd_runs;
            bool same = P->cmda.size() == 4 * m && P->cmde.size() == 5 * m && P->desc.size() == 8 * m && m <= n;
            // (M58: with Vulkan those made here were swapped into g_vkw above; `cmda`, `cmde` and `desc` hold an earlier frame's, or nothing)
            const bool in_vkw = vk::is_active();
            const std::vector<uint32_t>&ca = in_vkw ? g_vkw.cmda : cmda, &ce = in_vkw ? g_vkw.cmde : cmde, &de = in_vkw ? g_vkw.desc : desc;
            same = same && std::equal(P->cmda.begin(), P->cmda.end(), ca.begin()) && std::equal(P->cmde.begin(), P->cmde.end(), ce.begin()) &&
                   std::equal(P->desc.begin(), P->desc.end(), de.begin());
            same = same && P->tf_ntri == g_tf_ntri && P->tf.draws.size() == g_tf.draws.size() && P->tf.nverts == g_tf.nverts && P->tf.nidx == g_tf.nidx &&
                   P->tf.vu_views.size() == g_tf.vu_views.size() && std::memcmp(P->tf.vu_views.data(), g_tf.vu_views.data(), 4 * g_tf.vu_views.size()) == 0 && P->tf.consts == g_tf.consts && P->tf.colours == g_tf.colours && P->tf.runs == g_tf.runs;
            for (size_t k = 0; same && k < g_tf.draws.size(); ++k) same = std::memcmp(&P->tf.draws[k], &g_tf.draws[k], sizeof g_tf.draws[k]) == 0;
            if (!same) ++g_plan_st.chk_cmds_bad;
        }
    }
    }  // (M28c: the commands made here)
    static_assert(sizeof(StreamVertex) == 32);
    if (vk::is_active()) {  // (M23)
        vk_frame_words(S);
    } else {
    upload(g_rec_buf, g_rec_cap, S.recs.data(), S.recs.size() * 4);
    upload(g_sv_buf, g_sv_cap, S.sverts.data(), S.sverts.size() * sizeof(StreamVertex));
    }
    if (inhash_on()) {
        static uint64_t n = 0;
        uint64_t hr = 0xcbf29ce484222325ull, hs = hr, hw = hr, ht = hr, hd = hr;
        hr = inh_mix(hr, S.recs.data(), S.recs.size() * 4);
        hs = inh_mix(hs, S.sverts.data(), S.sverts.size() * sizeof(StreamVertex));
        for (const SceneWrite& w : S.writes) hw = inh_mix(inh_mix(inh_mix(hw, &w.reg, 1), &w.v, 8), &w.tex, 4), hw = inh_mix(hw, &w.table, 1);
        for (const SceneRun& r : S.runs) ht = inh_mix(inh_mix(inh_mix(inh_mix(inh_mix(ht, &r.kind, 1), &r.wend, 4), &r.a, 4), &r.b, 4), &r.c, 4);
        for (const TfragGpuDraw& d : g_tf.draws) hd = inh_mix(hd, &d, sizeof d);
        hd = inh_mix(hd, g_tf.vu_views.data(), g_tf.vu_views.size() * 4);
        hd = inh_mix(hd, g_tf.consts.data(), g_tf.consts.size() * 4);
        hd = inh_mix(hd, g_tf.colours.data(), g_tf.colours.size() * 4);
        const auto& desc_h = vk::is_active() ? g_vkw.desc : desc_dbg();
        uint64_t hc = inh_mix(0xcbf29ce484222325ull, desc_h.data(), desc_h.size() * 4);
        std::fprintf(stderr, "[inhash] %llu prep recs %016llx sv %016llx wr %016llx runs %016llx tf %016llx desc %016llx tw %u %016llx | prev batches %016llx tex %016llx n %llu\n",
                     static_cast<unsigned long long>(++n), static_cast<unsigned long long>(hr), static_cast<unsigned long long>(hs), static_cast<unsigned long long>(hw),
                     static_cast<unsigned long long>(ht), static_cast<unsigned long long>(hd), static_cast<unsigned long long>(hc), tpl_words().size(), static_cast<unsigned long long>(tpl_words().debug_hash(0xffffffffu)),
                     static_cast<unsigned long long>(g_inh_batches), static_cast<unsigned long long>(g_inh_tex), static_cast<unsigned long long>(g_inh_nb));
        g_inh_batches = g_inh_tex = 0xcbf29ce484222325ull;
        g_inh_nb = 0;
    }
    g_st.ms_prep += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return true;
}


// orig: (none) a batch: the runs of one GS state, drawn as the replica draws a run of its triangles (gs_draw.cpp issue: the AFAIL
// split's Z pass for all of them, then the colour)
// orig: (none) a run's texture bound on unit 0 (the level's: its array, layer, the sampler of MMAG / MMIN / the wrap, the levels the GS
// may pick; a moby's the assets do not name: the GS replica's picture; none known: white)
void bind_run_texture(const RunKey& k, bool tme, int& white, float& layer, int& mip_n, int kind0) {
    const gs::DrawState& st = k.st;
    white = 0;
    layer = 0;
    mip_n = 0;
    g_vkw.tex = VK_NULL_HANDLE;  // (M23: none chosen yet - a white one bound)
    g_vkw.smp = VK_NULL_HANDLE;
    // the texture: the level's (its array, layer, the sampler of MMAG / MMIN / the wrap), the levels the GS may pick
    if (tme) {
        const TexRef* r = tex_ref(k.table, k.tex);
        const gs::TexImage* gimg = r == nullptr && k.tex == mrpm::kSpecialTexture ? gs_texture(st.tex0) : nullptr;
        if (gimg != nullptr) {  // (a moby texture the assets do not name: its picture from the GS replica's memory, level 0)
            const uint32_t s = (fld(st.tex1, 5, 1) != 0 ? 1u : 0u) | (fld(st.tex1, 6, 3) >= 4 ? 2u : 0u) | (fld(st.clamp, 0, 2) == 0 ? 4u : 0u) | (fld(st.clamp, 2, 2) == 0 ? 8u : 0u);
            if (vk::is_active()) {  // (M23)
                g_vkw.tex = gs_texture_vk(*gimg).view;
                g_vkw.smp = vk_sampler(s);
            } else {
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D_ARRAY, gs_texture_gl(*gimg));
            glBindSampler(0, g_samplers[s]);
            }
            layer = 0;
            mip_n = 0;
            ++g_st.gs_tex_batches;
            const uint32_t mxl = std::min(fld(st.tex1, 2, 3), 3u);
            if (mxl != 0 && fld(st.prim, 8, 1) == 0 && fld(st.tex1, 6, 3) >= 2) ++g_st.gs_tex_mipmapped;
        } else if (r == nullptr) {
            white = 1;
            ++g_st.tex_missing;
            static int shown = std::getenv("RAC3_MRPW_DEBUG") != nullptr ? 0 : 100;
            if (shown++ < 20)
                std::fprintf(stderr, "[mrpw dbg] texture not known: run kind %d table %d tex %d, TEX0 %016llx\n", kind0, k.table, k.tex,
                             static_cast<unsigned long long>(st.tex0));
        } else {
            const uint32_t s = (fld(st.tex1, 5, 1) != 0 ? 1u : 0u) | (fld(st.tex1, 6, 3) >= 4 ? 2u : 0u) | (fld(st.clamp, 0, 2) == 0 ? 4u : 0u) | (fld(st.clamp, 2, 2) == 0 ? 8u : 0u);
            if (vk::is_active()) {  // (M23)
                g_vkw.tex = g_level.buckets[static_cast<size_t>(r->bucket)].img.view;
                g_vkw.smp = vk_sampler(s);
            } else {
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D_ARRAY, g_level.buckets[static_cast<size_t>(r->bucket)].tex);
            glBindSampler(0, g_samplers[s]);
            }
            layer = static_cast<float>(r->layer);
            const uint32_t mxl = std::min(fld(st.tex1, 2, 3), 3u);
            const bool mipmapped = mxl != 0 && fld(st.prim, 8, 1) == 0 && fld(st.tex1, 6, 3) >= 2;
            mip_n = mipmapped ? static_cast<int>(std::min(mxl, r->mips - 1)) : 0;
        }
    }
}

bool world_replay(const SceneFrame& S, RunKind kind, uint32_t first, uint32_t last);  // (M34, below)
bool orig_replay(const SceneFrame& S, RunKind kind, uint32_t first, uint32_t last);   // (M42, below)
// (M41) RAC3_PERF_MERGE_DRAWS (Vulkan): the world's lit passes from the kept vertices drawn one draw a subrange (kVsReplayWM); =0 a draw
// command a run as before (on the 890M a run is some 4 triangles: the GPU's time went in the commands, not the vertices)
int perf_merge_draws() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_MERGE_DRAWS");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    return m;
}
GLuint g_wpc_buf_gl();
void remember_target(const gs::DrawState& st, const gs::HostState& hs) {
    GLint fb = 0;
    if (vk::is_active()) {  // (M23: the render target's page; fbo != 0 its mark)
        g_post_target.vk_page = gs::vk_bound_page();
        fb = g_post_target.vk_page + 1;
    } else {
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fb);
    }
    g_post_target.fbo = static_cast<unsigned>(fb);
    g_post_target.lw = hs.fbw;
    g_post_target.lh = hs.fbh;
    g_post_target.xyoff[0] = static_cast<float>(fld(st.xyoffset, 0, 16)) / 16.0f;
    g_post_target.xyoff[1] = static_cast<float>(fld(st.xyoffset, 32, 16)) / 16.0f;
    g_post_target.zscale = hs.dab[0];
    g_post_target.sx = hs.sx;
}

void draw_batch(const gs::HostDrawCtx& c, const RunKey& k, const std::vector<uint32_t>& runs, const std::vector<uint8_t>& early, const SceneFrame& S,
                VkDrawState* ds = nullptr) {
    if (runs.empty()) return;
    gs::HostState hs;
    if (!gs::host_bind(c, k.st, hs)) return;
    // (M52: a depth written after the Z read's copy: not taken. Not by an alpha test NEVER without ZB_ONLY: its Z pass, or its one pass,
    // discards every pixel - the shader's `!pass && uPass == 1 && uAfail != 2`, `uPass == 0 && uAfail == 0`; no OPAQUE_NOSPLIT then, its
    // runs not early)
    if (hs.ztest && hs.zwrite && !(fld(k.st.test, 0, 1) != 0 && fld(k.st.test, 1, 3) == 0 && fld(k.st.test, 12, 2) != 2)) gs::zread_copy_note_zwrite();
    {  // (testing, RAC3_MRPW_TARGETDBG: where the marks draw, once a few frames)
        static const bool dbg = std::getenv("RAC3_MRPW_TARGETDBG") != nullptr;
        static int n = 0;
        if (dbg && (n++ % 5000) == 0)
            std::fprintf(stderr, "[mrpw] mark drawn into %s %gx%g, sx %g, viewport %d,%d %dx%d\n", hs.to_rt ? "a render target" : "the screen", hs.fbw, hs.fbh, hs.sx, c.v.x,
                         c.v.y, c.v.w, c.v.h);
    }
    ++g_st.batches;
    const gs::DrawState& st = k.st;
    if ((g_lit_now || g_part_now || g_fxaa_now) && hs.depth_mode == 2) {  // (M12: the post pass's target, a render target with its depth; M14 the particles')
        remember_target(st, hs);
    }
    const bool tme = fld(st.prim, 4, 1) != 0;
    int white = 0;
    float layer = 0;
    int mip_n = 0;
    bind_run_texture(k, tme, white, layer, mip_n, static_cast<int>(S.runs[runs[0]].kind));
    const int mat = g_lit_now && tme && white == 0 ? materials_slot(k.table, k.tex) : 0;  // (its texture's material, mrp_materials.h; 0 none)
    if (mat != 0) ++g_st.mat_batches;
    const bool px = g_lit_now && S.moby_normals;  // (Per-Pixel Lighting)
    if (inhash_on()) {
        uint64_t h = g_inh_batches;
        h = inh_mix(h, &k.st, sizeof k.st);
        h = inh_mix(inh_mix(h, &k.tex, sizeof k.tex), &k.table, sizeof k.table);
        h = inh_mix(inh_mix(inh_mix(h, &white, 4), &layer, 4), &mip_n, 4);
        h = inh_mix(h, &hs.depth_mode, sizeof hs.depth_mode);
        h = inh_mix(h, hs.dab, sizeof hs.dab);
        h = inh_mix(inh_mix(inh_mix(h, &hs.fbw, sizeof hs.fbw), &hs.fbh, sizeof hs.fbh), &hs.sx, sizeof hs.sx);
        h = inh_mix(h, runs.data(), runs.size() * 4);
        h = inh_mix(h, early.data(), early.size());
        h = inh_mix(h, &g_lit_now, 1);
        g_inh_batches = h;
        ++g_inh_nb;
        if (tme && k.tex == mrpm::kSpecialTexture) {
            if (const gs::TexImage* gi = gs_texture(k.st.tex0)) {
                g_inh_tex = inh_mix(g_inh_tex, gi->px.data(), gi->px.size() * 4);
                g_inh_tex = inh_mix(inh_mix(g_inh_tex, &gi->w, 4), &gi->h, 4);
            } else {
                g_inh_tex = inh_mix(g_inh_tex, "none", 4);
            }
        }
    }
    const float offx = static_cast<float>(fld(st.xyoffset, 0, 16)), offy = static_cast<float>(fld(st.xyoffset, 32, 16));
    const bool fog_on = g_mrp_world_fog == 2 ? hs.fog : g_mrp_world_fog != 0;
    const int fge = fog_on && fld(st.prim, 5, 1) != 0 ? 1 : 0;
    const uint32_t fogcol = fge != 0 ? static_cast<uint32_t>(st.fogcol & 0xffffff) : 0;
    const bool all_early = std::all_of(early.begin(), early.end(), [](uint8_t e) { return e != 0; });
    // On OpenGL, mrp::set_byte_table runs under FE_TOWARDZERO so uByte[128]=0x3f008080 -> min(o.a*(255/128),1) = 0.99999994 (<1.0);
    // on Vulkan, gen_vk_shaders_world.py uses nearest rounding (0x3f008081) -> == 1.0f exact. Also exclude Tfrag form <= 1
    // where LOD color morph/scale in FE_TOWARDZERO can reduce vertex alpha below 0x80.
    bool alpha_is_1 = vk::is_active() && all_early && fld(st.test, 0, 1) != 0;
    if (alpha_is_1 && fld(st.prim, 6, 1) != 0 && fld(st.alpha, 4, 2) == 0) {
        for (uint32_t ri : runs) {
            const SceneRun& sr = S.runs[ri];
            if (sr.kind == RunKind::Tfrag && (sr.a >= g_tfrag_alpha1.size() || g_tfrag_alpha1[sr.a] == 0)) {
                alpha_is_1 = false;
                break;
            }
        }
    }
    const bool opq_blend = blend_is_opaque(st, alpha_is_1);
    const bool no_split = hs.split && perf_opaque_nosplit() != 0 && perf_opaque() == 1 && !hs.rgb_only &&
                          (hs.ztst == 1 || hs.ztst == 2) && all_early && opq_blend;
    const bool do_split = hs.split && !no_split;
    const bool zpass = do_split && !fail_zpass_none(static_cast<int>(fld(st.test, 1, 3)), static_cast<int>(fld(st.test, 12, 2)));  // (M59)
    const bool no_blend = no_split && perf_opaque_noblend() != 0 && fld(st.prim, 6, 1) != 0;
    if (no_split) ++g_st.opq_nosplit_batches, g_st.opq_nosplit_runs += runs.size();
    if (no_blend) ++g_st.opq_noblend_batches, g_st.opq_noblend_runs += runs.size();
    if (vk::is_active()) {  // (M23) the same draws with Vulkan: the uniforms `use` sets in one block, the passes' GL state in pipelines
        namespace U = vk::shaders::ubo;
        vk_bind_batch([&](uint8_t* p) {
            const UboW w{p};
            w.f(U::kWorld_uOff, offx), w.f(U::kWorld_uOff + 4, offy);
            w.i(U::kWorld_uDepthMode, hs.depth_mode);
            w.fv(U::kWorld_uDepthAB, hs.dab, 4);
            w.f(U::kWorld_uFb, hs.fbw), w.f(U::kWorld_uFb + 4, hs.fbh);
            w.i(U::kWorld_uRt, hs.rt);
            w.f(U::kWorld_uScaleX, hs.sx);
            w.i(U::kWorld_uFlat, fld(st.prim, 3, 1) == 0 ? 1 : 0);
            w.i(U::kWorld_uProj, g_mrp_world_projection);
            w.fv(U::kWorld_uNdc, g_ndc, 2);
            w.f(U::kWorld_uLayer, layer);
            w.i(U::kWorld_uWhite, white);
            w.i(U::kWorld_uFge, fge);
            const float fc[3] = {static_cast<float>(fogcol & 0xff) / 255.0f, static_cast<float>((fogcol >> 8) & 0xff) / 255.0f, static_cast<float>((fogcol >> 16) & 0xff) / 255.0f};
            w.fv(U::kWorld_uFogCol, fc, 3);
            w.i(U::kWorld_uTme, tme ? 1 : 0);
            w.i(U::kWorld_uTfx, static_cast<int>(fld(st.tex0, 35, 2)));
            w.i(U::kWorld_uTcc, static_cast<int>(fld(st.tex0, 34, 1)));
            w.i(U::kWorld_uAte, static_cast<int>(fld(st.test, 0, 1)));
            w.i(U::kWorld_uAtst, static_cast<int>(fld(st.test, 1, 3)));
            w.i(U::kWorld_uAref, static_cast<int>(fld(st.test, 4, 8)));
            w.i(U::kWorld_uAfail, static_cast<int>(fld(st.test, 12, 2)));
            w.i(U::kWorld_uMipN, mip_n);
            w.i(U::kWorld_uMipFull, enhance::graphics().texture_full ? 1 : 0);
            w.i(U::kWorld_uMipLcm, static_cast<int>(fld(st.tex1, 0, 1)));
            w.i(U::kWorld_uMipMxl, static_cast<int>(std::min(fld(st.tex1, 2, 3), 3u)));
            w.f(U::kWorld_uMipK, static_cast<float>(static_cast<int32_t>(fld(st.tex1, 32, 12) << 20) >> 20) / 16.0f);
            w.f(U::kWorld_uMipL, static_cast<float>(1u << fld(st.tex1, 19, 2)));
            w.u(U::kWorld_uLaunder, 0u);
        }, ds);
        if (g_lit_now && g_vkw.lit_set != VK_NULL_HANDLE)
            vk_bind_set2(g_vkw.lit_set, ds);
        // the passes' states (issue()'s): the Z pass (split: no colour), the colour pass (split: no Z writes, LEQUAL; RGB_ONLY: no alpha)
        vk::GraphicsPipelineDesc zd{}, cd{};
        gs::vk_pipeline_state(hs, cd);
        if (no_blend) {
            cd.blend_enable = false;
            cd.src_color_blend = VK_BLEND_FACTOR_ONE;
            cd.dst_color_blend = VK_BLEND_FACTOR_ZERO;
            cd.color_blend_op = VK_BLEND_OP_ADD;
        }
        zd = cd;
        zd.color_write_mask = 0;
        if (do_split) {
            cd.depth_write = false;
            if (hs.ztst >= 2) cd.depth_compare = VK_COMPARE_OP_LESS_OR_EQUAL;
        }
        if (hs.rgb_only) cd.color_write_mask &= ~static_cast<VkColorComponentFlags>(VK_COLOR_COMPONENT_A_BIT);
        const int drop = g_fx_now && !g_lit_now && gs::perf_original_on(perf_fx_drop()) ? drop_of(cd) : 0;  // (M59)
        // the subranges (draw_all's) and their pipelines, made before the rendering begins
        struct Sub {
            size_t i, j;
            int pi;
            bool tfrag;
            VkPipeline zp, cp;
            uint32_t mv = 0, ms = 0;  // (M41) merged: the runs' vertices in all (0: drawn as their commands), the first run's slot
        };
        static thread_local std::vector<Sub> subs;
        subs.clear();
        const bool dyn = world_dyn_on();
        for (size_t i = 0; i < runs.size();) {
            const RunKind kind = S.runs[runs[i]].kind;
            const uint8_t e = early[i];
            size_t j = i + 1;
            while (j < runs.size() && S.runs[runs[j]].kind == kind && early[j] == e) ++j;
            int pi = (kind == RunKind::Stream ? kProgStream : kind == RunKind::Tfrag ? kProgTfrag : kind == RunKind::Shrub ? kProgShrub : kind == RunKind::Tie ? kProgTie : kProgMoby) +
                     (e != 0 ? kProgs : 0) + (g_lit_now ? 2 * kProgs : 0);
            if (kind == RunKind::Moby && px) pi = kPxProgs + (e != 0 ? 1 : 0), ++g_st.px_subs;  // (its vertices from the record: the kept ones have no normal)
            else if (world_replay(S, kind, runs[i], runs[j - 1])) pi = (e != 0 ? kWReplE : kWRepl) + pi % kProgs;  // (M34)
            else if (orig_replay(S, kind, runs[i], runs[j - 1])) pi = (e != 0 ? kOWReplE : kOWRepl) + pi % kProgs;  // (M42)
            Sub sb{i, j, pi, kind == RunKind::Tfrag, VK_NULL_HANDLE, VK_NULL_HANDLE};
            // (M41) a subrange of the kept vertices' runs whose commands are one triangle list each (instance 1, a multiple of 3
            // vertices) or nothing: one draw of their slots, the merged program (RAC3_PERF_MERGE_DRAWS=0: their commands as before)
            const bool orepl = pi >= kOWRepl && pi < kOWReplE + kProgs;  // (M42: Original's, the same merge)
            if (((pi >= kWRepl && pi < kWReplE + kProgs) || orepl) && perf_merge_draws() != 0) {
                const uint32_t first = runs[i], last = runs[j - 1];
                uint32_t tot = 0;
                bool ok = 4 * static_cast<size_t>(last) + 3 < g_vkw.cmda.size() && 8 * static_cast<size_t>(first) + 7 < g_vkw.desc.size();
                for (uint32_t r = first; ok && r <= last; ++r) {
                    const uint32_t cnt = g_vkw.cmda[4 * r], inst = g_vkw.cmda[4 * r + 1];
                    ok = cnt == 0 || (inst == 1 && cnt % 3 == 0 && S.runs[r].kind == kind);  // (a run between of another kind: as before)
                    if (inst != 0) tot += cnt;
                }
                if (ok && tot != 0) {
                    sb.mv = tot, sb.ms = g_vkw.desc[8 * first + 7];
                    sb.pi = pi + (orepl ? kOWReplM - kOWRepl : kWReplM - kWRepl);
                    if (orepl) ++g_st.omerged_subs, g_st.omerged_runs += last - first + 1;  // (M42)
                    else ++g_st.merged_subs, g_st.merged_runs += last - first + 1;
                }
            }
            // (M59: not where the Z pass is drawn, whose pixels are the ones it keeps)
            if (drop != 0 && kind == RunKind::Stream && !zpass) sb.pi = kDropProgs + drop - 1;
            if (dyn) {  // (M44) one pipeline, the passes' differences set per draw
                sb.cp = vk_world_pipe(sb.pi, cd, true, mat != 0);
                sb.zp = zpass ? sb.cp : VK_NULL_HANDLE;
            } else {
            sb.zp = zpass ? vk_world_pipe(sb.pi, zd, false, mat != 0) : VK_NULL_HANDLE;
            sb.cp = vk_world_pipe(sb.pi, cd, false, mat != 0);
            }
            subs.push_back(sb);
            i = j;
        }
        gs::vk_ready((hs.vk_blend && !no_blend) ? hs.vk_fix : -1.0f);
        const VkCommandBuffer cb = vk::cmd();
        auto draw_all_vk = [&](int pass) {
            vk_push_pass(cb, pass, ds);
            if (mat != 0) vkCmdPushConstants(cb, g_vkw.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 8, 4, &mat);
            for (const Sub& sb : subs) {
                const uint32_t first = runs[sb.i], last = runs[sb.j - 1];
                const uint32_t n = last - first + 1;
                g_st.segs += static_cast<uint64_t>(sb.j - sb.i), ++g_st.draw_calls;
                vk_bind_pipe(cb, pass == 1 ? sb.zp : sb.cp, dyn, ds);
                if (dyn) {  // (M44: zd's or cd's states; set before every draw - a pipeline bound elsewhere with them static undoes them)
                    const vk::GraphicsPipelineDesc& pd = pass == 1 ? zd : cd;
                    vk_set_dyn_state(cb, pd.depth_write, pd.depth_compare, pass != 1, ds);
                }
                if (sb.pi >= kDropProgs) ++gs::fx_counts().drop;  // (M59)
                if (sb.mv != 0) vkCmdDraw(cb, sb.mv, 1, sb.ms, first);  // (M41)
                else if (sb.tfrag) vk_draw_tfrag_runs(cb, static_cast<uint32_t>(first), static_cast<uint32_t>(n));
                else vkCmdDrawIndirect(cb, g_vkw.cmda_buf, g_vkw.cmda_off + static_cast<VkDeviceSize>(first) * 16, n, 16);
            }
        };
        if (zpass) {
            ++g_st.splits;
            draw_all_vk(1);
        }
        draw_all_vk(0);
        return;
    }
    bool set[kProgSlots] = {};
    auto use = [&](int pi, int pass) {
        const FormProg* mp = mat != 0 || pi >= kPxProgs ? form_prog(pi, mat != 0, g_wf->cap->view) : nullptr;
        if (mp == nullptr && pi >= kPxProgs) pi = (2 + pi - kPxProgs) * kProgs + kProgMoby;  // (not built: the lit moby's own)
        glUseProgram(mp != nullptr ? mp->prog : g_prog[pi]);
        const Locs& L = mp != nullptr ? mp->loc : g_loc[pi];
        if (!set[pi]) {
            set[pi] = true;
            if (mp != nullptr && mat != 0) glUniform1i(mp->slot, mat), materials_bind_gl();
            glUniform2f(L.off, offx, offy);
            glUniform1i(L.depth_mode, hs.depth_mode);
            glUniform4f(L.depth_ab, hs.dab[0], hs.dab[1], hs.dab[2], hs.dab[3]);
            glUniform2f(L.fb, hs.fbw, hs.fbh);
            glUniform1i(L.rt, hs.rt);
            glUniform1f(L.scale_x, hs.sx);
            glUniform1i(L.flat, fld(st.prim, 3, 1) == 0 ? 1 : 0);
            glUniform1i(L.proj, g_mrp_world_projection);
            glUniform2f(L.ndc, g_ndc[0], g_ndc[1]);
            glUniform1f(L.layer, layer);
            glUniform1i(L.white, white);
            glUniform1i(L.fge, fge);
            glUniform3f(L.fog_col, static_cast<float>(fogcol & 0xff) / 255.0f, static_cast<float>((fogcol >> 8) & 0xff) / 255.0f, static_cast<float>((fogcol >> 16) & 0xff) / 255.0f);
            glUniform1i(L.tme, tme ? 1 : 0);
            glUniform1i(L.tfx, static_cast<int>(fld(st.tex0, 35, 2)));
            glUniform1i(L.tcc, static_cast<int>(fld(st.tex0, 34, 1)));
            glUniform1i(L.ate, static_cast<int>(fld(st.test, 0, 1)));
            glUniform1i(L.atst, static_cast<int>(fld(st.test, 1, 3)));
            glUniform1i(L.aref, static_cast<int>(fld(st.test, 4, 8)));
            glUniform1i(L.afail, static_cast<int>(fld(st.test, 12, 2)));
            glUniform1i(L.mip_n, mip_n);
            glUniform1i(L.mip_full, enhance::graphics().texture_full ? 1 : 0);  // (M7, Texture Detail: Full)
            glUniform1i(L.mip_lcm, static_cast<int>(fld(st.tex1, 0, 1)));
            glUniform1i(L.mip_mxl, static_cast<int>(std::min(fld(st.tex1, 2, 3), 3u)));
            glUniform1f(L.mip_k, static_cast<float>(static_cast<int32_t>(fld(st.tex1, 32, 12) << 20) >> 20) / 16.0f);
            glUniform1f(L.mip_l, static_cast<float>(1u << fld(st.tex1, 19, 2)));
        }
        glUniform1i(L.pass, pass);
        return &L;
    };
    // the batch's runs in subranges of one kind (consecutive in the frame's runs: their commands consecutive; a run between them
    // that draws nothing has a command of no vertices), one multi-draw each; (RAC3_PERF_OPAQUE) and of one program: the runs no pixel
    // of which the alpha test discards with the early fragment tests' (`early`). `check` (RAC3_PERF_OPAQUE=2): those runs only, again,
    // with the program that tests late, their failing pixels counted
    auto draw_all = [&](int pass, bool check = false) {
        size_t i = 0;
        while (i < runs.size()) {
            const RunKind kind = S.runs[runs[i]].kind;
            const uint8_t e = early[i];
            size_t j = i + 1;
            while (j < runs.size() && S.runs[runs[j]].kind == kind && early[j] == e) ++j;
            if (check && e == 0) {
                i = j;
                continue;
            }
            const uint32_t first = runs[i], last = runs[j - 1];
            const GLsizei n = static_cast<GLsizei>(last - first + 1);
            if (!check) g_st.segs += static_cast<uint64_t>(j - i);
            int pi = (kind == RunKind::Stream ? kProgStream : kind == RunKind::Tfrag ? kProgTfrag : kind == RunKind::Shrub ? kProgShrub : kind == RunKind::Tie ? kProgTie : kProgMoby) +
                     (e != 0 && !check ? kProgs : 0) + (g_lit_now ? 2 * kProgs : 0);
            if (!check && kind == RunKind::Moby && px) {
                pi = kPxProgs + (e != 0 ? 1 : 0);  // (its vertices from the record: the kept ones have no normal)
                ++g_st.px_subs;
            } else if (!check && world_replay(S, kind, first, last)) {  // (M34: the kept vertices, binding 5 bound again - the tfrag compute's is 5 too)
                pi = (e != 0 ? kWReplE : kWRepl) + pi % kProgs;
                glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 5, g_wpc_buf_gl());
            }
            const Locs* L = use(pi, pass);
            if (check) glUniform1i(L->check, 1), ++g_st.opq_chk_runs;
            if (kind == RunKind::Tfrag) {
                glBindVertexArray(g_tfrag_vao);
                glBindBuffer(GL_DRAW_INDIRECT_BUFFER, g_cmde_buf);
                p_mdei(GL_TRIANGLES, GL_UNSIGNED_INT, reinterpret_cast<const void*>(static_cast<uintptr_t>(first) * 20), n, 20);
            } else {
                glBindVertexArray(g_vao);
                glBindBuffer(GL_DRAW_INDIRECT_BUFFER, g_cmda_buf);
                p_mdai(GL_TRIANGLES, reinterpret_cast<const void*>(static_cast<uintptr_t>(first) * 16), n, 16);
            }
            if (check) glUniform1i(L->check, 0);
            else ++g_st.draw_calls;
            i = j;
        }
    };
    // (gs_draw.cpp issue)
    if (do_split) {
        if (zpass) {
        ++g_st.splits;
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        draw_all(1);
        const uint32_t m = hs.fbmsk;
        glColorMask((m & 0xffu) != 0xffu, (m & 0xff00u) != 0xff00u, (m & 0xff0000u) != 0xff0000u, (m & 0xff000000u) != 0xff000000u);
        }
        glDepthMask(GL_FALSE);
        if (hs.ztst >= 2) glDepthFunc(GL_LEQUAL);
    }
    if (hs.rgb_only) {
        const uint32_t m = hs.fbmsk;
        glColorMask((m & 0xffu) != 0xffu, (m & 0xff00u) != 0xff00u, (m & 0xff0000u) != 0xff0000u, GL_FALSE);
    }
    if (no_blend) glDisable(GL_BLEND);
    draw_all(0);
    if (no_blend) glEnable(GL_BLEND);
    if (hs.rgb_only) {
        const uint32_t m = hs.fbmsk;
        glColorMask((m & 0xffu) != 0xffu, (m & 0xff00u) != 0xff00u, (m & 0xff0000u) != 0xff0000u, (m & 0xff000000u) != 0xff000000u);
    }
    if (do_split) {
        glDepthMask(GL_TRUE);
        glDepthFunc(hs.ztst == 0 ? GL_NEVER : hs.ztst == 1 ? GL_ALWAYS : hs.ztst == 2 ? GL_LEQUAL : GL_LESS);
    }
    if (perf_opaque() == 2 && std::find(early.begin(), early.end(), 1) != early.end()) {  // (the check: the early runs' failing pixels, none drawn)
        static GLuint q = 0;
        if (q == 0) glGenQueries(1, &q);
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        glDepthMask(GL_FALSE);
        glDepthFunc(GL_ALWAYS);
        glBeginQuery(GL_SAMPLES_PASSED, q);
        draw_all(2, true);
        glEndQuery(GL_SAMPLES_PASSED);
        GLuint px = 0;
        glGetQueryObjectuiv(q, GL_QUERY_RESULT, &px);
        if (px != 0) ++g_st.opq_chk_bad, g_st.opq_chk_px += px;
        const uint32_t m = hs.fbmsk;
        glColorMask((m & 0xffu) != 0xffu, (m & 0xff00u) != 0xff00u, (m & 0xff0000u) != 0xff0000u, (m & 0xff000000u) != 0xff000000u);
        glDepthMask(hs.ztest && hs.zwrite ? GL_TRUE : GL_FALSE);
        glDepthFunc(hs.ztst == 0 ? GL_NEVER : hs.ztst == 1 ? GL_ALWAYS : hs.ztst == 2 ? GL_LEQUAL : GL_LESS);
    }
}

// ---- (M12) the modern lighting's shadow pass (mrp_lighting.h) ------------------------------------------------------------------

uint64_t g_lit_serial = 0;  // the frame whose lighting was set up last
struct CasterStats {
    uint64_t frames = 0, batches = 0, skipped = 0, draws = 0;
    // (M34) the casters' draws by program: depth only, the lit program; shrub / tie / moby subranges kept, replayed, drawn in full in
    // a later pass; the world's lit subranges of those kinds from the kept vertices, in full
    uint64_t depth_draws = 0, fs_draws = 0, stored = 0, replayed = 0, full_later = 0, world_repl = 0, world_full = 0, keep_frames = 0;
    uint64_t merged = 0, merged_runs = 0;  // (M41) the later passes' subranges drawn as one draw, their runs
    uint64_t lit_store_frames = 0, lit_store_draws = 0, lit_store_runs = 0;  // (M47) lit frames without cascades: unkept vertices stored after casters
} g_cst;
struct CasterOptStats {  // (M51) RAC3_PERF_CASTER_OPT
    uint64_t plans = 0, passes = 0, casc_passes = 0, cube_passes = 0;
    uint64_t solid_chunks = 0, solid_runs = 0, alpha_groups = 0, alpha_chunks = 0, alpha_runs = 0;
    uint64_t tfrag_solid_ranges = 0, tfrag_alpha_ranges = 0, other_ranges = 0;
    uint64_t diag_casc_solid[2] = {}, diag_casc_alpha[2] = {};  // [vis, tot]
    uint64_t diag_cube_solid[2] = {}, diag_cube_alpha[2] = {};  // [vis, tot]
} g_copt_st;
int caster_opt_mode() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_CASTER_OPT");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    return m;
}

// orig: (none) one batch of a caster pass: the runs (consecutive) drawn into the bound shadow target through the lit programs (uShPass
// 1 / 2), depth only. `solid`: runs of any states that cast whole (their alpha test off), one batch; else the runs of one GS state with
// its alpha test, its cut-outs discarded. The programs' uniforms of the pass set once a pass (g_caster_set), a batch's own after
bool g_caster_set[kProgSlots] = {};
// (M34) the casters' program: the lit one; RAC3_PERF_CASTER_DEPTH=1 (default) a batch that cannot discard (`alpha` false: its alpha test
// off, or its texture's alpha whole) with the vertex program alone (no fragment stage: the rasteriser's depth, the same values; LESS
// keeps the least whatever the order or the test's place); 0 every batch through the lit program, as before
// (M34, RAC3_PERF_CASTER_REPLAY) `phase` 1: the frame's first caster pass, its shrub / tie / moby vertices kept; 2: a later pass, those
// taken from it (the depth-only or the lit fragment program after them, as above); 0 neither
// (M41) a subrange's runs as one draw (RAC3_PERF_MERGE_DRAWS): their commands each one triangle list (instance 1, a multiple of 3
// vertices) or nothing; true with their vertices in all and the first run's slot (their slots consecutive: assign_slots)
bool merge_runs(const SceneFrame& S, RunKind kind, uint32_t first, uint32_t last, uint32_t& tot, uint32_t& slot) {
    if (perf_merge_draws() == 0 || 4 * static_cast<size_t>(last) + 3 >= g_vkw.cmda.size() || 8 * static_cast<size_t>(first) + 7 >= g_vkw.desc.size() ||
        last >= S.runs.size())
        return false;
    tot = 0;
    for (uint32_t r = first; r <= last; ++r) {
        const uint32_t cnt = g_vkw.cmda[4 * r], inst = g_vkw.cmda[4 * r + 1];
        if (!(cnt == 0 || (inst == 1 && cnt % 3 == 0 && S.runs[r].kind == kind))) return false;  // (a run between of another kind: as before)
        if (inst != 0) tot += cnt;
    }
    slot = g_vkw.desc[8 * first + 7];
    return tot != 0;
}
int caster_prog(RunKind kind, bool alpha, int phase) {
    static const int mode = std::getenv("RAC3_PERF_CASTER_DEPTH") != nullptr ? std::atoi(std::getenv("RAC3_PERF_CASTER_DEPTH")) : 1;
    const int k = kind == RunKind::Stream ? kProgStream : kind == RunKind::Tfrag ? kProgTfrag : kind == RunKind::Shrub ? kProgShrub : kind == RunKind::Tie ? kProgTie : kProgMoby;
    const bool fs = alpha || mode == 0;
    if (phase == 1) return (fs ? kStoreF : kStoreD) + k;
    if (phase == 2) return (fs ? kReplF : kReplD) + k;
    if (fs) return k + 2 * kProgs;
    if (mode == 2) return k + 3 * kProgs;  // (testing: the lit program with the early fragment tests)
    return k + kDepthProgs;
}
// (M34, RAC3_PERF_CASTER_REPLAY) the frame's caster passes: 0 every one in full, 1 the first (its vertices kept), 2 the others; per run
// whether the first pass drew it (kept: its MDI range's runs, the same commands)
int g_cast_phase = 0;
std::vector<uint8_t> g_cast_kept;
uint64_t g_cast_kept_serial = 0;  // (the scene whose runs g_cast_kept names)
bool keepable(RunKind k) { return k == RunKind::Shrub || k == RunKind::Tie || k == RunKind::Moby; }
// (M34, RAC3_PERF_WORLD_REPLAY, with RAC3_PERF_CASTER_REPLAY) a lit world subrange (shrub, tie, moby) whose runs the frame's first
// caster pass drew: drawn from its kept vertices (kVsReplayW); `=0` the kind's own program, as before
bool world_replay_on() {
    static const bool on = std::getenv("RAC3_PERF_WORLD_REPLAY") == nullptr || std::atoi(std::getenv("RAC3_PERF_WORLD_REPLAY")) != 0;
    return on;
}
bool world_replay(const SceneFrame& S, RunKind kind, uint32_t first, uint32_t last) {
    if (!g_lit_now || !keepable(kind)) return false;
    bool ok = world_replay_on() && g_cast_kept_serial == S.serial && last < g_cast_kept.size();
    for (uint32_t x = first; ok && x <= last; ++x) ok = g_cast_kept[x] != 0;
    ++(ok ? g_cst.world_repl : g_cst.world_full);
    return ok;
}
int cast_phase(RunKind kind, uint32_t first, uint32_t last) {
    if (g_cast_phase == 0 || !keepable(kind) || last >= g_cast_kept.size()) return 0;
    if (g_cast_phase == 1) {
        std::fill(g_cast_kept.begin() + first, g_cast_kept.begin() + last + 1, uint8_t{1});
        ++g_cst.stored;
        return 1;
    }
    for (uint32_t x = first; x <= last; ++x)
        if (g_cast_kept[x] == 0) {
            ++g_cst.full_later;
            return 0;
        }
    ++g_cst.replayed;
    return 2;
}
void caster_batch(const RunKey& k, bool solid, const std::vector<uint32_t>& runs, const SceneFrame& S, const gs::HostState& hs, const RenderView& v,
                  const float* vp, const float* cube, VkDrawState* ds = nullptr) {
    if (runs.empty()) return;
    const gs::DrawState& st = k.st;
    ++g_cst.batches;
    bool tme = !solid && fld(st.prim, 4, 1) != 0;
    int white = 0, mip_n = 0;
    float layer = 0;
    if (tme) bind_run_texture(k, tme, white, layer, mip_n, static_cast<int>(S.runs[runs[0]].kind));
    const bool alpha = !solid && !(tme && white != 0);  // (a texture not known: the caster solid)
    if (vk::is_active()) {  // (M23) the same uniforms in a block, the casters' state (LESS, the offset, the clamp for a cascade) in pipelines
        if (!tme) g_vkw.tex = VK_NULL_HANDLE, g_vkw.smp = VK_NULL_HANDLE;
        namespace U = vk::shaders::ubo;
        vk_bind_batch([&](uint8_t* p) {
            const UboW w{p};
            w.i(U::kWorld_uDepthMode, 0);
            w.f(U::kWorld_uFb, hs.fbw), w.f(U::kWorld_uFb + 4, hs.fbh);
            w.i(U::kWorld_uRt, hs.rt);
            w.f(U::kWorld_uScaleX, hs.sx);
            w.i(U::kWorld_uProj, 0);
            w.fv(U::kWorld_uNdc, g_ndc, 2);
            w.i(U::kWorld_uFge, 0);
            w.i(U::kWorld_uMipFull, 0);
            w.f(U::kWorld_uOff, static_cast<float>(fld(st.xyoffset, 0, 16))), w.f(U::kWorld_uOff + 4, static_cast<float>(fld(st.xyoffset, 32, 16)));
            w.i(U::kWorld_uFlat, fld(st.prim, 3, 1) == 0 ? 1 : 0);
            w.i(U::kWorld_uAte, alpha ? 1 : 0);
            if (alpha) {
                w.f(U::kWorld_uLayer, layer);
                w.i(U::kWorld_uWhite, white);
                w.i(U::kWorld_uTme, tme && white == 0 ? 1 : 0);
                w.i(U::kWorld_uTfx, static_cast<int>(fld(st.tex0, 35, 2)));
                w.i(U::kWorld_uTcc, static_cast<int>(fld(st.tex0, 34, 1)));
                w.i(U::kWorld_uAtst, static_cast<int>(fld(st.test, 1, 3)));
                w.i(U::kWorld_uAref, static_cast<int>(fld(st.test, 4, 8)));
                w.i(U::kWorld_uAfail, static_cast<int>(fld(st.test, 12, 2)));
                w.i(U::kWorld_uMipN, mip_n);
                w.i(U::kWorld_uMipLcm, static_cast<int>(fld(st.tex1, 0, 1)));
                w.i(U::kWorld_uMipMxl, static_cast<int>(std::min(fld(st.tex1, 2, 3), 3u)));
                w.f(U::kWorld_uMipK, static_cast<float>(static_cast<int32_t>(fld(st.tex1, 32, 12) << 20) >> 20) / 16.0f);
                w.f(U::kWorld_uMipL, static_cast<float>(1u << fld(st.tex1, 19, 2)));
            } else {
                w.i(U::kWorld_uTme, 0);
            }
        }, ds);
        vk::GraphicsPipelineDesc d{};
        d.depth_test = true;
        d.depth_write = true;
        d.depth_compare = VK_COMPARE_OP_LESS;
        d.blend_enable = false;
        d.color_write_mask = 0;
        d.depth_clamp = cube == nullptr;
        d.depth_bias_enable = true;
        d.depth_bias_constant = 2.0f;
        d.depth_bias_slope = 1.5f;
        const VkCommandBuffer cb = vk::cmd();
        for (size_t i = 0; i < runs.size();) {
            const RunKind kind = S.runs[runs[i]].kind;
            size_t j = i + 1;
            while (j < runs.size() && S.runs[runs[j]].kind == kind) ++j;
            const uint32_t first = runs[i], last = runs[j - 1];
            const uint32_t n = last - first + 1;
            int pi = caster_prog(kind, alpha, cast_phase(kind, first, last));
            ++(pi >= kAllProgs && (pi < kStoreF || (pi >= kReplD && pi < kReplF)) ? g_cst.depth_draws : g_cst.fs_draws);
            uint32_t mv = 0, ms = 0;  // (M41: a later pass's shrub / tie subrange as one draw)
            if (pi >= kReplD && pi < kReplF + kProgs && (kind == RunKind::Shrub || kind == RunKind::Tie) && merge_runs(S, kind, first, last, mv, ms)) {
                pi += kReplMD - kReplD;
                ++g_cst.merged, g_cst.merged_runs += n;
            } else {
                mv = 0;
            }
            const VkPipeline pipe = vk_world_pipe(pi, d);
            vk::ensure_rendering();
            vk_bind_pipe(cb, pipe, false, ds);
            vk_push_pass(cb, 0, ds);
            if (mv != 0) vkCmdDraw(cb, mv, 1, ms, first);  // (M41)
            else if (kind == RunKind::Tfrag) vk_draw_tfrag_runs(cb, static_cast<uint32_t>(first), static_cast<uint32_t>(n));
            else vkCmdDrawIndirect(cb, g_vkw.cmda_buf, g_vkw.cmda_off + static_cast<VkDeviceSize>(first) * 16, n, 16);
            ++g_cst.draws;
            i = j;
        }
        return;
    }
    size_t i = 0;
    while (i < runs.size()) {
        const RunKind kind = S.runs[runs[i]].kind;
        size_t j = i + 1;
        while (j < runs.size() && S.runs[runs[j]].kind == kind) ++j;
        const int pi = caster_prog(kind, alpha, cast_phase(kind, runs[i], runs[j - 1]));
        ++(pi >= kAllProgs && (pi < kStoreF || (pi >= kReplD && pi < kReplF)) ? g_cst.depth_draws : g_cst.fs_draws);
        glUseProgram(g_prog[pi]);
        const Locs& L = g_loc[pi];
        if (!g_caster_set[pi]) {
            g_caster_set[pi] = true;
            lighting_bind_caster(g_lit_loc[pi], v, vp, cube);
            glUniform1i(L.depth_mode, 0);
            glUniform2f(L.fb, hs.fbw, hs.fbh);
            glUniform1i(L.rt, hs.rt);
            glUniform1f(L.scale_x, hs.sx);
            glUniform1i(L.proj, 0);
            glUniform2f(L.ndc, g_ndc[0], g_ndc[1]);
            glUniform1i(L.fge, 0);
            glUniform1i(L.mip_full, 0);
            glUniform1i(L.pass, 0);
        }
        glUniform2f(L.off, static_cast<float>(fld(st.xyoffset, 0, 16)), static_cast<float>(fld(st.xyoffset, 32, 16)));
        glUniform1i(L.flat, fld(st.prim, 3, 1) == 0 ? 1 : 0);
        glUniform1i(L.ate, alpha ? 1 : 0);
        if (alpha) {
            glUniform1f(L.layer, layer);
            glUniform1i(L.white, white);
            glUniform1i(L.tme, tme && white == 0 ? 1 : 0);
            glUniform1i(L.tfx, static_cast<int>(fld(st.tex0, 35, 2)));
            glUniform1i(L.tcc, static_cast<int>(fld(st.tex0, 34, 1)));
            glUniform1i(L.atst, static_cast<int>(fld(st.test, 1, 3)));
            glUniform1i(L.aref, static_cast<int>(fld(st.test, 4, 8)));
            glUniform1i(L.afail, static_cast<int>(fld(st.test, 12, 2)));
            glUniform1i(L.mip_n, mip_n);
            glUniform1i(L.mip_lcm, static_cast<int>(fld(st.tex1, 0, 1)));
            glUniform1i(L.mip_mxl, static_cast<int>(std::min(fld(st.tex1, 2, 3), 3u)));
            glUniform1f(L.mip_k, static_cast<float>(static_cast<int32_t>(fld(st.tex1, 32, 12) << 20) >> 20) / 16.0f);
            glUniform1f(L.mip_l, static_cast<float>(1u << fld(st.tex1, 19, 2)));
        } else {
            glUniform1i(L.tme, 0);
        }
        const uint32_t first = runs[i], last = runs[j - 1];
        const GLsizei n = static_cast<GLsizei>(last - first + 1);
        if (kind == RunKind::Tfrag) {
            glBindVertexArray(g_tfrag_vao);
            glBindBuffer(GL_DRAW_INDIRECT_BUFFER, g_cmde_buf);
            p_mdei(GL_TRIANGLES, GL_UNSIGNED_INT, reinterpret_cast<const void*>(static_cast<uintptr_t>(first) * 20), n, 20);
        } else {
            glBindVertexArray(g_vao);
            glBindBuffer(GL_DRAW_INDIRECT_BUFFER, g_cmda_buf);
            p_mdai(GL_TRIANGLES, reinterpret_cast<const void*>(static_cast<uintptr_t>(first) * 16), n, 16);
        }
        ++g_cst.draws;
        i = j;
    }
}

// (M51, RAC3_PERF_CASTER_OPT) order-independent caster grouping + 16B wpc_pos solid VS + GPU chunk AABB/frustum culling
bool ensure_cast_buf(vk::GpuBuffer& b, VkDeviceSize bytes, VkBufferUsageFlags usage) {
    if (b.buffer != VK_NULL_HANDLE && b.size >= bytes) return true;
    vk::destroy_buffer(b);
    const VkDeviceSize alloc = std::max<VkDeviceSize>(bytes, std::max<VkDeviceSize>(b.size * 3 / 2, 16));
    return vk::create_buffer(alloc, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, b);
}
void build_caster_opt_plan(CasterOptPlan& plan, const SceneFrame& S, const uint64_t* regs0, bool mobys_only, bool is_cube, float moby_dist) {
    plan.valid = false;
    plan.serial = S.serial;
    plan.vk_frame = vk::frame_number();
    plan.scene = &S;
    plan.mobys_only = mobys_only;
    plan.is_cube = is_cube;
    plan.moby_dist = moby_dist;
    std::memcpy(plan.regs0, regs0, sizeof plan.regs0);
    plan.skipped = 0;
    plan.solid_count = 0;
    plan.alpha_cmd_count = 0;
    plan.total_chunks = 0;
    plan.solid_runs_count = 0;
    plan.aabb_ready = false;
    plan.solid_tfrag_ranges.clear();
    plan.solid_other_ranges.clear();
    plan.alpha_groups.clear();

    struct Span {
        uint32_t first, cnt;
    };
    static thread_local std::vector<std::array<uint32_t, 4>> chunks;
    static thread_local std::vector<std::vector<Span>> alpha_kept_runs;
    chunks.clear();
    alpha_kept_runs.clear();

    uint64_t regs[0x80];
    std::memcpy(regs, regs0, sizeof regs);
    int32_t tex[2] = {-1, -1};
    uint8_t table[2] = {0, 0};

    uint32_t solid_cur_first = 0, solid_cur_cnt = 0;
    auto push_solid_chunks = [&](uint32_t first, uint32_t cnt) {
        for (uint32_t off = 0; off < cnt;) {
            const uint32_t n = std::min<uint32_t>(192u, cnt - off);
            chunks.push_back({first + off, n, 0u, 0u});
            off += n;
        }
    };
    auto flush_solid_span = [&] {
        if (solid_cur_cnt != 0) {
            push_solid_chunks(solid_cur_first, solid_cur_cnt);
            solid_cur_cnt = 0;
        }
    };

    bool have_solid_st = false;
    std::unordered_map<CasterAlphaKey, size_t, CasterAlphaKeyHash> alpha_map;
    const size_t cmda_n = g_vkw.cmda.size() / 4, cmde_n = g_vkw.cmde.size() / 5, desc_n = g_vkw.desc.size() / 8;

    auto add_range = [](std::vector<CasterOptPlan::Range>& dst, RunKind kind, uint32_t ri, const uint32_t* cmd_words, size_t stride, size_t n_limit) {
        if (!dst.empty() && dst.back().kind == kind) {
            const uint32_t prev_end = dst.back().first + dst.back().count;
            bool gap_empty = ri >= prev_end && ri < n_limit;
            for (uint32_t k = prev_end; gap_empty && k < ri; ++k) {
                if (cmd_words[stride * k] != 0) gap_empty = false;
            }
            if (gap_empty) {
                dst.back().count = ri - dst.back().first + 1u;
                return;
            }
        }
        dst.push_back({kind, ri, 1u});
    };

    for (const ScenePass& sp : S.passes) {
        if (sp.pass > kPassMobyRange || (mobys_only && sp.pass != kPassMobyRange)) continue;
        uint32_t w = sp.wfirst;
        for (uint32_t ri = sp.run_first; ri < sp.run_first + sp.run_count; ++ri) {
            const SceneRun& r = S.runs[ri];
            for (; w < r.wend && w < S.writes.size(); ++w) {
                const SceneWrite& sw = S.writes[w];
                regs[sw.reg & 0x7f] = sw.v;
                if (sw.reg == 0x06 || sw.reg == 0x07) {
                    tex[sw.reg - 0x06] = sw.tex;
                    table[sw.reg - 0x06] = sw.table;
                }
            }
            if ((r.kind == RunKind::Stream && r.b == 0) || (r.kind == RunKind::Tfrag && r.c == 0)) continue;
            if (r.kind == RunKind::Shrub && S.recs[S.gdraws[r.a].rec + 41] != 0) continue;
            RunKey made;
            made.st = state_of(regs);
            const gs::DrawState& st = made.st;
            if (fld(st.zbuf, 32, 1) != 0 || fld(st.test, 16, 1) == 0 || fld(st.test, 17, 2) == 0) {
                ++plan.skipped;
                continue;
            }
            if (!is_cube && moby_dist > 0.0f && r.kind == RunKind::Moby) {
                float f15 = 0.0f;
                std::memcpy(&f15, &S.recs[S.gdraws[r.a].rec + 15], 4);
                if (std::fabs(f15) > moby_dist) continue;
            }
            const int ctx = static_cast<int>(fld(st.prim, 9, 1));
            made.tex = tex[ctx];
            made.table = table[ctx];
            bool solid = fld(st.test, 0, 1) == 0 || alpha_state(made, alpha_state_needs_vert(made) && run_vert_opaque(S, r)) <= 1;
            const bool tme = !solid && fld(st.prim, 4, 1) != 0;
            if (!solid && tme) {
                const TexRef* tr = tex_ref(made.table, made.tex);
                const gs::TexImage* gimg = tr == nullptr && made.tex == mrpm::kSpecialTexture ? gs_texture(st.tex0) : nullptr;
                if (tr == nullptr && gimg == nullptr) solid = true;
            }
            const bool is_kept = keepable(r.kind) && ri < g_cast_kept.size() && g_cast_kept[ri] != 0 &&
                                 ri < cmda_n && ri < desc_n && g_vkw.cmda[4 * ri] > 0 && g_vkw.cmda[4 * ri + 1] == 1;
            if (solid) {
                if (!have_solid_st) {
                    plan.solid_rep_st = st;
                    have_solid_st = true;
                }
                if (is_kept) {
                    const uint32_t slot = g_vkw.desc[8 * ri + 7];
                    const uint32_t cnt = g_vkw.cmda[4 * ri];
                    ++plan.solid_runs_count;
                    if (solid_cur_cnt > 0 && solid_cur_first + solid_cur_cnt == slot && (solid_cur_cnt % 3u) == 0 && (cnt % 3u) == 0) {
                        solid_cur_cnt += cnt;
                    } else {
                        flush_solid_span();
                        solid_cur_first = slot;
                        solid_cur_cnt = cnt;
                    }
                } else if (r.kind == RunKind::Tfrag) {
                    add_range(plan.solid_tfrag_ranges, RunKind::Tfrag, ri, g_vkw.cmde.data(), 5, cmde_n);
                } else {
                    add_range(plan.solid_other_ranges, r.kind, ri, g_vkw.cmda.data(), 4, cmda_n);
                }
                continue;
            }

            CasterAlphaKey ak;
            ak.tme = tme ? 1 : 0;
            ak.flat = fld(st.prim, 3, 1) == 0 ? 1 : 0;
            ak.test = static_cast<uint32_t>(st.test & 0x3fffu);
            if (tme) {
                ak.tex = made.tex;
                ak.table = made.table;
                ak.fst = static_cast<uint8_t>(fld(st.prim, 8, 1));
                ak.tex0 = made.tex == mrpm::kSpecialTexture ? st.tex0 : (st.tex0 & (7ull << 34));
                ak.clamp = st.clamp;
                ak.tex1 = st.tex1;
            }
            if (is_kept) ak.kind_bucket = 0;
            else if (r.kind == RunKind::Tfrag) ak.kind_bucket = 1;
            else if (r.kind == RunKind::Stream) ak.kind_bucket = 2;
            else ak.kind_bucket = static_cast<uint8_t>(3 + (r.kind == RunKind::Shrub ? 0 : r.kind == RunKind::Tie ? 1 : 2));
            ak.rep_st = st;

            auto [it, fresh] = alpha_map.emplace(ak, plan.alpha_groups.size());
            if (fresh) {
                CasterOptPlan::AlphaGroup g;
                g.key = ak;
                plan.alpha_groups.push_back(std::move(g));
                alpha_kept_runs.emplace_back();
            }
            const size_t gi = it->second;
            CasterOptPlan::AlphaGroup& grp = plan.alpha_groups[gi];
            ++grp.run_count;
            if (ak.kind_bucket == 0) {
                alpha_kept_runs[gi].push_back({g_vkw.desc[8 * ri + 7], g_vkw.cmda[4 * ri]});
            } else if (ak.kind_bucket == 1) {
                add_range(grp.ranges, RunKind::Tfrag, ri, g_vkw.cmde.data(), 5, cmde_n);
            } else {
                add_range(grp.ranges, r.kind, ri, g_vkw.cmda.data(), 4, cmda_n);
            }
        }
    }
    flush_solid_span();
    plan.solid_count = static_cast<uint32_t>(chunks.size());

    // Emit coalesced alpha chunks after all solid chunks in the unified chunks array
    for (size_t gi = 0; gi < plan.alpha_groups.size(); ++gi) {
        CasterOptPlan::AlphaGroup& grp = plan.alpha_groups[gi];
        if (grp.key.kind_bucket != 0) continue;
        std::vector<Span>& spans = alpha_kept_runs[gi];
        std::sort(spans.begin(), spans.end(), [](const Span& a, const Span& b) { return a.first < b.first; });
        grp.cmd_first = plan.alpha_cmd_count;
        uint32_t cur_first = 0, cur_cnt = 0;
        auto push_alpha_chunks = [&](uint32_t first, uint32_t cnt) {
            for (uint32_t off = 0; off < cnt;) {
                const uint32_t n = std::min<uint32_t>(192u, cnt - off);
                chunks.push_back({first + off, n, plan.alpha_cmd_count, 0u});
                ++plan.alpha_cmd_count;
                off += n;
            }
        };
        for (const Span& sp : spans) {
            if (cur_cnt > 0 && cur_first + cur_cnt == sp.first && (cur_cnt % 3u) == 0 && (sp.cnt % 3u) == 0) {
                cur_cnt += sp.cnt;
            } else {
                if (cur_cnt != 0) push_alpha_chunks(cur_first, cur_cnt);
                cur_first = sp.first;
                cur_cnt = sp.cnt;
            }
        }
        if (cur_cnt != 0) push_alpha_chunks(cur_first, cur_cnt);
        grp.cmd_count = plan.alpha_cmd_count - grp.cmd_first;
    }

    // Put kept alpha groups first so pipeline binds are minimal
    std::stable_sort(plan.alpha_groups.begin(), plan.alpha_groups.end(),
                     [](const CasterOptPlan::AlphaGroup& a, const CasterOptPlan::AlphaGroup& b) {
                         return (a.key.kind_bucket == 0) > (b.key.kind_bucket == 0);
                     });

    plan.total_chunks = static_cast<uint32_t>(chunks.size());
    if (plan.total_chunks > 0) {
        const VkDeviceSize ch_bytes = static_cast<VkDeviceSize>(chunks.size()) * 16;
        const vk::RingAlloc ra = vk::alloc_ring(ch_bytes, 16);
        std::memcpy(ra.ptr, chunks.data(), ch_bytes);
        plan.chunks_bi = {ra.buffer, ra.offset, ch_bytes};
        if (!ensure_cast_buf(plan.aabbs, static_cast<VkDeviceSize>(plan.total_chunks) * 32, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT))
            return;
    }
    if (plan.solid_count > 0 &&
        !ensure_cast_buf(g_vkw.cast_solid_cmds, static_cast<VkDeviceSize>(plan.solid_count) * 16,
                         VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT))
        return;
    if (!ensure_cast_buf(g_vkw.cast_solid_cnt, 16,
                         VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT))
        return;
    if (plan.alpha_cmd_count > 0 &&
        !ensure_cast_buf(g_vkw.cast_alpha_cmds, static_cast<VkDeviceSize>(plan.alpha_cmd_count) * 16,
                         VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT))
        return;
    plan.valid = true;
    ++g_copt_st.plans;
}

void draw_casters_opt(const SceneFrame& S, const uint64_t* regs0, const gs::HostState& hs, const RenderView& v,
                      const float* vp, const float* cube, bool mobys_only, int copt_mode) {
    const bool is_cube = cube != nullptr;
    const float moby_dist = is_cube ? 0.0f : lighting_moby_distance();
    CasterOptPlan& plan = g_vkw.cast_plans[is_cube ? (mobys_only ? 2 : 1) : 0];
    if (!plan.valid || plan.serial != S.serial || plan.vk_frame != vk::frame_number() || plan.scene != &S ||
        plan.mobys_only != mobys_only || plan.is_cube != is_cube || plan.moby_dist != moby_dist ||
        std::memcmp(plan.regs0, regs0, sizeof plan.regs0) != 0) {
        build_caster_opt_plan(plan, S, regs0, mobys_only, is_cube, moby_dist);
        if (!plan.valid) return;
    }
    g_cst.skipped += plan.skipped;
    ++g_copt_st.passes;
    ++(is_cube ? g_copt_st.cube_passes : g_copt_st.casc_passes);
    g_copt_st.solid_chunks += plan.solid_count;
    g_copt_st.solid_runs += plan.solid_runs_count;
    g_copt_st.alpha_groups += plan.alpha_groups.size();
    g_copt_st.alpha_chunks += plan.alpha_cmd_count;
    g_copt_st.tfrag_solid_ranges += plan.solid_tfrag_ranges.size();
    for (const CasterOptPlan::AlphaGroup& grp : plan.alpha_groups) {
        g_copt_st.alpha_runs += grp.run_count;
        if (grp.key.kind_bucket == 1) g_copt_st.tfrag_alpha_ranges += grp.ranges.size();
        else if (grp.key.kind_bucket != 0) g_copt_st.other_ranges += grp.ranges.size();
    }
    g_copt_st.other_ranges += plan.solid_other_ranges.size();

    if (plan.total_chunks == 0 && plan.solid_tfrag_ranges.empty() && plan.solid_other_ranges.empty() && plan.alpha_groups.empty())
        return;

    const VkCommandBuffer cb = vk::cmd();
    if (copt_mode == 2 && g_vkw.cast_diag_cnt.buffer == VK_NULL_HANDLE)
        vk::create_buffer(16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                          vk::readback_memory_flags(), g_vkw.cast_diag_cnt, true);

    if (plan.total_chunks > 0) {
        vk::end_rendering();
        if (!plan.aabb_ready) {
            {
                VkMemoryBarrier mb{};
                mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
                mb.srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
                mb.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
                vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                     0, 1, &mb, 0, nullptr, 0, nullptr);
                prof::count(prof::kCntBarrier);
            }
            VkDescriptorBufferInfo bi[3] = {
                {g_vkw.wpc_pos.buffer, 0, VK_WHOLE_SIZE},
                plan.chunks_bi,
                {plan.aabbs.buffer, 0, VK_WHOLE_SIZE},
            };
            const VkDescriptorSet aset = vk::alloc_descriptor_set(g_vkw.cast_aabb_set);
            VkWriteDescriptorSet w[3]{};
            for (uint32_t i = 0; i < 3; ++i) {
                w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                w[i].dstSet = aset;
                w[i].dstBinding = i;
                w[i].descriptorCount = 1;
                w[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
                w[i].pBufferInfo = &bi[i];
            }
            vkUpdateDescriptorSets(vk::device(), 3, w, 0, nullptr);
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g_vkw.cast_aabb_pipe);
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g_vkw.cast_aabb_layout, 0, 1, &aset, 0, nullptr);
            vkCmdPushConstants(cb, g_vkw.cast_aabb_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, 4, &plan.total_chunks);
            vkCmdDispatch(cb, plan.total_chunks, 1, 1);
            {
                VkMemoryBarrier mb{};
                mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
                mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
                mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
                vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                     0, 1, &mb, 0, nullptr, 0, nullptr);
                prof::count(prof::kCntBarrier);
            }
            plan.aabb_ready = true;
        }
        {
            VkMemoryBarrier mb{};
            mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            mb.srcAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
            mb.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT;
            vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                 0, 1, &mb, 0, nullptr, 0, nullptr);
            prof::count(prof::kCntBarrier);
        }
        vkCmdFillBuffer(cb, g_vkw.cast_solid_cnt.buffer, 0, 16, 0u);
        const bool do_diag = copt_mode == 2 && g_vkw.cast_diag_cnt.buffer != VK_NULL_HANDLE && g_vkw.cast_diag_cnt.mapped != nullptr;
        if (do_diag) vkCmdFillBuffer(cb, g_vkw.cast_diag_cnt.buffer, 0, 16, 0u);
        {
            VkMemoryBarrier mb{};
            mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
            vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                 0, 1, &mb, 0, nullptr, 0, nullptr);
            prof::count(prof::kCntBarrier);
        }
        struct CullUbo {
            float vp[16];
            float sphere[4];
            uint32_t num_chunks, depth_clamp, solid_count, diag;
        } cu{};
        static_assert(sizeof(CullUbo) == 96);
        std::memcpy(cu.vp, vp, sizeof cu.vp);
        if (cube != nullptr) std::memcpy(cu.sphere, cube, sizeof cu.sphere);
        cu.num_chunks = plan.total_chunks;
        cu.depth_clamp = is_cube ? 0u : 1u;
        cu.solid_count = plan.solid_count;
        cu.diag = do_diag ? 1u : 0u;
        const vk::RingAlloc cura = vk::alloc_ring(sizeof cu, 256);
        std::memcpy(cura.ptr, &cu, sizeof cu);

        VkDescriptorBufferInfo cbi[7] = {
            {plan.aabbs.buffer, 0, VK_WHOLE_SIZE},
            plan.chunks_bi,
            {g_vkw.cast_solid_cmds.buffer != VK_NULL_HANDLE ? g_vkw.cast_solid_cmds.buffer : g_vkw.dummy.buffer, 0, VK_WHOLE_SIZE},
            {g_vkw.cast_solid_cnt.buffer, 0, 16},
            {g_vkw.cast_alpha_cmds.buffer != VK_NULL_HANDLE ? g_vkw.cast_alpha_cmds.buffer : g_vkw.dummy.buffer, 0, VK_WHOLE_SIZE},
            {cura.buffer, cura.offset, sizeof cu},
            {do_diag ? g_vkw.cast_diag_cnt.buffer : g_vkw.dummy.buffer, 0, do_diag ? 16u : VK_WHOLE_SIZE},
        };
        const VkDescriptorSet cset = vk::alloc_descriptor_set(g_vkw.cast_cull_set);
        VkWriteDescriptorSet cw[7]{};
        for (uint32_t i = 0; i < 7; ++i) {
            cw[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            cw[i].dstSet = cset;
            cw[i].dstBinding = i;
            cw[i].descriptorCount = 1;
            cw[i].descriptorType = i == 5 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            cw[i].pBufferInfo = &cbi[i];
        }
        vkUpdateDescriptorSets(vk::device(), 7, cw, 0, nullptr);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g_vkw.cast_cull_pipe);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g_vkw.cast_cull_layout, 0, 1, &cset, 0, nullptr);
        vkCmdDispatch(cb, (plan.total_chunks + 63u) / 64u, 1, 1);
        {
            VkMemoryBarrier mb{};
            mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
            mb.dstAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT | (do_diag ? VK_ACCESS_HOST_READ_BIT : 0);
            vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                 VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | (do_diag ? VK_PIPELINE_STAGE_HOST_BIT : 0),
                                 0, 1, &mb, 0, nullptr, 0, nullptr);
            prof::count(prof::kCntBarrier);
        }
        vk::ensure_rendering();
    } else {
        vk::ensure_rendering();
    }

    VkDrawState ds;
    vk_bind_words();
    const VkDescriptorSet ls = vk_lit_set(v, vp, cube);
    vk_bind_set2(ls, &ds);
    vk_push_pass(cb, 0, &ds);

    vk::GraphicsPipelineDesc d{};
    d.depth_test = true;
    d.depth_write = true;
    d.depth_compare = VK_COMPARE_OP_LESS;
    d.blend_enable = false;
    d.color_write_mask = 0;
    d.depth_clamp = !is_cube;
    d.depth_bias_enable = true;
    d.depth_bias_constant = 2.0f;
    d.depth_bias_slope = 1.5f;

    if (plan.solid_count > 0) {
        const VkPipeline spipe = vk_world_pipe(kCastSolidProg, d);
        vk_bind_pipe(cb, spipe, false, &ds);
        vkCmdDrawIndirectCount(cb, g_vkw.cast_solid_cmds.buffer, 0, g_vkw.cast_solid_cnt.buffer, 0, plan.solid_count, 16);
        ++g_cst.batches;
        ++g_cst.draws;
        ++g_cst.depth_draws;
        ++g_cst.replayed;
    }

    if (!plan.solid_tfrag_ranges.empty() || !plan.solid_other_ranges.empty()) {
        g_vkw.tex = VK_NULL_HANDLE, g_vkw.smp = VK_NULL_HANDLE;
        namespace U = vk::shaders::ubo;
        vk_bind_batch([&](uint8_t* p) {
            const UboW w{p};
            w.i(U::kWorld_uDepthMode, 0);
            w.f(U::kWorld_uFb, hs.fbw), w.f(U::kWorld_uFb + 4, hs.fbh);
            w.i(U::kWorld_uRt, hs.rt);
            w.f(U::kWorld_uScaleX, hs.sx);
            w.i(U::kWorld_uProj, 0);
            w.fv(U::kWorld_uNdc, g_ndc, 2);
            w.i(U::kWorld_uFge, 0);
            w.i(U::kWorld_uMipFull, 0);
            w.f(U::kWorld_uOff, static_cast<float>(fld(plan.solid_rep_st.xyoffset, 0, 16))),
                w.f(U::kWorld_uOff + 4, static_cast<float>(fld(plan.solid_rep_st.xyoffset, 32, 16)));
            w.i(U::kWorld_uFlat, fld(plan.solid_rep_st.prim, 3, 1) == 0 ? 1 : 0);
            w.i(U::kWorld_uAte, 0);
            w.i(U::kWorld_uTme, 0);
        }, &ds);
        ++g_cst.batches;
        if (!plan.solid_tfrag_ranges.empty()) {
            const VkPipeline tfpipe = vk_world_pipe(kDepthProgs + kProgTfrag, d);
            vk_bind_pipe(cb, tfpipe, false, &ds);
            for (const CasterOptPlan::Range& r : plan.solid_tfrag_ranges) {
                vk_draw_tfrag_runs(cb, static_cast<uint32_t>(r.first), static_cast<uint32_t>(r.count));
                ++g_cst.draws;
                ++g_cst.depth_draws;
            }
        }
        for (const CasterOptPlan::Range& r : plan.solid_other_ranges) {
            const int pk = r.kind == RunKind::Stream ? kProgStream : r.kind == RunKind::Shrub ? kProgShrub : r.kind == RunKind::Tie ? kProgTie : kProgMoby;
            vk_bind_pipe(cb, vk_world_pipe(kDepthProgs + pk, d), false, &ds);
            vkCmdDrawIndirect(cb, g_vkw.cmda_buf, g_vkw.cmda_off + static_cast<VkDeviceSize>(r.first) * 16, r.count, 16);
            ++g_cst.draws;
            ++g_cst.depth_draws;
        }
    }

    for (const CasterOptPlan::AlphaGroup& grp : plan.alpha_groups) {
        const gs::DrawState& st = grp.key.rep_st;
        const bool tme = grp.key.tme != 0;
        int white = 0, mip_n = 0;
        float layer = 0.0f;
        if (tme) {
            RunKey rk{st, grp.key.tex, grp.key.table};
            bind_run_texture(rk, true, white, layer, mip_n, 0);
        } else {
            g_vkw.tex = VK_NULL_HANDLE, g_vkw.smp = VK_NULL_HANDLE;
        }
        namespace U = vk::shaders::ubo;
        vk_bind_batch([&](uint8_t* p) {
            const UboW w{p};
            w.i(U::kWorld_uDepthMode, 0);
            w.f(U::kWorld_uFb, hs.fbw), w.f(U::kWorld_uFb + 4, hs.fbh);
            w.i(U::kWorld_uRt, hs.rt);
            w.f(U::kWorld_uScaleX, hs.sx);
            w.i(U::kWorld_uProj, 0);
            w.fv(U::kWorld_uNdc, g_ndc, 2);
            w.i(U::kWorld_uFge, 0);
            w.i(U::kWorld_uMipFull, 0);
            w.f(U::kWorld_uOff, static_cast<float>(fld(st.xyoffset, 0, 16))), w.f(U::kWorld_uOff + 4, static_cast<float>(fld(st.xyoffset, 32, 16)));
            w.i(U::kWorld_uFlat, grp.key.flat);
            w.i(U::kWorld_uAte, 1);
            w.f(U::kWorld_uLayer, layer);
            w.i(U::kWorld_uWhite, white);
            w.i(U::kWorld_uTme, tme && white == 0 ? 1 : 0);
            w.i(U::kWorld_uTfx, static_cast<int>(fld(st.tex0, 35, 2)));
            w.i(U::kWorld_uTcc, static_cast<int>(fld(st.tex0, 34, 1)));
            w.i(U::kWorld_uAtst, static_cast<int>(fld(st.test, 1, 3)));
            w.i(U::kWorld_uAref, static_cast<int>(fld(st.test, 4, 8)));
            w.i(U::kWorld_uAfail, static_cast<int>(fld(st.test, 12, 2)));
            w.i(U::kWorld_uMipN, mip_n);
            w.i(U::kWorld_uMipLcm, static_cast<int>(fld(st.tex1, 0, 1)));
            w.i(U::kWorld_uMipMxl, static_cast<int>(std::min(fld(st.tex1, 2, 3), 3u)));
            w.f(U::kWorld_uMipK, static_cast<float>(static_cast<int32_t>(fld(st.tex1, 32, 12) << 20) >> 20) / 16.0f);
            w.f(U::kWorld_uMipL, static_cast<float>(1u << fld(st.tex1, 19, 2)));
        }, &ds);
        ++g_cst.batches;
        if (grp.key.kind_bucket == 0) {
            vk_bind_pipe(cb, vk_world_pipe(kReplMF + kProgTie, d), false, &ds);
            vkCmdDrawIndirect(cb, g_vkw.cast_alpha_cmds.buffer, static_cast<VkDeviceSize>(grp.cmd_first) * 16, grp.cmd_count, 16);
            ++g_cst.draws;
            ++g_cst.fs_draws;
            ++g_cst.replayed;
        } else if (grp.key.kind_bucket == 1) {
            vk_bind_pipe(cb, vk_world_pipe(kProgTfrag + 2 * kProgs, d), false, &ds);
            for (const CasterOptPlan::Range& r : grp.ranges) {
                vk_draw_tfrag_runs(cb, static_cast<uint32_t>(r.first), static_cast<uint32_t>(r.count));
                ++g_cst.draws;
                ++g_cst.fs_draws;
            }
        } else {
            const int pk = grp.key.kind_bucket == 2 ? kProgStream : grp.key.kind_bucket == 3 ? kProgShrub : grp.key.kind_bucket == 4 ? kProgTie : kProgMoby;
            vk_bind_pipe(cb, vk_world_pipe(pk + 2 * kProgs, d), false, &ds);
            for (const CasterOptPlan::Range& r : grp.ranges) {
                vkCmdDrawIndirect(cb, g_vkw.cmda_buf, g_vkw.cmda_off + static_cast<VkDeviceSize>(r.first) * 16, r.count, 16);
                ++g_cst.draws;
                ++g_cst.fs_draws;
            }
        }
    }

    if (copt_mode == 2 && plan.total_chunks > 0 && g_vkw.cast_diag_cnt.buffer != VK_NULL_HANDLE && g_vkw.cast_diag_cnt.mapped != nullptr) {
        vk::submit_immediate([](VkCommandBuffer) {});
        const VkMappedMemoryRange mr{VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, nullptr, g_vkw.cast_diag_cnt.memory, 0, VK_WHOLE_SIZE};
        vkInvalidateMappedMemoryRanges(vk::device(), 1, &mr);
        uint32_t dcnt[4] = {};
        std::memcpy(dcnt, g_vkw.cast_diag_cnt.mapped, sizeof dcnt);
        if (is_cube) {
            g_copt_st.diag_cube_solid[0] += dcnt[1], g_copt_st.diag_cube_solid[1] += dcnt[0];
            g_copt_st.diag_cube_alpha[0] += dcnt[3], g_copt_st.diag_cube_alpha[1] += dcnt[2];
        } else {
            g_copt_st.diag_casc_solid[0] += dcnt[1], g_copt_st.diag_casc_solid[1] += dcnt[0];
            g_copt_st.diag_casc_alpha[0] += dcnt[3], g_copt_st.diag_casc_alpha[1] += dcnt[2];
        }
    }
}

// orig: (none) the frame's world and moby draws (the passes 0..3 of its scene; the effects' not) into the bound shadow target: the
// GS states as the ranges' writes make them (from the first place's registers); a state that writes no Z (glass, the effects' glows)
// or tests none casts nothing; consecutive runs casting whole drawn together, the alpha-tested ones by their state
void draw_casters(const SceneFrame& S, const uint64_t* regs0, const gs::HostState& hs, const RenderView& v, const float* vp, const float* cube, bool mobys_only = false) {
    const int copt = caster_opt_mode();
    if (vk::is_active() && copt != 0 && g_cast_kept_serial == S.serial && g_cast_phase == 2 &&
        g_vkw.wpc_pos_serial == S.serial && g_vkw.wpc_pos.buffer != VK_NULL_HANDLE &&
        vk::has_draw_indirect_count() && g_vkw.cast_solid_vs != VK_NULL_HANDLE &&
        g_vkw.cast_aabb_pipe != VK_NULL_HANDLE && g_vkw.cast_cull_pipe != VK_NULL_HANDLE) {
        draw_casters_opt(S, regs0, hs, v, vp, cube, mobys_only, copt);
        return;
    }
    std::fill(std::begin(g_caster_set), std::end(g_caster_set), false);
    VkDrawState ds;
    if (vk::is_active()) {  // (M23) the pass's sets: the words (set 0), the casters' block (set 2: lighting_bind_caster's)
        vk_bind_words();
        const VkDescriptorSet ls = vk_lit_set(v, vp, cube);
        vk_bind_set2(ls, &ds);
    }
    // (M28c, RAC3_PERF_CASTER_MEMO) the batches depend on the scene and the registers alone, not on the cascade or cube drawn into:
    // made once a frame (each of the two lists: every pass's, the mobys'), drawn into every target from the list - the same
    // caster_batch calls in the same order. 1 on (default), 0 off (made for every target, as before)
    static const bool memo_on = std::getenv("RAC3_PERF_CASTER_MEMO") == nullptr || std::atoi(std::getenv("RAC3_PERF_CASTER_MEMO")) != 0;
    struct CasterList {
        bool valid = false;
        uint64_t serial = 0;
        const SceneFrame* scene = nullptr;
        uint64_t regs[0x80] = {};
        struct B {
            RunKey key;
            bool solid;
            uint32_t first, n;
        };
        std::vector<B> batches;
        std::vector<uint32_t> runs;
        uint64_t skipped = 0;
    };
    static CasterList lists[2];
    CasterList& L = lists[mobys_only ? 1 : 0];
    if (memo_on && L.valid && L.serial == S.serial && L.scene == &S && std::memcmp(L.regs, regs0, sizeof L.regs) == 0) {
        static thread_local std::vector<uint32_t> b;
        for (const CasterList::B& x : L.batches) {
            b.assign(L.runs.begin() + x.first, L.runs.begin() + x.first + x.n);
            caster_batch(x.key, x.solid, b, S, hs, v, vp, cube, &ds);
        }
        g_cst.skipped += L.skipped;
        return;
    }
    if (memo_on) {
        L.valid = false;
        L.serial = S.serial;
        L.scene = &S;
        std::memcpy(L.regs, regs0, sizeof L.regs);
        L.batches.clear();
        L.runs.clear();
        L.skipped = 0;
    }
    const uint64_t skipped0 = g_cst.skipped;
    uint64_t regs[0x80];
    std::memcpy(regs, regs0, sizeof regs);
    int32_t tex[2] = {-1, -1};
    uint8_t table[2] = {0, 0};
    std::vector<uint32_t> batch;
    RunKey cur;
    bool cur_solid = false;
    auto flush = [&] {
        if (memo_on && !batch.empty()) {
            L.batches.push_back({cur, cur_solid, static_cast<uint32_t>(L.runs.size()), static_cast<uint32_t>(batch.size())});
            L.runs.insert(L.runs.end(), batch.begin(), batch.end());
        }
        caster_batch(cur, cur_solid, batch, S, hs, v, vp, cube, &ds);
        batch.clear();
    };
    for (const ScenePass& sp : S.passes) {
        if (sp.pass > kPassMobyRange || (mobys_only && sp.pass != kPassMobyRange)) continue;
        flush();
        uint32_t w = sp.wfirst;
        for (uint32_t ri = sp.run_first; ri < sp.run_first + sp.run_count; ++ri) {
            const SceneRun& r = S.runs[ri];
            for (; w < r.wend && w < S.writes.size(); ++w) {
                const SceneWrite& sw = S.writes[w];
                regs[sw.reg & 0x7f] = sw.v;
                if (sw.reg == 0x06 || sw.reg == 0x07) {
                    tex[sw.reg - 0x06] = sw.tex;
                    table[sw.reg - 0x06] = sw.table;
                }
            }
            if ((r.kind == RunKind::Stream && r.b == 0) || (r.kind == RunKind::Tfrag && r.c == 0)) continue;  // (no vertices)
            if (r.kind == RunKind::Shrub && S.recs[S.gdraws[r.a].rec + 41] != 0) {
                flush();
                continue;
            }
            RunKey made;
            made.st = state_of(regs);
            const gs::DrawState& st = made.st;
            if (fld(st.zbuf, 32, 1) != 0 || fld(st.test, 16, 1) == 0 || fld(st.test, 17, 2) == 0) {
                ++g_cst.skipped;
                flush();
                continue;
            }
            const int ctx = static_cast<int>(fld(st.prim, 9, 1));
            made.tex = tex[ctx];
            made.table = table[ctx];
            // (solid: its alpha test off, or one no pixel of which can fail it - RAC3_PERF_OPAQUE's rule, the texture's alpha and the run's)
            const bool solid = fld(st.test, 0, 1) == 0 || alpha_state(made, alpha_state_needs_vert(made) && run_vert_opaque(S, r)) <= 1;
            if (batch.empty() || solid != cur_solid || (!solid && !(made == cur))) {
                flush();
                cur = made;
                cur_solid = solid;
            }
            batch.push_back(ri);
        }
    }
    flush();
    if (memo_on) {
        L.skipped = g_cst.skipped - skipped0;
        L.valid = true;
    }
}

// ---- (M34, RAC3_PERF_CASTER_REPLAY) the casters' kept vertices ----------------------------------------------------------------------
// The frame's caster passes (three cascades, up to 24 cube faces) draw the same runs: their shrub, tie and moby vertices' VU arithmetic
// (the transforms, the divisions, the tie's culling - most of the casters' GPU time) is the same in each, only the light's matrix differs.
// The first pass keeps each such vertex (its world point, its triangle dropped, its fragment inputs: sh_store), the others take it
// (kVsReplay): the same values into the same product. `=0` every pass in full, as before
GLuint g_wpc_buf = 0;
GLuint g_wpc_buf_gl() { return g_wpc_buf; }
using PfnMemoryBarrierW = void(APIENTRYP)(GLbitfield);
PfnMemoryBarrierW p_wpc_barrier = nullptr;
bool replay_on() {
    static const bool env = std::getenv("RAC3_PERF_CASTER_REPLAY") == nullptr || std::atoi(std::getenv("RAC3_PERF_CASTER_REPLAY")) != 0;
    if (!env) return false;
    if (vk::is_active()) return vk::has_vertex_stores();
    if (p_wpc_barrier == nullptr) p_wpc_barrier = reinterpret_cast<PfnMemoryBarrierW>(glfwGetProcAddress("glMemoryBarrier"));
    return p_wpc_barrier != nullptr;
}
void vk_vs_barrier(VkAccessFlags sa, VkAccessFlags da) {
    vk::end_rendering();
    VkMemoryBarrier mb{};
    mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    mb.srcAccessMask = sa;
    mb.dstAccessMask = da;
    vkCmdPipelineBarrier(vk::cmd(), VK_PIPELINE_STAGE_VERTEX_SHADER_BIT, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
    prof::count(prof::kCntBarrier);  // (M41)
}
// the frame's first caster pass is the next: the buffer at the frame's slots (Vulkan: made larger when needed, the old one freed once its
// frames are done; after the last frame's reads - the same queue -; OpenGL: specified anew, the last frame's storage orphaned)
void cast_keep_begin(const SceneFrame& S) {
    g_cast_phase = 0;
    g_cast_kept.clear();
    g_cast_kept_serial = 0;
    if (g_wpc_slots == 0 || !replay_on()) return;
    const size_t bytes = static_cast<size_t>(g_wpc_slots) * 64;
    if (vk::is_active()) {
        vk::GpuBuffer& b = g_vkw.wpc;
        if (b.buffer == VK_NULL_HANDLE || b.size < bytes) {
            vk::destroy_buffer(b);
            vk::create_buffer(std::max<size_t>(bytes, static_cast<size_t>(b.size) * 3 / 2), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, b);
        }
        if (b.buffer == VK_NULL_HANDLE) return;
        vk_vs_barrier(VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_WRITE_BIT);
    } else {
        if (g_wpc_buf == 0) glGenBuffers(1, &g_wpc_buf);
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, g_wpc_buf);
        glBufferData(GL_SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(bytes), nullptr, GL_DYNAMIC_COPY);
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 5, g_wpc_buf);
    }
    g_cast_kept.assign(S.runs.size(), 0);
    g_cast_kept_serial = S.serial;
    g_cast_phase = 1;
    ++g_cst.keep_frames;
}
// a caster pass drawn: after the first, its writes made visible to the others' reads
void cast_keep_next() {
    if (g_cast_phase != 1) return;
    if (vk::is_active()) vk_vs_barrier(VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    else p_wpc_barrier(GL_SHADER_STORAGE_BARRIER_BIT);
    g_cast_phase = 2;
}
void cast_keep_end() {
    if (g_cast_phase == 1) g_cast_kept_serial = 0;  // (no pass after the first: nothing kept for the world's passes either - no barrier made)
    g_cast_phase = 0;
}

// ---- (M42, Vulkan, RAC3_PERF_ORIG_REPLAY) Original's world from its kept vertices -------------------------------------------------
// Without the lighting (Graphics Original, or a frame the lighting is off for) there is no caster pass: every world batch drew its
// shrub / tie / moby runs with the kind's own program, the VU arithmetic per vertex done in each of its passes (nearly every batch is
// an AFAIL split: the Z pass, then the colour). Here the frame's first place draws every such run once with the store program
// (kOStore: the kind's own main and sh_store, every vertex then outside the clip volume - nothing rasterised, into a 1 x 1 target of
// its own), then a barrier; the world's passes draw those runs from what it kept (kOWRepl, kVsReplayW without the lighting: the same
// words through the same emit, the tie's drop; M41's merged draws the same way). `=0` the kinds' own programs, as before
int perf_orig_replay() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_ORIG_REPLAY");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    return m;
}
std::vector<uint8_t> g_orig_kept;
uint64_t g_orig_kept_serial = 0;  // (the scene whose runs g_orig_kept names)
vk::GpuImage g_orig_target;       // (the store pass's 1 x 1 depth target: a render pass to draw in; nothing reaches it)
// Level changes retire old textures. The last level and the recent GS pictures are still live at shutdown.
void release_world_images() {
    for (auto& b : g_level.buckets) vk::destroy_image_now(b.img);
    g_level = Level{};
    for (auto& [id, tex] : g_gs_tex_gl) vk::destroy_image_now(tex.img);
    g_gs_tex_gl.clear();
    vk::destroy_image_now(g_orig_target);
}

bool orig_replay(const SceneFrame& S, RunKind kind, uint32_t first, uint32_t last) {
    if (g_lit_now || !keepable(kind) || g_orig_kept_serial == 0) return false;
    bool ok = g_orig_kept_serial == S.serial && last < g_orig_kept.size();
    for (uint32_t x = first; ok && x <= last; ++x) ok = g_orig_kept[x] != 0;
    ++(ok ? g_st.orepl_subs : g_st.ofull_subs);
    return ok;
}
// Shared Vulkan vertex-store pass into the 1x1 D32 target using kOStore + k: keeps all keepable runs (unkept_only=false, Original)
// or only unkept non-empty keepable runs (unkept_only=true, lit frames without sun cascades after casters).
bool vk_store_kept(const SceneFrame& S, size_t m, std::vector<uint8_t>& kept, bool unkept_only,
                   uint64_t& out_frames, uint64_t& out_draws, uint64_t& out_runs) {
    const size_t bytes = static_cast<size_t>(g_wpc_slots) * 64;
    vk::GpuBuffer& b = g_vkw.wpc;
    if (b.buffer == VK_NULL_HANDLE || b.size < bytes) {
        vk::destroy_buffer(b);
        vk::create_buffer(std::max<size_t>(bytes, static_cast<size_t>(b.size) * 3 / 2), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, b);
    }
    if (b.buffer == VK_NULL_HANDLE) return false;
    if (g_orig_target.image == VK_NULL_HANDLE &&
        !vk::create_image(1, 1, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT, g_orig_target))
        return false;
    const prof::Zone sz(prof::kGpuOrigStore);
    gs::vk_unbind();
    vk_vs_barrier(VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_WRITE_BIT);
    if (g_orig_target.layout != VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL) vk::transition_image(vk::cmd(), g_orig_target, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    vk::RenderTarget t{};
    t.depth_view = g_orig_target.view;
    t.depth_format = g_orig_target.format;
    t.width = t.height = 1;
    vk::set_scissor(false);
    vk::set_viewport(0, 0, 1, 1);
    vk::push_target(t);
    vk_bind_words();  // (set 0: binding 5 the buffer as it is now)
    g_vkw.tex = VK_NULL_HANDLE, g_vkw.smp = VK_NULL_HANDLE;
    vk_bind_batch([](uint8_t* p) {
        namespace U = vk::shaders::ubo;
        const UboW w{p};
        w.f(U::kWorld_uFb, 1.0f), w.f(U::kWorld_uFb + 4, 1.0f);
    });
    vk::GraphicsPipelineDesc d{};
    d.depth_test = false;
    d.depth_write = false;
    d.blend_enable = false;
    d.color_write_mask = 0;
    const VkCommandBuffer cb = vk::cmd();
    const int32_t push[2] = {0, 0};
    bool pushed = false;
    auto empty = [&](size_t idx) { return g_vkw.cmda[4 * idx] == 0 || g_vkw.cmda[4 * idx + 1] == 0; };
    for (size_t i = 0; i < m;) {
        const RunKind kind = S.runs[i].kind;
        if (!keepable(kind) || (unkept_only && (kept[i] != 0 || empty(i)))) {
            ++i;
            continue;
        }
        size_t j = i + 1;
        while (j < m && ((S.runs[j].kind == kind && (!unkept_only || kept[j] == 0)) || empty(j))) ++j;
        const int k = kind == RunKind::Shrub ? kProgShrub : kind == RunKind::Tie ? kProgTie : kProgMoby;
        const VkPipeline pipe = vk_world_pipe(kOStore + k, d);
        if (pipe == VK_NULL_HANDLE) {
            vk::pop_target();
            return false;
        }
        vk::ensure_rendering();
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        if (!pushed) vkCmdPushConstants(cb, g_vkw.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push, push), pushed = true;
        vkCmdDrawIndirect(cb, g_vkw.cmda_buf, g_vkw.cmda_off + static_cast<VkDeviceSize>(i) * 16, static_cast<uint32_t>(j - i), 16);
        std::fill(kept.begin() + static_cast<std::ptrdiff_t>(i), kept.begin() + static_cast<std::ptrdiff_t>(j), uint8_t{1});
        ++out_draws, out_runs += j - i;
        i = j;
    }
    vk::pop_target();
    vk_vs_barrier(VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    ++out_frames;
    return true;
}
// (M49, Vulkan, RAC3_PERF_KEEP_CS) compute vertex-keep replacing 1x1 graphics store pass (Original) and cascade-0 / cube-0
// store passes (Enhanced). 1 = compute (default), 0 = legacy vk_store_kept / CastVs, 2 = live bit-exact compare vs legacy.
int keep_cs_mode() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_KEEP_CS");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    return m;
}
template <typename JobT>
void build_wg_first(const std::vector<JobT>& jobs, uint32_t total, std::vector<uint32_t>& wg_first) {
    const uint32_t num_wg = (total + 63u) / 64u;
    wg_first.resize(num_wg + 1u);
    uint32_t j = 0;
    for (uint32_t wg = 0; wg < num_wg; ++wg) {
        const uint32_t base = wg * 64u;
        while (jobs[j].end <= base) ++j;
        wg_first[wg] = j;
    }
    wg_first[num_wg] = static_cast<uint32_t>(jobs.size() - 1u);
}
bool vk_keep_cs(const SceneFrame& S, const RenderView* v, bool lit, std::vector<uint8_t>& kept, vk::GpuBuffer& dst_wpc,
                uint64_t* out_dispatches = nullptr, uint64_t* out_runs = nullptr, vk::GpuBuffer* dst_wpc_pos = nullptr) {
    const size_t m = std::min({S.runs.size(), g_vkw.cmda.size() / 4, g_vkw.desc.size() / 8});
    kept.assign(S.runs.size(), 0);
    if (m == 0 || g_wpc_slots == 0) return false;
    const size_t bytes = static_cast<size_t>(g_wpc_slots) * 64;
    if (dst_wpc.buffer == VK_NULL_HANDLE || dst_wpc.size < bytes) {
        vk::destroy_buffer(dst_wpc);
        vk::create_buffer(std::max<size_t>(bytes, static_cast<size_t>(dst_wpc.size) * 3 / 2),
                          VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, dst_wpc);
    }
    if (dst_wpc.buffer == VK_NULL_HANDLE) return false;
    if (dst_wpc_pos != nullptr) {
        const size_t pbytes = static_cast<size_t>(g_wpc_slots) * 16;
        if (dst_wpc_pos->buffer == VK_NULL_HANDLE || dst_wpc_pos->size < pbytes) {
            vk::destroy_buffer(*dst_wpc_pos);
            vk::create_buffer(std::max<size_t>(pbytes, static_cast<size_t>(dst_wpc_pos->size) * 3 / 2),
                              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, *dst_wpc_pos);
        }
        if (dst_wpc_pos->buffer == VK_NULL_HANDLE) return false;
    }

    struct Job {
        uint32_t run_idx, end;
    };
    struct KindBatch {
        int prog_idx = 0;
        std::vector<Job> jobs;
        std::vector<uint32_t> wg_first;
        uint32_t total = 0;
    };
    static thread_local KindBatch batches[3];
    batches[0].prog_idx = kProgTie;
    batches[1].prog_idx = kProgShrub;
    batches[2].prog_idx = kProgMoby;
    for (KindBatch& kb : batches) {
        kb.jobs.clear();
        kb.wg_first.clear();
        kb.total = 0;
    }
    uint64_t n_runs = 0;
    for (size_t r = 0; r < m; ++r) {
        const RunKind kind = S.runs[r].kind;
        const uint32_t cnt = g_vkw.cmda[4 * r], inst = g_vkw.cmda[4 * r + 1];
        if ((kind == RunKind::Tfrag && S.runs[r].c == 0) || (kind != RunKind::Tfrag && (cnt == 0 || inst == 0))) {
            kept[r] = 1;
            continue;
        }
        if (kind == RunKind::Tie && cnt > 0 && inst == 1 && cnt % 3 == 0) {
            batches[0].total += cnt / 3u;
            batches[0].jobs.push_back({static_cast<uint32_t>(r), batches[0].total});
            kept[r] = 1;
            ++n_runs;
        } else if (kind == RunKind::Shrub && cnt > 0 && inst == 1) {
            batches[1].total += cnt;
            batches[1].jobs.push_back({static_cast<uint32_t>(r), batches[1].total});
            kept[r] = 1;
            ++n_runs;
        } else if (kind == RunKind::Moby && cnt > 0 && inst == 1) {
            batches[2].total += cnt;
            batches[2].jobs.push_back({static_cast<uint32_t>(r), batches[2].total});
            kept[r] = 1;
            ++n_runs;
        }
    }
    if (batches[0].total == 0 && batches[1].total == 0 && batches[2].total == 0) return false;
    for (KindBatch& kb : batches)
        if (kb.total != 0) build_wg_first(kb.jobs, kb.total, kb.wg_first);

    const vk::RingAlloc lit_ra = vk::alloc_ring(vk::shaders::ubo::kLit_size, 256);
    if (lit && v != nullptr) {
        std::memset(lit_ra.ptr, 0, vk::shaders::ubo::kLit_size);
        lighting_vk_block(static_cast<uint8_t*>(lit_ra.ptr), *v, nullptr, nullptr);
    }
    const VkBuffer tw = reinterpret_cast<VkBuffer>(tpl_words().vk_buffer(vk::frame_index()));
    VkDescriptorBufferInfo base_bi[8]{};
    base_bi[0] = {tw != VK_NULL_HANDLE ? tw : g_vkw.dummy.buffer, 0, VK_WHOLE_SIZE};
    base_bi[1] = g_vkw.rec;
    base_bi[2] = g_vkw.dsc;
    base_bi[3] = {dst_wpc.buffer, 0, VK_WHOLE_SIZE};
    base_bi[6] = {lit_ra.buffer, lit_ra.offset, vk::shaders::ubo::kLit_size};
    base_bi[7] = {dst_wpc_pos != nullptr && dst_wpc_pos->buffer != VK_NULL_HANDLE ? dst_wpc_pos->buffer : g_vkw.dummy.buffer, 0, VK_WHOLE_SIZE};

    const prof::Zone sz(prof::kGpuOrigStore);
    vk::end_rendering();
    const VkCommandBuffer cb = vk::cmd();
    {
        VkMemoryBarrier mb{};
        mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        mb.srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
        prof::count(prof::kCntBarrier);
    }
    uint64_t n_disp = 0;
    for (const KindBatch& kb : batches) {
        if (kb.total == 0) continue;
        const vk::RingAlloc jra = vk::alloc_ring(kb.jobs.size() * sizeof(Job), 16);
        std::memcpy(jra.ptr, kb.jobs.data(), kb.jobs.size() * sizeof(Job));
        const vk::RingAlloc wra = vk::alloc_ring(kb.wg_first.size() * sizeof(uint32_t), 16);
        std::memcpy(wra.ptr, kb.wg_first.data(), kb.wg_first.size() * sizeof(uint32_t));
        VkDescriptorBufferInfo bi[8] = {
            base_bi[0], base_bi[1], base_bi[2], base_bi[3],
            {jra.buffer, jra.offset, kb.jobs.size() * sizeof(Job)},
            {wra.buffer, wra.offset, kb.wg_first.size() * sizeof(uint32_t)},
            base_bi[6],
            base_bi[7],
        };
        const VkDescriptorSet set = vk::alloc_descriptor_set(g_vkw.keep_set);
        VkWriteDescriptorSet w[8]{};
        for (uint32_t i = 0; i < 8; ++i) {
            w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[i].dstSet = set;
            w[i].dstBinding = i;
            w[i].descriptorCount = 1;
            w[i].descriptorType = i == 6 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            w[i].pBufferInfo = &bi[i];
        }
        vkUpdateDescriptorSets(vk::device(), 8, w, 0, nullptr);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g_vkw.keep_pipe[lit ? 1 : 0][kb.prog_idx]);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g_vkw.keep_layout, 0, 1, &set, 0, nullptr);
        const uint32_t push[2] = {kb.total, static_cast<uint32_t>(kb.jobs.size())};
        vkCmdPushConstants(cb, g_vkw.keep_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, push);
        vkCmdDispatch(cb, (kb.total + 63u) / 64u, 1, 1);
        ++n_disp;
    }
    {
        VkMemoryBarrier mb{};
        mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             0, 1, &mb, 0, nullptr, 0, nullptr);
        prof::count(prof::kCntBarrier);
    }
    if (out_dispatches != nullptr) *out_dispatches += n_disp;
    if (out_runs != nullptr) *out_runs += n_runs;
    return true;
}
void vk_keep_cmp(const SceneFrame& S, const std::vector<uint8_t>& kept_a, const std::vector<uint8_t>& kept_b) {
    const size_t m = std::min({S.runs.size(), g_vkw.cmda.size() / 4, g_vkw.desc.size() / 8, kept_a.size(), kept_b.size()});
    if (m == 0) return;
    struct Job {
        uint32_t run_idx, end;
    };
    static thread_local std::vector<Job> jobs;
    static thread_local std::vector<uint32_t> wg_first;
    jobs.clear();
    wg_first.clear();
    uint32_t total = 0;
    for (size_t r = 0; r < m; ++r) {
        if (kept_a[r] == 0 || kept_b[r] == 0 || !keepable(S.runs[r].kind)) continue;
        const uint32_t cnt = g_vkw.cmda[4 * r], inst = g_vkw.cmda[4 * r + 1];
        if (cnt == 0 || inst != 1) continue;
        total += cnt;
        jobs.push_back({static_cast<uint32_t>(r), total});
    }
    if (total == 0) return;
    build_wg_first(jobs, total, wg_first);

    if (g_vkw.keep_cmp_cnt.buffer == VK_NULL_HANDLE)
        vk::create_buffer(16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                          vk::readback_memory_flags(), g_vkw.keep_cmp_cnt, true);
    if (g_vkw.keep_cmp_cnt.buffer == VK_NULL_HANDLE || g_vkw.keep_cmp_cnt.mapped == nullptr) return;

    const vk::RingAlloc jra = vk::alloc_ring(jobs.size() * sizeof(Job), 16);
    std::memcpy(jra.ptr, jobs.data(), jobs.size() * sizeof(Job));
    const vk::RingAlloc wra = vk::alloc_ring(wg_first.size() * sizeof(uint32_t), 16);
    std::memcpy(wra.ptr, wg_first.data(), wg_first.size() * sizeof(uint32_t));
    VkDescriptorBufferInfo bi[6] = {
        {g_vkw.wpc.buffer, 0, VK_WHOLE_SIZE},
        {g_vkw.wpc_cmp.buffer, 0, VK_WHOLE_SIZE},
        g_vkw.dsc,
        {jra.buffer, jra.offset, jobs.size() * sizeof(Job)},
        {wra.buffer, wra.offset, wg_first.size() * sizeof(uint32_t)},
        {g_vkw.keep_cmp_cnt.buffer, 0, 16},
    };
    const VkDescriptorSet set = vk::alloc_descriptor_set(g_vkw.keep_cmp_set);
    VkWriteDescriptorSet w[6]{};
    for (uint32_t i = 0; i < 6; ++i) {
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = set;
        w[i].dstBinding = i;
        w[i].descriptorCount = 1;
        w[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        w[i].pBufferInfo = &bi[i];
    }
    vkUpdateDescriptorSets(vk::device(), 6, w, 0, nullptr);

    vk::submit_immediate([&](VkCommandBuffer cb) {
        vkCmdFillBuffer(cb, g_vkw.keep_cmp_cnt.buffer, 0, 16, 0u);
        VkMemoryBarrier mb{};
        mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g_vkw.keep_cmp_pipe);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g_vkw.keep_cmp_layout, 0, 1, &set, 0, nullptr);
        const uint32_t push[2] = {total, static_cast<uint32_t>(jobs.size())};
        vkCmdPushConstants(cb, g_vkw.keep_cmp_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, push);
        vkCmdDispatch(cb, (total + 63u) / 64u, 1, 1);
        VkMemoryBarrier rb{};
        rb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        rb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        rb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                             0, 1, &rb, 0, nullptr, 0, nullptr);
    });
    const VkMappedMemoryRange mr{VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, nullptr, g_vkw.keep_cmp_cnt.memory, 0, VK_WHOLE_SIZE};
    vkInvalidateMappedMemoryRanges(vk::device(), 1, &mr);
    uint32_t cnt[2] = {};
    std::memcpy(cnt, g_vkw.keep_cmp_cnt.mapped, sizeof cnt);
    ++g_st.keep_cs_chk_frames;
    g_st.keep_cs_chk_verts += cnt[0];
    g_st.keep_cs_chk_bad += cnt[1];
}
// orig: (none) the store pass, at the frame's first place when its lighting is off (nothing of the frame drawn yet); the replica's
// target unbound (the places bind theirs again, as after the shadow maps)
void orig_keep(const SceneFrame& S) {
    g_orig_kept_serial = 0;
    if (!vk::is_active() || perf_orig_replay() == 0 || !vk::has_vertex_stores() || g_wpc_slots == 0) return;
    if (g_vkw.frame != vk::frame_number()) vk_frame_words(S);
    const size_t m = std::min(S.runs.size(), g_vkw.cmda.size() / 4);
    g_orig_kept.assign(S.runs.size(), 0);
    const int kmode = keep_cs_mode();
    if (kmode == 1) {
        uint64_t disp = 0, runs = 0;
        if (vk_keep_cs(S, nullptr, false, g_orig_kept, g_vkw.wpc, &disp, &runs)) {
            ++g_st.keep_cs_frames;
            g_st.keep_cs_dispatches += disp;
            g_st.keep_cs_runs += runs;
            ++g_st.ostore_frames;
            g_st.ostore_draws += disp;
            g_st.ostore_runs += runs;
            g_orig_kept_serial = S.serial;
        }
        return;
    }
    if (vk_store_kept(S, m, g_orig_kept, false, g_st.ostore_frames, g_st.ostore_draws, g_st.ostore_runs))
        g_orig_kept_serial = S.serial;
    if (kmode == 2 && g_orig_kept_serial == S.serial) {
        static thread_local std::vector<uint8_t> tmp_kept;
        if (vk_keep_cs(S, nullptr, false, tmp_kept, g_vkw.wpc_cmp))
            vk_keep_cmp(S, g_orig_kept, tmp_kept);
    }
}
// (M47, Vulkan, RAC3_PERF_LIT_STORE) in lit frames without directional cascades (point-light-only levels like L23/L3), keep any
// shrub/tie/moby vertices not already stored by the first caster pass so world_replay can reuse them in the lit world passes.
int perf_lit_store() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_LIT_STORE");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    return m;
}
void lit_store_unkept(const SceneFrame& S) {
    if (!vk::is_active() || perf_lit_store() == 0 || !world_replay_on() || !vk::has_vertex_stores() || g_wpc_slots == 0) return;
    const size_t m = std::min(S.runs.size(), g_vkw.cmda.size() / 4);
    const bool had = g_cast_kept_serial == S.serial && g_cast_kept.size() == S.runs.size();
    bool any = false;
    for (size_t i = 0; i < m; ++i) {
        if (keepable(S.runs[i].kind) && (!had || g_cast_kept[i] == 0) && g_vkw.cmda[4 * i] != 0 && g_vkw.cmda[4 * i + 1] != 0) {
            any = true;
            break;
        }
    }
    if (!any) return;
    if (!had) g_cast_kept.assign(S.runs.size(), 0);
    if (vk_store_kept(S, m, g_cast_kept, true, g_cst.lit_store_frames, g_cst.lit_store_draws, g_cst.lit_store_runs))
        g_cast_kept_serial = S.serial;
}

// orig: (none) the projection's depth and screen scales: the frame's first moby record's (mrp_lighting.h lighting_set_depth)
void scene_depth(const SceneFrame& S) {
    for (const SceneRun& r : S.runs)
        if (r.kind == RunKind::Moby) {
            float f[24];
            std::memcpy(f, &S.recs[S.gdraws[r.a].rec], sizeof f);
            lighting_set_depth(f);
            break;
        }
}

// orig: (none) the frame's lighting, at its first world place (nothing drawn yet): the sun and the cascades (mrp_lighting.h), the
// shadow maps drawn from the frame's scene, the lit programs' uniforms set for the receivers
// orig: (none) (M52) RAC3_PERF_KEEP_SPLIT=0: the kept vertices' compute submitted with the casters after them, as before
bool keep_split_on() {
    static const bool on = [] {
        const char* e = std::getenv("RAC3_PERF_KEEP_SPLIT");
        return e == nullptr || std::atoi(e) != 0;
    }();
    return on;
}
void lit_frame(const gs::HostDrawCtx& c, const WorldFrame& wf, const uint64_t* regs0) {
    const SceneFrame& S = wf.scene;
    const RenderView& v = wf.cap->view;
    if (g_mrp_world_projection != 0 || !lighting_frame_begin(v)) {
        lighting_frame_off();
        materials_off();
        rac3::g_moby_no_shadows.store(0, std::memory_order_relaxed);
        sun_casters_want(false);
        return;
    }
    sun_casters_want(lighting_cascades() > 0);
    rac3::g_moby_no_shadows.store(lighting_cascades() > 0 ? rac3::kNoShadowsPasses : 0, std::memory_order_relaxed);
    ++g_cst.frames;
    ++g_lit_frames;
    materials_frame(v);
    if (!vk::is_active()) materials_upload_gl();
    if (wf.cap->native_world.id) lighting_world_depth(wf.cap->native_world.z, wf.cap->native_world.inverse * wf.cap->native_world.light_scale);
    scene_depth(S);  // preserve the exact moby projection when available
    if (inhash_on()) std::fprintf(stderr, "[inhash] lit %016llx\n", static_cast<unsigned long long>(lighting_debug_hash()));
    if (std::getenv("RAC3_LIT_PROBE") != nullptr && (g_cst.frames == 600)) {  // (testing: the streams' Z and Q, a moby's record)
        const RenderView& vv = v;
        std::printf("[litprobe] cam %.2f %.2f %.2f tan %.4f %.4f off %.1f %.1f\n", vv.cam[0], vv.cam[1], vv.cam[2], vv.tx, vv.ty, vv.offx, vv.offy);
        for (size_t i = 0; i < S.sverts.size() && i < 4000; i += 97)
            std::printf("[litprobe] sv %zu x %u y %u z %u q %g s %g t %g\n", i, S.sverts[i].x, S.sverts[i].y, S.sverts[i].z, S.sverts[i].q, S.sverts[i].s, S.sverts[i].t);
        int shown = 0;
        for (const SceneRun& r : S.runs) {
            if (r.kind != RunKind::Moby || shown >= 12 || r.b != 0) continue;
            const GpuDraw& gd = S.gdraws[r.a];
            float f[24];
            std::memcpy(f, &S.recs[gd.rec], sizeof f);
            std::printf("[litprobe] %s rec: r0 %g %g %g %g r1 %g %g %g %g r2 %g %g %g %g t %g %g %g %g | %g %g %g %g %g %g %g %g\n", r.kind == RunKind::Moby ? "moby" : "tie",
                        f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7], f[8], f[9], f[10], f[11], f[12], f[13], f[14], f[15], f[16], f[17], f[18], f[19], f[20], f[21], f[22],
                        f[23]);
            ++shown;
        }
    }
    // the frame's 3D target's size (the casters' vertices are its pixels): host_bind of the first world state
    gs::HostState hs;
    bool hs_ok = false;
    if (wf.cap->native_world.marker_only) {
        auto state = state_of(regs0);
        state.test = 0x53001;
        state.zbuf &= ~(uint64_t{1} << 32);
        hs_ok = gs::host_bind(c, state, hs);
    } else {
        uint64_t regs[0x80];
        std::memcpy(regs, regs0, sizeof regs);
        for (const ScenePass& sp : S.passes) {
            if (sp.pass > kPassMobyRange || sp.run_count == 0) continue;
            const SceneRun& r = S.runs[sp.run_first];
            for (uint32_t w = sp.wfirst; w < r.wend && w < S.writes.size(); ++w) regs[S.writes[w].reg & 0x7f] = S.writes[w].v;
            hs_ok = gs::host_bind(c, state_of(regs), hs);
            break;
        }
    }
    const bool vkon = vk::is_active();
    const int kmode = keep_cs_mode();
    if (hs_ok) {
        if (vkon) {  // (M23) the frame's words in this Vulkan frame's ring (set 0 bound again by each caster target's batches)
            if (g_vkw.frame != vk::frame_number()) vk_frame_words(S);
        } else {
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, tpl_words().buffer());
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, g_rec_buf);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, g_sv_buf);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, tfrag_gpu_vbo());
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 4, g_desc_buf);
        glBindVertexArray(g_tfrag_vao);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, tfrag_gpu_ibo());
        }
        float vp[16], sph[4];
        bool used_keep_cs = false;
        if (vkon && kmode == 1 && vk::has_vertex_stores() && g_wpc_slots > 0 && (replay_on() || world_replay_on())) {
            g_cast_phase = 0;
            g_cast_kept.clear();
            g_cast_kept_serial = 0;
            g_vkw.wpc_pos_serial = 0;
            if (vk_keep_cs(S, &v, true, g_cast_kept, g_vkw.wpc, &g_st.keep_cs_dispatches, &g_st.keep_cs_runs, &g_vkw.wpc_pos)) {
                ++g_st.keep_cs_frames;
                ++g_cst.keep_frames;
                g_cast_kept_serial = S.serial;
                g_vkw.wpc_pos_serial = S.serial;
                g_cast_phase = replay_on() ? 2 : 0;
            }
            used_keep_cs = true;
            // (M52, RAC3_PERF_KEEP_SPLIT) the frame's commands so far - the kept vertices' compute - handed to the GPU while the casters
            // are recorded (gs::gpu_split, M36's: only while the game reads the GS back; the casters bind again what they draw with)
            if (keep_split_on()) gs::gpu_split();
        }
        if (!used_keep_cs) {
            g_vkw.wpc_pos_serial = 0;
            cast_keep_begin(S);
        }
        // (the world and the mobys out of the view from the engine's models, when they are there: the frame draws only what its view takes)
        const bool world_casts = lighting_cascades() > 0 && sun_casters_begin(wf.cap->casters);
        const bool picture = wf.cap->native_world.id && native::prepare_world(wf.cap->native_world, world_casts);
        for (int k = 0; k < lighting_cascades(); ++k) {
            const prof::Zone cz(static_cast<prof::Stage>(prof::kGpuShadowCasc0 + std::min(k, 2)));  // (M34: each cascade's GPU time)
            lighting_cascade_begin(k, vp);
            draw_casters(S, regs0, hs, v, vp, nullptr, world_casts || picture);
            if (world_casts) sun_casters_draw(k);
            else if (picture) native::cast_world(vp);
            cast_keep_next();
        }
        if (lighting_point_cubes() > 0) {
            const prof::Zone cz(prof::kGpuShadowCubes);
            for (int i = 0; i < lighting_point_cubes(); ++i)
                for (int f = 0; f < 6; ++f) {
                    const bool mo = lighting_cube_begin(i, f, vp, sph);
                    draw_casters(S, regs0, hs, v, vp, sph, mo || picture);
                    if (!mo && picture) native::cast_world(vp);
                    cast_keep_next();
                }
        }
        cast_keep_end();
    }
    lighting_casters_end();
    if (vkon) {  // (M23) the receivers' set 2: their block, the maps
        if (hs_ok && kmode == 2 && g_cast_kept_serial == S.serial) {
            static thread_local std::vector<uint8_t> tmp_kept;
            if (vk_keep_cs(S, &v, true, tmp_kept, g_vkw.wpc_cmp))
                vk_keep_cmp(S, g_cast_kept, tmp_kept);
        }
        if (hs_ok && lighting_cascades() == 0) lit_store_unkept(S);
        g_vkw.lit_set = vk_lit_set(v, nullptr, nullptr);
        g_vkw.lit_frame = vk::frame_number();
        return;
    }
    for (int i = 2 * kProgs; i < kProgSlots; ++i) {
        if (i >= kAllProgs && i < kWRepl) continue;  // (M34: the casters' own; the world's from the kept vertices are receivers)
        if (g_prog[i] == 0) continue;
        glUseProgram(g_prog[i]);
        lighting_bind_receiver(g_lit_loc[i], v);
    }
    glUseProgram(0);
}

}  // namespace

// One decision for all world marks, reset even when a paused frame is presented again.
static bool g_native_tried = false, g_native_drawn = false;
void mrp_world_set_frame(std::shared_ptr<WorldFrame> wf) {
    g_native_tried = g_native_drawn = false;
    g_wf = std::move(wf);
    gs_texture_frame();
    g_ndc[0] = g_ndc[1] = 1.0f;
    if (g_wf && g_wf->cap) render_view_ndc_scale(g_wf->cap->view, g_ndc[0], g_ndc[1]);  // (projection 0's, render_view.h)
}

// orig: (none) (M58, testing) mrp_world_renderer.h
void mrp_world_redraw() { g_lit_serial = 0; }

void mrp_world_draw_mark(const gs::Primitive& p, const gs::HostDrawCtx& c) {
    ++g_st.marks;
    lighting_vk_post_depth_forget();  // (M41: the post pass's depth copy, valid within its own place only)
    const auto* wm = dynamic_cast<const gs::WorldMark*>(p.batch.get());
    if (wm == nullptr || !g_wf) {
        ++g_st.marks_missed;
        return;
    }
    WorldFrame& wf = *g_wf;
    if (!wm->textures.empty()) {
        g_frame_gs_tex.insert(g_frame_gs_tex.end(), wm->textures.begin(), wm->textures.end());
        ++g_st.moby_marks;
    }
    if (!prepare(wf)) {
        ++g_st.marks_missed;
        return;
    }
    const SceneFrame& S = wf.scene;
    const ScenePass* sp = nullptr;
    for (const ScenePass& x : S.passes)
        if (x.mark == wm->pass) sp = &x;
    if (sp == nullptr) {
        ++g_st.marks_missed;
        return;
    }
    // (M28c) the place's plan (the scene's workers': its registers guessed from the frame before's same place, taken where they are
    // the place's own), and its registers kept for the next frame's plans
    const size_t sp_idx = static_cast<size_t>(sp - S.passes.data());
    const int pmode = plan_mode();
    const WorldPlan::Pass* pp = nullptr;
    if (pmode != 0 && !fx_range(sp->pass)) {
        if (sp_idx >= wf.plan_late_lo && sp_idx < wf.plan_late_hi && !wf.plan_late_done.load()) {  // (M56: a tie place planned late)
            const prof::Zone wait_zone(prof::kSceneWait);
            wf.plan_wait();
        }
        if (wf.plan && sp_idx < wf.plan->passes.size() && wf.plan->passes[sp_idx].ok) {
            if (state_regs_same(wf.plan->passes[sp_idx].regs, wm->regs)) pp = &wf.plan->passes[sp_idx];
            else {
                ++g_plan_st.other_regs;
                static int shown = std::getenv("RAC3_PLAN_DEBUG") != nullptr ? 0 : 1000;
                if (shown < 40) {
                    ++shown;
                    std::fprintf(stderr, "[plan dbg] pass %d place %zu: registers differ:", sp->pass, sp_idx);
                    for (const uint8_t r : kStateRegs)
                        if (wf.plan->passes[sp_idx].regs[r] != wm->regs[r])
                            std::fprintf(stderr, " %02x %llx->%llx", r, static_cast<unsigned long long>(wf.plan->passes[sp_idx].regs[r]), static_cast<unsigned long long>(wm->regs[r]));
                    std::fprintf(stderr, "\n");
                }
            }
        } else {
            ++g_plan_st.none;
        }
        std::array<uint64_t, 0x80> r;
        std::memcpy(r.data(), wm->regs, sizeof wm->regs);
        const int ord = pass_order(S, sp_idx);
        const std::lock_guard<std::mutex> lk(g_pred_mu);
        g_pred[{sp->pass, ord}] = r;
    }
    const auto t0 = std::chrono::steady_clock::now();
    // (M28a) the place's GPU time by pass for the profiler (a timestamp at each boundary; nothing drawn differently)
    const prof::Zone gpu_zone(sp->pass < kPassMobyRange ? prof::kGpuWorld : sp->pass == kPassMobyRange ? prof::kGpuMobys : prof::kGpuEffects);
    if (S.serial != g_lit_serial) {  // (M12) the frame's first place: its lighting (nothing drawn yet)
        g_lit_serial = S.serial;
        g_post_target = PostTarget{};
        const prof::Zone shadows_zone(prof::kGpuShadows);
        lit_frame(c, wf, wm->regs);
        if (!lighting_active()) orig_keep(S);  // (M42: Original's world - no caster pass -: its vertices kept once)
        else g_orig_kept_serial = 0;
        gs::gpu_split();  // (M36: the shadow maps to the GPU while the places are recorded; vk_bind_words below binds again)
        // (M14) the ambient particles: the frame's depth mapping (the lit frame's already) and its target kept
        // (none in a frame without the level's terrain: a flight through space, a scene of mobys alone)
        g_part_frame = g_mrp_world_projection == 0 && particles_wanted(wf.cap->view) &&
                       (wf.cap->native_world.terrain ||
                        std::any_of(S.runs.begin(), S.runs.end(), [](const SceneRun& r) { return r.kind == RunKind::Tfrag && r.c != 0; }));
        if (g_part_frame && !lighting_active()) scene_depth(S);
    }
    if (wf.cap->native_world.id && sp->pass >= mrp::kPassTfrag && sp->pass <= mrp::kPassShrub) {
        if (!g_native_tried) {
            g_native_tried = true;
            // The marker precedes the pass's own register writes. Bind the target of its first run.
            auto state = state_of(wm->regs);
            if (wf.cap->native_world.marker_only) {
                // The old first run installed ZTE and GEQUAL on the current GS target.
                state.test = 0x53001;
                state.zbuf &= ~(uint64_t{1} << 32);
            } else if (sp->run_count) {
                uint64_t regs[0x80];
                std::memcpy(regs, wm->regs, sizeof regs);
                const uint32_t end = S.runs[sp->run_first].wend;
                for (uint32_t w = sp->wfirst; w < end && w < S.writes.size(); ++w)
                    regs[S.writes[w].reg & 0x7f] = S.writes[w].v;
                state = state_of(regs);
            }
            gs::HostState target;
            g_native_drawn = native::draw_world(wf.cap->native_world, wf.cap->view, c, state, target);
            if (g_native_drawn && (lighting_active() || g_part_frame || enhance::graphics().fxaa)) remember_target(state, target);
        }
        if (g_native_drawn) return;
    }
    g_lit_now = lighting_active() && sp->pass <= kPassMobyRange;
    g_fx_now = fx_range(sp->pass);  // (M59)
    g_part_now = g_part_frame && sp->pass <= kPassMobyRange;
    g_fxaa_now = enhance::graphics().fxaa && sp->pass <= kPassMobyRange;
    const bool vkon = vk::is_active();
    VkDrawState ds;
    if (vkon) {  // (M23) the frame's words (in this Vulkan frame's ring), set 0 and the index buffer
        if (g_vkw.frame != vk::frame_number()) vk_frame_words(S);
        vk_bind_words();
        if (g_lit_now && g_vkw.lit_frame != vk::frame_number()) {  // (a mark of the same scene in a later Vulkan frame: the set made again)
            g_vkw.lit_set = vk_lit_set(wf.cap->view, nullptr, nullptr);
            g_vkw.lit_frame = vk::frame_number();
        }
    } else {
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, tpl_words().buffer());
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, g_rec_buf);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, g_sv_buf);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, tfrag_gpu_vbo());
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 4, g_desc_buf);
    glBindVertexArray(g_tfrag_vao);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, tfrag_gpu_ibo());
    }
    static thread_local std::vector<uint32_t> batch;
    static thread_local std::vector<uint8_t> early;  // (RAC3_PERF_OPAQUE) per run of the batch: drawn with the early fragment tests
    // (M28c) the plan's early flags: per run its alpha state from the batch's two (its vertex colours' part planned)
    auto plan_early = [](const WorldPlan::Pass& P, const WorldPlan::Batch& B, std::vector<uint8_t>& out, bool count) {
        const int opq = perf_opaque();
        const bool needs = alpha_state_needs_vert(B.key);
        const uint8_t a0 = opq != 0 ? alpha_state(B.key, false) : 2, a1 = opq != 0 ? alpha_state(B.key, needs) : 2;
        out.resize(B.n);
        for (uint32_t i = 0; i < B.n; ++i) {
            const uint8_t as = P.vopq[B.first + i] != 0 ? a1 : a0;
            if (count) ++g_st.opq_runs[as];
            out[i] = as <= 1 ? 1 : 0;
        }
    };
    if (pp != nullptr && pmode == 1) {  // (M28c) the plan's batches drawn
        ++g_plan_st.used;
        for (const WorldPlan::Batch& B : pp->batches) {
            batch.assign(pp->runs.begin() + B.first, pp->runs.begin() + B.first + B.n);
            plan_early(*pp, B, early, true);
            draw_batch(c, B.key, batch, early, S, &ds);
        }
        g_st.triangles += pp->triangles;
        g_st.memo_gdraws += pp->memo_gdraws, g_st.memo_hits += pp->memo_hits, g_st.memo_checked += pp->memo_checked, g_st.memo_bad += pp->memo_bad;
    } else {
    const bool chk = pp != nullptr && pmode == 2;  // (the check: the batches made here against the plan's)
    static thread_local std::vector<WorldPlan::Batch> chk_b;
    static thread_local std::vector<uint32_t> chk_runs;
    static thread_local std::vector<uint8_t> chk_early;
    chk_b.clear(), chk_runs.clear(), chk_early.clear();
    // the GS's registers as the range starts (the replica's), the range's writes applied in order up to each run
    uint64_t regs[0x80];
    std::memcpy(regs, wm->regs, sizeof regs);
    int32_t tex[2] = {-1, -1};
    uint8_t table[2] = {0, 0};
    uint32_t w = sp->wfirst;
    RunKey cur;
    bool have = false;
    batch.clear();
    early.clear();
    const int opq = perf_opaque(), memo = pkt_memo_mode();
    static thread_local DrawMemo M;  // (RAC3_PERF_PKT_MEMO) the last tie / shrub instance's (this place's: the registers start anew)
    M.valid = false;
    bool blk = false, blk_hit = false;  // (the instance's runs: being gone through; taken from the memo)
    uint32_t blk_a = 0, blk_n = 0;
    int32_t blk_last = -1;  // (the template run of the instance's last run put in the batch)
    RunKey made;
    for (uint32_t ri = sp->run_first; ri < sp->run_first + sp->run_count; ++ri) {
        const SceneRun& r = S.runs[ri];
        if (memo != 0 && (r.kind == RunKind::Tie || r.kind == RunKind::Shrub) && r.b == 0) {  // (an instance's first run)
            const GpuDraw& gd = S.gdraws[r.a];
            const uint32_t n = static_cast<uint32_t>(gd.tpl->runs.size()), end = sp->run_first + sp->run_count;
            blk = n != 0 && ri + n <= end && S.runs[ri + n - 1].a == r.a && S.runs[ri + n - 1].kind == r.kind && S.runs[ri + n - 1].b == n - 1;
            blk_hit = false;
            if (blk) {
                ++g_st.memo_gdraws;
                const uint32_t w1 = std::min<uint32_t>(S.runs[ri + n - 1].wend, static_cast<uint32_t>(S.writes.size()));
                const uint32_t w0 = std::min(w, w1);
                blk_hit = M.valid && M.tpl == gd.tpl && M.kind == r.kind && M.n == n && M.w1 - M.w0 == w1 - w0 && tex[0] == M.tex[0] && tex[1] == M.tex[1] &&
                          table[0] == M.table[0] && table[1] == M.table[1] && std::memcmp(regs, M.regs, sizeof regs) == 0 && writes_same(S, M.w0, w0, w1 - w0);
                if (blk_hit) {
                    ++g_st.memo_hits;
                } else {  // (this instance kept for the next)
                    M.valid = false;
                    M.tpl = gd.tpl, M.kind = r.kind, M.n = n, M.w0 = w0, M.w1 = w1;
                    std::memcpy(M.regs, regs, sizeof regs);
                    M.tex[0] = tex[0], M.tex[1] = tex[1], M.table[0] = table[0], M.table[1] = table[1];
                    M.keys.resize(n);
                    M.eqprev.resize(n);
                }
                blk_a = r.a, blk_n = n, blk_last = -1;
            }
        }
        for (; w < r.wend && w < S.writes.size(); ++w) {
            const SceneWrite& sw = S.writes[w];
            regs[sw.reg & 0x7f] = sw.v;
            if (sw.reg == 0x06 || sw.reg == 0x07) {
                tex[sw.reg - 0x06] = sw.tex;
                table[sw.reg - 0x06] = sw.table;
            }
        }
        const bool in_blk = blk && r.a == blk_a && (r.kind == RunKind::Tie || r.kind == RunKind::Shrub);
        const RunKey* kp = nullptr;
        if (in_blk) {
            if (!blk_hit) {  // (every run's state made, a run not drawn too: the next instance takes them all)
                RunKey& k = M.keys[r.b];
                k.st = state_of(regs);
                const int ctx = static_cast<int>(fld(k.st.prim, 9, 1));
                k.tex = tex[ctx];
                k.table = table[ctx];
                M.eqprev[r.b] = r.b > 0 && k == M.keys[r.b - 1] ? 1 : 0;
                if (r.b + 1 == blk_n) M.valid = true;
            }
            kp = &M.keys[r.b];
            if (r.b + 1 == blk_n) blk = false;
        }
        if ((r.kind == RunKind::Stream && r.b == 0) || (r.kind == RunKind::Tfrag && r.c == 0)) continue;
        if (r.kind == RunKind::Shrub && S.recs[S.gdraws[r.a].rec + 41] != 0) continue;  // (an instance whose F has ADC: drawn by none of its vertices)
        if (r.kind == RunKind::Tfrag) g_st.triangles += r.c;
        else if (r.kind == RunKind::Stream) g_st.triangles += r.b / 3;
        else g_st.triangles += S.gdraws[r.a].tpl->runs[r.b].n / 3;
        if (kp == nullptr || (blk_hit && in_blk && memo == 2)) {
            made.st = state_of(regs);
            const int ctx = static_cast<int>(fld(made.st.prim, 9, 1));
            made.tex = tex[ctx];
            made.table = table[ctx];
            if (kp != nullptr) {  // (the check)
                ++g_st.memo_checked;
                if (!(made == *kp)) ++g_st.memo_bad;
            }
            kp = &made;
        }
        // the same state as the batch's: the instance's run before it put in the batch, taken from the memo - its sameness noted
        const bool same = in_blk && blk_last >= 0 && static_cast<uint32_t>(blk_last) + 1 == r.b ? M.eqprev[r.b] != 0 : have && *kp == cur;
        if (in_blk) blk_last = static_cast<int32_t>(r.b);
        if (!same) {
            if (chk && !batch.empty()) chk_b.push_back({cur, static_cast<uint32_t>(chk_runs.size()), static_cast<uint32_t>(batch.size())}),
                chk_runs.insert(chk_runs.end(), batch.begin(), batch.end()), chk_early.insert(chk_early.end(), early.begin(), early.end());
            draw_batch(c, cur, batch, early, S, &ds);
            batch.clear();
            early.clear();
            cur = *kp;
            have = true;
        }
        batch.push_back(ri);
        const uint8_t as = opq != 0 ? alpha_state(cur, alpha_state_needs_vert(cur) && run_vert_opaque(S, r)) : 2;
        ++g_st.opq_runs[as];
        early.push_back(as <= 1 ? 1 : 0);
    }
    if (chk && !batch.empty()) chk_b.push_back({cur, static_cast<uint32_t>(chk_runs.size()), static_cast<uint32_t>(batch.size())}),
        chk_runs.insert(chk_runs.end(), batch.begin(), batch.end()), chk_early.insert(chk_early.end(), early.begin(), early.end());
    draw_batch(c, cur, batch, early, S, &ds);
    if (chk) {
        ++g_plan_st.chk_places;
        bool same = chk_b.size() == pp->batches.size() && chk_runs == pp->runs;
        static thread_local std::vector<uint8_t> pe;
        for (size_t k = 0; same && k < chk_b.size(); ++k) {
            const WorldPlan::Batch &x = chk_b[k], &y = pp->batches[k];
            same = x.key == y.key && x.first == y.first && x.n == y.n;
            plan_early(*pp, y, pe, false);
            same = same && std::equal(pe.begin(), pe.end(), chk_early.begin() + x.first);
        }
        if (!same) ++g_plan_st.chk_bad;
    }
    }  // (M28c: the batches made here)
    if (sp->pass == kPassMobyRange) {  // (M52) after the frame's last moby place's batches (before its post pass): the Z read's copy
        bool last = true;
        for (const ScenePass& x : S.passes) last = last && !(x.pass == kPassMobyRange && &x > sp);
        if (last) gs::zread_copy_point();
    }
    if (g_lit_now && sp->pass == kPassMobyRange && lighting_post_wanted()) {  // (M12) after the frame's last moby place: the post pass
        bool last = true;
        for (const ScenePass& x : S.passes) last = last && !(x.pass == kPassMobyRange && &x > sp);
        if (last && g_post_target.fbo != 0) {
            const prof::Zone post_zone(prof::kGpuPost);
            lighting_post_pass(g_post_target, wf.cap->view);
        }
    }
    if (g_part_now && sp->pass == kPassMobyRange) {  // (M14) after the frame's last moby place (and the post pass): the particles
        bool last = true;
        for (const ScenePass& x : S.passes) last = last && !(x.pass == kPassMobyRange && &x > sp);
        if (last && g_post_target.fbo != 0) {
            float zab[2], focal[2];
            lighting_depth_map(zab, focal);
            const prof::Zone particles_zone(prof::kGpuParticles);
            particles_draw(g_post_target, wf.cap->view, zab, focal, g_ndc);
        }
    }
    if (g_fxaa_now && sp->pass == kPassMobyRange) {  // (Anti-Aliasing) the 3D done, the effects and the 2D still to come
        bool last = true;
        for (const ScenePass& x : S.passes) last = last && !(x.pass == kPassMobyRange && &x > sp);
        if (last && g_post_target.fbo != 0) {
            const prof::Zone fxaa_zone(prof::kGpuFxaa);
            fxaa_pass(g_post_target);
        }
    }
    g_lit_now = false;
    g_fx_now = false;
    g_part_now = false;
    g_fxaa_now = false;
    if (!vkon) {
    glBindVertexArray(0);
    glUseProgram(0);
    for (GLuint i = 0; i < 5; ++i) glBindBufferBase(GL_SHADER_STORAGE_BUFFER, i, 0);
    glBindBuffer(GL_DRAW_INDIRECT_BUFFER, 0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    glBindSampler(0, 0);
    }
    g_st.ms_draw += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

namespace {
struct TexCheck {
    uint64_t prims = 0, tex0s = 0, same = 0, differ = 0, stale = 0, unknown = 0, by_prog[kPrograms] = {}, moby_same = 0, moby_differ = 0, moby_differ_tbp0 = 0, moby_special = 0, moby_lv[3][3] = {}, same_tbp0 = 0, differ_tbp0 = 0, lv_checked[3] = {}, lv_same[3] = {}, palette_only = 0;
    std::map<int, std::map<int, uint64_t>> pairs;  // (outside block 0) the named level texture -> the replica's picture's (-1 none)
    std::map<uint64_t, std::vector<uint32_t>> asset_img;  // (table << 32 | index) -> its level 0 as RGBA
} g_tc;
const std::vector<uint32_t>& asset_rgba(int table, int idx) {
    auto& v = g_tc.asset_img[static_cast<uint64_t>(table) << 32 | static_cast<uint32_t>(idx)];
    if (v.empty() && table >= 0 && static_cast<size_t>(table) < g_level.tex.size() && idx >= 0 && static_cast<size_t>(idx) < g_level.tex[table].size()) {
        const formats::Texture& t = g_level.tex[table][static_cast<size_t>(idx)];
        auto csm1 = [](uint32_t i) { return ((i & 0x08) != 0) != ((i & 0x10) != 0) ? i ^ 0x18u : i; };
        if (!t.mips.empty())
            for (uint8_t b : t.mips[0]) v.push_back(t.palette[csm1(b)]);
    }
    return v;
}
}  // namespace

// orig: (none) testing (RAC3_MRPW_TEXCHECK=1 with RAC3_MRPW_SCENE_CHECK=1: the replica runs the world's programs): each world triangle's
// texture as the replica read it from its GS memory at the kick against the level texture the scene names for its TEX0
void mrp_world_texcheck(const std::vector<gs::Primitive>& prims, const std::shared_ptr<WorldFrame>& wf) {
    if (!wf || vk::is_active()) return;  // (M23: testing, OpenGL's only)
    wf->ready();
    const SceneFrame& S = wf->scene;
    if (!S.ok) return;
    if (!g_level.loaded || g_level.id != wf->cap->level) {
        free_level(g_level);
        g_level.id = wf->cap->level;
        if (init_gl()) load_textures(g_level);
        g_level.loaded = true;
    }
    // per draw start: the scene's textured runs' (TEX0, level texture) against the replica's triangles' (TEX0, picture) of its kicks
    const std::vector<CheckDraw>& real = wf->cap->real;
    std::vector<std::vector<std::pair<uint64_t, std::pair<int, int>>>> mine(S.check.size());
    {
        uint64_t regs[0x80] = {};
        regs[0x1a] = 1;  // (PRMODECONT: PRIM's attributes)
        int32_t tex[2] = {-1, -1};
        uint8_t table[2] = {0, 0};
        uint32_t w = 0;
        for (const ScenePass& sp : S.passes) {
            w = std::max(w, sp.wfirst);
            for (uint32_t ri = sp.run_first; ri < sp.run_first + sp.run_count; ++ri) {
                const SceneRun& r = S.runs[ri];
                for (; w < r.wend && w < S.writes.size(); ++w) {
                    const SceneWrite& sw = S.writes[w];
                    regs[sw.reg & 0x7f] = sw.v;
                    if (sw.reg == 0x06 || sw.reg == 0x07) {
                        tex[sw.reg - 0x06] = sw.tex;
                        table[sw.reg - 0x06] = sw.table;
                    }
                }
                const gs::DrawState st = state_of(regs);
                if (fld(st.prim, 4, 1) == 0 || r.check >= mine.size()) continue;
                const int ctx = static_cast<int>(fld(st.prim, 9, 1));
                mine[r.check].push_back({st.tex0, {table[ctx], tex[ctx]}});
            }
        }
    }
    for (size_t i = 0; i < real.size() && i < mine.size(); ++i) {
        std::set<std::pair<uint64_t, const gs::TexImage*>> seen;
        for (uint32_t pi = real[i].prim_first; pi < real[i].prim_end && pi < prims.size(); ++pi) {
            const gs::Primitive& p = prims[pi];
            if (p.tex == nullptr || p.type != 3 || fld(p.st.prim, 4, 1) == 0) continue;
            ++g_tc.prims;
            if (!seen.insert({p.st.tex0, p.tex.get()}).second) continue;
            ++g_tc.tex0s;
            const std::pair<int, int>* m = nullptr;
            for (const auto& [t0, tt] : mine[i])
                if (t0 == p.st.tex0) m = &tt;
            if (m == nullptr || m->second < 0) {
                ++g_tc.unknown;
                if (m != nullptr && m->second == mrpm::kSpecialTexture) ++g_tc.moby_special;
                continue;
            }
            const std::vector<uint32_t>& a = asset_rgba(m->first, m->second);
            const bool tbp0 = fld(p.st.tex0, 0, 14) == 0;
            const int named = m->first * 1000 + m->second;
            if (real[i].prog == Program::Moby) {
                ++(a == p.tex->px ? g_tc.moby_same : g_tc.moby_differ);
                if (a != p.tex->px && fld(p.st.tex0, 0, 14) == 0) ++g_tc.moby_differ_tbp0;
                {  // (the levels below: the replica's pictures of MIPTBP1's against the asset's)
                    const formats::Texture& at = g_level.tex[m->first][static_cast<size_t>(m->second)];
                    auto csm1 = [](uint32_t c) { return ((c & 0x08) != 0) != ((c & 0x10) != 0) ? c ^ 0x18u : c; };
                    for (int l = 0; l < p.mip_n && l < 3; ++l) {
                        if (p.mip_tex[l] == nullptr) continue;
                        ++g_tc.moby_lv[l][0];
                        if (static_cast<size_t>(l + 1) >= at.mips.size()) {
                            ++g_tc.moby_lv[l][2];
                            continue;
                        }
                        std::vector<uint32_t> lv;
                        for (uint8_t b : at.mips[static_cast<size_t>(l + 1)]) lv.push_back(at.palette[csm1(b)]);
                        if (lv == p.mip_tex[l]->px) ++g_tc.moby_lv[l][1];
                    }
                }
                static int mshown = 0;
                if (a != p.tex->px && fld(p.st.tex0, 0, 14) != 0 && mshown++ < 12) {
                    const formats::Texture& at = g_level.tex[m->first][static_cast<size_t>(m->second)];
                    size_t nd = 0;
                    for (size_t q = 0; q < std::min(a.size(), p.tex->px.size()); ++q) nd += a[q] != p.tex->px[q] ? 1 : 0;
                    bool fn = !at.mips.empty() && at.mips[0].size() == p.tex->px.size();
                    std::map<uint8_t, uint32_t> col;
                    for (size_t q = 0; fn && q < p.tex->px.size(); ++q) {
                        const auto [it2, fresh] = col.insert({at.mips[0][q], p.tex->px[q]});
                        if (!fresh && it2->second != p.tex->px[q]) fn = false;
                    }
                    std::fprintf(stderr, "[mrpw texcheck] moby draw %zu: TEX0 %016llx (TBP %04x, %dx%d), named %d/%d (%ux%u): %zu of %zu texels differ%s; first replica %08x asset %08x\n", i,
                                 static_cast<unsigned long long>(p.st.tex0), fld(p.st.tex0, 0, 14), p.tex->w, p.tex->h, m->first, m->second, at.width, at.height, nd, a.size(),
                                 fn ? " (the same texels under another palette)" : "", p.tex->px.empty() ? 0 : p.tex->px[0], a.empty() ? 0 : a[0]);
                }
            }
            if (a == p.tex->px) {
                if (!tbp0) ++g_tc.pairs[named][named];
                ++g_tc.same;
                if (tbp0) ++g_tc.same_tbp0;
                continue;
            }
            ++g_tc.differ;
            if (tbp0) ++g_tc.differ_tbp0;
            int other_t = -1, other_i = -1;
            for (int tb = 0; static_cast<size_t>(tb) < g_level.tex.size() && other_t < 0; ++tb)
                for (size_t q = 0; q < g_level.tex[tb].size() && other_t < 0; ++q)
                    if (asset_rgba(tb, static_cast<int>(q)) == p.tex->px) other_t = tb, other_i = static_cast<int>(q);
            if (other_t >= 0) ++g_tc.stale;
            {  // (the same texels under another palette: per index one colour)
                const formats::Texture& at = g_level.tex[m->first][static_cast<size_t>(m->second)];
                bool fn = !at.mips.empty() && at.mips[0].size() == p.tex->px.size();
                std::map<uint8_t, uint32_t> col;
                for (size_t q = 0; fn && q < p.tex->px.size(); ++q) {
                    const auto [it2, fresh] = col.insert({at.mips[0][q], p.tex->px[q]});
                    if (!fresh && it2->second != p.tex->px[q]) fn = false;
                }
                if (fn) ++g_tc.palette_only;
            }
            if (!tbp0) ++g_tc.pairs[named][other_t >= 0 ? other_t * 1000 + other_i : -1];
            g_tc.by_prog[static_cast<int>(real[i].prog)]++;
            {  // (its levels 1.. against the asset's)
                const formats::Texture& at = g_level.tex[m->first][static_cast<size_t>(m->second)];
                auto csm1 = [](uint32_t c) { return ((c & 0x08) != 0) != ((c & 0x10) != 0) ? c ^ 0x18u : c; };
                for (int l = 0; l < p.mip_n && l < 3; ++l) {
                    if (p.mip_tex[l] == nullptr || static_cast<size_t>(l + 1) >= at.mips.size()) continue;
                    std::vector<uint32_t> lv;
                    for (uint8_t b : at.mips[static_cast<size_t>(l + 1)]) lv.push_back(at.palette[csm1(b)]);
                    ++g_tc.lv_checked[l];
                    if (lv == p.mip_tex[l]->px) ++g_tc.lv_same[l];
                }
            }
            static int shown = 0;
            if (shown++ < 16) {
                size_t nd = 0;
                for (size_t q = 0; q < std::min(a.size(), p.tex->px.size()); ++q) nd += a[q] != p.tex->px[q] ? 1 : 0;
                std::fprintf(stderr, "[mrpw texcheck] frame %llu draw %zu (%s %03x): TEX0 %016llx: the replica's %dx%d picture is not level texture %d/%d's (%zu of %zu texels differ)%s",
                             static_cast<unsigned long long>(S.serial), i, program_name(real[i].prog), real[i].start, static_cast<unsigned long long>(p.st.tex0), p.tex->w,
                             p.tex->h, m->first, m->second, nd, a.size(), other_t >= 0 ? "; it is level texture " : "\n");
                if (other_t >= 0) std::fprintf(stderr, "%d/%d's\n", other_t, other_i);
            }
        }
    }
}

bool mrp_world_install() {
    mrp::g_pass_observer = [](int pass, uint32_t first, uint32_t end) { scene_note_pass(pass, first, end); };
    mrp::g_frame_observer = [] { scene_frame_drawn(); };
    if (const char* e = std::getenv("RAC3_MRPW_FOG")) g_mrp_world_fog = std::atoi(e);
    if (const char* e = std::getenv("RAC3_MRPW_PROJ")) g_mrp_world_projection = std::atoi(e) != 0 ? 1 : 0;
    return scene_install();
}

void mrp_world_report() {
    scene_report();
    lighting_report();
    particles_report();
    if (g_st.mat_batches != 0) std::fprintf(stderr, "[materials] %llu batches drawn with a material or a glow\n", static_cast<unsigned long long>(g_st.mat_batches));
    if (g_st.px_subs != 0) std::fprintf(stderr, "[lighting] %llu draws of mobys lit per pixel\n", static_cast<unsigned long long>(g_st.px_subs));
    if (g_cst.frames != 0)
        std::fprintf(stderr, "[lighting] shadow pass: %llu frames, %llu caster batches drawn (%llu draw calls), %llu not casting (no Z written / tested)\n",
                     static_cast<unsigned long long>(g_cst.frames), static_cast<unsigned long long>(g_cst.batches), static_cast<unsigned long long>(g_cst.draws),
                     static_cast<unsigned long long>(g_cst.skipped));
    if (g_cst.frames != 0)
        std::fprintf(stderr, "[lighting] casters (M34): %llu draws depth only, %llu with the fragment program; kept vertices: %llu frames, %llu subranges kept, %llu replayed, "
                     "%llu in full after the first pass; the world's lit subranges (shrub, tie, moby): %llu from the kept vertices, %llu in full\n",
                     static_cast<unsigned long long>(g_cst.depth_draws), static_cast<unsigned long long>(g_cst.fs_draws), static_cast<unsigned long long>(g_cst.keep_frames),
                     static_cast<unsigned long long>(g_cst.stored), static_cast<unsigned long long>(g_cst.replayed), static_cast<unsigned long long>(g_cst.full_later),
                     static_cast<unsigned long long>(g_cst.world_repl), static_cast<unsigned long long>(g_cst.world_full));
    if (g_cst.frames != 0)
        std::fprintf(stderr, "[lighting] casters (M41, RAC3_PERF_MERGE_DRAWS=%d): %llu later passes' shrub / tie subranges drawn as one draw (%llu runs)\n", perf_merge_draws(),
                     static_cast<unsigned long long>(g_cst.merged), static_cast<unsigned long long>(g_cst.merged_runs));
    if (g_cst.frames != 0 && vk::is_active()) {
        std::fprintf(stderr,
                     "[perf] caster opt (M51, RAC3_PERF_CASTER_OPT=%d): %llu passes (%llu casc, %llu cube), %llu plans; solid %llu chunks (%llu runs), "
                     "alpha %llu groups / %llu chunks (%llu runs), tfrag %llu/%llu, other %llu\n",
                     caster_opt_mode(), static_cast<unsigned long long>(g_copt_st.passes),
                     static_cast<unsigned long long>(g_copt_st.casc_passes), static_cast<unsigned long long>(g_copt_st.cube_passes),
                     static_cast<unsigned long long>(g_copt_st.plans),
                     static_cast<unsigned long long>(g_copt_st.solid_chunks), static_cast<unsigned long long>(g_copt_st.solid_runs),
                     static_cast<unsigned long long>(g_copt_st.alpha_groups), static_cast<unsigned long long>(g_copt_st.alpha_chunks),
                     static_cast<unsigned long long>(g_copt_st.alpha_runs),
                     static_cast<unsigned long long>(g_copt_st.tfrag_solid_ranges), static_cast<unsigned long long>(g_copt_st.tfrag_alpha_ranges),
                     static_cast<unsigned long long>(g_copt_st.other_ranges));
        if (caster_opt_mode() == 2) {
            auto pct = [](const uint64_t a[2]) -> double { return a[1] != 0 ? 100.0 * (1.0 - static_cast<double>(a[0]) / static_cast<double>(a[1])) : 0.0; };
            std::fprintf(stderr,
                         "[perf] caster cull diag (M51): casc solid %llu/%llu (%.1f%% culled), alpha %llu/%llu (%.1f%% culled); "
                         "cube solid %llu/%llu (%.1f%% culled), alpha %llu/%llu (%.1f%% culled)\n",
                         static_cast<unsigned long long>(g_copt_st.diag_casc_solid[0]), static_cast<unsigned long long>(g_copt_st.diag_casc_solid[1]), pct(g_copt_st.diag_casc_solid),
                         static_cast<unsigned long long>(g_copt_st.diag_casc_alpha[0]), static_cast<unsigned long long>(g_copt_st.diag_casc_alpha[1]), pct(g_copt_st.diag_casc_alpha),
                         static_cast<unsigned long long>(g_copt_st.diag_cube_solid[0]), static_cast<unsigned long long>(g_copt_st.diag_cube_solid[1]), pct(g_copt_st.diag_cube_solid),
                         static_cast<unsigned long long>(g_copt_st.diag_cube_alpha[0]), static_cast<unsigned long long>(g_copt_st.diag_cube_alpha[1]), pct(g_copt_st.diag_cube_alpha));
        }
    }
    if (g_tc.prims != 0) {
        std::fprintf(stderr, "[mrpw texcheck] %llu world triangles textured: %llu (draw, TEX0, picture), the level texture the scene names: %llu the same, %llu "
                             "not (%llu of them another level texture's picture; tfrag A %llu, tie A %llu, tie B %llu, shrub A %llu), %llu with no level texture named\n",
                     static_cast<unsigned long long>(g_tc.prims), static_cast<unsigned long long>(g_tc.tex0s), static_cast<unsigned long long>(g_tc.same),
                     static_cast<unsigned long long>(g_tc.differ), static_cast<unsigned long long>(g_tc.stale), static_cast<unsigned long long>(g_tc.by_prog[0]),
                     static_cast<unsigned long long>(g_tc.by_prog[2]), static_cast<unsigned long long>(g_tc.by_prog[3]), static_cast<unsigned long long>(g_tc.by_prog[4]),
                     static_cast<unsigned long long>(g_tc.unknown));
        std::fprintf(stderr, "[mrpw texcheck] mobys: %llu (draw, TEX0, picture) the level texture named, %llu not (%llu of them at TBP 0); %llu named the GS's picture (not compared)\n",
                     static_cast<unsigned long long>(g_tc.moby_same), static_cast<unsigned long long>(g_tc.moby_differ), static_cast<unsigned long long>(g_tc.moby_differ_tbp0),
                     static_cast<unsigned long long>(g_tc.moby_special));
        std::fprintf(stderr, "[mrpw texcheck] mobys' levels 1 / 2 / 3 (MIPTBP1's) the asset's: %llu of %llu (%llu past the asset's mips), %llu of %llu (%llu), %llu of %llu (%llu)\n",
                     static_cast<unsigned long long>(g_tc.moby_lv[0][1]), static_cast<unsigned long long>(g_tc.moby_lv[0][0]), static_cast<unsigned long long>(g_tc.moby_lv[0][2]),
                     static_cast<unsigned long long>(g_tc.moby_lv[1][1]), static_cast<unsigned long long>(g_tc.moby_lv[1][0]), static_cast<unsigned long long>(g_tc.moby_lv[1][2]),
                     static_cast<unsigned long long>(g_tc.moby_lv[2][1]), static_cast<unsigned long long>(g_tc.moby_lv[2][0]), static_cast<unsigned long long>(g_tc.moby_lv[2][2]));
        for (const auto& [named, act] : g_tc.pairs) {
            uint64_t tot = 0, own = 0;
            for (const auto& [x, n] : act) tot += n, own += x == named ? n : 0;
            if (own == tot) continue;
            std::fprintf(stderr, "[mrpw texcheck] named %d/%d: %llu of %llu the replica's picture too; else", named / 1000, named % 1000, static_cast<unsigned long long>(own),
                         static_cast<unsigned long long>(tot));
            for (const auto& [x, n] : act)
                if (x != named) std::fprintf(stderr, " %d/%d x%llu", x < 0 ? -1 : x / 1000, x < 0 ? -1 : x % 1000, static_cast<unsigned long long>(n));
            std::fprintf(stderr, "\n");
        }
        std::fprintf(stderr, "[mrpw texcheck] not the same: %llu of them the level texture's texels under another palette\n", static_cast<unsigned long long>(g_tc.palette_only));
        std::fprintf(stderr, "[mrpw texcheck] of them at TBP 0: %llu the same, %llu not; of those not, their levels 1 / 2 / 3 the asset's: %llu of %llu, %llu of %llu, %llu of %llu\n",
                     static_cast<unsigned long long>(g_tc.same_tbp0), static_cast<unsigned long long>(g_tc.differ_tbp0), static_cast<unsigned long long>(g_tc.lv_same[0]),
                     static_cast<unsigned long long>(g_tc.lv_checked[0]), static_cast<unsigned long long>(g_tc.lv_same[1]), static_cast<unsigned long long>(g_tc.lv_checked[1]),
                     static_cast<unsigned long long>(g_tc.lv_same[2]), static_cast<unsigned long long>(g_tc.lv_checked[2]));
    }
    if (g_st.frames == 0) return;
    const double n = static_cast<double>(g_st.frames);
    std::fprintf(stderr, "[mrpw] drawn: %llu frames, %llu world places (%llu not drawn), a frame %.1f batches, %.1f runs, %.1f draw calls, %.0f triangles; %llu batches with "
                         "their texture not known; AFAIL two passes %llu; %.2f ms a frame preparing, %.2f drawing (CPU)\n",
                 static_cast<unsigned long long>(g_st.frames), static_cast<unsigned long long>(g_st.marks), static_cast<unsigned long long>(g_st.marks_missed),
                 static_cast<double>(g_st.batches) / n, static_cast<double>(g_st.segs) / n, static_cast<double>(g_st.draw_calls) / n, static_cast<double>(g_st.triangles) / n,
                 static_cast<unsigned long long>(g_st.tex_missing), static_cast<unsigned long long>(g_st.splits), g_st.ms_prep / n, g_st.ms_draw / n);
    std::fprintf(stderr, "[perf] the world's lit passes from the kept vertices (M41, RAC3_PERF_MERGE_DRAWS=%d): %.1f subranges a frame drawn as one draw, %.1f runs in them\n",
                 perf_merge_draws(), static_cast<double>(g_st.merged_subs) / n, static_cast<double>(g_st.merged_runs) / n);
    std::fprintf(stderr, "[perf] Original's world from its kept vertices (M42, RAC3_PERF_ORIG_REPLAY=%d): %llu frames' store passes (%.1f draws, %.1f runs a frame); "
                         "the unlit world's shrub / tie / moby subranges: %llu from the kept vertices, %llu in full; %.1f subranges a frame drawn as one draw, %.1f runs in them\n",
                 perf_orig_replay(), static_cast<unsigned long long>(g_st.ostore_frames), g_st.ostore_frames != 0 ? static_cast<double>(g_st.ostore_draws) / static_cast<double>(g_st.ostore_frames) : 0.0,
                 g_st.ostore_frames != 0 ? static_cast<double>(g_st.ostore_runs) / static_cast<double>(g_st.ostore_frames) : 0.0, static_cast<unsigned long long>(g_st.orepl_subs),
                 static_cast<unsigned long long>(g_st.ofull_subs), static_cast<double>(g_st.omerged_subs) / n, static_cast<double>(g_st.omerged_runs) / n);
    std::fprintf(stderr, "[perf] lit world kept after casters (M47, RAC3_PERF_LIT_STORE=%d): %llu frames, %llu draws (%.1f/frame), %llu runs (%.1f/frame)\n",
                 perf_lit_store(), static_cast<unsigned long long>(g_cst.lit_store_frames), static_cast<unsigned long long>(g_cst.lit_store_draws),
                 g_cst.lit_store_frames != 0 ? static_cast<double>(g_cst.lit_store_draws) / static_cast<double>(g_cst.lit_store_frames) : 0.0,
                 static_cast<unsigned long long>(g_cst.lit_store_runs),
                 g_cst.lit_store_frames != 0 ? static_cast<double>(g_cst.lit_store_runs) / static_cast<double>(g_cst.lit_store_frames) : 0.0);
    if (keep_cs_mode() == 2)
        std::fprintf(stderr, "[perf] keep compute (M49, RAC3_PERF_KEEP_CS=2): %llu frames, %llu verts checked, %llu differ\n",
                     static_cast<unsigned long long>(g_st.keep_cs_chk_frames),
                     static_cast<unsigned long long>(g_st.keep_cs_chk_verts),
                     static_cast<unsigned long long>(g_st.keep_cs_chk_bad));
    else
        std::fprintf(stderr, "[perf] keep compute (M49, RAC3_PERF_KEEP_CS=%d): %llu frames, %llu runs (%llu dispatches)\n",
                     keep_cs_mode(), static_cast<unsigned long long>(g_st.keep_cs_frames),
                     static_cast<unsigned long long>(g_st.keep_cs_runs),
                     static_cast<unsigned long long>(g_st.keep_cs_dispatches));
    if (vk::is_active()) {
        uint64_t vp_s = 0, vp_e = 0, sc_s = 0, sc_e = 0;
        vk::state_cache_stats(&vp_s, &vp_e, &sc_s, &sc_e);
        std::fprintf(stderr,
                     "[perf] vk state cache (M49, RAC3_PERF_VK_STATE_CACHE=%d): pipe %llu/%llu, set1 %llu/%llu, set2 %llu/%llu, dyn %llu/%llu, push %llu/%llu; vk vp %llu/%llu sc %llu/%llu\n",
                     vk::state_cache_enabled() ? 1 : 0,
                     static_cast<unsigned long long>(g_vk_sc.pipe_skip), static_cast<unsigned long long>(g_vk_sc.pipe_skip + g_vk_sc.pipe_emit),
                     static_cast<unsigned long long>(g_vk_sc.set1_skip), static_cast<unsigned long long>(g_vk_sc.set1_skip + g_vk_sc.set1_emit),
                     static_cast<unsigned long long>(g_vk_sc.set2_skip), static_cast<unsigned long long>(g_vk_sc.set2_skip + g_vk_sc.set2_emit),
                     static_cast<unsigned long long>(g_vk_sc.dyn_skip), static_cast<unsigned long long>(g_vk_sc.dyn_skip + g_vk_sc.dyn_emit),
                     static_cast<unsigned long long>(g_vk_sc.push_skip), static_cast<unsigned long long>(g_vk_sc.push_skip + g_vk_sc.push_emit),
                     static_cast<unsigned long long>(vp_s), static_cast<unsigned long long>(vp_s + vp_e),
                     static_cast<unsigned long long>(sc_s), static_cast<unsigned long long>(sc_s + sc_e));
    }
    std::fprintf(stderr, "[perf] the world's runs by their alpha test (RAC3_PERF_OPAQUE=%d): %llu with it off, %llu that cannot fail it, %llu that can; the first two "
                         "drawn with the early fragment tests%s\n",
                 perf_opaque(), static_cast<unsigned long long>(g_st.opq_runs[0]), static_cast<unsigned long long>(g_st.opq_runs[1]),
                 static_cast<unsigned long long>(g_st.opq_runs[2]), perf_opaque() == 0 ? " (off: none)" : "");
    std::fprintf(stderr, "[perf] opaque AFAIL splits skipped (M48, RAC3_PERF_OPAQUE_NOSPLIT=%d): %llu batches (%.1f/frame), %llu runs (%.1f/frame)\n",
                 perf_opaque_nosplit(), static_cast<unsigned long long>(g_st.opq_nosplit_batches),
                 static_cast<double>(g_st.opq_nosplit_batches) / n, static_cast<unsigned long long>(g_st.opq_nosplit_runs),
                 static_cast<double>(g_st.opq_nosplit_runs) / n);
    std::fprintf(stderr, "[perf] Original's effects (M59): %.1f Z passes a frame left out, none of whose pixels would pass; %.1f draws a frame without the pixels that change nothing (RAC3_PERF_FX_DROP=%d)\n",
                 static_cast<double>(gs::fx_counts().zpass) / n, static_cast<double>(gs::fx_counts().drop) / n, perf_fx_drop());
    std::fprintf(stderr, "[perf] opaque blend disabled (M48, RAC3_PERF_OPAQUE_NOBLEND=%d): %llu batches (%.1f/frame), %llu runs (%.1f/frame)\n",
                 perf_opaque_noblend(), static_cast<unsigned long long>(g_st.opq_noblend_batches),
                 static_cast<double>(g_st.opq_noblend_batches) / n, static_cast<unsigned long long>(g_st.opq_noblend_runs),
                 static_cast<double>(g_st.opq_noblend_runs) / n);
    if (perf_opaque() == 2)
        std::fprintf(stderr, "[perf] the check: %llu spans of those runs drawn again, %llu with pixels that fail the test (%llu pixels)\n",
                     static_cast<unsigned long long>(g_st.opq_chk_runs), static_cast<unsigned long long>(g_st.opq_chk_bad), static_cast<unsigned long long>(g_st.opq_chk_px));
    std::fprintf(stderr, "[perf] the instances' memo (RAC3_PERF_PKT_MEMO=%d): %llu tie / shrub instances, %llu took the instance before's run states; %llu checked "
                         "against the states made, %llu differ\n",
                 pkt_memo_mode(), static_cast<unsigned long long>(g_st.memo_gdraws), static_cast<unsigned long long>(g_st.memo_hits),
                 static_cast<unsigned long long>(g_st.memo_checked), static_cast<unsigned long long>(g_st.memo_bad));
    {
        auto u = [](const std::atomic<uint64_t>& v) { return static_cast<unsigned long long>(v.load()); };
        const PlanStats& q = g_plan_st;
        std::fprintf(stderr, "[perf] the places planned on the scene's workers (RAC3_PERF_PLAN_THREAD=%d): %llu planned, %llu drawn from their plan, %llu not (their "
                             "registers not the frame before's: %llu; none planned: %llu); %llu frames' commands taken from the workers\n",
                     plan_mode(), u(q.planned), u(q.used), u(q.other_regs) + u(q.none), u(q.other_regs), u(q.none), u(q.cmds_used));
        if (plan_mode() == 2)
            std::fprintf(stderr, "[perf] the plans' check: %llu places compared, %llu differ; %llu frames' commands compared, %llu differ\n", u(q.chk_places), u(q.chk_bad),
                         u(q.chk_cmds), u(q.chk_cmds_bad));
        if (q.chk_slots.load() != 0)
            std::fprintf(stderr, "[perf] scene tail's slots (M56, RAC3_PERF_SCENE_TAIL=2): %llu frames' workers' slots compared with assign_slots', %llu differ\n",
                         u(q.chk_slots), u(q.chk_slots_bad));
    }
    if (g_set_cache.hits + g_set_cache.misses != 0)
        std::fprintf(stderr, "[perf] the batches' sets (RAC3_PERF_SET_CACHE, Vulkan): %llu bound again, %llu made\n", static_cast<unsigned long long>(g_set_cache.hits),
                     static_cast<unsigned long long>(g_set_cache.misses));
    if (set_flat_mode() == 2)
        std::fprintf(stderr, "[set flat] at exit: %llu checked, %llu differ\n", static_cast<unsigned long long>(g_set_flat_chk[0]),
                     static_cast<unsigned long long>(g_set_flat_chk[1]));
    std::fprintf(stderr, "[mrpw] the mobys' textures the assets do not name: %llu batches drawn with the GS replica's picture (%llu of them mipmapped: level 0 "
                         "drawn), %llu pictures uploaded; %llu places with such pictures\n",
                 static_cast<unsigned long long>(g_st.gs_tex_batches), static_cast<unsigned long long>(g_st.gs_tex_mipmapped),
                 static_cast<unsigned long long>(g_st.gs_tex_uploads), static_cast<unsigned long long>(g_st.moby_marks));
    if (g_st.tv_frames != 0)
        std::fprintf(stderr, "[mrpw tfrag verify] %llu frames: %llu vertices, %llu differ; %llu triangles, %llu differ\n", static_cast<unsigned long long>(g_st.tv_frames),
                     static_cast<unsigned long long>(g_st.tv_verts), static_cast<unsigned long long>(g_st.tv_vbad), static_cast<unsigned long long>(g_st.tv_tris),
                     static_cast<unsigned long long>(g_st.tv_tbad));
}

}  // namespace rac3::mrpw
