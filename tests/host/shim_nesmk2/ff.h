#ifndef HOST_FF_H
#define HOST_FF_H
#include <stdint.h>
typedef unsigned int UINT;
typedef uint8_t BYTE;
typedef enum { FR_OK = 0, FR_DISK_ERR } FRESULT;
typedef struct { uint32_t fsize, fptr; } FIL;
#define FA_READ 0x01
FRESULT f_lseek(FIL *fp, uint32_t ofs);
#endif
