#include "project.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint8_t flash[NOR_BYTES];static uint32_t now;static unsigned released,state_erases;static bool fault;
uint32_t board_millis(void){return now;}
void target_acquire(void){}
void target_release(void){released++;}
bool nor_probe(void){return true;}
void nor_read(uint32_t a,void *p,uint32_t n){assert(a+n<=NOR_BYTES);memcpy(p,flash+a,n);}
bool nor_erase(uint32_t a){assert(a%4096==0&&a+4096<=NOR_BYTES);if(a==STATE_ADDR)state_erases++;if(fault)return false;memset(flash+a,0xff,4096);return true;}
bool nor_write(uint32_t a,const void *p,uint32_t n){assert(a+n<=NOR_BYTES);if(fault)return false;const uint8_t *b=p;for(unsigned i=0;i<n;i++){assert((flash[a+i]&b[i])==b[i]);flash[a+i]&=b[i];}return true;}
static void p16(uint8_t *p,unsigned v){p[0]=v;p[1]=v>>8;}
static void p32(uint8_t *p,unsigned v){for(int i=0;i<4;i++)p[i]=v>>(i*8);}
static void begin(void){memset(flash,255,sizeof flash);fault=false;now=0;disk_init();released=0;}
static void fat(const uint16_t *chain,unsigned blocks,bool mismatch){
 uint8_t table[FAT_SECTORS*512];memset(table,0,sizeof table);p16(table,0xfff8);p16(table+2,0xffff);
 for(unsigned i=0;i<blocks;i++)p16(table+chain[i]*2,i+1<blocks?chain[i+1]:0xffff);
 for(unsigned copy=0;copy<2;copy++)for(unsigned i=0;i<FAT_SECTORS;i++){
 uint8_t b[512];memcpy(b,table+i*512,512);if(mismatch&&copy&&i==0)b[4]^=1;
 assert(disk_write(DISK_RESERVED_SECTORS+copy*FAT_SECTORS+i,b)==512);}
}
static void directory(uint16_t first,uint32_t length){uint8_t b[512]={0};memcpy(b,"U1_APP  BIN",11);b[11]=0x20;p16(b+26,first);p32(b+28,length);assert(disk_write(ROOT_LBA,b)==512);}
static void data(const uint16_t *chain,unsigned blocks,uint8_t *expected,int missing){
 /* Reverse arrival order exercises USB/host out-of-order sector writes. */
 for(int i=blocks-1;i>=0;i--){for(unsigned j=0;j<512;j++)expected[i*512+j]=(i*17+j*3+7)&255;
 if(i!=missing)assert(disk_write(DATA_LBA+chain[i]-2,expected+i*512)==512);}
}
static void finish(void){for(unsigned i=0;i<3*DISK_CLUSTERS+2*MAP_ERASE_BLOCKS+16&&disk_state()==TARGET_VERIFY;i++)disk_task(false);assert(disk_state()!=TARGET_VERIFY);}
static void success(const uint16_t *chain,unsigned n,uint32_t len){begin();uint8_t *expected=malloc(n*512);data(chain,n,expected,-1);directory(chain[0],len);fat(chain,n,false);
 disk_task(false);assert(released==0);now=2001;disk_task(false);assert(disk_state()==TARGET_VERIFY&&released==0);
 assert(disk_write(DATA_LBA,expected)<0);finish();assert(disk_state()==TARGET_OK&&released==1);
 assert(!memcmp(flash,expected,len));assert(disk_crc()==(crc32_update(~0u,expected,len)^~0u));assert(disk_write(DATA_LBA,expected)<0);
 free(expected);
}
int main(void){
 assert((crc32_update(~0u,"123456789",9)^~0u)==0xCBF43926u);
 /* Validate the exported 16 MiB medium, FAT16 BPB and sparse reserved gap. */
 uint8_t geometry[512],readback[512];begin();assert(DISK_BLOCKS*512u==NOR_BYTES);
 assert(disk_read(0,geometry)==512);
 assert((geometry[11]|geometry[12]<<8)==512 && geometry[13]==1);
 assert((geometry[14]|geometry[15]<<8)==DISK_RESERVED_SECTORS && geometry[16]==2);
 assert((geometry[19]|geometry[20]<<8)==DISK_BLOCKS);
 assert((geometry[22]|geometry[23]<<8)==FAT_SECTORS);
 assert(DATA_LBA==DISK_RESERVED_SECTORS+2*FAT_SECTORS+4);
 assert(disk_read(DISK_RESERVED_SECTORS,readback)==512 && readback[0]==0xf8 && readback[1]==0xff);
 memset(readback,0xa5,512);assert(disk_write(0,geometry)==512);
 assert(disk_write(DISK_RESERVED_SECTORS-1,readback)==512);
 assert(disk_read(DISK_RESERVED_SECTORS-1,readback)==512);
 for(unsigned j=0;j<512;j++)assert(readback[j]==0);
 assert(disk_read(0,readback)==512&&!memcmp(geometry,readback,512));
 assert(disk_read(DISK_RESERVED_SECTORS,readback)==512&&readback[0]==0xf8);
 memset(readback,0x5a,512);assert(disk_write(DISK_BLOCKS-1,readback)==512);
 assert(!memcmp(flash+TARGET_MAX_BYTES-512,readback,512));
 assert(disk_read(DISK_BLOCKS-1,geometry)==512&&!memcmp(geometry,readback,512));
 /* Rewriting an already received sector updates its CRC without erasing bitmap. */
 uint16_t single[]={DISK_CLUSTERS+1};begin();uint8_t overwritten[512];data(single,1,overwritten,-1);
 memset(overwritten,0xa5,512);assert(disk_write(DISK_BLOCKS-1,overwritten)==512);
 directory(single[0],512);fat(single,1,false);disk_task(true);finish();
 assert(disk_state()==TARGET_OK&&!memcmp(flash,overwritten,512));
 uint16_t contiguous[]={2,3,4};success(contiguous,3,1201);
 uint16_t fragmented[]={9,2,7,3,5};success(fragmented,5,2560);
 uint16_t cycle_swap[]={3,4,2};success(cycle_swap,3,1536);
 uint16_t reverse[]={6,5,4,3,2};success(reverse,5,2559);
 uint16_t *maximum=malloc(DISK_CLUSTERS*sizeof *maximum);assert(maximum);
 for(unsigned i=0;i<DISK_CLUSTERS;i++)maximum[i]=DISK_CLUSTERS+1-i;
 success(maximum,8192,4u*1024u*1024u);
 success(maximum,DISK_CLUSTERS,TARGET_MAX_BYTES);free(maximum);
 /* Deterministic permutations with and without holes, exercising many cycles. */
 for(unsigned seed=1;seed<50;seed++){uint16_t chain[31];for(unsigned i=0;i<31;i++)chain[i]=i+2;
 unsigned rng=seed;for(unsigned i=30;i;i--){rng=rng*1664525u+1013904223u;unsigned j=rng%(i+1);uint16_t v=chain[i];chain[i]=chain[j];chain[j]=v;}
 success(chain,31,31*512-13);}
 uint8_t expected[1536];
 begin();data(contiguous,3,expected,1);directory(2,1536);fat(contiguous,3,false);now=3000;disk_task(true);assert(released==0&&disk_state()==TARGET_WRITING);
 begin();data(contiguous,3,expected,-1);directory(2,1536);fat(contiguous,3,true);disk_task(true);assert(released==0);
 begin();data(contiguous,3,expected,-1);directory(2,1536);fat(contiguous,3,false);flash[17]^=1;disk_task(true);finish();assert(disk_state()==TARGET_ERROR&&released==0);
 begin();data(contiguous,3,expected,-1);directory(2,TARGET_MAX_BYTES+1);disk_task(true);assert(released==0);
 begin();data(contiguous,3,expected,-1);disk_init();assert(disk_busy()); /* power loss keeps target reset */
 unsigned erases=state_erases;assert(disk_write(DATA_LBA,expected)==512);assert(state_erases==erases); /* retry preserves pending marker */
 disk_init();assert(disk_busy());
 begin();fault=true;assert(disk_write(DATA_LBA,expected)<0&&disk_state()==TARGET_ERROR&&released==0);
 uint8_t b[512];begin();assert(disk_read(DISK_BLOCKS,b)<0);assert(disk_write(DISK_BLOCKS,b)<0);
 puts("disk: 16MiB geometry/reserved gap/last LBA, rewritten sector, 55 chain/permutation copies including 4MiB and full 15.5MiB, CRC, cooperative verification, partial file, FAT disagreement, corruption, bounds, power-loss retry, NOR failure PASS");
}
