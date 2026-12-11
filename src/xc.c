/* Xeno Crisis on the sd2snes: building the soft CPU's image and serving its core.  See xc.h.

   PSRAM layout of a Xeno Crisis load (the same as sttng's src/xc_soc/xc_build_image.py):
     0x000000-0x01FFFF  SNES kernel ROM (load_stream)
     0x020000-0xCFFFFF  RP2040 flash 0x020000-0xCFFFFF      (flash offset = PSRAM address)
     0xD00000-0xD1FFFF  RP2040 flash 0x000000-0x01FFFF
     0xD20000-0xD23FFF  replacement bootrom                 (soft CPU 0x00000000)
     0xD24000-0xD27FFF  firmware additions                  (RP2040 flash 0xF00000)
   It covers the PSRAM the menu, the in-game menu, the cover/game-info staging and the cheat
   records use, so init() must not stage any of those for this game (none of them work on
   the xc cores anyway: no hooks, no cheat engine, no savestates).

   After the copy, the firmware functions listed in xc_soc.bin's patch table are redirected
   in the PSRAM copy; the Mk.II applies a second table ("MK2P") as well: its core has no SIO
   divider and needs the faster code paths.  Without a .srm the save area starts from the
   dump's (RP2040 flash 0xFF8000-0xFFFFFF), so saves made on the cartridge carry over.

   Link Play (netblk.h, THE MAP, map 3): a load in the mode also writes the third table ("LPHK", the
   hook of xc_lp.c) once it has the game's second identity, XCCRC, summed from the two files on the
   card (xc_identity), and starts the soft CPU from a zeroed RAM; every session reset restarts it
   (xc_session_reset).  Out of the mode nothing of this runs. */
#include <string.h>
#include "config.h"
#include "uart.h"
#include "ff.h"
#include "diskio.h"
#include "fileops.h"
#include "spi.h"
#include "fpga_spi.h"
#include "memory.h"
#include "smc.h"
#include "msu1.h"
#include "crc32.h"
#include "scratch.h"    /* the load's FRAME: XCCRC's read buffer */
#include "netblk.h"     /* linkplay_on, linkplay_fill */
#include "xc.h"

#define XC_FLASH_FILE   "/sd2snes/xenocrisis_rp2040.bin"
#define XC_SOC_FILE     "/sd2snes/xc_soc.bin"
#define XC_FLASH_SIZE   0x1000000u
#define XC_SOC_MAGIC    0x434F5358u    /* "XSOC" */
#define XC_FW_MAGIC     0x5843584Du    /* firmware additions header (xc_fw_header.c) */
#define XC_MK2P_MAGIC   0x50324B4Du    /* "MK2P": mk2 patch table after the main one */
#define XC_LAUNCH_CORE1 0x10059060u    /* multicore_launch_core1(): identifies the v1.00 build */
#define XC_RAM_ADDR     XC_RAM_LO                    /* the RP2040's RAM in the SRAM chip (0x20000000) */
#define XC_RAM_SIZE     0x46000u                     /* ... to 0x4DFFF: SRAM, SCRATCH_X/Y, USB RAM, the
                                                        Mk.III's register shadow: what the Mk.III's SoC
                                                        clears at its own start (xc_soc.v, S_INIT_CLR) */
#define XC_FW_LO        0x10000100u                  /* a hook word goes into the firmware's image */
#define XC_FW_HI        0x10CE3000u

extern snes_romprops_t romprops;

/* map 3's copy of the BRAM (netblk.h, THE MAP) is none of the xc core's: above the image, and out of
   the SRAM chip's window (MCU $E00000-$E7FFFF on this core) */
_Static_assert(XC_RAM_LO == SRAM_SAVE_ADDR + 0x8000u && XC_RAM_LO + XC_RAM_SIZE == XC_RAM_HI, "xc.h's RAM range");
_Static_assert(SRAM_LP_KEEP3_ADDR >= XC_IMAGE_HI && (SRAM_LP_KEEP3_ADDR >> 19) != (0xE00000u >> 19)
               && ((SRAM_LP_KEEP3_ADDR + 516) >> 19) != (0xE00000u >> 19), "LPK1 on map 3 over the xc core's memory");
_Static_assert(XC_CRC_SOC_OFF + XC_CRC_SOC == 0x200u + 0x8000u, "XCCRC's xc_soc.bin part is what the load puts at 0xD20000");

#ifdef XC_SPLIT
#define XC_SHARED
#else
#define XC_SHARED static
#endif
#ifndef XC_LOAD_UNIT
uint8_t xc_lp_ready;
XC_SHARED uint32_t xcc_value;          /* this load's XCCRC, with xc_lp_ready */
/* the LPHK words this load wrote (with xc_lp_ready), for every session reset to look at and write
   again (xc_hook_check), and whether the game loop's look already counted them lost */
XC_SHARED uint32_t xc_lp_hook[XC_LPHK_MAX][2];
XC_SHARED uint8_t  xc_lp_hook_n, xc_lp_hook_seen;
#else
extern uint32_t xcc_value;
extern uint32_t xc_lp_hook[XC_LPHK_MAX][2];
extern uint8_t  xc_lp_hook_n, xc_lp_hook_seen;
#endif
#if !defined(XC_SPLIT) || defined(XC_LOAD_UNIT)
/* the dump's part of XCCRC (the running CRC32 register after its XC_CRC_DUMP bytes) and the key of the
   file it was summed from: until the power goes, a load of the same file reads only the sample */
static struct {
  uint32_t size, clust, sample, crc;
  uint16_t date, time;
  uint8_t  ok;
} xcd;
#endif

static uint32_t psram_of(uint32_t flash_addr) {
  uint32_t a = flash_addr - 0x10000000u;
  return a < 0x20000u ? 0xD00000u + a : a;
}

/* --- the two files ---------------------------------------------------------------------- */

/* the patch tables of xc_soc.bin: the main one (17 entries of 12 bytes from 0x4210), the MK2P one
   after it (applied by the Mk.II alone) and, from the header's version 3, the LPHK one after that
   (in the Link Play mode only); each count with its table's offset in the file */
typedef struct { uint32_t n_main, t_mk2, n_mk2, t_lp, n_lp; } xc_tabs_t;

/* ... read from xc_soc.bin (open), on both boards: the LPHK is found past the MK2P.  0 when a header
   is wrong, i.e. xc_soc.bin from another build (a Mk.III takes one without the MK2P, as it always
   did: there is no LPHK then). */
static uint8_t soc_tables(xc_tabs_t *t) {
  uint32_t h[4], ver;
  if(file_readblock(h, 0, 8) != 8 || h[0] != XC_SOC_MAGIC || h[1] != 1) return 0;
  if(file_readblock(h, 0x4200u, 16) != 16 || h[0] != XC_FW_MAGIC || h[1] < 2 || h[3] > 256) return 0;
  ver = h[1];
  t->n_main = h[3];
  t->t_mk2 = 0x4210u + h[3] * 12;
  t->n_mk2 = t->n_lp = 0;
  if(file_readblock(h, t->t_mk2, 8) != 8 || h[0] != XC_MK2P_MAGIC || h[1] > 64) {
#ifdef CONFIG_MK2
    return 0;
#else
    return 1;
#endif
  }
  t->n_mk2 = h[1];
  t->t_lp = t->t_mk2 + 8 + h[1] * 12;
  if(ver >= 3 && file_readblock(h, t->t_lp, 8) == 8 && h[0] == XC_LPHK_MAGIC && h[1] && h[1] <= XC_LPHK_MAX)
    t->n_lp = h[1];
  return 1;
}

#ifndef XC_LOAD_UNIT
const char *xc_check_files(void) {
  uint16_t sig = 0;
  xc_tabs_t t;
  uint8_t ok;
  file_open((const uint8_t*)XC_FLASH_FILE, FA_READ);
  ok = !file_res && file_handle.fsize == XC_FLASH_SIZE
       && file_readblock(&sig, psram_of(XC_LAUNCH_CORE1), 2) == 2 && sig == 0x4905;
  file_close();
  if(!ok) {
    file_res = FR_OK;
    return "xenocrisis_rp2040.bin";
  }
  file_open((const uint8_t*)XC_SOC_FILE, FA_READ);
  ok = !file_res && soc_tables(&t);
  file_close();
  file_res = FR_OK;
  return ok ? NULL : "xc_soc.bin";
}
#endif

#if !defined(XC_SPLIT) || defined(XC_LOAD_UNIT)

/* len bytes (a multiple of 512) from file offset off straight into the PSRAM at dst, by the
   SD DMA like load_stream */
static uint8_t offload(const char *fn, uint32_t off, uint32_t len, uint32_t dst) {
  set_mcu_addr(dst);
  file_open((const uint8_t*)fn, FA_READ);
  if(file_res) return 0;
  ff_sd_offload = 1;
  f_lseek(&file_handle, off);
  while(len && !file_res) {
    ff_sd_offload = 1;
    sd_offload_tgt = 0;
    UINT n = file_read();
    if(!n) break;
    len -= n < len ? n : len;
  }
  file_close();
  return !file_res && !len;
}

/* one patch table entry at offset off of xc_soc.bin (open): redirect a firmware function */
static void patch_entry(uint32_t off) {
  uint32_t e[3];                                   /* flash address, target, kind */
  if(file_readblock(e, off, 12) != 12) return;
  uint32_t addr = e[0];
  if(e[2] == 0) {
    /* push {r0}; ldr r0, [pc, #k]; mov ip, r0; pop {r0}; bx ip; nop; .word target */
    uint32_t lit = (addr + 13) & ~3u;
    uint16_t code[6] = { 0xB401, 0x4800 | (uint16_t)((lit - ((addr + 6) & ~3u)) / 4), 0x4684,
                         0xBC01, 0x4760, 0xBF00 };
    sram_writeblock(code, psram_of(addr), 12);
    sram_writeblock(&e[1], psram_of(lit), 4);
  } else if(e[2] == 1) {
    sram_writeblock(&e[1], psram_of(addr + 12), 4);  /* existing veneer: new target */
  } else if(e[2] == 3) {
    sram_writeblock(&e[1], psram_of(addr), 4);       /* code patch (mk2 table): the word */
  } else {
    uint16_t code[2] = { 0x2000, 0x4770 };           /* movs r0, #0; bx lr */
    sram_writeblock(code, psram_of(addr), 4);
  }
}

/* The LPHK table at offset off of xc_soc.bin (open), n entries {flash address, word}, into e: read
   whole and looked at (word aligned, inside the firmware's image) before anything is written, so a
   card that fails half way leaves no half of the hook in the code.  0 = no hook. */
static uint8_t lphk_read(uint32_t off, uint32_t n, uint32_t e[][2]) {
  if(file_readblock(e, off, n * 8) != n * 8) return 0;
  for(uint32_t i = 0; i < n; i++)
    if((e[i][0] & 3) || e[i][0] < XC_FW_LO || e[i][0] + 4 > XC_FW_HI) return 0;
  return n;
}

/* `len` bytes of the file open in file_handle, from offset `off`, into the running CRC32 *crc: 1 KB
   per read (two sectors), into the load's FRAME (scratch.h; an xc load has no .sms / .a26 path, its
   other user); straight from the card, never through PSRAM. */
static uint8_t xc_file_crc(uint32_t off, uint32_t len, uint32_t *crc) {
  uint8_t *buf = (uint8_t *)scratch_frame;
  uint32_t c = *crc;
  if(f_lseek(&file_handle, off) != FR_OK) return 0;
  while(len) {
    UINT n = len < 1024 ? len : 1024, got = 0;
    if(f_read(&file_handle, buf, n, &got) != FR_OK || got != n) return 0;
    for(UINT i = 0; i < n; i++) c = crc32_update_inline(c, buf[i]);
    len -= n;
  }
  *crc = c;
  return 1;
}

/* XCCRC (netblk.h): the dump's part, summed from the file or known from the load before it of the
   same file (its size, date, time, first cluster and 8 of its sectors), then xc_soc.bin's part,
   always; the soft CPU held (the PSRAM is not read at all).  0 = a file could not be read. */
static uint8_t xc_identity(uint32_t *out) {
  FILINFO fi;
  uint32_t sample = crc32_init(), c = crc32_init();
  uint8_t ok;
  fi.lfname = NULL;                                /* _USE_LFN: no long name wanted */
  if(f_stat((const TCHAR*)XC_FLASH_FILE, &fi) != FR_OK) return 0;
  file_open((const uint8_t*)XC_FLASH_FILE, FA_READ);
  ok = !file_res;
  for(uint32_t k = 0; ok && k < 8; k++) ok = xc_file_crc(k * (XC_CRC_DUMP / 8), 512, &sample);
  if(ok && xcd.ok && xcd.size == fi.fsize && xcd.date == fi.fdate && xcd.time == fi.ftime
     && xcd.clust == file_handle.sclust && xcd.sample == sample) {
    c = xcd.crc;
  } else if(ok) {
    printf("XC: summing the dump for its identity\n");
    xcd.ok = 0;
    ok = xc_file_crc(0, XC_CRC_DUMP, &c);
    if(ok) {
      xcd.size = fi.fsize; xcd.date = fi.fdate; xcd.time = fi.ftime;
      xcd.clust = file_handle.sclust; xcd.sample = sample; xcd.crc = c; xcd.ok = 1;
    }
  }
  file_close();
  if(ok) {
    file_open((const uint8_t*)XC_SOC_FILE, FA_READ);
    ok = !file_res && xc_file_crc(XC_CRC_SOC_OFF, XC_CRC_SOC, &c);
    file_close();
  }
  file_res = FR_OK;
  *out = crc32_finalize(c);
  return ok;
}

uint8_t xc_load_image(void) {
  xc_tabs_t t = { 0, 0, 0, 0, 0 };
  uint32_t lp[XC_LPHK_MAX][2];
  uint8_t n_lp = 0;
  xc_lp_ready = 0;
  xc_lp_hook_n = xc_lp_hook_seen = 0;
  if(!offload(XC_FLASH_FILE, 0x020000u, 0xCE0000u, 0x020000u)
     || !offload(XC_FLASH_FILE, 0x000000u, 0x020000u, 0xD00000u)
     || !offload(XC_SOC_FILE, 0x200u, 0x8000u, 0xD20000u)) {
    printf("XC: read error %d\n", file_res);
    return 0;
  }
  file_open((const uint8_t*)XC_SOC_FILE, FA_READ);
  if(!file_res && soc_tables(&t)) {
    for(uint32_t i = 0; i < t.n_main; i++) patch_entry(0x4210u + i * 12);
#ifdef CONFIG_MK2
    for(uint32_t i = 0; i < t.n_mk2; i++) patch_entry(t.t_mk2 + 8 + i * 12);
#endif
    if(linkplay_on && t.n_lp) n_lp = lphk_read(t.t_lp + 8, t.n_lp, lp);
  }
  file_close();
  /* Link Play: the hook only in the mode, with every entry read and the game's identity known */
  if(n_lp && xc_identity(&xcc_value)) {
    for(uint8_t i = 0; i < n_lp; i++) sram_writeblock(&lp[i][1], psram_of(lp[i][0]), 4);
    memcpy(xc_lp_hook, lp, n_lp * sizeof(lp[0]));
    xc_lp_hook_n = n_lp;
    xc_lp_ready = 1;
  }
  printf("XC: image ok, %lu+%lu patches, Link Play hook %u\n", t.n_main, t.n_mk2, xc_lp_ready);
  return !file_res;
}

#endif

#ifndef XC_LOAD_UNIT
/* XCCRC of this load (netblk.h): 1 and the value with the hook in */
uint8_t xc_crc_get(uint32_t *crc) {
  *crc = xcc_value;
  return xc_lp_ready;
}

void xc_load_dump_save(void) {
  file_open((const uint8_t*)XC_FLASH_FILE, FA_READ);
  for(uint32_t off = 0; off < 0x8000u && !file_res; off += 512) {
    if(file_readblock(file_buf, 0xFF8000u + off, 512) != 512) break;
    sram_writeblock(file_buf, SRAM_SAVE_ADDR + off, 512);
  }
  file_close();
  printf("XC: save from the dump\n");
}

/* --- the running core ------------------------------------------------------------------- */

/* one byte to the FPGA with the gap spi.v needs after it (the block functions are unsafe
   with these commands, see sttng's xc_audio.c) */
static void xc_tx(uint8_t b) {
  FPGA_TX_BYTE(b);
  FPGA_TX_SYNC();
}

static void xc_run_cmd(uint8_t v) {
  FPGA_SELECT();
  xc_tx(FPGA_CMD_XC_RUN);
  xc_tx(v);
  xc_tx(0x00); /* flop */
  FPGA_DESELECT();
}

void xc_run(uint8_t msu_music) {
  xc_run_cmd(msu_music ? 3 : 1);
}

/* the soft CPU in reset (the core keeps it there only while the SNES clock is stopped, not with
   the console's reset line: a reset of the console alone leaves the RP2040 where it was) */
void xc_hold(void) {
  xc_run_cmd(0);
}

void xc_ram_clear(void) {
  sram_memset(XC_RAM_ADDR, XC_RAM_SIZE, 0);
}

/* LPX's counter at `off` (netblk.h, LPX_HOOK_*) up by n, saturating */
static void lpx_count(uint8_t off, uint8_t n) {
  uint8_t v = sram_readbyte(SRAM_LPX_ADDR + off);
  sram_writebyte(v > 0xFF - n ? 0xFF : v + n, SRAM_LPX_ADDR + off);
}

/* The Link Play hook's words in the soft CPU's image as this load wrote them?  A $11 that runs the
   dump's own code at 0x1000CCF8 never arms the session's gate: the console stops at tick 1
   (found on hardware).  The words that are not are told on the
   UART and, with `fix` (the soft CPU held), written again; returns how many were not. */
static uint8_t xc_hook_check(uint8_t fix) {
  uint8_t lost = 0;
  for(uint8_t i = 0; i < xc_lp_hook_n; i++) {
    uint32_t a = psram_of(xc_lp_hook[i][0]), w = 0;
    sram_readblock(&w, a, 4);
    if(w == xc_lp_hook[i][1]) continue;
    printf("XC: LPHK %08lx lost (%08lx)%s\n", xc_lp_hook[i][0], w, fix ? ", written again" : "");
    if(fix) sram_writeblock(&xc_lp_hook[i][1], a, 4);
    lost++;
  }
  return lost;
}

/* linkplay_poll's look (~100 ms), the soft CPU running: a hook found lost is counted once (LPX_HOOK_RUN),
   never written there -- the soft CPU may be fetching those very words; the next session reset does */
void xc_hook_watch(void) {
  if(!xc_lp_hook_n || xc_lp_hook_seen) return;
  if(xc_hook_check(0)) {
    xc_lp_hook_seen = 1;
    lpx_count(LPX_HOOK_RUN, 1);
  }
}

/* The RAM survives a reset of the soft CPU, and the game keeps in it what it never writes again
   when the save area is blank (the 20-byte save log of its heap): the RAM of before -- the power-on
   contents, or this console's own game before the reset -- would differ between two consoles.  So,
   held: the save area to LP_FILL (as the host's fill request leaves it), the RAM zeroed (~0.35 s; an
   MSU-1 track's DAC is held by the caller, snes_reset_held), then released with the game's MSU-1 mode
   (never 1 fixed: it would turn the Mk.III's MSU-1 music on without a pack).  The Mk.III's SoC clears
   the same range at its own start; the Mk.II's does not, and keeps its two stacks in block RAM the MCU
   cannot reach: xc_mix_install_mk2 clears those (src/xc_soc/xc_mix.c). */
void xc_session_reset(void) {
  uint8_t lost;
  xc_hold();
  /* the hook again before the soft CPU starts, whatever undid it (LPX_HOOK_RESET counts it) */
  if(xc_lp_ready && (lost = xc_hook_check(1))) lpx_count(LPX_HOOK_RESET, lost);
  xc_lp_hook_seen = 0;
  lpx_count(LPX_XC_RESTARTS, 1);
  linkplay_fill();
  xc_ram_clear();
  xc_run(romprops.has_msu1);
}

void xc_poll(void) {
#ifndef CONFIG_MK2
  /* Mk.III without an MSU-1 pack: the mixer posts each 20 ms music packet to the decode
     mailbox.  "Nothing decoded" (ret 0, final range 0) makes it end the track the way the
     RP2040 firmware treats corrupted music data, and the sound effects keep playing.  The
     Mk.II core is MSU-1 only and has no mailbox. */
  uint8_t st;
  FPGA_SELECT();
  xc_tx(FPGA_CMD_XCA_STATUS);
  FPGA_RX_BYTE(); /* null read */
  st = FPGA_RX_BYTE();
  FPGA_DESELECT();
  if(st & XCA_ST_RESET) {
    FPGA_SELECT();
    xc_tx(FPGA_CMD_XCA_ACKRESET);
    FPGA_DESELECT();
  } else if(st & XCA_ST_JOB) {
    FPGA_SELECT();
    xc_tx(FPGA_CMD_XCA_DONE);
    for(int i = 0; i < 9; i++) xc_tx(0x00);  /* ret, final range, flop */
    FPGA_DESELECT();
  }
#endif
}

void xc_service(void) {
  if(romprops.has_msu1) msu1_audio_service();
  else xc_poll();
}

#ifdef XC_DEBUG
void xc_report(void) {
  uint8_t st;
  uint32_t w[2] = { 0, 0 };
  if(xc_lp_hook_n)
    printf("XC: LPHK lost %u at session resets, %u while running\n", sram_readbyte(SRAM_LPX_ADDR + LPX_HOOK_RESET),
           sram_readbyte(SRAM_LPX_ADDR + LPX_HOOK_RUN));
  FPGA_SELECT();
  xc_tx(FPGA_CMD_XC_STATUS);
  FPGA_RX_BYTE(); /* null read */
  st = FPGA_RX_BYTE();
  for(int i = 0; i < 8; i++) w[i >> 2] |= (uint32_t)FPGA_RX_BYTE() << (8 * (i & 3));
  FPGA_DESELECT();
  if(!(st & 1)) return;
  /* halted: a core fault or a firmware panic.  The code and address are what a bug report
     needs; nothing else in the field can see them on the Mk.II (no UART). */
  int n = snprintf((char*)file_buf, sizeof(file_buf), "soft CPU halted: code %08lx at %08lx\r\n",
                   (unsigned long)w[0], (unsigned long)w[1]);
  printf("XC: %s", (char*)file_buf);
  file_open((const uint8_t*)"/sd2snes/xc_debug.txt", FA_WRITE | FA_CREATE_ALWAYS);
  if(!file_res && n > 0) file_write(n);
  file_close();
  file_res = FR_OK;
}
#endif
#endif
