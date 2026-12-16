// The world exporter's decoding of a level's tfrags and shrub classes, and the shrub packets' kick traces (rac1-native-game's
// src/setup/world_trace.cpp, on RAC3's core). Each shrub packet's static VU1 image is built with the VIF (runtime/vu
// vif1_command, as the frame chain unpacks it: src/mrp/world_assets.h), then RAC3's ported shrub A program (the generated
// vu1_shrub_a_fast, which differs from RC1's by one instruction: src/mrp/world_mrp.h) runs once on inputs that name their
// source (src/mrp/world_mrp.cpp shrub_trace, the same trace the game makes at run time): each kicked GS vertex then says
// which input vertex fed its position, its Q, its UV and which lit colour its RGBA is. The tfrags keep their lists (the three
// images are derived where they are used, as rac1's). Host code (`// orig: (none)`).
#include "world_trace.h"

#include <game/vu/vu_programs.h>
#include <mrp/world_assets.h>
#include <mrp/tie_trace.h>
#include <mrp/world_mrp.h>
#include <runtime/vu/vu1.h>
#include <runtime/vu/vu_interpreter.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <unordered_set>

namespace rac3::mrpw {

namespace {

template <typename T> T rd(const std::vector<uint8_t>& b, size_t at) {
    T v{};
    if (at + sizeof(T) <= b.size()) std::memcpy(&v, b.data() + at, sizeof(T));
    return v;
}

constexpr uint32_t kTiePassConsts = 966;  // (tie_trace.h kTop)

void put(VUState& st, uint32_t qw, int lane, uint32_t v) { std::memcpy(&st.mem[((qw & 0x3ff) << 4) + 4 * static_cast<uint32_t>(lane)], &v, 4); }
void putf(VUState& st, uint32_t qw, int lane, float f) {
    uint32_t v;
    std::memcpy(&v, &f, 4);
    put(st, qw, lane, v);
}
uint32_t get(const VUState& st, uint32_t qw, int lane) {
    uint32_t v;
    std::memcpy(&v, &st.mem[((qw & 0x3ff) << 4) + 4 * static_cast<uint32_t>(lane)], 4);
    return v;
}
void run(VUState& st, uint32_t start, VuNativeStep step) {
    VuMicroRun r;
    r.start(st, nullptr, 2048, start, step);
    r.limit_issue(4000000);
    while (r.pipe().issued < 4000000 && r.step()) {
    }
    r.finish();
}

// The shrub pass's constants (micro 0x000 reads qwords 0..2): the A+D GIF tag, the float tricks' biases (x: 0x4bc00408
// the output buffers' bias, y: 2^23), the fog's scale / offset, the fog's floor / ceiling. RC1's values (rac1's tracer):
// RAC3's are the same tag and biases (its static copies of the two qwords, in the core and in level 1's code: 1, 0x40000000,
// 0xeeee, 5.0; 0x4bc00408, 2^23); the fog's, which the pass writes each frame, are irrelevant to the trace.
void shrub_consts(VUState& st) {
    put(st, 0, 0, 1);
    put(st, 0, 1, 0x40000000u);
    put(st, 0, 2, 0xeeee);
    putf(st, 0, 3, 5.0f);
    put(st, 1, 0, 0x4bc00408u);
    put(st, 1, 1, 0x4b000000u);
    putf(st, 1, 2, -0.0267886f);
    put(st, 1, 3, 0x437effffu);
    putf(st, 2, 0, 53.55f);
    putf(st, 2, 1, 255.0f);
    put(st, 2, 2, 0);
    put(st, 2, 3, 0);
}

// A shrub class at `off` of core_data: its header (0x40 bytes), its packets ((offset, size) pairs at +0x40, the offset from
// the class: the packet's VIF list, as the chain REFs it), each packet's arrays as its image has them
bool decode_shrub_class(const std::vector<uint8_t>& d, size_t off, ShrubClass& c, std::string& err) {
    if (off + 0x40 > d.size()) {
        err = "a class past core_data";
        return false;
    }
    c.header.assign(d.begin() + static_cast<long>(off), d.begin() + static_cast<long>(off + 0x40));
    const int32_t np = rd<int16_t>(d, off + 0x28);
    if (np < 0 || np > 1024) {
        err = "an odd packet count";
        return false;
    }
    for (int32_t i = 0; i < np; ++i) {
        const int32_t po = rd<int32_t>(d, off + 0x40 + 8 * static_cast<size_t>(i)), size = rd<int32_t>(d, off + 0x44 + 8 * static_cast<size_t>(i));
        if (po <= 0 || size <= 0 || size > 0x4000 || off + static_cast<size_t>(po) + static_cast<size_t>(size) > d.size()) {
            err = "a bad packet entry";
            return false;
        }
        ShrubPacket p;
        p.vif.assign(d.begin() + static_cast<long>(off + static_cast<size_t>(po)), d.begin() + static_cast<long>(off + static_cast<size_t>(po) + static_cast<size_t>(size)));
        p.image = shrub_image(p);
        auto q = [&](uint32_t qw, int l) { return rd<uint32_t>(p.image, 16 * static_cast<size_t>(qw) + 4 * static_cast<size_t>(l)); };
        for (int l = 0; l < 4; ++l) p.header[l] = static_cast<int32_t>(q(0, l));
        const int32_t ntex = p.header[0], ntags = p.header[1], nv = p.header[2], voff = p.header[3];
        if (ntex < 0 || ntex > 16 || ntags < 0 || ntags > 64 || nv <= 0 || nv > 256 || voff <= 0 || voff + 2 * nv > 0x3f0) {
            err = "a bad packet header";
            return false;
        }
        for (int32_t t = 0; t < ntex; ++t) {
            TexturePrim tp;
            for (uint32_t r = 0; r < 4; ++r) {
                const uint32_t a = 1 + static_cast<uint32_t>(ntags + t * 4) + r;
                tp.ad[r][0] = static_cast<uint64_t>(q(a, 0)) | static_cast<uint64_t>(q(a, 1)) << 32;
                tp.ad[r][1] = static_cast<uint64_t>(q(a, 2)) | static_cast<uint64_t>(q(a, 3)) << 32;
            }
            tp.local_texture = static_cast<int32_t>(q(1 + static_cast<uint32_t>(ntags + t * 4) + 3, 0));  // (TEX0's word: the local texture)
            p.textures.push_back(tp);
        }
        for (int32_t k = 0; k < nv; ++k) {
            std::array<int16_t, 4> a{}, u{};
            for (int l = 0; l < 4; ++l) {
                a[static_cast<size_t>(l)] = static_cast<int16_t>(q(static_cast<uint32_t>(voff + k), l));
                u[static_cast<size_t>(l)] = static_cast<int16_t>(q(static_cast<uint32_t>(voff + nv + k), l));
            }
            p.pos.push_back(a);
            p.uv.push_back(u);
        }
        c.packets.push_back(std::move(p));
    }
    return true;
}

// The tfrag block at `block` of core_data (+0 the entries' table offset from the block, +4 their count; 0x40-byte entries,
// their data at the table + entry +0x10): rac1's decode_tfrag_block
bool decode_tfrag_block(const std::vector<uint8_t>& d, size_t block, World& w, std::string& err, bool dump) {
    const size_t table = block + rd<uint32_t>(d, block);
    const uint32_t count = rd<uint32_t>(d, block + 4);
    if (count > 0x10000) {
        err = "an odd tfrag count";
        return false;
    }
    for (uint32_t i = 0; i < count; ++i) {
        TfragEntry t;
        t.index = i;
        const size_t e = table + 0x40 * static_cast<size_t>(i);
        if (e + 0x40 > d.size()) {
            err = "the tfrag table past core_data";
            return false;
        }
        std::memcpy(t.header.data(), d.data() + e, 0x40);
        auto h16 = [&](size_t o) { return rd<uint16_t>(d, e + o); };
        const size_t data = table + rd<uint32_t>(d, e + 0x10);
        const uint16_t lod2 = h16(0x14), shared = h16(0x16), lod0 = h16(0x1a), tex = h16(0x1c), rgba = h16(0x1e);
        const uint8_t csize = d[e + 0x20], l2size = d[e + 0x21], l1size = d[e + 0x22], l0size = d[e + 0x23];
        const uint8_t ntex = d[e + 0x28], rgba_loc = d[e + 0x2a];
        const uint8_t rc[3] = {d[e + 0x24], d[e + 0x25], d[e + 0x26]};
        const size_t end = std::max<size_t>({static_cast<size_t>(lod2) + 16u * l2size, static_cast<size_t>(shared) + 16u * l1size, static_cast<size_t>(shared) + 16u * csize,
                                             static_cast<size_t>(lod0) + 16u * l0size, static_cast<size_t>(rgba) + 16u * ((std::max({rc[0], rc[1], rc[2]}) * 4u + 15u) / 16u),
                                             static_cast<size_t>(tex) + 0x50u * ntex});
        if (data + end > d.size()) {
            err = "a tfrag's data past core_data";
            return false;
        }
        t.data.assign(d.begin() + static_cast<long>(data), d.begin() + static_cast<long>(data + end));
        for (uint32_t k = 0; k < ntex; ++k) {
            TexturePrim tp;
            tp.n = 5;
            for (uint32_t r = 0; r < 5; ++r) {
                tp.ad[r][0] = rd<uint64_t>(t.data, tex + 0x50 * k + 0x10 * r);
                tp.ad[r][1] = rd<uint64_t>(t.data, tex + 0x50 * k + 0x10 * r + 8);
            }
            tp.local_texture = tp.texture = static_cast<int32_t>(rd<uint32_t>(t.data, tex + 0x50 * k));
            t.textures.push_back(tp);
        }
        // the three images: far (the lod 2 list), mid (the shared list up to lod 1's end), near (the shared list's common
        // part, then the lod 0 list), each REF after STCYCL 4 / 4; then the colours
        const uint16_t refs[3][2][2] = {{{lod2, l2size}, {0, 0}}, {{shared, l1size}, {0, 0}}, {{shared, csize}, {lod0, l0size}}};
        for (int l = 0; l < 3; ++l) {
            TfragImage& im = t.lods[static_cast<size_t>(l)];
            for (int r = 0; r < 2; ++r) im.refs[static_cast<size_t>(r)] = {static_cast<uint16_t>(refs[l][r][0] / 16), refs[l][r][1]};
            tfrag_image(t, l, im);
            im.colour_addr = rgba_loc;
            im.colour_count = rc[l];
        }
        w.tfrags.push_back(std::move(t));
    }
    if (dump) {
        std::printf("tfrags: %u entries\n", count);
        for (const auto& t : w.tfrags)
            for (int l = 0; l < 3; ++l) {
                const auto& im = t.lods[static_cast<size_t>(l)];
                std::printf("  tfrag %u lod %d: %zu qwords;", t.index, l, im.written.size());
                for (int q = 0; q < 2 && 16 * q + 16 <= static_cast<int>(im.image.size()); ++q)
                    for (int b = 0; b < 4; ++b) std::printf(" %x", rd<uint32_t>(im.image, 16 * static_cast<size_t>(q) + 4 * static_cast<size_t>(b)));
                std::printf("\n");
            }
    }
    return true;
}


// ---- ties (M3c) ----

// The tie pass's constants (VU1 966..975, its first UNPACK, then MSCALF 0x016): the A+D and vertex GIF tags, the output
// buffers' biases and addresses, the instance buffers' (0xd6, 0x11c), more tags and biases. Static data of each level's code
// (level 1: 0x2ee9f0), found in the overlay by its first qword (the A+D tag) and its fifth (the instance buffers).
bool tie_consts(const std::vector<uint8_t>& ovl, std::array<uint32_t, 40>& c) {
    static const uint32_t q0[4] = {5, 0x10000000u, 0xe, 0}, q4[4] = {0xd6, 0x11c, 0xd6, 0x11c};
    for (size_t at = 0; at + 160 <= ovl.size(); at += 16)
        if (std::memcmp(ovl.data() + at, q0, 16) == 0 && std::memcmp(ovl.data() + at + 0x40, q4, 16) == 0) {
            std::memcpy(c.data(), ovl.data() + at, 160);
            return true;
        }
    return false;
}

// The generated tie A program as the game runs it (src/game/vu/vu_programs.cpp vu1_start: the fast port, at most 2,000,000
// instructions)
void tie_a(VUState& vu, uint32_t start, const std::function<void(uint32_t)>& kick) {
    vu.xgkick_hook = kick;
    VuMicroRun r;
    r.start(vu, nullptr, 2048, start, &vu1_tie_a_fast);
    r.limit_issue(2000000);
    while (r.pipe().issued < 2000000 && r.step()) {
    }
    r.finish();
    vu.xgkick_hook = nullptr;
}

// A VIF list run on `vu` (UNPACKs and the like; a set-up start in it run on tie A)
void vif_run(vu1::Vu1& vu, const std::vector<uint8_t>& v) {
    for (size_t i = 0; i + 4 <= v.size();) {
        uint32_t code;
        std::memcpy(&code, v.data() + i, 4);
        i += 4;
        const uint32_t cmd = (code >> 24) & 0x7f, nb = vu1::vif_data_bytes(vu, code);
        if (cmd == 0x14 || cmd == 0x15) {
            tie_a(vu.st, code & 0xffff, nullptr);
            continue;
        }
        if (i + nb > v.size()) break;
        vu1::vif1_command(vu, code, v.data() + i, nullptr);
        i += nb;
    }
}

// A tie class at `off` of core_data: its header, prims, packets (each LOD's table at +0 / +4 / +8, its count at +0xc..; an
// entry's data at the table + its +0), each packet's chain (as the tie pass sends it, level 1's frame chains: the head V4_32 to 0,
// the texture prims V4_32 to 1 + 5 k, the header V4_8 unsigned to 1 + 5 n, MSCAL 0x006, the vertices V4_16 to 48, a set-up
// start), then per set-up start (0x008, 0x00a) the instance draws traced (0x000; and 0x002 after 0x00a: the culling's)
bool decode_tie_class(const std::vector<uint8_t>& d, size_t off, const vu1::Vu1& pass, TieClass& c, std::string& err) {
    if (off + 0x80 > d.size()) {
        err = "a class past core_data";
        return false;
    }
    c.header.assign(d.begin() + static_cast<long>(off), d.begin() + static_cast<long>(off + 0x80));
    std::memcpy(&c.scale, d.data() + off + 0x40, 4);
    const uint32_t ntex = d[off + 0x0f], adgif = rd<uint32_t>(d, off + 0x1c);
    if (ntex > 16 || off + adgif + 0x50 * ntex > d.size()) {
        err = "an odd texture table";
        return false;
    }
    for (uint32_t k = 0; k < ntex; ++k) {
        TexturePrim tp;
        tp.n = 5;
        for (uint32_t r = 0; r < 5; ++r) {
            tp.ad[r][0] = rd<uint64_t>(d, off + adgif + 0x50 * k + 0x10 * r);
            tp.ad[r][1] = rd<uint64_t>(d, off + adgif + 0x50 * k + 0x10 * r + 8);
        }
        tp.local_texture = static_cast<int32_t>(k);
        tp.texture = c.texture_remap[k & 15] != 0xff ? c.texture_remap[k & 15] : -1;
        c.textures.push_back(tp);
    }
    for (uint32_t lod = 0; lod < 3; ++lod) {
        const uint32_t table = rd<uint32_t>(d, off + 4 * lod), count = d[off + 0x0c + lod];
        for (uint32_t k = 0; k < count; ++k) {
            const size_t e = off + table + 16 * static_cast<size_t>(k);
            if (table == 0 || e + 16 > d.size()) {
                err = "a packet table past the data";
                return false;
            }
            TiePacket p;
            p.lod = static_cast<uint8_t>(lod);
            p.index_in_lod = static_cast<uint8_t>(k);
            std::memcpy(p.entry.data(), d.data() + e, 16);
            const size_t pd = off + table + rd<uint32_t>(d, e);
            const uint32_t pn = p.entry[4], hnum = p.entry[6], hqwc = p.entry[7], vofs = p.entry[8], vqwc = p.entry[9];
            if (pn > 4 || hnum == 0 || pd + 16 * (static_cast<size_t>(vofs) + vqwc) > d.size() || 0x20 + 16 * hqwc > 16 * static_cast<size_t>(vofs) ||
                4 * static_cast<size_t>(hnum) > 16 * hqwc || 2 * vqwc > 0xff) {
                err = "a bad packet entry";
                return false;
            }
            p.data.assign(d.begin() + static_cast<long>(pd), d.begin() + static_cast<long>(pd + 16 * (static_cast<size_t>(vofs) + vqwc)));
            // the chain's unpacks of it (a texture's prim: the packet's +0x10 + 4 k, an offset in the class's prims)
            for (uint32_t t = 0; t < pn; ++t) {
                const uint32_t src = rd<uint32_t>(p.data, 0x10 + 4 * t);
                if (src % 0x50 != 0 || src / 0x50 >= ntex) {
                    err = "a packet's texture past the class's";
                    return false;
                }
                p.prims.push_back(static_cast<int32_t>(src / 0x50));
            }
            p.vif = tie_vif(c, p);
            // per set-up start, the draws traced on a copy of the pass's state
            for (const uint16_t setup : {uint16_t{0x008}, uint16_t{0x00a}}) {
                auto vu = std::make_unique<vu1::Vu1>(pass);
                vif_run(*vu, p.vif);
                tie_a(vu->st, setup, nullptr);
                for (const uint16_t start : {uint16_t{0x000}, uint16_t{0x002}}) {
                    if (start == 0x002 && setup != 0x00a) continue;
                    mrpt::Layout L;
                    const char* why = "";
                    TieDraw dr;
                    dr.setups = {setup};
                    dr.starts = start == 0x002 ? 2 : 1;
                    if (!mrpt::layout_of(vu->st, L, why)) {
                        dr.kick_note = why;
                    } else {
                        // the instance the chain sends (V4_32 at TOPS + 0xd6: the rows, m, the alpha 0x80 the plain draw has, the
                        // culling's sign, the fog; its colours V4_8 after it): the trace tags what it reads but the alpha
                        put(vu->st, L.inst + 4, 1, 0x80);
                        mrpt::TieTrace t;
                        mrpt::tie_trace(vu->st, start, L, &tie_a, t);
                        mrpt::tie_draw_of(t, setup, L.buf, dr);
                        dr.chain = 2 * vqwc;
                    }
                    // (one record of the draws the same but for their start and set-up start)
                    bool merged = false;
                    for (TieDraw& m : p.draws)
                        if (mrpt::tie_same_but_start(m, dr)) {
                            if (std::find(m.setups.begin(), m.setups.end(), setup) == m.setups.end()) m.setups.push_back(setup);
                            if (start == 0x002) {
                                m.cullq = dr.cullq;
                                for (size_t i = 0; i < m.verts.size(); ++i) {
                                    m.verts[i].cull = dr.verts[i].cull;
                                    m.verts[i].cull_a = dr.verts[i].cull_a;
                                    m.verts[i].cull_b = dr.verts[i].cull_b;
                                    m.verts[i].cull_bits = dr.verts[i].cull_bits;
                                }
                            }
                            m.starts = static_cast<uint8_t>(m.starts | dr.starts);
                            merged = true;
                            break;
                        }
                    if (!merged) p.draws.push_back(std::move(dr));
                }
            }
            c.packets.push_back(std::move(p));
        }
    }
    return true;
}

}  // namespace

// orig: (none)
bool trace_shrub_packet(ShrubPacket& p, std::string& note) {
    p.ops.clear();
    p.verts.clear();
    p.kick_ok = false;
    const VuNativeStep step = &vu1_shrub_a_fast;  // (the generated port, as the game runs it: vu_programs.cpp)
    if (p.pos.empty()) {
        note = "no vertices";
        return false;
    }
    // the pass's set-up (its first CNT, then MSCAL 0x000), then the packet where the set-up start finds it (122 - vi11:
    // world_mrp.h kShrubBufferSum), as the chain's UNPACKs leave it
    auto st = std::make_unique<VUState>();
    st->vf[0].f[3] = 1.0f;
    shrub_consts(*st);
    run(*st, 0x000, step);
    const uint32_t base = (kShrubBufferSum - static_cast<uint32_t>(st->vi[11])) & 0x3ff;
    for (size_t q = 0; q * 16 < p.image.size(); ++q)
        for (int l = 0; l < 4; ++l) put(*st, base + static_cast<uint32_t>(q), l, rd<uint32_t>(p.image, q * 16 + 4 * static_cast<size_t>(l)));
    const bool ok = shrub_trace(*st, 0x011, base, step, p);
    note = p.kick_note;
    return ok;
}

// orig: (none)
bool export_level(const formats::LevelCore& core, const std::vector<uint8_t>& overlay, World& w, std::string& err, bool dump) {
    w = World{};
    w.level = core.level;
    // ties: the pass's state after its set-up (its constants, MSCALF 0x016; then the chain's STROW, BASE, OFFSET, STMOD, STCYCL)
    if (!core.tie_classes.empty()) {
        std::array<uint32_t, 40> k{};
        if (!tie_consts(overlay, k)) {
            err = "the tie pass's constants not in the level's code";
            return false;
        }
        auto pass = std::make_unique<vu1::Vu1>();
        pass->st.vf[0].f[3] = 1.0f;
        pass->cl = pass->wl = 4;
        for (uint32_t q = 0; q < 10; ++q)
            for (int l = 0; l < 4; ++l) put(pass->st, kTiePassConsts + q, l, k[4 * q + static_cast<uint32_t>(l)]);
        tie_a(pass->st, 0x016, nullptr);
        const uint32_t row[4] = {0x4b000000u, 0x4b000000u, 0x4b000000u, 0x4b000000u};
        vu1::vif1_command(*pass, 0x30000000u, reinterpret_cast<const uint8_t*>(row), nullptr);
        for (uint32_t code : {0x03000000u, 0x02000046u, 0x05000000u, 0x01000404u}) vu1::vif1_command(*pass, code, nullptr, nullptr);
        for (size_t i = 0; i < core.tie_classes.size(); ++i) {
            const formats::ClassRecord& e = core.tie_classes[i];
            if (e.offset == 0) continue;
            TieClass c;
            c.o_class = static_cast<int32_t>(e.id);
            c.index = static_cast<uint32_t>(i);
            c.texture_remap = e.textures;
            std::string e2;
            if (!decode_tie_class(core.data, e.offset, *pass, c, e2)) {
                err = "tie class " + std::to_string(e.id) + ": " + e2;
                return false;
            }
            if (dump) {
                std::printf("tie %d (#%zu): %zu packets\n", c.o_class, i, c.packets.size());
                for (const auto& p : c.packets)
                    for (const auto& dr : p.draws)
                        std::printf("  lod %u packet %u: set-up %03x%s draw%s%s: list %u (%u qwords, %u read), %zu ops, %zu kicked vertices, %u colours%s%s\n", p.lod, p.index_in_lod,
                                    dr.setups.empty() ? 0 : dr.setups[0], dr.setups.size() > 1 ? " (and others)" : "", (dr.starts & 1) != 0 ? " 000" : "", (dr.starts & 2) != 0 ? " 002" : "", dr.l0, dr.n, dr.ext, dr.ops.size(), dr.verts.size(), dr.ncol, dr.kick_ok ? "" : " TRACE FAILED: ",
                                    dr.kick_ok ? "" : dr.kick_note.c_str());
            }
            w.ties.push_back(std::move(c));
        }
    }
    for (size_t i = 0; i < core.shrub_classes.size(); ++i) {
        const formats::ClassRecord& e = core.shrub_classes[i];
        if (e.offset == 0) continue;
        ShrubClass c;
        c.o_class = static_cast<int32_t>(e.id);
        c.index = static_cast<uint32_t>(i);
        c.texture_remap = e.textures;
        std::string e2;
        if (!decode_shrub_class(core.data, e.offset, c, e2)) {
            err = "shrub class " + std::to_string(e.id) + ": " + e2;
            return false;
        }
        for (auto& pk : c.packets) {
            for (auto& tp : pk.textures) tp.texture = tp.local_texture >= 0 && tp.local_texture < 16 ? c.texture_remap[static_cast<size_t>(tp.local_texture)] : -1;
            std::string note;
            if (!trace_shrub_packet(pk, note)) std::fprintf(stderr, "level %d shrub %d: kick trace: %s\n", core.level, c.o_class, note.c_str());
        }
        if (dump) {
            std::printf("shrub %d (#%zu): %zu packets\n", c.o_class, i, c.packets.size());
            for (size_t k = 0; k < c.packets.size(); ++k) {
                const auto& p = c.packets[k];
                size_t nv = 0, odd = 0;
                for (const auto& o : p.ops)
                    if (o.kind == OpKind::Vertex) {
                        const auto& v = p.verts[o.index];
                        ++nv;
                        if (v.pos != v.q || v.pos != v.uv) ++odd;
                    }
                std::printf("  packet %zu: header %d %d %d %d, ops %zu, kicked vertices %zu (pos / q / uv not the same vertex: %zu)%s%s\n", k, p.header[0], p.header[1],
                            p.header[2], p.header[3], p.ops.size(), nv, odd, p.kick_ok ? "" : " TRACE FAILED: ", p.kick_ok ? "" : p.kick_note.c_str());
            }
        }
        w.shrubs.push_back(std::move(c));
    }
    if (core.tfrags < core.data.size() && !decode_tfrag_block(core.data, core.tfrags, w, err, dump)) return false;
    return true;
}

// orig: (none)
bool export_chunk(const std::vector<uint8_t>& tfrags, World& w, std::string& err) {
    World c;
    if (tfrags.size() < 8 || !decode_tfrag_block(tfrags, 0, c, err, false)) return false;
    auto key = [](const TfragEntry& t) { return std::string(reinterpret_cast<const char*>(t.data.data()), t.data.size()); };
    std::unordered_set<std::string> have;
    for (const auto& t : w.tfrags) have.insert(key(t));
    for (auto& t : c.tfrags) {
        if (!have.insert(key(t)).second) continue;
        t.index = static_cast<uint32_t>(w.tfrags.size());
        w.tfrags.push_back(std::move(t));
    }
    return true;
}

}  // namespace rac3::mrpw
