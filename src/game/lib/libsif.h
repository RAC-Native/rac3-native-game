// libkernel's SIF remote procedure calls, on the EE: the calls that exchange packets with the IOP and wait for its
// answers are host code (runtime/sif/sif_rpc.h): the IOP is not emulated, its modules are host servers that answer at
// once. sceSifInitCmd 0x1218b8 and sceSifInitRpc 0x121fe8 run as the game's own code (generated): they set up the EE's
// side, and find the IOP up through its SIF registers (runtime/kernel/ee_kernel.cpp, SifGetReg).
#ifndef RAC3_GAME_LIB_LIBSIF_H
#define RAC3_GAME_LIB_LIBSIF_H

#include <cstdint>

namespace rac3 {

// orig: 0x00122630 — sceSifBindRpc(client, server id, mode): the client bound to a host IOP server; 0, or -1
int32_t lib_sif_bind_rpc(uint32_t client, uint32_t sid, uint32_t mode);
// orig: 0x00122810 — sceSifCallRpc(client, fno, mode, send, ssize, recv, rsize, end function, its argument): the server
// runs at once. Its ninth argument is on the caller's stack: the generated callers pass it through their unit's glue.
int32_t lib_sif_call_rpc(uint32_t client, uint32_t fno, uint32_t mode, uint32_t send, uint32_t ssize, uint32_t recv,
                         uint32_t rsize, uint32_t end, uint32_t end_param);
// orig: 0x00122a10 — sceSifCheckStatRpc(client): 1 while a call is in flight (never, on the host)
int32_t lib_sif_check_stat_rpc(uint32_t client);

}  // namespace rac3

#endif
