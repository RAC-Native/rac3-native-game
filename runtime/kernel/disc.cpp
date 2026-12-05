#include "disc.h"

#include "ee_memory.h"

#include <platform/platform.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <vector>

namespace rac3 {

namespace {
std::FILE* g_iso = nullptr;

// (M53) RAC3_PERF_DISC_COPY: 1 (default) the read's sectors put in EE RAM by one copy where ee_write's inline case holds for every
// byte; 0 byte by byte through ee_write as before; 2 (testing) byte by byte, then compared with the sectors (a summary at exit)
int disc_copy_mode() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_DISC_COPY");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    return m;
}
uint64_t g_disc_copy_n[4] = {0, 0, 0, 0};  // (reads copied whole; byte by byte; of those compared (=2); differing)
struct DiscCopyReport {
    ~DiscCopyReport() {
        if (g_disc_copy_n[0] + g_disc_copy_n[1] != 0)
            std::fprintf(stderr, "[perf] disc copy (M53): %llu reads copied whole, %llu byte by byte; compared %llu, %llu differ\n",
                         static_cast<unsigned long long>(g_disc_copy_n[0]), static_cast<unsigned long long>(g_disc_copy_n[1]),
                         static_cast<unsigned long long>(g_disc_copy_n[2]), static_cast<unsigned long long>(g_disc_copy_n[3]));
    }
} g_disc_copy_report;

// a positional read of whole sectors (pread; ReadFile at an offset on Windows), no shared position
bool read_sectors(std::FILE* f, uint32_t lba, uint32_t sectors, void* dst) {
    const size_t n = static_cast<size_t>(sectors) * 2048;
    size_t got = 0;
    while (got < n) {
        const int64_t r = platform::read_at(f, static_cast<uint64_t>(lba) * 2048 + got, static_cast<char*>(dst) + got, n - got);
        if (r <= 0) return false;
        got += static_cast<size_t>(r);
    }
    return true;
}
}  // namespace

std::string disc_path() {
    const char* env = std::getenv("RAC3_ISO");
    if (env != nullptr) return env;
    // the setup's link to the player's image, one name per region (the PAL disc's when it is the one
    // there); where links cannot be made (Windows without the privilege), the image's path written in a
    // text file beside it instead
    const std::string link = "assets/iso/rac3-ntsc-u.iso", pal_link = "assets/iso/rac3-pal.iso";
    std::error_code ec;
    if (std::filesystem::exists(link, ec)) return link;
    if (std::filesystem::exists(pal_link, ec)) return pal_link;
    std::ifstream f(disc_path_file());
    std::string p;
    if (f && std::getline(f, p)) {
        while (!p.empty() && (p.back() == '\r' || p.back() == '\n')) p.pop_back();
        if (!p.empty()) return p;
    }
    return link;
}

const char* disc_path_file() { return "assets/iso/disc-path.txt"; }

std::string disc_read_boot2(const std::string& path) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (f == nullptr) return "";
    auto rd = [f](uint32_t off, uint32_t n) {
        std::vector<uint8_t> b(n);
        if (std::fseek(f, static_cast<long>(off), SEEK_SET) != 0 || std::fread(b.data(), 1, n, f) != n) b.clear();
        return b;
    };
    std::string out;
    const std::vector<uint8_t> pvd = rd(16 * 2048, 2048);
    if (pvd.size() == 2048 && std::memcmp(&pvd[1], "CD001", 5) == 0) {
        uint32_t lba = 0, size = 0;
        std::memcpy(&lba, &pvd[156 + 2], 4);
        std::memcpy(&size, &pvd[156 + 10], 4);
        const std::vector<uint8_t> dir = size < 0x10000 ? rd(lba * 2048, size) : std::vector<uint8_t>{};
        for (size_t o = 0; o < dir.size();) {
            const uint8_t len = dir[o];
            if (len == 0) {
                o = (o / 2048 + 1) * 2048;
                continue;
            }
            if (o + len > dir.size() || len < 34) break;
            const std::string name(reinterpret_cast<const char*>(&dir[o + 33]), dir[o + 32]);
            if (name.rfind("SYSTEM.CNF", 0) == 0) {
                uint32_t flba = 0, fsize = 0;
                std::memcpy(&flba, &dir[o + 2], 4);
                std::memcpy(&fsize, &dir[o + 10], 4);
                const std::vector<uint8_t> cnf = fsize < 2048 ? rd(flba * 2048, fsize) : std::vector<uint8_t>{};
                const std::string txt(cnf.begin(), cnf.end());
                const size_t b = txt.find("cdrom0:\\");
                if (b != std::string::npos) {
                    const size_t e = txt.find_first_of(";\r\n", b + 8);
                    out = txt.substr(b + 8, e == std::string::npos ? std::string::npos : e - (b + 8));
                }
                break;
            }
            o += len;
        }
    }
    std::fclose(f);
    return out;
}

const std::string& disc_boot_elf() {
    static const std::string name = [] {
        const std::string b = disc_read_boot2(disc_path());
        if (b.empty()) return std::string(kReferenceBootElf);
        if (b != kReferenceBootElf) std::fprintf(stderr, "[disc] %s boots %s: another region's build\n", disc_path().c_str(), b.c_str());
        return b;
    }();
    return name;
}

std::string disc_boot_elf_path() { return "assets/dumps/" + disc_boot_elf(); }

bool disc_other_region() { return disc_boot_elf() != kReferenceBootElf; }

bool disc_open(const std::string& path) {
    if (g_iso != nullptr) return true;
    std::string p = path;
    if (p.empty()) p = disc_path();
    g_iso = std::fopen(p.c_str(), "rb");
    return g_iso != nullptr;
}

bool disc_is_open() { return g_iso != nullptr; }

bool disc_read(uint32_t lba, uint32_t sectors, void* dst) {
    if (g_iso == nullptr && !disc_open()) return false;
    return read_sectors(g_iso, lba, sectors, dst);
}

void disc_will_need(uint32_t lba, uint32_t sectors) {
    // (M53) RAC3_PERF_DISC_PREFETCH: 1 (default) the hint given (a game's disc read queued to the IOP: its sectors in the system's cache by
    // the time the IOP's time comes to read them - level 23's 1.2 MB WAD read at its frame 8166 met a cold cache, ~3 ms off the CPU); 0 none
    static const bool on = [] {
        const char* e = std::getenv("RAC3_PERF_DISC_PREFETCH");
        return e == nullptr || std::atoi(e) != 0;
    }();
    if (!on) return;
    if (g_iso == nullptr && !disc_open()) return;
    platform::will_need(g_iso, static_cast<uint64_t>(lba) * 2048, static_cast<uint64_t>(sectors) * 2048);
}

bool disc_read_ee(uint32_t ee_dst, uint32_t lba, uint32_t sectors) {
    std::vector<uint8_t> buf(static_cast<size_t>(sectors) * 2048);
    if (!disc_read(lba, sectors, buf.data())) return false;
    // (M53, RAC3_PERF_DISC_COPY) the sectors into EE RAM as one copy where every byte's ee_write is its inline case (RAM 1 ..
    // g_fast_last: no journal, no watch - the same bytes at the same places); else byte by byte through ee_write as before
    const int mode = disc_copy_mode();
    const uint32_t n = static_cast<uint32_t>(buf.size());
    const bool fast = mode != 0 && n != 0 && ee_dst - 1u < ee_detail::g_fast_last && ee_dst + n - 2u < ee_detail::g_fast_last && ee_dst + n - 1u > ee_dst - 1u;
    if (fast && mode == 1) {
        std::memcpy(ee_detail::g_ram + ee_dst, buf.data(), n);
        ++g_disc_copy_n[0];
    } else {
        for (size_t i = 0; i < buf.size(); ++i) ee_write<uint8_t>(ee_dst + static_cast<uint32_t>(i), buf[i]);
        ++g_disc_copy_n[1];
        if (fast) {  // (=2, testing: the byte loop's result compared with the copy's - the sectors at the same place)
            ++g_disc_copy_n[2];
            if (std::memcmp(ee_detail::g_ram + ee_dst, buf.data(), n) != 0) ++g_disc_copy_n[3];
        }
    }
    return true;
}

namespace {
std::mutex g_data_lock;
std::vector<std::FILE*> g_data_files;
}  // namespace

const std::vector<DataDisc>& disc_data_discs() {
    static const std::vector<DataDisc> discs = [] {
        std::vector<DataDisc> out;
        std::ifstream f("assets/iso/data-discs.txt");
        std::string p;
        while (f && std::getline(f, p)) {
            while (!p.empty() && (p.back() == '\r' || p.back() == '\n')) p.pop_back();
            if (p.empty() || p[0] == '#') continue;
            out.push_back({p, disc_read_boot2(p)});
        }
        return out;
    }();
    return discs;
}

bool disc_data_read(size_t index, uint32_t lba, uint32_t sectors, void* dst) {
    const auto& discs = disc_data_discs();
    if (index >= discs.size()) return false;
    std::FILE* f = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_data_lock);
        if (g_data_files.size() < discs.size()) g_data_files.resize(discs.size(), nullptr);
        if (g_data_files[index] == nullptr) g_data_files[index] = std::fopen(discs[index].path.c_str(), "rb");
        f = g_data_files[index];
    }
    return f != nullptr && read_sectors(f, lba, sectors, dst);
}

}  // namespace rac3
