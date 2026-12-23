// orig: (none) src/formats/generated_pack.h
#include <formats/generated_pack.h>

#include <rac/content/asset_pack.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>

namespace rac3::generated {
namespace fs = std::filesystem;

namespace {

const rac::content::AssetPack* pack() {
    static rac::content::AssetPack p;
    static std::once_flag once;
    std::call_once(once, [] {
        std::error_code ec;
        if (!fs::is_regular_file(kPack, ec)) return;
        std::string err;
        if (p.open(kPack, err))
            std::fprintf(stderr, "[assets] %s: %zu files\n", kPack, p.count());
        else
            std::fprintf(stderr, "[assets] %s not read: %s\n", kPack, err.c_str());
    });
    return p.is_open() ? &p : nullptr;
}

// the path's name in the pack ("moby/level3/112.mrpm"), or "" when it is not under the folder
std::string name_of(const fs::path& path) {
    std::error_code ec;
    const fs::path a = fs::absolute(path, ec).lexically_normal(), r = fs::absolute(kRoot, ec).lexically_normal();
    const fs::path rel = a.lexically_relative(r);
    if (rel.empty() || *rel.begin() == "..") return {};
    return rel.generic_string();
}

// the directory's files with the extension: name -> path, the loose ones over the pack's
std::map<std::string, fs::path> listing(const fs::path& dir, const char* ext) {
    std::map<std::string, fs::path> out;
    if (const auto* p = pack()) {
        const std::string under = name_of(dir);
        if (!under.empty()) {
            const std::string prefix = under + "/";
            auto [first, n] = p->under(prefix);
            for (std::size_t i = first; i < first + n; ++i) {
                const std::string_view nm = p->name(i).substr(prefix.size());
                if (nm.find('/') != std::string_view::npos) continue;  // (a subdirectory's)
                const fs::path f(std::string{nm});
                if (f.extension() == ext) out[f.filename().string()] = dir / f;
            }
        }
    }
    std::error_code ec;
    if (fs::is_directory(dir, ec))
        for (const auto& e : fs::directory_iterator(dir, ec))
            if (e.path().extension() == ext) out[e.path().filename().string()] = e.path();
    return out;
}

}  // namespace

bool pack_open() { return pack() != nullptr; }

bool is_dir(const fs::path& dir) {
    std::error_code ec;
    if (fs::is_directory(dir, ec)) return true;
    const auto* p = pack();
    if (p == nullptr) return false;
    const std::string under = name_of(dir);
    if (under.empty()) return fs::absolute(dir, ec).lexically_normal() == fs::absolute(kRoot, ec).lexically_normal() && p->count() != 0;
    return p->under(under + "/").second != 0;
}

bool read(const fs::path& path, std::vector<std::uint8_t>& out) {
    out.clear();
    std::ifstream f(path, std::ios::binary);
    if (f) {
        out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
        return true;
    }
    const auto* p = pack();
    if (p == nullptr) return false;
    const std::string nm = name_of(path);
    return !nm.empty() && p->read(nm, out);
}

std::vector<std::pair<int, fs::path>> numbered(const fs::path& dir, const char* ext) {
    std::vector<std::pair<int, fs::path>> out;
    for (const auto& [nm, path] : listing(dir, ext)) out.emplace_back(std::atoi(path.stem().string().c_str()), path);
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<fs::path> files(const fs::path& dir, const char* ext) {
    std::vector<fs::path> out;
    for (const auto& [nm, path] : listing(dir, ext)) out.push_back(path);
    return out;  // (by name: the map's order)
}

}  // namespace rac3::generated
