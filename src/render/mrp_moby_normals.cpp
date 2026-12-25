// The mobys' normals for Per-Pixel Lighting (mrp_moby_normals.h). Host code.
#include <render/mrp_moby_normals.h>

#include <algorithm>
#include <bit>
#include <cmath>

namespace rac3::mrpm {

namespace {
struct V3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
};
V3 cross(const V3& a, const V3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
V3 sub(const V3& a, const V3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }

// the angle bytes' normal, as the skinning makes it of its table of (cos, sin) pairs (src/mrp/moby_skin_ref.cpp)
V3 bind_normal(const uint8_t a[2]) {
    constexpr float k = 6.2831853f / 256.0f;
    const float u = static_cast<float>(a[0]) * k, v = static_cast<float>(a[1]) * k;
    return {std::cos(u) * std::cos(v), std::sin(u) * std::cos(v), std::sin(v)};
}
uint32_t snorm10(float v) { return static_cast<uint32_t>(static_cast<int32_t>(std::lround(std::clamp(v, -1.0f, 1.0f) * 511.0f))) & 0x3ffu; }
}  // namespace

MobyTris moby_tris(const mrp::MobyClass& c, size_t packet, const std::vector<std::array<uint8_t, 3>>& corners, uint32_t ns) {
    MobyTris t;
    t.group.assign(ns, -1);
    const mrp::Packet& p = c.packets[packet];
    std::vector<const mrp::SkinVertex*> of(ns, nullptr);
    if (p.skin_ok) {
        for (size_t s = 0; s < std::min<size_t>(ns, p.vertices.size()); ++s) of[s] = &p.vertices[s];
        // the duplicates: the vertex cache as the packets before this one of its LOD, and this one, leave it. Read backwards, the last
        // write to an entry first, until every entry asked for is found
        const size_t nd = p.vertices.size() < ns ? std::min<size_t>(p.duplicates.size(), ns - p.vertices.size()) : 0;
        std::array<const mrp::SkinVertex*, 0x200> cache{};
        std::array<bool, 0x200> asked{};
        size_t left = 0;
        for (size_t d = 0; d < nd; ++d) {
            bool& a = asked[p.duplicates[d] & 0x1ff];
            left += !a;
            a = true;
        }
        for (size_t k = packet + 1; k-- > 0 && left != 0;) {
            if (c.packets[k].lod != p.lod || !c.packets[k].skin_ok) continue;
            const auto& vs = c.packets[k].vertices;
            for (size_t i = vs.size(); i-- > 0 && left != 0;) {
                const size_t e = vs[i].cache_index & 0x1ff;
                if (!asked[e] || cache[e] != nullptr) continue;
                cache[e] = &vs[i];
                --left;
            }
        }
        for (size_t d = 0; d < nd; ++d) of[p.vertices.size() + d] = cache[p.duplicates[d] & 0x1ff];
    }
    for (uint32_t s = 0; s < ns; ++s)
        if (of[s] != nullptr) t.group[s] = of[s]->normal[0] | of[s]->normal[1] << 8;
    for (const std::array<uint8_t, 3>& k : corners) {
        if (k[0] >= ns || k[1] >= ns || k[2] >= ns || k[0] == k[1] || k[1] == k[2] || k[0] == k[2]) continue;
        MobyTris::Tri r;
        r.slot = k;
        V3 at[3], sum;
        bool known = true;
        for (size_t i = 0; i < 3 && known; ++i) {
            const mrp::SkinVertex* v = of[k[i]];
            known = v != nullptr;
            if (!known) break;
            at[i] = {static_cast<float>(v->pos[0]), static_cast<float>(v->pos[1]), static_cast<float>(v->pos[2])};
            const V3 n = bind_normal(v->normal);
            sum.x += n.x, sum.y += n.y, sum.z += n.z;
        }
        if (known) {
            const V3 f = cross(sub(at[1], at[0]), sub(at[2], at[0]));
            const float d = f.x * sum.x + f.y * sum.y + f.z * sum.z;
            r.side = static_cast<int8_t>(d > 0.0f ? 1 : d < 0.0f ? -1 : 0);
        }
        if (r.side != 0) t.tris.push_back(r);
    }
    return t;
}

void MobyNormals::add(const MobyTris& t, uint32_t ns, uint32_t pos, uint32_t out) { draws_.push_back({&t, ns, pos, out}); }

void MobyNormals::finish(uint32_t* words) {
    size_t slots = 0;
    for (const Draw& d : draws_) slots += d.ns;
    if (slots == 0) return;
    size_t cap = 64;
    while (cap < 2 * slots) cap *= 2;
    cells_.assign(cap, Cell{});
    cell_of_.assign(slots, ~0u);
    size_t base = 0;
    for (const Draw& d : draws_) {
        const uint32_t* p = words + d.pos;
        for (uint32_t s = 0; s < d.ns; ++s) {
            const int32_t g = d.t->group[s];
            if (g < 0) continue;
            uint64_t key = static_cast<uint64_t>(g);
            for (int l = 0; l < 3; ++l) key = key << 16 | static_cast<uint16_t>(static_cast<int32_t>(std::bit_cast<float>(p[3 * s + static_cast<uint32_t>(l)])));
            key += key == 0;
            size_t at = static_cast<size_t>((key * 0x9e3779b97f4a7c15ull) >> 32) & (cap - 1);
            while (cells_[at].key != 0 && cells_[at].key != key) at = (at + 1) & (cap - 1);
            cells_[at].key = key;
            cell_of_[base + s] = static_cast<uint32_t>(at);
        }
        for (const MobyTris::Tri& r : d.t->tris) {
            V3 v[3];
            for (size_t i = 0; i < 3; ++i) {
                const uint32_t* q = p + 3 * r.slot[i];
                v[i] = {std::bit_cast<float>(q[0]), std::bit_cast<float>(q[1]), std::bit_cast<float>(q[2])};
            }
            // (the cross product's length: a face counts by its area)
            const V3 f = cross(sub(v[1], v[0]), sub(v[2], v[0]));
            const float k = r.side;
            for (const uint8_t s : r.slot) {
                const uint32_t c = cell_of_[base + s];
                if (c == ~0u) continue;
                cells_[c].n[0] += k * f.x, cells_[c].n[1] += k * f.y, cells_[c].n[2] += k * f.z;
            }
        }
        base += d.ns;
    }
    base = 0;
    for (const Draw& d : draws_) {
        for (uint32_t s = 0; s < d.ns; ++s) {
            const uint32_t c = cell_of_[base + s];
            uint32_t w = 0;
            if (c != ~0u) {
                const float* n = cells_[c].n;
                const float l2 = n[0] * n[0] + n[1] * n[1] + n[2] * n[2];
                if (l2 > 0.0f) {
                    const float k = 1.0f / std::sqrt(l2);
                    w = snorm10(n[0] * k) | snorm10(n[1] * k) << 10 | snorm10(n[2] * k) << 20;
                }
            }
            words[d.out + s] = w;
        }
        base += d.ns;
    }
    draws_.clear();
}

}  // namespace rac3::mrpm
