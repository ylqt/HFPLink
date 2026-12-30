#include "target_reset_test.h"
#include <assert.h>
#include <stdio.h>
GPIO_TypeDef test_rst,test_sel,test_cs,test_btn;
target_reset_timer_t test_timer;
static uint32_t now,mock_mstatus=8;
static bool busy,error;
uint32_t __get_MSTATUS(void){return mock_mstatus;}
void __disable_irq(void){mock_mstatus&=~8u;}
void __enable_irq(void){mock_mstatus|=8u;}
uint32_t board_millis(void){return now;}
void board_delay(uint32_t ms){now+=ms;}
bool target_button(void){return !(test_btn.INDR&PINMAP_U1_BTN);}
bool disk_busy(void){return busy||error;}
int disk_state(void){return error?TARGET_ERROR:busy?TARGET_WRITING:TARGET_IDLE;}
static void at(uint32_t ms){now=ms;test_timer.CNT=0;test_timer.SR=0;}
static bool high(void){return (test_rst.INDR&PINMAP_U1_RST)!=0;}
static void tick(void){now++;target_reset_button_isr();}

int main(void){
 test_btn.INDR=PINMAP_U1_BTN;
 target_reset_init();
 at(0);target_reset_task(true);assert(!high());
 at(100);target_reset_task(true);assert(high());

 /* PA1 assertion is immediate and remains low for a long hold. */
 at(110);test_btn.INDR=0;target_reset_button_isr();assert(!high());
 for(unsigned i=0;i<2500;i++){tick();target_reset_task(true);assert(!high());}
 test_btn.INDR=PINMAP_U1_BTN;
 at(now);target_reset_task(true);assert(high());

 /* EP5 sends one byte; successful trigger holds low for about 10 ms. */
 uint8_t request=0x3A,reply[2];
 assert(target_reset_vendor_command(&request,1,reply)==2&&reply[0]==0x3A&&reply[1]==0);
 assert(!high());
 uint32_t pulse_at=now;
 at(pulse_at+9);target_reset_task(true);assert(!high());
 at(pulse_at+10);target_reset_task(true);assert(high());
 request=0x3B;
 assert(target_reset_vendor_command(&request,1,reply)==2&&reply[1]==1);
 assert(target_reset_vendor_command(&request,2,reply)==2&&reply[1]==1);
 request=0x3A;busy=true;
 assert(target_reset_vendor_command(&request,1,reply)==2&&reply[1]==2);
 assert(high());busy=false;

 /* NOR ownership, active writes and persistent error protect PA0. */
 target_acquire();assert(!high()&&test_sel.BSHR==PINMAP_FLASH_SEL);
 assert(target_reset_vendor_command(&request,1,reply)==2&&reply[1]==2);
 at(now+100);target_reset_task(true);assert(!high());
 target_release_idle();assert(high());
 busy=true;target_reset_task(true);assert(!high());
 at(now+1000);target_reset_task(true);assert(!high());
 busy=false;target_reset_task(true);assert(high());
 error=true;target_reset_task(true);assert(!high());
 at(now+1000);target_reset_task(true);assert(!high());
 assert(target_reset_vendor_command(&request,1,reply)==2&&reply[1]==2);
 puts("PASS: PA1 hold, EP5 pulse, NOR/busy/error guard, atomic release");
}
