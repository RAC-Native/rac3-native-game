// Fades: Original or Fast (M19; rac1-native-game's Fades row, `fades` in advanced_options.txt: 1 Original, 0 Fast; docs/settings.md
// "Fades"). A removed compromise (rac1's kind), host code, not a port.
//
// The game's screen fade (level 1's 0x402a10, every level's copy, the boot module's: rac1's 0x1f9838) waits for n + 2 vsyncs
// (n = 2, 4 or 6: a tenth of a second at most), each through sceGsSyncV 0x12c908 (lib_gs_sync_v_hyp), hiding the PS2's disc reads.
// Original (RAC3's default, unlike rac1's) shows each of its frames as on the PS2. Fast runs the fade's loop whole (the same memory
// writes, the frame counter moving by n + 2, the sound's vsyncs) inside one host frame: its vsyncs are not shown
// (ee_thread_vsync(kind, false)), the screen cuts. A hook point (tools/codegen/gen/hooks.txt) sets that around the fade.
#ifndef RAC3_ENHANCE_FADES_H
#define RAC3_ENHANCE_FADES_H

namespace rac3::enhance {

// The hook installed at the screen fade; at the start, with the hand ports
void fades_install();

}  // namespace rac3::enhance

#endif
