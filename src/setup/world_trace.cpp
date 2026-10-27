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
#include <mrp/world_mrp.h>
#include <runtime/vu/vu1.h>
#include <runtime/vu/vu_interpreter.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>

namespace rac3::mrpw {

namespace {

template <typename T> T rd(const std::vector<uint8_t>& b, size_t at) {
    T v{};
    if (at + sizeof(T) <= b.size()) std::memcpy(&v, b.data() + at, sizeof(T));
    return v;
}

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
bool export_level(const formats::LevelCore& core, World& w, std::string& err, bool dump) {
    w = World{};
    w.level = core.level;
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

}  // namespace rac3::mrpw
