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
   KEY MODE (command [16] = FILECRC_MODE_KEY, with NB_CAP3_FILEKEY): each path's QUICK KEY instead
   (romidx_fmt.h, THE QUICK KEY: the CRC-32 of the body's first 64 KB and of the 64 KB at 128 KB,
   the body being the file without the header rom_body_span names).  [8..15] are not read and a
   path is never split: once opened, its key is done in the same command, so [7] stays 0.  Each
   entry then has [1] = FILECRC_MODE_KEY (an older firmware leaves 0 there and hashed the whole
   file: a host drops such a value), [2] = FILECRC_HDR_*, [4..7] the body's size, [8..11] the key.
   A command spends about FILECRC_BUDGET_MS reading: whatever is left (the rest of the
   list, or of a large file) is the host's next command.  No file stays open between
   commands: what is kept is the head of the last file's object (filecrc_forget drops it, as a
   PUT, RM, MV or MKDIR of a file does), so a command that resumes that same path goes on from
   where the one before stopped without opening it again (an open searches its folder, which in
   a folder of thousands took the whole budget and left one buffer a command); a card mounted
   again since is opened anew.  The bound is checked between reads and before each path but the
   first, so a command reads at least one buffer (or opens one path) and at most one more read
   or open after the budget. */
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

#define FILECRC_C_MODE      16   /* the command's byte: FILECRC_MODE_* */
#define FILECRC_MODE_FILE   0    /* the CRC-32 of the file from the resume offset (as ever) */
#define FILECRC_MODE_KEY    1    /* each path's quick key (romidx_fmt.h), whole in this command */
#define FILECRC_R_MODE      1    /* an entry's byte: FILECRC_MODE_KEY when it holds a key */
#define FILECRC_R_HDR       2    /* an entry's byte: FILECRC_HDR_* (key mode) */
#define FILECRC_HDR_NONE    0
#define FILECRC_HDR_COPIER  1    /* 512 bytes, size % 1024 == 512 */
#define FILECRC_HDR_16      2    /* .nes "NES"$1A / .fds "FDS"$1A */
#define FILECRC_HDR_SFROM   3    /* the image inside an .sfrom */

/* Serves one command (the layout above) into resp, whose other bytes the caller set (a zeroed
   block).  fil is a file object it may open and closes again; buf[bufsize] its read buffer. */
void filecrc_serve(const uint8_t *cmd, uint8_t *resp, FIL *fil, uint8_t *buf, UINT bufsize);
void filecrc_forget(void);

/* THE BODY of a ROM file, the bytes the catalog hashes (the Manager's romSpan, the Ficha's CRC,
   the quick key): an .sfrom = the image inside its container (sfrom_span); an .nes that starts
   with "NES" $1A or an .fds with "FDS" $1A = from byte 16; any other file (an .sfrom, .nes or
   .fds without them too) = without its first 512 bytes when size % 1024 == 512, else whole.
   fil is open on path (at its start); *off / *len = the body, and fil is left sought to *off.
   Returns FILECRC_HDR_*, or -1 when a read or the seek failed. */
int rom_body_span(FIL *fil, const char *path, uint32_t *off, uint32_t *len);

#endif
