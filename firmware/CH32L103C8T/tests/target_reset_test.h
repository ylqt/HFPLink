#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef struct { uint32_t BCR,BSHR,INDR; } GPIO_TypeDef;
typedef struct { uint32_t CNT,SR; } target_reset_timer_t;
extern GPIO_TypeDef test_rst,test_sel,test_cs,test_btn;
extern target_reset_timer_t test_timer;
#define SysTick (&test_timer)
#define PINMAP_U1_RST_PORT (&test_rst)
#define PINMAP_FLASH_SEL_PORT (&test_sel)
#define PINMAP_SPI_CS_PORT (&test_cs)
#define PINMAP_U1_BTN_PORT (&test_btn)
#define PINMAP_U1_RST 1u
#define PINMAP_FLASH_SEL 2u
#define PINMAP_SPI_CS 4u
#define PINMAP_U1_BTN 8u
#define GPIO_Speed_50MHz 0
#define GPIO_Mode_Out_PP 0
#define TARGET_IDLE 0
#define TARGET_WRITING 1
#define TARGET_VERIFY 2
#define TARGET_OK 3
#define TARGET_ERROR 4
typedef enum { U1_RESET_OK,U1_RESET_INVALID,U1_RESET_BUSY } u1_reset_status_t;
typedef struct { uint16_t GPIO_Pin; int GPIO_Speed,GPIO_Mode; } GPIO_InitTypeDef;
#define GPIO_Init(port,cfg) ((void)(port),(void)(cfg))
uint32_t board_millis(void);
void board_delay(uint32_t ms);
bool target_button(void);
bool disk_busy(void);
int disk_state(void);
void target_reset_init(void);
void target_reset_button_isr(void);
void target_acquire(void);
void target_release_idle(void);
void target_reset_task(bool usb_mounted);
uint16_t target_reset_vendor_command(const uint8_t *p,uint16_t n,uint8_t *r);
uint32_t __get_MSTATUS(void);
void __disable_irq(void);
void __enable_irq(void);
