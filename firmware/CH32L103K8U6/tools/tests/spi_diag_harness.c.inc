/* Native: cc -x c -DMCU_L103K8U6 -DENABLE_BOOTLOADER=1 -DENABLE_EP5_NOR_DIAG=1 -IUser -ffunction-sections -Wl,--gc-sections tools/tests/spi_diag_harness.c.inc User/nor_rmw.c User/crc32.c */
#include "../../User/disk.c"
#include <assert.h>
#include <stdio.h>
static uint8_t chip[8192], original[8192];
static unsigned erase_count, page_count, release_count, fail_erase, fail_erases_left, now;
uint32_t board_millis(void){return now;}
void target_acquire(void){}
void target_release(void){release_count++;}
void target_release_idle(void){release_count++;}
bool nor_probe(void){return true;}
uint32_t nor_id(void){return 0xef4018;}
uint32_t nor_bytes(void){return sizeof chip;}
bool nor_phys_read(uint32_t a,uint8_t *p,uint32_t n){assert(a<=sizeof chip&&n<=sizeof chip-a);memcpy(p,chip+a,n);return true;}
bool nor_phys_erase(uint32_t a){
 assert((a&4095)==0&&a<=sizeof chip-4096);
 if(++erase_count==fail_erase&&fail_erases_left){
  --fail_erases_left;
  if(fail_erases_left)++fail_erase;
  return false;
 }
 memset(chip+a,255,4096);
 return true;
}
bool nor_phys_page(uint32_t a,const uint8_t *p){assert(a<=sizeof chip-256);page_count++;for(unsigned j=0;j<256;j++)chip[a+j]&=p[j];return true;}
static uint8_t received_bits=0xff;
void nor_read(uint32_t a,void *p,uint32_t n){
 if(a==RECEIVED_BASE&&n==1){*(uint8_t *)p=received_bits;return;}
 assert(nor_phys_read(a,p,n));
}
bool nor_matches(uint32_t a,const void *p,uint32_t n){assert(a<=sizeof chip&&n<=sizeof chip-a);return !memcmp(chip+a,p,n);}
bool nor_write(uint32_t a,const void *p,uint32_t n){
 if(a==RECEIVED_BASE&&n==1){received_bits&=*(const uint8_t *)p;return true;}
 assert(a<=sizeof chip&&n<=sizeof chip-a);memcpy(chip+a,p,n);return true;
}
bool nor_erase(uint32_t a){return nor_phys_erase(a);}
bool nor_erase_once(uint32_t a){return nor_erase(a);}
bool nor_program_page_once(uint32_t a,const void *p,uint32_t n){return nor_write(a,p,n);}
static uint8_t reply[32];
#define CMD(...) disk_diag_command((uint8_t[]){__VA_ARGS__},sizeof((uint8_t[]){__VA_ARGS__}),reply)
int main(void){
 for(unsigned i=0;i<sizeof chip;i++)original[i]=chip[i]=(uint8_t)(i*13u+i/29u);
 assert(CMD(0x30)==16&&reply[1]==0&&release_count==0);
 assert(CMD(0x31,1)==6&&disk_busy());
 assert(CMD(0x35,0,0,0,0)==2&&reply[1]);
#if ENABLE_EP5_NOR_DIAG
 assert(CMD(0x32,0,16,0,0)==0);
 for(int i=0;i<31;i++)assert(!disk_scan_poll(reply));
 assert(disk_scan_poll(reply)==10&&get32(reply+6)==(crc32_update(~0u,original+4096,4096)^~0u));
 assert(CMD(0x32,0,16,0,0)==0);
 for(int i=0;i<16;i++)assert(!disk_scan_poll(reply));
 chip[4096]^=1;assert(disk_scan_poll(reply)==2&&reply[1]==4);chip[4096]^=1;
 assert(CMD(0x32,0,16,0,0)==0);disk_diag_close();assert(!disk_scan_poll(reply));
#else
 assert(CMD(0x32,0,16,0,0)==10&&reply[1]==0&&get32(reply+6)==(crc32_update(~0u,original+4096,4096)^~0u));
#endif
 assert(CMD(0x33)==2&&!disk_busy()&&!erase_count&&!page_count);
 assert(CMD(0x31,2)==2&&reply[1]);
 assert(CMD(0x31,2,'T','E','S','T')==6);
 assert(CMD(0x32,0,0,0,0)==2&&reply[1]);
 assert(CMD(0x35,1,0,0,0)==2&&CMD(0x35,0,32,0,0)==2&&!erase_count);
 assert(CMD(0x35,0,16,0,0)==10&&reply[1]==0&&!memcmp(chip,original,sizeof chip));
 fail_erase=erase_count+2;
 fail_erases_left=1;
 assert(CMD(0x35,0,0,0,0)==2&&reply[1]==6);
 unsigned releases=release_count;
 disk_diag_close();assert(CMD(0x33)==2&&reply[1]==6&&disk_busy()&&release_count==releases);
 assert(CMD(0x34,0,16,0,0)==2&&reply[1]);
 assert(CMD(0x34,0,0,0,0)==2&&!reply[1]&&!memcmp(chip,original,sizeof chip)&&!disk_busy());
 state=TARGET_WRITING;owned=hold=block_active=true;
 block_base=0;block_dirty=0x9b;memset(block_buf,0xa6,4096);
 releases=release_count;
 fail_erase=erase_count+1;
 /* Exhaust the erase budget without altering the buffered data. */
 fail_erases_left=1u+NOR_MAX_RETRIES;
 assert(CMD(0x31,1)==2&&reply[1]==7&&block_dirty==0x9b&&received_bits==0xff&&!disk_diag_active());
 assert(!fail_erases_left);
 assert(CMD(0x31,1)==6&&!block_active&&!block_dirty);
 for(unsigned i=0;i<4096;i++)assert(chip[i]==0xa6);
 assert(received_bits==0x64&&!disk_begin_upgrade());
 disk_diag_close();assert(release_count==releases&&hold&&state==TARGET_WRITING);
 state=TARGET_VERIFY;verify.index=41;
 assert(CMD(0x31,1)==6);disk_diag_close();assert(verify.index==41&&state==TARGET_VERIFY&&hold);
 assert(disk_begin_upgrade()&&disk_upgrade_pending());
 disk_diag_close();assert(!disk_upgrade_pending()&&release_count==releases);
 puts("PASS: read/write isolation, bounds, restore verification and failure latch");
}
