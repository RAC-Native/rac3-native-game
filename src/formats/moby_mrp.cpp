// The MRP moby asset's file format (<class>.mrpm): see moby_mrp.h. Host code (no original function).
#include <formats/moby_mrp.h>

#include <cstring>
#include <fstream>
#include <iterator>
#include <type_traits>

namespace rac3::mrp {

namespace {

// One function per type serves both directions (W writes, R reads), as world_mrp.cpp
struct W {
    std::vector<uint8_t> b;
    bool ok = true;
    template <typename T> void raw(T& v) {
        static_assert(std::is_trivially_copyable_v<T>);
        const auto* p = reinterpret_cast<const uint8_t*>(&v);
        b.insert(b.end(), p, p + sizeof(T));
    }
    void size(size_t& n) {
        uint32_t v = static_cast<uint32_t>(n);
        raw(v);
    }
};
struct R {
    std::vector<uint8_t> b;
    size_t at = 0;
    bool ok = true;
    template <typename T> void raw(T& v) {
        static_assert(std::is_trivially_copyable_v<T>);
        if (at + sizeof(T) > b.size()) {
            ok = false;
            std::memset(&v, 0, sizeof(T));
            return;
        }
        std::memcpy(&v, b.data() + at, sizeof(T));
        at += sizeof(T);
    }
    void size(size_t& n) {
        uint32_t v = 0;
        raw(v);
        if (v > (1u << 24)) ok = false;
        n = ok ? v : 0;
    }
};

template <typename A> void io(A& a, SkinVertex& v);
template <typename A> void io(A& a, TexturePrim& t);
template <typename A> void io(A& a, KickOp& o);
template <typename A> void io(A& a, KickVertex& v);
template <typename A> void io(A& a, Dep& d);
template <typename A> void io(A& a, Packet& p);

template <typename A, typename T> void vec(A& a, std::vector<T>& v) {
    size_t n = v.size();
    a.size(n);
    if (!a.ok) return;
    v.resize(n);
    for (auto& x : v) {
        if constexpr (requires { io(a, x); }) io(a, x);
        else a.raw(x);
    }
}
template <typename A> void str(A& a, std::string& s) {
    std::vector<uint8_t> v(s.begin(), s.end());
    vec(a, v);
    s.assign(v.begin(), v.end());
}
template <typename A> void flag(A& a, bool& f) {
    uint8_t v = f ? 1 : 0;
    a.raw(v);
    f = v != 0;
}

template <typename A> void io(A& a, SkinVertex& v) {
    a.raw(v.kind);
    a.raw(v.joint);
    a.raw(v.cache_index);
    a.raw(v.src);
    a.raw(v.weight);
    a.raw(v.store);
    a.raw(v.blend_store);
    a.raw(v.normal);
    a.raw(v.pos);
    a.raw(v.rgba);
    a.raw(v.raw);
}
template <typename A> void io(A& a, TexturePrim& t) {
    a.raw(t.file);
    a.raw(t.reg);
    a.raw(t.next_secret);
    a.raw(t.local_texture);
    a.raw(t.texture);
    a.raw(t.gs);
    flag(a, t.gs_known);
    a.raw(t.tex_entry);
    flag(a, t.has_entry);
}
template <typename A> void io(A& a, KickOp& o) {
    a.raw(o.kind);
    flag(a, o.first);
    a.raw(o.vertex);
    if (o.kind != KickKind::Vertex) a.raw(o.qword);
}
template <typename A> void io(A& a, KickVertex& v) {
    a.raw(v.pos);
    a.raw(v.pord);
    a.raw(v.q);
    a.raw(v.qord);
    a.raw(v.col);
    a.raw(v.uv);
    a.raw(v.q1);
    a.raw(v.q1ord);
    a.raw(v.q2);
    a.raw(v.q2ord);
    flag(a, v.two);
    flag(a, v.adc);
}
template <typename A> void io(A& a, Dep& d) {  // (its words derived from the image: src/mrp/moby_assets.h)
    a.raw(d.qw);
    a.raw(d.mask);
}
template <typename A> void io(A& a, Packet& p) {
    a.raw(p.lod);
    a.raw(p.index_in_lod);
    a.raw(p.entry);
    vec(a, p.vif);
    vec(a, p.vdata);
    a.raw(p.n_slots);
    vec(a, p.uv);
    a.raw(p.index_header);
    vec(a, p.indices);
    vec(a, p.textures);
    vec(a, p.ops);
    vec(a, p.verts);
    vec(a, p.deps);
    a.raw(p.kicks);
    a.raw(p.endq);
    a.raw(p.endq_ord);
    flag(a, p.kicks_ok);
    str(a, p.kicks_note);
    a.raw(p.vif_uv_addr);
    a.raw(p.vif_index_addr);
    a.raw(p.vif_tex_addr);
    a.raw(p.vif_tex_off);
    flag(a, p.skin_ok);
    vec(a, p.matrix_transfers);
    vec(a, p.vertices);
    vec(a, p.duplicates);
    a.raw(p.tail);
}
template <typename A> void io(A& a, MobyClass& c) {
    uint32_t magic = kMobyMagic, version = kMobyVersion;
    a.raw(magic);
    a.raw(version);
    if (magic != kMobyMagic || version != kMobyVersion) {
        a.ok = false;
        return;
    }
    a.raw(c.level);
    a.raw(c.o_class);
    flag(a, c.armor);
    vec(a, c.header);
    a.raw(c.lod_count);
    a.raw(c.metal_count);
    a.raw(c.extra_count);
    a.raw(c.scale);
    a.raw(c.bsphere);
    a.raw(c.texture_remap);
    vec(a, c.packets);
}

}  // namespace

bool write_class(const std::string& path, const MobyClass& c0) {
    W a;
    MobyClass c = c0;
    io(a, c);
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    f.write(reinterpret_cast<const char*>(a.b.data()), static_cast<std::streamsize>(a.b.size()));
    return static_cast<bool>(f);
}

bool read_class(const std::string& path, MobyClass& c) {
    R a;
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    a.b.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    io(a, c);
    return a.ok;
}

}  // namespace rac3::mrp
