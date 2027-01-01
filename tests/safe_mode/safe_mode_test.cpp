// Safe mode's settings (src/enhance/graphics.h graphics_set_safe_mode): the defaults in a small 4:3 window for the run, and a preferences
// file that keeps the player's rows but the ones changed in it. No disc, no window:
//   cmake --build build --target rac3-safe-mode-test && build/rac3-safe-mode-test <a scratch file>
#include <enhance/graphics.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>

#include <platform/platform.h>

using namespace rac3;
namespace {
int g_failed = 0;
void check(bool ok, const char* what) {
    if (!ok) std::printf("FAILED: %s\n", what), ++g_failed;
}
std::string read(const char* path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
// The file with the lines of `from` replaced by `to`
std::string with(std::string s, const std::string& from, const std::string& to) {
    const size_t at = s.find(from);
    return at == std::string::npos ? s : s.replace(at, from.size(), to);
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const char* path = argv[1];
    // a player's file: every row away from its default, a key of a later version
    const std::string mine =
        "display 1\nwindow 2560 1440\nrender_scale 150\naspect 2\nfit 1\nlod 4\nfov 110\nvsync 0\nfps_cap 144\nlighting 3\ndynamic_shadows 1\n"
        "ambient_occlusion 9\nhud 2\nmonitor DELL U2720Q\ngraphics 1\nlighting_quality 2\nrenderer vulkan\nrenderer_set 1\ngame_speed 80\n"
        "gpu NVIDIA GeForce RTX 4070 Ti\ngpu_uuid 0123\nfxaa 1\nsurface_detail 1\nof_a_later_version 7\n";
    platform::set_environment("RAC3_GRAPHICS_FILE", path);

    // the World Renderer row: Native for a file without the key, and Classic kept once chosen
    std::ofstream(path, std::ios::binary) << "graphics 0\nfov 110\n";
    enhance::graphics_load(true);
    enhance::Graphics w = enhance::graphics();
    check(w.native_world, "a file without the key: Native");
    w.native_world = false;
    enhance::graphics_set(w);
    enhance::graphics_frame();
    check(read(path).find("world_renderer 0\n") != std::string::npos, "Classic written");
    w.native_world = true;
    enhance::graphics_set(w);
    enhance::graphics_load(true);  // (the next start: the file again)
    check(!enhance::graphics().native_world, "Classic read back");
    enhance::graphics_set(enhance::Graphics{});
    enhance::graphics_frame();

    std::ofstream(path, std::ios::binary) << mine;
    enhance::graphics_load(true);
    check(enhance::graphics().fullscreen && enhance::graphics().vulkan, "the player's settings read");
    enhance::graphics_set_safe_mode();

    enhance::Graphics g = enhance::graphics();
    check(enhance::graphics_safe_mode() && !g.fullscreen && g.win_w == 640 && g.win_h == 480 && g.monitor.empty(), "a small window");
    check(g.aspect == enhance::kAspect43 && !g.stretch && g.fov == 100 && g.hud == enhance::kHud43, "4:3");
    check(!g.enhanced && !g.fxaa && !g.surface_detail && g.render_scale == 0 && g.game_speed == 100 && g.vsync && g.fps_cap == 60, "no added effect");
    check(!g.native_world, "the Classic world renderer");
    check(g.vulkan && !g.renderer_auto && g.gpu == "NVIDIA GeForce RTX 4070 Ti", "the Renderer and GPU rows still show the player's");
    enhance::graphics_frame();
    check(read(path) == mine, "nothing changed: the file as it was");

    g.vsync = false;  // (as the file has it already: no difference to the file)
    enhance::graphics_set(g);
    enhance::graphics_frame();
    check(read(path) == mine, "V-Sync off, as it was");
    g.fov = 120;
    g.pixel_light = true;  // (a key the file has not)
    enhance::graphics_set(g);
    enhance::graphics_frame();
    std::string want = with(mine, "fov 110", "fov 120") + "pixel_lighting 1\n";
    check(read(path) == want, "the rows changed, and no other");
    g.vulkan = false;  // (the way out of a renderer that crashes: OpenGL chosen)
    enhance::graphics_set(g);
    enhance::graphics_frame();
    want = with(want, "renderer vulkan", "renderer opengl");
    check(read(path) == want, "OpenGL chosen for good");
    std::remove(path);
    std::printf(g_failed == 0 ? "safe mode: ok\n" : "safe mode: %d FAILED\n", g_failed);
    return g_failed != 0;
}
