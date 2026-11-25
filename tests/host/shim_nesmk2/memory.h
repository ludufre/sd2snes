#ifndef HOST_MEMORY_H
#define HOST_MEMORY_H
#include <stdint.h>
#include "config.h"
#include "smc.h"
void sram_memset(uint32_t base_addr, uint32_t len, uint8_t val);
uint16_t sram_writeblock(void *buf, uint32_t addr, uint16_t size);
#endif
