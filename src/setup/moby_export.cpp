// rac3-mobyexport: each level's moby classes as rac1-native-game's moby asset (<class>.mrpm, src/formats/moby_mrp.h: its
// version 2, RAC3's vertex layout and kick records), and the hero's armors (its class 0's mesh and textures, from the disc's
// armor file: the TOC's fifth global header). Each packet's VIF list run at a buffer base 0 with the VIF (src/mrp/moby_assets.h),
// its vertex data decoded by the skinning's reference (src/mrp/moby_mrp.h skin_decode), its draw start 0x00e traced on the
// generated moby program by the code the batch MRP traces its templates with (src/mrp/moby_trace.h). Run by the setup after
// the code generation (it links the generated moby program) into assets/generated/mrp/moby/; the levels' moby textures are
// rac3-levelcore's (textures.mrpt). docs/formats/level-core.md "The mobys". Host tooling (openly invented, no original function).
//
//   rac3-mobyexport <iso> <out_dir> [level ...] [--dump]   (default: every level and the armors)
#include <formats/level_container.h>
#include <formats/level_core.h>
#include <formats/moby_mrp.h>
#include <formats/mrp_textures.h>
#include <game/vu/vu_programs.h>
#include <mrp/moby_assets.h>
#include <mrp/moby_mrp.h>
#include <mrp/moby_trace.h>
#include <runtime/vu/vu_interpreter.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace rac3;

namespace {

template <typename T> T rd(const uint8_t* b, size_t at) {
    T v{};
    std::memcpy(&v, b + at, sizeof(T));
    return v;
}

// The generated moby program as the game runs it (src/game/vu/vu_programs.cpp vu1_start: the fast port, 2,000,000
// instructions at most)
void moby_program(VUState& vu, uint32_t start, const std::function<void(uint32_t)>& kick) {
    vu.xgkick_hook = kick;
    VuMicroRun r;
    r.start(vu, nullptr, 2048, start, &vu1_moby_fast);
    r.limit_issue(2000000);
    while (r.pipe().issued < 2000000 && r.step()) {
    }
    r.finish();
    vu.xgkick_hook = nullptr;
}

void put(VUState& st, uint32_t qw, int lane, uint32_t v) { std::memcpy(&st.mem[((qw & 0x3ff) << 4) + 4 * static_cast<uint32_t>(lane)], &v, 4); }

// The VIF list's UNPACKs decoded (the UVs, the header and index list, the texture prims) and their addresses
bool decode_vif(mrp::Packet& p, std::string& err) {
    const std::vector<uint8_t>& v = p.vif;
    for (size_t i = 0; i + 4 <= v.size();) {
        const uint32_t code = rd<uint32_t>(v.data(), i), cmd = (code >> 24) & 0x7f;
        i += 4;
        if (cmd < 0x60) {
            if (cmd == 0x20 || cmd == 0x30 || cmd == 0x31) i += cmd == 0x20 ? 4 : 16;  // (STMASK, STROW, STCOL: not met)
            continue;
        }
        const uint32_t num = ((code >> 16) & 0xff) == 0 ? 256 : (code >> 16) & 0xff, vn = (cmd >> 2) & 3, vl = cmd & 3;
        const size_t bytes = (static_cast<size_t>(num) * (vn + 1) * (32u >> vl) / 8 + 3) & ~size_t{3};
        if (i + bytes > v.size()) {
            err = "an UNPACK past the VIF list";
            return false;
        }
        const uint16_t addr = static_cast<uint16_t>(code & 0x3ff);
        const uint8_t* d = v.data() + i;
        if (vn == 1 && vl == 1) {  // V2_16: the UVs
            p.vif_uv_addr = addr;
            for (uint32_t k = 0; k < num; ++k) p.uv.push_back({rd<int16_t>(d, 4 * k), rd<int16_t>(d, 4 * k + 2)});
        } else if (vn == 3 && vl == 2) {  // V4_8: the header and the index list
            p.vif_index_addr = addr;
            for (int k = 0; k < 4 && k < static_cast<int>(bytes); ++k) p.index_header[k] = static_cast<int8_t>(d[k]);
            for (size_t k = 4; k < 4u * num; ++k) p.indices.push_back(static_cast<int8_t>(d[k]));
        } else if (vn == 3 && vl == 0) {  // V4_32: the texture prims, four A+D qwords each
            p.vif_tex_addr = addr;
            p.vif_tex_off = static_cast<uint32_t>(i);
            for (uint32_t t = 0; t + 4 <= num; t += 4) {
                mrp::TexturePrim tp;
                for (uint32_t r = 0; r < 4; ++r) {
                    tp.file[r] = rd<uint64_t>(d, 16 * (t + r));
                    tp.reg[r] = d[16 * (t + r) + 8];
                    if (tp.reg[r] == 0x06) tp.local_texture = static_cast<int32_t>(static_cast<uint32_t>(tp.file[r]));
                }
                p.textures.push_back(tp);
            }
        } else {
            err = "an UNPACK of another kind";
            return false;
        }
        i += bytes;
    }
    return true;
}

// A packet: its VIF list decoded, its image, its skinning, its draw start traced
void work_packet(mrp::Packet& p, const std::array<uint8_t, 16>& remap, int& failed_traces) {
    std::string err;
    if (!decode_vif(p, err)) {
        p.kicks_note = err;
        ++failed_traces;
        return;
    }
    for (auto& t : p.textures)
        if (t.local_texture >= 0 && t.local_texture < 16 && remap[static_cast<size_t>(t.local_texture)] != 0xff) t.texture = remap[static_cast<size_t>(t.local_texture)];
    // the skinning's records (the same decoder the game's skinning replacement uses)
    mrpm::SkinPacket sk;
    p.skin_ok = !p.vdata.empty() && mrpm::skin_decode(p.vdata.data(), static_cast<uint32_t>(p.vdata.size() / 16), sk);
    if (p.skin_ok) {
        p.n_slots = sk.n_slots;
        p.tail = sk.tail;
        p.matrix_transfers = sk.matrix_transfers;
        p.duplicates = sk.duplicates;
        const uint32_t vto = rd<uint16_t>(p.vdata.data(), 12);
        for (size_t k = 0; k < sk.vertices.size(); ++k) {
            const mrpm::SkinVertex& s = sk.vertices[k];
            mrp::SkinVertex v;
            v.kind = static_cast<mrp::VertexKind>(s.kind);
            v.joint = s.joint;
            v.cache_index = s.cache_index;
            std::memcpy(v.src, s.src, 3);
            std::memcpy(v.weight, s.weight, 3);
            v.store = s.store;
            v.blend_store = s.blend_store;
            std::memcpy(v.normal, s.normal, 2);
            std::memcpy(v.pos, s.pos, sizeof v.pos);
            if (vto + 16 * (k + 1) <= p.vdata.size()) std::memcpy(v.raw, p.vdata.data() + vto + 16 * k, 16);
            p.vertices.push_back(v);
        }
    }
    // the draw start 0x00e at buffer base 0: the program set up (0x000), the pass's tags, the VIF list's words
    std::vector<uint8_t> written;
    p.image = mrp::moby_image(p, &written);
    auto st = std::make_unique<VUState>();
    st->vf[0].f[3] = 1.0f;
    moby_program(*st, 0x000, nullptr);
    for (int l = 0; l < 3; ++l) {
        put(*st, mrpm::kTagAd, l + 1, mrp::kMobyTagAd[l]);
        put(*st, mrpm::kTagV, l + 1, mrp::kMobyTagV[l]);
    }
    for (uint32_t q = 0; q < written.size(); ++q)
        if (written[q] != 0) std::memcpy(&st->mem[16 * q], &p.image[16 * q], 16);
    st->xtop = 0;
    mrpm::MobyTrace t;
    mrpm::moby_trace(*st, 0x00e, 0, &moby_program, t);
    mrpm::moby_trace_record(t, p);
    if (!p.kicks_ok) ++failed_traces;
    // (the words read, as the file's reader derives them: the same as the trace's)
    if (p.kicks_ok) {
        mrp::Packet q = p;
        for (auto& d : q.deps) d.w = {};
        if (!mrp::derive_deps(q) || [&] {
                for (size_t k = 0; k < q.deps.size(); ++k)
                    for (int l = 0; l < 4; ++l)
                        if (((p.deps[k].mask >> l) & 1) != 0 && q.deps[k].w[static_cast<size_t>(l)] != p.deps[k].w[static_cast<size_t>(l)]) return true;
                return false;
            }()) {
            p.kicks_ok = false;
            p.kicks_note = "the words read not those the image gives";
            ++failed_traces;
        }
    }
}

// A class's packets from its table at `table` of `b` (counts high / low / metal), the entries' offsets from `base`
// (past the metal ones, up to the header's +0x10 when it follows the table: more packets, `extra`: level 1's class 7938 has 21,
// skinned and drawn as the others; lod 3 in the asset)
bool decode_packets(const std::vector<uint8_t>& b, size_t base, size_t table, const uint8_t counts[3], mrp::MobyClass& c, std::string& err, uint32_t extra = 0) {
    const uint32_t n = static_cast<uint32_t>(counts[0]) + counts[1] + counts[2] + extra;
    for (uint32_t k = 0; k < n; ++k) {
        const size_t e = base + table + 16 * static_cast<size_t>(k);
        if (e + 16 > b.size()) {
            err = "a packet table past the data";
            return false;
        }
        mrp::Packet p;
        const uint32_t c01 = static_cast<uint32_t>(counts[0]) + counts[1], c012 = c01 + counts[2];
        p.lod = static_cast<uint8_t>(k < counts[0] ? 0 : k < c01 ? 1 : k < c012 ? 2 : 3);
        p.index_in_lod = static_cast<uint8_t>(p.lod == 0 ? k : p.lod == 1 ? k - counts[0] : p.lod == 2 ? k - c01 : k - c012);
        std::memcpy(p.entry, b.data() + e, 16);
        const size_t vo = rd<uint32_t>(b.data(), e), vq = rd<uint16_t>(b.data(), e + 4), d = rd<uint32_t>(b.data(), e + 8), dq = b[e + 12];
        if (base + vo + 16 * vq > b.size() || base + d + 16 * dq > b.size() || vq == 0) {
            err = "a packet past the data";
            return false;
        }
        p.vif.assign(b.begin() + static_cast<long>(base + vo), b.begin() + static_cast<long>(base + vo + 16 * vq));
        p.vdata.assign(b.begin() + static_cast<long>(base + d), b.begin() + static_cast<long>(base + d + 16 * dq));
        c.packets.push_back(std::move(p));
    }
    return true;
}

struct Totals {
    size_t classes = 0, packets = 0, traced = 0, skinned = 0, bytes = 0, armors = 0, armor_textures = 0, others = 0, toc3 = 0;
    int failed = 0, failed_traces = 0, notes = 0;
};

void finish(mrp::MobyClass& c, const fs::path& file, Totals& tot, bool dump) {
    for (const auto& p : c.packets) {
        ++tot.packets;
        if (p.kicks_ok) ++tot.traced;
        else if (tot.notes++ < 20)
            std::fprintf(stderr, "%s class %d lod %u packet %u: %s\n", file.parent_path().filename().string().c_str(), c.o_class, p.lod, p.index_in_lod, p.kicks_note.c_str());
        if (p.skin_ok) ++tot.skinned;
        if (dump)
            std::printf("  class %d lod %u packet %u: %zu slots, %zu indices, %zu prims, %zu ops, %zu kicked vertices, %zu deps, skin %s (%zu vertices, %zu duplicates)%s%s\n",
                        c.o_class, p.lod, p.index_in_lod, p.uv.size(), p.indices.size(), p.textures.size(), p.ops.size(), p.verts.size(), p.deps.size(),
                        p.skin_ok ? "ok" : "NOT DECODED", p.vertices.size(), p.duplicates.size(), p.kicks_ok ? "" : " TRACE FAILED: ", p.kicks_ok ? "" : p.kicks_note.c_str());
    }
    if (!mrp::write_class(file.string(), c)) {
        std::fprintf(stderr, "cannot write %s\n", file.string().c_str());
        ++tot.failed;
        return;
    }
    std::error_code ec;
    tot.bytes += fs::file_size(file, ec);
    ++tot.classes;
}

// The hero's armors: the TOC's fifth global header (TOC + 0x1eb0 on NTSC: the headers' sizes before it), its (sector, count)
// pairs per armor its mesh (a 16-byte head: the high / low / metal counts, the packet table's offset) and its textures (a
// count, their offsets, PIF2 images: T8, 256 CT32 colours in CSM1's order, the mips); the later pairs another layout
int export_armors(const formats::Disc& disc, const fs::path& out, Totals& tot, bool dump) {
    const auto& toc = disc.toc();
    size_t off = 0;
    for (int h = 0; h < 4 && off + 8 <= toc.size(); ++h) off += rd<uint32_t>(toc.data(), off);
    if (off + 8 > toc.size()) return 1;
    const uint32_t size = rd<uint32_t>(toc.data(), off), base = rd<uint32_t>(toc.data(), off + 4);
    const fs::path dir = out / "moby" / mrp::moby_level_dir(mrp::kArmorDir);
    std::error_code ec;
    fs::create_directories(dir, ec);
    const uint32_t pairs = (size - 8) / 8;
    for (uint32_t k = 0; k + 1 < pairs; k += 2) {
        const uint32_t ms = rd<uint32_t>(toc.data(), off + 8 + 8 * k), mn = rd<uint32_t>(toc.data(), off + 12 + 8 * k);
        const uint32_t ts = rd<uint32_t>(toc.data(), off + 16 + 8 * k), tn = rd<uint32_t>(toc.data(), off + 20 + 8 * k);
        std::vector<uint8_t> mesh, tex;
        if (mn == 0 || tn == 0 || !disc.read(base + ms, static_cast<uint64_t>(mn) * formats::kSector, mesh) ||
            !disc.read(base + ts, static_cast<uint64_t>(tn) * formats::kSector, tex))
            continue;
        if (rd<uint32_t>(mesh.data(), 4) != 0x10 || rd<uint32_t>(tex.data(), 0) == 0 || rd<uint32_t>(tex.data(), 0) > 8) {
            ++tot.others;  // (another layout: not an armor's mesh and textures)
            continue;
        }
        mrp::MobyClass c;
        c.o_class = 0;
        c.armor = true;
        c.header.assign(mesh.begin(), mesh.begin() + 16);
        const uint8_t counts[3] = {mesh[0], mesh[1], mesh[2]};
        c.lod_count[0] = counts[0];
        c.lod_count[1] = counts[1];
        c.metal_count = counts[2];
        std::string err;
        if (!decode_packets(mesh, 0, 0x10, counts, c, err)) {
            std::fprintf(stderr, "armor %u: %s\n", k / 2, err.c_str());
            ++tot.failed;
            continue;
        }
        for (auto& p : c.packets) work_packet(p, c.texture_remap, tot.failed_traces);
        if (dump) std::printf("armor %u: %zu packets\n", k / 2, c.packets.size());
        finish(c, dir / (std::to_string(k / 2) + ".mrpm"), tot, dump);
        // its textures as MRPT
        std::vector<formats::Texture> texs;
        const uint32_t nt = rd<uint32_t>(tex.data(), 0);
        for (uint32_t t = 0; t < nt; ++t) {
            const size_t o = rd<uint32_t>(tex.data(), 4 + 4 * t);
            if (o + 0x420 > tex.size() || std::memcmp(tex.data() + o, "2FIP", 4) != 0) continue;
            formats::Texture x;
            x.index = t;
            x.width = rd<uint32_t>(tex.data(), o + 8);
            x.height = rd<uint32_t>(tex.data(), o + 12);
            const uint32_t mips = rd<uint32_t>(tex.data(), o + 0x1c);
            std::memcpy(x.palette.data(), tex.data() + o + 0x20, 1024);
            size_t at = o + 0x420;
            uint32_t w = x.width, h = x.height;
            for (uint32_t m = 0; m < std::max<uint32_t>(mips, 1) && w > 0 && h > 0 && at + static_cast<size_t>(w) * h <= tex.size(); ++m) {
                x.mips.emplace_back(tex.begin() + static_cast<long>(at), tex.begin() + static_cast<long>(at + static_cast<size_t>(w) * h));
                at += static_cast<size_t>(w) * h;
                w /= 2;
                h /= 2;
            }
            texs.push_back(std::move(x));
        }
        if (!formats::write_textures((dir / (std::to_string(k / 2) + ".mrpt")).string(), texs, err)) ++tot.failed;
        tot.armor_textures += texs.size();
        ++tot.armors;
    }
    return 0;
}

// The moby classes among the TOC's fourth global header's asset files (asset_lookup_by_id 0x3a1630, ids 4000..5999; level_load.md):
// a file whose head is a moby class's (its packet table's offset, its high / low / metal counts), as the game loads it (the
// meshes of the parts level 1 skins at 0x1f0c..: the asset at the header's word 694, sector base + 11649 on NTSC)
int export_toc3(const formats::Disc& disc, const fs::path& out, Totals& tot, bool dump) {
    const auto& toc = disc.toc();
    size_t off = 0;
    for (int h = 0; h < 3 && off + 8 <= toc.size(); ++h) off += rd<uint32_t>(toc.data(), off);
    if (off + 8 > toc.size()) return 1;
    const uint32_t size = rd<uint32_t>(toc.data(), off), base = rd<uint32_t>(toc.data(), off + 4);
    const fs::path dir = out / "moby" / mrp::moby_level_dir(mrp::kToc3Dir);
    std::error_code ec;
    fs::create_directories(dir, ec);
    for (uint32_t k = 0; 8 + 4 * k + 8 <= size; ++k) {
        const uint32_t s = rd<uint32_t>(toc.data(), off + 8 + 4 * k), n = rd<uint32_t>(toc.data(), off + 12 + 4 * k);
        if (s == 0 || n == 0 || n > 256) continue;
        std::vector<uint8_t> b;
        if (!disc.read(base + s, static_cast<uint64_t>(n) * formats::kSector, b) || b.size() < 0x100) continue;
        const uint32_t table = rd<uint32_t>(b.data(), 0);
        const uint8_t counts[3] = {b[4], b[5], b[6]};
        const uint32_t np = static_cast<uint32_t>(counts[0]) + counts[1] + counts[2];
        if (table < 0x48 || table > 0x400 || (table & 15) != 0 || np == 0 || table + 16 * np > b.size()) continue;
        bool plausible = true;  // (every entry's VIF list and vertex data in the file)
        for (uint32_t e = 0; e < np && plausible; ++e) {
            const size_t at = table + 16 * static_cast<size_t>(e);
            plausible = rd<uint32_t>(b.data(), at) + 16u * rd<uint16_t>(b.data(), at + 4) <= b.size() && rd<uint32_t>(b.data(), at + 8) + 16u * b[at + 12] <= b.size() &&
                        rd<uint16_t>(b.data(), at + 4) != 0;
        }
        if (!plausible) continue;
        mrp::MobyClass c;
        c.o_class = -1;
        c.header.assign(b.begin(), b.begin() + 0x48);
        c.lod_count[0] = counts[0];
        c.lod_count[1] = counts[1];
        c.metal_count = counts[2];
        std::memcpy(&c.scale, b.data() + 0x24, 4);
        std::memcpy(c.bsphere.data(), b.data() + 0x30, 16);
        c.texture_remap.fill(0xff);
        std::string err;
        if (!decode_packets(b, 0, table, counts, c, err)) continue;
        for (auto& p : c.packets) work_packet(p, c.texture_remap, tot.failed_traces);
        if (dump) std::printf("toc3 word %u (sector %u): %zu packets\n", k, base + s, c.packets.size());
        finish(c, dir / (std::to_string(k) + ".mrpm"), tot, dump);
        ++tot.toc3;
        ++k;  // (the pair's count)
    }
    return 0;
}

}  // namespace

#if defined(RAC_ANDROID_EXPORTERS)
extern "C" __attribute__((visibility("default"))) int rac_export_mobys(int argc, char** argv) {
#else
int main(int argc, char** argv) {
#endif
    if (argc < 3) {
        std::fprintf(stderr, "usage: rac3-mobyexport <iso> <out_dir> [level ...] [--dump]\n");
        return 2;
    }
    formats::Disc disc;
    std::string err;
    if (!disc.open(argv[1], err)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    std::vector<int> levels;
    bool dump = false;
    for (int i = 3; i < argc; ++i) {
        if (std::string(argv[i]) == "--dump") dump = true;
        else levels.push_back(std::atoi(argv[i]));
    }
    const bool all = levels.empty();
    if (all)
        for (int l = 1; l < formats::kLevelSlots; ++l)
            if (disc.level_entry(l).level_sector != 0) levels.push_back(l);
    const fs::path out = argv[2];
    Totals tot;
    size_t skipped = 0;
    for (int level : levels) {
        formats::LevelFiles f;
        formats::LevelCore core;
        if (!formats::read_level_files(disc, level, f, err) || !formats::read_level_core(f, core, err)) {
            std::fprintf(stderr, "level %d: %s\n", level, err.c_str());
            ++tot.failed;
            continue;
        }
        const fs::path dir = out / "moby" / mrp::moby_level_dir(level);
        std::error_code ec;
        fs::create_directories(dir, ec);
        for (const formats::ClassRecord& r : core.moby_classes) {
            if (r.offset == 0) continue;
            const uint8_t* h = core.data.data() + r.offset;
            if (r.offset + 0x48 > core.data.size()) continue;
            const uint32_t table = rd<uint32_t>(h, 0);
            if (table == 0) {
                ++skipped;  // (classes 0, 1, 2, 71, 4677, 4679 / 5952, 5953: their meshes from elsewhere, class 0's the armor file)
                continue;
            }
            mrp::MobyClass c;
            c.level = level;
            c.o_class = static_cast<int32_t>(r.id);
            c.texture_remap = r.textures;
            c.header.assign(h, h + 0x48);
            const uint8_t counts[3] = {h[4], h[5], h[6]};
            c.lod_count[0] = counts[0];
            c.lod_count[1] = counts[1];
            c.metal_count = counts[2];
            std::memcpy(&c.scale, h + 0x24, 4);
            std::memcpy(c.bsphere.data(), h + 0x30, 16);
            uint32_t extra = 0;  // (the entries between the counted ones and what +0x10 points at)
            {
                const uint32_t n3 = static_cast<uint32_t>(counts[0]) + counts[1] + counts[2], next = rd<uint32_t>(h, 0x10);
                if (next > table + 16 * n3 && next <= table + 16 * 256 && (next - table) % 16 == 0) extra = (next - table) / 16 - n3;
            }
            c.extra_count = static_cast<uint8_t>(extra);
            if (!decode_packets(core.data, r.offset, table, counts, c, err, extra)) {
                std::fprintf(stderr, "level %d class %u: %s\n", level, r.id, err.c_str());
                ++tot.failed;
                continue;
            }
            for (auto& p : c.packets) work_packet(p, c.texture_remap, tot.failed_traces);
            if (dump) std::printf("level %d class %u: %zu packets\n", level, r.id, c.packets.size());
            finish(c, dir / (std::to_string(r.id) + ".mrpm"), tot, dump);
        }
    }
    if (all && export_armors(disc, out, tot, dump) != 0) ++tot.failed;
    if (all && export_toc3(disc, out, tot, dump) != 0) ++tot.failed;
    std::printf("%zu levels' mobys exported to %s/moby (%.1f MB): %zu classes, %zu packets (%zu traced, %zu skinnings decoded); %zu armors (%zu textures; %zu "
                "pairs of another layout); %zu classes of the TOC's fourth header; %zu class records with no packet table (their meshes elsewhere: the hero's class 0 the armors)%s\n",
                levels.size(), argv[2], static_cast<double>(tot.bytes) / 1048576.0, tot.classes, tot.packets, tot.traced, tot.skinned, tot.armors, tot.armor_textures,
                tot.others, tot.toc3, skipped, tot.failed != 0 ? "; with errors" : "");
    return tot.failed == 0 ? 0 : 1;
}
