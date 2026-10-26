// Testing (RAC3_SAMPLE_PROF=<file>): see sample_prof.h.
#include <_devtools/sample_prof.h>

#include <atomic>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>

#include <dlfcn.h>
#include <sys/time.h>
#include <ucontext.h>

namespace rac3::devtools {

namespace {

constexpr size_t kSlots = 1u << 20;
std::atomic<uint64_t> g_pcs[kSlots];  // (an open-addressed table of program counters, the count in another)
std::atomic<uint32_t> g_counts[kSlots];
const char* g_file = nullptr;

void on_prof(int, siginfo_t*, void* ctx) {
    const auto* uc = static_cast<const ucontext_t*>(ctx);
#if defined(__x86_64__)
    const uint64_t pc = static_cast<uint64_t>(uc->uc_mcontext.gregs[REG_RIP]);
#elif defined(__aarch64__)
    const uint64_t pc = static_cast<uint64_t>(uc->uc_mcontext.pc);
#else
    const uint64_t pc = 0;
#endif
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
    struct sigaction sa {};
    sa.sa_sigaction = on_prof;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigaction(SIGPROF, &sa, nullptr);
    itimerval tv{};
    tv.it_interval.tv_usec = 1000;
    tv.it_value.tv_usec = 1000;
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
    for (size_t i = 0; i < kSlots; ++i) {
        const uint64_t pc = g_pcs[i].load();
        if (pc == 0) continue;
        // (outside the executable: a library's address, absolute, marked)
        if (pc >= base && pc - base < (1ull << 32)) std::fprintf(f, "%u %llx\n", g_counts[i].load(), static_cast<unsigned long long>(pc - base));
        else std::fprintf(f, "%u lib:%llx\n", g_counts[i].load(), static_cast<unsigned long long>(pc));
    }
    std::fclose(f);
}

}  // namespace rac3::devtools
