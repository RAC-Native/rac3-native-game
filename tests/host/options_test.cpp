#include <enhance/gpu_value.h>
#include <host/swap_notice.h>

#include <cstdio>
#include <cstdlib>

static void check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

int main() {
    namespace hi = rac::host_input;
    for (const bool pad : {true, false}) {
        rac3::host::SwapNotice notice;
        hi::Remapper remap;
        auto b = hi::default_bindings();
        const auto device = pad ? hi::Device::kPad : hi::Device::kKeyboardMouse;
        const auto old = hi::device_inputs(b, hi::PadControl::kCross, device);
        remap.begin(1, device);
        remap.frame(b, {});
        hi::HostState press;
        if (pad) press.pad_present = press.pad_buttons[hi::PAD_A] = true;
        else press.keys[hi::KEY_SPACE] = true;
        remap.frame(b, press);
        check(notice.take(remap, 1) && notice.displaced(1) && std::string(notice.displaced(1)) == "Cross" &&
              !notice.displaced(0), "wrong notice");
        check(hi::device_inputs(b, hi::PadControl::kCircle, device).front().code == old.front().code, "wrong assignment");
        remap.frame(b, {});
        remap.begin(0, device);
        remap.cancel();
        check(!notice.take(remap, 0) && !notice.displaced(1), "stale notice");
    }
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
