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

   cloudidx.c: the host's CLOUDIDX, looked up for the saves screen's cloud column (the
   contract is netblk.h).  Menu-only card overlay code (ovl2, with the screen's actions).
   Every read is bounded: a binary search of at most 16 steps over the n entries the
   header claims (n checked against the region's size), then at most CI_SAME entries of the
   same hash.  An index that is not sorted gives wrong answers, never a hang.
*/

#include <stdint.h>
#include <string.h>
#include "config.h"
#include "memory.h"
#include "netblk.h"
#include "cloudidx.h"

#define CI_SAME   8                /* entries of one hash looked at, at most */

uint32_t cloudidx_hash(const char *path) {
  uint32_t h = 0x811c9dc5UL;
  uint8_t c;
  while((c = *path++)) {
    if(c >= 'a' && c <= 'z') c -= 'a' - 'A';
    h = (h ^ c) * 0x01000193UL;
  }
  return h;
}

int cloudidx_open(uint8_t *partial) {
  uint8_t hd[CI_HDR_SIZE];
  sram_readblock(hd, SRAM_NETBLK_ADDR + NB_HOST, 4);
  if(hd[NB_HS_MAGIC] != 'H' || hd[NB_HS_MAGIC + 1] != 'S' || !(hd[NB_HS_FLAGS] & NB_HS_F_PAIRED))
    return -1;
  sram_readblock(hd, SRAM_CLOUDIDX_ADDR, sizeof(hd));
  uint16_t n = hd[CI_H_N] | hd[CI_H_N + 1] << 8;
  if(hd[CI_H_MAGIC] != 'C' || hd[CI_H_MAGIC + 1] != 'I' || hd[CI_H_VERSION] != CI_VERSION
     || hd[CI_H_ESIZE] != CI_ENTRY_SIZE || hd[CI_H_ESIZE + 1] || n > CI_MAX)
    return -1;
  *partial = hd[CI_H_FLAGS] & (CI_F_PARTIAL | CI_F_UNAVAIL);
  return n;
}

static void ci_entry(uint8_t *e, int i) {
  sram_readblock(e, SRAM_CLOUDIDX_ADDR + CI_HDR_SIZE + (uint32_t)i * CI_ENTRY_SIZE, CI_ENTRY_SIZE);
}

uint8_t cloudidx_cell(int n, uint8_t partial, const char *path, uint8_t exists, const uint8_t *stamp) {
  uint8_t key[CI_ENTRY_SIZE], e[CI_ENTRY_SIZE];
  if(partial & CI_F_UNAVAIL) return SAVES_CLOUD_UNKNOWN;
  uint32_t h = cloudidx_hash(path), eh;
  int lo = 0, hi = n;
  uint8_t found = 0, steps = 16;
  memcpy(key + CI_E_H, &h, 4);
  memcpy(key + CI_E_SIZE, stamp, CI_ENTRY_SIZE - CI_E_SIZE);
  /* the first entry whose hash is not below h */
  while(lo < hi && steps--) {
    int mid = lo + (hi - lo) / 2;
    ci_entry(e, mid);
    memcpy(&eh, e + CI_E_H, 4);
    if(eh < h) lo = mid + 1;
    else hi = mid;
  }
  for(uint8_t k = 0; k < CI_SAME && lo < n; k++, lo++) {
    ci_entry(e, lo);
    if(memcmp(e, key, 4)) break;
    if(!exists) return SAVES_CLOUD_ONLY;
    found = 1;
    if(!memcmp(e, key, CI_ENTRY_SIZE)) return SAVES_CLOUD_OK;
  }
  if(found) return SAVES_CLOUD_PEND;
  return exists && !partial ? SAVES_CLOUD_NO : SAVES_CLOUD_NONE;
}
