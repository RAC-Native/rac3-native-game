// First Agents (first_agents.h). Host code, not a port: the robot's own code runs from the player's disc.
#include <enhance/first_agents.h>

#include <enhance/advanced.h>
#include <formats/level_container.h>
#include <game/common.h>
#include <game/dispatch.h>
#include <game/level_load_notes.h>
#include <game/level_map.h>
#include <game/lib/ee_regs.h>
#include <rac/ps2/ee_interpreter.h>
#include <runtime/kernel/disc.h>
#include <runtime/kernel/ee_memory.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace rac3::enhance {

namespace {
using formats::PrimaryRange;
using formats::read_u32;

constexpr int kRobotLevel = 7, kRoundWorld = 11;
constexpr uint32_t kRobotClass = 6228, kAgentClass = 6874, kGloveClass = 6226;

// ---- level 7's, on the disc ----
constexpr uint32_t kCode = 0x0035a4f8, kCodeSize = 0x1fd8;       // class 6228's functions, its update first
constexpr uint32_t kDraw = 0x0035b9b8;                           // the one it hands to a draw list by address
constexpr uint32_t kStates = 0x002c0290, kStatesCount = 9;       // its update's jump table
constexpr uint32_t kCodeSum = 0x7ce46afe, kModelSum = 0xf8819253;  // (FNV-1a 32)
constexpr uint32_t kModelSize = 0x1f3c0;
constexpr uint32_t kSide = 128, kTexels = kSide * kSide + kSide / 2 * (kSide / 2), kPalette = 1024;

// ---- level 1's, through LV(): the level in memory's ----
constexpr uint32_t kClassTable = 0x002f6880;   // the classes' code: class, update, handlers; ended by -1
constexpr uint32_t kPrimary = 0x001d4b50;      // (core) the level's primary file as read
constexpr uint32_t kCount = 0x001dd728;        // the agents out
constexpr uint32_t kAgents = 0x001e2290;       // the agents out, eight places (the robot had its own list of eight in level 7)
constexpr uint32_t kGuards = 0x001e2280;       // the guards, four places
constexpr uint32_t kUntarget = 0x003f3d38;     // the maker's 0x3f3ce0 undone: out of the list of what enemies go for
constexpr uint32_t kDelete = 0x00436220;       // a moby deleted

// Addresses the robot's code builds: the two instructions' places in it and level 1's address of the thing
struct Built {
    uint16_t hi, lo;
    uint32_t level1;
};
constexpr uint32_t kOwnStates = 1, kOwnDraw = 2;  // (not addresses: its jump table, its draw function)
constexpr Built kBuilt[] = {
    {0x0040, 0x0048, kOwnStates}, {0x0068, 0x0074, 0x001a71a0}, {0x00e4, 0x00fc, 0x001a4c60}, {0x00e4, 0x027c, 0x001a4c60},
    {0x048c, 0x0494, 0x001eaa98}, {0x08e0, 0x08e8, 0x001eaa98}, {0x0e28, 0x0e68, 0x001a4c60}, {0x0e5c, 0x0e68, 0x001a4c60},
    {0x0e84, 0x0f24, 0x001a4c60}, {0x0e84, 0x1014, 0x001a4c60}, {0x0e84, 0x1028, 0x001a4c60}, {0x1690, 0x169c, kOwnDraw},
    {0x16c4, 0x16c8, kAgents},    {0x16f8, 0x1700, 0x00142617}, {0x1708, 0x171c, 0x002c5640}, {0x1824, 0x1828, kCount},
    {0x18f4, 0x18f8, 0x001a4be0}, {0x194c, 0x1950, 0x001eaa80}, {0x199c, 0x1ab4, 0x001eaaa0}, {0x199c, 0x1ac8, 0x001eaaa0},
    {0x199c, 0x1bfc, 0x001eaaa0}, {0x199c, 0x1c10, 0x001eaaa0}, {0x1d30, 0x1d34, 0x001eaa98}, {0x1e6c, 0x1e78, 0x001eaac0},
};
constexpr uint32_t kCountStore = 0x1838;  // `sw v0, count(gp)`
constexpr uint32_t kNeverSet = 0x1624;    // `lw v1, 0x1dd6f0(gp)`: a word of level 7's that nothing there writes, no other level's: zero

// What it calls: level 7's address, level 1's
struct Callee {
    uint32_t level7, level1;
};
constexpr Callee kCallees[] = {
    {0x453488, 0x452ec8}, {0x4579d8, 0x458a70}, {0x40c8f8, 0x40bfe8}, {0x4564f8, 0x457590}, {0x40cda0, 0x40c490}, {0x4460c8, 0x445758},
    {0x4421e8, 0x441c78}, {0x442528, 0x441fb8}, {0x440c98, 0x440728}, {0x3faa58, 0x3f9498}, {0x436dc0, 0x436500}, {0x40ccd8, 0x40c3c8},
    {0x40ccf0, 0x40c3e0}, {0x445c70, 0x445300}, {0x456690, 0x457728}, {0x44b888, 0x44af40}, {0x440db8, 0x440848}, {0x440ee8, 0x440978},
    {0x440e30, 0x4408c0}, {0x40c3a0, 0x40ba90}, {0x437f58, 0x437698}, {0x4096e8, 0x4082b0}, {0x44d300, 0x44cd90}, {0x4039f8, 0x402498},
    {0x4c3010, 0x4c41e8}, {0x392060, 0x3914c0}, {0x32cc58, 0x32fe90}, {0x436ae0, kDelete},  {0x3f9a08, 0x3f8448}, {0x40c878, 0x40bf68},
    {0x40d7d8, 0x40cec8}, {0x443608, 0x443140}, {0x436730, 0x435e70}, {0x4a5cd8, 0x4a6df8},
};

uint32_t fnv(const uint8_t* p, size_t n) {
    uint32_t h = 0x811c9dc5u;
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 0x01000193u;
    return h;
}

// ---- the robot, read once ----
struct Robot {
    std::vector<uint8_t> model, texels, palette;
    std::vector<uint32_t> code, states;
};

// the record of moby class `c` in an index (its offset in it; 0: none), read by `at(offset)`
template <typename Read>
uint32_t class_record(Read at, uint32_t c) {
    const uint32_t n = at(0x18), table = at(0x1c);
    for (uint32_t i = 0; i < n; ++i)
        if (at(table + 0x20 * i + 4) == c) return table + 0x20 * i;
    return 0;
}

bool robot_read(Robot& r, std::string& error) {
    formats::Disc disc;
    formats::LevelFiles files;
    std::vector<uint8_t> overlay, index, gs_ram, data;
    if (disc_other_region()) return error = "the disc is not the North American one", false;
    if (!disc.open(disc_path(), error) || !formats::read_level_files(disc, kRobotLevel, files, error) ||
        !formats::primary_range(files, PrimaryRange::Overlay, overlay, error) || !formats::primary_range(files, PrimaryRange::CoreIndex, index, error) ||
        !formats::primary_range(files, PrimaryRange::GsRam, gs_ram, error) || !formats::primary_range(files, PrimaryRange::CoreData, data, error))
        return false;
    // the code: the overlay's records (destination, size, type, entry, then the bytes)
    auto words = [&](uint32_t from, uint32_t n) {
        std::vector<uint32_t> out;
        for (size_t p = 0; p + 16 <= overlay.size();) {
            const uint32_t dest = read_u32(overlay, p), size = read_u32(overlay, p + 4);
            if (from >= dest && from - dest < size && n * 4 <= size - (from - dest) && p + 16 + size <= overlay.size()) {
                out.resize(n);
                std::memcpy(out.data(), overlay.data() + p + 16 + (from - dest), n * 4);
                break;
            }
            if (size > overlay.size()) break;
            p += 16 + size;
        }
        return out;
    };
    r.code = words(kCode, kCodeSize / 4);
    r.states = words(kStates, kStatesCount);
    const uint32_t rec = class_record([&](uint32_t a) { return read_u32(index, a); }, kRobotClass);
    if (r.code.empty() || r.states.empty() || rec == 0 || rec + 0x20 > index.size()) return error = "level 7 does not have the robot", false;
    const uint32_t model = read_u32(index, rec), tex = read_u32(index, 0x3c) + 16u * index[rec + 0x10];
    const uint32_t texels = read_u32(index, 0x60) + read_u32(index, tex), palette = (read_u32(index, tex + 8) >> 16) * 256u;
    auto cut = [](const std::vector<uint8_t>& from, uint32_t at, uint32_t n, std::vector<uint8_t>& out) {
        if (at > from.size() || n > from.size() - at) return false;
        out.assign(from.begin() + at, from.begin() + at + n);
        return true;
    };
    if (read_u32(index, tex + 4) != (kSide << 16 | kSide) || !cut(data, model, kModelSize, r.model) || !cut(data, texels, kTexels, r.texels) ||
        !cut(gs_ram, palette, kPalette, r.palette))
        return error = "level 7's robot is not as expected", false;
    if (fnv(reinterpret_cast<const uint8_t*>(r.code.data()), kCodeSize) != kCodeSum || fnv(r.model.data(), kModelSize) != kModelSum)
        return error = "level 7's robot is not the one known", false;
    return true;
}

const Robot* robot() {
    static Robot r;
    static const bool ok = [] {
        std::string error;
        const bool read = robot_read(r, error);
        if (!read) std::fprintf(stderr, "[first agents] %s: the released agents stay\n", error.c_str());
        return read;
    }();
    return ok ? &r : nullptr;
}

// ---- a level ----
struct Level {
    uint32_t agent = 0, glove = 0;                 // the released agents' update and the glove's (0: the level is as the game has it)
    uint32_t core = 0;                             // its packed core_data in the primary file
    uint32_t model = 0, texels = 0;                // class 6874's model and its texture's in core_data
    uint32_t code = 0;                             // the robot's code, once it is in memory (0: not)
};
Level g_level;

// The functions given to the game are known to it by address: ones inside the released agents' update, which nothing else calls
uint32_t robot_key() { return g_level.agent + 4; }
uint32_t draw_key() { return g_level.agent + 8; }
uint32_t glove_key() { return g_level.glove + 4; }

EeInterpreter& ee() {
    static EeInterpreter e;
    return e;
}

// The registers a callee may change and hand on (at .. t7, t8, t9): the s-registers are the caller's own again
bool caller_saved(int r) { return (r >= 1 && r <= 15) || r == 24 || r == 25; }

// A function of the level called by the robot's code, with all of its registers and its stack
void call_out(EeCpu& c, uint32_t addr) {
    const EeCpu keep = c;
    uint32_t& top = ee_stack_ptr();
    const uint32_t was = top;
    top = c.r32(29);
    for (int i = 1; i < 32; ++i) eer::g_xr[i] = eer::Q128{c.gpr[i].lo, c.gpr[i].hi};
    auto call = [&](uint32_t f) {
        return dispatch_tr(f, c.gpr[4].lo, c.gpr[5].lo, c.gpr[6].lo, c.gpr[7].lo, c.gpr[8].lo, c.gpr[9].lo, c.gpr[10].lo, c.gpr[11].lo, c.fpr[0],
                           c.fpr[12], c.fpr[13], c.fpr[14], c.fpr[15], c.fpr[16], c.fpr[17], c.fpr[18], c.fpr[19]);
    };
    if (addr == LV(kDelete)) {  // (what the released maker began, ended with the agent, as the released agents' end does)
        call(LV(kUntarget));
        if (static_cast<int32_t>(lw(LV(kCount))) < 0) sw(LV(kCount), 0);
        for (int i = 1; i < 32; ++i) eer::g_xr[i] = eer::Q128{keep.gpr[i].lo, keep.gpr[i].hi};
        c = keep;
    }
    const eer::TrRet r = call(addr);
    c = keep;  // (the callee may have run this interpreter)
    for (int i = 1; i < 32; ++i)
        if (caller_saved(i)) c.gpr[i].lo = eer::g_xr[i].lo, c.gpr[i].hi = eer::g_xr[i].hi;
    c.gpr[2].lo = r.v0;
    c.fpr[0] = r.f0;
    top = was;
}

// The robot's function at `offset` in its code, called by the game with the moby in a0
eer::TrRet run(uint32_t offset, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3) {
    EeCpu& c = ee().cpu();
    const EeCpu keep = c;
    for (int i = 1; i < 32; ++i) c.gpr[i].lo = eer::g_xr[i].lo, c.gpr[i].hi = eer::g_xr[i].hi;
    c.gpr[4].lo = a0, c.gpr[5].lo = a1, c.gpr[6].lo = a2, c.gpr[7].lo = a3;
    const uint32_t sp = ee_stack_ptr();
    c.set32(29, static_cast<int32_t>(sp));
    static bool said = false;
    if (!ee().call(g_level.code + offset, {}, GP, 1'000'000) && !said) {
        said = true;
        std::fprintf(stderr, "[first agents] the robot's code stopped: %s\n", ee().error().c_str());
    }
    constexpr uint32_t kFrames = 0x400;  // (more than its frames: cleared, as every function's is at its end)
    std::memset(ee_ram_ptr_write(sp - kFrames, kFrames), 0, kFrames);
    const eer::TrRet r{c.gpr[2].lo, c.fpr[0]};
    c = keep;
    return r;
}

#define TR_ARGS                                                                                                                             \
    uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t t0, uint64_t t1, uint64_t t2, uint64_t t3, float f0, float f12, float f13, \
        float f14, float f15, float f16, float f17, float f18, float f19
#define TR_PASS a0, a1, a2, a3, t0, t1, t2, t3, f0, f12, f13, f14, f15, f16, f17, f18, f19

// orig: (none) an agent's update
eer::TrRet robot_update(TR_ARGS) {
    if (g_level.code == 0) {  // (the model could not be put in: the released agent, with the texture already made the robot's)
        static bool said = false;
        if (!said) std::fprintf(stderr, "[first agents] level %d: the robot was not put in, the released agents come out with its texture\n", dispatch_overlay());
        said = true;
        return dispatch_tr(g_level.agent, TR_PASS);
    }
    return run(0, a0, a1, a2, a3);
}
// orig: (none) the function the robot puts in a draw list
eer::TrRet robot_draw(TR_ARGS) {
    (void)t0, (void)t1, (void)t2, (void)t3, (void)f0, (void)f12, (void)f13, (void)f14, (void)f15, (void)f16, (void)f17, (void)f18, (void)f19;
    return g_level.code == 0 ? eer::TrRet{0, 0.0f} : run(kDraw - kCode, a0, a1, a2, a3);
}
// orig: (none) the glove's update: the guards' places taken, so that it throws
eer::TrRet glove_update(TR_ARGS) {
    if (g_level.code != 0)
        for (uint32_t i = 0; i < 4; ++i)
            if (lw(LV(kGuards) + 4 * i) == 0) sw(LV(kGuards) + 4 * i, 1);
    return dispatch_tr(g_level.glove, TR_PASS);
}
#undef TR_ARGS
#undef TR_PASS

// A level's code is in memory, its primary file as read: class 6874's room measured, its texture's records made the robot's and the
// classes' updates ours. Anything not as expected leaves the level as it is
void overlay_note(int level) {
    g_level = Level{};
    if (level < 1 || level == kRoundWorld || level == kFrontAgain || !advanced_first_agents() || !lv_here()) return;
    const uint32_t file = lw(kPrimary);
    if (file == 0 || file >= 0x02000000u) return;
    auto range = [&](PrimaryRange r) { return file + lw(file + 8 * static_cast<uint32_t>(r)); };
    const uint32_t index = range(PrimaryRange::CoreIndex), gs_ram = range(PrimaryRange::GsRam);
    const uint32_t rec = class_record([&](uint32_t a) { return lw(index + a); }, kAgentClass);
    if (rec == 0) return;  // (a multiplayer level: no agents)
    Level l;
    l.core = range(PrimaryRange::CoreData);
    l.model = lw(index + rec);
    // the room: to the next thing in core_data
    uint32_t end = lw(index + 0x8c);  // (core_data's size)
    auto next = [&](uint32_t at) {
        if (at > l.model) end = std::min(end, at);
    };
    for (uint32_t a : {0x08u, 0x0cu, 0x10u, 0x14u, 0x60u, 0x64u, 0x68u}) next(lw(index + a));
    constexpr uint32_t kClasses[][2] = {{0x18, 0x20}, {0x20, 0x20}, {0x28, 0x30}};  // (mobys, ties, shrubs: their records' size)
    for (const auto& k : kClasses)
        for (uint32_t i = 0; i < lw(index + k[0]); ++i) next(lw(index + lw(index + k[0] + 4) + k[1] * i));
    const uint32_t tex = index + lw(index + 0x3c) + 16u * lbu(index + rec + 0x10);
    const uint32_t mip2 = lhu(tex + 12) * 256u;
    l.texels = lw(index + 0x60) + lw(tex);
    uint32_t upload = 0;
    for (uint32_t i = 0; i < lw(index); ++i) {
        const uint32_t e = index + lw(index + 4) + 16 * i;
        if (lw(e) == 0x13 && lhu(e + 4) == kSide / 4 && lhu(e + 6) == kSide / 4 && lw(e + 8) == mip2) upload = e;
    }
    uint32_t rows[2] = {};  // the two classes' updates in the classes' table
    for (uint32_t r = LV(kClassTable); r != 0 && lw(r) != 0xffffffffu; r += 12) {
        if (lw(r) == kAgentClass) rows[0] = r + 4;
        if (lw(r) == kGloveClass) rows[1] = r + 4;
    }
    const bool fits = l.model != 0 && end > l.model && end - l.model >= kModelSize + kCodeSize + 4 * kStatesCount && lhu(tex + 4) == kSide &&
                      lhu(tex + 6) == kSide && lhu(tex + 8) == 3 && upload != 0 && rows[0] != 0 && rows[1] != 0;
    bool known = LV(kCount) != 0 && LV(kAgents) != 0 && LV(kGuards) != 0 && LV(kUntarget) != 0;
    for (const Built& b : kBuilt) known = known && (b.level1 <= kOwnDraw || lv_addr(b.level1) != 0);
    for (const Callee& c : kCallees) known = known && lv_addr(c.level1) != 0;
    if (!fits || !known) {
        std::fprintf(stderr, "[first agents] level %d: %s, the released agents stay\n", level, fits ? "an address is missing" : "no room as expected");
        return;
    }
    const Robot* r = robot();
    if (r == nullptr) return;
    // the texture: one mip in the released agents' format of it, its palette (16 x 16 CT32) in the smallest mip's kilobyte
    sh(tex + 8, 1);
    sh(tex + 10, mip2 / 256u);
    sh(tex + 12, 0xffff);
    sw(upload, 0);
    sh(upload + 4, 16);
    sh(upload + 6, 16);
    ee_copy_in(gs_ram + mip2, r->palette.data(), kPalette);
    l.agent = lw(rows[0]);
    l.glove = lw(rows[1]);
    g_level = l;
    dispatch_register_tr(robot_key(), &robot_update, level);
    dispatch_register_tr(draw_key(), &robot_draw, level);
    dispatch_register_tr(glove_key(), &glove_update, level);
    sw(rows[0], robot_key());
    sw(rows[1], glove_key());
}

// The level's core_data is unpacked: the robot's model, texels and code in
void unpacked_note(uint32_t src, uint32_t dst) {
    if (g_level.agent == 0 || src != g_level.core || g_level.code != 0) return;
    const Robot& r = *robot();
    const uint32_t model = dst + g_level.model, code = model + kModelSize, states = code + kCodeSize;
    ee_copy_in(model, r.model.data(), kModelSize);
    ee_copy_in(dst + g_level.texels, r.texels.data(), kTexels);
    std::vector<uint32_t> w = r.code;
    ee().clear_hooks();
    for (uint32_t& i : w) {
        if ((i >> 26) != 3) continue;  // jal
        const uint32_t t = (i & 0x03ffffffu) << 2;
        uint32_t to = t - kCode < kCodeSize ? code + (t - kCode) : 0;
        for (const Callee& c : kCallees)
            if (c.level7 == t) to = lv_addr(c.level1);
        i = 0x0c000000u | to >> 2;
    }
    for (const Callee& c : kCallees) {
        const uint32_t f = lv_addr(c.level1);
        ee().set_hook(f, [f](EeCpu& cpu) { call_out(cpu, f); });
    }
    for (const Built& b : kBuilt) {
        const uint32_t to = b.level1 == kOwnStates ? states : b.level1 == kOwnDraw ? draw_key() : lv_addr(b.level1);
        w[b.hi / 4] = (w[b.hi / 4] & 0xffff0000u) | ((to + 0x8000u) >> 16);
        w[b.lo / 4] = (w[b.lo / 4] & 0xffff0000u) | (to & 0xffffu);
    }
    w[kCountStore / 4] = (w[kCountStore / 4] & 0xffff0000u) | ((LV(kCount) - GP) & 0xffffu);
    w[kNeverSet / 4] = 0x24030000u;  // li v1, 0
    ee_copy_in(code, w.data(), kCodeSize);
    for (uint32_t i = 0; i < kStatesCount; ++i) sw(states + 4 * i, code + (r.states[i] - kCode));
    g_level.code = code;
    std::printf("[first agents] level %d: the robot is in (model 0x%08x, code 0x%08x)\n", dispatch_overlay(), model, code);
}
}  // namespace

void first_agents_install() {
    g_note_overlay = &overlay_note;
    g_note_unpacked = &unpacked_note;
}

}  // namespace rac3::enhance
