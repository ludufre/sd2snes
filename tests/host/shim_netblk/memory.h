/* Host shim for src/memory.h (run_netblk.sh): the real smc.h and memmap.h, the PSRAM/BSRAM
 * accessors over the test's 16 MB array, and the resident helpers netblk.c calls. */
#ifndef HOST_NB_MEMORY_H
#define HOST_NB_MEMORY_H
#include <stddef.h>
#include <stdint.h>
#include "smc.h"
#include "memmap.h"
#define LOADROM_WITH_COMBO  (16)
void     sram_writebyte(uint8_t val, uint32_t addr);
uint8_t  sram_readbyte(uint32_t addr);
void     sram_writeshort(uint16_t val, uint32_t addr);
uint16_t sram_readshort(uint32_t addr);
void     sram_writelong(uint32_t val, uint32_t addr);
uint32_t sram_readlong(uint32_t addr);
void     sram_writeblock(const void *buf, uint32_t addr, uint16_t size);
void     sram_readblock(void *buf, uint32_t addr, uint16_t size);
void     sram_memset(uint32_t addr, uint32_t len, uint8_t val);
uint32_t calc_sram_crc_raw(uint32_t base_addr, uint32_t size, uint32_t crc);
uint8_t  menu_cap_feat(void);
extern uint8_t current_ips_srm_source[256];
#endif
