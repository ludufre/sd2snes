#include "config.h"
#include "fileops.h"
#include "uart.h"
#include "memory.h"
#include "fpga.h"
#include "fpga_spi.h"
#include "snes.h"
#include "cheat.h"
#include "netblk.h"
#include "yaml.h"
#include "yamlw.h"
#include "cfg.h"
#include "sgb.h"
#include "trainer.h"
#include "savestate.h"

#include <string.h>
#include <stddef.h>
#include <stdlib.h>
#include "util.h"
#include "fontname.h"
#include "sdkgate.h"
#include "scratch.h"
#include "cheatopts.h"

extern cfg_t CFG;
extern sgb_romprops_t sgb_romprops;
extern snes_romprops_t romprops;

/* The record layout the SNES side reads at $D00000 + 512*i (cheatmenu.a65, the editor) and
   cheat_load_to_menu's second write at +256 rely on; CHEAT_REC_ORIG_OFS starts right after it. */
_Static_assert(offsetof(cheat_record_t, description) == 1 && offsetof(cheat_record_t, numpatches) == 255
               && offsetof(cheat_record_t, patches) == 256 && sizeof(cheat_record_t) == CHEAT_REC_ORIG_OFS
               && sizeof(cheat_patch_record_t) == 4, "cheat_record_t layout");

#ifndef CHEAT_START_UNIT
uint8_t rom_index;
uint8_t wram_index;
uint8_t enable_mask;

static uint8_t cheat_is_wram_cheat(uint32_t code) {
  return cheat_code_is_wram(code);
}

/* Write a code's display string into the PSRAM string region.
   Slot: SRAM_CHEAT_CODE_STRINGS_ADDR + cheat_idx*512 + code_idx*12.
   Each slot is 12 bytes: 9 visible chars (padded with spaces),
   then 3 trailing nulls. The SNES editor menu prints the first 9
   chars; the trailing nulls let save logic tell empty slots
   (buf[0]==0) apart from real ones. */
void cheat_write_code_string(int cheat_idx, int code_idx, const char *s) {
  if(cheat_idx < 0 || cheat_idx >= 512) return;
  if(code_idx < 0 || code_idx >= CHEAT_NUM_CODES_PER_CHEAT) return;

  char buf[12];
  int len = 0;
  memset(buf, 0, sizeof(buf));
  if(s) {
    /* stop at null, '#' (yaml inline comment), or whitespace at end */
    while(s[len] && s[len] != '#' && len < 11) len++;
    while(len > 0 && (s[len-1] == ' ' || s[len-1] == '\t')) len--;
    if(len > 9) len = 9;
    memcpy(buf, s, len);
  }
  /* pad to 9 visible chars */
  for(int j = len; j < 9; j++) buf[j] = ' ';

  uint32_t slot = SRAM_CHEAT_CODE_STRINGS_ADDR
                + 512u * (uint32_t)cheat_idx
                + 12u  * (uint32_t)code_idx;
  sram_writeblock(buf, slot, sizeof(buf));
}

/* Read a code's display string into the supplied 12-byte buffer.
   Trims trailing spaces and null-terminates. Returns the trimmed
   length; 0 means the slot is empty (never populated). */
int cheat_read_code_string(int cheat_idx, int code_idx, char *out) {
  uint32_t slot = SRAM_CHEAT_CODE_STRINGS_ADDR
                + 512u * (uint32_t)cheat_idx
                + 12u  * (uint32_t)code_idx;
  sram_readblock(out, slot, 12);
  int len = 0;
  while(len < 9 && out[len] != 0) len++;
  while(len > 0 && out[len-1] == ' ') len--;
  out[len] = 0;
  return len;
}

/* Decode common HTML character entity references in place. Some
   community cheat YAML files (gamehacking.org dumps in particular)
   contain entities like &quot; in description strings; the menu would
   otherwise show them verbatim.  The implementation lives in yaml.c and is
   shared with the patch metadata reader, so both sides accept the same forms. */

#else
extern uint8_t rom_index, wram_index, enable_mask;
#endif
#if !defined(CHEAT_SPLIT) || defined(CHEAT_START_UNIT)
static void cheat_init(void) {
  rom_index = 0;
  wram_index = 0;
  enable_mask = 0;
  snescmd_writebyte(ASM_RTS, SNESCMD_WRAM_CHEATS);
}
#endif
#ifndef CHEAT_START_UNIT

uint8_t cheat_hook_on;

#endif
#ifdef CONFIG_RA_SNAP
/* PROTOTYPE: per-frame capture for an external RetroAchievements client (the
   network board on the USB port). The first entry of the WRAM cheat chain (run
   by the NMI hook before the game's own NMI handler) is a JSL to a dispatcher in
   PSRAM: selector 0 returns at once, 1 and 2 jump to one of two code areas that
   the client writes over USB (VPUT) and then selects with a one-byte write, so
   the routine running is never the one being written. The client's routine
   DMAs the WRAM its achievement set reads to $21FE, which the FPGA (ctx.v)
   captures to $DF2000, and keeps a sequence number at RA_SNAP_BUF (+0 first, +8
   last). $DB-$DF is the menu's directory buffer, idle in game; the hook opens
   $C0-$FF to the SNES (IS_PATCH). The selector starts at 0 on every game load.
   RA_SNAP_BUF+0x12 carries flags (+0x13 = 'F' says they were written by this
   firmware) the client needs anyway: RA_SNAP_F_PATCHED says an IPS/BPS patch was
   applied at load, so the ROM file it hashed is not the game running.

   THE MODE is decided once, at the game's load (ra_snap_reset, before cheat_program
   and savestate_program), and lasts until the next game load. Who decides depends on
   the menu the firmware loaded last (NB_CAP_RA_CFG in NETBLK's caps byte, written by
   netblk_menu from the menu image's MENU_CAP_FEAT_RA):
     host  = NETBLK's host area holds this boot's host ('H','S', netblk.h)
     ready = host and its flags have NB_HS_F_RA (module on, account connected) or
             NB_HS_F_HC (what a host that predates NB_HS_F_RA sets with its account
             and module on)
     NB_CAP_RA_CFG set (the menu has the RetroAchievements settings; CFG is the
     effective one, the game's options already over the globals):
       off       = !CFG.ra_enable
       hardcore  = CFG.ra_enable && CFG.ra_hardcore && ready && no patch applied
       hook      = Mk.II: forced on for this game when !off && ready, even with
                   EnableIngameHook off (see below); Mk.III: as EnableIngameHook says
     NB_CAP_RA_CFG clear (an older menu, which has no such settings): as before the
     menu had them, the host decides:
       off       = 0 (the capture always runs)
       hardcore  = host flags have NB_HS_F_HC && no patch applied
       hook      = as EnableIngameHook says
   Either way, the host's policy (LPOLICY, netblk.h, read only with that host's area)
   has the last word: LPOL_F_RA = off (no forced hook either), LPOL_F_RA_HC = no
   hardcore; it only takes away, never turns on what the settings left off.
   Off: entry 0 of the chain (the capture) is not installed, so the game pays nothing
   for it, and netblk_game says so in the GAME_START (NB_GF_RA_OFF); the host loads no
   achievement set.
   Hardcore: the game runs without everything RetroAchievements forbids there -- the
   user's cheat codes and the trainer's frozen values, savestates, the in-game menu
   (cheat list, trainer, cheat editor) and the hook gestures (cheats on/off, hooks off)
   -- from its first frame, and the GAME_START says NB_GF_HARDCORE. A patched game
   stays softcore; the host tells why from NB_GF_PATCHED.
   THE FORCED HOOK (Mk.II only): the host reads the WRAM from the FPGA's mirror, with or
   without the hook, but it evaluates a frame only when it sees a new one. On the Mk.III
   the base and DSP cores count the frames themselves (ctx.v: every fetch of the NMI
   vector bumps $F90440) and the host follows that count, so the hook stays the user's
   setting there. The Mk.II's cores have no such counter (the Spartan-3 does not meet
   timing with it): the only frame mark is the one the host's routine makes from the NMI
   hook, and RetroAchievements on with EnableIngameHook off would be RetroAchievements
   dead without a word. So on the Mk.II, with the mode on and a ready host, the hook is
   armed for this game anyway (ra_hook_forced), on cores that have the WRAM mirror the
   capture reads (base and DSP; on the others it could not work, and NB_GF_NOWRAM tells
   the host). Anything that times the CPU's interrupts (the Burn-in cartridge's HV TIMER
   test) then sees the hook. CFG and config.yml are left alone:
   the next game without RetroAchievements has the hook off again. NB_GF_HOOK reports
   the hook as armed. The hook is then on as if the user had turned it on, so what
   rides on it follows its own settings (savestates, in-game menu, gestures, WRAM
   cheats). A game the hook upsets is played with RetroAchievements off for it (its
   game options).

   Unlocks are the host's to show (on its own board); the firmware drives no LED for
   them. */
#define RA_SNAP_CODE_ADDR (0xDF0000L)
#define RA_SNAP_SEL_ADDR  (0xDF0040L)
#define RA_SNAP_BUF_ADDR  (0xDF1000L)
#define RA_SNAP_F_PATCHED (0x01)
#define RA_SNAP_F_MAGIC   (0x46)        /* 'F' at +0x13: the flags at +0x12 are this firmware's */
#define RA_HOST_ADDR      (SRAM_NETBLK_ADDR + NB_HOST)
#ifndef CHEAT_START_UNIT
uint8_t ra_hardcore;
uint8_t ra_off;
uint8_t ra_hook_forced;
uint8_t ra_follow;
#endif
#if !defined(CHEAT_SPLIT) || defined(CHEAT_START_UNIT)
static const uint8_t ra_snap_code[] = {
  0xAF, 0x12, 0x42, 0x00,   /* lda @$004212   in vblank?                            */
  0x10, 0x12,               /* bpl ret        no: a mid-frame IRQ (ra_snap_install) */
  0xAF, 0x40, 0x00, 0xDF,   /* lda @$DF0040   selector (A 8-bit in the hook)        */
  0xF0, 0x0C,               /* beq ret        0: nothing installed                  */
  0xC9, 0x01,               /* cmp #$01                                             */
  0xD0, 0x04,               /* bne area2                                            */
  0x5C, 0x00, 0x01, 0xDF,   /* jml $DF0100    area 1                                */
  0x5C, 0x80, 0x08, 0xDF,   /* jml $DF0880    area 2                                */
  0x6B,                     /* ret: rtl                                             */
};

/* The host area's flags, or 0 while no host has written it.  The firmware zeroes
   the area at boot (netblk_init), so 'H','S' is this boot's host.  *pol = the low
   byte of what that host's policy turns off (LPOLICY, netblk.h: LPOL_F_RA and
   LPOL_F_RA_HC live there), 0 without a host or a policy. */
static uint8_t ra_host_read(uint8_t *pol) {
  uint8_t h[NB_HS_FLAGS + 1];
  uint8_t p[LPOL_O_FEATURES + 1];
  *pol = 0;
  sram_readblock(h, RA_HOST_ADDR, sizeof(h));
  if(h[NB_HS_MAGIC] != 'H' || h[NB_HS_MAGIC + 1] != 'S' || h[NB_HS_VER] < NB_HS_VERSION) return 0;
  sram_readblock(p, SRAM_LPOLICY_ADDR, sizeof(p));
  if(p[LPOL_O_MAGIC] == LPOL_MAGIC0 && p[LPOL_O_MAGIC + 1] == LPOL_MAGIC1 && p[LPOL_O_VERSION] == LPOL_VERSION)
    *pol = p[LPOL_O_FEATURES];
  return h[NB_HS_FLAGS];
}

/* Once per game load (init): the mode (above), then dispatcher, empty header and
   selector 0. */
void ra_snap_reset(void) {
  uint8_t hdr[32];
  uint8_t pol;
  uint8_t flags = ra_host_read(&pol);
  uint8_t patched = current_ips_srm_source[0] != 0;
  if(sram_readbyte(SRAM_NETBLK_ADDR + NB_H_CAPS) & NB_CAP_RA_CFG) {
    uint8_t ready = (flags & (NB_HS_F_RA | NB_HS_F_HC)) != 0;
    ra_off = !CFG.ra_enable;
    ra_hardcore = !ra_off && CFG.ra_hardcore && ready && !patched;
#ifdef CONFIG_MK2
    /* only where the hook is off, and the core mirrors WRAM (NB_GF_NOWRAM, netblk.c) */
    ra_hook_forced = !ra_off && ready && !CFG.enable_ingame_hook
                     && (!romprops.fpga_conf || romprops.fpga_conf == FPGA_BASE
                         || romprops.fpga_conf == FPGA_DSP);
#else
    ra_hook_forced = 0;   /* the core counts the frames (above): the hook is the user's */
#endif
  } else {
    ra_off = ra_hook_forced = 0;
    ra_hardcore = (flags & NB_HS_F_HC) && !patched;
  }
  /* Link Play (netblk.h, LPARM), a game with the SDK's window open (sdk_abi.h: a game that talks
     to the network is not followed), or the host's policy turning RetroAchievements off (LPOLICY):
     no capture and no forced hook, whoever decides above */
  if(linkplay_on || sdk_status == IDREG_SDK_OPEN || (pol & LPOL_F_RA)) {
    ra_off = 1;
    ra_hardcore = ra_hook_forced = 0;
  }
  if(pol & LPOL_F_RA_HC) ra_hardcore = 0;   /* the policy's softcore: nothing locked down */
  /* a host that will follow this game reads its memory every frame: the game loop then keeps its
     own long stretches without the USB short (snes_main_loop's SaveRAM CRC piece, main.c) */
  ra_follow = !ra_off && (flags & (NB_HS_F_RA | NB_HS_F_HC)) != 0;
  printf("RA: off=%d hardcore=%d hook=%d follow=%d\n", ra_off, ra_hardcore, ra_hook_forced, ra_follow);
  memset(hdr, 0, sizeof(hdr));
  hdr[0x12] = patched ? RA_SNAP_F_PATCHED : 0;
  hdr[0x13] = RA_SNAP_F_MAGIC;
  sram_writeblock((void *)ra_snap_code, RA_SNAP_CODE_ADDR, sizeof(ra_snap_code));
  sram_writeblock(hdr, RA_SNAP_BUF_ADDR, sizeof(hdr));
  sram_writebyte(0, RA_SNAP_SEL_ADDR);
}
#endif
#if !defined(CHEAT_SPLIT) || defined(CHEAT_START_UNIT)

/* Every cheat_program: only the chain entry. Resetting the selector here (as the
   first version did) unhooked the client's routine whenever the in-game menu
   closed, since closing it reprograms the cheats.
   The entry costs every interrupt the hook takes, and with the IRQ hook that is every
   IRQ of the frame: a game that times its picture off a mid-frame IRQ shows it (Dirt
   Trax FX: lines of garbage above the picture whenever ~10 cycles were added to its
   IRQs, nothing with 200 cycles added at the vblank entries; measured in hardware on
   both boards). The client's routine only works in vblank (it returns at once on any
   other entry), so the dispatcher (ra_snap_code) tests the vblank flag first and a
   mid-frame IRQ leaves after ~22 cycles instead of ~36. */
static void ra_snap_install(void) {
  /* entry 0 of the chain: jsl, two nops to keep the 6-byte stride, rts */
  fpga_set_snescmd_addr(SNESCMD_WRAM_CHEATS);
  fpga_write_snescmd(ASM_JSL);
  fpga_write_snescmd(RA_SNAP_CODE_ADDR & 0xff);
  fpga_write_snescmd((RA_SNAP_CODE_ADDR >> 8) & 0xff);
  fpga_write_snescmd(RA_SNAP_CODE_ADDR >> 16);
  fpga_write_snescmd(0xEA);
  fpga_write_snescmd(0xEA);
  fpga_write_snescmd(ASM_RTS);
  wram_index = 1;
}

/* The client follows a game only on the cores that mirror the WRAM at $F50000 (base
   and DSP; netblk.c says NB_GF_NOWRAM for the others, and the client then loads no
   set). Anywhere else the capture entry would only cost the game time on every
   interrupt, so it is not installed there. */
static uint8_t ra_snap_useful(void) {
  return !romprops.fpga_conf || romprops.fpga_conf == FPGA_BASE || romprops.fpga_conf == FPGA_DSP;
}
#endif
#endif

#if !defined(CHEAT_SPLIT) || defined(CHEAT_START_UNIT)

void cheat_program() {
  cheat_record_t cheat;
  uint32_t cheat_record_addr = SRAM_CHEAT_ADDR;
  int cheat_count;
  int cheat_index;

  cheat_count = sram_readshort(SRAM_NUM_CHEATS);
  if(cheat_count > CHEAT_RECORD_MAX) cheat_count = CHEAT_RECORD_MAX;

  if(linkplay_on) cheat_count = 0;   /* Link Play (netblk.h, LPARM): the game runs as the ROM is */
  printf("cheat_program: %d cheats present\n", cheat_count);
  /* get list of activated cheats from menu */
  cheat_init(); /* reset counters and state */
#ifdef CONFIG_RA_SNAP
  /* the snapshot needs the WRAM chain to run every frame, so the FPGA cheat
     switch is forced on below; the master switch then only gates the user's
     codes, here.  With RetroAchievements off for this game none of that: no
     capture entry, and the switch is the user's, as without the client. The same
     on a core the client does not follow (ra_snap_useful): no entry there. */
  uint8_t ra_cap = !ra_off && ra_snap_useful();
  if(!ra_off) {
    if(ra_cap) ra_snap_install();
    if(!CFG.enable_cheats || ra_hardcore) cheat_count = 0;
    else trainer_program_freezes();
  } else
#endif
  /* the in-game trainer's frozen values go FIRST: they are the user's most recent,
     explicit request, at most 8 of the 20 WRAM patch slots (TRAINER_FREEZE_MAX) */
  trainer_program_freezes();
  for(cheat_index = 0; cheat_index < cheat_count; cheat_index++) {
    sram_readblock(&cheat, cheat_record_addr, sizeof(cheat_record_t));
    if(cheat.flags & CHEAT_FLAG_ENABLE) {
      int np = cheat.numpatches;
      if(np > CHEAT_NUM_CODES_PER_CHEAT) np = CHEAT_NUM_CODES_PER_CHEAT;   /* patches[] is fixed-size */
      for(int patch_index = 0; patch_index < np; patch_index++) {
        cheat_program_single(cheat.patches+patch_index);
      }
    }
    cheat_record_addr += 512;
  }
  /* put number of WRAM cheats + enable flag */
  snescmd_writebyte(wram_index, SNESCMD_NMI_WRAM_PATCH_COUNT);
  printf("enable mask=%02x\n", enable_mask);
  fpga_write_cheat(6, enable_mask);
#ifdef CONFIG_RA_SNAP
  cheat_enable(ra_cap ? 1 : CFG.enable_cheats);
  uint8_t hook = CFG.enable_ingame_hook || ra_hook_forced;
#else
  cheat_enable(CFG.enable_cheats);
  uint8_t hook = CFG.enable_ingame_hook;
#endif
  /* Super FX 3 maps real ROM across $C0-$FF, so the in-game hook window is
     disabled there and the hook bodies are unreachable: an armed NMI/IRQ hook
     would vector into game ROM bytes. DOOM times its display uploads off the
     IRQ (same reason the classic DOOM opts out below), so a hijacked vector
     drops whole frames to black. No in-game hooks on FX3 carts. */
  cheat_hook_on = hook && !romprops.has_fx3;
  cheat_nmi_enable(cheat_hook_on);
  cheat_irq_enable((romprops.has_fx3 || (romprops.has_gsu && !strncmp((char *)romprops.header.name, "DOOM", strlen("DOOM")))) ? 0 : hook);
  cheat_holdoff_enable(CFG.enable_hook_holdoff);
#ifdef CONFIG_RA_SNAP
  /* the gestures include cheats off / hooks off, which would stop the client's
     routine and with it the evaluation of every frame they cover */
  cheat_buttons_enable(CFG.enable_ingame_buttons && !ra_hardcore);
#else
  cheat_buttons_enable(CFG.enable_ingame_buttons);
#endif
  cheat_wram_present(wram_index);

  /* Arm the in-game cheat overlay (snes/savestate.a65 probe reads this byte).
     This byte carries ONLY the user toggle. The chip/core gating lives in
     savestate.c (savestate_program): it installs the handler that runs this probe
     only on FPGA cores that actually have the machinery the overlay needs (the
     $21xx/$42xx register shadow -- ctx.v on base/DSP/SA-1, regshadow.v on the
     other coprocessor cores, SPC7110 included). Only the SGB core lacks it, so
     there the handler is not installed and this byte is never read. Unlike an
     in-game savestate, the overlay never snapshots/restores the coprocessor's
     internal state -- it only freezes the CPU and saves/restores the PPU it took
     over -- which is why it is safe on cores whose chip has no snapshot window
     (e.g. SPC7110) even though savestates are not. */
#ifdef CONFIG_RA_SNAP
  sram_writebyte(CFG.enable_cheat_overlay && !ra_hardcore ? 1 : 0, SRAM_CHEAT_OVL_GATE_ADDR);
#else
  sram_writebyte(CFG.enable_cheat_overlay ? 1 : 0, SRAM_CHEAT_OVL_GATE_ADDR);
#endif

  /* Combo plus its complement: a new m3nu.bin can run against an old MCU that never writes
     here, so ss_init needs a way to tell a real publication from leftovers. */
  sram_writeshort(CFG.ingame_buttons_menu, SRAM_MENU_COMBO_ADDR);
  sram_writeshort((uint16_t)~CFG.ingame_buttons_menu, SRAM_MENU_COMBO_INV_ADDR);

  /* The SA-1 core arms its IRQ redirect on this; other cores ignore the command. */
  fpga_set_ovl_combo(CFG.ingame_buttons_menu);

  /* Mirror of the master cheat switch for the in-game CHEATS tab (X). The switch
     itself lives in the FPGA (cheat_enable, set above); this byte only lets the
     shell draw the current state and toggle from it. Re-published here so a
     CMD_CHEAT_REPROGRAM (overlay close) can never leave the UI out of sync with
     CFG.enable_cheats. */
  sram_writebyte(CFG.enable_cheats ? 1 : 0, SRAM_CHEAT_MASTER_ADDR);

  sgb_cheat_program();
}
#endif
#ifndef CHEAT_START_UNIT

void cheat_program_single(cheat_patch_record_t *cheat) {
  uint8_t is_wram_cheat;
  /* determine ROM or WRAM cheat */
  is_wram_cheat = cheat_is_wram_cheat(cheat->code);
  /* apply cheat to FPGA / NMI hook */
  if(is_wram_cheat) {
    if(wram_index < CHEAT_WRAM_MAX) cheat_program_ram_cheat(wram_index++, cheat);
  } else if(cheat_rom_psram_mode()) {
    /* ROM codes are patched straight into the image (no comparator slots);
       applied at deassert_reset / in-game reprogram via cheat_rom_psram_apply */
  } else if(rom_index < 6) {
    enable_mask |= (1 << rom_index);
    cheat_program_rom_cheat(rom_index++, cheat);
  }
}

void cheat_program_rom_cheat(int index, cheat_patch_record_t *cheat) {
  uint32_t code = cheat->code;
  printf("ROM cheat #%d: %04lx\n", index, cheat->code);
  fpga_write_cheat(index, code);
}

void cheat_program_ram_cheat(int index, cheat_patch_record_t *cheat) {
  uint16_t address = SNESCMD_WRAM_CHEATS + 6 * index;
  fpga_set_snescmd_addr(address);
  fpga_write_snescmd(ASM_LDA_IMM);
  fpga_write_snescmd(cheat->fields.patchvalue);
  fpga_write_snescmd(ASM_STA_ABSLONG);
  fpga_write_snescmd(cheat->fields.patchaddr & 0xff);
  fpga_write_snescmd(cheat->fields.patchaddr >> 8);
  fpga_write_snescmd(cheat->fields.patchbank);
  fpga_write_snescmd(ASM_RTS);
  printf("RAM cheat #%d: %02x%04x %02x\n", index, cheat->fields.patchbank, cheat->fields.patchaddr, cheat->fields.patchvalue);
}

/* ---- ROM cheats without FPGA comparators: patch the loaded image ---------
   On the mk2 SA-1 core the six bus comparators were removed to make room for
   the in-game cheat overlay, so ROM codes are applied by writing the byte
   straight into the ROM image in PSRAM (original byte stashed in the record's
   spare tail for restore-on-disable). This is stronger than the comparators
   on SA-1: it covers address mirrors and is visible to the SA-1 coprocessor's
   own fetches, which never went through the comparators at all. Trade-off:
   the bus->offset translation uses the SuperMMC reset-default banking (same
   mapping code databases assume); a game that rebanks a patched region at
   runtime diverges from strict bus semantics (rare, documented). */

uint8_t cheat_rom_psram_mode(void) {
#if defined(CONFIG_MK2)
  /* Mk.II SA-1, GSU and CX4 cut their FPGA ROM-cheat comparators to fit (SA-1 for
     the overlay, GSU and CX4 for the full savestate), so ROM cheats are applied to
     the PSRAM image here instead. */
  return romprops.fpga_conf == FPGA_SA1
      || romprops.fpga_conf == FPGA_GSU
      || romprops.fpga_conf == FPGA_CX4;
#elif defined(CHEAT_PSRAM_FORCE_SA1)
  /* mk3 validation build: exercise the PSRAM path with the comparators idle */
  return romprops.fpga_conf == FPGA_SA1;
#else
  return 0;
#endif
}

/* Translate a ROM-code bus address into an offset inside the loaded image,
   or -1 when the address is not ROM-backed. Mirrors collapse through the
   ROM size mask exactly like the FPGA's ROM_MASK. */
static int32_t cheat_rom_code_offset(uint32_t addr) {
  uint32_t bank = (addr >> 16) & 0xff;
  uint32_t ofs  = addr & 0xffff;
  uint32_t off;
  uint32_t mask = romprops.romsize_bytes ? (romprops.romsize_bytes - 1) : 0x3fffff;
  if(romprops.has_sa1) {
    if(bank >= 0xc0) {
      /* $C0-$FF:0000-FFFF, SuperMMC defaults xxb={0,1,2,3} = linear 4MB */
      off = ((bank - 0xc0) << 16) | ofs;
    } else if(!(bank & 0x40) && (ofs & 0x8000)) {
      /* $00-3F/$80-BF:8000-FFFF, default block = {A23,A21} */
      uint32_t blk = ((bank & 0x80) >> 6) | ((bank & 0x20) >> 5);
      off = (blk << 20) | ((bank & 0x1f) << 15) | (ofs & 0x7fff);
    } else return -1;
  } else if(romprops.fpga_conf == FPGA_GSU) {   /* GSU hybrid Lo/Hi map (address.v) */
    if(bank & 0x40) {
      /* $40-5F/$C0-DF:0000-FFFF -> SNES_ADDR[21:0]; $60-7D/$E0-FF are SAVERAM */
      if((bank & 0x60) == 0x60) return -1;
      off = addr & 0x3fffff;
    } else {
      /* $00-3F/$80-BF -> SNES_ADDR[14:0] (both halves); $6000-7FFF is SAVERAM */
      if((ofs & 0xe000) == 0x6000) return -1;
      off = ((bank & 0x7f) << 15) | (ofs & 0x7fff);
    }
  } else if(romprops.fpga_conf == FPGA_CX4) {   /* CX4: plain LoROM (cx4/address.v:79-80) */
    /* offsets < $8000 are never ROM in this map: $6000-$7FFF is the CX4 MMIO
       (address.v:91) and $70-$77:0000-$7FFF is SAVERAM (address.v:65). */
    if(!(ofs & 0x8000)) return -1;
    off = ((bank & 0x7f) << 15) | (ofs & 0x7fff);
  } else if(romprops.mapper_id == 1) {          /* LoROM (smc.c sets mapper_id=1 for (Ex)LoROM) */
    if(!(ofs & 0x8000)) return -1;
    off = ((bank & 0x7f) << 15) | (ofs & 0x7fff);
  } else if(romprops.mapper_id == 0) {          /* HiROM (smc.c sets mapper_id=0 for HiROM) */
    if(bank >= 0x40 && bank <= 0x7d) off = addr & 0x3fffff;
    else if(bank >= 0xc0)            off = addr & 0x3fffff;
    else if(!(bank & 0x40) && (ofs & 0x8000)) off = ((bank & 0x3f) << 16) | ofs;
    else return -1;
  } else return -1;                             /* ExHiROM/BSX: unsupported */
  return (int32_t)(off & mask);
}

void cheat_rom_psram_apply(void) {
  if(!cheat_rom_psram_mode()) return;
  int count = sram_readshort(SRAM_NUM_CHEATS);
  if(count < 0) count = 0;
  if(count > CHEAT_RECORD_MAX) count = CHEAT_RECORD_MAX;
  for(int i = 0; i < count; i++) {
    uint32_t rec = SRAM_CHEAT_ADDR + 512u * (uint32_t)i;
    uint8_t flags = sram_readbyte(rec);
    uint8_t np = sram_readbyte(rec + 255);
    if(np > CHEAT_NUM_CODES_PER_CHEAT) np = CHEAT_NUM_CODES_PER_CHEAT;
#ifdef CONFIG_RA_SNAP
    uint8_t want = CFG.enable_cheats && !ra_hardcore && !linkplay_on && (flags & CHEAT_FLAG_ENABLE);
#else
    uint8_t want = CFG.enable_cheats && (flags & CHEAT_FLAG_ENABLE);
#endif
    for(uint8_t c = 0; c < np; c++) {
      uint32_t code;
      sram_readblock(&code, rec + 256 + 4u * c, 4);
      if(cheat_is_wram_cheat(code)) continue;   /* WRAM codes stay hook-based */
      int32_t off = cheat_rom_code_offset(code >> 8);
      if(off < 0) continue;
      uint32_t tgt = (uint32_t)off;             /* image loads at PSRAM 0 */
      uint8_t applied = sram_readbyte(rec + CHEAT_REC_APPLIED_OFS + c);
      if(want && applied != 1) {
        sram_writebyte(sram_readbyte(tgt), rec + CHEAT_REC_ORIG_OFS + c);
        sram_writebyte(code & 0xff, tgt);
        sram_writebyte(1, rec + CHEAT_REC_APPLIED_OFS + c);
      } else if(!want && applied == 1) {
        sram_writebyte(sram_readbyte(rec + CHEAT_REC_ORIG_OFS + c), tgt);
        sram_writebyte(0, rec + CHEAT_REC_APPLIED_OFS + c);
      }
    }
  }
}

void cheat_load_to_menu(int index, cheat_record_t *cheat) {
  uint32_t offset = SRAM_CHEAT_ADDR + 512 * index;
  sram_writeblock(cheat, offset, sizeof(cheat_record_t));
  sram_writeblock(cheat->patches, offset+256, cheat->numpatches*4);
}

void cheat_save_from_menu(int index, cheat_record_t *cheat) {
  uint32_t offset = SRAM_CHEAT_ADDR + 512 * index;
  sram_readblock(cheat, offset, sizeof(cheat_record_t)-4);
  if(cheat->numpatches > CHEAT_NUM_CODES_PER_CHEAT) cheat->numpatches = CHEAT_NUM_CODES_PER_CHEAT;   /* patches[] is fixed-size */
  sram_readblock(cheat->patches, offset+256, cheat->numpatches*4);
}

void cheat_enable(int enable) {
  uint16_t flags;
  /* switch ROM cheats */
  printf("cheat_enable->%d\n", enable);
  flags = (enable ? 0x0001 : 0x0100);
  fpga_write_cheat(7, flags);
  /* switch WRAM cheats */
  snescmd_writebyte(enable ? 0 : 1, SNESCMD_NMI_DISABLE_WRAM);
}

void cheat_nmi_enable(int enable) {
  uint16_t flags;
  printf("nmi_enable->%d\n", enable);
  flags = (enable ? 0x0002 : 0x0200);
  fpga_write_cheat(7, flags);
}

void cheat_irq_enable(int enable) {
  uint16_t flags;
  printf("irq_enable->%d\n", enable);
  flags = (enable ? 0x0004 : 0x0400);
  fpga_write_cheat(7, flags);
}

void cheat_holdoff_enable(int enable) {
  uint16_t flags;
  printf("holdoff_enable->%d\n", enable);
  flags = (enable ? 0x0008 : 0x0800);
  fpga_write_cheat(7, flags);
}

void cheat_buttons_enable(int enable) {
  uint16_t flags;
  printf("buttons_enable->%d\n", enable);
  flags = (enable ? 0x0010 : 0x1000);
  fpga_write_cheat(7, flags);
}

void cheat_wram_present(int enable) {
  uint16_t flags;
  printf("wram_present->%d\n", enable);
  flags = (enable ? 0x0020 : 0x2000);
  fpga_write_cheat(7, flags);
}

/* Build the cheat window title into PSRAM and open the cheat YAML
   file.  Kept in a SEPARATE function from cheat_yaml_load on purpose: its
   title[64] + line[256] scratch (~320 B) is then popped before the per-cheat
   parse loop runs.  That loop drives the yaml parser, whose chain
   (cheat_record_t + yaml_token_t + candidate buffer) already nearly fills the
   LPC1756's ~1976-byte stack; keeping these buffers live across it overflowed
   into .bss and hung the cheat menu (esp. via the deeper recents/favorites
   path).  Sets the global file_res. */
static void cheat_yaml_title_and_open(uint8_t* romfilename) {
  char line[256];

/* Build the title source at SRAM_CHEAT_TITLE_ADDR ($D80000) so the SNES
  menu can compose its window title from it. Always written, even if the
  YAML is missing/empty. The address is well past any plausible cheat
  record (cheats live at $D00000+512*N for N up to 511, spanning banks
  D0..D3, and the per-code display strings start at $D40000), and is in
  the same PSRAM region as the cheat records, reachable from both MCU and
  SNES.
  v2 layout = marker byte, then the bare basename with its extension
  stripped. The "Cheats for " prefix and the clipping to the window width
  belong to the menu: it owns the localized text and knows the geometry,
  so neither is baked into a firmware string any more. */
  {
    char title[64];
    memset(title, 0, sizeof(title));
    const char *p = path_leaf((const char*)romfilename);
    title[0] = SRAM_CHEAT_TITLE_MARKER;
    int copy_max = sizeof(title) - 2;    /* marker + terminator */
    int n = strlen(p);
    if (n > copy_max) n = copy_max;
    memcpy(title + 1, p, n);
    title[1 + n] = 0;
    /* strip trailing extension (.smc/.sfc/.fig/etc.) if any */
    char *dot = strrchr(title + 1, '.');
    if (dot) *dot = 0;
    /* the menu prints it: the name in the font's codes (fontname.h); line is free until the
       .yml is read below */
    fontname_cp((uint8_t *)line, copy_max + 1, title + 1);
    memset(title + 1, 0, sizeof(title) - 1);
    strcpy(title + 1, line);

    sram_writeblock(title, SRAM_CHEAT_TITLE_ADDR, sizeof(title));
  }

  /* READ path: no directory creation. Under the flat layout this harmlessly re-created
     /sd2snes/cheats; with buckets it would create an empty <BB>/ on every game load and litter
     the card with hundreds of empty directories. */
  path_asset(line, sizeof(line), CHEAT_BASEDIR, (const char*)romfilename, ".yml");
  printf("Cheat YAML file: %s\n", line);
  /* Remember the path for the cheat editor: an add/edit/delete rewrites THIS file,
     whether it is served from the menu list or in-game.  path_asset leaves `line`
     empty on failure, and that empty string is what tells cheat_yaml_save_current
     to refuse. */
  sram_writeblock(line, SRAM_CHEAT_YML_PATH_ADDR, (uint16_t)(strlen(line) + 1));
  yaml_file_open(line, FA_READ);
}

/* The records differ from the .yml they were loaded from: a toggle in the menu list
   (cheat_toggle_flag) or a rewrite that failed.  Closing the list (cheat_yaml_save) only
   writes when set, so opening a list just to look at it neither rewrites the card nor
   drops the comments and the formatting of a downloaded or hand-written file. */
static uint8_t cheat_yml_dirty;

/* The longest Name the save can write back as ONE line the parser reads whole:
   f_gets fills YAML_BUFLEN - 1 = 255 characters, the line ends in "\n" (the CR is
   dropped) and `- Name: "` + `"` take 10, so 244 characters once each '"' became
   &quot; (6) and each '&' became &amp; (5).  A longer one was split by the parser into
   a junk key that swallowed the Enabled line on the next load. */
#define CHEAT_NAME_SAVE_MAX (YAML_BUFLEN - 1 - 11)

static void cheat_src_close(int idx, uint32_t end) {
  uint32_t rec = SRAM_CHEAT_ADDR + 512u * (uint32_t)idx;
  uint8_t seen = yaml_take_seen();
  uint8_t flag;
  sram_writeblock(&end, rec + CHEAT_REC_SRC_OFS + 4, 4);
  if(!seen) return;
  flag = sram_readbyte(rec);
  if(seen & YAML_SEEN_KEY) flag |= CHEAT_FLAG_OPTIONS;
  if(seen & YAML_SEEN_COMMENT) flag |= CHEAT_FLAG_NOTES;
  sram_writebyte(flag, rec);
  sram_writebyte(flag, SRAM_CHEAT_FLAGS_ADDR + (uint32_t)idx);
}

/* read cheats from YAML file to ROM for menu usage */
void cheat_yaml_load(uint8_t* romfilename) {
  yaml_token_t token;
  cheat_record_t cheat;
  cheat_yml_src_t src;

  cheat_yaml_title_and_open(romfilename);
  cheat_yml_dirty = 0;
  memset(&src, 0, sizeof(src));
  sram_writeblock(&src, SRAM_CHEAT_YML_SRC_ADDR, sizeof(src));
  if(file_res) {
    printf("no cheat list YML found\n");
    sram_writeshort(0, SRAM_NUM_CHEATS);
    sram_writeshort(0, SRAM_CHEAT_WIN_BASE_ADDR); /* no cheats -> resident window base 0 (never stale) */
    file_res = 0; /* soft fail, suppress LED blink */
    return;
  }
  /* read cheat entries */
  int cheat_idx = 0;
  src.size = src.head = src.tail = f_size(&file_handle);
  yaml_watch_key("Options");
  while(yaml_next_item()) {
    uint32_t span[2];
    span[0] = span[1] = yaml_item_offset();
    if(cheat_idx) cheat_src_close(cheat_idx - 1, span[0]);
    else          src.head = span[0];
    yaml_take_seen();
    if(cheat_idx >= CHEAT_RECORD_MAX) {        /* records region holds 512; matches menu cap */
      src.tail = span[0];
      break;
    }
    int i=0;
    /* Defensive: zero the local cheat record at the start of each
       iteration so a parse failure on any field cannot leak data from
       the previous iteration. */
    memset(&cheat, 0, sizeof(cheat));
    if(yaml_get_itemvalue("Name", &token)) {
      /* the memset above already zeroed the record, so the copy only has to terminate */
      strlcpy_nul(cheat.description, token.stringvalue, 254);
      /* Some YAML sources (gamehacking.org in particular) contain HTML
         character entity references in cheat descriptions, e.g. &quot;
         instead of a literal " character. Decode the common ones in
         place so the menu shows the text the way a human would expect. */
      yaml_decode_entities(cheat.description);
      int w = 0;
      for(char *d = cheat.description; *d; d++) {
        w += (*d == '"') ? 6 : (*d == '&') ? 5 : 1;
        if(w > CHEAT_NAME_SAVE_MAX) { *d = 0; break; }
      }
    }
    /* An empty Name stays empty all the way to the menu, which substitutes its own
       localized placeholder when it draws the row. Nothing here may invent text: the
       firmware would have to know the language, and cheat_yaml_save would then have to
       recognise the placeholder again to keep a load/save round trip lossless. */
    printf("%s\n", token.stringvalue);
    /* Only a real boolean enables (the record was zeroed above).  A missing key leaves
       the token as the previous lookup left it, and boolvalue is only written for a
       boolean: an item without Enabled, or with "Enabled: 1", took the previous item's. */
    if(yaml_get_itemvalue("Enabled", &token) && token.type == YAML_BOOL && token.boolvalue)
      cheat.flags = CHEAT_FLAG_ENABLE;
    printf("  enabled: %d\n", cheat.flags);
    /* A missing Code, or "Code:" on the last line of the file, finds nothing: the token
       would still be the Enabled one and "true"/"false" became a code ($000000 WRAM, or
       $FA) and, through the code string, the next save's text. */
    if(!yaml_get_itemvalue("Code", &token)) token.type = YAML_NONE;
    if(token.type == YAML_LIST_START) {
      for(i=0; i < CHEAT_NUM_CODES_PER_CHEAT; i++) {
        if(!yaml_get_next(&token)) break;
        if(token.type == YAML_LIST_END) break;
        cheat.patches[i].code = cheat_str2bin(token.stringvalue);
        cheat_write_code_string(cheat_idx, i, token.stringvalue);
      }
      cheat.numpatches = i;
    } else if (token.type != YAML_NONE) {
      cheat.patches[0].code = cheat_str2bin(token.stringvalue);
      cheat_write_code_string(cheat_idx, 0, token.stringvalue);
      cheat.numpatches = 1;
    } else {
      /* empty list */
      cheat.numpatches = 0;
    }
    printf("  num codes: %d\n", cheat.numpatches);
    for(i=0; i<cheat.numpatches; i++) {
      printf("  - %08lX\n", cheat.patches[i].code);
      if(cheat_is_wram_cheat(cheat.patches[i].code)) cheat.flags |= CHEAT_FLAG_WRAM;
    }
    if(yaml_peek_seen() & YAML_SEEN_KEY) cheat_label_load(cheat_idx, &cheat, &token);
    else cheat_label_clear(cheat_idx);
    /* a single cheat + codes have been read, put in RAM */
    cheat_load_to_menu(cheat_idx, &cheat);
    sram_writeblock(span, SRAM_CHEAT_ADDR + 512u * (uint32_t)cheat_idx + CHEAT_REC_SRC_OFS, sizeof(span));
    /* Mirror the flag byte to BSRAM so the SNES side has a writable
       memory it can XOR for the visual toggle without an MCU round
       trip. The PSRAM record at $D00000+512*idx remains the canonical
       state that save reads. */
    sram_writebyte(cheat.flags, SRAM_CHEAT_FLAGS_ADDR + cheat_idx);
    /* Stage the base-0 name window (first CHEAT_NAME_INGAME_MAX descriptions) into the
       SNES-visible BSRAM window ($FF8000) so the in-game cheat overlay shows the first page
       instantly: the canonical PSRAM record at $D00000 is the game's own ROM during gameplay,
       unreachable from the overlay. Scrolling past this window slides it via
       CMD_CHEAT_NAMES_WINDOW (cheat_stage_names_window) -> this stays base-0 only, so game-load
       cost is unchanged even though the overlay can list ALL cheats. */
    if(cheat_idx < CHEAT_NAME_INGAME_MAX) {
      char nbuf[CHEAT_NAME_INGAME_LEN];
      memset(nbuf, 0, sizeof(nbuf));
      strlcpy_nul(nbuf, cheat.description, CHEAT_NAME_INGAME_LEN);
      sram_writeblock(nbuf, SRAM_CHEAT_NAMES_ADDR + (uint32_t)cheat_idx * CHEAT_NAME_INGAME_LEN, CHEAT_NAME_INGAME_LEN);
    }
    cheat_idx++;
  }
  if(cheat_idx && src.tail == src.size) cheat_src_close(cheat_idx - 1, src.size);
  sram_writeblock(&src, SRAM_CHEAT_YML_SRC_ADDR, sizeof(src));
  sram_writeshort((uint16_t)cheat_idx, SRAM_NUM_CHEATS);
  /* The resident in-game name window starts at base 0 (the first-64 stage above) for every game. */
  sram_writeshort(0, SRAM_CHEAT_WIN_BASE_ADDR);
  /* PSRAM-patch mode: the image was just streamed fresh, so no code is
     applied yet -- clear the per-record applied flags the apply engine keys
     on (the spare tail carries whatever the previous game left there). */
  if(cheat_rom_psram_mode()) {
    uint8_t zeros[CHEAT_NUM_CODES_PER_CHEAT];
    memset(zeros, 0, sizeof(zeros));
    for(int i = 0; i < cheat_idx; i++)
      sram_writeblock(zeros, SRAM_CHEAT_ADDR + 512u * (uint32_t)i + CHEAT_REC_APPLIED_OFS,
                      sizeof(zeros));
  }
  yaml_file_close();
  file_res = 0; /* soft fail, suppress LED blink */
  printf("Total number of cheats: %d\n", cheat_idx);
}

/* Toggle bit 7 of the flag byte in the PSRAM cheat record at the given
   index. Called from the SNES menu via CMD_TOGGLE_CHT. The flag byte
   lives at offset 0 of the 512-byte cheat record. */
void cheat_toggle_flag(int index) {
  uint32_t addr = SRAM_CHEAT_ADDR + 512 * index;
  uint8_t flag = sram_readbyte(addr);
  sram_writebyte(flag ^ CHEAT_FLAG_ENABLE, addr);
  cheat_yml_dirty = 1;
}

/* In-game live re-program (CMD_CHEAT_REPROGRAM). The in-game cheat overlay
   edits the BSRAM flag mirror ($FF0500, one byte per cheat) directly for
   instant visual feedback without an MCU round trip. This reconciles that
   mirror's enable bit back into the canonical PSRAM records ($D00000 +
   512*i, byte 0) and re-runs cheat_program() so the FPGA ROM-cheat enable
   mask and the injected WRAM-cheat block reflect the new state without a
   reboot. Bounded by the cheat count, so it can never hang. */
void cheat_sync_flags_from_mirror(void) {
  int count = sram_readshort(SRAM_NUM_CHEATS);
  if(count < 0) count = 0;
  if(count > CHEAT_RECORD_MAX) count = CHEAT_RECORD_MAX;
  for(int i = 0; i < count; i++) {
    uint8_t mirror = sram_readbyte(SRAM_CHEAT_FLAGS_ADDR + i);
    uint32_t rec = SRAM_CHEAT_ADDR + 512u * (uint32_t)i;
    uint8_t flag = sram_readbyte(rec);
    uint8_t want = (flag & ~CHEAT_FLAG_ENABLE) | (mirror & CHEAT_FLAG_ENABLE);
    if(want != flag) sram_writebyte(want, rec);
  }
}

void cheat_reprogram_from_mirror(void) {
  cheat_sync_flags_from_mirror();
  cheat_program();
  cheat_rom_psram_apply(); /* PSRAM-patch mode: apply/restore toggled ROM codes */
}

/* Re-stage the sliding 64-name window for absolute cheat indices [base, base+64) from the
   canonical $D00000 records into the SNES-visible BSRAM window, so the in-game overlay can list
   ALL cheats without a bigger game-load stage. Reads the description field straight from PSRAM
   ($D00000+512*i+1) -- the SAME frozen-SNES $D0 read cheat_reprogram_from_mirror does -- so there
   is no SD access and no YAML re-parse. Bounded (64 fixed reads). Served on CMD_CHEAT_NAMES_WINDOW
   while the SNES is frozen in the overlay; slots past the cheat count are staged empty. */
void cheat_stage_names_window(int base) {
  int count = sram_readshort(SRAM_NUM_CHEATS);
  if(count < 0) count = 0;
  if(count > CHEAT_RECORD_MAX) count = CHEAT_RECORD_MAX;
  if(base < 0) base = 0;
  for(int s = 0; s < CHEAT_NAME_INGAME_MAX; s++) {
    char nbuf[CHEAT_NAME_INGAME_LEN];
    int i = base + s;
    memset(nbuf, 0, sizeof(nbuf));
    if(i < count) {
      /* record layout: flags(1) + description[254] + ... -> the name is at record offset +1 */
      sram_readblock(nbuf, SRAM_CHEAT_ADDR + 512u * (uint32_t)i + 1, CHEAT_NAME_INGAME_LEN - 1);
      nbuf[CHEAT_NAME_INGAME_LEN - 1] = 0;
    }
    sram_writeblock(nbuf, SRAM_CHEAT_NAMES_ADDR + (uint32_t)s * CHEAT_NAME_INGAME_LEN,
                    CHEAT_NAME_INGAME_LEN);
  }
  sram_writeshort((uint16_t)base, SRAM_CHEAT_WIN_BASE_ADDR);
}

/* The writer counterpart, yaml_puts_escaped (yaml.c), is the inverse of
   yaml_decode_entities and is shared with the patch metadata writer, so both emit
   exactly the escapes the loader understands. */

static uint8_t cheat_wr_bad;

static void cheat_puts(const char *str) {
  if(f_puts(str, &file_handle) < 0) cheat_wr_bad = 1;
}

static int cheat_is_key(const char *p, const char *key) {
  size_t n = strlen(key);
  return !strncasecmp(p, key, n) && p[n] == ':';
}

static void cheat_put_enabled(int first, uint8_t flag) {
  cheat_puts(first ? "- " : "  ");
  cheat_puts((flag & CHEAT_FLAG_ENABLE) ? "Enabled: true\n" : "Enabled: false\n");
}

static void __attribute__((noinline)) cheat_put_name(int idx, int first) {
  char name[255];
  sram_readblock(name, SRAM_CHEAT_ADDR + 512u * (uint32_t)idx + 1, sizeof(name) - 1);
  name[sizeof(name) - 1] = 0;
  yaml_put_quoted(&file_handle, first ? "- Name: \"" : "  Name: \"", name);
}

static void __attribute__((noinline)) cheat_put_codes(int idx, int first) {
  uint32_t rec = SRAM_CHEAT_ADDR + 512u * (uint32_t)idx;
  int n = sram_readbyte(rec + 255);
  if(n > CHEAT_NUM_CODES_PER_CHEAT) n = CHEAT_NUM_CODES_PER_CHEAT;
  cheat_puts(first ? "- Code:\n" : "  Code:\n");
  for(int i = 0; i < n; i++) {
    uint32_t code, gg_code;
    char str_buf[12];
    int wr;
    sram_readblock(&code, rec + 256 + 4u * (uint32_t)i, 4);
    gg_code = cheat_raw2gg(code);
    if(cheat_read_code_string(idx, i, str_buf) == 0) {
      /* fallback: slot was never populated, write raw form */
      f_printf(&file_handle, "  - \"%08lX\"    ", code);
    } else {
      /* keep the column for the trailing GG comment aligned: pad
         the field to 9 visible chars regardless of slen */
      f_printf(&file_handle, "  - \"%-9s\"   ", str_buf);
    }
    if(cheat_is_wram_cheat(code)) {
      wr = f_printf(&file_handle, "# GG code: N/A (WRAM cheat)\n");
    } else {
      wr = f_printf(&file_handle, "# GG code: %04lX-%04lX\n", gg_code >> 16, gg_code & 0xffff);
    }
    if(wr < 0) cheat_wr_bad = 1;
  }
}

static void __attribute__((noinline)) cheat_put_block(int idx, FIL *old, const uint32_t *span) {
  char line[YAML_BUFLEN];
  uint8_t flag = sram_readbyte(SRAM_CHEAT_ADDR + 512u * (uint32_t)idx);
  uint8_t first = 1, bol = 1, keep = 1, incode = 0, en = 0, cd = 0;
  f_lseek(old, span[0]);
  while(f_tell(old) < span[1] && f_gets(line, sizeof(line), old)) {
    if(bol) {
      const char *p = line;
      while(*p == ' ' || (first && *p == '-')) p++;
      keep = 1;
      if(incode && p[0] == '-' && p[1] == ' ') {
        keep = 0;
      } else if(*p && *p != '#' && *p != '\n') {
        incode = 0;
        if(cheat_is_key(p, "Name")) {
          if(flag & CHEAT_FLAG_E_NAME) {
            cheat_put_name(idx, first);
            keep = 0;
          }
        } else if(cheat_is_key(p, "Enabled")) {
          if(!en) cheat_put_enabled(first, flag);
          en = 1;
          keep = 0;
        } else if(cheat_is_key(p, "Code")) {
          if(!en && !first) {
            cheat_put_enabled(0, flag);
            en = 1;
          }
          if(flag & CHEAT_FLAG_E_CODES) {
            cheat_put_codes(idx, first);
            incode = 1;
            keep = 0;
          }
          cd = 1;
        }
      }
      first = 0;
    }
    bol = strchr(line, '\n') != NULL;
    if(keep) cheat_puts(line);
  }
  if(!bol && keep) cheat_puts("\n");
  if(!en) cheat_put_enabled(0, flag);
  if(!cd && (flag & CHEAT_FLAG_E_CODES)) cheat_put_codes(idx, 0);
}

static void __attribute__((noinline)) cheat_copy_head(FIL *old, uint32_t end) {
  char line[YAML_BUFLEN];
  uint8_t bol = 1, keep = 1;
  while(f_tell(old) < end && f_gets(line, sizeof(line), old)) {
    if(bol) keep = strncmp(line, "---", 3) && strcmp(line, "# Generated by sd2snes\n");
    bol = strchr(line, '\n') != NULL;
    if(keep) cheat_puts(line);
  }
  if(!bol && keep) cheat_puts("\n");
}

static void __attribute__((noinline)) cheat_copy_tail(FIL *old, uint32_t from) {
  uint8_t buf[256];
  UINT rd, wr;
  if(f_lseek(old, from)) cheat_wr_bad = 1;
  while(!cheat_wr_bad) {
    if(f_read(old, buf, sizeof(buf), &rd)) cheat_wr_bad = 1;
    if(cheat_wr_bad || !rd) break;
    if(f_write(&file_handle, buf, rd, &wr) || wr != rd) cheat_wr_bad = 1;
  }
}

static void cheat_src_commit(int numcheats, cheat_yml_src_t *src) {
  uint32_t span[2];
  for(int i = 0; i < numcheats; i++) {
    uint32_t rec = SRAM_CHEAT_ADDR + 512u * (uint32_t)i;
    sram_readblock(span, rec + CHEAT_REC_NEWSRC_OFS, sizeof(span));
    sram_writeblock(span, rec + CHEAT_REC_SRC_OFS, sizeof(span));
    sram_writebyte(sram_readbyte(rec) & (uint8_t)~(CHEAT_FLAG_E_NAME | CHEAT_FLAG_E_CODES), rec);
  }
  sram_writeblock(src, SRAM_CHEAT_YML_SRC_ADDR, sizeof(*src));
}

SCRATCH_FITS(FIL, SCRATCH_LEAF_BYTES);

/* Write every record to the .yml at `path`.  Returns 0 when the file was written,
   non-zero otherwise. */
static int __attribute__((noinline)) cheat_yaml_write(const char *path) {
  FIL *old = SCRATCH_LEAF(FIL);
  char tmp[] = CHEAT_TMP_FILE;
  cheat_yml_src_t src;
  uint8_t have_old = 0;
  int wr;
  int numcheats = sram_readshort(SRAM_NUM_CHEATS);
  if(numcheats < 0 || numcheats > CHEAT_RECORD_MAX) numcheats = CHEAT_RECORD_MAX;   /* never walk past the record region */

  printf("Cheat YAML file: %s\n", path);

  /* An error makes the records differ from the card until a write succeeds */
  cheat_yml_dirty = 1;
  if(!scratch_leaf_take(SCR_CHEATS)) return -1;
  sram_readblock(&src, SRAM_CHEAT_YML_SRC_ADDR, sizeof(src));
  FPGA_DESELECT();
  if(src.size) {
    FRESULT res = f_open(old, (const TCHAR*)path, FA_READ);
    if(!res) {
      have_old = (f_size(old) == src.size);
      if(!have_old) f_close(old);
    } else if(res != FR_NO_FILE && res != FR_NO_PATH) {
      scratch_leaf_drop();
      return -1;
    }
  }
  if(yaml_open_write(tmp)) {
    if(have_old) f_close(old);
    scratch_leaf_drop();
    return -1;
  }
  cheat_wr_bad = 0;
  if(have_old) cheat_copy_head(old, src.head);
  src.head = f_tell(&file_handle);
  for(int i = 0; i < numcheats && !cheat_wr_bad; i++) {
    uint32_t rec = SRAM_CHEAT_ADDR + 512u * (uint32_t)i;
    uint32_t span[2], now[2];
    sram_readblock(span, rec + CHEAT_REC_SRC_OFS, sizeof(span));
    now[0] = f_tell(&file_handle);
    if(have_old && span[1] > span[0]) {
      cheat_put_block(i, old, span);
    } else {
      cheat_put_name(i, 1);
      cheat_put_enabled(0, sram_readbyte(rec));
      cheat_put_codes(i, 0);
    }
    now[1] = f_tell(&file_handle);
    sram_writeblock(now, rec + CHEAT_REC_NEWSRC_OFS, sizeof(now));
  }
  {
    uint32_t tail = f_tell(&file_handle);
    if(have_old && src.tail < src.size) cheat_copy_tail(old, src.tail);
    src.tail = tail;
  }
  src.size = f_tell(&file_handle);
  wr = cheat_wr_bad | f_error(&file_handle);
  if(have_old) {
    wr |= f_error(old);
    f_close(old);
  }
  scratch_leaf_drop();
  file_close();
  wr |= file_res;
  if(!wr) {
    path_asset_mkdir((char*)path);
    f_chmod((const TCHAR*)path, 0, AM_RDO | AM_HID | AM_SYS);
    f_unlink((const TCHAR*)path);
    wr = f_rename(tmp, (const TCHAR*)path);
  } else {
    f_unlink(tmp);
  }
  if(!wr) cheat_src_commit(numcheats, &src);
  cheat_yml_dirty = (wr != 0);
  return wr;
}

/* save cheats to YAML file from ROM/menu (closing the cheat list): only when the list
   changed since it was loaded.  0 = nothing to write or written, non-zero = not written */
int cheat_yaml_save(uint8_t *romfilename) {
  char line[256];
  if(!cheat_yml_dirty) return 0;
  if(path_asset(line, sizeof(line), CHEAT_BASEDIR, (const char*)romfilename, ".yml") < 0) return -1;
  return cheat_yaml_write(line);
}

int __attribute__((noinline)) cheat_yaml_save_current(void) {
  char line[256];
  sram_readstrn(line, SRAM_CHEAT_YML_PATH_ADDR, sizeof(line));
  line[sizeof(line) - 1] = 0;
  if(!line[0]) return -1;   /* no list was ever loaded, or its name did not fit */
  return cheat_yaml_write(line);
}
#endif
