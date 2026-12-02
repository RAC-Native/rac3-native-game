// See frame_pipe.h.
#include <host/frame_pipe.h>
#include <host/crash_report.h>

#include <platform/platform.h>
#include <profiler/host_profiler.h>
#include <runtime/ee/ps2_fpu.h>

#include <atomic>
#include <chrono>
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
std::chrono::steady_clock::time_point g_req_at;  // (M42: its ask's time)
// (M42) the Z read waiting (gl_call_z): its function, page, serial; served; read by the check (=2, held); its ask's time; the counts
const std::function<void(int)>* g_zreq = nullptr;
uint32_t g_zreq_zbp = 0;
uint64_t g_zreq_serial = 0;
bool g_zreq_done = false, g_zreq_held = false;
std::chrono::steady_clock::time_point g_zreq_at;
std::atomic<uint64_t> g_zreq_live{0};  // (the waiting one's serial, 0 none: read by the drawing at every primitive)
ZReadStats g_zst[2];  // (by kind: 0 a Z read, 1 the targets' sizes - kZReadSizes)
int zk() { return g_zreq_zbp == kZReadSizes ? 1 : 0; }
double ms_since(std::chrono::steady_clock::time_point t) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count(); }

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
        g_cv.wait(lk, [] { return !g_busy || (g_req != nullptr && !g_req_done) || (g_zreq != nullptr && !g_zreq_done); });
        if (g_zreq != nullptr && !g_zreq_done) {  // (M42: a Z read, at the frame's end as before)
            const std::function<void(int)>* fn = g_zreq;
            const auto t0 = std::chrono::steady_clock::now();
            g_zst[zk()].wait_ms += std::chrono::duration<double, std::milli>(t0 - g_zreq_at).count();
            lk.unlock();
            (*fn)(0);
            lk.lock();
            g_zst[zk()].serve_ms += ms_since(t0);
            g_zreq_done = true;
            g_zreq_live.store(0, std::memory_order_relaxed);
            g_cv.notify_all();
            continue;
        }
        if (g_req != nullptr && !g_req_done) {
            const std::function<void()>* fn = g_req;
            const auto t0 = std::chrono::steady_clock::now();
            g_zst[0].other_wait_ms += std::chrono::duration<double, std::milli>(t0 - g_req_at).count();
            lk.unlock();
            (*fn)();
            lk.lock();
            g_zst[0].other_serve_ms += ms_since(t0);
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
    g_req_at = std::chrono::steady_clock::now();
    ++g_zst[0].other;
    g_cv.notify_all();
    g_cv.wait(lk, [] { return g_req_done; });
    g_req = nullptr;
}

// orig: (none)
void gl_call_z(uint32_t zbp, const std::function<void(int)>& fn) {
    if (!g_on || std::this_thread::get_id() == g_gl_thread) {
        fn(0);
        return;
    }
    RAC3_PROF_ZONE(kGameDrawWait);
    std::unique_lock<std::mutex> lk(g_m);
    g_zreq = &fn;
    g_zreq_zbp = zbp;
    g_zreq_done = false;
    g_zreq_held = false;
    g_zreq_at = std::chrono::steady_clock::now();
    ++g_zst[zk()].asked;
    g_zreq_live.store(++g_zreq_serial, std::memory_order_release);
    g_cv.notify_all();
    g_cv.wait(lk, [] { return g_zreq_done; });
    g_zreq = nullptr;
    g_zreq_live.store(0, std::memory_order_relaxed);
}

// orig: (none)
uint64_t zread_live() { return g_zreq_live.load(std::memory_order_acquire); }

// orig: (none)
uint32_t zread_block() {
    const std::lock_guard<std::mutex> lk(g_m);
    return g_zreq_zbp;
}

// orig: (none)
void zread_serve_early(uint64_t serial, bool hold) {
    std::unique_lock<std::mutex> lk(g_m);
    if (g_zreq == nullptr || g_zreq_done || g_zreq_held || g_zreq_serial != serial) return;
    const std::function<void(int)>* fn = g_zreq;
    const auto t0 = std::chrono::steady_clock::now();
    const double waited = std::chrono::duration<double, std::milli>(t0 - g_zreq_at).count();
    lk.unlock();
    (*fn)(hold ? 2 : 1);
    lk.lock();
    if (hold) {
        g_zreq_held = true;
        ++g_zst[zk()].held;
        return;
    }
    ++g_zst[zk()].early;
    g_zst[zk()].early_wait_ms += waited;
    g_zst[zk()].wait_ms += waited;
    g_zst[zk()].serve_ms += ms_since(t0);
    g_zreq_done = true;
    g_zreq_live.store(0, std::memory_order_relaxed);
    g_cv.notify_all();
}

// orig: (none)
ZReadStats zread_stats(int kind) {
    const std::lock_guard<std::mutex> lk(g_m);
    return g_zst[kind != 0 ? 1 : 0];
}

}  // namespace rac3::host
