// See gs_store.h.
#include <runtime/gs/gs_store.h>

#include <runtime/gs/gs_emu.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac3::gs {

namespace {
uint32_t field(uint64_t v, int lo, int n) { return static_cast<uint32_t>((v >> lo) & ((1ull << n) - 1)); }

// (M47, RAC3_PERF_STORE_SKIP_Z) Z-format GS readbacks use g_z_hook and never read GS colour pixels; skipping store_image_hook()
// avoids stalling on kZReadSizes until frame N-1 finishes before queueing the Z read. =0: call store_image_hook() as before.
int perf_store_skip_z() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_STORE_SKIP_Z");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    return m;
}
struct ZStoreStats {
    std::atomic<uint64_t> reads{0}, skipped{0};
    ~ZStoreStats() {
        const uint64_t r = reads.load(std::memory_order_relaxed);
        if (r != 0)
            std::fprintf(stderr, "[perf] Z stores (M47, RAC3_PERF_STORE_SKIP_Z=%d): %llu Z reads, %llu skipped colour store hook\n",
                         perf_store_skip_z(), static_cast<unsigned long long>(r),
                         static_cast<unsigned long long>(skipped.load(std::memory_order_relaxed)));
    }
} g_z_store_st;

struct Store {
    uint64_t seq = ~0ull;  // the transfer (Gs::store_seq) the position is of
    uint32_t x = 0, y = 0;
    bool half = false;     // T4: the low half of the byte written, the high half next
    bool zok = false;      // a Z format: its values from the Z hook
    std::vector<uint32_t> z;
};
Store g_store;
StoreZHook g_z_hook = nullptr;
bool is_z(uint32_t psm) { return psm == 0x30 || psm == 0x31 || psm == 0x32 || psm == 0x3a; }
}  // namespace

void set_store_z_hook(StoreZHook hook) { g_z_hook = hook; }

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
        const bool z_read = is_z(spsm) && g_z_hook != nullptr && w != 0 && h != 0;
        const bool skip_hook = z_read && perf_store_skip_z() != 0;
        if (z_read) {
            g_z_store_st.reads.fetch_add(1, std::memory_order_relaxed);
            if (skip_hook) g_z_store_st.skipped.fetch_add(1, std::memory_order_relaxed);
        }
        if (!skip_hook)
            if (StoreImageHook hook = store_image_hook()) hook(sbp, sbw, spsm);
        if (z_read) s.zok = g_z_hook(sbp, sx, sy, w, h, s.z) && s.z.size() == static_cast<size_t>(w) * h;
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
        case 0x30: case 0x31: case 0x32: case 0x3a: {  // Z32 / Z24 / Z16 / Z16S: from the Z hook (the replica keeps no Z)
            if (!s.zok) {
                static bool told = false;
                if (!told) std::fprintf(stderr, "[gs store] Z format 0x%x: no Z buffer known at block %u, read as 0\n", spsm, sbp);
                told = true;
                s.y = h;
                return;
            }
            const uint32_t nb = spsm == 0x30 ? 4 : spsm == 0x31 ? 3 : 2;
            if (n + nb > bytes) return;
            const uint32_t zv = s.z[static_cast<size_t>(s.y) * w + s.x];
            for (uint32_t k = 0; k < nb; ++k) dst[n + k] = static_cast<uint8_t>(zv >> (8 * k));
            n += nb;
            break;
        }
        default: {  // (another format: not modelled; the transfer reads 0)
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
