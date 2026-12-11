/* The save RAM of a game load. */
#include <string.h>
#include "config.h"
#include "uart.h"
#include "fileops.h"
#include "smc.h"
#include "memory.h"
#include "loadctx.h"
#include "sufami.h"
#include "nes.h"
#include "nesave.h"
#include "xc.h"

extern uint32_t saveram_crc_old, saveram_crc, saveram_offset;
extern uint8_t spc7110_rtc_have_core;   /* memory.c: the core keeps the RTC (load_setup_masks) */

void load_saveram(const load_ctx_t *c) {
  uint8_t  *filename = c->filename;
  uint32_t  rammask  = c->rammask;
  if(nes_romprops.has_nes) {
    /* the PRG-RAM battery lives in the core's own PSRAM window, not in SRAM_SAVE_ADDR
       (romprops.sramsize_bytes is 0 for a .nes); nes_load_prg already cleared it */
    nesave_attach(filename, nes_romprops.has_battery, nes_romprops.is_nes20,
                  nes_romprops.header.flags10);
    return;
  }
  if(romprops.has_sufami) {
    /* Slot A is cleared over the WHOLE mapped window, scratch included, or the ST
       BIOS inherits the previous game's leftovers and hangs. */
    sram_memset(SRAM_SAVE_ADDR, rammask + 1, 0xFF);
    if(romprops.sramsize_bytes) {
      migrate_and_load_srm(filename, SRAM_SAVE_ADDR);
      if(file_res == FR_NO_FILE) file_res = 0;
    }
    if(sufami_slotb_ramsize) {
      /* Costs load_rom no extra frame: load_saveram and recore_rom_fingerprint are
         both inlined into it and their buffers have disjoint lifetimes, so they share
         a slot.  Hoisting this into a noinline helper grows the frame instead. */
      char slotb_srm[256];
      sram_memset(SUFAMI_SLOTB_SAVE_ADDR, sufami_slotb_ramsize, 0xFF);
      /* Named from the Slot B CART, not the loaded game: not migrate_and_load_srm,
         whose derivation is tied to Slot A (patch source + battery-slot). */
      if(path_asset(slotb_srm, sizeof(slotb_srm), SAVE_BASEDIR,
                    sufami_slotb_path, ".srm") >= 0) {
        load_sram((uint8_t*)slotb_srm, SUFAMI_SLOTB_SAVE_ADDR);
        if(file_res == FR_NO_FILE) file_res = 0;
      }
    }
    sufami_slotb_crc_seed();
    /* Seed the Slot A scan too: snes.c skips it entirely when sramsize_bytes is 0. */
    saveram_crc_old = calc_sram_crc(SRAM_SAVE_ADDR + romprops.srambase,
                                    romprops.sramsize_bytes, 0);
    saveram_crc = 0;
    saveram_offset = 0;
  } else if(romprops.ramsize_bytes) {
    // powerslide relies on the init value to be 00.
    sram_memset(SRAM_SAVE_ADDR, romprops.ramsize_bytes, romprops.has_gsu ? 0x00 : 0xFF);
    if (romprops.sramsize_bytes && !migrate_and_load_srm(filename, SRAM_SAVE_ADDR)
        && romprops.has_xc) {
      xc_load_dump_save();   /* no .srm yet: the saves made on the cartridge */
    }
    /* file not found error is ok (SRM file might not exist yet) */
    if(file_res == FR_NO_FILE) file_res = 0;
    /* A core without the virtual battery cannot pass the factory check program's
       RTC BACKUP test -- that test IS the battery -- and the cart then loops the
       factory ritual instead of booting retail.  Plant the signature the check
       program writes on success ("SPC7110 CHECK OK", last 16 bytes of SRAM) when it
       is absent.  ONLY the RTC cart (carttype 0xf9) carries the check program; on the
       plain SPC7110 carts those 16 bytes are ordinary save data.  The seed lands in
       the initial CRC, so it reaches the card only with a real save.  load_setup_masks
       probes the core and runs before this. */
    if(romprops.has_spc7110_rtc && romprops.sramsize_bytes >= 16
       && !spc7110_rtc_have_core) {
      static const uint8_t spc7110_sig[16] = { 'S','P','C','7','1','1','0',' ',
                                               'C','H','E','C','K',' ','O','K' };
      uint8_t sigcur[16];
      uint32_t sigaddr = SRAM_SAVE_ADDR + romprops.sramsize_bytes - 16;
      sram_readblock(sigcur, sigaddr, 16);
      if(memcmp(sigcur, spc7110_sig, 16)) {
        sram_writeblock((void*)spc7110_sig, sigaddr, 16);
      }
    }
    saveram_crc_old = calc_sram_crc(SRAM_SAVE_ADDR + romprops.srambase, romprops.sramsize_bytes, 0);
    saveram_crc = 0;
    saveram_offset = 0;
  } else {
    printf("No SRAM\n");
  }
}
