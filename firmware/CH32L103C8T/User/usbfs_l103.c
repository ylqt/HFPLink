/* Project adapter around the pinned MIT-licensed TinyUSB USBFS driver.
 * Keep upstream sources untouched. L103 uses its V20x split-register path,
 * with base/type/IRQ and layout assertions in User/ch32v20x.h.
 * TinyUSB 源码在 ../Tusb，驱动文件改名为 .inc 以免 MRS 重复编译。 */
#define dcd_edpt_close_all usbfs_upstream_close_all
#define dcd_int_handler usbfs_upstream_int_handler
#include "../Tusb/portable/wch/dcd_ch32_usbfs.c.inc"
#undef dcd_edpt_close_all
#undef dcd_int_handler

#ifndef BOOTLOADER
bool dcd_deinit(uint8_t rhport){
  dcd_int_disable(rhport);
  dcd_disconnect(rhport);
  RCC_HBPeriphResetCmd(RCC_HBPeriph_USBFS,ENABLE);
  RCC_HBPeriphResetCmd(RCC_HBPeriph_USBFS,DISABLE);
  NVIC_ClearPendingIRQ(USBFS_IRQn);
  memset(&data,0,sizeof data);
  return true;
}
#endif
static void clear_transfers(void){
  memset(data.xfer, 0, sizeof(data.xfer));
  memset(data.isochronous, 0, sizeof(data.isochronous));
  reset_ep_ctrls();
}
void dcd_edpt_close_all(uint8_t rhport){
  /* Upstream's close_all is a TODO. Deconfiguration must disarm all OUT
   * buffers and discard IN data, while retaining EP0's current control xfer. */
  dcd_int_disable(rhport);
  for(uint8_t ep=1;ep<EP_MAX;ep++){
    memset(data.xfer[ep],0,sizeof(data.xfer[ep]));
    memset(data.isochronous[ep],0,sizeof(data.isochronous[ep]));
  }
  reset_ep_ctrls();
  dcd_int_enable(rhport);
}
void dcd_int_handler(uint8_t rhport){
  if(USBOTG_FS->INT_FG & USBFS_INT_FG_BUS_RST)clear_transfers();
  usbfs_upstream_int_handler(rhport);
}
