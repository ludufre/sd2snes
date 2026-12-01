/* Host shim for src/memory.h (run_xc.sh): the real smc.h and memmap.h, the PSRAM over the test's array */
#ifndef HOST_XC_MEMORY_H
#define HOST_XC_MEMORY_H
#include <stdint.h>
#include "smc.h"
#include "memmap.h"
void     sram_writebyte(uint8_t val, uint32_t addr);
uint8_t  sram_readbyte(uint32_t addr);
void     sram_writeblock(const void *buf, uint32_t addr, uint16_t size);
void     sram_readblock(void *buf, uint32_t addr, uint16_t size);
void     sram_memset(uint32_t addr, uint32_t len, uint8_t val);
#endif
