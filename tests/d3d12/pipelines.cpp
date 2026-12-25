// tests/d3d12/pipelines.cpp: every Direct3D 12 pipeline of the renderer made on this machine's device, with no game data and no window:
// a line each, and what the driver said of one it refuses (the engine's docs/d3d12.md, section 4). 0 when all are made.
//   cmake --build <build dir> --target rac3-d3d12-pipelines
#include <rac/vk/d3d12/d3d12_host.h>
#include <rac/vk/vk_backend.h>
#include <rac/vk/vk_context.h>

#include <cstdio>

namespace rac3 {
void register_d3d12_shaders();  // (the generated table)
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    rac3::register_d3d12_shaders();
    rac::vk::select_backend(rac::vk::Backend::kD3D12);
    if (!rac::vk::init(nullptr, false, true)) {
        std::printf("FAIL Direct3D 12 did not start: %s\n", rac::vk::init_failure_text().c_str());
        return 1;
    }
    const int failed = rac::d3d12::check_every_pipeline();
    rac::vk::shutdown();
    std::printf("%s\n", failed == 0 ? "passed" : "FAILED");
    return failed == 0 ? 0 : 1;
}
