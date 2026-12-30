#include "project.h"
#include "tusb.h"
#include "ch32l103.h"
#include <string.h>
void tud_cdc_line_coding_cb(uint8_t itf,cdc_line_coding_t const *c){(void)itf;
 if(c->bit_rate>=1200&&c->bit_rate<=2000000&&(c->data_bits==8||(c->data_bits==7&&c->parity))&&c->parity<=2&&(c->stop_bits==0||c->stop_bits==2))
  uart_config(c->bit_rate,c->stop_bits,c->parity,c->data_bits);
}
void tud_msc_inquiry_cb(uint8_t lun,uint8_t v[8],uint8_t p[16],uint8_t rev[4]){(void)lun;memcpy(v,"YSYX    ",8);memcpy(p,"YSYX-HFPLINK    ",16);memcpy(rev,"0100",4);}
bool tud_msc_command_ready_cb(uint8_t lun,uint8_t op){
 if(disk_diag_active()){
  tud_msc_set_sense(lun,SCSI_SENSE_NOT_READY,0x3A,0);return false;
 }
 if(disk_take_media_change()||(op==SCSI_CMD_WRITE_10&&disk_needs_boot_read())){
  tud_msc_set_sense(lun,SCSI_SENSE_UNIT_ATTENTION,0x28,0);return false;
 }
 if(disk_state()==TARGET_VERIFY&&(op==SCSI_CMD_READ_10||op==SCSI_CMD_WRITE_10)){
  tud_msc_set_sense(lun,SCSI_SENSE_NOT_READY,0x04,0x07);return false;
 }
 return true;
}
bool tud_msc_test_unit_ready_cb(uint8_t lun){
 if(disk_diag_active()){tud_msc_set_sense(lun,SCSI_SENSE_NOT_READY,0x3A,0);return false;}
 return true;
}
bool tud_msc_is_writable_cb(uint8_t lun){(void)lun;return true;}
void tud_msc_capacity_cb(uint8_t lun,uint32_t *count,uint16_t *size){(void)lun;*count=DISK_BLOCKS;*size=512;}
int32_t tud_msc_read10_cb(uint8_t lun,uint32_t lba,uint32_t off,void *p,uint32_t n){(void)lun;if(off||n!=512)return -1;return disk_read(lba,p);}
int32_t tud_msc_write10_cb(uint8_t lun,uint32_t lba,uint32_t off,uint8_t *p,uint32_t n){
 if(off||n!=512)return -1;
 int32_t written=disk_write(lba,p);
 if(written<0)tud_msc_set_sense(lun,SCSI_SENSE_MEDIUM_ERROR,0x0c,0);
 return written;
}
bool tud_msc_start_stop_cb(uint8_t lun,uint8_t power,bool start,bool eject){(void)lun;(void)power;if(eject&&!start)disk_task(true);return true;}
int32_t tud_msc_scsi_cb(uint8_t lun,uint8_t const cmd[16],void *buf,uint16_t size){(void)buf;(void)size;
 if(cmd[0]==0x35){
  if(disk_sync())return 0;
  tud_msc_set_sense(lun,SCSI_SENSE_MEDIUM_ERROR,0x0c,0);
  return -1;
}
 if(cmd[0]==0x1E)return 0;
 tud_msc_set_sense(lun,SCSI_SENSE_ILLEGAL_REQUEST,0x20,0);return -1;
}
/* Starting verification changes the disk view. Once started, READ/WRITE
 * commands are rejected before the data stage; a stalled CSW must not stop it. */
void msc_disk_task(void){
 if(disk_state()==TARGET_VERIFY||!tud_mounted()||tud_msc_bot_idle())disk_task(false);
}
/* 诊断串口（DBG_UART 构建）：USART3 PB10=TX / PB11=RX，115200 8N1。
 * 每进入一个初始化阶段先打印，再打印 ok：最后一行就是卡住的位置。 */
int main(void){
 /* Fill unused RAM without touching the currently active startup/main stack. */
 uintptr_t sp;__asm volatile("mv %0,sp":"=r"(sp));for(uint8_t *p=_ebss;p<(uint8_t *)(sp-128);p++)*p=0xA5;
#if ENABLE_BOOTLOADER
 uint32_t mb=boot_mailbox;boot_mailbox=0;
#endif
#if DBG_UART
 dbg_init();
 dbg_puts("\r\n[APP] reset RSTSCKR=");dbg_hex(RCC->RSTSCKR);
#if ENABLE_BOOTLOADER
 dbg_puts(" mailbox=");dbg_hex(mb);
#endif
 dbg_puts("\r\n[APP] 1 board_init\r\n");
#endif
 board_init();
#if DBG_UART
 dbg_puts("[APP] 1 board_init ok\r\n[APP] 2 disk_init\r\n");
#endif
 disk_init();
#if DBG_UART
 dbg_puts("[APP] 2 disk_init ok state=");dbg_u32((uint32_t)disk_state());
 dbg_puts("\r\n[APP] 3 uart+jtag\r\n");
#endif
 uart_config(115200,0,0,8);jtag_init();
#if DBG_UART
 dbg_puts("[APP] 3 uart+jtag ok\r\n[APP] 4 tusb_init\r\n");
#endif
 tusb_rhport_init_t init={.role=TUSB_ROLE_DEVICE,.speed=TUSB_SPEED_FULL};tusb_init(0,&init);
#if DBG_UART
 dbg_puts("[APP] 4 tusb_init ok\r\n");
#endif
 while(1){
#if ENABLE_EP5_NOR_DIAG
 diag_task_tick();
#endif
 if(tud_inited())tud_task();
#if ENABLE_EP5_NOR_DIAG
 diag_scan_task();
#endif
 if(tud_inited()&&!disk_diag_active())uart_task();
 msc_disk_task();
 target_reset_task(tud_mounted());
#if DBG_UART
 static uint32_t beat,sec;
 if((uint32_t)(board_millis()-beat)>=1000u){beat=board_millis();
  dbg_puts("[APP] alive ");dbg_u32(++sec);dbg_puts("s\r\n");}
#endif
 }
}
