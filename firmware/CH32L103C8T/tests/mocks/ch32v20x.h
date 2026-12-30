#pragma once
#include <stdint.h>
typedef enum { FLASH_COMPLETE=0,FLASH_ERROR_PG=1 } FLASH_Status;
void FLASH_Unlock(void);
void FLASH_Lock(void);
FLASH_Status FLASH_ErasePage(uint32_t a);
FLASH_Status FLASH_ProgramHalfWord(uint32_t a,uint16_t v);
FLASH_Status FLASH_ROM_WRITE(uint32_t a,uint32_t *p,uint32_t n);
void NVIC_SystemReset(void);
