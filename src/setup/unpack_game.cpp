// rac3-unpack <dir>: the setup's first step (tools/setup.py). The game's executable unpacked by the ported loader, as the
// boot ELF's stub leaves it in EE memory, written for the tools that read the game's code (tools/codegen, Ghidra):
// <dir>/rac3_main.bin (from 0x100000: the core and the boot module) and <dir>/rac3_main_hi.bin (from 0x1800000), each to
// the end of its last record (the word the stub's inclusive copy adds included), and <dir>/rac3_main.records.txt (each
// record: dest, size, type).
//
// A program of its own, apart from rac3-native: the code generators read what it writes, and rac3-native links the code
// they generate, so the setup builds this one first (configured with RAC3_NO_GENERATED, src/game/CMakeLists.txt). It
// links only the loader (src/game/loader/) and the hardware layer. (rac3-native --unpack-game does the same.)
//
// rac3-unpack <dir> <elf> <name>: another executable of the disc packed by the same stub (the multiplayer's I5BOOTN.ELF, which
// the main menu's MULTIPLAYER runs by LoadExecPS2: docs/reversing/multiplayer.md), unpacked the same way to <dir>/<name>.bin,
// <name>_hi.bin, <name>.records.txt.
#include <game/loader/loader.h>
#include <runtime/kernel/ee_memory.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include <string>

using namespace rac3;

namespace {

// orig: (host) the setup's use of the ported loader 0x800488
int unpack_game(const std::string& dir, const std::string& elf, const std::string& name) {
    init_memory();
    if (!elf.empty()) {  // (its PT_LOAD over the boot ELF's, as the kernel's LoadExecPS2 loads it: the rest of memsz zero)
        std::ifstream f(elf, std::ios::binary);
        uint32_t phoff = 0, ph[8] = {};
        f.seekg(0x1c);
        f.read(reinterpret_cast<char*>(&phoff), 4);
        f.seekg(phoff);
        f.read(reinterpret_cast<char*>(ph), sizeof ph);
        if (!f || ph[0] != 1 || ph[2] + ph[5] > 0x02000000u || ph[4] > ph[5]) throw std::runtime_error("not a one-segment PS2 ELF: " + elf);
        std::fill_n(ee_get_ram_base() + ph[2], ph[5], 0);
        f.seekg(ph[1]);
        f.read(reinterpret_cast<char*>(ee_get_ram_base() + ph[2]), ph[4]);
        if (!f) throw std::runtime_error("short ELF: " + elf);
    }
    stub_unpack();
    uint32_t end_lo = 0, end_hi = 0;
    std::ofstream list(dir + "/" + name + ".records.txt");
    list << "# the records of the game's executable, as the boot ELF's loader copies them: dest size type\n";
    const uint32_t blo = ee_read<uint32_t>(0x0080049cu) & 0xffffu;  // (the stub's buffer, as stub_unpack reads it)
    for (uint32_t p = ((ee_read<uint32_t>(0x00800498u) & 0xffffu) << 16) + blo - ((blo & 0x8000u) << 1), entry = 0;;) {  // the record walk of 0x800488
        const uint32_t dest = ee_read<uint32_t>(p), size = ee_read<uint32_t>(p + 4), e = ee_read<uint32_t>(p + 0xc);
        if (entry == 0) {
            entry = e;
            char line[48];
            std::snprintf(line, sizeof line, "# entry 0x%08x\n", e);
            list << line;
        } else if (e != entry) break;
        char line[64];
        std::snprintf(line, sizeof line, "0x%08x 0x%08x 0x%x\n", dest, size, ee_read<uint32_t>(p + 8));
        list << line;
        uint32_t& end = dest >= 0x01800000u ? end_hi : end_lo;
        const bool by_doublewords = (size & 7) == 0 && ((p + 0x10) & 7) == 0 && (dest & 7) == 0;
        end = std::max(end, dest + size + (by_doublewords ? 0u : 4u));  // (the word copy runs one word past)
        p += 0x10 + size;
    }
    auto write = [&](const char* file, uint32_t from, uint32_t to) {
        std::ofstream out(dir + "/" + file, std::ios::binary);
        out.write(reinterpret_cast<const char*>(ee_get_ram_base() + from), to - from);
        std::printf("[setup] %s/%s: 0x%08x..0x%08x\n", dir.c_str(), file, from, to);
        return static_cast<bool>(out);
    };
    const bool ok = write((name + ".bin").c_str(), 0x00100000u, end_lo) && (end_hi == 0 || write((name + "_hi.bin").c_str(), 0x01800000u, end_hi));
    shutdown_memory();
    return ok ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2 && argc != 4) {
        std::fprintf(stderr, "usage: rac3-unpack <dir> [<elf> <name>]  (run by ./setup.sh: the boot ELF and the disc from assets/)\n");
        return 2;
    }
    try {
        return argc == 2 ? unpack_game(argv[1], "", "rac3_main") : unpack_game(argv[1], argv[2], argv[3]);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "rac3-unpack: %s\n", e.what());
        return 1;
    }
}
