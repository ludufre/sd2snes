/* Host test of the search on the card's ROM index (the card module romidx.bin: src/modules/romidx/rixmod.c over
 * src/romidx_rd.c, src/romsrch.h), the index in a master and its parts.  The module runs on a fake firmware: the PSRAM / BSRAM is an array, the card is
 * a folder of this machine (its files opened by path under it), the module api the handful it uses.
 *
 *   romidx_cli ROOT search "QUERY" [CONSOLES]   the search as the menu runs it: the rows, then the state
 *   romidx_cli ROOT pick "QUERY" N              the search, then PICK of result N: BROWSER_DIR / BROWSER_FILE
 *   romidx_cli ROOT info                        the module opened: the header it published
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "module.h"
#include "memmap.h"
#include "romsrch.h"

extern const module_fns_t rixmod_fns;

static uint8_t mem[0x1000000];
static const char *root;
static FILE *fh;
static unsigned reads;

static uint16_t f_sram_read(void *buf, uint32_t addr, uint16_t size)
{
  memcpy(buf, mem + (addr & 0xffffff), size);
  return size;
}
static uint16_t f_sram_write(void *buf, uint32_t addr, uint16_t size)
{
  if((addr & 0xffffff) + size > sizeof(mem)) abort();
  memcpy(mem + (addr & 0xffffff), buf, size);
  return size;
}
static uint8_t f_readbyte(uint32_t addr) { return mem[addr & 0xffffff]; }
static void f_writebyte(uint8_t v, uint32_t addr) { mem[addr & 0xffffff] = v; }

static void host_path(char *out, const TCHAR *p)
{
  snprintf(out, 1024, "%s%s", root, (const char *)p);
}
static FRESULT f_f_open(FIL *fp, const TCHAR *path, BYTE mode)
{
  char hp[1024];
  (void)mode;
  if(fh) abort();                     /* one file at a time, as the module's api has it */
  host_path(hp, path);
  fh = fopen(hp, "rb");
  if(!fh) return FR_NO_FILE;
  fp->fptr = 0;
  return FR_OK;
}
static FRESULT f_f_read(FIL *fp, void *buf, UINT len, UINT *br)
{
  (void)fp;
  if(!fh) abort();
  *br = (UINT)fread(buf, 1, len, fh);
  reads++;
  return FR_OK;
}
static FRESULT f_f_lseek(FIL *fp, DWORD ofs)
{
  (void)fp;
  if(!fh) abort();
  return fseek(fh, (long)ofs, SEEK_SET) ? FR_INT_ERR : FR_OK;
}
static FRESULT f_f_close(FIL *fp)
{
  (void)fp;
  if(!fh) abort();                    /* never a close of a file that is not open */
  fclose(fh);
  fh = 0;
  return FR_OK;
}
static FRESULT f_f_stat(const TCHAR *path, FILINFO *fi)
{
  char hp[1024];
  struct stat s;
  (void)fi;
  host_path(hp, path);
  return stat(hp, &s) ? FR_NO_FILE : FR_OK;
}
static uint8_t spare_buf[3072];
static uint8_t *f_spare(uint32_t *size)
{
  *size = sizeof(spare_buf);
  return spare_buf;
}
static unsigned hurried;
static void f_hurry(void) { hurried++; }

static FIL fil;
static module_api_t api = {
  .sram_read = f_sram_read, .sram_write = f_sram_write, .sram_readbyte = f_readbyte, .sram_writebyte = f_writebyte,
  .f_open = f_f_open, .f_read = f_f_read, .f_close = f_f_close, .file = &fil, .spare = f_spare,
  .f_lseek = f_f_lseek, .f_stat = f_f_stat, .hurry = f_hurry,
};

static uint32_t rd24(uint32_t a) { return mem[a & 0xffffff] | mem[(a + 1) & 0xffffff] << 8 | mem[(a + 2) & 0xffffff] << 16; }
static uint32_t rd32(uint32_t a) { return rd24(a) | (uint32_t)mem[(a + 3) & 0xffffff] << 24; }

static const char *stname(uint8_t s)
{
  static const char *n[] = { "IDLE", "BUSY", "DONE", "NOINDEX", "BAD", "ERROR" };
  return s < 6 ? n[s] : "?";
}

static uint32_t st[2048 / 4];

static void search(const char *q, unsigned cons, uint8_t seq)
{
  unsigned passes = 0;
  uint32_t b = SRAM_RIXS_ADDR;
  memset(mem + (b & 0xffffff) + RIXS_QUERY, 0, RIXS_QUERY_LEN);
  strncpy((char *)mem + (b & 0xffffff) + RIXS_QUERY, q, RIXS_QUERY_LEN - 1);
  rixmod_fns.ctl(st, RIXS_CTL_SEARCH | (uint32_t)seq << 8 | (uint32_t)cons << 16);
  while(mem[(b + RIXS_STATE) & 0xffffff] == RIXS_ST_BUSY) {
    uint8_t pct = mem[(b + RIXS_PCT) & 0xffffff];
    rixmod_fns.idle(st);
    if(mem[(b + RIXS_PCT) & 0xffffff] < pct) { printf("FAIL progress went back\n"); exit(1); }
    if(++passes > 100000) { printf("FAIL the search never ends\n"); exit(1); }
  }
  if(mem[(b + RIXS_SEQ) & 0xffffff] != seq) { printf("FAIL seq %u\n", mem[(b + RIXS_SEQ) & 0xffffff]); exit(1); }
}

static void dump(void)
{
  uint32_t b = SRAM_RIXS_ADDR, t = SRAM_RIXS_TAB_ADDR;
  unsigned n = mem[(b + RIXS_COUNT) & 0xffffff], i, j;
  static uint8_t seen[RIXS_MAX];
  if(mem[(b + RIXS_STATE) & 0xffffff] != RIXS_ST_DONE) n = 0;   /* no table without a search done */
  else if(memcmp(mem + (t & 0xffffff), "\x01TTT", 4)) { printf("FAIL header\n"); exit(1); }
  for(i = 0; i < n; i++) {
    uint32_t row = t + 4 + RIXS_ROW_SIZE * i, rec = rd24(row + RIXS_ROW_TEXT) - RIXR_TEXT;
    if(mem[row & 0xffffff] != 0x09 || mem[(row + 4) & 0xffffff] != 0xAB) { printf("FAIL template %u\n", i); exit(1); }
    /* a row points at one of the records (in name order, the records in the order they came) */
    if(rec < SRAM_RIXS_REC_ADDR || (rec - SRAM_RIXS_REC_ADDR) % RIXS_RECSZ || (rec - SRAM_RIXS_REC_ADDR) / RIXS_RECSZ >= n ||
       rd24(row + RIXS_ROW_DESC) != rec + RIXR_DESC) {
      printf("FAIL row %u pointers\n", i);
      exit(1);
    }
    printf("row %s | %s | %s | con %u leaf %u size %u\n", (char *)mem + ((rec + RIXR_TEXT) & 0xffffff),
           (char *)mem + ((rec + RIXR_DESC) & 0xffffff), (char *)mem + ((rec + RIXR_PATH) & 0xffffff),
           mem[(rec + RIXR_CON) & 0xffffff], mem[(rec + RIXR_LEAF) & 0xffffff], rd32(rec + RIXR_SIZE));
  }
  /* every record once */
  memset(seen, 0, sizeof(seen));
  for(i = 0; i < n; i++) {
    j = (rd24(t + 4 + RIXS_ROW_SIZE * i + RIXS_ROW_TEXT) - RIXR_TEXT - SRAM_RIXS_REC_ADDR) / RIXS_RECSZ;
    if(seen[j]++) { printf("FAIL record %u in two rows\n", j); exit(1); }
  }
  if(mem[(b + RIXS_STATE) & 0xffffff] == RIXS_ST_DONE && mem[(t + 4 + RIXS_ROW_SIZE * n) & 0xffffff] != 0) {
    printf("FAIL no end of table\n");
    exit(1);
  }
  printf("state %s count %u flags %u pct %u\n", stname(mem[(b + RIXS_STATE) & 0xffffff]), mem[(b + RIXS_COUNT) & 0xffffff],
         mem[(b + RIXS_FLAGS) & 0xffffff], mem[(b + RIXS_PCT) & 0xffffff]);
}

int main(int argc, char **argv)
{
  uint32_t b = SRAM_RIXS_ADDR;
  if(argc < 3) return 2;
  root = argv[1];
  memset(mem, 0x55, sizeof(mem));
  /* the menu's template: a header with a title, and a row (MTYPE 9, a marker at +4) */
  memcpy(mem + ((b + RIXS_TPLHDR) & 0xffffff), "\x01TTT", 4);
  memset(mem + ((b + RIXS_TPLROW) & 0xffffff), 0, RIXS_ROW_SIZE);
  mem[(b + RIXS_TPLROW) & 0xffffff] = 0x09;
  mem[(b + RIXS_TPLROW + 4) & 0xffffff] = 0xAB;
  memset(mem + ((b + RIXS_DPRE) & 0xffffff), 0, RIXS_DPRE_LEN);   /* (all zeros: the folder alone) */
  if(rixmod_fns.start(st, &api, "ignored") != 0) { printf("FAIL start\n"); return 1; }
  if(mem[b & 0xffffff] != 'R' || mem[(b + 1) & 0xffffff] != 'S') { printf("FAIL magic\n"); return 1; }
  if(!strcmp(argv[2], "info")) {
    printf("state %s gen %u built %u files %u dirs %u hflags %u\n", stname(mem[(b + RIXS_STATE) & 0xffffff]),
           rd32(b + RIXS_GEN), rd32(b + RIXS_BUILT), rd32(b + RIXS_FILES), rd32(b + RIXS_DIRS),
           mem[(b + RIXS_HFLAGS) & 0xffffff]);
  } else if(!strcmp(argv[2], "search") && argc >= 4) {
    search(argv[3], argc > 4 ? (unsigned)strtoul(argv[4], 0, 0) : 0, 5);
    dump();
    printf("reads %u\n", reads);
  } else if(!strcmp(argv[2], "pick") && argc >= 5) {
    search(argv[3], 0, 6);
    rixmod_fns.ctl(st, RIXS_CTL_PICK | 7u << 8 | (uint32_t)strtoul(argv[4], 0, 0) << 16);
    if(mem[(b + RIXS_SEQ) & 0xffffff] != 7) { printf("FAIL pick seq\n"); return 1; }
    printf("pick %u dir \"%s\" file \"%s\"\n", mem[(b + RIXS_PICK) & 0xffffff],
           (char *)mem + (SRAM_BROWSER_DIR_ADDR & 0xffffff), (char *)mem + (SRAM_BROWSER_FILE_ADDR & 0xffffff));
  } else {
    return 2;
  }
  rixmod_fns.stop(st);
  if(fh) { printf("FAIL the file stays open\n"); return 1; }
  return 0;
}
