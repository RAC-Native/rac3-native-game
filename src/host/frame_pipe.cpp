// See frame_pipe.h.
#include <host/frame_pipe.h>
#include <host/crash_report.h>

#include <platform/platform.h>
#include <profiler/host_profiler.h>
#include <runtime/ee/ps2_fpu.h>

#include <condition_variable>
#include <exception>
#include <mutex>
#include <thread>

namespace rac3::host {

namespace {
std::thread g_thread;
std::thread::id g_gl_thread;
bool g_on = false;
std::mutex g_m;
std::condition_variable g_cv;
std::function<void()> g_job;         // the job posted, not yet taken
bool g_busy = false;                 // a job posted and not finished
bool g_quit = false;
std::exception_ptr g_error;          // the job's exception
const std::function<void()>* g_req = nullptr;  // the GL request waiting (gl_call)
bool g_req_done = false;

// orig: (none) the game's thread: jobs one at a time
void loop() {
    platform::set_thread_name("rac3-game");
    platform::place_thread(platform::ThreadKind::Game);  // (M39: its cores, RAC3_PERF_AFFINITY)
    crash_report_thread();  // (M32, testing: RAC3_CRASH_REPORT, the coroutine's overflow reported too)
    ps2fpu::enter_ee_rounding();  // (the ports' arithmetic; the coroutine created here carries it)
    for (;;) {
        std::function<void()> job;
        {
            std::unique_lock<std::mutex> lk(g_m);
            g_cv.wait(lk, [] { return g_quit || g_job; });
            if (!g_job) return;
            job = std::move(g_job);
            g_job = nullptr;
        }
        std::exception_ptr err;
        try {
            job();
        } catch (...) {
            err = std::current_exception();
        }
        {
            const std::lock_guard<std::mutex> lk(g_m);
            g_error = err;
            g_busy = false;
        }
        g_cv.notify_all();
    }
}
}  // namespace

// orig: (none)
void game_thread_start() {
    if (g_on) return;
    g_gl_thread = std::this_thread::get_id();
    g_on = true;
    g_thread = std::thread(loop);
}

// orig: (none)
bool game_thread_on() { return g_on; }

// orig: (none)
void game_thread_run(std::function<void()> job) {
    {
        const std::lock_guard<std::mutex> lk(g_m);
        g_job = std::move(job);
        g_busy = true;
    }
    g_cv.notify_all();
}

// orig: (none)
void game_thread_wait() {
    std::unique_lock<std::mutex> lk(g_m);
    for (;;) {
        g_cv.wait(lk, [] { return !g_busy || (g_req != nullptr && !g_req_done); });
        if (g_req != nullptr && !g_req_done) {
            const std::function<void()>* fn = g_req;
            lk.unlock();
            (*fn)();
            lk.lock();
            g_req_done = true;
            g_cv.notify_all();
            continue;
        }
        break;
    }
    if (g_error) {
        std::exception_ptr e = g_error;
        g_error = nullptr;
        lk.unlock();
        std::rethrow_exception(e);
    }
}

// orig: (none)
void game_thread_stop() {
    if (!g_on) return;
    {
        const std::lock_guard<std::mutex> lk(g_m);
        g_quit = true;
    }
    g_cv.notify_all();
    g_thread.join();
    g_on = false;
}

// orig: (none)
void gl_call(const std::function<void()>& fn) {
    if (!g_on || std::this_thread::get_id() == g_gl_thread) {
        fn();
        return;
    }
    RAC3_PROF_ZONE(kGameDrawWait);
    std::unique_lock<std::mutex> lk(g_m);
    g_req = &fn;
    g_req_done = false;
    g_cv.notify_all();
    g_cv.wait(lk, [] { return g_req_done; });
    g_req = nullptr;
}

}  // namespace rac3::host
