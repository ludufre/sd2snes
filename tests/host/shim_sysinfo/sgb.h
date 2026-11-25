/* Host shim for src/sgb.h (run_sysinfo.sh): the BIOS states (same values), the two path buffers
   and the CRC walk sgbbios.c calls (scripted by sgbbios_cli.c) */
#ifndef HOST_SYSINFO_SGB_H
#define HOST_SYSINFO_SGB_H
#include <stdint.h>
extern char SGBFW[30];
extern char SGBSR[30];
enum { SGB_BIOS_CHECK = 0, SGB_BIOS_OK = 1, SGB_BIOS_MISMATCH = 2, SGB_BIOS_MISSING = 3 };
uint8_t file_crc32(const uint8_t *path, uint32_t *crc_out);
uint8_t sgb_bios_state(void);
#endif
