#include "project.h"
#include <string.h>
/* Compare against the current physical NOR contents before programming.
 * Call only from the USB/main task context, with the NOR bus owned by CH32. */
static uint8_t scratch[4096];
#if ENABLE_EP5_NOR_DIAG
/* Diagnostics run with MSC paused and do not call nor_replace. */
uint8_t *nor_diag_buffer(void){return scratch;}
#endif
enum { NOR_SECTOR_SIZE=4096u, NOR_PAGE_SIZE=256u };
_Static_assert(sizeof scratch==NOR_SECTOR_SIZE,"NOR read/modify/write buffer");

static bool needs_erase(const uint8_t *old,const uint8_t *next,uint32_t n){
 for(uint32_t i=0;i<n;i++)if((old[i]&next[i])!=next[i])return true;
 return false;
}

static bool is_erased(const uint8_t *data,uint32_t n){
 for(uint32_t i=0;i<n;i++)if(data[i]!=0xff)return false;
 return true;
}

/* scratch is the expected sector after merging the incoming data. Keep it
 * intact across failed erases, partial page writes and verification retries. */
static bool rewrite_sector(uint32_t base){
 if(!nor_erase_once(base))return false;
 for(uint32_t i=0;i<NOR_SECTOR_SIZE;i+=NOR_PAGE_SIZE){
  const uint8_t *page=scratch+i;
  if(!is_erased(page,NOR_PAGE_SIZE)&&!nor_program_page_once(base+i,page,NOR_PAGE_SIZE))return false;
 }
 return true;
}

static bool recover_sector(uint32_t base,bool initial_write_ok){
 /* Repeat a failed comparison before committing to another erase. */
 if(initial_write_ok&&(nor_matches(base,scratch,NOR_SECTOR_SIZE)||
                      nor_matches(base,scratch,NOR_SECTOR_SIZE)))return true;
 for(unsigned attempt=0;attempt<NOR_MAX_RETRIES;attempt++){
  if(rewrite_sector(base)&&nor_matches(base,scratch,NOR_SECTOR_SIZE))return true;
 }
 return false;
}

bool nor_replace(uint32_t a,const void *v,uint32_t n){
 const uint8_t *data=v;
 if(a>NOR_BYTES||n>NOR_BYTES-a)return false;
 while(n){
  uint32_t offset=a&(NOR_SECTOR_SIZE-1u),base=a-offset;
  uint32_t count=NOR_SECTOR_SIZE-offset;
  if(count>n)count=n;
  uint8_t *span=scratch+offset;
  nor_read(a,span,count);
  if(memcmp(span,data,count)){
   /* Save neighboring bytes before even a partial page write can fail. */
   if(count<NOR_SECTOR_SIZE)nor_read(base,scratch,NOR_SECTOR_SIZE);
   bool written=true;
   if(needs_erase(span,data,count)){
    memcpy(span,data,count);
    written=rewrite_sector(base);
   }else{
    for(uint32_t i=0;i<count;){
     uint32_t part=NOR_PAGE_SIZE-((a+i)&(NOR_PAGE_SIZE-1u));
     if(part>count-i)part=count-i;
     if(memcmp(span+i,data+i,part)&&!nor_program_page_once(a+i,data+i,part)){
      written=false;
      break;
     }
     i+=part;
    }
    memcpy(span,data,count);
   }
   if(!recover_sector(base,written))return false;
  }
  a+=count;data+=count;n-=count;
 }
 return true;
}
