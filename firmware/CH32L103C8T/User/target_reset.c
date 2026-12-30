#ifdef TARGET_RESET_HOST_TEST
#include "target_reset_test.h"
#else
#include "project.h"
#include "ch32v20x.h"
#include "pinmap.h"
#endif
#ifndef BOOTLOADER

/* PA0 has one owner: button, software pulse, or NOR operation/failure hold. */
enum { RESET_PULSE_MS=10u };
static volatile bool reset_low,button_hold;
static volatile uint32_t low_at;
static bool nor_owned,pulse_pending;
static uint32_t pulse_until;

static void reset_pin_low(void){
 PINMAP_U1_RST_PORT->BCR=PINMAP_U1_RST;
#ifdef TARGET_RESET_HOST_TEST
 PINMAP_U1_RST_PORT->INDR&=~PINMAP_U1_RST;
#endif
}
static void reset_pin_high(void){
 PINMAP_U1_RST_PORT->BSHR=PINMAP_U1_RST;
#ifdef TARGET_RESET_HOST_TEST
 PINMAP_U1_RST_PORT->INDR|=PINMAP_U1_RST;
#endif
}
static void assert_reset(void){
 if(reset_low)return;
 reset_pin_low();reset_low=true;low_at=board_millis();
}
void target_reset_init(void){
 /* board_init drives PA0 low before SysTick starts. */
 reset_low=true;low_at=board_millis();
}

/* SysTick samples PA1 every millisecond and asserts CHIP_RST without waiting. */
void target_reset_button_isr(void){
 if(target_button()){
  button_hold=true;
  if(!reset_low){reset_pin_low();reset_low=true;low_at=board_millis();}
 }
}

static void reset_task(void){
 button_hold=target_button();
 if(button_hold)assert_reset();
 if(disk_busy())assert_reset();
 if(!reset_low||button_hold||nor_owned||disk_busy())return;
 uint32_t now=board_millis();
 if(pulse_pending&&(int32_t)(now-pulse_until)<0)return;
 if(!pulse_pending&&(uint32_t)(now-low_at)==0u)return;
 /* Recheck button/NOR state atomically with PA0 release to avoid an ISR race. */
 uint32_t mstatus=__get_MSTATUS();
 __disable_irq();
 if(target_button())button_hold=true;
 if(!button_hold&&!nor_owned&&!disk_busy()){
  reset_pin_high();reset_low=false;pulse_pending=false;
 }
 if(mstatus&0x8u)__enable_irq();
}

void target_acquire(void){
 nor_owned=true;
 assert_reset();
 board_delay(1);
 /* Deselect NOR before connecting the mux to an uninitialized SPI peripheral. */
 PINMAP_SPI_CS_PORT->BSHR=PINMAP_SPI_CS;
 GPIO_InitTypeDef cs={.GPIO_Pin=PINMAP_SPI_CS,.GPIO_Speed=GPIO_Speed_50MHz,.GPIO_Mode=GPIO_Mode_Out_PP};
 GPIO_Init(PINMAP_SPI_CS_PORT,&cs);
 PINMAP_FLASH_SEL_PORT->BSHR=PINMAP_FLASH_SEL;
 board_delay(1);
}
void target_release_idle(void){
 PINMAP_SPI_CS_PORT->BSHR=PINMAP_SPI_CS;
 PINMAP_FLASH_SEL_PORT->BCR=PINMAP_FLASH_SEL;
 nor_owned=false;
 reset_task();
}
void target_release(void){target_release_idle();}
void target_reset_task(bool usb_mounted){(void)usb_mounted;reset_task();}

u1_reset_status_t target_reset_request(void){
 if(nor_owned||disk_busy()||disk_state()==TARGET_WRITING||disk_state()==TARGET_VERIFY)
  return U1_RESET_BUSY;
 reset_pin_low();
 reset_low=true;low_at=board_millis();
 pulse_until=low_at+RESET_PULSE_MS;pulse_pending=true;
 return U1_RESET_OK;
}

uint16_t target_reset_vendor_command(const uint8_t *p,uint16_t n,uint8_t *r){
 r[0]=0x3A;
 u1_reset_status_t status=(p&&n==1&&p[0]==0x3A)?target_reset_request():U1_RESET_INVALID;
 r[1]=status==U1_RESET_OK?0:status==U1_RESET_BUSY?2:1;
 return 2;
}
#endif
