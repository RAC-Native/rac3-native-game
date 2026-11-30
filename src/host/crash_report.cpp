// (M32, testing) The crash reporter: see crash_report.h. Host code; the handler uses only system calls and its own formatting.
#include "crash_report.h"

#if defined(__linux__)
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

#include <dlfcn.h>
#include <execinfo.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <ucontext.h>
#include <unistd.h>

extern char** environ;
#endif

namespace rac3::host {

#if defined(__linux__)
namespace {

bool g_on = false;             // (RAC3_CRASH_REPORT set)
bool g_gdb = false;            // (RAC3_CRASH_REPORT=gdb)
uintptr_t g_exe_base = 0;      // (the executable's load address: the frames' offsets for addr2line)
char g_pid[24] = {};           // (the process id, for gdb's -p, made at the install)
volatile sig_atomic_t g_in = 0;  // (a second thread's crash while the first reports: it waits for the end)
char g_alt[1u << 16];          // (the main thread's signal stack)

void put(const char* s) {
    size_t n = std::strlen(s);
    while (n > 0) {
        const ssize_t w = write(2, s, n);
        if (w <= 0) return;
        s += w;
        n -= static_cast<size_t>(w);
    }
}
void put_hex(uint64_t v) {
    char b[19];
    b[0] = '0';
    b[1] = 'x';
    for (int i = 0; i < 16; ++i) b[2 + i] = "0123456789abcdef"[(v >> (60 - 4 * i)) & 0xf];
    b[18] = 0;
    put(b);
}
void put_dec(int64_t v) {
    char b[24];
    int i = 23;
    b[i] = 0;
    const bool neg = v < 0;
    uint64_t u = neg ? static_cast<uint64_t>(-v) : static_cast<uint64_t>(v);
    do {
        b[--i] = static_cast<char>('0' + u % 10);
        u /= 10;
    } while (u != 0);
    if (neg) b[--i] = '-';
    put(b + i);
}
uint64_t parse_hex(const char*& p) {
    uint64_t v = 0;
    for (;; ++p) {
        const char c = *p;
        if (c >= '0' && c <= '9') v = v * 16 + static_cast<uint64_t>(c - '0');
        else if (c >= 'a' && c <= 'f') v = v * 16 + static_cast<uint64_t>(c - 'a' + 10);
        else return v;
    }
}

// (the lines of /proc/self/maps that hold one of the addresses)
void put_maps(const uint64_t* addrs, int n) {
    const int fd = open("/proc/self/maps", O_RDONLY);
    if (fd < 0) return;
    char line[512];
    size_t len = 0;
    char buf[4096];
    for (;;) {
        const ssize_t r = read(fd, buf, sizeof buf);
        if (r <= 0) break;
        for (ssize_t i = 0; i < r; ++i) {
            const char c = buf[i];
            if (c != '\n') {
                if (len + 1 < sizeof line) line[len++] = c;
                continue;
            }
            line[len] = 0;
            const char* p = line;
            const uint64_t lo = parse_hex(p);
            if (*p == '-') ++p;
            const uint64_t hi = parse_hex(p);
            for (int k = 0; k < n; ++k)
                if (addrs[k] >= lo && addrs[k] < hi) {
                    put("[crash] map ");
                    put(line);
                    put("\n");
                    break;
                }
            len = 0;
        }
    }
    close(fd);
}

void run_gdb() {
    int pfd[2];
    if (pipe(pfd) != 0) return;
    const pid_t c = _Fork();
    if (c < 0) return;
    if (c == 0) {
        close(pfd[1]);
        char b;
        if (read(pfd[0], &b, 1) != 1) _exit(126);
        dup2(2, 1);
        char* const argv[] = {const_cast<char*>("gdb"), const_cast<char*>("-nx"), const_cast<char*>("-batch"), const_cast<char*>("-iex"),
                              const_cast<char*>("set debuginfod enabled off"), const_cast<char*>("-p"), g_pid, const_cast<char*>("-ex"),
                              const_cast<char*>("info threads"), const_cast<char*>("-ex"), const_cast<char*>("thread apply all bt 48"), nullptr};
        execve("/usr/bin/gdb", argv, environ);
        _exit(127);
    }
    close(pfd[0]);
    prctl(PR_SET_PTRACER, static_cast<unsigned long>(c), 0, 0, 0);  // (Yama: this child may attach to us)
    put("[crash] gdb attaching (pid ");
    put_dec(c);
    put(")\n");
    if (write(pfd[1], "x", 1) != 1) {}
    close(pfd[1]);
    // (at most 180 s: then the child is killed)
    for (int i = 0; i < 1800; ++i) {
        int st = 0;
        if (waitpid(c, &st, WNOHANG) == c) {
            put("[crash] gdb done\n");
            return;
        }
        timespec ts{0, 100 * 1000 * 1000};
        nanosleep(&ts, nullptr);
    }
    kill(c, SIGKILL);
    waitpid(c, nullptr, 0);
    put("[crash] gdb timed out\n");
}

void on_crash(int sig, siginfo_t* si, void* ctx) {
    if (__atomic_exchange_n(&g_in, 1, __ATOMIC_SEQ_CST) != 0) {  // (another thread reports: let it finish, the default action ends us)
        for (;;) pause();
    }
    const auto* uc = static_cast<const ucontext_t*>(ctx);
    char name[16] = {};
    pthread_getname_np(pthread_self(), name, sizeof name);
    put("\n[crash] signal ");
    put_dec(sig);
    put(" code ");
    put_dec(si->si_code);
    put(" addr ");
    put_hex(reinterpret_cast<uint64_t>(si->si_addr));
    put(" thread '");
    put(name);
    put("' tid ");
    put_dec(static_cast<int64_t>(syscall(SYS_gettid)));
    put(" exe base ");
    put_hex(g_exe_base);
    put("\n");
    uint64_t rip = 0;
#if defined(__x86_64__)
    {
        const greg_t* g = uc->uc_mcontext.gregs;
        rip = static_cast<uint64_t>(g[REG_RIP]);
        static const struct {
            const char* n;
            int r;
        } regs[] = {{"rip", REG_RIP}, {"rsp", REG_RSP}, {"rbp", REG_RBP}, {"rax", REG_RAX}, {"rbx", REG_RBX}, {"rcx", REG_RCX}, {"rdx", REG_RDX},
                    {"rsi", REG_RSI}, {"rdi", REG_RDI}, {"r8", REG_R8},   {"r9", REG_R9},   {"r10", REG_R10}, {"r11", REG_R11}, {"r12", REG_R12},
                    {"r13", REG_R13}, {"r14", REG_R14}, {"r15", REG_R15}, {"efl", REG_EFL}, {"err", REG_ERR}, {"trapno", REG_TRAPNO}};
        for (size_t i = 0; i < sizeof regs / sizeof regs[0]; ++i) {
            put(i % 4 == 0 ? "[crash] " : "  ");
            put(regs[i].n);
            put(" ");
            put_hex(static_cast<uint64_t>(g[regs[i].r]));
            if (i % 4 == 3) put("\n");
        }
        put("\n[crash] rip - exe base ");
        put_hex(rip - g_exe_base);
        put("\n");
    }
#else
    (void)uc;
#endif
    {
        const uint64_t a[2] = {reinterpret_cast<uint64_t>(si->si_addr), rip};
        put_maps(a, 2);
    }
    if (g_gdb) run_gdb();  // (first: the unwinder below may fault again on a broken stack, which ends the process at once)
    put("[crash] stack:\n");
    void* frames[64];
    const int n = backtrace(frames, 64);
    backtrace_symbols_fd(frames, n, 2);
    put("[crash] the frames as offsets in the executable:");
    for (int i = 0; i < n; ++i) {
        const uint64_t f = reinterpret_cast<uint64_t>(frames[i]);
        put(" ");
        if (f >= g_exe_base && f - g_exe_base < (1ull << 32)) put_hex(f - g_exe_base);
        else put("-");
    }
    put("\n");
    put("[crash] end of the report\n");
    // (the default action: a fault comes back at the return, a sent signal is raised again)
    signal(sig, SIG_DFL);
    if (si->si_code <= 0 || sig == SIGABRT) raise(sig);
}

}  // namespace

void crash_report_install() {
    const char* e = std::getenv("RAC3_CRASH_REPORT");
    if (e == nullptr || *e == 0 || std::strcmp(e, "0") == 0) return;
    g_on = true;
    g_gdb = std::strcmp(e, "gdb") == 0;
    Dl_info info{};
    if (dladdr(reinterpret_cast<void*>(&crash_report_install), &info) != 0) g_exe_base = reinterpret_cast<uintptr_t>(info.dli_fbase);
    {
        char b[24];
        int i = 23;
        b[i] = 0;
        unsigned long v = static_cast<unsigned long>(getpid());
        do {
            b[--i] = static_cast<char>('0' + v % 10);
            v /= 10;
        } while (v != 0);
        std::memcpy(g_pid, b + i, static_cast<size_t>(24 - i));
    }
    void* warm[4];
    backtrace(warm, 4);  // (the unwinder's library loaded now, not in the handler)
    stack_t ss{};
    ss.ss_sp = g_alt;
    ss.ss_size = sizeof g_alt;
    sigaltstack(&ss, nullptr);  // (the main thread's overflow reported too; other threads report on their own stacks)
    struct sigaction sa {};
    sa.sa_sigaction = on_crash;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    for (int s : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT}) sigaction(s, &sa, nullptr);
    put("[crash] the crash reporter installed");
    put(g_gdb ? " (gdb on a crash)\n" : "\n");
}

void crash_report_thread() {
    if (!g_on) return;
    stack_t ss{};
    ss.ss_size = 1u << 16;
    ss.ss_sp = std::malloc(ss.ss_size);  // (the thread's to its end: never freed)
    if (ss.ss_sp != nullptr) sigaltstack(&ss, nullptr);
}

#else
void crash_report_install() {}
void crash_report_thread() {}
#endif

}  // namespace rac3::host
