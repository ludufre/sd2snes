#include "config.h"
#include "uart.h"
#include "memory.h"
#include "fpga_spi.h"
#include "fileops.h"
#include "cheat.h"
#include "cheatopts.h"
#include "yaml.h"

#include <string.h>
#include <stddef.h>

#define NO_INLINE __attribute__((noinline))

#define CL_REC(i)    (SRAM_CHEAT_ADDR + 512u * (uint32_t)(i))
#define CL_TABLE(i)  (SRAM_CHEAT_LISTS_ADDR + CHEAT_LISTS_OFS_TABLE + 2u * (uint32_t)(i))

_Static_assert(sizeof(cheat_lists_hdr_t) == CHEAT_LISTS_OFS_TABLE, "cheat_lists_hdr_t layout");

typedef struct {
  uint32_t pos;
  uint16_t lines;
  uint16_t notes;
  uint8_t  col;
  char     out[CHEAT_LISTS_NOTE_W + 2];
} cl_out_t;

static int cl_hex(char c) {
  if(c >= '0' && c <= '9') return c - '0';
  c |= 0x20;
  if(c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

static int cl_value(const char *s) {
  int h = cl_hex(s[0]);
  int l = (h < 0) ? -1 : cl_hex(s[1]);
  return (l < 0 || s[2] != ' ') ? -1 : (h << 4) | l;
}

static int cl_emit(cl_out_t *o, char *s) {
  uint16_t len = (uint16_t)(strlen(s) + 1);
  if(o->lines >= CHEAT_LISTS_TABLE_MAX || o->pos + len > SRAM_CHEAT_LISTS_END) return 0;
  sram_writeblock(s, o->pos, len);
  sram_writeshort((uint16_t)o->pos, CL_TABLE(o->lines));
  o->pos += len;
  o->lines++;
  return 1;
}

static void cl_flush(cl_out_t *o, int n) {
  char hold = o->out[n];
  o->out[n] = 0;
  if((n || o->notes) && cl_emit(o, o->out)) o->notes++;
  o->out[n] = hold;
}

static void cl_newline(cl_out_t *o) {
  cl_flush(o, o->col);
  o->col = 0;
}

static void cl_putc(cl_out_t *o, char c) {
  int cut;
  if(c == ' ' && !o->col) return;
  o->out[o->col++] = c;
  if(o->col <= CHEAT_LISTS_NOTE_W) return;
  for(cut = CHEAT_LISTS_NOTE_W; cut && o->out[cut] != ' '; cut--);
  if(!cut) {
    cl_flush(o, CHEAT_LISTS_NOTE_W);
    o->out[0] = c;
    o->col = 1;
    return;
  }
  cl_flush(o, cut);
  cut++;
  o->col = (uint8_t)(o->col - cut);
  memmove(o->out, o->out + cut, o->col);
}

static int cl_tag(const char *p) {
  return !strncasecmp(p, "<br", 3) || !strncasecmp(p, "<p>", 3) || !strncasecmp(p, "</p", 3);
}

static void NO_INLINE cl_notes(cl_out_t *o, char *line, int size, uint32_t end) {
  uint8_t bol = 1, keep = 0;
  while(f_tell(&file_handle) < end && f_gets(line, size, &file_handle)) {
    uint8_t eol = strchr(line, '\n') != NULL;
    char *p = line;
    if(bol) {
      keep = (*p == '#') && strncmp(p, YAML_GG_COMMENT, sizeof(YAML_GG_COMMENT) - 1);
      if(keep) p++;
      if(keep && *p == ' ') p++;
    }
    if(keep) {
      yaml_decode_entities(p);
      while(*p) {
        if(cl_tag(p)) {
          cl_newline(o);
          while(*p && *p != '>') p++;
          if(*p) p++;
          continue;
        }
        if(*p == '\n') cl_newline(o);
        else cl_putc(o, (*p == '\t') ? ' ' : *p);
        p++;
      }
    }
    bol = eol;
  }
  if(o->col) cl_newline(o);
}

static void cl_mask(const char *s, uint8_t *mask) {
  int v = 0;
  for(;; s++) {
    if(*s >= '0' && *s <= '9') {
      v = v * 10 + (*s - '0');
      if(v > 255) v = 255;
      continue;
    }
    if(v >= 1 && v <= CHEAT_NUM_CODES_PER_CHEAT) mask[(v - 1) >> 3] |= (uint8_t)(1 << ((v - 1) & 7));
    v = 0;
    if(!*s) break;
  }
}

static int cl_first(const uint8_t *mask) {
  int i;
  for(i = 0; i < CHEAT_NUM_CODES_PER_CHEAT; i++) if(mask[i >> 3] & (1 << (i & 7))) return i;
  return -1;
}

void cheat_lists_drop(void) {
  sram_writeshort(CHEAT_LISTS_NONE, SRAM_CHEAT_LISTS_ADDR + offsetof(cheat_lists_hdr_t, idx));
}

int NO_INLINE cheat_lists_build(int idx) {
  cheat_lists_hdr_t hdr;
  cheat_yml_src_t src;
  cl_out_t o;
  yaml_token_t tok;
  uint32_t span[2];
  int first, value = -1;

  cheat_lists_drop();
  memset(&hdr, 0, sizeof(hdr));
  memset(&o, 0, sizeof(o));
  hdr.cur = CHEAT_LISTS_NONE;
  o.pos = SRAM_CHEAT_LISTS_ADDR + CHEAT_LISTS_OFS_TEXT;

  sram_readblock(&src, SRAM_CHEAT_YML_SRC_ADDR, sizeof(src));
  sram_readblock(span, CL_REC(idx) + CHEAT_REC_SRC_OFS, sizeof(span));
  if(src.size && span[1] > span[0]) {
    sram_readblock(tok.stringvalue, SRAM_CHEAT_YML_PATH_ADDR, YAML_BUFLEN);
    tok.stringvalue[YAML_BUFLEN] = 0;
    FPGA_DESELECT();
    yaml_file_open(tok.stringvalue, FA_READ);
    if(file_res) { file_res = 0; return 0; }
    if(f_size(&file_handle) != src.size) { yaml_file_close(); return 0; }
    yaml_enter_item(span[0]);
    if(yaml_get_itemvalue("OptionCodes", &tok)) cl_mask(tok.stringvalue, hdr.mask);
    first = cl_first(hdr.mask);
    if(first < 0) { first = 0; hdr.mask[0] = 1; }
    if(first < sram_readbyte(CL_REC(idx) + 255)) value = sram_readbyte(CL_REC(idx) + 256 + 4u * (uint32_t)first);
    if(yaml_get_itemvalue("Options", &tok) && tok.type == YAML_LIST_START) {
      while(hdr.nopt < CHEAT_LISTS_OPT_MAX && yaml_get_next(&tok) && tok.type != YAML_LIST_END) {
        int v;
        yaml_decode_entities(tok.stringvalue);
        v = cl_value(tok.stringvalue);
        if(v < 0) continue;
        if(!cl_emit(&o, tok.stringvalue)) break;
        if(v == value && hdr.cur == CHEAT_LISTS_NONE) hdr.cur = hdr.nopt;
        hdr.nopt++;
      }
    }
    f_lseek(&file_handle, span[0]);
    cl_notes(&o, tok.stringvalue, YAML_BUFLEN, span[1]);
    hdr.nnote = o.notes;
    yaml_file_close();
    file_res = 0;
  }
  hdr.idx = (uint16_t)idx;
  sram_writeblock(&hdr, SRAM_CHEAT_LISTS_ADDR, sizeof(hdr));
  return 1;
}

int cheat_lists_value(int idx, int opt, uint8_t *mask) {
  cheat_lists_hdr_t hdr;
  char s[4];
  sram_readblock(&hdr, SRAM_CHEAT_LISTS_ADDR, sizeof(hdr));
  if(hdr.idx != idx || opt < 0 || opt >= hdr.nopt) return -1;
  memcpy(mask, hdr.mask, sizeof(hdr.mask));
  sram_readblock(s, (SRAM_CHEAT_LISTS_ADDR & 0xFF0000L) | sram_readshort(CL_TABLE(opt)), sizeof(s));
  return cl_value(s);
}

#define CL_LABEL(i)  (SRAM_CHEAT_LABELS_ADDR + CHEAT_LABEL_LEN * (uint32_t)(i))

static void cl_label(int idx, const char *s) {
  char buf[CHEAT_LABEL_LEN];
  int n = 0, cut = 0;
  memset(buf, 0, sizeof(buf));
  for(; s && s[n] && n < CHEAT_LABEL_LEN; n++) {
    if(s[n] == ' ') cut = n;
    buf[n] = s[n];
  }
  if(n == CHEAT_LABEL_LEN && s[n] && s[n] != ' ' && cut) memset(buf + cut, 0, sizeof(buf) - cut);
  sram_writeblock(buf, CL_LABEL(idx), sizeof(buf));
}

void cheat_label_clear(int idx) {
  cl_label(idx, NULL);
}

void cheat_label_move(int dst, int src) {
  char buf[CHEAT_LABEL_LEN];
  sram_readblock(buf, CL_LABEL(src), sizeof(buf));
  sram_writeblock(buf, CL_LABEL(dst), sizeof(buf));
}

void cheat_label_load(int idx, const cheat_record_t *cheat, yaml_token_t *tok) {
  uint8_t mask[5];
  int first;
  cheat_label_clear(idx);
  memset(mask, 0, sizeof(mask));
  if(yaml_get_itemvalue("OptionCodes", tok)) cl_mask(tok->stringvalue, mask);
  first = cl_first(mask);
  if(first < 0) first = 0;
  if(first >= cheat->numpatches) return;
  if(!yaml_get_itemvalue("Options", tok) || tok->type != YAML_LIST_START) return;
  while(yaml_get_next(tok) && tok->type != YAML_LIST_END) {
    if(cl_value(tok->stringvalue) != (int)(cheat->patches[first].code & 0xff)) continue;
    yaml_decode_entities(tok->stringvalue);
    cl_label(idx, tok->stringvalue + 3);
    return;
  }
}

void cheat_label_option(int idx, int opt) {
  char buf[CHEAT_LABEL_LEN + 5];
  memset(buf, 0, sizeof(buf));
  sram_readblock(buf, (SRAM_CHEAT_LISTS_ADDR & 0xFF0000L) | sram_readshort(CL_TABLE(opt)), sizeof(buf) - 1);
  cl_label(idx, buf + 3);
}

void cheat_label_refresh(int idx) {
  uint16_t cur = CHEAT_LISTS_NONE;
  if(cheat_lists_build(idx)) cur = sram_readshort(SRAM_CHEAT_LISTS_ADDR + offsetof(cheat_lists_hdr_t, cur));
  if(cur == CHEAT_LISTS_NONE) cheat_label_clear(idx);
  else cheat_label_option(idx, cur);
}

uint8_t cheat_wram_flag(int idx) {
  int n = sram_readbyte(CL_REC(idx) + 255);
  for(int i = 0; i < n && i < CHEAT_NUM_CODES_PER_CHEAT; i++) {
    uint32_t code;
    sram_readblock(&code, CL_REC(idx) + 256 + 4u * (uint32_t)i, 4);
    if(cheat_code_is_wram(code)) return CHEAT_FLAG_WRAM;
  }
  return 0;
}
