/* config.yml -> CFG (cfg_load): card overlay code (src/ovl/ovl6.mk), run once per power-on
   before the first menu load.  The table, the defaults and the writer stay resident in cfg.c;
   without the overlay the veneer (ovl/stub6.c) falls back on cfg_load_failed, which keeps
   config.yml from being written for the whole session. */
#include <string.h>
#include "config.h"
#include "uart.h"
#include "fileops.h"
#include "cfg.h"
#include "snes.h"
#include "yaml.h"
#include "rtc.h"
#include "cfgint.h"

extern cfg_t CFG;

/* Gestures the FPGA decodes by exact equality of the pad word (see any core's cheat.v). */
static const uint16_t cfg_reserved_gestures[] = {
  SNES_BUTTON_LRET, SNES_BUTTON_LREX, SNES_BUTTON_LRSA,
  SNES_BUTTON_LRSB, SNES_BUTTON_LRSY, SNES_BUTTON_LRSX
};

static uint8_t cfg_bitcount16(uint16_t v) {
  uint8_t n = 0;
  while(v) { n += v & 1; v >>= 1; }
  return n;
}

/* A combo that is a subset of a reserved gesture opens the menu a frame before that gesture
   completes, leaving the reset to land on an already frozen game. */
static uint16_t cfg_check_menu_combo(uint16_t combo) {
  const char *why = NULL;
  if(!combo) {
    why = "empty";
  } else if(cfg_bitcount16(combo) < CFG_MENU_COMBO_MIN_BUTTONS) {
    why = "too few buttons";
  } else {
    for(unsigned i = 0; i < sizeof(cfg_reserved_gestures)/sizeof(cfg_reserved_gestures[0]); i++) {
      if((cfg_reserved_gestures[i] & combo) == combo) {
        why = "subset of a reserved gesture";
        break;
      }
    }
  }
  if(why) {
    printf("cfg: menu combo %04X rejected (%s), using %04X\n",
           combo, why, CFG_DEFAULT_IGM_BUTTONS);
    return CFG_DEFAULT_IGM_BUTTONS;
  }
  if((CFG.ingame_buttons_savestate   & combo) == combo
  || (CFG.ingame_buttons_loadstate   & combo) == combo
  || (CFG.ingame_buttons_changestate & combo) == combo) {
    printf("cfg: menu combo %04X shadows a savestate combo (menu probe runs first)\n", combo);
  }
  return combo;
}

int cfg_load() {
  int err = 0;
  /* pre-load defaults: a key missing from the file keeps its default (cfg_defaults) */
  cfg_defaults(&CFG);
  yaml_file_open(CFG_FILE, FA_READ);
  if(file_res) {
    err = file_res;
  }
  if(!err) {
    yaml_token_t tok;
    for(unsigned i = 0; i < cfg_nitems; i++) {
      const cfg_item_t *it = &cfg_items[i];
      uint8_t *p = (uint8_t*)&CFG + it->off;
      long v;

      if(!yaml_get_itemvalue(it->key, &tok)) continue;
      switch(it->kind) {
        case CK_STR:
          /* strncpy, NOT strlcpy_nul: the WHOLE cfg_t is blitted into the shared
             BSRAM (cfg_load_to_menu), so a string field's tail travels with the
             struct and the zero padding keeps a longer previous value out of that
             window. */
          strncpy((char*)p, tok.stringvalue, CFG_STR_LEN - 1);
          p[CFG_STR_LEN - 1] = 0;
          break;
        case CK_BUTTONS: {
          uint16_t bits = cfg_buttons_string2bits(tok.stringvalue);
          memcpy(p, &bits, sizeof(bits));
          break;
        }
        case CK_BSXTIME:
          {
          /* Hex digits, by shifting: strtoll(..., 16) pulled the 64-bit division routines
             into the image.  What strtoll took is still taken: leading white space, an
             optional sign, an optional "0x", digits up to the first non-hex character,
             and a value that saturates (at LLONG_MAX, as strtoll) instead of wrapping.
             A minus reads as 0: no negative time means anything.
             The value only reaches the clock as a real date -- the 14 low digits all
             decimal and the month 01..12 -- because bcdtime2srtctime() copies a month of
             up to 165 as is and the menu's clock editor indexes its month table with that
             byte.  Anything else (0, a minus, a saturated value, a stray A-F digit) keeps
             the default the struct already holds. */
          uint64_t v = 0, t;
          const char *h = tok.stringvalue;
          unsigned d;
          int neg;
          while(*h == ' ' || (unsigned)(*h - '\t') <= (unsigned)('\r' - '\t')) h++;
          neg = (*h == '-');
          if(neg || *h == '+') h++;
          if(h[0] == '0' && (h[1] | 0x20) == 'x') h += 2;
          for(; ; h++) {
            d = (unsigned)*h - '0';
            if(d > 9) { d = ((unsigned)*h | 0x20) - 'a'; if(d > 5) break; d += 10; }
            v = (v >> 59) ? 0x7fffffffffffffffULL : (v << 4) | d;
          }
          if(neg) v = 0;
          for(t = v, d = 0; d < 14 && (t & 0xf) <= 9; d++, t >>= 4);
          d = (d == 14) ? (unsigned)(v >> 32) & 0xff : 0;     /* BCD month */
          if(d - 1 < 0x12) bcdtime2srtctime(v, p);
          }
          break;
        case CK_SEQ: {
          const char *s = tok.stringvalue;
          unsigned i;
          memset(p, 0, 5);
          for(i = 0; s[i]; i++) {
            const char *c = strchr(button_names, s[i]);
            if(i >= 10 || !c) {           /* not a button, or an 11th: no code at all */
              memset(p, 0, 5);
              break;
            }
            p[i >> 1] |= (uint8_t)((c - button_names + 1) << ((i & 1) ? 0 : 4));
          }
          break;
        }
        default:
          /* Numeric and boolean scalars.  The type check is MANDATORY: one token is
             reused for every key and yaml_detect_value fills only the field matching
             the type it detected, so reading the other one picks up a stale value from
             an earlier key.  A number on a boolean key (and vice versa) is accepted --
             non-zero is true, true is one -- anything else keeps the default. */
          if(tok.type == YAML_BOOL)      v = tok.boolvalue ? 1 : 0;
          else if(tok.type == YAML_LONG) v = tok.longvalue;
          else break;
          *p = cfg_scalar(it, v);
          break;
      }
    }
  }
  yaml_file_close();
  CFG.ingame_buttons_menu = cfg_check_menu_combo(CFG.ingame_buttons_menu);
  return err;
}
