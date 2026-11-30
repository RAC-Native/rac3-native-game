// Testing (RAC3_SAMPLE_PROF=<file>): a sampling profiler of the process (SIGPROF every millisecond of CPU time, the
// program counter counted), written at exit as `<count> <offset in the executable>` lines, for
// tools: `addr2line -f -C -e build/rac3-native` turns the offsets into functions. Invented (decision 3).
// RAC3_SAMPLE_STACKS=<thread name>: that thread's call stacks too (<file>.stacks); a sample taken inside the C library's context
// switch (the game's coroutine) keeps its pc only (M32: the unwinder would read the other stack's words as frames).
// RAC3_SAMPLE_US=<n>: a sample every n microseconds of CPU time (1000). RAC3_SAMPLE_GUARD=0 (testing): those stacks walked too.
#ifndef RAC3_DEVTOOLS_SAMPLE_PROF_H
#define RAC3_DEVTOOLS_SAMPLE_PROF_H

namespace rac3::devtools {

void sample_prof_start();  // (does nothing without RAC3_SAMPLE_PROF)
void sample_prof_stop();   // writes the file

}  // namespace rac3::devtools

#endif
