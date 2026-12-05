// The IOP side of 989snd's VAG streams on the host (see snd989_stream.h). What the IRX does (rac1-native-game's
// 989snd.irx, analysed by disassembly; RAC3's driver, the module 989snd_Library at 0x102fd00 of the boot's module
// package, has the same command table entries, 0x1d044):
//   - 0x2a: `n` streams, a buffer of `size` bytes each (a multiple of 0x1000, read in halves of size / 2), the reader
//     threads; answers non-zero when up. RAC3 sends {7, 0xa000, 0, 1} (0x13ca30); its answer non-zero is the EE's flag
//     0x1d4dac: the game's own disc reads then go through the driver (0x38).
//   - 0x2c: play the VAG at sector loc1 (+ offset; loc2 non-zero: a stereo pair, loc2 the right channel's VAG, as
//     rac2-native-game found): a stream record with the handle 0x04000000 | index << 16 | serial, volume vol * 127 >> 10,
//     the volume group; flag 1 starts it paused, 4 loops it, `queue` != 0 appends it to that stream (the answer 1);
//     the reader reads the 0x30-byte "VAGp" header (big endian: +0xc the data size, +0x10 the rate; the voice's pitch
//     rate * 4096 / 48000) and the data after it.
//   - 0x2d pause (the voices' volume and pitch to 0), 0x2e continue, 0x2f stop, also 0x13 / 0x14 / 0x15 on a stream
//     handle; 0x21 on one sets its volume / pan.
//   - 0x30 / 0x31 / 0x32: played / total / left time in 1/1024 s.
//   - 0x4f: the record's flag 8 (its first buffer in, keyed on), -1 when no stream.
//   - 0x38: a disc read for the game (sector, count, EE address) by the reader, then the status word given by command
//     0 cleared and its error at +0x10. In RAC3 the boot's and the front end's reads come this way: done in the IOP's
//     time (decision 15, snd989_game_read_finish), never inside the call that asked for it.
// The host model: the disc read at once (the ISO), the SPU buffer of each stream a host array played by an SPU voice of
// OpenGOAL's synth (its ADPCM decoder, interpolation, envelope), the halves refilled when the voice has left them (the
// IRX's SPU interrupt), on the thread of the IOP the stream belongs to.
#include <runtime/iop/snd989_stream.h>

#include <runtime/kernel/disc.h>
#include <runtime/kernel/ee_memory.h>

#include "game/sound/989snd/player.h"
#include "game/sound/989snd/util.h"
#include "game/sound/common/voice.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <string>
#include <vector>

namespace rac3 {

extern bool g_snd989_trace;

namespace {
constexpr uint32_t kSector = 2048;

struct Part {
    uint32_t lsn = 0, offset = 0;
    bool loop = false;
};

struct Stream {
    uint32_t handle = 0;  // 0: free
    uint16_t serial = 0;
    bool paused = false;        // the record's flag 2 (0x2c flag 1, 0x2d / 0x2e, 0x13 / 0x14)
    bool group_paused = false;  // paused by group mask (0x16 / 0x17)
    bool started = false;       // flag 8: its first buffer in (here: at the vsync after the play)
    int32_t vol = 0, pan = 0, group = 0;
    std::deque<Part> queue;
    Part part;
    uint32_t rate = 0, pitch = 0, size = 0;  // the playing part's header
    uint32_t cursor = 0;                     // its data bytes copied to the SPU buffer
    bool data_end = false;                   // the end block written
    std::vector<uint16_t> spu;               // the SPU buffer: two halves
    int half = 0;                            // the half the voice plays
    uint64_t played = 0;                     // ADPCM bytes played (whole halves)
    uint64_t copied = 0;                     // ADPCM bytes copied to the SPU buffer
    uint64_t part_base = 0;                  // `copied` when the playing part's first block was copied
    std::shared_ptr<snd::Voice> voice;
    // a stereo stream: the right channel's VAG, read and played alongside by a second voice (its record: no handle of
    // its own; this one then plays the left channel only)
    std::shared_ptr<Stream> right;
};

}  // namespace

// One IOP's streams (decision 13: the game's, and the host's mirror on the audio thread).
struct Snd989Streams {
    bool mirror = false;  // the host's mirror: no EE writes, no log
    bool up = false;
    uint32_t size = 0;  // the buffer per stream
    std::vector<Stream> streams;
    snd::Player* player = nullptr;  // the 989snd the voices play on (its group volumes)
    uint32_t status_addr = 0;       // command 0: the EE word cleared when a game read is done
    struct Read {
        uint32_t lsn, n, dst;
    };
    std::vector<Read> reads;  // the game's reads (0x38) in flight
    uint32_t cached = 0xffffffffu;  // disc_bytes' sector
    uint8_t sec[kSector];
};

namespace {
// The instance the calls of this thread work on (set by the entry points below; the game's by default).
Snd989Streams& game_streams() {
    static Snd989Streams s;
    return s;
}
thread_local Snd989Streams* t_cur = nullptr;
Snd989Streams& st() { return t_cur != nullptr ? *t_cur : game_streams(); }
struct Use {
    Snd989Streams* prev;
    explicit Use(Snd989Streams* s) : prev(t_cur) { t_cur = s; }
    ~Use() { t_cur = prev; }
};
bool quiet() { return st().mirror; }

uint32_t be32(const uint8_t* p) { return (uint32_t{p[0]} << 24) | (uint32_t{p[1]} << 16) | (uint32_t{p[2]} << 8) | p[3]; }

// orig: (none) bytes of the disc from byte `pos`, read a sector at a time (the IRX: sceCdRead)
bool disc_bytes(uint64_t pos, uint8_t* dst, uint32_t n) {
    uint32_t& cached = st().cached;
    uint8_t* sec = st().sec;
    while (n != 0) {
        const uint32_t lba = static_cast<uint32_t>(pos / kSector), o = static_cast<uint32_t>(pos % kSector);
        if (lba != cached) {
            if (!disc_read(lba, 1, sec)) return false;
            cached = lba;
        }
        const uint32_t k = std::min(n, kSector - o);
        std::memcpy(dst, sec + o, k);
        dst += k;
        pos += k;
        n -= k;
    }
    return true;
}

// The voice's volume pair: 989snd's snd_MakeVolume (OpenGOAL's VoiceManager::MakeVolume: the IRX's 0x1ae20 the same)
// and the group's master volume and duck (RAC3's IRX 0x1b82c: Player::AdjustVolToGroup), >> 1.
// orig: (none) the IRX's stream voices' volumes (0x16e90: 0x1b82c on the base volume)
snd::VolPair stream_volume(const Stream& s) {
    int32_t v = 127 * 258;
    v = v * s.vol / 0x7f;
    v = v * 127 / 0x7f;
    if (v == 0) return {0, 0};
    int pan = s.pan;
    while (pan >= 360) pan -= 360;
    while (pan < 0) pan += 360;
    pan = pan >= 270 ? pan - 270 : pan + 90;
    int32_t l, r;
    if (pan < 180) {
        l = snd::normalPanTable[pan].left * v / 0x3fff;
        r = snd::normalPanTable[pan].right * v / 0x3fff;
    } else {
        r = snd::normalPanTable[pan - 180].left * v / 0x3fff;
        l = snd::normalPanTable[pan - 180].right * v / 0x3fff;
    }
    snd::Player* p = st().player;
    auto group = [&](int32_t in) -> int16_t { return p != nullptr ? p->AdjustVolToGroup(static_cast<int16_t>(in), s.group) : static_cast<int16_t>(in); };
    return {static_cast<int16_t>(group(l) >> 1), static_cast<int16_t>(group(r) >> 1)};
}

// the voice's volume and pitch: 0 while paused (0xf5bc), else the stream's (0xf7ec); a stereo stream's first voice
// the left volume only, its second the right one (as the IRX's 0xa2c0 sets a movie's two voices)
// orig: (none) the IRX's sceSdSetParam of VOLL / VOLR / PITCH
void voice_apply(Stream& s) {
    if (!s.voice) return;
    Stream* r = s.right.get();
    if (s.paused || s.group_paused) {
        s.voice->SetVolume(0, 0);
        s.voice->SetPitch(0);
        if (r != nullptr && r->voice) r->voice->SetVolume(0, 0), r->voice->SetPitch(0);
        return;
    }
    const snd::VolPair v = stream_volume(s);
    if (r == nullptr) {
        s.voice->SetVolume(static_cast<uint16_t>(v.left), static_cast<uint16_t>(v.right));
        // (M20, rac1's) in 5.1 / 7.1 the speech on the centre speaker, its pan towards the front left / right: the dialogue
        // (group 2) and RAC3's announcer (group 6, the stream the ducker is keyed on); the others on the front left / right.
        // Only the speakers' output reads it (Synth::Tick's `multi`)
        s.voice->SetPlace(s.group == 2 || s.group == 6 ? snd::Voice::Place::Centre : snd::Voice::Place::Front, s.pan);
    } else {
        s.voice->SetVolume(static_cast<uint16_t>(v.left), 0);
        if (r->voice) r->voice->SetVolume(0, static_cast<uint16_t>(v.right)), r->voice->SetPitch(static_cast<uint16_t>(r->pitch));
    }
    s.voice->SetPitch(static_cast<uint16_t>(s.pitch));
}

// The part's 0x30-byte header: "VAGp", big endian size (+0xc) and rate (+0x10); the pitch as the IRX computes it
// (rate << 12, times 0x057619f1, >> 42: rate * 4096 / 48000).
// orig: (none) the reader's header parse
bool part_open(Stream& s, const Part& p) {
    uint8_t h[0x30];
    if (!disc_bytes(uint64_t{p.lsn} * kSector + p.offset, h, sizeof h) || std::memcmp(h, "VAGp", 4) != 0) {
        if (!quiet()) std::fprintf(stderr, "[989snd] stream: no VAGp header at sector 0x%x + %u\n", p.lsn, p.offset);
        return false;
    }
    s.part = p;
    s.size = be32(h + 0xc);
    s.rate = be32(h + 0x10);
    s.pitch = static_cast<uint32_t>((uint64_t{s.rate << 12} * 0x057619f1u) >> 42);
    s.cursor = 0;
    s.part_base = s.copied;
    if (!quiet() && g_snd989_trace) {
        const uint64_t samples = uint64_t{s.size} / 16 * 28;
        std::fprintf(stderr, "[989snd] stream %08x: VAGp at sector 0x%x, %u bytes, %u Hz, %.2f s%s\n", s.handle, p.lsn, s.size, s.rate,
                     s.rate != 0 ? static_cast<double>(samples) / s.rate : 0.0, p.loop ? ", looped" : "");
    }
    return true;
}

// One half of the SPU buffer filled with the next 16-byte ADPCM blocks: a part's end goes on to its loop or the queued
// part; with none an end block (flag 1) stops the voice. The data blocks' own flags cleared; the buffer's first block
// loop start (4), its last loop end + repeat (3).
// orig: (none) the reader's SPU transfers and the buffer loop of the play command
void fill_half(Stream& s, int h) {
    const uint32_t words = static_cast<uint32_t>(s.spu.size()) / 2;
    uint16_t* dst = s.spu.data() + static_cast<size_t>(h) * words;
    uint8_t blk[16];
    for (uint32_t w = 0; w < words; w += 8) {
        bool end_block = false;
        if (s.data_end) {
            std::memset(blk, 0, sizeof blk);
        } else {
            while (s.cursor + 16 > s.size) {
                if (s.part.loop) {
                    s.cursor = 0;
                    s.part_base = s.copied;
                    if (s.size < 16) break;
                } else if (!s.queue.empty()) {
                    const Part next = s.queue.front();
                    s.queue.pop_front();
                    if (!part_open(s, next)) break;
                } else {
                    break;
                }
            }
            if (s.cursor + 16 > s.size || !disc_bytes(uint64_t{s.part.lsn} * kSector + s.part.offset + 0x30 + s.cursor, blk, 16)) {
                std::memset(blk, 0, sizeof blk);
                blk[1] = 1;
                s.data_end = true;
                end_block = true;
            } else {
                blk[1] = 0;
                s.cursor += 16;
                s.copied += 16;
            }
        }
        if (!end_block) {
            if (h == 0 && w == 0) blk[1] |= 4;
            if (h == 1 && w + 8 >= words) blk[1] |= 3;
        }
        std::memcpy(dst + w, blk, 16);
    }
}

// the stream record of a handle (type 4, index in bits 16..23, the record's handle equal)
// orig: (none) as the IRX's handle lookup
Stream* find(uint32_t h) {
    if (!snd989_is_stream_handle(h)) return nullptr;
    const uint32_t i = (h >> 16) & 0xff;
    if (i >= st().streams.size()) return nullptr;
    Stream& s = st().streams[i];
    return s.handle == h ? &s : nullptr;
}

// the record freed, its voices stopped (the handle no longer found: 0x19 answers 0)
// orig: (none) the end of a stream in the IRX (stop, or the reader at the data's end)
void stream_free(Stream& s, const char* why) {
    if (s.voice) s.voice->Stop();
    s.voice.reset();
    if (s.right) {
        if (s.right->voice) s.right->voice->Stop();
        s.right.reset();
    }
    if (s.handle != 0 && !quiet() && g_snd989_trace)
        std::fprintf(stderr, "[989snd] stream %08x freed (%s): %llu ADPCM bytes queued, %llu played\n", s.handle, why,
                     static_cast<unsigned long long>(s.copied), static_cast<unsigned long long>(s.played));
    s.handle = 0;
    s.queue.clear();
}

// 0x2c: play / queue
// orig: (none) the IRX's play command
int32_t stream_play(snd::Player& p, const uint32_t* args) {
    const uint32_t loc1 = args[0], loc2 = args[1], w2 = args[2], w3 = args[3];
    const int32_t group = static_cast<int32_t>(args[4]);
    const uint32_t queue = args[5], flags = args[6];
    const int32_t vol = static_cast<int16_t>(w2 >> 16), pan = static_cast<int16_t>(w3 >> 16);
    const Part part = {loc1, w2 & 0xffff, (flags & 4) != 0};
    if (!st().up) return 0;
    if (queue != 0) {
        Stream* s = find(queue);
        if (s == nullptr && (flags & 0x10) != 0) return 0;  // (else it starts as a new stream)
        if (s != nullptr) {
            s->queue.push_back(part);
            if (s->right) s->right->queue.push_back({loc2 != 0 ? loc2 : loc1, part.offset, part.loop});
            if (g_snd989_trace && !quiet()) std::fprintf(stderr, "[989snd] stream %08x: sector 0x%x queued (flags %x)\n", queue, loc1, flags);
            return 1;
        }
    }
    Stream* s = nullptr;
    for (size_t i = 0; i < st().streams.size(); ++i) {
        if (st().streams[i].handle == 0) {
            s = &st().streams[i];
            s->handle = 0x04000000u | static_cast<uint32_t>(i) << 16 | ++s->serial;
            break;
        }
    }
    if (s == nullptr) return 0;
    s->vol = (vol * 128 - vol) >> 10;
    s->pan = (static_cast<uint32_t>(pan + 2) < 2u) ? 0 : pan;
    s->group = group;
    s->paused = (flags & 1) != 0;
    s->group_paused = false;
    s->started = false;
    s->data_end = false;
    s->played = s->copied = 0;
    s->queue.clear();
    if (!part_open(*s, part)) {
        s->handle = 0;
        return 0;
    }
    s->right.reset();
    if (loc2 != 0) {
        auto r = std::make_shared<Stream>();
        r->handle = s->handle;  // (for the log: it is not in the stream table, so never found by it)
        if (part_open(*r, {loc2, part.offset, part.loop})) s->right = r;
    }
    auto start = [&p, group, flags](Stream& x) {
        x.spu.assign(st().size / 2 / 2, 0);  // half the stream's buffer, in 16-bit words
        fill_half(x, 0);
        fill_half(x, 1);
        x.half = 0;
        x.voice = std::make_shared<snd::Voice>();
        x.voice->SetAsdr1(0x000f);  // the IRX's stream voices
        x.voice->SetAsdr2(0x1fc0);
        x.voice->SetSample(x.spu.data());
        x.voice->SetReverb((flags & 2) != 0);  // (the record's VMIXE)
        p.AllocVoice(*x.voice, group, 0x7f);   // (its SPU2 voice: the group's range; its core)
        x.voice->KeyOn();
    };
    start(*s);
    if (s->right) start(*s->right);
    voice_apply(*s);
    std::shared_ptr<snd::Voice> v = s->voice;
    p.SubmitVoice(v);
    if (s->right) {
        std::shared_ptr<snd::Voice> rv = s->right->voice;
        p.SubmitVoice(rv);
    }
    if (!quiet() && g_snd989_trace)
        std::fprintf(stderr, "[989snd] stream %08x play: sector 0x%x%s vol %d pan %d group %d flags %x%s\n", s->handle, loc1, s->right ? " (stereo)" : "", s->vol,
                     s->pan, group, flags, s->paused ? " (paused)" : "");
    return static_cast<int32_t>(s->handle);
}

// time in 1/1024 s of `samples` at the part's rate
// orig: (none) the arithmetic of the IRX's played / total time
int32_t time_of(uint64_t samples, uint32_t rate) {
    if (rate == 0) return 0;
    const uint32_t s = static_cast<uint32_t>(samples);
    return static_cast<int32_t>((s / rate << 10) + ((s % rate) << 10) / rate);
}
// the samples played of the part: the ADPCM bytes the voice has left behind (the whole halves and its position in the
// current one) since the part's first block
// orig: (none)
uint64_t played_samples(const Stream& s) {
    uint64_t consumed = s.played;
    if (s.voice && !s.spu.empty()) {
        const uint32_t half_words = static_cast<uint32_t>(s.spu.size()) / 2;
        const uint32_t nax = s.voice->GetNax() % static_cast<uint32_t>(s.spu.size());
        consumed += uint64_t{nax % half_words} * 2;
    }
    if (consumed < s.part_base) return 0;
    uint64_t b = consumed - s.part_base;
    if (s.size != 0 && b > s.size) b = s.size;
    return b / 16 * 28;
}
}  // namespace

// orig: (none) the streams of an IOP: the game's, or a new one for the host's mirror
Snd989Streams* snd989_streams(bool mirror) {
    if (!mirror) return &game_streams();
    Snd989Streams* s = new Snd989Streams;
    s->mirror = true;
    return s;
}

// orig: (none) the IRX's handle type (bits 24..28)
bool snd989_is_stream_handle(uint32_t h) { return h != 0xffffffffu && ((h >> 24) & 0x1f) == 4; }

// orig: (none) a group's master volume (0x09) or duck (the duckers, 0x60) changed: the stream voices follow
void snd989_stream_group_volume(Snd989Streams* io, uint32_t groups) {
    Use use(io);
    for (Stream& s : st().streams)
        if (s.handle != 0 && s.group >= 0 && s.group < 32 && ((groups >> s.group) & 1u) != 0) voice_apply(s);
}

// orig: (none) 989snd's group pause / continue (commands 0x16 / 0x17) applied to the stream voices
void snd989_stream_group_pause(Snd989Streams* io, uint32_t mask, bool pause) {
    Use use(io);
    for (Stream& s : st().streams) {
        if (s.handle != 0 && s.group >= 0 && s.group < 32 && ((mask >> s.group) & 1u) != 0) {
            s.group_paused = pause;
            voice_apply(s);
        }
    }
}

// The stream commands (see the file's head).
// orig: (none) the IRX's command dispatch for the stream ids
bool snd989_stream_command(Snd989Streams* io, snd::Player& p, uint32_t id, const uint32_t* args, int32_t& result) {
    Use use(io);
    st().player = &p;
    auto a = [&](int i) { return args[i]; };
    result = 0;
    switch (id) {
    case 0x00:  // the driver's start: the EE's status block (0x1d4980: +0 busy, +0x10 the error)
        st().status_addr = a(0) & 0x1fffffffu;
        return true;
    case 0x2a: {  // streams, buffer size
        const uint32_t n = a(0);
        uint32_t size = a(1) / 0x1000;
        if (size < 2) size = 2;
        st().size = size * 0x1000;
        for (Stream& s : st().streams) stream_free(s, "init");
        st().streams.assign(n < 64 ? n : 64, Stream{});
        st().up = true;
        if (!quiet()) std::fprintf(stderr, "[989snd] streams up: %u of 0x%x bytes\n", n, st().size);
        result = 1;
        return true;
    }
    case 0x2c: result = stream_play(p, args); return true;
    case 0x13:
    case 0x14:
        if (!snd989_is_stream_handle(a(0))) return false;
        [[fallthrough]];
    case 0x2d:
    case 0x2e: {  // pause / continue
        if (Stream* s = find(a(0))) {
            s->paused = id == 0x2d || id == 0x13;
            voice_apply(*s);
            if (g_snd989_trace && !quiet()) std::fprintf(stderr, "[989snd] stream %08x %s\n", s->handle, s->paused ? "paused" : "continued");
        }
        return true;
    }
    case 0x2f:
    case 0x15:  // stop (0x15 on a stream handle)
        if (id == 0x15 && !snd989_is_stream_handle(a(0))) return false;
        if (Stream* s = find(a(0))) stream_free(*s, id == 0x15 ? "0x15" : "0x2f");
        return true;
    case 0x19:  // still playing: the handle while the record has it
        if (!snd989_is_stream_handle(a(0))) return false;
        result = find(a(0)) != nullptr ? static_cast<int32_t>(a(0)) : 0;
        return true;
    case 0x21: {  // set volume / pan
        if (!snd989_is_stream_handle(a(0))) return false;
        Stream* s = find(a(0));
        if (s == nullptr) return true;
        uint32_t f = a(1);
        if ((f & 6) == 6) f &= ~2u;
        if ((f & 1) != 0) {
            const int32_t v = static_cast<int32_t>(a(2));
            s->vol = v < 0 ? -v : ((v * 128 - v) >> 10);
            if (s->vol > 0x7f) s->vol = 0x7f;
        }
        if ((f & 2) != 0) s->pan = static_cast<int32_t>(a(3)) == -1 ? 0 : static_cast<int32_t>(a(3));
        voice_apply(*s);
        result = static_cast<int32_t>(s->handle);
        return true;
    }
    case 0x30:
    case 0x31:
    case 0x32: {  // played / length / left, 1/1024 s
        Stream* s = find(a(0));
        if (s == nullptr || s->rate == 0) return true;
        const int32_t played = time_of(played_samples(*s), s->rate), total = time_of(uint64_t{s->size} / 16 * 28, s->rate);
        result = id == 0x30 ? played : id == 0x31 ? total : total - played;
        return true;
    }
    case 0x34:  // stop all
        for (Stream& s : st().streams) stream_free(s, "0x34");
        return true;
    case 0x36: result = 1; return true;  // the reader idle (the host reads the streams at once)
    case 0x37: return true;              // a read broken off
    case 0x38:  // a disc read for the game {sector, sectors, EE address}: queued, done in the IOP's time (decision 15)
        if (!st().mirror) {
            st().reads.push_back({a(0), a(1), a(2) & 0x1fffffffu});  // (the EE's RAM is the game's IOP's to write)
            disc_will_need(a(0), a(1));  // (M53, RAC3_PERF_DISC_PREFETCH: the system asked to read the sectors ahead; nothing else changes)
        }
        return true;
    case 0x4f: {  // started
        Stream* s = find(a(0));
        result = s == nullptr ? -1 : (s->started ? 1 : 0);
        return true;
    }
    default: return false;
    }
}

// orig: (none) the IRX's SPU interrupt at a half's end waking the reader
void snd989_stream_update(Snd989Streams* io) {
    Use use(io);
    uint32_t sounding = 0;  // (the groups of the streams playing: the duckers' sources, Player::SetStreamSounding)
    for (Stream& s : st().streams) {
        if (s.handle == 0 || !s.voice) continue;
        if (s.voice->Dead()) {  // the end block played: the stream is over
            stream_free(s, "ended");
            continue;
        }
        const uint32_t half_words = static_cast<uint32_t>(s.spu.size()) / 2;
        const int h = s.voice->GetNax() >= half_words ? 1 : 0;
        if (h != s.half) {
            fill_half(s, s.half);
            if (s.right) fill_half(*s.right, s.half);  // (keyed on together, the same rate: the same half)
            s.played += half_words * 2;
            s.half = h;
        }
        if (!s.paused && !s.group_paused && s.group >= 0 && s.group < 32) sounding |= 1u << s.group;
    }
    if (st().player != nullptr) st().player->SetStreamSounding(sounding);
}

// orig: (none) the reader's first buffer in: the streams started before this vsync keyed on (0x4f answers 1)
void snd989_stream_vsync(Snd989Streams* io) {
    Use use(io);
    for (Stream& s : st().streams)
        if (s.handle != 0) s.started = true;
}

// orig: (none)
void snd989_stream_reset(Snd989Streams* io) {
    Use use(io);
    for (Stream& s : st().streams) stream_free(s, "reset");
    st().streams.clear();
    st().up = false;
    st().reads.clear();
}

// orig: (none)
int snd989_stream_active(Snd989Streams* io) {
    Use use(io);
    int n = 0;
    for (const Stream& s : st().streams) n += s.handle != 0 ? 1 : 0;
    return n;
}

// (testing) the streams playing, as text: "group:sector[p]" per live stream (p: paused), in slot order
std::string snd989_stream_describe(Snd989Streams* io) {
    Use use(io);
    std::string out;
    char b[48];
    for (const Stream& s : st().streams) {
        if (s.handle == 0) continue;
        std::snprintf(b, sizeof b, "%s%d:%x%s", out.empty() ? "" : " ", s.group, s.part.lsn, (s.paused || s.group_paused) ? "p" : "");
        out += b;
    }
    return out;
}

bool snd989_game_read_pending() { return !game_streams().reads.empty(); }

// orig: (none) the reader's game reads done (decision 15): the data, then the status block (+0 not busy, +0x10 the
// error: 0 none; *hypothesis* 1 on a failure, as rac3-native's first model had it)
void snd989_game_read_finish() {
    Snd989Streams& io = game_streams();
    for (const Snd989Streams::Read& r : io.reads) {
        const bool ok = disc_read_ee(r.dst, r.lsn, r.n);
        if (io.status_addr != 0) {
            ee_write<uint32_t>(io.status_addr, 0);
            ee_write<uint32_t>(io.status_addr + 0x10, ok ? 0 : 1);
        }
    }
    io.reads.clear();
}

Snd989ReadState snd989_read_state_save() {
    Snd989ReadState s;
    s.status_addr = game_streams().status_addr;
    for (const Snd989Streams::Read& r : game_streams().reads) s.reads.push_back({r.lsn, r.n, r.dst});
    return s;
}

void snd989_read_state_restore(const Snd989ReadState& s) {
    game_streams().status_addr = s.status_addr;
    game_streams().reads.clear();
    for (const auto& r : s.reads) game_streams().reads.push_back({r[0], r[1], r[2]});
}

}  // namespace rac3
