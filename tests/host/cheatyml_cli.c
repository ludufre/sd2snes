/* Conformance test for the cheat list's .yml load and save (run_cheatyml.sh).
 *
 * The cheat.c functions come from the REAL source (extracted by the runner), linked with
 * the REAL yaml.c, yamlw.c, cheatcode.c and strutil.c.  Modelled here: the PSRAM (a flat
 * 16 MB array), the FatFs surface (files under build/cheatyml/sd, '\n' -> CRLF out and
 * '\r' dropped in, as _USE_STRFUNC == 2 does on the card) with two injectable failures --
 * a write error (FR_DISK_ERR, fp->err set, as FatFs' ABORT does) and a full card (FR_OK
 * with a short count, as f_write does when no cluster is left) -- and the few firmware
 * helpers around it (path_asset, fontname_cp).
 */
#include <stdarg.h>
#include <sys/stat.h>
#include <unistd.h>

#include "config.h"
#include "ff.h"
#include "fileops.h"
#include "memory.h"
#include "cheat.h"
#include "cheatcode.h"
#include "yaml.h"
#include "yamlw.h"
#include "util.h"

/* ---- PSRAM ----------------------------------------------------------------- */
#define PSRAM_SIZE 0x1000000u
static uint8_t *psram;

void sram_writebyte(uint8_t val, uint32_t addr) { psram[addr & 0xffffff] = val; }
uint8_t sram_readbyte(uint32_t addr) { return psram[addr & 0xffffff]; }
void sram_writeshort(uint16_t val, uint32_t addr) { sram_writebyte(val & 0xff, addr); sram_writebyte(val >> 8, addr + 1); }
uint16_t sram_readshort(uint32_t addr) { return sram_readbyte(addr) | (sram_readbyte(addr + 1) << 8); }
uint16_t sram_writeblock(void *buf, uint32_t addr, uint16_t size) {
  if(addr + size > PSRAM_SIZE) abort();
  memcpy(psram + addr, buf, size);
  return size;
}
uint16_t sram_readblock(void *buf, uint32_t addr, uint16_t size) {
  if(addr + size > PSRAM_SIZE) abort();
  memcpy(buf, psram + addr, size);
  return size;
}
void sram_memset(uint32_t base_addr, uint32_t len, uint8_t val) { memset(psram + base_addr, val, len); }
static uint16_t sram_readstrn(void *buf, uint32_t addr, uint16_t size) {
  char *b = buf;
  uint16_t i;
  for(i = 0; i < size; i++) { b[i] = (char)sram_readbyte(addr + i); if(!b[i]) break; }
  return i;
}

/* ---- firmware helpers around cheat.c ---------------------------------------- */
uint8_t cheat_rom_psram_mode(void) { return 0; }
int fontname_cp(uint8_t *dst, int cap, const char *src) {
  int n = 0;
  while(src[n] && n < cap - 1) { dst[n] = (uint8_t)src[n]; n++; }
  dst[n] = 0;
  return n;
}
void host_fpga_select(void) { }
void host_fpga_deselect(void) { }
void host_fpga_tx(uint8_t b) { (void)b; }
uint8_t host_fpga_rx(void) { return 0; }

/* the bucket layout is run_bucket.sh's business: a flat <root><stem><ext> here */
int path_asset(char *buf, int buflen, const char *root, const char *src, const char *ext) {
  const char *leaf = path_leaf(src);
  const char *dot = strrchr(leaf, '.');
  int stem = dot ? (int)(dot - leaf) : (int)strlen(leaf);
  int n = snprintf(buf, buflen, "%s%.*s%s", root, stem, leaf, ext);
  if(n < 0 || n >= buflen) { buf[0] = 0; return -1; }
  return n;
}

/* ---- FatFs model ------------------------------------------------------------ */
#define SD_BASE "build/cheatyml/sd"
BYTE    file_buf[512];
FIL     file_handle;
FRESULT file_res;
uint8_t file_lfn[258];
uint8_t file_path[256];
enum filestates file_status;

static unsigned n_unlink, n_open_write;
static long write_budget = -1;   /* bytes the card still takes; -1 = unlimited (full card model) */
static int  write_error;         /* every f_write fails with FR_DISK_ERR (and fp->err) */

static const char *host_path(const char *p) {
  static char bufs[4][512];
  static int slot;
  char *b = bufs[slot];
  slot = (slot + 1) & 3;
  snprintf(b, sizeof bufs[0], "%s%s%s", SD_BASE, (p[0] == '/') ? "" : "/", p);
  return b;
}
static void host_mkdir_for(const char *mapped) {
  char tmp[512];
  snprintf(tmp, sizeof tmp, "%s", mapped);
  for(char *s = tmp + 1; *s; s++) {
    if(*s != '/') continue;
    *s = 0; mkdir(tmp, 0777); *s = '/';
  }
}
FRESULT path_asset_mkdir(char *path) { host_mkdir_for(host_path(path)); return FR_OK; }
FRESULT f_chmod(const TCHAR *path, BYTE value, BYTE mask) { (void)path; (void)value; (void)mask; return FR_OK; }
FRESULT f_unlink(const TCHAR *path) { n_unlink++; remove(host_path(path)); return FR_OK; }
FRESULT f_truncate(FIL *fp) {
  if(!fp->fp || ftruncate(fileno(fp->fp), (off_t)fp->fptr)) return FR_DISK_ERR;
  fp->fsize = fp->fptr;
  return FR_OK;
}
FRESULT f_open(FIL *fp, const TCHAR *path, BYTE mode) {
  const char *hp = host_path(path);
  int w = (mode & (FA_WRITE | FA_CREATE_ALWAYS | FA_OPEN_ALWAYS)) != 0;
  memset(fp, 0, sizeof(*fp));
  if(w) { n_open_write++; host_mkdir_for(hp); }
  fp->fp = fopen(hp, w ? ((mode & FA_CREATE_ALWAYS) ? "wb" : "r+b") : "rb");
  if(!fp->fp && w) fp->fp = fopen(hp, "w+b");
  if(!fp->fp) return FR_NO_FILE;
  fseek(fp->fp, 0, SEEK_END);
  fp->fsize = (DWORD)ftell(fp->fp);
  fseek(fp->fp, 0, SEEK_SET);
  return FR_OK;
}
FRESULT f_close(FIL *fp) { if(fp->fp) { fclose(fp->fp); fp->fp = NULL; } return FR_OK; }
FRESULT f_read(FIL *fp, void *buff, UINT btr, UINT *br) {
  if(!fp->fp) { *br = 0; return FR_INT_ERR; }
  *br = (UINT)fread(buff, 1, btr, fp->fp);
  fp->fptr += *br;
  return FR_OK;
}
FRESULT f_write(FIL *fp, const void *buff, UINT btw, UINT *bw) {
  if(!fp->fp) { *bw = 0; return FR_INT_ERR; }
  if(write_error) { *bw = 0; fp->err = FR_DISK_ERR; return FR_DISK_ERR; }
  UINT n = btw;
  if(write_budget >= 0 && (long)n > write_budget) n = (UINT)write_budget;
  if(write_budget >= 0) write_budget -= n;
  *bw = (UINT)fwrite(buff, 1, n, fp->fp);
  fp->fptr += *bw;
  if(fp->fptr > fp->fsize) fp->fsize = fp->fptr;
  return FR_OK;                  /* a full card is FR_OK with a short count */
}
FRESULT f_lseek(FIL *fp, DWORD ofs) {
  if(!fp->fp || fseek(fp->fp, (long)ofs, SEEK_SET)) return FR_DISK_ERR;
  fp->fptr = ofs;
  return FR_OK;
}
FRESULT f_stat(const TCHAR *path, FILINFO *fno) { (void)path; (void)fno; return FR_NO_FILE; }
void file_open(const uint8_t *filename, BYTE flags) {
  file_res = f_open(&file_handle, (const TCHAR *)filename, flags);
  file_status = file_res ? FILE_ERR : FILE_OK;
}
void file_close(void) { file_res = f_close(&file_handle); }

/* the firmware's f_puts: buffered, one f_write at the end, EOF unless all of it went */
int f_puts(const TCHAR *str, FIL *fp) {
  char buf[1024];
  int n = 0;
  UINT bw;
  while(*str && n < (int)sizeof(buf) - 2) {
    if(*str == '\n') buf[n++] = '\r';
    buf[n++] = *str++;
  }
  if(f_write(fp, buf, (UINT)n, &bw) != FR_OK || bw != (UINT)n) return EOF;
  return n;
}
int f_putc(TCHAR c, FIL *fp) { char s[2] = { c, 0 }; return f_puts(s, fp); }
int f_printf(FIL *fp, const TCHAR *fmt, ...) {
  char buf[192];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  return f_puts(buf, fp);
}
TCHAR *f_gets(TCHAR *buff, int len, FIL *fp) {
  int n = 0;
  TCHAR *p = buff;
  BYTE s[1];
  UINT rc;
  while(n < len - 1) {
    f_read(fp, s, 1, &rc);
    if(rc != 1) break;
    if(s[0] == '\r') continue;
    *p++ = (TCHAR)s[0];
    n++;
    if(s[0] == '\n' || s[0] == 0) break;
  }
  *p = 0;
  return n ? buff : 0;
}

/* ---- the code under test ----------------------------------------------------- */
#include "cheatyml_under_test.c"

/* ---- harness ------------------------------------------------------------------ */
#define ROM "/games/Probe Game (USA).sfc"
#define YML "/sd2snes/cheats/Probe Game (USA).yml"

static int fails;
#define CHECK(cond, ...) do { if(!(cond)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
                              printf(__VA_ARGS__); printf("\n"); } } while(0)

static void put_file(const char *text) {
  const char *hp = host_path(YML);
  host_mkdir_for(hp);
  FILE *f = fopen(hp, "wb");
  for(const char *t = text; *t; t++) { if(*t == '\n') fputc('\r', f); fputc(*t, f); }
  fclose(f);
}
static long file_len(void) {
  struct stat st;
  return stat(host_path(YML), &st) ? -1 : (long)st.st_size;
}
static void load(void) {
  memset(psram + SRAM_CHEAT_ADDR, 0x55, 0x10000);   /* records are not zeroed on the card either */
  cheat_yaml_load((uint8_t *)ROM);
}
static int count(void) { return sram_readshort(SRAM_NUM_CHEATS); }
static cheat_record_t rec(int i) { cheat_record_t c; cheat_save_from_menu(i, &c); return c; }

static void case_missing_keys(void) {
  put_file("---\n"
           "- Name: \"first, no Enabled\"\n"
           "  Code:\n"
           "  - \"7E0DBF09\"\n"
           "- Name: \"on\"\n"
           "  Enabled: true\n"
           "  Code:\n"
           "  - \"7E0DBF0A\"\n"
           "- Name: \"no Enabled after an enabled one\"\n"
           "  Code:\n"
           "  - \"7E0DBF0B\"\n"
           "- Name: \"Enabled is a number\"\n"
           "  Enabled: 1\n"
           "  Code: 7E0DBF0C\n"
           "- Name: \"on again\"\n"
           "  Enabled: yes\n"
           "  Code: 7E0DBF0D\n"
           "- Name: \"no Code key\"\n"
           "  Enabled: true\n"
           "- Name: \"empty Code at the end\"\n"
           "  Enabled: true\n"
           "  Code:\n");
  load();
  CHECK(count() == 7, "7 cheats expected, got %d", count());
  static const uint8_t want_on[7] = { 0, 1, 0, 0, 1, 1, 1 };
  static const uint8_t want_n[7]  = { 1, 1, 1, 1, 1, 0, 0 };
  for(int i = 0; i < 7 && i < count(); i++) {
    cheat_record_t c = rec(i);
    CHECK(!!(c.flags & CHEAT_FLAG_ENABLE) == want_on[i], "item %d '%s': enabled=%d, want %d",
          i, c.description, !!(c.flags & CHEAT_FLAG_ENABLE), want_on[i]);
    CHECK(c.numpatches == want_n[i], "item %d '%s': %d code(s), want %d", i, c.description,
          c.numpatches, want_n[i]);
    CHECK(sram_readbyte(SRAM_CHEAT_FLAGS_ADDR + i) == c.flags, "item %d: flag mirror differs", i);
  }
  cheat_record_t c = rec(3);
  CHECK(c.numpatches == 1 && c.patches[0].code == cheat_str2bin("7E0DBF0C"),
        "scalar Code: %08x", (unsigned)c.patches[0].code);
  /* the save writes them back, and a reload gives the same */
  cheat_toggle_flag(0); cheat_toggle_flag(0);      /* a change, back to where it was */
  CHECK(cheat_yaml_save((uint8_t *)ROM) == 0, "save failed");
  load();
  CHECK(count() == 7, "after the round trip: %d cheats", count());
  for(int i = 0; i < 7 && i < count(); i++) {
    cheat_record_t r = rec(i);
    CHECK(!!(r.flags & CHEAT_FLAG_ENABLE) == want_on[i] && r.numpatches == want_n[i],
          "round trip item %d: enabled=%d codes=%d", i, !!(r.flags & CHEAT_FLAG_ENABLE), r.numpatches);
  }
}

/* a Name with literal '&' in it is written back as &amp; (5 characters each): the line the
   save writes has to stay inside what the parser reads in one piece */
static void case_long_name(void) {
  char name[260], file[600];
  for(int amps = 0; amps <= 12; amps += 4) {
    int len = 244 - amps;                  /* fits the file's own line exactly */
    for(int i = 0; i < len; i++) name[i] = (i % 20 == 5 && amps && i / 20 < amps) ? '&' : 'a' + i % 26;
    name[len] = 0;
    int real_amps = 0;
    for(int i = 0; i < len; i++) real_amps += name[i] == '&';
    snprintf(file, sizeof file, "---\n- Name: \"%s\"\n  Enabled: true\n  Code:\n  - \"7E0DBF09\"\n"
             "- Name: \"next\"\n  Enabled: false\n  Code:\n  - \"7E0DBF0A\"\n", name);
    put_file(file);
    load();
    cheat_record_t c = rec(0);
    int w = 0;
    for(char *d = c.description; *d; d++) w += *d == '"' ? 6 : *d == '&' ? 5 : 1;
    CHECK(w <= 244, "%d '&': the name the save writes takes %d characters, more than 244", real_amps, w);
    char kept[256];
    snprintf(kept, sizeof kept, "%s", c.description);
    cheat_toggle_flag(1); cheat_toggle_flag(1);
    CHECK(cheat_yaml_save((uint8_t *)ROM) == 0, "save failed");
    load();
    CHECK(count() == 2, "%d '&': %d cheats after the round trip, want 2", real_amps, count());
    c = rec(0);
    CHECK(!strcmp(c.description, kept), "%d '&': the name changed on the round trip", real_amps);
    CHECK((c.flags & CHEAT_FLAG_ENABLE) && c.numpatches == 1, "%d '&': item 0 lost Enabled/Code", real_amps);
    cheat_record_t n = rec(1);
    CHECK(!strcmp(n.description, "next") && !(n.flags & CHEAT_FLAG_ENABLE), "%d '&': item 1 broke", real_amps);
  }
}

static const char *BASE =
  "---\n- Name: \"one\"\n  Enabled: true\n  Code:\n  - \"7E0DBF09\"\n"
  "- Name: \"two\"\n  Enabled: false\n  Code:\n  - \"7E0DBF0A\"\n  - \"7E0DC009\"\n";

static void case_write_failure(void) {
  /* full card: the header goes, the rest is short */
  put_file(BASE);
  load();
  cheat_toggle_flag(1);
  write_budget = 40;
  CHECK(cheat_yaml_save_current() != 0, "a full card was reported as saved (file now %ld bytes)", file_len());
  write_budget = -1;
  /* the list is still dirty: closing it tries again */
  n_open_write = 0;
  CHECK(cheat_yaml_save((uint8_t *)ROM) == 0 && n_open_write == 1, "the retry did not write");
  load();
  CHECK(count() == 2 && (rec(1).flags & CHEAT_FLAG_ENABLE) && rec(1).numpatches == 2,
        "the retried file does not have the toggle");
  /* a write error */
  cheat_toggle_flag(0);
  write_error = 1;
  CHECK(cheat_yaml_save((uint8_t *)ROM) != 0, "a write error was reported as saved");
  write_error = 0;
  /* the whole file in budget: fine */
  put_file(BASE);
  load();
  cheat_toggle_flag(0);
  write_budget = 100000;
  CHECK(cheat_yaml_save_current() == 0, "a complete write was reported as failed");
  write_budget = -1;
}

static void case_only_when_changed(void) {
  put_file("---\n# a comment someone wrote\n- Name: \"one\"   # and here\n  Enabled: true\n"
           "  Code:\n  - \"7E0DBF09\"\n");
  long before = file_len();
  load();
  n_unlink = n_open_write = 0;
  CHECK(cheat_yaml_save((uint8_t *)ROM) == 0, "an unchanged list reported a failure");
  CHECK(n_open_write == 0 && n_unlink == 0 && file_len() == before,
        "an unchanged list rewrote the file (%u open(s), %u unlink(s))", n_open_write, n_unlink);
  cheat_toggle_flag(0);
  CHECK(cheat_yaml_save((uint8_t *)ROM) == 0 && n_open_write == 1, "a toggled list was not written");
  load();
  CHECK(count() == 1 && !(rec(0).flags & CHEAT_FLAG_ENABLE), "the toggle did not reach the file");
  n_open_write = 0;
  CHECK(cheat_yaml_save((uint8_t *)ROM) == 0 && n_open_write == 0, "a reloaded list was written again");
  /* the editor's write (cheat_yaml_save_current) leaves nothing to do for the close */
  cheat_toggle_flag(0);
  CHECK(cheat_yaml_save_current() == 0, "the editor's save failed");
  n_open_write = 0;
  CHECK(cheat_yaml_save((uint8_t *)ROM) == 0 && n_open_write == 0, "closing after the editor's save wrote again");
  /* no .yml for the game: nothing to write */
  remove(host_path(YML));
  load();
  n_open_write = 0;
  CHECK(count() == 0 && cheat_yaml_save((uint8_t *)ROM) == 0 && n_open_write == 0 && file_len() < 0,
        "a game without cheats got a .yml");
}

int main(void) {
  psram = calloc(1, PSRAM_SIZE);
  if(!psram) return 2;
  case_missing_keys();
  case_long_name();
  case_write_failure();
  case_only_when_changed();
  if(fails) { printf("cheatyml: %d failure(s)\n", fails); return 1; }
  printf("cheatyml: all cases passed\n");
  return 0;
}
