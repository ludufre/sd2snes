/* romidx_rd.h: the reader of the card's ROM index (romidx_fmt.h): the reference a cart firmware can take as it is.
 *
 * Plain C99 with <stdint.h> and <string.h> alone: no allocation, no FatFs, no ESP-IDF. Its memory is the rix_rd_t
 * (one sector of buffer, the master's numbers and the part's, ~610 bytes) and, for a search, a rix_query_t (~130
 * bytes); the files come through a callback that reads `len` bytes at offset `off` of file `part` (0 the master,
 * romindex.rix; n the part romindexNNN.rix: rix_part_name; on the cart: f_open when the part changes, f_lseek, f_read;
 * on the Link: a part in its memory). The reader asks for whole sectors when it walks the records and for 4 bytes when
 * it looks a folder up (RIX_P_DTAB_OFF), so a callback with a sector cache of its own costs no extra read; it goes
 * through the parts in order, so a callback that keeps one part open reopens each part once a walk.
 *
 * A POSITION (rix_ent_t.off, rix_next's *pos) is a part and an offset in it, RIX_POS(part, off): a u32 a menu keeps
 * between two pages. 0 = the index's first record.
 *
 *   rix_open        the master read and checked (magic, layout, its CRC-32, its numbers); a part's header is read and
 *                   checked (magic, layout, CRC-32, the master's generation, its number, sections inside the file) the
 *                   first time a record of it is asked for
 *   rix_open_part   one part alone, with no master (the writer's own look at a part it just made)
 *   rix_next        the FILE records one by one from a position (0 = the first), part after part: the position after
 *                   it comes back
 *   rix_search      the next record from a position whose name has every word of a query (rix_query: the text
 *                   folded, cut at the blanks), of the consoles of a mask
 *   rix_entry_at    one record by its position (what rix_next / rix_search gave in rix_ent_t.off)
 *   rix_dir         a folder's path by its part and number
 *   rix_path        a record's whole path ("<folder>/<name>")
 *
 * ORDER. Each part is sorted by name (RIX_HF_SORTED), the index as a whole is not: the parts follow the card's walk. A
 * list in name order across the parts is the reader's to merge (rix_cmp: the records' order; on equal names the
 * earlier part first).
 *
 * THE FOLD (rix_fold): ASCII capitals to small letters, '_' to a blank, and the letters of code page 1252 with a mark
 * to their base letter (the card's names are FatFs's bytes in that code page): "Pokémon" and "POKEMON" are the same
 * to a search. Every other byte as it is. A search looks at the name without its extension. */
#ifndef ROMIDX_RD_H
#define ROMIDX_RD_H

#include <stdint.h>

#include "romidx_fmt.h"

#define RIX_OK              0
#define RIX_ERR_IO          -1        /* the callback failed or the file is shorter than it says */
#define RIX_ERR_MAGIC       -2        /* not an index */
#define RIX_ERR_VERSION     -3        /* a layout this reader does not know */
#define RIX_ERR_CRC         -4        /* the header's CRC-32 is wrong (a torn or damaged file) */
#define RIX_ERR_FORMAT      -5        /* a section outside the file, a record that makes no sense */
#define RIX_ERR_RANGE       -6        /* a folder or a position the index does not have */
#define RIX_ERR_SPACE       -7        /* the output buffer is too small */
#define RIX_ERR_PART        -8        /* a part missing, damaged, or not this index's (another generation, number) */

#define RIX_QWORDS          4         /* words of a query at most */
#define RIX_QWLEN           32        /* bytes of a word, its NUL included (a longer word is cut) */

#define RIX_POS_SHIFT       22        /* RIX_PART_BYTES_MAX = 1 << 22 */
#define RIX_POS(part, off)  ((uint32_t)(part) << RIX_POS_SHIFT | (uint32_t)(off))
#define RIX_POS_PART(pos)   ((uint16_t)((uint32_t)(pos) >> RIX_POS_SHIFT))
#define RIX_POS_OFF(pos)    ((uint32_t)(pos) & ((1UL << RIX_POS_SHIFT) - 1))

/* Reads len bytes at off of file part (0 the master, n part n) into buf: the bytes read (len, or fewer at the file's
 * end), or < 0 (no such file, the card failed). */
typedef int (*rix_read_fn)(void *ctx, uint16_t part, uint32_t off, void *buf, uint32_t len);

typedef struct {                      /* the master's (rix_open_part: the part's own) */
    uint32_t gen, built, ndirs, nfiles, nparts, pbytes, ncrc, walk_ms;
    uint16_t flags;
} rix_info_t;

typedef struct {                      /* the part whose header the reader holds */
    uint32_t ndirs, nfiles, ncrc;
    uint32_t dir_off, dir_len, dtab_off, dtab_len, file_off, file_len, total;
    uint16_t num, flags;              /* num 0 = none */
} rix_part_t;

typedef struct {
    rix_read_fn read;
    void *ctx;
    rix_info_t h;
    rix_part_t p;
    uint16_t first, last;             /* the parts this reader walks */
    uint16_t sec_part;                /* the file and offset sec[] holds, sec_at 0xFFFFFFFF = none */
    uint32_t sec_at;
    uint8_t sec[RIX_SEC];
} rix_rd_t;

typedef struct {
    uint32_t off;                     /* the record's position (rix_entry_at takes it back) */
    uint16_t part;                    /* its part */
    uint8_t flags;                    /* RIX_EF_* */
    uint8_t con;                      /* RIX_C_* */
    uint16_t dir;                     /* its folder's number in its part */
    uint32_t size, mtime, crc;        /* crc: RIX_E_CRC, a quick key with RIX_EF_KEY (romidx_fmt.h THE QUICK KEY) */
    uint8_t name_len;
    const char *name;                 /* in the reader's sector: valid until its next call */
} rix_ent_t;

typedef struct {
    uint8_t n;                        /* words; 0 = every name matches */
    char w[RIX_QWORDS][RIX_QWLEN];    /* folded, NUL-terminated */
} rix_query_t;

/* The master the callback reads: RIX_OK, or RIX_ERR_*. */
int rix_open(rix_rd_t *r, rix_read_fn read, void *ctx);
/* Part `part` alone (the callback's file `part`), no master: its generation is taken as it is, r->h its numbers. */
int rix_open_part(rix_rd_t *r, rix_read_fn read, void *ctx, uint16_t part);

/* The FILE record at or after *pos (0 = the first one; otherwise what the last call left there) into e: 1, and *pos
 * the next record's position; 0 = no more; < 0 RIX_ERR_*. */
int rix_next(rix_rd_t *r, uint32_t *pos, rix_ent_t *e);
/* The FILE record at pos: RIX_OK or RIX_ERR_*. */
int rix_entry_at(rix_rd_t *r, uint32_t pos, rix_ent_t *e);

/* rix_next for the records whose name matches q and whose console is in cons (bit RIX_C_x; 0 = any). */
int rix_search(rix_rd_t *r, const rix_query_t *q, uint16_t cons, uint32_t *pos, rix_ent_t *e);

/* Folder dir of part `part`: its path into out (cap bytes, NUL-terminated): its length, or RIX_ERR_*. */
int rix_dir(rix_rd_t *r, uint16_t part, uint16_t dir, char *out, uint32_t cap);
/* The whole path of the FILE record at pos into out: its length, or RIX_ERR_*. */
int rix_path(rix_rd_t *r, uint32_t pos, char *out, uint32_t cap);

/* Part n's file name ("/sd2snes/romindex001.rix") into out[RIX_PART_PATH_LEN]; n 0 = the master's. */
void rix_part_name(char *out, uint16_t n);

/* The query of a text (any bytes; folded, split at blanks, RIX_QWORDS words at most): its words. */
int rix_query(rix_query_t *q, const char *text);
/* 1 = every word of q is in name (len bytes; the extension, from its last '.', left out), folded. */
int rix_match(const rix_query_t *q, const char *name, uint32_t len);
/* Two names (a, b: their bytes, al and bl long) in the index's order, folded: < 0, 0, > 0. */
int rix_cmp(const char *a, uint32_t al, const char *b, uint32_t bl);

uint8_t rix_fold(uint8_t c);
/* The CRC-32 (IEEE, as zlib's) of len bytes, going on from crc (0 to start). */
uint32_t rix_crc32(uint32_t crc, const void *buf, uint32_t len);

#endif
