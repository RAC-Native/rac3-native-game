// Testing (RAC3_SAMPLE_PROF=<file>): a sampling profiler of the process (SIGPROF every millisecond of CPU time, the
// program counter counted), written at exit as `<count> <offset in the executable>` lines, for
// tools: `addr2line -f -C -e build/rac3-native` turns the offsets into functions. Invented (decision 3).
#ifndef RAC3_DEVTOOLS_SAMPLE_PROF_H
#define RAC3_DEVTOOLS_SAMPLE_PROF_H

namespace rac3::devtools {

void sample_prof_start();  // (does nothing without RAC3_SAMPLE_PROF)
void sample_prof_stop();   // writes the file

}  // namespace rac3::devtools

#endif
