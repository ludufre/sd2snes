/* romidx_rd.c: the reader of the card's ROM index (romidx_rd.h). */
#include "romidx_rd.h"

#include <string.h>

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

uint32_t rix_crc32(uint32_t crc, const void *buf, uint32_t len)
{
    const uint8_t *p = buf;
    crc = ~crc;
    while (len--) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++) {
            crc = crc >> 1 ^ (0xEDB88320u & (0u - (crc & 1)));
        }
    }
    return ~crc;
}

void rix_part_name(char *out, uint16_t n)
{
    static const char pre[] = RIX_PART_PRE, ext[] = RIX_PART_EXT, leaf[] = RIX_PATH;
    if (!n) {
        memcpy(out, leaf, sizeof(leaf));
        return;
    }
    uint32_t k = sizeof(pre) - 1;
    memcpy(out, pre, k);
    out[k++] = (char)('0' + n / 100 % 10);
    out[k++] = (char)('0' + n / 10 % 10);
    out[k++] = (char)('0' + n % 10);
    memcpy(out + k, ext, sizeof(ext));
}

/* the sector at off (a multiple of RIX_SEC) of file part into r->sec */
static int load(rix_rd_t *r, uint16_t part, uint32_t off)
{
    if (r->sec_at == off && r->sec_part == part) {
        return RIX_OK;
    }
    r->sec_at = 0xFFFFFFFFu;
    if (r->read(r->ctx, part, off, r->sec, RIX_SEC) != RIX_SEC) {
        return RIX_ERR_IO;
    }
    r->sec_part = part;
    r->sec_at = off;
    return RIX_OK;
}

static int section_ok(uint32_t off, uint32_t len, uint32_t total)
{
    return off % RIX_SEC == 0 && off >= RIX_SEC && off <= total && len <= total - off;
}

/* the sector in r->sec: a header of the layout this reader knows (magic3: 'X' the master, 'P' a part) */
static int head_ok(const uint8_t *s, uint8_t magic3)
{
    if (s[0] != RIX_MAGIC0 || s[1] != RIX_MAGIC1 || s[2] != RIX_MAGIC2 || s[3] != magic3) {
        return RIX_ERR_MAGIC;
    }
    if (s[RIX_H_VER] != RIX_VER || rd16(s + RIX_H_HLEN) != RIX_SEC) {
        return RIX_ERR_VERSION;
    }
    if (rix_crc32(0, s, RIX_H_HCRC) != rd32(s + RIX_H_HCRC)) {
        return RIX_ERR_CRC;
    }
    return RIX_OK;
}

static void init(rix_rd_t *r, rix_read_fn read, void *ctx)
{
    memset(r, 0, sizeof(*r));
    r->read = read;
    r->ctx = ctx;
    r->sec_at = 0xFFFFFFFFu;
}

int rix_open(rix_rd_t *r, rix_read_fn read, void *ctx)
{
    init(r, read, ctx);
    int e = load(r, 0, 0);
    if (e) {
        return e;
    }
    const uint8_t *s = r->sec;
    e = head_ok(s, RIX_MAGIC3);
    if (e) {
        return e;
    }
    rix_info_t *h = &r->h;
    h->gen = rd32(s + RIX_H_GEN);
    h->built = rd32(s + RIX_H_BUILT);
    h->ndirs = rd32(s + RIX_H_NDIRS);
    h->nfiles = rd32(s + RIX_H_NFILES);
    h->nparts = rd32(s + RIX_H_NPARTS);
    h->pbytes = rd32(s + RIX_H_PBYTES);
    h->flags = rd16(s + RIX_H_FLAGS);
    h->ncrc = rd32(s + RIX_H_NCRC);
    h->walk_ms = rd32(s + RIX_H_WALK_MS);
    if (!h->gen || h->nparts > RIX_PARTS_MAX || h->nparts > h->nfiles || (h->nfiles && !h->nparts) ||
        (h->nfiles && !h->ndirs) || rd32(s + RIX_H_TOTAL) < RIX_SEC) {
        return RIX_ERR_FORMAT;
    }
    r->first = 1;
    r->last = (uint16_t)h->nparts;
    return RIX_OK;
}

/* part n's header into r->p (checked against the master): RIX_OK, or RIX_ERR_PART */
static int part_load(rix_rd_t *r, uint16_t n)
{
    if (r->p.num == n) {
        return RIX_OK;
    }
    r->p.num = 0;
    if (n < r->first || n > r->last) {
        return RIX_ERR_RANGE;
    }
    if (load(r, n, 0)) {
        return RIX_ERR_PART;
    }
    const uint8_t *s = r->sec;
    if (head_ok(s, RIX_MAGIC3_PART) || rd32(s + RIX_P_GEN) != r->h.gen || rd32(s + RIX_P_NUM) != n) {
        return RIX_ERR_PART;
    }
    rix_part_t p;
    p.ndirs = rd32(s + RIX_P_NDIRS);
    p.nfiles = rd32(s + RIX_P_NFILES);
    p.ncrc = rd32(s + RIX_P_NCRC);
    p.dir_off = rd32(s + RIX_P_DIR_OFF);
    p.dir_len = rd32(s + RIX_P_DIR_LEN);
    p.dtab_off = rd32(s + RIX_P_DTAB_OFF);
    p.dtab_len = rd32(s + RIX_P_DTAB_LEN);
    p.file_off = rd32(s + RIX_P_FILE_OFF);
    p.file_len = rd32(s + RIX_P_FILE_LEN);
    p.total = rd32(s + RIX_P_TOTAL);
    p.flags = rd16(s + RIX_P_FLAGS);
    p.num = n;
    if (p.ndirs > RIX_DIRS_MAX || p.dtab_len != 4 * p.ndirs || p.dir_len % RIX_SEC || p.file_len % RIX_SEC ||
        p.total > RIX_PART_BYTES_MAX || !section_ok(p.dir_off, p.dir_len, p.total) ||
        !section_ok(p.dtab_off, p.dtab_len, p.total) || !section_ok(p.file_off, p.file_len, p.total) ||
        (p.nfiles && !p.ndirs)) {
        return RIX_ERR_PART;
    }
    r->p = p;
    return RIX_OK;
}

int rix_open_part(rix_rd_t *r, rix_read_fn read, void *ctx, uint16_t part)
{
    init(r, read, ctx);
    if (!part || part > RIX_PARTS_MAX) {
        return RIX_ERR_RANGE;
    }
    int e = load(r, part, 0);
    if (e) {
        return e;
    }
    e = head_ok(r->sec, RIX_MAGIC3_PART);
    if (e) {
        return e;
    }
    r->h.gen = rd32(r->sec + RIX_P_GEN);
    r->first = r->last = part;
    e = part_load(r, part);
    if (e) {
        return e;
    }
    r->h.ndirs = r->p.ndirs;
    r->h.nfiles = r->p.nfiles;
    r->h.ncrc = r->p.ncrc;
    r->h.nparts = 1;
    r->h.pbytes = r->p.total;
    r->h.flags = r->p.flags;
    return RIX_OK;
}

/* the FILE record at o of part n (its sector loaded) into e: its length, 0 = padding, < 0 bad */
static int parse(rix_rd_t *r, uint16_t n, uint32_t o, rix_ent_t *e)
{
    uint32_t so = o % RIX_SEC;
    if (so + 2 > RIX_SEC) {
        return 0;   /* (no room for a length: the sector's padding) */
    }
    const uint8_t *q = r->sec + so;
    uint32_t len = rd16(q + RIX_E_LEN);
    if (!len) {
        return 0;
    }
    if (len < RIX_E_HDR + 2 || so + len > RIX_SEC || q[len - 1] != 0) {
        return RIX_ERR_FORMAT;
    }
    uint32_t nl = len - RIX_E_HDR - 1;
    if (nl > RIX_NAME_MAX || memchr(q + RIX_E_NAME, 0, nl)) {
        return RIX_ERR_FORMAT;
    }
    e->off = RIX_POS(n, o);
    e->part = n;
    e->flags = q[RIX_E_FLAGS];
    e->con = q[RIX_E_CON];
    e->dir = rd16(q + RIX_E_DIR);
    e->size = rd32(q + RIX_E_SIZE);
    e->mtime = rd32(q + RIX_E_MTIME);
    e->crc = rd32(q + RIX_E_CRC);
    e->name_len = (uint8_t)nl;
    e->name = (const char *)q + RIX_E_NAME;
    if (e->dir >= r->p.ndirs) {
        return RIX_ERR_FORMAT;
    }
    return (int)len;
}

int rix_next(rix_rd_t *r, uint32_t *pos, rix_ent_t *e)
{
    uint16_t n = *pos ? RIX_POS_PART(*pos) : r->first;
    uint32_t o = *pos ? RIX_POS_OFF(*pos) : 0;
    if (n < r->first) {
        return RIX_ERR_RANGE;
    }
    for (; n <= r->last; n++, o = 0) {
        int x = part_load(r, n);
        if (x) {
            return x;
        }
        uint32_t end = r->p.file_off + r->p.file_len;
        if (o < r->p.file_off) {
            o = r->p.file_off;
        }
        while (o < end) {
            x = load(r, n, o - o % RIX_SEC);
            if (x) {
                return x;
            }
            int len = parse(r, n, o, e);
            if (len < 0) {
                return len;
            }
            if (!len) {
                o += RIX_SEC - o % RIX_SEC;   /* the sector's padding */
                continue;
            }
            *pos = RIX_POS(n, o + (uint32_t)len);
            return 1;
        }
    }
    *pos = RIX_POS(r->last + 1, 0);
    return 0;
}

int rix_entry_at(rix_rd_t *r, uint32_t pos, rix_ent_t *e)
{
    uint16_t n = RIX_POS_PART(pos);
    uint32_t o = RIX_POS_OFF(pos);
    int x = part_load(r, n);
    if (x) {
        return x;
    }
    if (o < r->p.file_off || o >= r->p.file_off + r->p.file_len) {
        return RIX_ERR_RANGE;
    }
    x = load(r, n, o - o % RIX_SEC);
    if (x) {
        return x;
    }
    int len = parse(r, n, o, e);
    return len > 0 ? RIX_OK : len ? len : RIX_ERR_RANGE;
}

int rix_search(rix_rd_t *r, const rix_query_t *q, uint16_t cons, uint32_t *pos, rix_ent_t *e)
{
    for (;;) {
        int n = rix_next(r, pos, e);
        if (n <= 0) {
            return n;
        }
        if ((!cons || (e->con < 16 && (cons >> e->con & 1))) && rix_match(q, e->name, e->name_len)) {
            return 1;
        }
    }
}

int rix_dir(rix_rd_t *r, uint16_t part, uint16_t dir, char *out, uint32_t cap)
{
    int x = part_load(r, part);
    if (x) {
        return x;
    }
    if (dir >= r->p.ndirs) {
        return RIX_ERR_RANGE;
    }
    uint32_t t = r->p.dtab_off + 4u * dir;
    x = load(r, part, t - t % RIX_SEC);
    if (x) {
        return x;
    }
    uint32_t d = rd32(r->sec + t % RIX_SEC);
    if (d < r->p.dir_off || d >= r->p.dir_off + r->p.dir_len || d % RIX_SEC + 2 > RIX_SEC) {
        return RIX_ERR_FORMAT;
    }
    x = load(r, part, d - d % RIX_SEC);
    if (x) {
        return x;
    }
    const uint8_t *q = r->sec + d % RIX_SEC;
    uint32_t len = rd16(q + RIX_D_LEN);
    if (len < RIX_D_PATH + 2 || d % RIX_SEC + len > RIX_SEC || q[len - 1] != 0) {
        return RIX_ERR_FORMAT;
    }
    uint32_t pl = len - RIX_D_PATH - 1;
    if (pl > RIX_PATH_MAX) {
        return RIX_ERR_FORMAT;
    }
    if (pl + 1 > cap) {
        return RIX_ERR_SPACE;
    }
    memcpy(out, q + RIX_D_PATH, pl + 1);
    return (int)pl;
}

int rix_path(rix_rd_t *r, uint32_t pos, char *out, uint32_t cap)
{
    rix_ent_t e;
    int x = rix_entry_at(r, pos, &e);
    if (x) {
        return x;
    }
    int dl = rix_dir(r, e.part, e.dir, out, cap);
    if (dl < 0) {
        return dl;
    }
    x = rix_entry_at(r, pos, &e);   /* (rix_dir took the sector) */
    if (x) {
        return x;
    }
    uint32_t at = (uint32_t)dl;
    if (!(dl == 1 && out[0] == '/')) {
        if (at + 1 >= cap) {
            return RIX_ERR_SPACE;
        }
        out[at++] = '/';
    }
    if (at + e.name_len + 1 > cap) {
        return RIX_ERR_SPACE;
    }
    memcpy(out + at, e.name, e.name_len);
    at += e.name_len;
    out[at] = 0;
    return (int)at;
}

/* ---- the fold and the search -------------------------------------------------------------------------------- */

uint8_t rix_fold(uint8_t c)
{
    if (c >= 'A' && c <= 'Z') {
        return (uint8_t)(c + 32);
    }
    if (c < 0x80) {
        return c == '_' ? ' ' : c;
    }
    if (c >= 0xC0 && c != 0xD7 && c != 0xF7) {
        uint8_t l = c & 0x1F;   /* the same letter in 0xC0..0xDF and 0xE0..0xFF */
        if (l <= 0x05) {
            return 'a';
        }
        if (l == 0x07) {
            return 'c';
        }
        if (l >= 0x08 && l <= 0x0B) {
            return 'e';
        }
        if (l >= 0x0C && l <= 0x0F) {
            return 'i';
        }
        if (l == 0x11) {
            return 'n';
        }
        if ((l >= 0x12 && l <= 0x16) || l == 0x18) {
            return 'o';
        }
        if (l >= 0x19 && l <= 0x1C) {
            return 'u';
        }
        if (l == 0x1D || c == 0xFF) {
            return 'y';
        }
        if (c == 0xDF) {
            return 's';    /* sharp s */
        }
        return c | 0x20;   /* AE, ETH, THORN: the small one */
    }
    switch (c) {
    case 0x8A:
    case 0x9A:
        return 's';
    case 0x8E:
    case 0x9E:
        return 'z';
    case 0x9F:
        return 'y';
    default:
        return c;
    }
}

int rix_cmp(const char *a, uint32_t al, const char *b, uint32_t bl)
{
    const uint8_t *x = (const uint8_t *)a, *y = (const uint8_t *)b;
    for (uint32_t i = 0; i < al && i < bl; i++) {
        uint8_t ca = rix_fold(x[i]), cb = rix_fold(y[i]);
        if (ca != cb) {
            return ca < cb ? -1 : 1;
        }
    }
    return al < bl ? -1 : al > bl;
}

int rix_query(rix_query_t *q, const char *text)
{
    memset(q, 0, sizeof(*q));
    const uint8_t *p = (const uint8_t *)(text ? text : "");
    uint32_t n = 0;
    for (;; p++) {
        uint8_t c = *p ? rix_fold(*p) : 0;
        if (c == ' ' || !c) {
            if (n) {
                q->w[q->n][n] = 0;
                q->n++;
                n = 0;
                if (q->n == RIX_QWORDS) {
                    break;
                }
            }
            if (!c) {
                break;
            }
            continue;
        }
        if (n + 1 < RIX_QWLEN) {
            q->w[q->n][n++] = (char)c;
        }
    }
    return q->n;
}

int rix_match(const rix_query_t *q, const char *name, uint32_t len)
{
    const uint8_t *s = (const uint8_t *)name;
    for (uint32_t i = len; i > 0; i--) {
        if (s[i - 1] == '.') {
            len = i - 1;
            break;
        }
    }
    for (uint8_t k = 0; k < q->n; k++) {
        const uint8_t *w = (const uint8_t *)q->w[k];
        uint32_t wl = (uint32_t)strlen(q->w[k]);
        int found = 0;
        for (uint32_t i = 0; i + wl <= len && !found; i++) {
            uint32_t j = 0;
            while (j < wl && rix_fold(s[i + j]) == w[j]) {
                j++;
            }
            found = j == wl;
        }
        if (!found) {
            return 0;
        }
    }
    return 1;
}
