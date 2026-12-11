/* Card overlays -- see ovl.h */
#include "config.h"
#include "ff.h"
#include "crc32.h"
#include "module.h"
#include "ovl.h"

#ifdef CONFIG_MK3_STM32
#define OVL_SFX   "stm"
#elif defined(CONFIG_MK2)
#define OVL_SFX   "img"
#else
#define OVL_SFX   "im3"
#endif
/* the end of the module block (module.c MOD_END); a host test passes its own */
#ifndef OVL_END
#ifdef CONFIG_MK3_STM32
extern uint8_t __ahbram_end__[];
#define OVL_END   ((uintptr_t)__ahbram_end__)
#else
#define OVL_END   ((uintptr_t)0x20080000UL)
#endif
#endif

_Static_assert(sizeof(FIL) + 8 <= OVL_FIL_RESERVE, "ovl: the loader's FIL outgrew OVL_FIL_RESERVE");
#define OVL_FIL   ((FIL *)((OVL_END - sizeof(FIL)) & ~(uintptr_t)7))

/* genhdr writes the image CRC at fwhdr + 12 after the link: read it from flash, not
   from what the compiler saw (a zero-filled const) */
extern const char fwhdr[];
#define OVL_BUILD (*(volatile const uint32_t *)(void *)(fwhdr + 12))

/* bit N-1 = overlay N is built (has sources): the Makefile's, from src/ovl/ovl<N>.mk */
#ifndef OVL_BUILT
#error "ovl: OVL_BUILT not defined (src/Makefile passes it)"
#endif
_Static_assert((OVL_BUILT) > 0 && (OVL_BUILT) < (1 << OVL_MAX), "ovl: OVL_BUILT out of range");

static uint8_t ovl_cur;
/* why each overlay's file was last refused (0 = not refused): kept until ovl_recheck (menu
   load), so a missing or stale file is read once per menu load, not at every veneer call */
static uint8_t ovl_fail[OVL_MAX];
uint8_t ovl_depth;
uint8_t ovl_err;
/* one name for every overlay: the digit is the id */
#define OVL_DIGIT  12                    /* "/sd2snes/ovl" */
static char ovl_path[] = "/sd2snes/ovl0." OVL_SFX;

const char *ovl_file(uint8_t id)
{
  ovl_path[OVL_DIGIT] = '0' + id;
  return ovl_path;
}

#ifdef OVL_TIMING
/* Load timing probe (measurement build, make OVL_TIMING=1): DWT cycles of the last load from
   the card, published at SRAM_OVL_TIMING_ADDR by ovl_timing_tick (module_idle, i.e. every pass
   of the menu loop and of both game loops) for USB.  Words: [0] f_open + f_read, [1] the CRC,
   [2] the whole load (ovl_ensure entry to its answer), [3] bits 0..15 loads read from the card,
   16..23 of them refused (missing, short, CRC, magic, build), 24..31 the id last asked for. */
#include "memory.h"
#define DEMCR    (*(volatile uint32_t *)0xe000edfcUL)
#define DWT_CTRL (*(volatile uint32_t *)0xe0001000UL)
#define DWT_CYC  (*(volatile uint32_t *)0xe0001004UL)
static uint32_t ovl_tm[4];
static uint8_t ovl_tm_dirty;
static int ovl_tm_end(int ok, uint32_t t0)
{
  ovl_tm[2] = DWT_CYC - t0;
  if(!ok) ovl_tm[3] += 1UL << 16;
  ovl_tm_dirty = 1;
  return ok;
}
#define TM_START()   uint32_t t0, t1; DEMCR |= 1UL << 24; DWT_CTRL |= 1; t0 = DWT_CYC; \
                     ovl_tm[3] = ((ovl_tm[3] + 1) & 0x00ffffffUL) | ((uint32_t)id << 24)
#define TM_RET(ok)   return ovl_tm_end((ok), t0)
#define TM_MARK(k)   do { t1 = DWT_CYC; ovl_tm[k] = t1 - t0; } while(0)
#define TM_SINCE(k)  do { ovl_tm[k] = DWT_CYC - t1; } while(0)

void ovl_timing_tick(void)
{
  if(!ovl_tm_dirty) return;
  ovl_tm_dirty = 0;
  sram_writeblock(ovl_tm, SRAM_OVL_TIMING_ADDR, sizeof(ovl_tm));
}
#else
#define TM_START()   do {} while(0)
#define TM_RET(ok)   return (ok)
#define TM_MARK(k)   do {} while(0)
#define TM_SINCE(k)  do {} while(0)
#endif

void ovl_forget(void)
{
  ovl_cur = 0;
}

void ovl_recheck(void)
{
  ovl_cur = 0;
  for(uint8_t i = 0; i < OVL_MAX; i++) ovl_fail[i] = 0;
}

/* forget one overlay's refusal: a user action that cannot run without it (a game load) reads
   the card again, so a file put back after the menu load (Link, Web Manager) is found */
void ovl_retry(uint8_t id)
{
  if(id && id <= OVL_MAX) ovl_fail[id - 1] = 0;
}

/* a refusal from the card: remembered with its reason (ovl_err) */
#define OVL_REFUSE() do { ovl_fail[id - 1] = ovl_err; TM_RET(0); } while(0)

/* Read overlay id's file: whole into the block (dst = the block: header, size, CRC and build
   checked) or only its header into dst (the menu load's check: magic, build and the size the
   header gives against the file's, nothing of the block written).  noinline: the build finds
   every way into an overlay by the calls to this (ovlreach.py). */
static int __attribute__((noinline)) ovl_read(uint8_t id, uint8_t *dst)
{
  uint8_t *img = (uint8_t *)ptrcache;
  const ovl_hdr_t *h = (const ovl_hdr_t *)dst;
  uint32_t crc = crc32_init(), size, i, n;
  UINT br = 0;
  if(!id || id > OVL_MAX || !((OVL_BUILT >> (id - 1)) & 1))
    return 0;                       /* (0 is also ovl_cur's "nothing loaded") */
  if(ovl_cur == id) return 1;
  /* overlay code is running (it would be overwritten), or a module owns the block (a menu
     module, or this call comes from inside a module); a session module in a game sits at the
     top of the block and leaves the room under it (module_top, checked below) */
  if(ovl_depth || module_live()) return 0;
  if(ovl_fail[id - 1]) {            /* refused since the menu load: not read again */
    ovl_err = ovl_fail[id - 1];
    return 0;
  }
  TM_START();
  if(dst == img) {
    /* forget the module image: it is about to be overwritten (not a session module's, at the
       top of the block: the image has to end under it) */
    if(module_top() == UINTPTR_MAX) module_gate(0);
    ovl_cur = 0;
  }
  ovl_err = OVL_ERR_MISSING;
  if(f_open(OVL_FIL, ovl_file(id), FA_READ) != FR_OK) OVL_REFUSE();
  ovl_err = OVL_ERR_REFUSED;
  size = f_size(OVL_FIL);
  n = dst == img ? size : sizeof(*h);
  if(dst == img && (uintptr_t)img + size > module_top()) {
    f_close(OVL_FIL);
    TM_RET(0);
  }
  if(size < sizeof(*h) || size > (uintptr_t)OVL_FIL - (uintptr_t)img
     || f_read(OVL_FIL, dst, n, &br) != FR_OK || br != n) {
    f_close(OVL_FIL);
    OVL_REFUSE();
  }
  f_close(OVL_FIL);
  TM_MARK(0);
  if(h->magic != OVL_MAGIC(id) || h->build != OVL_BUILD || h->size != size)
    OVL_REFUSE();
  if(dst != img) TM_RET(1);         /* the header is right: the CRC waits for the first use */
  for(i = 0; i < size; i++)
    crc = crc32_update(crc, (i >= 12 && i < 16) ? 0 : img[i]);   /* the crc field reads as 0 */
  TM_SINCE(1);
  if(crc32_finalize(crc) != h->crc)
    OVL_REFUSE();
  ovl_cur = id;
  ovl_err = 0;
  TM_RET(1);
}

int ovl_ensure(uint8_t id)
{
  return ovl_read(id, (uint8_t *)ptrcache);
}

uint8_t ovl_check(void)
{
  ovl_hdr_t h;
  for(uint8_t id = 1; id <= OVL_MAX; id++)
    if(((OVL_BUILT >> (id - 1)) & 1) && !ovl_read(id, (uint8_t *)&h)) return id;
  ovl_err = 0;
  return 0;
}
