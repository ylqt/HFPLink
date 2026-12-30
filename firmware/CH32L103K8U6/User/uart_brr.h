#pragma once
#include <stdint.h>
/* BRR encodes the full oversampling-by-16 divisor as mantissa:fraction.
 * USART2 uses 48 MHz on CH32L103K8U6; 32-bit arithmetic is sufficient. */
static inline uint16_t uart_brr(uint32_t pclk,uint32_t baud){
 return (uint16_t)((pclk+baud/2u)/baud);
}
