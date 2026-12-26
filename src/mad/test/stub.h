/* What snesamp.c and sort.c need from the firmware, for player.c */
#ifndef STUB_H
#define STUB_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stddef.h>
#include <assert.h>
#include "mad/mp3.h"

#define CONFIG_CPU_FREQUENCY 96000000
#define CLTBL_SIZE 100
#define FPGA_SNESAMP "/sd2snes/fpga_snesamp.bi3"
#define FPGA_TEST_TOKEN 0xa5
#define CREATE_LINKMAP 0xffffffff
#define FA_READ 1
#define AM_HID 2
#define AM_SYS 4
#define AM_DIR 16
#define FR_OK 0
#define MS_TO_TICKS(x) ((x) / 10)
#define time_after(a, b) ((int)(b) - (int)(a) < 0)
#define SNES_RELEASE_RESET_DELAY_US 2
#define QSORT_MAXELEM 2048
#define SORT_STRLEN 255
#define IN_AHBRAM
#define TYPE_PCM 8
#define LED_PANIC_FPGA_DEAD 0
#define SCRATCH_FRAME_BYTES 1044
#define SCRATCH_FRAME(type) ((type*)scratch_frame)
#define SCRATCH_FITS(type, bytes) _Static_assert(sizeof(type) <= (bytes), #type)
#define ovl_forget()
#define SRAM_MENU_ADDR 0xc00000
#define SNESCMD_MCU_PARAM 0x2a04

typedef int FRESULT;
typedef unsigned int UINT, DWORD, tick_t;
typedef char TCHAR;
typedef struct { FILE *f; uint32_t fsize, fptr; DWORD *cltbl; } FIL;
typedef uint16_t WCHAR;
typedef struct { void *d; WCHAR *lfn; uint16_t lfn_idx; } DIR_;
typedef struct { char fname[13]; uint8_t fattrib; char *lfname; UINT lfsize; DWORD fsize, fclust; } FILINFO;
typedef struct { uint8_t mapper_id; uint32_t offset; } snes_romprops_t;
typedef struct { char *modelname, *revname; } hwinfo_t;
typedef struct { uint8_t silent; uint16_t level; uint8_t underruns, dropped; uint32_t played; } pcm_status_t;

enum { SNES_RESET_NONE, SNES_RESET_SHORT, SNES_RESET_LONG };
enum { SNES_CMD_RESET = 0x80, SNES_CMD_RESET_TO_MENU, SNES_CMD_RESET_LOOP_FAIL = 0x88 };

/* DEMCR, DWT_CTRL and DWT_CYCCNT */
extern volatile uint32_t fake_regs[3];

extern FIL file_handle;
extern uint8_t file_buf[512];
extern uint32_t scratch_frame[SCRATCH_FRAME_BYTES / 4];
/* the LPC1756's AHB bank */
extern uint8_t __ahbram_start__[];
#define __get_MSP() ((uintptr_t)__stack)

tick_t getticks(void);
void delay_us(unsigned int), delay_ms(unsigned int);
FRESULT f_open(FIL*, const char*, int), f_close(FIL*), f_read(FIL*, void*, UINT, UINT*);
FRESULT f_open_clust(FIL*, DWORD, DWORD);
FRESULT f_lseek(FIL*, DWORD), f_opendir(DIR_*, const char*), f_readdir(DIR_*, FILINFO*);
FRESULT f_closedir(DIR_*), f_stat(const char*, FILINFO*);
UINT file_readblock(void*, uint32_t, uint16_t);
void sram_writebyte(uint8_t, uint32_t);
uint16_t sram_writeblock(void*, uint32_t, uint16_t), sram_writestrn(void*, uint32_t, uint16_t);
uint16_t sram_readstrn(void*, uint32_t, uint16_t);
void sram_writeshort(uint16_t, uint32_t), sram_writelong(uint32_t, uint32_t);
uint32_t sram_readlong(uint32_t), snescmd_readlong(uint16_t);
uint8_t sram_readbyte(uint32_t);
uint16_t sram_readblock(void*, uint32_t, uint16_t);
void sort_dir(uint32_t, unsigned int), ext_heapsort(uint32_t, unsigned int);
void sort_getstring_for_dirent(char*, uint32_t);
int sort_cmp_elem(const void*, const void*);
void browser_pos_save(const char*), led_panic(uint8_t);
void snes_get_filepath(uint8_t*, uint16_t);
void pcm_write(const int16_t*, unsigned int), pcm_set_rate(uint16_t), pcm_get_status(pcm_status_t*);
void dac_play(void), dac_pause(void), dac_reset(uint16_t), set_msu_status(uint16_t);
uint16_t fpga_status(void), get_msu_track(void);
uint32_t get_msu_offset(void);
uint8_t fpga_test(void), get_hwinfo(hwinfo_t*), get_snes_reset(void), get_snes_reset_state(void);
uint8_t snes_reset_loop(void), snes_get_mcu_cmd(void);
void snes_reset(int), snes_set_mcu_cmd(uint8_t);
void USB_Connect(uint32_t), USB_Release(uint32_t);
uint32_t USB_Hold(void);
#endif
