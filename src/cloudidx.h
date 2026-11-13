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

   cloudidx.h: reading the host's CLOUDIDX (the contract is netblk.h)
*/

#ifndef CLOUDIDX_H
#define CLOUDIDX_H

#include <stdint.h>

/* FNV-1a 32 of a card path, 'a'..'z' folded to 'A'..'Z' (netblk.h, CLOUDIDX) */
uint32_t cloudidx_hash(const char *path);
/* the index's entry count, or -1 when there is no valid index from a paired host;
   *partial = its CI_F_PARTIAL and CI_F_UNAVAIL bits */
int cloudidx_open(uint8_t *partial);
/* SAVES_CLOUD_* (memory.h) of the card file `path` in an index of n entries opened by
   cloudidx_open: whether it exists, and its stamp, 8 bytes laid out like an entry's +4..+11
   (u32 size, u16 fdate, u16 ftime, little-endian) */
uint8_t cloudidx_cell(int n, uint8_t partial, const char *path, uint8_t exists, const uint8_t *stamp);

#endif
