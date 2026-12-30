#include "project.h"
/* Reflected CRC-32/ISO-HDLC. Initialize with ~0u, finish with xor ~0u. */
#ifndef BOOTLOADER
/* A 64-byte nibble table keeps the application small while replacing eight
 * bit steps per byte with two table steps. Recovery keeps the smaller loop. */
static const uint32_t nibble[16]={
 0x00000000,0x1DB71064,0x3B6E20C8,0x26D930AC,
 0x76DC4190,0x6B6B51F4,0x4DB26158,0x5005713C,
 0xEDB88320,0xF00F9344,0xD6D6A3E8,0xCB61B38C,
 0x9B64C2B0,0x86D3D2D4,0xA00AE278,0xBDBDF21C};
#endif
uint32_t crc32_update(uint32_t c,const void *v,size_t n) {
 const uint8_t *p=v;
 while(n--) { c^=*p++;
#ifdef BOOTLOADER
 for(unsigned i=0;i<8;i++) c=(c>>1)^((0u-(c&1u))&0xEDB88320u);
#else
 c=(c>>4)^nibble[c&15u];c=(c>>4)^nibble[c&15u];
#endif
 }
 return c;
}
