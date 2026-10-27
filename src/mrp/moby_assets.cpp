// See moby_assets.h. Host code.
#include <mrp/moby_assets.h>

#include <runtime/vu/vu1.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <memory>

namespace rac3::mrp {

namespace {

// A VIF list into `vu` (program starts in it are not run)
void vif_list(vu1::Vu1& vu, const uint8_t* p, size_t n) {
    for (size_t i = 0; i + 4 <= n;) {
        uint32_t code;
        std::memcpy(&code, p + i, 4);
        i += 4;
        const uint32_t nb = vu1::vif_data_bytes(vu, code);
        const uint32_t cmd = (code >> 24) & 0x7f;
        if (cmd == 0x14 || cmd == 0x15 || cmd == 0x17) continue;
        if (i + nb > n) break;
        vu1::vif1_command(vu, code & 0x7fffffffu, p + i, nullptr);
        i += nb;
    }
}
void pass_state(vu1::Vu1& vu) {
    vu.cl = vu.wl = 4;
    vu.mask = 0x20202020u;
    for (uint32_t& c : vu.col) c = 0x1000;
    vu.base = vu.tops = vu.top = 0;
}

}  // namespace

// orig: (none)
std::vector<uint8_t> moby_image(const Packet& p, std::vector<uint8_t>* written) {
    auto a = std::make_unique<vu1::Vu1>();
    pass_state(*a);
    vif_list(*a, p.vif.data(), p.vif.size());
    if (written != nullptr) {
        auto b = std::make_unique<vu1::Vu1>();
        pass_state(*b);
        std::fill(b->st.mem.begin(), b->st.mem.end(), static_cast<uint8_t>(0xa5));
        vif_list(*b, p.vif.data(), p.vif.size());
        written->assign(kMobyImageQwords, 0);
        for (uint32_t q = 0; q < kMobyImageQwords; ++q) {
            bool marker = true;
            for (int k = 0; k < 16; ++k) marker = marker && b->st.mem[16 * q + static_cast<uint32_t>(k)] == 0xa5;
            (*written)[q] = marker ? 0 : 1;
        }
    }
    return std::vector<uint8_t>(a->st.mem.begin(), a->st.mem.begin() + 16 * kMobyImageQwords);
}

// orig: (none)
bool derive_deps(Packet& p) {
    bool ok = true;
    for (Dep& d : p.deps) {
        if (d.qw == 0x123 || d.qw == 0x124) {
            const uint32_t* t = d.qw == 0x123 ? kMobyTagAd : kMobyTagV;
            d.w = {0, t[0], t[1], t[2]};
        } else if (16u * d.qw + 16 <= p.image.size())
            std::memcpy(d.w.data(), &p.image[16u * d.qw], 16);
        else
            ok = false;
        for (int l = 0; l < 4; ++l)
            if (((d.mask >> l) & 1) == 0) d.w[static_cast<size_t>(l)] = 0;
    }
    return ok;
}

// orig: (none)
void derive_images(MobyClass& c) {
    for (Packet& p : c.packets) {
        p.image = moby_image(p);
        derive_deps(p);
    }
}

// orig: (none)
std::string moby_level_dir(int level) { return level == kArmorDir ? std::string("armor") : level == kToc3Dir ? std::string("toc3") : "level" + std::to_string(level); }

// orig: (none)
bool load_mobys(const std::string& dir, int level, std::vector<MobyClass>& out) {
    namespace fs = std::filesystem;
    out.clear();
    std::error_code ec;
    const fs::path d = fs::path(dir) / moby_level_dir(level);
    if (!fs::is_directory(d, ec)) return false;
    std::vector<fs::path> files;
    for (const auto& e : fs::directory_iterator(d, ec))
        if (e.path().extension() == ".mrpm") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    for (const auto& f : files) {
        MobyClass c;
        if (!read_class(f.string(), c)) continue;
        derive_images(c);
        out.push_back(std::move(c));
    }
    return true;
}

}  // namespace rac3::mrp
