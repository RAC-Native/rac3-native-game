// Batch 3: the core's start (src/game/core/crt0.cpp, docs/reversing/boot_sequence.md).
//
//   wad_decompress      0x3a0a20: the game's own copy of the loader's decompressor, on batch 1's random streams
//   lib_atexit          0x116fd0: the exit list (the static block and a chained one, 0..31 entries; a full list needs
//                       malloc 0x1194e8, not ported: not exercised)
//   parse_bopt          0x13b208: BOPT= hex strings of 16 digits, digits / A-F / other characters (fewer digits leave
//                       the stack buffer's other bytes as they were: not comparable, not exercised)
//   lib_main_init       0x1260d0 and lib_do_global_ctors 0x126020: the guard, the counted list and the -1 list, the
//                       constructors being 0x12a940 / 0x12a948 (the empty _init / _fini)
//
//   game_main           0x13b330: its arguments (the boot path, BOPT= options, "gooey", others) up to its first jalr, to
//                       the front end 0x381280: the interpreter stops there (a hook), the port at its PORT_FRONTIER
//
// The crt0 0x13ada8 itself has no check: it is the kernel's calls (host code) around a bss clear.
// Runs on the boot ELF with the game unpacked by the loader (setup_boot, then stub_unpack); needs no dumps.
#include "ovl_oracle.h"

#include <game/core/crt0.h>
#include <game/dispatch.h>
#include <game/front/front.h>
#include <game/lib/wad.h>
#include <game/loader/loader.h>
#include <runtime/kernel/ee_hw.h>

#include <game/port_stubs.h>

#include <string>
#include <vector>

namespace rac3::oracle {

void batch_3() {
    if (g_only_batch != 0 && g_only_batch != 3) return;
    g_batch = 3;
    // the game's image in place, as the loader leaves it: the baseline of these checks
    restore_baseline();
    hw_reset();
    stub_unpack();
    set_baseline_current();

    check("wad_decompress", 0x003a0a20, 6, Ret::Int32,
          []() {
              hw_reset();
              const Stream st = make_stream(static_cast<uint32_t>(ri(10, 70000)));
              for (size_t i = 0; i < st.bytes.size(); ++i) w8(SRC + static_cast<uint32_t>(i), st.bytes[i]);
              return Args{{SRC, DST}, {}};
          },
          [](A a) { return r32(wad_decompress(a.i[0], a.i[1])); });

    check("lib_atexit", 0x00116fd0, N, Ret::Int32,
          []() {
              const uint32_t impure = lw(0x0013d770u);
              if (coin()) {
                  w32(impure + 0x148, 0);  // no list yet: the static one
              } else {
                  const uint32_t blk = coin() ? impure + 0x14c : T;
                  w32(impure + 0x148, blk);
                  w32(blk, coin() ? 0 : T2);
                  w32(blk + 4, static_cast<uint32_t>(ri(0, 31)));
              }
              return Args{{R()}, {}};
          },
          [](A a) { return r32(static_cast<uint32_t>(lib_atexit(a.i[0]))); });

    check("parse_bopt", 0x0013b208, N, Ret::None,
          []() {
              static const char digits[] = "0123456789ABCDEFabcdefG/:@ ";
              std::string s;
              for (int i = 0; i < 16; ++i) s += coin() || coin() ? digits[R() % 16] : digits[R() % (sizeof digits - 1)];
              for (size_t i = 0; i < s.size(); ++i) w8(T + static_cast<uint32_t>(i), static_cast<uint8_t>(s[i]));
              w8(T + static_cast<uint32_t>(s.size()), 0);
              return Args{{T}, {}};
          },
          [](A a) {
              parse_bopt(a.i[0]);
              return 0;
          });

    g_extra_hooks = {{0x00381280u, [](EeCpu& c) { c.set32(31, static_cast<int32_t>(0xfffffff0u)); }}};  // (the end of the call)
    dispatch_register(0x00381280u, [] { throw PortFrontier{0x00381280u}; }, 0);  // (the port's: its frontier, there)
    check("game_main", 0x0013b330, N, Ret::None,
          []() {
              w32(0x0015a0c8u, 1);  // (the constructors done: checked above)
              const uint32_t argc = static_cast<uint32_t>(ri(0, 4));
              uint32_t text = T2;
              for (uint32_t i = 0; i < argc; ++i) {
                  std::string a;
                  switch (R() % 5) {
                  case 0: a = "cdrom0:\\SCUS_973.53;1"; break;
                  case 1: case 2:
                      a = "BOPT=";
                      for (int k = 0; k < 16; ++k) a += "0123456789ABCDEF"[R() % 16];
                      break;
                  case 3: a = coin() ? "gooey" : "gooe"; break;
                  default: a = coin() ? "BOPT" : "xBOPT=00"; break;
                  }
                  w32(T + 4 * i, text);
                  for (char ch : a) w8(text++, static_cast<uint8_t>(ch));
                  w8(text++, 0);
              }
              return Args{{argc, T}, {}};
          },
          [](A a) {
              try {
                  game_main(static_cast<int32_t>(a.i[0]), a.i[1]);
              } catch (const PortFrontier&) {  // (0x381280, the front end: the end of the check)
              }
              return 0;
          });
    dispatch_register(0x00381280u, boot_main, 0);
    g_extra_hooks.clear();

    check("lib_main_init", 0x001260d0, N, Ret::None,
          []() {
              w32(0x0015a0c8u, coin() && coin() ? 1u : 0u);
              const uint32_t n = static_cast<uint32_t>(ri(0, 6));
              const bool counted = coin();
              w32(0x001d48c8u, counted ? n : 0xffffffffu);
              for (uint32_t i = 1; i <= n; ++i) w32(0x001d48c8u + 4 * i, coin() ? 0x0012a940u : 0x0012a948u);
              w32(0x001d48c8u + 4 * (n + 1), counted && coin() ? 0x0012a940u : 0u);  // (a counted list ignores what follows)
              return Args{{}, {}};
          },
          [](A) {
              lib_main_init();
              return 0;
          });
}

}  // namespace rac3::oracle
