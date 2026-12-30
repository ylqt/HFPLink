#include "project.h"
#include "tusb.h"
#if ENABLE_EP5_NOR_DIAG
#include "device/dcd.h"
#include <string.h>
static volatile uint32_t reset_events;
static uint32_t mounts, previous_task, max_gap, max_read_ms, read_count;
static uint32_t scan_generation;
void tud_event_hook_cb(uint8_t port,uint32_t event,bool in_isr){
 (void)port;(void)in_isr;
 if(event==DCD_EVENT_BUS_RESET_END)reset_events++;
}
void diag_task_tick(void){
 uint32_t now=board_millis(),gap=now-previous_task;
 if(previous_task&&gap>max_gap)max_gap=gap;
 previous_task=now;
}
static uint16_t usb_stats(uint8_t op,uint8_t *r){
 if(op==0x37){max_gap=max_read_ms=read_count=0;previous_task=board_millis();}
 uint32_t words[]={board_millis(),reset_events,mounts,max_gap,max_read_ms,read_count};
 r[0]=op;r[1]=0;memcpy(r+2,words,sizeof words);return 2+sizeof words;
}
#endif
static uint8_t response[CFG_TUD_VENDOR][32];
#if ENABLE_EP5_NOR_DIAG
void diag_scan_task(void){
 if(!tud_mounted()||scan_generation!=reset_events)return;
 uint32_t start=board_millis();
 uint16_t count=disk_scan_poll(response[1]);
 uint32_t elapsed=board_millis()-start;
 if(elapsed>max_read_ms)max_read_ms=elapsed;
 if(!count||scan_generation!=reset_events)return;
 read_count++;
 if(tud_vendor_n_write(1,response[1],count)!=count)tud_vendor_n_read_xfer(1);
}
#endif
#if ENABLE_BOOTLOADER
static bool reset_pending;
#endif
void tud_vendor_rx_cb(uint8_t idx,const uint8_t *p,uint32_t n){
 if(idx>=CFG_TUD_VENDOR)return;
 uint16_t count;
#if ENABLE_BOOTLOADER
 if(idx==0&&disk_diag_active()){response[idx][0]=0xff;count=1;} /* do not run JTAG while EP5 owns NOR */
 else if(idx==0)count=dap_command(p,n,response[idx]);
#if ENABLE_EP5_NOR_DIAG
 else if(n==1&&(p[0]==0x36||p[0]==0x37))count=usb_stats(p[0],response[idx]);
 else if(n==1&&p[0]==0x38){
  response[idx][0]=0x38;response[idx][1]=0;
  response[idx][2]=target_reset_pin_high();response[idx][3]=target_button();
  response[idx][4]=disk_busy();response[idx][5]=(uint8_t)disk_state();
  uint32_t marker=disk_startup_drop_marker();memcpy(response[idx]+6,&marker,4);count=10;
 }
 else if(n==1&&p[0]==0x39){
  response[idx][0]=0x39;response[idx][1]=0;
  disk_verify_status(response[idx]);count=18;
 }
#endif
 else if(idx==1&&n&&p[0]==0x3A){
#ifndef BOOTLOADER
  count=target_reset_vendor_command(p,n,response[idx]);
#else
  count=update_command(p,n,response[idx]);
#endif
 }

 else if(n&&p[0]>=0x30&&p[0]<=0x35){
#if ENABLE_EP5_NOR_DIAG
  scan_generation=reset_events;
  count=disk_diag_command(p,n,response[idx]);
  if(p[0]==0x32&&!count)return; /* OUT rearmed after the deferred IN reply */
#else
  response[idx][0]=p[0];response[idx][1]=1;count=2;
#endif
 }
 else if(n&&p[0]==2&&disk_diag_active()){response[idx][0]=2;response[idx][1]=2;count=2;}
 else count=update_command(p,n,response[idx]);
#else
 count=dap_command(p,n,response[idx]);
#endif
 if(count){
#if ENABLE_BOOTLOADER
  if(idx==1)reset_pending=n&&p[0]==2&&response[idx][1]==0;
  if(tud_vendor_n_write(idx,response[idx],count)!=count){
   if(idx==1&&reset_pending){reset_pending=false;disk_diag_close();}
   tud_vendor_n_read_xfer(idx);
  }
#else
  tud_vendor_n_write(idx,response[idx],count);
#endif
 }else tud_vendor_n_read_xfer(idx);
}
void tud_vendor_tx_cb(uint8_t idx,uint32_t n){
 (void)n;
 /* DAP and updater IN completions are independent. Only the updater's ACK
  * may trigger reset; a simultaneous JTAG response must never do so. */
#if ENABLE_BOOTLOADER
 if(idx==1&&reset_pending){
  reset_pending=false;
  if(disk_upgrade_pending()){
   if(n==2)request_boot();
   else disk_diag_close();
  }
 }
#endif
 if(idx>=CFG_TUD_VENDOR)return;
 tud_vendor_n_read_xfer(idx);
}
#if ENABLE_BOOTLOADER
void tud_umount_cb(void){reset_pending=false;disk_diag_close();}
#endif
void tud_mount_cb(void){
#if ENABLE_EP5_NOR_DIAG
 mounts++;
#endif
#if ENABLE_BOOTLOADER
 reset_pending=false;disk_diag_close();
#endif
 for(unsigned i=0;i<CFG_TUD_VENDOR;i++)tud_vendor_n_read_xfer(i);
}
