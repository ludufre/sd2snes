#ifndef MSU1_H
#define MSU1_H

#include <stdint.h>

#ifdef DEBUG_MSU1
#define DBG_MSU1
#else
#define DBG_MSU1 while(0)
#endif

#define MSU_FPGA_STATUS_SD_DMA_BUSY  (0x8000)
#define MSU_FPGA_STATUS_DAC_READ_MSB (0x4000)
#define MSU_FPGA_STATUS_MSU_READ_MSB (0x2000)
#define MSU_FPGA_STATUS_AUDIO_START  (0x40)
#define MSU_FPGA_STATUS_DATA_START   (0x20)
#define MSU_FPGA_STATUS_CTRL_START   (0x01)

#define MSU_FPGA_STATUS_CTRL_RESUME_FLAG_BIT (0x8)
#define MSU_FPGA_STATUS_CTRL_REPEAT_FLAG_BIT (0x4)
#define MSU_FPGA_STATUS_CTRL_PLAY_FLAG_BIT   (0x2)

#define MSU_INT_STATUS_SET_CTRL_PENDING    (0x0001)
#define MSU_SNES_STATUS_SET_AUDIO_PLAY     (0x0002)
#define MSU_SNES_STATUS_SET_AUDIO_REPEAT   (0x0004)
#define MSU_SNES_STATUS_SET_AUDIO_ERROR    (0x0008)
#define MSU_SNES_STATUS_SET_DATA_BUSY      (0x0010)
#define MSU_SNES_STATUS_SET_AUDIO_BUSY     (0x0020)
#define MSU_INT_STATUS_CLEAR_CTRL_PENDING  (0x0100)
#define MSU_SNES_STATUS_CLEAR_AUDIO_PLAY   (0x0200)
#define MSU_SNES_STATUS_CLEAR_AUDIO_REPEAT (0x0400)
#define MSU_SNES_STATUS_CLEAR_AUDIO_ERROR  (0x0800)
#define MSU_SNES_STATUS_CLEAR_DATA_BUSY    (0x1000)
#define MSU_SNES_STATUS_CLEAR_AUDIO_BUSY   (0x2000)

#define MSU_DAC_BUFSIZE	(2048)
#define MSU_DATA_BUFSIZE (16384)

#define MSU_PCM_OFFSET_WAVEDATA  (8L)
#define MSU_PCM_OFFSET_LOOPPOINT (4L)

int msu1_check(uint8_t*);
/* The MSU-1 pack the next load of a ROM plays when it is not the one next to the ROM:
   base path in PSRAM at SRAM_MSU_PACK_ADDR, msu_pack_key = msu_pack_hash(ROM path), 0 =
   none (see msu1.c).  The base is at most MSU_PACK_BASE_MAX characters, which leaves room
   for "-65535.pcm" in a 256-byte path. */
#define MSU_PACK_BASE_MAX (240)
extern uint32_t msu_pack_key;
uint32_t msu_pack_hash(const char *path);
int msu1_loop(void);
void msu1_intro(void);   /* the menu's power-on intro (SNES_CMD_INTRO_MSU) */
void msu1_audio_service(void);
void msu_dac_hold(void);      /* pause the DAC around a blocking op (no-op if idle) */
void msu_dac_release(void);   /* resume it (no-op if idle) */

/* Menu navigation sound effects via the MSU-1 DAC, one-shot (see msu1.c). */
int menu_sfx_play(const char *filename); /* play one MSU-1 PCM once; silent if absent/bad (0) */
int  ra_sfx_preview(uint8_t n);            /* netblk.c: Settings' preview of RetroAchievements unlock sound n (1..4), once, as a clip's sound is played; 1 = it plays */
void ra_sfx_preview_end(void);             /* ... stopped (or played out): the DAC back to the menu's effects */
void menu_sfx_pump(void);                 /* top up the DAC; call from menu-owning loops */
void menu_sfx_stop(void);                 /* pause + close (keeps FEAT_MSU1 for instant retrigger) */
void menu_sfx_shutdown(void);             /* stop + drop FEAT_MSU1 (game load / console reset) */
int  menu_sfx_active(void);               /* nonzero while an effect is playing */
void menu_sfx_silence(void);              /* drain the DAC ring after a SNES reset (see msu1.c) */
void menu_sfx_forget(void);               /* drop the PSRAM preload cache + rewind its allocator */
void menu_sfx_window(uint32_t base);      /* move the cache window (the tour: SRAM_ONB_SFX_ADDR) + forget */
int  game_sfx_play(const char *filename, int first); /* the same one-shot in a game (feature bits untouched); 0 = no such effect */
extern const char *const menu_sfx_files[5];          /* the menu's four effects by the SFX mailbox's numbers 1..4, and the invitation's (netblk.c) */
#define MENU_SFX_INVITE 4

/* Looping background music via the same DAC (FMV info-screen audio): like menu_sfx but
   no one-shot deadline -- loops the whole clip from sample 0 until menu_music_stop. Shares
   the DAC, so the caller suppresses nav SFX while it plays (snes.c). Pumped by the same
   menu_sfx_pump(). */
int  menu_music_play(const char *filename); /* .pcm or .qoa: 0xA0 playing / 0x01 open-fail / 0x02 bad */
void menu_music_stop(void);
void menu_music_work(void);               /* decode a QOA clip ahead; idle menu loop only */
int  menu_music_active(void);             /* nonzero while a looping clip is playing */
void menu_music_lock(int locked);         /* claim the DAC: the FMV stop paths leave it alone */
int  menu_music_locked(void);             /* nonzero while somebody holds that claim */
uint32_t menu_music_samples(void);        /* DAC samples since loop start (FMV frame clock) */
void menu_music_pause(int paused);        /* freeze/unfreeze the DAC, keeping the clip open */
uint32_t menu_music_tell(void);           /* byte read position in the clip (progress display) */
uint32_t menu_music_size(void);           /* clip size in bytes, header included */
void menu_music_noloop(int on);           /* play the .pcm once: stop at EOF, no loop point */
int  menu_music_ended(void);              /* nonzero once a noloop clip played out */
int  menu_music_seek(uint32_t pos);       /* .pcm: refill the DAC from body byte pos; 0 = failed */
/* An endless PCM source (the NSF player module): fills pcm with frames stereo s16 frames, returns
   how many it wrote (always all of them for the NSF player).  ctx is handed back as given. */
typedef unsigned (*menu_music_gen_fn)(void *ctx, int16_t *pcm, unsigned frames);
int  menu_music_play_gen(menu_music_gen_fn gen, void *ctx, uint32_t ring); /* ring: PSRAM bytes from SRAM_ROM_ADDR */
uint32_t menu_music_gen_played(void);     /* bytes the DAC played since menu_music_play_gen */
/* An endless ring written from outside the firmware (the internet radio, radio.h) */
int  menu_music_play_ext(uint32_t base, uint32_t ring, uint32_t lead_ms, uint32_t resume_ms, int in_game);  /* ring: run bytes at base, a power of two */
void menu_music_ext_hold(int on);         /* hold that ring's DAC around a long blocking op (no-op without one) */
int  menu_music_ext_fmt(int mono);        /* stereo/mono ring, before the DAC starts; returns what is in force */
void menu_music_ext_feed(uint32_t wr);    /* the writer's count of run bytes written */
uint32_t menu_music_ext_level(uint8_t *st); /* run bytes buffered; *st bit 0 started, bit 1 held, bit 2 still ours */
/* How fast the fetcher primes the DAC after each (re)start (radio.h, RADIO_DIAG), us */
typedef struct {
  uint16_t kicks, samples, prime_us, gap_us, prime_min_us, prime_max_us, gap_max_us, probes;
  uint8_t  fmt;
} menu_music_diag_t;
void menu_music_diag(menu_music_diag_t *d); /* the counters since menu_music_play_ext */
int  menu_music_probe(void);              /* restart an outside ring's fetcher where the DAC is (diagnostics) */

uint8_t msu_readbyte(uint16_t addr);
uint16_t msu_readshort(uint16_t addr);
uint32_t msu_readlong(uint16_t addr);
uint16_t msu_readblock(void* buf, uint16_t addr, uint16_t size);
uint16_t msu_readstrn(void* buf, uint16_t addr, uint16_t size);
void msu_readlongblock(uint32_t* buf, uint16_t addr, uint16_t count);
	
#endif
