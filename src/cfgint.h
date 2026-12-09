#ifndef CFGINT_H
#define CFGINT_H
/* The config.yml table and its helpers (cfg.c), shared with the loader (cfgload.c, a card
   overlay).  Needs cfg.h and snes.h. */
#include <stdint.h>

#define CFG_DEFAULT_IGM_BUTTONS (SNES_BUTTON_L | SNES_BUTTON_R | SNES_BUTTON_Y | SNES_BUTTON_LEFT)

typedef enum {
  CK_BOOL = 0,   /* uint8_t 0/1        <-> true / false */
  CK_NUM,        /* uint8_t            <-> decimal, optional clamp (see below) */
  CK_NIB,        /* uint8_t            <-> decimal, masked to 4 bits on load */
  CK_MAX,
  CK_STR,        /* uint8_t[CFG_STR_LEN] <-> bare scalar */
  CK_BUTTONS,    /* uint16_t pad mask  <-> "BYsSudlrAXLR" letters */
  CK_BSXTIME,    /* uint8_t[12] S-RTC  <-> 14 BCD hex digits */
  CK_SEQ         /* uint8_t[5], 10 nibbles 1..12 <-> "BYsSudlrAXLR" letters in order; a
                    letter outside them or more than 10 = all zero */
} cfg_kind_t;

/* clamp = (max << 4) | replacement, 0 = take whatever the file says.  Every max
   and replacement in use fits in a nibble, and the replacement is not always zero:
   an out-of-range LEDBrightness means "maximum", an out-of-range ShowCovers means
   "the default, on".

   RANGE-CHECKED ON THE long, BOTH WAYS, before anything is narrowed (see cfg_load).
   The file is text and the destination is a uint8_t, so a test made after the
   narrowing has a blind spot on one side: "> max" alone lets -1 through and stores
   255, truncating first lets 256 through because it narrows to 0.  Either way the
   card ships a byte the menu cannot name.  The cfg_clamped and cfg_over golden
   fixtures pin one side each. */
typedef struct {
  const char *key;
  uint16_t    off;    /* offsetof() into cfg_t -- the menu's CFG map, indirectly */
  uint8_t     kind;
  uint8_t     clamp;
} cfg_item_t;

#define CFG_STR_LEN (sizeof(CFG.skin_name))

extern const cfg_item_t cfg_items[];
extern const unsigned cfg_nitems;
extern const char button_names[];
uint8_t cfg_scalar(const cfg_item_t *it, long v);
#endif
