#include <game/lib/wad.h>

#include <game/level_load_notes.h>
#include <game/loader/loader.h>

namespace rac3 {

void (*g_note_unpacked)(uint32_t src, uint32_t dst) = nullptr;  // (level_load_notes.h)

// orig: 0x003a0a20
uint32_t wad_decompress(uint32_t src, uint32_t dst) {
    const uint32_t n = stub_wad_decompress(src, dst);
    if (g_note_unpacked != nullptr) g_note_unpacked(src, dst);
    return n;
}

}  // namespace rac3
