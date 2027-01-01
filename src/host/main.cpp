// rac3-native: the host program. It sets up the PS2 hardware layer (runtime/), loads the disc's boot ELF into
// EE memory as the PS2's kernel does, and runs the game's frames on the game's coroutine (runtime/ee/ee_thread.h).
//
// The baseline (docs/status.md): nothing of the game is ported yet, so the game's entry is a TODO_PORT and the
// screen stays black. That is the honest state, not a bug (docs/decisions.md, decision 3).
//
// Environment (testing; honoured only with --debug-tools / RAC3_DEBUG_TOOLS=1 or in a headless run):
//   RAC3_HEADLESS=1   no visible window (automated runs)       RAC3_FRAMES=N   stop after N frames (headless default 300)
//   RAC3_SHOTS=f1,..  screenshots shot_<f>.ppm at those frames  (a headless run also writes screenshot.ppm at its end)
//   RAC3_OPTIONS_TRIM=0|1  the Options page's 16:9 and Progressive Scan rows left out (1, the default with a window) or not (0, headless)
//   RAC3_GUI_PAGES=0       the Options pages of ours (Graphics, Controls) left out of the pause menu's Options (testing, src/game/ovl/gui_pages.h)
//   RAC3_RAMDUMP=<frame>,<file>  the 32 MB of EE RAM and the 16 KB scratchpad written at that frame's end (the oracle's dumps)
//   RAC3_RAMDUMPS=<f1>,<f2>..:<prefix>  the same at each of those frames, to <prefix>_<f>.bin; RAC3_RAMHASH=1 EE RAM hashed after every
//                     frame, a line [ramhash] (the whole, then each MB; testing_ram_hook): a setting's runs compared with the original's;
//                     RAC3_RAMHASH_FILE=<file> those lines to that file (M15: never cut by the other threads' output)
//   RAC3_BEHAV_TRACE=<file>  (M26) the behaviour trace, a record a frame (src/host/behav_trace.h; tools/behav_trace, docs/native.md);
//                     RAC3_BRIDGE_GUARD=census[:<file>]|trap with RAC3_BRIDGE_RANGES=<file>|<sets> the bridge guard (src/game/bridge/guard.h)
//   RAC3_STATE_LOG=N  every N frames a line [state]: the mode (0x1d6694), Ratchet's position (0x1a4c60), the hero's state (0x1a71c4),
//                     the bolts (0x142660), the level (0x1d545c), and the words RAC3_WATCH=<hexaddr>[:f|b|h],.. names (testing_state_hook)
//   RAC3_POKE=<from>[-<to>]:<hexaddr>=<value>[;..],..  EE RAM written at those frames' end (a value with '.' a float, else a word);
//                     e.g. Ratchet moved (a test only, never gameplay): 3000-3004:1a4c60=384.0;1a4c64=137.0;1a4c68=84.0
//   RAC3_AUTOPILOT=<from>-<to>:x/y;x/y..  port 0's left stick steered toward those points of the level (src/game/lib/libpad.cpp autopilot)
//   RAC3_ALARM=<seconds>  SIGALRM then (a hang: under gdb, `bt` shows where)
//   RAC3_CRASH_REPORT=gdb  (M32) a crash has gdb print every thread's stack too (its report is always written: src/host/crash_report.h)
//   RAC3_DEVMENU_SHOT=<tab>  the debug menu open on that tab (a headless screenshot of it)
//   RAC3_DEVMENU_DO=<frame>:<action>[:<arg>],..  the debug menu's buttons pressed at those game frames (give:27, equip:27, retire:<class>,
//                     freeze:<class>, unfreeze, kill, level:<n>, save, load, move:x/y/z, bolts:<n>, health:<n>, camera:<n>, stall:<ms>, sounds:0, mobys:0, items:0, select:<class>, mrpoff:<layer>, hide:<layer>, renderer:mrp1|batch,
//                     filter:vu|batches|2d; src/_devtools/README.md)
//   RAC3_PROFILER_DUMP=N  the host profiler's summary every N frames (stages, workers, threads, memory; src/profiler/host_profiler.h);
//                     RAC3_PROFILER_CSV=<file> a row a frame; RAC3_PROFILER_TRACE=<file>[,<from>[,<frames>]] a Chrome trace (default
//                     from 120, 300 frames); RAC3_PROFILER_OVERLAY=1 the debug menu's profiler overlay on from the start
//   RAC3_PAD_SCRIPT=<frame>:<buttons>,..  presses port 0's buttons from those frames on (src/game/lib/libpad.h)
//   RAC3_WORLD_MRP_CHECK=1  the world's CPU reference checked at every tfrag / shrub start (rac/ps2/world_check.h)
//   RAC3_MRP_MOBY=0..5  the MRP's mobys (src/mrp/moby_draw_mrp.h): 0 off, 1 on (the default), 2 the skinning's CPU reference checked (src/mrp/moby_mrp.h), 3..5 the draws' checks, 6 / 7 the skinning replacement's (src/mrp/moby_skin_mrp.h)
//   RAC3_MRP_TIE=0..4  the MRP's ties (src/mrp/tie_mrp.h): 0 off, 1 on (the default), 2 the draws' check, 3 the GPU's vertices checked, 4 dual
//   RAC3_MRP_TFRAG=0..4  the MRP's terrain (src/mrp/tfrag_mrp.h): 0 off, 1 on (the default), 2 the draws' check, 3 the GPU's vertices checked, 4 dual
//   RAC3_MRP_PROF=1  the VU1 starts' time per program and micro start, from frame RAC3_MRP_PROF_FROM (src/mrp/mrp_prof.h)
//   RAC3_FRAME_HOOKS=1  the draw frame's hook points observed (each pass's range of the chain, the poses: src/mrp/frame_hooks.h);
//                     RAC3_FRAME_HOOKS_CHECK=1 the VU1 starts placed in those ranges, frames RAC3_FRAME_HOOKS_FROM..RAC3_FRAME_HOOKS_TO
//   RAC3_HAND_PORTS=0  keep generated drawing, options, object and crate code
//   RAC3_GENERATED=name[,name...]  use generated code for the named hand ports (including collision queries), or all
//                     (src/game/render/render_frame_port.h; docs/renderer-port.md, M2)
//   RAC3_PORT_CHECK=all|<name>,..  each call of those hand ports checked against the original in place, frames
//                     RAC3_PORT_CHECK_FROM..RAC3_PORT_CHECK_TO (2900..4500; src/host/port_check.h; with RAC3_SINK_THREAD=0);
//                     RAC3_PORT_ORIG=<hex addr>,.. the ports' inner callees by their originals (src/game/lib/orig_regs.h)
//   RAC3_AUDIO_WAV=<file>  the sound (each vsync's mix of the game's IOP) written to a WAV file, 48 kHz stereo
//                     (M20: 6 / 8 channels with 5.1 / 7.1, f32 with High Precision, as chosen at the start);
//   RAC3_AUDIO_MIX=hp|original, RAC3_AUDIO_CHANNELS=2|6|8  the Sound page's Mix / Speakers for a test run (src/enhance/advanced.h)
//   RAC3_SND_TRACE=1  the sound driver's commands and banks printed
//   RAC3_SPEED_LOG=1  each change of the speed Options > Display > Game Speed gives (src/host/game_speed.h; with RAC3_GRAPHICS="game_speed 50")
//   RAC3_PACE=1  a headless run paced to 60 Hz by the clock, as a window whose display's refresh does not divide into 60 Hz
//   RAC3_GRAPHICS="key value,.."  the Graphics settings for a test run (graphics_options.txt's keys: aspect 2, fov 120, render_scale 50,
//                     texture_detail 0 ...; src/enhance/graphics.h); RAC3_VIEW_PROJ_CHECK=1 the projection set-up's hand port checked
//                     against 0x3ffac8 at each draw frame (src/render/view_widen.h); RAC3_VIEW_DEBUG=1 the widened view's two runs and
//                     the packet's parts every 60 draw frames; RAC3_VIEW_FORCE=1 the two runs at 4:3 too; RAC3_VIEW_RUNS=1 the single
//                     run (the targeted fixes), RAC3_VIEW_ORACLE=1 (_EVERY=<n>, _SHOW=<lo>-<hi>,..) the double run reporting what the single
//                     run leaves otherwise, RAC3_VIEW_TIE_RERUN=0 the tie / particle passes once, RAC3_VIEW_TIE_TRACE=1 (view_widen.h)
//   RAC3_READ_WATCH=<lo>-<hi>,.. / RAC3_WRITE_WATCH=..  the reads / writes of those EE ranges noted with the host's call stack, by phase
//                     (the update, the draw frame), at exit; RAC3_WATCH_EXACT=1 by address, not line; RAC3_ACCESS_MAP=<file> (with
//                     RAC3_ACCESS_MAP_TO=<frame>) per 16-byte line of RAM: written in the draw frame, read / written outside it
//                     (runtime/kernel/ee_read_watch.h); RAC3_RAMHASH_MASK=<lo>-<hi>,..,packets,map:<file> ranges left out of RAC3_RAMHASH
//   RAC3_OPTIONS_DESC=<off>=<hex>,..  the Options page's list description's words (testing, src/game/ovl/options_page.cpp)
//   RAC3_ADVANCED="key value,.."  the Advanced page's global rows for a test run (advanced_options.txt's keys: focus_pause 1, skip_intro 1;
//                     fades 0, voice_language de; src/enhance/advanced.h); RAC3_ADVANCED_HOOKS=0 Voice's, Fades' and (M22) the Direct mouse's hooks not installed;
//                     RAC3_TEST_UNFOCUSED=<frame>,<turns> the window seen without the focus for that many
//                     turns of the host's loop at that frame
//   RAC3_BUG_FIXES=1,2|all|none  the Bug Fixes of the run, over their rows (src/enhance/bug_fixes.h)
//   RAC3_CORRECTED_TEXTS=1|0  Corrected Texts over the Advanced row (src/enhance/corrected_texts.h); RAC3_CT_LOG=1 each corrected id
//                     the text lookup answers, with the game frame
//   RAC3_LANGUAGE=en|fr|de|es|it  the text language of a test run (src/enhance/language.h; a headless run's is English);
//                     RAC3_TEXT_LANGUAGES=5 the main menu's Language row with the five languages (a window's), 3 the game's own
//   RAC3_FRAME_PROF=1  each 120 frames' mean update (of which the DMA sink), display and (pipelined) wall time per frame; each
//                     update longer than a 60 Hz frame on a line of its own (pipelined)
// The player's: RAC3_NO_AUDIO=1 no sound device (src/host/audio_out.h); RAC3_VSYNC=0 no vsync (the game still paced to 60 Hz by a
// clock: Pacer below); RAC3_PIPELINE=0 the pipelined frame off (src/host/frame_pipe.h:
// the game's update and the drawing of the frame before on two threads, the default; off in the testing modes that draw from the
// update: RAC3_GS_DISPLAY, RAC3_WORLD_MRP_CHECK, the MRP's checks RAC3_MRP_*=2..); RAC3_SINK_THREAD=0 the DMA sink (VIF1 / VU1 / the
// GS replica / the MRP's batches) on the game's thread instead of its own (src/host/gs_display.h; off too in those testing modes and
// with RAC3_MRP_PROF)
#include <game/loader/loader.h>
#include <game/dispatch.h>
#include <game/level_map.h>
#include <enhance/graphics.h>
#include <enhance/graphics_page.h>
#include <render/skins.h>
#include <enhance/advanced.h>
#include <enhance/language.h>
#include <enhance/fades.h>
#include <enhance/first_agents.h>
#include <enhance/voice.h>
#include <enhance/page_text.h>
#include <enhance/pause_menu.h>
#include <enhance/control_style.h>
#include <enhance/controls.h>
#include <enhance/bug_fixes.h>
#include <enhance/corrected_texts.h>
#include <game/lib/movie_skip.h>
#include <host/earlier_saves.h>
#include <host/audio_out.h>
#include <host/frame_pipe.h>
#include <host/game_speed.h>
#include <host/gs_display.h>
#include <host/host_pad.h>
#include <host/input_wait.h>
#include <game/lib/libmc.h>
#include <game/vu/vu_programs.h>
#include <mrp/frame_hooks.h>
#include <native/world_check.h>
#include <host/port_check.h>
#include <game/ovl/crate.h>
#include <game/ovl/object_bridge.h>
#include <host/progress.h>
#include <rac/ps2_card/transfer.h>
#include <host/behav_trace.h>
#include <game/bridge/guard.h>
#include <game/render/render_frame_port.h>
#include <game/front/fe_pages.h>
#include <game/ovl/gui_pages.h>
#include <game/ovl/options_page.h>
#include <render/view_widen.h>
#include <perf/collision.h>
#include <perf/pose.h>
#include <perf/vu0l.h>
#include <perf/world_cull.h>
#include <perf/tfrag_light.h>
#include <perf/tie_light.h>
#include <render/hud_wide.h>
#include <runtime/kernel/ee_read_watch.h>
#include <mrp/moby_draw_mrp.h>
#include <mrp/moby_mrp.h>
#include <mrp/moby_skin_mrp.h>
#include <mrp/mrp_prof.h>
#include <mrp/shrub_mrp.h>
#include <mrp/tfrag_mrp.h>
#include <mrp/tie_mrp.h>
#include <rac/mods/library.h>
#include <rac/ps2/world_check.h>
#include <rac/ps2/padlib.h>
#include <render/mrp_lighting.h>
#include <render/mrp_world_renderer.h>
#include <render/mrp_world_scene.h>
#include <platform/platform.h>
#include <profiler/host_profiler.h>
#include <runtime/ee/ee_thread.h>
#include <runtime/ee/ps2_fpu.h>
#include <runtime/iop/iop_modules.h>
#include <runtime/iop/snd989_iop.h>
#ifdef RAC3_NET
#include <net/online.h>
#endif
#include <runtime/ipu/movie_hw.h>
#include <runtime/kernel/disc.h>
#include <runtime/gs/gs_draw.h>
#include <runtime/gs/gs_draw_vk.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/kernel/mods.h>
#include <runtime/vk/vk_backend.h>
#include <runtime/vk/vk_context.h>
#include <runtime/vk/vk_shaders.h>
#if defined(RAC3_HAVE_D3D12)
#include <rac/vk/d3d12/d3d12_host.h>
namespace rac3 {
void register_d3d12_shaders();  // (made when the game is built: tools/gen_d3d12_shaders.py)
}
#endif
#include <host/crash_report.h>
#include <rac/crash/crash.h>
#include <rac/crash/vulkan.h>
#include <runtime/vu/vu0.h>
#include <runtime/vu/vu1.h>
#ifdef RAC3_DEVTOOLS
#include <_devtools/dev_menu.h>
#include <_devtools/sample_prof.h>
#endif

#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include <rac/texture_packs/gl_memory.h>
#include <rac/safe_start/ask_glfw.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <unordered_map>
#include <iterator>
#include <set>
#include <map>
#include <string>
#include <thread>
#include <vector>

#if !defined(_WIN32)
#include <unistd.h>
#endif

using namespace rac3;

namespace {

// The debug tools gate. The debug menu and the testing switches (the RAC3_* environment variables) are there only
// with --debug-tools or RAC3_DEBUG_TOOLS=1, or in a headless run (the tests). In a window without them the game runs
// as shipped to the player; every RAC3_* variable but the player-facing ones below is removed from the environment
// before anything reads it (this runs before the C++ static initialisers, which may read some of them).
bool g_debug_tools = false;    // the debug tools asked for
// orig: (none) (M17) Intro Movies: Skip (src/enhance/advanced.h): the front end's opening movies ended at their first picture
bool intro_movie_skipped(uint32_t lsn, uint32_t mode, bool front) { return enhance::advanced_intro_movie(lsn, mode, front); }

bool g_test_switches = false;  // the RAC3_* testing variables honoured (headless, or the debug tools)
constexpr const char* PLAYER_ENV[] = {
    "RAC3_DEBUG_TOOLS", "RAC3_HEADLESS", "RAC3_ISO", "RAC3_WINDOW", "RAC3_FULLSCREEN", "RAC3_VSYNC", "RAC3_NO_AUDIO", "RAC3_PIPELINE", "RAC3_SINK_THREAD", "RAC3_RENDERER",
    "RAC3_GRAPHICS_FILE", "RAC3_ADVANCED_FILE", "RAC3_MODS", "RAC3_MODS_DIR", "RAC3_GPU", "RAC3_RC1_SAVES", "RAC3_RC2_SAVES",
    "RAC3_FRAME_QUEUE", "RAC3_LATENCY",  // (input_wait.h)
    "RAC3_SKINS", "RAC3_SKIN", "RAC3_SKINS_DIR", "RAC3_SKIN_DUMP",  // (docs/skins.md)
    "RAC3_AUDIO_DEVICE", "RAC3_AUDIO_PERIOD_MS", "RAC3_AUDIO_PERIODS", "RAC3_MOVIE_VOLUME",  // (M18: rac1's player variables for the sound)
    // (rac::crash; the last two come from the process that crashed, for the one that shows the message)
    "RAC3_CRASH_MESSAGE", "RAC3_CRASH_DIR", "RAC3_CRASH_TEST", "RAC3_CRASH_FILE", "RAC3_CRASH_SHOWN",
    "RAC3_SAFE_MODE",  // (0, 1 or ask: the question at the start after a crash, docs/vulkan.md)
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

// orig: (none) the pipelined frame (frame_pipe.h): on unless RAC3_PIPELINE=0 or a testing mode draws from the game's update (its GL
// work on the game's thread) or reads the replica's primitives after the frame
bool testing_draws_from_update();
bool pipeline_wanted() {
    if (const char* e = std::getenv("RAC3_PIPELINE"); e != nullptr && std::atoi(e) == 0) return false;
#ifdef RAC3_NET
    if (online::online_wanted()) {
        mrpw::view_widen_exact(true);  // (the same memory on every machine, whatever its view)
        // (online: the game frames on this thread, the state changed between them, src/net/online.h)
        std::printf("[host] the pipelined frame off (online)\n");
        return false;
    }
#endif
    if (testing_draws_from_update()) {
        std::printf("[host] the pipelined frame off (a testing mode)\n");
        return false;
    }
    return true;
}

// orig: (none) the DMA sink on a thread of its own (gs_display.h): unless RAC3_SINK_THREAD=0, a testing mode as the pipelined
// frame's, RAC3_MRP_PROF (its times are per frame of the game's thread) or RAC3_FRAME_HOOKS_CHECK (it reads the DMA's tags as the
// sink runs)
bool sink_thread_wanted() {
    if (const char* e = std::getenv("RAC3_SINK_THREAD"); e != nullptr && std::atoi(e) == 0) return false;
    return !testing_draws_from_update() && std::getenv("RAC3_MRP_PROF") == nullptr && std::getenv("RAC3_FRAME_HOOKS_CHECK") == nullptr;
}

// orig: (none) a testing mode that draws or reads the GL from the game's update, or the replica's primitives after the frame
bool testing_draws_from_update() {
    auto check = [](const char* var) {  // (an MRP's mode 2 and up: its checks)
        const char* e = std::getenv(var);
        return e != nullptr && std::atoi(e) >= 2;
    };
    if (std::getenv("RAC3_GS_DISPLAY") != nullptr || std::getenv("RAC3_WORLD_MRP_CHECK") != nullptr || std::getenv("RAC3_MRPW_SCENE_CHECK") != nullptr ||
        std::getenv("RAC3_MRPM_FALLBACK_CHECK") != nullptr || check("RAC3_MRP_MOBY") ||
        check("RAC3_MRP_TIE") || check("RAC3_MRP_TFRAG") || check("RAC3_MRP_SHRUB") || check("RAC3_MRP_MOBY_SKIN"))
        return true;
    return false;
}

// orig: (none) (M17) the monitor the Graphics page's Monitor row chose (rac1's host_fullscreen_monitor: by its name in GLFW's
// list), else the primary one (also when the chosen one is not connected now)
GLFWmonitor* display_monitor() {
    const int i = enhance::graphics_monitor_index(enhance::graphics());
    int n = 0;
    GLFWmonitor** all = glfwGetMonitors(&n);
    return all != nullptr && i >= 0 && i < n ? all[i] : glfwGetPrimaryMonitor();
}
// orig: (none) the monitor the window is on, whose refresh paces it: a fullscreen window's own, else the one most of the window lies
// over (moved by the player, it can be another than the Monitor row's). Wayland does not tell a window's place: the row's then.
GLFWmonitor* window_monitor(GLFWwindow* w) {
    if (GLFWmonitor* own = w != nullptr ? glfwGetWindowMonitor(w) : nullptr) return own;
    GLFWmonitor* best = display_monitor();
    if (w == nullptr || glfwGetPlatform() == GLFW_PLATFORM_WAYLAND) return best;
    int n = 0, wx = 0, wy = 0, ww = 0, wh = 0;
    GLFWmonitor** all = glfwGetMonitors(&n);
    glfwGetWindowPos(w, &wx, &wy);
    glfwGetWindowSize(w, &ww, &wh);
    int64_t most = 0;
    for (int i = 0; all != nullptr && i < n; ++i) {
        const GLFWvidmode* mode = glfwGetVideoMode(all[i]);
        if (mode == nullptr) continue;
        int x = 0, y = 0;
        glfwGetMonitorPos(all[i], &x, &y);
        const int64_t over_w = std::min(wx + ww, x + mode->width) - std::max(wx, x), over_h = std::min(wy + wh, y + mode->height) - std::max(wy, y);
        if (over_w <= 0 || over_h <= 0 || over_w * over_h <= most) continue;
        most = over_w * over_h;
        best = all[i];
    }
    return best;
}
int window_refresh(GLFWwindow* w) {
    GLFWmonitor* m = window_monitor(w);
    const GLFWvidmode* mode = m != nullptr ? glfwGetVideoMode(m) : nullptr;
    return mode != nullptr ? mode->refreshRate : 0;
}
// orig: (none) (M17) the monitors' names for the Monitor row: GLFW's, two of the same name told apart by their place (rac1's)
std::vector<std::string> monitor_names() {
    std::vector<std::string> names;
    int n = 0;
    GLFWmonitor** all = glfwGetMonitors(&n);
    for (int i = 0; all != nullptr && i < n; ++i) {
        const char* nm = glfwGetMonitorName(all[i]);
        std::string name = nm != nullptr ? nm : "Monitor";
        int same = 0;
        for (int k = 0; k < n; ++k)
            if (const char* o = glfwGetMonitorName(all[k]); o != nullptr && name == o) ++same;
        if (same > 1) {
            int x = 0, y = 0;
            glfwGetMonitorPos(all[i], &x, &y);
            name += " (at " + std::to_string(x) + "," + std::to_string(y) + ")";
        }
        names.push_back(name);
    }
    return names;
}
// orig: (none) the machine's Vulkan devices for the GPU row (the engine's list_gpus: no renderer needed)
std::vector<enhance::Gpu> gpu_list() {
    std::vector<enhance::Gpu> l;
    for (const vk::GpuInfo& d : vk::list_gpus()) l.push_back({d.name, d.uuid, {}});
    return l;
}
// orig: (none) (M17) a window (not fullscreen) centred on the chosen monitor (on Wayland its place is the compositor's: GLFW ignores it)
void window_on_monitor(GLFWwindow* w, int win_w, int win_h) {
    GLFWmonitor* m = display_monitor();
    const GLFWvidmode* mode = m != nullptr ? glfwGetVideoMode(m) : nullptr;
    int mx = 0, my = 0;
    if (m != nullptr) glfwGetMonitorPos(m, &mx, &my);
    const int x = mode != nullptr ? mx + std::max(0, (mode->width - win_w) / 2) : 64, y = mode != nullptr ? my + std::max(0, (mode->height - win_h) / 2) : 64;
    glfwSetWindowMonitor(w, nullptr, x, y, win_w, win_h, 0);
}

// orig: (none) The game's 60 Hz on the window (the NTSC game makes one frame per vsync; above 60 Hz the sound's queue drops
// the excess and the game runs fast): the swap interval the display's refresh divides into 60 Hz (60, 120, 180 ... Hz: 1, 2,
// 3 ...); any other refresh (75, 144, 165 Hz ...), RAC3_VSYNC=0, or a refresh not known: each picture presented at the next
// 1/60 s step of a clock (the swap then waits for the display's next refresh unless RAC3_VSYNC=0). A headless run is not paced.
struct Pacer {
    bool vulkan = false;  // (M23) the Vulkan renderer's presents: V-Sync its present mode, FIFO a picture per refresh (no swap interval)
    bool timed = false;   // the clock's steps (else the swap interval paces)
    double next = 0.0;    // the next step (glfwGetTime)
    static constexpr double kStep = 1.0 / 60.0;

    // the game frames a picture holds (Options > Graphics > Frame Rate Cap: 2 at 30, else 1: the game always runs at 60 Hz)
    int steps = 1;
    double speed = 1.0;  // (Game Speed: under 1 the game's frames come less often, on the clock; over it more often; src/host/game_speed.h)
    bool fast_clock = false;  // (over x1.00 with a cap over 60 and a display that shows them: the clock's too, else frames() adds some)
    double owed = 0.0;        // (the part of a game frame frames() carries to the next picture)
    bool no_swap = false;  // (the swap interval found not to hold the frames, below: the clock's until the settings change)
    bool on_clock() const { return speed < 1.0 || fast_clock; }
    double step() const { return kStep * steps / (on_clock() ? speed : 1.0); }

    GLFWwindow* window = nullptr;
    int hz = 0;  // the refresh the pacing was chosen for: the window's monitor's

    void init(bool headless) {
        if (headless) {
            if (!vulkan) glfwSwapInterval(0);
            timed = std::getenv("RAC3_PACE") != nullptr;  // (testing: the clock's pacing in a headless run)
            next = glfwGetTime();
            return;
        }
        apply();
    }
    // Game Speed's for the next frames: the clock's steps while the game is slowed (or faster, fast_clock), then what V-Sync and the cap gave
    void set_speed(double s, bool headless) {
        if (s == speed) return;
        speed = s;
        if (headless) next = glfwGetTime();
        else apply(false);
    }
    // The game frames the next picture holds, `n` without Game Speed: over x1.00 one more now and then (at x1.20 every fifth picture),
    // where the clock does not give more pictures. A turn that is not the plain one (the debug menu's pause) stays as it is
    int frames(int n) {
        if (speed <= 1.0 || fast_clock || n != steps) {
            owed = 0.0;
            return n;
        }
        owed += n * (speed - 1.0);
        const int more = static_cast<int>(owed + 1e-6);
        owed -= more;
        return n + more;
    }
    // the Graphics settings' V-Sync and Frame Rate Cap applied (at the start, and when they change), and Game Speed's (`settings` false)
    void apply(bool settings = true) {
        const enhance::Graphics& g = enhance::graphics();
        const bool vsync = g.vsync;
        steps = g.fps_cap == 30 ? 2 : 1;
        hz = window_refresh(window);
        const int mult = hz >= 59 ? (hz + 1) / 60 : 0;  // (59 / 60 / 61 Hz: 1, 119..121: 2 ...)
        const bool divides = mult >= 1 && std::abs(hz - 60 * mult) <= mult;
        // (M23: Vulkan presents at each refresh at most: a picture held for several refreshes is the clock's)
        if (settings) no_swap = false;
        fast_clock = speed > 1.0 && (g.fps_cap == 0 || g.fps_cap > 60) && (!vsync || hz >= 60.0 * speed);
        timed = on_clock() || no_swap || !vsync || !divides || (vulkan && mult * steps != 1);
        watch = !timed;
        watch_n = 0;
        if (vulkan) vk::set_vsync(vsync);
        else glfwSwapInterval(!vsync ? 0 : divides && !on_clock() ? mult * steps : 1);
        if (settings) std::printf("[host] display %d Hz, V-Sync %s, %d pictures a second at most: %s\n", hz, vsync ? "on" : "off", 60 / steps,
                    timed ? (vsync ? "the game paced to 60 Hz by the clock, the swap on the display's refresh" : "the game paced to 60 Hz by the clock, no vsync")
                          : mult * steps == 1 ? "a frame per refresh" : "a picture every few refreshes");
        next = glfwGetTime();
    }
    // the window moved to a monitor of another refresh (looked at twice a second): the pacing chosen again. A 120 Hz monitor's swap
    // interval of 2 on a 60 Hz one is a game at half speed
    int moved_n = 0;
    void moved() {
        if (window == nullptr || ++moved_n < 30) return;
        moved_n = 0;
        if (const int now = window_refresh(window); now > 0 && now != hz) apply();
    }
    // before a picture's swap: the clock's next step waited for (most of it asleep)
    int late = 0;          // (RAC3_FRAME_PROF) the pictures more than 1 ms past their step, and the most
    double late_max = 0.0;
    // (a window paced by the swap interval: a driver or compositor may ignore it, the swap then returns at once and the game
    // runs fast; over 2 s of frames faster than 70 a second, the clock's steps take over)
    bool watch = false;
    double watch_t0 = 0.0;
    int watch_n = 0;
    // (`minimised`: a window 0 x 0 on Windows, whose Vulkan present waits for no refresh: the clock's steps meanwhile)
    void wait(bool minimised) {
        if (minimised) watch_n = 0;
        if (!timed && !minimised) {
            if (!watch) return;
            const double now = glfwGetTime();
            if (watch_n++ == 0) watch_t0 = now;
            if (watch_n == 121) {
                if ((now - watch_t0) / 120.0 < step() * 60.0 / 70.0) {
                    timed = no_swap = true;
                    next = now;
                    std::printf("[host] the swap interval does not hold the frames to the display's refresh: the game paced to 60 Hz by the clock\n");
                }
                watch_n = 0;
            }
            return;
        }
        next += step();
        double now = glfwGetTime();
        if (now > next + 0.001) ++late;
        late_max = std::max(late_max, now - next);
        if (now > next + 2 * step()) next = now;  // (late by more than two frames: the steps start again from now)
        while (now < next) {
            const double left = next - now;
            if (left > 0.0015) std::this_thread::sleep_for(std::chrono::microseconds(static_cast<int64_t>((left - 0.001) * 1e6)));
            else std::this_thread::yield();
            now = glfwGetTime();
        }
    }
};

// orig: (none) testing (RAC3_STATE_LOG, RAC3_WATCH, RAC3_POKE): the game's state printed, EE RAM written, after a frame's update on the
// game's thread. Steering the pad scripts through a level and reaching its later areas to test their code; never gameplay.
void testing_state_hook(uint64_t frame) {
    const int code = dispatch_overlay();  // (the crash report's level: the one whose code runs. 0x1d545c is the one last asked for)
    rac::crash::set_level(code > 0 && code < kFrontAgain ? code : -1);
    struct Poke {
        uint64_t from, to;
        uint32_t addr, word;
    };
    struct Watch {
        uint32_t addr;
        char kind;
    };
    static uint64_t every = 0;
    static std::vector<Poke> pokes;
    static std::vector<Watch> watches;
    static bool read = false;
    if (!read) {
        read = true;
        if (const char* e = std::getenv("RAC3_STATE_LOG")) every = std::strtoull(e, nullptr, 10);
        if (const char* e = std::getenv("RAC3_WATCH"))
            for (const char* p = e; *p != '\0';) {
                char* q = nullptr;
                Watch w{static_cast<uint32_t>(std::strtoul(p, &q, 16)), 'w'};
                if (*q == ':') { w.kind = q[1]; q += 2; }
                watches.push_back(w);
                if (*q != ',') break;
                p = q + 1;
            }
        if (const char* e = std::getenv("RAC3_POKE"))
            for (const char* p = e; *p != '\0';) {
                char* q = nullptr;
                const uint64_t from = std::strtoull(p, &q, 10);
                uint64_t to = from;
                if (*q == '-') to = std::strtoull(q + 1, &q, 10);
                if (*q != ':') break;
                ++q;
                for (;;) {
                    const uint32_t addr = static_cast<uint32_t>(std::strtoul(q, &q, 16));
                    if (*q != '=') break;
                    const char* v = q + 1;
                    const char* end = v + std::strcspn(v, ";,");
                    uint32_t word = 0;
                    if (std::memchr(v, '.', static_cast<size_t>(end - v)) != nullptr) {
                        const float f = std::strtof(v, nullptr);
                        std::memcpy(&word, &f, 4);
                    } else word = static_cast<uint32_t>(std::strtoul(v, nullptr, 0));
                    pokes.push_back({from, to, addr, word});
                    q = const_cast<char*>(end);
                    if (*q != ';') break;
                    ++q;
                }
                if (*q != ',') break;
                p = q + 1;
            }
    }
    u8* ram = ee_get_ram_base();
    for (const Poke& k : pokes)
        if (frame >= k.from && frame <= k.to) std::memcpy(ram + k.addr, &k.word, 4);
    if (every == 0 || frame % every != 0) return;
    auto f32 = [ram](uint32_t a) { float f; std::memcpy(&f, ram + a, 4); return f; };
    auto u32 = [ram](uint32_t a) { uint32_t w; std::memcpy(&w, ram + a, 4); return w; };
    std::string extra;
    for (const Watch& w : watches) {
        char b[64];
        if (w.kind == 'f') std::snprintf(b, sizeof b, " %x=%.3f", w.addr, f32(w.addr));
        else if (w.kind == 'b') std::snprintf(b, sizeof b, " %x=%02x", w.addr, ram[w.addr]);
        else if (w.kind == 'h') std::snprintf(b, sizeof b, " %x=%04x", w.addr, u32(w.addr) & 0xffff);
        else std::snprintf(b, sizeof b, " %x=%08x", w.addr, u32(w.addr));
        extra += b;
    }
    std::printf("[state] %llu mode %d pos (%.2f, %.2f, %.2f) hero %d bolts %u level %d%s\n", static_cast<unsigned long long>(frame),
                static_cast<int32_t>(u32(LV(0x1d6694))), f32(0x1a4c60), f32(0x1a4c64), f32(0x1a4c68), static_cast<int32_t>(u32(0x1a71c4)),
                u32(0x142660), static_cast<int32_t>(u32(0x1d545c)), extra.c_str());
    std::fflush(stdout);
}

// orig: (none) testing (RAC3_RAMDUMPS, RAC3_RAMHASH): EE memory after a frame's update on the game's thread - written to files at
// those frames (RAC3_RAMDUMPS=<f1>,<f2>..:<prefix>: <prefix>_<f>.bin, RAM then the scratchpad, as RAC3_RAMDUMP), or hashed every
// frame (RAC3_RAMHASH=1: a line [ramhash] <frame> <hash of all> then one hash per MB; the IOP clock's BCD bytes 0x140b00.. and
// 0x1d4be0.. left out, the only bytes two runs of the same input differ in). Proving that a setting leaves the game's state as it is.
void testing_ram_hook(uint64_t frame) {
    static bool read = false, hash = false;
    static std::set<uint64_t> dumps;
    static std::string prefix;
    if (!read) {
        read = true;
        if (const char* e = std::getenv("RAC3_RAMDUMPS")) {
            const char* c = std::strchr(e, ':');
            prefix = c != nullptr ? c + 1 : "ramdump";
            for (const char* p = e; *p != '\0' && *p != ':';) {
                char* q = nullptr;
                dumps.insert(std::strtoull(p, &q, 10));
                if (q == p || *q != ',') break;
                p = q + 1;
            }
        }
        const char* h = std::getenv("RAC3_RAMHASH");
        hash = h != nullptr && std::atoi(h) != 0;
    }
    if (dumps.count(frame) != 0) {
        const std::string file = prefix + "_" + std::to_string(frame) + ".bin";
        std::ofstream out(file, std::ios::binary);
        out.write(reinterpret_cast<const char*>(ee_get_ram_base()), 32 * 1024 * 1024);
        out.write(reinterpret_cast<const char*>(ee_get_scratchpad_base()), 16 * 1024);
        std::printf("[host] RAM dump at frame %llu: %s\n", static_cast<unsigned long long>(frame), file.c_str());
    }
    if (!hash) return;
    // (RAC3_RAMHASH_MASK=<lo>-<hi>,..: those ranges left out too, and with "packets" the two frame packet buffers 0x1e10e0 / 0x1e10e4,
    // 0x180000 bytes each, and the packet's write pointer 0x1e10e8 and statistics 0x1e10f0..: testing, the widened view's drawing's
    // own data, src/render/view_widen.h)
    static std::vector<std::pair<uint32_t, uint32_t>> mask;
    static bool mask_packets = false, mask_read = false;
    if (!mask_read) {
        mask_read = true;
        if (const char* e = std::getenv("RAC3_RAMHASH_MASK")) {
            for (const char* p = e; *p != '\0';) {
                if (std::strncmp(p, "packets", 7) == 0) {
                    mask_packets = true;
                    p += 7;
                } else if (std::strncmp(p, "map:", 4) == 0) {  // (an access map, RAC3_ACCESS_MAP: the lines never read outside the draw frame)
                    const char* q = p + 4;
                    while (*q != '\0' && *q != ',') ++q;
                    std::ifstream in(std::string(p + 4, q), std::ios::binary);
                    std::vector<char> map((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                    for (size_t l = 0; l < map.size(); ++l) {
                        const uint8_t c = static_cast<uint8_t>(map[l]);
                        if ((c & 2) != 0) continue;  // (read outside the draw frame: kept)
                        const uint32_t a = static_cast<uint32_t>(l * 16);
                        if (!mask.empty() && mask.back().second == a) mask.back().second = a + 16;
                        else mask.emplace_back(a, a + 16);
                    }
                    p = q;
                } else {
                    char* q = nullptr;
                    const uint32_t lo = static_cast<uint32_t>(std::strtoul(p, &q, 16));
                    if (q == p || *q != '-') break;
                    p = q + 1;
                    const uint32_t hi = static_cast<uint32_t>(std::strtoul(p, &q, 16));
                    if (q == p) break;
                    mask.emplace_back(lo & ~7u, (hi + 7) & ~7u);
                    p = q;
                }
                if (*p == ',') ++p;
            }
            std::printf("[ramhash] masked: %zu ranges%s\n", mask.size(), mask_packets ? " and the packet buffers" : "");
        }
    }
    const u8* ram = ee_get_ram_base();
    std::vector<std::pair<uint32_t, uint32_t>> m = mask;
    if (mask_packets)
        for (int i = 0; i < 2; ++i) {
            uint32_t b;
            std::memcpy(&b, ram + LV(0x1e10e0) + 4 * i, 4);
            if (b != 0 && b < 0x02000000u) m.emplace_back(b & ~7u, std::min<uint32_t>(b + 0x180000u, 0x02000000u));
        }
    if (mask_packets) {  // (M15: and the packet's write pointer and statistics, read by the packet's code only; the level's own)
        m.emplace_back(LV(0x1e10e8), LV(0x1e10e8) + 8);
        m.emplace_back(LV(0x1e10f0), LV(0x1e10f0) + 0x10);
    }
    std::vector<u8> masked;
    if (!m.empty()) {
        masked.assign(ram, ram + 32 * 1024 * 1024);
        for (const auto& [lo, hi] : m)
            if (lo < hi && hi <= masked.size()) std::memset(masked.data() + lo, 0, hi - lo);
        ram = masked.data();
    }
    uint64_t all = 0xcbf29ce484222325ull, mb[32];
    for (uint32_t m = 0; m < 32; ++m) {
        uint64_t h = 0x9e3779b97f4a7c15ull ^ m;
        for (uint32_t a = m << 20; a < (m + 1) << 20; a += 8) {
            uint64_t w;
            std::memcpy(&w, ram + a, 8);
            if ((a & ~15u) == 0x140b00u || (a & ~15u) == 0x1d4be0u) w = 0;
            h = (h ^ w) * 0x100000001b3ull;
            h ^= h >> 29;
        }
        mb[m] = h;
        all = (all ^ h) * 0x100000001b3ull;
    }
    std::string line = "[ramhash] " + std::to_string(frame) + " ";
    char t[24];
    std::snprintf(t, sizeof t, "%016llx", static_cast<unsigned long long>(all));
    line += t;
    for (uint32_t m = 0; m < 32; ++m) {
        std::snprintf(t, sizeof t, " %08x", static_cast<unsigned>(mb[m] ^ (mb[m] >> 32)));
        line += t;
    }
    // (RAC3_RAMHASH_FILE=<file>: the lines to that file instead, never cut by the other threads' output)
    static FILE* out = std::getenv("RAC3_RAMHASH_FILE") != nullptr ? std::fopen(std::getenv("RAC3_RAMHASH_FILE"), "w") : nullptr;
    if (out != nullptr) {
        std::fprintf(out, "%s\n", line.c_str());
        std::fflush(out);
    } else {
        std::printf("%s\n", line.c_str());
    }
}

// orig: (none) (M23) the frame's start: the window's picture and depth cleared (OpenGL: the window's framebuffer; Vulkan: a frame begun,
// its main images cleared) - and the frame shown: OpenGL's swap, Vulkan's present
GLFWwindow* g_window = nullptr;

// The driver stopped the graphics card: nothing more can be drawn. The player is told instead of being left with a frozen picture (not
// headless: a test's run goes on), and the next start asks whether to use safe mode.
bool g_lost_ends = false;
void device_lost(const char* where) {
    if (g_lost_ends) rac::crash::device_lost(where);
}
void frame_begin(int fb_w, int fb_h) {
    if (vk::is_active()) {
        vk::begin_frame(fb_w, fb_h, 0.0f, 0.0f, 0.0f, 1.0f);
        return;
    }
    glViewport(0, 0, fb_w, fb_h);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}
// orig: (none) (M57, testing, Vulkan, the pipelined frames: RAC3_REDRAW=<n>:<from>-<to>) each of those host frames drawn n more times before its
// own drawing, the render targets' depths and colours and the frame's own picture read back after each: the same primitives and the same
// scene, so every one should be the same (`[redraw]`: an image that came out in more than one way, how many times each, and the pixels
// that differ from the commonest). What varies in the GPU's work with nothing of ours varying, many times a run. The scene's
// other work (the terrain's vertices, the kept ones, the shadow maps) is done for the first alone (M58: RAC3_REDRAW_LIT=1, the kept
// vertices and the shadow maps each time - and with them the lighting's own steps, the sun's turn: a place where those have settled),
// and the targets start each from the one before: the first 24 are left out, and those frames'
// pictures are not a normal run's. The images: z<page> and c<page> a target's depth and colour, k<page> the copy of it its own
// primitives sample, picture the frame's own (M58: RAC3_REDRAW_IMAGES=<name>,.. those alone, faster)
void redraw_check(host::DisplayFrame& df, uint64_t frame, int fb_w, int fb_h) {
    static int times = 0;
    static const std::pair<unsigned long long, unsigned long long> range = [] {
        unsigned long long a = 1, b = 0;
        if (const char* e = std::getenv("RAC3_REDRAW"); e != nullptr && std::sscanf(e, "%d:%llu-%llu", &times, &a, &b) != 3) times = 0;
        return std::pair{a, b};
    }();
    if (times <= 0 || frame < range.first || frame > range.second || !vk::is_active()) return;
    static const bool lit = std::getenv("RAC3_REDRAW_LIT") != nullptr;
    static const std::string images = std::getenv("RAC3_REDRAW_IMAGES") != nullptr ? "," + std::string(std::getenv("RAC3_REDRAW_IMAGES")) + "," : "";
    struct Way {
        int count = 0;
        std::vector<uint32_t> px;
    };
    struct Image {
        uint32_t w = 0;
        std::vector<Way> ways;
        int more = 0;  // (draws of ways past the sixth, not kept)
    };
    struct Read {
        std::string name;
        uint32_t w = 0;
        size_t at = 0, n = 0;  // (in the draw's part of the buffer, 32-bit texels)
    };
    // (each draw's images copied on the GPU into its part of a buffer, compared here once kParts draws are done: the draws follow each
    // other as a run's frames do)
    constexpr size_t kParts = 8;
    static vk::GpuBuffer buf;
    size_t part = 0;  // (a draw's part, in texels: what the first draw's images need)
    std::map<std::string, Image> seen;  // ("z<page>", "c<page>", "k<page>", "picture")
    std::vector<std::vector<Read>> reads;
    auto compare = [&] {
        vk::wait_idle();
        for (size_t i = 0; i < reads.size(); ++i)
            for (const Read& r : reads[i]) {
                const uint32_t* px = static_cast<const uint32_t*>(buf.mapped) + i * part + r.at;
                Image& im = seen[r.name];
                im.w = r.w;
                Way* w = nullptr;
                for (Way& x : im.ways)
                    if (x.px.size() == r.n && std::memcmp(x.px.data(), px, r.n * 4) == 0) {
                        w = &x;
                        break;
                    }
                if (w == nullptr && im.ways.size() >= 6) {
                    ++im.more;
                    continue;
                }
                if (w == nullptr) {
                    im.ways.push_back({0, std::vector<uint32_t>(px, px + r.n)});
                    w = &im.ways.back();
                }
                ++w->count;
            }
        reads.clear();
    };
    constexpr int kSettle = 24;  // (the draws left out: what a target keeps from the draw before - its edge rows - has settled by then)
    for (int k = 1 - kSettle; k <= times; ++k) {
        if (lit) mrpw::mrp_world_redraw();
        host::gs_display_draw(df, fb_w, fb_h);
        struct Want {
            std::string name;
            vk::GpuImage* img;
            VkImageAspectFlags aspect;
        };
        std::vector<Want> want;
        auto note = [&](const std::string& name, vk::GpuImage* img, VkImageAspectFlags aspect) {
            if (img != nullptr && (images.empty() || images.find("," + name + ",") != std::string::npos)) want.push_back({name, img, aspect});
        };
        for (uint32_t page = 0; page < 512; ++page) {
            note("z" + std::to_string(page), gs::vk_rt_depth(page), VK_IMAGE_ASPECT_DEPTH_BIT);
            note("c" + std::to_string(page), gs::vk_rt_color(page), VK_IMAGE_ASPECT_COLOR_BIT);
            note("k" + std::to_string(page), gs::vk_rt_copy(page), VK_IMAGE_ASPECT_COLOR_BIT);
        }
        note("picture", &vk::main_color_image(), VK_IMAGE_ASPECT_COLOR_BIT);
        if (k < 0) {
        } else if (k == 0) {
            for (const Want& w : want) part += static_cast<size_t>(w.img->width) * w.img->height;
            if (part != 0 && buf.size < part * 4 * kParts) {
                vk::wait_idle();
                vk::destroy_buffer(buf);
                vk::create_buffer(part * 4 * kParts, VK_BUFFER_USAGE_TRANSFER_DST_BIT, vk::readback_memory_flags(), buf, true);
            }
            if (part == 0 || buf.mapped == nullptr) {
                std::fprintf(stderr, "[redraw] frame %llu: NOTHING COMPARED (no image of RAC3_REDRAW_IMAGES, or no memory)\n", static_cast<unsigned long long>(frame));
                return;
            }
        } else {
            std::vector<Read>& mine = reads.emplace_back();
            size_t at = 0;
            for (const Want& w : want) {
                const size_t n = static_cast<size_t>(w.img->width) * w.img->height;
                if (at + n > part) {
                    std::fprintf(stderr, "[redraw] frame %llu: draw %d's images do not fit the first's: some not compared\n", static_cast<unsigned long long>(frame), k);
                    break;
                }
                const VkImageLayout was = w.img->layout;
                vk::transition_image(vk::cmd(), *w.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
                VkBufferImageCopy c{};
                c.bufferOffset = ((reads.size() - 1) * part + at) * 4;
                c.imageSubresource = {w.aspect, 0, 0, 1};
                c.imageExtent = {w.img->width, w.img->height, 1};
                vkCmdCopyImageToBuffer(vk::cmd(), w.img->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf.buffer, 1, &c);
                vk::transition_image(vk::cmd(), *w.img, was == VK_IMAGE_LAYOUT_UNDEFINED ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : was);
                mine.push_back({w.name, w.img->width, at, n});
                at += n;
            }
        }
        vk::end_frame();
        if (reads.size() == kParts || k == times) compare();
        frame_begin(fb_w, fb_h);
    }
    std::string l;
    for (const auto& [name, im] : seen) l += " " + name + (im.ways.size() > 1 ? ":" + std::to_string(im.ways.size()) : "");
    std::fprintf(stderr, "[redraw] frame %llu: %d draws;%s\n", static_cast<unsigned long long>(frame), times, l.c_str());
    for (const auto& [name, im] : seen) {
        if (im.ways.size() < 2) continue;
        const auto top = std::max_element(im.ways.begin(), im.ways.end(), [](const Way& a, const Way& b) { return a.count < b.count; });
        for (const Way& w : im.ways) {
            if (&w == &*top) continue;
            std::string d;
            size_t n = 0;
            if (top->px.size() == w.px.size())
                for (size_t i = 0; i < w.px.size(); ++i)
                    if (top->px[i] != w.px[i] && n++ < 8) {
                        char t[64];
                        std::snprintf(t, sizeof t, " (%zu,%zu) %08x>%08x", i % im.w, i / im.w, top->px[i], w.px[i]);
                        d += t;
                    }
            std::fprintf(stderr, "[redraw]   %s of %d: x %d (the commonest x %d): %zu pixels%s\n", name.c_str(), times, w.count, top->count, n,
                         top->px.size() == w.px.size() ? d.c_str() : " (of another size)");
        }
        if (im.more != 0) std::fprintf(stderr, "[redraw]   %s of %d: %d more draws, of still other ways\n", name.c_str(), times, im.more);
    }
}
void frame_present() {
    if (vk::is_active()) {
        vk::end_frame();
        return;
    }
    glfwSwapBuffers(g_window);
}

void save_ppm(const char* path, int w, int h) {
    if (vk::is_active()) {  // (M23: the frame's main image read back, as OpenGL's window)
        vk::save_ppm(path, w, h);
        return;
    }
    std::vector<unsigned char> px(static_cast<size_t>(w) * h * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px.data());
    std::ofstream out(path, std::ios::binary);
    out << "P6\n" << w << " " << h << "\n255\n";
    for (int y = h - 1; y >= 0; --y) out.write(reinterpret_cast<char*>(&px[static_cast<size_t>(y) * w * 3]), w * 3);
}

// testing (M59, RAC3_FX_COUNTS=1): a line a frame drawn: the Graphics setting it was drawn with (`enhanced` before its drawing; "switched": another
// after it), the Z passes left out and the draws made with a discarding program in it (gs_draw.h FxCounts: 0 with Enhanced); the pipelined path's frames
void fx_count_line(uint64_t frame, bool enhanced) {
    static const bool on = std::getenv("RAC3_FX_COUNTS") != nullptr && std::atoi(std::getenv("RAC3_FX_COUNTS")) != 0;
    if (!on) return;
    static gs::FxCounts last;
    const gs::FxCounts now = gs::fx_counts();
    std::fprintf(stderr, "[fxcount] %llu %s zpass %llu drop %llu\n", static_cast<unsigned long long>(frame),
                 enhance::graphics().enhanced != enhanced ? "switched" : enhanced ? "Enhanced" : "Original", static_cast<unsigned long long>(now.zpass - last.zpass),
                 static_cast<unsigned long long>(now.drop - last.drop));
    last = now;
}
// testing (M33c, RAC3_GS_PRIMDUMP=<f1>,..): the GS replica's primitives of those frames (the pipelined frames, not a run's last)
// as text, prims_<frame>.txt (RAC3_GS_PRIMDUMP_DIR, default the current directory): each primitive's kind, its GS registers and
// every vertex as the GS takes it (X / Y in pixels, Z, RGBA, the F byte, S / T / Q as their float bits, U / V)
void prim_dump(const std::vector<gs::Primitive>& prims, uint64_t frame) {
    static const std::set<uint64_t> at = [] {
        std::set<uint64_t> s;
        if (const char* e = std::getenv("RAC3_GS_PRIMDUMP"))
            for (const char* p = e; *p != '\0';) {
                s.insert(std::strtoull(p, nullptr, 10));
                const char* c = std::strchr(p, ',');
                if (c == nullptr) break;
                p = c + 1;
            }
        return s;
    }();
    if (at.count(frame) == 0) return;
    const char* dir = std::getenv("RAC3_GS_PRIMDUMP_DIR");
    const std::string path = std::string(dir != nullptr ? dir : ".") + "/prims_" + std::to_string(frame) + ".txt";
    FILE* f = std::fopen(path.c_str(), "w");
    if (f == nullptr) return;
    auto bits = [](float x) {
        uint32_t u = 0;
        std::memcpy(&u, &x, 4);
        return u;
    };
    for (size_t i = 0; i < prims.size(); ++i) {
        const gs::Primitive& p = prims[i];
        const gs::DrawState& s = p.st;
        std::fprintf(f, "P %zu type %d vu %d start %03x moby %d fx %u hud %u sub %u nv %zu tex %d prim %llx tex0 %llx tex1 %llx clamp %llx alpha %llx test %llx frame %llx zbuf %llx fogcol %llx texa %llx fba %llx colclamp %llx dthe %llx pabe %llx scissor %llx xyoff %llx\n",
                     i, p.type, p.vu ? 1 : 0, p.vu_start, p.moby ? 1 : 0, p.fx, p.hud, p.sub, p.v.size(), p.tex != nullptr ? 1 : 0,
                     static_cast<unsigned long long>(s.prim), static_cast<unsigned long long>(s.tex0), static_cast<unsigned long long>(s.tex1),
                     static_cast<unsigned long long>(s.clamp), static_cast<unsigned long long>(s.alpha), static_cast<unsigned long long>(s.test),
                     static_cast<unsigned long long>(s.frame), static_cast<unsigned long long>(s.zbuf), static_cast<unsigned long long>(s.fogcol),
                     static_cast<unsigned long long>(s.texa), static_cast<unsigned long long>(s.fba), static_cast<unsigned long long>(s.colclamp),
                     static_cast<unsigned long long>(s.dthe), static_cast<unsigned long long>(s.pabe), static_cast<unsigned long long>(s.scissor),
                     static_cast<unsigned long long>(s.xyoffset));
        for (const gs::Vertex& v : p.v)
            std::fprintf(f, "  v %.4f %.4f z %u rgba %u %u %u %u f %u s %08x t %08x q %08x uv %.4f %.4f\n", v.x, v.y, v.z, v.r, v.g, v.b, v.a,
                         v.fog, bits(v.s), bits(v.t), bits(v.q), v.u, v.v);
    }
    std::fclose(f);
}

}  // namespace

int main(int argc, char** argv) {
    // the player's saves to and from a PS2 memory card (--save-list, --save-import, --save-export: docs/settings.md "PS2 saves"):
    // no disc, no window. (Windows: the arguments are UTF-8, by the program's manifest)
    if (argc > 1 && rac::ps2_card::is_transfer_command(argv[1])) {
        const rac::ps2_card::TransferGame saves{"rac3-native",
                                                {{"BASCUS-97353", "SCUS-97353", "ntsc-u", true}, {"BESCES-52456", "SCES-52456", "pal", false}},
                                                mc_default_card_dir(),
                                                {},
                                                {".pc"}};
        return rac::ps2_card::transfer_run(saves, {argv + 1, argv + argc}, std::cout, std::cerr);
    }
    // (a crash: a report in a file and a message, src/host/crash_report.h)
    if (rac3::host::crash_report_start(std::getenv("RAC3_HEADLESS") == nullptr && std::getenv("RAC3_FRAMES") == nullptr)) return 0;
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
    // the last run crashed: started normally or in safe mode, as the player answers (the engine's docs/crash-reports.md, "The next start")
    bool safe_mode = false;
    if (std::getenv("RAC3_SAFE_MODE") != nullptr || (std::getenv("RAC3_HEADLESS") == nullptr && std::getenv("RAC3_FRAMES") == nullptr)) {
        const rac::crash::LastRun last = std::getenv("RAC3_HEADLESS") == nullptr ? rac::crash::last_run() : rac::crash::LastRun::kClosed;
        if (glfwInit()) {
            const rac::safe_start::Answer how = rac::safe_start::start("Ratchet & Clank: Up Your Arsenal", "OpenGL", last, host::host_pad_mappings);
            if (how == rac::safe_start::Answer::kLeft) {  // (the question closed: no game)
                glfwTerminate();
                return 0;
            }
            safe_mode = how == rac::safe_start::Answer::kSafe;
        }
    }
    mods_install();  // (the mods' sectors over the disc's, runtime/kernel/mods.h: before the first read; none built, or RAC3_MODS=0: the disc as it is)
    const bool headless = std::getenv("RAC3_HEADLESS") != nullptr;
#if !defined(_WIN32)
    if (const char* al = std::getenv("RAC3_ALARM")) alarm(static_cast<unsigned>(std::atoi(al)));
#endif
    const uint64_t max_frames = std::getenv("RAC3_FRAMES") ? std::strtoull(std::getenv("RAC3_FRAMES"), nullptr, 10) : (headless ? 300 : 0);
    // (online: the host frames held, no game frame run (the lobby, the transfer, waiting for the others' records): RAC3_FRAMES
    // counts the game frames, so a held machine does not use its frames up waiting; 0 offline. docs/online-mp.md 9)
    uint64_t frames_held = 0;
    std::set<uint64_t> shots;
    if (const char* s = std::getenv("RAC3_SHOTS")) {
        for (const char* p = s; *p != '\0';) {
            shots.insert(std::strtoull(p, nullptr, 10));
            const char* c = std::strchr(p, ',');
            if (c == nullptr) break;
            p = c + 1;
        }
    }
    rac::crash::set(rac::crash::Field::kDisc, disc_boot_elf().c_str());
    std::printf("[host] rac3-native: disc %s (%s)%s\n", disc_path().c_str(), disc_boot_elf().c_str(),
                disc_other_region() ? ", another region's build" : "");

    // EE memory with the boot ELF's image, as the PS2's kernel loads it; the IOP's modules up (runtime/iop/iop_modules.h)
    if (std::getenv("RAC3_MRPW_SCENE_CHECK") != nullptr) {  // (testing: the real world programs run, their starts compared with the scene's)
        platform::set_environment("RAC3_MRP_TFRAG", "0");
        platform::set_environment("RAC3_MRP_TIE", "0");
        platform::set_environment("RAC3_MRP_SHRUB", "0");
    }
    if (std::getenv("RAC3_MRPW_SCENE_CHECK") != nullptr || std::getenv("RAC3_MRPM_FALLBACK_CHECK") != nullptr)
        platform::set_environment("RAC3_MRP_MOBY", "0");  // (the moby program's starts run, their kicks the real ones: the mobys' scene, or the replica's fallback, against them)
    init_memory();
    g_ee_null_is_ram = true;
    bridge_guard_init();  // (M26, testing: RAC3_BRIDGE_GUARD, src/game/bridge/guard.h; before the host's other threads)
    behav_trace_init();   // (M26, testing: RAC3_BEHAV_TRACE, src/host/behav_trace.h)
    vu1_programs_register();  // (the 3D's VU1 programs as C++: src/game/vu/vu_programs.h)
    enhance::control_style_install();  // (the Modern control style's hooks: they pass through with any other style)
    {  // (testing, RAC3_WORLD_MRP_CHECK=1: the world's CPU reference against the programs' kicks)
        mrpw::WorldCheckPrograms w;
        int n = 0;
        const Vu1Program* progs = vu1_programs(n);
        for (int i = 0; i < n; ++i) {
            const std::string_view name = progs[i].name;
            if (name == "tfrag A") w.tfrag_a = progs[i].hash;
            if (name == "tfrag B") w.tfrag_b = progs[i].hash;
            if (name == "shrub B") w.shrub_b = progs[i].hash;
            if (name == "shrub A") w.shrub_a = progs[i].hash, w.shrub_a_step = std::getenv("RAC3_VU_EXACT") != nullptr ? progs[i].exact : progs[i].fast;
        }
        mrpw::world_check_install(w);
    }
    pad_autopilot_source([](float& x, float& y, float& yaw) {  // (testing, RAC3_AUTOPILOT: Ratchet's place, the camera's yaw)
        x = std::bit_cast<float>(lw(0x001a4c60)), y = std::bit_cast<float>(lw(0x001a4c64)), yaw = std::bit_cast<float>(lw(LV(0x001e2ad8)));
        return true;
    });
    mrpm::moby_check_install();   // (testing, RAC3_MRP_MOBY=2: the moby skinning's CPU reference against the game's)
    mrpm::moby_skin_install();    // (the MRP's mobys: the skinning replaced by its CPU reference, RAC3_MRP_MOBY)
    iop_modules_start();
    // the memory card in port 0: the player's (its directory: $RAC3_MEMCARD_DIR, else ~/.local/share/rac3-native/memcard);
    // a headless run's in memory only, empty (deterministic), unless RAC3_MEMCARD_DIR names one
    if (const char* md = std::getenv("RAC3_MEMCARD_DIR"); md != nullptr || !headless) mc_card_insert(mc_default_card_dir());
    else mc_card_insert("");
    // (save0.bin gone, empty or cut short: the game finds no save data and offers to make it, and a yes wrote a new game over every slot.
    // It makes them with mode 0x203 and saves with 2, so the slots that hold a save can stay)
    mc_card_keep_saves(true);
    // the sound: the device (not headless) and the WAV dump (RAC3_AUDIO_WAV), before the game's first sound command; (M20) in the form the
    // Sound page's Speakers and Mix keep (advanced_options.txt, read first)
    enhance::advanced_load(!headless);  // (M17: the Advanced page's global rows, advanced_options.txt)
    host::earlier_saves_show(headless);  // (Ratchet & Clank 1's and 2's saves, which the game looks for on the card)
    enhance::advanced_keep_with_saves();
    host::audio_out_start(headless, enhance::advanced().audio_channels, enhance::advanced().audio_hp);

    if (!glfwInit()) { std::fprintf(stderr, "rac3-native: GLFW init failed\n"); return 1; }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    if (headless) glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    // the Graphics settings (src/enhance/graphics.h): the player's preferences, none read in a headless run (every setting its
    // default, the original's picture) but RAC3_GRAPHICS (testing) and the window's RAC3_WINDOW
    if (!headless) enhance::graphics_set_monitors(monitor_names());  // (M17: the Monitor row's values; none headless)
#if defined(RAC3_HAVE_D3D12)
    register_d3d12_shaders();
    // (the world's and the 2D's: a driver that refuses them starts Vulkan, instead of a game with no world)
    rac::d3d12::set_start_shaders({"kMrpwTfragVs", "kMrpwMobyVs", "kMrpwKeepCmpCs", "kMrpwMobyKeepCs", "kGsDrawVs"});
    enhance::graphics_offer_d3d12(rac::d3d12::have_shaders());  // (the Renderer row's DirectX 12: only a build with its shaders)
#endif
    enhance::graphics_load(!headless);
    if (safe_mode) enhance::graphics_set_safe_mode();
    if (!headless) enhance::graphics_set_gpu_lister(gpu_list);  // (the GPU row's values; none headless)
    std::vector<std::filesystem::path> skin_mods;
    for (const rac::mods::Mod& m : mods_library().list())
        if (m.active && !m.dir.empty()) skin_mods.push_back(m.dir);
    skins::load(!headless, &skin_mods);  // (what Ratchet wears: the mods' skins, skins.txt; docs/skins.md)
    enhance::language_start(!headless);  // (M17: the console's language, console.txt; before the game's boot reads it)
    const enhance::Graphics g0 = enhance::graphics();
    vk::set_gpu_choice(g0.gpu, g0.gpu_uuid);  // (read by vk::init; RAC3_GPU over it)
    GLFWmonitor* fs_monitor = g0.fullscreen && !headless ? display_monitor() : nullptr;
    const GLFWvidmode* fs_mode = fs_monitor != nullptr ? glfwGetVideoMode(fs_monitor) : nullptr;
    // (M23) Options > Graphics > Renderer (docs/vulkan.md, rac1's): the Vulkan renderer, read once, here; OpenGL when Vulkan cannot
    // start (no driver, no Vulkan 1.3, no device with what it needs, the build without its shaders) and in safe mode (above),
    // whatever else is asked for. The row never chosen (`renderer auto`, the default):
    // Vulkan in a window, OpenGL headless (the tests' renderer). RAC3_RENDERER=vulkan|opengl|auto for one run (auto: the auto path
    // headless too); its other words (batch, mrp1) choose the MRP, not the renderer.
    // The row's DirectX 12 (Windows, never by auto) or RAC3_RENDERER=d3d12: this same renderer's code on Direct3D 12 (the engine's
    // docs/d3d12.md); Vulkan when it cannot start
    bool env_vk = false, env_gl = false, env_auto = false, env_d3d12 = false;
    if (const char* e = std::getenv("RAC3_RENDERER")) {
        const std::string r = e;
        for (size_t p = 0; p <= r.size();) {
            const size_t q = std::min(r.find(',', p), r.size());
            const std::string w = r.substr(p, q - p);
            env_d3d12 = env_d3d12 || w == "d3d12" || w == "dx12";
            env_vk = env_vk || w == "vulkan" || w == "vk" || w == "d3d12" || w == "dx12";
            env_gl = env_gl || w == "opengl" || w == "gl";
            env_auto = env_auto || w == "auto";
            p = q + 1;
        }
    }
    const bool vk_auto = env_auto || (!env_vk && !env_gl && g0.renderer_auto);
    const bool want_vk = !safe_mode && (env_vk || (!env_gl && (g0.vulkan || (vk_auto && (!headless || env_auto)))));
    const bool want_d3d12 = env_d3d12 || (want_vk && !env_vk && !vk_auto && g0.d3d12);
    bool d3d12 = false;  // (running on it)
    enhance::RendererWhy renderer_why = enhance::RendererWhy::kNone;
    std::string renderer_text;
    GLFWwindow* window = nullptr;
    if (want_vk) {
        glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        window = glfwCreateWindow(fs_mode != nullptr ? fs_mode->width : g0.win_w, fs_mode != nullptr ? fs_mode->height : g0.win_h,
                                  "Ratchet & Clank: Up Your Arsenal", fs_mode != nullptr ? fs_monitor : nullptr, nullptr);
        if (want_d3d12 && window != nullptr) {
#if defined(RAC3_HAVE_D3D12)
            vk::select_backend(vk::Backend::kD3D12);
            d3d12 = vk::init(window, !headless && g0.vsync, headless);
            if (d3d12) {
                std::printf("[renderer] Direct3D 12\n");
            } else {
                std::fprintf(stderr, "[renderer] Vulkan instead of Direct3D 12: %s\n", vk::init_failure_text().c_str());
                vk::shutdown();
                vk::select_backend(vk::Backend::kVulkan);
            }
#else
            std::fprintf(stderr, "[renderer] Vulkan instead of Direct3D 12: this build has no Direct3D 12\n");
#endif
        }
        // (A2: the shaders are RAC3's, built here: the engine's context is told when the build has none)
        if (window != nullptr && (d3d12 || (vk::shaders::kAvailable ? vk::init(window, !headless && g0.vsync, headless) : vk::init_no_shaders()))) {
            g_lost_ends = !headless;
            vk::set_device_lost_hook(device_lost);
            if (vk_auto) std::printf("[renderer] auto: Vulkan (Options > Graphics > Renderer to choose)\n");
        } else {
            static_assert(static_cast<int>(vk::InitFailure::kNoShaders) == static_cast<int>(enhance::RendererWhy::kNoShaders) &&
                              static_cast<int>(vk::InitFailure::kOther) == static_cast<int>(enhance::RendererWhy::kOther),
                          "RendererWhy follows vk::InitFailure");
            renderer_why = window == nullptr ? enhance::RendererWhy::kOther : static_cast<enhance::RendererWhy>(static_cast<int>(vk::init_failure()));
            renderer_text = window == nullptr ? std::string("no window for Vulkan") : vk::init_failure_text();
            if (renderer_why == enhance::RendererWhy::kNone) renderer_why = enhance::RendererWhy::kOther;
            if (window != nullptr) glfwDestroyWindow(window);
            window = nullptr;
            glfwWindowHint(GLFW_CLIENT_API, GLFW_OPENGL_API);
        }
    }
    if (renderer_why != enhance::RendererWhy::kNone)
        std::fprintf(stderr, "[renderer] OpenGL instead of Vulkan: %s\n", renderer_text.empty() ? "Vulkan could not start" : renderer_text.c_str());
    if (safe_mode) {
        renderer_why = enhance::RendererWhy::kSafeMode;
        std::printf("[renderer] OpenGL: safe mode, for this start\n");
    }
    const bool vulkan = window != nullptr;
    rac::crash::set(rac::crash::Field::kRenderer, d3d12 ? "DirectX 12" : vulkan ? "Vulkan" : "OpenGL");
    if (vulkan && !d3d12) rac::crash::set_vulkan_device(vk::physical_device());
    else if (d3d12) rac::crash::set(rac::crash::Field::kGpu, vk::device_name().c_str());
    enhance::graphics_set_renderer_running(vulkan, renderer_why == enhance::RendererWhy::kNone && !vulkan && (g0.vulkan || env_vk) ? enhance::RendererWhy::kEnv : renderer_why, d3d12);
    if (!vulkan) {
        window = glfwCreateWindow(fs_mode != nullptr ? fs_mode->width : g0.win_w, fs_mode != nullptr ? fs_mode->height : g0.win_h,
                                  "Ratchet & Clank: Up Your Arsenal", fs_mode != nullptr ? fs_monitor : nullptr, nullptr);
        if (window == nullptr) { std::fprintf(stderr, "rac3-native: no OpenGL 4.6 window\n"); return 1; }
        glfwMakeContextCurrent(window);
    }
    if (!headless && fs_mode == nullptr && !g0.monitor.empty()) window_on_monitor(window, g0.win_w, g0.win_h);  // (M17: the Monitor row's)
    g_window = window;
    glfwSetWindowCloseCallback(window, [](GLFWwindow*) { rac::crash::closing(); });  // (Alt+F4, the window's X: an end asked for, said at once)
    Pacer pacer;
    pacer.vulkan = vulkan;
    if (!headless) pacer.window = window;
    pacer.init(headless);
    // the Graphics settings' window rows applied when they change (the debug menu), the preferences written
    uint32_t gfx_serial = enhance::graphics_serial();
    enhance::Graphics gfx_last = g0;
    auto display_settings = [&] {
        enhance::graphics_frame();
        enhance::advanced_frame();
        host::audio_out_set(enhance::advanced().audio_channels, enhance::advanced().audio_hp);  // (M20: the Sound page's Speakers / Mix)
        pacer.moved();
        const uint32_t sn = enhance::graphics_serial();
        if (sn == gfx_serial) return;
        gfx_serial = sn;
        const enhance::Graphics g = enhance::graphics();
        if (!headless && (g.fullscreen != gfx_last.fullscreen || g.monitor != gfx_last.monitor ||
                          (!g.fullscreen && (g.win_w != gfx_last.win_w || g.win_h != gfx_last.win_h)))) {
            GLFWmonitor* m = display_monitor();  // (M17: the Monitor row's, else the primary)
            const GLFWvidmode* mode = m != nullptr ? glfwGetVideoMode(m) : nullptr;
            if (g.fullscreen && mode != nullptr) {
                glfwSetWindowMonitor(window, m, 0, 0, mode->width, mode->height, mode->refreshRate);
            } else {
                window_on_monitor(window, g.win_w, g.win_h);
            }
            std::printf("[host] the window: %s %dx%d\n", g.fullscreen ? "fullscreen" : "window", g.fullscreen && mode != nullptr ? mode->width : g.win_w,
                        g.fullscreen && mode != nullptr ? mode->height : g.win_h);
        }
        if (!headless && (g.vsync != gfx_last.vsync || g.fps_cap != gfx_last.fps_cap || g.fullscreen != gfx_last.fullscreen || g.monitor != gfx_last.monitor)) pacer.apply();
        gfx_last = g;
    };
    if (!vulkan && !gladLoadGLLoader(reinterpret_cast<GLADloadproc>(glfwGetProcAddress))) { std::fprintf(stderr, "rac3-native: GL load failed\n"); return 1; }
    if (!vulkan) {  // (M45) the OpenGL device named in every run's log, as Vulkan's is (not only with the profiler on)
        rac::packs::use_gl_memory();
        const GLubyte* r = glGetString(GL_RENDERER);
        const GLubyte* ve = glGetString(GL_VENDOR);
        const GLubyte* vs = glGetString(GL_VERSION);
        if (r != nullptr) rac::crash::set(rac::crash::Field::kGpu, reinterpret_cast<const char*>(r));
        if (vs != nullptr) rac::crash::set(rac::crash::Field::kDriver, reinterpret_cast<const char*>(vs));
        std::fprintf(stderr, "[gl] the device: %s (%s)\n", r != nullptr ? reinterpret_cast<const char*>(r) : "?", ve != nullptr ? reinterpret_cast<const char*>(ve) : "?");
    }

    host::gs_display_init(sink_thread_wanted());  // the GS replica fed by the game's DMA, drawn each frame
    mrps::shrub_mrp_install();  // (the MRP's shrubs: RAC3_MRP_SHRUB, after the other start hooks, with the GL context)
    mrpm::moby_draw_install();  // (the MRP's mobys' draw starts: RAC3_MRP_MOBY, after the shrubs')
    mrpt::tie_mrp_install();    // (the MRP's ties: RAC3_MRP_TIE, after the mobys')
    mrpf::tfrag_mrp_install();  // (the MRP's terrain: RAC3_MRP_TFRAG, after the ties')
    mrp::prof_install();        // (testing, RAC3_MRP_PROF=1: the VU1 starts timed; the outermost hook)
    render_ports_install();         // (level 1's draw frame and moby pass ported by hand, at their hook points; RAC3_HAND_PORTS=0: the originals)
    if (render_ports_on()) {
        object_bridge::install();
        crate_install();
    }
    vu0l::install();  // (M25: level 1's hottest VU0 routines on a copy of VU0's registers, inside the frame hooks': src/perf/vu0l.h)
    perf::collision::install();  // (the collision queries from the engine, on every level: src/perf/collision.h)
    perf::pose::install();  // (the pose 0x439e00 from the engine on every level: src/perf/pose.h)
    perf::world_cull::install();  // (M29a: the world passes' culls by hand on every level, over M25's copies: src/perf/world_cull.h)
    perf::tfrag_light::install();  // (M54: tfrag's lighting 0x4aec50 by hand on every level, at M54's hook point: src/perf/tfrag_light.h)
    perf::tie_light::install();  // (M55: the ties' lighting 0x4b3368 by hand on every level, at the draw frame's step 2: src/perf/tie_light.h)
    {  // (M7) the Options page without the game's own 16:9 and Progressive Scan rows: with the enhancements (not headless; testing:
       // RAC3_OPTIONS_TRIM=1 / 0), src/game/ovl/options_page.h
        const char* t = std::getenv("RAC3_OPTIONS_TRIM");
        options_rows_trim(t != nullptr ? std::atoi(t) != 0 : !headless);
    }
    {  // (M7) the Options pages of ours (Graphics, Controls): in every run, headless too (their rows at the defaults there); the game's
       // menu as it is until one is chosen, src/game/ovl/gui_pages.h. Testing: RAC3_GUI_PAGES=0, none
        const char* e = std::getenv("RAC3_GUI_PAGES");
        if (e == nullptr || std::atoi(e) != 0) {
            static const GuiPage* const pages[] = {&enhance::graphics_page(), &host::controls_page(), &enhance::advanced_page(), &enhance::sound_page()};
            gui_pages_set(pages, 4);
            if (!headless || e != nullptr) gui_pause_set(&enhance::pause_menu);
            // (M17) the main menu's: the Advanced page with the game's Subtitles row, whose place it takes; the Language row's five
            // languages (src/enhance/language.h)
            // (M20) and the Sound page with the game's Sound row (Mono / Stereo), whose place it takes
            static const GuiPage* const fe[] = {&enhance::graphics_page(), &host::controls_page(), &enhance::advanced_main_page(), &enhance::sound_main_page()};
            fe_pages_set(fe, 4, enhance::language_all_texts() ? &enhance::language_cycle : nullptr);
            gui_pages_set_translator(&enhance::page_text);  // (M20: our pages in the game's text language, src/enhance/page_text.h)
        }
        movie_set_skip(&intro_movie_skipped);  // (M17: Intro Movies, src/enhance/advanced.h)
        // (M19) Voice's and Fades' hook points (src/enhance/voice.h, fades.h), (M22) the follow camera's for the Direct mouse
        // (src/enhance/controls.h): pass-through at the defaults. Testing: RAC3_ADVANCED_HOOKS=0, not installed (the generated callees
        // called as they are)
        if (const char* h = std::getenv("RAC3_ADVANCED_HOOKS"); h == nullptr || std::atoi(h) != 0) {
            enhance::voice_install();
            enhance::fades_install();
            enhance::controls_camera_install();
        }
        gui_pages_install();
        fe_pages_install();  // (M10: the main menu's Options shows them too, src/game/front/fe_pages.h)
        enhance::corrected_texts_install();  // (Corrected Texts: the text lookup's hook chained over gui_pages.cpp's; src/enhance/corrected_texts.h)
    }
    bool online_game = false;
#ifdef RAC3_NET
    online_game = online::online_wanted();
#endif
    // (never online: some of its state is outside the game's memory)
    if (!online_game) enhance::first_agents_install();  // (First Agents: the level loads watched; src/enhance/first_agents.h)
    host::port_check_install();     // (testing, RAC3_PORT_CHECK: each call of a hand port checked against the original, src/host/port_check.h)
    // the world renderer (src/render/mrp_world_renderer.h: rac1's, RAC3_RENDERER=mrp1 or the debug menu): the frame hooks' pass
    // notes, the DMA's observer, the replica's world places
    const bool world_renderer = mrpw::mrp_world_install();
    mrp::frame_hooks_install(world_renderer || native::checking());  // (the draw frame's hook points observed, after the skinning's: the world renderer's notes; RAC3_FRAME_HOOKS / _CHECK testing)
    mrpw::view_flight_install();  // (the flight between two planets in the widened view: src/render/view_flight.cpp)
    mrpw::view_widen_install();  // (M7: the widened view's two draw frames, the outermost hook of 0x4010d0: src/render/view_widen.h)
    mrpw::hud_wide_install();  // (M8: a HUD wider than 4:3, its side elements noted where the game draws them: src/render/hud_wide.h)
    host::progress_start(headless);  // (the launcher's progress.json: src/host/progress.h)
    host::host_pad_init(window, headless);  // the keyboard and gamepads as port 0's DualShock 2 (src/game/lib/libpad.h)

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
    // Options > Display > Game Speed: once a turn of the loop that runs a game frame, the game's thread between frames
    // (`game_frames`: the turn's without it; the turn's with it returned)
    auto speed_frame = [&](bool online_play, int game_frames) {
        const double s = host::game_speed_now(frame, game_returned || online_play);
        pacer.set_speed(s, headless);
        host::audio_out_set_slowed(s < 1.0);
        snd989_mirror_set_speed(s);
        return pacer.frames(game_frames);
    };
    // V-Sync on: the display waited for before the pad is read, and the events taken again after (input_wait.h)
    host::InputWait input_wait("RAC3_");
    auto wait_for_display = [&] {
        int w = 0, h = 0;
        if (!headless) glfwGetFramebufferSize(window, &w, &h);
        input_wait.before_input(!headless && enhance::graphics().vsync, pacer.hz, pacer.timed ? pacer.step() * 1000.0 : 0.0, w, h);
        if (input_wait.queued() > 0) glfwPollEvents();
    };
    // (M39) this thread's cores (RAC3_PERF_AFFINITY): after the renderer's and the sound's threads are made (they keep the CPUs they
    // started with), before the game's thread (it starts on this one's, then takes its own)
    platform::place_thread(platform::ThreadKind::Main);
    const bool pipeline = pipeline_wanted() && !gs::g_mrp_dual;
    if (pipeline) {
        // The pipelined frame (frame_pipe.h): the game's frames on the game's thread; this thread reads the input before a
        // frame's update, then draws the frame before while the update runs. A frame is drawn as gs_display_frame draws it, its
        // screenshots and dumps those of the frame in a row (the dumps at the update's end, on the game's thread, as before the
        // drawing; the shots after its drawing). While the debug menu is open (its widgets read the game's state), and for a run's
        // last frame, the frames are in a row: the update, then its drawing.
        host::game_thread_start();
        struct Job {
            uint64_t frame = 0;  // the host frames done after it
            int game_frames = 1;
            double read_at = 0;  // when its pad was read (input_wait's clock)
            double update_ms = 0, drain_ms = 0, take_wait_ms = 0;
            int drains = 0;
            host::DisplayFrame df;
        };
        Job jobs[2];
        int cur = 0;
        bool pending = false;  // jobs[cur ^ 1] updated, not drawn yet
        bool stop = false;
        double last_present = glfwGetTime(), wall_acc = 0;
        auto update = [&](Job& j) {  // (on the game's thread)
            static const bool attached = [] {  // (the profiler's zones on this thread: the game thread's own stack)
                prof::game_thread_attach();
                prof::thread_name("game thread");
                return true;
            }();
            (void)attached;
            const prof::Job pj(prof::kWorkerGame);
            mrp::prof_frame(j.frame);
            mrp::frame_hooks_frame(j.frame);
            mrpw::view_widen_frame(j.frame);
            host::port_check_frame(j.frame);
#ifdef RAC3_DEVTOOLS
            static const uint64_t sample_from = std::getenv("RAC3_SAMPLE_FROM") ? std::strtoull(std::getenv("RAC3_SAMPLE_FROM"), nullptr, 10) : 0;
            if (j.frame == sample_from) devtools::sample_prof_start();  // (testing: RAC3_SAMPLE_PROF, from frame RAC3_SAMPLE_FROM)
#endif
            const double t0 = glfwGetTime();
            {
                RAC3_PROF_ZONE(kAudioStep);
                host::audio_out_hold(j.game_frames == 0);
                host::audio_out_step(true);
            }
            for (int k = 0; k < j.game_frames && !game_returned; ++k) {
                {
                    RAC3_PROF_ZONE(kGameCode);
                    game_returned = ee_thread_run(game_entry);
                }
                enhance::corrected_texts_game_frame();  // (the text table in use checked between game frames)
                enhance::bug_fixes_game_frame(!headless);  // (Bug Fixes: src/enhance/bug_fixes.h; the pipelined frame is never online)
#ifdef RAC3_DEVTOOLS
                RAC3_PROF_ZONE(kGameFrames);
                devtools::dev_menu_game_frame();  // (the debug menu's cheats and its requests, between game frames)
#endif
            }
#ifdef RAC3_DEVTOOLS
            if (j.game_frames == 0) devtools::dev_menu_game_frame();  // (paused: its requests still done)
#endif
            if (j.game_frames > 0) {
                enhance::language_frame();
                enhance::advanced_game_frame();
                host::progress_frame();
                enhance::controls_game_frame();  // (M21: the PC's next / previous weapon)
                enhance::control_style_game_frame(true);  // (the Modern style: the aim on or off, the player's mode put back)
            }  // (M17: the text language set once the front end's bank is loaded, kept)
            {
                RAC3_PROF_ZONE(kAudioStep);
                host::audio_out_step(false);
            }
            {
                RAC3_PROF_ZONE(kFrameTake);
                host::gs_display_take(j.df);
            }
            RAC3_PROF_ZONE(kGameFrames);
            j.update_ms = (glfwGetTime() - t0) * 1000.0;
            j.drain_ms = host::gs_display_drain_ms(&j.drains);
            static const bool prof_slow = std::getenv("RAC3_FRAME_PROF") != nullptr;  // testing: each update past a 60 Hz frame
            if (prof_slow && j.update_ms > 1000.0 / 60.0)
                std::printf("[prof] frame %llu slow: update %.2f ms (waited for the sink %.2f)\n", static_cast<unsigned long long>(j.frame), j.update_ms, j.drain_ms);
            ++j.frame;
            testing_state_hook(j.frame);
            testing_ram_hook(j.frame);
            behav_trace_frame(j.frame);
            if (j.frame == dump_frame && !dump_file.empty()) {
                std::ofstream out(dump_file, std::ios::binary);
                out.write(reinterpret_cast<const char*>(ee_get_ram_base()), 32 * 1024 * 1024);
                out.write(reinterpret_cast<const char*>(ee_get_scratchpad_base()), 16 * 1024);
                std::printf("[host] RAM dump at frame %llu: %s\n", static_cast<unsigned long long>(j.frame), dump_file.c_str());
            }
        };
        auto present = [&](Job& j, bool last) {  // (on this thread)
            int fb_w = 0, fb_h = 0;
            glfwGetFramebufferSize(window, &fb_w, &fb_h);
            frame_begin(fb_w, fb_h);
            const double tw = glfwGetTime();
            {
                RAC3_PROF_ZONE(kSinkTakeWait);
                host::gs_display_wait(j.df);  // (the sink's thread done with the frame)
            }
            const double t1 = glfwGetTime();
            j.take_wait_ms = (t1 - tw) * 1000.0;
            prim_dump(j.df.prims, j.frame);  // (testing: RAC3_GS_PRIMDUMP)
            redraw_check(j.df, j.frame, fb_w, fb_h);  // (testing: RAC3_REDRAW)
            const bool enhanced = enhance::graphics().enhanced;
            {
                RAC3_PROF_ZONE(kDraw);
                host::gs_display_draw(j.df, fb_w, fb_h);
            }
            fx_count_line(j.frame, enhanced);  // (testing: RAC3_FX_COUNTS)
            static const bool prof = std::getenv("RAC3_FRAME_PROF") != nullptr;  // testing: where a frame's time goes
            const double now = glfwGetTime();
            if (prof) {
                static double upd = 0, sink = 0, disp = 0, drain = 0, twait = 0, wall_max = 0;
                static int n = 0, drains = 0;
                wall_max = std::max(wall_max, (now - last_present) * 1000.0);
                upd += j.update_ms;
                sink += j.df.sink_ms;
                drain += j.drain_ms;
                drains += j.drains;
                twait += j.take_wait_ms;
                disp += (now - t1) * 1000.0;
                if (++n == 120) {
                    char paced[96];
                    std::snprintf(paced, sizeof paced, ", 60 Hz paced: %d pictures late, by %.2f ms at most", pacer.late, pacer.late_max * 1000.0);
                    std::printf("[prof] frame %llu: update %.2f ms (waited for the sink %.2f in %.1f waits), the VIF / VU1 / GS replica %.2f ms (the drawing waited %.2f), "
                                "display %.2f ms, wall %.2f ms (pipelined; the longest %.2f%s)\n",
                                static_cast<unsigned long long>(j.frame - 1), upd / n, drain / n, static_cast<double>(drains) / n, sink / n, twait / n, disp / n,
                                wall_acc / n, wall_max,
                                pacer.timed ? paced : "");
                    upd = sink = disp = wall_acc = drain = twait = wall_max = 0;
                    n = drains = 0;
                    pacer.late = 0;
                    pacer.late_max = 0;
                }
            }
#ifdef RAC3_DEVTOOLS
            {
                RAC3_PROF_ZONE(kDebugMenu);
                devtools::dev_menu_draw(j.update_ms, (now - last_present) * 1000.0);
            }
#endif
            wall_acc += (now - last_present) * 1000.0;
            last_present = now;
            static const uint64_t fbhash_from = std::getenv("RAC3_FBHASH_FROM") ? std::strtoull(std::getenv("RAC3_FBHASH_FROM"), nullptr, 10) : 0;
            // (M43, testing: RAC3_FBHASH_TILES=n, with RAC3_FBHASH_FROM: also the picture's n x n tiles hashed, a line a frame (`[fbtile]`,
            // tile rows from the bottom on OpenGL, from the top on Vulkan) - where in the picture a frame differs)
            static const int fbtiles = std::getenv("RAC3_FBHASH_TILES") ? std::atoi(std::getenv("RAC3_FBHASH_TILES")) : 0;
            auto fb_tiles = [&](const std::vector<unsigned char>& px, size_t bpp) {
                if (fbtiles <= 0 || fb_w <= 0 || fb_h <= 0) return;
                std::string l;
                for (int ty = 0; ty < fbtiles; ++ty)
                    for (int tx = 0; tx < fbtiles; ++tx) {
                        uint64_t h = 0xcbf29ce484222325ull;
                        for (int y = ty * fb_h / fbtiles; y < (ty + 1) * fb_h / fbtiles; ++y)
                            for (int x = tx * fb_w / fbtiles; x < (tx + 1) * fb_w / fbtiles; ++x)
                                for (size_t c = 0; c < 3; ++c) h = (h ^ px[(static_cast<size_t>(y) * fb_w + x) * bpp + c]) * 0x100000001b3ull;
                        char t[24];
                        std::snprintf(t, sizeof t, " %08x", static_cast<unsigned>(h ^ (h >> 32)));
                        l += t;
                    }
                std::fprintf(stderr, "[fbtile] %llu%s\n", static_cast<unsigned long long>(j.frame), l.c_str());
            };
            // (M43, testing: RAC3_FBHASH_REF=<a run's [fbhash] lines>, with RAC3_FBHASH_FROM: a frame whose hash is not that run's saved,
            // fbdiff_<frame>.ppm)
            static const std::unordered_map<uint64_t, uint64_t> fb_ref = [] {
                std::unordered_map<uint64_t, uint64_t> m;
                if (const char* e = std::getenv("RAC3_FBHASH_REF")) {
                    std::ifstream in(e);
                    std::string tag;
                    uint64_t fr = 0;
                    std::string hx;
                    while (in >> tag >> fr >> hx) m[fr] = std::strtoull(hx.c_str(), nullptr, 16);
                }
                return m;
            }();
            // (M43, testing: RAC3_INTER_AT=<f1>,..: the post pass's textures and the shadow maps hashed at those frames, as at a mismatch)
            static const std::set<uint64_t> inter_at = [] {
                std::set<uint64_t> st;
                if (const char* e = std::getenv("RAC3_INTER_AT"))
                    for (const char* p = e; *p != '\0';) {
                        st.insert(std::strtoull(p, nullptr, 10));
                        const char* c = std::strchr(p, ',');
                        if (c == nullptr) break;
                        p = c + 1;
                    }
                return st;
            }();
            auto fb_check = [&](uint64_t hsh) {
                const auto it = fb_ref.find(j.frame);
                const bool differs = it != fb_ref.end() && it->second != hsh;
                if (differs || inter_at.count(j.frame) != 0) mrpw::lighting_debug_hash(j.frame), gs::flake_debug_hash(j.frame);  // (M44: + the 2D's)
                if (differs) save_ppm(("fbdiff_" + std::to_string(j.frame) + ".ppm").c_str(), fb_w, fb_h);
            };
            if (fbhash_from != 0 && j.frame >= fbhash_from && !vk::is_active()) {  // (testing, M28b: the picture's hash every frame from there)
                std::vector<unsigned char> px(static_cast<size_t>(fb_w) * fb_h * 3);
                glPixelStorei(GL_PACK_ALIGNMENT, 1);
                glReadPixels(0, 0, fb_w, fb_h, GL_RGB, GL_UNSIGNED_BYTE, px.data());
                uint64_t hsh = 0xcbf29ce484222325ull;
                for (unsigned char c : px) hsh = (hsh ^ c) * 0x100000001b3ull;
                std::fprintf(stderr, "[fbhash] %llu %016llx\n", static_cast<unsigned long long>(j.frame), static_cast<unsigned long long>(hsh));
                fb_tiles(px, 3);
                fb_check(hsh);
            } else if (fbhash_from != 0 && j.frame >= fbhash_from) {  // (M42, testing: Vulkan's - the frame's main image read back, as its shots)
                std::vector<unsigned char> px(static_cast<size_t>(fb_w) * fb_h * 4);
                vk::read_image_rgba(vk::main_color_image(), fb_w, fb_h, px.data());
                uint64_t hsh = 0xcbf29ce484222325ull;
                for (size_t i = 0; i < px.size(); i += 4)
                    for (size_t c = 0; c < 3; ++c) hsh = (hsh ^ px[i + c]) * 0x100000001b3ull;
                std::fprintf(stderr, "[fbhash] %llu %016llx\n", static_cast<unsigned long long>(j.frame), static_cast<unsigned long long>(hsh));
                fb_tiles(px, 4);
                fb_check(hsh);
            }
            if (shots.count(j.frame) != 0) {
                RAC3_PROF_ZONE(kScreenshots);
                save_ppm(("shot_" + std::to_string(j.frame) + ".ppm").c_str(), fb_w, fb_h);
            }
            if (last) {
                if (headless) save_ppm("screenshot.ppm", fb_w, fb_h);
                if (vulkan) vk::end_frame();
                host::gs_display_release(j.df);
                return;
            }
            {
                RAC3_PROF_ZONE(kPacing);
                pacer.wait(fb_w <= 0 || fb_h <= 0);
            }
            {
                RAC3_PROF_ZONE(kPresent);
                input_wait.before_present(j.read_at);
                frame_present();
                input_wait.after_present();
            }
            host::gs_display_release(j.df);
        };
        while (!stop && !glfwWindowShouldClose(window)) {
            prof::frame_mark();  // (the profiler: the frame before ends here)
            wait_for_display();
            int ev_zone = prof::begin(prof::kEvents);
            int game_frames = 1;
#ifdef RAC3_DEVTOOLS
            devtools::dev_menu_poll(window);
            game_frames = devtools::dev_menu_game_frames();  // (pause, single step, speed)
#endif
            display_settings();
            if (enhance::advanced_focus_paused(headless || glfwGetWindowAttrib(window, GLFW_FOCUSED) != 0, frame)) {
                // (M17: Pause on Focus Loss) no game frame, nothing drawn or presented (the last picture stays), the sound held
                host::audio_out_hold(true);
                prof::end(ev_zone);
                glfwWaitEventsTimeout(1.0 / 60.0);
                continue;
            }
            if (game_frames == 1) game_frames = pacer.steps;  // (Frame Rate Cap 30: two game frames a picture)
            game_frames = speed_frame(false, game_frames);
            prof::frame_steps(game_frames);
            bool menu_input = false, in_a_row = false;
#ifdef RAC3_DEVTOOLS
            menu_input = devtools::dev_menu_owns_input();  // (the pad to the menu, or Ratchet moved by hand)
            in_a_row = devtools::dev_settings().open;      // (the debug menu open: its widgets read the game's state while drawn)
#endif
            if (in_a_row && pending) {  // (the frame before drawn first)
                prof::end(ev_zone);
                ev_zone = -1;
                present(jobs[cur ^ 1], false);
                pending = false;
            }
            if (ev_zone < 0) ev_zone = prof::begin(prof::kEvents);
            Job& j = jobs[cur];
            j.read_at = input_wait.now();
            host::host_pad_frame(window, frame, menu_input);
            prof::end(ev_zone);
            j.frame = frame;
            j.game_frames = game_frames;
            host::game_thread_run([&update, &j] { update(j); });
            if (pending) {
                present(jobs[cur ^ 1], false);
                pending = false;
            }
            {
                RAC3_PROF_ZONE(kGameThreadWait);
                host::game_thread_wait();
            }
            frame = j.frame;
            stop = max_frames != 0 && frame >= max_frames;
            if (in_a_row || stop) present(j, stop);
            else {
                pending = true;
                cur ^= 1;
            }
            RAC3_PROF_ZONE(kEvents);
            glfwPollEvents();
        }
        host::game_thread_stop();
        // Window close skips present() for the last submitted job. The
        // async sink still owns a pointer into jobs until the take finishes.
        if (pending) host::gs_display_wait(jobs[cur ^ 1].df);
        host::gs_display_release_sync();
    }
    while (!pipeline && !glfwWindowShouldClose(window)) {
        prof::frame_mark();  // (the profiler: the frame before ends here)
        wait_for_display();
        const int ev_zone = prof::begin(prof::kEvents);
        int game_frames = 1;
#ifdef RAC3_DEVTOOLS
        devtools::dev_menu_poll(window);
        game_frames = devtools::dev_menu_game_frames();  // (pause, single step, speed)
#endif
        display_settings();
        if (enhance::advanced_focus_paused(headless || glfwGetWindowAttrib(window, GLFW_FOCUSED) != 0, frame)) {
            // (M17: Pause on Focus Loss) no game frame, nothing drawn or presented (the last picture stays), the sound held
            host::audio_out_hold(true);
            prof::end(ev_zone);
            glfwWaitEventsTimeout(1.0 / 60.0);
            continue;
        }
        if (game_frames == 1) game_frames = pacer.steps;  // (Frame Rate Cap 30: two game frames a picture)
        prof::frame_steps(game_frames);
        bool menu_input = false;
#ifdef RAC3_DEVTOOLS
        menu_input = devtools::dev_menu_owns_input();  // (the pad to the menu, or Ratchet moved by hand)
#endif
        const double read_at = input_wait.now();
        host::host_pad_frame(window, frame, menu_input);
#ifdef RAC3_NET
        // (online, src/net/online.h: one game frame a host frame, none while held: the lobby, the transfer, the others' records)
        if (online::online_wanted()) {
            const bool run = online::online_frame(frame);
            game_frames = run ? std::min(game_frames, 1) : 0;
            if (!run) ++frames_held;
        }
        const int with_speed = speed_frame(online::online_wanted(), game_frames);
#else
        const int with_speed = speed_frame(false, game_frames);
#endif
        if (with_speed != game_frames) prof::frame_steps(game_frames = with_speed);
        prof::end(ev_zone);
        mrp::prof_frame(frame);
        mrp::frame_hooks_frame(frame);
        mrpw::view_widen_frame(frame);
        host::port_check_frame(frame);
#ifdef RAC3_DEVTOOLS
        static const uint64_t sample_from = std::getenv("RAC3_SAMPLE_FROM") ? std::strtoull(std::getenv("RAC3_SAMPLE_FROM"), nullptr, 10) : 0;
        if (frame == sample_from) devtools::sample_prof_start();  // (testing: RAC3_SAMPLE_PROF, from frame RAC3_SAMPLE_FROM)
#endif
        const double t0 = glfwGetTime();
        // a game frame: the game's coroutine runs until its next vsync wait (or its end)
        {
            RAC3_PROF_ZONE(kAudioStep);
            host::audio_out_hold(game_frames == 0);  // (the debug menu's pause: the IOP's mirror waits too)
            host::audio_out_step(true);  // (the IOP's mirror plays alone only while the game's thread is stuck in a frame)
        }
#ifdef RAC3_NET
        const bool online_game = online::online_wanted();
#else
        constexpr bool online_game = false;
#endif
        for (int k = 0; k < game_frames && !game_returned; ++k) {
            {
                RAC3_PROF_ZONE(kGameCode);
                game_returned = ee_thread_run(game_entry);
            }
            enhance::corrected_texts_game_frame();  // (the text table in use checked between game frames)
            enhance::bug_fixes_game_frame(!headless && !online_game);  // (Bug Fixes: src/enhance/bug_fixes.h)
#ifdef RAC3_DEVTOOLS
            RAC3_PROF_ZONE(kGameFrames);
            devtools::dev_menu_game_frame();  // (the debug menu's cheats and its requests, between game frames)
#endif
        }
#ifdef RAC3_DEVTOOLS
        if (game_frames == 0) devtools::dev_menu_game_frame();  // (paused: its requests still done)
#endif
        if (game_frames > 0) {
            enhance::language_frame();
            enhance::advanced_game_frame();
            host::progress_frame();
            enhance::controls_game_frame(!online_game);  // (M21: the PC's next / previous weapon; Tap Triangle)
            enhance::control_style_game_frame(!online_game);  // (the Modern style: the aim on or off, the player's mode put back)
        }  // (M17: the text language set once the front end's bank is loaded, kept)
        {
            RAC3_PROF_ZONE(kAudioStep);
            host::audio_out_step(false);
        }
        const double update_ms = (glfwGetTime() - t0) * 1000.0;
        int fb_w = 0, fb_h = 0;
        glfwGetFramebufferSize(window, &fb_w, &fb_h);
        frame_begin(fb_w, fb_h);
        const double t1 = glfwGetTime();
        {
            RAC3_PROF_ZONE(kDraw);
            host::gs_display_frame(fb_w, fb_h);  // the frame the game drew
        }
        static const bool prof = std::getenv("RAC3_FRAME_PROF") != nullptr;  // testing: where a frame's time goes
        if (prof) {
            static double upd = 0, sink = 0, disp = 0;
            static int n = 0;
            upd += update_ms;
            sink += host::gs_display_sink_ms();
            disp += (glfwGetTime() - t1) * 1000.0;
            if (++n == 120) {
                std::printf("[prof] frame %llu: update %.2f ms (of which the VIF / VU1 / GS replica %.2f), display %.2f ms\n",
                            static_cast<unsigned long long>(frame), upd / n, sink / n, disp / n);
                upd = sink = disp = 0;
                n = 0;
            }
        }
#ifdef RAC3_DEVTOOLS
        static double last = glfwGetTime();
        const double now = glfwGetTime();
        {
            RAC3_PROF_ZONE(kDebugMenu);
            devtools::dev_menu_draw(update_ms, (now - last) * 1000.0);
        }
        last = now;
#else
        (void)update_ms;
#endif
        ++frame;
        const int gf_zone = prof::begin(prof::kGameFrames);
        testing_state_hook(frame);
        testing_ram_hook(frame);
        behav_trace_frame(frame);
        if (frame == dump_frame && !dump_file.empty()) {
            std::ofstream out(dump_file, std::ios::binary);
            out.write(reinterpret_cast<const char*>(ee_get_ram_base()), 32 * 1024 * 1024);
            out.write(reinterpret_cast<const char*>(ee_get_scratchpad_base()), 16 * 1024);
            std::printf("[host] RAM dump at frame %llu: %s\n", static_cast<unsigned long long>(frame), dump_file.c_str());
        }
        prof::end(gf_zone);
        if (shots.count(frame) != 0) {
            RAC3_PROF_ZONE(kScreenshots);
            save_ppm(("shot_" + std::to_string(frame) + ".ppm").c_str(), fb_w, fb_h);
        }
        if (max_frames != 0 && frame >= max_frames + frames_held) {
            if (headless) save_ppm("screenshot.ppm", fb_w, fb_h);
            if (vulkan) vk::end_frame();
            break;
        }
        {
            RAC3_PROF_ZONE(kPacing);
            pacer.wait(fb_w <= 0 || fb_h <= 0);
        }
        {
            RAC3_PROF_ZONE(kPresent);
            input_wait.before_present(read_at);
            frame_present();
            input_wait.after_present();
        }
        RAC3_PROF_ZONE(kEvents);
        glfwPollEvents();
    }
    rac::crash::closing();
#ifdef RAC3_NET
    online::online_exit(frame);  // (the session left, its members told: src/net/online.h)
#endif
    host::progress_finish();  // (the time played since its last write)
    host::gs_display_stop();  // (the sink's thread done: the reports below read its state)
    std::printf("[host] %llu frames%s\n", static_cast<unsigned long long>(frame), game_returned ? " (the game's entry returned)" : "");
    rac3::vu0::fallback_report();  // (testing, RAC3_VU_FALLBACK=1: the VU starts no port ran)
    rac3::vu1::fallback_report();
    rac3::mrpw::world_check_report();
    rac3::mrpm::moby_check_report();
    rac3::mrps::shrub_mrp_report();
    rac3::mrpm::moby_draw_report();
    rac3::mrpt::tie_mrp_report();
    rac3::mrpm::moby_skin_report();
    rac3::mrpf::tfrag_mrp_report();
    rac3::mrp::prof_report();
    rac3::native::check_report();
    rac3::mrp::frame_hooks_report();
    rac3::mrpw::view_widen_report();
    rac3::platform::placement_report();  // (M39, testing: RAC3_AFFINITY_REPORT, where the threads ran)
    rac3::vu0l::report();
    rac3::perf::pose::report();
    rac3::perf::world_cull::report();
    rac3::perf::tfrag_light::report();
    rac3::perf::tie_light::report();
    rac3::ee_read_watch_report();
    rac3::mrpw::mrp_world_report();
    rac3::host::port_check_report();
    behav_trace_shutdown();
    prof::shutdown();  // (a pending trace written, the CSV closed)
#ifdef RAC3_DEVTOOLS
    devtools::sample_prof_stop();
    devtools::dev_menu_shutdown();
#endif
    host::audio_out_stop();
    host::host_pad_shutdown();  // (M21: the gamepad's motors stilled)
    movie_hw_close();  // (a movie still playing: its file's loader stopped)
    if (vulkan) vk::shutdown();
    glfwDestroyWindow(window);
    glfwTerminate();
    shutdown_memory();
    return 0;
}
