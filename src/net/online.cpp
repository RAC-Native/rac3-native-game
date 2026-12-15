// src/net/online.cpp - RAC3 over the network, step A (online.h; docs/online-mp.md 7). Host code (`// orig: (none)`).
// Made from rac1-native-game's first adapter (src/_devtools/dev_net_play.cpp and dev_net_lobby.cpp at a83d467) on the
// engine's shared pieces (rac-engine docs/online.md 9.23): rac::net's PadRecord, StateSync and CoopSlots.
#include "online.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <atomic>
#include <map>
#include <mutex>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <enhance/controls.h>
#include <game/lib/libpad.h>
#include <host/host_pad.h>
#include <rac/net/coop.h>
#include <rac/net/lobby.h>
#include <rac/net/lockstep.h>
#include <rac/net/pad_record.h>
#include <rac/net/state_sync.h>
#include <rac/platform/platform.h>
#include <runtime/iop/snd989_iop.h>
#include <runtime/ipu/movie_hw.h>
#include <runtime/kernel/ee_memory.h>

namespace rac3 {
// (src/host/session_clock.cpp: sceCdReadClock's time while online, unix seconds; 0 the host's own)
extern std::atomic<int64_t> g_iop_clock_net;
// (libpad.cpp: what the game reads from now on, the tick's pad in place of the host's and the script; nullptr: the
// host's again. Declared here, not in libpad.h: that header is a generator input)
void pad_host_online(const PadState* s);
}  // namespace rac3

namespace rac3::online {

namespace {

using namespace rac::net;

constexpr uint32_t kRamPages = 8192;  // the EE's 32 MB (as RAC3_DUMP_RAM's file)
constexpr uint32_t kSprPages = 4;     // the scratchpad's 16 KB

enum : uint32_t {
    kMsgHashes = kFirstGameMessageType,  // guest -> host (a block): u32 page count, u64 per page (state_sync.h)
    kMsgPages,                           // host -> guest (a block): the pages that differ (state_sync.h's block)
    kMsgDone,                            // host -> guest: u32 pages sent, u64 the state's hash after them
    kMsgClock,                           // host -> guest (reliable, before kMsgDone): i64 the session's clock at tick 0
    kMsgSound,                           // host -> guest (reliable, before kMsgDone): the game's IOP's banks (snd989_iop_net_table)
};

enum class Phase { kOff, kLobby, kHostWait, kGuestSend, kGuestWait, kGuestApply, kPlaying, kFailed, kEnded };
enum class Driver : uint8_t { kHost = 0, kCopilot = 1 };  // (the lobby's game settings byte 0)

uint64_t now_us() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}

// the game's state as the engine's pages: the EE's RAM, then the scratchpad. Nothing kept outside them is transferred yet
// (no flush / import: the desync check shows what is missing, online-mp.md 8)
StateSource state_source() {
    StateSource s;
    s.pages = kRamPages + kSprPages;
    s.page = [](uint32_t p) {
        return p < kRamPages ? ee_get_ram_base() + static_cast<size_t>(p) * kStatePage
                             : ee_get_scratchpad_base() + static_cast<size_t>(p - kRamPages) * kStatePage;
    };
    return s;
}

// this machine's record (online-mp.md 3): the pad as the game would read it now (the host's devices, or RAC3_PAD_SCRIPT's),
// the PC's item keys and the look. Buttons as the PS2 packet's bytes (pressed bits), the sticks in the packet's order (rx,
// ry, lx, ly) as their signed distance from RAC3's centre 0x80
void make_record(uint8_t* out) {
    PadState s = pad_host_seen();
    PadRecord r;
    r.buttons[0] = static_cast<uint8_t>(s.buttons >> 8);
    r.buttons[1] = static_cast<uint8_t>(s.buttons);
    const uint8_t sticks[4] = {s.rx, s.ry, s.lx, s.ly};
    for (int i = 0; i < 4; ++i) r.sticks[i] = static_cast<uint8_t>(sticks[i] ^ 0x80);
    bool next = false, prev = false;
    float look_x = 0.0f, look_y = 0.0f;
    host::host_pad_local(next, prev, look_x, look_y);
    r.flags = static_cast<uint8_t>(kPadRecordPresent | (next ? kPadRecordNext : 0) | (prev ? kPadRecordPrev : 0));
    r.look[0] = pad_record_quantise(look_x);
    r.look[1] = pad_record_quantise(look_y);
    pad_record_encode(r, out);
}

// the tick's records played: player 0's (slot 0, CoopSlots: one player per machine, the host's first), or every slot's
// merged (co-pilot). Every machine plays the quantised look, its own included, so all read the same
PadState g_tick_pad;
void apply_records(const std::vector<uint8_t>& all, size_t slots, Driver driver) {
    PadRecordMerge m;
    const CoopSlots table;
    if (driver == Driver::kCopilot) {
        for (size_t s = 0; s < slots; ++s) m.add(all.data() + s * kPadRecordSize);
    } else if (slots > 0) {
        m.add(all.data() + static_cast<size_t>(table.slot_of(1)) * kPadRecordSize);
    }
    uint8_t x[kPadRecordSize];
    m.finish(x);
    const PadRecord r = pad_record_decode(x);
    g_tick_pad.buttons = static_cast<uint16_t>((r.buttons[0] << 8) | r.buttons[1]);
    g_tick_pad.rx = static_cast<uint8_t>(r.sticks[0] ^ 0x80);
    g_tick_pad.ry = static_cast<uint8_t>(r.sticks[1] ^ 0x80);
    g_tick_pad.lx = static_cast<uint8_t>(r.sticks[2] ^ 0x80);
    g_tick_pad.ly = static_cast<uint8_t>(r.sticks[3] ^ 0x80);
    pad_host_online(&g_tick_pad);
    enhance::controls_host_items((r.flags & kPadRecordNext) != 0, (r.flags & kPadRecordPrev) != 0);
    enhance::controls_host_look(pad_record_unquantise(r.look[0]), pad_record_unquantise(r.look[1]));
}

struct Auto {
    int mode = -1;  // -1 not read; 0 off; 1 host; 2 join
    uint16_t port = kDefaultHostPort;
    std::string address;
    uint64_t at = 300;
    size_t players = 2;
    Driver driver = Driver::kHost;
};
Auto g_auto;

void auto_read() {
    g_auto.mode = 0;
    const char* e = std::getenv("RAC3_NET_AUTO");
    if (e == nullptr || *e == 0) return;
    const std::string v = e;
    if (v.rfind("host", 0) == 0) {
        g_auto.mode = 1;
        if (v.size() > 5 && v[4] == ':') g_auto.port = static_cast<uint16_t>(std::atoi(v.c_str() + 5));
    } else if (v.rfind("join:", 0) == 0) {
        g_auto.mode = 2;
        g_auto.address = v.substr(5);
    } else {
        std::printf("[net] RAC3_NET_AUTO=%s: not host[:port] nor join:<address>[:port]; off\n", e);
        return;
    }
    if (const char* a = std::getenv("RAC3_NET_AUTO_AT")) g_auto.at = std::strtoull(a, nullptr, 10);
    if (const char* n = std::getenv("RAC3_NET_AUTO_PLAYERS")) g_auto.players = static_cast<size_t>(std::max(1, std::atoi(n)));
    if (const char* d = std::getenv("RAC3_NET_AUTO_DRIVER")) g_auto.driver = std::strcmp(d, "copilot") == 0 ? Driver::kCopilot : Driver::kHost;
}

struct Play {
    Phase phase = Phase::kOff;
    std::unique_ptr<LobbyModel> lobby;
    LobbyState logged_lobby = LobbyState::kIdle;
    bool ready = false;
    Session* session = nullptr;
    std::unique_ptr<Lockstep> lockstep;
    Driver driver = Driver::kHost;
    std::string message;
    std::map<uint8_t, std::vector<uint8_t>> requests;  // the host: the guests' page hashes, by member
    size_t guests = 0;
    std::vector<std::vector<uint8_t>> blocks;  // the guest: the pages received, applied at a frame boundary
    uint32_t expect_pages = 0;
    uint64_t expect_hash = 0;
    uint64_t pages_moved = 0;
    int64_t last_tick = -1, hashed_tick = -1;
    uint64_t stalls = 0, frames = 0, desyncs = 0;
    std::string last_desync;
    Phase logged = Phase::kOff;
    bool waited_quiet = false;  // (the quiet-frame line printed once)
    std::vector<uint8_t> sound_table;  // (the guest: the host's kMsgSound, applied with the pages)
    int64_t clock_base = 0;     // (the session's clock at tick 0, unix seconds: the host's own time when it served)
    int join_tries = 0;        // (a guest that found no host yet: asked again every second, up to kJoinTries)
    uint64_t join_again_us = 0;
};
Play g;
constexpr int kJoinTries = 120;

const char* phase_name(Phase p) {
    switch (p) {
        case Phase::kOff: return "off";
        case Phase::kLobby: return "in the lobby";
        case Phase::kHostWait: return "waiting for the guests' state";
        case Phase::kGuestSend: return "sending the state's hashes";
        case Phase::kGuestWait: return "receiving the host's state";
        case Phase::kGuestApply: return "applying the host's state";
        case Phase::kPlaying: return "playing";
        case Phase::kFailed: return "failed";
        case Phase::kEnded: return "ended";
    }
    return "?";
}

const char* lobby_name(LobbyState s) {
    switch (s) {
        case LobbyState::kIdle: return "idle";
        case LobbyState::kOpening: return "opening";
        case LobbyState::kHosting: return "hosting";
        case LobbyState::kFinding: return "finding";
        case LobbyState::kConnecting: return "connecting";
        case LobbyState::kLobby: return "in the lobby";
        case LobbyState::kRunning: return "running";
        case LobbyState::kEnded: return "ended";
    }
    return "?";
}

void fail(const std::string& why) {
    g.phase = Phase::kFailed;
    g.message = why;
}

void log_phase(uint64_t host_frame) {
    if (g.phase == g.logged) return;
    g.logged = g.phase;
    std::printf("[net] host frame %llu: %s%s%s (pages moved %llu)\n", static_cast<unsigned long long>(host_frame), phase_name(g.phase),
                g.message.empty() ? "" : ": ", g.message.c_str(), static_cast<unsigned long long>(g.pages_moved));
    std::fflush(stdout);
}

void on_event(const SessionEvent& e) {
    switch (e.kind) {
        case SessionEvent::Kind::kMessage:
            if (e.type == kMsgHashes && g.session->is_host()) {
                g.requests[e.member] = e.data;
            } else if (e.type == kMsgPages && !g.session->is_host()) {
                g.blocks.push_back(e.data);
            } else if (e.type == kMsgSound && !g.session->is_host()) {
                g.sound_table = e.data;
            } else if (e.type == kMsgClock && !g.session->is_host() && e.data.size() >= 8) {
                std::memcpy(&g.clock_base, e.data.data(), 8);
            } else if (e.type == kMsgDone && !g.session->is_host() && e.data.size() >= 12) {
                std::memcpy(&g.expect_pages, e.data.data(), 4);
                std::memcpy(&g.expect_hash, e.data.data() + 4, 8);
                g.phase = Phase::kGuestApply;
            }
            break;
        case SessionEvent::Kind::kMemberLeft:
            g.message = "member " + std::to_string(e.member) + " left (its player now idle)";
            if (g.session->is_host() && g.phase == Phase::kHostWait && g.guests > 0) --g.guests;
            std::printf("[net] %s\n", g.message.c_str());
            break;
        case SessionEvent::Kind::kEnded:
            g.message = std::string("the session ended (") + reason_name(e.reason) + "); the game goes on offline";
            g.phase = Phase::kEnded;  // (the pad given back by online_frame, on the game's thread)
            break;
        default: break;
    }
}

// (online_frame and the keepalive thread: one at a time)
std::mutex g_mutex;
std::atomic<uint64_t> g_pumped_us{0};   // (the last pump, by either)
std::atomic<uint64_t> g_frame_us{0};    // (the last online_frame)
std::thread g_keepalive;
std::atomic<bool> g_keepalive_stop{false};

void pump() {
    if (!g.lockstep) return;
    g_pumped_us.store(now_us(), std::memory_order_relaxed);
    g.lockstep->update(now_us());
    SessionEvent e;
    while (g.lockstep->poll(e)) on_event(e);
    uint32_t tick = 0;
    uint8_t member = 0;
    while (g.lockstep->poll_desync(tick, member)) {
        ++g.desyncs;
        g.last_desync = "tick " + std::to_string(tick) + ", member " + std::to_string(member);
        std::printf("[net] out of sync: %s\n", g.last_desync.c_str());
        std::fflush(stdout);
    }
}

// the keepalive thread: a game frame can run for seconds (a level's load, a movie's start) without the main loop calling
// online_frame; the session then goes silent and its peers time out after 5 s (runs b2/b3: both machines stopped hearing
// each other near tick 600). While no frame pumped for 100 ms this thread pumps the Lockstep (and with it the session):
// acknowledgements, keepalives, the others' records kept. rac1's net_play has the same (its keepalive thread)
void keepalive_loop() {
    while (!g_keepalive_stop.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        if (now_us() - g_pumped_us.load(std::memory_order_relaxed) < 100'000) continue;
        std::unique_lock<std::mutex> lock(g_mutex, std::try_to_lock);
        if (!lock.owns_lock()) continue;
        if (g.lockstep && (g.phase == Phase::kPlaying || g.phase == Phase::kHostWait || g.phase == Phase::kGuestWait)) {
            const uint64_t gap = now_us() - g_frame_us.load(std::memory_order_relaxed);
            pump();
            static uint64_t told_for = 0;  // (the frame time a line was printed for: once a stall)
            if (gap >= 1'000'000 && told_for != g_frame_us.load()) {  // (once a stall, past a second: which machine, and when)
                told_for = g_frame_us.load();
                std::printf("[net] keepalive: no game frame for 1 s (tick %u, phase '%s'); the session kept alive\n",
                            g.lockstep->tick(), phase_name(g.phase));
                std::fflush(stdout);
            }
        }
    }
}

void play_start(Session& session, Driver driver) {
    g.session = &session;
    g.driver = driver;
    LockstepConfig c;
    c.input_size = kPadRecordSize;
    c.delay = 3;
    c.checksum_interval = 60;
    g.lockstep = std::make_unique<Lockstep>(session, c);
    if (!g.lockstep->valid()) return fail("lockstep: " + g.lockstep->error());
    size_t guests = 0;
    for (const SessionPlayer& p : session.roster().players)
        if (p.member != kHostMember && p.local_index == 0) ++guests;
    g.guests = guests;
    g.phase = session.is_host() ? (guests == 0 ? Phase::kPlaying : Phase::kHostWait) : Phase::kGuestSend;
    g_pumped_us.store(now_us());
    if (!g_keepalive.joinable()) g_keepalive = std::thread(keepalive_loop);
}

// the scripted lobby: false while it holds the frames
bool lobby_frame(uint64_t host_frame) {
    if (!g.lobby && now_us() < g.join_again_us) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return false;
    }
    if (!g.lobby) {
        const std::string name = g_auto.mode == 1 ? "host" : "guest";
        LobbyConfig c;
        c.hello.game_id = 3;
        c.hello.build = "rac3-online-a";
        c.hello.capabilities = {{"rac3.play", 1, true}, {kCapabilityLockstep, 1, true}};
        c.host_port = g_auto.port;
        g.lobby = std::make_unique<LobbyModel>(c);
        if (g_auto.mode == 1) {
            HostOptions o;
            o.local_names = {name};
            o.name = "rac3 auto";
            o.max_players = static_cast<uint8_t>(std::max<size_t>(g_auto.players, 2));
            o.relay = false;
            o.game_settings = {static_cast<uint8_t>(g_auto.driver)};
            g.lobby->host(o, now_us());
        } else {
            std::string err;
            const Address at = UdpTransport::resolve(g_auto.address, kDefaultHostPort, &err);
            if (at.family == Address::Family::kNone) {
                fail("cannot resolve " + g_auto.address + ": " + err);
                return true;
            }
            g.lobby->join_address(at, {name}, now_us());
        }
        std::printf("[net] host frame %llu: %s\n", static_cast<unsigned long long>(host_frame), g_auto.mode == 1 ? "hosting" : "joining");
    }
    LobbyModel& l = *g.lobby;
    l.update(now_us());
    SessionEvent e;
    while (l.poll(e)) {
    }
    if (l.state() != g.logged_lobby) {
        g.logged_lobby = l.state();
        std::printf("[net] lobby: %s\n", lobby_name(l.state()));
        std::fflush(stdout);
    }
    switch (l.state()) {
        case LobbyState::kEnded:
            // (a guest started before its host, or the host not listening yet: the join again in a second)
            if (g_auto.mode == 2 && ++g.join_tries <= kJoinTries) {
                std::printf("[net] host frame %llu: no host yet (%s), joining again in a second (%d)\n",
                            static_cast<unsigned long long>(host_frame), l.end().detail.c_str(), g.join_tries);
                std::fflush(stdout);
                g.lobby.reset();
                g.logged_lobby = LobbyState::kIdle;
                g.join_again_us = now_us() + 1'000'000;
                return false;
            }
            fail(std::string("the lobby ended: ") + l.end().detail);
            return true;
        case LobbyState::kHosting:
        case LobbyState::kLobby:
            if (!g.ready) {
                g.ready = true;
                l.set_ready(true);
            }
            if (l.is_host()) {
                size_t ready = 0;
                for (const LobbyRow& r : l.rows()) ready += r.ready ? 1 : 0;
                if (l.rows().size() >= g_auto.players && ready == l.rows().size() && l.start(now_us()))
                    std::printf("[net] host frame %llu: started with %zu players\n", static_cast<unsigned long long>(host_frame), l.rows().size());
            }
            break;
        default: break;
    }
    if (l.state() == LobbyState::kRunning && l.session()) {
        const std::vector<uint8_t> gs = l.game_settings();
        play_start(*l.session(), !gs.empty() && gs[0] == 1 ? Driver::kCopilot : Driver::kHost);
        return false;  // (the play holds the frame from here: the state transfer first)
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));  // (a headless run holds here: the frames wait for the lobby)
    return false;
}

void guest_send_hashes() {
    std::vector<uint8_t> body;
    state_page_hashes(state_source(), body);
    if (!g.session->send_block(kHostMember, kMsgHashes, body.data(), body.size())) fail("could not send the state's hashes");
    else g.phase = Phase::kGuestWait;
}

// the host's local time as if it were UTC (unix seconds): read back with gmtime on every machine, the host's wall clock
// whatever each machine's time zone
int64_t host_local_clock() {
    const std::time_t now = std::time(nullptr);
    std::tm t{};
    rac::platform::local_time(now, &t);
#if defined(_WIN32)
    return static_cast<int64_t>(_mkgmtime(&t));
#else
    return static_cast<int64_t>(timegm(&t));
#endif
}

void host_serve() {
    if (g.clock_base == 0) g.clock_base = host_local_clock();
    const StateSource src = state_source();
    const uint64_t hash = state_hash(src);
    const std::vector<uint8_t> sound = snd989_iop_net_table();
    uint32_t served = 0;
    for (const auto& [member, req] : g.requests) {
        uint32_t n = 0;
        if (req.size() >= 4) std::memcpy(&n, req.data(), 4);
        bool ok = n == src.pages && req.size() == 4 + static_cast<size_t>(n) * 8;
        const std::vector<uint32_t> differ = ok ? state_pages_differing(src, req.data() + 4, n) : std::vector<uint32_t>{};
        for (size_t at = 0; at < differ.size() && ok; at += kStatePagesPerBlock) {
            const std::vector<uint8_t> b = state_pages_block(src, differ, at);
            ok = g.session->send_block(member, kMsgPages, b.data(), b.size());
        }
        if (!ok) {
            g.session->kick(member);
            std::printf("[net] member %u removed: its state's hashes were not this game's, or its transfer failed\n", member);
            if (g.guests > 0) --g.guests;
            continue;
        }
        g.session->send(member, Channel::kReliable, kMsgClock, &g.clock_base, 8);
        g.session->send(member, Channel::kReliable, kMsgSound, sound.data(), sound.size());
        ++served;
        uint8_t done[12];
        const uint32_t sent = static_cast<uint32_t>(differ.size());
        std::memcpy(done, &sent, 4);
        std::memcpy(done + 4, &hash, 8);
        g.session->send(member, Channel::kReliable, kMsgDone, done, sizeof done);
        g.pages_moved += sent;
    }
    g.requests.clear();
    // (the game's IOP the same on every machine from tick 0: its sounds, voices, streams, handles, clocks and random numbers
    // are not in EE memory and each machine's own history; runs e1/e2 differed from tick 1 in the sound slots 0x1a3170..,
    // the music manager 0x1ccfd0... The host resets after serving, each guest after applying: between the same two frames)
    if (served > 0) {
        const std::string why = snd989_iop_net_reset(sound);
        std::printf("[net] the sound driver reset for tick 0 (%zu banks)%s%s\n", sound.size() >= 8 ? (sound.size() - 8) / 12 : 0,
                    why.empty() ? "" : ": ", why.c_str());
    }
    g.phase = Phase::kPlaying;
}

void guest_apply() {
    const StateSource src = state_source();
    uint32_t applied = 0;
    for (const std::vector<uint8_t>& b : g.blocks) applied += state_pages_apply(src, b.data(), b.size());
    g.blocks.clear();
    g.pages_moved = applied;
    if (applied != g.expect_pages) return fail("the state transfer is incomplete");
    if (state_hash(src) != g.expect_hash) return fail("the state after the transfer is not the host's (state outside the EE's memory?)");
    const std::string why = snd989_iop_net_reset(g.sound_table);  // (as the host after serving: host_serve)
    if (!why.empty()) return fail(why.c_str());
    std::printf("[net] the sound driver reset for tick 0 (%zu banks)\n", g.sound_table.size() >= 8 ? (g.sound_table.size() - 8) / 12 : 0);
    g.phase = Phase::kPlaying;
}

}  // namespace

void online_exit(uint64_t host_frame) {
    g_keepalive_stop.store(true);
    if (g_keepalive.joinable()) g_keepalive.join();
    if (g.phase == Phase::kOff) return;
    std::printf("[net] host frame %llu: the process ends in phase '%s' at tick %lld (frames %llu, held %llu, desyncs %llu)\n",
                static_cast<unsigned long long>(host_frame), phase_name(g.phase), static_cast<long long>(g.last_tick),
                static_cast<unsigned long long>(g.frames), static_cast<unsigned long long>(g.stalls), static_cast<unsigned long long>(g.desyncs));
    if (g.session != nullptr && g.phase != Phase::kEnded && g.phase != Phase::kFailed) {
        g.session->leave(now_us());
        std::printf("[net] left the session on the way out (its members told)\n");
    }
    std::fflush(stdout);
}

bool online_wanted() {
    if (g_auto.mode < 0) auto_read();
    return g_auto.mode > 0;
}

bool online_frame(uint64_t host_frame) {
    if (!online_wanted() || host_frame < g_auto.at) return true;
    std::lock_guard<std::mutex> lock(g_mutex);
    g_frame_us.store(now_us(), std::memory_order_relaxed);
    if (g.phase == Phase::kOff) g.phase = Phase::kLobby;
    if (g.phase == Phase::kLobby) {
        const bool go = lobby_frame(host_frame);
        log_phase(host_frame);
        if (go && g.phase == Phase::kLobby) g.phase = Phase::kFailed;
        return go;
    }
    if (g.phase == Phase::kEnded || g.phase == Phase::kFailed) {
        pad_host_online(nullptr);
        log_phase(host_frame);
        return true;  // (offline: the game goes on with this machine's pad)
    }
    pump();
    log_phase(host_frame);
    if (host_frame % 600 == 0 && g.lockstep) {  // (every 600 host frames, held ones too: where the play stands)
        std::printf("[net] host frame %llu: %s, tick %u, frames %llu, held %llu, desyncs %llu\n", static_cast<unsigned long long>(host_frame),
                    phase_name(g.phase), g.lockstep->tick(), static_cast<unsigned long long>(g.frames),
                    static_cast<unsigned long long>(g.stalls), static_cast<unsigned long long>(g.desyncs));
        std::fflush(stdout);
    }
    // (a quiet frame for the transfer, run b1: a movie's decoder and its sound stream are host state the pages do not
    // carry; a guest that took the host's pages in the intro movie aborted. The machine plays on alone until its movie
    // ends: the guest before it sends its hashes, the host before it serves)
    const bool quiet = !movie_hw_is_open();
    if (!quiet && (g.phase == Phase::kGuestSend || g.phase == Phase::kHostWait)) {
        if (!g.waited_quiet) {
            g.waited_quiet = true;
            std::printf("[net] host frame %llu: a movie plays: the transfer waits for its end (this machine plays on alone)\n",
                        static_cast<unsigned long long>(host_frame));
            std::fflush(stdout);
        }
        return true;
    }
    switch (g.phase) {
        case Phase::kGuestSend: guest_send_hashes(); return false;
        case Phase::kGuestApply: guest_apply(); log_phase(host_frame); return false;
        case Phase::kHostWait:
            if (g.requests.size() >= g.guests) host_serve();
            if (g.phase != Phase::kPlaying) {
                std::this_thread::sleep_for(std::chrono::microseconds(500));
                return false;
            }
            break;
        case Phase::kPlaying: break;
        default:
            std::this_thread::sleep_for(std::chrono::microseconds(500));
            return false;
    }
    Lockstep& ls = *g.lockstep;
    // (the state after tick last_tick, hashed once when due: every machine at the same tick)
    if (g.last_tick >= 0 && g.hashed_tick != g.last_tick) {
        g.hashed_tick = g.last_tick;
        if (ls.checksum_due(static_cast<uint32_t>(g.last_tick))) ls.report_checksum(static_cast<uint32_t>(g.last_tick), state_hash(state_source()));
    }
    if (ls.needs_input()) {
        std::vector<uint8_t> mine(ls.local_count() * kPadRecordSize, 0);  // (one player a machine: its first; others idle)
        if (!mine.empty()) make_record(mine.data());
        ls.submit(mine.data());
    }
    std::vector<uint8_t> all;
    const uint32_t tick = ls.tick();
    if (!ls.advance(all)) {
        ++g.stalls;
        std::this_thread::sleep_for(std::chrono::microseconds(500));  // (a headless run waits here for the others' records)
        return false;
    }
    apply_records(all, ls.slot_count(), g.driver);
    // (the game's clock, sceCdReadClock: the session's, the host's time at tick 0 plus the ticks at 60 a second, on every
    // machine: RAC3 keeps the time it read in RAM, 0x140b00 / 0x1d4be0, and level 16's state follows it; runs b4-b7 were out
    // of sync from tick 0. rac1's kMsgClock the same)
    if (g.clock_base == 0 && g.session->is_host()) g.clock_base = host_local_clock();
    if (g.clock_base != 0) g_iop_clock_net.store(g.clock_base + static_cast<int64_t>(tick / 60), std::memory_order_relaxed);
    g.last_tick = tick;
    ++g.frames;
    if (g.frames % 600 == 0) {
        std::printf("[net] host frame %llu: tick %u, frames %llu, held %llu, desyncs %llu%s%s\n", static_cast<unsigned long long>(host_frame),
                    tick, static_cast<unsigned long long>(g.frames), static_cast<unsigned long long>(g.stalls),
                    static_cast<unsigned long long>(g.desyncs), g.desyncs ? ", last " : "", g.last_desync.c_str());
        std::fflush(stdout);
    }
    return true;
}

}  // namespace rac3::online
