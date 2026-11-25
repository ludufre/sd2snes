/* MSU-1 packs of a game (msupack.c, card overlay 2): the pre-boot pack list and the pick. */
#ifndef MSUPACK_H
#define MSUPACK_H

#include <stdint.h>

/* entries the list holds (the pack next to the ROM, its row 0, not counted) */
#define MSUPACK_MAX          32

/* the alternatives the last patch query published, 0 = none: a LOADROM pick
   (MCU_PARAM+8) counts only up to this and only for that ROM, and the launch zeroes it
   (resident, menucmd.c) */
extern uint8_t msupack_count;
extern uint32_t msupack_rom;                         /* ... and msu_pack_hash of the ROM it was for */

/* SRAM_MSUPACK_LIST_ADDR + : the dialog's title (the menu reads it, lockstep with MSUPACK_*
   in snes/memmap.i65), its row 0, its rows (IPS_NAME_LEN each, display order), the display
   order (arrival indices, MCU only) and the staged entries (MCU only, msupack.c) */
#define MSUPACK_TITLE        0x0000
#define MSUPACK_ROW0         0x0040
#define MSUPACK_NAMES        0x0100
#define MSUPACK_ORDER        0x0900
#define MSUPACK_SLOTS        0x1000

void msupack_scan(const uint8_t *rom);               /* in SNES_CMD_QUERY_IPS_PATCHES */
void msupack_pick(uint8_t idx);                      /* LOADROM's pick, 1..msupack_count */
void msupack_stage(const char *rom, const char *tag); /* a list entry's pack tag */

#endif
