/* Host shim for src/diskio.h (run_sysinfo.sh): the card's state, set by the case */
#ifndef HOST_SYSINFO_DISKIO_H
#define HOST_SYSINFO_DISKIO_H
#include <stdint.h>
#include "ff.h"                     /* BYTE */
enum diskstates { DISK_CHANGED = 0, DISK_REMOVED, DISK_OK, DISK_ERROR };
extern volatile enum diskstates disk_state;
extern int sd_offload, sd_offload_tgt;
typedef struct { uint8_t validbytes, maxpage, disktype, sectorsize; uint32_t sectorcount; } diskinfo0_t;
#endif
