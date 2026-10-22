#include <game/lib/libmovie.h>

#include <game/lib/libhw.h>
#include <runtime/ipu/movie_hw.h>
#include <runtime/kernel/ee_memory.h>

#include <cstdio>
#include <vector>

namespace rac3 {

namespace {
bool g_open = false;
}  // namespace

// orig: 0x003affe8
void movie_open_hyp(uint32_t lsn, uint32_t size, uint32_t track) {
    g_open = movie_hw_open(lsn, size, static_cast<int>(track));
    std::fprintf(stderr, "[movie] sector 0x%x, %u bytes, track %u: %s\n", lsn, size, track, g_open ? "playing" : "cannot be opened");
}

// orig: 0x003afc70
int32_t movie_loop_hyp(uint32_t, uint32_t, uint32_t) {
    std::vector<uint8_t> rgba;
    int32_t skipped = 0;
    while (g_open && movie_hw_next_picture(rgba)) {
        movie_hw_show(rgba, movie_hw_width(), movie_hw_height());
        // START on the pad skips it, as the original's test (the pad's buttons at *(0x1d52fc) + 0x1a4)
        const uint32_t pad = ee_read<uint32_t>(0x001d52fcu);
        if (pad != 0 && (ee_read<uint32_t>(pad + 0x1a4) & 0x800u) != 0) {
            skipped = 1;
            break;
        }
        lib_gs_sync_v_hyp(0);  // a frame: the picture shown, the vblank
    }
    movie_hw_show_clear();
    return skipped;
}

// orig: 0x003b01c0
void movie_close_hyp() {
    if (g_open) movie_hw_close();
    g_open = false;
}

}  // namespace rac3
