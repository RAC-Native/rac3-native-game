#include <runtime/iop/iop_modules.h>

#include <runtime/iop/iop_ram.h>

#include <runtime/kernel/disc.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/sif/sif_rpc.h>

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <set>
#include <vector>

namespace rac3 {

namespace {
bool sif_log() {
    static const bool on = std::getenv("RAC3_SIF_LOG") != nullptr;
    return on;
}

// a server not modelled yet: the call logged, the receive buffer left as it is
SifRpcServer unmodelled(uint32_t sid) {
    return [sid](uint32_t fno, uint32_t send, uint32_t ssize, uint32_t recv, uint32_t rsize) {
        if (sif_log()) {
            std::fprintf(stderr, "[iop] server 0x%08x fno 0x%x send 0x%08x (%u) recv 0x%08x (%u):", sid, fno, send, ssize, recv, rsize);
            for (uint32_t k = 0; k < ssize && k < 32; k += 4) std::fprintf(stderr, " %08x", ee_read<uint32_t>((send & 0x1fffffffu) + k));
            std::fprintf(stderr, "\n");
        }
    };
}
void reply32(uint32_t recv, uint32_t rsize, uint32_t v) {
    if (recv != 0 && rsize >= 4) ee_write<uint32_t>(recv & 0x1fffffffu, v);
}

// cdvdfsv's servers (the EE's libcdvd: sceCdInit 0x12b300, sceCdDiskReady 0x12b800, sceCdMmode, sceCdGetDiskType
// 0x12b000, sceCdRead 0x12ba20): the disc is the code disc (runtime/kernel/disc.h), read at once
void cdvd_init(uint32_t fno, uint32_t send, uint32_t ssize, uint32_t recv, uint32_t rsize) {
    (void)fno; (void)send; (void)ssize;
    // sceCdInit's answer (16 bytes): sceCdInit reads +4 and +8 (>> 8 below 2: an old module, it returns 2) and +0xc
    // (0xff / 0xfe: no check, a debug flag). *Hypothesis*: +4 / +8 the two modules' versions (2.x), +0xc 0; to check on
    // a PCSX2 dump (0x140b00..0x140b10 after the boot)
    if (recv != 0 && rsize >= 16) {
        const uint32_t r = recv & 0x1fffffffu;
        ee_write<uint32_t>(r, 1);
        ee_write<uint32_t>(r + 4, 0x0200);
        ee_write<uint32_t>(r + 8, 0x0200);
        ee_write<uint32_t>(r + 0xc, 0);
    }
}
void cdvd_ready(uint32_t, uint32_t, uint32_t, uint32_t recv, uint32_t rsize) { reply32(recv, rsize, 2); }  // SCECdComplete: ready
void cdvd_scmd(uint32_t fno, uint32_t send, uint32_t, uint32_t recv, uint32_t rsize) {
    switch (fno) {
    case 0x22:  // sceCdMmode(media): set
        reply32(recv, rsize, 1);
        break;
    default:
        std::fprintf(stderr, "[iop] cdvd S-command 0x%x not modelled (send 0x%08x)\n", fno, send);
        reply32(recv, rsize, 0);
        break;
    }
}
void cdvd_ncmd(uint32_t fno, uint32_t send, uint32_t, uint32_t recv, uint32_t rsize) {
    switch (fno) {
    case 0x01: {  // sceCdRead {lsn, sectors, EE buffer, mode (trycount, spindlctrl, datapattern), ...}: 2048-byte sectors
        const uint32_t sp = send & 0x1fffffffu;
        const uint32_t lsn = ee_read<uint32_t>(sp), n = ee_read<uint32_t>(sp + 4), buf = ee_read<uint32_t>(sp + 8) & 0x1fffffffu;
        const uint32_t pattern = ee_read<uint8_t>(sp + 0xe);
        if (pattern != 0) std::fprintf(stderr, "[iop] sceCdRead with data pattern %u not modelled\n", pattern);
        if (!disc_read_ee(buf, lsn, n)) std::fprintf(stderr, "[iop] sceCdRead: sectors 0x%x + %u past the disc\n", lsn, n);
        ee_write<uint32_t>(ee_read<uint32_t>(sp + 0x14) & 0x1fffffffu, 0);  // the read's result word (0x140ac0): no error
        break;
    }
    case 0x0e:  // sceCdGetDiskType: a PS2 DVD
        reply32(recv, rsize, 0x14);
        break;
    default:
        std::fprintf(stderr, "[iop] cdvd N-command 0x%x not modelled (send 0x%08x)\n", fno, send);
        reply32(recv, rsize, 0);
        break;
    }
}
// The sound driver (989snd, the game's build): its command server 0x123456 (0x4d a batch: word 0 the count, then u16
// id, u16 size and the data padded to words; replies [-1, results..., -1]; any other function one command, [-1, r, -1],
// as in rac1-native-game) and its loader 0x123457. Only what the boot needs is modelled; the sound itself is not
// played yet (rac1-native-game's runtime/iop/snd989_iop.cpp, on OpenGOAL's 989snd, is what comes next).
}  // namespace

struct IopState {
    uint32_t snd_status = 0;  // the EE's status block the driver answers in (command 0's first word: 0x1d4980): +0 busy, +0x10 the error
    uint32_t next_bank = 1;
    struct Read {
        uint32_t lsn, n, dst;
    };
    std::vector<Read> reads;  // the driver's disc reads in flight
    // The driver's VAG streams (rac1-native-game's runtime/iop/snd989_stream.cpp, without its voices: nothing is heard
    // yet): a record per stream, its VAG's length from the "VAGp" header, its time played advancing 1/60 s at each of
    // the game's vsyncs (the IOP's time, decision 15)
    struct Part {
        uint32_t lsn = 0, offset = 0;
        bool loop = false;
    };
    struct Stream {
        uint32_t handle = 0, serial = 0;  // handle 0x04000000 | index << 16 | serial, 0 free
        uint32_t size = 0, rate = 0;      // the VAG's data bytes and sample rate
        uint64_t played = 0;              // samples played of the current part
        bool paused = false, group_paused = false, started = false;
        int32_t group = 0;
        Part part;
        std::vector<Part> queue;
    };
    bool streams_up = false;
    std::vector<Stream> streams;
};

namespace {
IopState g_iop;

bool snd_stream_command(uint32_t id, uint32_t a, int32_t& result);

int32_t snd_command(uint32_t id, uint32_t a) {
    auto word = [a](uint32_t i) { return ee_read<uint32_t>((a & 0x1fffffffu) + 4 * i); };
    if (int32_t r = 0; snd_stream_command(id, a, r)) return r;
    switch (id) {
    case 0x00:  // the driver's start: the EE's status block
        g_iop.snd_status = word(0) & 0x1fffffffu;
        return 0;
    case 0x38:  // a read of the disc for the EE {sector, sectors, EE address} (cd_read_start 0x13cd28 on this path): queued
        g_iop.reads.push_back({word(0), word(1), word(2) & 0x1fffffffu});
        return 0;
    default: {
        static std::set<uint32_t> seen;
        if (seen.insert(id).second) std::fprintf(stderr, "[989snd] command 0x%x not modelled (args %08x %08x %08x)\n", id, word(0), word(1), word(2));
        return 0;
    }
    }
}

// The streams (IopState::Stream), as rac1-native-game's model of the IRX has them (0xe1f0, 0xeacc, 0xf5bc ..):
//   0x2a {n, size, ..}: n streams (the driver's disc reader started too: its answer non-zero is the EE's flag 0x1d4dac,
//        the reads then go through the driver, command 0x38)
//   0x2c {loc1, loc2, vol << 16 | offset, pan << 16, group, queue, flags}: the VAG at sector loc1 + offset bytes played
//        (flag 1 paused, 4 looped; `queue` an existing stream: appended to it, answer 1) -> its handle, 0 if none
//   0x2d / 0x2e (also 0x13 / 0x14 on a stream handle) pause / continue; 0x2f (0x15) stop; 0x19 the handle while it
//   plays; 0x21 (volume / pan) the handle; 0x30 / 0x31 / 0x32 played / length / left in 1/1024 s; 0x4f 1 once its
//   first buffer is in (here: after a vsync), 0 before, -1 no stream; 0x34 stop all; 0x36 the reader idle: 1
IopState::Stream* stream_find(uint32_t h) {
    if ((h >> 24) != 4) return nullptr;
    const uint32_t i = (h >> 16) & 0xff;
    if (i >= g_iop.streams.size() || g_iop.streams[i].handle != h) return nullptr;
    return &g_iop.streams[i];
}
bool stream_open(IopState::Stream& st, const IopState::Part& p) {
    std::vector<uint8_t> sec(2 * 2048);
    if (!disc_read(p.lsn + p.offset / 2048, 2, sec.data())) return false;
    const uint8_t* h = sec.data() + p.offset % 2048;
    if (std::memcmp(h, "VAGp", 4) != 0) {
        std::fprintf(stderr, "[989snd] stream: no VAGp header at sector 0x%x + %u\n", p.lsn, p.offset);
        return false;
    }
    auto be32 = [](const uint8_t* b) { return (uint32_t{b[0]} << 24) | (uint32_t{b[1]} << 16) | (uint32_t{b[2]} << 8) | b[3]; };
    st.part = p;
    st.size = be32(h + 0xc);
    st.rate = be32(h + 0x10);
    st.played = 0;
    return true;
}
int32_t time_of(uint64_t samples, uint32_t rate) {
    if (rate == 0) return 0;
    const uint32_t s = static_cast<uint32_t>(samples);
    return static_cast<int32_t>((s / rate << 10) + ((s % rate) << 10) / rate);
}
bool snd_stream_command(uint32_t id, uint32_t a, int32_t& result) {
    auto w = [a](uint32_t i) { return ee_read<uint32_t>((a & 0x1fffffffu) + 4 * i); };
    const bool stream_handle = (w(0) >> 24) == 4;
    result = 0;
    switch (id) {
    case 0x2a:
        g_iop.streams.assign(w(0) < 64 ? w(0) : 64, IopState::Stream{});
        g_iop.streams_up = true;
        result = 1;
        return true;
    case 0x2c: {
        const uint32_t loc1 = w(0), w2 = w(2), group = w(4), queue = w(5), flags = w(6);
        const IopState::Part part{loc1, w2 & 0xffff, (flags & 4) != 0};
        if (!g_iop.streams_up) return true;
        if (queue != 0) {
            if (IopState::Stream* q = stream_find(queue)) {
                q->queue.push_back(part);
                result = 1;
                return true;
            }
            if ((flags & 0x10) != 0) return true;
        }
        for (size_t i = 0; i < g_iop.streams.size(); ++i) {
            IopState::Stream& st = g_iop.streams[i];
            if (st.handle != 0) continue;
            if (!stream_open(st, part)) return true;
            st.handle = 0x04000000u | static_cast<uint32_t>(i) << 16 | (++st.serial & 0xffff);
            st.group = static_cast<int32_t>(group);
            st.paused = (flags & 1) != 0;
            st.group_paused = false;
            st.started = false;
            st.queue.clear();
            result = static_cast<int32_t>(st.handle);
            return true;
        }
        return true;
    }
    case 0x13:
    case 0x14:
        if (!stream_handle) return false;
        [[fallthrough]];
    case 0x2d:
    case 0x2e:
        if (IopState::Stream* st = stream_find(w(0))) st->paused = id == 0x2d || id == 0x13;
        return true;
    case 0x15:
        if (!stream_handle) return false;
        [[fallthrough]];
    case 0x2f:
        if (IopState::Stream* st = stream_find(w(0))) st->handle = 0;
        return true;
    case 0x19:
    case 0x21:
        if (!stream_handle) return false;
        result = stream_find(w(0)) != nullptr ? static_cast<int32_t>(w(0)) : 0;
        return true;
    case 0x30:
    case 0x31:
    case 0x32: {
        const IopState::Stream* st = stream_find(w(0));
        if (st == nullptr || st->rate == 0) return true;
        const int32_t played = time_of(st->played, st->rate), total = time_of(uint64_t{st->size} / 16 * 28, st->rate);
        result = id == 0x30 ? played : id == 0x31 ? total : total - played;
        return true;
    }
    case 0x34:
        for (IopState::Stream& st : g_iop.streams) st.handle = 0;
        return true;
    case 0x36:
        result = 1;
        return true;
    case 0x37:
        return true;
    case 0x4f: {
        const IopState::Stream* st = stream_find(w(0));
        result = st == nullptr ? -1 : (st->started ? 1 : 0);
        return true;
    }
    default:
        return false;
    }
}

void snd_server(uint32_t fno, uint32_t send, uint32_t, uint32_t recv, uint32_t) {
    const uint32_t r = recv & 0x1fffffffu;
    if (fno == 0x4d) {
        const uint32_t sp = send & 0x1fffffffu;
        const uint32_t n = ee_read<uint32_t>(sp);
        uint32_t p = sp + 4;
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t id = ee_read<uint16_t>(p), size = ee_read<uint16_t>(p + 2);
            ee_write<uint32_t>(r + 4 + i * 4, static_cast<uint32_t>(snd_command(id, p + 4)));
            p += 4 + ((size + 3) & ~3u);
        }
        ee_write<uint32_t>(r, 0xffffffffu);
        ee_write<uint32_t>(r + 4 + n * 4, 0xffffffffu);
        return;
    }
    ee_write<uint32_t>(r + 4, static_cast<uint32_t>(snd_command(fno, send)));
    ee_write<uint32_t>(r, 0xffffffffu);
    ee_write<uint32_t>(r + 8, 0xffffffffu);
}

void snd_loader(uint32_t fno, uint32_t send, uint32_t, uint32_t recv, uint32_t rsize) {
    std::fprintf(stderr, "[989snd] loader function 0x%x (send 0x%08x): a bank, not loaded yet\n", fno, send);
    reply32(recv, rsize, g_iop.next_bank++);
}
// The game's IOP_stash_daemon (server 0x11, the IOP module at 0x1059fc0 of the module package the boot sends): a buffer
// in IOP RAM the EE parks data in. Its start allocates 0x89800 bytes when its option bit 0x20000000 is set (its code
// +0x12c); function 2 answers {buffer, 0x64000, buffer + 0x64000 (+0x790), 0} (+0x470). *Hypothesis*: the option set
// (the module is of no use without its buffer, as rac1-native-game's had it); the buffer's IOP address is the host's
// choice (the console's allocator decided it). To check on a PCSX2 dump (0x1d4b00 / 0x1d4b04 / 0x1d4b38 after the boot).
constexpr uint32_t kStashBuffer = 0x00100000u;
void stash_server(uint32_t fno, uint32_t send, uint32_t, uint32_t recv, uint32_t rsize) {
    const uint32_t r = recv & 0x1fffffffu;
    if (fno == 1) {  // the data parked in IOP RAM (by the EE's SIF DMA, sceSifSetDma) back: rsize bytes from the IOP address
        // in the send buffer's first word, to the EE's receive buffer (the level's files, 0x4ad678)
        const uint32_t from = ee_read<uint32_t>(send & 0x1fffffffu) & (kIopRamSize - 1);
        for (uint32_t i = 0; i < rsize; ++i) ee_write<uint8_t>(r + i, iop_ram()[(from + i) & (kIopRamSize - 1)]);
        return;
    }
    if (fno == 2) {
        const uint32_t w[4] = {kStashBuffer, 0x64000, kStashBuffer + 0x64000, 0};
        for (uint32_t i = 0; i < rsize && i < 16; i += 4) ee_write<uint32_t>(r + i, w[i / 4]);
        return;
    }
    std::fprintf(stderr, "[iop] the stash's function %u not modelled\n", fno);
}
}  // namespace

void iop_advance() {
    // the reads in flight, done: the data and the status block (+0 not busy, +0x10 the error: *hypothesis* 0 none)
    for (const IopState::Read& r : g_iop.reads) {
        const bool ok = disc_read_ee(r.dst, r.lsn, r.n);
        if (g_iop.snd_status != 0) {
            ee_write<uint32_t>(g_iop.snd_status, 0);
            ee_write<uint32_t>(g_iop.snd_status + 0x10, ok ? 0 : 1);
        }
    }
    g_iop.reads.clear();
}

bool iop_busy() { return !g_iop.reads.empty(); }

void iop_vsync() {
    // the streams: 1/60 s played; at a part's end its loop, the next part queued, or the stream's end
    for (IopState::Stream& st : g_iop.streams) {
        if (st.handle == 0) continue;
        st.started = true;
        if (st.paused || st.group_paused || st.rate == 0) continue;
        st.played += st.rate / 60;
        const uint64_t total = uint64_t{st.size} / 16 * 28;
        if (st.played < total) continue;
        if (st.part.loop) {
            st.played = 0;
        } else if (!st.queue.empty()) {
            const IopState::Part next = st.queue.front();
            st.queue.erase(st.queue.begin());
            if (!stream_open(st, next)) st.handle = 0;
        } else {
            st.handle = 0;
        }
    }
}

std::shared_ptr<IopState> iop_state_save() { return std::make_shared<IopState>(g_iop); }

void iop_state_restore(const std::shared_ptr<IopState>& s) { g_iop = s ? *s : IopState{}; }

void iop_modules_start() {
    for (uint32_t sid : {0x80000001u, 0x80000003u, 0x80000006u, 0x80000100u, 0x80000101u, 0x80000400u, 0x80000592u, 0x80000593u,
                         0x80000595u, 0x8000059au, 0x8000059cu, 0x80000900u, 0x00123456u, 0x00123457u, 0x00000011u})
        sif_rpc_register(sid, unmodelled(sid));
    auto logged = [](uint32_t sid, SifRpcServer f) {
        return [sid, f](uint32_t fno, uint32_t send, uint32_t ssize, uint32_t recv, uint32_t rsize) {
            unmodelled(sid)(fno, send, ssize, recv, rsize);  // (the log)
            f(fno, send, ssize, recv, rsize);
        };
    };
    sif_rpc_register(0x80000592u, logged(0x80000592u, cdvd_init));
    sif_rpc_register(0x80000593u, logged(0x80000593u, cdvd_scmd));
    sif_rpc_register(0x80000595u, logged(0x80000595u, cdvd_ncmd));
    sif_rpc_register(0x8000059cu, logged(0x8000059cu, cdvd_ready));
    g_iop = IopState{};
    sif_rpc_register(0x00000011u, logged(0x00000011u, stash_server));
    sif_rpc_register(0x00123456u, logged(0x00123456u, snd_server));
    sif_rpc_register(0x00123457u, logged(0x00123457u, snd_loader));
}

}  // namespace rac3
