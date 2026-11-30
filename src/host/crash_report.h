// (M32, testing) The crash reporter: RAC3_CRASH_REPORT=1 installs handlers for SIGSEGV, SIGBUS, SIGILL, SIGFPE and SIGABRT that
// write, to stderr, the signal, its code and fault address, the thread's name and id, the registers, the call stack (the
// executable's frames as offsets for addr2line) and the mappings the fault address and the pc fall in; then the signal's default
// action (the process ends with it, a core where the limit allows). RAC3_CRASH_REPORT=gdb also has gdb attach and print every
// thread's stack first (Yama's ptrace rule: the process names gdb its tracer). Unset: nothing is installed, nothing changes.
// Host code; Linux only.
#pragma once

namespace rac3::host {

// (at the start of main, before the host's other threads)
void crash_report_install();
// (a thread of the host's, at its start: with the reporter on, a signal stack of its own, an overflow of its stack - the game's
// coroutine's on the game's thread - reported too; off: nothing)
void crash_report_thread();

}  // namespace rac3::host
