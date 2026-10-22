// The oracle (docs/oracle.md): the ported game code run against the original, executed by the EE interpreter
// (decision 6), on the same EE memory; the whole of EE RAM, the scratchpad and the return value must match.
#include "ovl_oracle.h"

#include <runtime/ee/ps2_fpu.h>

#include <string>

using namespace rac3;
using namespace rac3::oracle;

int main(int argc, char** argv) {
    ps2fpu::enter_ee_rounding();  // the EE's float rounding (toward zero), as the game runs
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    for (int i = 1; i + 1 < argc; i += 2)
        if (std::string(argv[i]) == "--batch") g_only_batch = std::atoi(argv[i + 1]);
    if (const char* sd = std::getenv("ORACLE_SEED")) rng.seed(static_cast<uint32_t>(std::strtoul(sd, nullptr, 0)));
    if (!setup_boot()) return SKIP_CODE;
    set_baseline_current();

    batch_1();
    batch_2();
    batch_3();

    std::printf("%s: %d failing function(s)\n", g_fail ? "FAIL" : "PASS", g_fail);
    return g_fail ? 1 : 0;
}
