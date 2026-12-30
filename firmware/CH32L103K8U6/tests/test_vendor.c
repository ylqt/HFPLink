#include "project.h"
#include "tusb.h"
#include <assert.h>
#include <stdio.h>
static unsigned resets,armed[2],writes;static bool reject,write_fail;
#if ENABLE_BOOTLOADER
void request_boot(void){resets++;}
uint16_t dap_command(const uint8_t *p,uint16_t n,uint8_t *r){(void)n;r[0]=p[0];r[1]=0;return 2;}
uint16_t update_command(const uint8_t *p,uint16_t n,uint8_t *r){(void)n;r[0]=p[0];r[1]=reject;return 2;}
#else
uint16_t dap_command(const uint8_t *p,uint16_t n,uint8_t *r){(void)n;r[0]=p[0];r[1]=0;return 2;}
#endif
uint32_t tud_vendor_n_write(uint8_t idx,const void *p,uint32_t n){assert(idx<CFG_TUD_VENDOR);(void)p;writes++;return write_fail?0:n;}
bool tud_vendor_n_read_xfer(uint8_t idx){assert(idx<CFG_TUD_VENDOR);armed[idx]++;return true;}
int main(void){
#if ENABLE_BOOTLOADER
 uint8_t enter=2;void tud_mount_cb(void),tud_umount_cb(void);
 tud_mount_cb();assert(armed[0]==1&&armed[1]==1);
 tud_vendor_rx_cb(1,&enter,1);tud_vendor_tx_cb(0,2);assert(resets==0);
 tud_vendor_tx_cb(1,2);assert(resets==1);tud_vendor_tx_cb(1,2);assert(resets==1);
 reject=true;tud_vendor_rx_cb(1,&enter,1);tud_vendor_tx_cb(1,2);assert(resets==1);reject=false;
 tud_vendor_rx_cb(1,&enter,1);tud_umount_cb();tud_vendor_tx_cb(1,2);assert(resets==1);
 write_fail=true;tud_vendor_rx_cb(1,&enter,1);tud_vendor_tx_cb(1,2);assert(resets==1);
 puts("composite vendor: concurrent DAP ACK, updater ACK, rejection, bus reset, write failure PASS");
#else
 (void)reject;(void)resets;
 uint8_t command=2;void tud_mount_cb(void);tud_mount_cb();assert(armed[0]==1&&armed[1]==0);
 tud_vendor_rx_cb(0,&command,1);assert(writes==1);tud_vendor_tx_cb(0,2);assert(armed[0]==2);
 tud_vendor_rx_cb(1,&command,1);tud_vendor_tx_cb(1,2);assert(writes==1&&armed[1]==0);
 puts("standalone vendor: only DAP interface armed; removed updater index rejected PASS");
#endif
}
