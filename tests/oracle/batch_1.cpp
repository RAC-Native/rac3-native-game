// Batch 1: the boot ELF's loader (src/game/loader/loader.cpp, docs/reversing/loader_stub.md).
//
//   stub_wad_decompress 0x800160 (with its DMA helpers 0x800430 / 0x800450): on random WAD streams built by the
//                       batch's own encoder below (every token kind, several 8 KB blocks, the block switch and the
//                       no-op tokens), and on the game's own stream (0x806080 -> 0x8bc700)
//   stub_unpack         0x800488: the whole unpacking of the game, as the stub runs it (one case: the disc's stream)
//
// Runs on the boot ELF alone (setup_boot); needs no dumps.
#include "ovl_oracle.h"

#include <game/loader/loader.h>
#include <runtime/kernel/ee_hw.h>

#include <vector>

namespace rac3::oracle {

namespace {

constexpr uint32_t SRC = 0x01c00000u;  // the random streams (free RAM while the stub runs)
constexpr uint32_t DST = 0x01d00000u;  // their output

// A WAD stream of random tokens, and the bytes it decodes to. The grammar is the decompressor's
// (docs/reversing/loader_stub.md §3): literal runs only after a match without trailing literals (state A), matches
// after anything, no token across an 8 KB block's end (a block switch, 12 00 00, jumps to the next block).
struct Stream {
    std::vector<uint8_t> bytes;  // header included
    std::vector<uint8_t> plain;
};

Stream make_stream(uint32_t plain_target) {
    Stream s;
    std::vector<uint8_t> body;
    std::vector<uint8_t>& out = s.plain;
    auto lit = [&](uint32_t n) {
        for (uint32_t i = 0; i < n; ++i) {
            const uint8_t b = (R() & 3) == 0 ? static_cast<uint8_t>(R()) : static_cast<uint8_t>('a' + R() % 6);
            body.push_back(b);
            out.push_back(b);
        }
    };
    // room left in the current 0x2000-byte block (the blocks start after the 16-byte header); 3 bytes kept for the
    // trailing-literal step's reads and 3 for the switch token
    auto room = [&]() { return 0x2000u - static_cast<uint32_t>(body.size() % 0x2000u); };
    auto copy_match = [&](uint32_t dist, uint32_t len) {
        const size_t from = out.size() - dist;
        for (uint32_t k = 0; k < len; ++k) out.push_back(out[from + k]);
    };
    // the start: 0x11 + n, then n literals (state B)
    const uint32_t n0 = 1 + R() % 40;
    body.push_back(static_cast<uint8_t>(0x11 + n0));
    lit(n0);
    bool state_a = false;
    while (out.size() < plain_target) {
        // the worst case of a token: 4 opcode bytes + 273 literals + 3 trailing + 3 read ahead + 3 for a switch
        if (room() < 290) {
            body.push_back(0x12);
            body.push_back(0);
            body.push_back(0);
            while (body.size() % 0x2000u != 0) body.push_back(0xee);
            state_a = true;
            continue;
        }
        const uint32_t kind = R() % (state_a ? 6 : 4);
        uint32_t trailing = R() % 4;
        if (kind >= 4) {  // a literal run (state A only)
            if (kind == 4) {
                const uint32_t b = 1 + R() % 15;
                body.push_back(static_cast<uint8_t>(b));
                lit(3 + b);
            } else {
                const uint32_t n = R() % 256;
                body.push_back(0);
                body.push_back(static_cast<uint8_t>(n));
                lit(3 + n + 0xf);
            }
            state_a = false;
            continue;
        }
        const uint32_t have = static_cast<uint32_t>(out.size());
        if (kind == 0) {  // a short match: length 3..8, distance 1..0x800
            const uint32_t d = 1 + R() % std::min<uint32_t>(have, 0x800);
            const uint32_t n = 1 + R() % 6;
            const uint32_t dd = d - 1;
            body.push_back(static_cast<uint8_t>(((n + 1) << 5) | ((dd & 7) << 2) | trailing));
            body.push_back(static_cast<uint8_t>(dd >> 3));
            copy_match(d, 2 + n);
        } else if (kind == 1) {  // a match: distance 1..0x4000
            const uint32_t d = 1 + R() % std::min<uint32_t>(have, 0x4000);
            const uint32_t dd = d - 1;
            uint32_t n = 1 + R() % 0x1e;
            if ((R() & 3) == 0) {
                n = 0x1f + R() % 256;
                body.push_back(0x20);
                body.push_back(static_cast<uint8_t>(n - 0x1f));
            } else {
                body.push_back(static_cast<uint8_t>(0x20 | n));
            }
            body.push_back(static_cast<uint8_t>(((dd & 0x3f) << 2) | trailing));
            body.push_back(static_cast<uint8_t>(dd >> 6));
            copy_match(d, 2 + n);
        } else if (kind == 2 && have > 0x4000) {  // a far match: distance 0x4001..0xbfff
            const uint32_t d = 0x4001 + R() % std::min<uint32_t>(have - 0x4000, 0x7fff);
            const uint32_t dd = d - 0x4000;
            uint32_t n = 1 + R() % 6;
            const uint32_t hi = (dd >> 14) & 1;
            const uint32_t lo = dd & 0x3fff;
            if ((R() & 3) == 0) {
                n = 7 + R() % 256;
                body.push_back(static_cast<uint8_t>(0x10 | (hi << 3)));
                body.push_back(static_cast<uint8_t>(n - 7));
            } else {
                body.push_back(static_cast<uint8_t>(0x10 | (hi << 3) | n));
            }
            body.push_back(static_cast<uint8_t>(((lo & 0x3f) << 2) | trailing));
            body.push_back(static_cast<uint8_t>(lo >> 6));
            copy_match(d, 2 + n);
        } else {  // the no-op: 11 0t 00, only the trailing literals
            body.push_back(0x11);
            body.push_back(static_cast<uint8_t>(trailing));
            body.push_back(0);
        }
        lit(trailing);
        state_a = trailing == 0;
    }
    const uint32_t total = 0x10 + static_cast<uint32_t>(body.size());
    s.bytes = {'W', 'A', 'D', static_cast<uint8_t>(total), static_cast<uint8_t>(total >> 8), static_cast<uint8_t>(total >> 16),
               static_cast<uint8_t>(total >> 24), 0, 0, 0, 0, 0, 0, 0, 0, 0};
    s.bytes.insert(s.bytes.end(), body.begin(), body.end());
    return s;
}

}  // namespace

void batch_1() {
    if (g_only_batch != 0 && g_only_batch != 1) return;
    g_batch = 1;

    // the encoder itself: the port's output must be the plain bytes the encoder meant (else the streams prove nothing)
    {
        restore_baseline();
        hw_reset();
        const Stream st = make_stream(60000);
        for (size_t i = 0; i < st.bytes.size(); ++i) w8(SRC + static_cast<uint32_t>(i), st.bytes[i]);
        const uint32_t n = stub_wad_decompress(SRC, DST);
        bool same = n == st.plain.size();
        for (size_t i = 0; same && i < st.plain.size(); ++i) same = ee_read<uint8_t>(DST + static_cast<uint32_t>(i)) == st.plain[i];
        std::printf("%-26s %s (%u bytes from %zu)\n", "batch 1 encoder", same ? "ok" : "MISMATCH", n, st.bytes.size());
        if (!same) ++g_fail;
        restore_baseline();
    }

    check("stub_wad_decompress", 0x00800160, 12, Ret::Int32,
          []() {
              hw_reset();
              const Stream st = make_stream(static_cast<uint32_t>(ri(10, 70000)));
              for (size_t i = 0; i < st.bytes.size(); ++i) w8(SRC + static_cast<uint32_t>(i), st.bytes[i]);
              return Args{{SRC, DST}, {}};
          },
          [](A a) { return r32(stub_wad_decompress(a.i[0], a.i[1])); });

    check("stub_wad_decompress game", 0x00800160, 1, Ret::Int32,
          []() {
              hw_reset();
              return Args{{0x00806080u, 0x008bc700u}, {}};
          },
          [](A a) { return r32(stub_wad_decompress(a.i[0], a.i[1])); });

    check("stub_unpack", 0x00800488, 1, Ret::Int32,
          []() {
              hw_reset();
              return Args{{}, {}};
          },
          [](A) { return r32(stub_unpack()); });
}

}  // namespace rac3::oracle
