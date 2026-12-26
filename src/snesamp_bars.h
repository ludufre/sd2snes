/* sd2snes - SD card based universal cartridge for the SNES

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

   snesamp_bars.h: spectrum display of the SNESAMP player
*/

#ifndef SNESAMP_BARS_H
#define SNESAMP_BARS_H

#include <stdint.h>
#include "mad/fixed.h"

/* 16 bars from 40 Hz to 16 kHz, 4 bits each (the first one is in the high half
   of byte 0). One step is 4.7 dB, 15 is a sine at full scale. */
#define SNESAMP_BARS_SIZE       (8)

/* samples of one spectrum from bars_samples() */
#define BARS_FFT                (1024)

typedef struct {
  int32_t re[BARS_FFT], im[BARS_FFT];
  int16_t sine[BARS_FFT];
} bars_fft_t;

/* From the frequency lines of an MP3 granule */
void bars_lines(uint8_t *bars, mad_fixed_t const xr[2][576],
                unsigned int channels, uint32_t rate);

/* From samples: put them into fft->re, 16 bit mono, and call bars_samples().
   It needs the table that bars_init() makes. */
void bars_init(bars_fft_t *fft);
void bars_samples(uint8_t *bars, bars_fft_t *fft, uint32_t rate);

#endif
