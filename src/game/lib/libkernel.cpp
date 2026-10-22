// The kernel calls' wrappers (src/game/lib/libkernel.h): each one the syscall it makes.
#include <game/lib/libkernel.h>

#include <runtime/kernel/ee_kernel.h>

namespace rac3 {

int32_t sys_0(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(0, a0, a1, a2, a3, t0); }
int32_t sys_resetee(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(1, a0, a1, a2, a3, t0); }
int32_t sys_set_gs_crt(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(2, a0, a1, a2, a3, t0); }
int32_t sys_3(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(3, a0, a1, a2, a3, t0); }
int32_t sys_exit(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(4, a0, a1, a2, a3, t0); }
int32_t sys_5(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(5, a0, a1, a2, a3, t0); }
int32_t sys_load_execps2(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(6, a0, a1, a2, a3, t0); }
int32_t sys_execps2(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(7, a0, a1, a2, a3, t0); }
int32_t sys_8(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(8, a0, a1, a2, a3, t0); }
int32_t sys_9(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(9, a0, a1, a2, a3, t0); }
int32_t sys_10(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(10, a0, a1, a2, a3, t0); }
int32_t sys_11(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(11, a0, a1, a2, a3, t0); }
int32_t sys_12(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(12, a0, a1, a2, a3, t0); }
int32_t sys_13(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(13, a0, a1, a2, a3, t0); }
int32_t sys_14(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(14, a0, a1, a2, a3, t0); }
int32_t sys_15(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(15, a0, a1, a2, a3, t0); }
int32_t sys_add_intc_handler(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(16, a0, a1, a2, a3, t0); }
int32_t sys_add_intc_handler_11eb10(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(16, a0, a1, a2, a3, t0); }
int32_t sys_remove_intc_handler(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(17, a0, a1, a2, a3, t0); }
int32_t sys_add_dmac_handler(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(18, a0, a1, a2, a3, t0); }
int32_t sys_add_dmac_handler_11eb40(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(18, a0, a1, a2, a3, t0); }
int32_t sys_remove_dmac_handler(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(19, a0, a1, a2, a3, t0); }
int32_t sys_enable_intc(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(20, a0, a1, a2, a3, t0); }
int32_t sys_disable_intc(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(21, a0, a1, a2, a3, t0); }
int32_t sys_enable_dmac(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(22, a0, a1, a2, a3, t0); }
int32_t sys_disable_dmac(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(23, a0, a1, a2, a3, t0); }
int32_t sys_252(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(252, a0, a1, a2, a3, t0); }
int32_t sys_253(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(253, a0, a1, a2, a3, t0); }
int32_t sys_i_enable_intc(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-26, a0, a1, a2, a3, t0); }
int32_t sys_i_disable_intc(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-27, a0, a1, a2, a3, t0); }
int32_t sys_i_enable_dmac(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-28, a0, a1, a2, a3, t0); }
int32_t sys_i_disable_dmac(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-29, a0, a1, a2, a3, t0); }
int32_t sys_i254(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-254, a0, a1, a2, a3, t0); }
int32_t sys_i255(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-255, a0, a1, a2, a3, t0); }
int32_t sys_create_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(32, a0, a1, a2, a3, t0); }
int32_t sys_delete_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(33, a0, a1, a2, a3, t0); }
int32_t sys_start_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(34, a0, a1, a2, a3, t0); }
int32_t sys_exit_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(35, a0, a1, a2, a3, t0); }
int32_t sys_exit_delete_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(36, a0, a1, a2, a3, t0); }
int32_t sys_terminate_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(37, a0, a1, a2, a3, t0); }
int32_t sys_i_terminate_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-38, a0, a1, a2, a3, t0); }
int32_t sys_disable_dispatch_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(39, a0, a1, a2, a3, t0); }
int32_t sys_enable_dispatch_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(40, a0, a1, a2, a3, t0); }
int32_t sys_change_thread_priority(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(41, a0, a1, a2, a3, t0); }
int32_t sys_i_change_thread_priority(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-42, a0, a1, a2, a3, t0); }
int32_t sys_rotate_thread_ready_queue(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(43, a0, a1, a2, a3, t0); }
int32_t sys_i_rotate_thread_ready_queue(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-44, a0, a1, a2, a3, t0); }
int32_t sys_release_wait_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(45, a0, a1, a2, a3, t0); }
int32_t sys_i_release_wait_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-46, a0, a1, a2, a3, t0); }
int32_t sys_get_thread_id(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(47, a0, a1, a2, a3, t0); }
int32_t sys_refer_thread_status(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(48, a0, a1, a2, a3, t0); }
int32_t sys_i_refer_thread_status(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-49, a0, a1, a2, a3, t0); }
int32_t sys_sleep_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(50, a0, a1, a2, a3, t0); }
int32_t sys_wakeup_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(51, a0, a1, a2, a3, t0); }
int32_t sys_i_wakeup_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-52, a0, a1, a2, a3, t0); }
int32_t sys_cancel_wakeup_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(53, a0, a1, a2, a3, t0); }
int32_t sys_i_cancel_wakeup_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-54, a0, a1, a2, a3, t0); }
int32_t sys_suspend_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(55, a0, a1, a2, a3, t0); }
int32_t sys_i_suspend_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-56, a0, a1, a2, a3, t0); }
int32_t sys_resume_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(57, a0, a1, a2, a3, t0); }
int32_t sys_i_resume_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-58, a0, a1, a2, a3, t0); }
int32_t sys_59(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(59, a0, a1, a2, a3, t0); }
int32_t sys_setup_thread(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(60, a0, a1, a2, a3, t0); }
int32_t sys_setup_heap(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(61, a0, a1, a2, a3, t0); }
int32_t sys_end_of_heap(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(62, a0, a1, a2, a3, t0); }
int32_t sys_63(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(63, a0, a1, a2, a3, t0); }
int32_t sys_create_sema(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(64, a0, a1, a2, a3, t0); }
int32_t sys_delete_sema(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(65, a0, a1, a2, a3, t0); }
int32_t sys_signal_sema(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(66, a0, a1, a2, a3, t0); }
int32_t sys_i_signal_sema(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-67, a0, a1, a2, a3, t0); }
int32_t sys_wait_sema(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(68, a0, a1, a2, a3, t0); }
int32_t sys_poll_sema(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(69, a0, a1, a2, a3, t0); }
int32_t sys_i_poll_sema(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-70, a0, a1, a2, a3, t0); }
int32_t sys_refer_sema_status(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(71, a0, a1, a2, a3, t0); }
int32_t sys_i_refer_sema_status(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-72, a0, a1, a2, a3, t0); }
int32_t sys_73(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(73, a0, a1, a2, a3, t0); }
int32_t sys_set_osd_config_param(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(74, a0, a1, a2, a3, t0); }
int32_t sys_get_osd_config_param(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(75, a0, a1, a2, a3, t0); }
int32_t sys_get_gsh_param(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(76, a0, a1, a2, a3, t0); }
int32_t sys_get_gsv_param(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(77, a0, a1, a2, a3, t0); }
int32_t sys_set_gsh_param(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(78, a0, a1, a2, a3, t0); }
int32_t sys_set_gsv_param(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(79, a0, a1, a2, a3, t0); }
int32_t sys_80(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(80, a0, a1, a2, a3, t0); }
int32_t sys_81(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(81, a0, a1, a2, a3, t0); }
int32_t sys_82(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(82, a0, a1, a2, a3, t0); }
int32_t sys_i83(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-83, a0, a1, a2, a3, t0); }
int32_t sys_84(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(84, a0, a1, a2, a3, t0); }
int32_t sys_i85(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-85, a0, a1, a2, a3, t0); }
int32_t sys_86(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(86, a0, a1, a2, a3, t0); }
int32_t sys_87(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(87, a0, a1, a2, a3, t0); }
int32_t sys_i88(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-88, a0, a1, a2, a3, t0); }
int32_t sys_89(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(89, a0, a1, a2, a3, t0); }
int32_t sys_i90(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-90, a0, a1, a2, a3, t0); }
int32_t sys_91(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(91, a0, a1, a2, a3, t0); }
int32_t sys_92(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(92, a0, a1, a2, a3, t0); }
int32_t sys_i92(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-92, a0, a1, a2, a3, t0); }
int32_t sys_93(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(93, a0, a1, a2, a3, t0); }
int32_t sys_i93(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-93, a0, a1, a2, a3, t0); }
int32_t sys_94(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(94, a0, a1, a2, a3, t0); }
int32_t sys_i94(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-94, a0, a1, a2, a3, t0); }
int32_t sys_95(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(95, a0, a1, a2, a3, t0); }
int32_t sys_i95(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-95, a0, a1, a2, a3, t0); }
int32_t sys_96(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(96, a0, a1, a2, a3, t0); }
int32_t sys_97(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(97, a0, a1, a2, a3, t0); }
int32_t sys_98(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(98, a0, a1, a2, a3, t0); }
int32_t sys_99(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(99, a0, a1, a2, a3, t0); }
int32_t sys_flush_cache(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(100, a0, a1, a2, a3, t0); }
int32_t sys_102(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(102, a0, a1, a2, a3, t0); }
int32_t sys_i103(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-103, a0, a1, a2, a3, t0); }
int32_t sys_i104(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-104, a0, a1, a2, a3, t0); }
int32_t sys_i106(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-106, a0, a1, a2, a3, t0); }
int32_t sys_107(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(107, a0, a1, a2, a3, t0); }
int32_t sys_108(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(108, a0, a1, a2, a3, t0); }
int32_t sys_109(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(109, a0, a1, a2, a3, t0); }
int32_t sys_110(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(110, a0, a1, a2, a3, t0); }
int32_t sys_111(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(111, a0, a1, a2, a3, t0); }
int32_t sys_gs_getimr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(112, a0, a1, a2, a3, t0); }
int32_t sys_i_gs_getimr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-112, a0, a1, a2, a3, t0); }
int32_t sys_gs_putimr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(113, a0, a1, a2, a3, t0); }
int32_t sys_i_gs_putimr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-113, a0, a1, a2, a3, t0); }
int32_t sys_set_pgif_handler(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(114, a0, a1, a2, a3, t0); }
int32_t sys_setv_sync_flag(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(115, a0, a1, a2, a3, t0); }
int32_t sys_set_syscall(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(116, a0, a1, a2, a3, t0); }
int32_t sys_print(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(117, a0, a1, a2, a3, t0); }
int32_t sys_sif_dma_stat(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(118, a0, a1, a2, a3, t0); }
int32_t sys_i_sif_dma_stat(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-118, a0, a1, a2, a3, t0); }
int32_t sys_sif_set_dma(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(119, a0, a1, a2, a3, t0); }
int32_t sys_i_sif_set_dma(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-119, a0, a1, a2, a3, t0); }
int32_t sys_sif_setd_chain(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(120, a0, a1, a2, a3, t0); }
int32_t sys_i_sif_setd_chain(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(-120, a0, a1, a2, a3, t0); }
int32_t sys_sif_set_reg(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(121, a0, a1, a2, a3, t0); }
int32_t sys_sif_get_reg(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(122, a0, a1, a2, a3, t0); }
int32_t sys_execosd(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(123, a0, a1, a2, a3, t0); }
int32_t sys_deci2_call(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(124, a0, a1, a2, a3, t0); }
int32_t sys_ps_mode(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(125, a0, a1, a2, a3, t0); }
int32_t sys_machine_type(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(126, a0, a1, a2, a3, t0); }
int32_t sys_get_memory_size(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(127, a0, a1, a2, a3, t0); }
int32_t sys_130(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(130, a0, a1, a2, a3, t0); }
int32_t sys_90(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(90, a0, a1, a2, a3, t0); }
int32_t sys_91_124468(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(91, a0, a1, a2, a3, t0); }
int32_t sys_set_syscall_124478(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(116, a0, a1, a2, a3, t0); }
int32_t sys_86_124550(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(86, a0, a1, a2, a3, t0); }
int32_t sys_131(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(131, a0, a1, a2, a3, t0); }
int32_t sys_set_syscall_124b80(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(116, a0, a1, a2, a3, t0); }
int32_t sys_set_syscall_124be8(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(116, a0, a1, a2, a3, t0); }
int32_t sys_90_124bf8(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(90, a0, a1, a2, a3, t0); }
int32_t sys_91_124c40(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(91, a0, a1, a2, a3, t0); }
int32_t sys_90_124d68(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(90, a0, a1, a2, a3, t0); }
int32_t sys_set_syscall_124da8(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(116, a0, a1, a2, a3, t0); }
int32_t sys_set_syscall_124f50(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(116, a0, a1, a2, a3, t0); }
int32_t sys_90_124f60(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(90, a0, a1, a2, a3, t0); }
int32_t sys_91_124fa8(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(91, a0, a1, a2, a3, t0); }
int32_t sys_128(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0) { return kernel_syscall(128, a0, a1, a2, a3, t0); }

const KernelWrapper* libkernel_wrappers(size_t* count) {
    static const KernelWrapper table[] = {
        {0x0011ea00u, 0},
        {0x0011ea10u, 1},
        {0x0011ea20u, 2},
        {0x0011ea30u, 3},
        {0x0011ea40u, 4},
        {0x0011ea50u, 5},
        {0x0011ea60u, 6},
        {0x0011ea70u, 7},
        {0x0011ea80u, 8},
        {0x0011ea90u, 9},
        {0x0011eaa0u, 10},
        {0x0011eab0u, 11},
        {0x0011eac0u, 12},
        {0x0011ead0u, 13},
        {0x0011eae0u, 14},
        {0x0011eaf0u, 15},
        {0x0011eb00u, 16},
        {0x0011eb10u, 16},
        {0x0011eb20u, 17},
        {0x0011eb30u, 18},
        {0x0011eb40u, 18},
        {0x0011eb50u, 19},
        {0x0011eb60u, 20},
        {0x0011eb70u, 21},
        {0x0011eb80u, 22},
        {0x0011eb90u, 23},
        {0x0011eba0u, 252},
        {0x0011ebb0u, 253},
        {0x0011ebc0u, -26},
        {0x0011ebd0u, -27},
        {0x0011ebe0u, -28},
        {0x0011ebf0u, -29},
        {0x0011ec00u, -254},
        {0x0011ec10u, -255},
        {0x0011ec20u, 32},
        {0x0011ec30u, 33},
        {0x0011ec40u, 34},
        {0x0011ec50u, 35},
        {0x0011ec60u, 36},
        {0x0011ec70u, 37},
        {0x0011ec80u, -38},
        {0x0011ec90u, 39},
        {0x0011eca0u, 40},
        {0x0011ecb0u, 41},
        {0x0011ecc0u, -42},
        {0x0011ecd0u, 43},
        {0x0011ece0u, -44},
        {0x0011ecf0u, 45},
        {0x0011ed00u, -46},
        {0x0011ed10u, 47},
        {0x0011ed20u, 48},
        {0x0011ed30u, -49},
        {0x0011ed40u, 50},
        {0x0011ed50u, 51},
        {0x0011ed60u, -52},
        {0x0011ed70u, 53},
        {0x0011ed80u, -54},
        {0x0011ed90u, 55},
        {0x0011eda0u, -56},
        {0x0011edb0u, 57},
        {0x0011edc0u, -58},
        {0x0011edd0u, 59},
        {0x0011ede0u, 60},
        {0x0011edf0u, 61},
        {0x0011ee00u, 62},
        {0x0011ee10u, 63},
        {0x0011ee20u, 64},
        {0x0011ee30u, 65},
        {0x0011ee40u, 66},
        {0x0011ee50u, -67},
        {0x0011ee60u, 68},
        {0x0011ee70u, 69},
        {0x0011ee80u, -70},
        {0x0011ee90u, 71},
        {0x0011eea0u, -72},
        {0x0011eeb0u, 73},
        {0x0011eec0u, 74},
        {0x0011eed0u, 75},
        {0x0011eee0u, 76},
        {0x0011eef0u, 77},
        {0x0011ef00u, 78},
        {0x0011ef10u, 79},
        {0x0011ef20u, 80},
        {0x0011ef30u, 81},
        {0x0011ef40u, 82},
        {0x0011ef50u, -83},
        {0x0011ef60u, 84},
        {0x0011ef70u, -85},
        {0x0011ef80u, 86},
        {0x0011ef90u, 87},
        {0x0011efa0u, -88},
        {0x0011efb0u, 89},
        {0x0011efc0u, -90},
        {0x0011efd0u, 91},
        {0x0011efe0u, 92},
        {0x0011eff0u, -92},
        {0x0011f000u, 93},
        {0x0011f010u, -93},
        {0x0011f020u, 94},
        {0x0011f030u, -94},
        {0x0011f040u, 95},
        {0x0011f050u, -95},
        {0x0011f060u, 96},
        {0x0011f070u, 97},
        {0x0011f080u, 98},
        {0x0011f090u, 99},
        {0x0011f0a0u, 100},
        {0x0011f0b0u, 102},
        {0x0011f0c0u, -103},
        {0x0011f0d0u, -104},
        {0x0011f0e0u, -106},
        {0x0011f0f0u, 107},
        {0x0011f100u, 108},
        {0x0011f110u, 109},
        {0x0011f120u, 110},
        {0x0011f130u, 111},
        {0x0011f140u, 112},
        {0x0011f150u, -112},
        {0x0011f160u, 113},
        {0x0011f170u, -113},
        {0x0011f180u, 114},
        {0x0011f190u, 115},
        {0x0011f1a0u, 116},
        {0x0011f1b0u, 117},
        {0x0011f1c0u, 118},
        {0x0011f1d0u, -118},
        {0x0011f1e0u, 119},
        {0x0011f1f0u, -119},
        {0x0011f200u, 120},
        {0x0011f210u, -120},
        {0x0011f220u, 121},
        {0x0011f230u, 122},
        {0x0011f240u, 123},
        {0x0011f250u, 124},
        {0x0011f260u, 125},
        {0x0011f270u, 126},
        {0x0011f280u, 127},
        {0x0011f290u, 130},
        {0x00124420u, 90},
        {0x00124468u, 91},
        {0x00124478u, 116},
        {0x00124550u, 86},
        {0x00124a68u, 131},
        {0x00124b80u, 116},
        {0x00124be8u, 116},
        {0x00124bf8u, 90},
        {0x00124c40u, 91},
        {0x00124d68u, 90},
        {0x00124da8u, 116},
        {0x00124f50u, 116},
        {0x00124f60u, 90},
        {0x00124fa8u, 91},
        {0x0012c128u, 128},
    };
    *count = sizeof table / sizeof table[0];
    return table;
}

}  // namespace rac3
