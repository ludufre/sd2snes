/* sd2snes - SD card based universal cartridge for the SNES

   filecrc.h: the size and CRC-32 of card files, read straight from the card for a USB host
   (opcode USBINT_SERVER_OPCODE_CRC, usbinterface.c).  A host that installs files (the
   sd2snes+ Link's firmware update) tells which ones the card already has without bringing
   their bytes over the USB, which is the slow part (~0.35 MB/s measured, against the card's
   own read speed).

   THE COMMAND (a 512-byte command block, space FILE, no data phase in either direction):
     [8..11]    the first path's resume offset (U32BE; 0 = from the start)
     [12..15]   the first path's running CRC register at that offset (U32BE; read only when
                the offset is not 0: what an earlier answer gave in its [8..15])
     [256..511] the paths, absolute ("/sd2snes/m3nu.bin"; a relative one is FILECRC_NOFILE),
                each NUL-terminated; an empty one, a name the block cuts, or FILECRC_MAX of
                them end the list
   THE ANSWER (the response block):
     [5]        0 = served; FILECRC_E_BUSY = not now (only the menu serves it: a game, the
                boot); 1 = an older firmware that does not know the opcode
     [6]        how many paths are done, from the first (0..FILECRC_MAX)
     [7]        1 = the path after them was started and not finished: send it again first,
                with [8..15] as its resume offset and CRC register
     [8..11]    that resume offset (U32BE)        [12..15] that CRC register (U32BE)
     [16 + 12 * i], for each path done: [0] FILECRC_OK / _NOFILE / _READERR, [1..3] 0,
                [4..7] its size (U32BE), [8..11] its CRC-32 (U32BE; the zlib one)
   A command spends about FILECRC_BUDGET_MS reading: whatever is left (the rest of the
   list, or of a large file) is the host's next command.  Nothing is kept between commands
   (no open file, no state): a host that goes away leaves nothing behind.  The bound is
   checked between reads and before each path but the first, so a command reads at least
   one buffer (or opens one path) and at most one more read or open after the budget.  A
   resumed file is sought again from its first cluster (no link map): fine for the files of
   a release (a few MB); a file of hundreds of MB would spend its slices seeking. */
#ifndef FILECRC_H
#define FILECRC_H

#include <stdint.h>
#include "ff.h"

#define FILECRC_MAX        16    /* paths in one command (16 entries end at [208], before the size) */
#define FILECRC_BUDGET_MS  100   /* reading per command (the menu's own commands wait meanwhile) */

#define FILECRC_OK      0    /* hashed: size and CRC-32 */
#define FILECRC_NOFILE  1    /* not opened: not there, a folder, a name the card cannot take */
#define FILECRC_READERR 2    /* a read failed, or a resume offset past the file's end */

#define FILECRC_E_BUSY  2    /* the response's error byte: not served now */

/* Serves one command (the layout above) into resp, whose other bytes the caller set (a zeroed
   block).  fil is a file object it may open and closes again; buf[bufsize] its read buffer. */
void filecrc_serve(const uint8_t *cmd, uint8_t *resp, FIL *fil, uint8_t *buf, UINT bufsize);

#endif
