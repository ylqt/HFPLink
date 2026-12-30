#pragma once
/* Default: direct-boot CDC + MSC + CMSIS-DAP image. 工程里 ENABLE_BOOTLOADER 默认 0：
 * 整个 64 KiB Flash 都归应用，不编译恢复 Boot、内部 Flash 升级驱动和 EP5。
 * 改 1 需要同时换链接脚本（Ld/Link.ld 分区）并重新打包，不能只改这个宏。 */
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

/* 目标芯片：CH32L103C8T6，LQFP-48，64 KiB Flash / 20 KiB RAM。
 * 外设、时钟、USBFS DMA 与 USB PD 都和 L103K8U6 相同，只有封装与脚位不同，
 * 因此把 MCU_L103C8T6 归一化成既有的 MCU_L103 代码路径（那些分支描述的是
 * L103 系列的外设差异，不是封装差异）；板级差异全部在 User/pinmap.h。
 * 保留 MCU_L103C8T6 宏，供需要区分封装的代码判断。 */
#if defined(MCU_L103C8T6) && !defined(MCU_L103)
#define MCU_L103 1
#endif
#if !defined(MCU_L103C8T6) && !defined(MCU_L103)
#error This project targets CH32L103C8T6: define MCU_L103C8T6 (or MCU_L103)
#endif
