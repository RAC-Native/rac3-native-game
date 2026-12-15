// Testing (RAC3_SAMPLE_PROF=<file>): see sample_prof.h.
#include <_devtools/sample_prof.h>

#if defined(__linux__)
#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>

#include <dlfcn.h>
#include <execinfo.h>
#include <link.h>
#include <pthread.h>
#include <sys/time.h>
#include <ucontext.h>

namespace rac3::devtools {

namespace {

constexpr size_t kSlots = 1u << 20;
std::atomic<uint64_t> g_pcs[kSlots];  // (an open-addressed table of program counters, the count in another)
std::atomic<uint32_t> g_counts[kSlots];
const char* g_file = nullptr;
std::atomic<uint64_t> g_threads{0};
std::atomic<uint64_t> g_by_thread[64];
char g_names[64][16];  // (the threads' names, at their first sample)

// (RAC3_SAMPLE_STACKS=<thread name>: that thread's samples' call stacks too, <file>.stacks, a line each: the offsets in the
// executable, the innermost first; for the inclusive times of tools. backtrace() unwinds by the unwind tables)
constexpr size_t kStackDepth = 40;
constexpr size_t kStackSlots = 1u << 17;
const char* g_stack_thread = nullptr;
void* (*g_stacks)[kStackDepth] = nullptr;
uint8_t* g_stack_n = nullptr;
std::atomic<size_t> g_stack_at{0};

// (M32) the C library's context switches (swapcontext, setcontext: the game's coroutine, src/platform): between the stack pointer's load
// and the return, the unwind tables describe the frame of the stack left while the stack pointer is the other one's - the unwinder
// would take a word of the other stack for a return address and read memory from it (signal 11 in the handler, twice in 2026-11).
// A sample there keeps its pc, not its stack.
struct PcRange {
    uintptr_t lo = 0, hi = 0;
};
PcRange g_switch[2];
std::atomic<uint64_t> g_stack_skipped{0};
PcRange fn_range(void* fn) {
    PcRange r;
    Dl_info di{};
    void* se = nullptr;
    const bool found = fn != nullptr && dladdr1(fn, &di, &se, RTLD_DL_SYMENT) != 0;
    const auto* sym = static_cast<const ElfW(Sym)*>(se);
    if (found && sym != nullptr && di.dli_saddr != nullptr && sym->st_size != 0) {
        r.lo = reinterpret_cast<uintptr_t>(di.dli_saddr);
        r.hi = r.lo + sym->st_size;
    }
    return r;
}
bool in_switch(uintptr_t pc) {
    for (const PcRange& r : g_switch)
        if (pc >= r.lo && pc < r.hi) return true;
    return false;
}

void on_prof(int, siginfo_t*, void* ctx) {
    const auto* uc = static_cast<const ucontext_t*>(ctx);
    thread_local int t_stacks = -1;  // (this thread's samples' stacks: 1 when its name is RAC3_SAMPLE_STACKS)
    if (g_stack_thread != nullptr) {
        if (t_stacks < 0) {
            char nm[16] = {};
            pthread_getname_np(pthread_self(), nm, sizeof nm);
            t_stacks = std::strcmp(nm, g_stack_thread) == 0 ? 1 : 0;
        }
        if (t_stacks == 1) {
            const size_t k = g_stack_at.fetch_add(1, std::memory_order_relaxed);
            if (k < kStackSlots) {
#if defined(__x86_64__)
                const uintptr_t at = static_cast<uintptr_t>(uc->uc_mcontext.gregs[REG_RIP]);
                int n = 1;
                if (in_switch(at)) g_stack_skipped.fetch_add(1, std::memory_order_relaxed);  // (the pc only: the stack's frames not walked)
                else n = backtrace(g_stacks[k], static_cast<int>(kStackDepth));
                g_stacks[k][0] = reinterpret_cast<void*>(at);  // (frame 0: the handler's; the sampled pc instead, below)
#else
                const int n = backtrace(g_stacks[k], static_cast<int>(kStackDepth));
#endif
                g_stack_n[k] = static_cast<uint8_t>(n);
            }
        }
    }
#if defined(__x86_64__)
    uint64_t pc = static_cast<uint64_t>(uc->uc_mcontext.gregs[REG_RIP]);
#elif defined(__aarch64__)
    uint64_t pc = static_cast<uint64_t>(uc->uc_mcontext.pc);
#else
    uint64_t pc = 0;
#endif
    // (the thread's number in the high byte: the samples by thread, stderr at the stop; a library's lines name it)
    thread_local uint64_t t_index = 0;
    if (t_index == 0) {
        t_index = g_threads.fetch_add(1, std::memory_order_relaxed) + 1;
        if (t_index < 64) pthread_getname_np(pthread_self(), g_names[t_index], sizeof g_names[t_index]);
    }
    if (t_index < 64) g_by_thread[t_index].fetch_add(1, std::memory_order_relaxed);
    pc |= (t_index & 0xff) << 56;
    size_t i = (pc * 0x9e3779b97f4a7c15ull) >> 44;
    for (size_t k = 0; k < 64; ++k, i = (i + 1) & (kSlots - 1)) {
        uint64_t cur = g_pcs[i].load(std::memory_order_relaxed);
        if (cur == 0 && g_pcs[i].compare_exchange_strong(cur, pc)) cur = pc;
        if (cur == pc) {
            g_counts[i].fetch_add(1, std::memory_order_relaxed);
            return;
        }
    }
}

}  // namespace

void sample_prof_start() {
    g_file = std::getenv("RAC3_SAMPLE_PROF");
    if (g_file == nullptr) return;
    g_stack_thread = std::getenv("RAC3_SAMPLE_STACKS");
    if (g_stack_thread != nullptr) {
        g_stacks = new void* [kStackSlots][kStackDepth];
        g_stack_n = new uint8_t[kStackSlots];
        void* warm[4];
        backtrace(warm, 4);  // (the unwinder's library loaded before the first signal)
        const char* guard = std::getenv("RAC3_SAMPLE_GUARD");  // (testing: =0 the stacks walked in the switches too, as before M32)
        if (guard == nullptr || std::strcmp(guard, "0") != 0) {
            g_switch[0] = fn_range(dlsym(RTLD_DEFAULT, "swapcontext"));
            g_switch[1] = fn_range(dlsym(RTLD_DEFAULT, "setcontext"));
            if (g_switch[0].lo == 0 || g_switch[1].lo == 0) std::fprintf(stderr, "[sample prof] the context switches' code not found: their samples' stacks walked\n");
        }
    }
    struct sigaction sa {};
    sa.sa_sigaction = on_prof;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigaction(SIGPROF, &sa, nullptr);
    // (M32, testing: RAC3_SAMPLE_US=<n> a sample every n microseconds of CPU time, 1000 by default)
    const long us = std::getenv("RAC3_SAMPLE_US") != nullptr ? std::clamp(std::atol(std::getenv("RAC3_SAMPLE_US")), 10L, 999999L) : 1000L;
    itimerval tv{};
    tv.it_interval.tv_usec = us;
    tv.it_value.tv_usec = us;
    setitimer(ITIMER_PROF, &tv, nullptr);
}

void sample_prof_stop() {
    if (g_file == nullptr) return;
    itimerval tv{};
    setitimer(ITIMER_PROF, &tv, nullptr);
    Dl_info info{};
    dladdr(reinterpret_cast<void*>(&sample_prof_start), &info);
    const auto base = reinterpret_cast<uint64_t>(info.dli_fbase);
    FILE* f = std::fopen(g_file, "w");
    if (f == nullptr) return;
    for (size_t t = 1; t < 64; ++t)
        if (g_by_thread[t].load() != 0)
            std::fprintf(stderr, "[sample prof] thread %zu (%s): %llu samples\n", t, g_names[t], static_cast<unsigned long long>(g_by_thread[t].load()));
    // (each named thread's samples in a file of its own too: <file>.<name>, the same lines)
    FILE* per[64] = {};
    for (size_t t = 1; t < 64; ++t)
        if (g_by_thread[t].load() != 0 && g_names[t][0] != 0) per[t] = std::fopen((std::string(g_file) + "." + g_names[t]).c_str(), "w");
    for (size_t i = 0; i < kSlots; ++i) {
        const uint64_t key = g_pcs[i].load();
        if (key == 0) continue;
        const uint64_t pc = key & ((1ull << 56) - 1), thread = key >> 56;
        char line[512];
        // (outside the executable: a library's address, absolute, marked)
        if (pc >= base && pc - base < (1ull << 32)) std::snprintf(line, sizeof line, "%u %llx\n", g_counts[i].load(), static_cast<unsigned long long>(pc - base));
        else {  // (the library and its symbol when dladdr knows them: lib:<file>:<symbol>)
            Dl_info li{};
            if (dladdr(reinterpret_cast<void*>(pc), &li) != 0 && li.dli_fname != nullptr) {
                const char* name = std::strrchr(li.dli_fname, '/');
                if (li.dli_sname != nullptr)
                    std::snprintf(line, sizeof line, "%u lib:t%llu:%s:%s+%llx\n", g_counts[i].load(), static_cast<unsigned long long>(thread), name != nullptr ? name + 1 : li.dli_fname, li.dli_sname,
                                 static_cast<unsigned long long>(pc - reinterpret_cast<uint64_t>(li.dli_saddr)));
                else std::snprintf(line, sizeof line, "%u lib:t%llu:%s:+%llx\n", g_counts[i].load(), static_cast<unsigned long long>(thread), name != nullptr ? name + 1 : li.dli_fname, static_cast<unsigned long long>(pc - reinterpret_cast<uint64_t>(li.dli_fbase)));
            } else {
                std::snprintf(line, sizeof line, "%u lib:%llx\n", g_counts[i].load(), static_cast<unsigned long long>(pc));
            }
        }
        std::fputs(line, f);
        if (thread < 64 && per[thread] != nullptr) std::fputs(line, per[thread]);
    }
    for (FILE* p : per)
        if (p != nullptr) std::fclose(p);
    std::fclose(f);
    if (g_stack_skipped.load() != 0)
        std::fprintf(stderr, "[sample prof] %llu samples in a context switch: their pc kept, not their stack\n", static_cast<unsigned long long>(g_stack_skipped.load()));
    if (g_stack_thread != nullptr) {  // (the stacks: the signal handler's own frames dropped, the sampled pc first)
        if (FILE* sf = std::fopen((std::string(g_file) + ".stacks").c_str(), "w")) {
            const size_t n = std::min(g_stack_at.load(), kStackSlots);
            for (size_t k = 0; k < n; ++k) {
                const int d = g_stack_n[k];
                // frames: [0] = the pc, [1] = the handler's caller (the kernel's trampoline), the interrupted frame's callers after
                int first = 1;
                while (first < d && (reinterpret_cast<uint64_t>(g_stacks[k][first]) - base) >= (1ull << 32)) ++first;  // (libc's restorer)
                std::fprintf(sf, "%llx", static_cast<unsigned long long>(reinterpret_cast<uint64_t>(g_stacks[k][0]) - base));
                for (int j = first; j < d; ++j) std::fprintf(sf, " %llx", static_cast<unsigned long long>(reinterpret_cast<uint64_t>(g_stacks[k][j]) - base));
                std::fputc('\n', sf);
            }
            std::fclose(sf);
        }
    }
}

}  // namespace rac3::devtools

#else  // (SIGPROF, the ELF's symbols: Linux only)

#include <cstdio>
#include <cstdlib>

namespace rac3::devtools {
void sample_prof_start() {
    if (std::getenv("RAC3_SAMPLE_PROF") != nullptr) std::fprintf(stderr, "[sample prof] RAC3_SAMPLE_PROF: Linux only\n");
}
void sample_prof_stop() {}
}  // namespace rac3::devtools

#endif
