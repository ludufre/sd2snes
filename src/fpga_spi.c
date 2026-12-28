/* sd2snes - SD card based universal cartridge for the SNES
   Copyright (C) 2009-2012 Maximilian Rehkopf <otakon@gmx.net>
   uC firmware portion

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

   fpga_spi.h: functions for SPI ctrl, SRAM interfacing and feature configuration
*/
/*

        SPI commands

        cmd        param                function
   =============================================
        0t        bbhhll        set address to 0xbbhhll
                                t = target
                                target: 0 = RAM
                                        1 = MSU Audio buffer
                                        2 = MSU Data buffer
                                targets 1 & 2 only require 2 address bytes to
                                be written.

        10        bbhhll        set SNES input address mask to 0xbbhhll
        20        bbhhll        set SRAM address mask to 0xbbhhll

        3m        -             set mapper to m
                                0=HiROM, 1=LoROM, 2=ExHiROM, 6=SF96, 7=Menu

        4s        -             trigger SD DMA (512b from SD to memory)
                                s: Bit 2 = partial, Bit 1:0 = target
                                target: see above

        60        xsssyeee      set SD DMA partial transfer parameters
                                x: 0 = read from sector start (skip until
                                       start offset reached)
                                   8 = assume mid-sector position and read
                                       immediately
                                sss = start offset (msb first)
                                y: 0 = skip rest of SD sector
                                   8 = stop mid-sector if end offset reached
                                eee = end offset (msb first)

        8p        -             read (RAM only)
                                p: 0 = no increment after read
                                   8 = increment after read

        9p        {xx}*         write xx
                                p: i-tt
                                tt = target (see above)
                                i = increment (see above)

        D6        cccc          set in-game menu combo mask (SA-1 mk3 only; every
                                other core ignores the opcode, which is what makes
                                it safe to send unconditionally)

        E0        ssrr          set MSU-1 status register (=FPGA status [7:0])
                                ss = bits to set in status register (1=set)
                                rr = bits to reset in status register (1=reset)

        E1        -             pause DAC
        E2        -             resume/play DAC
        E3        hhll          set DAC playback pointer
        E4        hhll          set MSU read pointer

        E5        tt{7}         set RTC (SPC7110 format + 1000s of year,
                                         nibbles packed)
                                eg 0x20111210094816 is 2011-12-10, 9:48:16
        E6        ssrr          set/reset BS-X status register [7:0]
        E7        -             reset SRTC state
        E8        -             reset DSP program and data ROM write pointers
        E9        hhmmllxxxx    write+incr. DSP program ROM (xxxx=dummy writes)
        EA        hhllxxxx      write+incr. DSP data ROM (xxxx=dummy writes)
        EB        rr            control DSP reset
        EC        vv            set DAC volume boost
                                  vv[2:0]: 0 = 1x
                                           1 = 1.5x
                                           2 = 2x
                                           3 = 3x
                                           4 = 4x
        ED        -             set feature enable bits (see below)
        EE        -             set $213f override value (0=NTSC, 1=PAL)
        EF        aaaa          set DSP core features (see below)
        EF        aa            set SGB core features (see below)
        F0        -             receive test token (to see if FPGA is alive)
        F1        -             receive status (16bit, MSB first), see below

        F2        -             get MSU data address (32bit, MSB first)
        F3        -             get MSU audio track no. (16bit, MSB first)
        F4        -             get MSU volume (8bit)

        FE        -             get SNES master clock frequency (32bit, MSB first)
                                measured 1x/sec
        FF        {xx}*         echo (returns the sent data in the next byte)

        FPGA status word:
        bit        function
   ==========================================================================
         15        SD DMA busy (0=idle, 1=busy)
         14        DAC read pointer MSB
         13        MSU read pointer MSB
         12        reserved (0)
         11        reserved (0)
         10        reserved (0)
          9        reserved (0)
          8        reserved (0)
          7        reserved (0)
          6        reserved (0)
          5        MSU1 Audio request from SNES
          4        MSU1 Data request from SNES
          3        MSU1 Audio control status: 0=no resume, 1=resume
          2        MSU1 Audio control status: 0=no repeat, 1=repeat
          1        MSU1 Audio control status: 0=pause, 1=play
          0        MSU1 Audio control request

        FPGA feature enable bits:
        bit        function
   ==========================================================================
        12         enable Satellaview base unit emulation
        11         enable DMA1 registers
      10-7         $2100 brightness limit (4 bits)
         6         enable $2100 DAC fix for 1CHIP
         5         enable permanent snescmd unlock (during load handshake)
         4         enable $213F override
         3         enable MSU1 registers
         2         enable SRTC registers
         1         enable ST0010 mapping
         0         enable DSPx mapping

        DSP core features (DSP1-4 / ST0010)
   ==========================================================================
      15-4         -
       3-0         number of additional clocks per DSP cycle (7+x)

        DSP core features (Cx4)
        bit
   ==========================================================================
      15-1         -
         0         speed (0: more faithful; 1: no waitstates)





*/

#include "bits.h"
#include "fpga.h"
#include "config.h"
#include "uart.h"
#include "spi.h"
#include "fpga_spi.h"
#include "timer.h"
#include "sdnative.h"
#include "cfg.h"
#include "wdiag.h"
#include "bserase.h"

extern cfg_t CFG;   /* bus_compat -> featurebits[13] in fpga_set_features */

/* The four out-of-line bodies behind FPGA_SELECT/FPGA_DESELECT/FPGA_WAIT_RDY(_TO).
   They exist purely to stop the ready-wait and the chip-select sequence from being
   pasted into every one of their ~200 call sites; the code they run is the original
   macro body, verbatim.  noinline keeps LTO from undoing that on the mk2. */
void __attribute__((noinline)) fpga_select(void) {
#ifdef GBC_WEDGE_DIAG
  wd_spi_select();
#endif
  FPGA_SELECT_INLINE();
}

void __attribute__((noinline)) fpga_deselect(void) {
  FPGA_DESELECT_INLINE();
}

void __attribute__((noinline)) fpga_wait_rdy(void) {
#ifdef GBC_WEDGE_DIAG
  /* the original body with the MCU_RDY poll bounded by WD_RDY_LIMIT_US */
  __NOP(); __NOP(); __NOP(); __NOP();
  while(!BITBAND(SPI_REGS->SPI_SR, SPI_TFE));
  __NOP();__NOP();__NOP();__NOP();__NOP();__NOP();__NOP();__NOP();__NOP();__NOP();__NOP();__NOP();
  if(!BITBAND(FPGA_MCU_RDY_REG->GPIO_I, FPGA_MCU_RDY_BIT)) {
    uint32_t t0 = wd_cycles(), dt = 0;
    while(!BITBAND(FPGA_MCU_RDY_REG->GPIO_I, FPGA_MCU_RDY_BIT)) {
      dt = wd_cycles() - t0;
      if(dt > WD_RDY_LIMIT_US * WD_CYC_PER_US) {
        wd_rdy_timeout(dt);
        return;
      }
    }
    wd_rdy_waited(dt);
  }
#else
  FPGA_WAIT_RDY_INLINE();
#endif
}

int __attribute__((noinline)) fpga_wait_rdy_to(void) {
  uint8_t timedout = 0;
  FPGA_WAIT_RDY_TO_INLINE(timedout);
  return timedout;
}

void fpga_spi_init(void) {
  spi_init();
  GPIO_MODE_IN(FPGA_MCU_RDY_REG, FPGA_MCU_RDY_BIT);
}

/* Commands of one byte plus 0, 1 or 2 (big-endian) bytes of value: a call each instead of
   the select/tx/deselect sequence inlined at every setter. */
void fpga_cmd0(uint8_t cmd) {
  FPGA_SELECT();
  FPGA_TX_BYTE(cmd);
  FPGA_DESELECT();
}
void fpga_cmd8(uint8_t cmd, uint8_t v) {
  FPGA_SELECT();
  FPGA_TX_BYTE(cmd);
  FPGA_TX_BYTE(v);
  FPGA_DESELECT();
}
void fpga_cmd16(uint8_t cmd, uint16_t v) {
  FPGA_SELECT();
  FPGA_TX_BYTE(cmd);
  FPGA_TX_BYTE(v >> 8);
  FPGA_TX_BYTE(v);
  FPGA_DESELECT();
}

void set_msu_addr(uint16_t address) {
  fpga_cmd16(FPGA_CMD_SETADDR | FPGA_TGT_MSUBUF, address);
}

void set_dac_addr(uint16_t address) {
  fpga_cmd16(FPGA_CMD_SETADDR | FPGA_TGT_DACBUF, address);
}

void set_mcu_addr(uint32_t address) {
#ifdef GBC_WEDGE_DIAG
  wd_set_addr(address);
#endif
  FPGA_SELECT();
  // wait for prior operations to clear out
  FPGA_WAIT_RDY();
  FPGA_TX_BYTE(FPGA_CMD_SETADDR | FPGA_TGT_MEM);
  FPGA_TX_BYTE((address >> 16) & 0xff);
  FPGA_TX_BYTE((address >> 8) & 0xff);
  FPGA_TX_BYTE((address) & 0xff);
  FPGA_DESELECT();
}

void set_saveram_base(uint8_t mask) {
  fpga_cmd8(FPGA_CMD_SETRAMBASE, mask);
}

/* Every mask/base register below is one command byte followed by a 24-bit
   big-endian value.  set_mcu_addr looks the same but is NOT one of these: it
   waits for FPGA_MCU_RDY in the middle and is the hot path of every sram_*. */
static void fpga_cmd24(uint8_t cmd, uint32_t v) {
  FPGA_SELECT();
  FPGA_TX_BYTE(cmd);
  FPGA_TX_BYTE((v >> 16) & 0xff);
  FPGA_TX_BYTE((v >> 8) & 0xff);
  FPGA_TX_BYTE((v) & 0xff);
  FPGA_DESELECT();
}

void set_saveram_mask(uint32_t mask) {
  fpga_cmd24(FPGA_CMD_SETRAMMASK, mask);
}

void set_rom_mask(uint32_t mask) {
  fpga_cmd24(FPGA_CMD_SETROMMASK, mask);
}

/* SPC7110: the data ROM window in PSRAM.  The core computes
   psram_addr = base + (offset & mask), so the mask must span only the DROM
   (power of two); the firmware programs both before the SNES is released.
   Every other core ignores $d7/$d8. */
void set_drom_base(uint32_t base) {
  fpga_cmd24(FPGA_CMD_SETDROMBASE, base);
}

void set_drom_mask(uint32_t mask) {
  fpga_cmd24(FPGA_CMD_SETDROMMASK, mask);
}

/* SPC7110: PSRAM base of the expansion ROM the Tengai Makyou Zero
   translations add at banks $40-4f (flat, outside the $483x window logic).
   1 MB-aligned by contract -- the core concatenates base[23:20] with the
   bank offset -- and 0 means no expansion chip, so it is sent on every
   SPC7110 load like $d7/$d8 and never carries a stale value over.  Every
   other core ignores $db. */
void set_exp_base(uint32_t base) {
  fpga_cmd24(FPGA_CMD_SETEXPBASE, base);
}

void set_rom_mask_b(uint32_t mask) {
  fpga_cmd24(FPGA_CMD_SETROMMASK_B, mask);
}

void set_saveram_mask_b(uint32_t mask) {
  fpga_cmd24(FPGA_CMD_SETRAMMASK_B, mask);
}

void set_mapper(uint8_t val) {
  fpga_cmd0(FPGA_CMD_SETMAPPER(val));
}

uint8_t fpga_test() {
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_TEST);
  uint8_t result = FPGA_RX_BYTE();
  FPGA_DESELECT();
  return result;
}

uint16_t fpga_status() {
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_GETSTATUS);
  uint16_t result = (FPGA_RX_BYTE()) << 8;
  result |= FPGA_RX_BYTE();
  FPGA_DESELECT();
  return result;
}

int8_t fpga_bs_erase_all(uint8_t seq) {
  fpga_test();   /* a core without FPGA_CMD_BSERASEINFO then answers 0xA5 0xA5 */
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_BSERASEINFO);
  uint8_t b1 = FPGA_RX_BYTE();
  uint8_t b2 = FPGA_RX_BYTE();
  FPGA_DESELECT();
  return bs_erase_all_of(b1, b2, seq);
}

/* BS-X over-the-air download bridge (FPGA receiver in bsx.v, BSX_RX; only sent with a BS-X
 * cart loaded, i.e. the base core or the mk2 bsx variant).
 * ctl: bit0 = arm (1 keeps the receiver armed on `chan`), bit1 = stage a fragment, bit2 = the
 * fragment's prefix table is at its slot + 0x8100 (relayed as the host wrote it; bsx_dl.h).
 * A fragment lives in the ring at SRAM_BSX_DL_RING_ADDR + base; `frames` = ceil(size/22).
 * The base/frames are clocked into the FPGA before the stage strobe (byte 10). */
void fpga_bs_dl_set(uint8_t ctl, uint16_t chan, uint32_t base, uint16_t frames) {
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_BSXDLSET);       /* 1: opcode */
  FPGA_TX_BYTE(ctl);                     /* 2: bit0=arm, bit1=stage */
  FPGA_TX_BYTE(chan & 0xff);             /* 3: channel lo */
  FPGA_TX_BYTE((chan >> 8) & 0x03);      /* 4: channel hi (2 bits) */
  FPGA_TX_BYTE(base & 0xff);             /* 5: ring base lo */
  FPGA_TX_BYTE((base >> 8) & 0xff);      /* 6: ring base mid */
  FPGA_TX_BYTE((base >> 16) & 0x01);     /* 7: ring base hi (1 bit, <=128KB) */
  FPGA_TX_BYTE(frames & 0xff);           /* 8: frames lo (16-bit: a 32KB data group = 1490) */
  FPGA_TX_BYTE((frames >> 8) & 0xff);    /* 9: frames hi */
  FPGA_TX_BYTE(0x00);                    /* 10: apply arm + stage strobe (rising) */
  FPGA_TX_BYTE(0x00);                    /* 11: clear the stage strobe */
  FPGA_DESELECT();
}

/* Read the receiver's state (BSX_DL_FPGA_BYTES): out[0] = drain notify (bumps mod 4 once
   each time the Town fully consumes the loaded fragment with none staged behind it,
   edge-compared like bs_erase_seq), out[1..2] = the channel the Town tuned stream 0 to
   (10 bits, LE), out[3] = flags (BS_DL_ST_F_* in bsx_dl.h; an older core sets only bits 0-1),
   out[4..8] = the debug probe (bsx.v bs_dl_dbg_*; zeros without it, as on the mk2),
   out[9] = fragment loads (wraps; zero on an older core). */
void fpga_bs_dl_status(uint8_t *out) {
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_BSXDLSEQ);
  for(uint8_t i = 0; i < BSX_DL_FPGA_BYTES; i++) out[i] = FPGA_RX_BYTE();
  FPGA_DESELECT();
}

void fpga_set_sddma_range(uint16_t start, uint16_t end) {
  DBG_SD_OFFLOAD printf("FPGA set partial range %u - %u\n", start, end);
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_SDDMA_RANGE);
  FPGA_TX_BYTE(start >> 8);
  FPGA_TX_BYTE(start & 0xff);
  FPGA_TX_BYTE(end >> 8);
  FPGA_TX_BYTE(end & 0xff);
  FPGA_DESELECT();
}

void fpga_sddma(uint8_t tgt, uint8_t partial) {
  GPIO_MODE_IN(SD_CLKREG, SD_CLKBIT);
  fpga_cmd8(FPGA_CMD_SDDMA | (tgt & 3) | (partial ? FPGA_SDDMA_PARTIAL : 0), 0x00);  /* dummy for falling DMA_EN edge */
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_GETSTATUS);
  DBG_SD_OFFLOAD printf("FPGA DMA tgt=%u partial=%u, wait for completion...", tgt, partial);
  while(FPGA_RX_BYTE() & 0x80) {
    FPGA_RX_BYTE(); /* eat the 2nd status byte */
  }
  GPIO_MODE_OUT(SD_CLKREG, SD_CLKBIT);
  DBG_SD_OFFLOAD printf("...complete\n");
  FPGA_DESELECT();
}

void dac_play() {
  fpga_cmd8(FPGA_CMD_DACPLAY, 0x00);       /* latch reset */
}

void dac_pause() {
  fpga_cmd8(FPGA_CMD_DACPAUSE, 0x00);      /* latch reset */
}

void dac_reset(uint16_t address) {
  fpga_cmd16(FPGA_CMD_DACSETPTR, address);
}

/* Arm the autonomous SFX fetcher (sfxdma.v) with the PSRAM base + body length of a
   preloaded PCM effect and kick playback.  The FPGA then streams it into dac_buf on
   its own -- no MCU refill, so it survives any menu-side SD blocking. */
void fpga_sfx_play(uint32_t base, uint32_t len) {
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_SFX_PLAY);       /* 0xfb */
  FPGA_TX_BYTE((base >> 16) & 0xff);
  FPGA_TX_BYTE((base >> 8) & 0xff);
  FPGA_TX_BYTE((base) & 0xff);
  FPGA_TX_BYTE((len >> 16) & 0xff);
  FPGA_TX_BYTE((len >> 8) & 0xff);
  FPGA_TX_BYTE((len) & 0xff);            /* last byte -> kick */
  FPGA_DESELECT();
}

uint8_t fpga_sfx_status(void) {
  uint8_t st;
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_SFX_STATUS);     /* 0xf7 */
  st = FPGA_RX_BYTE();
  FPGA_DESELECT();
  return st;
}

/* The MSU-1 volume register (msu.v volume_r): only the SNES writes it ($2006), and a configuration of
   the FPGA puts it back to its initial value. */
uint8_t fpga_msu_volume(void) {
  uint8_t v;
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_MSUGETVOLUME);   /* 0xf4 */
  v = FPGA_RX_BYTE();
  FPGA_DESELECT();
  return v;
}

/* Abort the SFX fetcher and hand the dac_buf write port back to the MCU SD-DMA path
   (in-game MSU-1 / FMV music).  Called at game load. */
void fpga_sfx_disable(void) {
  fpga_cmd8(FPGA_CMD_SFX_DISABLE, 0x00);   /* 0xfc + one param byte -> disable strobe */
}

void msu_reset(uint16_t address) {
  fpga_cmd16(FPGA_CMD_MSUSETPTR, address);
}

void set_msu_status(uint16_t status) {
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_MSUSETBITS);
  FPGA_TX_BYTE(status & 0xff);
  FPGA_TX_BYTE((status >> 8) & 0xff);
  FPGA_TX_BYTE(0x00); /* latch reset */
  FPGA_DESELECT();
}

uint16_t get_msu_track() {
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_MSUGETTRACK);
  uint16_t result = (FPGA_RX_BYTE()) << 8;
  result |= FPGA_RX_BYTE();
  FPGA_DESELECT();
  return result;
}

uint32_t get_msu_pointer() {
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_MSUGETSCADDR);
  uint32_t result = (FPGA_RX_BYTE()) << 24;
  result |= (FPGA_RX_BYTE()) << 16;
  result |= (FPGA_RX_BYTE()) <<  8;
  result |= (FPGA_RX_BYTE()) <<  0;
  FPGA_DESELECT();
  return result;
}

uint32_t get_msu_offset() {
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_MSUGETADDR);
  uint32_t result = (FPGA_RX_BYTE()) << 24;
  result |= (FPGA_RX_BYTE()) << 16;
  result |= (FPGA_RX_BYTE()) << 8;
  result |= (FPGA_RX_BYTE());
  FPGA_DESELECT();
  return result;
}

void set_bsx_regs(uint8_t set, uint8_t reset) {
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_BSXSETBITS);
  FPGA_TX_BYTE(set);
  FPGA_TX_BYTE(reset);
  FPGA_TX_BYTE(0x00); /* latch reset */
  FPGA_DESELECT();
}

uint64_t get_fpga_time() {
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_RTCGET);
  FPGA_TX_BYTE(0x00); /* dummy (copy current ftime to register) */
  uint64_t result = ((uint64_t)FPGA_RX_BYTE()) << 48;
  result |= ((uint64_t)FPGA_RX_BYTE()) << 40;
  result |= ((uint64_t)FPGA_RX_BYTE()) << 32;
  result |= ((uint64_t)FPGA_RX_BYTE()) << 24;
  result |= ((uint64_t)FPGA_RX_BYTE()) << 16;
  result |= ((uint64_t)FPGA_RX_BYTE()) << 8;
  result |= ((uint64_t)FPGA_RX_BYTE());
  FPGA_DESELECT();
  return result;
}

/* SPC7110 RTC-4513 battery backup, FPGA_SPC7110_RTC_LEN bytes: the status byte
   followed by the seven packed BCD time bytes.  Only the SPC7110 core answers;
   the shadow the core hands out is taken in one clock, so the eight bytes can
   never straddle a tick. */
void get_spc7110_rtc(uint8_t *state) {
  int i;
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_SPC7110RTCGET);
  FPGA_TX_BYTE(0x00); /* dummy (latch the current state into the shadow) */
  for(i = 0; i < FPGA_SPC7110_RTC_LEN; i++) state[i] = FPGA_RX_BYTE();
  FPGA_DESELECT();
}

void set_spc7110_rtc(const uint8_t *state) {
  int i;
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_SPC7110RTCSET);
  for(i = 0; i < FPGA_SPC7110_RTC_LEN; i++) FPGA_TX_BYTE(state[i]);
  FPGA_TX_BYTE(0x00); /* latch */
  FPGA_DESELECT();
}

void set_fpga_time(uint64_t time) {
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_RTCSET);
  FPGA_TX_BYTE((time >> 48) & 0xff);
  FPGA_TX_BYTE((time >> 40) & 0xff);
  FPGA_TX_BYTE((time >> 32) & 0xff);
  FPGA_TX_BYTE((time >> 24) & 0xff);
  FPGA_TX_BYTE((time >> 16) & 0xff);
  FPGA_TX_BYTE((time >> 8) & 0xff);
  FPGA_TX_BYTE(time & 0xff);
  FPGA_TX_BYTE(0x00);
  FPGA_DESELECT();
}

void fpga_reset_srtc_state() {
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_SRTCRESET);
  FPGA_TX_BYTE(0x00);
  FPGA_TX_BYTE(0x00);
  FPGA_DESELECT();
}

void fpga_reset_dspx_addr() {
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_DSPRESETPTR);
  FPGA_TX_BYTE(0x00);
  FPGA_TX_BYTE(0x00);
  FPGA_DESELECT();
}

void fpga_write_dspx_pgm(uint32_t data) {
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_DSPWRITEPGM);
  FPGA_TX_BYTE((data >> 16) & 0xff);
  FPGA_TX_BYTE((data >> 8) & 0xff);
  FPGA_TX_BYTE((data) & 0xff);
  FPGA_TX_BYTE(0x00);
  FPGA_TX_BYTE(0x00);
  FPGA_DESELECT();
}

void fpga_write_dspx_dat(uint16_t data) {
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_DSPWRITEDAT);
  FPGA_TX_BYTE((data >> 8) & 0xff);
  FPGA_TX_BYTE((data) & 0xff);
  FPGA_TX_BYTE(0x00);
  FPGA_TX_BYTE(0x00);
  FPGA_DESELECT();
}

void fpga_dspx_reset(uint8_t reset) {
  fpga_cmd8(FPGA_CMD_DSPRESET, reset);
}

/* ST018 core: start the FPGA-side read-back checksum of the firmware image
   in the Bus 2 SRAM (sum of all 160 KB bytes). Takes ~14 ms. */
void fpga_st018_vsum_start(void) {
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_ST018_VSUMSTART);
  FPGA_TX_BYTE(0x00);
  FPGA_TX_BYTE(0x00);
  FPGA_DESELECT();
}

/* ST018 core: read the checksum sweep result. Returns 1 while still busy. */
uint8_t fpga_st018_vsum_read(uint32_t *sum) {
  uint32_t s;
  uint8_t busy;
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_ST018_VSUMREAD);
  busy = FPGA_RX_BYTE() & 0x01;
  s = FPGA_RX_BYTE();
  s = (s << 8) | FPGA_RX_BYTE();
  s = (s << 8) | FPGA_RX_BYTE();
  s = (s << 8) | FPGA_RX_BYTE();
  FPGA_DESELECT();
  *sum = s;
  return busy;
}

/* savestate halt for the uPD7725 (DSP1-4) core: freezes every DSP flop so its
   internal state can be snapshotted/restored. MCU-driven path for bring-up;
   the savestate handler drives the same halt SNES-side via the $E8:07FF scan-window control byte. */
void fpga_dspx_ss_halt(uint8_t halt) {
  fpga_cmd8(FPGA_CMD_DSPSSHALT, halt);
}

void fpga_set_dac_boost(uint8_t boost) {
  fpga_cmd8(FPGA_CMD_DACBOOST, boost);
}

void fpga_set_features(uint16_t feat) {
  /* Bus-timing compat is a GLOBAL toggle, not per-ROM -> bit 13 is authoritative from
     CFG.bus_compat and forced on every feature write (overriding the dead FEAT_COMBO
     some ROMs still set).  main.v muxes the cart databus release window on featurebits[13]. */
  if (CFG.bus_compat) feat |= FEAT_BUSCOMPAT;
  else                feat &= ~FEAT_BUSCOMPAT;
  printf("set features: %04x\n", feat);
  fpga_cmd16(FPGA_CMD_SETFEATURE, feat);
  current_features = feat;
}

/* Only the SA-1 mk3 core decodes this; it arms the IRQ redirect while the buttons are held,
   which is what lets the menu open with NMI off.  Other cores drop the bytes. */
void fpga_set_ovl_combo(uint16_t combo) {
  printf("set in-game menu combo: %04x\n", combo);
  fpga_cmd16(FPGA_CMD_SET_OVL_COMBO, combo);
}

void fpga_set_213f(uint8_t data) {
  printf("set 213f: %d\n", data);
  fpga_cmd8(FPGA_CMD_SET213F, data);
}

/* Point the MCU's memory window at RAM0 (the PSRAM, unit 0) or RAM1 (the 4 Mbit SRAM,
   unit 1).  ONLY the fpga_test core decodes this -- see the opcode note in fpga_spi.h --
   so it is exclusively the RAM connection test's (src/memtest.c), which reconfigures to
   that core first.  Calling it under a runtime core would set an unrelated register. */
void fpga_select_mem(uint8_t unit) {
  fpga_cmd8(FPGA_CMD_SELECTMEM, unit);
}

void fpga_set_snescmd_addr(uint16_t addr) {
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_SNESCMD_SETADDR);
  FPGA_TX_BYTE(addr & 0xff);
  FPGA_TX_BYTE(addr >> 8);
  FPGA_DESELECT();
}

void fpga_write_snescmd(uint8_t data) {
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_SNESCMD_WRITE);
  FPGA_TX_BYTE(data);
  FPGA_TX_BYTE(0x00);
  FPGA_DESELECT();
}

uint8_t fpga_read_snescmd() {
  uint8_t data;
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_SNESCMD_READ);
  data = FPGA_RX_BYTE();
  FPGA_DESELECT();
  return data;
}

void fpga_write_cheat(uint8_t index, uint32_t code) {
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_CHEAT_WRITE);
  FPGA_TX_BYTE(index);
  FPGA_TX_BYTE(code >> 24);
  FPGA_TX_BYTE((code >> 16) & 0xff);
  FPGA_TX_BYTE((code >> 8) & 0xff);
  FPGA_TX_BYTE(code & 0xff);
  FPGA_DESELECT();
}

/* Poll the copier status (CMD 0xd5) until the copier is idle */
static uint8_t fpga_copier_poll(uint32_t timeout) {
  uint8_t st, idle = 0;
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_DMA_BUSY);
  do {
    st = FPGA_RX_BYTE();
    idle = (st & 0x01) ? 0 : idle + 1;
  } while(idle < 2 && --timeout);
  FPGA_DESELECT();
  return st;
}

/* MCU-driven FPGA copier op: copy len bytes src->dst inside the 24-bit PSRAM space,
   with the SNES held in reset (the arbiter grants the copier full bandwidth, any
   core that carries the copier).  Programs dma_r[0..9] via CMD 0xd4 (last byte =
   opcode COPY + trigger), then polls busy (CMD 0xd5).  Returns 0 on success, 1 if
   busy never cleared within the timeout (core has no copier / wedged) -> caller
   falls back to the byte-by-byte patch. */
static int fpga_copier_op_to(uint32_t src, uint32_t dst, uint32_t len, uint32_t timeout) {
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_DMA_OP);
  FPGA_TX_BYTE((dst >> 16) & 0xff);  /* dma_r[0] dst bank   */
  FPGA_TX_BYTE((src >> 16) & 0xff);  /* dma_r[1] src bank   */
  FPGA_TX_BYTE(src & 0xff);          /* dma_r[2] src[7:0]   */
  FPGA_TX_BYTE((src >> 8) & 0xff);   /* dma_r[3] src[15:8]  */
  FPGA_TX_BYTE(dst & 0xff);          /* dma_r[4] dst[7:0]   */
  FPGA_TX_BYTE((dst >> 8) & 0xff);   /* dma_r[5] dst[15:8]  */
  FPGA_TX_BYTE(len & 0xff);          /* dma_r[6] len[7:0]   */
  FPGA_TX_BYTE((len >> 8) & 0xff);   /* dma_r[7] len[15:8]  */
  FPGA_TX_BYTE((len >> 16) & 0xff);  /* dma_r[8] len[23:16] */
  FPGA_TX_BYTE(0x01);                /* dma_r[9] opcode COPY(0), loop 0, dir 0, trig 1 */
  FPGA_DESELECT();

  return fpga_copier_poll(timeout) & 0x01;
}

int fpga_copier_op(uint32_t src, uint32_t dst, uint32_t len) {
  return fpga_copier_op_to(src, dst, len, 60000000u); /* generous: a 4 MB copy is ~0.3 s of polling */
}

/* Cheap availability probe: same op with a MUCH shorter timeout.  On a core that
   has NO copier the 0xd5 (DMA_BUSY) command is unknown and the MISO can read back
   bit0=1 (phantom busy), so fpga_copier_op's 60M-iteration timeout would spin for
   seconds/tens of seconds -- bad now that the gate defaults ON.  A real copier
   finishes a 4-byte copy in microseconds; 100k SPI iterations (~tens of ms) is a
   huge margin, so the probe fails fast on a core without the copier. */
int fpga_copier_op_probe(uint32_t src, uint32_t dst, uint32_t len) {
  return fpga_copier_op_to(src, dst, len, 100000u);
}

/* Fire a copier op WITHOUT polling busy (#3, 1-trigger queue): the FPGA latches a
   trigger that arrives while it is still copying (op_kick), so small ops stream at
   SPI speed without the per-op busy-poll round-trip.  Use ONLY for small ops (the
   FPGA keeps up); a big op must still poll (fpga_copier_op) or the 1-deep queue
   overruns. */
void fpga_copier_op_nopoll(uint32_t src, uint32_t dst, uint32_t len) {
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_DMA_OP);
  FPGA_TX_BYTE((dst >> 16) & 0xff);
  FPGA_TX_BYTE((src >> 16) & 0xff);
  FPGA_TX_BYTE(src & 0xff);
  FPGA_TX_BYTE((src >> 8) & 0xff);
  FPGA_TX_BYTE(dst & 0xff);
  FPGA_TX_BYTE((dst >> 8) & 0xff);
  FPGA_TX_BYTE(len & 0xff);
  FPGA_TX_BYTE((len >> 8) & 0xff);
  FPGA_TX_BYTE((len >> 16) & 0xff);
  FPGA_TX_BYTE(0x01);
  FPGA_DESELECT();
}

/* Wait until the copier is idle, queue included (see fpga_copier_poll); returns the last
   status byte -- bit1 = overrun (a queued op was dropped, i.e. the MCU fired faster than
   the 1-deep queue could absorb).  Bounded timeout. */
uint8_t fpga_copier_wait(void) {
  return fpga_copier_poll(60000000u);
}

void fpga_set_chipfeat(uint16_t feat) {
  printf("chipfeat <= %d\n", feat);
  fpga_cmd16(FPGA_CMD_CHIPFEAT, feat);
}

#ifdef CONFIG_SNESAMP
/* 16 bit stereo samples, left first */
void pcm_write(const int16_t *samples, unsigned int frames) {
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_PCMWRITE);
  FPGA_TX_BLOCK((void*)samples, frames * 4);
  FPGA_DESELECT();
}

/* in Hz; also applies to what is in the FIFO already */
void pcm_set_rate(uint16_t rate) {
  fpga_cmd16(FPGA_CMD_PCMRATE, rate);
}

void pcm_get_status(pcm_status_t *status) {
  uint8_t hi;

  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_PCMSTATUS);
  hi = FPGA_RX_BYTE();
  status->silent = hi >> 7;
  status->level = ((hi & 0x1f) << 8) | FPGA_RX_BYTE();
  status->underruns = FPGA_RX_BYTE();
  status->dropped = FPGA_RX_BYTE();
  status->played = 0;
  for(uint8_t i = 0; i < 4; i++) {
    status->played = (status->played << 8) | FPGA_RX_BYTE();
  }
  FPGA_DESELECT();
}
#endif

uint8_t fpga_read_config(uint8_t group, uint8_t index) {
  uint8_t data;
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_CONFIG_READ);
  FPGA_TX_BYTE(group);
  FPGA_TX_BYTE(index);
  FPGA_RX_BYTE(); // null read to create delay
  data = FPGA_RX_BYTE();
  FPGA_DESELECT();
  return data;
}

void fpga_write_config(uint8_t group, uint8_t index, uint8_t value, uint8_t invmask) {
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_CONFIG_WRITE);
  FPGA_TX_BYTE(group);
  FPGA_TX_BYTE(index);
  FPGA_TX_BYTE(value);
  FPGA_TX_BYTE(invmask);
  FPGA_TX_BYTE(0x00); // flop reset
  FPGA_DESELECT();
}
