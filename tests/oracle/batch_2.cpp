// Batch 2: the first generated code (tools/codegen, the unit libc_string: assets/generated/src/game/lib/libc_string.cpp,
// declared in src/game/lib/libc.h), against the game's own C library.
//
//   libc_strcmp   0x11b610: random strings in the test area at every alignment pair (both 16-aligned: its quadword
//                 path; both 8-aligned: its doubleword path; others: its byte path), of random lengths and contents
//                 (bytes >= 0x80 too: the result is the unsigned difference), equal, with a common prefix and then a
//                 difference, one a prefix of the other; and main's own compare against the string at 0x1d4d98
//   libc_strncmp  0x11b9a0: the same strings with n = 0..8 and longer n (n >= 16 reaches the quadword steps), and main's
//                 compare against the string at 0x1d4d90 with n = 5
//
// The game's executable is not in RAM after setup_boot (that is the boot ELF, the loader): the batch unpacks it with the
// ported loader (stub_unpack 0x800488, proved by batch 1) and makes that the baseline of its cases. Needs no dumps.
#include "ovl_oracle.h"

#include <game/lib/libc.h>
#include <game/loader/loader.h>
#include <runtime/kernel/ee_hw.h>

#include <vector>

namespace rac3::oracle {

namespace {

constexpr uint32_t S1 = TEST_AREA + 0x0400u;  // the first string's area (0x200 bytes)
constexpr uint32_t S2 = TEST_AREA + 0x0800u;  // the second's
constexpr uint32_t GAME_BOPT = 0x001d4d90u;   // the string main 0x13b330 compares argv[i] with, 5 bytes (strncmp)
constexpr uint32_t GAME_GOOEY = 0x001d4d98u;  // and the one it compares argv[i] with (strcmp)

// a nonzero byte: letters mostly, any byte sometimes (the high ones test the unsigned difference)
uint8_t any_byte() { return (R() & 3) == 0 ? static_cast<uint8_t>(1 + R() % 255) : static_cast<uint8_t>('a' + R() % 6); }

// Two strings for a case: the areas filled with garbage first (the quadword and doubleword paths read past a string's end),
// then s1 at an offset of the alignment class, s2 equal to it, or sharing a prefix and then differing, or a prefix of it.
// Returns their addresses.
std::pair<uint32_t, uint32_t> make_pair() {
    for (uint32_t i = 0; i < 0x200; ++i) {
        w8(S1 + i, any_byte());
        w8(S2 + i, (R() & 7) == 0 ? 0u : any_byte());
    }
    uint32_t o1 = 0, o2 = 0;
    switch (R() % 4) {
        case 0: o1 = 16 * (R() % 4), o2 = 16 * (R() % 4); break;                 // both 16-aligned: the quadword path
        case 1: o1 = 8 + 16 * (R() % 4), o2 = 8 * (R() % 8); break;              // both 8-aligned, not both 16-aligned
        case 2: o1 = R() % 64, o2 = R() % 64; break;                             // any
        default: o1 = 16 * (R() % 4), o2 = 1 + 2 * (R() % 32); break;            // one aligned, the other not
    }
    const uint32_t a = S1 + o1, b = S2 + o2;
    std::vector<uint8_t> s(static_cast<size_t>(ri(0, 70)));
    for (uint8_t& c : s) c = any_byte();
    std::vector<uint8_t> t = s;
    const uint32_t kind = R() % 4;
    if (kind == 1 && !s.empty()) {  // a common prefix, then a different byte
        const size_t p = static_cast<size_t>(ri(0, static_cast<int32_t>(s.size()) - 1));
        uint8_t c = any_byte();
        while (c == s[p]) c = any_byte();
        t[p] = c;
        if (coin()) t.resize(p + 1 + static_cast<size_t>(ri(0, 20)), 'q');
    } else if (kind == 2) {  // one a prefix of the other
        t.resize(static_cast<size_t>(ri(0, static_cast<int32_t>(s.size()))));
        if (coin()) std::swap(s, t);
    } else if (kind == 3) {  // a difference by the sign of the byte (0x7f against 0x80 and up)
        const size_t p = s.size() / 2;
        if (p < s.size()) {
            s[p] = 0x7f;
            t[p] = static_cast<uint8_t>(0x80 + R() % 0x7f);
            if (coin()) std::swap(s, t);
        }
    }
    for (size_t i = 0; i < s.size(); ++i) w8(a + static_cast<uint32_t>(i), s[i]);
    w8(a + static_cast<uint32_t>(s.size()), 0);
    for (size_t i = 0; i < t.size(); ++i) w8(b + static_cast<uint32_t>(i), t[i]);
    w8(b + static_cast<uint32_t>(t.size()), 0);
    return coin() ? std::make_pair(a, b) : std::make_pair(b, a);
}

// s1 a copy of the game's string at `game` (read from the unpacked image when the batch runs) with a random tail, or a
// near miss of it; returns its address
uint32_t near_game_string(uint32_t game) {
    for (uint32_t i = 0; i < 0x200; ++i) w8(S1 + i, any_byte());
    const uint32_t a = S1 + (coin() ? 0u : static_cast<uint32_t>(ri(1, 15)));
    uint32_t n = 0;
    while (n < 32 && ee_read<uint8_t>(game + n) != 0) {
        w8(a + n, ee_read<uint8_t>(game + n));
        ++n;
    }
    const uint32_t tail = R() % 3 == 0 ? 0u : static_cast<uint32_t>(ri(1, 20));  // "gooey" itself, or "gooey..."
    for (uint32_t i = 0; i < tail; ++i) w8(a + n + i, 'A' + R() % 26);
    w8(a + n + tail, 0);
    if (n > 0 && (R() % 3) == 0) w8(a + R() % n, any_byte());  // a near miss
    return a;
}

}  // namespace

void batch_2() {
    if (g_only_batch != 0 && g_only_batch != 2) return;
    g_batch = 2;

    // the baseline: the game's executable unpacked by the ported loader (as rac3-unpack does), over the boot ELF
    restore_baseline();
    hw_reset();
    stub_unpack();
    hw_reset();
    set_baseline_current();

    check("libc_strcmp", 0x0011b610, 250, Ret::Int32,
          []() {
              const auto [a, b] = make_pair();
              return Args{{a, b}, {}};
          },
          [](A a) { return r32(static_cast<uint32_t>(libc_strcmp(a.i[0], a.i[1]))); });

    check("libc_strcmp main", 0x0011b610, 40, Ret::Int32,
          []() { return Args{{near_game_string(GAME_GOOEY), GAME_GOOEY}, {}}; },
          [](A a) { return r32(static_cast<uint32_t>(libc_strcmp(a.i[0], a.i[1]))); });

    check("libc_strncmp", 0x0011b9a0, 250, Ret::Int32,
          []() {
              const auto [a, b] = make_pair();
              const uint32_t n = R() % 3 != 0 ? R() % 9 : static_cast<uint32_t>(ri(9, 80));  // 0..8 mostly
              return Args{{a, b, n}, {}};
          },
          [](A a) { return r32(static_cast<uint32_t>(libc_strncmp(a.i[0], a.i[1], a.i[2]))); });

    check("libc_strncmp main", 0x0011b9a0, 40, Ret::Int32,
          []() { return Args{{near_game_string(GAME_BOPT), GAME_BOPT, 5}, {}}; },
          [](A a) { return r32(static_cast<uint32_t>(libc_strncmp(a.i[0], a.i[1], a.i[2]))); });
}

}  // namespace rac3::oracle
