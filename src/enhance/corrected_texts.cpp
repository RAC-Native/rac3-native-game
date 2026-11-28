// Corrected Texts (corrected_texts.h). Not a port: the game's text tables are left as it relocates them, only the string pointers
// of the corrected records changed. Host code.
#include <enhance/corrected_texts.h>

#include <enhance/advanced.h>
#include <formats/wad_lz.h>
#include <game/dispatch.h>
#include <game/level_map.h>
#include <game/lib/ee_regs.h>
#include <runtime/kernel/disc.h>
#include <runtime/kernel/ee_memory.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace rac3::enhance {

namespace {
constexpr uint32_t CTX = 0x000f2000u;      // the corrected strings (corrected_texts.h): 0xf2000..0xfc000
constexpr uint32_t CTX_END = 0x000fc000u;
constexpr uint32_t kLanguage = 0x00143a07;  // the game's language (languages.md §1)
constexpr uint32_t kTextLookup = 0x004181a0;  // the text lookup (level 1's; the boot module's 0x3823f0): the hook's key
// the tables: the front end's (the boot module's own addresses) and a level's (level 1's, through LV(): the level in memory's)
constexpr uint32_t kFrontTable = 0x001d9a20, kFrontCount = 0x0031cd2c;
constexpr uint32_t kLevelTable = 0x001dfd40, kLevelCount = 0x002e5f9c;
constexpr const char* kPalBoot = "SCES_524.56";  // the PAL disc (decision 14's data disc)
constexpr int32_t kLangs[5] = {0, 2, 3, 4, 5};    // the front end's banks 0..4: English, French, German, Spanish, Italian
constexpr int32_t kMaxRecords = 8000;
constexpr uint32_t kMaxString = 1024;
constexpr uint32_t kStringsSpan = 0x00400000u;  // a record's string: after its table, within this many bytes

// orig: (none) — enhancement: FNV-1a 32 of a string's bytes (to the NUL)
uint32_t fnv(const uint8_t* s, size_t n) {
    uint32_t h = 0x811c9dc5u;
    for (size_t i = 0; i < n; ++i) h = (h ^ s[i]) * 0x01000193u;
    return h;
}

// orig: (none) — enhancement: the language's code as the lookups use it (1 is English as 0)
int language() {
    const int l = ee_read<uint8_t>(kLanguage);
    return l == 1 ? 0 : l;
}

int env_choice() {  // RAC3_CORRECTED_TEXTS=1 / 0: -1 unset
    static const int v = [] {
        const char* e = std::getenv("RAC3_CORRECTED_TEXTS");
        if (e == nullptr || *e == 0) return -1;
        if (std::strcmp(e, "1") == 0) return 1;
        if (std::strcmp(e, "0") == 0) return 0;
        std::fprintf(stderr, "[corrected texts] RAC3_CORRECTED_TEXTS=%s: 1 or 0\n", e);
        return -1;
    }();
    return v;
}
bool log_ids() {
    static const bool v = [] {
        const char* e = std::getenv("RAC3_CT_LOG");
        return e != nullptr && std::atoi(e) != 0;
    }();
    return v;
}

// orig: (none) — enhancement: the PAL disc among the data discs (-1: none)
int pal_disc() {
    const auto& d = disc_data_discs();
    for (size_t i = 0; i < d.size(); ++i)
        if (d[i].boot_elf == kPalBoot) return static_cast<int>(i);
    return -1;
}

// ---- the corrections, built once ----
struct Fix {
    uint32_t hash;  // the North American string's
    uint32_t at;    // the corrected string's address in CTX
};
struct Corrections {
    bool built = false;
    std::unordered_map<uint32_t, std::vector<Fix>> by_key;  // (language << 16 | id)
    std::vector<uint8_t> block;                             // CTX's bytes
};
Corrections g_corr;

uint32_t u32(const std::vector<uint8_t>& b, size_t at) {
    uint32_t v = 0;
    if (at + 4 <= b.size()) std::memcpy(&v, b.data() + at, 4);
    return v;
}

// orig: (none) — enhancement: the PAL disc's front end banks (global header 1, TOC + 0x648: its pair +0x40 the front end's data
// file, whose pairs 0..4 are the five banks, WAD; records {string offset from the bank, id, 8 bytes}, as many as word 0 / 16;
// docs/reversing/languages.md §2, §3): (language << 16 | id) -> the string's bytes
bool pal_strings(int disc, std::unordered_map<uint32_t, std::string>& out) {
    std::vector<uint8_t> toc(16 * 2048);
    if (!disc_data_read(static_cast<size_t>(disc), 1001, 16, toc.data())) return false;
    const uint32_t size = u32(toc, 0x648), base = u32(toc, 0x64c);
    if (size < 0x48) return false;
    const uint32_t rel = u32(toc, 0x648 + 0x40), sectors = u32(toc, 0x648 + 0x44);
    if (sectors == 0 || sectors > 0x2000) return false;
    std::vector<uint8_t> file(static_cast<size_t>(sectors) * 2048);
    if (!disc_data_read(static_cast<size_t>(disc), base + rel, sectors, file.data())) return false;
    for (int k = 0; k < 5; ++k) {
        const uint32_t off = u32(file, 8u * k), n = u32(file, 8u * k + 4);
        if (off == 0 || static_cast<uint64_t>(off) + n > file.size()) return false;
        std::vector<uint8_t> b;
        if (!formats::wad_lz_decompress(file.data() + off, n, b)) return false;
        const uint32_t count = u32(b, 0) >> 4;
        if (count == 0 || count > static_cast<uint32_t>(kMaxRecords) || count * 16ull > b.size()) return false;
        for (uint32_t r = 0; r < count; ++r) {
            const uint32_t s = u32(b, 16u * r), id = u32(b, 16u * r + 4);
            if (s >= b.size() || id > 0xffff) continue;
            size_t e = s;
            while (e < b.size() && b[e] != 0) ++e;
            out[static_cast<uint32_t>(kLangs[k]) << 16 | id] = std::string(reinterpret_cast<const char*>(b.data() + s), e - s);
        }
    }
    return true;
}

// orig: (none) — enhancement: the corrections found, once: the allow-list's taken rows, their PAL strings laid out for CTX
void corrections_build() {
    if (g_corr.built) return;
    g_corr.built = true;
    std::unordered_map<uint32_t, std::string> pal;
    if (!pal_strings(pal_disc(), pal)) {
        std::fprintf(stderr, "[corrected texts] the PAL disc's front end texts could not be read: none corrected\n");
        return;
    }
    std::map<std::pair<int, std::string>, uint32_t> placed;  // (language, string) -> its address (each once)
    int rows = 0, missing = 0;
    for (int i = 0; i < kCorrectedTextCount; ++i) {
        const CorrectedTextEntry& e = kCorrectedTexts[i];
        if (e.group > 1) continue;  // (not taken: the list's groups 2, 3)
        const uint32_t key = static_cast<uint32_t>(e.lang) << 16 | e.id;
        const auto p = pal.find(key);
        if (p == pal.end()) {
            ++missing;
            continue;
        }
        auto it = placed.find({e.lang, p->second});
        if (it == placed.end()) {
            if (CTX + g_corr.block.size() + p->second.size() + 1 > CTX_END) {
                std::fprintf(stderr, "[corrected texts] the strings do not fit in 0x%x..0x%x: the others left out\n", CTX, CTX_END);
                break;
            }
            it = placed.emplace(std::make_pair(static_cast<int>(e.lang), p->second), CTX + static_cast<uint32_t>(g_corr.block.size())).first;
            g_corr.block.insert(g_corr.block.end(), p->second.begin(), p->second.end());
            g_corr.block.push_back(0);
        }
        g_corr.by_key[key].push_back({e.hash, it->second});
        ++rows;
    }
    std::printf("[corrected texts] %d rows, %zu strings corrected (%zu bytes at 0x%x)%s\n", rows, placed.size(), g_corr.block.size(), CTX,
                missing != 0 ? " (some ids not on the PAL disc)" : "");
}

// ---- the tables ----
struct Table {
    uint32_t table = 0;
    int32_t count = 0;
    int lang = 0;
    uint32_t first_id = 0, last_id = 0;
    uint32_t sentinel = 0;                             // the first record patched (0: none)
    uint32_t sentinel_value = 0;                       // what was written there
    std::vector<std::pair<uint32_t, uint32_t>> orig;  // (record, its string before)
};
std::vector<Table> g_tables;  // the tables seen (the most recent last; a few kept)
bool g_block_written = false;
uint64_t g_game_frames = 0;
int g_invalid_logged = 0;

bool in_ctx(uint32_t a) { return a >= CTX && a < CTX_END; }

// orig: (none) — enhancement: the table in use now: the front end's (the boot module) or the level's (the global bank's while a
// pause screen has swapped it in); false when the level has no map
bool current(uint32_t& table, int32_t& count) {
    if (dispatch_overlay() == 0) {
        table = ee_read<uint32_t>(kFrontTable);
        count = ee_read<int32_t>(kFrontCount);
        return true;
    }
    const uint32_t t = LV(kLevelTable), c = LV(kLevelCount);
    if (t == 0 || c == 0) return false;
    table = ee_read<uint32_t>(t);
    count = ee_read<int32_t>(c);
    return true;
}

// orig: (none) — enhancement: a table that can be read safely: a sane count, inside EE RAM, every record's string after the
// table (or one of ours) and NUL-terminated within reach. A level's load leaves the old pointer on memory being written over
bool valid(uint32_t table, int32_t count) {
    if (count <= 0 || count > kMaxRecords) return false;
    const uint32_t end = table + static_cast<uint32_t>(count) * 16u;
    if (table < 0x00100000u || end > 0x02000000u || (table & 3u) != 0) return false;
    for (int32_t i = 0; i < count; ++i) {
        const uint32_t s = ee_read<uint32_t>(table + static_cast<uint32_t>(i) * 16u);
        if (in_ctx(s)) continue;
        if (s < end || s >= end + kStringsSpan || s >= 0x02000000u - kMaxString) return false;
        if (ee_read<uint32_t>(table + static_cast<uint32_t>(i) * 16u + 4u) > 0xffffu) return false;
    }
    return true;
}

// orig: (none) — enhancement: a string's FNV-1a 32 (false: no NUL within reach)
bool string_hash(uint32_t s, uint32_t& h) {
    uint8_t buf[kMaxString];
    for (uint32_t n = 0; n < kMaxString; ++n) {
        buf[n] = ee_read<uint8_t>(s + n);
        if (buf[n] == 0) {
            h = fnv(buf, n);
            return true;
        }
    }
    return false;
}

// orig: (none) — enhancement: the block written to CTX (the first time: the block must be zero, else nothing is written)
bool block_write() {
    if (!g_block_written) {
        for (uint32_t a = CTX; a < CTX_END; a += 4)
            if (ee_read<uint32_t>(a) != 0) {
                std::fprintf(stderr, "[corrected texts] the block 0x%x..0x%x is in use (0x%x): nothing corrected\n", CTX, CTX_END, a);
                return false;
            }
        g_block_written = true;
    }
    std::memcpy(ee_ram_ptr_write(CTX, static_cast<uint32_t>(g_corr.block.size())), g_corr.block.data(), g_corr.block.size());
    return true;
}

// orig: (none) — enhancement: a table's corrected records pointed at CTX
void patch(Table& t) {
    int32_t n = 0;
    for (int32_t i = 0; i < t.count; ++i) {
        const uint32_t rec = t.table + static_cast<uint32_t>(i) * 16u;
        const uint32_t id = ee_read<uint32_t>(rec + 4);
        const auto it = g_corr.by_key.find(static_cast<uint32_t>(t.lang) << 16 | id);
        if (it == g_corr.by_key.end()) continue;
        const uint32_t s = ee_read<uint32_t>(rec);
        if (in_ctx(s)) continue;
        uint32_t h = 0;
        if (!string_hash(s, h)) continue;
        for (const Fix& f : it->second) {
            if (f.hash != h) continue;
            if (n == 0 && !block_write()) return;
            t.orig.emplace_back(rec, s);
            ee_write<uint32_t>(rec, f.at);
            if (t.sentinel == 0) {
                t.sentinel = rec;
                t.sentinel_value = f.at;
            }
            ++n;
            break;
        }
    }
    std::printf("[corrected texts] frame %llu: the table 0x%x (%d records, language %d): %d corrected\n",
                static_cast<unsigned long long>(g_game_frames), t.table, t.count, t.lang, n);
}

// orig: (none) — enhancement: the table in use checked: patched when it is new or relocated again (corrected_texts.h)
void check() {
    if (!corrected_texts_on() || ee_journal_active()) return;  // (the widened view's second run is put back: never there)
    uint32_t table = 0;
    int32_t count = 0;
    if (!current(table, count) || count <= 0 || count > kMaxRecords || table < 0x00100000u || table >= 0x02000000u) return;
    const int lang = language();
    const uint32_t first = ee_read<uint32_t>(table + 4), last = ee_read<uint32_t>(table + static_cast<uint32_t>(count - 1) * 16u + 4u);
    for (size_t k = 0; k < g_tables.size(); ++k) {
        Table& t = g_tables[k];
        if (t.table != table || t.count != count || t.lang != lang || t.first_id != first || t.last_id != last) continue;
        if (t.sentinel == 0 || ee_read<uint32_t>(t.sentinel) == t.sentinel_value) return;  // (as patched)
        g_tables.erase(g_tables.begin() + static_cast<std::ptrdiff_t>(k));  // (relocated again: a new table there)
        break;
    }
    if (!valid(table, count)) {
        if (g_invalid_logged < 20) {
            ++g_invalid_logged;
            std::printf("[corrected texts] frame %llu: the table pointer 0x%x (%d records) is not a table now: left alone\n",
                        static_cast<unsigned long long>(g_game_frames), table, count);
        }
        return;
    }
    corrections_build();
    for (auto it = g_tables.begin(); it != g_tables.end();)  // (another table at that address: forgotten, its records are gone)
        it = it->table == table ? g_tables.erase(it) : it + 1;
    Table t;
    t.table = table;
    t.count = count;
    t.lang = lang;
    t.first_id = first;
    t.last_id = last;
    if (!g_corr.by_key.empty()) patch(t);
    g_tables.push_back(std::move(t));
    if (g_tables.size() > 4) g_tables.erase(g_tables.begin());
}

// orig: (none) — enhancement: the table in use put back as the game relocated it (its records still pointing at CTX; the other
// tables seen are gone: the row is the main menu's, whose table is the front end's), the block cleared
void unpatch_all() {
    int n = 0;
    uint32_t table = 0;
    int32_t count = 0;
    const bool cur = current(table, count);
    for (Table& t : g_tables) {
        if (!cur || t.table != table || t.count != count || t.sentinel == 0 || ee_read<uint32_t>(t.sentinel) != t.sentinel_value) continue;
        for (const auto& [rec, s] : t.orig)
            if (in_ctx(ee_read<uint32_t>(rec))) {
                ee_write<uint32_t>(rec, s);
                ++n;
            }
    }
    g_tables.clear();
    if (g_block_written) {
        std::memset(ee_ram_ptr_write(CTX, CTX_END - CTX), 0, CTX_END - CTX);
        g_block_written = false;
    }
    std::printf("[corrected texts] off: %d records put back, the block cleared\n", n);
}

#define HOOK_PARAMS                                                                                                                  \
    TrFn orig, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0, float f12, \
        float f13, float f14, float f15, float f16, float f17, float f18, float f19
#define ORIG_ARGS a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19

// orig: (none) testing: RAC3_CT_SHOW=<shown>=<source>,..: in the table in use, the record of text id <shown> points at the string
// the record of <source> points at (the corrected one with the row on, the North American one off): a string drawn on a screen
// that is easy to reach (its glyphs, its layout); with the row off too
void test_show() {
    static const std::vector<std::pair<uint32_t, uint32_t>> pairs = [] {
        std::vector<std::pair<uint32_t, uint32_t>> v;
        if (const char* e = std::getenv("RAC3_CT_SHOW")) {
            const char* p = e;
            while (*p != 0) {
                char* q = nullptr;
                const unsigned long a = std::strtoul(p, &q, 10);
                if (q == nullptr || *q != '=') break;
                const unsigned long b = std::strtoul(q + 1, &q, 10);
                v.emplace_back(static_cast<uint32_t>(a), static_cast<uint32_t>(b));
                p = *q == ',' ? q + 1 : q;
                if (*q == 0) break;
            }
        }
        return v;
    }();
    if (pairs.empty() || ee_journal_active()) return;
    uint32_t table = 0;
    int32_t count = 0;
    if (!current(table, count) || !valid(table, count)) return;
    for (const auto& [shown, source] : pairs) {
        uint32_t rs = 0, rsrc = 0;
        for (int32_t i = 0; i < count; ++i) {
            const uint32_t rec = table + static_cast<uint32_t>(i) * 16u, id = ee_read<uint32_t>(rec + 4);
            if (id == shown) rs = rec;
            if (id == source) rsrc = rec;
        }
        if (rs != 0 && rsrc != 0 && ee_read<uint32_t>(rs) != ee_read<uint32_t>(rsrc)) ee_write<uint32_t>(rs, ee_read<uint32_t>(rsrc));
    }
}

HookFn g_prev = nullptr;  // the lookup's hook before ours (gui_pages.cpp's)

// orig: (none) — enhancement: the text lookup 0x4181a0 / 0x3823f0 (hook; a0 the id): the table in use checked first, then the
// hook before ours (or the game's lookup)
eer::TrRet lookup_hook(HOOK_PARAMS) {
    check();
    test_show();
    const eer::TrRet r = g_prev != nullptr ? g_prev(orig, ORIG_ARGS) : orig(ORIG_ARGS);
    if (log_ids() && corrected_texts_on() && in_ctx(static_cast<uint32_t>(r.v0))) {
        static std::map<uint32_t, uint64_t> seen;  // (each id once a second at most)
        uint64_t& last = seen[static_cast<uint32_t>(a0)];
        if (last == 0 || g_game_frames >= last + 60) {
            last = g_game_frames;
            std::printf("[corrected texts] frame %llu: id %u (language %d) answered corrected\n", static_cast<unsigned long long>(g_game_frames),
                        static_cast<unsigned>(a0), language());
        }
    }
    return r;
}
}  // namespace

bool corrected_texts_available() {
    static const bool v = !disc_other_region() && pal_disc() >= 0;
    return v;
}

bool corrected_texts_on() {
    if (!corrected_texts_available()) return false;
    const int env = env_choice();
    if (env >= 0) return env != 0;
    return advanced_corrected_texts();
}

void corrected_texts_install() {
    if (!corrected_texts_available()) return;  // (nothing to do: the lookup's hooks as they are)
    g_prev = dispatch_hook_of(kTextLookup);
    dispatch_set_hook(kTextLookup, &lookup_hook);
}

void corrected_texts_game_frame() {
    ++g_game_frames;
    if (!corrected_texts_available()) return;
    check();
    test_show();
    // (testing, RAC3_CT_LOG) the help message shown (0x2e5f70: +0 on, +0x20 its record; drawn by 0x4182c8 from the record's string,
    // not through the lookup) when it is a corrected one
    if (log_ids() && corrected_texts_on() && dispatch_overlay() != 0 && LV(0x002e5f70) != 0 && LV(kLevelTable) != 0) {
        static uint32_t last = 0;
        const uint32_t h = LV(0x002e5f70);
        const int32_t idx = ee_read<int32_t>(h + 0x20);
        uint32_t s = 0;
        if (ee_read<uint32_t>(h) != 0 && idx >= 0 && idx < kMaxRecords) s = ee_read<uint32_t>(ee_read<uint32_t>(LV(kLevelTable)) + static_cast<uint32_t>(idx) * 16u);
        if (in_ctx(s) && s != last)
            std::printf("[corrected texts] frame %llu: help message id %u (language %d) shown corrected\n", static_cast<unsigned long long>(g_game_frames),
                        ee_read<uint32_t>(ee_read<uint32_t>(LV(kLevelTable)) + static_cast<uint32_t>(idx) * 16u + 4u), language());
        last = in_ctx(s) ? s : 0;
    }
}

void corrected_texts_row_changed() {
    if (!corrected_texts_available()) return;
    if (corrected_texts_on()) check();
    else if (!g_tables.empty() || g_block_written) unpatch_all();
}

}  // namespace rac3::enhance
