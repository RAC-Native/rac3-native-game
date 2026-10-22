#include <game/lib/libsif.h>

#include <game/dispatch.h>
#include <runtime/sif/sif_rpc.h>

namespace rac3 {

namespace {
// the end functions of the calls run through the dispatcher (the game's code, by its address), with their argument in a0
[[maybe_unused]] const bool k_runner = [] {
    sif_set_end_runner([](uint32_t fn, uint32_t arg) { dispatch_tr(fn, arg, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0); });
    return true;
}();
}  // namespace

// orig: 0x00122630
int32_t lib_sif_bind_rpc(uint32_t client, uint32_t sid, uint32_t mode) { return sif_bind_rpc(client, sid, mode); }

// orig: 0x00122810
int32_t lib_sif_call_rpc(uint32_t client, uint32_t fno, uint32_t mode, uint32_t send, uint32_t ssize, uint32_t recv,
                         uint32_t rsize, uint32_t end, uint32_t end_param) {
    return sif_call_rpc(client, fno, mode, send, ssize, recv, rsize, end, end_param);
}

// orig: 0x00122a10
int32_t lib_sif_check_stat_rpc(uint32_t client) { return sif_check_stat_rpc(client); }

}  // namespace rac3
