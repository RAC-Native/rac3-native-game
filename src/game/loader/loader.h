// The disc's boot ELF, SCUS_973.53: a small loader that unpacks the game's executable and jumps to it
// (docs/reversing/loader_stub.md).
#pragma once

namespace rac3 {

// orig: 0x00800008 (the boot ELF's entry point)
void loader_entry();

}  // namespace rac3
