// See moby_skin_mrp.h.
#include <mrp/moby_skin_mrp.h>
#include <game/level_map.h>
#include <mrp/mrp_asset_check.h>

#include <mrp/moby_mrp.h>
#include <game/dispatch.h>
#include <game/ovl/moby_skin_shadow.h>
#include <host/ee_run_state.h>
#include <runtime/kernel/ee_hw.h>

#include <runtime/kernel/ee_memory.h>
#include <runtime/vu/vu0.h>
#include <runtime/vu/vu_native.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace rac3::mrpm {

namespace {

constexpr uint32_t kSkin = 0x3f6ff0;  // level 1's

int g_mode = 0;
bool g_on = false;  // the replacement
// (M24) the records with a shadow mesh: their parts by the reference too, then the routine's tail (moby_skin_shadow.h);
// RAC3_MRP_SKIN_SHADOW=0 the routine for them as before, =2 both at every such record and compared (the replacement's kept)
int g_shadow = 1;

uint8_t* ram(uint32_t a) { return ee_get_ram_base() + (a & 0x1ffffffu); }
// (a write's bytes: through the journal when one is on - the widened view's two draw frames, src/render/view_widen.h)
uint8_t* ram_w(uint32_t a, size_t n) { return static_cast<uint8_t*>(ee_ram_ptr_write(a & 0x1ffffffu, static_cast<uint32_t>(n))); }
uint8_t* spr() { return ee_get_scratchpad_base(); }
template <class T>
T rd(const uint8_t* b, size_t at) {
    T v;
    std::memcpy(&v, b + at, sizeof v);
    return v;
}
template <class T>
void wr(uint8_t* b, size_t at, T v) {
    std::memcpy(b + at, &v, sizeof v);
}

// A record as the replacement takes it: its parts decoded, worked out by the reference
struct Part {
    uint32_t w0 = 0, w1 = 0, vd = 0, qwc = 0;
    std::shared_ptr<const SkinPacket> pk;  // (M25: its vertex data decoded, kept while those bytes stay the same: decoded())
    std::vector<std::array<int16_t, 4>> pos;
    std::vector<std::array<uint8_t, 4>> rgba;
    std::vector<uint8_t> out;
};
struct Record {
    uint32_t rec = 0, work = 0, count = 0, next = 0;
    uint32_t shadow = 0;  // (M24) +0x14: the shadow mesh (0 none)
    std::vector<Part> parts;
};

struct Stats {
    uint64_t calls = 0, replaced = 0, shadow = 0, undecoded = 0, vu0_running = 0, other_overlay = 0;
    uint64_t shadow_replaced = 0, shadow_checked = 0, shadow_differ = 0;  // (M24)
    double ns_replaced = 0, ns_orig = 0;
    uint64_t n_orig_timed = 0;
    // the check
    uint64_t checked = 0, differ = 0;
    std::map<std::string, uint64_t> what;
    int notes = 0;
};
Stats g_st;

// orig: (none)
void note(const std::string& s) {
    if (g_st.notes >= 40) return;
    ++g_st.notes;
    std::fprintf(stderr, "[mrp skin] %s\n", s.c_str());
}

// orig: (none) VMULx.w by vf0.x (0): the VU's product, a zero of the operand's sign (vun::macw's value)
uint32_t mul_zero(uint32_t w) {
    const float f = vun::cop(w) * 0.0f;
    return vun::u_of(f) & 0x80000000u;
}

// orig: (none) (M25) a part's vertex data decoded (skin_decode), kept by its address and size with its bytes: decoded again only
// when those bytes changed (nullptr: not one skin_decode decodes)
std::shared_ptr<const SkinPacket> decoded(uint32_t vd, uint32_t qwc) {
    struct Entry {
        std::vector<uint8_t> bytes;
        std::shared_ptr<const SkinPacket> pk;
    };
    static std::unordered_map<uint64_t, Entry> cache;
    const uint8_t* p = ram(vd);
    const size_t n = 16 * static_cast<size_t>(qwc);
    Entry& e = cache[(static_cast<uint64_t>(vd) << 8) | qwc];
    if (e.pk != nullptr && e.bytes.size() == n && std::memcmp(e.bytes.data(), p, n) == 0) return e.pk;
    auto pk = std::make_shared<SkinPacket>();
    if (!skin_decode(p, qwc, *pk)) {
        e.pk = nullptr;
        return nullptr;
    }
    e.bytes.assign(p, p + n);
    e.pk = std::move(pk);
    return e.pk;
}

// orig: (none) the record at `rec` decoded (false: the routine runs it: a shadow mesh, a part the reference does not decode)
bool plan(uint32_t rec, uint32_t work, Record& r) {
    const uint8_t* p = ram(rec);
    r.rec = rec;
    r.work = work;
    r.count = rd<uint16_t>(p, 0);
    r.shadow = rd<uint32_t>(p, 0x14);
    if (r.shadow != 0 && g_shadow == 0) {
        ++g_st.shadow;
        return false;
    }
    r.next = rec + 0x40 + 16 * ((r.count >> 1) + 9);
    r.parts.clear();
    for (uint32_t k = 0; k < 64; ++k) {
        Part pt;
        pt.w0 = rd<uint32_t>(p, 0xc0 + 8 * k);
        if (pt.w0 == 0) break;
        pt.w1 = rd<uint32_t>(p, 0xc4 + 8 * k);
        pt.vd = (pt.w0 >> 8) << 4;
        pt.qwc = pt.w0 & 0xff;
        pt.pk = decoded(pt.vd, pt.qwc);
        if (pt.pk == nullptr) {
            ++g_st.undecoded;
            return false;
        }
        mrpa::check_moby_skin(ram(pt.vd), pt.qwc, *pt.pk);  // (testing: RAC3_MRP_ASSET_CHECK, the moby asset's skinning)
        r.parts.push_back(std::move(pt));
    }
    if (r.parts.size() != r.count || r.parts.empty()) {
        ++g_st.undecoded;
        return false;
    }
    return true;
}

// ---- (M24) the parts' skinning memo ----

// orig: (none) A part's skinning by the reference (skin_packet) depends only on: its vertex data (the packet), the joints it
// names (the scratchpad's rows), VU0's matrix rows it reads before writing them, the normal table's entries it names, the
// record's light rows (and its flat colour); and of the vertex cache, only through its duplicates, which copy entries. Those
// bytes are the memo's key, taken in the order the reference reads them; its value what the reference leaves: the unique
// vertices' positions and colours, VU0's rows it wrote (their last values), the vertex cache entries its unique vertices wrote.
// A hit puts these back and makes the duplicates and the tail as skin_packet does. The widened view's second draw frame skins
// the same mobys from the same poses; a moby not animating skins the same every frame. RAC3_PERF_SKIN_MEMO=0: off; =2 every
// hit skinned again and compared (positions, colours, VU0's rows and their marks, the whole vertex cache and its marks)
struct MemoEntry {
    uint64_t hash = 0;
    std::vector<uint8_t> key;
    std::vector<std::array<int16_t, 4>> pos;  // the unique vertices'
    std::vector<std::array<uint8_t, 4>> rgba;
    std::vector<std::pair<uint8_t, std::array<float, 4>>> rows;  // VU0's rows written (the last value)
    std::vector<std::pair<uint16_t, std::array<uint8_t, 12>>> cache;  // the cache entries written (position, colour; the last)
};
constexpr size_t kMemoSlots = 4096;  // (direct-mapped by the key's hash: a slot's vectors reused, nothing freed while it runs)
std::vector<MemoEntry> g_memo;
int g_memo_mode = -1;
uint64_t g_memo_hits = 0, g_memo_misses = 0, g_memo_checked = 0, g_memo_differ = 0;

uint64_t memo_hash(const std::vector<uint8_t>& k) {
    uint64_t h = 0x9e3779b97f4a7c15ull ^ k.size();
    size_t i = 0;
    for (; i + 8 <= k.size(); i += 8) {
        uint64_t w;
        std::memcpy(&w, k.data() + i, 8);
        h = (h ^ w) * 0xff51afd7ed558ccdull;
        h ^= h >> 32;
    }
    for (; i < k.size(); ++i) h = (h ^ k[i]) * 0x100000001b3ull;
    return h;
}

// orig: (none) the key: the part's inputs in the order the reference reads them; `wrote` the VU0 rows the part writes
void memo_key(const Part& pt, const SkinInput& in, const SkinState& st, std::vector<uint8_t>& key, std::array<bool, 256>& wrote) {
    key.clear();
    auto put = [&](const void* p, size_t n) {
        const size_t at = key.size();
        key.resize(at + n);
        std::memcpy(key.data() + at, p, n);
    };
    put(ram(pt.vd), 16 * static_cast<size_t>(pt.qwc));
    wrote.fill(false);
    std::array<bool, 256> taken{};
    static const float zero16[16] = {};
    auto joint = [&](uint32_t j) { put(j < in.joint_count ? in.joints[j] : zero16, 64); };
    auto store = [&](uint8_t at) {
        for (int r = 0; r < 4; ++r) wrote[static_cast<uint8_t>(at + r)] = true;
    };
    auto read = [&](uint8_t at) {
        for (int r = 0; r < 4; ++r) {
            const uint8_t row = static_cast<uint8_t>(at + r);
            if (wrote[row] || taken[row]) continue;
            taken[row] = true;
            put(&row, 1);
            put(st.vu0[row].data(), 16);
        }
    };
    for (const auto& mt : pt.pk->matrix_transfers) {
        joint(mt[0]);
        store(mt[1]);
    }
    for (const SkinVertex& sv : pt.pk->vertices) {
        if (sv.kind == SkinKind::Single) {
            joint(sv.joint);
            store(sv.store);
            read(sv.src[0]);
        } else {
            if (sv.kind == SkinKind::TwoWay) {
                joint(sv.joint);
                store(sv.store);
            }
            read(sv.src[0]);
            read(sv.src[1]);
            if (sv.kind == SkinKind::ThreeWay) read(sv.src[2]);
            store(sv.blend_store);
        }
        static const float zero2[2] = {};
        put(in.normal_table != nullptr ? in.normal_table[sv.normal[0]] : zero2, 8);
        put(in.normal_table != nullptr ? in.normal_table[sv.normal[1]] : zero2, 8);
    }
    put(in.light, sizeof in.light);
    put(in.flat, 4);
}

// orig: (none) (M24) the reference for a part: its SSE form (RAC3_PERF_SKIN_SIMD, default on; =2 both, compared: the positions,
// colours, VU0's rows and marks, the vertex cache and its marks), or skin_packet's
uint64_t g_simd_checked = 0, g_simd_differ = 0;
void skin_ref(const SkinPacket& pk, const SkinInput& in, SkinState& st, std::vector<std::array<int16_t, 4>>& pos, std::vector<std::array<uint8_t, 4>>& rgba) {
    static const int simd = std::getenv("RAC3_PERF_SKIN_SIMD") == nullptr ? 1 : std::atoi(std::getenv("RAC3_PERF_SKIN_SIMD"));
    if (simd == 0) {
        skin_packet(pk, in, st, pos, rgba);
        return;
    }
    if (simd == 2) {
        SkinState ref = st;
        std::vector<std::array<int16_t, 4>> rp;
        std::vector<std::array<uint8_t, 4>> rr;
        skin_packet(pk, in, ref, rp, rr);
        skin_packet_simd(pk, in, st, pos, rgba);
        ++g_simd_checked;
        const bool same = rp == pos && rr == rgba && std::memcmp(ref.vu0.data(), st.vu0.data(), sizeof st.vu0) == 0 && ref.written == st.written &&
                          ref.cache_pos == st.cache_pos && ref.cache_rgba == st.cache_rgba && ref.cache_written == st.cache_written;
        if (!same && g_simd_differ++ < 10) note("skin simd: a part differs from skin_packet's");
        return;
    }
    skin_packet_simd(pk, in, st, pos, rgba);
}

// orig: (none) skin_packet's work for the part, through the memo
void skin_part(Part& pt, const SkinInput& in, SkinState& st) {
    if (g_memo_mode < 0) {
        const char* e = std::getenv("RAC3_PERF_SKIN_MEMO");
        g_memo_mode = e == nullptr ? 0 : std::atoi(e);  // (off by default until measured a gain)
    }
    if (g_memo_mode == 0) {
        skin_ref(*pt.pk, in, st, pt.pos, pt.rgba);
        return;
    }
    static std::vector<uint8_t> key;
    std::array<bool, 256> wrote;
    memo_key(pt, in, st, key, wrote);
    const uint64_t h = memo_hash(key);
    const size_t n = pt.pk->vertices.size();
    if (g_memo.empty()) g_memo.resize(kMemoSlots);
    MemoEntry& slot = g_memo[(h ^ (h >> 29)) & (kMemoSlots - 1)];
    if (slot.hash == h && slot.key == key) {
        ++g_memo_hits;
        const MemoEntry& e = slot;
        std::unique_ptr<SkinState> ref;
        std::vector<std::array<int16_t, 4>> rpos;
        std::vector<std::array<uint8_t, 4>> rrgba;
        if (g_memo_mode == 2) {  // (the check: the reference on a copy of the state)
            ref = std::make_unique<SkinState>(st);
            skin_packet(*pt.pk, in, *ref, rpos, rrgba);
        }
        pt.pos.assign(pt.pk->n_slots, {0, 0, 0, 0});
        pt.rgba.assign(pt.pk->n_slots, {0, 0, 0, 0});
        for (size_t v = 0; v < n && v < pt.pos.size(); ++v) {
            pt.pos[v] = e.pos[v];
            pt.rgba[v] = e.rgba[v];
        }
        for (const auto& [row, val] : e.rows) {
            st.vu0[row] = val;
            st.written[row] = true;
        }
        for (const auto& [ci, c] : e.cache) {
            std::memcpy(st.cache_pos[ci].data(), c.data(), 8);
            std::memcpy(st.cache_rgba[ci].data(), c.data() + 8, 4);
            st.cache_written[ci] = true;
        }
        for (size_t d = 0; d < pt.pk->duplicates.size(); ++d) {  // (skin_packet's end)
            const size_t sl = n + d;
            if (sl >= pt.pos.size()) break;
            pt.pos[sl] = st.cache_pos[pt.pk->duplicates[d] & 0x1ff];
            pt.rgba[sl] = st.cache_rgba[pt.pk->duplicates[d] & 0x1ff];
        }
        for (uint32_t sl = pt.pk->n_slots - pt.pk->tail; sl < pt.pk->n_slots; ++sl) std::memcpy(pt.rgba[sl].data(), in.flat, 4);
        if (ref) {
            ++g_memo_checked;
            const bool same = rpos == pt.pos && rrgba == pt.rgba && std::memcmp(ref->vu0.data(), st.vu0.data(), sizeof st.vu0) == 0 && ref->written == st.written && ref->cache_pos == st.cache_pos &&
                              ref->cache_rgba == st.cache_rgba && ref->cache_written == st.cache_written;
            if (!same && g_memo_differ++ < 10) {
                char t[160];
                std::snprintf(t, sizeof t, "skin memo: a hit differs from the reference (pos %d rgba %d vu0 %d written %d cache %d %d %d)", rpos == pt.pos, rrgba == pt.rgba,
                              std::memcmp(ref->vu0.data(), st.vu0.data(), sizeof st.vu0) == 0, ref->written == st.written, ref->cache_pos == st.cache_pos, ref->cache_rgba == st.cache_rgba,
                              ref->cache_written == st.cache_written);
                note(t);
            }
        }
        return;
    }
    ++g_memo_misses;
    skin_ref(*pt.pk, in, st, pt.pos, pt.rgba);
    MemoEntry& e = slot;
    e.hash = h;
    e.key.assign(key.begin(), key.end());
    e.pos.assign(pt.pos.begin(), pt.pos.begin() + static_cast<std::ptrdiff_t>(std::min(n, pt.pos.size())));
    e.rgba.assign(pt.rgba.begin(), pt.rgba.begin() + static_cast<std::ptrdiff_t>(std::min(n, pt.rgba.size())));
    e.rows.clear();
    for (int r = 0; r < 256; ++r)
        if (wrote[static_cast<size_t>(r)]) e.rows.emplace_back(static_cast<uint8_t>(r), st.vu0[static_cast<size_t>(r)]);
    e.cache.clear();
    std::array<bool, 512> ci_done{};
    for (const SkinVertex& sv : pt.pk->vertices) {
        if (ci_done[sv.cache_index]) continue;
        ci_done[sv.cache_index] = true;
        std::array<uint8_t, 12> c;
        std::memcpy(c.data(), st.cache_pos[sv.cache_index].data(), 8);
        std::memcpy(c.data() + 8, st.cache_rgba[sv.cache_index].data(), 4);
        e.cache.emplace_back(sv.cache_index, c);
    }
}

// ---- (M25) the records' skinning memo ----

// orig: (none) A record's skinning by the reference (its parts' skin_part in order) depends only on (M24's memo, above, per part):
// the parts' vertex data, the joints they name, VU0's matrix rows read before the record writes them, the normal table, the
// record's light rows and flat colour. The widened view's second draw frame (the game's own) skins the mobys the first (the
// picture's) skinned, from the same poses: the record's whole work is taken from the first's when those bytes are the same,
// compared in place (no key gathered: M24's per-part memo built its key a vertex at a time and cost more than it saved). Kept:
// each part's positions and colours, VU0's rows the record wrote (their last values), the vertex cache entries it wrote.
// RAC3_PERF_SKIN_RECMEMO=0: off; =2 every hit skinned again and compared (positions, colours, VU0's rows and marks, the vertex
// cache and its marks).
struct RecMemo {
    std::vector<uint32_t> w0;             // the parts' first words (their vertex data's address and size)
    std::vector<uint8_t> vd;              // the parts' vertex data
    std::vector<uint8_t> joint_ids;       // the joints named
    std::vector<uint8_t> joints;          // their rows (64 bytes each, zeros past the table)
    std::vector<uint8_t> row_ids;         // VU0's rows read before written
    std::vector<uint8_t> rows;            // their values (16 bytes each)
    std::array<uint8_t, 0x800> normals{};  // the normal table (the scratchpad's 0x3800)
    std::array<uint8_t, 128 + 4> light{};  // the light rows and the flat colour
    std::vector<std::vector<std::array<int16_t, 4>>> pos;
    std::vector<std::vector<std::array<uint8_t, 4>>> rgba;
    std::vector<std::pair<uint8_t, std::array<float, 4>>> wrote_rows;
    std::vector<std::pair<uint16_t, std::array<uint8_t, 12>>> wrote_cache;
    uint64_t used = 0;
};
constexpr size_t kRecBuckets = 1024, kRecWays = 4;
std::vector<std::array<RecMemo, kRecWays>> g_rec;
int g_rec_mode = -1;
uint64_t g_rec_hits = 0, g_rec_misses = 0, g_rec_checked = 0, g_rec_differ = 0, g_rec_clock = 0;

// orig: (none) the joints a record names and VU0's rows it reads before writing them (M24's memo_key's walk, over the record's parts)
void rec_reads(const Record& r, std::vector<uint8_t>& joint_ids, std::vector<uint8_t>& row_ids) {
    joint_ids.clear();
    row_ids.clear();
    std::array<bool, 256> wrote{}, taken{}, jt{};
    auto joint = [&](uint8_t j) {
        if (!jt[j]) {
            jt[j] = true;
            joint_ids.push_back(j);
        }
    };
    auto store = [&](uint8_t at) {
        for (int k = 0; k < 4; ++k) wrote[static_cast<uint8_t>(at + k)] = true;
    };
    auto read = [&](uint8_t at) {
        for (int k = 0; k < 4; ++k) {
            const uint8_t row = static_cast<uint8_t>(at + k);
            if (wrote[row] || taken[row]) continue;
            taken[row] = true;
            row_ids.push_back(row);
        }
    };
    for (const Part& pt : r.parts) {
        for (const auto& mt : pt.pk->matrix_transfers) {
            joint(mt[0]);
            store(mt[1]);
        }
        for (const SkinVertex& sv : pt.pk->vertices) {
            if (sv.kind == SkinKind::Single) {
                joint(sv.joint);
                store(sv.store);
                read(sv.src[0]);
            } else {
                if (sv.kind == SkinKind::TwoWay) {
                    joint(sv.joint);
                    store(sv.store);
                }
                read(sv.src[0]);
                read(sv.src[1]);
                if (sv.kind == SkinKind::ThreeWay) read(sv.src[2]);
                store(sv.blend_store);
            }
        }
    }
}
const uint8_t* joint_bytes(const SkinInput& in, uint8_t j) {
    static const float zero16[16] = {};
    return reinterpret_cast<const uint8_t*>(j < in.joint_count ? in.joints[j] : zero16);
}
uint64_t rec_bucket(const Record& r) {
    uint64_t h = 0x9e3779b97f4a7c15ull ^ r.parts.size();
    for (const Part& pt : r.parts) h = (h ^ pt.w0) * 0xff51afd7ed558ccdull, h ^= h >> 31;
    return h & (kRecBuckets - 1);
}
// orig: (none) the entry whose inputs are the record's now (nullptr: none)
RecMemo* rec_find(const Record& r, const SkinInput& in, const SkinState& st) {
    auto& b = g_rec[rec_bucket(r)];
    for (RecMemo& e : b) {
        if (e.w0.size() != r.parts.size() || e.used == 0) continue;
        bool same = true;
        for (size_t k = 0; k < r.parts.size() && same; ++k) same = e.w0[k] == r.parts[k].w0;
        if (!same) continue;
        size_t at = 0;
        for (const Part& pt : r.parts) {
            const size_t n = 16 * static_cast<size_t>(pt.qwc);
            if (at + n > e.vd.size() || std::memcmp(e.vd.data() + at, ram(pt.vd), n) != 0) {
                same = false;
                break;
            }
            at += n;
        }
        if (!same || at != e.vd.size()) continue;
        if (std::memcmp(e.light.data(), in.light, 128) != 0 || std::memcmp(e.light.data() + 128, in.flat, 4) != 0) continue;
        for (size_t k = 0; k < e.joint_ids.size() && same; ++k) same = std::memcmp(e.joints.data() + 64 * k, joint_bytes(in, e.joint_ids[k]), 64) == 0;
        for (size_t k = 0; k < e.row_ids.size() && same; ++k) same = std::memcmp(e.rows.data() + 16 * k, st.vu0[e.row_ids[k]].data(), 16) == 0;
        if (!same || std::memcmp(e.normals.data(), in.normal_table, 0x800) != 0) continue;
        e.used = ++g_rec_clock;
        return &e;
    }
    return nullptr;
}
// orig: (none) the record's inputs (before its skinning: `st0` VU0's rows as it started) and what its skinning left kept
void rec_keep(const Record& r, const SkinInput& in, const SkinState& st0, const SkinState& st) {
    auto& b = g_rec[rec_bucket(r)];
    RecMemo* e = &b[0];
    for (RecMemo& c : b)
        if (c.used < e->used) e = &c;
    e->w0.clear();
    e->vd.clear();
    for (const Part& pt : r.parts) {
        e->w0.push_back(pt.w0);
        const size_t n = 16 * static_cast<size_t>(pt.qwc), at = e->vd.size();
        e->vd.resize(at + n);
        std::memcpy(e->vd.data() + at, ram(pt.vd), n);
    }
    rec_reads(r, e->joint_ids, e->row_ids);
    e->joints.resize(64 * e->joint_ids.size());
    for (size_t k = 0; k < e->joint_ids.size(); ++k) std::memcpy(e->joints.data() + 64 * k, joint_bytes(in, e->joint_ids[k]), 64);
    e->rows.resize(16 * e->row_ids.size());
    for (size_t k = 0; k < e->row_ids.size(); ++k) std::memcpy(e->rows.data() + 16 * k, st0.vu0[e->row_ids[k]].data(), 16);
    std::memcpy(e->normals.data(), in.normal_table, 0x800);
    std::memcpy(e->light.data(), in.light, 128);
    std::memcpy(e->light.data() + 128, in.flat, 4);
    e->pos.resize(r.parts.size());
    e->rgba.resize(r.parts.size());
    for (size_t k = 0; k < r.parts.size(); ++k) {
        e->pos[k] = r.parts[k].pos;
        e->rgba[k] = r.parts[k].rgba;
    }
    e->wrote_rows.clear();
    for (int q = 0; q < 256; ++q)
        if (st.written[static_cast<size_t>(q)]) e->wrote_rows.emplace_back(static_cast<uint8_t>(q), st.vu0[static_cast<size_t>(q)]);
    e->wrote_cache.clear();
    for (int c = 0; c < 512; ++c)
        if (st.cache_written[static_cast<size_t>(c)]) {
            std::array<uint8_t, 12> v;
            std::memcpy(v.data(), st.cache_pos[static_cast<size_t>(c)].data(), 8);
            std::memcpy(v.data() + 8, st.cache_rgba[static_cast<size_t>(c)].data(), 4);
            e->wrote_cache.emplace_back(static_cast<uint16_t>(c), v);
        }
    e->used = ++g_rec_clock;
}
// orig: (none) the record's parts skinned: from the memo when its inputs were seen (rec_find), else by skin_part (and kept)
void skin_record(Record& r, const SkinInput& in, SkinState& st) {
    if (g_rec_mode < 0) {
        const char* e = std::getenv("RAC3_PERF_SKIN_RECMEMO");
        g_rec_mode = e == nullptr ? 1 : std::atoi(e);
        if (g_rec_mode != 0) g_rec.resize(kRecBuckets);
    }
    if (g_rec_mode == 0) {
        for (Part& pt : r.parts) skin_part(pt, in, st);
        return;
    }
    if (RecMemo* e = rec_find(r, in, st)) {
        ++g_rec_hits;
        std::unique_ptr<SkinState> ref;
        std::vector<Part> rparts;
        if (g_rec_mode == 2) {  // (the check: the record skinned again on a copy)
            ref = std::make_unique<SkinState>(st);
            rparts = r.parts;
            for (Part& pt : rparts) skin_part(pt, in, *ref);
        }
        for (size_t k = 0; k < r.parts.size(); ++k) {
            r.parts[k].pos = e->pos[k];
            r.parts[k].rgba = e->rgba[k];
        }
        for (const auto& [row, v] : e->wrote_rows) {
            st.vu0[row] = v;
            st.written[row] = true;
        }
        for (const auto& [c, v] : e->wrote_cache) {
            std::memcpy(st.cache_pos[c].data(), v.data(), 8);
            std::memcpy(st.cache_rgba[c].data(), v.data() + 8, 4);
            st.cache_written[c] = true;
        }
        if (ref) {
            ++g_rec_checked;
            bool same = std::memcmp(ref->vu0.data(), st.vu0.data(), sizeof st.vu0) == 0 && ref->written == st.written && ref->cache_pos == st.cache_pos &&
                        ref->cache_rgba == st.cache_rgba && ref->cache_written == st.cache_written;
            for (size_t k = 0; k < r.parts.size(); ++k) same = same && rparts[k].pos == r.parts[k].pos && rparts[k].rgba == r.parts[k].rgba;
            if (!same && g_rec_differ++ < 10) note("skin record memo: a hit differs from the reference");
        }
        return;
    }
    ++g_rec_misses;
    auto st0 = std::make_unique<SkinState>(st);
    for (Part& pt : r.parts) skin_part(pt, in, st);
    rec_keep(r, in, *st0, st);
}

// orig: (none) the record skinned by the reference and what the routine leaves written (moby_skin_mrp.h)
void replace(Record& r, const eer::Q128& ra) {
    uint8_t* s = spr();
    // the inputs: the joints and the normal table on the scratchpad, the lights and the flat colour in the record
    SkinInput in;
    in.joints = reinterpret_cast<const float(*)[16]>(s);
    in.joint_count = 0x2000 / 0x40;
    std::memcpy(in.light, ram(r.rec + 0x40), sizeof in.light);
    in.normal_table = reinterpret_cast<const float(*)[2]>(s + 0x3800);
    std::memcpy(in.flat, ram(r.rec + 0xac), 4);
    // the state: VU0's matrices, the vertex cache
    auto st = std::make_unique<SkinState>();
    VUState& v0 = vu0::global().st;
    std::memcpy(st->vu0.data(), v0.mem.data(), sizeof st->vu0);
    const uint8_t* cache = ram(r.work);
    for (int e = 0; e < 512; ++e) {
        std::memcpy(st->cache_pos[static_cast<size_t>(e)].data(), cache + 16 * e, 8);
        std::memcpy(st->cache_rgba[static_cast<size_t>(e)].data(), cache + 16 * e + 8, 4);
    }
    // the record's copy (toSPR 0x1c00), the routine's variables
    std::memcpy(s + 0x1c00, ram(r.rec + 0x40), 16 * ((r.count >> 1) + 9));
    skin_record(r, in, *st);  // (M25: the parts' skinning, through the records' memo)
    for (size_t k = 0; k < r.parts.size(); ++k) {
        Part& pt = r.parts[k];
        pack_output(pt.pos, pt.rgba, pt.pk->vertices.size(), pt.out);
        // the part's vertex data in its input buffer, its output in its output buffer and at its chain address
        std::memcpy(s + (0x2000 ^ (0x800 * (k & 1))), ram(pt.vd), 16 * static_cast<size_t>(pt.qwc));
        uint8_t* ob = s + (0x3000 ^ (0x400 * (k & 1)));
        std::memcpy(ob, pt.out.data(), pt.out.size());
        {  // (the last slot's 8-byte position store: its w past the block when the positions end on a quadword)
            const size_t n = pt.pos.size(), cb = (n * 4 + 15) & ~size_t{15}, at = cb + 6 * (n - 1);
            const bool wide = n - 1 >= pt.pk->vertices.size() || ((6 * (n - 1) + 6) & 7) != 0;
            if (n > 0 && wide && at + 8 > pt.out.size() && ob + at + 8 <= s + 0x3800) std::memcpy(ob + at + 6, &pt.pos[n - 1][3], 2);
        }
        std::memcpy(ram_w(pt.w1 & 0x1ffffff0u, pt.out.size()), pt.out.data(), pt.out.size());
    }
    const size_t n = r.parts.size();
    wr<uint32_t>(s, 0x1fc0, 0x70001c80u + 8 * static_cast<uint32_t>(n));
    wr<uint32_t>(s, 0x1fc4, r.work);
    wr<uint32_t>(s, 0x1fc8, 0x70002000u ^ (0x800u * (n & 1)));
    wr<uint32_t>(s, 0x1fcc, 0x70003000u ^ (0x400u * (n & 1)));
    wr<uint32_t>(s, 0x1fd0, static_cast<uint32_t>(r.parts.back().out.size() / 16));
    wr<uint32_t>(s, 0x1fd4, r.next);
    wr<uint32_t>(s, 0x1fd8, r.shadow);  // (the routine's start: the record's +0x14)
    wr<uint64_t>(s, 0x1ff0, ra.lo);
    wr<uint64_t>(s, 0x1ff8, ra.hi);
    // VU0's 0xfb..0xff as the EE stores them first (0x3f70c0..0x3f7128: row 6 with x y z at most 0 and w times 0, rows 0 1 2,
    // the low half of v0 = -1)
    {
        uint32_t row6[4];
        std::memcpy(row6, ram(r.rec + 0xa0), 16);
        uint32_t q[4];
        for (int l = 0; l < 3; ++l) q[l] = vun::fmin_u(row6[l], 0);
        q[3] = mul_zero(row6[3]);
        std::memcpy(&v0.mem[16 * 0xfb], q, 16);
        std::memcpy(&v0.mem[16 * 0xfc], ram(r.rec + 0x40), 48);
        std::memset(&v0.mem[16 * 0xff], 0xff, 8);
    }
    // the state written back: VU0's matrices, the vertex cache entries
    for (int q = 0; q < 256; ++q)
        if (st->written[static_cast<size_t>(q)]) std::memcpy(&v0.mem[16 * static_cast<size_t>(q)], st->vu0[static_cast<size_t>(q)].data(), 16);
    uint8_t* c = ram_w(r.work, 0x2000);
    for (int e = 0; e < 512; ++e)
        if (st->cache_written[static_cast<size_t>(e)]) {
            std::memcpy(c + 16 * e, st->cache_pos[static_cast<size_t>(e)].data(), 8);
            std::memcpy(c + 16 * e + 8, st->cache_rgba[static_cast<size_t>(e)].data(), 4);
        }
}

// ---- the check (modes 6 / 7) ----

// What a record's call leaves that the check compares: VU0's state, the scratchpad, the vertex cache, the parts' chain data,
// the registers handed back
struct Snap {
    std::unique_ptr<VUState> vu0;
    std::vector<uint8_t> spr, cache;
    std::vector<std::vector<uint8_t>> chain;
    std::array<eer::Q128, 32> xr{};
    uint64_t v0 = 0;
};
// orig: (none)
void take(Snap& s, const Record& r) {
    s.vu0 = std::make_unique<VUState>(vu0::global().st);
    s.spr.assign(spr(), spr() + 0x4000);
    s.cache.assign(ram(r.work), ram(r.work) + 0x2000);
    s.chain.clear();
    for (const Part& pt : r.parts) {
        const size_t n = (pt.pk->n_slots * 4 + 15) / 16 * 16 + (pt.pk->n_slots * 6 + 15) / 16 * 16;
        s.chain.emplace_back(ram(pt.w1 & 0x1ffffff0u), ram(pt.w1 & 0x1ffffff0u) + n);
    }
    std::copy(eer::g_xr, eer::g_xr + 32, s.xr.begin());
}
// orig: (none)
void put_back(const Snap& s, const Record& r) {
    vu0::global().st = *s.vu0;
    std::memcpy(spr(), s.spr.data(), 0x4000);
    std::memcpy(ram(r.work), s.cache.data(), 0x2000);
    for (size_t k = 0; k < r.parts.size(); ++k) std::memcpy(ram(r.parts[k].w1 & 0x1ffffff0u), s.chain[k].data(), s.chain[k].size());
    std::copy(s.xr.begin(), s.xr.end(), eer::g_xr);
}
// orig: (none) the two results compared (`a` the routine's, `b` the replacement's): what differs, by name
void compare(const Snap& a, const Snap& b, const Record& r) {
    std::vector<std::string> d;
    char nm[64];
    const VUState &x = *a.vu0, &y = *b.vu0;
    for (int i = 0; i < 16; ++i)
        if (x.vi[static_cast<size_t>(i)] != y.vi[static_cast<size_t>(i)]) {
            std::snprintf(nm, sizeof nm, "vu0 vi%d", i);
            d.push_back(nm);
        }
    for (int i = 0; i < 32; ++i)
        if (std::memcmp(&x.vf[static_cast<size_t>(i)], &y.vf[static_cast<size_t>(i)], 16) != 0) {
            std::snprintf(nm, sizeof nm, "vu0 vf%d", i);
            d.push_back(nm);
        }
    if (std::memcmp(&x.acc, &y.acc, 16) != 0) d.push_back("vu0 acc");
    if (std::memcmp(&x.q, &y.q, 4) != 0) d.push_back("vu0 q");
    if (std::memcmp(&x.i, &y.i, 4) != 0) d.push_back("vu0 i");
    if (std::memcmp(&x.p, &y.p, 4) != 0) d.push_back("vu0 p");
    if (std::memcmp(&x.r, &y.r, 4) != 0) d.push_back("vu0 r");
    if (x.macflag != y.macflag || x.mac_visible != y.mac_visible) d.push_back("vu0 mac");
    if (x.statusflag != y.statusflag || x.status_visible != y.status_visible) d.push_back("vu0 status");
    if (x.clipflag != y.clipflag || x.clip_visible != y.clip_visible) d.push_back("vu0 clip");
    for (int q = 0; q < 256; ++q)
        if (std::memcmp(&x.mem[16 * static_cast<size_t>(q)], &y.mem[16 * static_cast<size_t>(q)], 16) != 0) {
            std::snprintf(nm, sizeof nm, "vu0 mem %02x", q);
            d.push_back(nm);
        }
    for (uint32_t o = 0; o < 0x4000; o += 16)
        if (std::memcmp(&a.spr[o], &b.spr[o], 16) != 0) {
            // (by region: the joints, the record, the input buffers, the output buffers, the variables, the normals)
            const char* reg = o < 0x1c00 ? "joints" : o < 0x1fc0 ? "record" : o < 0x2000 ? nullptr : o < 0x3000 ? "input buffers" : o < 0x3800 ? "output buffers" : "normals";
            if (reg == nullptr) std::snprintf(nm, sizeof nm, "spr %04x", o);
            else std::snprintf(nm, sizeof nm, "spr %s", reg);
            d.push_back(nm);
        }
    for (uint32_t e = 0; e < 512; ++e)
        if (std::memcmp(&a.cache[16 * e], &b.cache[16 * e], 16) != 0) {
            d.push_back(std::memcmp(&a.cache[16 * e], &b.cache[16 * e], 12) != 0 ? "cache entry" : "cache entry's w");
            break;
        }
    for (size_t k = 0; k < r.parts.size(); ++k)
        if (a.chain[k] != b.chain[k]) {
            d.push_back("chain data");
            break;
        }
    static const char* const kReg[32] = {"zero", "at", "v0", "v1", "a0", "a1", "a2", "a3", "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
                                         "s0",   "s1", "s2", "s3", "s4", "s5", "s6", "s7", "t8", "t9", "k0", "k1", "gp", "sp", "s8", "ra"};
    for (int i = 0; i < 32; ++i)
        if (a.xr[static_cast<size_t>(i)].lo != b.xr[static_cast<size_t>(i)].lo || a.xr[static_cast<size_t>(i)].hi != b.xr[static_cast<size_t>(i)].hi) {
            std::snprintf(nm, sizeof nm, "reg %s", kReg[i]);
            d.push_back(nm);
        }
    if (a.v0 != b.v0) d.push_back("v0 (the next record)");
    ++g_st.checked;
    if (!d.empty()) ++g_st.differ;
    for (const std::string& s : d) ++g_st.what[s];
    if (!d.empty() && g_st.notes < 12) {
        std::string all;
        for (const std::string& s : d) all += " " + s + ";";
        char buf[96];
        std::snprintf(buf, sizeof buf, "record %08x (%zu parts):", r.rec, r.parts.size());
        note(buf + all);
        // (the VU0 memory and the chain bytes that differ, the first few)
        int shown = 0;
        for (int q = 0; q < 256 && shown < 4; ++q)
            if (std::memcmp(&x.mem[16 * static_cast<size_t>(q)], &y.mem[16 * static_cast<size_t>(q)], 16) != 0) {
                uint32_t u[4], w[4];
                std::memcpy(u, &x.mem[16 * static_cast<size_t>(q)], 16);
                std::memcpy(w, &y.mem[16 * static_cast<size_t>(q)], 16);
                char b2[160];
                std::snprintf(b2, sizeof b2, "  vu0 mem %02x: the routine's %08x %08x %08x %08x, the replacement's %08x %08x %08x %08x", q, u[0], u[1], u[2], u[3], w[0], w[1], w[2], w[3]);
                note(b2);
                ++shown;
            }
        for (uint32_t o = 0x3000; o < 0x3800; ++o)
            if (a.spr[o] != b.spr[o]) {
                std::string g, w;
                char b2[200];
                for (uint32_t k = o & ~15u; k < (o & ~15u) + 16; ++k) {
                    std::snprintf(b2, sizeof b2, " %02x", a.spr[k]);
                    g += b2;
                    std::snprintf(b2, sizeof b2, " %02x", b.spr[k]);
                    w += b2;
                }
                const Part& lp = r.parts.back();
                std::snprintf(b2, sizeof b2, "  spr %04x (the last part: %u slots, %zu unique, output %zu bytes at %04x):", o, lp.pk->n_slots, lp.pk->vertices.size(), lp.out.size(),
                              static_cast<unsigned>(0x3000u ^ (0x400u * ((r.parts.size() - 1) & 1))));
                note(b2 + std::string(" the routine's") + g + ", the replacement's" + w);
                break;
            }
        for (int i = 0; i < 32; ++i)
            if (a.xr[static_cast<size_t>(i)].lo != b.xr[static_cast<size_t>(i)].lo) {
                char b2[160];
                std::snprintf(b2, sizeof b2, "  reg %s: the routine's %016llx, the replacement's %016llx", kReg[i], static_cast<unsigned long long>(a.xr[static_cast<size_t>(i)].lo),
                              static_cast<unsigned long long>(b.xr[static_cast<size_t>(i)].lo));
                note(b2);
            }
    }
}

// orig: (none) (testing, RAC3_MRP_SKIN_POISON=1) what the routine leaves that the replacement does not make (the check's
// differences: the registers handed back, VU0's registers) set to garbage: the game must not change (they are dead)
void poison_left() {
    static uint64_t x = 0x9e3779b97f4a7c15ull;
    auto rnd = [&]() {
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        return x;
    };
    for (int i : {1, 3, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 29, 30}) {
        eer::g_xr[i].lo = rnd();
        eer::g_xr[i].hi = rnd();
    }
    VUState& v = vu0::global().st;
    for (int i = 1; i < 32; ++i)
        for (int l = 0; l < 4; ++l) v.vf[static_cast<size_t>(i)].u[l] = static_cast<uint32_t>(rnd() & 0xbf7fffffu);  // (finite floats)
    for (int i = 1; i < 16; ++i) v.vi[static_cast<size_t>(i)] = static_cast<int16_t>(rnd());
    for (int l = 0; l < 4; ++l) v.acc.u[l] = static_cast<uint32_t>(rnd() & 0xbf7fffffu);
    v.q = 1.5f + static_cast<float>(rnd() & 0xff);
}

// ---- (M24) the records with a shadow mesh ----

// orig: (none) the record's parts replaced, then its shadow mesh by the routine's own tail (moby_skin_shadow.h) on the VU0
// registers the routine's tail reads before writing as the routine leaves them: vf25..vf27 VU0's 0xfc..0xfe (the light rows the
// routine's start stores there and its program loads back), vf28..vf31 the record's rows 3, 4, 5, 7 (its start's lqc2, which no
// later instruction writes); returns the next record
uint32_t replace_shadow(Record& r, const eer::Q128& ra) {
    replace(r, ra);
    VUState& v = vu0::global().st;
    for (int k = 0; k < 3; ++k) std::memcpy(&v.vf[static_cast<size_t>(25 + k)], &v.mem[16 * static_cast<size_t>(0xfc + k)], 16);
    std::memcpy(&v.vf[28], ram(r.rec + 0x70), 16);
    std::memcpy(&v.vf[29], ram(r.rec + 0x80), 16);
    std::memcpy(&v.vf[30], ram(r.rec + 0x90), 16);
    std::memcpy(&v.vf[31], ram(r.rec + 0xb0), 16);
    return moby_skin_shadow_tail();
}

// orig: (none) (testing, RAC3_MRP_SKIN_SHADOW=2) the routine and the replacement from the same state, what each leaves compared:
// EE RAM (32 MB), the scratchpad, VU0's data memory, the scratchpad channels' registers, the next record; the replacement's kept
struct WholeSnap {
    std::vector<uint8_t> ram, spr;
    std::array<uint8_t, 4096> vu0mem{};
    std::array<uint32_t, 16> dmac{};
    uint32_t next = 0;
};
void whole_take(WholeSnap& w) {
    w.ram.assign(ee_get_ram_base(), ee_get_ram_base() + 0x02000000u);
    w.spr.assign(spr(), spr() + 0x4000);
    std::memcpy(w.vu0mem.data(), vu0::global().st.mem.data(), 4096);
    static const uint32_t regs[16] = {0x1000d000, 0x1000d010, 0x1000d020, 0x1000d030, 0x1000d080, 0x1000d400, 0x1000d410, 0x1000d420,
                                      0x1000d430, 0x1000d480, 0, 0, 0, 0, 0, 0};
    for (int i = 0; i < 10; ++i) w.dmac[static_cast<size_t>(i)] = hw_read32(regs[i]);
}
eer::TrRet shadow_check(Record& r, const std::function<eer::TrRet()>& run_orig) {
    host::EeRunState st0;
    host::ee_run_save(st0);
    std::vector<uint8_t> ram0(ee_get_ram_base(), ee_get_ram_base() + 0x02000000u), spr0(spr(), spr() + 0x4000);
    WholeSnap a, b;
    const eer::TrRet ro = run_orig();
    whole_take(a);
    a.next = static_cast<uint32_t>(ro.v0);
    std::memcpy(ee_get_ram_base(), ram0.data(), ram0.size());  // (inside a journal: the pages it saved hold these bytes already)
    std::memcpy(spr(), spr0.data(), spr0.size());
    host::ee_run_restore(st0);
    b.next = replace_shadow(r, eer::g_xr[31]);
    whole_take(b);
    ++g_st.shadow_checked;
    std::string d;
    char t[160];
    for (uint32_t o = 0; o < 0x02000000u; o += 16)
        if (std::memcmp(&a.ram[o], &b.ram[o], 16) != 0) {
            uint32_t e = o;
            while (e < 0x02000000u && std::memcmp(&a.ram[e], &b.ram[e], 16) != 0) e += 16;
            std::snprintf(t, sizeof t, " ram %06x..%06x;", o, e);
            d += t;
            o = e;
            if (d.size() > 400) break;
        }
    for (uint32_t o = 0; o < 0x4000; o += 16)
        if (std::memcmp(&a.spr[o], &b.spr[o], 16) != 0) {
            std::snprintf(t, sizeof t, " spr %04x;", o);
            d += t;
            if (d.size() > 600) break;
        }
    for (int q = 0; q < 256; ++q)
        if (std::memcmp(&a.vu0mem[16 * static_cast<size_t>(q)], &b.vu0mem[16 * static_cast<size_t>(q)], 16) != 0) {
            std::snprintf(t, sizeof t, " vu0 mem %02x;", q);
            d += t;
        }
    for (int i = 0; i < 10; ++i)
        if (a.dmac[static_cast<size_t>(i)] != b.dmac[static_cast<size_t>(i)]) {
            std::snprintf(t, sizeof t, " dmac #%d %08x / %08x;", i, a.dmac[static_cast<size_t>(i)], b.dmac[static_cast<size_t>(i)]);
            d += t;
        }
    if (a.next != b.next) {
        std::snprintf(t, sizeof t, " next %08x / %08x;", a.next, b.next);
        d += t;
    }
    if (!d.empty()) {
        ++g_st.shadow_differ;
        std::snprintf(t, sizeof t, "shadow record %08x (%zu parts, shadow %08x):", r.rec, r.parts.size(), r.shadow);
        note(t + d);
    }
    return eer::TrRet{b.next, 0.0f};
}

// ---- the hook ----

// orig: (none) the hook at 0x3f6ff0 (dispatch.h HookFn): one ring record skinned; v0 the next record
eer::TrRet skin_hook(TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0,
                     float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    ++g_st.calls;
    auto run_orig = [&]() { return orig(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19); };
    if (!lv_here()) {  // (level 1, or a level with a map: src/game/level_map.h)
        ++g_st.other_overlay;
        return run_orig();
    }
    if (vu0::running()) {
        ++g_st.vu0_running;
        return run_orig();
    }
    Record r;
    if (!plan(static_cast<uint32_t>(a0), static_cast<uint32_t>(a1), r)) return run_orig();
    if ((g_mode == 6 || g_mode == 7) && r.shadow != 0) return run_orig();  // (M24: the shadow records' check is RAC3_MRP_SKIN_SHADOW=2)
    if (g_mode == 6 || g_mode == 7) {
        Snap s0, so, sr;
        take(s0, r);
        const eer::TrRet ro = run_orig();
        take(so, r);
        so.v0 = ro.v0;
        if (vu0::running()) note("VU0 still running after the routine");
        put_back(s0, r);
        replace(r, eer::g_xr[31]);
        take(sr, r);
        sr.v0 = r.next;
        compare(so, sr, r);
        if (g_mode == 6) {
            put_back(so, r);
            return ro;
        }
        ++g_st.replaced;
        return eer::TrRet{r.next, f0};
    }
    if (!g_on) return run_orig();
    if (r.shadow != 0) {  // (M24)
        if (g_shadow == 2) {
            const eer::TrRet t = shadow_check(r, run_orig);
            ++g_st.shadow_replaced;
            return eer::TrRet{t.v0, f0};
        }
        const uint32_t next = replace_shadow(r, eer::g_xr[31]);
        ++g_st.shadow_replaced;
        return eer::TrRet{next, f0};
    }
    static const bool poison = std::getenv("RAC3_MRP_SKIN_POISON") != nullptr;
    static const bool timing = std::getenv("RAC3_MRP_SKIN_TIME") != nullptr;
    const auto t_0 = timing ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    replace(r, eer::g_xr[31]);
    if (timing) g_st.ns_replaced += static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t_0).count());
    if (poison) poison_left();
    ++g_st.replaced;
    return eer::TrRet{r.next, f0};
}

}  // namespace

// orig: (none)
void moby_skin_install() {
    g_mode = moby_mode();
    const char* e = std::getenv("RAC3_MRP_MOBY_SKIN");
    const bool want = e == nullptr || std::atoi(e) != 0;
    if (const char* sh = std::getenv("RAC3_MRP_SKIN_SHADOW")) g_shadow = std::atoi(sh);
    g_on = want && (g_mode == 1 || g_mode == 3 || g_mode == 4 || g_mode == 5 || g_mode == 7);
    if (!g_on && g_mode != 6) return;
    dispatch_set_hook(kSkin, &skin_hook);
    std::fprintf(stderr, "[mrp skin] on (mode %d): the moby skinning (0x3f6ff0) %s\n", g_mode,
                 g_mode == 6 ? "checked against its replacement (the routine's results kept)" : g_mode == 7 ? "replaced, checked against the routine at every record" : "replaced by its CPU reference");
}

// orig: (none)
void moby_skin_report() {
    if (!g_on && g_mode != 6) return;
    const Stats& s = g_st;
    auto u = [](uint64_t v) { return static_cast<unsigned long long>(v); };
    std::fprintf(stderr, "[mrp skin] %llu calls: %llu replaced; the routine ran for %llu with a shadow mesh, %llu not decoded, %llu with VU0 running, %llu in another overlay\n",
                 u(s.calls), u(s.replaced), u(s.shadow), u(s.undecoded), u(s.vu0_running), u(s.other_overlay));
    if (g_simd_checked != 0) std::fprintf(stderr, "[mrp skin] the SSE reference: %llu parts checked, %llu differ\n", u(g_simd_checked), u(g_simd_differ));
    if (g_memo_hits + g_memo_misses != 0)
        std::fprintf(stderr, "[mrp skin] the parts' memo: %llu hits, %llu misses; checked %llu, %llu differ\n", u(g_memo_hits), u(g_memo_misses), u(g_memo_checked),
                     u(g_memo_differ));
    if (g_rec_hits + g_rec_misses != 0)
        std::fprintf(stderr, "[mrp skin] the records' memo: %llu hits, %llu misses; checked %llu, %llu differ\n", u(g_rec_hits), u(g_rec_misses), u(g_rec_checked),
                     u(g_rec_differ));
    if (s.shadow_replaced != 0 || s.shadow_checked != 0)
        std::fprintf(stderr, "[mrp skin] shadow meshes: %llu records replaced (the parts by the reference, the mesh by the routine's tail); checked %llu, %llu differ\n",
                     u(s.shadow_replaced), u(s.shadow_checked), u(s.shadow_differ));
    if (s.ns_replaced > 0) std::fprintf(stderr, "[mrp skin] the replacement: %.1f us a record\n", s.ns_replaced / 1000.0 / static_cast<double>(std::max<uint64_t>(s.replaced, 1)));
    if (g_mode == 6 || g_mode == 7) {
        std::string w;
        for (const auto& [k, n] : s.what) w += " " + k + " x" + std::to_string(n) + ";";
        std::fprintf(stderr, "[mrp skin] check: %llu records, %llu differ:%s\n", u(s.checked), u(s.differ), w.empty() ? " nothing" : w.c_str());
    }
}

}  // namespace rac3::mrpm
