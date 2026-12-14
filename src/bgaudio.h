#ifndef BGAUDIO_H
#define BGAUDIO_H
/* Background audio of the menu: what goes on playing behind the menu after its screen closed. */
#include <stdint.h>

#define BGP_F_ON            0x01   /* SRAM_BGPLAY_ADDR + 2, lockstep with BGP_F_* in snes/memmap.i65 */
#define BGP_F_DUE           0x02

/* bgspc_aux (card overlay 6, menuaux.c) */
#define BGSPC_LEN           0      /* the staged .spc's length, s (play + fade); 0 = none */
#define BGSPC_NEXT          1      /* path = the next .spc of its folder; 0 = none */
#define BGSPC_BAD           0xFFFFFFFFUL   /* BGSPC_LEN: no "SNES-SPC700" staged */

void bgaudio_publish(void);
void bgaudio_cmd(void);
void bgaudio_gate(uint8_t cmd);    /* before every menu command: what ends the background audio */
void bgaudio_idle(void);
int  bgaudio_stage(void);          /* SNES_CMD_LOAD_MENU_SPC: 1 = the background track (or silence) staged */
int  bgaudio_active(void);
void bgaudio_clear(void);
void bgaudio_forget(void);         /* the memory test zeroed bank $FF: RAM only */
uint32_t bgspc_aux(uint8_t *path, uint8_t op);   /* card overlay 6 */
/* radio.c (here, not in radio.h: that one is the host's contract) */
void radio_background(void);
void radio_stop_host(void);
void radio_drain(void);
void radio_menu_pump(void);

#endif
