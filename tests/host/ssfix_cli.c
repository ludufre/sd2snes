/* Conformance test for the savestate fix records (run_ssfix.sh).
 *
 * savestate_parse_yaml_fix() and savestate_write_fix_code() come from the REAL
 * src/savestate.c (extracted by the runner); sram_writebyte/sram_writeblock
 * are recorded here over a fake PSRAM so the ROM patch of a record is
 * observable.  argv[1] is the shipped savestate_fixes.yml: every single-line
 * record in it that carries a ";PCADDR,PATCH" tail must patch the ROM.
 */
#include "config.h"
#include "yaml.h"
#include "ssfix_types.h"

#include <ctype.h>

static struct { uint32_t romsize_bytes; } romprops;

#define MEMSZ 0x1000000u
static uint8_t mem[MEMSZ];
static int n_writes;
static uint32_t last_addr;
static uint8_t last_val;

static void sram_writebyte(uint8_t val, uint32_t addr) {
  if(addr >= MEMSZ) { fprintf(stderr, "write past fake PSRAM: %06x\n", (unsigned)addr); abort(); }
  mem[addr] = val;
  n_writes++;
  last_addr = addr;
  last_val = val;
}

static void sram_writeblock(void *buf, uint32_t addr, uint16_t size) {
  if(addr + size > MEMSZ) { fprintf(stderr, "block past fake PSRAM\n"); abort(); }
  memcpy(mem + addr, buf, size);
}

#include "ssfix_under_test.c"

static int fails;

static void reset(uint32_t romsize) {
  romprops.romsize_bytes = romsize;
  n_writes = 0;
  last_addr = 0;
  last_val = 0;
}

static int parse(const char *s, ssfix_record_t *fix) {
  yaml_token_t tok;
  memset(&tok, 0, sizeof(tok));
  tok.type = YAML_STRING;
  snprintf(tok.stringvalue, sizeof(tok.stringvalue), "%s", s);
  memset(fix, 0xa5, sizeof(*fix));
  return savestate_parse_yaml_fix(fix, &tok);
}

#define CHECK(cond, ...) do { if(!(cond)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

static void case_record(const char *s, uint32_t romsize, int want_ret, uint32_t dst, uint16_t src,
                        int op, uint8_t operand, int want_patch, uint32_t paddr, uint8_t pval) {
  ssfix_record_t fix;
  reset(romsize);
  int r = parse(s, &fix);
  CHECK(r == want_ret, "'%s': returned %d, want %d", s, r, want_ret);
  if(want_ret) {
    CHECK(fix.dst == dst, "'%s': dst %06x, want %06x", s, (unsigned)fix.dst, (unsigned)dst);
    CHECK(fix.src == src, "'%s': src %04x, want %04x", s, fix.src, src);
    CHECK((int)fix.operator == op, "'%s': operator %02x, want %02x", s, (int)fix.operator, op);
    if(op) CHECK(fix.operand == operand, "'%s': operand %02x, want %02x", s, fix.operand, operand);
  }
  if(want_patch) {
    CHECK(n_writes == 1 && last_addr == paddr && last_val == pval,
          "'%s': ROM patch %d write(s), last %06x=%02x; want 1 write %06x=%02x",
          s, n_writes, (unsigned)last_addr, last_val, (unsigned)paddr, pval);
  } else {
    CHECK(n_writes == 0, "'%s': %d unexpected ROM write(s), last %06x=%02x", s, n_writes,
          (unsigned)last_addr, last_val);
  }
}

/* every "XXXX: value" line of the shipped file whose value (comment stripped) has a
   ";PCADDR,PATCH" tail must write that byte */
static int check_shipped(const char *path) {
  FILE *f = fopen(path, "r");
  if(!f) { printf("FAIL cannot open %s\n", path); return 1; }
  char line[512];
  int seen = 0;
  while(fgets(line, sizeof(line), f)) {
    if(!(isxdigit((unsigned char)line[0]) && isxdigit((unsigned char)line[1])
         && isxdigit((unsigned char)line[2]) && isxdigit((unsigned char)line[3]) && line[4] == ':'))
      continue;
    char *v = line + 5;
    char *hash = strchr(v, '#');
    if(hash) *hash = 0;
    while(*v == ' ') v++;
    size_t n = strlen(v);
    while(n && isspace((unsigned char)v[n - 1])) v[--n] = 0;
    char *semi = strchr(v, ';');
    if(!n || *v == '@' || !semi) continue;
    unsigned long paddr = strtoul(semi + 1, NULL, 16);
    char *comma = strchr(semi, ',');
    unsigned long pval = comma ? strtoul(comma + 1, NULL, 16) : 0;
    ssfix_record_t fix;
    reset(0x400000);
    int r = parse(v, &fix);
    seen++;
    CHECK(r == 1 && n_writes == 1 && last_addr == paddr && last_val == pval,
          "shipped %.4s '%s': ret %d, %d write(s) (last %06x=%02x), want %06lx=%02lx",
          line, v, r, n_writes, (unsigned)last_addr, last_val, paddr, pval);
  }
  fclose(f);
  CHECK(seen > 0, "no record with a ROM patch found in %s (did the file change format?)", path);
  printf("shipped records with a ROM patch: %d\n", seen);
  return 0;
}

int main(int argc, char **argv) {
  /* Puzzle Bobble (US), the one shipped record with a ROM patch */
  case_record("7E04F4,2141;02816A,81", 0x100000, 1, 0x7E04F4, 0x2141, SS_OP_NONE, 0, 1, 0x02816A, 0x81);
  /* with an operation in front of the patch (the format line of the file) */
  case_record("7E0000,2140^FF;00FF00,EA", 0x100000, 1, 0x7E0000, 0x2140, SS_OP_EOR, 0xFF, 1, 0x00FF00, 0xEA);
  case_record("7E0000,2140&0F;000010,01", 0x100000, 1, 0x7E0000, 0x2140, SS_OP_AND, 0x0F, 1, 0x10, 0x01);
  case_record("7E0000,2140|80;000011,02", 0x100000, 1, 0x7E0000, 0x2140, SS_OP_OR, 0x80, 1, 0x11, 0x02);
  /* no patch tail */
  case_record("7E0176,2140", 0x100000, 1, 0x7E0176, 0x2140, SS_OP_NONE, 0, 0, 0, 0);
  case_record("7E0000,2140^FF", 0x100000, 1, 0x7E0000, 0x2140, SS_OP_EOR, 0xFF, 0, 0, 0);
  /* patch outside the loaded ROM (SNES-style address, or past a 1 MB ROM): dropped */
  case_record("7E0000,2140^FF;C0FF00,EA", 0x100000, 1, 0x7E0000, 0x2140, SS_OP_EOR, 0xFF, 0, 0, 0);
  case_record("7E04F4,2141;100000,81", 0x100000, 1, 0x7E04F4, 0x2141, SS_OP_NONE, 0, 0, 0, 0);
  case_record("7E04F4,2141;0FFFFF,81", 0x100000, 1, 0x7E04F4, 0x2141, SS_OP_NONE, 0, 1, 0x0FFFFF, 0x81);
  /* address 0 is the "no patch" value, as before */
  case_record("7E04F4,2141;000000,81", 0x100000, 1, 0x7E04F4, 0x2141, SS_OP_NONE, 0, 0, 0, 0);
  /* incomplete tails: no write */
  case_record("7E04F4,2141;02816A", 0x100000, 1, 0x7E04F4, 0x2141, SS_OP_NONE, 0, 0, 0, 0);
  case_record("7E04F4,2141;", 0x100000, 1, 0x7E04F4, 0x2141, SS_OP_NONE, 0, 0, 0, 0);
  /* malformed records */
  case_record("7E0176;2140", 0x100000, 0, 0, 0, 0, 0, 0, 0, 0);
  case_record("7E0000,2140*FF", 0x100000, 0, 0, 0, 0, 0, 0, 0, 0);

  /* the code a record deploys: lda $002141 : sta $7e04f4 */
  {
    ssfix_record_t fix;
    reset(0x100000);
    parse("7E04F4,2141;02816A,81", &fix);
    memset(mem + 0xFE1014, 0, 16);
    int n = savestate_write_fix_code(&fix, 0xFE1014);
    static const uint8_t want[] = { 0xaf, 0x41, 0x21, 0x00, 0x8f, 0xf4, 0x04, 0x7e };
    CHECK(n == (int)sizeof(want) && !memcmp(mem + 0xFE1014, want, sizeof(want)), "fix code for 9A43 differs (n=%d)", n);
    reset(0x100000);
    parse("7E0000,1234^FF", &fix);
    n = savestate_write_fix_code(&fix, 0xFE1014);
    static const uint8_t want2[] = { 0xa9, 0x34, 0x49, 0xff, 0x8f, 0x00, 0x00, 0x7e };
    CHECK(n == (int)sizeof(want2) && !memcmp(mem + 0xFE1014, want2, sizeof(want2)), "fix code with EOR differs (n=%d)", n);
  }

  if(argc > 1) check_shipped(argv[1]);

  if(fails) { printf("ssfix: %d failure(s)\n", fails); return 1; }
  printf("ssfix: all cases passed\n");
  return 0;
}
