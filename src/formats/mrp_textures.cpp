// See mrp_textures.h.
#include <formats/mrp_textures.h>

#include <cstdio>
#include <cstring>

namespace rac3::formats {

bool write_textures(const std::string& path, const std::vector<Texture>& textures, std::string& error) {
    std::vector<std::uint8_t> b;
    auto put = [&](const void* p, std::size_t n) {
        const auto* c = static_cast<const std::uint8_t*>(p);
        b.insert(b.end(), c, c + n);
    };
    auto put32 = [&](std::uint32_t v) { put(&v, 4); };
    put32(kMrptMagic);
    put32(kMrptVersion);
    put32(static_cast<std::uint32_t>(textures.size()));
    for (const Texture& t : textures) {
        put32(t.index);
        put32(t.width);
        put32(t.height);
        put(t.palette.data(), 1024);
        put32(static_cast<std::uint32_t>(t.mips.size()));
        for (const auto& m : t.mips) {
            put32(static_cast<std::uint32_t>(m.size()));
            put(m.data(), m.size());
        }
    }
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (f == nullptr) {
        error = "cannot write " + path;
        return false;
    }
    const bool ok = std::fwrite(b.data(), 1, b.size(), f) == b.size();
    std::fclose(f);
    if (!ok) error = "cannot write " + path;
    return ok;
}

bool read_textures(const std::string& path, std::vector<Texture>& textures, std::string& error) {
    textures.clear();
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (f == nullptr) {
        error = "cannot read " + path;
        return false;
    }
    std::vector<std::uint8_t> b;
    std::uint8_t buf[65536];
    for (std::size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) b.insert(b.end(), buf, buf + n);
    std::fclose(f);
    std::size_t at = 0;
    auto get = [&](void* p, std::size_t n) {
        if (at + n > b.size()) return false;
        std::memcpy(p, b.data() + at, n);
        at += n;
        return true;
    };
    std::uint32_t head[3];
    if (!get(head, sizeof head) || head[0] != kMrptMagic || head[1] != kMrptVersion) {
        error = path + ": not an MRPT file of this version";
        return false;
    }
    for (std::uint32_t i = 0; i < head[2]; ++i) {
        Texture t;
        std::uint32_t n = 0;
        if (!get(&t.index, 4) || !get(&t.width, 4) || !get(&t.height, 4) || !get(t.palette.data(), 1024) || !get(&n, 4)) {
            error = path + ": cut short";
            return false;
        }
        for (std::uint32_t m = 0; m < n; ++m) {
            std::uint32_t size = 0;
            if (!get(&size, 4) || at + size > b.size()) {
                error = path + ": cut short";
                return false;
            }
            t.mips.emplace_back(b.data() + at, b.data() + at + size);
            at += size;
        }
        textures.push_back(std::move(t));
    }
    return true;
}

}  // namespace rac3::formats
