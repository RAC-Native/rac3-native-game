// The journal of EE memory (ee_memory.h ee_journal_begin) ended keeping its writes.
#ifndef RAC3_RUNTIME_KERNEL_EE_JOURNAL_H
#define RAC3_RUNTIME_KERNEL_EE_JOURNAL_H

#include <runtime/kernel/ee_memory.h>

#include <vector>

namespace rac3 {

// A run of EE bytes a journaled stretch of code changed: their address, the bytes before and after.
struct EeByteRun {
    u32 addr = 0;
    std::vector<u8> before, after;
};
// Ends the journal begun by ee_journal_begin keeping what was written: the runs of RAM bytes that changed since begin (and the
// scratchpad's, at 0x70000000 + offset) appended to `out`; returns the number of runs.
size_t ee_journal_commit(std::vector<EeByteRun>& out);
// (host, M15) For the next journal only (call before ee_journal_begin): the 4 KB pages wholly inside [lo, hi) left out of its runs.
// `undo` true: they are saved as any other and put back by ee_journal_commit; false: not saved, as written (the widened view's
// frame packet: src/render/view_widen.cpp).
// `fn` (when set) is handed each such page the journal touched, at its end (commit), with its bytes before (nullptr when not saved),
// memory then as the journaled code left it (before `undo` puts it back).
// (host, M24) Ends the journal keeping what was written, without its runs: the RAM pages it saved handed over (`pages` their
// numbers in the order saved, `saved` their bytes as they were at begin, 4 KB each; `spr_saved` the scratchpad as it was), the
// vectors' old contents dropped. Memory stays as the journaled code left it; putting `saved` back is ee_journal_restore's work.
// Not with ee_journal_skip (false: the journal not ended, nothing handed over).
bool ee_journal_end_pages(std::vector<u32>& pages, std::vector<u8>& saved, std::vector<u8>& spr_saved);
using EeJournalSkipFn = void (*)(u32 page_addr, const u8* before, void* ctx);
void ee_journal_skip(u32 lo, u32 hi, bool undo, EeJournalSkipFn fn = nullptr, void* ctx = nullptr);

}  // namespace rac3

#endif
