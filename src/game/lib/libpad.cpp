#include <game/lib/libpad.h>
#include <game/lib/libpad_host.h>
#include <game/level_map.h>

#include <runtime/kernel/ee_memory.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <vector>

namespace rac3 {

namespace {

PadState g_pad;        // port 0's pad, as the host set it
PadState g_host;       // (testing) the host's pad while RAC3_PAD_SCRIPT runs: merged into what the game reads (seen) when not idle
std::atomic<uint32_t> g_motors{0};  // the motors as the game set them (bit 8 the small one, the low byte the big one's level): the
std::atomic<uint64_t> g_motor_sets{0};  // game's thread writes them, the host's reads (host_pad.cpp)
bool g_open = false;   // port 0 slot 0 opened (scePadPortOpen)

bool host_pad(int32_t port, int32_t slot) { return port == 0 && slot == 0; }

// What the game reads: the pad; with a pad script, its buttons and the host's (the host's sticks where they are not centred) once
// the host's pad holds anything (testing: RAC3_HOST_INPUT's mouse and keys beside a pad script, src/host/host_pad.cpp). An idle
// host pad (every headless run without it) leaves the script's state as it is.
PadState g_online;         // (online: the tick's pad, src/net/online.h)
bool g_online_on = false;
PadState seen() {
    if (g_online_on) return g_online;
    const PadState& h = g_host;
    if (h.buttons == 0 && h.lx == 0x80 && h.ly == 0x80 && h.rx == 0x80 && h.ry == 0x80) return g_pad;
    PadState s = g_pad;
    s.buttons = static_cast<uint16_t>(s.buttons | h.buttons);
    if (h.lx != 0x80) s.lx = h.lx;
    if (h.ly != 0x80) s.ly = h.ly;
    if (h.rx != 0x80) s.rx = h.rx;
    if (h.ry != 0x80) s.ry = h.ry;
    return s;
}

// --- the script (testing) ---
struct Step {
    uint64_t frame;
    PadState state;
};
std::vector<Step> g_script;
size_t g_next = 0;
bool g_script_read = false;

uint16_t button_of(const std::string& n) {
    static const struct {
        const char* name;
        uint16_t bit;
    } kNames[] = {{"start", kPadStart}, {"select", kPadSelect}, {"cross", kPadCross}, {"circle", kPadCircle}, {"square", kPadSquare},
                  {"triangle", kPadTriangle}, {"up", kPadUp}, {"down", kPadDown}, {"left", kPadLeft}, {"right", kPadRight},
                  {"l1", kPadL1}, {"l2", kPadL2}, {"r1", kPadR1}, {"r2", kPadR2}, {"l3", kPadL3}, {"r3", kPadR3}};
    for (const auto& k : kNames)
        if (n == k.name) return k.bit;
    std::fprintf(stderr, "[pad] RAC3_PAD_SCRIPT: no button '%s'\n", n.c_str());
    return 0;
}

void read_script() {
    g_script_read = true;
    const char* s = std::getenv("RAC3_PAD_SCRIPT");
    if (s == nullptr) return;
    const std::string all(s);
    size_t i = 0;
    while (i < all.size()) {
        size_t j = all.find(',', i);
        if (j == std::string::npos) j = all.size();
        const std::string item = all.substr(i, j - i);
        const size_t colon = item.find(':');
        if (colon != std::string::npos) {
            Step st{std::strtoull(item.c_str(), nullptr, 10), PadState{}};
            const std::string names = item.substr(colon + 1);
            size_t k = 0;
            while (k < names.size()) {
                size_t e = names.find('+', k);
                if (e == std::string::npos) e = names.size();
                const std::string n = names.substr(k, e - k);
                if (n == "lu") st.state.ly = 0x00;
                else if (n == "ld") st.state.ly = 0xff;
                else if (n == "ll") st.state.lx = 0x00;
                else if (n == "lr") st.state.lx = 0xff;
                else if (n == "ru") st.state.ry = 0x00;
                else if (n == "rd") st.state.ry = 0xff;
                else if (n == "rl") st.state.rx = 0x00;
                else if (n == "rr") st.state.rx = 0xff;
                else if (n != "-" && !n.empty()) st.state.buttons |= button_of(n);
                k = e + 1;
            }
            g_script.push_back(st);
        }
        i = j + 1;
    }
}

}  // namespace

// orig: 0x0012ea38
int32_t mtap_init() { return 1; }

// orig: 0x0012eb40
int32_t mtap_port_open(int32_t) { return 1; }

// orig: 0x0012ebb8
int32_t mtap_get_connection(int32_t) { return 0; }

// orig: 0x0012ec90
int32_t pad_init(int32_t) { return 1; }

// orig: 0x0012f0b8
int32_t pad_port_open(int32_t port, int32_t slot, uint32_t) {
    if (host_pad(port, slot)) g_open = true;
    return 1;
}

// orig: 0x0012f470
int32_t pad_get_state(int32_t port, int32_t slot) { return host_pad(port, slot) && g_open ? 6 : 0; }

// orig: 0x0012f5a8
int32_t pad_get_req_state(int32_t, int32_t) { return 0; }

// orig: 0x0012f728
int32_t pad_info_mode(int32_t port, int32_t slot, int32_t term, int32_t offs) {
    if (!host_pad(port, slot) || !g_open) return 0;
    switch (term) {
    case 1:
    case 2:
        return 7;
    case 4:
        return offs == -1 ? 2 : offs == 0 ? 4 : offs == 1 ? 7 : 0;
    default:
        return 0;
    }
}

// orig: 0x0012f860
int32_t pad_set_main_mode(int32_t, int32_t, int32_t, int32_t) { return 1; }

// orig: 0x0012f608
int32_t pad_info_act(int32_t port, int32_t slot, int32_t actno, int32_t term) {
    if (!host_pad(port, slot) || !g_open) return 0;
    if (actno == -1) return 2;
    static const int32_t kAct[2][4] = {{0, 1, 1, 1}, {1, 1, 1, 2}};
    return actno >= 0 && actno < 2 && term >= 0 && term < 4 ? kAct[actno][term] : 0;
}

// orig: 0x0012f9e0
int32_t pad_set_act_align(int32_t, int32_t, uint32_t) { return 1; }

// orig: 0x0012fc18
int32_t pad_info_press_mode(int32_t port, int32_t slot) { return host_pad(port, slot) && g_open ? 1 : 0; }

// orig: 0x0012fc78
int32_t pad_enter_press_mode(int32_t, int32_t) { return 1; }

// orig: 0x0012f3f8
int32_t pad_read(int32_t port, int32_t slot, uint32_t data) {
    if (!host_pad(port, slot) || !g_open) return 0;
    const PadState s = seen();
    const uint16_t raw = static_cast<uint16_t>(~s.buttons);
    uint8_t d[32] = {};
    d[0] = 0;
    d[1] = 0x79;
    d[2] = static_cast<uint8_t>(raw >> 8);
    d[3] = static_cast<uint8_t>(raw);
    d[4] = s.rx;
    d[5] = s.ry;
    d[6] = s.lx;
    d[7] = s.ly;
    // the pressures: right left up down triangle circle cross square l1 r1 l2 r2
    const uint16_t order[12] = {kPadRight, kPadLeft, kPadUp, kPadDown, kPadTriangle, kPadCircle, kPadCross, kPadSquare, kPadL1, kPadR1, kPadL2, kPadR2};
    for (int i = 0; i < 12; ++i) d[8 + i] = (s.buttons & order[i]) != 0 ? 0xff : 0;
    for (uint32_t i = 0; i < 32; ++i) ee_write<uint8_t>(data + i, d[i]);
    return 32;
}

// orig: 0x0012f918
int32_t pad_set_act_direct(int32_t port, int32_t slot, uint32_t data) {
    if (host_pad(port, slot)) {
        g_motors.store((ee_read<uint8_t>(data) != 0 ? 0x100u : 0u) | ee_read<uint8_t>(data + 1), std::memory_order_relaxed);
        g_motor_sets.fetch_add(1, std::memory_order_release);
    }
    return 1;
}

void pad_host_set(const PadState& s) {
    if (!g_script_read) read_script();
    if (g_script.empty()) g_pad = s;  // (testing: RAC3_PAD_SCRIPT's presses, not the host's; the host's beside them, seen())
    else g_host = s;
}

// orig: (none) testing (RAC3_AUTOPILOT=<from>-<to>:x/y;x/y[/j]..[,<from>-<to>:..]): from those host frames the left stick pushed toward
// each point in turn (the level's x / y), from Ratchet's position 0x1a4c60 and the camera's yaw 0x1e2ad8 (forward = (cos, sin)),
// the next point once within 1.5; stuck for 40 frames, or toward a point written x/y/j, a double jump (cross 8 frames, 4 not, 8). The pad script's buttons are kept. Steering
// a pad script through a level, a test only.
void autopilot(uint64_t frame) {
    struct Leg {
        uint64_t from, to;
        std::vector<std::pair<float, float>> pts;
        std::vector<bool> jump;  // (a point written x/y/j: a double jump as it becomes the target)
    };
    static std::vector<Leg> legs;
    static bool read = false;
    static size_t cur_leg = ~size_t{0}, cur_pt = 0;
    static float best = 1e9f;
    static uint64_t best_frame = 0, jump_until = 0;
    if (!read) {
        read = true;
        const char* e = std::getenv("RAC3_AUTOPILOT");
        for (const char* p = e; p != nullptr && *p != '\0';) {
            char* q = nullptr;
            Leg l{std::strtoull(p, &q, 10), 0, {}};
            l.to = *q == '-' ? std::strtoull(q + 1, &q, 10) : l.from;
            if (*q != ':') break;
            ++q;
            for (;;) {
                const float x = std::strtof(q, &q);
                if (*q != '/') break;
                const float y = std::strtof(q + 1, &q);
                l.pts.emplace_back(x, y);
                l.jump.push_back(q[0] == '/' && q[1] == 'j');
                if (l.jump.back()) q += 2;
                if (*q != ';') break;
                ++q;
            }
            legs.push_back(l);
            if (*q != ',') break;
            p = q + 1;
        }
    }
    size_t li = 0;
    while (li < legs.size() && !(frame >= legs[li].from && frame <= legs[li].to)) ++li;
    if (li == legs.size()) return;
    if (li != cur_leg) {
        cur_leg = li;
        cur_pt = 0;
        best = 1e9f;
        best_frame = frame;
        if (!legs[li].pts.empty() && legs[li].jump[0]) jump_until = frame + 20;
    }
    const Leg& l = legs[li];
    float x, y, yaw;
    std::memcpy(&x, ee_get_ram_base() + 0x1a4c60, 4);
    std::memcpy(&y, ee_get_ram_base() + 0x1a4c64, 4);
    std::memcpy(&yaw, ee_get_ram_base() + LV(0x1e2ad8), 4);
    while (cur_pt < l.pts.size() && std::hypot(l.pts[cur_pt].first - x, l.pts[cur_pt].second - y) < 1.5f) {
        std::fprintf(stderr, "[autopilot] frame %llu: point %zu (%.1f, %.1f) reached\n", static_cast<unsigned long long>(frame), cur_pt,
                     l.pts[cur_pt].first, l.pts[cur_pt].second);
        ++cur_pt;
        best = 1e9f;
        best_frame = frame;
        if (cur_pt < l.pts.size() && l.jump[cur_pt]) jump_until = frame + 20;
    }
    if (cur_pt == l.pts.size()) {
        g_pad.lx = g_pad.ly = 0x80;
        return;
    }
    const float vx = l.pts[cur_pt].first - x, vy = l.pts[cur_pt].second - y, dist = std::hypot(vx, vy);
    if (dist < best - 0.25f) {
        best = dist;
        best_frame = frame;
    } else if (frame - best_frame > 40 && frame >= jump_until + 20) {
        jump_until = frame + 20;
        best_frame = frame;
    }
    const float fwd = (vx * std::cos(yaw) + vy * std::sin(yaw)) / dist, right = (vx * std::sin(yaw) - vy * std::cos(yaw)) / dist;
    const float m = std::max(std::fabs(fwd), std::fabs(right));
    g_pad.lx = static_cast<uint8_t>(std::lround(128.0f + 127.0f * right / m));
    g_pad.ly = static_cast<uint8_t>(std::lround(128.0f - 127.0f * fwd / m));
    if (frame < jump_until && (frame + 12 < jump_until || frame + 8 >= jump_until)) g_pad.buttons |= kPadCross;  // (a double jump)
    else if (frame <= jump_until) g_pad.buttons &= static_cast<uint16_t>(~kPadCross);
}

void pad_host_frame(uint64_t frame) {
    if (!g_script_read) read_script();
    while (g_next < g_script.size() && g_script[g_next].frame <= frame) {
        g_pad = g_script[g_next].state;
        std::fprintf(stderr, "[pad] frame %llu: buttons %04x\n", static_cast<unsigned long long>(frame), g_pad.buttons);
        ++g_next;
    }
    autopilot(frame);
}

PadState pad_host_seen() { return seen(); }

// (online: declared in src/net/online.cpp only, so libpad.h, a generator input, stays as it was)
void pad_host_online(const PadState* s);
void pad_host_online(const PadState* s) {
    g_online_on = s != nullptr;
    if (s != nullptr) g_online = *s;
}

PadMotors pad_host_motors() {
    const uint32_t m = g_motors.load(std::memory_order_relaxed);
    return PadMotors{(m & 0x100u) != 0, static_cast<uint8_t>(m)};
}

uint64_t pad_host_motor_sets() { return g_motor_sets.load(std::memory_order_acquire); }

}  // namespace rac3
