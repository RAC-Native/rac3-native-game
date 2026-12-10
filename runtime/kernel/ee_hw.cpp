#include <runtime/kernel/ee_hw.h>
#include <runtime/kernel/ee_hw_observe.h>

#include <runtime/kernel/ee_kernel.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/kernel/ee_read_watch.h>
#include <runtime/vu/vu0.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

#include <cstdio>
#include <cstring>
#include <unordered_map>

#include <pthread.h>
#include <platform/platform.h>

namespace rac3 {

SprDmaObserver g_spr_dma_observer = nullptr;
DmaKickObserver g_dma_kick_observer = nullptr;
void (*g_gs_priv_sync)() = nullptr;
Vif1StreamObserver g_vif1_stream_observer = nullptr;
DmaReadHook g_dma_read_hook = nullptr;
const uint8_t* const* g_dma_page_table = nullptr;
DmaPageFill g_dma_page_fill = nullptr;
const uint8_t* g_dma_spr_view = nullptr;
uint32_t hw_dma_view_read32(uint32_t addr) {
    const uint32_t a = addr & 0x01fffffcu;
    if (g_dma_page_table != nullptr)
        if (const uint8_t* p = g_dma_page_table[a / 4096u]) {
            uint32_t w;
            std::memcpy(&w, p + (a & 4095u), 4);
            return w;
        }
    return ee_read<uint32_t>(a);
}
namespace {
// (M31) a copy whose size the compiler cannot bound (the C library's memcpy, not an inline rep movs: the walk's pieces are small)
[[gnu::noinline]] void copy_out(uint8_t* to, const uint8_t* from, size_t n) { std::memcpy(to, from, n); }
}  // namespace
uint64_t g_dma_sink_transfers = 0;
uint64_t g_dma_sink_hash = 0xcbf29ce484222325ull;
bool g_dma_sink_hash_on = false;
namespace {
void sink_note(int ch, const uint8_t* p, size_t n) {
    ++g_dma_sink_transfers;
    if (!g_dma_sink_hash_on) return;
    uint64_t h = (g_dma_sink_hash ^ static_cast<uint64_t>(ch)) * 0x100000001b3ull;
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 0x100000001b3ull;
    g_dma_sink_hash = h;
}
}  // namespace

namespace {
std::unordered_map<uint32_t, uint32_t> g_regs;
std::unordered_map<uint32_t, uint64_t> g_gs_priv;

uint32_t base_of(int ch) { return ch == 0 ? 0x10008000u : ch == 1 ? 0x10009000u : 0x1000a000u; }

uint32_t reg(uint32_t a) {
    const auto it = g_regs.find(a);
    return it == g_regs.end() ? 0u : it->second;
}

DmaSink g_sink = nullptr;
uint32_t g_dma_pending = 0;  // (hw_dma_flush)
uint32_t g_dma_silent = 0;   // (hw_dma_silence: bit ch, that channel's next walk hands nothing on)
bool g_dma_quiet = false;    // (hw_dma_quiet)
GsReadback g_gs_readback = nullptr;
bool g_gs_finish = false;  // GS CSR's FINISH (hw_gs_finish)

// a source-chain or normal transfer on channel `ch` (0 VIF0, 1 VIF1, 2 GIF), the DMAC's walk of the tags
bool g_keep_sources = false;          // (testing: hw_dma_sources)
std::vector<DmaSource> g_sources;

// (M43, testing: RAC3_WALK_STATS=1) the walks' copies counted: the bytes, those read from memory's own pages and from the widened view's
// images (M31's page table), the streams' storage made again (and the bytes moved); at exit
bool walk_stats_on() {
    static const bool on = std::getenv("RAC3_WALK_STATS") != nullptr;
    return on;
}
std::atomic<uint64_t> g_ws_copy_ns{0};
std::atomic<uint64_t> g_ws_walks{0}, g_ws_bytes{0}, g_ws_tab_live{0}, g_ws_tab_img{0}, g_ws_spr{0}, g_ws_words{0}, g_ws_grows{0}, g_ws_grow_bytes{0};
struct WalkStatsReport {
    ~WalkStatsReport() {
        if (walk_stats_on())
            std::fprintf(stderr, "[ee_hw] (M43) walks %llu: %llu MB copied (by the page table: %llu MB memory's pages, %llu MB images; %llu MB the scratchpad; %llu MB a word at a time); the streams' storage made again %llu times (%llu MB moved)\n",
                         (unsigned long long)g_ws_walks.load(), (unsigned long long)(g_ws_bytes.load() >> 20), (unsigned long long)(g_ws_tab_live.load() >> 20),
                         (unsigned long long)(g_ws_tab_img.load() >> 20), (unsigned long long)(g_ws_spr.load() >> 20), (unsigned long long)(g_ws_words.load() >> 20),
                         (unsigned long long)g_ws_grows.load(), (unsigned long long)(g_ws_grow_bytes.load() >> 20));
    }
} g_ws_report;

// (M24) a transfer's stream: bytes appended without zero-filling them first, the storage kept from one transfer to the next
// (std::vector's resize zero-fills before the copy over it: two passes over every byte a frame's chains carry)
// (M31) the storage a DmaStream from the walk's pool (ee_hw_observe.h): handed to the stream sink whole, or kept by an observer;
// the walk then takes another from the pool (a buffer whose last holder dropped it), whose capacity is kept
std::mutex g_pool_m;
std::vector<DmaStream*> g_pool;
constexpr size_t kPoolMax = 32;
DmaStreamRef pool_get() {
    DmaStream* d = nullptr;
    {
        const std::lock_guard<std::mutex> lk(g_pool_m);
        if (!g_pool.empty()) {
            d = g_pool.back();
            g_pool.pop_back();
        }
    }
    if (d == nullptr) d = new DmaStream;
    d->n = 0;
    return DmaStreamRef(d, [](DmaStream* x) {
        {
            const std::lock_guard<std::mutex> lk(g_pool_m);
            if (g_pool.size() < kPoolMax) {
                g_pool.push_back(x);
                return;
            }
        }
        delete x;
    });
}
struct StreamBuf {
    DmaStreamRef s;
    uint8_t* data() { return s->p.get(); }
    size_t size() const { return s->n; }
    bool empty() const { return s->n == 0; }
    void clear() {
        if (!s || s.use_count() > 1) s = pool_get();  // (held elsewhere: not written again)
        s->n = 0;
    }
    uint8_t* grow(size_t k) {  // (k bytes appended, not initialised: the caller writes them)
        DmaStream& d = *s;
        if (d.n + k > d.cap) {
            if (walk_stats_on()) g_ws_grows.fetch_add(1, std::memory_order_relaxed), g_ws_grow_bytes.fetch_add(d.n, std::memory_order_relaxed);
            const size_t c = std::max(d.n + k, d.cap * 2 + 4096);
            std::unique_ptr<uint8_t[]> q(new uint8_t[c]);
            if (d.n != 0) std::memcpy(q.get(), d.p.get(), d.n);
            d.p = std::move(q);
            d.cap = c;
        }
        d.n += k;
        return d.p.get() + d.n - k;
    }
};
StreamBuf g_stream_bufs[4];  // (one per nesting depth; a deeper one gets its own)
int g_stream_depth = 0;
DmaSink g_stream_plain = nullptr;      // (hw_set_dma_stream_sink)
DmaStreamSink g_stream_sink = nullptr;
const DmaStreamRef* g_stream_now = nullptr;  // (hw_dma_stream_now)
// (M31) RAC3_PERF_SINK_HANDOFF=0: the stream copied into the sink's queue, as before
bool handoff_on() {
    static const bool on = std::getenv("RAC3_PERF_SINK_HANDOFF") == nullptr || std::atoi(std::getenv("RAC3_PERF_SINK_HANDOFF")) != 0;
    return on;
}

// (M38) RAC3_PERF_WALK_COPY: a VIF1 / GIF walk's copies of the transferred bytes into its stream (main memory's, or the widened
// view's page images: M31) noted as the tags are walked and made at the walk's end, before the stream's observers and the sink have
// it, by the game's thread and a thread of its own (`rac3-dmacopy`) taking pieces in turn: the same bytes at the same places (the
// sources are not written while the walk runs: the game's thread is in it). =0: each copy made as its tag is met, as before (M38
// measured no gain then, its threads not placed yet); =1 on, the default since M43 (after M39's placement: the widened view's part sends
// 0.3-0.4 ms a frame shorter, docs/performance.md "M43"); =2: also every piece compared with its source after (a summary at exit). The
// game's thread's waits for the copy thread are timed (at exit).
struct WalkPend {
    size_t at;
    const uint8_t* src;
    uint32_t len;
};
// (perf W3) RAC3_PERF_WALK_MERGE: a noted piece that goes on where the last one ends - in the stream and in its source - made part of
// it (up to 64 KB), so the widened view's page-by-page walk notes a run of memory's own pages as one piece, not one a page: the same
// bytes at the same places. =0 off. The pieces made are counted in M38's summary at exit.
int walk_merge_mode() {
    static const int m = std::getenv("RAC3_PERF_WALK_MERGE") == nullptr ? 1 : std::atoi(std::getenv("RAC3_PERF_WALK_MERGE"));
    return m;
}
inline void walk_note(std::vector<WalkPend>& pend, size_t at, const uint8_t* src, uint32_t len, bool merge) {
    if (merge && !pend.empty()) {
        WalkPend& b = pend.back();
        if (b.at + b.len == at && b.src + b.len == src && b.len + len <= 0x10000u) {
            b.len += len;
            return;
        }
    }
    pend.emplace_back(at, src, len);  // (in place: a temporary aggregate cost a store-forwarding stall per piece)
}
int walk_copy_mode() {
    static const int m = std::getenv("RAC3_PERF_WALK_COPY") == nullptr ? 1 : std::atoi(std::getenv("RAC3_PERF_WALK_COPY"));
    return m;
}
struct CopyThread {
    std::mutex m;
    std::condition_variable cv;
    bool has = false, busy = false;
    uint8_t* dst = nullptr;
    const WalkPend* jobs = nullptr;
    size_t n = 0;
    std::atomic<size_t>* next = nullptr;
    CopyThread() {
        std::thread([this] {
            pthread_setname_np(pthread_self(), "rac3-dmacopy");
            platform::place_thread(platform::ThreadKind::Helper);  // (M39: its cores, RAC3_PERF_AFFINITY)
            for (;;) {
                {
                    std::unique_lock<std::mutex> lk(m);
                    cv.wait(lk, [&] { return has; });
                    has = false;
                }
                run(dst, jobs, n, *next);
                {
                    const std::lock_guard<std::mutex> lk(m);
                    busy = false;
                }
                cv.notify_all();
            }
        }).detach();
    }
    static void run(uint8_t* d, const WalkPend* j, size_t n, std::atomic<size_t>& next) {
        for (;;) {
            const size_t i0 = next.fetch_add(16, std::memory_order_relaxed);
            if (i0 >= n) return;
            for (size_t i = i0; i < std::min(n, i0 + 16); ++i) copy_out(d + j[i].at, j[i].src, j[i].len);
        }
    }
};
CopyThread& copy_thread() {
    static CopyThread* t = new CopyThread;  // (never destroyed: its thread waits for work until the process ends)
    return *t;
}
std::atomic<uint64_t> g_wc_pieces{0};
std::atomic<uint64_t> g_wc_walks{0}, g_wc_shared{0}, g_wc_bytes{0}, g_wc_checked{0}, g_wc_differ{0}, g_wc_wait_ns{0};
struct WalkCopyReport {
    ~WalkCopyReport() {
        if (g_wc_walks.load() != 0)
            std::fprintf(stderr, "[ee_hw] (M38) the walks' copies made at their end: %llu walks (%llu shared with the copy thread, the game's thread waited %.1f ms for it), %llu MB in %llu pieces; checked %llu pieces, %llu differ\n",
                         static_cast<unsigned long long>(g_wc_walks.load()), static_cast<unsigned long long>(g_wc_shared.load()),
                         static_cast<double>(g_wc_wait_ns.load()) / 1e6, static_cast<unsigned long long>(g_wc_bytes.load() >> 20),
                         static_cast<unsigned long long>(g_wc_pieces.load()),
                         static_cast<unsigned long long>(g_wc_checked.load()), static_cast<unsigned long long>(g_wc_differ.load()));
    }
} g_wc_report;
// the noted copies made (into `d`, the stream's storage now)
void walk_pend_run(uint8_t* d, std::vector<WalkPend>& jobs, size_t bytes, int mode) {
    if (jobs.empty()) return;
    g_wc_walks.fetch_add(1, std::memory_order_relaxed);
    g_wc_bytes.fetch_add(bytes, std::memory_order_relaxed);
    g_wc_pieces.fetch_add(jobs.size(), std::memory_order_relaxed);
    std::atomic<size_t> next{0};
    // (shared from 256 KB: 64 pieces then, as M38 had it, or 4 when the pieces are merged - up to 64 KB each, W3)
    if (bytes >= (256u << 10) && jobs.size() >= (walk_merge_mode() != 0 ? 4u : 64u)) {
        CopyThread& t = copy_thread();
        {
            const std::lock_guard<std::mutex> lk(t.m);
            t.dst = d;
            t.jobs = jobs.data();
            t.n = jobs.size();
            t.next = &next;
            t.has = true;
            t.busy = true;
        }
        t.cv.notify_all();
        CopyThread::run(d, jobs.data(), jobs.size(), next);
        const auto t0 = std::chrono::steady_clock::now();
        std::unique_lock<std::mutex> lk(t.m);
        t.cv.wait(lk, [&] { return !t.busy; });
        g_wc_wait_ns.fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count()),
                               std::memory_order_relaxed);
        g_wc_shared.fetch_add(1, std::memory_order_relaxed);
    } else {
        CopyThread::run(d, jobs.data(), jobs.size(), next);
    }
    if (mode == 2)
        for (const WalkPend& j : jobs) {
            g_wc_checked.fetch_add(1, std::memory_order_relaxed);
            if (std::memcmp(d + j.at, j.src, j.len) != 0 && g_wc_differ.fetch_add(1) < 10) std::fprintf(stderr, "[ee_hw] (M38) a walk's copy differs at %zu\n", j.at);
        }
    jobs.clear();
}
std::vector<WalkPend> g_walk_pend[8];  // (one per nesting depth)

void dma_chain(int ch, uint32_t base) {
    // a silent walk (hw_dma_silence): the DMAC's work as always, nothing handed to the sink or the observers
    const bool silent = (g_dma_silent >> ch & 1u) != 0;
    g_dma_silent &= ~(1u << ch);
    const DmaSink sink = silent ? nullptr : g_sink;
    uint32_t chcr = reg(base);
    const uint32_t mode = (chcr >> 2) & 3;
    const bool tte = (chcr & 0x40u) != 0, tie = (chcr & 0x80u) != 0;
    struct Depth {
        Depth() { ++g_stream_depth; }
        ~Depth() { --g_stream_depth; }
    } depth;
    if (walk_stats_on()) g_ws_walks.fetch_add(1, std::memory_order_relaxed);
    StreamBuf local;
    StreamBuf& stream = g_stream_depth <= 4 ? g_stream_bufs[g_stream_depth - 1] : local;  // the transfer's data, in order, for the sink
    stream.clear();
    const int wc = g_stream_depth <= 8 ? walk_copy_mode() : 0;  // (M38: the copies noted, made at the walk's end)
    std::vector<WalkPend>& pend = g_walk_pend[std::min(g_stream_depth, 8) - 1];
    pend.clear();
    size_t pend_bytes = 0;
    const bool merge = walk_merge_mode() != 0;
    uint8_t* const ram0 = ee_get_ram_base();
    // an address of the DMAC: bit 31 set, the scratchpad (its 16 KB), else main memory
    const DmaReadHook read_hook = g_dma_read_hook;
    const uint8_t* const* const page_table = g_dma_page_table;  // (M31: the bytes read in place of memory's)
    const DmaPageFill page_fill = g_dma_page_fill;
    const uint8_t* const spr_view = g_dma_spr_view;
    auto page_at = [page_table, page_fill](uint32_t pn) -> const uint8_t* {
        const uint8_t* p = page_table[pn];
        return p != nullptr ? p : page_fill(pn);
    };
    auto word_at = [read_hook, page_table, page_at, spr_view](uint32_t a) -> uint32_t {
        if ((a & 0x80000000u) != 0) {
            uint32_t w;
            std::memcpy(&w, (spr_view != nullptr ? spr_view : ee_get_scratchpad_base()) + (a & 0x3ffcu), 4);
            return w;
        }
        if (page_table != nullptr) {
            uint32_t w;
            std::memcpy(&w, page_at((a & 0x01fffffcu) / 4096u) + (a & 0xffcu), 4);
            return w;
        }
        if (read_hook != nullptr) read_hook(a & 0x01fffffcu, 4);
        return ee_read<uint32_t>(a & 0x01fffffcu);
    };
    auto tag_at = [&](uint32_t a) { return static_cast<uint64_t>(word_at(a)) | static_cast<uint64_t>(word_at(a + 4)) << 32; };
    auto copy = [&](uint32_t addr, uint32_t bytes) {
        if (sink == nullptr || ch == 0) return;
        const size_t at = stream.size();
        stream.grow(bytes);
        if (walk_stats_on()) {
            g_ws_bytes.fetch_add(bytes, std::memory_order_relaxed);
            if ((addr & 0x80000000u) != 0) g_ws_spr.fetch_add(bytes, std::memory_order_relaxed);
        }
        // (main memory without its wrap or the null page: its bytes at once, as word_at's words; M24: also while the journal is on -
        // a read saves nothing - but not while a read watch or the access map notes the reads, ee_read_watch.h)
        const uint32_t ram = addr & 0x01fffffcu;
        static const bool fast_journal = std::getenv("RAC3_PERF_DMA_COPY") == nullptr || std::atoi(std::getenv("RAC3_PERF_DMA_COPY")) != 0;
        if (read_hook != nullptr && page_table == nullptr && (addr & 0x80000000u) == 0 && bytes != 0) {  // (the range, wrapped at 32 MB as word_at reads it)
            if (static_cast<uint64_t>(ram) + bytes <= 0x02000000u) read_hook(ram, bytes);
            else read_hook(ram, 0x02000000u - ram), read_hook(0, bytes - (0x02000000u - ram));
        }
        if ((addr & 0x80000000u) == 0 && ram != 0 && (addr & 3u) == 0 && static_cast<uint64_t>(ram) + bytes <= 0x02000000u &&
            (!ee_journal_active() || (fast_journal && !ee_read_watch_any()))) {
            if (page_table == nullptr) {
                if (wc == 0) {
                    std::memcpy(stream.data() + at, ee_get_ram_base() + ram, bytes);
                    return;
                }
                for (uint32_t o = 0; o < bytes;) {  // (M38: noted, in pieces of at most 64 KB)
                    const uint32_t len = std::min<uint32_t>(0x10000u, bytes - o);
                    walk_note(pend, at + o, ram0 + ram + o, len, merge);
                    o += len;
                }
                pend_bytes += bytes;
                return;
            }
            // (M31) page by page: the table's bytes (memory's page itself where nothing replaces it)
            for (uint32_t o = 0; o < bytes;) {
                const uint32_t a = ram + o, pn = a / 4096u, in = a & 4095u, len = std::min<uint32_t>(4096u - in, bytes - o);
                if (walk_stats_on()) {
                    const uint8_t* src = page_at(pn);
                    (src == ee_get_ram_base() + static_cast<size_t>(pn) * 4096u ? g_ws_tab_live : g_ws_tab_img).fetch_add(len, std::memory_order_relaxed);
                    if (wc == 0) {
                        const auto t0 = std::chrono::steady_clock::now();
                        copy_out(stream.data() + at + o, src + in, len);
                        g_ws_copy_ns.fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count()), std::memory_order_relaxed);
                        o += len;
                        continue;
                    }
                }
                if (wc == 0) copy_out(stream.data() + at + o, page_at(pn) + in, len);
                else walk_note(pend, at + o, page_at(pn) + in, len, merge);
                o += len;
            }
            pend_bytes += bytes;
            return;
        }
        if (walk_stats_on()) g_ws_words.fetch_add(bytes, std::memory_order_relaxed);
        for (uint32_t k = 0; k < bytes; k += 4) {
            const uint32_t w = word_at((addr & 0x80000000u) | ((addr + k) & 0x7ffffffcu));
            std::memcpy(stream.data() + at + k, &w, 4);
        }
    };
    auto data = [&](uint32_t addr, uint32_t qwc) {
        if (qwc != 0) copy(addr & 0xfffffff0u, qwc * 16);
    };
    struct Flush {  // (the stream handed on as the transfer stops, whatever path it stops by)
        StreamBuf& s;
        int ch;
        DmaSink to;
        ~Flush() {
            if (to != nullptr && !s.empty()) {
                sink_note(ch, s.data(), s.size());
                if (g_stream_sink != nullptr && to == g_stream_plain && handoff_on()) {  // (M31: the buffer handed over)
                    DmaStreamRef out = std::move(s.s);
                    out->ch = ch;
                    s.s = pool_get();
                    g_stream_sink(std::move(out));
                } else {
                    to(ch, s.data(), s.size());
                }
            }
        }
    } flush{stream, ch, sink};
    struct PendDone {  // (M38: the noted copies made before the stream is handed on, whatever path the walk stops by)
        std::vector<WalkPend>& p;
        StreamBuf& s;
        size_t& bytes;
        int mode;
        ~PendDone() {
            if (!p.empty()) walk_pend_run(s.data(), p, bytes, mode);
        }
    } pend_done{pend, stream, pend_bytes, wc};
    if (mode == 0 && ch == 1 && (chcr & 1u) == 0) {  // normal, VIF1 to memory: the GS's local memory read (BUSDIR 1)
        const uint32_t madr = reg(base + 0x10) & 0x01fffff0u, qwc = reg(base + 0x20) & 0xffffu;
        if (g_gs_readback != nullptr && (hw_gs_priv(0x1040) & 1u) != 0 && qwc != 0)
            g_gs_readback(static_cast<uint8_t*>(ee_ram_ptr_write(madr, qwc * 16)), qwc * 16), sink_note(-1, ee_get_ram_base() + madr, qwc * 16);
        g_regs[base + 0x10] = reg(base + 0x10) + 16 * qwc;
        g_regs[base + 0x20] = 0;
        g_regs[base] = chcr & ~0x100u;
        return;
    }
    const bool keep = (g_keep_sources || g_vif1_stream_observer != nullptr) && ch == 1 && sink != nullptr;
    if (keep) g_sources.clear();
    if (mode == 0) {  // normal: QWC quadwords from MADR
        if (keep) g_sources.push_back({0, reg(base + 0x10)});
        if (ch == 0) {  // VIF0: its codes (the micro programs' MPG)
            std::vector<uint32_t> words((reg(base + 0x20) & 0xffffu) * 4);
            for (size_t k = 0; k < words.size(); ++k) words[k] = ee_read<uint32_t>(((reg(base + 0x10) & 0x7ffffff0u) + 4 * static_cast<uint32_t>(k)) & 0x01fffffcu);
            vu0::vif0_send(words);
        }
        data(reg(base + 0x10), reg(base + 0x20) & 0xffffu);
        g_regs[base + 0x10] = reg(base + 0x10) + 16 * (reg(base + 0x20) & 0xffffu);
        g_regs[base + 0x20] = 0;
        g_regs[base] = chcr & ~0x100u;
        return;
    }
    if (mode != 1) {
        std::fprintf(stderr, "[ee_hw] DMA ch%d mode %u not modelled\n", ch, mode);
        g_regs[base] = chcr & ~0x100u;
        return;
    }
    uint32_t tadr = reg(base + 0x30);
    static const bool seg_trace = std::getenv("RAC3_DMA_SEGS") != nullptr;  // testing: each VIF1 chain run, where it starts and stops
    struct SegLog {
        bool on;
        int ch;
        uint32_t start, chcr;
        uint32_t* tadr_end;
        uint64_t* last_tag;
        ~SegLog() {
            if (on && ch == 1)
                std::fprintf(stderr, "[seg] start %08x chcr %03x -> stop at %08x, last tag %016llx\n", start, chcr & 0x1ff, *tadr_end,
                             static_cast<unsigned long long>(*last_tag));
        }
    };
    uint64_t seg_last_tag = 0;
    SegLog seg_log{seg_trace, ch, tadr, chcr, &tadr, &seg_last_tag};
    uint32_t asr0 = reg(base + 0x40), asr1 = reg(base + 0x50);
    int asp = static_cast<int>((chcr >> 4) & 3);
    if (ch == 0) {  // VIF0: VU0's micro programs (the VIF codes MPG), the whole chain
        vu0::vif0_send_chain(tadr, tte);
    }
    uint32_t top = tadr;  // (testing: hw_dma_sources) the tag at the chain's own level
    uint32_t madr_end = reg(base + 0x10);  // (M24: MADR kept here while the tags are walked, not in the registers' map at each tag)
    for (int guard = 0; guard < 0x100000; ++guard) {
        const uint64_t tag = tag_at(tadr & 0xfffffff0u);
        if (keep) {
            if (asp == 0) top = tadr;
            g_sources.push_back({static_cast<uint32_t>(stream.size()), top});
        }
        seg_last_tag = tag;
        const uint32_t qwc = static_cast<uint32_t>(tag & 0xffff), id = static_cast<uint32_t>(tag >> 28) & 7;
        const bool irq = (tag >> 31) & 1;
        const uint32_t addr = static_cast<uint32_t>(tag >> 32) & 0xfffffff0u;
        if (tte && ch == 1) {  // the tag's quadword: its lower half as VIF NOPs, its upper half the VIF codes (the data stays aligned)
            std::memset(stream.grow(8), 0, 8);
            copy(tadr + 8, 8);
        }
        static const bool tag_trace = std::getenv("RAC3_DMA_TAGS") != nullptr;  // testing: each tag of the VIF1 / GIF chains
        if (tag_trace && ch != 0)
            std::fprintf(stderr, "[dma] ch%d stream %zu: tag @%08x %016llx\n", ch, stream.size(), tadr, static_cast<unsigned long long>(tag));
        chcr = (chcr & 0xffffu) | (static_cast<uint32_t>(tag) & 0xffff0000u);  // the TAG field: the tag's upper half
        bool end = false;
        uint32_t next = tadr + 16;
        switch (id) {
        case 0: data(addr, qwc); end = true; break;                                     // refe (TADR + 16)
        case 1: data(tadr + 16, qwc); next = tadr + 16 + qwc * 16; break;              // cnt
        case 2: data(tadr + 16, qwc); next = addr; break;                               // next
        case 3: case 4: data(addr, qwc); break;                                         // ref / refs
        case 5:                                                                          // call
            data(tadr + 16, qwc);
            if (asp == 0) asr0 = tadr + 16 + qwc * 16;
            else asr1 = tadr + 16 + qwc * 16;
            asp = std::min(asp + 1, 2);
            next = addr;
            break;
        case 6:                                                                          // ret
            data(tadr + 16, qwc);
            if (asp > 0) {
                --asp;
                next = asp == 1 ? asr1 : asr0;
            } else {
                end = true;
            }
            break;
        default: data(tadr + 16, qwc); end = true; break;                               // end
        }
        madr_end = (id == 0 || id == 3 || id == 4 ? addr : tadr + 16) + qwc * 16;  // MADR past the data (written at the end)
        tadr = next;
        if (end || (irq && tie)) break;
    }
    g_regs[base + 0x10] = madr_end;
    g_regs[base + 0x20] = 0;
    if (!pend.empty()) walk_pend_run(stream.data(), pend, pend_bytes, wc);  // (M38: before the stream's observers read it)
    // testing: RAC3_SKIP_SEG=<marker hex> drops the VIF1 runs that stop on a tag with that marker (bits 16-25: a pass)
    static const uint32_t skip_seg = std::getenv("RAC3_SKIP_SEG") ? static_cast<uint32_t>(std::strtoul(std::getenv("RAC3_SKIP_SEG"), nullptr, 16)) : 0;
    if (skip_seg != 0 && ch == 1 && ((static_cast<uint32_t>(seg_last_tag) >> 16) & 0x3ff) == skip_seg) stream.clear();
    // (the host's world renderer: the stream's pieces before the sink has them, ee_hw_observe.h)
    if (keep && g_vif1_stream_observer != nullptr && !stream.empty()) {
        const DmaStreamRef* was = g_stream_now;
        g_stream_now = &stream.s;
        g_vif1_stream_observer(stream.data(), stream.size(), g_sources.data(), g_sources.size());
        g_stream_now = was;
    }
    g_regs[base + 0x30] = tadr;
    g_regs[base + 0x40] = asr0;
    g_regs[base + 0x50] = asr1;
    chcr = (chcr & ~0x30u) | (static_cast<uint32_t>(asp) << 4);
    g_regs[base] = chcr & ~0x100u;
}

// (M53) RAC3_PERF_SPR_SPAN: 1 (default) a scratchpad transfer's quadwords moved as spans - the run of quadwords before the scratchpad's
// 16 KB wrap and the RAM's 32 MB one, one copy each (toSPR always; fromSPR when every byte of the span is ee_write's inline case: RAM 1 ..
// g_fast_last, no journal, no watch - else that span quadword by quadword through ee_ram_ptr_write as before); the same bytes to the
// same places. 0: quadword by quadword as before; 2 (testing): quadword by quadword, each span then compared with its source (a summary
// at exit)
int spr_span_mode() {
    static const int m = [] {
        const char* e = std::getenv("RAC3_PERF_SPR_SPAN");
        return e == nullptr ? 1 : std::atoi(e);
    }();
    return m;
}
uint64_t g_spr_span_n[4] = {0, 0, 0, 0};  // (spans copied whole; quadword by quadword; compared (=2); differing)
struct SprSpanReport {
    ~SprSpanReport() {
        if (g_spr_span_n[0] + g_spr_span_n[1] != 0)
            std::fprintf(stderr, "[perf] spr span (M53): %llu spans copied whole, %llu quadword by quadword; compared %llu, %llu differ\n",
                         static_cast<unsigned long long>(g_spr_span_n[0]), static_cast<unsigned long long>(g_spr_span_n[1]),
                         static_cast<unsigned long long>(g_spr_span_n[2]), static_cast<unsigned long long>(g_spr_span_n[3]));
    }
} g_spr_span_report;
void spr_span_move(int ch, uint8_t* spr, uint32_t madr, uint32_t sadr, uint32_t qwc) {
    uint8_t* const ram0 = ee_get_ram_base();
    const int mode = spr_span_mode();
    for (uint32_t q = 0; q < qwc;) {
        const uint32_t ram = ((madr + q * 16) & ~15u) & 0x01ffffffu;
        const uint32_t sa = (sadr + q * 16) & 0x3ff0u;
        // (the quadwords up to the scratchpad's wrap and the RAM's: the old loop's addresses run on by 16 there)
        const uint32_t k = std::min({qwc - q, (0x4000u - sa) / 16u, (0x02000000u - ram) / 16u});
        const uint32_t n = k * 16u;
        uint8_t* const sp = spr + sa;
        const bool fast_w = ch == 9 || (ram - 1u < ee_detail::g_fast_last && ram + n - 2u < ee_detail::g_fast_last);
        if (mode == 1 && fast_w) {
            if (ch == 9) std::memcpy(sp, ram0 + ram, n);
            else std::memcpy(ram0 + ram, sp, n);
            ++g_spr_span_n[0];
        } else {
            for (uint32_t i = 0; i < k; ++i) {
                if (ch == 9) std::memcpy(sp + 16 * i, ram0 + ram + 16 * i, 16);
                else std::memcpy(ee_ram_ptr_write(ram + 16 * i, 16), sp + 16 * i, 16);
            }
            ++g_spr_span_n[1];
            if (mode == 2 && fast_w) {
                ++g_spr_span_n[2];
                if (std::memcmp(sp, ram0 + ram, n) != 0) ++g_spr_span_n[3];
            }
        }
        q += k;
    }
}

// a scratchpad channel's transfer, whole at once (ch 9: RAM -> SPR, normal or source chain; ch 8: SPR -> RAM, normal)
void dma_spr(int ch) {
    const uint32_t base = ch == 8 ? 0x1000d000u : 0x1000d400u;
    const uint32_t chcr = reg(base), mode = (chcr >> 2) & 3;
    uint32_t sadr = reg(base + 0x80) & 0x3ff0u;
    uint8_t* spr = ee_get_scratchpad_base();
    // qwc quadwords between RAM at `madr` and the scratchpad at sadr (which wraps at 16 KB)
    auto move = [&](uint32_t madr, uint32_t qwc) {
        if (spr_span_mode() != 0) {  // (M53, RAC3_PERF_SPR_SPAN: the quadwords in spans, below)
            spr_span_move(ch, spr, madr, sadr, qwc);
            sadr = (sadr + qwc * 16) & 0x3ff0u;
            return;
        }
        for (uint32_t q = 0; q < qwc; ++q) {
            const uint32_t ram = ((madr + q * 16) & ~15u) & 0x01ffffffu;
            uint8_t* sp = spr + ((sadr + q * 16) & 0x3ff0u);
            if (ch == 9) std::memcpy(sp, ee_get_ram_base() + ram, 16);
            else std::memcpy(ee_ram_ptr_write(ram, 16), sp, 16);
        }
        sadr = (sadr + qwc * 16) & 0x3ff0u;
    };
    if (mode == 0) {
        move(reg(base + 0x10), reg(base + 0x20) & 0xffffu);
    } else if (mode == 1 && ch == 9) {  // source chain: the tags in RAM from TADR
        const bool tte = (chcr & 0x40u) != 0;
        uint32_t tadr = reg(base + 0x30);
        for (int guard = 0; guard < 0x100000; ++guard) {
            const uint64_t tag = ee_read<uint64_t>(tadr & 0x01fffff0u);
            const uint32_t qwc = static_cast<uint32_t>(tag & 0xffff), id = static_cast<uint32_t>(tag >> 28) & 7;
            const uint32_t addr = static_cast<uint32_t>(tag >> 32) & 0x7ffffff0u;
            if (tte) move(tadr, 1);  // (the tag's quadword itself)
            bool end = false;
            uint32_t next = tadr + 16;
            switch (id) {
            case 0: move(addr, qwc); end = true; break;                                // refe
            case 1: move(tadr + 16, qwc); next = tadr + 16 + qwc * 16; break;         // cnt
            case 2: move(tadr + 16, qwc); next = addr; break;                          // next
            case 3: case 4: move(addr, qwc); break;                                    // ref / refs
            default: move(tadr + 16, qwc); end = true; break;                          // end (call / ret: not met)
            }
            g_regs[base + 0x10] = (id == 0 || id == 3 || id == 4 ? addr : tadr + 16) + qwc * 16;
            tadr = next;
            if (end || (((tag >> 31) & 1) != 0 && (chcr & 0x80u) != 0)) break;
        }
        g_regs[base + 0x30] = tadr;
    } else {
        std::fprintf(stderr, "[ee_hw] SPR DMA ch%d mode %u not modelled\n", ch, mode);
        return;
    }
    g_regs[base + 0x80] = sadr;
    g_regs[base + 0x20] = 0;
}
}  // namespace

uint32_t hw_read32(uint32_t addr) {
    addr &= 0x1ffffffcu;
    if (g_dma_pending != 0 && ((addr >= 0x10008000u && addr < 0x1000b000u) || (addr >= 0x1000e000u && addr < 0x1000f000u)))
        hw_dma_flush();  // (the EE looks at the DMAC: the transfers it started are done by now)
    if ((addr >> 16) == 0x1200u) {
        if (addr == 0x12001000u && g_gs_priv_sync != nullptr) g_gs_priv_sync();  // (CSR)
        return addr == 0x12001000u && g_gs_finish ? 2u : 0u;  // (0, as in the interpreter; CSR's FINISH)
    }
    return reg(addr);
}

uint64_t hw_read64(uint32_t addr) {
    addr &= 0x1ffffff8u;
    if (g_dma_pending != 0 && ((addr >= 0x10008000u && addr < 0x1000b000u) || (addr >= 0x1000e000u && addr < 0x1000f000u))) hw_dma_flush();
    if ((addr >> 16) == 0x1200u) {
        if (addr == 0x12001000u && g_gs_priv_sync != nullptr) g_gs_priv_sync();  // (CSR)
        return addr == 0x12001000u && g_gs_finish ? 2u : 0u;
    }
    return static_cast<uint64_t>(reg(addr)) | (static_cast<uint64_t>(reg(addr + 4)) << 32);
}

void hw_write64(uint32_t addr, uint64_t value) {
    addr &= 0x1ffffff8u;
    if ((addr >> 16) == 0x1200u) {
        if (addr == 0x12001000u && g_gs_priv_sync != nullptr) g_gs_priv_sync();  // (CSR)
        if (addr == 0x12001000u && (value & 2u) != 0) g_gs_finish = false;  // (CSR: FINISH cleared)
        g_gs_priv[addr & 0xffffu] = value;
        return;
    }
    hw_write32(addr, static_cast<uint32_t>(value));
    hw_write32(addr + 4, static_cast<uint32_t>(value >> 32));
}

void hw_set_dma_sink(DmaSink sink) { g_sink = sink; }
void hw_set_dma_stream_sink(DmaSink plain, DmaStreamSink owned) {
    g_stream_plain = plain;
    g_stream_sink = owned;
}
const DmaStreamRef* hw_dma_stream_now() { return g_stream_now; }
DmaSink hw_dma_sink() { return g_sink; }

void hw_dma_sources_keep(bool on) { g_keep_sources = on; }

const std::vector<DmaSource>& hw_dma_sources() { return g_sources; }

void hw_set_gs_readback(GsReadback reader) { g_gs_readback = reader; }

void hw_gs_finish() { g_gs_finish = true; }

bool hw_write128(uint32_t addr, uint64_t lo, uint64_t hi) {
    const uint32_t a = addr & 0x1ffffff0u;
    if (a != 0x10004000u && a != 0x10005000u && a != 0x10006000u) return false;
    uint8_t q[16];
    std::memcpy(q, &lo, 8);
    std::memcpy(q + 8, &hi, 8);
    if (a == 0x10004000u) {  // VIF0's FIFO: its codes (MPG)
        std::vector<uint32_t> words(4);
        std::memcpy(words.data(), q, 16);
        vu0::vif0_send(words);
    } else if (g_sink != nullptr && !g_dma_quiet) {
        if (g_keep_sources) g_sources.clear();  // (testing: hw_dma_sources, none for a FIFO's quadword)
        sink_note(a == 0x10005000u ? 1 : 2, q, 16);
        g_sink(a == 0x10005000u ? 1 : 2, q, 16);
    }
    return true;
}

uint64_t hw_gs_priv(uint32_t offset) {
    const auto it = g_gs_priv.find(offset);
    return it == g_gs_priv.end() ? 0 : it->second;
}

void hw_dma_flush() {
    while (g_dma_pending != 0) {
        const int ch = __builtin_ctz(g_dma_pending);
        g_dma_pending &= ~(1u << ch);
        const uint32_t base = ch == 0 ? 0x10008000u : ch == 1 ? 0x10009000u : 0x1000a000u;
        if ((reg(base) & 0x100u) == 0) continue;
        dma_chain(ch, base);
        kernel_raise_dmac(ch);
    }
}

void hw_write32(uint32_t addr, uint32_t value) {
    addr &= 0x1ffffffcu;
    if ((addr >> 16) == 0x1200u) {
        if (addr == 0x12001000u && g_gs_priv_sync != nullptr) g_gs_priv_sync();  // (CSR)
        if (addr == 0x12001000u && (value & 2u) != 0) g_gs_finish = false;  // (CSR: FINISH cleared)
        g_gs_priv[addr & 0xffffu] = value;
        return;
    }
    if (g_dma_pending != 0 && addr >= 0x10008000u && addr < 0x1000b000u) {
        const int ch = static_cast<int>((addr - 0x10008000u) >> 12);
        if ((g_dma_pending >> ch & 1u) != 0) hw_dma_flush();  // (that channel's transfer done before the EE changes it)
    }
    g_regs[addr] = value;
    if ((addr == 0x1000d000u || addr == 0x1000d400u) && (value & 0x100u) != 0) {
        const uint32_t ob = addr == 0x1000d000u ? 0x1000d000u : 0x1000d400u;
        const uint32_t madr = reg(ob + 0x10), qwc = reg(ob + 0x20) & 0xffffu, sadr = reg(ob + 0x80) & 0x3ff0u;
        dma_spr(addr == 0x1000d000u ? 8 : 9);
        if (g_spr_dma_observer != nullptr && ((value >> 2) & 3u) == 0) g_spr_dma_observer(addr == 0x1000d000u ? 8 : 9, madr, qwc, sadr);
        g_regs[addr] = value & ~0x100u;  // STR cleared: the transfer is complete
        kernel_raise_dmac(addr == 0x1000d000u ? 8 : 9);
        return;
    }
    // VIF0 0x10008000, VIF1 0x10009000, GIF 0x1000a000: the transfer runs later (hw_dma_flush): on the PS2 the DMAC
    // walks the chain while the EE goes on, and the game writes the chain's later tags after starting it
    if ((value & 0x100u) != 0 && (addr == 0x10008000u || addr == 0x10009000u || addr == 0x1000a000u)) {
        const int ch = addr == 0x10008000u ? 0 : addr == 0x10009000u ? 1 : 2;
        g_dma_pending |= 1u << ch;
        if (g_dma_kick_observer != nullptr) g_dma_kick_observer(ch, reg(base_of(ch) + 0x30));
        return;
    }
    if ((value & 0x100u) != 0 && (addr == 0x1000b000u || addr == 0x1000b400u || addr == 0x1000c000u || addr == 0x1000c400u ||
                                  addr == 0x1000c800u)) {
        g_regs[addr] = value & ~0x100u;
        static const uint32_t base[] = {0x10008000u, 0x10009000u, 0x1000a000u, 0x1000b000u, 0x1000b400u, 0x1000c000u, 0x1000c400u, 0x1000c800u};
        for (int ch = 0; ch < 8; ++ch)
            if (base[ch] == addr) kernel_raise_dmac(ch);  // its end's interrupt, delivered when time passes
    }
}

void hw_reset() {
    g_dma_pending = 0;
    g_dma_silent = 0;
    g_dma_quiet = false;
    g_gs_finish = false;
    g_regs.clear();
    g_gs_priv.clear();
}

uint32_t hw_vsync_field_flip() {
    g_gs_priv[0x1000] ^= 0x2000u;
    return static_cast<uint32_t>(g_gs_priv[0x1000] >> 13) & 1;
}

HwState hw_state_save() { return HwState{g_regs, g_gs_priv, g_dma_pending}; }

void hw_state_restore(const HwState& s) {
    g_regs = s.regs;
    g_gs_priv = s.gs_priv;
    g_dma_pending = s.dma_pending;
}

uint32_t hw_dma_silent() { return g_dma_silent; }
void hw_dma_silent_set(uint32_t channels) { g_dma_silent = channels; }

void hw_dma_quiet(bool on) { g_dma_quiet = on; }

void hw_dma_silence(uint32_t channels) { g_dma_silent |= channels & g_dma_pending; }

uint32_t hw_dma_pending() { return g_dma_pending; }

uint32_t hw_dma_chcr(int ch) { return reg(base_of(ch)); }

uint64_t hw_walk_stat_bytes() { return g_ws_bytes.load(std::memory_order_relaxed); }
uint64_t hw_walk_stat_copy_ns() { return g_ws_copy_ns.load(std::memory_order_relaxed); }

void hw_dma_walk_copy(int ch, uint32_t tadr, uint32_t chcr) {
    if (ch < 0 || ch > 2) return;
    const uint32_t base = base_of(ch);
    const uint32_t keep_regs[] = {base, base + 0x10, base + 0x20, base + 0x30, base + 0x40, base + 0x50};
    uint32_t saved[6];
    bool had[6];
    for (int i = 0; i < 6; ++i) {
        const auto it = g_regs.find(keep_regs[i]);
        had[i] = it != g_regs.end();
        saved[i] = had[i] ? it->second : 0;
    }
    const uint32_t silent = g_dma_silent;
    g_dma_silent &= ~(1u << ch);
    if (chcr != 0) {
        g_regs[base] = chcr | 0x100u;
        g_regs[base + 0x30] = tadr;
        g_regs[base + 0x20] = 0;
    }
    dma_chain(ch, base);
    g_dma_silent = silent;
    for (int i = 0; i < 6; ++i) {
        if (had[i]) g_regs[keep_regs[i]] = saved[i];
        else g_regs.erase(keep_regs[i]);
    }
}

}  // namespace rac3
