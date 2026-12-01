/* Host shim for src/fileops.h (run_xc.sh): the file calls xc.c makes, over the test's files */
#ifndef HOST_XC_FILEOPS_H
#define HOST_XC_FILEOPS_H
#include <stdint.h>
#include "ff.h"
extern BYTE file_buf[512];
extern FIL file_handle;
extern FRESULT file_res;
void file_open(const uint8_t* filename, BYTE flags);
void file_close(void);
UINT file_read(void);
UINT file_readblock(void* buf, uint32_t addr, uint16_t size);
#endif
