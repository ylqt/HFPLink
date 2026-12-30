/* HFPLink CH32L103 板级初始化（实测 K8U6，沿用 C8T6 工程模板）。
 * 本版不含 USB PD：USBPD 外设不使能，CC1/CC2 保持复位后的浮空输入。
 * 外设配置（USBFS DMA、SysTick、USART2、JTAG）与中断分发；时钟初始化在
 * User/system_ch32l103.c（WCH 官方），引脚全部走 User/pinmap.h。 */
#include "ch32v20x.h"
#include "project.h"
#include "pinmap.h"
#include "tusb.h"
#include "uart_brr.h"
#ifdef BOOTLOADER
#include "device/dcd.h"
#define USB_IRQ_DISPATCH() dcd_int_handler(0)
#else
#define USB_IRQ_DISPATCH() tud_int_handler(0)
#endif
/* 时钟初始化（HSI 8 MHz × 12 = 96 MHz，USBFS = PLL/2 = 48 MHz）交给 WCH 官方的
 * User/system_ch32l103.c（SYSCLK_FREQ_96MHz_HSI）。本文件不再定义 SystemInit /
 * SystemCoreClock：手写版本导致 USB 无法枚举，官方 SetSysClockTo96_HSI 已被
 * SDK 的 SimulateCDC 例程验证可用。 */
#if ENABLE_BOOTLOADER
volatile uint32_t boot_mailbox __attribute__((section(".mailbox")));
#endif
static volatile uint32_t ticks;
#ifdef BOOTLOADER
void start_application(void){
#if DBG_UART
 dbg_puts("J5 jump\r\n");
#endif
 dcd_int_disable(0);
 dcd_disconnect(0);
 RCC_HBPeriphResetCmd(RCC_HBPeriph_USBFS,ENABLE); /* stop USBFS DMA before reusing SRAM */
 RCC_HBPeriphResetCmd(RCC_HBPeriph_USBFS,DISABLE);
 board_delay(20); /* keep D+ disconnected; Boot's SysTick still owns the table */
 __disable_irq();
 SysTick->CTLR=0;
 SysTick->SR=0;
 NVIC_DisableIRQ(SysTick_IRQn);
 NVIC_ClearPendingIRQ(SysTick_IRQn);
 NVIC_ClearPendingIRQ(USBFS_IRQn);
 __asm volatile("fence iorw,iorw\n\tfence.i" ::: "memory");
 ((void (*)(void))APP_BASE)(); /* App installs its vectors before enabling IRQs */
 while(1){}
}
#endif
static void pin(GPIO_TypeDef *g,uint16_t p,GPIOMode_TypeDef mode) {
 GPIO_InitTypeDef i={.GPIO_Pin=p,.GPIO_Speed=GPIO_Speed_50MHz,.GPIO_Mode=mode}; GPIO_Init(g,&i);
}
__attribute__((interrupt("WCH-Interrupt-fast"))) void SysTick_Handler(void){SysTick->SR=0;ticks++;
#ifndef BOOTLOADER
 target_reset_button_isr();
#endif
}
/* L103 的 USBFS 使用 DMA 缓冲（系统 SRAM），不是 V203 的 PMA。 */
__attribute__((interrupt("WCH-Interrupt-fast"))) void USBFS_IRQHandler(void){USB_IRQ_DISPATCH();}
uint32_t board_millis(void){return ticks;}
uint32_t tusb_time_millis_api(void){return ticks;}
void board_delay(uint32_t ms){uint32_t s=ticks;while((uint32_t)(ticks-s)<ms){}}
void board_init(void) {
 __disable_irq();
 RCC_PB2PeriphClockCmd(RCC_PB2Periph_AFIO|RCC_PB2Periph_GPIOA|RCC_PB2Periph_GPIOB,ENABLE);
 PINMAP_LED_PORT->BSHR=PINMAP_LED;pin(PINMAP_LED_PORT,PINMAP_LED,GPIO_Mode_Out_PP); /* LED off */
 PINMAP_U1_RST_PORT->BCR=PINMAP_U1_RST;pin(PINMAP_U1_RST_PORT,PINMAP_U1_RST,GPIO_Mode_Out_PP);
 pin(PINMAP_U1_BTN_PORT,PINMAP_U1_BTN,GPIO_Mode_IPU);
 /* Idle U14 selects U1, U1 remains in reset until application initializes. */
 PINMAP_FLASH_SEL_PORT->BCR=PINMAP_FLASH_SEL;pin(PINMAP_FLASH_SEL_PORT,PINMAP_FLASH_SEL,GPIO_Mode_Out_PP);
 SysTick->CTLR=0;SysTick->SR=0;SysTick->CNT=0;SysTick->CMP=SystemCoreClock/1000-1;
 NVIC_SetPriority(USBFS_IRQn,0xA0);
 NVIC_SetPriority(SysTick_IRQn,0x40);
#ifndef BOOTLOADER
 target_reset_init(); /* PA0 is already low; begin cumulative minimum reset time. */
#endif
 NVIC_EnableIRQ(SysTicK_IRQn);SysTick->CTLR=0xF;
 RCC_USBCLKConfig(RCC_USBCLKSource_PLLCLK_Div2);
 RCC_HBPeriphClockCmd(RCC_HBPeriph_USBFS,ENABLE);
 __enable_irq();
}
#if DBG_UART
/* 调试串口：USART3 默认映射（PB10=TX / PB11=RX），115200 8N1，只做轮询发送。
 *
 * 这两个脚在 pinmap 里未被占用，也不影响 App 的 USART2(PA2/PA3)→U1 桥。
 * USART3 挂在 PB1(APB1)，时钟是 HCLK/2，所以按 SystemCoreClock/2 算 BRR。 */
void dbg_init(void){
 RCC_PB2PeriphClockCmd(RCC_PB2Periph_GPIOB|RCC_PB2Periph_AFIO,ENABLE);
 RCC_PB1PeriphClockCmd(RCC_PB1Periph_USART3,ENABLE);
 pin(GPIOB,GPIO_Pin_10,GPIO_Mode_AF_PP);
 pin(GPIOB,GPIO_Pin_11,GPIO_Mode_IN_FLOATING);
 USART3->CTLR1=0;USART3->CTLR2=USART_StopBits_1;USART3->CTLR3=0;
 USART3->BRR=uart_brr(SystemCoreClock/2,115200);
 USART3->CTLR1=USART_CTLR1_UE|USART_Mode_Tx|USART_Mode_Rx|USART_WordLength_8b|USART_Parity_No;
}
/* 只改波特率：SystemInit 里系统时钟会从 8 MHz 切到 96 MHz，不能重新初始化外设。 */
void dbg_baud(uint32_t pclk){USART3->BRR=uart_brr(pclk,115200);}
void dbg_putc(char c){while(!(USART3->STATR&USART_STATR_TXE)){}USART3->DATAR=(uint8_t)c;}
void dbg_puts(const char *s){while(*s)dbg_putc(*s++);}
void dbg_u32(uint32_t v){char b[11];int i=10;b[i]=0;do{b[--i]=(char)('0'+v%10u);v/=10u;}while(v);dbg_puts(b+i);}
void dbg_hex(uint32_t v){dbg_puts("0x");for(int s=28;s>=0;s-=4){unsigned d=(v>>s)&15u;dbg_putc((char)(d<10?'0'+d:'A'+d-10));}}
#ifdef DBG_STARTUP
/* Only called after the App has set gp/sp, initialized RAM and installed mtvec. */
void dbg_app_entry(void){dbg_init();dbg_puts("\r\nA8 vectors ready\r\n");}
#endif
#endif
bool target_button(void){return !(PINMAP_U1_BTN_PORT->INDR&PINMAP_U1_BTN);}
uint32_t stack_unused(void){extern uint8_t _eusrstack[];uint8_t *p=_susrstack;while(p<_eusrstack&&*p==0xA5)p++;return p-_susrstack;}
#ifndef BOOTLOADER
#if ENABLE_EP5_NOR_DIAG
bool target_reset_pin_high(void){return (PINMAP_U1_RST_PORT->INDR&PINMAP_U1_RST)!=0;}
#endif
/* RX ring keeps the UART responsive during NOR operations. */
#define UART_RING_SIZE 2048u
static volatile uint16_t rx_head,rx_tail;static uint8_t rx_ring[UART_RING_SIZE];
static volatile uint32_t uart_dropped;
#define UART_RX_ERRORS (USART_STATR_PE|USART_STATR_FE|USART_STATR_NE|USART_STATR_ORE)
void uart_config(uint32_t baud,uint8_t stop,uint8_t parity,uint8_t bits){
 static bool configured;
 uint16_t brr=uart_brr(SystemCoreClock/2,baud);
 uint16_t ctl2=stop==2?USART_StopBits_2:USART_StopBits_1;
 uint16_t ctl1=USART_CTLR1_UE|USART_CTLR1_RXNEIE|USART_Mode_Tx|USART_Mode_Rx|
  ((bits==8&&parity)?USART_WordLength_9b:USART_WordLength_8b)|
  (parity==1?USART_Parity_Odd:parity==2?USART_Parity_Even:USART_Parity_No);
 if(!configured){
  RCC_PB1PeriphClockCmd(RCC_PB1Periph_USART2,ENABLE);
  pin(PINMAP_UART_TX_PORT,PINMAP_UART_TX,GPIO_Mode_AF_PP);
  pin(PINMAP_UART_RX_PORT,PINMAP_UART_RX,GPIO_Mode_IN_FLOATING);
  NVIC_SetPriority(USART2_IRQn,0xC0);
 }else if(USART2->BRR==brr&&USART2->CTLR1==ctl1&&USART2->CTLR2==ctl2){
  return; /* Opening CDC with the current format must not interrupt reception. */
 }
 NVIC_DisableIRQ(USART2_IRQn);
 USART2->CTLR1=0;
 if(USART2->STATR&(USART_STATR_RXNE|UART_RX_ERRORS))(void)USART2->DATAR;
 rx_tail=rx_head;
 NVIC_ClearPendingIRQ(USART2_IRQn);
 USART2->CTLR2=ctl2;
 USART2->CTLR3=0; /* No RTS/CTS or DMA. */
 USART2->BRR=brr;
 USART2->CTLR1=ctl1;
 NVIC_EnableIRQ(USART2_IRQn);
 configured=true;
}
uint32_t uart_drop_count(void){return uart_dropped;}
__attribute__((interrupt("WCH-Interrupt-fast"))) void USART2_IRQHandler(void){
 uint16_t sr=USART2->STATR;
 if(!(sr&(USART_STATR_RXNE|UART_RX_ERRORS)))return;
 uint8_t b=USART2->DATAR;
 if(sr&USART_STATR_ORE)uart_dropped++;
 if(!(sr&USART_STATR_RXNE))return;
 if(sr&(USART_STATR_PE|USART_STATR_FE|USART_STATR_NE)){uart_dropped++;return;}
 uint16_t next=(rx_head+1)&(UART_RING_SIZE-1);
 if(next==rx_tail){uart_dropped++;return;}
 rx_ring[rx_head]=b;
 rx_head=next;
}
void uart_task(void){
 while(rx_head!=rx_tail){
  uint16_t head=rx_head,tail=rx_tail;
  uint32_t n=head>tail?(uint32_t)(head-tail):UART_RING_SIZE-tail;
  n=tud_cdc_write(rx_ring+tail,n);if(!n)break;
  rx_tail=(tail+n)&(UART_RING_SIZE-1);
 }
 tud_cdc_write_flush();
 if((USART2->STATR&USART_STATR_TXE)&&tud_cdc_available()){uint8_t b;tud_cdc_read(&b,1);USART2->DATAR=b;}
}
static uint32_t jtag_delay=72;
void jtag_clock(uint32_t hz){if(!hz)hz=1000;if(hz>1000000)hz=1000000;jtag_delay=SystemCoreClock/(hz*8)+1;}
/* H2 GPIO JTAG is independent of the CH32's own PA13/PA14 debug port. */
void jtag_init(void){
 PINMAP_JTAG_TCK_PORT->BCR=PINMAP_JTAG_TCK;
 PINMAP_JTAG_TMS_PORT->BCR=PINMAP_JTAG_TMS;
 PINMAP_JTAG_TDI_PORT->BCR=PINMAP_JTAG_TDI;
 pin(PINMAP_JTAG_TCK_PORT,PINMAP_JTAG_TCK,GPIO_Mode_Out_PP);
 pin(PINMAP_JTAG_TMS_PORT,PINMAP_JTAG_TMS,GPIO_Mode_Out_PP);
 pin(PINMAP_JTAG_TDI_PORT,PINMAP_JTAG_TDI,GPIO_Mode_Out_PP);
 pin(PINMAP_JTAG_TDO_PORT,PINMAP_JTAG_TDO,GPIO_Mode_IN_FLOATING);
 jtag_clock(1000000);
}
/* 三个 JTAG 数据脚允许分布在不同 GPIO 端口，所以按端口/位掩码查表驱动。 */
static GPIO_TypeDef *const jtag_data_port[]={PINMAP_JTAG_TCK_PORT,PINMAP_JTAG_TMS_PORT,PINMAP_JTAG_TDI_PORT};
static const uint16_t jtag_data_pin[]={PINMAP_JTAG_TCK,PINMAP_JTAG_TMS,PINMAP_JTAG_TDI};
static void set_output(uint8_t output,uint8_t select){
 for(unsigned i=0;i<3;i++)if(select&(1u<<i)){
  if(output&(1u<<i))jtag_data_port[i]->BSHR=jtag_data_pin[i];
  else jtag_data_port[i]->BCR=jtag_data_pin[i];
 }
}
static uint8_t bit_of(const GPIO_TypeDef *g,uint8_t shift){return (uint8_t)((g->INDR>>shift)&1u);}
uint8_t jtag_cycle(bool tms,bool tdi){
 PINMAP_JTAG_TCK_PORT->BCR=PINMAP_JTAG_TCK;
 PINMAP_JTAG_TMS_PORT->BSHR=tms?PINMAP_JTAG_TMS:(uint32_t)PINMAP_JTAG_TMS<<16;
 PINMAP_JTAG_TDI_PORT->BSHR=tdi?PINMAP_JTAG_TDI:(uint32_t)PINMAP_JTAG_TDI<<16;
 for(volatile uint32_t i=0;i<jtag_delay;i++){}
 uint8_t bit=bit_of(PINMAP_JTAG_TDO_PORT,PINMAP_JTAG_TDO_SHIFT);
 PINMAP_JTAG_TCK_PORT->BSHR=PINMAP_JTAG_TCK;
 for(volatile uint32_t i=0;i<jtag_delay;i++){}
 PINMAP_JTAG_TCK_PORT->BCR=PINMAP_JTAG_TCK;return bit;
}
uint8_t dap_pins(uint8_t output,uint8_t select){
 set_output(output,select);
 return (uint8_t)(bit_of(PINMAP_JTAG_TCK_PORT,PINMAP_JTAG_TCK_SHIFT)|
  (bit_of(PINMAP_JTAG_TMS_PORT,PINMAP_JTAG_TMS_SHIFT)<<1)|
  (bit_of(PINMAP_JTAG_TDI_PORT,PINMAP_JTAG_TDI_SHIFT)<<2)|
  (bit_of(PINMAP_JTAG_TDO_PORT,PINMAP_JTAG_TDO_SHIFT)<<3));
}
#endif
