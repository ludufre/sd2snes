/* Host shim for src/snes.h (run_sysinfo.sh) */
#ifndef HOST_SYSINFO_SNES_H
#define HOST_SYSINFO_SNES_H
#include <stdint.h>
typedef struct { uint8_t is_u16; uint8_t u16_cfg; uint8_t has_satellaview; } snes_status_t;
void status_save_from_menu(void);
#define SNES_CMD_SYSINFO (0x03)
uint8_t snes_get_mcu_cmd(void);
#endif
