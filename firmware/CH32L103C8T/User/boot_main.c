/* 恢复 Boot 只在 Boot 构建（-DBOOTLOADER）里编译：应用构建里 main() 由 main.c 提供，
 * 且 update.c 的应用侧不导出 update_abort。 */
#include "project_config.h"
#if defined(BOOTLOADER)
#include "project.h"
#include "ch32v20x.h"
#include "tusb.h"
#include "device/dcd.h"
#include <string.h>
/* Recovery uses TinyUSB's tested CH32 DCD directly, with only the USB requests
 * required for the single vendor interface. The full composite class stack
 * would consume 11 KiB and cannot fit the fixed 8 KiB boot partition. */
static dcd_event_t events[8];
static volatile uint8_t head,tail;
static volatile bool overflow;
static tusb_control_request_t setup;
static uint8_t rx[32],tx[32],zero[2],configuration,phase;
static bool extra_zlp,upgrade_seen;
static uint8_t reboot;
extern void update_abort(void);
#ifdef HOST_TEST
#define MEMORY_BARRIER() __asm volatile("":::"memory")
#else
#define MEMORY_BARRIER() __asm volatile("fence rw,rw":::"memory")
#endif
void dcd_event_handler(const dcd_event_t *e,bool isr){(void)isr;uint8_t h=head,next=(h+1)&7;
 if(next==tail){overflow=true;return;}events[h]=*e;MEMORY_BARRIER();head=next;
}
bool tud_control_xfer(uint8_t port,const tusb_control_request_t *q,void *p,uint16_t n){
 if(n>q->wLength)n=q->wLength;
 /* The USBFS DCD segments long IN transfers at EP0 MPS. */
 extra_zlp=n<q->wLength&&(n%CFG_TUD_ENDPOINT0_SIZE)==0&&n!=0;phase=q->wLength?1:3;
 return dcd_edpt_xfer(port,0x80,p,n,false);
}
static bool status(void){return tud_control_xfer(0,&setup,NULL,0);}
static bool handle_setup(void){
 const tusb_control_request_t *q=&setup;phase=0;extra_zlp=false;
 if(q->bmRequestType_bit.type==TUSB_REQ_TYPE_VENDOR)return tud_vendor_control_xfer_cb(0,CONTROL_STAGE_SETUP,q);
 if(q->bmRequestType_bit.type!=TUSB_REQ_TYPE_STANDARD)return false;
 switch(q->bRequest){
 case TUSB_REQ_GET_DESCRIPTOR:{
 const uint8_t *p=NULL;uint16_t n=0;
 switch(q->wValue>>8){
 case TUSB_DESC_DEVICE:p=tud_descriptor_device_cb();n=18;break;
 case TUSB_DESC_CONFIGURATION:p=tud_descriptor_configuration_cb(q->wValue&255);if(q->wValue&255)return false;n=p[2]|(uint16_t)p[3]<<8;break;
 case TUSB_DESC_STRING:p=(const uint8_t *)tud_descriptor_string_cb(q->wValue&255,q->wIndex);if(p)n=p[0];break;
 case TUSB_DESC_BOS:p=tud_descriptor_bos_cb();if(!p)return false;n=p[2]|(uint16_t)p[3]<<8;break;
 default:return false;}
 return p&&tud_control_xfer(0,q,(void *)p,n);}
 case TUSB_REQ_SET_ADDRESS:if(q->wValue>127||q->wLength)return false;phase=3;dcd_set_address(0,q->wValue);return true;
 case TUSB_REQ_SET_CONFIGURATION:{
 if(q->wValue>1||q->wLength)return false;
 reboot=0;update_abort();
 dcd_edpt_close_all(0);configuration=q->wValue;
 if(configuration){const uint8_t *p=tud_descriptor_configuration_cb(0);uint16_t total=p[2]|(uint16_t)p[3]<<8;
 for(unsigned i=0;i<total;i+=p[i]){if(!p[i])return false;if(p[i+1]==TUSB_DESC_ENDPOINT&&!dcd_edpt_open(0,(const tusb_desc_endpoint_t *)(p+i)))return false;}
 dcd_edpt_xfer(0,5,rx,32,false);}
 return status();}
 case TUSB_REQ_GET_CONFIGURATION:return tud_control_xfer(0,q,&configuration,1);
 case TUSB_REQ_GET_STATUS:zero[0]=zero[1]=0;return tud_control_xfer(0,q,zero,2);
 case TUSB_REQ_GET_INTERFACE:zero[0]=0;return q->wIndex==0&&tud_control_xfer(0,q,zero,1);
 case TUSB_REQ_SET_INTERFACE:return q->wIndex==0&&q->wValue==0&&status();
 case TUSB_REQ_CLEAR_FEATURE:
 if(q->bmRequestType!=2||q->wValue||((q->wIndex&0x7F)!=5))return false;
 dcd_edpt_clear_stall(0,q->wIndex);return status();
 default:return false;}
}
static void process(const dcd_event_t *e){
 if(e->event_id==DCD_EVENT_BUS_RESET){configuration=0;phase=0;reboot=0;update_abort();return;}
 if(e->event_id==DCD_EVENT_SETUP_RECEIVED){setup=e->setup_received;if(!handle_setup()){dcd_edpt_stall(0,0);dcd_edpt_stall(0,0x80);}return;}
 if(e->event_id!=DCD_EVENT_XFER_COMPLETE)return;
 uint8_t ep=e->xfer_complete.ep_addr;
 if(e->xfer_complete.result!=XFER_RESULT_SUCCESS)return;
 if(ep==0x80){
 if(phase==1){if(extra_zlp){extra_zlp=false;dcd_edpt_xfer(0,0x80,NULL,0,false);return;}
 phase=2;dcd_edpt_xfer(0,0,NULL,0,false);}
 else if(phase==3){dcd_edpt0_status_complete(0,&setup);phase=0;}
 }else if(ep==0&&phase==2){dcd_edpt0_status_complete(0,&setup);phase=0;}
 else if(configuration&&ep==5){
 uint16_t n=update_command(rx,e->xfer_complete.len,tx);
 if(n){upgrade_seen|=tx[1]==0;reboot=tx[1]?0:rx[0];dcd_edpt_xfer(0,0x85,tx,n,false);return;}
 dcd_edpt_xfer(0,5,rx,32,false);
 }else if(configuration&&ep==0x85){
 if(e->xfer_complete.len==2){
 if(reboot==2){request_boot();return;}
 if(reboot==0x13){dcd_disconnect(0);board_delay(20);NVIC_SystemReset();return;}}
 reboot=0;dcd_edpt_xfer(0,5,rx,32,false);}
}
static void poll(void){
 if(overflow){dcd_disconnect(0);board_delay(20);NVIC_SystemReset();}
 if(tail!=head){MEMORY_BARRIER();dcd_event_t e=events[tail];tail=(tail+1)&7;process(&e);}
}
/* Optional attach window for lab recovery. Normal boots attach only the App. */
#ifndef RECOVERY_WINDOW_MS
#define RECOVERY_WINDOW_MS 0u
#endif
static void recovery_usb_init(void){
 tusb_rhport_init_t i={.role=TUSB_ROLE_DEVICE,.speed=TUSB_SPEED_FULL};
 dcd_init(0,&i);dcd_int_enable(0);
}
int main(void){
 bool requested=boot_mailbox==BOOT_COOKIE;boot_mailbox=0;board_init();board_delay(5);
 bool key=target_button(),force=requested||key;
#if DBG_UART
 dbg_init();
 dbg_puts("\r\nB rst=");dbg_hex(RCC->RSTSCKR);
 dbg_puts("\r\n");
#endif
#if RECOVERY_WINDOW_MS > 0
 recovery_usb_init();
 uint32_t t0=board_millis();
 while(!force&&!upgrade_seen&&(uint32_t)(board_millis()-t0)<RECOVERY_WINDOW_MS)poll();
#endif
 bool ok=!force&&!upgrade_seen&&image_valid();
#if DBG_UART
 dbg_puts(ok?"B valid=1 jump\r\n":requested?"B stay: mailbox\r\n":key?"B stay: PA1\r\n":upgrade_seen?"B stay: upgrade\r\n":"B stay: image invalid\r\n");
#endif
 if(ok)start_application();
#if RECOVERY_WINDOW_MS == 0
 recovery_usb_init();
#endif
 while(1)poll();
}
#else
typedef int boot_main_disabled_t; /* 默认构建：不编译恢复 Boot */
#endif
