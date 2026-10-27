// The MRP world asset's file format (world.mrpw): rac1-native-game's src/formats/world_mrp.cpp, its format part, byte for
// byte. See world_mrp.h. Host code (no original function).
#include <formats/world_mrp.h>

#include <cstring>
#include <fstream>
#include <iterator>
#include <type_traits>

namespace rac3::mrpw {

namespace {

// One function per type serves both directions (W writes, R reads).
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
        if (v > (1u << 26)) ok = false;
        n = ok ? v : 0;
    }
};

template <typename A> void io(A& a, Op& o);
template <typename A> void io(A& a, TexturePrim& t);
template <typename A> void io(A& a, ShrubPacket& p);
template <typename A> void io(A& a, ShrubClass& c);
template <typename A> void io(A& a, TiePacket& p);
template <typename A> void io(A& a, TieClass& c);
template <typename A> void io(A& a, TfragImage& t);
template <typename A> void io(A& a, TfragEntry& t);
template <typename A> void io(A& a, ShrubKickVertex& v);
template <typename A> void io(A& a, TieKickVertex& v);
template <typename A> void io(A& a, TieSkel& k);
template <typename A> void io(A& a, TieDraw& d);

// (a type with an io() goes field by field: no padding bytes in the file; the others raw)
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

template <typename A> void io(A& a, ShrubKickVertex& v) {
    a.raw(v.pos);
    a.raw(v.q);
    a.raw(v.uv);
    a.raw(v.colour);
}
template <typename A> void io(A& a, TieKickVertex& v) {
    a.raw(v.pos);
    a.raw(v.q);
    a.raw(v.q1);
    a.raw(v.uv);
    a.raw(v.colour);
    a.raw(v.morph);
    a.raw(v.cull);
    a.raw(v.cull_a);
    a.raw(v.cull_b);
    a.raw(v.cull_bits);
}
template <typename A> void io(A& a, TieSkel& k) {
    a.raw(k.off);
    a.raw(k.w);
}
template <typename A> void io(A& a, Op& o) {
    a.raw(o.kind);
    a.raw(o.index);
    a.raw(o.tag);
}
template <typename A> void io(A& a, TexturePrim& t) {
    a.raw(t.ad);
    a.raw(t.n);
    a.raw(t.local_texture);
    a.raw(t.texture);
}
template <typename A> void io(A& a, ShrubPacket& p) {
    vec(a, p.vif);
    a.raw(p.header);
    vec(a, p.pos);
    vec(a, p.uv);
    vec(a, p.textures);
    vec(a, p.ops);
    vec(a, p.verts);
    a.raw(p.kick_ok);
    str(a, p.kick_note);
}
template <typename A> void io(A& a, ShrubClass& c) {
    a.raw(c.o_class);
    a.raw(c.index);
    vec(a, c.header);
    a.raw(c.texture_remap);
    vec(a, c.packets);
}
// a tie draw's ops: a vertex's without the qword it has none of
template <typename A> void tie_ops(A& a, std::vector<Op>& v) {
    size_t n = v.size();
    a.size(n);
    if (!a.ok) return;
    v.resize(n);
    for (auto& o : v) {
        a.raw(o.kind);
        a.raw(o.index);
        if (o.kind != OpKind::Vertex) a.raw(o.tag);
    }
}
template <typename A> void io(A& a, TieDraw& d) {
    vec(a, d.setups);
    a.raw(d.starts);
    vec(a, d.regs);
    a.raw(d.l0);
    a.raw(d.n);
    a.raw(d.ext);
    a.raw(d.chain);
    vec(a, d.list);
    vec(a, d.wonly);
    vec(a, d.skel);
    vec(a, d.cullq);
    tie_ops(a, d.ops);
    vec(a, d.verts);
    a.raw(d.kicks);
    a.raw(d.ncol);
    a.raw(d.endq);
    a.raw(d.endq_morph);
    a.raw(d.kick_ok);
    str(a, d.kick_note);
}
template <typename A> void io(A& a, TiePacket& p) {
    a.raw(p.lod);
    a.raw(p.index_in_lod);
    a.raw(p.entry);
    vec(a, p.data);
    vec(a, p.prims);
    vec(a, p.draws);
}
template <typename A> void io(A& a, TieClass& c) {
    a.raw(c.o_class);
    a.raw(c.index);
    vec(a, c.header);
    a.raw(c.texture_remap);
    a.raw(c.scale);
    vec(a, c.textures);
    vec(a, c.packets);
}
template <typename A> void io(A& a, TfragImage& t) {
    a.raw(t.colour_addr);
    a.raw(t.colour_count);
    a.raw(t.refs);
}
template <typename A> void io(A& a, TfragEntry& t) {
    a.raw(t.index);
    a.raw(t.header);
    vec(a, t.data);
    for (auto& l : t.lods) io(a, l);
    vec(a, t.textures);
}
template <typename A> void io(A& a, World& w) {
    uint32_t magic = kWorldMagic, version = kWorldVersion;
    a.raw(magic);
    a.raw(version);
    if (magic != kWorldMagic || version != kWorldVersion) {
        a.ok = false;
        return;
    }
    a.raw(w.level);
    vec(a, w.shrubs);
    vec(a, w.ties);
    vec(a, w.tfrags);
}

}  // namespace

bool write_world(const std::string& path, const World& w0) {
    W a;
    World w = w0;
    io(a, w);
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    f.write(reinterpret_cast<const char*>(a.b.data()), static_cast<std::streamsize>(a.b.size()));
    return static_cast<bool>(f);
}

bool read_world(const std::string& path, World& w) {
    R a;
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    a.b.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    io(a, w);
    return a.ok;
}

}  // namespace rac3::mrpw
