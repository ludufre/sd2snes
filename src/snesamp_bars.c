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

   snesamp_bars.c: spectrum display of the SNESAMP player
*/

#include <stdlib.h>
#include <string.h>
#include "snesamp_bars.h"

/* limits of the bars in Hz: 40 * 400 ^ (n / 16) */
static const uint16_t limits[17] = {
  40, 58, 85, 123, 179, 260, 378, 550, 800,
  1163, 1692, 2460, 3578, 5203, 7566, 11003, 16000
};

/* power of a full scale sine is 1 << 56 */
typedef uint64_t (*power_t)(void const *data, unsigned int line);

/* Highest line of each bar, on a scale of 70 dB. The lines, but for the first
   and the last one, are (rate / 2 / count) Hz apart. */
static void make_bars(uint8_t *bars, power_t power, void const *data,
                      unsigned int count, uint32_t rate) {
  unsigned int bar, line, end;

  for(bar = 0; bar < 16; bar++) {
    uint64_t max = 0;
    int level = 0;

    line = limits[bar] * 2 * count / rate;
    if(!line) line = 1;
    end = limits[bar + 1] * 2 * count / rate;
    do {
      uint64_t p;
      if(line >= count - 1) break;
      p = power(data, line);
      if(p > max) max = p;
    } while(++line < end);
    if(max) {
      unsigned int bits = 63 - __builtin_clzll(max);
      /* 256 * log2(max), 397 of it are 4.7 dB */
      level = 256 * bits + (bits > 8 ? (max >> (bits - 8)) & 255 : 0);
      level = (level - 8185) / 397;
      if(level < 0) level = 0;
      if(level > 15) level = 15;
    }
    if(bar & 1) bars[bar / 2] |= level; else bars[bar / 2] = level << 4;
  }
}

static inline uint64_t square(int32_t x) {
  return (int64_t)x * x;
}

struct lines {
  mad_fixed_t const *xr;
  unsigned int right;           /* distance to the other channel */
};

/* A line of the MDCT depends on the phase. Its neighbours have the other part
   of it, which makes this come close to the magnitude. In the lowest lines they
   have more of the next bars instead. */
static uint64_t power_lines(void const *data, unsigned int line) {
  struct lines const *lines = data;
  mad_fixed_t const *left = lines->xr + line;
  mad_fixed_t const *right = left + lines->right;
  uint64_t power = square((left[0] + right[0]) / 2);
  uint64_t other = square(abs((left[1] + right[1]) / 2)
                          - abs((left[-1] + right[-1]) / 2));
  if(line < 8 && other > power) other = power;
  return power + other;
}

void bars_lines(uint8_t *bars, mad_fixed_t const xr[2][576],
                unsigned int channels, uint32_t rate) {
  struct lines lines = { xr[0], channels == 1 ? 0 : 576 };
  make_bars(bars, power_lines, &lines, 576, rate);
}

static uint64_t power_fft(void const *data, unsigned int line) {
  bars_fft_t const *fft = data;
  return square(fft->re[line]) + square(fft->im[line]);
}

void bars_init(bars_fft_t *fft) {
  /* sin(n + 1) = 2 cos(1) sin(n) - sin(n - 1), 30 bits */
  int32_t last = -6588356, sine = 0, next;

  for(unsigned int i = 0; i < BARS_FFT; i++) {
    fft->sine[i] = sine > 0x3fff8000L ? 32767 : (sine + (1 << 14)) >> 15;
    next = (int32_t)((2147443222LL * sine + (1L << 29)) >> 30) - last;
    last = sine;
    sine = next;
  }
}

void bars_samples(uint8_t *bars, bars_fft_t *fft, uint32_t rate) {
  int32_t *re = fft->re, *im = fft->im;
  unsigned int i, j, bit, half, step;

  /* Hann window; a full scale sine becomes 1 << 28 */
  for(i = 0; i < BARS_FFT; i++) {
    re[i] = re[i] * (32768L - fft->sine[(i + BARS_FFT / 4) % BARS_FFT]) >> 11;
  }
  memset(im, 0, sizeof(fft->im));
  for(i = 1, j = 0; i < BARS_FFT; i++) {
    for(bit = BARS_FFT / 2; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if(i < j) {
      int32_t swap = re[i];
      re[i] = re[j];
      re[j] = swap;
    }
  }
  for(half = 1, step = BARS_FFT / 2; step; half *= 2, step /= 2) {
    for(j = 0; j < half; j++) {
      int32_t c = fft->sine[j * step + BARS_FFT / 4];
      int32_t s = fft->sine[j * step];
      for(i = j; i < BARS_FFT; i += 2 * half) {
        int32_t x = re[i + half], y = im[i + half];
        int32_t a = ((int64_t)x * c + (int64_t)y * s) >> 15;
        int32_t b = ((int64_t)y * c - (int64_t)x * s) >> 15;
        re[i + half] = re[i] - a;
        im[i + half] = im[i] - b;
        re[i] += a;
        im[i] += b;
      }
    }
  }
  make_bars(bars, power_fft, fft, BARS_FFT / 2, rate);
}
