// The bridge guard (guard.h; docs/native.md "The bridge guard"). rac1-native-game's (native/1.0 at 9fa51610), its census and
// trap modes, on rac3's ee_memory (runtime/kernel/ee_guard.h) and level map (LV()).
//
// The census file (RAC3_BRIDGE_GUARD=census[:<file>]) is mapped into memory and holds the counts as they are made. Its layout
// is rac1's (host byte order; `bom` says which), read by tools/bridge/guard_report.py:
//   0x000  "R1BGUARD"  u32 bom 0x01020304  u32 version 1  u32 header bytes  u32 slots  u32 ranges  u32 flags
//   0x020  u64 the anchor's address in this run  u64 hits dropped (the table was full)
//   0x030  the anchor's symbol name (64 bytes)  0x070 the executable (512 bytes)  0x270 the ranges asked for (256 bytes)
//   0x3f0  u64 the unwindings made to find a caller past the accessors  u64 the accesses counted
//   0x400  the ranges' names, 48 bytes each, by id
//   header bytes on: `slots` slots of (u64 key, u64 count); key 0 is an empty slot. key = caller << 16 | range id << 3 |
//   scoped << 2 | kind, the caller being the calling function's start minus the anchor's address, as a 48-bit two's
//   complement number: the report adds the anchor's address in the binary's symbol table.
// The caller: the first function on the stack, from ee_ram_ptr_slow's caller up, that is not a memory accessor (ee_read /
// ee_write / ee_ram_ptr*, the generated code's helpers in rac3::eer, the hand ports' lw / sw ...: named from the binary's
// symbol table at the start).
#include <game/bridge/guard.h>

#include <game/level_map.h>
#include <platform/platform.h>
#include <runtime/kernel/ee_guard.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <regex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#if defined(__linux__)
#include <elf.h>
#include <execinfo.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <unwind.h>
#define RAC3_GUARD_LINUX 1
#endif

// orig: (host) the census's reference point: its address in the run and in the binary's symbol table give the callers' addresses
extern "C" [[gnu::noinline, gnu::used]] void rac3_bridge_guard_anchor() { __asm__ volatile(""); }

namespace rac3 {

namespace {

// ---- the built-in sets (RAC3 NTSC-U, the addresses the behaviour trace reads: checked in runs, docs/native.md) ----
const char* const kSetPlayer = "player! 0x1a4be0 0x1a74e0\n";  // the player block P .. P + 0x2900 (the core's data)
const char* const kSetItems = "items! 0x1425c0 0x142d40\n"     // the items' versions, ammo, owned (0x1425c0 / 0x1427f0 / 0x142ca0)
                              "bolts! 0x142660 0x14266c\n";
const char* const kSetRand = "rand! 0x1d4d80 0x1d4d84\n";      // the libc rand's state
const char* const kSetMobys = "moby_list 0x1e009c 0x1e00a8\n"; // the moby list's start, static end, end (level 1's: LV)
const char* const kSetCamera = "camera 0x1e2a40 0x1e2a70\n";   // the game camera (level 1's: LV)

std::string builtin_set(const std::string& name) {
    if (name == "player") return kSetPlayer;
    if (name == "items") return kSetItems;
    if (name == "rand") return kSetRand;
    if (name == "mobys") return kSetMobys;
    if (name == "camera") return kSetCamera;
    if (name == "all") return std::string(kSetPlayer) + kSetItems + kSetRand + kSetMobys + kSetCamera;
    return {};
}

enum class Mode { Off, Census, Trap };

struct Spec {
    int id = 0;
    bool absolute = false;
    uint32_t lo = 0, hi = 0;
};
struct Piece {
    uint32_t lo, hi;
    int id;
};
struct Table {
    std::vector<Piece> pieces;  // sorted, disjoint
    uint32_t gen = 0;           // lv_generation() it was made for
};

constexpr int kMaxRanges = (65536 - 0x400) / 48;
constexpr uint32_t kHeaderBytes = 65536;
constexpr uint32_t kSlots = 1u << 18;

Mode g_mode = Mode::Off;
std::string g_census_path;
std::string g_ranges_arg;
std::vector<std::string> g_names;
std::vector<Spec> g_specs;

std::mutex g_table_mutex;
std::atomic<const Table*> g_table{nullptr};
std::vector<const Table*> g_old_tables;  // (kept: another thread may still read one)

uint8_t* g_census = nullptr;  // header, then the slots
uint64_t* g_slots = nullptr;  // pairs (key, count)
uintptr_t g_anchor = 0;
std::unordered_set<uintptr_t> g_accessors;  // the memory accessors' starts

thread_local int t_scope = 0;  // BridgeScope depth
thread_local bool t_in_guard = false;

uint32_t parse_hex(const std::string& s, bool* ok) {
    char* end = nullptr;
    const unsigned long v = std::strtoul(s.c_str(), &end, 16);
    *ok = end != nullptr && *end == 0 && !s.empty();
    return static_cast<uint32_t>(v);
}

int name_id(const std::string& name) {
    for (size_t i = 0; i < g_names.size(); ++i)
        if (g_names[i] == name) return static_cast<int>(i);
    g_names.push_back(name);
    return static_cast<int>(g_names.size() - 1);
}

bool parse_ranges(const std::string& text, const std::string& where) {
    std::istringstream in(text);
    std::string line;
    int n = 0;
    while (std::getline(in, line)) {
        ++n;
        if (const auto h = line.find('#'); h != std::string::npos) line.resize(h);
        std::istringstream s(line);
        std::string name, a, b;
        if (!(s >> name)) continue;
        Spec spec;
        if (name.back() == '!') {
            name.pop_back();
            spec.absolute = true;
        }
        bool ok1 = false, ok2 = false;
        if (s >> a >> b) {
            spec.lo = parse_hex(a, &ok1);
            spec.hi = parse_hex(b, &ok2);
        }
        if (!ok1 || !ok2 || spec.lo >= spec.hi || name.empty()) {
            std::fprintf(stderr, "[bridge-guard] %s line %d not understood: %s\n", where.c_str(), n, line.c_str());
            return false;
        }
        spec.id = name_id(name);
        g_specs.push_back(spec);
    }
    return true;
}

// level 1's [lo, hi) on the level in memory: one piece when the map moves it whole, else word by word (0: not on this level)
void translate(const Spec& spec, std::vector<Piece>& out) {
    const uint32_t lo = lv_addr(spec.lo), last = lv_addr(spec.hi - 1);
    if (lo != 0 && last >= lo && last - lo == spec.hi - 1 - spec.lo) {
        out.push_back({lo, last + 1, spec.id});
        return;
    }
    for (uint32_t a = spec.lo; a < spec.hi; a += 4) {
        const uint32_t t = lv_addr(a);
        if (t == 0) continue;
        const uint32_t n = std::min<uint32_t>(4, spec.hi - a);
        if (!out.empty() && out.back().id == spec.id && out.back().hi == t)
            out.back().hi = t + n;
        else
            out.push_back({t, t + n, spec.id});
    }
}

const Table* build_table(uint32_t gen) {
    auto* t = new Table;
    t->gen = gen;
    for (const Spec& s : g_specs) {
        if (s.absolute)
            t->pieces.push_back({s.lo, s.hi, s.id});
        else
            translate(s, t->pieces);
    }
    std::stable_sort(t->pieces.begin(), t->pieces.end(), [](const Piece& a, const Piece& b) { return a.lo < b.lo; });
    std::vector<Piece> merged;
    for (Piece p : t->pieces) {
        if (!merged.empty() && merged.back().id == p.id && p.lo <= merged.back().hi) {
            merged.back().hi = std::max(merged.back().hi, p.hi);
            continue;
        }
        if (!merged.empty() && p.lo < merged.back().hi) {
            static int warned = 0;
            if (warned++ < 8)
                std::fprintf(stderr, "[bridge-guard] %s [%08x, %08x) overlaps %s: the earlier keeps the bytes\n", g_names[p.id].c_str(), p.lo, p.hi,
                             g_names[merged.back().id].c_str());
            p.lo = merged.back().hi;
            if (p.lo >= p.hi) continue;
        }
        merged.push_back(p);
    }
    t->pieces = std::move(merged);
    return t;
}

const Table* current_table() {
    const uint32_t gen = lv_generation();
    const Table* t = g_table.load(std::memory_order_acquire);
    if (t != nullptr && t->gen == gen) return t;
    std::lock_guard<std::mutex> lock(g_table_mutex);
    t = g_table.load(std::memory_order_acquire);
    if (t != nullptr && t->gen == gen) return t;
    const Table* n = build_table(gen);
    std::fprintf(stderr, "[bridge-guard] ranges for the overlay in memory (map generation %u): %zu pieces\n", gen, n->pieces.size());
    if (std::getenv("RAC3_BRIDGE_VERBOSE") != nullptr)
        for (const Piece& p : n->pieces) std::fprintf(stderr, "[bridge-guard]   %-16s %08x..%08x\n", g_names[p.id].c_str(), p.lo, p.hi);
    if (t != nullptr) g_old_tables.push_back(t);
    g_table.store(n, std::memory_order_release);
    return n;
}

uintptr_t rel_of(uintptr_t a) { return a - g_anchor; }

// ---- the caller: the first function on the stack that is not a memory accessor ----
#if defined(RAC3_GUARD_LINUX)
// the accessors' starts from the binary's own symbol table (the binary has no dynamic symbols for them)
void accessors_from_symbols() {
    const int fd = ::open("/proc/self/exe", O_RDONLY);
    if (fd < 0) return;
    struct stat st{};
    if (::fstat(fd, &st) != 0) {
        ::close(fd);
        return;
    }
    void* m = ::mmap(nullptr, static_cast<size_t>(st.st_size), PROT_READ, MAP_PRIVATE, fd, 0);
    ::close(fd);
    if (m == MAP_FAILED) return;
    const auto* base = static_cast<const uint8_t*>(m);
    const auto* eh = reinterpret_cast<const Elf64_Ehdr*>(base);
    const auto* sh = reinterpret_cast<const Elf64_Shdr*>(base + eh->e_shoff);
    static const std::regex kAccessor(
        "^_ZN4rac3(?:\\d+ee_ram_ptr\\w*|7ee_readI|8ee_writeI|3eer|3lbuE|2lbE|3lhuE|2lhE|2lwE|2ldE|2sbE|2shE|2swE|2sdE|3lwfE|3swfE)");
    uintptr_t bias = 0;
    bool have_bias = false;
    std::vector<std::pair<uintptr_t, std::string>> found;
    for (int i = 0; i < eh->e_shnum; ++i) {
        if (sh[i].sh_type != SHT_SYMTAB) continue;
        const auto* syms = reinterpret_cast<const Elf64_Sym*>(base + sh[i].sh_offset);
        const char* strs = reinterpret_cast<const char*>(base + sh[sh[i].sh_link].sh_offset);
        const size_t n = sh[i].sh_size / sizeof(Elf64_Sym);
        for (size_t k = 0; k < n; ++k) {
            if (ELF64_ST_TYPE(syms[k].st_info) != STT_FUNC || syms[k].st_value == 0) continue;
            const char* nm = strs + syms[k].st_name;
            if (std::strcmp(nm, "rac3_bridge_guard_anchor") == 0) {
                bias = g_anchor - syms[k].st_value;
                have_bias = true;
            } else if (std::strncmp(nm, "_ZN4rac3", 8) == 0 && std::regex_search(nm, kAccessor)) {
                found.emplace_back(syms[k].st_value, nm);
            }
        }
    }
    if (have_bias)
        for (const auto& f : found) g_accessors.insert(f.first + bias);
    ::munmap(m, static_cast<size_t>(st.st_size));
    std::fprintf(stderr, "[bridge-guard] %zu memory accessors named from the symbol table%s\n", g_accessors.size(),
                 have_bias ? "" : " (no anchor symbol: callers by return address)");
}

thread_local std::unordered_map<uintptr_t, std::pair<uintptr_t, bool>>* t_fn_of = nullptr;  // pc -> (its function, accessor)

std::pair<uintptr_t, bool> function_of(uintptr_t pc) {
    if (t_fn_of == nullptr) t_fn_of = new std::unordered_map<uintptr_t, std::pair<uintptr_t, bool>>;
    auto it = t_fn_of->find(pc);
    if (it != t_fn_of->end()) return it->second;
    uintptr_t f = reinterpret_cast<uintptr_t>(_Unwind_FindEnclosingFunction(reinterpret_cast<void*>(pc - 1)));
    if (f == 0) f = pc;
    const std::pair<uintptr_t, bool> r{f, g_accessors.count(f) != 0};
    t_fn_of->emplace(pc, r);
    return r;
}
#endif

uintptr_t caller_function(const void* ra) {
#if defined(RAC3_GUARD_LINUX)
    const auto first = function_of(reinterpret_cast<uintptr_t>(ra));
    if (!first.second) return first.first;
    if (g_census != nullptr) __atomic_fetch_add(reinterpret_cast<uint64_t*>(g_census + 0x3f0), 1, __ATOMIC_RELAXED);
    void* bt[40];
    const int n = backtrace(bt, 40);
    int k = 0;
    while (k < n && bt[k] != ra) ++k;
    for (; k < n; ++k) {
        const auto f = function_of(reinterpret_cast<uintptr_t>(bt[k]));
        if (!f.second) return f.first;
    }
    return first.first;
#else
    return reinterpret_cast<uintptr_t>(ra);
#endif
}

uint64_t mix(uint64_t k) {
    k ^= k >> 33;
    k *= 0xff51afd7ed558ccdull;
    k ^= k >> 33;
    k *= 0xc4ceb9fe1a85ec53ull;
    k ^= k >> 33;
    return k;
}

void census_add(int id, EeAccess kind, uintptr_t fn) {
    const uint64_t key = (static_cast<uint64_t>(rel_of(fn)) & 0x0000ffffffffffffull) << 16 | static_cast<uint64_t>(id) << 3 |
                         (t_scope > 0 ? 4u : 0u) | static_cast<uint64_t>(kind);
    for (uint32_t i = static_cast<uint32_t>(mix(key)) & (kSlots - 1), n = 0; n < 64; ++n, i = (i + 1) & (kSlots - 1)) {
        uint64_t* slot = g_slots + 2 * i;
        uint64_t k = __atomic_load_n(slot, __ATOMIC_ACQUIRE);
        if (k == 0) {
            uint64_t zero = 0;
            if (__atomic_compare_exchange_n(slot, &zero, key, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) k = key;
            else k = zero;
        }
        if (k == key) {
            __atomic_fetch_add(slot + 1, 1, __ATOMIC_RELAXED);
            __atomic_fetch_add(reinterpret_cast<uint64_t*>(g_census + 0x3f8), 1, __ATOMIC_RELAXED);
            return;
        }
    }
    __atomic_fetch_add(reinterpret_cast<uint64_t*>(g_census + 0x28), 1, __ATOMIC_RELAXED);
}

void put_u32(uint32_t at, uint32_t v) { std::memcpy(g_census + at, &v, 4); }
void put_u64(uint32_t at, uint64_t v) { std::memcpy(g_census + at, &v, 8); }
void put_str(uint32_t at, uint32_t n, const std::string& s) { std::memcpy(g_census + at, s.c_str(), std::min<size_t>(s.size(), n - 1)); }

bool census_open() {
    const size_t bytes = kHeaderBytes + static_cast<size_t>(kSlots) * 16;
#if defined(RAC3_GUARD_LINUX)
    const int fd = ::open(g_census_path.c_str(), O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (fd < 0 || ::ftruncate(fd, static_cast<off_t>(bytes)) != 0) {
        if (fd >= 0) ::close(fd);
        return false;
    }
    void* m = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    ::close(fd);
    if (m == MAP_FAILED) return false;
    g_census = static_cast<uint8_t*>(m);
#else
    return false;  // (the census needs a file mapped into memory: Linux only for now)
#endif
    g_slots = reinterpret_cast<uint64_t*>(g_census + kHeaderBytes);
    std::memcpy(g_census, "R1BGUARD", 8);
    put_u32(0x08, 0x01020304u);
    put_u32(0x0c, 1);
    put_u32(0x10, kHeaderBytes);
    put_u32(0x14, kSlots);
    put_u32(0x18, static_cast<uint32_t>(g_names.size()));
    put_u32(0x1c, 0);
    put_u64(0x20, g_anchor);
    put_u64(0x28, 0);
    put_str(0x30, 64, "rac3_bridge_guard_anchor");
    std::string exe;
    try {
        exe = platform::executable_path().string();
    } catch (...) {
    }
    put_str(0x70, 512, exe);
    put_str(0x270, 256, g_ranges_arg);
    for (size_t i = 0; i < g_names.size(); ++i) put_str(static_cast<uint32_t>(0x400 + i * 48), 48, g_names[i]);
    return true;
}

[[noreturn]] void trap(uint32_t addr, uint32_t size, EeAccess kind, int id, const void* ra) {
    static const char* const kinds[] = {"?", "read", "write", "pointer"};
    std::fprintf(stderr,
                 "[bridge-guard] TRAP: %s of %u bytes at %08x, range %s, by the function at anchor%+lld (return address anchor%+lld; "
                 "tools/bridge/guard_report.py trap <this log> names them)\n",
                 kinds[static_cast<int>(kind)], size, addr, g_names[id].c_str(), static_cast<long long>(rel_of(caller_function(ra))),
                 static_cast<long long>(rel_of(reinterpret_cast<uintptr_t>(ra))));
    std::fprintf(stderr, "[bridge-guard] anchor rac3_bridge_guard_anchor at %p\n", reinterpret_cast<void*>(g_anchor));
    std::fflush(stderr);
    platform::print_backtrace(32);
    std::abort();
}

// orig: (host) an access ee_ram_ptr_slow resolved (runtime/kernel/ee_guard.h)
void on_access(uint32_t addr, uint32_t size, EeAccess kind, const void* caller, const void* /*cfa*/) {
    if (t_in_guard || g_mode == Mode::Off) return;
    t_in_guard = true;  // (the translation's own lookups are not seen)
    const Table* t = current_table();
    const uint32_t end = addr + std::max<uint32_t>(size, 1);
    const auto& ps = t->pieces;
    auto it = std::partition_point(ps.begin(), ps.end(), [addr](const Piece& p) { return p.hi <= addr; });
    int last = -1;
    for (; it != ps.end() && it->lo < end; ++it) {
        if (it->id == last) continue;
        last = it->id;
        if (g_mode == Mode::Trap) {
            if (t_scope == 0) trap(addr, size, kind, it->id, caller);
        } else {
            census_add(it->id, kind, caller_function(caller));
        }
    }
    t_in_guard = false;
}

}  // namespace

// orig: (host) see guard.h
bool bridge_guard_init() {
    const char* e = std::getenv("RAC3_BRIDGE_GUARD");
    if (e == nullptr || *e == 0 || std::strcmp(e, "0") == 0 || std::strcmp(e, "off") == 0) return false;
    const std::string arg = e;
    if (arg == "trap") {
        g_mode = Mode::Trap;
    } else if (arg.rfind("census", 0) == 0 && (arg.size() == 6 || arg[6] == ':')) {
        g_mode = Mode::Census;
        g_census_path = arg.size() > 7 ? arg.substr(7) : "bridge_census.bin";
    } else {
        std::fprintf(stderr, "[bridge-guard] RAC3_BRIDGE_GUARD=%s not understood (census[:<file>] or trap): the guard is off\n", e);
        return false;
    }
    const char* r = std::getenv("RAC3_BRIDGE_RANGES");
    g_ranges_arg = r != nullptr && *r != 0 ? r : "player";
    bool ok = true;
    if (std::ifstream f(g_ranges_arg); f) {
        std::stringstream text;
        text << f.rdbuf();
        ok = parse_ranges(text.str(), g_ranges_arg);
    } else {
        std::stringstream sets(g_ranges_arg);
        std::string name;
        while (ok && std::getline(sets, name, ',')) {
            const std::string text = builtin_set(name);
            if (text.empty()) {
                std::fprintf(stderr, "[bridge-guard] no file and no built-in set named %s (player, items, rand, mobys, camera, all)\n", name.c_str());
                ok = false;
            } else {
                ok = parse_ranges(text, name);
            }
        }
    }
    if (!ok || g_specs.empty() || g_names.size() > static_cast<size_t>(kMaxRanges) || g_names.size() > 8191) {
        std::fprintf(stderr, "[bridge-guard] no usable ranges: the guard is off\n");
        g_mode = Mode::Off;
        return false;
    }
    g_anchor = reinterpret_cast<uintptr_t>(&rac3_bridge_guard_anchor);
#if defined(RAC3_GUARD_LINUX)
    accessors_from_symbols();
#endif
    if (g_mode == Mode::Census && !census_open()) {
        std::fprintf(stderr, "[bridge-guard] the census file %s cannot be made: the guard is off\n", g_census_path.c_str());
        g_mode = Mode::Off;
        return false;
    }
    ee_guard_install(&on_access);
    std::fprintf(stderr, "[bridge-guard] %s, %zu ranges (%s)%s%s: the inline memory accessors are off (slow)\n", g_mode == Mode::Trap ? "trap" : "census",
                 g_names.size(), g_ranges_arg.c_str(), g_mode == Mode::Census ? ", census in " : "", g_mode == Mode::Census ? g_census_path.c_str() : "");
    return true;
}

// orig: (host) see guard.h
bool bridge_guard_on() { return g_mode != Mode::Off; }

// orig: (host) see guard.h
BridgeScope::BridgeScope() { ++t_scope; }
BridgeScope::~BridgeScope() { --t_scope; }

}  // namespace rac3
