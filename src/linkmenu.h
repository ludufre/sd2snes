/* sd2snes - the menu commands of the online rooms (netblk.h, "Rooms"), linkmenu.c.
   Both work on the game menucmd.c put in file_lfn (a list entry raw for link_game_from,
   its ROM part for link_fp_from).  Card overlay 4: with no overlay neither writes
   its answer, which the menu reads as an older firmware (LR_G_PENDING left as it was). */
#ifndef LINKMENU_H
#define LINKMENU_H

#include <stdint.h>

void link_game_from(void);   /* SNES_CMD_LINK_GAME */
void link_fp_from(uint8_t want);   /* SNES_CMD_LINK_FP, `want` = the header classes asked */

#endif
