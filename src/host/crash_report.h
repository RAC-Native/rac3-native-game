// The crash reports (the engine's rac::crash, its docs/crash-reports.md): a crash writes a report in the player's data folder and
// shows a message that says where it is. (testing) RAC3_CRASH_REPORT=gdb also has gdb attach first and print every thread's stack
// to stderr (Linux; Yama's ptrace rule: the process names gdb its tracer). Host code.
#pragma once

namespace rac3::host {

// (at the start of main, before anything else) True: this process only showed a crashed one's message, main returns.
// `message`: false in a test's run, where nobody would close it.
bool crash_report_start(bool message);

}  // namespace rac3::host
