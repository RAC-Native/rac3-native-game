#include <enhance/gpu_value.h>

#include <cstdio>
#include <cstdlib>

static void check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

int main() {
    using namespace rac3::enhance;
    Graphics g;
    g.gpu = "NVIDIA GeForce RTX 4070";
    g.gpu_uuid = "two";
    const auto names = rac::vk::gpu_labels({g.gpu, g.gpu}, 18);
    const Gpu first{g.gpu, "one", names[0]}, second{g.gpu, "two", names[1]};
    check(gpu_value(g, {first, second}, "Missing") == "RTX 4070 #2", "duplicate GPU");
    check(gpu_value(g, {first}, "Missing") == "RTX 4070 (Missing)", "missing twin");
    check(gpu_value(g, {}, "Missing") == "RTX 4070", "no enumeration");
    check(gpu_value(g, {first, second}, "Missing") == "RTX 4070 #2" && g.gpu_uuid == "two", "restore");
    g.gpu_uuid.clear();
    check(gpu_value(g, {first}, "Missing") == "RTX 4070", "name only");
}
