/* Host shim for src/ff.h (run_sysinfo.sh): the volume fields and f_getfree sysinfo.c reads, and
   the f_stat / mount id sgbbios.c takes a file's identity from (scripted by sgbbios_cli.c) */
#ifndef HOST_SYSINFO_FF_H
#define HOST_SYSINFO_FF_H
#include <stdint.h>
typedef uint32_t DWORD;
typedef uint16_t WORD;
typedef uint8_t BYTE;
typedef unsigned int UINT;
typedef char TCHAR;
typedef int FRESULT;
#define FR_OK 0
typedef struct { DWORD n_fatent; uint8_t csize; } FATFS;
typedef struct {
  DWORD fsize; WORD fdate; WORD ftime; BYTE fattrib; TCHAR fname[13]; DWORD fclust;
  TCHAR *lfname; UINT lfsize;
} FILINFO;
extern FATFS fatfs;
FRESULT f_getfree(const TCHAR *path, DWORD *nclst, FATFS **fs);
FRESULT f_stat(const TCHAR *path, FILINFO *fno);
WORD ff_vol_id(void);
#endif
