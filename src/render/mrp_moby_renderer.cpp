// orig: (none) The MRP's moby renderer: see mrp_moby_renderer.h. rac1-native-game's src/game/render/mrp_moby_renderer.cpp, ported:
// its level loading (the classes, the armors, the textures) and its class conversion (here: each packet's kick program as the
// setup traced it, the words it reads, its prims' textures), its vertex shader (rac1's skin_packet + vu1_vertex: here the VU1 half,
// RAC3's moby program as the batch MRP models it). The drawing itself is the world renderer's (mrp_world_renderer.cpp: one GS
// replica order, one texture set), the walk the world scene's (mrp_world_scene.cpp).
#include <render/mrp_moby_renderer.h>

#include <formats/mrp_textures.h>
#include <formats/generated_pack.h>
#include <mrp/moby_assets.h>
#include <mrp/moby_trace.h>
#include <runtime/kernel/mods.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <climits>
#include <map>
#include <unordered_set>

namespace rac3::mrpm {

namespace {

std::mutex g_mu;
std::map<int, std::unique_ptr<MobyAssets>> g_assets;
std::map<int, const MobyAssets*> g_loaded;  // (moby_assets_ready: read under g_ready_mu, set once a level's are complete)
std::mutex g_ready_mu;

struct Stats {
    uint64_t lookups = 0, cached = 0, scanned = 0, scanned_all = 0, missed = 0, verify_failed = 0;
    uint64_t scans = 0, index_bad = 0;  // (M28c) the lookups that scanned the classes; (RAC3_PERF_MOBY_INDEX=2) the index's finds not the scan's
} g_st;
std::mutex g_st_mu;

// orig: (none) (M28c) the classes' packets scanned through their first-word index (1, the default), every packet (0, as before), or
// both, compared (2: the report counts the lookups whose packet differs - it must be 0)
int index_mode() {
    static const int m = std::getenv("RAC3_PERF_MOBY_INDEX") != nullptr ? std::atoi(std::getenv("RAC3_PERF_MOBY_INDEX")) : 1;
    return m;
}

// orig: (none) the files of a directory with an extension, sorted by their number (the armors' and the fourth header's names): loose,
// or the setup's pack's (formats/generated_pack.h)
std::vector<std::pair<int, std::filesystem::path>> numbered(const std::filesystem::path& d, const char* ext) { return generated::numbered(d, ext); }

}  // namespace

std::string moby_asset_dir() {
    const char* r = std::getenv("RAC3_MRPM_DIR");
    return r != nullptr ? r : "assets/generated/mrp/moby";
}

int32_t moby_prim_texture(const MobyClassAsset& c, const mrp::TexturePrim& t) {
    if (t.local_texture < 0) return kSpecialTexture;
    // (an armor's prims name its own file's textures; a level class's the class's remap of its local texture: the exporter's)
    const int32_t x = c.armor >= 0 ? t.local_texture : t.texture;
    // (none named, or one of the textures with no data in the level's: the global set the GS holds)
    if (x < 0 || c.tex_ok == nullptr || static_cast<size_t>(x) >= c.tex_ok->size() || (*c.tex_ok)[static_cast<size_t>(x)] == 0) return kSpecialTexture;
    return x;
}

uint32_t moby_prims_at(const mrp::Packet& p) {
    for (const mrp::Dep& d : p.deps)
        if (d.qw == 0x12d) return d.w[1] > 2 && d.w[1] < 0xd3 ? 0x12d + d.w[1] : 0;
    return 0;
}

bool moby_packet_matches(const mrp::Packet& p, const uint8_t* mem, uint32_t b) {
    const uint32_t pa = moby_prims_at(p);
    for (const mrp::Dep& d : p.deps) {
        const uint8_t* q = mem + (((b + d.qw) & 0x3ff) << 4);
        const bool ad = pa != 0 && d.qw >= pa;
        for (int l = 0; l < 4; ++l) {
            if (((d.mask >> l) & 1) == 0 || (ad && l < 2)) continue;
            uint32_t v;
            std::memcpy(&v, q + 4 * l, 4);
            if (v != d.w[static_cast<size_t>(l)]) return false;
        }
    }
    return true;
}

bool moby_packet_matches(const std::vector<std::pair<uint16_t, uint32_t>>& check, const uint8_t* mem, uint32_t b) {
    const uint32_t* m = reinterpret_cast<const uint32_t*>(mem);
    const uint32_t base = (b & 0x3ff) * 4;
    for (const auto& [at, v] : check)
        if (m[(base + at) & 0xfff] != v) return false;
    return true;
}

namespace {
// the packet's match list and its class
std::pair<const MobyClassAsset*, size_t> where(const MobyAssets& A, const mrp::Packet* p) {
    const MobyClassAsset* ca = A.classes[static_cast<size_t>(A.class_of.at(p))].get();
    return {ca, static_cast<size_t>(p - ca->c.packets.data())};
}
}  // namespace

const mrp::Packet* moby_find_packet(const MobyAssets& A, const uint8_t* mem, uint32_t b, int class_id, uint32_t ea) {
    auto bump = [](uint64_t Stats::*f) {
        std::lock_guard<std::mutex> lk(g_st_mu);
        ++(g_st.*f);
    };
    bump(&Stats::lookups);
    // (an id the assets have no class of: the fourth header's classes are named by their file, not by id - looked for in every class)
    const auto by = class_id >= 0 ? A.by_id.find(class_id) : A.by_id.end();
    const bool known = by != A.by_id.end();
    if (ea != 0) {
        std::lock_guard<std::mutex> lk(A.hit_mu);
        const auto it = A.hit.find(ea);
        if (it != A.hit.end() && moby_packet_matches(where(A, it->second).first->check[where(A, it->second).second], mem, b) &&
            (!known || A.classes[static_cast<size_t>(A.class_of.at(it->second))]->c.o_class == class_id)) {
            bump(&Stats::cached);
            return it->second;
        }
    }
    // (a miss remembered by the header's EE address and the words the buffer holds there: a packet the assets lack is not looked
    // for again while they are the same - a miss only leaves the draw to its program)
    uint64_t fp = 0x9e3779b97f4a7c15ull ^ static_cast<uint64_t>(class_id + 1);
    for (uint32_t q = 0x12d; q < 0x132; ++q)
        for (int l = 0; l < 4; ++l) {
            uint32_t v;
            std::memcpy(&v, mem + (((b + q) & 0x3ff) << 4) + 4 * l, 4);
            fp = (fp ^ v) * 0x100000001b3ull;
        }
    if (ea != 0) {
        std::lock_guard<std::mutex> lk(A.hit_mu);
        const auto it = A.miss.find(ea);
        if (it != A.miss.end() && it->second == fp) {
            bump(&Stats::missed);
            return nullptr;
        }
    }
    const mrp::Packet* found = nullptr;
    const int ix = index_mode();
    auto scan_all = [&](const MobyClassAsset& ca) -> const mrp::Packet* {
        for (size_t k = 0; k < ca.c.packets.size(); ++k)
            if (ca.c.packets[k].kicks_ok && moby_packet_matches(ca.check[k], mem, b)) return &ca.c.packets[k];
        return nullptr;
    };
    // (M28c) the candidates only: the packets whose first word the buffer has, in packet order (the same first packet found)
    auto scan_idx = [&](const MobyClassAsset& ca) -> const mrp::Packet* {
        thread_local std::vector<uint32_t> cand;
        cand.clear();
        const uint32_t* m = reinterpret_cast<const uint32_t*>(mem);
        const uint32_t base = (b & 0x3ff) * 4;
        int lists = 0;
        for (const uint16_t at : ca.first_ats) {
            const auto it = ca.first_idx.find(static_cast<uint64_t>(at) << 32 | m[(base + at) & 0xfff]);
            if (it == ca.first_idx.end()) continue;
            cand.insert(cand.end(), it->second.begin(), it->second.end());
            ++lists;
        }
        if (!ca.no_check.empty()) cand.insert(cand.end(), ca.no_check.begin(), ca.no_check.end()), ++lists;
        if (lists > 1) std::sort(cand.begin(), cand.end());
        for (const uint32_t k : cand)
            if (ca.c.packets[k].kicks_ok && moby_packet_matches(ca.check[k], mem, b)) return &ca.c.packets[k];
        return nullptr;
    };
    auto scan = [&](const MobyClassAsset& ca) {
        if (ix == 0) {
            found = scan_all(ca);
            return;
        }
        found = scan_idx(ca);
        if (ix == 2 && found != scan_all(ca)) bump(&Stats::index_bad);
    };
    bump(&Stats::scans);
    if (known) {
        for (int ci : by->second) {
            scan(*A.classes[static_cast<size_t>(ci)]);
            if (found != nullptr) break;
        }
        if (found != nullptr) bump(&Stats::scanned);
    } else {
        for (const auto& ca : A.classes) {
            scan(*ca);
            if (found != nullptr) break;
        }
        if (found != nullptr) bump(&Stats::scanned_all);
    }
    if (found == nullptr) {
        bump(&Stats::missed);
        if (ea != 0) {
            std::lock_guard<std::mutex> lk(A.hit_mu);
            A.miss[ea] = fp;
        }
        return nullptr;
    }
    if (ea != 0) {
        std::lock_guard<std::mutex> lk(A.hit_mu);
        A.hit[ea] = found;
    }
    return found;
}

const MobyAssets* moby_assets_ready(int level) {
    std::lock_guard<std::mutex> lk(g_ready_mu);
    const auto it = g_loaded.find(level);
    return it != g_loaded.end() ? it->second : nullptr;
}

const MobyAssets* moby_assets_for(int level) {
    std::lock_guard<std::mutex> lk(g_mu);
    auto& slot = g_assets[level];
    if (slot) return slot->ok ? slot.get() : nullptr;
    slot = std::make_unique<MobyAssets>();
    MobyAssets& A = *slot;
    A.level = level;
    namespace fs = std::filesystem;
    const auto t0 = std::chrono::steady_clock::now();
    const fs::path root = moby_asset_dir();
    // the texture tables: the level's moby textures, then the armors' files
    auto add_table = [&](int table, const fs::path& path) {
        A.textures.emplace_back(table, path.string());
        if (A.tex_ok.size() <= static_cast<size_t>(table)) A.tex_ok.resize(static_cast<size_t>(table) + 1);
        std::vector<formats::Texture> tx;
        std::string err;
        std::vector<uint8_t> bytes;  // (loose, or the setup's pack: formats/generated_pack.h)
        if (!generated::read(path, bytes) || !formats::read_textures(bytes.data(), bytes.size(), path.string(), tx, err)) return;
        auto& ok = A.tex_ok[static_cast<size_t>(table)];
        ok.assign(tx.size(), 0);
        for (size_t i = 0; i < tx.size(); ++i) {
            const formats::Texture& t = tx[i];
            ok[i] = t.width != 0 && t.height != 0 && !t.mips.empty() && t.mips[0].size() >= static_cast<size_t>(t.width) * t.height ? 1 : 0;
        }
    };
    add_table(kTableMoby, mods_file("textures", "mrp/moby/" + mrp::moby_level_dir(level) + "/textures.mrpt",  // (a mod's first)
                                    (root / mrp::moby_level_dir(level) / "textures.mrpt").string()));
    auto load_dir = [&](int dir_level, int table_of_file) {
        const fs::path d = root / mrp::moby_level_dir(dir_level);
        for (const auto& [num, path] : numbered(d, ".mrpm")) {
            auto ca = std::make_unique<MobyClassAsset>();
            if (!mrp::read_class(path.string(), ca->c)) continue;
            mrp::derive_images(ca->c);
            if (dir_level == mrp::kArmorDir) {
                ca->armor = num;
                ca->table = kTableArmor + num;
                add_table(ca->table, d / (std::to_string(num) + ".mrpt"));
            } else {
                ca->table = table_of_file;
            }
            A.classes.push_back(std::move(ca));
        }
    };
    load_dir(level, kTableMoby);
    load_dir(mrp::kArmorDir, -1);
    load_dir(mrp::kToc3Dir, kTableMoby);  // (the fourth header's: no texture remap, their prims' pictures the GS's)
    if (A.classes.empty()) {
        std::fprintf(stderr, "[mrpm] no MRP moby assets for level %d (%s/%s): run setup.sh\n", level, root.string().c_str(), mrp::moby_level_dir(level).c_str());
        return nullptr;
    }
    // drawable: every packet the moby program draws traced (the textures: the asset's where it names one with data, else the GS's)
    std::map<int, bool> id_ok;
    for (size_t ci = 0; ci < A.classes.size(); ++ci) {
        MobyClassAsset& ca = *A.classes[ci];
        if (ca.table >= 0 && static_cast<size_t>(ca.table) < A.tex_ok.size()) ca.tex_ok = &A.tex_ok[static_cast<size_t>(ca.table)];
        for (const mrp::Packet& p : ca.c.packets) {  // (the match lists: the words read, the header's first)
            const uint32_t pa = moby_prims_at(p);
            ca.prims_at.push_back(pa);
            auto& ck = ca.check.emplace_back();
            for (const mrp::Dep& d : p.deps)
                for (int l = 0; l < 4; ++l)
                    if (((d.mask >> l) & 1) != 0 && !(pa != 0 && d.qw >= pa && l < 2)) ck.emplace_back(static_cast<uint16_t>(4u * d.qw + static_cast<uint32_t>(l)), d.w[static_cast<size_t>(l)]);
        }
        {  // (M28c) the index: by the word most packets of the class compare with the most values among them (the packets that do not
           // compare it: candidates always)
            std::unordered_map<uint16_t, std::pair<uint32_t, std::unordered_set<uint32_t>>> by_at;
            for (const auto& ck : ca.check)
                for (const auto& [at, val] : ck) {
                    auto& e = by_at[at];
                    ++e.first;
                    e.second.insert(val);
                }
            const int64_t n = static_cast<int64_t>(ca.check.size());
            int64_t best_score = INT64_MIN;
            int best_at = -1;
            for (const auto& [at, e] : by_at) {
                const int64_t score = static_cast<int64_t>(e.second.size()) - (n - static_cast<int64_t>(e.first));
                if (score > best_score || (score == best_score && at < best_at)) best_score = score, best_at = at;
            }
            if (best_at >= 0) ca.first_ats.push_back(static_cast<uint16_t>(best_at));
            for (uint32_t k = 0; k < ca.check.size(); ++k) {
                bool has = false;
                for (const auto& [at, val] : ca.check[k])
                    if (static_cast<int>(at) == best_at) {
                        ca.first_idx[static_cast<uint64_t>(at) << 32 | val].push_back(k);
                        has = true;
                        break;
                    }
                if (!has) ca.no_check.push_back(k);
            }
        }
        ca.drawable = ca.table >= 0;
        if (!ca.drawable) ca.why = "no texture table";
        for (const mrp::Packet& p : ca.c.packets) {
            A.class_of[&p] = static_cast<int>(ci);
            if (!ca.drawable) continue;
            if (p.lod == 2) continue;  // (the metal packets: none drawn by the moby program on level 1's routes; looked for anyway)
            if (!p.kicks_ok) {
                ca.drawable = false;
                ca.why = "a packet not traced: " + p.kicks_note;
                continue;
            }
            for (const mrp::TexturePrim& t : p.textures)
                if (moby_prim_texture(ca, t) == kSpecialTexture) ++A.special_prims;  // (their pictures the GS's: mrp_world_renderer.cpp)
        }
        A.by_id[ca.c.o_class].push_back(static_cast<int>(ci));
        auto [it, fresh] = id_ok.insert({ca.c.o_class, ca.drawable});
        if (!fresh) it->second = it->second && ca.drawable;
    }
    // (the armors: class 0 drawable when every armor is; the hero wears one of them)
    for (const auto& [id, ok] : id_ok)
        if (ok) A.drawable_ids.insert(id);
    A.ok = true;
    A.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    size_t packets = 0, nd = 0;
    for (const auto& ca : A.classes) {
        packets += ca->c.packets.size();
        nd += ca->drawable ? 0 : 1;
    }
    std::fprintf(stderr, "[mrpm] level %d's moby assets: %zu classes (%zu ids drawable of %zu), %zu packets, %zu texture tables (%zu prims' textures the GS's) in %.0f ms\n",
                 level, A.classes.size(), A.drawable_ids.size(), id_ok.size(), packets, A.textures.size(), A.special_prims, A.ms);
    if (std::getenv("RAC3_MRPW_DEBUG") != nullptr)
        for (const auto& ca : A.classes)
            if (!ca->drawable) std::fprintf(stderr, "[mrpm] class %d%s not drawable: %s\n", ca->c.o_class, ca->armor >= 0 ? " (an armor)" : "", ca->why.c_str());
    {
        std::lock_guard<std::mutex> lk2(g_ready_mu);
        g_loaded[level] = &A;
    }
    return &A;
}

// The moby draw's vertex (moby_draw_mrp.cpp's kVsMain, on the world renderer's descriptors and emit): the record at uRec (the rows R0
// R1 R2 T, the offset, the numerator, F, F with ADC, the Q found, the colours' word offset; the slots' ITOF0'd positions, colours), the
// template's kicked vertices at uKv (2 words each) and ITOF12'd UVs at uUv (3 words a slot)
const char* const kMobyVsMain = R"(
uint vu_addr(uint a, uint b) { return vu_res(vu_add(vu_cop(a), vu_cop(b))); }
void mxform(uint s, uint ord, out uint P[4]) {
    int a = uRec + 24 + int(s - 1u) * 3;
    uint x = rw[a], y = rw[a + 1], z = rw[a + 2];
    for (int l = 0; l < 4; ++l) {
        uint acc = vu_mulr(rw[uRec + 12 + l], 0x3f800000u);
        if (ord == 0u) {
            acc = vu_madd(acc, rw[uRec + l], x);
            acc = vu_madd(acc, rw[uRec + 4 + l], y);
            P[l] = vu_madd(acc, rw[uRec + 8 + l], z);
        } else {
            acc = vu_madd(acc, rw[uRec + 8 + l], z);
            acc = vu_madd(acc, rw[uRec + 4 + l], y);
            P[l] = vu_madd(acc, rw[uRec + l], x);
        }
    }
}
uint mqof(uint s, uint ord) {
    if (s == 0u) return rw[uRec + 22];
    uint P[4];
    mxform(s, ord, P);
    return floatBitsToUint(vu_div(rw[uRec + 19], P[3]));
}
#ifdef MRP_PX
// (Per-Pixel Lighting) slot s's normal (mrp_moby_normals.h: after the colours) into the world: by the rows as its position (P3 the
// position's w), then as sh_vertex takes the screen point back to the view; 0: none
void px_normal(uint s, uint P3) {
    int col = int(rw[uRec + 23]), ns = (col - 24) / 3;
    vec3 n = vec3((ivec3(int(rw[uRec + col + ns + int(s - 1u)])) << ivec3(22, 12, 2)) >> 22) / 511.0;
    vec3 v = vec3(0.0);
    for (int a = 0; a < 3; ++a) v += n[a] * vec3(uintBitsToFloat(rw[uRec + 4 * a]), uintBitsToFloat(rw[uRec + 4 * a + 1]), uintBitsToFloat(rw[uRec + 4 * a + 3]));
    v.xy *= uintBitsToFloat(rw[uRec + 19]) / uShScr.zw;
    vec3 w = uShRot * (uintBitsToFloat(P3) < 0.0 ? -v : v);
    w = dot(w, w) > 0.0 ? normalize(w) : vec3(0.0);
    vShNormalG = w;
    vShNormalP = w * vShW.w;
}
#endif
void main() {
    load_desc();
    uint kv = tw[gl_VertexID];
    uint d0 = tw[uKv + int(kv) * 2], d1 = tw[uKv + int(kv) * 2 + 1];
    uint pos = d0 & 0x7fu, pord = (d0 >> 7) & 1u, qs = (d0 >> 8) & 0x7fu, qord = (d0 >> 15) & 1u, uv = (d0 >> 24) & 0xffu;
    uint P[4];
    mxform(pos, pord, P);
    uint q = (qs == pos && qord == pord) ? floatBitsToUint(vu_div(rw[uRec + 19], P[3])) : mqof(qs, qord);
    uint X = vu_ftoi4(vu_addr(vu_mulr(P[0], q), rw[uRec + 16]));
    uint Y = vu_ftoi4(vu_addr(vu_mulr(P[1], q), rw[uRec + 17]));
    uint Z = vu_ftoi4(vu_addr(vu_mulr(P[2], q), rw[uRec + 18]));
    gW = abs(uintBitsToFloat(P[3]));  // (projection 0's w, render_view.h)
    uint f = (d1 & (1u << 17)) != 0u ? rw[uRec + 21] : rw[uRec + 20];
    uint q1 = mqof(d1 & 0x7fu, (d1 >> 7) & 1u);
    bool two = (d1 & (1u << 16)) != 0u;
    uint q2 = two ? mqof((d1 >> 8) & 0x7fu, (d1 >> 15) & 1u) : 0u;
    int u = uUv + int(uv - 1u) * 3;
    uint s = vu_mulr(tw[u], q1), t = vu_mulr(tw[u + 1], q1), h = vu_mulr(tw[u + 2], q1);
    if (two) {
        s = vu_mulr(s, q2);
        t = vu_mulr(t, q2);
        h = vu_mulr(h, q2);
    }
    int c0 = uFirst + (gl_VertexID - uFirst) / 3 * 3;  // (the triangle's first corner)
    uint cs = uFlat != 0 ? (tw[uKv + int(tw[c0 + 2]) * 2] >> 16) & 0xffu : (d0 >> 16) & 0xffu;
    uint c = rw[uRec + int(rw[uRec + 23]) + int(cs - 1u)];
    emit(X, Y, (Z >> 4) & 0xffffffu, (f >> 4) & 0xffu, c, uintBitsToFloat(s), uintBitsToFloat(t), uintBitsToFloat(h));
#ifdef MRP_PX
    px_normal(pos, P[3]);
#endif
#ifdef MRP_LIT
    // (M12, a caster: Shadow Distance - the moby's origin's view depth, its rows' T.w, past it no shadow of the sun)
    if (uShPass == 1 && uShMobyDist > 0.0 && abs(uintBitsToFloat(rw[uRec + 15])) > uShMobyDist) gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
#endif
#ifdef MRP_CAST
    sh_store(0u, rw[uRec + int(rw[uRec + 23]) + int(((d0 >> 16) & 0xffu) - 1u)], rw[uRec + int(rw[uRec + 23]) + int(((tw[uKv + int(tw[c0 + 2]) * 2] >> 16) & 0xffu) - 1u)], s, t, h,
             X, Y, (Z >> 4) & 0xffffffu, (f >> 4) & 0xffu);  // (M34: kept for the frame's other caster passes and its world passes, mrp_world_renderer.cpp)
#endif
}
)";

void moby_assets_report() {
    std::lock_guard<std::mutex> lk(g_st_mu);
    if (g_st.lookups == 0) return;
    auto u = [](uint64_t v) { return static_cast<unsigned long long>(v); };
    std::fprintf(stderr, "[mrpm] packet lookups: %llu (%llu by the header's EE address, %llu in the scene's class, %llu in every class, %llu not found)\n", u(g_st.lookups),
                 u(g_st.cached), u(g_st.scanned), u(g_st.scanned_all), u(g_st.missed));
    std::fprintf(stderr, "[mrpm] packet scans: %llu of the lookups scanned the classes (RAC3_PERF_MOBY_INDEX=%d)%s\n", u(g_st.scans), index_mode(),
                 index_mode() == 2 ? (g_st.index_bad == 0 ? ", the index's finds all the scan's" : ", THE INDEX'S FINDS DIFFER") : "");
    if (index_mode() == 2) std::fprintf(stderr, "[mrpm] packet index check: %llu differ\n", u(g_st.index_bad));
}

}  // namespace rac3::mrpm
