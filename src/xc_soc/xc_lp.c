/* Xeno Crisis on sd2snes, Link Play: a hash of the game state for the lockstep signature.
 *
 * The firmware's message loop runs one logic frame per $11 message from the SNES (case at 0x1000CCF8). Its first
 * instruction pair, "movs r0, #1; bl emit8_wrapper" (the kernel command 1, wait for vblank), is replaced by
 * "bl xc_lp_prefix; nop". Before the frame runs, xc_lp_prefix:
 *   1. hashes the game state as it is now (after the previous frame, with this tick's pads already stored by $12):
 *      FNV-1a over 32-bit words, h = (h ^ w) * 16777619 from 2166136261, of
 *        - the previous frame's hash (a chain: once anything differs between two consoles, every later hash
 *          differs too, so a signature sampled every few ticks still sees it), then
 *        - the HOT ranges (state that changes every frame in play: RNG seed, pads, players, objects), then
 *        - the sweep position, then
 *        - a SWEEP chunk of up to XC_LP_CHUNK_WORDS words that walks through all the game state (.data + .bss minus
 *          what the mixer, the audio upload, the bus layer and the stream builder write; xc_lp_ranges.h), one
 *          chunk per frame, back to the start after the last range;
 *   2. emits, through the game's own 65816 code emitter, a command 4 (sei : jsl $003000 : cli on the SNES) whose
 *      code stores the hash in the BRAM and arms the Link Play tick gate:
 *        php : sep #$20 : pha : lda #h0 : sta $002BAE : ... : lda #h3 : sta $002BB1 : lda #0 : sta $002BAD :
 *        pla : plp : rtl
 *      (long stores: independent of the data bank; 8-bit A saved and restored: independent of the register widths);
 *   3. emits the original first byte (1) and returns, so the frame continues as before.
 *
 * ARMv6-M, no division (the Mk.II core has no divider), and the hash loop only loads (every store is an SRAM write
 * on the Mk.II core).
 *
 * Part of the firmware additions (xc_fw.bin, 0x10F00000): xc_lp_prefix sits at XC_LP_ENTRY (0x10F00800, the section
 * .text.xc_lp_entry, xc_mix.ld), so the LPHK table of xc_fw_header.c can carry the BL to it as a constant word. The
 * sd2snes firmware writes that table only for a game loaded in the Link Play mode (src/xc.c); otherwise nothing
 * calls this code. The state is in xc_fw's .bss, which xc_mix_install / xc_mix_install_mk2 zero at every boot of
 * the soft CPU, before the first $11 (the chain must start the same on both consoles).
 * The hashed ranges: xc_lp_ranges.json (with the reason of every exclusion), read by xc_lp_ranges.py, which writes
 * xc_lp_ranges.h. */
#include <stdint.h>
#include "xc_lp_ranges.h"   /* generated from xc_lp_ranges.json: XC_LP_HOT, XC_LP_SWEEP, counts, XC_LP_CHUNK_WORDS */

#define FNV_OFFSET 2166136261u
#define FNV_PRIME  16777619u

/* ---- the firmware's 65816 code emitter (Xeno Crisis SNES v1.00) ----
 * b = the code builder ({+0 base, +4 size, +8 offset, +12 length}), its pointer in a global. The mk2 table
 * redirects these entry points to xc_emit.S; both versions append the bytes and bump the length. */
#define BUILDER (*(void* volatile*)0x20017644u)
typedef void emit_fn(void* b, uint32_t v);
#define emit8     ((emit_fn*)0x100674A1u)   /* one byte */
#define emit16    ((emit_fn*)0x100674B3u)   /* two bytes, low first */
#define emit_lda8 ((emit_fn*)0x100674D5u)   /* A9 v (lda #v) */

/* the SNES side of the protocol: BRAM cells, seen by the 65816 at $00:2A00-$2BFF */
#define LP_GATE 0x2BADu   /* G: 0 = armed; the NMI door takes a tick only then, and sets it to 1 */
#define LP_HASH 0x2BAEu   /* H: 4 bytes, little endian */

/* sweep position (the next word to hash and its range; zero, anything outside the table or misaligned = the start,
   never followed as a pointer: xc_m0 aligns word loads down) and the previous hash. All zero at boot (.bss): both
   consoles must start the chain the same. */
static struct {
	const uint32_t* cur;
	uint32_t ri;
	uint32_t h;
} st;

/* h over the words [p, e): uint32_t fnv_words(uint32_t h, const uint32_t* p, const uint32_t* e).
 * Load-only; 4 words per LDM (11 instructions for 4 words; the same loop in C at -Os takes 16). */
uint32_t fnv_words(uint32_t h, const uint32_t* p, const uint32_t* e);
__asm__(
	"	.syntax unified\n"
	"	.section .text.fnv_words, \"ax\"\n"
	"	.thumb_func\n"
	"fnv_words:\n"
	"	push {r4, r5, r6, r7, lr}\n"
	"	ldr r7, =16777619\n"            /* FNV_PRIME */
	"	subs r2, r2, #12\n"            /* 4 words left while p < e - 12 */
	"	b 2f\n"
	"1:	ldmia r1!, {r3, r4, r5, r6}\n"
	"	eors r0, r3\n"
	"	muls r0, r7\n"
	"	eors r0, r4\n"
	"	muls r0, r7\n"
	"	eors r0, r5\n"
	"	muls r0, r7\n"
	"	eors r0, r6\n"
	"	muls r0, r7\n"
	"2:	cmp r1, r2\n"
	"	bcc 1b\n"
	"	adds r2, r2, #12\n"
	"	b 4f\n"
	"3:	ldmia r1!, {r3}\n"
	"	eors r0, r3\n"
	"	muls r0, r7\n"
	"4:	cmp r1, r2\n"
	"	bcc 3b\n"
	"	pop {r4, r5, r6, r7, pc}\n"
	"	.pool\n"
	"	.text\n");

static uint32_t hash_state(void)
{
	uint32_t h = (FNV_OFFSET ^ st.h) * FNV_PRIME;   /* the chain */
	for(uint32_t i = 0; i < XC_LP_HOT_N; i++) {
		h = fnv_words(h, XC_LP_HOT[i].start, XC_LP_HOT[i].end);
	}

	uint32_t ri = st.ri;
	const uint32_t* p = st.cur;
	if(ri >= XC_LP_SWEEP_N || p < XC_LP_SWEEP[ri].start || p >= XC_LP_SWEEP[ri].end || ((uint32_t)p & 3)) {
		ri = 0;                              /* zero (the start) or garbage: start over, never follow it */
		p = XC_LP_SWEEP[0].start;
	}
	h = (h ^ (uint32_t)p) * FNV_PRIME;   /* the position: both consoles must be in the same phase */
	uint32_t n = XC_LP_CHUNK_WORDS;
	for(;;) {
		const uint32_t* end = XC_LP_SWEEP[ri].end;
		const uint32_t* e = (uint32_t)(end - p) > n ? p + n : end;
		h = fnv_words(h, p, e);
		n -= (uint32_t)(e - p);
		p = e;
		if(p == end) {
			if(++ri == XC_LP_SWEEP_N) {   /* end of the state: the next frame starts over */
				ri = 0;
				p = XC_LP_SWEEP[0].start;
				break;
			}
			p = XC_LP_SWEEP[ri].start;
		}
		if(!n) {
			break;
		}
	}
	st.cur = p;
	st.ri = ri;
	st.h = h;
	return h;
}

__attribute__((section(".text.xc_lp_entry"), used))
void xc_lp_prefix(void)
{
	uint32_t h = hash_state();
	void* b = BUILDER;
	emit16(b, 0x0804u);                      /* 04: command 4 (sei : jsl $003000 : cli); 08: php */
	emit16(b, 0x20E2u);                      /* sep #$20 */
	emit8(b, 0x48u);                         /* pha */
	for(uint32_t i = 0; i < 4; i++) {
		emit_lda8(b, h & 0xFFu);             /* lda #h_i */
		emit16(b, 0x8Fu | ((LP_HASH + i) & 0xFFu) << 8);   /* sta $00:2BAE+i (long) */
		emit16(b, (LP_HASH + i) >> 8);       /* (address high, bank 0) */
		h >>= 8;
	}
	emit_lda8(b, 0);                         /* lda #0 */
	emit16(b, 0x8Fu | (LP_GATE & 0xFFu) << 8);   /* sta $00:2BAD: arm the gate */
	emit16(b, LP_GATE >> 8);
	emit16(b, 0x2868u);                      /* pla : plp */
	emit16(b, 0x016Bu);                      /* rtl; then the frame's own first byte: 01 (wait for vblank) */
}
