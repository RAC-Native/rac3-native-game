#include <runtime/kernel/ee_memory.h>
#include <runtime/kernel/ee_guard.h>
#include <runtime/kernel/ee_journal.h>
#include <runtime/kernel/ee_read_watch.h>
#include <runtime/kernel/disc.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <platform/platform.h>
#include <algorithm>
#include <vector>
#include <stdexcept>
#include <string>
#include <fstream>
#include <iostream>
#include <map>
#include <dlfcn.h>
#include <execinfo.h>

namespace rac3 {

static std::vector<u8> g_ram_buffer;
static std::vector<u8> g_scratchpad_buffer;

constexpr u32 RAM_SIZE = 64 * 1024 * 1024; // 64MB
constexpr u32 SCRATCHPAD_SIZE = 16 * 1024;  // 16KB
constexpr u32 SCRATCHPAD_START = 0x70000000;
constexpr u32 SCRATCHPAD_END = 0x70004000;

namespace ee_detail {
u8* g_ram = nullptr;
u8* g_spr = nullptr;
u32 g_fast_last = 0;
u32 g_read_last = 0;
const u8* g_jseen = nullptr;
}  // namespace ee_detail
namespace {
// testing (RAC3_READ_WATCH=<lo>-<hi>,..: hex): the reads of those ranges noted with the host's call stack, by phase
// (ee_read_watch_phase); the inline read path then stops below the lowest range, every read above it takes the slow path
struct WatchRange {
    u32 lo, hi;
};
std::vector<WatchRange> g_watch;
u32 g_watch_floor = 0;
bool g_watch_read = false;
int g_watch_phase = -1;  // (-1: not noted, until the first draw frame)
struct WatchKey {
    int phase;
    u32 line;
    void* ret[4];
    bool operator<(const WatchKey& o) const {
        if (phase != o.phase) return phase < o.phase;
        if (line != o.line) return line < o.line;
        return std::memcmp(ret, o.ret, sizeof ret) < 0;
    }
};
std::map<WatchKey, u64> g_watch_hits;
bool g_watch_writes = false;  // (RAC3_WRITE_WATCH: the writes noted instead of the reads)
// (RAC3_ACCESS_MAP=<file>: per 16-byte line of RAM, bit 0 written in the draw frame, bit 1 read outside it, bit 2 written
// outside it; every access then takes the slow path; the map written at exit)
std::vector<u8> g_access;
const char* g_access_file = nullptr;
void watch_read() {
    g_watch_read = true;
    if ((g_access_file = std::getenv("RAC3_ACCESS_MAP")) != nullptr) {
        g_access.assign(RAM_SIZE / 16 / 2, 0);  // (32 MB of RAM)
        g_watch_floor = 0;
        std::fprintf(stderr, "[watch] the access map: every access on the slow path\n");
        return;
    }
    const char* e = std::getenv("RAC3_READ_WATCH");
    if (e == nullptr) {
        e = std::getenv("RAC3_WRITE_WATCH");
        g_watch_writes = e != nullptr;
    }
    if (e == nullptr) return;
    for (const char* p = e; *p != '\0';) {
        char* q = nullptr;
        const u32 lo = static_cast<u32>(std::strtoul(p, &q, 16));
        if (q == p || *q != '-') break;
        p = q + 1;
        const u32 hi = static_cast<u32>(std::strtoul(p, &q, 16));
        if (q == p) break;
        g_watch.push_back({lo, hi});
        p = *q == ',' ? q + 1 : q;
    }
    std::sort(g_watch.begin(), g_watch.end(), [](const WatchRange& a, const WatchRange& b) { return a.lo < b.lo; });
    g_watch_floor = RAM_SIZE - 1u;
    for (const WatchRange& r : g_watch) g_watch_floor = std::min(g_watch_floor, r.lo);
    if (!g_watch.empty()) std::fprintf(stderr, "[watch] %zu read ranges, the inline reads below %06x\n", g_watch.size(), g_watch_floor);
}
void watch_note(u32 vaddr) {
    if (g_watch_phase < 0) return;
    // (the ranges sorted by start, not overlapping: the last one starting at or below the address)
    const auto it = std::upper_bound(g_watch.begin(), g_watch.end(), vaddr, [](u32 a, const WatchRange& r) { return a < r.lo; });
    if (it == g_watch.begin() || vaddr >= std::prev(it)->hi) return;
    WatchKey k{};
    k.phase = g_watch_phase;
    static const bool exact = std::getenv("RAC3_WATCH_EXACT") != nullptr;  // (testing: the address itself, not its line)
    k.line = exact ? vaddr : vaddr & ~15u;
    if (g_watch_phase == 0 || g_watch_writes) {  // (the draw frame's reads counted by line only)
        void* bt[8] = {};
        const int n = backtrace(bt, 8);
        for (int i = 0; i < 4 && i + 2 < n; ++i) k.ret[i] = bt[i + 2];
    }
    ++g_watch_hits[k];
}
// (M26) the bridge guard (runtime/kernel/ee_guard.h): every access on the slow path, handed to it
EeGuardFn g_guard = nullptr;
// the inline path's view of the buffers, after each change of them
void fast_path_update(bool journal_on) {
    if (!g_watch_read) watch_read();
    ee_detail::g_ram = g_ram_buffer.empty() ? nullptr : g_ram_buffer.data();
    ee_detail::g_spr = g_scratchpad_buffer.empty() || g_guard != nullptr ? nullptr : g_scratchpad_buffer.data();
    const bool all = !g_access.empty() || g_guard != nullptr;
    ee_detail::g_fast_last = g_ram_buffer.empty() || journal_on || all ? 0u : (g_watch.empty() ? RAM_SIZE - 1u : g_watch_floor);
    ee_detail::g_read_last = g_ram_buffer.empty() || all ? 0u : (g_watch.empty() || g_watch_writes ? RAM_SIZE - 1u : g_watch_floor);
}
}  // namespace

void ee_guard_install(EeGuardFn fn) {
    g_guard = fn;
    fast_path_update(ee_journal_active());
}
bool ee_guard_installed() { return g_guard != nullptr; }

bool g_watch_stopped = false;
void ee_read_watch_phase(int phase) { g_watch_phase = g_watch_stopped ? -1 : phase; }
bool ee_read_watch_any() { return !g_access.empty() || !g_watch.empty(); }

void ee_read_watch_stop() {
    g_watch_stopped = true;
    g_watch_phase = -1;
}

void ee_read_watch_report() {
    if (!g_access.empty() && g_access_file != nullptr) {
        std::ofstream out(g_access_file, std::ios::binary);
        out.write(reinterpret_cast<const char*>(g_access.data()), static_cast<std::streamsize>(g_access.size()));
        std::fprintf(stderr, "[watch] the access map written: %s\n", g_access_file);
    }
    if (g_watch.empty()) return;
    Dl_info di{};
    const uintptr_t base = dladdr(reinterpret_cast<void*>(&ee_read_watch_report), &di) != 0 ? reinterpret_cast<uintptr_t>(di.dli_fbase) : 0;
    std::fprintf(stderr, "[watch] %zu read sites (phase, line, the host's return addresses as offsets in the binary, reads):\n", g_watch_hits.size());
    for (const auto& [k, n] : g_watch_hits) {
        std::fprintf(stderr, "[watch] %d %06x", k.phase, k.line);
        for (void* r : k.ret) std::fprintf(stderr, " %lx", static_cast<unsigned long>(reinterpret_cast<uintptr_t>(r) - base));
        std::fprintf(stderr, " %llu\n", static_cast<unsigned long long>(n));
    }
}

void init_memory() {
    if (g_ram_buffer.empty()) {
        g_ram_buffer.resize(RAM_SIZE, 0);
        
        // Load the base ELF PT_LOAD segment if available
        // the disc's own boot ELF (SCUS_973.53, or the PAL disc's SCES_524.56), its PT_LOAD as its program
        // header gives it, as the PS2's kernel loads it (SCUS_973.53: the loader, offset 0x1000, 0xbb1fa bytes at 0x800000;
        // its .bss is left zero)
        const std::string elf_path = disc_boot_elf_path();
        std::ifstream file(elf_path, std::ios::binary);
        if (file.is_open()) {
            u32 ph[8] = {};
            u32 phoff = 0;
            file.seekg(0x1c, std::ios::beg);
            file.read(reinterpret_cast<char*>(&phoff), 4);
            file.seekg(phoff, std::ios::beg);
            file.read(reinterpret_cast<char*>(ph), sizeof ph);
            file.seekg(ph[1], std::ios::beg);
            const u32 segment_vaddr = ph[2];
            const u32 segment_size = ph[4];
            if (segment_vaddr + segment_size <= RAM_SIZE) {
                file.read(reinterpret_cast<char*>(g_ram_buffer.data() + segment_vaddr), segment_size);
                std::cout << "[EE Memory] Loaded base ELF segment (size: " << segment_size << " bytes) to 0x" << std::hex << segment_vaddr << std::dec << std::endl;
            }
        } else {
            std::cerr << "[EE Memory] WARNING: Could not open base ELF dump: " << elf_path << std::endl;
        }
    }
    if (g_scratchpad_buffer.empty()) {
        g_scratchpad_buffer.resize(SCRATCHPAD_SIZE, 0);
    }
    fast_path_update(false);
}

void shutdown_memory() {
    g_ram_buffer.clear();
    g_ram_buffer.shrink_to_fit();
    g_scratchpad_buffer.clear();
    g_scratchpad_buffer.shrink_to_fit();
    fast_path_update(false);
}

// (M24) bytes appended to a vector by resize and memcpy: vector<uint8_t>::insert of a pointer range compiles to a byte loop here
// (GCC 15, -O2), a tenth of the game thread's time on level 1 in the stream captures and the journal
[[maybe_unused]] inline void append_bytes(std::vector<uint8_t>& v, const uint8_t* b, const uint8_t* e) {
    const size_t at = v.size(), n = static_cast<size_t>(e - b);
    v.resize(at + n);
    if (n != 0) std::memcpy(v.data() + at, b, n);
}
bool g_ee_null_is_ram = false;
bool g_ee_oob_is_zero = false;

// The journal: while on, the first access to each 4 KB page of RAM (and the page after it: an access through a
// pointer may run past the page's end) saves the page; the scratchpad is saved whole when it starts.
namespace {
constexpr u32 JPAGE = 4096;
bool g_journal_on = false;
std::vector<u8> g_journal_seen;    // per page: saved
std::vector<u32> g_journal_pages;  // the pages saved, in order
std::vector<u8> g_journal_data;    // their bytes (JPAGE each, in g_journal_pages' order)
// (perf W4) the bytes of g_journal_data in use: the vector kept at least that large and grown only past its size, so a page saved is
// copied in without the zero-fill of a resize first (append_bytes' resize: 1.3 % of the game thread widened). ee_journal_end_pages
// hands the storage out at the largest size yet (the caller's last one comes back in its place), so after the first frames nothing
// is filled again. RAC3_PERF_JOURNAL_NOFILL=0: as before
size_t g_journal_used = 0;
bool journal_nofill() {
    static const bool on = std::getenv("RAC3_PERF_JOURNAL_NOFILL") == nullptr || std::atoi(std::getenv("RAC3_PERF_JOURNAL_NOFILL")) != 0;
    return on;
}
std::vector<u8> g_journal_spr;
u32 g_skip_lo = 0, g_skip_hi = 0;  // (ee_journal_skip: pages [lo, hi) of the next journal)
bool g_skip_undo = false;
EeJournalSkipFn g_skip_fn = nullptr;
void* g_skip_ctx = nullptr;
// (M31, ee_journal_known) per page: noted, not saved (the caller has its bytes before); the pages so marked
std::vector<u8> g_known;
std::vector<u32> g_known_pages;
bool g_known_pending = false, g_known_on = false;  // (set for the next journal; the journal going on uses them)
size_t g_known_noted = 0;                           // (the journal going on: its pages noted without bytes)
void known_clear() {
    for (const u32 p : g_known_pages) g_known[p] = 0;
    g_known_pages.clear();
    g_known_pending = g_known_on = false;
    g_known_noted = 0;
}
// (`size` != 0: the pages of [phys, phys + size) only; 0: the page and the next one)
void journal_touch(u32 phys, u32 size) {
    const u32 last = size != 0 ? (phys + size - 1) / JPAGE : phys / JPAGE + 1;
    for (u32 p = phys / JPAGE, e = std::min<u32>(last + 1, RAM_SIZE / JPAGE); p < e; ++p) {
        if (g_journal_seen[p] != 0) continue;
        g_journal_seen[p] = 1;
        if (g_known_on && g_known[p] != 0) {  // (M31: noted, not saved)
            g_journal_pages.push_back(p | 0x40000000u);
            ++g_known_noted;
            continue;
        }
        if (p >= g_skip_lo && p < g_skip_hi && !g_skip_undo && g_skip_fn == nullptr) {  // (not saved: ee_journal_skip; seen, cleared at the end)
            g_journal_pages.push_back(p | 0x80000000u);
            continue;
        }
        g_journal_pages.push_back(p);
        const u8* src = g_ram_buffer.data() + static_cast<size_t>(p) * JPAGE;
        // (host, M8: rac1's RAC1_PERF_COPIES) the page appended as it is, not zero-filled first and copied over (RAC3_PERF_COPIES=0: as
        // before): the widened view's picture run journals every draw frame
        static const bool append = std::getenv("RAC3_PERF_COPIES") == nullptr || std::atoi(std::getenv("RAC3_PERF_COPIES")) != 0;
        if (journal_nofill()) {
            if (g_journal_used + JPAGE > g_journal_data.size()) g_journal_data.resize(std::max<size_t>(2 * g_journal_data.size(), g_journal_used + 64 * JPAGE));
            std::memcpy(g_journal_data.data() + g_journal_used, src, JPAGE);
            g_journal_used += JPAGE;
        } else if (append) {
            append_bytes(g_journal_data, src, src + JPAGE);
        } else {
            const size_t at = g_journal_data.size();
            g_journal_data.resize(at + JPAGE);
            std::memcpy(g_journal_data.data() + at, src, JPAGE);
        }
    }
}
}  // namespace

void ee_journal_known(const std::vector<u32>& pages) {
    if (g_journal_on) return;  // (for the next journal only)
    if (g_known.empty()) g_known.assign(RAM_SIZE / JPAGE, 0);
    known_clear();
    for (const u32 p : pages)
        if (p < RAM_SIZE / JPAGE && g_known[p] == 0) {
            g_known[p] = 1;
            g_known_pages.push_back(p);
        }
    g_known_pending = !g_known_pages.empty();
}

void ee_journal_skip(u32 lo, u32 hi, bool undo, EeJournalSkipFn fn, void* ctx) {
    g_skip_lo = (lo + JPAGE - 1) / JPAGE;
    g_skip_hi = hi / JPAGE;
    g_skip_undo = undo;
    g_skip_fn = fn;
    g_skip_ctx = ctx;
}

void ee_journal_begin() {
    if (g_journal_on || g_ram_buffer.empty()) return;
    if (g_journal_seen.empty()) {
        g_journal_seen.assign(RAM_SIZE / JPAGE + 1, 0);
        g_journal_seen.back() = 1;  // (past the last page: "saved", for the inline check of a page and the next)
    }
    g_journal_pages.clear();
    if (journal_nofill()) g_journal_used = 0;  // (the storage kept: written over)
    else g_journal_data.clear();
    g_journal_spr = g_scratchpad_buffer;
    g_known_on = g_known_pending;  // (M31: ee_journal_known's pages, for this journal)
    g_known_pending = false;
    g_known_noted = 0;
    g_journal_on = true;
    fast_path_update(true);
    ee_detail::g_jseen = g_journal_seen.data();
}

size_t ee_journal_restore() {
    if (!g_journal_on) return 0;
    if (g_known_noted != 0) {  // (ee_journal_known: pages not saved, nothing to put back from)
        std::fprintf(stderr, "[ee_journal] restore of a journal with pages not saved (ee_journal_known)\n");
        std::abort();
    }
    known_clear();
    g_journal_on = false;
    ee_detail::g_jseen = nullptr;
    fast_path_update(false);
    size_t k = 0;  // (the saved pages' index in g_journal_data)
    for (size_t i = 0; i < g_journal_pages.size(); ++i) {
        const u32 p = g_journal_pages[i] & 0x7fffffffu;
        g_journal_seen[p] = 0;
        if ((g_journal_pages[i] & 0x80000000u) != 0) continue;
        std::memcpy(g_ram_buffer.data() + static_cast<size_t>(p) * JPAGE, g_journal_data.data() + k++ * JPAGE, JPAGE);
    }
    g_skip_lo = g_skip_hi = 0;
    g_skip_fn = nullptr;
    std::memcpy(g_scratchpad_buffer.data(), g_journal_spr.data(), g_scratchpad_buffer.size());  // (same buffer: the inline path's pointer stays)
    const size_t n = g_journal_pages.size();
    g_journal_pages.clear();
    return n;
}

namespace {
// the runs of bytes where `a` (before) and `b` (after) differ, at EE address `base`
void byte_runs(const u8* a, const u8* b, size_t n, u32 base, std::vector<EeByteRun>& out) {
    for (size_t i = 0; i < n;) {
        if (a[i] == b[i]) {
            ++i;
            // the equal stretches skipped 8 bytes at a time (the same runs: a run still starts at its first differing byte)
            while (i + 8 <= n) {
                u64 x, y;
                std::memcpy(&x, a + i, 8);
                std::memcpy(&y, b + i, 8);
                if (x != y) break;
                i += 8;
            }
            continue;
        }
        size_t e = i;
        while (e < n && a[e] != b[e]) ++e;
        out.push_back({base + static_cast<u32>(i), std::vector<u8>(a + i, a + e), std::vector<u8>(b + i, b + e)});
        i = e;
    }
}
}  // namespace

size_t ee_journal_commit(std::vector<EeByteRun>& out) {
    if (!g_journal_on) return 0;
    if (g_known_noted != 0) {  // (ee_journal_known: pages not saved, no runs to make)
        std::fprintf(stderr, "[ee_journal] commit of a journal with pages not saved (ee_journal_known)\n");
        std::abort();
    }
    known_clear();
    g_journal_on = false;
    ee_detail::g_jseen = nullptr;
    fast_path_update(false);
    const size_t n0 = out.size();
    size_t k = 0;  // (the saved pages' index in g_journal_data)
    for (size_t i = 0; i < g_journal_pages.size(); ++i) {
        const u32 p = g_journal_pages[i] & 0x7fffffffu;
        g_journal_seen[p] = 0;
        if ((g_journal_pages[i] & 0x80000000u) != 0) {  // (skipped, not saved)
            if (g_skip_fn != nullptr) g_skip_fn(p * JPAGE, nullptr, g_skip_ctx);
            continue;
        }
        const u8* saved = g_journal_data.data() + k++ * JPAGE;
        if (p >= g_skip_lo && p < g_skip_hi) {  // (skipped, saved: handed over, put back when `undo`)
            if (g_skip_fn != nullptr) g_skip_fn(p * JPAGE, saved, g_skip_ctx);
            if (g_skip_undo) std::memcpy(g_ram_buffer.data() + static_cast<size_t>(p) * JPAGE, saved, JPAGE);
            continue;
        }
        byte_runs(saved, g_ram_buffer.data() + static_cast<size_t>(p) * JPAGE, JPAGE, p * JPAGE, out);
    }
    g_skip_lo = g_skip_hi = 0;
    g_skip_fn = nullptr;
    byte_runs(g_journal_spr.data(), g_scratchpad_buffer.data(), g_scratchpad_buffer.size(), 0x70000000u, out);
    g_journal_pages.clear();
    return out.size() - n0;
}

bool ee_journal_end_pages(std::vector<u32>& pages, std::vector<u8>& saved, std::vector<u8>& spr_saved) {
    if (!g_journal_on || g_skip_lo != g_skip_hi || g_skip_fn != nullptr) return false;
    g_journal_on = false;
    ee_detail::g_jseen = nullptr;
    fast_path_update(false);
    for (const u32 p : g_journal_pages) g_journal_seen[p & 0x3fffffffu] = 0;
    known_clear();
    pages.swap(g_journal_pages);
    saved.swap(g_journal_data);  // (W4: its size kept at the largest yet - the bytes past the pages' unspecified - so no journal fills it again)
    spr_saved.swap(g_journal_spr);
    g_journal_pages.clear();
    if (!journal_nofill()) g_journal_data.clear();  // (else the caller's last storage, kept to be written over)
    return true;
}

bool ee_journal_active() { return g_journal_on; }

// (M26) an access the slow path resolved, to the bridge guard: `journal` false a read (ee_ram_ptr_read), a size a write
// (ee_ram_ptr_write), else a pointer (ee_ram_ptr)
namespace {
inline void guard_hand(u32 addr, bool journal, u32 size, const void* caller, const void* cfa) {
    g_guard(addr, size, !journal ? EeAccess::Read : size != 0 ? EeAccess::Write : EeAccess::Pointer, caller, cfa);
}
}  // namespace

void* ee_ram_ptr_slow(u32 vaddr, bool journal, u32 size) {
    if (vaddr == 0 && !g_ee_null_is_ram) {
        return nullptr;
    }
    
    // RAM region
    if (vaddr < RAM_SIZE) {
        if (!g_access.empty()) {
            if (g_watch_phase >= 0 && vaddr < g_access.size() * 16) g_access[vaddr >> 4] |= journal ? (g_watch_phase == 1 ? 1 : 4) : (g_watch_phase == 1 ? 0 : 2);
        } else if (journal == g_watch_writes && !g_watch.empty() && vaddr > g_watch_floor) {
            watch_note(vaddr);
        }
        if (g_ram_buffer.empty()) {
            throw std::runtime_error("Virtual memory not initialized. Call init_memory() first.");
        }
        if (g_journal_on && journal) journal_touch(vaddr, size);
        if (__builtin_expect(g_guard != nullptr, 0)) guard_hand(vaddr, journal, size, __builtin_return_address(0), __builtin_dwarf_cfa());
        return g_ram_buffer.data() + vaddr;
    }
    
    // Scratchpad region
    if (vaddr >= SCRATCHPAD_START && vaddr < SCRATCHPAD_END) {
        if (g_scratchpad_buffer.empty()) {
            throw std::runtime_error("Virtual memory not initialized. Call init_memory() first.");
        }
        if (__builtin_expect(g_guard != nullptr, 0)) guard_hand(vaddr, journal, size, __builtin_return_address(0), __builtin_dwarf_cfa());
        return g_scratchpad_buffer.data() + (vaddr - SCRATCHPAD_START);
    }

    // kseg0 / kseg1 and the uncached RAM mirrors (the game runs in kernel mode: a stray pointer
    // such as 0x8xxxxxxx reads the 32 MB of RAM it mirrors, as on the EE and in the interpreter)
    if ((vaddr >> 28) != 0x7) {
        const u32 phys = vaddr & 0x1FFFFFFFu;
        if (phys < 0x10000000u && !g_ram_buffer.empty()) {
            if (g_journal_on && journal) journal_touch(phys & 0x01FFFFFFu, size);
            if (__builtin_expect(g_guard != nullptr, 0))
                guard_hand(phys & 0x01FFFFFFu, journal, size, __builtin_return_address(0), __builtin_dwarf_cfa());
            return g_ram_buffer.data() + (phys & 0x01FFFFFFu);
        }
    }

    if (g_ee_oob_is_zero) {  // (the EE interpreter's way: an unmapped read gives 0, a write goes nowhere -- the oracle's random pvars hold floats where the code expects pointers)
        alignas(64) static u8 dummy[0x10000];
        std::memset(dummy + 0x7000, 0, 0x2000);
        return dummy + 0x8000;
    }
    ee_debug_backtrace();
    char hex[16];
    std::snprintf(hex, sizeof(hex), "%08x", vaddr);
    throw std::out_of_range(std::string("Pointer resolution out of bounds: 0x") + hex);
}

const void* ee_ram_ptr_const(u32 vaddr) {
    return ee_ram_ptr(vaddr);
}

bool ee_is_valid_addr(u32 vaddr, u32 size) {
    if (vaddr == 0) {
        return false;
    }
    
    if (vaddr < RAM_SIZE) {
        return (vaddr + size <= RAM_SIZE);
    }
    
    if (vaddr >= SCRATCHPAD_START && vaddr < SCRATCHPAD_END) {
        return (vaddr - SCRATCHPAD_START + size <= SCRATCHPAD_SIZE);
    }
    
    return false;
}

u8* ee_get_ram_base() {
    return g_ram_buffer.empty() ? nullptr : g_ram_buffer.data();
}

u8* ee_get_scratchpad_base() {
    return g_scratchpad_buffer.empty() ? nullptr : g_scratchpad_buffer.data();
}

void ee_debug_backtrace() {
    if (std::getenv("EE_BT") != nullptr) platform::print_backtrace(32);
}

} // namespace rac3
