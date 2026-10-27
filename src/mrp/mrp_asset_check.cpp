// (testing) The world asset against what the game feeds its VU1 programs: see mrp_asset_check.h. Host code.
#include <mrp/mrp_asset_check.h>

#include <mrp/world_assets.h>
#include <runtime/kernel/ee_memory.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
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
    size_t packets = 0, images = 0;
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
    if (!mrpw::load_world(g_dir, level, *g_lv.w)) {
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
    g_st.level_assets[level] = {g_lv.packets, g_lv.images};
    std::fprintf(stderr, "[mrp assets] level %d: %zu shrub packets, %zu tfrag images exported (%s)\n", level, g_lv.packets, g_lv.images, g_dir.c_str());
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
    std::string regs;
    char b[48];
    for (const auto& [r, n] : s.ad_regs) {
        std::snprintf(b, sizeof b, " 0x%02x x%llu;", r, u(n));
        regs += b;
    }
    std::fprintf(stderr, "[mrp assets] the A+D data the game rewrote, by register:%s\n", regs.empty() ? " none" : regs.c_str());
}

}  // namespace rac3::mrpa
