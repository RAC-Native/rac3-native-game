// The host's audio output (see audio_out.h). From rac1-native-game's src/host/audio_out.cpp (its queue, its IOP
// thread), without its profiler and real-time priority hooks; (M20) its 5.1 / 7.1 output and its high-precision mix (the queue's
// samples floats on the s16 scale, g_ch of them a frame; the device in s16, or f32 for the high-precision mix).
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

#include <rac/audio/limiter.h>  // (A1: the high-precision mix's limiter, in the engine)

#include <runtime/iop/snd989_iop.h>
#include <platform/platform.h>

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
using ::rac::audio::AudioLimiter;
using Clock = std::chrono::steady_clock;
double now_ms() { return std::chrono::duration<double, std::milli>(Clock::now().time_since_epoch()).count(); }

constexpr int kFrame = 800;                   // a game frame's samples (1/60 s at 48 kHz)
constexpr uint64_t kCap = uint64_t{1} << 16;  // the ring: 65536 frames (1.37 s)
constexpr int kMaxCh = 8;
constexpr int kRamp = 120;                    // 2.5 ms: the fades at an underrun / resume / skip
constexpr double kMaxSkew = 0.005;            // the rate control's limit (+- 0.5 %)
constexpr int kMinTarget = 2 * kFrame, kMaxTarget = 8 * kFrame, kStartTarget = 3 * kFrame;

ma_context g_context;
bool g_context_open = false;  // (false while the sound server is gone: context_renew)
bool g_context_lost = false;  // (its server may be gone with the last device: its connection made again before the next one)
ma_device g_device;
bool g_started = false;  // (the sound runs: its context and its queue's producer; the device can be missing meanwhile)
bool g_open = false;     // (the device is open)
std::atomic<double> g_last_pull_ms{0.0};  // the device's last callback

// (M20) the ring's samples: floats on the s16 scale, g_ch a frame (the device's channels: 2, 6 or 8; changed only with the device
// and the IOP thread stopped, device_reopen): the original mix's whole numbers (played as the s16 they are), the high-precision
// mix's not (g_f32: the device opened in f32)
std::vector<float> g_ring(kCap * kMaxCh);
int g_ch = 2;
bool g_f32 = false;
int g_asked_ch = 2;  // the channels last asked for: g_ch is fewer when the device does not take them (audio_out_set compares these)
std::atomic<uint64_t> g_w{0}, g_r{0};
std::atomic<double> g_last_push_ms{0.0};
std::atomic<int> g_target_now{kStartTarget};  // (the reader's target, for the IOP thread)
std::atomic<uint64_t> g_underruns{0}, g_skips{0}, g_alone_frames{0};

// The device side's state (its thread only).
struct Reader {
    bool primed = false;
    double frac = 0.0;     // the read position's fraction past g_r
    double fill_avg = -1;  // the fill, smoothed
    int target = kStartTarget;
    int ramp_in = 0;
    double last[kMaxCh] = {};  // (the last sample played: an s16's value, or the high-precision mix's float)
    double last_dry_ms = 0;
} g_rd;

inline double at(uint64_t i, int c) { return g_ring[(i & (kCap - 1)) * static_cast<uint64_t>(g_ch) + static_cast<uint64_t>(c)]; }

// A device sample: s16 as the queue's value rounded and clamped (the original's exactly), or f32 (the high-precision mix, already
// limited: rac/audio/limiter.h) at full scale 32768
struct DeviceOut {
    void* p;
    void put(int i, double v) const {
        if (g_f32) static_cast<float*>(p)[i] = static_cast<float>(v * (1.0 / 32768.0));
        else static_cast<int16_t*>(p)[i] = static_cast<int16_t>(std::clamp(std::lround(v), -32768L, 32767L));
    }
};

// orig: (none) the device's callback: the queue played
void pull(ma_device*, void* out, const void*, ma_uint32 frames_u) {
    const DeviceOut o{out};
    const int frames = static_cast<int>(frames_u);
    Reader& rd = g_rd;
    const double t = now_ms();
    g_last_pull_ms.store(t, std::memory_order_relaxed);
    g_target_now.store(rd.target, std::memory_order_relaxed);
    const uint64_t w = g_w.load(std::memory_order_acquire);
    uint64_t r = g_r.load(std::memory_order_relaxed);
    int64_t fill = static_cast<int64_t>(w - r);
    if (rd.target - kFrame / 2 >= kMinTarget && t - rd.last_dry_ms > 20000.0) {
        rd.target -= kFrame / 2;
        rd.last_dry_ms = t;
    }
    if (!rd.primed) {
        if (fill < rd.target) {
            std::memset(out, 0, static_cast<size_t>(frames * g_ch) * (g_f32 ? 4 : 2));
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
        for (int c = 0; c < g_ch; ++c) {
            double v = at(r + k, c) * (1.0 - f) + at(r + k + 1, c) * f;
            if (rd.ramp_in > 0) v *= static_cast<double>(kRamp - rd.ramp_in) / kRamp;
            if (!g_f32) v = static_cast<double>(std::clamp(std::lround(v), -32768L, 32767L));  // (the original's s16, as before)
            o.put(i * g_ch + c, v);
            rd.last[c] = v;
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
            for (int c = 0; c < g_ch; ++c) o.put((i + j) * g_ch + c, g_f32 ? rd.last[c] * a : static_cast<double>(static_cast<int16_t>(rd.last[c] * a)));
        }
        for (double& l : rd.last) l = 0;
        rd.primed = false;
        if (t - g_last_push_ms.load(std::memory_order_relaxed) < 250.0) {  // (the game running: the host's jitter, not a pause)
            g_underruns.fetch_add(1, std::memory_order_relaxed);
            rd.target = std::min(kMaxTarget, rd.target + kFrame);
            rd.last_dry_ms = t;
        }
    }
}

// orig: (none) the queue's producer: the IOP thread (the mirror), or the game's thread; g_ch samples a frame, s16 (the original's
// mix) or float (the high-precision mix's)
template <class T>
void ring_push(const T* pcm, int frames) {
    g_last_push_ms.store(now_ms(), std::memory_order_relaxed);
    const uint64_t w = g_w.load(std::memory_order_relaxed), r = g_r.load(std::memory_order_acquire);
    const uint64_t n = std::min<uint64_t>(static_cast<uint64_t>(frames), kCap - (w - r));
    const uint64_t ch = static_cast<uint64_t>(g_ch);
    for (uint64_t i = 0; i < n; ++i) {
        const uint64_t k = ((w + i) & (kCap - 1)) * ch;
        for (uint64_t c = 0; c < ch; ++c) g_ring[k + c] = static_cast<float>(pcm[i * ch + c]);
    }
    g_w.store(w + n, std::memory_order_release);
}

// ---- the WAV file (RAC3_AUDIO_WAV): the game's IOP's mix, each vsync's 800 frames ----
// (M20) in the output chosen at the start: stereo s16 (Original, Stereo: as before), 6 / 8 channels s16 (5.1 / 7.1, the WAVE order),
// or 32-bit float (High Precision: stereo or the speakers, after the limiter as played, full scale 1.0)
std::FILE* g_wav = nullptr;
uint64_t g_wav_frames = 0;
int g_wav_ch = 2;
bool g_wav_f32 = false;
AudioLimiter g_game_limiter;  // (the high-precision mix's end on the game's thread: the WAV, the queue without the mirror)

void put32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(v >> (8 * i));
}
// orig: (none) the 44-byte header of a WAV, 48 kHz, g_wav_ch channels of s16 (PCM) or (M20) of f32 (IEEE float), of `frames` frames
void wav_header(std::FILE* f, uint64_t frames) {
    uint8_t h[44] = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 2, 0};
    const uint32_t bytes = static_cast<uint32_t>(g_wav_ch * (g_wav_f32 ? 4 : 2));
    const uint32_t data = static_cast<uint32_t>(std::min<uint64_t>(frames * bytes, 0xffffffffu - 36));
    h[20] = g_wav_f32 ? 3 : 1;
    h[22] = static_cast<uint8_t>(g_wav_ch);
    put32(h + 4, 36 + data);
    put32(h + 24, 48000);
    put32(h + 28, 48000 * bytes);
    h[32] = static_cast<uint8_t>(bytes);
    h[34] = g_wav_f32 ? 32 : 16;
    std::memcpy(h + 36, "data", 4);
    put32(h + 40, data);
    std::fseek(f, 0, SEEK_SET);
    std::fwrite(h, 1, sizeof h, f);
    std::fseek(f, 0, SEEK_END);
}

bool g_push_from_game = false;  // (no mirror: the game's thread queues the game's IOP's output)

// orig: (none) the sink of each vsync's mix (snd989_set_sink), on the game's thread: the WAV in its form, the queue in the device's
void vsync_sink(const Snd989Out& out, int frames) {
    static float lim[800 * kMaxCh];  // (the high-precision mix limited: one vsync's)
    const bool lim_wav = g_wav != nullptr && g_wav_f32, lim_dev = g_push_from_game && g_f32;
    const int lch = lim_wav ? g_wav_ch : g_ch;
    const float* fsrc = lch > 2 ? out.hp_multi : out.hp;
    const bool limited = (lim_wav || lim_dev) && fsrc != nullptr && (lch == 2 || out.channels == lch) && frames <= 800;
    if (limited) {
        std::memcpy(lim, fsrc, static_cast<size_t>(frames * lch) * sizeof(float));
        g_game_limiter.process(lim, frames, lch);
    }
    if (g_wav != nullptr) {
        if (g_wav_f32) {
            static float f[800 * kMaxCh];
            for (int i = 0; i < frames * g_wav_ch; ++i) f[i] = limited && lch == g_wav_ch ? lim[i] * (1.0f / 32768.0f) : 0.0f;
            std::fwrite(f, sizeof(float) * static_cast<size_t>(g_wav_ch), static_cast<size_t>(frames), g_wav);
        } else if (g_wav_ch > 2) {
            static const int16_t zero[800 * kMaxCh] = {};
            std::fwrite(out.multi != nullptr && out.channels == g_wav_ch ? out.multi : zero, 2 * static_cast<size_t>(g_wav_ch), static_cast<size_t>(frames), g_wav);
        } else {
            std::fwrite(out.pcm, 4, static_cast<size_t>(frames), g_wav);
        }
        g_wav_frames += static_cast<uint64_t>(frames);
        if (g_wav_frames % (48000 * 2) < static_cast<uint64_t>(frames)) wav_header(g_wav, g_wav_frames);  // (every 2 s: a run cut short leaves a valid file)
    }
    if (g_push_from_game) {
        if (g_f32) {
            if (limited && lch == g_ch) ring_push(lim, frames);  // (else the device just reopened with another layout: the next vsync's)
        } else if (g_ch > 2) {
            if (out.multi != nullptr && out.channels == g_ch) ring_push(out.multi, frames);
        } else {
            ring_push(out.pcm, frames);
        }
    }
}

// ---- the IOP thread: the mirror's frames queued as the game's vsyncs come, alone when they do not ----
std::thread g_iop;
std::atomic<bool> g_iop_run{false};
std::atomic<double> g_step_t0_ms{0.0};  // the game frame the game's thread is in: its start (0 between frames)
std::atomic<bool> g_held{false};        // the host holds the game: no frames alone
std::atomic<bool> g_slowed{false};      // Game Speed: every gap between the game's vsyncs filled (audio_out_set_slowed)
constexpr double kAloneGapMs = 20.0, kAloneMaxGapMs = 100.0;
AudioLimiter g_iop_limiter;  // (M20: the high-precision mix's end on the IOP thread)
bool g_mirror = false;       // (the mirror plays: the IOP thread runs while a device is open)

// orig: (none) decision 13: the IOP's own processor
void iop_loop() {
    platform::place_thread(platform::ThreadKind::Iop);  // (M39: its cores, RAC3_PERF_AFFINITY)
    int16_t buf[kFrame * 2];
    // (M20, rac1's) the output the device was opened for (device_reopen stops this thread to change it): the speakers' s16 (5.1 /
    // 7.1), or the high-precision mix (float, limited), what is queued
    static int16_t multi[kFrame * kMaxCh];
    static float fbuf[kFrame * 2], fmulti[kFrame * kMaxCh];
    const int ch = g_ch;
    const bool f32 = g_f32;
    int16_t* const mp = ch > 2 && !f32 ? multi : nullptr;
    int16_t* const queued = ch > 2 ? multi : buf;
    float* const fp = f32 ? fbuf : nullptr;
    float* const fmp = f32 && ch > 2 ? fmulti : nullptr;
    float* const fqueued = ch > 2 ? fmulti : fbuf;
    g_iop_limiter.reset(ch);
    // (testing) RAC3_MIRROR_RAW=<file>: what the mirror gave the device (stereo s16, 48 kHz, raw), alone frames included
    static std::FILE* raw = [] {
        const char* f = std::getenv("RAC3_MIRROR_RAW");
        return f != nullptr && *f != 0 ? std::fopen(f, "wb") : nullptr;
    }();
    auto push = [&] {
        if (raw != nullptr && ch == 2 && !f32) std::fwrite(buf, 4, kFrame, raw);
        if (f32) {
            g_iop_limiter.process(fqueued, kFrame, ch);
            ring_push(fqueued, kFrame);
        } else {
            ring_push(queued, kFrame);
        }
    };
    // (testing) RAC3_IOP_VERIFY: the mirror never alone, so that each of its vsyncs can be compared with the game's IOP's
    const bool verify = std::getenv("RAC3_IOP_VERIFY") != nullptr;
    double last_vsync = 0.0, gap_max = 0.0;
    double left_out_ms = 0.0;  // (Game Speed over x1.00) the game's last vsync that is not queued: no stall, though nothing comes for it
    uint64_t left_out = snd989_mirror_left_out();
    int run = 0;
    while (g_iop_run.load(std::memory_order_relaxed)) {
        bool did = false;
        while (snd989_mirror_next(buf, mp, ch, fp, fmp)) {
            push();
            const double t = now_ms();
            if (run == 0 && last_vsync != 0.0 && !g_slowed.load(std::memory_order_relaxed))  // (the host's own rhythm)
                gap_max = std::max(std::min(t - last_vsync, kAloneMaxGapMs), gap_max * 0.995);
            last_vsync = t;
            did = true;
        }
        if (did) {
            if (run != 0) {
                static int logged = 0;
                if (!g_slowed.load(std::memory_order_relaxed) && logged++ < 20)
                    std::fprintf(stderr, "[audio] the game's thread stalled: %d frames (%.0f ms) played by the IOP alone\n", run, run * 1000.0 / 60.0);
                run = 0;
            }
            continue;
        }
        // the game's thread stalled: inside one frame for more than 20 ms since its last vsync, or no vsync for longer
        // than the host's usual gaps; then, with the queue low, the mirror plays a game frame's worth alone
        const double t = now_ms(), step_t0 = g_step_t0_ms.load(std::memory_order_relaxed);
        const int64_t fill = static_cast<int64_t>(g_w.load(std::memory_order_relaxed) - g_r.load(std::memory_order_acquire));
        const double gap_limit = std::clamp(gap_max * 1.25 + 4.0, kAloneGapMs, kAloneMaxGapMs);
        if (const uint64_t n = snd989_mirror_left_out(); n != left_out) left_out = n, left_out_ms = t;
        const double seen = std::max(last_vsync, left_out_ms);
        const bool stalled = (step_t0 != 0.0 && t - step_t0 > kAloneGapMs && t - seen > kAloneGapMs) || t - seen > gap_limit;
        int alone_fill = std::max<int>(2 * kFrame, static_cast<int>(g_device.playback.internalPeriodSizeInFrames) + kFrame / 2);
        // slowed: not a stall but every gap filled, up to the queue's target
        const bool slowed = g_slowed.load(std::memory_order_relaxed);
        if (slowed) alone_fill = std::max(alone_fill, g_target_now.load(std::memory_order_relaxed));
        if (!verify && !g_held.load(std::memory_order_relaxed) && last_vsync != 0.0 && (stalled || slowed) && fill < alone_fill) {
            snd989_mirror_alone(buf, mp, ch, fp, fmp);
            push();
            g_alone_frames.fetch_add(1, std::memory_order_relaxed);
            ++run;
            continue;
        }
        snd989_mirror_wait(2.0);
    }
}

// orig: (none) the device: 48 kHz, (M20, rac1's) `channels` (2, 6: 5.1, 8: 7.1; its channel map the WAVE order; a device that does not
// take them opened in stereo, said), s16 or f32 (g_f32: the high-precision mix, the system's own format); periods of 10 ms x 3 (M18,
// rac1's player variables: RAC3_AUDIO_PERIOD_MS, RAC3_AUDIO_PERIODS - raised when the sound crackles)
bool device_open(int channels) {
    ma_device_config c = ma_device_config_init(ma_device_type_playback);
    c.playback.format = g_f32 ? ma_format_f32 : ma_format_s16;
    c.playback.channels = static_cast<ma_uint32>(channels);
    ma_channel map[kMaxCh] = {MA_CHANNEL_FRONT_LEFT, MA_CHANNEL_FRONT_RIGHT, MA_CHANNEL_FRONT_CENTER, MA_CHANNEL_LFE,
                              MA_CHANNEL_SIDE_LEFT,  MA_CHANNEL_SIDE_RIGHT,  MA_CHANNEL_NONE,         MA_CHANNEL_NONE};
    if (channels == 8) {
        map[4] = MA_CHANNEL_BACK_LEFT;
        map[5] = MA_CHANNEL_BACK_RIGHT;
        map[6] = MA_CHANNEL_SIDE_LEFT;
        map[7] = MA_CHANNEL_SIDE_RIGHT;
    }
    if (channels > 2) c.playback.pChannelMap = map;
    c.sampleRate = 48000;
    c.dataCallback = pull;
    auto env_n = [](const char* n, int def, int lo, int hi) {
        const char* e = std::getenv(n);
        return static_cast<ma_uint32>(e != nullptr && std::atoi(e) > 0 ? std::clamp(std::atoi(e), lo, hi) : def);
    };
    c.periodSizeInMilliseconds = env_n("RAC3_AUDIO_PERIOD_MS", 10, 1, 200);
    c.periods = env_n("RAC3_AUDIO_PERIODS", 3, 2, 16);
    g_ch = channels;
    if (ma_device_init(&g_context, &c, &g_device) != MA_SUCCESS) {
        if (channels == 2) return false;
        std::fprintf(stderr, "[audio] the device cannot be opened with %d channels: stereo\n", channels);
        return device_open(2);
    }
    if (channels > 2 && static_cast<int>(g_device.playback.internalChannels) < channels) {
        std::fprintf(stderr, "[audio] the device has %u channels, not %d: stereo\n", g_device.playback.internalChannels, channels);
        ma_device_uninit(&g_device);
        return device_open(2);
    }
    if (ma_device_start(&g_device) != MA_SUCCESS) {
        ma_device_uninit(&g_device);
        return false;
    }
    g_last_pull_ms.store(now_ms(), std::memory_order_relaxed);
    std::fprintf(stderr, "[audio] device: %s, %u Hz, %d channels%s, %s, period %u frames x %u\n", ma_get_backend_name(g_context.backend), g_device.sampleRate, g_ch,
                 g_ch == 8 ? " (7.1)" : g_ch == 6 ? " (5.1)" : "", g_f32 ? "f32 (the high-precision mix)" : "s16", g_device.playback.internalPeriodSizeInFrames,
                 g_device.playback.internalPeriods);
    return true;
}

// orig: (none) what the game's IOP renders beside its mix (snd989_set_extras): what the WAV and, without the mirror, the queue take
void extras_set() {
    const bool game_queue = g_started && g_push_from_game;
    const int ch = std::max(g_wav != nullptr ? g_wav_ch : 2, game_queue ? g_ch : 2);
    snd989_set_extras(ch, (g_wav != nullptr && g_wav_f32) || (game_queue && g_f32));
}

int channels_of(int c) { return c == 6 || c == 8 ? c : 2; }

// (rac1's 72e97865) the device closed. PulseAudio's (PipeWire's too): with the sound server gone its thread sleeps in the
// server's main loop, and ma_device_uninit alone, which does not wake it, would wait for it for ever (the game frozen). A
// device whose callback has been silent is stopped first, which does
void device_close() {
    if (g_context.backend == ma_backend_pulseaudio && now_ms() - g_last_pull_ms.load(std::memory_order_relaxed) > 500.0) {
        ma_device_stop(&g_device);
        g_context_lost = true;
    }
    ma_device_uninit(&g_device);
}

// (rac1's 72e97865) the context's own connection to the sound server made again: it does not come back by itself, and a device
// opened over a dead one gets no format from the server and plays in 8 bits. The same backend only: another one could take the
// sound card before the server is back. false: no server yet
bool context_renew() {
    if (!g_context_lost) return true;
    const ma_backend backend[] = {ma_backend_pulseaudio};
    if (g_context_open) ma_context_uninit(&g_context);
    g_context_open = ma_context_init(backend, 1, nullptr, &g_context) == MA_SUCCESS;
    g_context_lost = !g_context_open;
    return g_context_open;
}

// (M20, rac1's device_reopen) the device opened again: the IOP thread stopped meanwhile, the queue emptied (a moment of silence).
// Without a device the sound goes on unheard, so that it is in place when one comes (device_watch)
void device_reopen(int channels, bool hp) {
    const bool iop = g_iop_run.exchange(false);
    if (iop) g_iop.join();
    if (g_open) device_close();
    g_asked_ch = channels;
    g_f32 = hp;
    g_w.store(0);
    g_r.store(0);
    const int target = g_rd.target;
    g_rd = Reader{};
    g_rd.target = target;
    g_rd.last_dry_ms = now_ms();
    const bool was = g_open;
    g_open = context_renew() && device_open(channels);
    if (!g_open && was) std::fprintf(stderr, "rac3-native: no audio device: no sound until there is one\n");
    if (g_push_from_game) g_game_limiter.reset(g_ch);
    if (iop) {
        g_iop_run.store(true);
        g_iop = std::thread(iop_loop);
    }
    extras_set();
}

// The device looked at twice a second: one that stopped by itself (unplugged, switched off: miniaudio moves to the new default one,
// but not when its own thread met the loss first), or whose callback has been silent for 2 s, is opened again; with none, a
// new try every 2 s, then less often (up to 30 s) while they fail or bring no callback
void device_watch() {
    static double next = 0.0, wait = 2000.0, opened = 0.0;
    static int stopped = 0;
    const double t = now_ms();
    if (t < next) return;
    next = t + 500.0;
    if (g_open) {
        stopped = ma_device_get_state(&g_device) == ma_device_state_stopped ? stopped + 1 : 0;
        const bool silent = t - g_last_pull_ms.load(std::memory_order_relaxed) > 2000.0;
        if (stopped < 2 && !silent) {
            if (t - opened > 10000.0) wait = 2000.0;  // (it plays)
            return;
        }
        if (t - opened < wait) return;
        std::fprintf(stderr, "[audio] the device %s: opened again\n", silent && stopped == 0 ? "asks for no sound" : "stopped");
    } else if (t - opened < wait) {
        return;
    }
    stopped = 0;
    if (opened != 0.0) wait = std::min(wait * 1.5, 30000.0);
    opened = t;
    device_reopen(g_asked_ch, g_f32);
}
}  // namespace

void audio_out_start(bool headless, int channels, bool hp) {
    channels = channels_of(channels);
    if (const char* f = std::getenv("RAC3_AUDIO_WAV"); f != nullptr && *f != 0) {
        g_wav = std::fopen(f, "wb");
        g_wav_ch = channels;
        g_wav_f32 = hp;
        g_game_limiter.reset(channels);
        if (g_wav != nullptr) wav_header(g_wav, 0);
        else std::fprintf(stderr, "[audio] RAC3_AUDIO_WAV: cannot write %s\n", f);
    }
    snd989_set_sink(vsync_sink);
    extras_set();
    // (testing) RAC3_AUDIO_DEVICE=null: miniaudio's null backend (a timer pulls the queue, nothing is heard), in a headless
    // run too: the mirror and the queue run as a player's would
    const char* dev = std::getenv("RAC3_AUDIO_DEVICE");
    const bool null_dev = dev != nullptr && std::strcmp(dev, "null") == 0;
    if ((headless && !null_dev) || std::getenv("RAC3_NO_AUDIO") != nullptr) return;
    const ma_backend null[] = {ma_backend_null};
    if (ma_context_init(null_dev ? null : nullptr, null_dev ? 1 : 0, nullptr, &g_context) != MA_SUCCESS) {
        std::fprintf(stderr, "rac3-native: no audio device: no sound\n");
        return;
    }
    g_context_open = true;
    g_f32 = hp;
    g_asked_ch = channels;
    g_rd.last_dry_ms = now_ms();
    g_open = device_open(channels);
    if (!g_open) std::fprintf(stderr, "rac3-native: no audio device: no sound until there is one\n");  // (device_watch)
    g_started = true;
    const char* m = std::getenv("RAC3_IOP_MIRROR");
    if (m == nullptr || std::atoi(m) != 0) {
        g_mirror = true;
        snd989_mirror_enable();
        g_iop_run.store(true);
        g_iop = std::thread(iop_loop);
    } else {
        g_push_from_game = true;
        g_game_limiter.reset(g_ch);
    }
    extras_set();
}

void audio_out_set(int channels, bool hp) {
    channels = channels_of(channels);
    if (!g_started) return;
    // (what was asked for, not what the device opened with: 5.1 on a stereo device would open it again at every frame)
    if (channels != g_asked_ch || hp != g_f32) device_reopen(channels, hp);
    else device_watch();
}

void audio_out_step(bool in_step) { g_step_t0_ms.store(in_step ? now_ms() : 0.0, std::memory_order_relaxed); }

void audio_out_hold(bool held) { g_held.store(held, std::memory_order_relaxed); }

void audio_out_set_slowed(bool on) { g_slowed.store(on, std::memory_order_relaxed); }

void audio_out_stop() {
    if (g_iop_run.exchange(false)) {
        g_iop.join();
    }
    if (g_mirror) {
        snd989_mirror_report();
        snd989_mirror_disable();
        g_mirror = false;
    }
    g_push_from_game = false;
    if (g_started) {
        if (g_open) device_close();
        if (g_context_open) ma_context_uninit(&g_context);
        g_context_open = false;
        g_started = g_open = false;
        const uint64_t un = g_underruns.load(), sk = g_skips.load(), al = g_alone_frames.load();
        if (un != 0 || sk != 0 || al != 0)
            std::fprintf(stderr, "[audio] at exit: %llu underruns, %llu skips, %llu frames played by the IOP alone\n", static_cast<unsigned long long>(un),
                         static_cast<unsigned long long>(sk), static_cast<unsigned long long>(al));
    }
    for (const AudioLimiter* l : {&g_iop_limiter, &g_game_limiter})  // (M20, rac1's line: the high-precision mix's peaks)
        if (l->peak_in() > 0.0f)
            std::fprintf(stderr, "[audio] the high-precision mix (%s): peak %.2f dBFS before the limiter, %llu frames past full scale, %llu frames limited\n",
                         l == &g_iop_limiter ? "the IOP thread" : "the game's thread", 20.0 * std::log10(l->peak_in() / 32768.0),
                         static_cast<unsigned long long>(l->over_frames()), static_cast<unsigned long long>(l->limited_frames()));
    snd989_set_sink(nullptr);
    if (g_wav != nullptr) {
        wav_header(g_wav, g_wav_frames);
        std::fclose(g_wav);
        g_wav = nullptr;
        std::fprintf(stderr, "[audio] RAC3_AUDIO_WAV: %.1f s written (%d channels, %s)\n", static_cast<double>(g_wav_frames) / 48000.0, g_wav_ch,
                     g_wav_f32 ? "f32, the high-precision mix" : "s16");
    }
    extras_set();
}

}  // namespace rac3::host
