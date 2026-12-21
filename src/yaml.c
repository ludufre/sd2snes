#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <ctype.h>

#include "config.h"
#include "yaml.h"
#include "ff.h"
#include "fileops.h"
#include "uart.h"

yaml_state_t ystate;

void yaml_file_open(char *filename, uint8_t ff_flags) {
  if(ystate.flags & YAML_FLAG_FILE_OPEN) {
    printf("yaml_file_open: there is already a yaml file open!\n");
    return;
  }
  file_open((uint8_t*)filename, ff_flags);
  if(file_res) return;
  ystate.flags = YAML_FLAG_FILE_OPEN | YAML_FLAG_BUF_EMPTY;
  ystate.ff_flags = ff_flags;
  ystate.depth = 0;
  ystate.parent_offset = 0;
  ystate.line[0] = 0;
  ystate.state = YAML_PSTATE_NONE;
  ystate.delim = YAML_DELIM_NONE;
  ystate.line_offset = 0;
  ystate.watch = NULL;
  ystate.seen = 0;
}

void yaml_file_close() {
  file_close();
  ystate.flags &= ~YAML_FLAG_FILE_OPEN;
}

void yaml_puts_escaped(FIL *fp, const char *s) {
  char one[2];
  if(!fp || !s) return;
  one[1] = 0;
  while(*s) {
    if(*s == '"') {
      f_puts("&quot;", fp);
    } else if(*s == '&') {
      f_puts("&amp;", fp);
    } else {
      one[0] = *s;
      f_puts(one, fp);
    }
    s++;
  }
}

void yaml_decode_entities(char *s) {
  char *r, *w;
  if(!s) return;
  r = w = s;
  while(*r) {
    if(*r == '&') {
      if(!strncmp(r, "&quot;", 6)) { *w++ = '"';  r += 6; continue; }
      if(!strncmp(r, "&amp;",  5)) { *w++ = '&';  r += 5; continue; }
      if(!strncmp(r, "&apos;", 6)) { *w++ = '\''; r += 6; continue; }
      if(!strncmp(r, "&lt;",   4)) { *w++ = '<';  r += 4; continue; }
      if(!strncmp(r, "&gt;",   4)) { *w++ = '>';  r += 4; continue; }
    }
    *w++ = *r++;
  }
  *w = 0;
}

static yaml_token_type yaml_detect_value(char **token, yaml_token_t *tok) {
  yaml_token_type type = YAML_UNKNOWN;
  /* as a default, copy the token literal value to stringvalue */
  strncpy(tok->stringvalue, *token, YAML_BUFLEN);
  tok->stringvalue[YAML_BUFLEN] = 0;
  if (**token == '"') {
    /* String value: discard quotes */
    (*token)++;
    for(int i=0; (*token)[i]; i++) {
      if((*token)[i] == '"') {
        (*token)[i] = 0;
        break;
      }
    }
    type = YAML_STRING;
    strncpy(tok->stringvalue, *token, YAML_BUFLEN);
    tok->stringvalue[YAML_BUFLEN] = 0;
  } else if (   !strcasecmp(*token, "true")
             || !strcasecmp(*token, "yes")
             || !strcasecmp(*token, "on")
             || !strcasecmp(*token, "y")) {
    type = YAML_BOOL;
    tok->boolvalue = true;
  } else if (   !strcasecmp(*token, "false")
             || !strcasecmp(*token, "no")
             || !strcasecmp(*token, "off")
             || !strcasecmp(*token, "n")) {
    type = YAML_BOOL;
    tok->boolvalue = false;
  } else {
    char *endptr;
    long longvalue;
    longvalue = strtol(*token, &endptr, 0);
    if(*endptr == 0) {
      tok->longvalue = longvalue;
      type = YAML_LONG;
    }
  }
  return type;
}

/* read next token sequentially */
int yaml_get_next(yaml_token_t *tok) {
  static char *tokline = NULL, *line = NULL, *token = NULL;
  uint8_t repeat = 0;
  static int indent = 0;
  int len = 0;

  yaml_token_type type;
  do {
    DBG_YAML printf("yaml flags = %02x\n", ystate.flags);
    repeat = 0;
    if (ystate.flags & YAML_FLAG_REWIND_LINE) {
      tokline = line;
    } else if (ystate.flags & YAML_FLAG_REWIND_TOKEN) {
      tokline = token;
    } else if(ystate.flags & YAML_FLAG_BUF_EMPTY) {
      DBG_YAML printf("refilling line buffer... ");
      ystate.line_offset = f_tell(&file_handle);
      line = f_gets(ystate.line, YAML_BUFLEN, &file_handle);
      if(line && *line == '#' && strncmp(line, YAML_GG_COMMENT, sizeof(YAML_GG_COMMENT) - 1)) ystate.seen |= YAML_SEEN_COMMENT;
      /* truncate comments */
      if(line && *line) {
        char *ptr = line;
        int dblquote = 0;
        int quote = 0;
        while(*ptr) {
          if(*ptr == '#' && !dblquote && !quote) {
            /* TODO check for escaping (\#) */
            DBG_YAML printf("truncating comment '%s' from line '%s'\n", ptr, line);
            *ptr-- = 0;
            /* also truncate leading whitespaces up to the # sign so we don't
               strtokenize dummy whitespaces between last strtok token and # sign */
            while(isspace((unsigned char)*ptr) && ptr >= line) {
              *ptr-- = 0;
            }
            DBG_YAML printf("truncation result: '%s'\n", line);
            break;
          }
          if(*ptr == '\'') {
            quote ^= 1;
          }
          if(*ptr == '\"') {
            dblquote ^= 1;
          }
          ptr++;
        }
      }
      tokline = line;
      DBG_YAML printf("line = %p f_eof=%d f_error=%d\n", line, f_eof(&file_handle), f_error(&file_handle));
    }
    if(line) {
      ystate.flags &= ~YAML_FLAG_BUF_EMPTY;
      /* measure indentation on new line */
      if(tokline) {
        for(indent=0; line[indent] == ' '; indent++);
      }
      token = strtok(tokline, ystate.delim);
      tokline = NULL;
      if(token == NULL && !(ystate.flags & (YAML_FLAG_REWIND_LINE | YAML_FLAG_REWIND_TOKEN))) {
        repeat = 1; /* end of line, read next line */
        ystate.flags |= YAML_FLAG_BUF_EMPTY;
      }
      /* trim leading spaces */
      while(token && (*token == ' ')) {
        token++;
      }
      /* skip comments */
      if(token && *token == '#') {
        DBG_YAML printf("skipping comment line: %s\n", token);
        repeat = 1;
      }
    }
  } while (repeat);
  if(line == NULL) {
    return 0;
  }

  ystate.flags &= ~(YAML_FLAG_REWIND_LINE | YAML_FLAG_REWIND_TOKEN);

  type = YAML_UNKNOWN;
  DBG_YAML printf("indent: %d; state.depth: %d; token: %s; pstate: %d -> ", indent, ystate.depth, token, ystate.state);
  switch (ystate.state) {
    case YAML_PSTATE_NONE:
      if(!strncmp(token, "---", 3)) {
        type = YAML_DOC_START;
        ystate.delim = YAML_DELIM_KEY;
        ystate.state = YAML_PSTATE_KEY;
      }
      break;
    case YAML_PSTATE_KEY:
      if(!strncmp(token, "- ", 2)) {
        /* use "bullet" as item start marker, emit ITEM_START type */
        ystate.parent_offset = ystate.line_offset + 2;
        /* eat bullet so it doesn't get re-tokenized after REWIND_LINE */
        while(*token == ' ' || *token == '-') {
          *token = ' ';
          token++;
        }
        /* HACK restore delimiter so strtok can work with the whole line again */
        size_t tl = strlen(token);
        if(tl && (token + tl) < (ystate.line + YAML_BUFLEN)) token[tl] = ':';
        ystate.flags |= YAML_FLAG_REWIND_LINE;
        type = YAML_ITEM_START;
        ystate.state = YAML_PSTATE_KEY;
        DBG_YAML printf("Item start! line_offset=%ld  parent_offset=%ld\n", ystate.line_offset, ystate.parent_offset);
      } else if(!strncmp(token, "...", 3)) {
        type = YAML_DOC_END;
        ystate.delim = YAML_DELIM_NONE;
        ystate.state = YAML_PSTATE_NONE;
      } else {
        type = YAML_KEY;
        ystate.delim = YAML_DELIM_VALUE;
        ystate.state = YAML_PSTATE_VALUE;
        ystate.depth = indent;
        strncpy(tok->stringvalue, token, YAML_BUFLEN);
        tok->stringvalue[YAML_BUFLEN] = 0;
      }
      break;
    case YAML_PSTATE_VALUE:
      ystate.delim = YAML_DELIM_KEY;
      ystate.state = YAML_PSTATE_KEY;
      if(!strncmp(token, "- ", 2)) {
        if(indent >= ystate.depth) {
          type = YAML_LIST_START;
          ystate.delim = YAML_DELIM_VALUE;
          ystate.state = YAML_PSTATE_LIST_MULTILINE;
          ystate.flags |= YAML_FLAG_REWIND_LINE;
          ystate.depth = indent;
        } else {
        /* this isn't a list item anymore, re-run state machine on this line */
          ystate.flags |= YAML_FLAG_REWIND_LINE;
          ystate.delim = YAML_DELIM_KEY;
          ystate.state = YAML_PSTATE_KEY;
          type = YAML_NONE;
        }
      } else if(*token == '[') {
        /* go to sub state */
        type = YAML_LIST_START;
        ystate.delim = YAML_DELIM_LIST_INLINE;
        ystate.state = YAML_PSTATE_LIST_INLINE;
        ystate.flags |= YAML_FLAG_REWIND_TOKEN;
      } else {
        type = yaml_detect_value(&token, tok);
      }
      break;
    case YAML_PSTATE_LIST_MULTILINE:
      /* strip enumeration sign */
      if(!strncmp(token, "- ", 2) && indent == ystate.depth) {
        while(*token == ' ' || *token == '-') token++;
        type = yaml_detect_value(&token, tok);
      } else {
      /* this isn't a list item anymore, re-run state machine on this line */
        ystate.flags |= YAML_FLAG_REWIND_LINE;
        ystate.delim = YAML_DELIM_KEY;
        ystate.state = YAML_PSTATE_KEY;
        type = YAML_LIST_END;
      }
      break;
    case YAML_PSTATE_LIST_INLINE:
      len = strlen(token)-1;
      if(token[len] == ']') {
        token[len--] = 0;
        while(len && token[len] == ' ') {
          token[len] = 0;
          len--;
        }
        ystate.state = YAML_PSTATE_LIST_INLINE_END;
        ystate.delim = YAML_DELIM_KEY;
        ystate.flags |= YAML_FLAG_REWIND_TOKEN;
      }
      type = yaml_detect_value(&token, tok);
      break;
    case YAML_PSTATE_LIST_INLINE_END:
      ystate.state = YAML_PSTATE_KEY;
      type = YAML_LIST_END;
      break;
  }
  DBG_YAML printf("%d; token: %s (type: %d intval: %ld)\n", ystate.state, token, type, tok->longvalue);
  tok->type = type;
  return 1;
}

/* Core token search.  Uses a SINGLE candidate buffer.  This matters: a
   yaml_token_t is ~272 bytes and the cheat loader's call chain runs on the
   LPC1756's tiny (~1976-byte) stack -- the old code allocated a throwaway
   "spec" yaml_token_t in BOTH yaml_next_item and yaml_get_value purely to carry
   a type/key into the search, doubling the token buffers on the stack and
   overflowing into .bss (cheat menu hung).  Here the spec is passed as scalars
   and only the one candidate buffer lives on the stack.
   Matches the next token of `type`; for KEY/STRING an optional `keystr`
   (NULL or "" = match any name).  Writes the match into `out` if out != NULL. */
static void yaml_seek(uint32_t offset);
static int yaml_search_core(yaml_token_type type, const char *keystr,
                            yaml_scope scope, yaml_token_t *out) {
  yaml_token_t cand;
  int found = 0;
  uint32_t item = ystate.parent_offset;
  while(!found && yaml_get_next(&cand)) {
    if(scope == YAML_SCOPE_ITEM && cand.type == YAML_ITEM_START) {
      /* The key is not in this item.  Stay in it: the bullet that was just read moved
         parent_offset to the NEXT item, so the following lookup searched that one and
         yaml_next_item skipped it (a cheat or a patch override without one optional
         key ate the entry after it).  Read the bullet's line again next time. */
      yaml_seek(ystate.line_offset);
      ystate.state = YAML_PSTATE_KEY;
      ystate.delim = YAML_DELIM_KEY;
      ystate.parent_offset = item;
      break;
    }
    if(cand.type == YAML_KEY && ystate.watch && !strcasecmp(ystate.watch, cand.stringvalue)) {
      ystate.seen |= YAML_SEEN_KEY;
    }
    if(cand.type == type) {
      if(type == YAML_KEY || type == YAML_STRING) {
        if(!keystr || !keystr[0] || !strcasecmp(keystr, cand.stringvalue)) {
          found = 1;
        }
      } else {
        found = 1;
      }
    }
    if(found && out) *out = cand;
  }
  return found;
}

/* search for next token with given properties (tok = spec in / match out) */
int yaml_search_next(yaml_token_t *tok, yaml_scope scope) {
  const char *key = (tok->type == YAML_KEY || tok->type == YAML_STRING)
                  ? tok->stringvalue : NULL;
  return yaml_search_core(tok->type, key, scope, tok);
}

static void yaml_seek(uint32_t offset) {
  ystate.depth = 0;
  ystate.flags |= YAML_FLAG_BUF_EMPTY;
  ystate.flags &= ~(YAML_FLAG_REWIND_LINE | YAML_FLAG_REWIND_TOKEN);
  ystate.line[0] = 0;
  f_lseek(&file_handle, offset);
}

/* go back to head of file */
void yaml_rewind() {
  DBG_YAML printf("rewinding file (offset: 0)\n");
  yaml_seek(0);
  ystate.parent_offset = 0;
  ystate.state = YAML_PSTATE_NONE;
  ystate.delim = YAML_DELIM_NONE;
}

/* go to after last occurrence of "^- " */
void yaml_rewind_item() {
  DBG_YAML printf("rewinding item (offset: %ld)\n", ystate.parent_offset);
  if(ystate.parent_offset) {
    yaml_seek(ystate.parent_offset);
    ystate.state = YAML_PSTATE_KEY;
    ystate.delim = YAML_DELIM_KEY;
  } else {
    /* rewind entire file when not within item */
    yaml_rewind();
  }
}

/* search for next item start ("^- ") */
int yaml_next_item() {
  return yaml_search_core(YAML_ITEM_START, NULL, YAML_SCOPE_GLOBAL, NULL);
}

/* retrieve value of a given key (returns next hit) */
int yaml_get_value(const char *key, yaml_token_t *tok, yaml_scope scope) {
  int found;
  /* always search whole item */
  if(scope == YAML_SCOPE_ITEM) {
    yaml_rewind_item();
  }
  /* look for the key (no throwaway spec token -- pass the key as a scalar) */
  found = yaml_search_core(YAML_KEY, key, scope, NULL);
  /* now move to value */
  if(found) {
    found = yaml_get_next(tok);
  }
  return found;
}

int yaml_get_itemvalue(const char *key, yaml_token_t *tok) {
  return yaml_get_value(key, tok, YAML_SCOPE_ITEM);
}

void yaml_watch_key(const char *key) {
  ystate.watch = key;
  ystate.seen = 0;
}

uint8_t yaml_peek_seen(void) {
  return ystate.seen;
}

uint8_t yaml_take_seen(void) {
  uint8_t seen = ystate.seen;
  ystate.seen = 0;
  return seen;
}

uint32_t yaml_item_offset(void) {
  return ystate.parent_offset - 2;
}

void yaml_enter_item(uint32_t offset) {
  ystate.parent_offset = offset + 2;
}
