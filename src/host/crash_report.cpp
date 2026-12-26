// The crash reports, RAC3's side: see crash_report.h. Host code.
#include "crash_report.h"

#include <rac/crash/crash.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(__linux__) && !defined(__ANDROID__)
#include <csignal>
#include <ctime>

#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
#endif

namespace rac3::host {

#if defined(__linux__) && !defined(__ANDROID__)
namespace {

char g_pid[24] = {};  // (the process id, for gdb's -p, made at the start)

// (in a crashed process: system calls only)
void put(const char* s) {
    if (write(2, s, std::strlen(s)) < 0) {}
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
    put("[crash] gdb attaching\n");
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

}  // namespace
#endif

bool crash_report_start(bool message) {
    rac::crash::Options o;
    o.title = "Ratchet & Clank: Up Your Arsenal";
    o.version = RAC3_VERSION;
    o.report_url = "https://github.com/RAC-Native/rac3-native-game/issues";
    o.message = message;
#if defined(__linux__) && !defined(__ANDROID__)
    if (const char* e = std::getenv("RAC3_CRASH_REPORT"); e != nullptr && std::strcmp(e, "gdb") == 0) {
        std::snprintf(g_pid, sizeof g_pid, "%ld", static_cast<long>(getpid()));
        o.on_crash = run_gdb;
    }
#endif
    return rac::crash::start(o);
}

}  // namespace rac3::host
