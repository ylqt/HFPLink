#pragma once
/* HFPLink 逻辑 GPIO 映射。实测 CH32L103K8U6（QFN-32），工程沿用 C8T6 模板。
 *   USB D-/D+  PA11/PA12     —— L103 USBFS PHY 固定引脚
 *   USART2     PA2/PA3       —— 桥接到 U1 的 RX/TX
 *   SPI1       PA4..PA7      —— W25Q128 CS/SCK/MISO/MOSI
 * 本文件只给端口与位掩码，不含物理脚号。换封装时须按对应数据手册及板卡连线核对。 */

#include "ch32l103.h"

/* ---- 状态 LED：低电平点亮 ---------------------------------------------- */
#define PINMAP_LED_PORT       GPIOB
#define PINMAP_LED            GPIO_Pin_0
#define PINMAP_LED_SHIFT      0

/* ---- U1 目标（被烧录芯片）复位，推挽输出，低复位 / 高释放 -------------- */
#define PINMAP_U1_RST_PORT    GPIOA
#define PINMAP_U1_RST         GPIO_Pin_0
#define PINMAP_U1_RST_SHIFT   0

/* ---- U1 复位按钮：低有效，内部上拉 ------------------------------------ */
#define PINMAP_U1_BTN_PORT    GPIOA
#define PINMAP_U1_BTN         GPIO_Pin_1
#define PINMAP_U1_BTN_SHIFT   1

/* ---- W25Q128 / U1 SPI 切换：高选 CH32 的 SPI1，低选 U1 ----------------- */
#define PINMAP_FLASH_SEL_PORT GPIOB
#define PINMAP_FLASH_SEL      GPIO_Pin_1
#define PINMAP_FLASH_SEL_SHIFT 1

/* ---- SPI1（NOR Flash）：CS/SCK/MISO/MOSI ------------------------------ */
#define PINMAP_SPI_CS_PORT    GPIOA
#define PINMAP_SPI_CS         GPIO_Pin_4
#define PINMAP_SPI_SCK_PORT   GPIOA
#define PINMAP_SPI_SCK        GPIO_Pin_5
#define PINMAP_SPI_MISO_PORT  GPIOA
#define PINMAP_SPI_MISO       GPIO_Pin_6
#define PINMAP_SPI_MOSI_PORT  GPIOA
#define PINMAP_SPI_MOSI       GPIO_Pin_7

/* ---- USART2（CDC 桥）：TX/RX ------------------------------------------ */
#define PINMAP_UART_TX_PORT   GPIOA
#define PINMAP_UART_TX        GPIO_Pin_2
#define PINMAP_UART_RX_PORT   GPIOA
#define PINMAP_UART_RX        GPIO_Pin_3

/* ---- GPIO bit-bang JTAG（H2 调试排针）--------------------------------- */
/* CMSIS-DAP 位序：bit0 TCK、bit1 TMS、bit2 TDI、bit3 TDO */
#define PINMAP_JTAG_TCK_PORT  GPIOA
#define PINMAP_JTAG_TCK       GPIO_Pin_10
#define PINMAP_JTAG_TCK_SHIFT 10
#define PINMAP_JTAG_TMS_PORT  GPIOA
#define PINMAP_JTAG_TMS       GPIO_Pin_9
#define PINMAP_JTAG_TMS_SHIFT 9
#define PINMAP_JTAG_TDI_PORT  GPIOA
#define PINMAP_JTAG_TDI       GPIO_Pin_8
#define PINMAP_JTAG_TDI_SHIFT 8
#define PINMAP_JTAG_TDO_PORT  GPIOB
#define PINMAP_JTAG_TDO       GPIO_Pin_15
#define PINMAP_JTAG_TDO_SHIFT 15

/* ---- CC1/CC2：本版不做 USB PD，保留在 pinmap 里只作记录 --------------
 * 固件不再配置这两个脚（复位后即浮空输入），也不使能 USBPD 外设；
 * 板上如果还留着 Rd 电阻，相当于纯 UFP 受电。 */
#define PINMAP_CC_PORT        GPIOB
#define PINMAP_CC             (GPIO_Pin_6 | GPIO_Pin_7)

/* ---- CH32 自身 SDI 调试口，保持复位默认功能，不重新配置 -------------- */
#define PINMAP_SDI_SWIO_PORT  GPIOA
#define PINMAP_SDI_SWIO       GPIO_Pin_13
#define PINMAP_SDI_SWCLK_PORT GPIOA
#define PINMAP_SDI_SWCLK      GPIO_Pin_14

/* 位掩码与移位必须自洽：改动移位时编译期就会报错。 */
_Static_assert(PINMAP_LED == (1u << PINMAP_LED_SHIFT), "LED shift");
_Static_assert(PINMAP_U1_RST == (1u << PINMAP_U1_RST_SHIFT), "U1 reset shift");
_Static_assert(PINMAP_U1_BTN == (1u << PINMAP_U1_BTN_SHIFT), "U1 button shift");
_Static_assert(PINMAP_FLASH_SEL == (1u << PINMAP_FLASH_SEL_SHIFT), "mux shift");
_Static_assert(PINMAP_JTAG_TCK == (1u << PINMAP_JTAG_TCK_SHIFT), "TCK shift");
_Static_assert(PINMAP_JTAG_TMS == (1u << PINMAP_JTAG_TMS_SHIFT), "TMS shift");
_Static_assert(PINMAP_JTAG_TDI == (1u << PINMAP_JTAG_TDI_SHIFT), "TDI shift");
_Static_assert(PINMAP_JTAG_TDO == (1u << PINMAP_JTAG_TDO_SHIFT), "TDO shift");
