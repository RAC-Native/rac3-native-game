#include <game/lib/libpad.h>

#include <runtime/kernel/ee_memory.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace rac3 {

namespace {

PadState g_pad;        // port 0's pad, as the host set it
PadMotors g_motors;
bool g_open = false;   // port 0 slot 0 opened (scePadPortOpen)

bool host_pad(int32_t port, int32_t slot) { return port == 0 && slot == 0; }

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
    const PadState& s = g_pad;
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
        g_motors.small = ee_read<uint8_t>(data) != 0;
        g_motors.big = ee_read<uint8_t>(data + 1);
    }
    return 1;
}

void pad_host_set(const PadState& s) {
    if (!g_script_read) read_script();
    if (g_script.empty()) g_pad = s;  // (testing: RAC3_PAD_SCRIPT's presses, not the host's)
}

void pad_host_frame(uint64_t frame) {
    if (!g_script_read) read_script();
    while (g_next < g_script.size() && g_script[g_next].frame <= frame) {
        g_pad = g_script[g_next].state;
        std::fprintf(stderr, "[pad] frame %llu: buttons %04x\n", static_cast<unsigned long long>(frame), g_pad.buttons);
        ++g_next;
    }
}

PadState pad_host_seen() { return g_pad; }

PadMotors pad_host_motors() { return g_motors; }

}  // namespace rac3
