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

// orig: (none) the front end's layer over a movie's picture, as the player's display handler (0x3b0f78) has it made on each vblank:
// 0x3a12e8 writes into one of the two buffers (0x1da140 / 0x1da144, by the field) a packet of the GS's registers, the picture's
// sprites and, when the front end's mode word is 1 (the title's movie), the pulsing "Press Start" (0x38a740; 0x38a8a0 otherwise),
// and the packet is sent on the GIF channel (0x12d650(2), sent with 0x12d938). The host shows the picture itself and runs no
// display handler, so the packet is made and sent here (the title's "Press Start" was missing without it)
void movie_overlay(int64_t field) {
    const uint32_t make = front_addr(0x003a12e8u), chan_of = front_addr(0x0012d650u), send = front_addr(0x0012d938u);
    if (make == 0 || chan_of == 0 || send == 0) return;
    const uint32_t chan = static_cast<uint32_t>(dispatch_tr(chan_of, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0).v0);
    const uint32_t buf = (ee_read<uint32_t>((field & 1) != 0 ? 0x001da144u : 0x001da140u) & 0x0fffffffu) | 0x20000000u;
    if ((buf & 0x0fffffffu) == 0) return;
    dispatch_tr(make, buf, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    // its second tag refers to the picture's own packet (0x1d0560: 16 sprites of the picture the IPU decoded into the GS's memory),
    // which the host does not have: a CNT of no quadword in its place, the rest of the packet (the layer) as it is
    const uint32_t at = buf & 0x01fffff0u;
    if (ee_read<uint32_t>(at + 0x10) == 0x30000025u && ee_read<uint32_t>(at + 0x14) == 0x001d0560u) {
        ee_write<uint32_t>(at + 0x10, 0x10000000u);
        ee_write<uint32_t>(at + 0x14, 0);
    }
    dispatch_tr(send, chan, buf, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    lib_sync_paths_hyp();  // (the transfer run now, as the handler's own wait before its next)
}

// orig: (none) the player's loop (0x3afc70, level 1's 0x4cedb8) with its code's pad reader (0x3a3e30, level 1's 0x45e370)
int32_t movie_loop(uint32_t pads_fn) {
    // A movie that cannot open (including a build without a decoder)
    // would otherwise repeat the front end playlist without
    // yielding a frame. Follow its normal START skip path instead.
    if (!g_open) {
        movie_hw_show_clear();
        return 1;
    }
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
            if (front) movie_overlay(vblanks);  // (the handler's layer each field, as the handler runs on each vblank)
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
