/* Xeno Crisis (Bitmap Bureau, 2019) on the sd2snes.

   The cartridge pairs a 128 KB SNES ROM with an RP2040 that runs the game and streams 65816
   code to the SNES through a window at $3000.  The xc core (verilog/sd2snes_xc, one tree
   for the Mk.II and the Mk.III) replaces the RP2040 with a soft Cortex-M0 that runs the
   cartridge's own firmware out of the PSRAM.  Core design: sttng (github.com/sttng/sd2snes-xenocrisis).

   Files on the card, next to the firmware:
     /sd2snes/fpga_xc.bit (Mk.II) or fpga_xc.bi3   the core
     /sd2snes/xc_soc.bin               replacement RP2040 bootrom + firmware additions, built
                                       with this firmware (src/xc_soc); must match it
     /sd2snes/xenocrisis_rp2040.bin    the cartridge's RP2040 flash dump (16 MB, v1.00),
                                       supplied by the user like a chip BIOS

   Music: from an MSU-1 pack next to the ROM (<rom>.msu + <rom>-1..26.pcm), on every board.
   Without a pack the game runs with its sound effects only: this firmware has no Opus
   decoder (no room on any of the three MCUs), so on the Mk.III the music packets the
   mixer posts are answered as "not decoded".  A pack can be built from the dump itself. */
#ifndef XC_H
#define XC_H
#include <stdint.h>

/* FPGA commands of the xc cores (mcu_cmd.v) */
#define FPGA_CMD_XCA_STATUS    (0xc0)  /* read: status, packet length (2 bytes LE); mk3 only */
#define   XCA_ST_JOB           0x01    /* a music packet is waiting */
#define   XCA_ST_RESET         0x02    /* the mixer asked for a decoder reset */
#define FPGA_CMD_XCA_DONE      (0xc3)  /* write: ret (4 bytes LE), final range (4 bytes LE) */
#define FPGA_CMD_XCA_ACKRESET  (0xc4)  /* clear the reset request */
#define FPGA_CMD_XC_STATUS     (0xc5)  /* read: (null), {running, halted}, halt code, halt address */
#define FPGA_CMD_XC_RUN        (0xc6)  /* write: bit 0 release the soft CPU (0 = hold it in reset), bit 1 MSU-1 music */

/* Link Play (netblk.h, "Link Play", THE MAP: map 3 on the xc core; XCCRC).  xc_soc.bin's firmware
   additions carry a third patch table after the MK2P one, "LPHK": {flash address, 32-bit word}
   pairs (1..XC_LPHK_MAX), written only by a load in the mode -- the hook that makes the soft
   CPU's firmware hash the game state and arm the session's gate at every logic frame
   (src/xc_soc/xc_lp.c).  Out of the mode the game runs as before and the hash code is inert. */
#define XC_LPHK_MAGIC          0x4B48504Cu   /* "LPHK" */
#define XC_LPHK_MAX            8

/* XCCRC (netblk.h): one CRC32 of the dump's first XC_CRC_DUMP bytes (the image: the save area at
   0xFF8000 stays out) and then of xc_soc.bin's XC_CRC_SOC bytes from XC_CRC_SOC_OFF (the bootrom and
   the firmware additions, as the load puts them at PSRAM 0xD20000), both read from the card. */
#define XC_CRC_DUMP     0xD00000u
/* The soft CPU's image in PSRAM (xc.c): the RP2040 flash from 0x020000, its first 128 KB at 0xD00000,
   the bootrom and the firmware additions to 0xD27FFF.  The SNES kernel (0x000000-0x01FFFF) is below. */
#define XC_IMAGE_LO     0x020000u
#define XC_IMAGE_HI     0xD28000u

/* ... and the soft CPU's RAM in the SRAM chip, MCU $E08000-$E4DFFF (xc.c XC_RAM_ADDR) */
#define XC_RAM_LO       0xE08000u
#define XC_RAM_HI       0xE4E000u

/* Does a write of `len` bytes at MCU address `addr` touch the soft CPU's image or RAM?  A game of
   the xc core refuses such a write from its USB host (usbinterface.c): nothing a host does in a game
   goes there (netblk.h, THE MAP, map 3), and a write there changes the code the soft CPU runs (the
   Link Play hook among it) or the state it runs on. */
static inline uint8_t xc_image_hit(uint32_t addr, uint32_t len) {
  return len && ((addr < XC_IMAGE_HI && addr + len > XC_IMAGE_LO) || (addr < XC_RAM_HI && addr + len > XC_RAM_LO));
}
#define XC_CRC_SOC_OFF  0x200u
#define XC_CRC_SOC      0x8000u

/* load_check_prereqs, before the ACK: NULL when both files are on the card and usable,
   else the basename to show in the "file missing" popup */
const char *xc_check_files(void);
/* load_stage_bios: the RP2040 flash dump and xc_soc.bin into the PSRAM, firmware patches
   applied.  0 on a read error (the popup names the dump). */
uint8_t xc_load_image(void);
/* load_saveram, no .srm yet: start from the dump's save area (the cartridge's own saves) */
void xc_load_dump_save(void);
/* init(): release the soft CPU once the image and the save are in place */
void xc_run(uint8_t msu_music);
/* hold the soft CPU in reset (FPGA_CMD_XC_RUN with bit 0 clear) */
void xc_hold(void);
/* Link Play: this load applied the LPHK table (in the mode, with XCCRC summed): only then the xc
   core's map is 3 (netblk.c lp_core_now) */
extern uint8_t xc_lp_ready;
/* init() in the mode, the soft CPU held: its RAM (the SRAM chip's 0x08000-0x4DFFF) zeroed */
void xc_ram_clear(void);
/* snes_reset_held in the mode, the console held: the soft CPU restarts from its reset vector, the
   save area filled with LP_FILL and the RAM zeroed first, so two consoles start a session alike */
void xc_session_reset(void);
/* netblk_game: this load's XCCRC; 1 = there is one (the hook is in), *crc its value */
uint8_t xc_crc_get(uint32_t *crc);
/* linkplay_poll's look, the game running in the mode: the hook's words as the load wrote them, or
   counted lost (netblk.h, LPX_HOOK_RUN) */
void xc_hook_watch(void);
/* game loops: answer the mixer's music packets (Mk.III without a pack), cheap when idle */
void xc_poll(void);
/* from inside long MCU jobs (SaveRAM CRC, save), FPGA deselected: keep the music going */
void xc_service(void);
/* the game is left: report a soft CPU halt in /sd2snes/xc_debug.txt (built with XC_DEBUG=1) */
#ifdef XC_DEBUG
void xc_report(void);
#else
static inline void xc_report(void) {}
#endif

#endif
