/* The menu's search by name on the card's ROM index (the card module romidx.bin): see src/romsrch.h for the
   protocol and the block, src/romidx_fmt.h for the files.  The reader is romidx_rd.c as the Link ships it (the same
   text); the index's files (the master, then its parts) reach it one at a time through the firmware's file_handle.
   No globals: the state is rixmod_t below, in the scratch FRAME, and the path being composed lives in the module's
   spare.

   THE ORDER. Each part of the index is sorted by name, the parts follow the card's walk: the results are kept in the
   table in name order as they come (a match goes in at its place, the rows after it one down), so the table is the
   first RIXS_MAX names of the whole index in order.  Full, a match that is not before the last row is past every
   row, and so is the rest of its part (sorted): the search goes on with the next part. */

#include "module.h"
#include "memmap.h"
#include "romsrch.h"
#include "romidx_rd.h"

#ifndef MODULE_HOST_LINKED
/* The image links without any library: romidx_rd.c's calls of the C library land here. */
void *memcpy(void *d, const void *s, unsigned n);
void *memset(void *d, int c, unsigned n);
void *memchr(const void *s, int c, unsigned n);
unsigned strlen(const char *s);
void *memchr(const void *s, int c, unsigned n)
{
  const uint8_t *p = s;
  for(; n; n--, p++) if(*p == (uint8_t)c) return (void *)p;
  return 0;
}
void *memcpy(void *d, const void *s, unsigned n)
{
  uint8_t *o = d;
  const uint8_t *i = s;
  while(n--) *o++ = *i++;
  return d;
}
void *memset(void *d, int c, unsigned n)
{
  uint8_t *o = d;
  while(n--) *o++ = (uint8_t)c;
  return d;
}
unsigned strlen(const char *s)
{
  unsigned n = 0;
  while(s[n]) n++;
  return n;
}
#endif

#define RIXS_SEC_PASS  8                /* sectors read in one pass of the menu loop */
#define NO_FILE        0xffff

_Static_assert(RIXS_BLK_USED <= RIXS_BYTES && RIXS_DPRE_LEN < RIXR_DESC_LEN, "the ROM search's block");

typedef struct {
  const module_api_t *api;
  rix_rd_t r;
  rix_query_t q;
  uint32_t pos;                         /* the search's next record */
  uint16_t cons;                        /* its consoles, 0 = any */
  uint16_t fpart;                       /* the index's file open on the api's FIL (0 the master), NO_FILE = none */
  uint16_t last_part, last_dir;         /* the folder whose path is in the spare's dir buffer */
  uint8_t  nofile;                      /* the last open failed because the file is not there */
  uint8_t  opened;                      /* rix_open went through */
  uint8_t  state;
  uint8_t  seq;
  uint8_t  count;
  uint8_t  flags;
  uint8_t  pct;
  uint8_t  dir_ok;                      /* last_part / last_dir are valid */
  uint8_t  dir_len;
} rixmod_t;

int  rixmod_start(void *st, const module_api_t *api, const char *path);
void rixmod_ctl(void *st, uint32_t param);
void rixmod_idle(void *st);
void rixmod_stop(void *st);

/* the spare: the folder's path (256 B), then a record being composed (RIXS_RECSZ) */
#define SP_DIR   0
#define SP_REC   256
#define SP_NEED  (256 + RIXS_RECSZ)

static void file_close(rixmod_t *m)
{
  if(m->fpart != NO_FILE) m->api->f_close(m->api->file);
  m->fpart = NO_FILE;
}

/* rix_read_fn: file `part` of the index (opened when another one was) */
static int rix_cb(void *ctx, uint16_t part, uint32_t off, void *buf, uint32_t len)
{
  rixmod_t *m = ctx;
  const module_api_t *api = m->api;
  UINT br = 0;
  if(m->fpart != part) {
    char path[RIX_PART_PATH_LEN];
    FRESULT fr;
    file_close(m);
    rix_part_name(path, part);
    fr = api->f_open(api->file, (const TCHAR *)path, FA_READ);
    m->nofile = fr == FR_NO_FILE || fr == FR_NO_PATH;
    if(fr != FR_OK) return -1;
    m->fpart = part;
  }
  if(api->f_lseek(api->file, off) != FR_OK || api->f_read(api->file, buf, len, &br) != FR_OK) return -1;
  return (int)br;
}

static uint8_t *spare(rixmod_t *m)
{
  uint32_t size = 0;
  uint8_t *p = m->api->spare(&size);
  return size >= SP_NEED ? p : 0;
}

/* 100 * a / b without a divide instruction's helper (the image has no libgcc); a <= b */
static uint8_t pct_of(uint32_t a, uint32_t b)
{
  uint8_t p = 0;
  uint32_t step;
  if(!b) return 100;
  while(b > 0x00ffffffUL) { a >>= 8; b >>= 8; }   /* 100 * a stays inside 32 bits */
  step = 100 * a;
  while(p < 100 && step >= b) { step -= b; p++; }
  return p;
}

static void put_u32(uint8_t *d, uint32_t v)
{
  d[0] = v; d[1] = v >> 8; d[2] = v >> 16; d[3] = v >> 24;
}

static uint32_t get_u24(const uint8_t *p)
{
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16;
}

/* the state bytes (+2..+7), seq last */
static void publish(rixmod_t *m)
{
  uint8_t b[6];
  b[0] = m->state;
  b[1] = m->seq;
  b[2] = m->count;
  b[3] = m->flags;
  b[4] = m->pct;
  m->api->sram_write(b + 2, SRAM_RIXS_ADDR + RIXS_COUNT, 3);
  m->api->sram_writebyte(b[0], SRAM_RIXS_ADDR + RIXS_STATE);
  m->api->sram_writebyte(b[1], SRAM_RIXS_ADDR + RIXS_SEQ);
}

/* the master's numbers (+8..+25): zeros without an index */
static void publish_head(rixmod_t *m)
{
  uint8_t b[18];
  unsigned i;
  for(i = 0; i < sizeof(b); i++) b[i] = 0;
  if(m->opened) {
    put_u32(b + 0, m->r.h.gen);
    put_u32(b + 4, m->r.h.built);
    put_u32(b + 8, m->r.h.nfiles);
    put_u32(b + 12, m->r.h.ndirs);
    b[16] = m->r.h.flags;
    b[17] = m->r.h.flags >> 8;
  }
  m->api->sram_write(b, SRAM_RIXS_ADDR + RIXS_GEN, sizeof(b));
}

static void reopen(rixmod_t *m)
{
  int x;
  m->opened = 0;
  m->dir_ok = 0;
  file_close(m);
  m->nofile = 0;
  x = rix_open(&m->r, rix_cb, m);
  if(x == RIX_OK) {
    m->opened = 1;
    m->state = RIXS_ST_IDLE;
  } else if(x == RIX_ERR_IO) {
    m->state = m->nofile ? RIXS_ST_NOINDEX : RIXS_ST_ERROR;
  } else {
    m->state = RIXS_ST_BAD;
  }
  publish_head(m);
}

/* the table's end (a 0 after the rows) */
static void table_end(rixmod_t *m)
{
  m->api->sram_writebyte(0, SRAM_RIXS_TAB_ADDR + 4 + (uint32_t)RIXS_ROW_SIZE * m->count);
}

static void finish(rixmod_t *m, uint8_t state)
{
  if(state != RIXS_ST_DONE) m->count = 0;   /* (a search that broke has no table) */
  table_end(m);
  m->state = state;
  if(state == RIXS_ST_DONE) m->pct = 100;
  publish(m);
}

/* a byte the row may show: below $20 a '?' */
static uint8_t shown(uint8_t c)
{
  return c < 0x20 ? '?' : c;
}

/* row i's record (its address: the row's text pointer, less RIXR_TEXT) */
static uint32_t row_rec(rixmod_t *m, unsigned i)
{
  uint8_t p[3];
  m->api->sram_read(p, SRAM_RIXS_TAB_ADDR + 4 + (uint32_t)RIXS_ROW_SIZE * i + RIXS_ROW_TEXT, 3);
  return get_u24(p) - RIXR_TEXT;
}

/* a name (len bytes) against the record rec's name, in the index's order (rix_fold, a shorter name first) */
static int name_cmp(rixmod_t *m, const char *name, unsigned len, uint32_t rec)
{
  uint8_t leaf, buf[32];
  unsigned i = 0, k, n;
  m->api->sram_read(&leaf, rec + RIXR_LEAF, 1);
  for(;;) {
    n = RIXS_RECSZ - (RIXR_PATH + leaf + i);   /* (inside the record: its path ends with a NUL before that) */
    if(n > sizeof(buf)) n = sizeof(buf);
    if(!n) return 1;
    m->api->sram_read(buf, rec + RIXR_PATH + leaf + i, (uint16_t)n);
    for(k = 0; k < n; k++, i++) {
      uint8_t a, b = buf[k];
      if(i == len) return b ? -1 : 0;
      if(!b) return 1;
      a = rix_fold((uint8_t)name[i]);
      b = rix_fold(b);
      if(a != b) return a < b ? -1 : 1;
    }
  }
}

/* the place of a name among the rows: the first row whose name comes after it (equal names keep their order) */
static unsigned row_place(rixmod_t *m, const char *name, unsigned len)
{
  unsigned lo = 0, hi = m->count;
  while(lo < hi) {
    unsigned mid = (lo + hi) / 2;
    if(name_cmp(m, name, len, row_rec(m, mid)) < 0) hi = mid;
    else lo = mid + 1;
  }
  return lo;
}

/* rows pos .. end - 1 one row down (to pos + 1 .. end), the last first */
static void rows_down(rixmod_t *m, unsigned pos, unsigned end)
{
  uint8_t buf[RIXS_ROW_SIZE * 4];
  uint32_t from = SRAM_RIXS_TAB_ADDR + 4 + (uint32_t)RIXS_ROW_SIZE * pos;
  uint32_t to = SRAM_RIXS_TAB_ADDR + 4 + (uint32_t)RIXS_ROW_SIZE * end;
  while(to > from) {
    uint32_t n = to - from > sizeof(buf) ? sizeof(buf) : to - from;
    to -= n;
    m->api->sram_read(buf, to, (uint16_t)n);
    m->api->sram_write(buf, to + RIXS_ROW_SIZE, (uint16_t)n);
  }
}

/* A result: the record from e (the name copied first: the folder's lookup takes the reader's sector) into the record
   slot ra, then its row from the menu's template at row `at`.  0 = no room in the spare or a folder the file does not
   have. */
static int add_result(rixmod_t *m, const rix_ent_t *e, uint32_t ra, unsigned at)
{
  const module_api_t *api = m->api;
  uint8_t *sp = spare(m), *rec, *dir, *name, row[RIXS_ROW_SIZE];
  uint32_t p;
  unsigned i, n, dl, nl = e->name_len;
  if(!sp) return 0;
  dir = sp + SP_DIR;
  rec = sp + SP_REC;
  for(i = 0; i < RIXS_RECSZ; i++) rec[i] = 0;
  /* the name, at its place in the path (the folder goes in front of it below) */
  for(i = 0; i < nl && i < RIXR_PATH_LEN - 1; i++) rec[RIXR_PATH + 1 + i] = e->name[i];
  rec[RIXR_CON] = e->con;
  rec[RIXR_EFLAGS] = e->flags;
  put_u32(rec + RIXR_SIZE, e->size);
  put_u32(rec + RIXR_CRC, e->crc);
  if(!m->dir_ok || m->last_part != e->part || m->last_dir != e->dir) {
    int x = rix_dir(&m->r, e->part, e->dir, (char *)dir, 256);
    if(x < 0) return 0;
    m->dir_len = (uint8_t)x;
    m->last_part = e->part;
    m->last_dir = e->dir;
    m->dir_ok = 1;
  }
  dl = m->dir_len;
  if(dl == 1 && dir[0] == '/') dl = 0;                     /* the root: "/<name>" */
  if(dl + 1 + nl > RIXR_PATH_LEN - 1) return 0;            /* the writers leave such a file out */
  /* move the name behind the folder */
  for(i = nl; i-- > 0; ) rec[RIXR_PATH + dl + 1 + i] = rec[RIXR_PATH + 1 + i];
  for(i = 0; i < dl; i++) rec[RIXR_PATH + i] = dir[i];
  rec[RIXR_PATH + dl] = '/';
  rec[RIXR_PATH + dl + 1 + nl] = 0;
  rec[RIXR_LEAF] = (uint8_t)(dl + 1);
  /* the row: the name (its copy: e->name went with the reader's sector), cut with the ellipsis */
  name = rec + RIXR_PATH + dl + 1;
  n = nl;
  if(n > RIXS_W) {
    for(i = 0; i < RIXS_W - 2; i++) rec[RIXR_TEXT + i] = shown(name[i]);
    rec[RIXR_TEXT + i++] = 0x7f;
    rec[RIXR_TEXT + i++] = 0x80;
  } else {
    for(i = 0; i < n; i++) rec[RIXR_TEXT + i] = shown(name[i]);
  }
  rec[RIXR_TEXT + i] = 0;
  /* the description: the menu's start (RIXS_DPRE: "Folder: " in its language), then the folder ("/" for the
     root); bytes 0 and 1 end a string for the menu, so the start stops at the first of them */
  api->sram_read(rec + RIXR_DESC, SRAM_RIXS_ADDR + RIXS_DPRE, RIXS_DPRE_LEN);
  for(n = 0; n < RIXS_DPRE_LEN - 1 && rec[RIXR_DESC + n] > 1; n++);
  if(!dl) {
    rec[RIXR_DESC + n++] = '/';
  } else {
    for(i = 0; i < dl && n < RIXR_DESC_LEN - 1; i++) rec[RIXR_DESC + n++] = shown(dir[i]);
  }
  rec[RIXR_DESC + n] = 0;
  api->sram_write(rec, ra, RIXS_RECSZ);
  api->sram_read(row, SRAM_RIXS_ADDR + RIXS_TPLROW, RIXS_ROW_SIZE);
  p = ra + RIXR_TEXT;
  row[RIXS_ROW_TEXT] = p; row[RIXS_ROW_TEXT + 1] = p >> 8; row[RIXS_ROW_TEXT + 2] = p >> 16;
  p = ra + RIXR_DESC;
  row[RIXS_ROW_DESC] = p; row[RIXS_ROW_DESC + 1] = p >> 8; row[RIXS_ROW_DESC + 2] = p >> 16;
  rows_down(m, at, m->count < RIXS_MAX ? m->count : RIXS_MAX - 1);
  api->sram_write(row, SRAM_RIXS_TAB_ADDR + 4 + (uint32_t)RIXS_ROW_SIZE * at, RIXS_ROW_SIZE);
  if(m->count < RIXS_MAX) m->count++;
  return 1;
}

/* a match: into the table at its place (full: in place of the last row, or past them all: the rest of its part) */
static void take(rixmod_t *m, const rix_ent_t *e)
{
  unsigned at;
  uint32_t ra;
  if(m->count == RIXS_MAX) {
    m->flags |= RIXS_F_MORE;
    if(name_cmp(m, e->name, e->name_len, row_rec(m, RIXS_MAX - 1)) >= 0) {
      m->pos = RIX_POS(e->part + 1, 0);   /* (the part is sorted: nothing after it comes before the last row) */
      return;
    }
    at = row_place(m, e->name, e->name_len);
    ra = row_rec(m, RIXS_MAX - 1);        /* its record's slot is the new one's */
  } else {
    at = row_place(m, e->name, e->name_len);
    ra = SRAM_RIXS_REC_ADDR + (uint32_t)RIXS_RECSZ * m->count;
  }
  add_result(m, e, ra, at);
}

static void search_start(rixmod_t *m, uint16_t cons)
{
  uint8_t q[RIXS_QUERY_LEN], hdr[4];
  reopen(m);                            /* the index may be another one since (a walk in between) */
  m->count = 0;
  m->flags = 0;
  m->pct = 0;
  if(!m->opened) {
    publish(m);
    return;
  }
  m->api->sram_read(q, SRAM_RIXS_ADDR + RIXS_QUERY, RIXS_QUERY_LEN);
  q[RIXS_QUERY_LEN - 1] = 0;
  rix_query(&m->q, (const char *)q);
  m->api->sram_read(hdr, SRAM_RIXS_ADDR + RIXS_TPLHDR, 4);
  m->api->sram_write(hdr, SRAM_RIXS_TAB_ADDR, 4);
  m->cons = cons;
  m->pos = 0;
  table_end(m);
  m->state = RIXS_ST_BUSY;
  publish(m);
}

/* PICK: row i's file is still on the card -> its folder and name to BROWSER_DIR / BROWSER_FILE */
static uint8_t pick(rixmod_t *m, uint8_t i)
{
  const module_api_t *api = m->api;
  uint8_t *sp = spare(m), *rec;
  FILINFO fi;
  unsigned leaf;
  if(!sp || i >= m->count) return RIXS_PK_BAD;
  rec = sp + SP_REC;
  api->sram_read(rec, row_rec(m, i), RIXS_RECSZ);
  rec[RIXS_RECSZ - 1] = 0;
  leaf = rec[RIXR_LEAF];
  if(!leaf || leaf >= RIXR_PATH_LEN || rec[RIXR_PATH + leaf - 1] != '/') return RIXS_PK_BAD;
  fi.lfname = 0;
  fi.lfsize = 0;
  if(api->f_stat((const TCHAR *)(rec + RIXR_PATH), &fi) != FR_OK) return RIXS_PK_GONE;
  api->sram_write(rec + RIXR_PATH + leaf, SRAM_BROWSER_FILE_ADDR, RIXR_PATH_LEN - leaf);
  if(leaf == 1) {
    rec[RIXR_PATH + 1] = 0;             /* the root: "/" */
  } else {
    rec[RIXR_PATH + leaf - 1] = 0;
  }
  api->sram_write(rec + RIXR_PATH, SRAM_BROWSER_DIR_ADDR, leaf == 1 ? 2 : leaf);
  return RIXS_PK_OK;
}

int rixmod_start(void *st, const module_api_t *api, const char *path)
{
  rixmod_t *m = st;
  uint8_t *b = (uint8_t *)m;
  unsigned i;
  (void)path;
  for(i = 0; i < sizeof(*m); i++) b[i] = 0;
  m->api = api;
  m->fpart = NO_FILE;
  api->sram_writebyte(RIXS_MAGIC0, SRAM_RIXS_ADDR + RIXS_MAGIC);
  api->sram_writebyte(RIXS_MAGIC1, SRAM_RIXS_ADDR + RIXS_MAGIC + 1);
  api->sram_writebyte(0, SRAM_RIXS_ADDR + RIXS_PICK);
  reopen(m);
  publish(m);
  return 0;
}

void rixmod_ctl(void *st, uint32_t param)
{
  rixmod_t *m = st;
  uint8_t op = param, seq = param >> 8;
  switch(op) {
    case RIXS_CTL_SEARCH:
      m->seq = seq;
      search_start(m, param >> 16);
      return;
    case RIXS_CTL_STOP:
      if(m->state == RIXS_ST_BUSY) {
        m->flags |= RIXS_F_STOPPED;
        m->seq = seq;
        finish(m, RIXS_ST_DONE);
        return;
      }
      break;
    case RIXS_CTL_PICK:
      m->api->sram_writebyte(pick(m, param >> 16), SRAM_RIXS_ADDR + RIXS_PICK);
      break;
    case RIXS_CTL_INFO:
      reopen(m);
      break;
    default:
      break;
  }
  m->seq = seq;
  publish(m);
}

void rixmod_idle(void *st)
{
  rixmod_t *m = st;
  rix_ent_t e;
  unsigned n = 0;
  int x;
  if(m->state != RIXS_ST_BUSY) return;
  while(n < RIXS_SEC_PASS) {
    uint32_t at = m->r.sec_at;
    uint16_t ap = m->r.sec_part;
    x = rix_next(&m->r, &m->pos, &e);
    if(m->r.sec_at != at || m->r.sec_part != ap) n++;
    if(x < 0) {
      finish(m, x == RIX_ERR_PART ? RIXS_ST_BAD : RIXS_ST_ERROR);
      return;
    }
    if(!x) {
      finish(m, RIXS_ST_DONE);
      return;
    }
    if(m->cons && !(m->cons & (1u << e.con))) continue;
    if(!rix_match(&m->q, e.name, e.name_len)) continue;
    take(m, &e);
    n += 2;                             /* the folder's lookup, the FILE sector read again */
  }
  {
    uint16_t part = RIX_POS_PART(m->pos);
    uint32_t nparts = m->r.h.nparts ? m->r.h.nparts : 1;
    uint32_t off = RIX_POS_OFF(m->pos), len = m->r.p.file_off + m->r.p.file_len;
    /* progress: the parts done, and how far into this one (each part the same share) */
    uint8_t in = pct_of(off < len ? off : len, len ? len : 1);
    uint32_t whole = part > 1 ? (uint32_t)(part - 1) * 100 + in : in;
    m->pct = pct_of(whole, nparts * 100);
  }
  if(m->pct > 99) m->pct = 99;
  publish(m);
  m->api->hurry();
}

void rixmod_stop(void *st)
{
  rixmod_t *m = st;
  if(m->state == RIXS_ST_BUSY) {
    m->flags |= RIXS_F_STOPPED;
    finish(m, RIXS_ST_DONE);
  }
  file_close(m);
}

MODULE_DEFINE(rixmod, rixmod_t)
