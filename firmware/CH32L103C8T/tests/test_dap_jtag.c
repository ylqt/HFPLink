#include "project.h"
#include <assert.h>
#include <stdio.h>
static unsigned jtag_bits;
void jtag_init(void){}
void jtag_clock(uint32_t hz){(void)hz;}
uint8_t jtag_cycle(bool tms,bool tdi){(void)tms;(void)tdi;jtag_bits++;return 1;}
uint8_t dap_pins(uint8_t output,uint8_t select){(void)output;(void)select;return 0x0f;}
int main(void){
 uint8_t request[3]={0x0A,0,0},reply[32];
 assert(dap_command(request,sizeof request,reply)==1&&reply[0]==0xFF);
 request[0]=0x12;request[1]=1;request[2]=0;
 assert(dap_command(request,sizeof request,reply)==2&&reply[0]==0x12&&reply[1]==0&&jtag_bits==1);
 puts("PASS: DAP has no target-reset command; JTAG sequence remains active");
}
