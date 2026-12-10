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
// vectors' old contents dropped (W4: `saved` may be longer than its pages' bytes, the rest unspecified; its storage comes back as
// the next journal's: index it by the pages only). Memory stays as the journaled code left it; putting `saved` back is ee_journal_restore's work.
// Not with ee_journal_skip (false: the journal not ended, nothing handed over).
bool ee_journal_end_pages(std::vector<u32>& pages, std::vector<u8>& saved, std::vector<u8>& spr_saved);
// (host, M31) The next journal's pages among `pages` (page numbers, as ee_journal_end_pages hands them over) are noted but not saved:
// the caller has their bytes before it already (the widened view's game run: the widened run's journal saved them from the same
// memory). They come out of ee_journal_end_pages with bit 30 set and no bytes in `saved` (the others' bytes in order). Only with
// ee_journal_end_pages: ee_journal_restore and ee_journal_commit stop the program on such a journal. The list is read at the journal's
// begin and dropped at its end.
void ee_journal_known(const std::vector<u32>& pages);
using EeJournalSkipFn = void (*)(u32 page_addr, const u8* before, void* ctx);
void ee_journal_skip(u32 lo, u32 hi, bool undo, EeJournalSkipFn fn = nullptr, void* ctx = nullptr);

}  // namespace rac3

#endif
