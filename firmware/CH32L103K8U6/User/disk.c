#include "project.h"
#include <string.h>
/* FAT16 firmware drop volume. Data initially follows physical cluster order.
 * At commit a bounded-memory permutation compacts arbitrary FAT chains to
 * target offset zero. No complete backup image or FAT bytes enter the output. */
/* Receive bitmap lives in NOR: erased bit = missing, cleared bit = received.
 * This keeps RAM independent of the exported 16 MiB disk capacity. */
static uint8_t displaced[512];
static uint8_t sector[512];
static target_state_t state;
static uint32_t last_write,final_crc;
static bool receive_dirty;
static bool owned,probe_ok,hold;
/* Session runs on the TinyUSB task thread, never in an interrupt. */
enum { MAINT_NONE, MAINT_READ, MAINT_WRITE, MAINT_RESTORE, MAINT_UPGRADE };
static uint8_t diag_mode;
static uint32_t diag_at,diag_last;
bool disk_diag_active(void){return diag_mode!=0;}
bool disk_upgrade_pending(void){return diag_mode==MAINT_UPGRADE;}
/* Verification advances one erase/sector per main-loop turn so that a large
 * fragmented file cannot monopolize USB for the whole compaction operation. */
static struct {uint32_t length,blocks,index,crc,expected;uint16_t cluster;uint8_t phase;} verify;
enum { MAP_CLEAR, MAP_BUILD, COMPACT, READBACK, COMMIT, STAGED_COPY };
static uint32_t get32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static uint16_t get16(const uint8_t *p){return p[0]|(uint16_t)p[1]<<8;}
static void put16(uint8_t *p,uint16_t v){p[0]=v;p[1]=v>>8;}
static void put32(uint8_t *p,uint32_t v){for(int i=0;i<4;i++)p[i]=v>>(8*i);}
/* STATE.TXT is generated in RAM; keep the volume present and report the result.
 * Same texts and visibility as the pinned HFPLINK example. */
static const char info_text[]=
 "YSYX-HFPLINK\r\n"
 "\r\n"
 "Copy one raw image to this disk (any name or extension).\r\n"
 "Do not unplug during programming.\r\n";
static const char succ_text[]=
 "YSYX-HFPLINK\r\n"
 "\r\n"
 "write successful !!!\r\n";
static const char fail_text[]=
 "YSYX-HFPLINK\r\n"
 "\r\n"
 "write fail !!!\r\n";
typedef enum {
 DROP_NO_ERROR, DROP_NOR_PROBE, DROP_NOR_ERASE, DROP_NOR_WRITE,
 DROP_NOR_UPDATE, DROP_CRC, DROP_LAYOUT, DROP_COMMIT, DROP_INTERRUPTED
} drop_error_t;
static const char *const failure_reasons[]={
 [DROP_NOR_PROBE]="NOR detection failed",
 [DROP_NOR_ERASE]="NOR erase failed",
 [DROP_NOR_WRITE]="NOR page program failed",
 [DROP_NOR_UPDATE]="NOR erase/program failed",
 [DROP_CRC]="CRC mismatch",
 [DROP_LAYOUT]="FAT or block map invalid",
 [DROP_COMMIT]="NOR commit record verification failed",
 [DROP_INTERRUPTED]="Previous burn failed or was interrupted"
};
static drop_error_t drop_error;
static uint32_t failure_count;
#define DROP_PENDING 0x50454E44u
#define DROP_DONE    0x444F4E45u
#define DROP_FAILED  0x494C4146u
/* Extra word after the existing success record. Failures preserve PEND. */
#define DROP_FAILURE_ADDR (STATE_ADDR+12u)
/* This sector stays armed while the primary record is erased and replaced. */
#define DROP_GUARD_ADDR (STATE_ADDR+4096u)
_Static_assert(DROP_GUARD_ADDR+4096u<=SOURCE_MAP,"drop guard overlaps source map");
#define STATE_TEXT_LEN (sizeof(info_text)-1u)
static bool media_changed,need_boot_read;
static uint32_t media_generation;
static const char *state_text=info_text;
#if ENABLE_EP5_NOR_DIAG
static uint32_t startup_drop_marker;
uint32_t disk_startup_drop_marker(void){return startup_drop_marker;}
#endif
/* Keep ordinary mount traffic away from the target's boot flash. */
#define STAGE_EXTRA 6u
#define STAGE_SLOTS (STAGE_EXTRA+8u)
static uint16_t staged_lba[STAGE_SLOTS];
static uint8_t staged_extra[STAGE_EXTRA][512];
static uint8_t block_buf[4096];
static uint8_t *staged_data(unsigned i){
 return i<STAGE_EXTRA?staged_extra[i]:block_buf+(i-STAGE_EXTRA)*512u;
}
static unsigned staged_count;
static uint16_t staged_written;
static uint16_t carried_lba[STAGE_SLOTS];
static unsigned carried_count;
_Static_assert(STAGE_SLOTS<=16u,"staged write mask size");
static unsigned staged_slot(uint32_t lba){
 for(unsigned i=0;i<staged_count;i++)if(staged_lba[i]==lba)return i;
 return staged_count;
}
/* Long names still have a FAT short entry containing the file's extent. */
static bool is_image_entry(const uint8_t *entry){
 return entry[0]&&entry[0]!=0xe5&&entry[0]!='.'&&!(entry[11]&0x1eu)&&
        memcmp(entry,"STATE   TXT",11)!=0&&get32(entry+28)!=0;
}
static bool carried_data(uint32_t lba){
 for(unsigned i=0;i<carried_count;i++)if(carried_lba[i]==lba)return true;
 return false;
}
#define STATE_CLUSTER  (DISK_CLUSTERS+1u)
#define STATE_SECTOR   (DATA_LBA+STATE_CLUSTER-2u) /* == DISK_BLOCKS-1 */
_Static_assert(sizeof info_text<=512u&&sizeof succ_text<=512u&&sizeof fail_text<=512u,"STATE.TXT must fit one cluster");
_Static_assert(DATA_LBA+STATE_CLUSTER-2u==DISK_BLOCKS-1u,"state sector is the last one");
/* Eight 512-byte LBAs share one 4 KiB NOR sector and one receive bitmap byte.
 * A bit is cleared on flash only after the sector matches this RAM buffer. */
static uint32_t block_base;
static bool block_active;
static uint8_t block_dirty;
static void block_reset(void){block_active=false;block_dirty=0;}
static bool mark_received(uint32_t addr,uint8_t mask){
 uint32_t bitmap_addr=RECEIVED_BASE+addr/4096u;
 uint8_t before;
 nor_read(bitmap_addr,&before,1);
 uint8_t after=before&~mask;
 return after==before||nor_write(bitmap_addr,&after,1);
}
static bool flush_block(void){
 if(!block_active||!block_dirty)return true;
 if(!nor_replace(block_base,block_buf,sizeof block_buf)||
    !mark_received(block_base,block_dirty))return false;
 block_dirty=0;
 return true;
}
/* MSC and EP5 share the task context; finish a buffered sector before
 * handing its scratch space to verification or maintenance. */
static bool checkpoint_msc(void){
 if(!flush_block())return false;
 block_reset();
 return true;
}
bool disk_begin_upgrade(void){
 if(diag_mode||!checkpoint_msc())return false;
 diag_last=board_millis();
 diag_mode=MAINT_UPGRADE;
 return true;
}
static void initial_sector(uint32_t lba,uint8_t *p){
 memset(p,0,512);
 if(lba==0){p[0]=0xEB;p[1]=0x3C;p[2]=0x90;memcpy(p+3,"YSYX-HFP",8);put16(p+11,512);p[13]=1;p[16]=2;put16(p+17,64);
 put16(p+14,DISK_RESERVED_SECTORS);put16(p+19,DISK_BLOCKS);p[21]=0xF8;put16(p+22,FAT_SECTORS);put16(p+24,32);put16(p+26,64);p[36]=0x80;p[38]=0x29;put32(p+39,0x203F6u+media_generation);memcpy(p+43,"YSYX-HFPLNK",11);memcpy(p+54,"FAT16   ",8);p[510]=0x55;p[511]=0xAA;}
 else if(lba>=DISK_RESERVED_SECTORS&&lba<DISK_RESERVED_SECTORS+2u*FAT_SECTORS){
  /* 两张 FAT 必须一致：入口 0/1 保留，STATE.TXT 占最后一个簇（链尾）。 */
  uint32_t e0=((lba-DISK_RESERVED_SECTORS)%FAT_SECTORS)*256u;
  for(uint32_t e=e0;e<e0+256u;e++)put16(p+(e-e0)*2,e==0?0xFFF8:(e==1||e==STATE_CLUSTER)?0xFFFF:0);
 }
 else if(lba==ROOT_LBA){
  memcpy(p,"YSYX-HFPLNK",11);p[11]=8;
  uint8_t *e=p+32;memcpy(e,"STATE   TXT",11);e[11]=0x01;put16(e+26,STATE_CLUSTER);put32(e+28,STATE_TEXT_LEN);
 }
}
static uint32_t meta_address(uint32_t lba){return META_BASE+(lba?lba-DISK_RESERVED_SECTORS+1u:0u)*512u;}
/* A fresh drop volume has deterministic metadata. Only expose NOR sectors
 * written in this session. Old NOR contents may belong to an earlier drop. */
static uint8_t meta_written[(META_BLOCKS+7u)/8u];
static bool has_bit(const uint8_t *bits,unsigned i){return (bits[i/8]&(1u<<(i%8)))!=0;}
static void set_bit(uint8_t *bits,unsigned i){bits[i/8]|=(uint8_t)(1u<<(i%8));}
static void read_meta(uint32_t lba,uint8_t *out){
 if(!owned){
  unsigned slot=staged_slot(lba);
  if(slot<staged_count)memcpy(out,staged_data(slot),512);
  else initial_sector(lba,out);
  return;
 }
 uint32_t a=meta_address(lba);
 if(has_bit(meta_written,(a-META_BASE)/512u))nor_read(a,out,512);
 else initial_sector(lba,out);
}
bool disk_needs_boot_read(void){return need_boot_read;}
bool disk_take_media_change(void){
 bool changed=media_changed;
 media_changed=false;
 return changed;
}
static uint8_t received_byte(uint32_t s){uint8_t b;nor_read(RECEIVED_BASE+(s>>3),&b,1);return b;}
/* The previous FAT chain no longer describes the compacted NOR image. */
static void clear_receive_session(void){
 block_reset();staged_count=0;staged_written=0;carried_count=0;receive_dirty=false;
 memset(meta_written,0,sizeof meta_written);
 memset(&verify,0,sizeof verify);
}
void disk_init(void){
 state=TARGET_IDLE;owned=false;media_changed=false;need_boot_read=false;final_crc=0;
 media_generation=0;clear_receive_session();
 target_acquire();probe_ok=nor_probe();
 uint32_t record[4]={0};
 uint32_t guard=UINT32_MAX;
 if(probe_ok){
  nor_read(STATE_ADDR,record,sizeof record);
  nor_read(DROP_GUARD_ADDR,&guard,sizeof guard);
 }
#if ENABLE_EP5_NOR_DIAG
 startup_drop_marker=record[0];
#endif
 bool done=record[0]==DROP_DONE&&record[1]>0&&record[1]<=TARGET_MAX_BYTES-512u;
 bool blank=record[0]==UINT32_MAX&&record[1]==UINT32_MAX&&
            record[2]==UINT32_MAX&&record[3]==UINT32_MAX;
 hold=!probe_ok||guard!=UINT32_MAX||record[3]==DROP_FAILED||(!blank&&!done);
 drop_error=!probe_ok?DROP_NOR_PROBE:hold?DROP_INTERRUPTED:DROP_NO_ERROR;
 state_text=hold?fail_text:done?succ_text:info_text;
 if(!hold&&done)final_crc=record[2];
 if(!hold)target_release_idle();
}
static void drop_failed(drop_error_t reason){
 const bool refresh=owned&&!staged_count;
 state=TARGET_ERROR;
 state_text=fail_text;
 hold=true;
 drop_error=reason;
 ++failure_count;
 final_crc=0;
 if(owned&&probe_ok){
  const uint32_t failure=DROP_FAILED;
  /* Do not erase the record or the image while reporting failure. */
  uint32_t saved;
  nor_read(DROP_FAILURE_ADDR,&saved,sizeof saved);
  if(saved==UINT32_MAX)(void)nor_write(DROP_FAILURE_ADDR,&failure,sizeof failure);
 }
 owned=false;
 if(refresh){
  clear_receive_session();
  ++media_generation;
  media_changed=true;
  need_boot_read=true;
 }else{
  /* A wholly staged view is still valid. Only freshly received bytes
   * may count toward the next candidate, including an in-place overwrite. */
  block_reset();
  staged_written=0;
  carried_count=0;
  receive_dirty=false;
 }
}
static bool begin_program(void){
 target_acquire();owned=true;hold=true;probe_ok=nor_probe();
 if(!probe_ok){drop_failed(DROP_NOR_PROBE);return false;}
 uint32_t previous;
 nor_read(STATE_ADDR,&previous,sizeof previous);
 const uint32_t pending=DROP_PENDING;
 uint32_t guard;
 nor_read(DROP_GUARD_ADDR,&guard,sizeof guard);
 if(guard!=0){
  const uint32_t armed=0;
  if(!nor_write(DROP_GUARD_ADDR,&armed,sizeof armed)){drop_failed(DROP_NOR_WRITE);return false;}
  nor_read(DROP_GUARD_ADDR,&guard,sizeof guard);
  if(guard!=0){drop_failed(DROP_COMMIT);return false;}
 }
 /* Keep an existing pending marker across retries. */
 if(previous==pending)return true;
 if(!nor_erase(STATE_ADDR)){drop_failed(DROP_NOR_ERASE);return false;}
 if(!nor_write(STATE_ADDR,&pending,sizeof pending)){drop_failed(DROP_NOR_WRITE);return false;}
 uint32_t check;
 nor_read(STATE_ADDR,&check,sizeof check);
 if(check!=pending){drop_failed(DROP_COMMIT);return false;}
 return true;
}
static bool acquire(void){
 if(!begin_program())return false;
 memset(meta_written,0,sizeof meta_written);
 if(!nor_erase_range(RECEIVED_BASE,(DISK_CLUSTERS+7u)/8u)){
  drop_failed(DROP_NOR_ERASE);return false;
 }
 return true;
}
/* Boot only releases a previously committed external image. A pending marker
 * deliberately leaves U1 reset after an interrupted target update. */
bool disk_busy(void){return disk_diag_active()||hold||(owned&&state!=TARGET_OK);}
target_state_t disk_state(void){return state;}
uint32_t disk_crc(void){return final_crc;}
int disk_read(uint32_t lba,void *p){
 if(disk_diag_active()||state==TARGET_VERIFY||lba>=DISK_BLOCKS)return -1;
 if(lba==0&&!media_changed)need_boot_read=false;
 if(lba==STATE_SECTOR){
  memset(p,0,512);memset(p,' ',STATE_TEXT_LEN);
  size_t used=strlen(state_text);
  memcpy(p,state_text,used);
  if(state_text==fail_text&&drop_error!=DROP_NO_ERROR){
   const char *reason=failure_reasons[drop_error];
   static const char prefix[]="reason: ";
   const size_t reason_len=strlen(reason);
   if(used+sizeof prefix-1u+reason_len+2u<=STATE_TEXT_LEN){
    uint8_t *out=(uint8_t *)p+used;
    memcpy(out,prefix,sizeof prefix-1u);out+=sizeof prefix-1u;
    memcpy(out,reason,reason_len);out+=reason_len;
    memcpy(out,"\r\n",2);
   }
  }
  return 512;
 }
 if(!owned){
  unsigned slot=staged_slot(lba);
  if(slot<staged_count){memcpy(p,staged_data(slot),512);return 512;}
 }
 if(!owned||state==TARGET_OK){initial_sector(lba,p);return 512;}
 if(!probe_ok)return -1;
 if(lba&&lba<DISK_RESERVED_SECTORS)memset(p,0,512);
 else if(lba<DATA_LBA)read_meta(lba,p);
 else {uint32_t a=(lba-DATA_LBA)*512;
  unsigned s=(lba-DATA_LBA);
  uint8_t mask=(uint8_t)(1u<<(s&7u));
  bool cached=block_active&&(a&~4095u)==block_base;
  if(cached&&(block_dirty&mask))memcpy(p,block_buf+(a-block_base),512);
  else if((received_byte(s)&mask)&&!carried_data(lba))memset(p,0,512);
  else nor_read(a,p,512);
 }
 return 512;
}
static bool write_meta(uint32_t lba,const void *p){
 uint32_t a=meta_address(lba);
 if(!nor_replace(a,p,512))return false;
 set_bit(meta_written,(a-META_BASE)/512u);return true;
}
static int write_owned(uint32_t lba,const void *p){
 state=TARGET_WRITING;
 if(drop_error==DROP_NO_ERROR)state_text=info_text;
 if(lba<DATA_LBA){if(!write_meta(lba,p))goto error;goto accepted;}
 uint32_t a=(lba-DATA_LBA)*512u,base=a&~4095u;
 if(!block_active||block_base!=base){
  if(!flush_block())goto error;
  nor_read(base,block_buf,sizeof block_buf);
  block_base=base;block_active=true;
 }
 memcpy(block_buf+(a-base),p,512);
 block_dirty|=(uint8_t)(1u<<((a-base)/512u));
 if(block_dirty==UINT8_MAX&&!flush_block())goto error;
accepted:
 last_write=board_millis();receive_dirty=true;
 return 512;
error: drop_failed(DROP_NOR_UPDATE);return -1;
}
int disk_write(uint32_t lba,const void *p){
 if(disk_diag_active()||state==TARGET_VERIFY||need_boot_read||lba>=DISK_BLOCKS)return -1;
 if(lba==STATE_SECTOR||(lba&&lba<DISK_RESERVED_SECTORS))return 512;
 if(owned)return write_owned(lba,p);

 unsigned slot=staged_slot(lba);
 if(slot==staged_count&&lba<DATA_LBA){
  initial_sector(lba,sector);
  if(!memcmp(sector,p,512))return 512;
 }
 if(slot<STAGE_SLOTS){
  staged_lba[slot]=(uint16_t)lba;
  memcpy(staged_data(slot),p,512);
  staged_written|=(uint16_t)(1u<<slot);
  if(slot==staged_count)staged_count++;
  last_write=board_millis();receive_dirty=true;
  return 512;
 }

 /* Spill the virtual disk to NOR. Replay old sectors for reads, but do not
  * count them as new payload for this burn. Keep block_buf intact until replay ends. */
 if(!acquire())return -1;
 carried_count=0;
 for(unsigned i=0;i<staged_count;i++){
  uint32_t s=staged_lba[i];
  const void *saved=staged_data(i);
  if(s<DATA_LBA){if(!write_meta(s,saved))goto error;continue;}
  uint32_t addr=(s-DATA_LBA)*512u;
  if(!nor_replace(addr,saved,512))goto error;
  if(staged_written&(1u<<i)){
   if(!mark_received(addr,(uint8_t)(1u<<((s-DATA_LBA)&7u))))goto error;
  }
  else carried_lba[carried_count++]=(uint16_t)s;
 }
 staged_count=0;staged_written=0;
 return write_owned(lba,p);
error: drop_failed(DROP_NOR_UPDATE);return -1;
}
/* Reception is checkpointed. Use separate page sets for both maps so
 * compaction can alternate between the current index and the displaced one. */
enum { MAP_CACHE_PAGE=256u, MAP_WAYS=4u, MAP_SOURCE=0, MAP_INVERSE=1 };
static struct {uint32_t page;bool valid,dirty;} map_cache[2u*MAP_WAYS];
static uint8_t map_victim[2];
static uint8_t *map_cache_data(unsigned slot){return block_buf+slot*MAP_CACHE_PAGE;}
static bool map_flush(unsigned slot){
 if(!map_cache[slot].dirty)return true;
 uint32_t page=map_cache[slot].page;
 const uint8_t *data=map_cache_data(slot);
 bool ok=verify.phase==MAP_BUILD?nor_write(page,data,MAP_CACHE_PAGE):
                               nor_replace(page,data,MAP_CACHE_PAGE);
 if(ok)map_cache[slot].dirty=false;
 return ok;
}
static unsigned map_entry(unsigned map,uint16_t i){
 uint32_t address=(map==MAP_INVERSE?INVERSE_MAP:SOURCE_MAP)+(uint32_t)i*2u;
 uint32_t page=address&~(MAP_CACHE_PAGE-1u);
 unsigned first=map*MAP_WAYS,limit=first+MAP_WAYS;
 for(unsigned slot=first;slot<limit;slot++){
  if(map_cache[slot].valid&&map_cache[slot].page==page)return slot;
 }
 unsigned slot=first+map_victim[map];
 if(!map_flush(slot))return 2u*MAP_WAYS;
 map_victim[map]=(map_victim[map]+1u)%MAP_WAYS;
 nor_read(page,map_cache_data(slot),MAP_CACHE_PAGE);
 map_cache[slot].page=page;map_cache[slot].valid=true;
 return slot;
}
static bool map_get(unsigned map,uint16_t i,uint16_t *value){
 unsigned slot=map_entry(map,i);
 if(slot==2u*MAP_WAYS)return false;
 *value=get16(map_cache_data(slot)+((uint32_t)i*2u&(MAP_CACHE_PAGE-1u)));return true;
}
static bool map_set(unsigned map,uint16_t i,uint16_t value){
 unsigned slot=map_entry(map,i);
 if(slot==2u*MAP_WAYS)return false;
 uint8_t *entry=map_cache_data(slot)+((uint32_t)i*2u&(MAP_CACHE_PAGE-1u));
 if(get16(entry)!=value){put16(entry,value);map_cache[slot].dirty=true;}
 return true;
}
static bool map_flush_all(void){
 for(unsigned slot=0;slot<2u*MAP_WAYS;slot++)if(!map_flush(slot))return false;
 return true;
}
_Static_assert(2u*MAP_WAYS*MAP_CACHE_PAGE<=sizeof block_buf,"map cache storage");
static uint16_t fat_entry(uint16_t c,unsigned copy){
 uint32_t lba=DISK_RESERVED_SECTORS+copy*FAT_SECTORS+c/256u;
 if(!owned){
  unsigned slot=staged_slot(lba);
  return slot<staged_count?get16(staged_data(slot)+(c%256u)*2u):0;
 }
 uint32_t a=meta_address(lba);
 if(!has_bit(meta_written,(a-META_BASE)/512u))return c==STATE_CLUSTER?0xffff:0;
 uint8_t b[2];nor_read(a+(c%256u)*2u,b,2);return get16(b);
}
static uint16_t fat_next(uint16_t c){uint16_t a=fat_entry(c,0);return a==fat_entry(c,1)?a:0;}
/* Keep the mounted FAT view after a small drop. Linux may allocate a new
 * cluster on every overwrite, so retire old payload slots for freed clusters. */
static void reclaim_staged_free_clusters(void){
 uint16_t reclaim=0;
 for(unsigned i=0;i<staged_count;i++){
  uint32_t lba=staged_lba[i];
  if(lba<DATA_LBA||(staged_written&(1u<<i)))continue;
  uint16_t cluster=(uint16_t)(lba-DATA_LBA+2u);
  if(fat_entry(cluster,0)==0&&fat_entry(cluster,1)==0)reclaim|=(uint16_t)(1u<<i);
 }
 unsigned kept=0;
 for(unsigned i=0;i<staged_count;i++){
  if(reclaim&(1u<<i))continue;
  if(kept!=i){
   staged_lba[kept]=staged_lba[i];
   memcpy(staged_data(kept),staged_data(i),512);
  }
  ++kept;
 }
 staged_count=kept;
}
static bool chain_received(uint16_t cluster,uint32_t length){
 uint32_t blocks=(length+511u)/512u;
 for(uint32_t i=0;i<blocks;i++){
  if(cluster<2||cluster>=STATE_CLUSTER)return false;
  unsigned s=cluster-2u;
  if(owned){if(received_byte(s)&(1u<<(s&7u)))return false;}
  else{
   unsigned slot=staged_slot(DATA_LBA+s);
   if(slot==staged_count||!(staged_written&(1u<<slot)))return false;
  }
  cluster=fat_next(cluster);
 }
 return cluster>=0xFFF8u;
}
static bool file_info(uint32_t *length,uint16_t *first){
 bool found=false;
 for(uint32_t l=ROOT_LBA;l<DATA_LBA;l++){
  read_meta(l,sector);
  for(unsigned o=0;o<512;o+=32){
   const uint8_t *p=sector+o;
   if(!p[0])return found;
   if(!is_image_entry(p)||get16(p+20)!=0)continue;
   uint16_t start=get16(p+26);uint32_t bytes=get32(p+28);
   if(bytes>TARGET_MAX_BYTES-512u||!chain_received(start,bytes))continue;
   if(found)return false;
   *first=start;*length=bytes;found=true;
  }
 }
 return found;
}
bool disk_sync(void){
 uint32_t before=failure_count;
 disk_task(true);
 return failure_count==before;
}
void disk_task(bool sync){
 if(diag_mode){if(diag_mode!=MAINT_RESTORE&&(uint32_t)(board_millis()-diag_last)>30000u)disk_diag_close();return;}
 drop_error_t reason=DROP_NOR_UPDATE;
 if(state!=TARGET_VERIFY){
  if(sync&&owned&&state==TARGET_WRITING&&!checkpoint_msc())goto error;
  if(!receive_dirty||(uint32_t)(board_millis()-last_write)<DROP_QUIET_MS)return;
  receive_dirty=false;
  if(owned&&!sync&&!checkpoint_msc())goto error;
  uint32_t length=0;uint16_t first=0;
  if(!file_info(&length,&first))return;
  verify.length=length;verify.blocks=(length+511u)/512u;verify.index=0;
  verify.cluster=first;verify.crc=~0u;verify.expected=0;
  verify.phase=owned?MAP_CLEAR:STAGED_COPY;
  if(!owned&&!begin_program())return;
  state=TARGET_VERIFY;
  if(drop_error==DROP_NO_ERROR)state_text=info_text;
  return;
 }
 uint32_t i=verify.index,blocks=verify.blocks,length=verify.length;
 if(verify.phase==STAGED_COPY){
  unsigned slot=staged_slot(DATA_LBA+verify.cluster-2u);
  if(slot==staged_count)goto layout_error;
  const uint8_t *data=staged_data(slot);uint32_t n=length-i*512u;if(n>512)n=512;
  if(!nor_replace(i*512u,data,n))goto error;
  verify.crc=crc32_update(verify.crc,data,n);
  unsigned fs=staged_slot(DISK_RESERVED_SECTORS+verify.cluster/256u);
  if(fs==staged_count)goto layout_error;
  verify.cluster=get16(staged_data(fs)+(verify.cluster%256u)*2u);
  if(++verify.index==blocks){verify.expected=verify.crc^~0u;verify.index=0;verify.phase=READBACK;verify.crc=~0u;}
  return;
 }
 if(verify.phase==MAP_CLEAR){
  uint32_t base=i<MAP_ERASE_BLOCKS?SOURCE_MAP:INVERSE_MAP;
  if(!nor_erase(base+(i%MAP_ERASE_BLOCKS)*4096u))goto erase_error;
  if(++verify.index==2u*MAP_ERASE_BLOCKS){
   memset(map_cache,0,sizeof map_cache);memset(map_victim,0,sizeof map_victim);
   verify.index=0;verify.phase=MAP_BUILD;
  }
  return;
 }
 if(verify.phase==MAP_BUILD){
  if(verify.cluster<2||verify.cluster>=STATE_CLUSTER)goto layout_error;
  uint16_t src=verify.cluster-2u,previous;
  if(!map_get(MAP_INVERSE,src,&previous))goto error;
  if(previous!=0xffff)goto layout_error;
  if(!map_set(MAP_SOURCE,(uint16_t)i,src)||!map_set(MAP_INVERSE,src,(uint16_t)i))goto error;
  nor_read((uint32_t)src*512u,sector,512);
  /* CRC in file order before compaction, compared against the final image. */
  uint32_t n=length-i*512u;if(n>512)n=512;verify.crc=crc32_update(verify.crc,sector,n);
  verify.cluster=fat_next(verify.cluster);
  if(++verify.index==blocks){
   if(!map_flush_all())goto error;
   verify.expected=verify.crc^~0u;verify.index=0;verify.crc=~0u;verify.phase=COMPACT;
  }
  return;
 }
 if(verify.phase==COMPACT){
  uint16_t src;
  if(!map_get(MAP_SOURCE,(uint16_t)i,&src))goto error;
  if(src>=DISK_CLUSTERS-1u)goto layout_error;
  if(src!=i){
   uint16_t future;
   if(!map_get(MAP_INVERSE,(uint16_t)i,&future))goto error;
   if(future!=0xffff&&future>=blocks)goto layout_error;
   if(future!=0xffff&&future>i)nor_read(i*512u,displaced,512);
   nor_read((uint32_t)src*512u,sector,512);
   if(!nor_replace(i*512u,sector,512))goto error;
   if(future!=0xffff&&future>i){
    if(!nor_replace((uint32_t)src*512u,displaced,512)||
       !map_set(MAP_SOURCE,future,src)||!map_set(MAP_INVERSE,src,future))goto error;
   }
  }
  if(++verify.index==blocks){
   /* Reject any failed writeback before accepting the output CRC. */
   if(!map_flush_all())goto error;
   verify.index=0;verify.crc=~0u;verify.phase=READBACK;
  }
  return;
 }
 if(verify.phase==READBACK){
  nor_read(i*512u,sector,512);uint32_t n=length-i*512u;if(n>512)n=512;
  verify.crc=crc32_update(verify.crc,sector,n);
  if(++verify.index==blocks){
   verify.phase=COMMIT;final_crc=verify.crc^~0u;
   if(final_crc!=verify.expected)goto crc_error;
  }
  return;
 }
 if(verify.phase!=COMMIT)goto layout_error;
 const uint32_t record[]={length,final_crc},done=DROP_DONE;
 if(!nor_erase(STATE_ADDR))goto erase_error;
 if(!nor_write(STATE_ADDR+4u,record,sizeof record))goto program_error;
 uint32_t actual[2];nor_read(STATE_ADDR+4u,actual,sizeof actual);
 if(actual[0]!=length||actual[1]!=final_crc)goto commit_error;
 if(!nor_write(STATE_ADDR,&done,sizeof done))goto program_error;
 uint32_t marker;nor_read(STATE_ADDR,&marker,sizeof marker);
 if(marker!=done)goto commit_error;
 if(!nor_erase(DROP_GUARD_ADDR))goto erase_error;
 drop_error=DROP_NO_ERROR;
 bool staged=staged_count!=0;
 state=TARGET_OK;state_text=succ_text;owned=false;hold=false;target_release();
 if(staged){
  reclaim_staged_free_clusters();
  staged_written=0;
 }else{clear_receive_session();++media_generation;media_changed=true;need_boot_read=true;}
 return;
commit_error: reason=DROP_COMMIT;goto error;
program_error: reason=DROP_NOR_WRITE;goto error;
erase_error: reason=DROP_NOR_ERASE;goto error;
layout_error: reason=DROP_LAYOUT;goto error;
crc_error: reason=DROP_CRC;
error: drop_failed(reason);
}
#if ENABLE_EP5_NOR_DIAG
void disk_verify_status(uint8_t *reply){
 put32(reply+2,(uint32_t)state);put32(reply+6,verify.phase);
 put32(reply+10,verify.index);
 put32(reply+14,verify.phase==MAP_CLEAR?2u*MAP_ERASE_BLOCKS:verify.blocks);
}
/* One complete SPI transaction per loop. End CS before returning to USB. */
static bool scan_pending;
static unsigned scan_offset;
static uint32_t scan_crc;
uint16_t disk_scan_poll(uint8_t *reply){
 if(!scan_pending)return 0;
 const unsigned chunk=256, offset=scan_offset%4096;
 bool compare=scan_offset>=4096;
 uint8_t *saved=nor_diag_buffer();
 uint8_t *dst=compare?sector:saved+offset;
 bool ok=nor_phys_read(diag_at+offset,dst,chunk);
 if(ok&&compare)ok=memcmp(dst,saved+offset,chunk)==0;
 if(!ok){scan_pending=false;reply[0]=0x32;reply[1]=4;return 2;}
 if(!compare)scan_crc=crc32_update(scan_crc,dst,chunk);
 scan_offset+=chunk;
 if(scan_offset<8192)return 0;
 scan_pending=false;reply[0]=0x32;reply[1]=0;
 put32(reply+2,diag_at);put32(reply+6,~scan_crc);return 10;
}
#endif
void disk_diag_close(void){
#if ENABLE_EP5_NOR_DIAG
 scan_pending=false;
#endif
 if(!diag_mode||diag_mode==3)return; /* keep the only good copy in RAM */
 bool release_mux=!disk_upgrade_pending()&&!hold;
 diag_mode=MAINT_NONE;
 if(release_mux)target_release_idle();
}
#if ENABLE_EP5_NOR_DIAG
static bool diag_compare(uint32_t a,const uint8_t *saved){
 for(unsigned i=0;i<4096;i+=sizeof sector){
  if(!nor_phys_read(a+i,sector,sizeof sector)||memcmp(sector,saved+i,sizeof sector))return false;
 }
 return true;
}
static bool diag_restore(void){
 if(!nor_phys_erase(diag_at))return false;
 const uint8_t *saved=nor_diag_buffer();
 for(unsigned i=0;i<4096;i+=256)if(!nor_phys_page(diag_at+i,saved+i))return false;
 return diag_compare(diag_at,saved);
}
/* 30 INFO, 31 OPEN, 32 read sector, 33 CLOSE, 34 retry restore, 35 test sector.
 * Checkpoint MSC before borrowing its cache. Preserve the target reset hold on close. */
uint16_t disk_diag_command(const uint8_t *p,uint16_t n,uint8_t *r){
 r[0]=p[0];r[1]=1;
 switch(p[0]){
 case 0x30:
  if(n!=1)return 2;
  r[1]=0;r[2]=1;r[3]=diag_mode;put32(r+4,nor_id());put32(r+8,nor_bytes());put32(r+12,diag_at);return 16;
 case 0x31:{
  bool write=n==6&&p[1]==2&&!memcmp(p+2,"TEST",4);
  if(!write&&!(n==2&&p[1]==1))return 2;
  if(diag_mode){r[1]=2;return 2;}
  if(!checkpoint_msc()){r[1]=7;return 2;}
  target_acquire();
  if(!nor_probe()){probe_ok=false;drop_failed(DROP_NOR_PROBE);r[1]=3;return 2;}
  diag_mode=write?MAINT_WRITE:MAINT_READ;
  diag_last=board_millis();r[1]=0;put32(r+2,nor_bytes());return 6;}
 case 0x33:
  if(n!=1)return 2;
  if(diag_mode==3){r[1]=6;return 2;}disk_diag_close();r[1]=0;return 2;
 case 0x34:
  if(n!=5||diag_mode!=3||get32(p+1)!=diag_at)return 2;
  if(!diag_restore()){r[1]=6;return 2;}diag_mode=1;disk_diag_close();r[1]=0;return 2;
 case 0x32: case 0x35:break;
 default:return 2;
 }
 if(n!=5||diag_mode!=(p[0]==0x35?2:1))return 2;
 uint32_t a=get32(p+1);
 if((a&4095u)||a>=nor_bytes())return 2;
 diag_last=board_millis();diag_at=a;
#if ENABLE_EP5_NOR_DIAG
 if(p[0]==0x32){scan_pending=true;scan_offset=0;scan_crc=~0u;return 0;}
#endif
 uint8_t *saved=nor_diag_buffer();
 if(!nor_phys_read(a,saved,4096)||!diag_compare(a,saved)){r[1]=4;return 2;}
 uint32_t crc=crc32_update(~0u,saved,4096)^~0u;
 if(diag_mode==2){
  bool ok=nor_phys_erase(a);
  for(unsigned i=0;ok&&i<4096;i+=256){
   uint32_t x=(a+i)^0xA5C35A17u;
   for(unsigned j=0;j<256;j++){x^=x<<13;x^=x>>17;x^=x<<5;displaced[j]=(uint8_t)x;}
   ok=nor_phys_read(a+i,sector,256);
   for(unsigned j=0;ok&&j<256;j++)ok=sector[j]==0xff;
   ok=ok&&nor_phys_page(a+i,displaced)&&nor_phys_read(a+i,sector,256)&&!memcmp(sector,displaced,256);
  }
  if(!diag_restore()){diag_mode=3;r[1]=6;return 2;}
  if(!ok){r[1]=5;return 2;}
 }
 put32(r+2,a);put32(r+6,crc);r[1]=0;return 10;
}
#else
uint16_t disk_diag_command(const uint8_t *p,uint16_t n,uint8_t *r){
 (void)n;r[0]=p[0];r[1]=1;return 2; /* EP5 NOR diagnostics not built */
}
#endif
