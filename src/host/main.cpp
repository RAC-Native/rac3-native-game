// rac3-native: the host program. It sets up the PS2 hardware layer (runtime/), loads the disc's boot ELF into
// EE memory as the PS2's kernel does, and runs the game's frames on the game's coroutine (runtime/ee/ee_thread.h).
//
// The baseline (docs/status.md): nothing of the game is ported yet, so the game's entry is a TODO_PORT and the
// screen stays black. That is the honest state, not a bug (docs/decisions.md, decision 3).
//
// Environment (testing; honoured only with --debug-tools / RAC3_DEBUG_TOOLS=1 or in a headless run):
//   RAC3_HEADLESS=1   no visible window (automated runs)       RAC3_FRAMES=N   stop after N frames (headless default 300)
//   RAC3_SHOTS=f1,..  screenshots shot_<f>.ppm at those frames  (a headless run also writes screenshot.ppm at its end)
//   RAC3_RAMDUMP=<frame>,<file>  the 32 MB of EE RAM and the 16 KB scratchpad written at that frame's end (the oracle's dumps)
//   RAC3_DEVMENU_SHOT=<tab>  the debug menu open on that tab (a headless screenshot of it)
#include <game/loader/loader.h>
#include <platform/platform.h>
#include <runtime/ee/ee_thread.h>
#include <runtime/ee/ps2_fpu.h>
#include <runtime/kernel/disc.h>
#include <runtime/kernel/ee_memory.h>
#ifdef RAC3_DEVTOOLS
#include <_devtools/dev_menu.h>
#endif

#include <glad/glad.h>
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

using namespace rac3;

namespace {

// The debug tools gate. The debug menu and the testing switches (the RAC3_* environment variables) are there only
// with --debug-tools or RAC3_DEBUG_TOOLS=1, or in a headless run (the tests). In a window without them the game runs
// as shipped to the player; every RAC3_* variable but the player-facing ones below is removed from the environment
// before anything reads it (this runs before the C++ static initialisers, which may read some of them).
bool g_debug_tools = false;    // the debug tools asked for
bool g_test_switches = false;  // the RAC3_* testing variables honoured (headless, or the debug tools)
constexpr const char* PLAYER_ENV[] = {
    "RAC3_DEBUG_TOOLS", "RAC3_HEADLESS", "RAC3_ISO", "RAC3_WINDOW", "RAC3_FULLSCREEN", "RAC3_VSYNC",
};

// orig: (host) the gate, from the ELF's .init_array before the static initialisers (glibc passes argc / argv; on Windows
// the C runtime's __argc / __argv, already parsed when the constructors run)
void debug_tools_gate_args(int argc, char** argv) {
    const char* env = std::getenv("RAC3_DEBUG_TOOLS");
    g_debug_tools = env != nullptr && std::atoi(env) != 0;
    for (int i = 1; argv != nullptr && i < argc; ++i)
        if (argv[i] != nullptr && std::strcmp(argv[i], "--debug-tools") == 0) g_debug_tools = true;
    g_test_switches = g_debug_tools || std::getenv("RAC3_HEADLESS") != nullptr;
    if (g_test_switches) return;
    std::vector<std::string> drop;
    for (const std::string& name : platform::environment_names("RAC3_"))
        if (std::none_of(std::begin(PLAYER_ENV), std::end(PLAYER_ENV), [&name](const char* n) { return name == n; })) drop.push_back(name);
    for (const std::string& n : drop) {
        std::fprintf(stderr, "[host] %s ignored: testing switches need --debug-tools (or RAC3_DEBUG_TOOLS=1)\n", n.c_str());
        platform::unset_environment(n.c_str());
    }
}
#if defined(_WIN32)
__attribute__((constructor(101))) void debug_tools_gate() { debug_tools_gate_args(__argc, __argv); }
#else
__attribute__((constructor(101))) void debug_tools_gate(int argc, char** argv, char** /*envp*/) { debug_tools_gate_args(argc, argv); }
#endif

// orig: (host) the PS2's kernel jumping to the boot ELF's entry point (SCUS_973.53: 0x800008, the loader)
void game_entry() { loader_entry(); }

void save_ppm(const char* path, int w, int h) {
    std::vector<unsigned char> px(static_cast<size_t>(w) * h * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px.data());
    std::ofstream out(path, std::ios::binary);
    out << "P6\n" << w << " " << h << "\n255\n";
    for (int y = h - 1; y >= 0; --y) out.write(reinterpret_cast<char*>(&px[static_cast<size_t>(y) * w * 3]), w * 3);
}

}  // namespace

// The setup's step (tools/setup.py): the game's executable unpacked by the ported loader, as the stub leaves it in EE
// memory, written for the tools that read the game's code (Ghidra, tools/codegen): <dir>/rac3_main.bin (from 0x100000,
// the core and the boot module) and <dir>/rac3_main_hi.bin (from 0x1800000), each to the end of its last record (the
// word the stub's inclusive copy adds included), and <dir>/rac3_main.records.txt (each record: dest, size, type).
// orig: (host) the setup's use of the ported loader 0x800488
int unpack_game(const std::string& dir) {
    init_memory();
    stub_unpack();
    uint32_t end_lo = 0, end_hi = 0;
    std::ofstream list(dir + "/rac3_main.records.txt");
    list << "# the records of the game's executable, as the boot ELF's loader copies them: dest size type\n";
    for (uint32_t p = 0x008bc700u, entry = 0;;) {  // the record walk of 0x800488
        const uint32_t dest = ee_read<uint32_t>(p), size = ee_read<uint32_t>(p + 4), e = ee_read<uint32_t>(p + 0xc);
        if (entry == 0) entry = e;
        else if (e != entry) break;
        char line[64];
        std::snprintf(line, sizeof line, "0x%08x 0x%08x 0x%x\n", dest, size, ee_read<uint32_t>(p + 8));
        list << line;
        uint32_t& end = dest >= 0x01800000u ? end_hi : end_lo;
        const bool by_doublewords = (size & 7) == 0 && ((p + 0x10) & 7) == 0 && (dest & 7) == 0;
        end = std::max(end, dest + size + (by_doublewords ? 0u : 4u));  // (the word copy runs one word past)
        p += 0x10 + size;
    }
    auto write = [&](const char* name, uint32_t from, uint32_t to) {
        std::ofstream out(dir + "/" + name, std::ios::binary);
        out.write(reinterpret_cast<const char*>(ee_get_ram_base() + from), to - from);
        std::printf("[setup] %s/%s: 0x%08x..0x%08x\n", dir.c_str(), name, from, to);
        return static_cast<bool>(out);
    };
    const bool ok = write("rac3_main.bin", 0x00100000u, end_lo) && (end_hi == 0 || write("rac3_main_hi.bin", 0x01800000u, end_hi));
    shutdown_memory();
    return ok ? 0 : 1;
}

int main(int argc, char** argv) {
    if (argc == 3 && std::strcmp(argv[1], "--unpack-game") == 0) return unpack_game(argv[2]);
    const bool have_disc = std::filesystem::exists(disc_path());
    if (!have_disc || !std::filesystem::exists(disc_boot_elf_path())) {
        std::fprintf(stderr, "\nrac3-native: %s\n"
                             "Run the setup from the repository's root, with your disc image:\n"
                             "  ./setup.sh --iso <path-to-your-iso>\n"
                             "and start the game from the repository's root.\n\n",
                     have_disc ? "the game's data is missing (assets/)."
                               : "your disc image was not found (assets/iso/rac3-ntsc-u.iso or rac3-pal.iso, or $RAC3_ISO).");
        return 1;
    }
    const bool headless = std::getenv("RAC3_HEADLESS") != nullptr;
    const uint64_t max_frames = std::getenv("RAC3_FRAMES") ? std::strtoull(std::getenv("RAC3_FRAMES"), nullptr, 10) : (headless ? 300 : 0);
    std::set<uint64_t> shots;
    if (const char* s = std::getenv("RAC3_SHOTS")) {
        for (const char* p = s; *p != '\0';) {
            shots.insert(std::strtoull(p, nullptr, 10));
            const char* c = std::strchr(p, ',');
            if (c == nullptr) break;
            p = c + 1;
        }
    }
    std::printf("[host] rac3-native: disc %s (%s)%s\n", disc_path().c_str(), disc_boot_elf().c_str(),
                disc_other_region() ? ", another region's build" : "");

    // EE memory with the boot ELF's image, as the PS2's kernel loads it
    init_memory();
    g_ee_null_is_ram = true;

    if (!glfwInit()) { std::fprintf(stderr, "rac3-native: GLFW init failed\n"); return 1; }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    if (headless) glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    int win_w = 960, win_h = 720;
    if (const char* ws = std::getenv("RAC3_WINDOW")) std::sscanf(ws, "%dx%d", &win_w, &win_h);
    GLFWwindow* window = glfwCreateWindow(win_w, win_h, "Ratchet & Clank: Up Your Arsenal", nullptr, nullptr);
    if (window == nullptr) { std::fprintf(stderr, "rac3-native: no OpenGL 4.6 window\n"); return 1; }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(headless ? 0 : 1);
    if (!gladLoadGLLoader(reinterpret_cast<GLADloadproc>(glfwGetProcAddress))) { std::fprintf(stderr, "rac3-native: GL load failed\n"); return 1; }

#ifdef RAC3_DEVTOOLS
    const char* menu_shot = std::getenv("RAC3_DEVMENU_SHOT");
    devtools::dev_menu_init(window, g_debug_tools || menu_shot != nullptr);
    if (menu_shot != nullptr) devtools::dev_settings().open = true;
#endif

    // the game's thread runs the FPU as the EE does (docs/decisions.md, decision 11); the coroutine carries the mode
    ps2fpu::enter_ee_rounding();

    uint64_t dump_frame = 0;
    std::string dump_file;
    if (const char* d = std::getenv("RAC3_RAMDUMP")) {
        dump_frame = std::strtoull(d, nullptr, 10);
        if (const char* c = std::strchr(d, ',')) dump_file = c + 1;
    }

    uint64_t frame = 0;
    bool game_returned = false;
    while (!glfwWindowShouldClose(window)) {
        int game_frames = 1;
#ifdef RAC3_DEVTOOLS
        devtools::dev_menu_poll(window);
        game_frames = devtools::dev_menu_game_frames();  // (pause, single step, speed)
#endif
        const double t0 = glfwGetTime();
        // a game frame: the game's coroutine runs until its next vsync wait (or its end)
        for (int k = 0; k < game_frames && !game_returned; ++k) game_returned = ee_thread_run(game_entry);
        const double update_ms = (glfwGetTime() - t0) * 1000.0;
        int fb_w = 0, fb_h = 0;
        glfwGetFramebufferSize(window, &fb_w, &fb_h);
        glViewport(0, 0, fb_w, fb_h);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
#ifdef RAC3_DEVTOOLS
        static double last = glfwGetTime();
        const double now = glfwGetTime();
        devtools::dev_menu_draw(update_ms, (now - last) * 1000.0);
        last = now;
#else
        (void)update_ms;
#endif
        ++frame;
        if (frame == dump_frame && !dump_file.empty()) {
            std::ofstream out(dump_file, std::ios::binary);
            out.write(reinterpret_cast<const char*>(ee_get_ram_base()), 32 * 1024 * 1024);
            out.write(reinterpret_cast<const char*>(ee_get_scratchpad_base()), 16 * 1024);
            std::printf("[host] RAM dump at frame %llu: %s\n", static_cast<unsigned long long>(frame), dump_file.c_str());
        }
        if (shots.count(frame) != 0) save_ppm(("shot_" + std::to_string(frame) + ".ppm").c_str(), fb_w, fb_h);
        if (max_frames != 0 && frame >= max_frames) {
            if (headless) save_ppm("screenshot.ppm", fb_w, fb_h);
            break;
        }
        glfwSwapBuffers(window);
        glfwPollEvents();
    }
    std::printf("[host] %llu frames%s\n", static_cast<unsigned long long>(frame), game_returned ? " (the game's entry returned)" : "");
#ifdef RAC3_DEVTOOLS
    devtools::dev_menu_shutdown();
#endif
    glfwDestroyWindow(window);
    glfwTerminate();
    shutdown_memory();
    return 0;
}
