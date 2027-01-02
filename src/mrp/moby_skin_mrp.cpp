// See moby_skin_mrp.h.
#include <mrp/moby_skin_mrp.h>
#include <game/level_map.h>
#include <mrp/mrp_asset_check.h>

#include <mrp/moby_mrp.h>
#include <perf/pose.h>
#include <perf/skin_batch.h>
#include <game/dispatch.h>
#include <game/ovl/moby_skin_shadow.h>
#include <host/ee_run_state.h>
#include <runtime/kernel/ee_hw.h>
#include <runtime/kernel/ee_kernel.h>

#include <runtime/kernel/ee_memory.h>
#include <runtime/vu/vu0.h>
#include <runtime/vu/vu_native.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cfenv>
#include <condition_variable>
#include <mutex>
#include <thread>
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

#include <platform/platform.h>
#include <immintrin.h>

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

// the parts' data decoded (decoded), by address and size
struct Decoded {
    std::vector<uint8_t> bytes;
    std::shared_ptr<const SkinPacket> pk;
};
std::unordered_map<uint64_t, Decoded> g_decoded;
int g_decoded_level = -1;             // (the level they are of)
constexpr size_t kDecodedMost = 16384;
uint64_t g_freed_times = 0, g_freed_parts = 0, g_freed_bytes = 0;  // (the report's)
void infos_clear();  // (the records' analysis, kept by the decoded parts: below)

// orig: (none) the parts decoded on another level freed, or all of them when too many (the jobs in flight hold theirs)
void decoded_trim() {
    const int level = rd<int32_t>(ram(0x1685e8), 0);  // (the LEVEL header's)
    if (level == g_decoded_level && g_decoded.size() <= kDecodedMost) return;
    g_decoded_level = level;
    if (!g_decoded.empty()) ++g_freed_times, g_freed_parts += g_decoded.size();
    for (const auto& [k, d] : g_decoded) {
        g_freed_bytes += sizeof k + sizeof d + d.bytes.capacity();
        if (d.pk != nullptr) g_freed_bytes += sizeof *d.pk + d.pk->matrix_transfers.capacity() * 2 + d.pk->vertices.capacity() * sizeof(SkinVertex) + d.pk->duplicates.capacity() * 2;
    }
    std::unordered_map<uint64_t, Decoded>().swap(g_decoded);
    infos_clear();
}

// orig: (none) (M25) a part's vertex data decoded (skin_decode), kept by its address and size with its bytes: decoded again only
// when those bytes changed (nullptr: not one skin_decode decodes)
std::shared_ptr<const SkinPacket> decoded(uint32_t vd, uint32_t qwc) {
    const uint8_t* p = ram(vd);
    const size_t n = 16 * static_cast<size_t>(qwc);
    Decoded& e = g_decoded[(static_cast<uint64_t>(vd) << 8) | qwc];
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
    decoded_trim();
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
    static SkinState* const st0 = new SkinState;  // (M28d: kept, not allocated a record)
    *st0 = st;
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
    // (M28d: one state kept and reused, its marks cleared: the same contents as a new one's once loaded below)
    static SkinState* const st = new SkinState;
    st->written.fill(false);
    st->cache_written.fill(false);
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
        std::memcpy(ob, pt.out.data(), std::min<size_t>(pt.out.size(), static_cast<size_t>(s + 0x4000 - ob)));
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
// (M43, testing: RAC3_SKIN_SHADOW_POISON) VU0's registers made up (finite floats, a fixed sequence): 1 after the tail (what it leaves
// is read by nothing after it, if the RAM hashes stay the run's without it), 2 before it, all but vf0 and vf25..vf31 (the tail reads
// no other register before writing it); vf, vi, ACC, Q, I, R, P and the flags; 3: the scratchpad's 0x2000..0x37ff filled before it;
// 4: its 0x1c00..0x3fff filled after it; 5: the DMAC's interrupt mask for channels 8 and 9 counted
void shadow_poison(VUState& v, bool before) {
    static uint64_t x = 0x9e3779b97f4a7c15ull;
    auto rnd = [&]() {
        x ^= x << 13, x ^= x >> 7, x ^= x << 17;
        return x;
    };
    auto fl = [&]() { return static_cast<uint32_t>(rnd() & 0xbf7fffffu); };  // (finite floats)
    for (int i = 1; i < 32; ++i) {
        if (before && i >= 25) continue;
        for (int l = 0; l < 4; ++l) v.vf[static_cast<size_t>(i)].u[l] = fl();
    }
    for (int i = 1; i < 16; ++i) v.vi[static_cast<size_t>(i)] = static_cast<int16_t>(rnd());
    for (int l = 0; l < 4; ++l) v.acc.u[l] = fl();
    const uint32_t f4[4] = {fl(), fl(), fl(), fl()};
    std::memcpy(&v.q, &f4[0], 4), std::memcpy(&v.i, &f4[1], 4), std::memcpy(&v.r, &f4[2], 4), std::memcpy(&v.p, &f4[3], 4);
    v.macflag = static_cast<uint32_t>(rnd()) & 0xffffu, v.statusflag = static_cast<uint32_t>(rnd()) & 0xfffu, v.clipflag = static_cast<uint32_t>(rnd()) & 0xffffffu;
    v.mac_visible = static_cast<uint32_t>(rnd()) & 0xffffu, v.status_visible = static_cast<uint32_t>(rnd()) & 0xfffu, v.clip_visible = static_cast<uint32_t>(rnd()) & 0xffffffu;
}
uint32_t replace_shadow(Record& r, const eer::Q128& ra) {
    static const int poison = std::getenv("RAC3_SKIN_SHADOW_POISON") ? std::atoi(std::getenv("RAC3_SKIN_SHADOW_POISON")) : 0;
    replace(r, ra);
    VUState& v = vu0::global().st;
    for (int k = 0; k < 3; ++k) std::memcpy(&v.vf[static_cast<size_t>(25 + k)], &v.mem[16 * static_cast<size_t>(0xfc + k)], 16);
    std::memcpy(&v.vf[28], ram(r.rec + 0x70), 16);
    std::memcpy(&v.vf[29], ram(r.rec + 0x80), 16);
    std::memcpy(&v.vf[30], ram(r.rec + 0x90), 16);
    std::memcpy(&v.vf[31], ram(r.rec + 0xb0), 16);
    if (poison == 2) shadow_poison(v, true);
    if (poison == 3) std::memset(spr() + 0x2000, 0x5a, 0x1800);  // (the buffers the tail fills: what the parts left there not read)
    const uint32_t next = moby_skin_shadow_tail();
    if (poison == 1) shadow_poison(v, false);
    if (poison == 4) std::memset(spr() + 0x1c00, 0x5a, 0x2400);  // (what the tail leaves on the scratchpad not read after it)
    if (poison == 5) {  // (the DMAC's interrupt mask for the scratchpad's channels while the loops run: counted)
        static uint64_t n = 0, on = 0;
        ++n;
        if ((kernel_dmac_mask() & 0x300u) != 0) ++on;
        if ((n & (n - 1)) == 0) std::fprintf(stderr, "[mrp skin] (M43) shadow tails %llu, with the scratchpad channels' interrupts enabled %llu\n", (unsigned long long)n, (unsigned long long)on);
    }
    return next;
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

// ---- (M28d) the records' skinning on worker threads (RAC3_PERF_SKIN_THREAD) ----
//
// Inside one loop of 0x43e998 (perf/skin_batch.h: the hand port marks it) the game's thread runs, between the records' skinning,
// only the poses 0x439e00. A pose writes the joints (the scratchpad from 0), its toSPR chain's tags in the work area's last
// quadwords (work + 0x1fc0..: vertex cache entries 508..511) and its toSPR transfer's data (the scratchpad from 0x2000 to the
// transfer's end, D9 SADR afterwards; up to 0x37c0 measured); it reads no VU0 data memory, no output buffer and no part of the
// chain (its code: no VCALLMS, no VIF0, the toSPR chain only). So a record's skinning (the CPU reference: a function of its
// parts' vertex data, the joints it names, VU0's rows and the cache entries it reads before writing them, the light rows, the
// flat colour, the normal table) is worked out on a worker while the next records are posed, and what it writes is written at
// the loop's end, in the records' order: VU0's 0xfb..0xff then the rows it wrote, the parts' chain data and the output buffers
// 0x3000 / 0x3400 (the scratchpad's bytes the poses' transfers wrote after a record's output keep the transfer's: each pose's
// transfer is replayed as a mask over them) and the vertex cache's entries it wrote. The poses use the cache's 8 KB as their scratch
// too (their own rows from the work area's start, their lists in the entries' last words, their tags at + 0x1fc0), after a record's
// writes: so the entries a pending record will write hold sentinel words from its call on, and at the loop's end a word still
// holding its sentinel takes the last such record's value, one a pose wrote since keeps the pose's. Memory, the scratchpad and VU0
// are then what the records skinned in place leave (the RAM hash every frame the same; the check `=2` compares the rest).
// What the game's thread still does at a record: its plan (decoded parts), the record's copy, the input buffers and the variables on the scratchpad, VU0's 0xfb..0xff (as the routine leaves
// them at once), and the inputs copied for the worker. A record runs in place (the loop's pending records written first) when it
// has a shadow mesh (the routine's tail reads what the parts leave), when it reads a row or a cache entry a pending record writes,
// when a part's output would reach the normal table (0x3800), or outside a loop. RAC3_PERF_SKIN_THREAD=0: every record in place as
// before (replace); =1 (the default) the workers; =2 the check: every record also skinned in place (its results kept), the workers'
// results and the writes they would make compared with memory at the loop's end. RAC3_PERF_SKIN_THREADS=n workers (2; 0: the jobs
// run at once on the game's thread, each written at once: the lighter path alone).

struct RecInfo {  // (by the parts' decoded data alone)
    std::vector<uint8_t> joint_ids, row_ids, rows_w;  // the joints named, VU0's rows read before written, the rows written
    std::vector<uint16_t> cache_ids, cache_w;         // the cache entries read before written, those written
    std::array<uint64_t, 4> rows_w_bits{}, row_ids_bits{};
    std::array<uint64_t, 8> cache_w_bits{}, cache_ids_bits{};
    std::vector<uint32_t> out_size;  // per part: its output's bytes (colours, then positions, each padded to a quadword)
    bool overflow = false;           // (a part's output past 0x3800 in its buffer, or a cache entry from 508 on written: the pose's tags)
};
using Normals = std::array<uint8_t, 0x800>;

struct Result {
    std::vector<std::vector<uint8_t>> out;  // per part
    std::vector<int32_t> wext_at;           // per part: the scratchpad address of the last slot's w past its block (-1 none)
    std::vector<std::array<uint8_t, 2>> wext;
    std::vector<std::array<float, 4>> rows;      // RecInfo::rows_w's order
    std::vector<std::array<uint8_t, 12>> cache;  // RecInfo::cache_w's order: position (8 bytes), colour
};

struct JMemo {  // a record's result kept by its inputs
    std::vector<std::shared_ptr<const SkinPacket>> pk;
    std::vector<uint32_t> w0;
    std::vector<float> joints;
    std::vector<std::array<float, 4>> rows0;
    std::vector<std::array<uint8_t, 12>> cache0;
    std::shared_ptr<const Normals> normals;
    std::array<uint8_t, 132> light{};
    std::shared_ptr<const Result> res;
    uint64_t used = 0;
};

struct Job {
    std::vector<std::shared_ptr<const SkinPacket>> pk;
    std::vector<uint32_t> w0, w1, qwc;
    std::shared_ptr<const RecInfo> info;
    std::vector<float> joints;  // 16 a joint, RecInfo::joint_ids' order
    std::array<uint8_t, 132> light{};  // the 8 light rows (+0x40), the flat colour (+0xac)
    std::shared_ptr<const Normals> normals;
    std::vector<std::array<float, 4>> rows0;
    std::vector<std::array<uint8_t, 12>> cache0;
    std::array<uint8_t, 0x50> fbff{};  // VU0's 0xfb..0xff as the record's call leaves them (0xff: its low 8 bytes)
    uint32_t work = 0;
    std::shared_ptr<const Result> res;
    bool hit = false;
    std::atomic<int> state{0};  // 0 waiting, 1 taken, 2 done
    // (the check: the in-place results, to compare)
    std::vector<std::vector<uint8_t>> ref_out;
};

struct Event {
    int job = -1;      // a record's results (its index), or a pose:
    uint32_t hi = 0;   // its transfer: the scratchpad [0x2000, hi) written
};

int g_jmode = -1, g_jthreads = 2;
// (the vertex cache's entries a pending record will write hold these words until the loop's end: a word still holding its
// sentinel then was not written by a pose since, and takes the record's value)
constexpr uint32_t kSentinel[3] = {0x7fa5c3e1u, 0x7fb4d2f0u, 0x7f96e1c3u};
bool g_batch = false;
uint32_t g_batch_work = 0;
std::vector<std::unique_ptr<Job>> g_jobs;  // (reused)
size_t g_njobs = 0;
std::vector<Event> g_events;
std::array<uint64_t, 4> g_pend_rows{};
std::array<uint64_t, 8> g_pend_cache{};
std::shared_ptr<const Normals> g_normals;
std::unordered_map<uint64_t, std::vector<std::pair<std::vector<std::shared_ptr<const SkinPacket>>, std::shared_ptr<const RecInfo>>>> g_infos;
void infos_clear() { g_infos.clear(); }
std::vector<std::array<std::unique_ptr<JMemo>, 4>> g_jmemo;
uint64_t g_jmemo_clock = 0;
struct JStats {
    uint64_t jobs = 0, hits = 0, inline_shadow = 0, inline_dep = 0, inline_overflow = 0, inline_foreign = 0, syncs = 0, helped = 0, by_workers = 0;
    double wait_ns = 0, sync_ns = 0;
    uint64_t with_cache_ids = 0, with_row_ids = 0, shadow_foreign = 0, cache_by_pose = 0;
    uint64_t chk_loops = 0, chk_jobs = 0, chk_out_differ = 0, chk_vu0_differ = 0, chk_chain_differ = 0, chk_cache_differ = 0, chk_spr_differ = 0, chk_pose_outside = 0;
} g_js;

// orig: (none)
template <size_t N>
bool bits_meet(const std::array<uint64_t, N>& a, const std::array<uint64_t, N>& b) {
    for (size_t i = 0; i < N; ++i)
        if ((a[i] & b[i]) != 0) return true;
    return false;
}

// orig: (none) the parts' analysis (rec_reads' walk, the cache's reads and writes too), kept by the decoded parts
std::shared_ptr<const RecInfo> rec_info(const Record& r) {
    uint64_t h = 0x9e3779b97f4a7c15ull ^ r.parts.size();
    for (const Part& pt : r.parts) h = (h ^ reinterpret_cast<uintptr_t>(pt.pk.get())) * 0xff51afd7ed558ccdull, h ^= h >> 31;
    auto& b = g_infos[h];
    for (const auto& [k, v] : b) {
        if (k.size() != r.parts.size()) continue;
        bool same = true;
        for (size_t i = 0; i < k.size() && same; ++i) same = k[i] == r.parts[i].pk;
        if (same) return v;
    }
    auto ri = std::make_shared<RecInfo>();
    std::array<bool, 256> wrote{}, taken{}, jt{};
    std::array<bool, 512> cw{}, ct{};
    auto joint = [&](uint8_t j) {
        if (!jt[j]) jt[j] = true, ri->joint_ids.push_back(j);
    };
    auto store = [&](uint8_t at) {
        for (int k = 0; k < 4; ++k) wrote[static_cast<uint8_t>(at + k)] = true;
    };
    auto read = [&](uint8_t at) {
        for (int k = 0; k < 4; ++k) {
            const uint8_t row = static_cast<uint8_t>(at + k);
            if (wrote[row] || taken[row]) continue;
            taken[row] = true;
            ri->row_ids.push_back(row);
        }
    };
    for (size_t k = 0; k < r.parts.size(); ++k) {
        const SkinPacket& p = *r.parts[k].pk;
        for (const auto& mt : p.matrix_transfers) joint(mt[0]), store(mt[1]);
        for (const SkinVertex& sv : p.vertices) {
            if (sv.kind == SkinKind::Single) {
                joint(sv.joint);
                store(sv.store);
                read(sv.src[0]);
            } else {
                if (sv.kind == SkinKind::TwoWay) joint(sv.joint), store(sv.store);
                read(sv.src[0]);
                read(sv.src[1]);
                if (sv.kind == SkinKind::ThreeWay) read(sv.src[2]);
                store(sv.blend_store);
            }
            cw[sv.cache_index] = true;
            if (sv.cache_index >= 508) ri->overflow = true;
        }
        for (const uint16_t d : p.duplicates) {
            const uint16_t e = d & 0x1ff;
            if (!cw[e] && !ct[e]) ct[e] = true, ri->cache_ids.push_back(e);
        }
        const uint32_t n = p.n_slots, sz = static_cast<uint32_t>((n * 4 + 15) / 16 * 16 + (n * 6 + 15) / 16 * 16);
        ri->out_size.push_back(sz);
        if ((0x3000u ^ (0x400u * (k & 1))) + sz > 0x3800u) ri->overflow = true;
    }
    for (int q = 0; q < 256; ++q)
        if (wrote[static_cast<size_t>(q)]) ri->rows_w.push_back(static_cast<uint8_t>(q)), ri->rows_w_bits[q >> 6] |= 1ull << (q & 63);
    for (const uint8_t q : ri->row_ids) ri->row_ids_bits[q >> 6] |= 1ull << (q & 63);
    for (int e = 0; e < 512; ++e)
        if (cw[static_cast<size_t>(e)]) ri->cache_w.push_back(static_cast<uint16_t>(e)), ri->cache_w_bits[e >> 6] |= 1ull << (e & 63);
    for (const uint16_t e : ri->cache_ids) ri->cache_ids_bits[e >> 6] |= 1ull << (e & 63);
    if (g_infos.size() > 65536) g_infos.clear();  // (a bound; the analysis is made again)
    std::vector<std::shared_ptr<const SkinPacket>> key;
    for (const Part& pt : r.parts) key.push_back(pt.pk);
    std::shared_ptr<const RecInfo> out = ri;
    g_infos[h].emplace_back(std::move(key), out);
    return out;
}

// orig: (none) a job's skinning (any thread: the game thread's float environment, the reference's code as replace runs it)
void run_job(Job& j) {
    struct Local {
        SkinState st;
        float joints[128][16];
        std::vector<std::array<int16_t, 4>> pos;
        std::vector<std::array<uint8_t, 4>> rgba;
    };
    thread_local std::unique_ptr<Local> lp;
    if (!lp) lp = std::make_unique<Local>();
    Local& L = *lp;
    const RecInfo& ri = *j.info;
    SkinInput in;
    for (size_t k = 0; k < ri.joint_ids.size(); ++k)
        if (ri.joint_ids[k] < 128) std::memcpy(L.joints[ri.joint_ids[k]], &j.joints[16 * k], 64);  // (from 128 on: the reference's zeros)
    in.joints = L.joints;
    in.joint_count = 0x2000 / 0x40;
    std::memcpy(in.light, j.light.data(), 128);
    std::memcpy(in.flat, j.light.data() + 128, 4);
    in.normal_table = reinterpret_cast<const float(*)[2]>(j.normals->data());
    SkinState& st = L.st;
    st.written.fill(false);
    st.cache_written.fill(false);
    for (size_t k = 0; k < ri.row_ids.size(); ++k) st.vu0[ri.row_ids[k]] = j.rows0[k];
    for (size_t k = 0; k < ri.cache_ids.size(); ++k) {
        std::memcpy(st.cache_pos[ri.cache_ids[k]].data(), j.cache0[k].data(), 8);
        std::memcpy(st.cache_rgba[ri.cache_ids[k]].data(), j.cache0[k].data() + 8, 4);
    }
    auto res = std::make_shared<Result>();
    res->out.resize(j.pk.size());
    res->wext_at.assign(j.pk.size(), -1);
    res->wext.resize(j.pk.size());
    for (size_t k = 0; k < j.pk.size(); ++k) {
        const SkinPacket& p = *j.pk[k];
        skin_ref(p, in, st, L.pos, L.rgba);
        pack_output(L.pos, L.rgba, p.vertices.size(), res->out[k]);
        // (replace's store of the last slot's w past the block)
        const size_t n = L.pos.size(), cb = (n * 4 + 15) & ~size_t{15}, at = cb + 6 * (n - 1);
        const bool wide = n - 1 >= p.vertices.size() || ((6 * (n - 1) + 6) & 7) != 0;
        const uint32_t ob = 0x3000u ^ (0x400u * (k & 1));
        if (n > 0 && wide && at + 8 > res->out[k].size() && ob + at + 8 <= 0x3800u) {
            res->wext_at[k] = static_cast<int32_t>(ob + at + 6);
            std::memcpy(res->wext[k].data(), &L.pos[n - 1][3], 2);
        }
    }
    res->rows.resize(ri.rows_w.size());
    for (size_t k = 0; k < ri.rows_w.size(); ++k) res->rows[k] = st.vu0[ri.rows_w[k]];
    res->cache.resize(ri.cache_w.size());
    for (size_t k = 0; k < ri.cache_w.size(); ++k) {
        std::memcpy(res->cache[k].data(), st.cache_pos[ri.cache_w[k]].data(), 8);
        std::memcpy(res->cache[k].data() + 8, st.cache_rgba[ri.cache_w[k]].data(), 4);
    }
    j.res = std::move(res);
}

// ---- the workers ----
struct FEnv {
    std::fenv_t env{};
    unsigned csr = 0;
};
struct SkinPool {
    std::vector<std::thread> th;
    std::mutex m;
    std::condition_variable cv;
    std::atomic<uint64_t> ticket{0}, published{0};  // (epoch << 32) | the next job to take / the jobs published
    std::atomic<bool> open{false};
    std::atomic<int> sleepers{0};
    bool quit = false;
    FEnv env;
    std::atomic<uint32_t> env_epoch{0};
    std::vector<Job*> q;
    // (M43, RAC3_PERF_SKIN_FREE) the records' memo entries pushed out and the jobs' results let go, handed over at each loop's end:
    // freed by a worker while the loops are closed (by the game's thread before: 4-5 % of the skinning's time there)
    std::vector<std::unique_ptr<JMemo>> dead_memo;
    std::vector<std::shared_ptr<const Result>> dead_res;
};
SkinPool& g_pool = *new SkinPool;  // (never destroyed: its threads wait on it until the process ends)
bool skin_free_on() {
    static const bool on = std::getenv("RAC3_PERF_SKIN_FREE") == nullptr || std::atoi(std::getenv("RAC3_PERF_SKIN_FREE")) != 0;
    return on;
}
std::vector<std::unique_ptr<JMemo>> g_dead_memo;  // (the game's thread's, until the loop's end)
std::vector<std::shared_ptr<const Result>> g_dead_res;
// orig: (none) what the loop let go handed to the workers (their next idle moment frees it)
void dead_hand_over() {
    if (g_dead_memo.empty() && g_dead_res.empty()) return;
    {
        std::lock_guard<std::mutex> lk(g_pool.m);
        for (auto& e : g_dead_memo) g_pool.dead_memo.push_back(std::move(e));
        for (auto& e : g_dead_res) g_pool.dead_res.push_back(std::move(e));
    }
    g_dead_memo.clear();
    g_dead_res.clear();
    g_pool.cv.notify_one();
}
// orig: (none) (a worker) what was handed over freed, outside the lock; the lock held by the caller's `lk`, given back held
void dead_free(std::unique_lock<std::mutex>& lk) {
    while (!g_pool.dead_memo.empty() || !g_pool.dead_res.empty()) {
        std::vector<std::unique_ptr<JMemo>> m;
        std::vector<std::shared_ptr<const Result>> r;
        m.swap(g_pool.dead_memo);
        r.swap(g_pool.dead_res);
        lk.unlock();
        m.clear();
        r.clear();
        lk.lock();
    }
}

// orig: (none) takes and runs a published job; false when none is waiting
bool pool_take_one(uint64_t& done_by_me) {
    uint64_t t = g_pool.ticket.load(std::memory_order_acquire);
    const uint64_t p = g_pool.published.load(std::memory_order_acquire);
    if ((t >> 32) != (p >> 32) || (t & 0xffffffffu) >= (p & 0xffffffffu)) return false;
    if (!g_pool.ticket.compare_exchange_strong(t, t + 1, std::memory_order_acq_rel)) return true;  // (another took it: look again)
    Job* j = g_pool.q[t & 0xffffffffu];
    j->state.store(1, std::memory_order_relaxed);
    run_job(*j);
    j->state.store(2, std::memory_order_release);
    ++done_by_me;
    return true;
}
void pool_worker(int index) {
    char nm[16];
    std::snprintf(nm, sizeof nm, "rac3-skin%d", index);
    platform::set_thread_name(nm);
    platform::place_thread(platform::ThreadKind::Skin);  // (M39: its cores, RAC3_PERF_AFFINITY)
    uint32_t env_seen = 0;
    uint64_t mine = 0;
    constexpr int kSpin = 2000;  // (pauses, about 0.1 ms, before sleeping)
    int idle = 0;
    for (;;) {
        if (!g_pool.open.load(std::memory_order_acquire)) {
            std::unique_lock<std::mutex> lk(g_pool.m);
            dead_free(lk);
            ++g_pool.sleepers;
            g_pool.cv.wait(lk, [] { return g_pool.quit || g_pool.open.load(std::memory_order_acquire) || !g_pool.dead_memo.empty() || !g_pool.dead_res.empty(); });
            --g_pool.sleepers;
            if (g_pool.quit) return;
            if (!g_pool.open.load(std::memory_order_acquire)) continue;  // (woken to free: back to the top)
        }
        const uint32_t e = g_pool.env_epoch.load(std::memory_order_acquire);
        if (e != env_seen) {
            std::lock_guard<std::mutex> lk(g_pool.m);
            std::fesetenv(&g_pool.env.env);
            _mm_setcsr(g_pool.env.csr);
            env_seen = g_pool.env_epoch.load(std::memory_order_relaxed);
        }
        if (pool_take_one(mine)) {
            idle = 0;
            continue;
        }
        if (++idle < kSpin) {
            _mm_pause();
            continue;
        }
        // (nothing to take for a while: asleep until a job is published or the loop closes - not spinning beside the game's thread)
        idle = 0;
        const uint64_t seen = g_pool.published.load();
        std::unique_lock<std::mutex> lk(g_pool.m);
        ++g_pool.sleepers;
        g_pool.cv.wait(lk, [&] { return g_pool.quit || !g_pool.open.load() || g_pool.published.load() != seen; });
        --g_pool.sleepers;
        if (g_pool.quit) return;
    }
}
void pool_start() {
    if (!g_pool.q.empty() || g_jthreads <= 0) return;
    g_pool.q.resize(4096);
    for (int i = 0; i < g_jthreads; ++i) {
        g_pool.th.emplace_back(pool_worker, i);
        g_pool.th.back().detach();
    }
}

// orig: (none) the queue emptied (no job left to take: every one taken is done)
void pool_new_epoch() {
    const uint64_t ep = (g_pool.published.load() >> 32) + 1;
    g_pool.published.store(ep << 32, std::memory_order_release);
    g_pool.ticket.store(ep << 32, std::memory_order_release);
}

// orig: (none) the loop opens: the workers take the game's thread's float environment and wake
void jobs_open(uint32_t work) {
    g_batch = true;
    g_batch_work = work;
    g_njobs = 0;
    g_events.clear();
    g_pend_rows.fill(0);
    g_pend_cache.fill(0);
    if (g_jthreads <= 0 || g_jmode == 0) return;
    pool_start();
    FEnv e;
    std::fegetenv(&e.env);
    e.csr = _mm_getcsr();
    {
        std::lock_guard<std::mutex> lk(g_pool.m);
        if (std::memcmp(&e, &g_pool.env, sizeof e) != 0) {
            g_pool.env = e;
            g_pool.env_epoch.fetch_add(1, std::memory_order_release);
        }
        pool_new_epoch();
        g_pool.open.store(true, std::memory_order_release);
    }
    g_pool.cv.notify_all();
}

// orig: (none) the game's thread waits for the loop's jobs (running those not taken yet)
void jobs_wait() {
    const auto t0 = std::chrono::steady_clock::now();
    uint64_t mine = 0;
    if (g_jthreads > 0) {
        while (pool_take_one(mine)) {
        }
        for (size_t i = 0; i < g_njobs; ++i)
            while (g_jobs[i]->state.load(std::memory_order_acquire) != 2) _mm_pause();
    }
    g_js.helped += mine;
    g_js.wait_ns += static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
}

// orig: (none) the memo's bucket of a record's parts
std::array<std::unique_ptr<JMemo>, 4>& jmemo_bucket(const Job& j) {
    if (g_jmemo.empty()) g_jmemo.resize(1024);
    uint64_t h = 0x9e3779b97f4a7c15ull ^ j.w0.size();
    for (const uint32_t w : j.w0) h = (h ^ w) * 0xff51afd7ed558ccdull, h ^= h >> 31;
    return g_jmemo[h & 1023];
}
// orig: (none) the result of a record with these inputs, kept (nullptr: none)
std::shared_ptr<const Result> jmemo_find(const Job& j) {
    for (auto& e : jmemo_bucket(j)) {
        if (!e || e->pk.size() != j.pk.size() || e->normals != j.normals) continue;
        bool same = e->w0 == j.w0;
        for (size_t k = 0; k < j.pk.size() && same; ++k) same = e->pk[k] == j.pk[k];  // (the same decoded data: the same bytes, decoded())
        // (bit for bit: the floats' == would take -0 for +0 and, under DAZ, any denormal for 0)
        same = same && e->light == j.light && e->cache0 == j.cache0 && e->joints.size() == j.joints.size() && e->rows0.size() == j.rows0.size() &&
               std::memcmp(e->joints.data(), j.joints.data(), 4 * j.joints.size()) == 0 && std::memcmp(e->rows0.data(), j.rows0.data(), 16 * j.rows0.size()) == 0;
        if (!same) continue;
        e->used = ++g_jmemo_clock;
        return e->res;
    }
    return nullptr;
}
// orig: (none) a job's result kept (its inputs moved into the memo)
void jmemo_keep(Job& j) {
    auto& b = jmemo_bucket(j);
    std::unique_ptr<JMemo>* slot = &b[0];
    for (auto& e : b) {
        if (!e) {
            slot = &e;
            break;
        }
        if (e->used < (*slot)->used) slot = &e;
    }
    if (*slot && !g_pool.th.empty() && skin_free_on()) g_dead_memo.push_back(std::move(*slot));  // (M43: freed by a worker)
    auto e = std::make_unique<JMemo>();
    e->pk = j.pk;
    e->w0 = j.w0;
    e->joints = j.joints;
    e->rows0 = j.rows0;
    e->cache0 = j.cache0;
    e->normals = j.normals;
    e->light = j.light;
    e->res = j.res;
    e->used = ++g_jmemo_clock;
    *slot = std::move(e);
}

// orig: (none) the loop's pending records written (or, the check, compared with what memory holds), in their order
void jobs_sync() {
    if (g_events.empty()) return;
    const auto t0 = std::chrono::steady_clock::now();
    jobs_wait();
    if (g_jthreads > 0 && !g_pool.q.empty()) pool_new_epoch();
    ++g_js.syncs;
    const bool check = g_jmode == 2;
    VUState& v0 = vu0::global().st;
    uint8_t* s = spr();
    // the output buffers' bytes: the records' outputs over the poses' transfers, in order (a mask of the bytes a record wrote last)
    static std::array<uint8_t, 0x1000> img;
    static std::array<uint8_t, 0x1000> mask;
    mask.fill(0);
    bool any_spr = false;
    // the vertex cache's bytes likewise: the records' entries over the poses' own rows (the work area from its start)
    static std::array<uint8_t, 0x2000> cimg;
    static std::array<uint8_t, 0x2000> cmask;
    cmask.fill(0);
    uint32_t cwork = 0;
    // (the check: the writes made on copies, compared with memory)
    static std::vector<uint8_t> vcopy;
    if (check) vcopy.assign(v0.mem.begin(), v0.mem.begin() + 4096);
    uint8_t* vm = check ? vcopy.data() : v0.mem.data();
    for (const Event& ev : g_events) {
        if (ev.job < 0) {
            const uint32_t lo = 0x3000, hi = std::min<uint32_t>(ev.hi, 0x4000);
            if (hi > lo) std::memset(mask.data(), 0, hi - lo);
            continue;
        }
        Job& j = *g_jobs[static_cast<size_t>(ev.job)];
        const RecInfo& ri = *j.info;
        const Result& res = *j.res;
        std::memcpy(vm + 16 * 0xfb, j.fbff.data(), 0x48);
        for (size_t k = 0; k < ri.rows_w.size(); ++k) std::memcpy(vm + 16 * static_cast<size_t>(ri.rows_w[k]), res.rows[k].data(), 16);
        for (size_t k = 0; k < j.pk.size(); ++k) {
            {  // (the part's input buffer, written at the record: the scratchpad holds it where no later output was written)
                const uint32_t i0 = 0x2000u ^ (0x800u * (k & 1)), i1 = i0 + 16 * j.qwc[k];
                if (i1 > 0x3000) std::memset(mask.data() + (std::max<uint32_t>(i0, 0x3000) - 0x3000), 0, std::min<uint32_t>(i1, 0x4000) - std::max<uint32_t>(i0, 0x3000));
            }
            const uint32_t a = j.w1[k] & 0x1ffffff0u;
            const std::vector<uint8_t>& o = res.out[k];
            if (check) {
                ++g_js.chk_jobs;
                if (std::memcmp(ram(a), o.data(), o.size()) != 0) {
                    if (g_js.chk_chain_differ++ < 5) note("skin jobs: a part's chain data differs from the in-place skinning's");
                }
                if (j.ref_out.size() > k && j.ref_out[k] != o) ++g_js.chk_out_differ;
            } else {
                std::memcpy(ram_w(a, o.size()), o.data(), o.size());
            }
            const uint32_t ob = 0x3000u ^ (0x400u * (k & 1));
            const size_t n = std::min<size_t>(o.size(), 0x4000 - ob);
            std::memcpy(img.data() + (ob - 0x3000), o.data(), n);
            std::memset(mask.data() + (ob - 0x3000), 1, n);
            if (res.wext_at[k] >= 0) {
                std::memcpy(img.data() + (res.wext_at[k] - 0x3000), res.wext[k].data(), 2);
                mask[static_cast<size_t>(res.wext_at[k] - 0x3000)] = mask[static_cast<size_t>(res.wext_at[k] - 0x3000 + 1)] = 1;
            }
            any_spr = true;
        }
        cwork = j.work;
        for (size_t k = 0; k < ri.cache_w.size(); ++k) {
            const size_t at = 16 * static_cast<size_t>(ri.cache_w[k]);
            std::memcpy(cimg.data() + at, res.cache[k].data(), 12);
            std::memset(cmask.data() + at, 1, 12);
        }
        if (!j.hit && g_rec_mode != 0) jmemo_keep(j);
    }
    if (cwork != 0 && !check) {  // (the cache: a word still holding its sentinel takes the last record's value; a pose's wins)
        uint8_t* c = ram(cwork);
        for (size_t i = 0; i < 0x2000; i += 16) {
            if (cmask[i] == 0) continue;
            for (int w = 0; w < 3; ++w) {
                uint32_t v;
                std::memcpy(&v, c + i + 4 * w, 4);
                if (v == kSentinel[w]) std::memcpy(ram_w(cwork + static_cast<uint32_t>(i + 4 * w), 4), cimg.data() + i + 4 * w, 4);
                else ++g_js.cache_by_pose;
            }
        }
    }
    if (check) {
        ++g_js.chk_loops;
        if (std::memcmp(vcopy.data(), v0.mem.data(), 4096) != 0 && g_js.chk_vu0_differ++ < 5) note("skin jobs: VU0's data memory differs");
        for (size_t i = 0; i < 0x1000; ++i)
            if (mask[i] != 0 && img[i] != s[0x3000 + i]) {
                if (g_js.chk_spr_differ++ < 5) {
                    char t[96];
                    std::snprintf(t, sizeof t, "skin jobs: the scratchpad's %04zx differs", 0x3000 + i);
                    note(t);
                }
                break;
            }
    } else if (any_spr) {
        for (size_t i = 0; i < 0x1000; ++i)
            if (mask[i] != 0) s[0x3000 + i] = img[i];
    }
    g_events.clear();
    g_njobs = 0;
    g_pend_rows.fill(0);
    g_pend_cache.fill(0);
    g_js.sync_ns += static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
}

// orig: (none) the loop closes: its pending records written; the workers rest
void jobs_close() {
    jobs_sync();
    g_batch = false;
    g_pool.open.store(false, std::memory_order_release);
    dead_hand_over();  // (M43)
}

// orig: (none) the pose before the record at `rec` (its toSPR transfer, when the record's +0x10 is not 0: the scratchpad from 0x2000
// to D9 SADR) noted; in the check, what changed in the output buffers since the last record outside that span counted
std::array<uint8_t, 0x1000> g_spr_snap{};
bool g_snap_ok = false;
void jobs_snap() {
    std::memcpy(g_spr_snap.data(), spr() + 0x3000, 0x1000);
    g_snap_ok = true;
}
void jobs_pose(uint32_t rec) {
    const int16_t nj = static_cast<int16_t>(rd<uint16_t>(ram(rec), 0x10));  // (the pose's count: 0, nothing posed)
    const bool dma = nj != 0;
    const uint32_t hi = dma ? hw_read32(0x1000d480) & 0x3ff0u : 0;

    if (g_jmode == 2 && g_snap_ok) {
        const uint8_t* s = spr() + 0x3000;
        for (uint32_t i = 0; i < 0x1000; ++i)
            if (s[i] != g_spr_snap[i] && 0x3000 + i >= hi) {
                ++g_js.chk_pose_outside;
                break;
            }
    }
    if (hi <= 0x3000) return;
    Event ev;
    ev.hi = hi;
    g_events.push_back(ev);
}

// orig: (none) a decoded record without a shadow mesh, in a loop: its job made (false: it runs in place - g_events then written)
bool jobs_record(Record& r, const eer::Q128& ra) {
    std::shared_ptr<const RecInfo> ri = rec_info(r);
    if (ri->overflow) {
        ++g_js.inline_overflow;
        return false;
    }
    if (!ri->cache_ids.empty()) {  // (a duplicate of an entry the record does not write: none measured; the pending records' entries hold sentinels)
        ++g_js.inline_foreign;
        return false;
    }
    if (bits_meet(ri->row_ids_bits, g_pend_rows) || bits_meet(ri->cache_ids_bits, g_pend_cache) || r.work != g_batch_work) {
        ++g_js.inline_dep;
        return false;
    }
    if (g_jthreads > 0 && (g_pool.published.load() & 0xffffffffu) + 1 >= g_pool.q.size()) jobs_sync();
    if (g_njobs == g_jobs.size()) g_jobs.push_back(std::make_unique<Job>());
    Job& j = *g_jobs[g_njobs];
    uint8_t* s = spr();
    // the inputs (before the record's own writes: VU0's rows as the record finds them)
    j.pk.clear();
    j.w0.clear();
    j.w1.clear();
    j.qwc.clear();
    for (const Part& pt : r.parts) j.pk.push_back(pt.pk), j.w0.push_back(pt.w0), j.w1.push_back(pt.w1), j.qwc.push_back(pt.qwc);
    j.info = ri;
    j.joints.resize(16 * ri->joint_ids.size());
    for (size_t k = 0; k < ri->joint_ids.size(); ++k) std::memcpy(&j.joints[16 * k], s + 0x40 * static_cast<size_t>(ri->joint_ids[k]), 64);
    std::memcpy(j.light.data(), ram(r.rec + 0x40), 128);
    std::memcpy(j.light.data() + 128, ram(r.rec + 0xac), 4);
    if (!g_normals || std::memcmp(g_normals->data(), s + 0x3800, 0x800) != 0) {
        auto n = std::make_shared<Normals>();
        std::memcpy(n->data(), s + 0x3800, 0x800);
        g_normals = std::move(n);
    }
    j.normals = g_normals;
    VUState& v0 = vu0::global().st;
    j.rows0.resize(ri->row_ids.size());
    for (size_t k = 0; k < ri->row_ids.size(); ++k) std::memcpy(j.rows0[k].data(), &v0.mem[16 * static_cast<size_t>(ri->row_ids[k])], 16);
    j.cache0.resize(ri->cache_ids.size());
    const uint8_t* cache = ram(r.work);
    for (size_t k = 0; k < ri->cache_ids.size(); ++k) std::memcpy(j.cache0[k].data(), cache + 16 * static_cast<size_t>(ri->cache_ids[k]), 12);
    j.work = r.work;
    // VU0's 0xfb..0xff as replace leaves them before the rows the skinning wrote
    {
        uint32_t row6[4];
        std::memcpy(row6, ram(r.rec + 0xa0), 16);
        uint32_t q[4];
        for (int l = 0; l < 3; ++l) q[l] = vun::fmin_u(row6[l], 0);
        q[3] = mul_zero(row6[3]);
        std::memcpy(j.fbff.data(), q, 16);
        std::memcpy(j.fbff.data() + 16, ram(r.rec + 0x40), 48);
        std::memset(j.fbff.data() + 64, 0xff, 8);
    }
    const bool check = g_jmode == 2;
    j.hit = false;
    if (j.res && !g_pool.th.empty() && skin_free_on()) g_dead_res.push_back(std::move(j.res));  // (M43: freed by a worker)
    j.res.reset();
    j.ref_out.clear();
    if (g_rec_mode != 0)
        if (auto res = jmemo_find(j)) j.res = std::move(res), j.hit = true;
    if (check) {  // (the record skinned in place as before; its parts' outputs kept to compare)
        replace(r, ra);
        for (const Part& pt : r.parts) j.ref_out.push_back(pt.out);
    } else {
        // the record's writes the routine makes at once: its copy, the input buffers, the variables, VU0's 0xfb..0xff
        std::memcpy(s + 0x1c00, ram(r.rec + 0x40), 16 * ((r.count >> 1) + 9));
        for (size_t k = 0; k < r.parts.size(); ++k) std::memcpy(s + (0x2000 ^ (0x800 * (k & 1))), ram(r.parts[k].vd), 16 * static_cast<size_t>(r.parts[k].qwc));
        const size_t n = r.parts.size();
        wr<uint32_t>(s, 0x1fc0, 0x70001c80u + 8 * static_cast<uint32_t>(n));
        wr<uint32_t>(s, 0x1fc4, r.work);
        wr<uint32_t>(s, 0x1fc8, 0x70002000u ^ (0x800u * (n & 1)));
        wr<uint32_t>(s, 0x1fcc, 0x70003000u ^ (0x400u * (n & 1)));
        wr<uint32_t>(s, 0x1fd0, ri->out_size.back() / 16);
        wr<uint32_t>(s, 0x1fd4, r.next);
        wr<uint32_t>(s, 0x1fd8, r.shadow);
        wr<uint64_t>(s, 0x1ff0, ra.lo);
        wr<uint64_t>(s, 0x1ff8, ra.hi);
        std::memcpy(&v0.mem[16 * 0xfb], j.fbff.data(), 0x48);
        if (!ri->cache_w.empty()) {  // (the entries it will write: their sentinels, as the routine writes them now)
            const uint32_t c0 = ri->cache_w.front(), c1 = ri->cache_w.back();
            uint8_t* c = ram_w(r.work + 16 * c0, 16 * (c1 - c0) + 12);
            for (const uint16_t e : ri->cache_w) std::memcpy(c + 16 * (e - c0), kSentinel, 12);
        }
    }
    for (int i = 0; i < 4; ++i) g_pend_rows[static_cast<size_t>(i)] |= ri->rows_w_bits[static_cast<size_t>(i)];
    for (int i = 0; i < 8; ++i) g_pend_cache[static_cast<size_t>(i)] |= ri->cache_w_bits[static_cast<size_t>(i)];
    ++g_js.jobs;
    if (!ri->cache_ids.empty()) ++g_js.with_cache_ids;
    if (!ri->row_ids.empty()) ++g_js.with_row_ids;
    Event ev;
    ev.job = static_cast<int>(g_njobs);
    g_events.push_back(ev);
    ++g_njobs;
    if (j.hit) {
        ++g_js.hits;
        j.state.store(2, std::memory_order_relaxed);
    } else if (g_jthreads <= 0) {
        run_job(j);
        j.state.store(2, std::memory_order_relaxed);
    } else {
        j.state.store(0, std::memory_order_relaxed);
        const uint64_t p = g_pool.published.load(std::memory_order_relaxed);
        g_pool.q[p & 0xffffffffu] = &j;
        g_pool.published.store(p + 1);  // (sequentially consistent with the sleepers' count: no wake-up lost)
        if (g_pool.sleepers.load() > 0) {
            std::lock_guard<std::mutex> lk(g_pool.m);
            g_pool.cv.notify_one();
        }
        ++g_js.by_workers;
    }
    if (g_jthreads <= 0 && !check) jobs_sync();  // (no workers: written at once)
    return true;
}

// ---- (M28d, testing: RAC3_SKIN_CENSUS=1) what a loop's records read that earlier records of the same loop wrote ----

// orig: (none) per loop of 0x43e998 (perf/skin_batch.h): the VU0 rows and vertex cache entries each replaced record reads before it
// writes them, against those the loop's earlier records wrote; the cache entries 508..511 (the pose's toSPR tags at work + 0x1fc0);
// the pose's toSPR extent (D9 SADR at the record); the normal table changed in the loop; the shadow records' places
struct Census {
    bool on = false, open = false;
    uint32_t work = 0;
    int rec_i = 0;
    std::array<int32_t, 256> row_w{};
    std::array<int32_t, 512> cache_w{};
    std::vector<uint8_t> normals0;
    uint64_t loops = 0, recs = 0, recs_row_dep = 0, recs_cache_dep = 0, rows_dep = 0, cache_dep = 0, recs_hi_w = 0, recs_hi_r = 0, recs_hi_dep = 0;
    uint64_t shadow = 0, shadow_first = 0, other = 0, outside = 0, normals_changed = 0, work_changed = 0, chain_in_work = 0, sadr_over_3000 = 0, sadr_over_3800 = 0;
    uint32_t sadr_max = 0, recs_max = 0;
};
Census g_cen;

// orig: (none)
void census_begin(uint32_t work) {
    if (!g_cen.on) return;
    g_cen.open = true;
    g_cen.work = work;
    g_cen.rec_i = 0;
    g_cen.row_w.fill(-1);
    g_cen.cache_w.fill(-1);
    g_cen.normals0.assign(spr() + 0x3800, spr() + 0x4000);
    ++g_cen.loops;
}
// orig: (none)
void census_end() {
    if (!g_cen.open) return;
    g_cen.open = false;
    if (std::memcmp(g_cen.normals0.data(), spr() + 0x3800, 0x800) != 0) ++g_cen.normals_changed;
    g_cen.recs_max = std::max<uint32_t>(g_cen.recs_max, static_cast<uint32_t>(g_cen.rec_i));
}
// orig: (none) at a record's call (before its skinning): `r` decoded and replaced (`replaced`), or run by the routine
void census_record(const Record* r, uint32_t work, bool replaced) {
    if (!g_cen.on) return;
    if (!g_cen.open) {
        ++g_cen.outside;
        return;
    }
    const uint32_t sadr = hw_read32(0x1000d480) & 0x3fff;
    g_cen.sadr_max = std::max(g_cen.sadr_max, sadr);
    if (sadr > 0x3000) ++g_cen.sadr_over_3000;
    if (sadr > 0x3800) ++g_cen.sadr_over_3800;
    if (work != g_cen.work) ++g_cen.work_changed;
    const int me = g_cen.rec_i++;
    if (r == nullptr || !replaced) {
        ++g_cen.other;
        return;
    }
    if (r->shadow != 0) {
        ++g_cen.shadow;
        if (me == 0) ++g_cen.shadow_first;
    }
    ++g_cen.recs;
    std::array<bool, 256> wrote{};
    std::array<bool, 512> cw{};
    int rdep = 0, cdep = 0;
    bool hi_w = false, hi_r = false, hi_dep = false;
    auto store = [&](uint8_t at) {
        for (int k = 0; k < 4; ++k) wrote[static_cast<uint8_t>(at + k)] = true;
    };
    auto read = [&](uint8_t at) {
        for (int k = 0; k < 4; ++k) {
            const uint8_t row = static_cast<uint8_t>(at + k);
            if (!wrote[row] && g_cen.row_w[row] >= 0) ++rdep;
        }
    };
    for (const Part& pt : r->parts) {
        for (const auto& mt : pt.pk->matrix_transfers) store(mt[1]);
        for (const SkinVertex& sv : pt.pk->vertices) {
            if (sv.kind == SkinKind::Single) {
                store(sv.store);
                read(sv.src[0]);
            } else {
                if (sv.kind == SkinKind::TwoWay) store(sv.store);
                read(sv.src[0]);
                read(sv.src[1]);
                if (sv.kind == SkinKind::ThreeWay) read(sv.src[2]);
                store(sv.blend_store);
            }
            cw[sv.cache_index] = true;
            if (sv.cache_index >= 508) hi_w = true;
        }
        for (const uint16_t d : pt.pk->duplicates) {
            const uint16_t e = d & 0x1ff;
            if (cw[e]) continue;
            if (e >= 508) hi_r = true;
            if (g_cen.cache_w[e] >= 0) {
                ++cdep;
                if (e >= 508) hi_dep = true;
            }
        }
        const uint32_t c0 = pt.w1 & 0x1ffffff0u, c1 = c0 + 16 * ((pt.pk->n_slots * 4 + 15) / 16 + (pt.pk->n_slots * 6 + 15) / 16);
        if (c0 < work + 0x2000 && c1 > work) ++g_cen.chain_in_work;
    }
    if (rdep != 0) ++g_cen.recs_row_dep;
    if (cdep != 0) ++g_cen.recs_cache_dep;
    g_cen.rows_dep += static_cast<uint64_t>(rdep);
    g_cen.cache_dep += static_cast<uint64_t>(cdep);
    if (hi_w) ++g_cen.recs_hi_w;
    if (hi_r) ++g_cen.recs_hi_r;
    if (hi_dep) ++g_cen.recs_hi_dep;
    for (int q = 0; q < 256; ++q)
        if (wrote[static_cast<size_t>(q)]) g_cen.row_w[static_cast<size_t>(q)] = me;
    for (int e = 0; e < 512; ++e)
        if (cw[static_cast<size_t>(e)]) g_cen.cache_w[static_cast<size_t>(e)] = me;
}
// orig: (none) the loop's marks (perf/skin_batch.h)
bool jobs_on() { return g_jmode != 0 && g_on && (g_mode == 1 || g_mode == 3 || g_mode == 4 || g_mode == 5) && g_shadow != 2; }
void batch_begin(uint32_t work) {
    census_begin(work);
    if (jobs_on()) {
        jobs_open(work);
        if (g_jmode == 2) jobs_snap();
    }
}
void batch_end() {
    census_end();
    if (g_batch) jobs_close();
    g_snap_ok = false;
}

// orig: (none)
void census_report() {
    if (!g_cen.on) return;
    const Census& c = g_cen;
    auto u = [](uint64_t v) { return static_cast<unsigned long long>(v); };
    std::fprintf(stderr,
                 "[skin census] %llu loops (at most %u records), %llu records replaced, %llu others in loops, %llu outside loops; reading rows an earlier record "
                 "wrote: %llu records (%llu rows); reading cache entries an earlier record wrote: %llu records (%llu entries); entries >= 508 written by %llu, "
                 "read by %llu, read from an earlier record by %llu; shadow records %llu (%llu first in their loop); normal table changed in %llu loops; "
                 "work changed %llu; chain parts in the work area %llu; toSPR SADR max %04x, > 0x3000 at %llu, > 0x3800 at %llu\n",
                 u(c.loops), c.recs_max, u(c.recs), u(c.other), u(c.outside), u(c.recs_row_dep), u(c.rows_dep), u(c.recs_cache_dep), u(c.cache_dep), u(c.recs_hi_w),
                 u(c.recs_hi_r), u(c.recs_hi_dep), u(c.shadow), u(c.shadow_first), u(c.normals_changed), u(c.work_changed), u(c.chain_in_work), c.sadr_max,
                 u(c.sadr_over_3000), u(c.sadr_over_3800));
}

// ---- the hook ----

// orig: (none) the hook at 0x3f6ff0 (dispatch.h HookFn): one ring record skinned; v0 the next record
eer::TrRet skin_hook(TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0,
                     float f12, float f13, float f14, float f15, float f16, float f17, float f18, float f19) {
    ++g_st.calls;
    auto run_orig = [&]() { return orig(a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19); };
    // (M28d: in a loop with the workers on, the pose's transfer noted; a record run in place has the loop's pending records
    // written first)
    static const bool poison_ = std::getenv("RAC3_MRP_SKIN_POISON") != nullptr, timing_ = std::getenv("RAC3_MRP_SKIN_TIME") != nullptr;
    const bool batch = g_batch && !poison_ && !timing_;
    if (batch && !perf::pose::no_transfer()) jobs_pose(static_cast<uint32_t>(a0));
    struct Snap2 {
        bool on;
        ~Snap2() {
            if (on) jobs_snap();
        }
    } snap2{batch && g_jmode == 2};
    auto sync = [&]() {
        if (batch) jobs_sync();
    };
    if (!lv_here()) {  // (level 1, or a level with a map: src/game/level_map.h)
        ++g_st.other_overlay;
        sync();
        return run_orig();
    }
    if (vu0::running()) {
        ++g_st.vu0_running;
        census_record(nullptr, static_cast<uint32_t>(a1), false);
        sync();
        return run_orig();
    }
    Record r;
    if (!plan(static_cast<uint32_t>(a0), static_cast<uint32_t>(a1), r)) {
        census_record(nullptr, static_cast<uint32_t>(a1), false);
        sync();
        return run_orig();
    }
    census_record(&r, static_cast<uint32_t>(a1), g_on && g_mode != 6 && g_mode != 7);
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
    if (r.shadow != 0 && batch) {
        ++g_js.inline_shadow;
        if (!rec_info(r)->cache_ids.empty()) ++g_js.shadow_foreign;
        sync();
    }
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
    if (batch) {
        if (jobs_record(r, eer::g_xr[31])) {
            ++g_st.replaced;
            return eer::TrRet{r.next, f0};
        }
        sync();
    }
    static const bool poison = poison_;
    static const bool timing = timing_;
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
    g_cen.on = std::getenv("RAC3_SKIN_CENSUS") != nullptr;  // (M28d, testing)
    perf::g_skin_batch_begin = &batch_begin;
    perf::g_skin_batch_end = &batch_end;
    {  // (M28d)
        const char* jm = std::getenv("RAC3_PERF_SKIN_THREAD");
        g_jmode = jm == nullptr ? 1 : std::atoi(jm);
        if (const char* jt = std::getenv("RAC3_PERF_SKIN_THREADS")) g_jthreads = std::atoi(jt);
        const char* rm = std::getenv("RAC3_PERF_SKIN_RECMEMO");
        g_rec_mode = rm == nullptr ? 1 : std::atoi(rm);
        if (g_rec_mode != 0) g_rec.resize(kRecBuckets);
    }
    if (!g_on && g_mode != 6) return;
    dispatch_set_hook(kSkin, &skin_hook);
    std::fprintf(stderr, "[mrp skin] on (mode %d): the moby skinning (0x3f6ff0) %s\n", g_mode,
                 g_mode == 6 ? "checked against its replacement (the routine's results kept)" : g_mode == 7 ? "replaced, checked against the routine at every record" : "replaced by its CPU reference");
}

// orig: (none)
void moby_skin_report() {
    census_report();
    if (g_js.jobs + g_js.inline_shadow + g_js.inline_dep + g_js.inline_overflow + g_js.inline_foreign != 0) {
        const JStats& j = g_js;
        auto u = [](uint64_t v) { return static_cast<unsigned long long>(v); };
        std::fprintf(stderr,
                     "[mrp skin] (M28d) jobs %llu (memo hits %llu, on the workers %llu, run by the game's thread at a wait %llu; %d workers, mode %d); in place: shadow "
                     "%llu, reading a pending record's writes %llu, past the buffers %llu, reading a cache entry it does not write %llu; %llu writes, %.3f ms waiting, %.3f ms writing (the waits included)\n",
                     u(j.jobs), u(j.hits), u(j.by_workers), u(j.helped), g_jthreads, g_jmode, u(j.inline_shadow), u(j.inline_dep), u(j.inline_overflow), u(j.inline_foreign), u(j.syncs),
                     j.wait_ns / 1e6, j.sync_ns / 1e6);
        if (g_jmode == 2)
            std::fprintf(stderr,
                         "[mrp skin] (M28d) check: %llu loops' writes, %llu parts: chain differ %llu, outputs differ %llu, VU0 differ %llu, "
                         "scratchpad differ %llu, a pose writing outside its transfer %llu\n",
                         u(j.chk_loops), u(j.chk_jobs), u(j.chk_chain_differ), u(j.chk_out_differ), u(j.chk_vu0_differ), u(j.chk_spr_differ),
                         u(j.chk_pose_outside));
        std::fprintf(stderr, "[mrp skin] (M28d) jobs reading cache entries they do not write %llu, reading VU0 rows before writing them %llu; shadow records reading cache entries they do not write %llu; cache words a pose wrote after their record %llu\n", u(j.with_cache_ids), u(j.with_row_ids), u(j.shadow_foreign), u(j.cache_by_pose));
    }
    if (!g_on && g_mode != 6) return;
    const Stats& s = g_st;
    auto u = [](uint64_t v) { return static_cast<unsigned long long>(v); };
    std::fprintf(stderr, "[mrp skin] %llu calls: %llu replaced; the routine ran for %llu with a shadow mesh, %llu not decoded, %llu with VU0 running, %llu in another overlay\n",
                 u(s.calls), u(s.replaced), u(s.shadow), u(s.undecoded), u(s.vu0_running), u(s.other_overlay));
    if (g_freed_times != 0)
        std::fprintf(stderr, "[mrp skin] the decoded parts of the levels before: freed %llu times, %llu parts, %llu KB\n", u(g_freed_times), u(g_freed_parts), u(g_freed_bytes / 1024));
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
