/* host stand-in for src/fileops.h: the file calls nesmk2.c uses; the fake card is nesmk2_cli.c's */
#ifndef HOST_FILEOPS_H
#define HOST_FILEOPS_H
#include <stdint.h>
#include "ff.h"
extern FIL     file_handle;
extern FRESULT file_res;
void file_open(const uint8_t *filename, BYTE flags);
void file_close(void);
UINT file_readblock(void *buf, uint32_t addr, uint16_t size);
#endif
