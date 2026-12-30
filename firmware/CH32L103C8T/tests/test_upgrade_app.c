/* Isolate the existing App ACK tests from the independent SPI diagnostic. */
#include "test_vendor.c"
bool disk_diag_active(void){return false;}
bool disk_upgrade_pending(void){return true;}
void disk_diag_close(void){}
uint16_t disk_diag_command(const uint8_t *p,uint16_t n,uint8_t *reply){
 (void)p;(void)n;(void)reply;assert(0);return 0;
}
uint16_t target_reset_vendor_command(const uint8_t *p,uint16_t n,uint8_t *r){
 (void)p;(void)n;(void)r;assert(0);return 0;
}
