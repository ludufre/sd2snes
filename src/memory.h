/* sd2snes - SD card based universal cartridge for the SNES
   Copyright (C) 2009-2010 Maximilian Rehkopf <otakon@gmx.net>
   AVR firmware portion

   Inspired by and based on code from sd2iec, written by Ingo Korb et al.
   See sdcard.c|h, config.h.

   FAT file system access based on code by ChaN, Jim Brain, Ingo Korb,
   see ff.c|h.

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; version 2 of the License only.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program; if not, write to the Free Software
   Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA

   memory.h: RAM operations
*/

#ifndef MEMORY_H
#define MEMORY_H

#include <stddef.h>
#include CONFIG_MCU_H
#include "smc.h"
/* PSRAM/BSRAM address map.  Included here because nearly every user of this
   header wants both halves. */
#include "memmap.h"

extern char current_filename[];

#define LOADROM_WITH_SRAM   (1)
#define LOADROM_WITH_RESET  (2)
#define LOADROM_WAIT_SNES   (4)
#define LOADROM_WITH_FPGA   (8)
#define LOADROM_WITH_COMBO  (16)

#define LOADRAM_AUTOSKIP_HEADER (1)

#define SAVE_BASEDIR    ("/sd2snes/saves/")

#define min(a,b) \
 ({ __typeof__ (a) _a = (a); \
 __typeof__ (b) _b = (b); \
 _a < _b ? _a : _b; })

uint32_t load_rom(uint8_t* filename, uint32_t base_addr, uint8_t flags);
/* The game SDK's question (sdk_abi.h, THE USER'S ANSWER): set by menucmd_launch_rom around a load
   from the menu's lists, the only one that may ask; sdk_consent_commit stores the answer after the
   load (0 = nothing to store or stored). */
extern uint8_t sdk_may_ask;
int sdk_consent_commit(void);
extern uint8_t load_bare;
#define LOAD_BARE_CFG(c) do {                                                        \
    (c)->enable_ingame_hook = 0; (c)->enable_ingame_buttons = 0;                     \
    (c)->r213f_override = 0; (c)->onechip_transient_fixes = 0; (c)->ra_enable = 0;   \
    (c)->enable_autosave = 1;                                                        \
  } while(0)
/* The music player's ROM (snesamp.h) keeps the in-game hook, the way back to the menu, and goes
   without the rest that would patch it or write to its screen and memory. */
#define SNESAMP_CFG(c) do {                                                          \
    (c)->enable_ingame_savestate = 0; (c)->enable_cheat_overlay = 0;                 \
    (c)->r213f_override = 0; (c)->onechip_transient_fixes = 0; (c)->ra_enable = 0;   \
  } while(0)
/* The info screen: 1 = the game in `path` asks for the SDK and its stored answer is Y (it loads with
   the window open, without RetroAchievements). */
int sdk_file_allowed(const uint8_t *path);
/* How the last load_rom's stream of the file into PSRAM ended: 0 = to the end of the file, a FatFs
   error, or 0xff = it stopped before the end.  The menu's load checks it (main.c): a menu image
   that is not whole is never booted. */
extern uint8_t load_stream_res;
/* abort a game load with the menu's popup (code + basename) and the NACK; returns 0 */
uint32_t load_abort_missing(uint8_t flags, int err, const char *name);
extern uint8_t exp_warn_dismissed;   /* the experimental-core box said "don't warn again"; see menucmd_launch_rom */
void assert_reset(void);
void init(uint8_t *filename);
uint8_t menu_cap_feat(void);   /* MENU_CAP_FEAT_* of the menu image in PSRAM, 0 without the marker */
void deassert_reset(void);
uint32_t load_spc(uint8_t* filename, uint32_t spc_data_addr, uint32_t spc_header_addr);
uint32_t load_spc_region(uint8_t* filename, uint32_t base, uint32_t len, uint32_t spc_data_addr, uint32_t spc_header_addr);
int menu_spc_pick_random(uint8_t *out, int outsize);   /* spcload.c: 1 = a track drawn */
/* Multi-slot battery SRAM (CICLO 2). SRM_SLOT_COUNT slots: internal index 0..3,
   UI "SLOT 1..4". Slot 0 = the legacy <stem>.srm (byte-identical); slots 1..3 =
   <stem>.02/03/04.srm. Gated by CFG.enable_sram_slots (OFF -> srm_slot forced 0). */
#define SRM_SLOT_COUNT 4
/* The game's Link Play save (netblk.h, THE SHARED SAVE): <stem>.lp.srm, beside the slots and never
   one of them.  The live slot of a load in the Link Play mode (srm_slot), so a session's save can
   only ever reach that file; the saves screen's "Link Play" row (SAVES_SLOT_LP). */
#define SRM_SLOT_LP 4
extern uint8_t srm_slot;      /* LIVE session slot used for save/load naming. Set once in
                                 migrate_and_load_srm (game load), IMMUTABLE for the session so
                                 an in-game slot switch can never misroute an autosave. */
extern uint8_t srm_slot_sel;  /* selected/next slot (== sidecar). == srm_slot at load; the in-game
                                 SET command writes the sidecar + updates this; applies next load. */
/* Build the slot's file extension (".srm" for slot 0, ".0N.srm" N=slot+1 for 1..3, ".lp.srm" for
   SRM_SLOT_LP) into ext (8 bytes at least). */
void srm_slot_ext(char *ext, size_t extlen, uint8_t slot);
/* Read the game's SaveGameSlot (its per-game file, gameopt.h) into srm_slot/srm_slot_sel (both 0 when
   CFG off / absent / invalid). Called at game load. Bounded (one f_read). */
void srm_slot_load(uint8_t *filename);
/* Write the sidecar (in-game SET). Updates srm_slot_sel; NEVER touches the live srm_slot.
   Bounded (one f_write). */
void srm_slot_save(uint8_t *filename, uint8_t slot);
uint8_t slot_sidecar_state(const char *src);   /* the savestate slot (0..3) a game starts with */
void slot_sidecar_state_set(const char *src, uint8_t ss);

/* The menu's saves screen and the in-game SAVES tab: SAVES_BLK (SRAM_SAVES_ADDR in
   memmap.h, lockstep with SAVES_BLK / SVB_* in snes/memmap.i65).  A header, then one
   entry per slot: the four battery saves, then the four savestates, then the Link Play save
   (SAVES_LP_INDEX, the menu only). */
#define SAVES_SLOTS         4
#define SS_SLOT_COUNT       4
#define SAVES_KIND_SRM      0
#define SAVES_KIND_STATE    1
#define SAVES_VERSION       2         /* 2: SAVES_E_CLOUD / _FDATE / _FTIME and SAVES_HF_CLOUD */
#define SAVES_HDR_SIZE      8
#define SAVES_H_MAGIC       0         /* 'S','V'; the menu zeroes +0 before asking */
#define SAVES_H_VERSION     2
#define SAVES_H_RESULT      3         /* SAVES_RES_* of the last action */
#define SAVES_H_SRM_SEL     4         /* the battery-save slot the game starts with, 0..3 */
#define SAVES_H_SS_SEL      5         /* the savestate slot the game starts with, 0..3 */
#define SAVES_H_FLAGS       6
#define SAVES_HF_SRM_SLOTS  0x01      /* EnableSramSlots: slots 2..4 of the battery saves */
#define SAVES_HF_SS_SLOTS   0x02      /* EnableSavestateSlots: slots 2..4 of the savestates */
#define SAVES_HF_STATES     0x04      /* the savestate entries were staged (the menu) */
#define SAVES_HF_CLOUD      0x08      /* SAVES_E_CLOUD holds what the host's CLOUDIDX says (netblk.h) */
#define SAVES_HF_LP         0x10      /* the Link Play save's entry (SAVES_LP_INDEX) is the screen's: the file
                                         is there (the menu; savesop.c) */
#define SAVES_ENTRY_SIZE    32
#define SAVES_E_FLAGS       0
#define SAVES_EF_EXISTS     0x01
#define SAVES_E_DATE        1         /* "DD/MM/YYYY HH:MM" in the menu language's order, NUL */
#define SAVES_DATE_LEN      17
#define SAVES_E_SIZE        18        /* "8 KB", NUL */
#define SAVES_SIZE_LEN      8
#define SAVES_E_CLOUD       26        /* SAVES_CLOUD_*, valid with SAVES_HF_CLOUD */
#define SAVES_E_FDATE       28        /* u16: the file's FAT date (0 = no file) */
#define SAVES_E_FTIME       30        /* u16: the file's FAT time */
#define SAVES_CLOUD_NONE    0         /* nothing to say: no file anywhere, or the index is partial */
#define SAVES_CLOUD_NO      1         /* the file has no copy in the cloud */
#define SAVES_CLOUD_OK      2         /* the cloud's copy has the file's size and date */
#define SAVES_CLOUD_PEND    3         /* the cloud's copy differs: an upload is still to come */
#define SAVES_CLOUD_ONLY    4         /* no file on the card, a copy in the cloud */
#define SAVES_CLOUD_UNKNOWN 5         /* the cloud could not be asked: the index says CI_F_UNAVAIL */
#define SAVES_SLOT_LP       SRM_SLOT_LP   /* the battery saves' "slot" of the Link Play save */
#define SAVES_LP_INDEX      (2 * SAVES_SLOTS)   /* its entry: after the savestates' */
#define SAVES_ENTRIES       (2 * SAVES_SLOTS + 1)
#define SAVES_BLK_SIZE      (SAVES_HDR_SIZE + SAVES_ENTRIES * SAVES_ENTRY_SIZE)
#define SAVES_OP_INFO       0         /* SNES_CMD_SAVES MCU_PARAM+9 */
#define SAVES_OP_USE        1
#define SAVES_OP_COPY       2
#define SAVES_OP_DELETE     3
#define SAVES_OP_CLOUDPATH  4         /* the slot's card path into WIFI_BLK + WQ_REQ (netblk.h), NUL-terminated;
                                         SAVES_RES_FAIL when it has no name or is longer than 159 */
#define SAVES_RES_OK        0
#define SAVES_RES_FAIL      1
uint8_t saves_stage(const char *src, uint8_t states, uint8_t result);
/* slot `slot` of `kind` into its SAVES_BLK entry (zero when the file is absent or `on` is 0) */
void saves_entry(const char *src, uint8_t kind, uint8_t slot, uint8_t on);
/* the file of slot `slot` (0..3, SAVES_SLOT_LP for the battery saves) of `kind` for the saves keyed
   off src; -1 = no name */
int saves_path(char *p, int n, const char *src, uint8_t kind, uint8_t slot);
void saves_command(const char *src, uint8_t op, uint8_t kind, uint8_t slot, uint8_t dst);

uint32_t migrate_and_load_srm(uint8_t *filename, uint32_t base_addr);
uint32_t load_sram(uint8_t* filename, uint32_t base_addr);
uint32_t load_sram_offload(uint8_t* filename, uint32_t base_addr, uint8_t flags);
uint32_t load_sram_rle(uint8_t* filename, uint32_t base_addr);
uint32_t load_bootrle(uint32_t base_addr);
void load_dspx(const uint8_t* filename, uint16_t coretype);
void sram_hexdump(uint32_t addr, uint32_t len);
uint8_t sram_readbyte(uint32_t addr);
uint16_t sram_readshort(uint32_t addr);
uint32_t sram_readlong(uint32_t addr);
void sram_writebyte(uint8_t val, uint32_t addr);
void sram_writeshort(uint16_t val, uint32_t addr);
void sram_writelong(uint32_t val, uint32_t addr);
uint16_t sram_readblock(void* buf, uint32_t addr, uint16_t size);
/* bounded twin (CONFIG_FDS, the FDS session module): 0 = the FPGA did not answer */
uint16_t sram_read_to(void *buf, uint32_t addr, uint16_t size);
uint16_t sram_readstrn(void* buf, uint32_t addr, uint16_t size);
uint16_t sram_writestrn(void* buf, uint32_t addr, uint16_t size);
void sram_readlongblock(uint32_t* buf, uint32_t addr, uint16_t count);
uint16_t sram_writeblock(void* buf, uint32_t addr, uint16_t size);
void save_srm(uint8_t* filename, uint32_t sram_size, uint32_t base_addr);
void saveinfo_stage(uint8_t *filename);
/* The name a game's sidecars in /sd2snes/saves are keyed off: the patch of a patched
   load, the ROM otherwise (what the .srm and the per-game .yml use). */
const char *game_sidecar_src(uint8_t *filename);
extern uint8_t current_ips_srm_source[256];
extern uint8_t current_ips_flags;
void load_picks_reset(const uint8_t *rom);
extern uint8_t rom_export_active;
extern uint32_t patch_export_size;
extern uint8_t patch_last_ok;
/* PSRAM -> file.  save_sram replaces the file (states, exports); save_battery writes a
   battery save in place, so a power cut can never leave it at 0 bytes (memory.c). */
#define SAVE_NEW      0x08   /* FA_CREATE_ALWAYS */
#define SAVE_INPLACE  0x10   /* FA_OPEN_ALWAYS */
int  save_sram_mode(uint8_t* filename, uint32_t sram_size, uint32_t base_addr, uint8_t mode, uint32_t *crc);
#define save_sram(f, s, b)     save_sram_mode((f), (s), (b), SAVE_NEW, NULL)
#define save_battery(f, s, b)  save_sram_mode((f), (s), (b), SAVE_INPLACE, NULL)
/* save_sram that also takes the CRC-32 of what it writes into *c (running value) */
#define save_sram_crc(f, s, b, c) save_sram_mode((f), (s), (b), SAVE_NEW, (c))
uint32_t calc_sram_crc(uint32_t base_addr, uint32_t size, uint32_t crc);
uint16_t calc_sram_sum(uint32_t base_addr, uint32_t size);
uint8_t sram_reliable(void);
void sram_memset(uint32_t base_addr, uint32_t len, uint8_t val);

/* BS 8M Memory Pack (the BS_PACK_ADDR/BS_PACK_SIZE region lives in memmap.h). */
uint8_t load_bs_pack(uint8_t* filename);  /* returns 1 if a real pack was loaded */
int  save_mpk(uint8_t* filename, uint32_t addr); /* <rom>.mpk from addr; 1 = written */
uint32_t calc_sram_crc_raw(uint32_t addr, uint32_t size, uint32_t crc); /* no reset bail: the read is stable (reset held, or ROM) */
/* .srm path of the live slot for a game load (reads the slot sidecar), NO legacy migration:
   used by the NES battery (nesave.c), whose file must never be renamed out of the ROM folder. */
int srm_path_for_load(char *buf, size_t buflen, uint8_t *filename);
int srm_path_for_save(char *buf, size_t buflen, uint8_t *filename); /* live slot, folder created */
/* BS-X base-unit (.sfc city) Memory Pack: persistent <sfc>.mpk at the WRITABLE
   SRAM_BSX_BASE_PACK_ADDR (memmap.h) */
void load_bs_baseunit_pack(uint8_t* filename);

#define PLAYER_TURBO_OFS    0x7FF2L
#define PLAYER_TURBO_MAGIC  0x54

#endif
