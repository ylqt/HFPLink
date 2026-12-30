/* Native regression, reusing the upstream NOR model and drop helpers. */
#define main upstream_tests
#define nor_write model_nor_write
#define nor_erase model_nor_erase
#include "../../tests/test_disk.c"
#undef main
#undef nor_write
#undef nor_erase
void target_release_idle(void){}
#include "tusb.h"
static uint8_t sense_key,sense_asc,sense_ascq;
bool tud_msc_set_sense(uint8_t lun,uint8_t key,uint8_t asc,uint8_t ascq){
 assert(lun==0);sense_key=key;sense_asc=asc;sense_ascq=ascq;return true;
}
static bool fail_commit_marker,fail_map_write;
#define OLD_CRC_TABLE 0x00FA0000u
static uint32_t fail_compare_addr=UINT32_MAX;
static unsigned compare_misses;
static uint32_t corrupt_program_addr=UINT32_MAX;
bool nor_matches(uint32_t a,const void *p,uint32_t n){
 assert(a<=NOR_BYTES&&n<=NOR_BYTES-a);
 if(a==fail_compare_addr&&compare_misses){
  --compare_misses;
  return false;
 }
 return !memcmp(flash+a,p,n);
}
static uint32_t map_page_writes,map_erases,payload_page_writes,payload_erases;
bool nor_erase(uint32_t a){
 assert(a<OLD_CRC_TABLE||a>=STATE_ADDR);
 if(a<TARGET_MAX_BYTES)payload_erases++;
 if(a>=SOURCE_MAP&&a<RECEIVED_BASE)map_erases++;
 return model_nor_erase(a);
}
bool nor_write(uint32_t a,const void *p,uint32_t n){
 assert(a>=STATE_ADDR||(a<=OLD_CRC_TABLE&&n<=OLD_CRC_TABLE-a));
 const uint32_t done=0x444F4E45u;
 if(a<TARGET_MAX_BYTES&&n)payload_page_writes+=((a&255u)+n+255u)/256u;
 if(fail_commit_marker&&a==STATE_ADDR&&n==sizeof done&&!memcmp(p,&done,sizeof done))return false;
 if(a>=SOURCE_MAP&&a<RECEIVED_BASE){
  map_page_writes+=((a&255u)+n+255u)/256u;
  if(fail_map_write)return false;
 }
 return model_nor_write(a,p,n);
}
bool nor_erase_once(uint32_t a){return nor_erase(a);}
bool nor_program_page_once(uint32_t a,const void *p,uint32_t n){
 if(!nor_write(a,p,n))return false;
 if(a==corrupt_program_addr){
  corrupt_program_addr=UINT32_MAX;
  flash[a]&=0xfeu;
  return false;
 }
 return true;
}
bool nor_erase_range(uint32_t a,uint32_t n){while(n){if(!nor_erase(a))return false;a+=4096;n=n>4096?n-4096:0;}return true;}
uint32_t nor_id(void){return 0xef4018;}
uint32_t nor_bytes(void){return NOR_BYTES;}
bool nor_phys_read(uint32_t a,uint8_t *p,uint32_t n){assert(a+n<=NOR_BYTES);memcpy(p,flash+a,n);return true;}
bool nor_phys_erase(uint32_t a){return nor_erase(a);}
bool nor_phys_page(uint32_t a,const uint8_t *p){assert(!(a%256));return nor_write(a,p,256);}
static bool text_is(const char *want){
 uint8_t s[512];assert(disk_read(DISK_BLOCKS-1,s)==512);
 return !strncmp((const char *)s,want,strlen(want));
}
static void quiet_check(void){now+=DROP_QUIET_MS;disk_task(false);}
static bool bot_idle=true;
bool tud_mounted(void){return true;}
bool tud_msc_bot_idle(void){return bot_idle;}
void msc_disk_task(void);
static uint32_t progress_word(const uint8_t *p){
 return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
/* The test observes the same protocol values a running App sends via EP5. */
static uint32_t verify_position(unsigned phase,unsigned total){
 uint8_t reply[18];disk_verify_status(reply);
 assert(progress_word(reply+2)==TARGET_VERIFY);
 assert(progress_word(reply+6)==phase&&progress_word(reply+14)==total);
 return progress_word(reply+10);
}
static void test_full_capacity(unsigned shift){
 const unsigned blocks=DISK_CLUSTERS-1u,len=blocks*512u;
 uint16_t *chain=malloc(blocks*sizeof *chain);uint8_t *payload=malloc(len);
 assert(chain&&payload);
 for(unsigned i=0;i<blocks;i++)chain[i]=(uint16_t)(shift?2u+(i+shift)%blocks:DISK_CLUSTERS-i);
 /* Store the index too so the check can distinguish all sector permutations. */
 begin();
 for(unsigned i=blocks;i--;){
  uint8_t *p=payload+i*512u;
  memset(p,(uint8_t)i,512);p32(p,i);
  assert(disk_write(DATA_LBA+chain[i]-2u,p)==512);
 }
 directory(chain[0],len);fat(chain,blocks,false);
 now+=DROP_QUIET_MS;bot_idle=false;msc_disk_task();
 assert(disk_state()==TARGET_WRITING&&released==0);
 bot_idle=true;msc_disk_task();assert(verify_position(0,2u*MAP_ERASE_BLOCKS)==0);
 /* A host READ(10) while verifying is rejected, and its failed status can
  * remain outstanding indefinitely. No transfer may block the verifier. */
 bot_idle=false;
 assert(!tud_msc_command_ready_cb(0,SCSI_CMD_READ_10));
 assert(sense_key==SCSI_SENSE_NOT_READY&&sense_asc==4&&sense_ascq==7);
 for(unsigned i=0;i<2u*MAP_ERASE_BLOCKS;i++)msc_disk_task();
 assert(verify_position(1,blocks)==0);
 map_page_writes=map_erases=0;
 for(unsigned i=0;i<blocks;i++)msc_disk_task();
 assert(verify_position(2,blocks)==0);
 unsigned build_writes=map_page_writes;
 assert(map_erases==0);
 unsigned pages_per_map=(blocks+127u)/128u;
 /* The rotated inverse chain can split its first page across the wrap. */
 assert(build_writes>=2u*pages_per_map&&build_writes<=2u*pages_per_map+(shift!=0));
 map_page_writes=map_erases=0;
 for(unsigned i=0;i<blocks;i++)msc_disk_task();
 assert(verify_position(3,blocks)==0);
 unsigned compact_writes=map_page_writes,compact_erases=map_erases;
 assert(compact_erases<8u*pages_per_map);
 assert(compact_writes<16u*8u*pages_per_map);
 for(unsigned i=0;i<blocks;i++)msc_disk_task();
 assert(verify_position(4,blocks)==blocks);
 msc_disk_task();assert(disk_state()==TARGET_OK&&released==1&&!disk_busy());
 assert(!memcmp(flash,payload,len));
 assert(disk_crc()==(crc32_update(~0u,payload,len)^~0u));
 printf("PASS: %u bytes with BOT busy, %s%u; map pages build=%u compact=%u, compact erases=%u\n",
        len,shift?"rotation ":"reverse ",shift,build_writes,compact_writes,compact_erases);
 bot_idle=true;free(payload);free(chain);
}
static void test_map_write_failure(void){
 uint16_t chain[15];uint8_t payload[sizeof chain/sizeof chain[0]*512u],b[512];
 for(unsigned i=0;i<15;i++)chain[i]=(uint16_t)(16-i);
 begin();data(chain,15,payload,-1);directory(chain[0],sizeof payload);fat(chain,15,false);
 quiet_check();assert(disk_state()==TARGET_VERIFY);
 fail_map_write=true;finish();fail_map_write=false;
 assert(disk_state()==TARGET_ERROR&&disk_busy()&&released==0&&tud_msc_is_writable_cb(0));
 assert(text_is("YSYX-HFPLINK\r\n\r\nwrite fail !!!\r\nreason: NOR erase/program failed\r\n"));
 uint32_t marker;memcpy(&marker,flash+STATE_ADDR,sizeof marker);
 assert(marker==0x50454E44u);
 assert(!tud_msc_command_ready_cb(0,SCSI_CMD_TEST_UNIT_READY));
 assert(disk_needs_boot_read()&&!tud_msc_command_ready_cb(0,SCSI_CMD_WRITE_10));
 assert(tud_msc_read10_cb(0,0,0,b,512)==512&&!disk_needs_boot_read());
 assert(tud_msc_command_ready_cb(0,SCSI_CMD_WRITE_10));
 data(chain,15,payload,-1);directory(chain[0],sizeof payload);fat(chain,15,false);
 quiet_check();finish();
 assert(disk_state()==TARGET_OK&&!disk_busy()&&released==1&&!memcmp(flash,payload,sizeof payload));
 puts("PASS: streamed write failure reports reason and allows a new complete image after media refresh");
}
static void test_differential_drop(void){
 enum { BLOCKS=32, LENGTH=BLOCKS*512, CHANGE=4096+256+5 };
 static uint8_t payload[LENGTH];
 uint16_t chain[BLOCKS];
 uint8_t sector_bytes[512];
 const unsigned expected_erases[]={0,0,1};
 const unsigned expected_pages[]={0,1,15};
 begin();
 memset(payload,0xa5,sizeof payload);
 memset(payload+4096,0xff,256);
 memcpy(flash,payload,sizeof payload);
 for(unsigned i=0;i<BLOCKS;i++)chain[i]=(uint16_t)(i+2u);
 for(unsigned round=0;round<3;round++){
  payload[CHANGE]=round==1?0xa4:0xa5;
  payload_page_writes=0;
  payload_erases=0;
  for(unsigned i=0;i<BLOCKS;i++){
   assert(disk_write(DATA_LBA+i,payload+i*512u)==512);
  }
  directory(chain[0],sizeof payload);
  fat(chain,BLOCKS,false);
  quiet_check();
  assert(disk_state()==TARGET_VERIFY);
  finish();
  assert(disk_state()==TARGET_OK&&released==round+1u);
  assert(!memcmp(flash,payload,sizeof payload));
  assert(disk_crc()==(crc32_update(~0u,payload,sizeof payload)^~0u));
  assert(payload_erases==expected_erases[round]);
  assert(payload_page_writes==expected_pages[round]);
  assert(disk_take_media_change());
  assert(disk_read(0,sector_bytes)==512&&!disk_needs_boot_read());
 }
 puts("PASS: 16 KiB file drops, data erases/pages: identical 0/0, 1-to-0 0/1, 0-to-1 1/15");
}

static void test_differential_span(void){
 const uint8_t patch[]={0xff,0xa0};
 begin();
 flash[4094]=0x25;
 flash[4095]=0x00;
 flash[4097]=0x34;
 payload_page_writes=0;
 payload_erases=0;
 assert(nor_replace(4095,patch,sizeof patch));
 assert(flash[4094]==0x25&&flash[4095]==0xff);
 assert(flash[4096]==0xa0&&flash[4097]==0x34);
 assert(payload_erases==1&&payload_page_writes==2);
 assert(!nor_replace(NOR_BYTES-1u,patch,sizeof patch));
 assert(payload_erases==1&&payload_page_writes==2);
 puts("PASS: cross-sector difference preserves adjacent bytes and validates bounds");
}
static void test_sector_retry(void){
 const uint8_t data=0xfdu;
 begin();
 flash[9]=0x25;
 flash[4096]=0x37;
 payload_erases=0;
 fail_compare_addr=0;
 compare_misses=1;
 assert(nor_replace(6,&data,1));
 assert(compare_misses==0&&payload_erases==0&&flash[6]==data);

 const uint8_t update=0x7du;
 compare_misses=2;
 assert(nor_replace(6,&update,1));
 assert(compare_misses==0&&payload_erases==1&&flash[6]==update);
 assert(flash[9]==0x25&&flash[4096]==0x37);

 const uint8_t next=0x3du;
 corrupt_program_addr=6;
 assert(nor_replace(6,&next,1));
 assert(corrupt_program_addr==UINT32_MAX&&payload_erases==2);
 assert(flash[6]==next&&flash[9]==0x25&&flash[4096]==0x37);
 fail_compare_addr=UINT32_MAX;
 puts("PASS: read-only retry avoids erasure, sector retry repairs write and preserves neighboring data");
}
static void test_stream_sector_readback(void){
 uint8_t data_block[512],readback[512];
 memset(data_block,0x5a,sizeof data_block);
 begin();
 for(unsigned i=0;i<15;i++)assert(disk_write(DATA_LBA+i,data_block)==512);
 assert(disk_state()==TARGET_WRITING&&disk_busy());
 assert(disk_read(DATA_LBA+14,readback)==512&&!memcmp(readback,data_block,512));
 assert(flash[RECEIVED_BASE+1]&0x40u); /* LBA 14 still in RAM */
 fail_compare_addr=4096;
 compare_misses=2u+NOR_MAX_RETRIES;
 uint32_t erases_before=payload_erases;
 assert(tud_msc_write10_cb(0,DATA_LBA+16,0,data_block,512)<0);
 assert(compare_misses==0&&payload_erases-erases_before==NOR_MAX_RETRIES);
 fail_compare_addr=UINT32_MAX;
 assert(flash[RECEIVED_BASE+1]&0x40u);
 assert(flash[16u*512u]==0xff);
 assert(disk_state()==TARGET_ERROR&&disk_busy()&&released==0);
 assert(tud_msc_is_writable_cb(0)&&text_is("YSYX-HFPLINK\r\n\r\nwrite fail !!!\r\n"));
 puts("PASS: ten failed sector retries leave reception unmarked and stop before the next sector");
 test_sector_retry();
}
static void test_staged_reallocation(void){
 uint8_t boot[512],root[512],b[512],payload[512];
 const uint16_t keep=3;
 begin();
 assert(disk_read(0,boot)==512);
 assert(disk_read(ROOT_LBA,root)==512);
 memcpy(root+64,"SYSTEM~1   ",11);root[75]=0x16;p16(root+90,keep);
 memcpy(root+96,"QA2     BIN",11);root[107]=0x20;p32(root+124,336);
 memset(payload,0x5a,sizeof payload);
 assert(disk_write(DATA_LBA+keep-2u,payload)==512);
 for(unsigned round=0;round<50;round++){
  const uint16_t cluster=10u+round;
  assert(tud_msc_command_ready_cb(0,SCSI_CMD_WRITE_10));
  for(unsigned copy=0;copy<2;copy++){
   uint32_t lba=DISK_RESERVED_SECTORS+copy*FAT_SECTORS;
   assert(disk_read(lba,b)==512);
   p16(b+keep*2u,0xffff);
   if(round)p16(b+(cluster-1u)*2u,0);
   p16(b+cluster*2u,0xffff);
   assert(tud_msc_write10_cb(0,lba,0,b,512)==512);
  }
  p16(root+122,cluster);
  assert(tud_msc_write10_cb(0,ROOT_LBA,0,root,512)==512);
  memset(payload,(int)(0x80u+round),sizeof payload);
  assert(tud_msc_write10_cb(0,DATA_LBA+cluster-2u,0,payload,512)==512);
  assert(disk_state()==(round?TARGET_OK:TARGET_IDLE));
  quiet_check();assert(disk_state()==TARGET_VERIFY);finish();
  assert(disk_state()==TARGET_OK&&released==round+1u);
  assert(!disk_take_media_change()&&!disk_needs_boot_read());
  assert(tud_msc_command_ready_cb(0,SCSI_CMD_WRITE_10));
  assert(!memcmp(flash,payload,336));
  assert(disk_read(ROOT_LBA,b)==512&&!memcmp(root,b,512));
  assert(disk_read(DATA_LBA+cluster-2u,b)==512&&!memcmp(payload,b,512));
  assert(disk_read(DATA_LBA+keep-2u,b)==512&&b[0]==0x5a);
  if(round){
   assert(disk_read(DATA_LBA+cluster-3u,b)==512);
   for(unsigned i=0;i<sizeof b;i++)assert(b[i]==0);
  }
 }
 assert(disk_read(0,b)==512&&!memcmp(boot,b,512));
 puts("PASS: 50 same-name 336B drops with new clusters retain the mounted FAT view");
}
int main(void){
 uint8_t initial[512],b[512];begin();
 memset(flash+META_BASE,0x56,META_BLOCKS*512);flash[OLD_CRC_TABLE]=0;
 assert(disk_read(0,initial)==512 && disk_write(0,initial)==512 && !disk_busy());
 assert(disk_read(ROOT_LBA,initial)==512);memcpy(b,initial,512);b[96]=42;
 assert(disk_write(ROOT_LBA,b)==512&&!disk_busy()&&disk_state()==TARGET_IDLE);
 assert(flash[OLD_CRC_TABLE]==0&&flash[META_BASE]==0x56&&state_erases==0);
 uint8_t host_bg[512]={1,2,3};
 assert(disk_write(DATA_LBA+800,host_bg)==512&&!disk_busy());
 assert(disk_read(DATA_LBA+800,initial)==512&&!memcmp(initial,host_bg,512));
 assert(flash[800u*512u]==0xff);
 for(unsigned i=1;i<10;i++){
  host_bg[0]=(uint8_t)(i+1u);
  assert(disk_write(DATA_LBA+800+i,host_bg)==512&&!disk_busy());
 }
#if ENABLE_EP5_NOR_DIAG
 uint8_t response[32];
 assert(disk_diag_command((const uint8_t[]){0x31,1},2,response)==6&&!response[1]);
 assert(!disk_diag_command((const uint8_t[]){0x32,0,0,0,0},5,response));
 for(unsigned i=0;i<31;i++)assert(!disk_scan_poll(response));
 assert(disk_scan_poll(response)==10&&!response[1]);
 disk_diag_close();
 assert(disk_read(DATA_LBA+809,initial)==512&&!memcmp(initial,host_bg,512));
#endif
 assert(disk_read(ROOT_LBA,initial)==512 && !memcmp(initial,b,512));
 assert(disk_read(DISK_RESERVED_SECTORS,initial)==512 && initial[0]==0xf8 && initial[1]==0xff);
 uint16_t ch[]={1026,2,3000};uint8_t expected[1536];
 now=UINT32_MAX-DROP_QUIET_MS/2u;
 data(ch,3,expected,-1);directory(ch[0],sizeof expected);fat(ch,3,false);
 now+=DROP_QUIET_MS-1u;disk_task(true);
 assert(disk_state()==TARGET_WRITING); /* Sync is not the end of a copy. */
 directory(ch[0],sizeof expected); /* Late metadata restarts the quiet window. */
 now+=DROP_QUIET_MS-1u;disk_task(false);assert(disk_state()==TARGET_WRITING);
 ++now;disk_task(false);assert(disk_state()==TARGET_VERIFY);
 finish();assert(disk_state()==TARGET_OK && !memcmp(expected,flash,sizeof expected));
 assert(flash[809u*512u]==10);
 const char *success_text="YSYX-HFPLINK\r\n\r\nwrite successful !!!\r\n";
 const char *failure_text="YSYX-HFPLINK\r\n\r\nwrite fail !!!\r\n";
 assert(text_is(success_text)&&tud_msc_is_writable_cb(0)&&!disk_busy());
 assert(disk_take_media_change()&&!disk_take_media_change()&&disk_needs_boot_read());
 assert(disk_read(ROOT_LBA,b)==512&&!memcmp(b+32,"STATE   TXT",11));
 assert(disk_read(DATA_LBA+DISK_CLUSTERS-1,b)==512);
 assert(disk_write(DATA_LBA,expected)<0&&!memcmp(expected,flash,sizeof expected));
 uint32_t committed_crc=disk_crc();
 disk_init();assert(tud_msc_is_writable_cb(0)&&text_is(success_text)&&disk_crc()==committed_crc);
 begin();assert(text_is("YSYX-HFPLINK\r\n\r\nCopy one raw image to this disk (any name or extension).\r\n"));
 assert(disk_read(ROOT_LBA,initial)==512);
 assert(disk_write(DISK_BLOCKS-1,expected)==512&&!disk_busy());
 data(ch,3,expected,-1);directory(ch[0],sizeof expected);fat(ch,3,false);
 quiet_check();assert(disk_state()==TARGET_VERIFY);
 for(unsigned i=0;i<3;i++)disk_task(false); /* Write the staged payload before readback. */
 flash[0]^=1;
 finish();assert(disk_state()==TARGET_ERROR&&text_is(failure_text));
 assert(text_is("YSYX-HFPLINK\r\n\r\nwrite fail !!!\r\nreason: CRC mismatch\r\n"));
 assert(tud_msc_is_writable_cb(0)&&disk_busy()&&released==0&&!disk_take_media_change());
 assert(disk_read(ROOT_LBA,b)==512&&!memcmp(b,"U1_APP  BIN",11));
 assert(disk_read(DATA_LBA+ch[0]-2,b)==512&&!memcmp(b,expected,512));
 uint32_t marker;memcpy(&marker,flash+STATE_ADDR,4);assert(marker==0x50454E44u);
 assert(tud_msc_command_ready_cb(0,SCSI_CMD_WRITE_10));
 unsigned erases=state_erases;
 data(ch,3,expected,1);quiet_check();
 assert(state_erases==erases&&disk_busy()&&released==0&&text_is(failure_text));
 assert(tud_msc_write10_cb(0,DATA_LBA+ch[1]-2,0,expected+512,512)==512);
 quiet_check();finish();
 assert(text_is(success_text)&&released==1&&!memcmp(flash,expected,sizeof expected));
 puts("PASS: staged CRC failure stays writable, partial overwrite is held, complete retry releases U1");
 begin();data(ch,3,expected,-1);directory(ch[0],sizeof expected);fat(ch,3,false);
 quiet_check();fault=true;finish();
 assert(disk_state()==TARGET_ERROR&&text_is(failure_text)&&tud_msc_is_writable_cb(0)&&released==0);
 begin();data(ch,3,expected,-1);directory(ch[0],sizeof expected);fat(ch,3,false);
 quiet_check();fail_commit_marker=true;finish();fail_commit_marker=false;
 assert(disk_state()==TARGET_ERROR&&text_is(failure_text)&&released==0);
 assert(text_is("YSYX-HFPLINK\r\n\r\nwrite fail !!!\r\nreason: NOR page program failed\r\n"));
 /* Model power loss just after the primary sector was erased. */
 memset(flash+STATE_ADDR,0xff,4096);
 disk_init();assert(disk_busy()&&text_is(failure_text)&&released==0);
 assert(text_is("YSYX-HFPLINK\r\n\r\nwrite fail !!!\r\nreason: Previous burn failed or was interrupted\r\n"));
 /* A Windows root may include metadata, a long-name slot and ordinary files. */
 const uint16_t one[]={7};
 for(unsigned trial=0;trial<2;trial++){
  begin();
  memset(b,0,sizeof b);
  memcpy(b,"YSYX-HFPLNK",11);b[11]=0x08;
  memcpy(b+32,"STATE   TXT",11);b[43]=1;p32(b+60,128);
  memcpy(b+64,"SYSTEM~1   ",11);b[75]=0x16;
  memcpy(b+96,"DESKTOP INI",11);b[107]=0x06;p32(b+124,76);
  b[128]=0x41;b[139]=0x0f;
  memcpy(b+160,trial?"PAYLOAD    ":"HELLO   BIN",11);b[171]=0x20;
  p16(b+186,one[0]);p32(b+188,336);
  if(trial){memcpy(b+192,"SECOND     ",11);b[203]=0x20;p16(b+218,one[0]);p32(b+220,336);}
  /* Directory alone must not commit until the payload and FAT arrive. */
  assert(disk_write(ROOT_LBA,b)==512);
  quiet_check();assert(disk_state()==TARGET_IDLE&&!disk_busy()&&released==0);
  data(one,1,expected,-1);fat(one,1,false);
  quiet_check();
  if(trial){
   assert(disk_state()==TARGET_IDLE&&!disk_busy()&&released==0);
   b[192]=0xe5;assert(disk_write(ROOT_LBA,b)==512);quiet_check();
  }
  assert(disk_state()==TARGET_VERIFY);finish();
  assert(disk_state()==TARGET_OK&&released==1&&!memcmp(flash,expected,336));
  assert(disk_crc()==(crc32_update(~0u,expected,336)^~0u));
 }
 /* Same mount, unchanged directory and FAT: overwrite only the data sector. */
 begin();
 assert(disk_read(0,initial)==512);
 uint8_t boot[512],root[512],old_data[512],fat0[512];memcpy(boot,initial,512);
 directory(one[0],336);fat(one,1,false);data(one,1,expected,-1);
 assert(disk_read(ROOT_LBA,root)==512);
 assert(disk_read(DISK_RESERVED_SECTORS,fat0)==512);
 quiet_check();assert(disk_state()==TARGET_VERIFY&&tud_msc_is_writable_cb(0));
 assert(!tud_msc_command_ready_cb(0,SCSI_CMD_WRITE_10));
 assert(sense_key==SCSI_SENSE_NOT_READY&&sense_asc==4&&sense_ascq==7);
 assert(!tud_msc_command_ready_cb(0,SCSI_CMD_READ_10));
 assert(disk_write(DATA_LBA,expected)<0&&disk_read(DATA_LBA,initial)<0);
 finish();assert(disk_state()==TARGET_OK&&released==1&&text_is(success_text));
 assert(!disk_take_media_change()&&!disk_needs_boot_read()&&tud_msc_is_writable_cb(0));
 assert(disk_read(0,initial)==512&&!memcmp(initial,boot,512));
 assert(disk_read(ROOT_LBA,b)==512&&!memcmp(b,root,512));
 assert(disk_read(DISK_RESERVED_SECTORS,b)==512&&!memcmp(b,fat0,512));
 assert(disk_read(DATA_LBA+one[0]-2u,old_data)==512&&!memcmp(old_data,expected,512));
 uint32_t first_crc=disk_crc();
 /* Repeated root/FAT writes without new payload must not reprogram. */
 assert(disk_write(ROOT_LBA,root)==512&&disk_write(DISK_RESERVED_SECTORS,fat0)==512);
 quiet_check();assert(disk_state()==TARGET_OK&&!disk_busy()&&released==1);
 expected[0]^=0x5a;
 assert(tud_msc_command_ready_cb(0,SCSI_CMD_WRITE_10));
 assert(tud_msc_write10_cb(0,DATA_LBA+one[0]-2u,0,expected,512)==512);
 quiet_check();assert(disk_state()==TARGET_VERIFY);finish();
 assert(disk_state()==TARGET_OK&&released==2&&disk_crc()!=first_crc);
 assert(!disk_take_media_change()&&!disk_needs_boot_read()&&!disk_busy());
 assert(!memcmp(flash,expected,336));
 assert(disk_read(ROOT_LBA,b)==512&&!memcmp(b,root,512));
 assert(disk_read(DATA_LBA+one[0]-2u,old_data)==512&&!memcmp(old_data,expected,512));

 /* A second file coexists with the overwritten file. A pause with one
  * missing block must not program the old file or combine the two. */
 const uint16_t next[]={12,18};
 p16(root+26,one[0]);memcpy(root+32,"SECOND  BIN",11);root[43]=0x20;
 p16(root+58,next[0]);p32(root+60,713);
 assert(disk_write(ROOT_LBA,root)==512);
 for(unsigned copy=0;copy<2;copy++){
  uint32_t lba=DISK_RESERVED_SECTORS+copy*FAT_SECTORS;
  assert(disk_read(lba,b)==512);p16(b+next[0]*2,next[1]);p16(b+next[1]*2,0xffff);
  assert(disk_write(lba,b)==512);
 }
 data(next,2,expected,1);
 quiet_check();assert(disk_state()==TARGET_OK&&released==2&&!disk_busy());
 assert(disk_write(DATA_LBA+next[1]-2u,expected+512)==512);
 quiet_check();assert(disk_state()==TARGET_VERIFY);finish();
 assert(disk_state()==TARGET_OK&&released==3&&!memcmp(flash,expected,713));
 assert(disk_crc()==(crc32_update(~0u,expected,713)^~0u));
 assert(disk_read(DATA_LBA+one[0]-2u,b)==512&&!memcmp(b,old_data,512));
 assert(disk_read(ROOT_LBA,b)==512&&!memcmp(b,root,512)&&!disk_take_media_change());
 /* An in-place overwrite of a multi-sector file must receive every sector
  * again, even though the complete old file is still readable. */
 uint32_t second_crc=disk_crc();
 expected[4]^=0xa6;expected[521]^=0x37;
 assert(disk_write(DATA_LBA+next[0]-2u,expected)==512);
 quiet_check();assert(disk_state()==TARGET_OK&&!disk_busy()&&released==3&&disk_crc()==second_crc);
 assert(disk_write(DATA_LBA+next[1]-2u,expected+512)==512);
 quiet_check();assert(disk_state()==TARGET_VERIFY);finish();
 assert(disk_state()==TARGET_OK&&released==4&&disk_crc()!=second_crc&&!memcmp(flash,expected,713));
 assert(!disk_take_media_change()&&disk_read(ROOT_LBA,b)==512&&!memcmp(b,root,512));

 /* Spill while the prior files remain in the root. They remain readable
  * in the spilled view but do not count as newly received sectors. */
 uint16_t large[15];uint8_t large_data[sizeof large/sizeof large[0]*512u];
 for(unsigned i=0;i<15;i++)large[i]=(uint16_t)(70u+i);
 data(large,15,large_data,0);
 assert(disk_state()==TARGET_WRITING&&disk_busy());
 assert(disk_read(DATA_LBA+one[0]-2u,b)==512&&!memcmp(b,old_data,512));
 memcpy(root+64,"LARGE   BIN",11);root[75]=0x20;p16(root+90,large[0]);p32(root+92,sizeof large_data);
 assert(disk_write(ROOT_LBA,root)==512);
 for(unsigned copy=0;copy<2;copy++){
  uint32_t lba=DISK_RESERVED_SECTORS+copy*FAT_SECTORS;
  assert(disk_read(lba,b)==512);
  for(unsigned i=0;i<15;i++)p16(b+large[i]*2,i+1<15?large[i+1]:0xffff);
  assert(disk_write(lba,b)==512);
 }
 quiet_check();assert(disk_state()==TARGET_WRITING&&released==4);
 assert(disk_write(DATA_LBA+large[0]-2u,large_data)==512);
 quiet_check();assert(disk_state()==TARGET_VERIFY);finish();
 assert(disk_state()==TARGET_OK&&released==5&&!memcmp(flash,large_data,sizeof large_data));
 assert(disk_needs_boot_read()&&disk_write(ROOT_LBA,b)<0);
 assert(!tud_msc_command_ready_cb(0,SCSI_CMD_TEST_UNIT_READY));
 assert(sense_key==SCSI_SENSE_UNIT_ATTENTION&&sense_asc==0x28&&sense_ascq==0);
 assert(!tud_msc_command_ready_cb(0,SCSI_CMD_WRITE_10));
 assert(tud_msc_read10_cb(0,0,0,b,512)==512&&!disk_needs_boot_read()&&memcmp(boot,b,512));
 assert(tud_msc_command_ready_cb(0,SCSI_CMD_WRITE_10));
 assert(disk_read(ROOT_LBA,b)==512&&!memcmp(b+32,"STATE   TXT",11)&&b[64]==0);
 test_staged_reallocation();
 test_full_capacity(0);
 test_full_capacity(257);
 test_map_write_failure();
 test_differential_drop();
 test_differential_span();
 test_stream_sector_readback();
 puts("PASS: quiet deadline, retained FAT, in-place overwrite, new file, spill, full capacity and failure hold");
}
