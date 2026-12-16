// The disc's boot ELF, SCUS_973.53: a small loader that unpacks the game's executable, kept compressed in its
// .rodata, and jumps to it (docs/reversing/loader_stub.md). Its other code (libkernel, printf) is linked in but
// never reached.
#pragma once

#include <rac/ps2/boot_loader.h>  // (stub_unpack, stub_wad_decompress)

#include <cstdint>

namespace rac3 {

// orig: 0x00800008 (the boot ELF's entry point)
void loader_entry();

}  // namespace rac3
