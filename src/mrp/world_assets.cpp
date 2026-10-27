// The MRP world asset's derived images and loading: see world_assets.h (rac1-native-game's mrp_world_assets.cpp). Host code.
#include <mrp/world_assets.h>

#include <runtime/vu/vu1.h>

#include <algorithm>
#include <cstring>
#include <memory>

namespace rac3::mrpw {

namespace {

// A VIF list (codes and their data) into the image; program starts in it are not run.
void vif_list(vu1::Vu1& vu, const uint8_t* p, size_t n) {
    for (size_t i = 0; i + 4 <= n;) {
        uint32_t code;
        std::memcpy(&code, p + i, 4);
        i += 4;
        const uint32_t nb = vu1::vif_data_bytes(vu, code);
        const uint32_t cmd = (code >> 24) & 0x7f;
        if (cmd == 0x14 || cmd == 0x15 || cmd == 0x17) {
            i += nb;
            continue;
        }
        if (i + nb > n) break;
        vu1::vif1_command(vu, code & 0x7fffffffu, p + i, nullptr);
        i += nb;
    }
}

}  // namespace

// orig: (none)
std::vector<uint8_t> shrub_image(const ShrubPacket& p) {
    auto vu = std::make_unique<vu1::Vu1>();
    vif_list(*vu, p.vif.data(), p.vif.size());
    uint32_t top = 0;
    for (uint32_t q = 0; q < 0x400; ++q)
        for (int b = 0; b < 16; ++b)
            if (vu->st.mem[16 * q + static_cast<uint32_t>(b)] != 0) top = q + 1;
    return std::vector<uint8_t>(vu->st.mem.begin(), vu->st.mem.begin() + static_cast<long>(top) * 16);
}

// orig: (none)
std::vector<uint8_t> shrub_written(const ShrubPacket& p) {
    auto vu = std::make_unique<vu1::Vu1>();
    std::fill(vu->st.mem.begin(), vu->st.mem.end(), static_cast<uint8_t>(0xa5));
    vif_list(*vu, p.vif.data(), p.vif.size());
    std::vector<uint8_t> w(0x400, 0);
    uint32_t top = 0;
    for (uint32_t q = 0; q < 0x400; ++q) {
        bool marker = true;
        for (int k = 0; k < 16; ++k) marker = marker && vu->st.mem[16 * q + static_cast<uint32_t>(k)] == 0xa5;
        w[q] = marker ? 0 : 1;
        if (!marker) top = q + 1;
    }
    w.resize(top);
    return w;
}

// orig: (none)
void tfrag_image(const TfragEntry& t, int lod, TfragImage& im) {
    auto run = [&](vu1::Vu1& vu) {
        for (const auto& r : im.refs) {
            if (r[1] == 0) continue;
            vu.cl = vu.wl = 4;
            const size_t off = 16u * r[0], len = 16u * r[1];
            if (off + len > t.data.size()) continue;
            vif_list(vu, t.data.data() + off, len);
        }
    };
    (void)lod;
    // (run twice: on zeroes for the image, on a marker for which qwords the lists write)
    auto a = std::make_unique<vu1::Vu1>(), b = std::make_unique<vu1::Vu1>();
    std::fill(b->st.mem.begin(), b->st.mem.end(), static_cast<uint8_t>(0xa5));
    run(*a);
    run(*b);
    uint32_t top = 0;
    im.written.assign(0x148, 0);
    for (uint32_t q = 0; q < 0x148; ++q) {
        bool marker = true;
        for (int k = 0; k < 16; ++k) marker = marker && b->st.mem[16 * q + static_cast<uint32_t>(k)] == 0xa5;
        im.written[q] = marker ? 0 : 1;
        if (!marker) top = q + 1;
    }
    im.written.resize(top);
    im.image.assign(a->st.mem.begin(), a->st.mem.begin() + static_cast<long>(top) * 16);
}

// orig: (none)
std::vector<uint8_t> tie_vif(const TieClass& c, const TiePacket& p) {
    std::vector<uint8_t> v;
    auto code = [&](uint32_t x, const uint8_t* data = nullptr, size_t n = 0) {
        const uint8_t* b = reinterpret_cast<const uint8_t*>(&x);
        v.insert(v.end(), b, b + 4);
        if (data != nullptr) v.insert(v.end(), data, data + n);
    };
    const uint32_t pn = static_cast<uint32_t>(p.prims.size()), hnum = p.entry[6], vofs = p.entry[8], vqwc = p.entry[9];
    if (p.data.size() < 16 * (static_cast<size_t>(vofs) + vqwc) || p.data.size() < 0x20 + 4 * static_cast<size_t>(hnum)) return v;
    code(0x05000000u);
    code(0x6c010000u, p.data.data(), 16);
    for (uint32_t t = 0; t < pn; ++t) {
        const int32_t k = p.prims[t];
        if (k < 0 || static_cast<size_t>(k) >= c.textures.size()) return {};
        code(0x05000000u);
        code(0x6c050000u | (1 + 5 * t), reinterpret_cast<const uint8_t*>(c.textures[static_cast<size_t>(k)].ad.data()), 0x50);
    }
    code(0x6e004000u | hnum << 16 | (1 + 5 * pn), p.data.data() + 0x20, 4 * static_cast<size_t>(hnum));
    code(0x14000006u);
    code(0x6d000030u | (2 * vqwc) << 16, p.data.data() + 16 * static_cast<size_t>(vofs), 16 * static_cast<size_t>(vqwc));
    return v;
}

// orig: (none)
void derive_images(World& w) {
    for (auto& c : w.shrubs)
        for (auto& p : c.packets) p.image = shrub_image(p);
    for (auto& c : w.ties)
        for (auto& p : c.packets) p.vif = tie_vif(c, p);
    for (auto& t : w.tfrags)
        for (int l = 0; l < 3; ++l) tfrag_image(t, l, t.lods[static_cast<size_t>(l)]);
}

// orig: (none)
std::string level_dir_name(int level) { return "level" + std::to_string(level); }

// orig: (none)
bool load_world(const std::string& dir, int level, World& w) {
    if (!read_world(dir + "/" + level_dir_name(level) + "/world.mrpw", w)) return false;
    derive_images(w);
    return true;
}

}  // namespace rac3::mrpw
