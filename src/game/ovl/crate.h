#pragma once
#include <game/lib/orig_regs.h>

namespace rac3 {
inline constexpr char kCrateName[] = "crate_update";
inline constexpr uint32_t kCrateUpdate = 0x33a5c0;
void crate_update(OrigRegs& regs);
inline constexpr HookFn kCrateHook = &port_hook<crate_update, 1, 0x03e0f00a>;
void crate_install();
} // namespace rac3
