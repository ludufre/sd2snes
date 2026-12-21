#ifndef CHEAT_H
#define CHEAT_H

/* sd2snes cheat capabilities:
 *  -  6 ROM patches
 *  - 20 WRAM patches
 *  - in-game button shortcuts to en/disable cheats
 */

/* menu cheat structure:
 *  I. 1 byte: number of following cheat records
 * II. n cheat records
 */

/* cheat record structure:
 *  1 byte : flags (bit 7: cheat enabled; bit 6-0: reserved)
 * 40 bytes: cheat description
 *  1 byte : number of patches for this cheat
 *  N TIMES:
 *     3 bytes: cheat address + bank
 *     1 byte : patch value
 */

#include CONFIG_MCU_H
#include "cheatcode.h"

#define CHEAT_BASEDIR   ("/sd2snes/cheats/")

#define CHEAT_FLAG_ENABLE (0x80)
#define CHEAT_FLAG_OPTIONS (0x40)
#define CHEAT_FLAG_NOTES   (0x20)
#define CHEAT_FLAG_E_NAME  (0x10)
#define CHEAT_FLAG_E_CODES (0x08)
#define CHEAT_FLAG_WRAM    (0x04)
#define CHEAT_NUM_CODES_PER_CHEAT (40)
/* WRAM cheats are emitted as a 6-byte LDA/STA/RTS chain starting at
   SNESCMD_WRAM_CHEATS; the chain must stay below the next snescmd vector
   (SNESCMD_NMI_RESET). 20 matches the documented capability with margin. */
#define CHEAT_WRAM_MAX (20)
/* Records live in the $D00000 PSRAM bank group D0..D3 (512 * 512 bytes). */
#define CHEAT_RECORD_MAX (512)

/* PSRAM-patched ROM cheats (no FPGA comparators): per-record spare tail.
   Record slot layout is flags(1)+desc(254)+numpatches(1)+patches(40*4)=416
   bytes; the remaining 96 bytes of the 512-byte slot store, per code, the
   original ROM byte and an "applied to the image" flag so a cheat can be
   toggled off by restoring the byte. */
#define CHEAT_REC_ORIG_OFS    (416)
#define CHEAT_REC_APPLIED_OFS (456)
#define CHEAT_REC_SRC_OFS     (496)
#define CHEAT_REC_NEWSRC_OFS  (504)

#define CHEAT_TMP_FILE ("/sd2snes/cheats/~cheats.tmp")

typedef struct {
  uint32_t head;
  uint32_t tail;
  uint32_t size;
} cheat_yml_src_t;

/* Apply/restore ROM codes directly into the loaded ROM image in PSRAM.
   Active only on builds/cores without the FPGA cheat comparators (mk2 SA-1);
   no-op otherwise. Idempotent; call sites: deassert_reset() (after every
   image mutation: stream, IPS/BPS, recore) and the in-game reprogram. */
void cheat_rom_psram_apply(void);
uint8_t cheat_rom_psram_mode(void);

/* In-game cheat overlay names: a SLIDING WINDOW of CHEAT_NAME_INGAME_MAX descriptions in the
 * SNES-visible BSRAM window (SRAM_CHEAT_NAMES_ADDR, $FF8000). The canonical PSRAM records at
 * $D00000 hold the full descriptions, but during a game that bank IS the game's own ROM, so the
 * in-game overlay cannot reach them — it reads these BSRAM copies. The base-0 window (first 64)
 * is staged at game load (zero extra cost); when the user scrolls past it the overlay requests a
 * re-based window via CMD_CHEAT_NAMES_WINDOW and the MCU restages 64 names from the records into
 * $FF8000. So the overlay lists ALL cheats (up to CHEAT_RECORD_MAX) without growing the game-load
 * staging. 64*64 = 4 KB at $FF8000..$FF8FFF. LEN is a power of two so the window offset
 * ((idx - base)*LEN) is a simple shift. */
#define CHEAT_NAME_INGAME_MAX (64)
#define CHEAT_NAME_INGAME_LEN (64)

/* Re-stage the 64-name window for absolute cheat indices [base, base+64) from the canonical
 * $D00000 records into SRAM_CHEAT_NAMES_ADDR, then publish `base` to SRAM_CHEAT_WIN_BASE_ADDR.
 * Served on CMD_CHEAT_NAMES_WINDOW while the SNES is frozen in the overlay. Bounded (64 reads,
 * no SD, no YAML); slots past the cheat count are staged empty. */
void cheat_stage_names_window(int base);

typedef union _cheat_patch_record {
  struct __attribute__ ((__packed__)) _patch_fields {
    uint8_t  patchvalue;
    uint16_t patchaddr;
    uint8_t  patchbank;
  } fields;
  uint32_t code;
} cheat_patch_record_t;

typedef struct __attribute__ ((__packed__)) _cheat_record {
  uint8_t flags;
  char description[254];
  uint8_t numpatches;
  cheat_patch_record_t patches[40];
} cheat_record_t;

static inline uint8_t cheat_code_is_wram(uint32_t code) {
  return ((code & 0xfe000000) == 0x7e000000)
        || (!(code & 0x40000000)
            && ((code & 0xffff00) < 0x200000));
}

/* deploy all cheats to SNES code / FPGA */
void cheat_program(void);

/* deploy a single cheat record */
void cheat_program_single(cheat_patch_record_t *cheat);

/* deploy ROM cheat to FPGA */
void cheat_program_rom_cheat(int index, cheat_patch_record_t *cheat);

/* deploy WRAM cheat to SNES code */
void cheat_program_ram_cheat(int index, cheat_patch_record_t *cheat);

/* load CHT file to RAM */
void cheat_load_to_menu(int index, cheat_record_t *cheat);
void cheat_save_from_menu(int index, cheat_record_t *cheat);

/* enable/disable ROM cheats + hooks */
void cheat_enable(int enable);
void cheat_nmi_enable(int enable);
void cheat_irq_enable(int enable);
void cheat_holdoff_enable(int enable);
void cheat_buttons_enable(int enable);
void cheat_wram_present(int enable);
extern uint8_t cheat_hook_on;   /* the NMI hook cheat_program armed for this game */

#ifdef CONFIG_RA_SNAP
/* RetroAchievements client on the USB port (see cheat.c) */
extern uint8_t ra_hardcore;
extern uint8_t ra_off;           /* RetroAchievements off for this game: no capture */
extern uint8_t ra_hook_forced;   /* Mk.II: the hook armed for the capture with EnableIngameHook off */
extern uint8_t ra_follow;        /* RetroAchievements on for this game and a host ready to follow it */
void ra_snap_reset(void);
#endif

/* read cheats from YAML file and convert to SNES structure.  Also records the
   resolved .yml path in SRAM_CHEAT_YML_PATH_ADDR for cheat_yaml_save_current. */
void cheat_yaml_load(uint8_t *romfilename);
/* save SNES structure as YAML file, only when the list changed since the load (a toggle,
   or an earlier write that failed).  0 = nothing to write or written, non-zero = the SD
   refused (the menu reads it as CHEAT_EDIT_RES_SAVEFAIL in the CHEAT_EDIT result byte) */
int cheat_yaml_save(uint8_t *romfilename);
/* rewrite the .yml the last cheat_yaml_load opened (cheat editor: the list being
   edited is the one that came from that file).  0 = written, non-zero = nothing
   written (no path recorded, or the SD refused). */
int cheat_yaml_save_current(void);

/* toggle bit 7 of the flag byte for a cheat record (CMD_TOGGLE_CHT) */
void cheat_toggle_flag(int index);

/* fold the SNES-writable $FF0500 enable mirror back into bit 7 of every
   canonical record (the in-game toggles live only in the mirror until then) */
void cheat_sync_flags_from_mirror(void);

/* in-game live re-program (CMD_CHEAT_REPROGRAM): cheat_sync_flags_from_mirror +
   re-deploy all cheats */
void cheat_reprogram_from_mirror(void);

/* per-code display string slots at SRAM_CHEAT_CODE_STRINGS_ADDR (12 B each,
   cheat_idx*512 + code_idx*12: 9 visible chars space-padded + 3 NULs).  read
   trims and NUL-terminates into a 12-byte buffer; returns 0 for a blank slot, so
   callers fall back to the raw hex form.  The array is NOT cleared between loads:
   whoever creates a record (yaml load, cheat editor, trainer) writes its strings. */
void cheat_write_code_string(int cheat_idx, int code_idx, const char *s);
int  cheat_read_code_string(int cheat_idx, int code_idx, char *out);

#endif
