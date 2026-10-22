#include <runtime/kernel/ee_kernel.h>

#include <runtime/kernel/disc.h>
#include <runtime/kernel/ee_memory.h>

namespace rac3 {

namespace {
std::vector<std::string> g_extra_args;
uint32_t g_heap_start = 0, g_heap_size = 0;
}  // namespace

void kernel_set_boot_args(std::vector<std::string> args) { g_extra_args = std::move(args); }

uint32_t kernel_setup_thread(uint32_t /*gp*/, uint32_t stack, uint32_t stack_size, uint32_t args, uint32_t /*root*/) {
    if (args != 0) {
        std::vector<std::string> argv{"cdrom0:\\" + disc_boot_elf() + ";1"};
        argv.insert(argv.end(), g_extra_args.begin(), g_extra_args.end());
        if (argv.size() > 16) argv.resize(16);
        uint32_t text = args + 4 + 16 * 4;  // the strings, after argc and argv[16]
        const uint32_t text_end = text + 256;
        uint32_t argc = 0;
        for (const std::string& a : argv) {
            if (text + a.size() + 1 > text_end) break;
            ee_write<uint32_t>(args + 4 + 4 * argc, text);
            for (char c : a) ee_write<uint8_t>(text++, static_cast<uint8_t>(c));
            ee_write<uint8_t>(text++, 0);
            ++argc;
        }
        ee_write<uint32_t>(args, argc);
    }
    return stack + stack_size;
}

uint32_t kernel_setup_heap(uint32_t heap, uint32_t heap_size) {
    g_heap_start = heap;
    g_heap_size = heap_size;
    return heap;
}

void kernel_flush_cache(int32_t /*mode*/) {}

}  // namespace rac3
