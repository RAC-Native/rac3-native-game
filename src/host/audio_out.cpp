// The host's audio output (see audio_out.h). From rac1-native-game's src/host/audio_out.cpp (its queue, its IOP
// thread), stereo only, without its profiler and real-time priority hooks.
//
// The queue between the producer (the IOP thread playing the mirror, or the game's thread without it) and the device:
// - a lock-free ring (one producer, one consumer: the device's callback takes no lock, so a game frame holding the
//   IOP's locks can never make it late);
// - a target fill (the latency): 3 game frames (50 ms) to start, raised by one (up to 8) when the queue ran dry while
//   the game was running, lowered by half a frame after 20 s without running dry (never under 2);
// - the rate: the device reads the queue at 1 +- 0.5 % of its rate (linear interpolation) to keep the fill at the
//   target (the drift between the host's frames and the device's clock, without dropping samples);
// - running dry: what is left played, the last sample ramped to 0 over 2.5 ms, then silence until the queue is back at
//   the target, faded in; too much queued (a burst far over the target, or an excess that lasts: a display faster
//   than 60 Hz runs the game faster than real time): the excess skipped.
#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#include <miniaudio.h>

#include <host/audio_out.h>

#include <runtime/iop/snd989_iop.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

namespace rac3::host {
namespace {
using Clock = std::chrono::steady_clock;
double now_ms() { return std::chrono::duration<double, std::milli>(Clock::now().time_since_epoch()).count(); }

constexpr int kFrame = 800;                   // a game frame's samples (1/60 s at 48 kHz)
constexpr uint64_t kCap = uint64_t{1} << 16;  // the ring: 65536 stereo frames (1.37 s)
constexpr int kRamp = 120;                    // 2.5 ms: the fades at an underrun / resume / skip
constexpr double kMaxSkew = 0.005;            // the rate control's limit (+- 0.5 %)
constexpr int kMinTarget = 2 * kFrame, kMaxTarget = 8 * kFrame, kStartTarget = 3 * kFrame;

ma_context g_context;
ma_device g_device;
bool g_started = false;

std::vector<int16_t> g_ring(kCap * 2);
std::atomic<uint64_t> g_w{0}, g_r{0};
std::atomic<double> g_last_push_ms{0.0};
std::atomic<uint64_t> g_underruns{0}, g_skips{0}, g_alone_frames{0};

// The device side's state (its thread only).
struct Reader {
    bool primed = false;
    double frac = 0.0;     // the read position's fraction past g_r
    double fill_avg = -1;  // the fill, smoothed
    int target = kStartTarget;
    int ramp_in = 0;
    int16_t last[2] = {};
    double last_dry_ms = 0;
} g_rd;

inline int16_t at(uint64_t i, int c) { return g_ring[(i & (kCap - 1)) * 2 + static_cast<uint64_t>(c)]; }

// orig: (none) the device's callback: the queue played
void pull(ma_device*, void* out, const void*, ma_uint32 frames_u) {
    int16_t* o = static_cast<int16_t*>(out);
    const int frames = static_cast<int>(frames_u);
    Reader& rd = g_rd;
    const double t = now_ms();
    const uint64_t w = g_w.load(std::memory_order_acquire);
    uint64_t r = g_r.load(std::memory_order_relaxed);
    int64_t fill = static_cast<int64_t>(w - r);
    if (rd.target - kFrame / 2 >= kMinTarget && t - rd.last_dry_ms > 20000.0) {
        rd.target -= kFrame / 2;
        rd.last_dry_ms = t;
    }
    if (!rd.primed) {
        if (fill < rd.target) {
            std::memset(o, 0, static_cast<size_t>(frames) * 4);
            return;
        }
        rd.primed = true;
        rd.frac = 0.0;
        rd.ramp_in = kRamp;
        r = w - static_cast<uint64_t>(rd.target);  // (only the target's worth kept: the latency stays the target's)
        fill = rd.target;
        rd.fill_avg = static_cast<double>(fill);
    }
    rd.fill_avg = rd.fill_avg * 0.95 + static_cast<double>(fill) * 0.05;
    if ((fill > rd.target + 6 * kFrame || rd.fill_avg > rd.target + 4 * kFrame) && fill > rd.target) {  // too much queued
        r += static_cast<uint64_t>(fill - rd.target);
        fill = rd.target;
        rd.fill_avg = static_cast<double>(fill);
        rd.ramp_in = kRamp;
        g_skips.fetch_add(1, std::memory_order_relaxed);
    }
    const double skew = std::clamp((rd.fill_avg - rd.target) / static_cast<double>(rd.target) * 0.01, -kMaxSkew, kMaxSkew);
    const double step = 1.0 + skew;
    double pos = rd.frac;
    int i = 0;
    for (; i < frames; ++i) {
        const uint64_t k = static_cast<uint64_t>(pos);
        if (static_cast<int64_t>(k + 1) >= fill) break;
        const double f = pos - static_cast<double>(k);
        for (int c = 0; c < 2; ++c) {
            double v = at(r + k, c) * (1.0 - f) + at(r + k + 1, c) * f;
            if (rd.ramp_in > 0) v *= static_cast<double>(kRamp - rd.ramp_in) / kRamp;
            const int16_t s = static_cast<int16_t>(std::clamp(std::lround(v), -32768L, 32767L));
            o[i * 2 + c] = s;
            rd.last[c] = s;
        }
        if (rd.ramp_in > 0) --rd.ramp_in;
        pos += step;
    }
    const uint64_t used = static_cast<uint64_t>(pos);
    rd.frac = pos - static_cast<double>(used);
    g_r.store(r + std::min<uint64_t>(used, static_cast<uint64_t>(std::max<int64_t>(fill, 0))), std::memory_order_release);
    if (i < frames) {  // ran dry: the last sample ramped to 0, then silence
        for (int j = 0; i + j < frames; ++j) {
            const double a = j < kRamp ? 1.0 - static_cast<double>(j + 1) / kRamp : 0.0;
            for (int c = 0; c < 2; ++c) o[(i + j) * 2 + c] = static_cast<int16_t>(rd.last[c] * a);
        }
        rd.last[0] = rd.last[1] = 0;
        rd.primed = false;
        if (t - g_last_push_ms.load(std::memory_order_relaxed) < 250.0) {  // (the game running: the host's jitter, not a pause)
            g_underruns.fetch_add(1, std::memory_order_relaxed);
            rd.target = std::min(kMaxTarget, rd.target + kFrame);
            rd.last_dry_ms = t;
        }
    }
}

// orig: (none) the queue's producer: the IOP thread (the mirror), or the game's thread
void ring_push(const int16_t* pcm, int frames) {
    g_last_push_ms.store(now_ms(), std::memory_order_relaxed);
    const uint64_t w = g_w.load(std::memory_order_relaxed), r = g_r.load(std::memory_order_acquire);
    const uint64_t n = std::min<uint64_t>(static_cast<uint64_t>(frames), kCap - (w - r));
    for (uint64_t i = 0; i < n; ++i) {
        const uint64_t k = ((w + i) & (kCap - 1)) * 2;
        g_ring[k] = pcm[i * 2];
        g_ring[k + 1] = pcm[i * 2 + 1];
    }
    g_w.store(w + n, std::memory_order_release);
}

// ---- the WAV file (RAC3_AUDIO_WAV): the game's IOP's mix, each vsync's 800 frames ----
std::FILE* g_wav = nullptr;
uint64_t g_wav_frames = 0;

void put32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(v >> (8 * i));
}
// orig: (none) the 44-byte header of a PCM WAV, 48 kHz stereo s16, of `frames` frames
void wav_header(std::FILE* f, uint64_t frames) {
    uint8_t h[44] = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 2, 0};
    const uint32_t data = static_cast<uint32_t>(std::min<uint64_t>(frames * 4, 0xffffffffu - 36));
    put32(h + 4, 36 + data);
    put32(h + 24, 48000);
    put32(h + 28, 48000 * 4);
    h[32] = 4;
    h[34] = 16;
    std::memcpy(h + 36, "data", 4);
    put32(h + 40, data);
    std::fseek(f, 0, SEEK_SET);
    std::fwrite(h, 1, sizeof h, f);
    std::fseek(f, 0, SEEK_END);
}

bool g_push_from_game = false;  // (no mirror: the game's thread queues the game's IOP's output)

// orig: (none) the sink of each vsync's mix (snd989_set_sink), on the game's thread
void vsync_sink(const int16_t* pcm, int frames) {
    if (g_wav != nullptr) {
        std::fwrite(pcm, 4, static_cast<size_t>(frames), g_wav);
        g_wav_frames += static_cast<uint64_t>(frames);
        if (g_wav_frames % (48000 * 2) < static_cast<uint64_t>(frames)) wav_header(g_wav, g_wav_frames);  // (every 2 s: a run cut short leaves a valid file)
    }
    if (g_push_from_game) ring_push(pcm, frames);
}

// ---- the IOP thread: the mirror's frames queued as the game's vsyncs come, alone when they do not ----
std::thread g_iop;
std::atomic<bool> g_iop_run{false};
std::atomic<double> g_step_t0_ms{0.0};  // the game frame the game's thread is in: its start (0 between frames)
std::atomic<bool> g_held{false};        // the host holds the game: no frames alone
constexpr double kAloneGapMs = 20.0, kAloneMaxGapMs = 100.0;

// orig: (none) decision 13: the IOP's own processor
void iop_loop() {
    int16_t buf[kFrame * 2];
    // (testing) RAC3_IOP_VERIFY: the mirror never alone, so that each of its vsyncs can be compared with the game's IOP's
    const bool verify = std::getenv("RAC3_IOP_VERIFY") != nullptr;
    double last_vsync = 0.0, gap_max = 0.0;
    int run = 0;
    while (g_iop_run.load(std::memory_order_relaxed)) {
        bool did = false;
        while (snd989_mirror_next(buf)) {
            ring_push(buf, kFrame);
            const double t = now_ms();
            if (run == 0 && last_vsync != 0.0) gap_max = std::max(std::min(t - last_vsync, kAloneMaxGapMs), gap_max * 0.995);
            last_vsync = t;
            did = true;
        }
        if (did) {
            if (run != 0) {
                static int logged = 0;
                if (logged++ < 20) std::fprintf(stderr, "[audio] the game's thread stalled: %d frames (%.0f ms) played by the IOP alone\n", run, run * 1000.0 / 60.0);
                run = 0;
            }
            continue;
        }
        // the game's thread stalled: inside one frame for more than 20 ms since its last vsync, or no vsync for longer
        // than the host's usual gaps; then, with the queue low, the mirror plays a game frame's worth alone
        const double t = now_ms(), step_t0 = g_step_t0_ms.load(std::memory_order_relaxed);
        const int64_t fill = static_cast<int64_t>(g_w.load(std::memory_order_relaxed) - g_r.load(std::memory_order_acquire));
        const double gap_limit = std::clamp(gap_max * 1.25 + 4.0, kAloneGapMs, kAloneMaxGapMs);
        const bool stalled = (step_t0 != 0.0 && t - step_t0 > kAloneGapMs && t - last_vsync > kAloneGapMs) || t - last_vsync > gap_limit;
        const int alone_fill = std::max<int>(2 * kFrame, static_cast<int>(g_device.playback.internalPeriodSizeInFrames) + kFrame / 2);
        if (!verify && !g_held.load(std::memory_order_relaxed) && last_vsync != 0.0 && stalled && fill < alone_fill) {
            snd989_mirror_alone(buf);
            ring_push(buf, kFrame);
            g_alone_frames.fetch_add(1, std::memory_order_relaxed);
            ++run;
            continue;
        }
        snd989_mirror_wait(2.0);
    }
}

// orig: (none) the device: 48 kHz stereo s16, periods of 10 ms x 3 (M18, rac1's player variables: RAC3_AUDIO_PERIOD_MS, RAC3_AUDIO_PERIODS -
// raised when the sound crackles)
bool device_open(bool null_backend) {
    const ma_backend null[] = {ma_backend_null};
    if (ma_context_init(null_backend ? null : nullptr, null_backend ? 1 : 0, nullptr, &g_context) != MA_SUCCESS) return false;
    ma_device_config c = ma_device_config_init(ma_device_type_playback);
    c.playback.format = ma_format_s16;
    c.playback.channels = 2;
    c.sampleRate = 48000;
    c.dataCallback = pull;
    auto env_n = [](const char* n, int def, int lo, int hi) {
        const char* e = std::getenv(n);
        return static_cast<ma_uint32>(e != nullptr && std::atoi(e) > 0 ? std::clamp(std::atoi(e), lo, hi) : def);
    };
    c.periodSizeInMilliseconds = env_n("RAC3_AUDIO_PERIOD_MS", 10, 1, 200);
    c.periods = env_n("RAC3_AUDIO_PERIODS", 3, 2, 16);
    if (ma_device_init(&g_context, &c, &g_device) != MA_SUCCESS) {
        ma_context_uninit(&g_context);
        return false;
    }
    if (ma_device_start(&g_device) != MA_SUCCESS) {
        ma_device_uninit(&g_device);
        ma_context_uninit(&g_context);
        return false;
    }
    std::fprintf(stderr, "[audio] device: %s, %u Hz, period %u frames x %u\n", ma_get_backend_name(g_context.backend), g_device.sampleRate,
                 g_device.playback.internalPeriodSizeInFrames, g_device.playback.internalPeriods);
    return true;
}
}  // namespace

void audio_out_start(bool headless) {
    if (const char* f = std::getenv("RAC3_AUDIO_WAV"); f != nullptr && *f != 0) {
        g_wav = std::fopen(f, "wb");
        if (g_wav != nullptr) wav_header(g_wav, 0);
        else std::fprintf(stderr, "[audio] RAC3_AUDIO_WAV: cannot write %s\n", f);
    }
    snd989_set_sink(vsync_sink);
    // (testing) RAC3_AUDIO_DEVICE=null: miniaudio's null backend (a timer pulls the queue, nothing is heard), in a headless
    // run too: the mirror and the queue run as a player's would
    const char* dev = std::getenv("RAC3_AUDIO_DEVICE");
    const bool null_dev = dev != nullptr && std::strcmp(dev, "null") == 0;
    if ((headless && !null_dev) || std::getenv("RAC3_NO_AUDIO") != nullptr) return;
    if (!device_open(null_dev)) {
        std::fprintf(stderr, "rac3-native: no audio device: no sound\n");
        return;
    }
    g_rd.last_dry_ms = now_ms();
    g_started = true;
    const char* m = std::getenv("RAC3_IOP_MIRROR");
    if (m == nullptr || std::atoi(m) != 0) {
        snd989_mirror_enable();
        g_iop_run.store(true);
        g_iop = std::thread(iop_loop);
    } else {
        g_push_from_game = true;
    }
}

void audio_out_step(bool in_step) { g_step_t0_ms.store(in_step ? now_ms() : 0.0, std::memory_order_relaxed); }

void audio_out_hold(bool held) { g_held.store(held, std::memory_order_relaxed); }

void audio_out_stop() {
    if (g_iop_run.exchange(false)) {
        g_iop.join();
        snd989_mirror_report();
        snd989_mirror_disable();
    }
    g_push_from_game = false;
    if (g_started) {
        ma_device_uninit(&g_device);
        ma_context_uninit(&g_context);
        g_started = false;
        const uint64_t un = g_underruns.load(), sk = g_skips.load(), al = g_alone_frames.load();
        if (un != 0 || sk != 0 || al != 0)
            std::fprintf(stderr, "[audio] at exit: %llu underruns, %llu skips, %llu frames played by the IOP alone\n", static_cast<unsigned long long>(un),
                         static_cast<unsigned long long>(sk), static_cast<unsigned long long>(al));
    }
    snd989_set_sink(nullptr);
    if (g_wav != nullptr) {
        wav_header(g_wav, g_wav_frames);
        std::fclose(g_wav);
        g_wav = nullptr;
        std::fprintf(stderr, "[audio] RAC3_AUDIO_WAV: %.1f s written\n", static_cast<double>(g_wav_frames) / 48000.0);
    }
}

}  // namespace rac3::host
