/* Test of snesamp.c on the PC: it runs against a model of the snesamp core's
   FIFO and MSU-1 registers and of a ROM that asks for tracks at random. What
   the FIFO played is compared with the decoded files.

   player folder [seed [requests]]
   player -l folder [file]        only makes the list, as the menu asks for it */

#include <stdlib.h>
#include <ctype.h>
#include <math.h>
#include <dirent.h>
#include <unistd.h>
#include <sys/stat.h>
#include <assert.h>
#include "stub.h"
#include "mad/mp3.h"
#include "snesamp.h"

/* ---- time ---- */

volatile uint32_t fake_regs[3];
static uint64_t now;            /* cycles */
static void pass(unsigned int us);

tick_t getticks(void) { pass(1); return now / (CONFIG_CPU_FREQUENCY / 100); }
void delay_us(unsigned int t) { pass(t); }
void delay_ms(unsigned int t) { pass(1000 * t); }

/* ---- FIFO ---- */

static int16_t fifo[4096][2];
static unsigned int fifo_rd, level;
static uint32_t played, underruns, dropped, rate;
static int dac_on;
static double frac;
static int16_t (*log_buf)[2];
static size_t log_len, log_size;

static void pass(unsigned int us) {
  now += (uint64_t)us * (CONFIG_CPU_FREQUENCY / 1000000);
  fake_regs[2] = now;
  if(!dac_on || !rate) return;
  for(frac += us * (rate / 1e6); frac >= 1; frac -= 1) {
    if(!level) { underruns += frac < 2; continue; }
    if(log_len == log_size) {
      log_size = log_size ? 2 * log_size : 1 << 20;
      log_buf = realloc(log_buf, log_size * sizeof(*log_buf));
    }
    memcpy(log_buf[log_len++], fifo[fifo_rd], 4);
    fifo_rd = (fifo_rd + 1) & 4095;
    level--;
    played++;
  }
}

/* mp3 frames take half of real time, other blocks only the transfer */
static unsigned int block_us = 360;
void pcm_write(const int16_t *samples, unsigned int frames) {
  pass(frames == 32 ? block_us : frames / 2);
  while(frames--) {
    if(level == 4096) { dropped++; continue; }
    memcpy(fifo[(fifo_rd + level++) & 4095], samples, 4);
    samples += 2;
  }
}
void pcm_set_rate(uint16_t r) { assert(!level); rate = r; }
void pcm_get_status(pcm_status_t *s) {
  pass(5);
  s->silent = !dac_on;
  s->level = level;
  s->underruns = underruns;
  s->dropped = dropped;
  s->played = played;
}
void dac_play(void) { dac_on = 1; }
void dac_pause(void) { dac_on = 0; }
void dac_reset(uint16_t a) { assert(!dac_on); level = played = underruns = dropped = 0; frac = 0; log_len = 0; }

/* ---- MSU-1 registers ---- */

static int audio_busy = 1, data_busy = 1, audio_start, data_start, ctrl_start;
static int audio_error, msu_playing, msu_repeat, ctrl;
static uint16_t msu_track;
static uint32_t msu_offset;

void set_msu_status(uint16_t s) {
  if(s & 0x2000) audio_busy = audio_start = 0;
  if(s & 0x1000) data_busy = data_start = 0;
  if(s & 0x0800) audio_error = 0;
  if(s & 0x0008) audio_error = 1;
  if(s & 0x0400) msu_repeat = 0;
  if(s & 0x0004) msu_repeat = 1;
  if(s & 0x0200) msu_playing = 0;
  if(s & 0x0002) msu_playing = 1;
  if(s & 0x0100) ctrl_start = 0;
}
uint16_t get_msu_track(void) { return msu_track; }
uint32_t get_msu_offset(void) { return msu_offset; }

static void rom(void);
uint16_t fpga_status(void) {
  pass(2);
  rom();
  return (level < 2048 ? 0x4000 : 0) | audio_start << 6 | data_start << 5
         | ctrl << 1 | ctrl_start;
}
uint8_t fpga_test(void) { return FPGA_TEST_TOKEN; }

/* ---- cartridge memory and files ---- */

static uint8_t cart[0x1000000];
void sram_writebyte(uint8_t v, uint32_t a) { assert(a < sizeof(cart)); cart[a] = v; }
uint16_t sram_writeblock(void *b, uint32_t a, uint16_t n) {
  assert(a + n <= sizeof(cart)); memcpy(cart + a, b, n); return n;
}
uint16_t sram_writestrn(void *b, uint32_t a, uint16_t n) {
  size_t len = strnlen(b, n - 1);
  assert(a + n <= sizeof(cart)); memcpy(cart + a, b, len); cart[a + len] = 0;
  return len;
}
uint16_t sram_readstrn(void *b, uint32_t a, uint16_t n) {
  size_t len;
  a &= 0xffffff;                /* set_mcu_addr() sends 24 bits; sort.c has a type above them */
  len = strnlen((char*)cart + a, n - 1);
  memcpy(b, cart + a, len); ((char*)b)[len] = 0; return len;
}

void sram_writeshort(uint16_t v, uint32_t a) { sram_writeblock(&v, a, 2); }
void sram_writelong(uint32_t v, uint32_t a) { sram_writeblock(&v, a, 4); }
uint8_t sram_readbyte(uint32_t a) { assert(a < sizeof(cart)); return cart[a]; }
uint16_t sram_readblock(void *b, uint32_t a, uint16_t n) {
  assert(a + n <= sizeof(cart)); memcpy(b, cart + a, n); return n;
}
uint32_t sram_readlong(uint32_t a) { uint32_t v; memcpy(&v, cart + a, 4); return v; }

/* ---- the menu's request ---- */

static char *menu_dir;
static uint32_t menu_entry;
uint32_t snescmd_readlong(uint16_t a) { assert(a == SNESCMD_MCU_PARAM + 4); return menu_entry; }
void snes_get_filepath(uint8_t *b, uint16_t n) { snprintf((char*)b, n, "%s", menu_dir); }

_Alignas(4) uint8_t file_buf[512];
FIL msuaudio, file_handle;
uint32_t scratch_frame[SCRATCH_FRAME_BYTES / 4];

/* The AHB bank belongs to others: they get it back as it was, and nobody
   writes to it with the USB interrupt on */
_Alignas(8) uint8_t __ahbram_start__[0x4000];
static void bank_fill(void) {
  unsigned int i;
  for(i = 0; i < sizeof(__ahbram_start__); i++) __ahbram_start__[i] = i * 31 >> 3;
}
static void bank_check(void) {
  unsigned int i;
  for(i = 0; i < sizeof(__ahbram_start__); i++) assert(__ahbram_start__[i] == (uint8_t)(i * 31 >> 3));
}
/* the linker's symbols around the free RAM */
unsigned int stack_mem[1200];
__asm__(".globl __heap_start\n.set __heap_start, stack_mem\n"
        ".globl __stack\n.set __stack, stack_mem + 4800\n");

/* the "clusters" are numbers in here */
static char *found[10000];
static unsigned int num_found;
static char dir_name[600];
FRESULT f_open_clust(FIL *f, DWORD clust, DWORD size) {
  FRESULT res;
  assert(clust < num_found);
  pass(2000);
  res = f_open(f, found[clust], FA_READ);
  assert(res || f->fsize == size);
  return res;
}
FRESULT f_open(FIL *f, const char *path, int mode) {
  if(!(f->f = fopen(path, "rb"))) return 1;
  fseek(f->f, 0, SEEK_END); f->fsize = ftell(f->f); rewind(f->f); f->fptr = 0;
  return FR_OK;
}
FRESULT f_close(FIL *f) { if(f->f) fclose(f->f); f->f = NULL; return FR_OK; }
FRESULT f_read(FIL *f, void *b, UINT n, UINT *r) {
  assert(n < 512);
  /* now and then the card takes its time */
  pass(rand() % 2000 ? 30 : 20000);
  *r = fread(b, 1, n, f->f); f->fptr += *r; return FR_OK;
}
FRESULT f_lseek(FIL *f, DWORD pos) {
  if(pos == CREATE_LINKMAP) return FR_OK;
  if(pos > f->fsize) pos = f->fsize;
  f->fptr = pos; return fseek(f->f, pos, SEEK_SET) ? 1 : FR_OK;
}
FRESULT f_opendir(DIR_ *d, const char *p) {
  snprintf(dir_name, sizeof(dir_name), "%s", p);
  return (d->d = opendir(p)) ? FR_OK : 1;
}
/* Names on the PC are UTF-8 (or Latin-1, if they aren't valid UTF-8). As FatFs
   does it, a name that isn't all Latin-1 has only a short form. */
static void set_names(DIR_ *d, FILINFO *fno, const char *s) {
  static WCHAR lfn[256];
  unsigned int n = 0, i, wide = 0;
  const uint8_t *p = (const uint8_t*)s;
  while(*p && n < 254) {
    uint32_t c = *p++, more = c < 0xc2 ? 0 : c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
    if(c >= 0x80 && (!more || (*p & 0xc0) != 0x80)) {
      for(n = 0, p = (const uint8_t*)s; (lfn[n] = *p); n++, p++);
      wide = 0;
      break;
    }
    if(more) for(c &= 0x3f >> more; more--; ) c = c << 6 | (*p++ & 0x3f);
    if(c > 0xff) wide = 1;
    if(c > 0xffff) { lfn[n++] = 0xd800 + ((c - 0x10000) >> 10); c = 0xdc00 + (c & 0x3ff); }
    lfn[n++] = c;
  }
  lfn[n] = 0;
  d->lfn = lfn;
  d->lfn_idx = 0;
  for(i = 0; i < n; i++) fno->lfname[i] = lfn[i];
  fno->lfname[wide ? 0 : n] = 0;
  if(wide) {
    for(i = n = 0; n < 6 && lfn[i] && lfn[i] != '.'; i++) {
      if(lfn[i] > ' ' && lfn[i] < 0x7f) fno->fname[n++] = toupper(lfn[i]);
    }
    snprintf(fno->fname + n, 13 - n, "~1%.4s", strrchr(s, '.') ? strrchr(s, '.') : "");
  }
}

FRESULT f_readdir(DIR_ *d, FILINFO *fno) {
  struct dirent *e = readdir(d->d);
  strcpy(fno->fname, e ? "X" : ""); fno->fattrib = 0;
  if(e) {
    char path[1000];
    struct stat st;
    snprintf(path, sizeof(path), "%s/%s", dir_name, e->d_name);
    set_names(d, fno, e->d_name);
    if(e->d_type == DT_DIR) fno->fattrib = AM_DIR;
    stat(path, &st);
    fno->fsize = st.st_size;
    assert(num_found < sizeof(found) / sizeof(*found));
    found[fno->fclust = num_found++] = strdup(path);
  }
  return FR_OK;
}
FRESULT f_closedir(DIR_ *d) { closedir(d->d); return FR_OK; }
FRESULT f_stat(const char *p, FILINFO *fno) { return FR_OK; }
UINT file_readblock(void *b, uint32_t a, uint16_t n) { return 0; }

/* ---- the rest of the cartridge ---- */

static int reset_state, mcu_cmd, usb_on = 1, usb_irq = 1, rebooted;
static char last_pos[600];
uint8_t get_hwinfo(hwinfo_t *hw) { hw->modelname = "FXPAK Pro"; hw->revname = "B"; return 0; }
void USB_Connect(uint32_t c) { usb_on = c; }
uint32_t USB_Hold(void) { uint32_t i = usb_irq; bank_check(); usb_irq = 0; return i; }
void USB_Release(uint32_t i) { bank_check(); usb_irq = i; }
void browser_pos_save(const char *p) { snprintf(last_pos, sizeof(last_pos), "%s", p); }
void led_panic(uint8_t s) { abort(); }
uint8_t get_snes_reset(void) { return 0; }
uint8_t get_snes_reset_state(void) { int r = reset_state; reset_state = 0; return r; }
void snes_reset(int s) { if(!s) rebooted = 1; }
uint8_t snes_reset_loop(void) { return 0; }
uint8_t snes_get_mcu_cmd(void) { return mcu_cmd; }
void snes_set_mcu_cmd(uint8_t c) { mcu_cmd = c; }

/* ---- what should be played ---- */

static FILE *ref_in;
static int16_t (*ref)[2];
static size_t ref_len, ref_size, ref_loop;
static void ref_add(const int16_t *s, unsigned int frames) {
  while(ref_len + frames > ref_size) {
    ref_size = ref_size ? 2 * ref_size : 1 << 20;
    ref = realloc(ref, ref_size * sizeof(*ref));
  }
  memcpy(ref[ref_len], s, frames * 4);
  ref_len += frames;
}
static unsigned int ref_read(void *c, void *b, unsigned int n) { return fread(b, 1, n, ref_in); }
static int ref_seek(void *c, uint32_t p) { return fseek(ref_in, p, SEEK_SET); }
static void ref_out(void *c, const int16_t *s) { ref_add(s, 32); }
static uint32_t ref_make(int track) {
  static mp3_t mp3; static mp3_work_t work;
  static const mp3_io_t io = { NULL, ref_read, ref_seek, ref_out };
  char path[70000];
  uint32_t r = 48000;
  const char *ext;

  ref_len = ref_loop = 0;
  if(track == SNESAMP_TRACK_TONE) return r;
  if(track >= cart[SNESAMP_HEADER_ADDR + 5]) return 0;
  strcpy(path, found[sram_readlong(sram_readlong(SNESAMP_INDEX_ADDR + 4 * track))]);
  ref_in = fopen(path, "rb");
  assert(ref_in);
  ext = strrchr(path, '.');
  if(!strcasecmp(ext, ".mp3")) {
    enum mp3_result res;
    mp3_init(&mp3, &work, &io, 0);
    while((res = mp3_decode_frame(&mp3)) != MP3_EOF);
    r = ref_len ? mp3.header.samplerate : 0;
  } else {
    /* the test files have their samples from the first "data" on, and names
       that say what is in them */
    static uint8_t b[1 << 24];
    size_t n = fread(b, 1, sizeof(b), ref_in), i = 8;
    int ch = 2;
    if(!strcasecmp(ext, ".wav")) {
      if(strstr(path, "bad")) { n = i = 0; }
      else {
        for(i = 12; memcmp(b + i, "data", 4); i++);
        n = i + 8 + *(uint32_t*)(b + i + 4) < n ? i + 8 + *(uint32_t*)(b + i + 4) : n;
        i += 8;
        ch = strstr(path, "mono") ? 1 : 2;
        r = atoi(strrchr(path, '_') + 1);
      }
    } else {
      r = 44100;
      if(*(uint32_t*)(b + 4) < (n - 8) / 4) ref_loop = *(uint32_t*)(b + 4);
      if(memcmp(b, "MSU1", 4)) n = i = 0;
    }
    for(; i + 2 * ch <= n; i += 2 * ch) {
      int16_t s[2];
      memcpy(s, b + i, 2);
      memcpy(s + 1, b + i + 2 * (ch - 1), 2);
      ref_add(s, 1);
    }
  }
  fclose(ref_in);
  return ref_len ? r : 0;
}

/* ---- the ROM ---- */

static int requests, tracks_ok, ends, loops, errors, resets, seeks, changes;
static double seek_error;       /* seconds, largest */
static enum { IDLE, WAIT_BUSY, PLAY, PAUSED } st;
static uint64_t until, resume, asked;
static int pauses;
static int cur, want_repeat, was_repeat;
static uint32_t second;         /* asked for */
static uint32_t ref_rate;

static int is_mp3(void) {
  char *path;
  if(cur == SNESAMP_TRACK_TONE) return 0;
  path = found[sram_readlong(sram_readlong(SNESAMP_INDEX_ADDR + 4 * cur))];
  return !strcasecmp(strrchr(path, '.'), ".mp3");
}

/* Was this played, from a place in the file on? From the end on it is 32 frames
   of silence and, repeated, the loop. Returns 0 or the frames that are right. */
static size_t follow(size_t start, size_t limit) {
  size_t i = 0, r = start;
  if(start == ref_len) {
    for(; i < 32 && i < log_len; i++) if(log_buf[i][0] || log_buf[i][1]) return 0;
  }
  for(; i < log_len && i < limit; i++, r++) {
    if(r >= ref_len) {
      if(!was_repeat) break;
      r = ref_loop;
    }
    if(memcmp(log_buf[i], ref[r], 4)) return 0;
  }
  return i;
}

/* Where in the file did it start? Samples are exact, only an MP3 may miss the
   second. */
static size_t find_start(void) {
  size_t want = (size_t)second * ref_rate, best = SIZE_MAX, i;
  double off;

  if(!second) return 0;
  if(want >= ref_len) want = ref_len;
  if(!is_mp3() || log_len < 200) return want;
  for(i = 0; i <= ref_len; i += 32) {
    if(best != SIZE_MAX && llabs((long long)i - (long long)want) >= llabs((long long)best - (long long)want)) continue;
    if(follow(i, 5000)) best = i;
  }
  if(best == SIZE_MAX) { printf("track %d from second %u is nowhere in the file\n", cur, second); exit(1); }
  off = ((double)best - want) / ref_rate;
  if(fabs(off) > seek_error) seek_error = fabs(off);
  if(getenv("SEEKS")) printf("%s: %u s: %+.2f\n", strrchr(found[sram_readlong(sram_readlong(SNESAMP_INDEX_ADDR + 4 * cur))], '/') + 1, second, off);
  return best;
}

static void check_log(int ended) {
  size_t i, r, n = log_len, begin;
  if(st == IDLE || cur < 0) return;
  if(cur == SNESAMP_TRACK_TONE) {
    for(i = 0; i < n; i++) {
      int part = i / 48000 % 3;
      assert(part != 1 || !log_buf[i][0]);
      assert(part != 0 || !log_buf[i][1]);
      assert(abs(log_buf[i][0]) <= 8192 && abs(log_buf[i][1]) <= 8192);
    }
    tracks_ok++;
    return;
  }
  begin = find_start();
  if(second) seeks++;
  /* too short to find it */
  if(second && is_mp3() && n < 200) { tracks_ok++; return; }
  i = second && begin == ref_len ? 32 : 0;
  if(i && !follow(begin, 32) && n) { printf("track %d: no silence behind the end\n", cur); exit(1); }
  for(r = begin; i < n; i++, r++) {
    if(r == ref_len) {
      /* 32 frames of silence at the end */
      if(!was_repeat) break;
      r = ref_loop; loops++;
    }
    if(memcmp(log_buf[i], ref[r], 4)) {
      printf("track %d: frame %zu (%zu of %zu) is %d %d instead of %d %d\n", cur,
             i, r, ref_len, log_buf[i][0], log_buf[i][1], ref[r][0], ref[r][1]);
      exit(1);
    }
  }
  for(; i < n; i++) assert(!log_buf[i][0] && !log_buf[i][1]);
  if(ended) {
    if(n != (begin == ref_len ? 64 : ref_len - begin + 32)) { printf("track %d ended after %zu of %zu\n", cur, n, ref_len); exit(1); }
    ends++;
  }
  tracks_ok++;
}

static void request(void) {
  static int last = -1;
  check_log(0);
  cur = last >= 0 && rand() % 2 ? last : rand() % 12 ? rand() % (cart[SNESAMP_HEADER_ADDR + 5] + 1) : SNESAMP_TRACK_TONE;
  if(cur == last && rand() % 3) second = rand() % 2 ? second + 10 : second > 10 ? second - 10 : 0;
  else second = rand() % 3 ? rand() % 6 : 0;
  last = cur;
  ref_rate = ref_make(cur);
  /* nobody can seek in a file that doesn't play */
  if(!ref_rate) second = 0;
  msu_track = cur;
  msu_offset = second;
  audio_start = audio_busy = 1;
  st = WAIT_BUSY;
  asked = now;
  log_len = 0;
  requests--;
}

static void rom(void) {
  static uint8_t seq;
  if(rebooted) {
    assert(!dac_on && !msu_playing && !audio_start && !audio_busy);
    rebooted = 0; st = IDLE; until = now; log_len = 0; resets++;
  }
  if(dropped) { printf("FIFO overrun\n"); exit(1); }
  if(seq != cart[SNESAMP_LIVE_ADDR]) {
    /* the time must fit what was played */
    seq = cart[SNESAMP_LIVE_ADDR];
    if(st == PLAY && ref_rate && !was_repeat && cur != SNESAMP_TRACK_TONE) {
      int s = cart[SNESAMP_LIVE_ADDR + 1] | cart[SNESAMP_LIVE_ADDR + 2] << 8, t = played / ref_rate + second;
      assert(abs(s - t) <= 1);
      assert(cart[SNESAMP_LIVE_ADDR + 3] <= 225);
    }
  }
  if(st == WAIT_BUSY && audio_busy) {
    if(now > asked + 5ULL * CONFIG_CPU_FREQUENCY) { printf("track %d from second %u doesn't open\n", cur, second); exit(1); }
    /* sometimes another one before the first is open */
    if(rand() % 10 == 0) { changes++; request(); }
    return;
  }
  if(st == WAIT_BUSY && !audio_busy) {
    if(audio_error) {
      if(ref_rate) { printf("track %d can't be played\n", cur); exit(1); }
      errors++; st = IDLE; cur = -1; until = now;
      return;
    }
    if(!ref_rate) { printf("track %d has no error\n", cur); exit(1); }
    assert(rate == ref_rate);
    was_repeat = want_repeat = rand() % 3 == 0;
    ctrl = 1 | want_repeat << 1; ctrl_start = 1;
    st = PLAY;
    until = now + (uint64_t)CONFIG_CPU_FREQUENCY / 100 * (rand() % 3 ? 10 + rand() % 3000 : 4000);
    return;
  }
  if(st == PLAY && !ctrl_start && !msu_playing) {
    assert(!want_repeat);
    check_log(1); st = IDLE; cur = -1; until = now;
  }
  if(st == PLAY && underruns && level) { printf("track %d: the FIFO ran dry\n", cur); exit(1); }
  if(now < until && !(st == IDLE)) {
    if(rand() % 200000 == 0 && st == PLAY) {
      ctrl = want_repeat << 1; ctrl_start = 1; st = PAUSED;
      resume = until; until = now + CONFIG_CPU_FREQUENCY / 4;
    }
    return;
  }
  if(st == PAUSED) {
    if(ctrl_start) return;
    assert(!dac_on);
    ctrl = 1 | want_repeat << 1; ctrl_start = 1; st = PLAY;
    until = resume; pauses++;
    return;
  }
  if(rand() % 20 == 0) {
    check_log(0); cur = -1; st = IDLE;
    if(rand() % 2) reset_state = SNES_RESET_SHORT; else mcu_cmd = SNES_CMD_RESET;
    until = now + CONFIG_CPU_FREQUENCY;
    return;
  }
  if(rand() % 10 == 0) { data_start = data_busy = 1; }
  if(requests > 0) request();
  else { check_log(0); mcu_cmd = SNES_CMD_RESET_TO_MENU; }
}

static int list(char *dir, char *file) {
  uint8_t *head = cart + SNESAMP_HEADER_ADDR;
  unsigned int i;
  char *bad;

  bank_fill();
  menu_dir = dir;
  if(file) {
    /* an entry of the browser: size, name with the extension's dot hidden */
    menu_entry = 0x1234;
    strcpy((char*)cart + SRAM_MENU_ADDR + menu_entry + 6, file);
    *strrchr((char*)cart + SRAM_MENU_ADDR + menu_entry + 6, '.') = 1;
  }
  bad = snesamp_request();
  if(bad) {
    printf("none in %s\n", bad);
    return 0;
  }
  now = 0;
  snesamp_prepare((uint8_t*)SNESAMP_ROM);
  printf("time %llu ms\n", (unsigned long long)now / (CONFIG_CPU_FREQUENCY / 1000));
  printf("tracks %d first %d more %d\n", head[5], head[8], head[9] | head[10] << 8);
  for(i = 0; i < head[5]; i++) {
    printf("%d\t%s\n", *(uint16_t*)(cart + SNESAMP_TIMES_ADDR + 2 * i),
           cart + SNESAMP_TITLES_ADDR + SNESAMP_TITLE_LEN * i);
  }
  return 0;
}

int main(int argc, char **argv) {
  char rom_path[600];
  int calls = 0;

  setvbuf(stdout, NULL, _IOLBF, 0);
  if(!strcmp(argv[1], "-l")) return list(argc > 2 ? argv[2] : ".", argc > 3 ? argv[3] : NULL);
  srand(argc > 2 ? atoi(argv[2]) : 1);
  requests = argc > 3 ? atoi(argv[3]) : 100;
  snprintf(rom_path, sizeof(rom_path), "%s/snesamp.sfc", argv[1]);
  bank_fill();
  snesamp_prepare((uint8_t*)rom_path);
  cur = -1;
  while(!snesamp_loop()) { assert(usb_on); if(++calls > 100000) return 1; }
  assert(usb_on && usb_irq && !dac_on);
  bank_check();
  assert(!strncmp(last_pos, argv[1], strlen(argv[1])) && !access(last_pos, R_OK));
  {
    snesamp_diag_t *d = (snesamp_diag_t*)(cart + SNESAMP_DIAG_ADDR);
    printf("%d tracks: %d checked (%d to the end, %d repeats), %d errors, %d resets, %d pauses; "
           "%d changes, %d seeks, up to %.2f s off; %s, %u s, %u underruns, slowest read %u\n", cart[SNESAMP_HEADER_ADDR + 5],
           tracks_ok, ends, loops, errors, resets, pauses, changes, seeks, seek_error, d->model, d->played, d->underruns, d->read_max);
  }
  return 0;
}
