/* Host stand-ins for what the save code extracted from src/memory.c and src/fileops.c uses
   (run_srmsave.sh): the FPGA's PSRAM port reads a flat fake PSRAM, the file wrappers are the
   firmware's own, over the REAL FatFs. */
#ifndef HOST_SRM_SHIM_H
#define HOST_SRM_SHIM_H
#include <stdint.h>
#include <stddef.h>
#include "ff.h"

#define SAVE_NEW      0x08   /* must match src/memory.h (run_srmsave.sh checks) */
#define SAVE_INPLACE  0x10
_Static_assert(SAVE_NEW == FA_CREATE_ALWAYS && SAVE_INPLACE == FA_OPEN_ALWAYS, "save modes");

extern uint8_t *psram;
extern uint32_t psram_ptr;
void set_mcu_addr(uint32_t addr);
#define FPGA_SELECT()          ((void)0)
#define FPGA_DESELECT()        ((void)0)
#define FPGA_TX_BYTE(x)        ((void)(x))
#define FPGA_WAIT_RDY_INLINE() ((void)0)
#define FPGA_RX_BYTE()         (psram[psram_ptr++ & 0xffffff])
#define uart_putc(c)           ((void)(c))
struct host_romprops { uint8_t has_xc; };
extern struct host_romprops romprops;
void xc_service(void);

extern BYTE file_buf[512];
extern FIL file_handle;
extern FRESULT file_res;
void file_open(const uint8_t *filename, BYTE flags);
void file_close(void);
UINT file_write(size_t len);
void file_close_size(uint32_t size);
int save_sram_mode(uint8_t *filename, uint32_t sram_size, uint32_t base_addr, uint8_t mode);
#endif
