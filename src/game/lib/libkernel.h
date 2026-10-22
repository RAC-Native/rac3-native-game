// The EE kernel's calls, as the game's libkernel makes them: each wrapper of the game's executable (`addiu v1, N;
// syscall; jr ra`), here a host function under the wrapper's address. The PS2's kernel is not part of the game and is not
// ported: kernel_syscall (runtime/kernel/ee_kernel.h) does what the game can observe of each call. The names are the
// syscalls' in Sony's numbering (as the PS2 homebrew SDK documents them); "unnamed" where the number has no sure name.
// The generators (tools/codegen) call them through these declarations.
#ifndef RAC3_GAME_LIB_LIBKERNEL_H
#define RAC3_GAME_LIB_LIBKERNEL_H

#include <cstddef>
#include <cstdint>

namespace rac3 {

// orig: 0x0011ea00 — unnamed (syscall 0)
int32_t sys_0(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ea10 — ResetEE (syscall 1)
int32_t sys_resetee(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ea20 — SetGsCrt (syscall 2)
int32_t sys_set_gs_crt(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ea30 — unnamed (syscall 3)
int32_t sys_3(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ea40 — Exit (syscall 4)
int32_t sys_exit(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ea50 — unnamed (syscall 5)
int32_t sys_5(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ea60 — LoadExecPS2 (syscall 6)
int32_t sys_load_execps2(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ea70 — ExecPS2 (syscall 7)
int32_t sys_execps2(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ea80 — unnamed (syscall 8)
int32_t sys_8(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ea90 — unnamed (syscall 9)
int32_t sys_9(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011eaa0 — unnamed (syscall 10)
int32_t sys_10(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011eab0 — unnamed (syscall 11)
int32_t sys_11(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011eac0 — unnamed (syscall 12)
int32_t sys_12(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ead0 — unnamed (syscall 13)
int32_t sys_13(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011eae0 — unnamed (syscall 14)
int32_t sys_14(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011eaf0 — unnamed (syscall 15)
int32_t sys_15(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011eb00 — AddIntcHandler (syscall 16)
int32_t sys_add_intc_handler(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011eb10 — AddIntcHandler (syscall 16)
int32_t sys_add_intc_handler_11eb10(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011eb20 — RemoveIntcHandler (syscall 17)
int32_t sys_remove_intc_handler(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011eb30 — AddDmacHandler (syscall 18)
int32_t sys_add_dmac_handler(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011eb40 — AddDmacHandler (syscall 18)
int32_t sys_add_dmac_handler_11eb40(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011eb50 — RemoveDmacHandler (syscall 19)
int32_t sys_remove_dmac_handler(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011eb60 — EnableIntc (syscall 20)
int32_t sys_enable_intc(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011eb70 — DisableIntc (syscall 21)
int32_t sys_disable_intc(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011eb80 — EnableDmac (syscall 22)
int32_t sys_enable_dmac(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011eb90 — DisableDmac (syscall 23)
int32_t sys_disable_dmac(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011eba0 — unnamed (syscall 252)
int32_t sys_252(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ebb0 — unnamed (syscall 253)
int32_t sys_253(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ebc0 — iEnableIntc (syscall -26)
int32_t sys_i_enable_intc(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ebd0 — iDisableIntc (syscall -27)
int32_t sys_i_disable_intc(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ebe0 — iEnableDmac (syscall -28)
int32_t sys_i_enable_dmac(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ebf0 — iDisableDmac (syscall -29)
int32_t sys_i_disable_dmac(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ec00 — unnamed (syscall -254)
int32_t sys_i254(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ec10 — unnamed (syscall -255)
int32_t sys_i255(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ec20 — CreateThread (syscall 32)
int32_t sys_create_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ec30 — DeleteThread (syscall 33)
int32_t sys_delete_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ec40 — StartThread (syscall 34)
int32_t sys_start_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ec50 — ExitThread (syscall 35)
int32_t sys_exit_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ec60 — ExitDeleteThread (syscall 36)
int32_t sys_exit_delete_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ec70 — TerminateThread (syscall 37)
int32_t sys_terminate_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ec80 — iTerminateThread (syscall -38)
int32_t sys_i_terminate_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ec90 — DisableDispatchThread (syscall 39)
int32_t sys_disable_dispatch_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011eca0 — EnableDispatchThread (syscall 40)
int32_t sys_enable_dispatch_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ecb0 — ChangeThreadPriority (syscall 41)
int32_t sys_change_thread_priority(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ecc0 — iChangeThreadPriority (syscall -42)
int32_t sys_i_change_thread_priority(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ecd0 — RotateThreadReadyQueue (syscall 43)
int32_t sys_rotate_thread_ready_queue(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ece0 — iRotateThreadReadyQueue (syscall -44)
int32_t sys_i_rotate_thread_ready_queue(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ecf0 — ReleaseWaitThread (syscall 45)
int32_t sys_release_wait_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ed00 — iReleaseWaitThread (syscall -46)
int32_t sys_i_release_wait_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ed10 — GetThreadId (syscall 47)
int32_t sys_get_thread_id(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ed20 — ReferThreadStatus (syscall 48)
int32_t sys_refer_thread_status(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ed30 — iReferThreadStatus (syscall -49)
int32_t sys_i_refer_thread_status(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ed40 — SleepThread (syscall 50)
int32_t sys_sleep_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ed50 — WakeupThread (syscall 51)
int32_t sys_wakeup_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ed60 — iWakeupThread (syscall -52)
int32_t sys_i_wakeup_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ed70 — CancelWakeupThread (syscall 53)
int32_t sys_cancel_wakeup_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ed80 — iCancelWakeupThread (syscall -54)
int32_t sys_i_cancel_wakeup_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ed90 — SuspendThread (syscall 55)
int32_t sys_suspend_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011eda0 — iSuspendThread (syscall -56)
int32_t sys_i_suspend_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011edb0 — ResumeThread (syscall 57)
int32_t sys_resume_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011edc0 — iResumeThread (syscall -58)
int32_t sys_i_resume_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011edd0 — unnamed (syscall 59)
int32_t sys_59(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ede0 — SetupThread (syscall 60)
int32_t sys_setup_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011edf0 — SetupHeap (syscall 61)
int32_t sys_setup_heap(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ee00 — EndOfHeap (syscall 62)
int32_t sys_end_of_heap(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ee10 — unnamed (syscall 63)
int32_t sys_63(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ee20 — CreateSema (syscall 64)
int32_t sys_create_sema(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ee30 — DeleteSema (syscall 65)
int32_t sys_delete_sema(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ee40 — SignalSema (syscall 66)
int32_t sys_signal_sema(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ee50 — iSignalSema (syscall -67)
int32_t sys_i_signal_sema(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ee60 — WaitSema (syscall 68)
int32_t sys_wait_sema(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ee70 — PollSema (syscall 69)
int32_t sys_poll_sema(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ee80 — iPollSema (syscall -70)
int32_t sys_i_poll_sema(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ee90 — ReferSemaStatus (syscall 71)
int32_t sys_refer_sema_status(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011eea0 — iReferSemaStatus (syscall -72)
int32_t sys_i_refer_sema_status(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011eeb0 — unnamed (syscall 73)
int32_t sys_73(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011eec0 — SetOsdConfigParam (syscall 74)
int32_t sys_set_osd_config_param(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011eed0 — GetOsdConfigParam (syscall 75)
int32_t sys_get_osd_config_param(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011eee0 — GetGsHParam (syscall 76)
int32_t sys_get_gsh_param(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011eef0 — GetGsVParam (syscall 77)
int32_t sys_get_gsv_param(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ef00 — SetGsHParam (syscall 78)
int32_t sys_set_gsh_param(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ef10 — SetGsVParam (syscall 79)
int32_t sys_set_gsv_param(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ef20 — unnamed (syscall 80)
int32_t sys_80(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ef30 — unnamed (syscall 81)
int32_t sys_81(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ef40 — unnamed (syscall 82)
int32_t sys_82(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ef50 — unnamed (syscall -83)
int32_t sys_i83(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ef60 — unnamed (syscall 84)
int32_t sys_84(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ef70 — unnamed (syscall -85)
int32_t sys_i85(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ef80 — unnamed (syscall 86)
int32_t sys_86(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011ef90 — unnamed (syscall 87)
int32_t sys_87(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011efa0 — unnamed (syscall -88)
int32_t sys_i88(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011efb0 — unnamed (syscall 89)
int32_t sys_89(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011efc0 — unnamed (syscall -90)
int32_t sys_i90(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011efd0 — unnamed (syscall 91)
int32_t sys_91(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011efe0 — unnamed (syscall 92)
int32_t sys_92(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011eff0 — unnamed (syscall -92)
int32_t sys_i92(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f000 — unnamed (syscall 93)
int32_t sys_93(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f010 — unnamed (syscall -93)
int32_t sys_i93(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f020 — unnamed (syscall 94)
int32_t sys_94(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f030 — unnamed (syscall -94)
int32_t sys_i94(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f040 — unnamed (syscall 95)
int32_t sys_95(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f050 — unnamed (syscall -95)
int32_t sys_i95(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f060 — unnamed (syscall 96)
int32_t sys_96(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f070 — unnamed (syscall 97)
int32_t sys_97(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f080 — unnamed (syscall 98)
int32_t sys_98(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f090 — unnamed (syscall 99)
int32_t sys_99(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f0a0 — FlushCache (syscall 100)
int32_t sys_flush_cache(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f0b0 — unnamed (syscall 102)
int32_t sys_102(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f0c0 — unnamed (syscall -103)
int32_t sys_i103(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f0d0 — unnamed (syscall -104)
int32_t sys_i104(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f0e0 — unnamed (syscall -106)
int32_t sys_i106(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f0f0 — unnamed (syscall 107)
int32_t sys_107(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f100 — unnamed (syscall 108)
int32_t sys_108(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f110 — unnamed (syscall 109)
int32_t sys_109(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f120 — unnamed (syscall 110)
int32_t sys_110(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f130 — unnamed (syscall 111)
int32_t sys_111(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f140 — GsGetIMR (syscall 112)
int32_t sys_gs_getimr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f150 — iGsGetIMR (syscall -112)
int32_t sys_i_gs_getimr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f160 — GsPutIMR (syscall 113)
int32_t sys_gs_putimr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f170 — iGsPutIMR (syscall -113)
int32_t sys_i_gs_putimr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f180 — SetPgifHandler (syscall 114)
int32_t sys_set_pgif_handler(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f190 — SetVSyncFlag (syscall 115)
int32_t sys_setv_sync_flag(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f1a0 — SetSyscall (syscall 116)
int32_t sys_set_syscall(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f1b0 — _print (syscall 117)
int32_t sys_print(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f1c0 — SifDmaStat (syscall 118)
int32_t sys_sif_dma_stat(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f1d0 — iSifDmaStat (syscall -118)
int32_t sys_i_sif_dma_stat(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f1e0 — SifSetDma (syscall 119)
int32_t sys_sif_set_dma(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f1f0 — iSifSetDma (syscall -119)
int32_t sys_i_sif_set_dma(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f200 — SifSetDChain (syscall 120)
int32_t sys_sif_setd_chain(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f210 — iSifSetDChain (syscall -120)
int32_t sys_i_sif_setd_chain(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f220 — SifSetReg (syscall 121)
int32_t sys_sif_set_reg(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f230 — SifGetReg (syscall 122)
int32_t sys_sif_get_reg(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f240 — ExecOSD (syscall 123)
int32_t sys_execosd(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f250 — Deci2Call (syscall 124)
int32_t sys_deci2_call(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f260 — PSMode (syscall 125)
int32_t sys_ps_mode(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f270 — MachineType (syscall 126)
int32_t sys_machine_type(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f280 — GetMemorySize (syscall 127)
int32_t sys_get_memory_size(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0011f290 — unnamed (syscall 130)
int32_t sys_130(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x00124420 — unnamed (syscall 90)
int32_t sys_90(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x00124468 — unnamed (syscall 91)
int32_t sys_91_124468(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x00124478 — SetSyscall (syscall 116)
int32_t sys_set_syscall_124478(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x00124550 — unnamed (syscall 86)
int32_t sys_86_124550(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x00124a68 — unnamed (syscall 131)
int32_t sys_131(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x00124b80 — SetSyscall (syscall 116)
int32_t sys_set_syscall_124b80(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x00124be8 — SetSyscall (syscall 116)
int32_t sys_set_syscall_124be8(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x00124bf8 — unnamed (syscall 90)
int32_t sys_90_124bf8(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x00124c40 — unnamed (syscall 91)
int32_t sys_91_124c40(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x00124d68 — unnamed (syscall 90)
int32_t sys_90_124d68(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x00124da8 — SetSyscall (syscall 116)
int32_t sys_set_syscall_124da8(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x00124f50 — SetSyscall (syscall 116)
int32_t sys_set_syscall_124f50(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x00124f60 — unnamed (syscall 90)
int32_t sys_90_124f60(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x00124fa8 — unnamed (syscall 91)
int32_t sys_91_124fa8(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);
// orig: 0x0012c128 — unnamed (syscall 128)
int32_t sys_128(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0);

// orig: (helper) the wrappers above, (address, syscall): the oracle runs the same host calls for the original's
struct KernelWrapper {
    uint32_t addr;
    int32_t syscall;
};
const KernelWrapper* libkernel_wrappers(size_t* count);

}  // namespace rac3

#endif
