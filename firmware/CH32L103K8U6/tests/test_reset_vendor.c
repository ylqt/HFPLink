#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "tusb.h"
#include "project.h"

static uint8_t sent[2][32];
static uint32_t sent_n[2],armed[2];
static unsigned resets,updates,dap_calls;
static bool reset_busy;
uint32_t board_millis(void){return 0;}
bool disk_diag_active(void){return false;}
bool disk_upgrade_pending(void){return true;}
void disk_diag_close(void){}
void request_boot(void){assert(0);}
uint16_t disk_diag_command(const uint8_t *p,uint16_t n,uint8_t *r){(void)p;(void)n;(void)r;assert(0);return 0;}
uint16_t target_reset_vendor_command(const uint8_t *p,uint16_t n,uint8_t *r){
 assert(p&&p[0]==0x3A);resets++;r[0]=0x3A;
 r[1]=n==1?(reset_busy?2:0):1;return 2;
}
uint16_t dap_command(const uint8_t *p,uint16_t n,uint8_t *r){
 (void)n;dap_calls++;r[0]=p[0];r[1]=0;return 2;
}
uint16_t update_command(const uint8_t *p,uint16_t n,uint8_t *r){
 (void)n;updates++;r[0]=p[0];r[1]=1;return 2;
}
uint32_t tud_vendor_n_write(uint8_t i,const void *p,uint32_t n){
 assert(i<2&&n<=32);memcpy(sent[i],p,n);sent_n[i]=n;return n;
}
bool tud_vendor_n_read_xfer(uint8_t i){assert(i<2);armed[i]++;return true;}
#include "../User/usb_vendor.c"

int main(void){
 tud_mount_cb();assert(armed[0]==1&&armed[1]==1);
 uint8_t reset=0x3A;
 tud_vendor_rx_cb(1,&reset,1);
 assert(resets==1&&updates==0&&sent_n[1]==2&&sent[1][0]==0x3A&&sent[1][1]==0);
 tud_vendor_tx_cb(1,2);assert(armed[1]==2);
 reset_busy=true;tud_vendor_rx_cb(1,&reset,1);
 assert(resets==2&&sent[1][1]==2);tud_vendor_tx_cb(1,2);
 uint8_t malformed[2]={0x3A,0};tud_vendor_rx_cb(1,malformed,2);
 assert(resets==3&&sent[1][1]==1);tud_vendor_tx_cb(1,2);
 tud_vendor_rx_cb(0,&reset,1);
 assert(dap_calls==1&&resets==3&&updates==0&&sent_n[0]==2&&sent[0][0]==0x3A);
 puts("PASS: EP5 0x3A reset ACK/busy/invalid; DAP remains JTAG; updater untouched");
}
