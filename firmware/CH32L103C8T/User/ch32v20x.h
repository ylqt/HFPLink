/* Project-local adapter for TinyUSB's V20x USBFS register layout.
 * Selected ONLY by the L103 build. No V203 SDK registers are used. */
#pragma once
#include "ch32l103.h"
#include <stddef.h>
#define USBOTG_FS USBFSD
#define USBHD_IRQn USBFS_IRQn
_Static_assert(offsetof(USBFSD_TypeDef, UEP0_DMA)==0x10, "USBFS DMA layout");
_Static_assert(offsetof(USBFSD_TypeDef, UEP4_DMA)==0x20, "EP4 owns its DMA");
_Static_assert(offsetof(USBFSD_TypeDef, UEP0_TX_CTRL)==0x32, "USBFS split TX");
_Static_assert(offsetof(USBFSD_TypeDef, UEP0_RX_CTRL)==0x33, "USBFS split RX");
#define RCC_APB2PeriphClockCmd RCC_PB2PeriphClockCmd
#define RCC_APB1PeriphClockCmd RCC_PB1PeriphClockCmd
#define RCC_APB2Periph_AFIO RCC_PB2Periph_AFIO
#define RCC_APB2Periph_GPIOA RCC_PB2Periph_GPIOA
#define RCC_APB2Periph_GPIOB RCC_PB2Periph_GPIOB
#define RCC_APB2Periph_SPI1 RCC_PB2Periph_SPI1
#define RCC_APB1Periph_USART2 RCC_PB1Periph_USART2
