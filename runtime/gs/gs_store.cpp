// See gs_store.h.
#include <runtime/gs/gs_store.h>

#include <runtime/gs/gs_emu.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac3::gs {

namespace {
uint32_t field(uint64_t v, int lo, int n) { return static_cast<uint32_t>((v >> lo) & ((1ull << n) - 1)); }

struct Store {
    uint64_t seq = ~0ull;  // the transfer (Gs::store_seq) the position is of
    uint32_t x = 0, y = 0;
    bool half = false;     // T4: the low half of the byte written, the high half next
};
Store g_store;
}  // namespace

void store_image_read(uint8_t* dst, uint32_t bytes) {
    chain_join();  // (a frame's chain on the worker: its register writes and uploads first)
    Gs& gs = gs_global();
    const uint64_t bb = gs.reg(0x50), pos = gs.reg(0x51), rg = gs.reg(0x52);
    const uint32_t sbp = field(bb, 0, 14), sbw = field(bb, 16, 6), spsm = field(bb, 24, 6);
    const uint32_t sx = field(pos, 0, 11), sy = field(pos, 16, 11), w = field(rg, 0, 12), h = field(rg, 32, 12);
    Store& s = g_store;
    if (s.seq != gs.store_seq()) {  // a new transfer: from its first pixel, the host's picture put in the memory first
        s = Store{};
        s.seq = gs.store_seq();
        if (StoreImageHook hook = store_image_hook()) hook(sbp, sbw, spsm);
    }
    static const bool trace = std::getenv("RAC3_GS_STORE_TRACE") != nullptr;  // testing: each read
    if (trace)
        std::fprintf(stderr, "[gs store] sbp %u sbw %u psm %u at %u,%u size %ux%u: %u bytes from row %u\n", sbp, sbw, spsm, sx, sy, w, h,
                     bytes, s.y);
    std::memset(dst, 0, bytes);
    if (w == 0 || h == 0) return;
    uint32_t n = 0;
    auto next = [&] {
        if (++s.x == w) {
            s.x = 0;
            ++s.y;
        }
    };
    while (s.y < h && n < bytes) {
        const uint32_t px = gs.read_pixel(spsm, sbp, sbw, (sx + s.x) % 2048, (sy + s.y) % 2048);
        switch (spsm) {
        case 0x00:  // CT32
            if (n + 4 > bytes) return;
            std::memcpy(dst + n, &px, 4);
            n += 4;
            break;
        case 0x01:  // CT24
            if (n + 3 > bytes) return;
            dst[n] = static_cast<uint8_t>(px), dst[n + 1] = static_cast<uint8_t>(px >> 8), dst[n + 2] = static_cast<uint8_t>(px >> 16);
            n += 3;
            break;
        case 0x02: case 0x0a:  // CT16 / CT16S
            if (n + 2 > bytes) return;
            dst[n] = static_cast<uint8_t>(px), dst[n + 1] = static_cast<uint8_t>(px >> 8);
            n += 2;
            break;
        case 0x13: case 0x1b:  // T8 / T8H
            dst[n++] = static_cast<uint8_t>(px);
            break;
        case 0x14: case 0x24: case 0x2c:  // T4 / T4HL / T4HH
            if (!s.half) dst[n] = static_cast<uint8_t>(px & 0xf);
            else dst[n++] |= static_cast<uint8_t>((px & 0xf) << 4);
            s.half = !s.half;
            break;
        default: {  // (the Z formats: the replica keeps no depth in its memory; the transfer reads 0)
            static bool told = false;
            if (!told) std::fprintf(stderr, "[gs store] format 0x%x not modelled: read as 0\n", spsm);
            told = true;
            s.y = h;
            return;
        }
        }
        next();
    }
}

}  // namespace rac3::gs
