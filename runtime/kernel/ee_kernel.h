// The EE kernel's calls the game makes (syscalls), as host code: the PS2's kernel is not part of the game and is not
// ported; each call does what the game can observe of it. Docs: docs/reversing/boot_sequence.md (crt0).
//
// What is modelled: SetupThread / SetupHeap / EndOfHeap, the semaphores (counts; a wait that would block is logged and
// returns, the host has one thread), the threads (created and recorded, not run: the libraries' threads are stood in for
// by the host where their effect is needed), the interrupt and DMA handlers (recorded), the GS's CRT mode and IMR, the
// OSD's configuration (the console's language and screen type), the SIF registers, the memory size. Every other call is
// logged once and returns 0.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace rac3 {

// The arguments the kernel hands to the program it starts (ExecPS2 / the disc's boot): argv[0] is the boot ELF's path
// ("cdrom0:\SCUS_973.53;1"), then any extra ones (the debug tools' boot options, e.g. "BOPT=..."). Set before the boot.
void kernel_set_boot_args(std::vector<std::string> args);

// The console's settings the kernel reports (GetOsdConfigParam): the OSD's language code (0 Japanese, 1 English,
// 2 French, 3 Spanish, 4 German, 5 Italian, 6 Dutch, 7 Portuguese; default 1) and the screen type (0 4:3, 1 full, 2 16:9).
void kernel_set_osd(int language, int screen_type);

// The syscall `n` (Sony's numbering; negative: the interrupt-context variants) with the argument registers.
int32_t kernel_syscall(int32_t n, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);

// SetupThread (syscall 0x3c): writes the program's arguments at `args` as the kernel's argument block (argc, then
// argv[16] pointers, then the strings; *hypothesis*: the layout of PS2SDK's crt0 `struct { int argc; char* argv[16];
// char payload[256]; }`, to be checked on a PCSX2 dump). Returns the stack's top.
uint32_t kernel_setup_thread(uint32_t gp, uint32_t stack, uint32_t stack_size, uint32_t args, uint32_t root);
// SetupHeap (syscall 0x3d). Returns its start.
uint32_t kernel_setup_heap(uint32_t heap, uint32_t heap_size);
// FlushCache (syscall 0x64): the host has no caches to flush.
void kernel_flush_cache(int32_t mode);

// Interrupts (decision 15): a DMA channel's end (runtime/kernel/ee_hw.cpp, at the transfer) and the vsync's
// (VBLANK start 2, end 3: the host's vsync) are made pending; kernel_deliver_interrupts runs the handlers the game
// registered (AddIntcHandler / AddDmacHandler) for those enabled (EnableIntc / EnableDmac), in their order, with
// (cause, arg), through runtime/kernel/ee_callback.h. Delivered when the EE lets time pass, never inside the access that
// raised them.
void kernel_raise_dmac(int channel);
// (M43, testing) the DMAC interrupts the game enabled (EnableDmac: bit channel)
uint32_t kernel_dmac_mask();
void kernel_raise_intc(int cause);
void kernel_deliver_interrupts();

// The kernel's state as a whole (the oracle puts it back before each run of a case, as it does the memory).
struct KernelState;
std::shared_ptr<KernelState> kernel_state_save();
void kernel_state_restore(const std::shared_ptr<KernelState>& s);
void kernel_reset();

}  // namespace rac3
