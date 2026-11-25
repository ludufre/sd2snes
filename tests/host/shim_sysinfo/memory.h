/* Host shim for src/memory.h (run_sysinfo.sh): the REAL address map (memmap.h) over a fake
   16 MB PSRAM (sysinfo_cli.c) */
#ifndef HOST_SYSINFO_MEMORY_H
#define HOST_SYSINFO_MEMORY_H
#include <stddef.h>
#include <stdint.h>
#include "memmap.h"
void sram_hexdump(uint32_t addr, uint32_t len);
uint8_t sram_readbyte(uint32_t addr);
uint16_t sram_readblock(void *buf, uint32_t addr, uint16_t size);
uint16_t sram_writeblock(void *buf, uint32_t addr, uint16_t size);
void sram_memset(uint32_t base_addr, uint32_t len, uint8_t val);
#endif
