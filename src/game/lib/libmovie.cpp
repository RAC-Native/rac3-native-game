#include <game/lib/libmovie.h>
#include <game/level_map.h>
#include <game/lib/movie_skip.h>

#include <game/dispatch.h>
#include <game/lib/libhw.h>
#include <runtime/ipu/movie_hw.h>
#include <runtime/kernel/ee_memory.h>

#include <cstdio>
#include <vector>

namespace rac3 {

namespace {
bool g_open = false;
uint32_t g_lsn = 0;
MovieSkipFn g_skip = nullptr;
MovieTrackFn g_track = nullptr;  // (M19: Voice, movie_set_track)

// orig: (none) the player's loop (0x3afc70, level 1's 0x4cedb8) with its code's pad reader (0x3a3e30, level 1's 0x45e370)
int32_t movie_loop(uint32_t pads_fn) {
    std::vector<uint8_t> rgba;
    const uint32_t mode0 = ee_read<uint32_t>(0x001d4d40u);
    const bool front = dispatch_front();
    const bool host_skip = g_open && g_skip != nullptr && g_skip(g_lsn, mode0, front);
    std::fprintf(stderr, "[movie] sector 0x%x: the %s player, mode 0x%x%s\n", g_lsn, front ? "front end's" : "level's", mode0,
                 host_skip ? ", skipped (Intro Movies: Skip)" : "");
    int32_t skipped = 0;
    int pictures = 0;    // (0x1da14c: the pictures shown, counted by the display handler 0x3b0f78)
    bool armed = false;  // s6: nothing held on the pad since the movie showed its pictures
    int64_t vblanks = 0;
    while (g_open && movie_hw_next_picture(rgba)) {
        movie_hw_show(rgba, movie_hw_width(), movie_hw_height());
        ++pictures;
        // the loop's pad test (0x3afce0..0x3afd58): the pads read (0x3a3e30); the first pad's held (+0x1a0) and pressed (+0x1a4)
        // buttons. Armed once 10 pictures were shown (s1) while playing (s8: the host plays from its first picture) and nothing
        // is held; then, unless the front end's mode word (gp - 0x7b70) has 0x80 or is 2 (bits 6 and 7 aside), START pressed
        // skips; in mode 0 also any button held with nothing newly pressed
        dispatch_tr(pads_fn, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
        const uint32_t pad = ee_read<uint32_t>(0x001d52fcu);
        const uint32_t held = ee_read<uint32_t>(pad + 0x1a0), pressed = ee_read<uint32_t>(pad + 0x1a4);
        const bool shown = pictures > 9;
        if (held == 0 && shown) armed = true;
        bool skip = host_skip;  // (M17: Intro Movies: Skip, the player's own skip at the first picture)
        const uint32_t mode = ee_read<uint32_t>(0x001d4d40u);
        if (armed && (mode & 0x80u) == 0 && (mode & ~0xc0u) != 2) {
            if ((mode & ~0xc0u) == 0 && held != 0 && pressed == 0) skip = true;
            else skip = (pressed & 0x800u) != 0;
        }
        if (skip) {
            skipped = 1;
            break;
        }
        // the picture shown for its time: the vblanks up to the next picture's (59.94 Hz NTSC; a 29.97 fps PSS: two each). The
        // original's decoding waits on the display handler, which takes a picture at the stream's rate; one vblank a picture
        // played the movies at twice their speed, ahead of their sound
        const double fps = movie_hw_fps() > 1.0 ? movie_hw_fps() : 29.97;
        const auto due = static_cast<int64_t>(static_cast<double>(pictures) * (60000.0 / 1001.0) / fps + 0.5);
        do {
            lib_gs_sync_v_hyp(0);
            ++vblanks;
        } while (vblanks < due);
    }
    movie_hw_show_clear();
    return skipped;
}
}  // namespace

// orig: 0x003affe8
void movie_open_hyp(uint32_t lsn, uint32_t size, uint32_t track) {
    if (g_track != nullptr) track = g_track(track);  // (M19: the voice language's track, src/enhance/voice.h)
    g_open = movie_hw_open(lsn, size, static_cast<int>(track));
    g_lsn = lsn;
    std::fprintf(stderr, "[movie] sector 0x%x, %u bytes, track %u: %s\n", lsn, size, track, g_open ? "playing" : "cannot be opened");
}

// orig: 0x003afc70
int32_t movie_loop_hyp(uint32_t, uint32_t, uint32_t) { return movie_loop(front_addr(0x003a3e30u)); }

// orig: 0x004cedb8 (level 1)
int32_t movie_loop_lv1_hyp(uint32_t, uint32_t, uint32_t) { return movie_loop(lv_addr_routine(0x0045e370u)); }  // (and its copies in the other levels, with or without RAC3_LEVEL_MAPS: src/game/level_map.h)

void movie_set_skip(MovieSkipFn fn) { g_skip = fn; }

void movie_set_track(MovieTrackFn fn) { g_track = fn; }

// orig: 0x003b01c0
void movie_close_hyp() {
    if (g_open) movie_hw_close();
    g_open = false;
}

}  // namespace rac3
