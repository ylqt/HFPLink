#include "project.h"
#include <string.h>
/* CMSIS-DAP v2 JTAG sequence transport. OpenOCD performs target-specific JTAG
 * scans using DAP_JTAG_Sequence; SWD and ARM DAP_Transfer are not advertised. */
uint16_t dap_command(const uint8_t *p,uint16_t n,uint8_t *r){
 if(!n)return 0;memset(r,0,32);r[0]=p[0];r[1]=0xFF;
 switch(p[0]){
 case 0x00: {if(n<2)break;const char *s=0;switch(p[1]){
 case 1:s="YSYX";break;case 2:s="YSYX-HFPLINK";break;case 4:s="2.1.0";break;
 case 0xF0:r[1]=1;r[2]=2;return 3; /* JTAG only */
 case 0xFE:r[1]=1;r[2]=1;return 3;
 case 0xFF:r[1]=2;r[2]=32;return 4;
 default:r[1]=0;return 2;}
 r[1]=strlen(s)+1;memcpy(r+2,s,r[1]);return r[1]+2;}
 case 0x01:r[1]=0;return 2; /* HostStatus */
 case 0x02:if(n>=2){r[1]=p[1]==0||p[1]==2?2:0;jtag_init();}return 2;
 case 0x03:r[1]=0;return 2;
 case 0x08:r[1]=0;return 2;
 case 0x10: { /* SWJ_Pins: only TCK/TMS/TDI/TDO pins exist on H2 */
 if(n<7)break;
 extern uint8_t dap_pins(uint8_t,uint8_t);r[1]=dap_pins(p[1],p[2]);return 2;}
 case 0x11:if(n>=5){jtag_clock((uint32_t)p[1]|(uint32_t)p[2]<<8|(uint32_t)p[3]<<16|(uint32_t)p[4]<<24);r[1]=0;}return 2;
 case 0x12: {if(n<2)break;unsigned bits=p[1]?p[1]:256;if(n<2+(bits+7)/8)break;
 for(unsigned i=0;i<bits;i++)jtag_cycle((p[2+i/8]>>(i&7))&1,0);r[1]=0;return 2;}
 case 0x14: { /* Validate all bounds before toggling any pin. */
 if(n<2)break;unsigned pos=2,out=2;
 for(unsigned q=0;q<p[1];q++){if(pos>=n)return 2;uint8_t info=p[pos++];unsigned b=(info&63)?info&63:64,bytes=(b+7)/8;
 if(pos+bytes>n||((info&128)&&out+bytes>32))return 2;pos+=bytes;if(info&128)out+=bytes;}
 pos=2;out=2;
 for(unsigned q=0;q<p[1];q++){uint8_t info=p[pos++];unsigned b=(info&63)?info&63:64;
 for(unsigned i=0;i<b;i++){uint8_t bit=jtag_cycle(info&64,(p[pos+i/8]>>(i&7))&1);if(info&128)r[out+i/8]|=bit<<(i&7);}
 pos+=(b+7)/8;if(info&128)out+=(b+7)/8;}
 r[1]=0;return out;}
 case 0x15:if(n>=2&&n>=2+p[1]){r[1]=0;}return 2;
 default:r[0]=0xFF;return 1;
 }return 2;
}
