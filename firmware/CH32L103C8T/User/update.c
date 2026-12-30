#include "project.h"
#include "ch32v20x.h"
#include <string.h>
#if ENABLE_BOOTLOADER
#include "device/dcd.h"
/* Flash 控制器的有效编程窗口是 0x08000000 起（SDK 的 ValidAddrStart/End），
 * 而代码与中断向量运行在 0 基址窗口；所有 FLASH_* 调用都要换算到别名地址。 */
#define FLASH_PROG_ADDR(a) (FLASH_BASE+(uint32_t)(a))
#define FLASH_READ(a) ((const void *)(uintptr_t)FLASH_PROG_ADDR(a))
#ifdef BOOTLOADER
static uint32_t read_le32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
#endif
static void put32(uint8_t *p,uint32_t x){for(int i=0;i<4;i++)p[i]=x>>(8*i);}
static bool vector_ok(uint32_t length){
 if(length<512||length<16+APP_VECTOR_COUNT*4)return false;
 const uint32_t insn=*(const uint32_t *)FLASH_READ(APP_BASE);
 /* Pinned WCH startup uses JAL x0. Its destination must lie in this app,
  * not in the bootloader, erased space, or a self-loop at the reset entry. */
 if((insn&0x80000FFFu)!=0x6F)return false;
 uint32_t offset=((insn>>21)&1023u)*2+((insn>>20)&1u)*2048+(insn&0xFF000u);
 if(!offset||offset>=length)return false;
 /* WCH 启动文件把 .init（4 字节跳转）放在 APP_BASE，.vector 紧跟在 APP_BASE+4，
  * 其中第一个向量就是 _start（= APP_BASE）。 */
 const uint32_t *v=FLASH_READ(APP_BASE+4);
 if(v[0]!=APP_BASE)return false;
 for(unsigned i=2;i<APP_VECTOR_COUNT;i++)if(v[i]&&(v[i]<APP_BASE||v[i]>=APP_BASE+length||(v[i]&1)))return false;
 return true;
}
bool image_valid(void){
 const image_manifest_t *m=FLASH_READ(MANIFEST_ADDR);
 return m->magic==IMAGE_MAGIC&&m->entry==APP_BASE&&m->length<=APP_IMAGE_BYTES&&vector_ok(m->length)&&
 (crc32_update(~0u,FLASH_READ(APP_BASE),m->length)^~0u)==m->crc;
}
void request_boot(void){boot_mailbox=BOOT_COOKIE;dcd_disconnect(0);board_delay(20);NVIC_SystemReset();}
#ifdef BOOTLOADER
static image_manifest_t pending;
static uint32_t written;
static bool active;
#ifdef MCU_L103
/* L103 programs one complete 256-byte page at a time. Buffer USB's 26-byte
 * payloads; program each erased page ONCE, including the final commit page. */
_Static_assert(APP_BASE==8192 && APP_BASE%FLASH_ERASE_BYTES==0 && FLASH_BYTES%FLASH_ERASE_BYTES==0,"erase layout");
_Static_assert(APP_BASE+APP_IMAGE_BYTES==FLASH_BYTES-256 && MANIFEST_ADDR==FLASH_BYTES-sizeof(image_manifest_t),"commit layout");
static uint32_t page[64];
static uint16_t fill;
static uint32_t page_address;
static bool flush_page(void){
 if(!fill)return true;
 bool ok=FLASH_ROM_WRITE(FLASH_PROG_ADDR(page_address),page,256)==FLASH_COMPLETE;
 ok=ok&&!memcmp(FLASH_READ(page_address),page,256);
 page_address+=256;fill=0;memset(page,255,sizeof page);return ok;
}
static bool program(uint32_t a,const uint8_t *p,uint32_t n){
 if(a!=page_address+fill)return false;
 while(n){uint32_t chunk=256-fill;if(chunk>n)chunk=n;
  memcpy((uint8_t *)page+fill,p,chunk);fill+=chunk;p+=chunk;n-=chunk;
  if(fill==256&&!flush_page())return false;
 }return true;
}
#else
void update_abort(void){active=false;written=0;}
static bool program(uint32_t a,const uint8_t *p,uint32_t n){
 if((a&1)||(n&1))return false;
 FLASH_Unlock();bool ok=true;
 for(uint32_t i=0;i<n;i+=2)if(FLASH_ProgramHalfWord(FLASH_PROG_ADDR(a+i),p[i]|(uint16_t)p[i+1]<<8)!=FLASH_COMPLETE){ok=false;break;}
 FLASH_Lock();return ok&&!memcmp((const void *)a,p,n);
}
#endif
#ifdef MCU_L103
void update_abort(void){active=false;written=0;fill=0;}
#endif
#endif
/* Packet: opcode, payload (LE). One request/response per USB transfer, max32B.
 * Reply: opcode,status(0=OK,1=invalid,2=flash,3=wrong-mode), optional payload.
 * 01 INFO; 02 ENTER_BOOT; 10 BEGIN(magic,len,crc,entry); 11 DATA(offset,data);
 * 12 COMMIT; 13 RESET; 20 target/stack status. */
uint16_t update_command(const uint8_t *p,uint16_t n,uint8_t *r){
 if(!n)return 0;
 r[0]=p[0];r[1]=1;
 if(n>32||(p[0]!=0x10&&p[0]!=0x11&&n!=1))return 2;
 if(p[0]==1){r[1]=0;put32(r+2,APP_BASE);put32(r+6,APP_IMAGE_BYTES);
 r[10]=0;
#ifdef BOOTLOADER
 r[10]=1;
#endif
 return 11;}
 if(p[0]==2){
#ifndef BOOTLOADER
 if(!disk_begin_upgrade())return 2;
#endif
 r[1]=0;return 2;} /* reset scheduled only after IN completion */
#ifdef BOOTLOADER
 if(p[0]==0x10){
 if(n!=17)return 2;
 active=false;
 pending=(image_manifest_t){read_le32(p+1),read_le32(p+5),read_le32(p+9),read_le32(p+13)};
 if(pending.magic!=IMAGE_MAGIC||pending.entry!=APP_BASE||pending.length<512||pending.length<16+APP_VECTOR_COUNT*4||pending.length>APP_IMAGE_BYTES||(pending.length&1))return 2;
 /* Invalidate the manifest FIRST. A cut while erasing any later page cannot
  * leave a formerly valid commit marker pointing to a partially erased app. */
 FLASH_Unlock();bool ok=FLASH_ErasePage(FLASH_PROG_ADDR(MANIFEST_ADDR&~(FLASH_ERASE_BYTES-1)))==FLASH_COMPLETE;
 for(uint32_t a=APP_BASE;ok&&a<APP_BASE+pending.length&&a<(MANIFEST_ADDR&~(FLASH_ERASE_BYTES-1));a+=FLASH_ERASE_BYTES)ok=FLASH_ErasePage(FLASH_PROG_ADDR(a))==FLASH_COMPLETE;
 FLASH_Lock();if(!ok){r[1]=2;return 2;}
#ifdef MCU_L103
 fill=0;page_address=APP_BASE;memset(page,255,sizeof page);
#endif
 written=0;active=true;r[1]=0;return 2;
 }
 if(p[0]==0x11){if(!active||n<7||((n-5)&1)||read_le32(p+1)!=written||(uint32_t)(n-5)>pending.length-written)return 2;
 if(!program(APP_BASE+written,p+5,n-5)){active=false;r[1]=2;return 2;}written+=n-5;r[1]=0;return 2;}
 if(p[0]==0x12){if(!active||written!=pending.length)return 2;
#ifdef MCU_L103
 if(!flush_page()){active=false;r[1]=2;return 2;}
#endif
 if(!vector_ok(pending.length)||
 (crc32_update(~0u,FLASH_READ(APP_BASE),written)^~0u)!=pending.crc)return 2;
#ifdef MCU_L103
 /* The last Flash page is reserved solely for the manifest. A partial page
  * program is rejected by magic/entry/length/CRC checks on every boot. */
 page_address=MANIFEST_ADDR&~255u;fill=256;
 memcpy((uint8_t *)page+256-sizeof pending,&pending,sizeof pending);
 active=false;r[1]=flush_page()?0:2;return 2;
#else
 /* Magic is programmed LAST. Any preceding interrupted write is invalid. */
 if(!program(MANIFEST_ADDR+4,((const uint8_t *)&pending)+4,12)||!program(MANIFEST_ADDR,(const uint8_t *)&pending,4)){r[1]=2;return 2;}
 active=false;r[1]=image_valid()?0:2;return 2;
#endif
 }
 if(p[0]==0x13){if(image_valid())r[1]=0;return 2;}
#else
 if(p[0]==0x20){extern uint32_t uart_drop_count(void);r[1]=0;put32(r+2,disk_state());put32(r+6,disk_crc());put32(r+10,stack_unused());put32(r+14,uart_drop_count());return 18;}
 if(p[0]>=0x10&&p[0]<=0x13)r[1]=3;
#endif
 return 2;
}
#endif
