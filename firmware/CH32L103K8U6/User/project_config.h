#pragma once
/* MRS3 和构建脚本均指定 ENABLE_BOOTLOADER=1，使用 Ld/app.ld 分区。
 * 未指定时按不含 Recovery 和 EP5 的直启应用编译。 */
#ifndef ENABLE_BOOTLOADER
#define ENABLE_BOOTLOADER 0
#endif
#if ENABLE_BOOTLOADER != 0 && ENABLE_BOOTLOADER != 1
#error ENABLE_BOOTLOADER must be 0 or 1
#endif
#if defined(BOOTLOADER) && !ENABLE_BOOTLOADER
#error Recovery requires ENABLE_BOOTLOADER=1
#endif

/* Internal build only: expose physical SPI NOR diagnostics on App EP5. */
#ifndef ENABLE_EP5_NOR_DIAG
#define ENABLE_EP5_NOR_DIAG 0
#endif
#if ENABLE_EP5_NOR_DIAG && (!ENABLE_BOOTLOADER || defined(BOOTLOADER))
#error NOR diagnostics require the composite application with EP5
#endif

/* MSC write inactivity before checking whether the current image is complete. */
#ifndef DROP_QUIET_MS
#define DROP_QUIET_MS 200u
#endif
_Static_assert(DROP_QUIET_MS>0u,"drop quiet interval must be nonzero");

/* CH32L103K8U6（QFN-32），板级引脚见 pinmap.h。 */
#ifndef MCU_L103K8U6
#error HFPLink requires MCU_L103K8U6
#endif
