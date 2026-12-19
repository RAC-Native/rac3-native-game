// (testing) The world asset against what the game feeds its VU1 programs: see mrp_asset_check.h. Host code.
#include <mrp/mrp_asset_check.h>
#include <formats/generated_pack.h>
#include <game/level_map.h>

#include <mrp/moby_assets.h>
#include <mrp/moby_mrp.h>
#include <mrp/moby_trace.h>
#include <mrp/tie_trace.h>
#include <mrp/world_assets.h>
#include <runtime/kernel/ee_memory.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace rac3::mrpa {

namespace {

using mrpw::ShrubClass;
using mrpw::ShrubPacket;
using mrpw::TfragEntry;

constexpr uint32_t kLevelAddr = 0x1685e8;  // the LEVEL header's level (0x1685e0 + 8: memory_map.md)

uint64_t mix(uint64_t h, uint64_t v) {
    h ^= v;
    return h * 0x100000001b3ull;
}
const uint8_t* qw(const uint8_t* mem, uint32_t q) { return mem + ((q & 0x3ffu) << 4); }
uint64_t lo64(const uint8_t* p) {
    uint64_t v;
    std::memcpy(&v, p, 8);
    return v;
}
uint64_t hi64(const uint8_t* p) { return lo64(p + 8); }

struct ShrubRef {
    const ShrubClass* c = nullptr;
    size_t k = 0;
    std::vector<uint8_t> written;
};
struct TfragRef {
    const TfragEntry* t = nullptr;
    int lod = 0;
    std::vector<uint8_t> ad;  // per qword of the image: 1 a texture prim's A+D qword (its data the game's)
};

struct Level {
    int level = -1;
    bool loaded = false;
    std::unique_ptr<mrpw::World> w;
    std::unordered_map<uint64_t, std::vector<ShrubRef>> shrubs;  // by the packet's header and vertex arrays
    std::unordered_map<uint64_t, std::vector<TfragRef>> tfrags;  // by the image's first five qwords
    std::vector<TfragRef> tfrag_loose;                           // (images whose first five qwords are not all the lists')
    std::deque<mrpw::TieDraw> tie_views;                                    // each exported draw as each of its starts has it (tie_draw_as)
    std::unordered_map<uint64_t, std::vector<const mrpw::TieDraw*>> ties;  // its views by tie_key
    std::unordered_map<const mrpw::TieDraw*, std::pair<int32_t, const mrpw::TiePacket*>> tie_of;  // (its class, its packet)
    size_t packets = 0, images = 0, tie_draws = 0;
    // mobys (moby/level<N> and moby/armor)
    std::vector<mrp::MobyClass> mobys;
    std::unordered_map<uint64_t, std::vector<const mrp::Packet*>> moby_by_key;    // by moby_key
    std::unordered_map<uint64_t, std::vector<const mrp::Packet*>> moby_by_vdata;  // by the vertex data's hash
    std::unordered_map<const mrp::Packet*, const mrp::MobyClass*> moby_of;
    size_t moby_packets = 0;
};

struct Stats {
    // shrubs (per traced packet)
    uint64_t sh_checked = 0, sh_found = 0, sh_missing = 0, sh_image_differ = 0, sh_kick_differ = 0, sh_qwords = 0, sh_ad_data = 0;
    // tfrags (per draw)
    uint64_t sh_b = 0, tf_b = 0;  // (of which shrub B's set-ups, tfrag B's draws)
    uint64_t tf_draws = 0, tf_found = 0, tf_missing = 0, tf_differ = 0, tf_qwords = 0, tf_ad_data = 0, tf_view = 0, tf_other_lod = 0;
    std::map<uint32_t, uint64_t> ad_regs;  // the A+D data the game rewrote, by register
    std::set<std::pair<const void*, int>> tf_distinct;  // (entry, LOD) found
    std::set<const void*> sh_distinct;
    std::map<int, std::pair<size_t, size_t>> level_assets;  // level -> (packets, images) exported
    std::map<int, size_t> level_ties;                       // level -> tie draws exported
    // ties (per template traced at run time)
    uint64_t ti_checked = 0, ti_found = 0, ti_missing = 0, ti_differ = 0, ti_failed = 0, ti_qwords = 0, ti_list_dyn = 0, ti_ad_dyn = 0, ti_kv = 0;
    uint64_t ti_setup_other = 0, ti_past = 0, ti_list_ram = 0, ti_derived = 0;
    std::map<std::string, uint64_t> ti_why;  // (the first field a draw differs in)
    std::map<uint32_t, uint64_t> ti_ad_regs;
    std::map<std::pair<int32_t, int>, uint64_t> ti_dyn_by;  // (class, packet) -> draws with list words the game wrote anew
    std::set<const void*> ti_distinct;
    // mobys (per template traced at run time; per distinct skinning part)
    uint64_t mo_checked = 0, mo_failed = 0, mo_found = 0, mo_missing = 0, mo_differ = 0, mo_words = 0, mo_kv = 0, mo_ad = 0, mo_start_c = 0, mo_armor = 0, mo_toc3 = 0;
    std::map<std::string, uint64_t> mo_why;
    std::map<uint32_t, uint64_t> mo_ad_regs;
    std::set<const void*> mo_distinct;
    uint64_t mo_lod[4] = {};  // (high, low, metal, the packets past them)
    uint64_t sk_checked = 0, sk_found = 0, sk_missing = 0, sk_differ = 0, sk_vertices = 0, sk_armor = 0, sk_toc3 = 0;
    std::map<std::string, uint64_t> sk_why;
    std::set<const void*> sk_distinct;
    std::map<uint32_t, uint64_t> sk_missing_at;  // (by EE address >> 20)
    std::map<int, size_t> level_mobys;
    int notes = 0;
};

std::mutex g_mu;
int g_on = -1;
std::string g_dir;
Level g_lv;
Stats g_st;
bool g_reported = false;

void note(const std::string& s) {
    if (g_st.notes >= 40) return;
    ++g_st.notes;
    std::fprintf(stderr, "[mrp assets] %s\n", s.c_str());
}

uint64_t shrub_key(const int32_t header[4], const std::vector<std::array<int16_t, 4>>& pos, const std::vector<std::array<int16_t, 4>>& uv) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (int l = 0; l < 4; ++l) h = mix(h, static_cast<uint32_t>(header[l]));
    for (size_t k = 0; k < pos.size() && k < uv.size(); ++k)
        for (int l = 0; l < 4; ++l)
            h = mix(h, (static_cast<uint64_t>(static_cast<uint16_t>(pos[k][static_cast<size_t>(l)])) << 16) | static_cast<uint16_t>(uv[k][static_cast<size_t>(l)]));
    return h;
}
uint64_t five_key(const uint8_t* q0, uint32_t base, bool mem) {
    uint64_t h = 0x84222325cbf29ce4ull;
    for (uint32_t q = 0; q < 5; ++q) {
        const uint8_t* p = mem ? qw(q0, base + q) : q0 + 16 * q;
        h = mix(mix(h, lo64(p)), hi64(p));
    }
    return h;
}

// a tie draw's key: its start, registers, list (its qwords' w: where the program stores each vertex) and skeleton (the tags' and
// A+D's registers), none of what the game writes anew each frame
uint64_t tie_key(const mrpw::TieDraw& d) {
    uint64_t h = 0x9ce484222325cbf2ull;
    for (uint32_t r : d.regs) h = mix(h, r);
    h = mix(mix(h, d.l0), d.ext);
    for (uint32_t q = 0; q < 4 && q < d.ext && 16 * q + 16 <= d.list.size(); ++q) {  // (the first four: past the chain's, the qwords are the packets' before)
        uint32_t w;
        std::memcpy(&w, &d.list[16 * q + 12], 4);
        h = mix(h, w);
    }
    for (const auto& k : d.skel) h = mix(mix(h, k.off), k.w[2]);
    return h;
}

// an A+D qword of a texture prim (its register in lane 2: TEX1, CLAMP, TEX0, MIPTBP1), whose data the load and the frame write
bool prim_ad(const std::array<uint32_t, 4>& w) {
    const uint32_t r = w[2];
    return w[3] == 0 && (r == 0x06 || r == 0x08 || r == 0x14 || r == 0x34);
}
// the first qword of a moby packet's texture prims: the header's (buffer qword 0x12d) y, from the header (0: none)
uint32_t prims_at(const mrp::Packet& p) {
    for (const mrp::Dep& d : p.deps)
        if (d.qw == 0x12d) return d.w[1] > 2 && d.w[1] < 0xd3 ? 0x12d + d.w[1] : 0;
    return 0;
}
// a moby packet record's key: the words its program read but the texture prims' A+D data (lanes x y of the qwords from prims_at)
uint64_t moby_key(const mrp::Packet& p) {
    uint64_t h = 0x4222325cbf29ce48ull;
    const uint32_t pa = prims_at(p);
    for (const mrp::Dep& d : p.deps) {
        h = mix(mix(h, d.qw), d.mask);
        const bool ad = pa != 0 && d.qw >= pa;
        for (int l = 0; l < 4; ++l)
            if (((d.mask >> l) & 1) != 0 && !(ad && l < 2)) h = mix(h, d.w[static_cast<size_t>(l)]);
    }
    return h;
}
uint64_t bytes_key(const uint8_t* b, size_t n) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i + 8 <= n; i += 8) h = mix(h, lo64(b + i));
    return mix(h, n);
}

// the current level's asset (read when the game's level changes)
Level& level_now() {
    const uint8_t* ram = ee_get_ram_base();
    int32_t level = -1;
    if (ram != nullptr) std::memcpy(&level, ram + kLevelAddr, 4);
    if (g_lv.loaded && g_lv.level == level) return g_lv;
    g_lv = Level{};
    g_lv.level = level;
    g_lv.loaded = true;
    g_lv.w = std::make_unique<mrpw::World>();
    std::vector<uint8_t> bytes;  // (loose, or the setup's pack: formats/generated_pack.h)
    if (!generated::read(g_dir + "/" + mrpw::level_dir_name(level) + "/world.mrpw", bytes) || !mrpw::load_world(bytes, *g_lv.w)) {
        note("no world asset for level " + std::to_string(level) + " in " + g_dir);
        g_lv.w.reset();
        return g_lv;
    }
    for (const ShrubClass& c : g_lv.w->shrubs)
        for (size_t k = 0; k < c.packets.size(); ++k) {
            const ShrubPacket& p = c.packets[k];
            ShrubRef r;
            r.c = &c;
            r.k = k;
            r.written = mrpw::shrub_written(p);
            g_lv.shrubs[shrub_key(p.header, p.pos, p.uv)].push_back(std::move(r));
            ++g_lv.packets;
        }
    for (const TfragEntry& t : g_lv.w->tfrags)
        for (int l = 0; l < 3; ++l) {
            const auto& im = t.lods[static_cast<size_t>(l)];
            if (im.written.empty()) continue;
            TfragRef r;
            r.t = &t;
            r.lod = l;
            r.ad.assign(im.written.size(), 0);
            for (size_t q = 0; q < im.written.size(); ++q) {
                if (im.written[q] == 0) continue;
                const uint8_t* p = im.image.data() + 16 * q;
                for (const auto& tp : t.textures)
                    for (uint32_t a = 0; a < tp.n; ++a)
                        if (tp.ad[a][0] == lo64(p) && tp.ad[a][1] == hi64(p)) r.ad[q] = 1;
            }
            ++g_lv.images;
            bool five = im.written.size() >= 5;
            for (size_t q = 0; five && q < 5; ++q) five = im.written[q] != 0;
            if (five) g_lv.tfrags[five_key(im.image.data(), 0, false)].push_back(std::move(r));
            else g_lv.tfrag_loose.push_back(std::move(r));
        }
    for (const mrpw::TieClass& c : g_lv.w->ties)
        for (const mrpw::TiePacket& p : c.packets)
            for (const mrpw::TieDraw& d : p.draws) {
                if (!d.kick_ok) continue;
                for (uint32_t start : {0x000u, 0x002u}) {
                    if ((d.starts & (start == 0x002 ? 2 : 1)) == 0) continue;
                    g_lv.tie_views.push_back(mrpt::tie_draw_as(d, start));
                    const mrpw::TieDraw* v = &g_lv.tie_views.back();
                    g_lv.ties[tie_key(*v)].push_back(v);
                    g_lv.tie_of[v] = {c.o_class, &p};
                    ++g_lv.tie_draws;
                }
            }
    {  // the mobys: the level's classes and the hero's armors
        std::vector<mrp::MobyClass> a;
        const std::string mdir = g_dir.substr(0, g_dir.size() - 6) + "/moby";  // (g_dir: <dir>/world)
        mrp::load_mobys(mdir, level, g_lv.mobys);
        for (int extra : {mrp::kArmorDir, mrp::kToc3Dir}) {
            mrp::load_mobys(mdir, extra, a);
            for (auto& c : a) g_lv.mobys.push_back(std::move(c));
        }
        for (const mrp::MobyClass& c : g_lv.mobys)
            for (const mrp::Packet& p : c.packets) {
                g_lv.moby_of[&p] = &c;
                if (p.kicks_ok) g_lv.moby_by_key[moby_key(p)].push_back(&p);
                if (p.skin_ok) g_lv.moby_by_vdata[bytes_key(p.vdata.data(), p.vdata.size())].push_back(&p);
                ++g_lv.moby_packets;
            }
        g_st.level_mobys[level] = g_lv.moby_packets;
    }
    g_st.level_assets[level] = {g_lv.packets, g_lv.images};
    g_st.level_ties[level] = g_lv.tie_draws;
    std::fprintf(stderr, "[mrp assets] level %d: %zu shrub packets, %zu tie draws, %zu tfrag images, %zu moby packets (with the armors') exported (%s)\n", level,
                 g_lv.packets, g_lv.tie_draws, g_lv.images, g_lv.moby_packets, g_dir.c_str());
    return g_lv;
}

// An A+D qword as the game has it against the asset's: the same register (the upper half), its data counted apart.
void ad_data(const uint8_t* game, const uint8_t* asset, uint64_t& count) {
    if (lo64(game) != lo64(asset)) {
        ++count;
        ++g_st.ad_regs[static_cast<uint32_t>(hi64(asset) & 0xff)];
    }
}

bool same_ops(const ShrubPacket& a, const ShrubPacket& b, std::string& why) {
    if (a.ops.size() != b.ops.size() || a.verts.size() != b.verts.size()) {
        why = "another count of ops (" + std::to_string(a.ops.size()) + " / " + std::to_string(b.ops.size()) + ") or vertices";
        return false;
    }
    for (size_t i = 0; i < a.ops.size(); ++i) {
        const auto &x = a.ops[i], &y = b.ops[i];
        if (x.kind != y.kind || x.index != y.index || x.tag[0] != y.tag[0] || x.tag[1] != y.tag[1]) {
            char buf[160];
            std::snprintf(buf, sizeof buf, "op %zu: kind %d / %d index %u / %u tag %016llx %016llx / %016llx %016llx", i, static_cast<int>(x.kind), static_cast<int>(y.kind),
                          x.index, y.index, static_cast<unsigned long long>(x.tag[1]), static_cast<unsigned long long>(x.tag[0]), static_cast<unsigned long long>(y.tag[1]),
                          static_cast<unsigned long long>(y.tag[0]));
            why = buf;
            return false;
        }
    }
    for (size_t i = 0; i < a.verts.size(); ++i) {
        const auto &x = a.verts[i], &y = b.verts[i];
        if (x.pos != y.pos || x.q != y.q || x.uv != y.uv || x.colour != y.colour) {
            why = "kicked vertex " + std::to_string(i);
            return false;
        }
    }
    if (a.kick_ok != b.kick_ok) {
        why = "one trace failed";
        return false;
    }
    return true;
}


}  // namespace

// orig: (none)
bool asset_check_on() {
    if (g_on < 0) {
        const char* e = std::getenv("RAC3_MRP_ASSET_CHECK");
        g_on = e != nullptr && *e != '\0' && std::strcmp(e, "0") != 0 ? 1 : 0;
        g_dir = g_on != 0 && std::strcmp(e, "1") != 0 ? std::string(e) : std::string("assets/generated/mrp");
        g_dir += "/world";
        if (g_on != 0) std::fprintf(stderr, "[mrp assets] on: the world asset (%s) against the game's VU1 inputs\n", g_dir.c_str());
    }
    return g_on != 0;
}

// orig: (none)
void check_shrub(const uint8_t* mem, uint32_t base, uint32_t start, const ShrubPacket& traced) {
    if (!asset_check_on()) return;
    std::lock_guard<std::mutex> lock(g_mu);
    Level& lv = level_now();
    ++g_st.sh_checked;
    if (!lv.w) {
        ++g_st.sh_missing;
        return;
    }
    auto it = lv.shrubs.find(shrub_key(traced.header, traced.pos, traced.uv));
    char buf[256];
    if (it == lv.shrubs.end()) {
        ++g_st.sh_missing;
        std::snprintf(buf, sizeof buf, "level %d: a shrub packet (set-up %03x, base %03x, header %d %d %d %d) the export lacks", lv.level, start, base, traced.header[0],
                      traced.header[1], traced.header[2], traced.header[3]);
        note(buf);
        return;
    }
    // the candidates' images (the qwords their VIF lists write) against the VU1 memory; the first that matches
    const ShrubRef* hit = nullptr;
    std::string why;
    uint64_t best_ad = 0;
    for (const ShrubRef& r : it->second) {
        const ShrubPacket& p = r.c->packets[r.k];
        const uint32_t ad0 = 1 + static_cast<uint32_t>(p.header[1]), ad1 = ad0 + 4 * static_cast<uint32_t>(p.header[0]);
        bool same = true;
        uint64_t ad = 0;
        for (uint32_t q = 0; same && q < r.written.size(); ++q) {
            if (r.written[q] == 0) continue;
            const uint8_t *g = qw(mem, base + q), *a = p.image.data() + 16 * q;
            if (q >= ad0 && q < ad1) {
                same = hi64(g) == hi64(a);
                if (lo64(g) != lo64(a)) ++ad;
            } else
                same = std::memcmp(g, a, 16) == 0;
            if (!same) {
                std::snprintf(buf, sizeof buf, "qword %u", q);
                why = buf;
            }
        }
        if (same) {
            hit = &r;
            best_ad = ad;
            break;
        }
    }
    if (hit == nullptr) {
        ++g_st.sh_image_differ;
        std::snprintf(buf, sizeof buf, "level %d: a shrub packet's image (base %03x) differs from the export's (shrub %d packet %zu): %s", lv.level, base,
                      it->second[0].c->o_class, it->second[0].k, why.c_str());
        note(buf);
        return;
    }
    const ShrubPacket& p = hit->c->packets[hit->k];
    ++g_st.sh_found;
    g_st.sh_distinct.insert(&p);
    for (uint32_t q = 0; q < hit->written.size(); ++q) g_st.sh_qwords += hit->written[q];
    {
        const uint32_t ad0 = 1 + static_cast<uint32_t>(p.header[1]), ad1 = ad0 + 4 * static_cast<uint32_t>(p.header[0]);
        for (uint32_t q = ad0; q < ad1 && q < hit->written.size(); ++q) ad_data(qw(mem, base + q), p.image.data() + 16 * q, g_st.sh_ad_data);
    }
    (void)best_ad;
    if (!same_ops(traced, p, why)) {
        ++g_st.sh_kick_differ;
        std::snprintf(buf, sizeof buf, "level %d: shrub %d packet %zu: the run-time trace's kick program is not the export's: %s", lv.level, hit->c->o_class, hit->k,
                      why.c_str());
        note(buf);
    }
}

// orig: (none)
void check_shrub_b(const VUState& st, uint32_t start, VuNativeStep step_a) {
    if (!asset_check_on() || step_a == nullptr) return;
    static std::set<uint64_t> seen;  // (the packets traced: content and start; the sink thread only)
    const uint32_t base = (mrpw::kShrubBufferSum - static_cast<uint32_t>(st.vi[11])) & 0x3ff;
    ShrubPacket p;
    if (!mrpw::shrub_packet_at(st.mem.data(), base, p)) return;
    uint64_t key = mix(shrub_key(p.header, p.pos, p.uv), start);
    for (int32_t t = 0; t < p.header[1]; ++t) key = mix(mix(key, lo64(qw(st.mem.data(), base + 1 + static_cast<uint32_t>(t)))), hi64(qw(st.mem.data(), base + 1 + static_cast<uint32_t>(t))));
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (!seen.insert(key).second) return;
        ++g_st.sh_b;
    }
    mrpw::shrub_trace(st, start, base, step_a, p);
    check_shrub(st.mem.data(), base, start, p);
}

// orig: (none)
void check_tfrag(const uint8_t* mem, uint32_t base, uint32_t start, bool tfrag_b) {
    if (!asset_check_on()) return;
    const int lod = mrpw::tfrag_lod_of(tfrag_b, start);
    if (lod < 0) return;
    std::lock_guard<std::mutex> lock(g_mu);
    Level& lv = level_now();
    ++g_st.tf_draws;
    if (tfrag_b) ++g_st.tf_b;
    if (!lv.w) {
        ++g_st.tf_missing;
        return;
    }
    // the image's qwords against a candidate's: 0 the same, else the first that differs + 1
    auto cmp = [&](const TfragRef& r) -> uint32_t {
        const auto& im = r.t->lods[static_cast<size_t>(r.lod)];
        for (uint32_t q = 0; q < im.written.size(); ++q) {
            if (im.written[q] == 0 || (q >= 5 && q <= 8)) continue;
            const uint8_t *g = qw(mem, base + q), *a = im.image.data() + 16 * q;
            if (r.ad[q] != 0 ? hi64(g) != hi64(a) : std::memcmp(g, a, 16) != 0) return q + 1;
        }
        return 0;
    };
    const TfragRef* hit = nullptr;
    auto it = lv.tfrags.find(five_key(mem, base, true));
    uint32_t first_diff = 0;
    const TfragRef* near = nullptr;
    auto look = [&](const std::vector<TfragRef>& v) {
        for (const TfragRef& r : v) {
            if (hit != nullptr) return;
            const uint32_t d = cmp(r);
            if (d == 0 && r.lod == lod) hit = &r;
            else if (d == 0 && near == nullptr) near = &r;
            else if (d != 0 && first_diff == 0) first_diff = d;
        }
    };
    if (it != lv.tfrags.end()) look(it->second);
    if (hit == nullptr) look(lv.tfrag_loose);
    char buf[256];
    if (hit == nullptr && near != nullptr) {
        ++g_st.tf_other_lod;
        hit = near;
        std::snprintf(buf, sizeof buf, "level %d: a tfrag image (start %03x, LOD %d) is entry %u's LOD %d", lv.level, start, lod, hit->t->index, hit->lod);
        note(buf);
    }
    if (hit == nullptr) {
        uint32_t h[4];
        std::memcpy(h, qw(mem, base), 16);
        if (it != lv.tfrags.end()) {
            ++g_st.tf_differ;
            std::snprintf(buf, sizeof buf, "level %d: a tfrag image (start %03x base %03x) differs from the export's at qword %u (header %08x %08x %08x %08x)", lv.level, start,
                          base, first_diff - 1, h[0], h[1], h[2], h[3]);
        } else {
            ++g_st.tf_missing;
            std::snprintf(buf, sizeof buf, "level %d: a tfrag image (start %03x base %03x, header %08x %08x %08x %08x) the export lacks", lv.level, start, base, h[0], h[1], h[2],
                          h[3]);
        }
        note(buf);
        return;
    }
    ++g_st.tf_found;
    g_st.tf_distinct.insert({hit->t, hit->lod});
    const auto& im = hit->t->lods[static_cast<size_t>(hit->lod)];
    for (uint32_t q = 0; q < im.written.size(); ++q) {
        if (im.written[q] == 0) continue;
        ++g_st.tf_qwords;
        const uint8_t *g = qw(mem, base + q), *a = im.image.data() + 16 * q;
        if (q >= 5 && q <= 8) {
            if (std::memcmp(g, a, 16) != 0) ++g_st.tf_view;
        } else if (hit->ad[q] != 0)
            ad_data(g, a, g_st.tf_ad_data);
    }
}


// orig: (none) a run-time tie draw `g` against an exported one `e`: "" the same (the game's per-frame words counted into `dyn_list`
// / `dyn_ad`), else the first field that differs
std::string tie_diff(const mrpw::TieDraw& g, const mrpw::TieDraw& e, uint64_t& dyn_list, uint64_t& dyn_ad, std::map<uint32_t, uint64_t>& ad_regs, uint64_t* past = nullptr,
                     std::vector<uint32_t>* dyn_q = nullptr, bool derived = false) {
    dyn_list = dyn_ad = 0;
    if (past != nullptr) *past = 0;
    if (g.regs != e.regs || g.l0 != e.l0 || g.n != e.n || g.ext != e.ext) return "the registers or the list's place";
    if (g.list.size() != e.list.size() || g.wonly.size() != e.wonly.size()) return "the list's size";
    for (size_t k = 0; k < g.wonly.size(); ++k)  // (a template made of another has its list words from the draw as w-only)
        if (g.wonly[k] != e.wonly[k] && !(derived && g.wonly[k] == 1)) return "what the kicks read of the list";
    for (uint32_t q = 0; 16 * q < g.list.size(); ++q) {
        const uint8_t *a = &g.list[16 * q], *b = &e.list[16 * q];
        if (std::memcmp(a, b, 16) == 0) continue;
        if (q >= e.chain) {  // (past the chain's: the packets' before, the pipeline's last loads; none a kicked vertex's source)
            const uint32_t s = q + 1;
            for (const auto& v : e.verts)
                if (v.pos == s || v.q == s || v.q1 == s || v.uv == s || ((v.morph & 1) != 0 && v.pos == s + 1) || ((v.morph & 2) != 0 && v.q == s + 1) ||
                    ((v.morph & 4) != 0 && v.q1 == s + 1))
                    return "list qword " + std::to_string(q) + " (past the chain's, a kicked vertex's source)";
            if (past != nullptr) ++*past;
            continue;
        }
        if (std::memcmp(a + 12, b + 12, 4) != 0) return "list qword " + std::to_string(q) + "'s w";
        if (q + 1 < e.wonly.size() && e.wonly[q + 1] != 0) continue;  // (its x y z read by no kick: the identity has its w only)
        ++dyn_list;
        if (dyn_q != nullptr) dyn_q->push_back(q);
    }
    if (g.skel.size() != e.skel.size()) return "the skeleton's size";
    for (size_t k = 0; k < g.skel.size(); ++k) {
        const auto &a = g.skel[k], &b = e.skel[k];
        if (a.off != b.off || a.w[2] != b.w[2]) return "skeleton qword " + std::to_string(k);
        if (a.w[0] != b.w[0] || a.w[1] != b.w[1]) {
            // (an A+D's data: the register its third word names; a GIF tag's lower half is the program's)
            bool ad = false;
            for (const auto& o : e.ops)
                if (o.kind == mrpw::OpKind::Texture && (o.index & 0x3ffu) == b.off) ad = true;
            if (!ad || (b.w[2] & 0xff) == 0x00) return "skeleton qword " + std::to_string(k) + " (a tag or PRIM)";
            ++dyn_ad;
            ++ad_regs[b.w[2] & 0xff];
        }
    }
    if (g.cullq.size() != e.cullq.size()) return "the culling table's size";
    for (size_t k = 0; k < g.cullq.size(); ++k)
        for (int l = 0; l < 4; ++l) {
            if ((k == 0 && l != 0) || (k + 1 == g.cullq.size() && k != 0) || l == 1) continue;  // (the words the loop reads: tie_mrp.cpp same_words)
            if (((g.cullq[k][static_cast<size_t>(l)] ^ e.cullq[k][static_cast<size_t>(l)]) & 0xffff) != 0) return "culling qword " + std::to_string(k);
        }
    if (g.ops.size() != e.ops.size()) return "the kicks' op count";
    for (size_t i = 0; i < g.ops.size(); ++i) {
        const auto &a = g.ops[i], &b = e.ops[i];
        if (a.kind != b.kind || a.index != b.index) return "op " + std::to_string(i);
        if (a.kind == mrpw::OpKind::Vertex) continue;
        if (a.tag[1] != b.tag[1] || (a.kind == mrpw::OpKind::Tag && a.tag[0] != b.tag[0])) return "op " + std::to_string(i) + "'s qword";
    }
    if (g.verts.size() != e.verts.size()) return "the kicked vertices' count";
    for (size_t i = 0; i < g.verts.size(); ++i) {
        const auto &a = g.verts[i], &b = e.verts[i];
        if (a.pos != b.pos || a.q != b.q || a.q1 != b.q1 || a.uv != b.uv || a.colour != b.colour || a.morph != b.morph) return "kicked vertex " + std::to_string(i);
        if (a.cull != b.cull || a.cull_a != b.cull_a || a.cull_b != b.cull_b || a.cull_bits != b.cull_bits) return "kicked vertex " + std::to_string(i) + "'s culling";
    }
    if (g.kicks != e.kicks || g.ncol != e.ncol || g.endq != e.endq || g.endq_morph != e.endq_morph) return "the kicks, colours or the Q left";
    return "";
}

// orig: (none)
void check_tie(uint32_t start, uint32_t setup, uint32_t buf, const mrpt::TieTrace& t, const uint8_t* vu_mem) {
    if (!asset_check_on()) return;
    std::lock_guard<std::mutex> lock(g_mu);
    Level& lv = level_now();
    ++g_st.ti_checked;
    if (!t.ok) {
        ++g_st.ti_failed;
        return;
    }
    if (!lv.w) {
        ++g_st.ti_missing;
        return;
    }
    mrpw::TieDraw g;
    uint32_t tbuf = buf;  // (the buffer the trace was made in: a template made of another was traced on another draw's)
    for (const mrpt::Op& o : t.ops)
        if (o.kind != mrpt::OpKind::Vertex && !t.skel.empty()) {
            tbuf = (o.addr - t.skel[0].first) & 0x3ffu;
            break;
        }
    mrpt::tie_draw_of(t, static_cast<uint16_t>(setup), tbuf, g);
    if (vu_mem != nullptr) {  // (the words as the draw has them)
        ++g_st.ti_derived;
        for (uint32_t q = 0; 16 * q < g.list.size(); ++q) std::memcpy(&g.list[16 * q], qw(vu_mem, g.l0 + q), 16);
        for (auto& k : g.skel) std::memcpy(k.w.data(), qw(vu_mem, buf + k.off), 16);
        for (size_t k = 0; k < g.cullq.size(); ++k) std::memcpy(g.cullq[k].data(), qw(vu_mem, 30 + static_cast<uint32_t>(k)), 16);
        for (auto& o : g.ops)
            if (o.kind != mrpw::OpKind::Vertex) {
                const uint8_t* p = qw(vu_mem, buf + (o.index & 0x3ffu));
                o.tag[0] = lo64(p);
                o.tag[1] = hi64(p);
            }
    }
    char buf2[320];
    const auto it = lv.ties.find(tie_key(g));
    if (it == lv.ties.end()) {
        ++g_st.ti_missing;
        std::snprintf(buf2, sizeof buf2, "level %d: a tie draw (start %03x after %03x, list %u of %u qwords, %zu kicked vertices) the export lacks", lv.level, start, setup, g.l0,
                      g.ext, g.verts.size());
        // (the nearest exported draw: the same list w lanes over the common length)
        if (g_st.notes < 40) {
            int best = -1;
            const mrpw::TieDraw* bd = nullptr;
            for (const auto& [k, v] : lv.ties)
                for (const mrpw::TieDraw* e : v) {
                    int same = 0;
                    for (size_t q = 0; 16 * q + 16 <= std::min(e->list.size(), g.list.size()); ++q) {
                        if (std::memcmp(&e->list[16 * q + 12], &g.list[16 * q + 12], 4) != 0) break;
                        ++same;
                    }
                    if (same > best || (same == best && e->regs == g.regs)) {
                        best = same;
                        bd = e;
                    }
                }
            if (bd != nullptr) {
                uint64_t l, a;
                std::map<uint32_t, uint64_t> r;
                std::string regs_g, regs_e;
                for (uint32_t x : g.regs) regs_g += " " + std::to_string(x);
                for (uint32_t x : bd->regs) regs_e += " " + std::to_string(x);
                std::snprintf(buf2, sizeof buf2, "   nearest: tie %d packet %u set-up %03x start %03x, %d list qwords' w alike, ext %u / %u: %s; regs%s /%s, skel %zu / %zu", lv.tie_of[bd].first,
                              lv.tie_of[bd].second->index_in_lod, bd->setups.empty() ? 0 : bd->setups[0], bd->regs.empty() ? 0 : bd->regs[0], best, g.ext, bd->ext, tie_diff(g, *bd, l, a, r).c_str(), regs_g.c_str(), regs_e.c_str(),
                              g.skel.size(), bd->skel.size());
                note(buf2);
            }
        }
        return;
    }
    const mrpw::TieDraw* hit = nullptr;
    std::string first;
    uint64_t dl = 0, da = 0, past = 0;
    std::vector<uint32_t> dyn_q;
    std::map<uint32_t, uint64_t> regs;
    for (const mrpw::TieDraw* e : it->second) {
        std::map<uint32_t, uint64_t> r;
        uint64_t l = 0, a = 0, ps = 0;
        std::vector<uint32_t> dq;
        const std::string why = tie_diff(g, *e, l, a, r, &ps, &dq, vu_mem != nullptr);
        // (the candidate with the fewest words the game would have written anew: draws of two packets can share all but their
        // positions and UVs; then the same set-up start)
        const auto better = [&]() {
            if (hit == nullptr) return true;
            if (l + a != dl + da) return l + a < dl + da;
            const auto after = [&](const mrpw::TieDraw* d) { return std::find(d->setups.begin(), d->setups.end(), setup) != d->setups.end(); };
            return after(e) && !after(hit);
        };
        if (why.empty() && better()) {
            hit = e;
            dl = l;
            da = a;
            regs = r;
            past = ps;
            dyn_q = dq;
        } else if (!why.empty() && first.empty())
            first = why;
    }
    if (hit == nullptr) {
        ++g_st.ti_differ;
        ++g_st.ti_why[first];
        const auto& [cls, pk] = lv.tie_of[it->second[0]];
        std::snprintf(buf2, sizeof buf2, "level %d: a tie draw (start %03x after %03x) differs from the export's (tie %d lod %u packet %u): %s", lv.level, start, setup, cls, pk->lod,
                      pk->index_in_lod, first.c_str());
        note(buf2);
        return;
    }
    ++g_st.ti_found;
    if (std::find(hit->setups.begin(), hit->setups.end(), setup) == hit->setups.end()) ++g_st.ti_setup_other;
    g_st.ti_distinct.insert(hit);
    g_st.ti_qwords += hit->ext + hit->skel.size() + hit->cullq.size();
    g_st.ti_kv += hit->verts.size();
    g_st.ti_list_dyn += dl;
    if (dl != 0) ++g_st.ti_dyn_by[{lv.tie_of[hit].first, lv.tie_of[hit].second->index_in_lod}];
    // (those list qwords against the class's data in EE RAM, level 1's (its tie class table 0x23c580, docs/formats/level-core.md):
    // a qword the game wrote anew there is one whose V4_16 source differs from the disc's)
    if (!dyn_q.empty() && lv.level == 1) {
        const auto& [cls, pk] = lv.tie_of[hit];
        const uint8_t* ram = ee_get_ram_base();
        uint32_t idx = 0;
        for (const auto& c : lv.w->ties)
            if (c.o_class == cls) idx = c.index;
        uint32_t ca = 0, pa = 0;
        std::memcpy(&ca, ram + LV(0x23c580) + 4 * idx, 4);
        const uint32_t vofs = pk->entry[8];
        if (ca > 0x100000 && ca < 0x2000000) {
            uint32_t table = 0;
            std::memcpy(&table, ram + ca + 4 * pk->lod, 4);
            if (table > 0x100000 && table < 0x2000000) std::memcpy(&pa, ram + table + 16 * pk->index_in_lod, 4);
        }
        for (uint32_t q : dyn_q) {
            const size_t at = 16 * static_cast<size_t>(vofs) + 8 * q;
            if (pa > 0x100000 && pa + at + 8 < 0x2000000 && at + 8 <= pk->data.size() && std::memcmp(ram + pa + at, pk->data.data() + at, 8) != 0) ++g_st.ti_list_ram;
        }
    }
    g_st.ti_past += past;
    g_st.ti_ad_dyn += da;
    for (const auto& [r, n] : regs) g_st.ti_ad_regs[r] += n;
}


// orig: (none) a run-time moby trace `g` against an exported packet `e`: "" the same (the prims' A+D data counted into `ad`)
std::string moby_diff(const mrp::Packet& g, const mrp::Packet& e, uint64_t& ad, std::map<uint32_t, uint64_t>& regs) {
    ad = 0;
    const uint32_t pa = prims_at(e);
    const auto is_prim = [&](uint32_t qw) { return pa != 0 && qw >= pa; };
    if (g.deps.size() != e.deps.size()) return "the words read: another count";
    for (size_t k = 0; k < g.deps.size(); ++k) {
        const mrp::Dep &a = g.deps[k], &b = e.deps[k];
        if (a.qw != b.qw || a.mask != b.mask) return "the words read: another qword";
        for (int l = 0; l < 4; ++l) {
            if (((a.mask >> l) & 1) == 0 || a.w[static_cast<size_t>(l)] == b.w[static_cast<size_t>(l)]) continue;
            if (l < 2 && is_prim(a.qw)) {
                ++ad;
                ++regs[a.w[2] & 0xff];
                continue;
            }
            char buf[96];
            std::snprintf(buf, sizeof buf, "word read %03x.%c", a.qw, "xyzw"[l]);
            return buf;
        }
    }
    if (g.ops.size() != e.ops.size()) return "the kicks' op count";
    for (size_t i = 0; i < g.ops.size(); ++i) {
        const mrp::KickOp &a = g.ops[i], &b = e.ops[i];
        if (a.kind != b.kind || a.first != b.first || a.vertex != b.vertex) return "op " + std::to_string(i);
        if (a.kind == mrp::KickKind::Tag && (a.qword[0] != b.qword[0] || a.qword[1] != b.qword[1] || a.qword[2] != b.qword[2])) return "op " + std::to_string(i) + "'s tag";
        if (a.kind == mrp::KickKind::Ad && (a.qword[2] != b.qword[2] || a.qword[3] != b.qword[3])) return "op " + std::to_string(i) + "'s A+D register";
        if (a.kind == mrp::KickKind::Ad && (a.qword[0] != b.qword[0] || a.qword[1] != b.qword[1])) ++ad;  // (its data: the load's and the frame's)
    }
    if (g.verts.size() != e.verts.size()) return "the kicked vertices' count";
    for (size_t i = 0; i < g.verts.size(); ++i) {
        const mrp::KickVertex &a = g.verts[i], &b = e.verts[i];
        if (a.pos != b.pos || a.pord != b.pord || a.q != b.q || a.qord != b.qord || a.col != b.col || a.uv != b.uv || a.q1 != b.q1 || a.q1ord != b.q1ord ||
            a.q2 != b.q2 || a.q2ord != b.q2ord || a.two != b.two || a.adc != b.adc)
            return "kicked vertex " + std::to_string(i);
    }
    if (g.kicks != e.kicks || g.endq != e.endq || g.endq_ord != e.endq_ord) return "the kicks or the Q left";
    return "";
}

// orig: (none)
void check_moby(uint32_t start, uint32_t b, const mrpm::MobyTrace& t) {
    if (!asset_check_on()) return;
    std::lock_guard<std::mutex> lock(g_mu);
    Level& lv = level_now();
    ++g_st.mo_checked;
    if (start == 0x00c) ++g_st.mo_start_c;
    if (!t.ok) {
        ++g_st.mo_failed;
        return;
    }
    mrp::Packet g;
    mrpm::moby_trace_record(t, g);
    char buf[256];
    const auto it = lv.moby_by_key.find(moby_key(g));
    if (it == lv.moby_by_key.end()) {
        ++g_st.mo_missing;
        uint32_t h[4] = {};
        if (!g.deps.empty()) std::memcpy(h, g.deps[0].w.data(), 16);
        std::snprintf(buf, sizeof buf, "level %d: a moby draw (start %03x base %03x, header %08x %08x %08x %08x, %zu kicked vertices) the export lacks", lv.level, start, b, h[0],
                      h[1], h[2], h[3], g.verts.size());
        if (g_st.mo_missing <= 12) std::fprintf(stderr, "[mrp assets] %s\n", buf);
        if (g_st.mo_missing <= 3) {  // (the nearest exported packet: the most words read alike from the first)
            const mrp::Packet* bp = nullptr;
            size_t best = 0;
            for (const auto& c : lv.mobys)
                for (const auto& e : c.packets) {
                    size_t k = 0;
                    while (k < e.deps.size() && k < g.deps.size() && e.deps[k].qw == g.deps[k].qw && e.deps[k].w == g.deps[k].w) ++k;
                    if (k > best) {
                        best = k;
                        bp = &e;
                    }
                }
            if (bp != nullptr) {
                uint64_t a;
                std::map<uint32_t, uint64_t> r;
                const size_t k = best < g.deps.size() ? best : 0;
                std::snprintf(buf, sizeof buf, "   nearest: class %d packet %u, %zu of %zu / %zu words alike; dep %zu qw %03x game %08x %08x %08x %08x export %08x %08x %08x %08x: %s",
                              lv.moby_of[bp]->o_class, bp->index_in_lod, best, g.deps.size(), bp->deps.size(), k, g.deps[k].qw, g.deps[k].w[0], g.deps[k].w[1], g.deps[k].w[2],
                              g.deps[k].w[3], k < bp->deps.size() ? bp->deps[k].w[0] : 0, k < bp->deps.size() ? bp->deps[k].w[1] : 0,
                              k < bp->deps.size() ? bp->deps[k].w[2] : 0, k < bp->deps.size() ? bp->deps[k].w[3] : 0, moby_diff(g, *bp, a, r).c_str());
                note(buf);
            }
        }
        return;
    }
    const mrp::Packet* hit = nullptr;
    std::string first;
    uint64_t ad = 0;
    std::map<uint32_t, uint64_t> regs;
    for (const mrp::Packet* e : it->second) {
        uint64_t a = 0;
        std::map<uint32_t, uint64_t> r;
        const std::string why = moby_diff(g, *e, a, r);
        if (why.empty()) {
            hit = e;
            ad = a;
            regs = r;
            break;
        }
        if (first.empty()) first = why;
    }
    if (hit == nullptr) {
        ++g_st.mo_differ;
        ++g_st.mo_why[first];
        const mrp::MobyClass* c = lv.moby_of[it->second[0]];
        std::snprintf(buf, sizeof buf, "level %d: a moby draw (start %03x) differs from the export's (class %d%s lod %u packet %u): %s", lv.level, start, c->o_class,
                      c->armor ? " (an armor)" : "", it->second[0]->lod, it->second[0]->index_in_lod, first.c_str());
        note(buf);
        return;
    }
    ++g_st.mo_found;
    if (lv.moby_of[hit]->armor) ++g_st.mo_armor;
    if (lv.moby_of[hit]->level < 0 && !lv.moby_of[hit]->armor) ++g_st.mo_toc3;
    g_st.mo_distinct.insert(hit);
    ++g_st.mo_lod[hit->lod & 3];
    for (const mrp::Dep& d : hit->deps) g_st.mo_words += static_cast<uint64_t>(__builtin_popcount(d.mask));
    g_st.mo_kv += hit->verts.size();
    g_st.mo_ad += ad;
    for (const auto& [r, n] : regs) g_st.mo_ad_regs[r] += n;
}

// orig: (none)
void check_moby_skin(const uint8_t* vd, uint32_t qwc, const mrpm::SkinPacket& pk) {
    if (!asset_check_on()) return;
    const uint64_t key = bytes_key(vd, 16 * static_cast<size_t>(qwc));
    std::lock_guard<std::mutex> lock(g_mu);
    static std::set<uint64_t> seen;  // (once per distinct vertex data)
    if (!seen.insert(key).second) return;
    Level& lv = level_now();
    ++g_st.sk_checked;
    const auto it = lv.moby_by_vdata.find(key);
    const mrp::Packet* hit = nullptr;
    if (it != lv.moby_by_vdata.end())
        for (const mrp::Packet* e : it->second)
            if (e->vdata.size() == 16 * static_cast<size_t>(qwc) && std::memcmp(e->vdata.data(), vd, e->vdata.size()) == 0) hit = e;
    char buf[200];
    if (hit == nullptr) {
        ++g_st.sk_missing;
        std::snprintf(buf, sizeof buf, "level %d: a skinning part (%u qwords, %u slots, at %08x) the export lacks", lv.level, qwc, pk.n_slots,
                      static_cast<uint32_t>(vd - ee_get_ram_base()));
        if (g_st.sk_missing <= 12) std::fprintf(stderr, "[mrp assets] %s\n", buf);
        ++g_st.sk_missing_at[static_cast<uint32_t>(vd - ee_get_ram_base()) >> 20];
        return;
    }
    std::string why;
    if (hit->n_slots != pk.n_slots || hit->tail != pk.tail) why = "the slots or the tail";
    else if (hit->matrix_transfers != pk.matrix_transfers) why = "the matrix transfers";
    else if (hit->duplicates != pk.duplicates) why = "the duplicates";
    else if (hit->vertices.size() != pk.vertices.size()) why = "the vertices' count";
    else
        for (size_t k = 0; k < pk.vertices.size() && why.empty(); ++k) {
            const mrpm::SkinVertex& a = pk.vertices[k];
            const mrp::SkinVertex& e = hit->vertices[k];
            if (static_cast<int>(a.kind) != static_cast<int>(e.kind) || a.joint != e.joint || a.cache_index != e.cache_index || std::memcmp(a.src, e.src, 3) != 0 ||
                std::memcmp(a.weight, e.weight, 3) != 0 || a.store != e.store || a.blend_store != e.blend_store || std::memcmp(a.normal, e.normal, 2) != 0 ||
                std::memcmp(a.pos, e.pos, sizeof a.pos) != 0)
                why = "vertex " + std::to_string(k);
        }
    if (!why.empty()) {
        ++g_st.sk_differ;
        ++g_st.sk_why[why];
        std::snprintf(buf, sizeof buf, "level %d: a skinning part differs from the export's (class %d lod %u packet %u): %s", lv.level, lv.moby_of[hit]->o_class, hit->lod,
                      hit->index_in_lod, why.c_str());
        note(buf);
        return;
    }
    ++g_st.sk_found;
    if (lv.moby_of[hit]->armor) ++g_st.sk_armor;
    if (lv.moby_of[hit]->level < 0 && !lv.moby_of[hit]->armor) ++g_st.sk_toc3;
    g_st.sk_distinct.insert(hit);
    g_st.sk_vertices += pk.vertices.size();
}

// orig: (none)
void asset_check_report() {
    if (g_on != 1) return;
    std::lock_guard<std::mutex> lock(g_mu);
    if (g_reported) return;
    g_reported = true;
    const Stats& s = g_st;
    auto u = [](uint64_t v) { return static_cast<unsigned long long>(v); };
    std::string lv;
    for (const auto& [l, n] : s.level_assets) lv += " " + std::to_string(l) + " (" + std::to_string(n.first) + " packets, " + std::to_string(n.second) + " images);";
    std::fprintf(stderr, "[mrp assets] the levels' assets read:%s\n", lv.empty() ? " none" : lv.c_str());
    std::fprintf(stderr,
                 "[mrp assets] shrubs: %llu packets traced at run time: %llu found in the export (%zu distinct; %llu qwords compared), %llu images differ, %llu kick "
                 "programs differ, %llu the export lacks; texture A+D data rewritten by the game: %llu qwords (shrub B's set-ups among them: %llu)\n",
                 u(s.sh_checked), u(s.sh_found), s.sh_distinct.size(), u(s.sh_qwords), u(s.sh_image_differ), u(s.sh_kick_differ), u(s.sh_missing), u(s.sh_ad_data), u(s.sh_b));
    std::fprintf(stderr,
                 "[mrp assets] tfrags: %llu draws (tfrag B's 0x002 among them: %llu): %llu images found in the export (%zu distinct entry LODs; %llu qwords compared; %llu found at another LOD), %llu "
                 "differ, %llu the export lacks; apart: the view's qwords the lists also write %llu, texture A+D data rewritten by the game %llu qwords\n",
                 u(s.tf_draws), u(s.tf_b), u(s.tf_found), s.tf_distinct.size(), u(s.tf_qwords), u(s.tf_other_lod), u(s.tf_differ), u(s.tf_missing), u(s.tf_view), u(s.tf_ad_data));
    {
        std::string why, tr;
        for (const auto& [k, n] : s.ti_why) why += " " + k + " x" + std::to_string(n) + ";";
        char b2[48];
        for (const auto& [r, n] : s.ti_ad_regs) {
            std::snprintf(b2, sizeof b2, " 0x%02x x%llu;", r, u(n));
            tr += b2;
        }
        std::string db;
        for (const auto& [k, n] : s.ti_dyn_by) db += " " + std::to_string(k.first) + "/" + std::to_string(k.second) + " x" + std::to_string(n) + ";";
        std::fprintf(stderr, "[mrp assets] ties: the draws with list words the game wrote anew, by class / packet:%s\n", db.empty() ? " none" : db.c_str());
        std::string lt;
        for (const auto& [l, n] : s.level_ties) lt += " " + std::to_string(l) + " (" + std::to_string(n) + ");";
        std::fprintf(stderr,
                     "[mrp assets] ties: %llu templates traced at run time (%llu of them made of another, their words the draw's; %llu not traced by the batch MRP): %llu found in the export (%zu distinct draws; %llu qwords "
                     "compared, %llu kicked vertices; %llu after another set-up start than the exported draw's), %llu differ (%s), %llu the export lacks; apart: list "
                     "qwords whose x y z the game wrote anew %llu (of which the class's vertices in EE RAM differ from the disc's: %llu), A+D data %llu (by register:%s), list qwords past the chain's (the packets' before, the pipeline's last loads: the Q the draw leaves) %llu; tie draws exported per level:%s\n",
                     u(s.ti_checked), u(s.ti_derived), u(s.ti_failed), u(s.ti_found), s.ti_distinct.size(), u(s.ti_qwords), u(s.ti_kv), u(s.ti_setup_other), u(s.ti_differ),
                     why.empty() ? "none" : why.c_str(), u(s.ti_missing), u(s.ti_list_dyn), u(s.ti_list_ram), u(s.ti_ad_dyn), tr.empty() ? " none" : tr.c_str(), u(s.ti_past), lt.empty() ? " none" : lt.c_str());
    }
    {
        std::string why, mr, sw, lm;
        char b2[48];
        for (const auto& [k, n] : s.mo_why) why += " " + k + " x" + std::to_string(n) + ";";
        for (const auto& [r, n] : s.mo_ad_regs) {
            std::snprintf(b2, sizeof b2, " 0x%02x x%llu;", r, u(n));
            mr += b2;
        }
        for (const auto& [k, n] : s.sk_why) sw += " " + k + " x" + std::to_string(n) + ";";
        for (const auto& [l, n] : s.level_mobys) lm += " " + std::to_string(l) + " (" + std::to_string(n) + ");";
        std::fprintf(stderr,
                     "[mrp assets] mobys: %llu templates traced at run time (%llu of start 0x00c; %llu not traced by the batch MRP): %llu found in the export (%zu distinct "
                     "packets, %llu of the armors, %llu of the TOC's fourth header; %llu words read compared, %llu kicked vertices), %llu differ (%s), %llu the export lacks; apart: the texture prims' A+D data "
                     "%llu words (by register:%s); found by LOD: high %llu, low %llu, metal %llu, past the metal ones %llu\n",
                     u(s.mo_checked), u(s.mo_start_c), u(s.mo_failed), u(s.mo_found), s.mo_distinct.size(), u(s.mo_armor), u(s.mo_toc3), u(s.mo_words), u(s.mo_kv), u(s.mo_differ),
                     why.empty() ? "none" : why.c_str(), u(s.mo_missing), u(s.mo_ad), mr.empty() ? " none" : mr.c_str(), u(s.mo_lod[0]), u(s.mo_lod[1]), u(s.mo_lod[2]), u(s.mo_lod[3]));
        std::string ma;
        for (const auto& [a, n] : s.sk_missing_at) {
            std::snprintf(b2, sizeof b2, " 0x%x x%llu;", a, u(n));
            ma += b2;
        }
        std::fprintf(stderr, "[mrp assets] mobys' skinning: the parts the export lacks by EE address (MB):%s\n", ma.empty() ? " none" : ma.c_str());
        std::fprintf(stderr,
                     "[mrp assets] mobys' skinning: %llu distinct parts decoded at run time: %llu found in the export (%zu distinct packets, %llu of the armors, %llu of the TOC's fourth header; %llu "
                     "vertices compared), %llu differ (%s), %llu the export lacks; moby packets exported per level (with the armors'):%s\n",
                     u(s.sk_checked), u(s.sk_found), s.sk_distinct.size(), u(s.sk_armor), u(s.sk_toc3), u(s.sk_vertices), u(s.sk_differ), sw.empty() ? "none" : sw.c_str(), u(s.sk_missing),
                     lm.empty() ? " none" : lm.c_str());
    }
    std::string regs;
    char b[48];
    for (const auto& [r, n] : s.ad_regs) {
        std::snprintf(b, sizeof b, " 0x%02x x%llu;", r, u(n));
        regs += b;
    }
    std::fprintf(stderr, "[mrp assets] the A+D data the game rewrote, by register:%s\n", regs.empty() ? " none" : regs.c_str());
}

}  // namespace rac3::mrpa
