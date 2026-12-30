/* Native Linux, no hardware. See run_upgrade_tests.sh. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#define main recovery_main
#include "boot_main.c"
#undef main

volatile uint32_t boot_mailbox;
static unsigned resets, last_ep, last_n, erases;
static const uint8_t *last_buf;
static bool corrupt_commit;
static uint8_t image[APP_IMAGE_BYTES];
void board_init(void){} uint32_t board_millis(void){return 0;}
void board_delay(uint32_t ms){(void)ms;} bool target_button(void){return false;}
void start_application(void){__builtin_trap();}
void NVIC_SystemReset(void){resets++;}
void FLASH_Unlock(void){} void FLASH_Lock(void){}
FLASH_Status FLASH_ErasePage(uint32_t a){
 assert(a>=FLASH_BASE+APP_BASE && a<=FLASH_BASE+FLASH_BYTES-2048 && a%2048==0);
 if(!erases++)assert(a==FLASH_BASE+FLASH_BYTES-2048);
 memset((void *)(uintptr_t)a,255,2048);return FLASH_COMPLETE;
}
FLASH_Status FLASH_ROM_WRITE(uint32_t a,uint32_t *p,uint32_t n){
 assert(n==256 && !(a%256) && a>=FLASH_BASE+APP_BASE && a<=FLASH_BASE+FLASH_BYTES-256);
 uint8_t *dest=(void *)(uintptr_t)a;
 for(unsigned i=0;i<n;i++)assert(dest[i]==255);
 memcpy(dest,p,n);if(corrupt_commit && a==FLASH_BASE+FLASH_BYTES-256)dest[240]^=1;
 return FLASH_COMPLETE;
}
bool dcd_init(uint8_t p,const tusb_rhport_init_t *i){return true;}
void dcd_int_enable(uint8_t p){} void dcd_disconnect(uint8_t p){}
void dcd_edpt_close_all(uint8_t p){} void dcd_set_address(uint8_t p,uint8_t a){}
void dcd_edpt_stall(uint8_t p,uint8_t a){} void dcd_edpt_clear_stall(uint8_t p,uint8_t a){}
void dcd_edpt0_status_complete(uint8_t p,const tusb_control_request_t *q){}
bool dcd_edpt_open(uint8_t p,const tusb_desc_endpoint_t *e){return true;}
bool dcd_edpt_xfer(uint8_t p,uint8_t ep,uint8_t *b,uint16_t n,bool isr){
 last_ep=ep;last_buf=b;last_n=n;return true;
}
static void complete(unsigned ep,unsigned len){
 dcd_event_t e={.event_id=DCD_EVENT_XFER_COMPLETE,.xfer_complete={.ep_addr=ep,.len=len,.result=XFER_RESULT_SUCCESS}};process(&e);
}
static unsigned cmd(int len){uint8_t reply[32];assert(update_command(rx,len,reply)>=2);return reply[1];}
static void install(unsigned len){
 image_manifest_t m={IMAGE_MAGIC,len,crc32_update(~0u,image,len)^~0u,APP_BASE};
 rx[0]=0x10;memcpy(rx+1,&m,16);erases=0;assert(!cmd(17));assert(!image_valid());
 assert(erases==(len==APP_IMAGE_BYTES?28:2));
 rx[0]=0x11;memset(rx+1,1,4);assert(cmd(7)==1);
 for(unsigned off=0;off<len;){unsigned n=len-off;if(n>26)n=26;
 memcpy(rx+1,&off,4);memcpy(rx+5,image+off,n);assert(!cmd(n+5));off+=n;}
 rx[0]=0x12;assert(cmd(2)==1);assert(cmd(1)==(corrupt_commit?2:0));
 assert(image_valid()!=corrupt_commit);
}
int main(void){
 assert(mmap((void *)FLASH_BASE,FLASH_BYTES,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0)==(void *)FLASH_BASE);
 memset((void *)FLASH_BASE,0x5a,FLASH_BYTES);
 uint32_t reset[]={0x1400006f,APP_BASE};memcpy(image,reset,sizeof reset);
 const uint8_t *dev=tud_descriptor_device_cb();assert(dev[2]==0x10 && dev[3]==2 && dev[4]==0);
 setup=(tusb_control_request_t){.bmRequestType=0x80,.bRequest=TUSB_REQ_GET_DESCRIPTOR,.wValue=TUSB_DESC_BOS<<8,.wLength=5};
 assert(handle_setup()&&last_ep==0x80&&last_n==5);unsigned bos_n=last_buf[2];setup.wLength=255;
 assert(handle_setup()&&last_n==bos_n&&last_buf[4]==1);unsigned ms_n=last_buf[bos_n-4];assert(last_buf[bos_n-2]==0x20);
 setup=(tusb_control_request_t){.bmRequestType=0xc0,.bRequest=0x20,.wIndex=7,.wLength=512};
 assert(handle_setup()&&last_n==ms_n&&last_buf[8]==ms_n);
 assert(last_buf[10]==20&&last_buf[12]==3&&!memcmp(last_buf+14,"WINUSB\0\0",8));assert(last_buf[30]==132&&last_buf[32]==4);
 setup.wValue=1;assert(!handle_setup());setup=(tusb_control_request_t){.bRequest=TUSB_REQ_SET_CONFIGURATION,.wValue=1};assert(handle_setup());
 rx[0]=2;complete(5,0);assert(last_ep==5&&!upgrade_seen);complete(5,2);complete(0x85,2);assert(!resets);
 complete(5,1);assert(last_ep==0x85&&!resets);complete(0x85,2);assert(resets==1&&boot_mailbox==BOOT_COOKIE);
 install(APP_IMAGE_BYTES);install(514);assert(*(uint8_t *)(FLASH_BASE+APP_BASE+514)==255);
 corrupt_commit=true;install(514);corrupt_commit=false;install(512);
 rx[0]=0x13;complete(5,1);process(&(dcd_event_t){.event_id=DCD_EVENT_BUS_RESET});complete(0x85,2);assert(resets==1);
 assert(handle_setup());complete(5,1);complete(0x85,2);assert(resets==2);
 for(unsigned i=0;i<8192;i++)assert(((uint8_t *)FLASH_BASE)[i]==0x5a);
 puts("PASS: Recovery BOS/MS OS, frames/reset, maximum and partial image, manifest readback, Boot bounds");
}
