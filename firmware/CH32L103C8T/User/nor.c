#include "project.h"
#include "ch32v20x.h"
#include "pinmap.h"
static uint8_t xfer(uint8_t v){while(!(SPI1->STATR&SPI_STATR_TXE)){}SPI1->DATAR=v;while(!(SPI1->STATR&SPI_STATR_RXNE)){}return SPI1->DATAR;}
static void cs(bool on){if(on)PINMAP_SPI_CS_PORT->BCR=PINMAP_SPI_CS;else PINMAP_SPI_CS_PORT->BSHR=PINMAP_SPI_CS;}
static void address(uint8_t op,uint32_t a){cs(true);xfer(op);xfer(a>>16);xfer(a>>8);xfer(a);}
enum { NOR_PAGE_TIMEOUT_MS = 8, NOR_SECTOR_TIMEOUT_MS = 500, NOR_BLOCK_TIMEOUT_MS = 2500 };
static uint8_t status_register(void){
 cs(true);xfer(5);uint8_t status=xfer(0xff);cs(false);
 return status;
}
static bool ready_within(uint32_t timeout_ms){
 uint32_t start=board_millis();
 do{if(!(status_register()&1u))return true;}
 while((uint32_t)(board_millis()-start)<timeout_ms);
 return false;
}
static bool ready(void){return ready_within(3000);}
static bool write_enable(void){
 cs(true);xfer(6);cs(false);
 return (status_register()&3u)==2u; /* WEL set and WIP clear */
}
static bool we(void){return ready()&&write_enable();}
/* JEDEC 识别到的容量，0 表示没识别/容量不足。 */
static uint32_t nor_bytes_detected, jedec;
uint32_t nor_bytes(void){return nor_bytes_detected;}
bool nor_probe(void){
 RCC_APB2PeriphClockCmd(RCC_APB2Periph_SPI1,ENABLE);
 GPIO_InitTypeDef g={.GPIO_Pin=PINMAP_SPI_CS,.GPIO_Mode=GPIO_Mode_Out_PP,.GPIO_Speed=GPIO_Speed_50MHz};GPIO_Init(PINMAP_SPI_CS_PORT,&g);cs(false);
 g.GPIO_Mode=GPIO_Mode_AF_PP;g.GPIO_Pin=PINMAP_SPI_SCK;GPIO_Init(PINMAP_SPI_SCK_PORT,&g);
 g.GPIO_Pin=PINMAP_SPI_MOSI;GPIO_Init(PINMAP_SPI_MOSI_PORT,&g);
 g.GPIO_Mode=GPIO_Mode_IN_FLOATING;g.GPIO_Pin=PINMAP_SPI_MISO;GPIO_Init(PINMAP_SPI_MISO_PORT,&g);
 /* SPI1 挂在 APB2 = 96 MHz。原来 /8 = 12 MHz；W25Q128 的 03h 读命令上限 50 MHz，
  * 这里用 /4 = 24 MHz（留一倍余量，接线也不苛刻）。想再快要改成 _2(48 MHz) 并换读命令；
  * 提速只影响搬运时间，擦除/编程的等待时间不变。 */
 SPI_InitTypeDef i={.SPI_Direction=SPI_Direction_2Lines_FullDuplex,.SPI_Mode=SPI_Mode_Master,.SPI_DataSize=SPI_DataSize_8b,
 .SPI_CPOL=SPI_CPOL_Low,.SPI_CPHA=SPI_CPHA_1Edge,.SPI_NSS=SPI_NSS_Soft,.SPI_BaudRatePrescaler=SPI_BaudRatePrescaler_4,
 .SPI_FirstBit=SPI_FirstBit_MSB,.SPI_CRCPolynomial=7};SPI_Init(SPI1,&i);SPI_Cmd(SPI1,ENABLE);
 cs(true);xfer(0x9F);uint8_t m=xfer(0xff),t=xfer(0xff),c=xfer(0xff);cs(false);
 /* JEDEC ID -> 容量（ID 表取自 WCH HFPLINK 例程 User/spiflash.c 的 FLASH_IC_Check）：
  * W25Q 系列 64 Mbit 及以上同时存在 EF40xx 与 EF60xx 两套 ID。
  * 本工程的 U 盘几何按 16 MiB 组织，所以只接受 >= 16 MiB 的片子；
  * 不照抄例程里「未知 ID 就当 16 Mbit」的兜底，未知就判失败。 */
 uint32_t id=((uint32_t)m<<16)|((uint32_t)t<<8)|c;
 jedec=id;
 if(id==0xEF4018||id==0xEF6018){nor_bytes_detected=NOR_BYTES;return true;}      /* W25Q128，16 MiB */
 if(id==0xEF4019||id==0xEF6019){nor_bytes_detected=32u*1024u*1024u;return true;} /* W25Q256，只用低 16 MiB */
 nor_bytes_detected=0;
 return false;
}
void nor_read(uint32_t a,void *v,uint32_t n){uint8_t *p=v;address(3,a);while(n--)*p++=xfer(0xff);cs(false);}
/* Verify the bytes on the array rather than treating WIP=0 as success. */
static bool read_matches(uint32_t addr,const uint8_t *expected,uint32_t bytes){
 address(3,addr);
 for(uint32_t i=0;i<bytes;i++){
  if(xfer(0xff)!=(expected?expected[i]:0xffu)){cs(false);return false;}
 }
 cs(false);
 return true;
}
bool nor_matches(uint32_t a,const void *expected,uint32_t n){
 return a<=NOR_BYTES&&n<=NOR_BYTES-a&&(!n||read_matches(a,expected,n));
}
static bool erase_once(uint32_t addr,uint8_t opcode,uint32_t bytes,uint32_t timeout_ms){
 if(!ready_within(NOR_PAGE_TIMEOUT_MS)||!write_enable())return false;
 address(opcode,addr);cs(false);
 return ready_within(timeout_ms)&&read_matches(addr,NULL,bytes);
}
static bool erase_retry(uint32_t addr,uint8_t opcode,uint32_t bytes,uint32_t timeout_ms){
 for(unsigned attempt=0;attempt<=NOR_MAX_RETRIES;attempt++){
  if(erase_once(addr,opcode,bytes,timeout_ms))return true;
 }
 return false;
}
bool nor_erase_once(uint32_t a){
 return a<NOR_BYTES&&!(a&4095u)&&erase_once(a,0x20,4096,NOR_SECTOR_TIMEOUT_MS);
}
bool nor_erase(uint32_t a){
 return a<NOR_BYTES&&!(a&4095u)&&erase_retry(a,0x20,4096,NOR_SECTOR_TIMEOUT_MS);
}
static bool nor_erase64k(uint32_t a){
 return a<NOR_BYTES&&!(a&0xffffu)&&erase_retry(a,0xd8,65536,NOR_BLOCK_TIMEOUT_MS);
}
/* 擦除 [a,a+len)：对齐的 64 KiB 段用块擦，其余按 4 KiB 扇区擦。 */
bool nor_erase_range(uint32_t a,uint32_t len){
 uint32_t end=a+len;if(end<a||end>NOR_BYTES)return false;
 while(a<end){
  if(!(a&0xFFFFu)&&end-a>=0x10000u){if(!nor_erase64k(a))return false;a+=0x10000u;}
  else{if(a&4095u)return false;if(!nor_erase(a))return false;a+=4096u;}
 }
 return true;
}
bool nor_program_page_once(uint32_t addr,const void *src,uint32_t bytes){
 if(addr>=NOR_BYTES||!bytes||bytes>256u-(addr&255u))return false;
 if(!ready_within(NOR_PAGE_TIMEOUT_MS)||!write_enable())return false;
 const uint8_t *data=src;
 address(2,addr);
 for(uint32_t i=0;i<bytes;i++)xfer(data[i]);
 cs(false);
 return ready_within(NOR_PAGE_TIMEOUT_MS)&&read_matches(addr,data,bytes);
}
static bool program_page_retry(uint32_t addr,const uint8_t *data,uint32_t bytes){
 for(unsigned attempt=0;attempt<=NOR_MAX_RETRIES;attempt++){
  if(nor_program_page_once(addr,data,bytes))return true;
 }
 return false;
}
bool nor_write(uint32_t addr,const void *src,uint32_t bytes){
 const uint8_t *data=src;
 if(addr>NOR_BYTES||bytes>NOR_BYTES-addr)return false;
 while(bytes){
  uint32_t count=256u-(addr&255u);
  if(count>bytes)count=bytes;
  if(!program_page_retry(addr,data,count))return false;
  addr+=count;data+=count;bytes-=count;
 }
 return true;
}

/* Physical diagnostics only. Dedicated 4-byte opcodes do not change the
 * chip's global addressing mode (the external target also owns this bus). */
uint32_t nor_id(void){return jedec;}
static void phys_address(uint8_t op,uint8_t op4,uint32_t a){
 if(nor_bytes_detected<=NOR_BYTES){address(op,a);return;}
 cs(true);xfer(op4);xfer(a>>24);xfer(a>>16);xfer(a>>8);xfer(a);
}
bool nor_phys_read(uint32_t a,uint8_t *p,uint32_t n){
 if(!n||a>=nor_bytes_detected||n>nor_bytes_detected-a||!ready())return false;
 phys_address(3,0x13,a);while(n--)*p++=xfer(0xff);cs(false);return true;
}
bool nor_phys_erase(uint32_t a){
 if(a>=nor_bytes_detected||(a&4095u)||!we())return false;
 phys_address(0x20,0x21,a);cs(false);return ready();
}
bool nor_phys_page(uint32_t a,const uint8_t *p){
 if(a>=nor_bytes_detected||(a&255u)||!we())return false;
 phys_address(2,0x12,a);for(unsigned i=0;i<256;i++)xfer(p[i]);cs(false);return ready();
}
