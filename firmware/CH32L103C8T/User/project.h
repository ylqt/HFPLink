#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "project_config.h"
/* 代码/向量窗口是 0 基址（WCH 模板 Link.ld 就是 ORIGIN=0）；
 * 0x08000000 只是 Flash 在“编程地址空间”里的别名，SDK 的 FLASH_ValidAddr 用的就是它。 */
#if ENABLE_BOOTLOADER
#define APP_BASE 0x00002000u
#else
#define APP_BASE 0x00000000u
#endif
#if defined(MCU_F8) || defined(MCU_L103)
#define FLASH_BYTES 65536u
#define RAM_BYTES 20480u
#else
#define FLASH_BYTES 32768u
#define RAM_BYTES 10240u
#endif
#define APP_BYTES (FLASH_BYTES-(ENABLE_BOOTLOADER?8192u:0u))
#ifdef MCU_L103
#define APP_IMAGE_BYTES (APP_BYTES-(ENABLE_BOOTLOADER?256u:0u))
#define FLASH_ERASE_BYTES 2048u
#define APP_VECTOR_COUNT 69u
#else
#define APP_IMAGE_BYTES (APP_BYTES-(ENABLE_BOOTLOADER?16u:0u))
#define FLASH_ERASE_BYTES 4096u
#define APP_VECTOR_COUNT 63u
#endif
#if ENABLE_BOOTLOADER
#define MANIFEST_ADDR (0x00000000u+FLASH_BYTES-16u)
#define IMAGE_MAGIC 0x3148434eu
#define BOOT_COOKIE 0xB007203Fu
#define BOOT_CLOCK_COOKIE 0x5A5A96B5u  /* Boot 已配好 HSI→PLL 96 MHz，App 不要再切时钟 */
#endif
#define NOR_BYTES (16u*1024u*1024u)
#define TARGET_MAX_BYTES (NOR_BYTES-512u*1024u)
#define META_BASE 0x00F80000u
#define STATE_ADDR 0x00FC0000u
#define SOURCE_MAP 0x00FD0000u
#define INVERSE_MAP 0x00FE0000u
#define RECEIVED_BASE 0x00FF0000u
#define DISK_CLUSTERS (TARGET_MAX_BYTES/512u)
#define FAT_SECTORS (((DISK_CLUSTERS+2u)*2u+511u)/512u)
#define DISK_BLOCKS (NOR_BYTES/512u)
/* The virtual reserved gap has no NOR backing. Store only the BPB, FATs and
 * root directory at META_BASE; keep all file clusters below META_BASE. */
#define DISK_RESERVED_SECTORS (DISK_BLOCKS-DISK_CLUSTERS-2u*FAT_SECTORS-4u)
#define ROOT_LBA (DISK_RESERVED_SECTORS+2u*FAT_SECTORS)
#define DATA_LBA (ROOT_LBA+4u)
#define META_BLOCKS (1u+2u*FAT_SECTORS+4u)
#define MAP_ERASE_BLOCKS ((DISK_CLUSTERS*2u+4095u)/4096u)
_Static_assert(DATA_LBA+DISK_CLUSTERS==DISK_BLOCKS,"disk geometry");
_Static_assert(DISK_BLOCKS<=65535u && DISK_CLUSTERS>=4085u && DISK_CLUSTERS<65525u,"FAT16 geometry");
_Static_assert(TARGET_MAX_BYTES<=META_BASE,"file data overlaps metadata");
_Static_assert(META_BASE+META_BLOCKS*512u<=STATE_ADDR,"FAT overlaps state");
_Static_assert(STATE_ADDR+4096u<=SOURCE_MAP,"state overlaps source map");
_Static_assert(SOURCE_MAP+MAP_ERASE_BLOCKS*4096u<=INVERSE_MAP,"source map overlaps inverse map");
_Static_assert(INVERSE_MAP+MAP_ERASE_BLOCKS*4096u<=RECEIVED_BASE,"inverse map overlaps bitmap");
_Static_assert(RECEIVED_BASE+((DISK_CLUSTERS+7u)/8u+4095u)/4096u*4096u<=NOR_BYTES,"bitmap exceeds NOR");
typedef struct { uint32_t magic,length,crc,entry; } image_manifest_t;
typedef enum { TARGET_IDLE, TARGET_WRITING, TARGET_VERIFY, TARGET_OK, TARGET_ERROR } target_state_t;
uint32_t crc32_update(uint32_t crc, const void *data, size_t n);
void board_init(void);
uint32_t board_millis(void);
void board_delay(uint32_t ms);
bool target_button(void);
#ifndef BOOTLOADER
typedef enum { U1_RESET_OK, U1_RESET_INVALID, U1_RESET_BUSY } u1_reset_status_t;
void target_reset_init(void);
void target_reset_button_isr(void);
void target_acquire(void);
void target_release(void);
void target_release_idle(void);
void target_reset_task(bool usb_mounted);
u1_reset_status_t target_reset_request(void);
uint16_t target_reset_vendor_command(const uint8_t *p,uint16_t n,uint8_t *r);
#endif
#if ENABLE_EP5_NOR_DIAG
bool target_reset_pin_high(void);
#endif
void uart_config(uint32_t baud, uint8_t stop, uint8_t parity, uint8_t bits);
void uart_task(void);
void jtag_init(void);
uint8_t jtag_cycle(bool tms, bool tdi);
void jtag_clock(uint32_t hz);
uint16_t dap_command(const uint8_t *in, uint16_t n, uint8_t *out);
void nor_read(uint32_t a, void *p, uint32_t n);
bool nor_matches(uint32_t a,const void *p,uint32_t n);
#define NOR_MAX_RETRIES 10u
/* Single attempts for callers that already manage a retry budget. */
bool nor_erase_once(uint32_t a);
bool nor_program_page_once(uint32_t a,const void *p,uint32_t n);
bool nor_write(uint32_t a, const void *p, uint32_t n);
bool nor_erase(uint32_t a);
bool nor_erase_range(uint32_t a, uint32_t len);
bool nor_probe(void);
uint32_t nor_bytes(void);
uint32_t nor_id(void);
bool nor_phys_read(uint32_t address,uint8_t *p,uint32_t bytes);
bool nor_phys_erase(uint32_t address);
bool nor_phys_page(uint32_t address,const uint8_t *p);
bool disk_diag_active(void);
bool disk_begin_upgrade(void);
bool disk_upgrade_pending(void);
void disk_diag_close(void);
uint16_t disk_diag_command(const uint8_t *p,uint16_t n,uint8_t *reply);
bool disk_sync(void);
bool disk_take_media_change(void);
bool disk_needs_boot_read(void);
#if ENABLE_EP5_NOR_DIAG
uint32_t disk_startup_drop_marker(void);
void disk_verify_status(uint8_t *reply);
uint8_t *nor_diag_buffer(void);
uint16_t disk_scan_poll(uint8_t *reply);
void diag_task_tick(void);
void diag_scan_task(void);
#endif
bool nor_replace(uint32_t a, const void *p, uint32_t n);
void disk_init(void);
int disk_read(uint32_t lba, void *p);
int disk_write(uint32_t lba, const void *p);
void disk_task(bool sync);
target_state_t disk_state(void);
uint32_t disk_crc(void);
bool disk_busy(void);
#if ENABLE_BOOTLOADER
bool image_valid(void);
uint16_t update_command(const uint8_t *p, uint16_t n, uint8_t *reply);
void request_boot(void);
void start_application(void) __attribute__((noreturn));
extern volatile uint32_t boot_mailbox;
#endif
extern uint8_t _ebss[], _susrstack[];
uint32_t stack_unused(void);

#if DBG_UART
/* 调试串口（诊断构建）：USART3 默认映射，PB10=TX / PB11=RX，115200 8N1，
 * 只做轮询发送。实现在 board.c。 */
void dbg_init(void);
void dbg_baud(uint32_t pclk);
void dbg_putc(char c);
void dbg_puts(const char *s);
void dbg_u32(uint32_t v);
void dbg_hex(uint32_t v);
#endif
