#ifndef CHEATOPTS_H
#define CHEATOPTS_H

#include <stdint.h>
#include "cheat.h"
#include "yaml.h"

#define CHEAT_LISTS_TABLE_MAX   (512)
#define CHEAT_LISTS_OPT_MAX     (256)
#define CHEAT_LISTS_NOTE_W      (48)
#define CHEAT_LISTS_NONE        (0xFFFF)

typedef struct __attribute__ ((__packed__)) _cheat_lists_hdr {
  uint16_t nopt;
  uint16_t cur;
  uint16_t nnote;
  uint16_t idx;
  uint8_t  mask[5];
  uint8_t  rsvd[3];
} cheat_lists_hdr_t;

#define CHEAT_LISTS_OFS_TABLE   (16)
#define CHEAT_LISTS_OFS_TEXT    (CHEAT_LISTS_OFS_TABLE + 2 * CHEAT_LISTS_TABLE_MAX)

int cheat_lists_build(int idx);
int cheat_lists_value(int idx, int opt, uint8_t *mask);
void cheat_lists_drop(void);

#define CHEAT_LABEL_LEN         (16)

void cheat_label_load(int idx, const cheat_record_t *cheat, yaml_token_t *tok);
void cheat_label_clear(int idx);
void cheat_label_move(int dst, int src);
void cheat_label_option(int idx, int opt);
void cheat_label_refresh(int idx);
uint8_t cheat_wram_flag(int idx);

#endif
