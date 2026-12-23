/* sd2snes - SD card based universal cartridge for the SNES
   Copyright (C) 2009-2010 Maximilian Rehkopf <otakon@gmx.net>
   AVR firmware portion

   Inspired by and based on code from sd2iec, written by Ingo Korb et al.
   See sdcard.c|h, config.h.

   FAT file system access based on code by ChaN, Jim Brain, Ingo Korb,
   see ff.c|h.

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; version 2 of the License only.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program; if not, write to the Free Software
   Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA

   usbinterface.c: usb packet interface handler
*/

#include <string.h>
#include <libgen.h>
#include <stdlib.h>
#include "bits.h"
#include "config.h"
#include "version.h"
#include "uart.h"
#include "snes.h"
#include "memory.h"
#include "msu1.h"
#include "fileops.h"
#include "ff.h"
#include "led.h"
#include "smc.h"
#include "timer.h"
#include "cli.h"
#include "fpga.h"
#include "fpga_spi.h"
#include "usbinterface.h"
#include "usbhw.h"
#include "rtc.h"
#include "cfg.h"
#include "cdcuser.h"
#include "cheat.h"
#include "yaml.h"
#include "wdiag.h"
#include "netblk.h"
#include "filecrc.h"
#include "xc.h"

static inline void __DMB2(void) { asm volatile ("dmb" ::: "memory"); }

#define MAX_STRING_LENGTH 255

// Operations are composed of a request->response packet interface.
// Each packet it composed of Nx512B flits where N is 1 or more.
// Flits are composed of 8x64B Phits.
//
// Example USBINT_OP_GET opcode.
// client SEND CMD[USBINT_OP_GET]
// server RECV CMD[USBINT_OP_GET]
// server SEND RSP[USBINT_OP_GET]
// server SEND DAT[USBINT_OP_GET] [repeat]
// client RECV RSP[USBINT_OP_GET]
// client RECV DAT[USBINT_OP_GET] [repeat]
//
// NOTE: it may be beneficial to support command interleaving to reduce
// latency for push-style update operations from sd2snes

#define GENERATE_ENUM(ENUM) ENUM,
#define GENERATE_STRING(STRING) #STRING,

#define FOREACH_SERVER_STATE(OP)            \
  OP(USBINT_SERVER_STATE_IDLE)              \
                                            \
  OP(USBINT_SERVER_STATE_HANDLE_CMD)        \
  OP(USBINT_SERVER_STATE_HANDLE_DAT)        \
  OP(USBINT_SERVER_STATE_HANDLE_DATPUSH)    \
                                            \
  OP(USBINT_SERVER_STATE_HANDLE_REQDAT)     \
  OP(USBINT_SERVER_STATE_HANDLE_STREAM)     \
                                            \
  OP(USBINT_SERVER_STATE_HANDLE_LOCK)
enum usbint_server_state_e { FOREACH_SERVER_STATE(GENERATE_ENUM) };
#ifdef DEBUG_USB
static const char *usbint_server_state_s[] = { FOREACH_SERVER_STATE(GENERATE_STRING) };
#endif

// CLIENT mode unnecessary (replaced by a server operation)
#define FOREACH_CLIENT_STATE(OP)                \
  OP(USBINT_CLIENT_STATE_IDLE)                  \
                                                \
  OP(USBINT_CLIENT_STATE_HANDLE_CMD)            \
  OP(USBINT_CLIENT_STATE_HANDLE_DAT)
//enum usbint_client_state_e { FOREACH_CLIENT_STATE(GENERATE_ENUM) };
//static const char *usbint_client_state_s[] = { FOREACH_CLIENT_STATE(GENERATE_STRING) };

#define FOREACH_SERVER_STREAM_STATE(OP)     \
  OP(USBINT_SERVER_STREAM_STATE_IDLE)       \
                                            \
  OP(USBINT_SERVER_STREAM_STATE_INIT)       \
  OP(USBINT_SERVER_STREAM_STATE_ACTIVE)
enum usbint_server_stream_state_e { FOREACH_SERVER_STREAM_STATE(GENERATE_ENUM) };
//static const char *usbint_server_stream_state_s[] = { FOREACH_SERVER_STREAM_STATE(GENERATE_STRING) };

#define FOREACH_SERVER_OPCODE(OP)               \
  OP(USBINT_SERVER_OPCODE_GET)                  \
  OP(USBINT_SERVER_OPCODE_PUT)                  \
  OP(USBINT_SERVER_OPCODE_VGET)                 \
  OP(USBINT_SERVER_OPCODE_VPUT)                 \
                                                \
  OP(USBINT_SERVER_OPCODE_LS)                   \
  OP(USBINT_SERVER_OPCODE_MKDIR)                \
  OP(USBINT_SERVER_OPCODE_RM)                   \
  OP(USBINT_SERVER_OPCODE_MV)                   \
                                                \
  OP(USBINT_SERVER_OPCODE_RESET)                \
  OP(USBINT_SERVER_OPCODE_BOOT)                 \
  OP(USBINT_SERVER_OPCODE_POWER_CYCLE)          \
  OP(USBINT_SERVER_OPCODE_INFO)                 \
  OP(USBINT_SERVER_OPCODE_MENU_RESET)           \
  OP(USBINT_SERVER_OPCODE_STREAM)               \
  OP(USBINT_SERVER_OPCODE_TIME)                 \
                                                \
  OP(USBINT_SERVER_OPCODE_RESPONSE)             \
  /* sd2snes+: after RESPONSE (0x0f, the protocol's), so the opcodes before keep their numbers */ \
  OP(USBINT_SERVER_OPCODE_CRC)
enum usbint_server_opcode_e { FOREACH_SERVER_OPCODE(GENERATE_ENUM) };
#ifdef DEBUG_USB
static const char *usbint_server_opcode_s[] = { FOREACH_SERVER_OPCODE(GENERATE_STRING) };
#endif

#define FOREACH_SERVER_SPACE(OP)                \
  OP(USBINT_SERVER_SPACE_FILE)                  \
  OP(USBINT_SERVER_SPACE_SNES)                  \
  OP(USBINT_SERVER_SPACE_MSU)                   \
  OP(USBINT_SERVER_SPACE_CMD)                   \
  OP(USBINT_SERVER_SPACE_CONFIG)                \
  OP(USBINT_SERVER_SPACE_CFG)

enum usbint_server_space_e { FOREACH_SERVER_SPACE(GENERATE_ENUM) };
#ifdef DEBUG_USB
static const char *usbint_server_space_s[] = { FOREACH_SERVER_SPACE(GENERATE_STRING) };
#endif

#define FOREACH_SERVER_FLAGS(OP)               \
  OP(USBINT_SERVER_FLAGS_NONE=0)               \
  OP(USBINT_SERVER_FLAGS_SKIPRESET=1)          \
  OP(USBINT_SERVER_FLAGS_ONLYRESET=2)          \
  OP(USBINT_SERVER_FLAGS_CLRX=4)               \
  OP(USBINT_SERVER_FLAGS_SETX=8)               \
  OP(USBINT_SERVER_FLAGS_STREAMBURST=16)       \
  OP(USBINT_SERVER_FLAGS_FILEOFF=32)           \
  OP(USBINT_SERVER_FLAGS_NORESP=64)            \
  OP(USBINT_SERVER_FLAGS_64BDATA=128)
enum usbint_server_flags_e { FOREACH_SERVER_FLAGS(GENERATE_ENUM) };
//static const char *usbint_server_flags_s[] = { FOREACH_SERVER_FLAGS(GENERATE_STRING) };

#define FOREACH_FI_FLAGS(OP)        \
  OP(USBINT_FI_FLAGS_NONE=0)        \
  OP(USBINT_FI_FLAGS_FILESIZE=1)    \
  OP(USBINT_FI_FLAGS_FILEDATE=2)    \
  OP(USBINT_FI_FLAGS_FILETIME=4)    \
  OP(USBINT_FI_FLAGS_ATTRIBUTE=8)   
enum usbint_fi_flags_e { FOREACH_FI_FLAGS(GENERATE_ENUM) };

volatile enum usbint_server_state_e server_state = USBINT_SERVER_STATE_IDLE;
volatile enum usbint_server_stream_state_e stream_state;
static int reset_state = 0;
volatile static int cmdDat = 0;
volatile static unsigned connected = 0;
/* Bumped by the USB bus reset interrupt. A transfer that is still waiting when
   it changes was talking to a host that is gone (host rebooted; a pulled cable
   gives no bus reset, usbint_host_check bumps it then):
   connected only follows DTR, which such a host never drops -- and a host that
   never raises DTR (a USB host on a microcontroller) never changes it at all --
   so without this the server waited forever and only a power cycle freed it. */
static volatile uint8_t usbint_bus_resets = 0;
/* usbint_bus_resets when the command in cmd_buffer came in: a command queued before a bus
   reset was sent by the host that is gone, and runs as if that reset came mid-transfer. */
static volatile uint8_t usbint_cmd_gen = 0;
/* The tick a host command last came in (the interrupt's side, usbint_recv_block), and again when
   a command's data phase ended (usbint_handler_cmd): a long PUT or GET is the host talking too, and
   netblk_host_watch must not take the minutes of one for a host gone quiet.  0 = none since boot.
   Read by usbint_last_heard (netblk_host_watch) and, while a command waits in cmd_buffer, as the
   age of that command (usbint_drop_stale): nothing else stamps it then (a queued PUT holds the
   interrupt off, and a host sends nothing else while it waits for an answer). */
static volatile tick_t usbint_heard;
unsigned int usbint_last_heard(void) {
    return usbint_heard;
}
/* Bumped when a transfer is abandoned, so the per-transfer byte counters in
   usbint_recv_block and usbint_handler_dat start over. */
static uint8_t usbint_abort_gen = 0;

struct usbint_server_info_t {
  enum usbint_server_opcode_e opcode;
  enum usbint_server_space_e space;
  enum usbint_server_flags_e flags;

  uint32_t cmd_size;
  uint32_t block_size;
  uint32_t size;
  uint32_t total_size;
  uint32_t offset;

  // vector operations
  uint32_t vector_count;

  uint8_t data_ready;
  int error;
};

volatile struct usbint_server_info_t server_info;
extern snes_romprops_t romprops;
extern uint16_t current_features;
extern mcu_status_t STM;

unsigned recv_buffer_offset = 0;
/* recv_buffer (512 B) is filled only by PIO memcpy/memmove from the CDC data --
   never a DMA target -- so it can live in AHB SRAM instead of the CPU-local SRAM
   that also holds the stack.  Moving it off main SRAM gives the deep cheat-load
   call chain back ~512 B of headroom: the branch's added features grew .bss
   enough to shrink the stack (~4 KB on master) to ~2 KB, and cheat_yaml_load +
   the yaml parser (peak ~1960 B) was overflowing it (cheat menu hung).  Only
   recv_buffer is relocated -- cmd_buffer/send_buffer below stay on main SRAM
   (AHB SRAM has limited room left).  See IN_AHBRAM in config.h. */
unsigned char recv_buffer[USB_BLOCK_SIZE] IN_AHBRAM;
volatile unsigned char cmd_buffer[USB_BLOCK_SIZE];

// double buffered because send only guarantees that a transfer is
// volatile since CDC needs to send it
volatile uint8_t send_buffer_index = 0;
volatile unsigned char send_buffer[2][USB_BLOCK_SIZE];

// directory
static DIR     dh;
static FILINFO fi;
static int     fiCont = 0;
static FIL     fh;
static char    fbuf[MAX_STRING_LENGTH + 1];
static enum usbint_fi_flags_e fiFlags = USBINT_FI_FLAGS_NONE;

extern cfg_t CFG;

/* === v2.0d: timeout-bounded SRAM helpers for USB GET/PUT space=SNES ===
   sram_readblock/sram_writeblock (memory.c) call set_mcu_addr (fpga_spi.c),
   and every one of those per-byte handshakes uses the UNBOUNDED
   FPGA_WAIT_RDY: it busy-waits on the FPGA_MCU_RDY pin with no escape.
   Proven by device investigation: under the NES core with heavy PSRAM bus
   contention, a lost/delayed MCU_RDY poll wedges the MCU forever mid-block
   -- the USB server keeps answering INFO (no SRAM touch) but every GET/PUT
   space=SNES after that hangs with err=255 until power-cycle.
   The NDBG publisher half of
   this problem (nes.c's nes_dbg_publish, called from the in-game main
   loop) is ALREADY bounded -- it and the whole NES load path route
   through nes.c's own nes_sram_*_to/nes_fpga_err latch (same pattern as
   here); this file only had the USB-server half left to fix.

   These wrappers mirror patch.c's psram_* pattern (itself mirroring
   nes.c's nes_sram_*_to): bound every MCU_RDY wait with FPGA_WAIT_RDY_TO
   and latch usbint_sram_err on timeout so a stalled transfer aborts in
   O(1) timeouts (first bad byte trips the latch; every later byte/flit of
   the SAME command short-circuits instantly) instead of hanging or
   re-spending the full timeout per byte.  Kept LOCAL to usbinterface.c,
   used ONLY at the two space=SNES call sites in usbint_recv_block (PUT)
   and usbint_handler_dat (GET/VGET) -- every other caller of the global
   sram_readblock/sram_writeblock (savestates, cheats, covers, cfg, DMA,
   normal ROM loading, the MSU STREAM preload...) keeps the original
   unbounded, timing-critical wait unchanged.

   On timeout: a GET pads the unread tail of the request with 0xFF (same
   "no data" fill the protocol already uses for LS end-of-listing / an
   unrecognized opcode) and a PUT just reports the bytes as "consumed";
   either way the caller's do-while sees the block as done and returns
   control to the USB stack -- the host gets a finite (if bogus) reply
   instead of a wedged device. usbint_sram_err is reset at the top of
   every new command (usbint_handler_cmd, alongside server_info.error) so
   one stalled command never poisons a later, healthy one. */
static volatile uint8_t usbint_sram_err = 0;

static void usbint_set_mcu_addr_to(uint32_t addr) {
    if (usbint_sram_err) return;
    FPGA_SELECT();
    FPGA_WAIT_RDY_TO(usbint_sram_err);   /* mirrors set_mcu_addr's "wait for prior ops" */
    if (usbint_sram_err) { FPGA_DESELECT(); return; }
    FPGA_TX_BYTE(FPGA_CMD_SETADDR | FPGA_TGT_MEM);
    FPGA_TX_BYTE((addr >> 16) & 0xff);
    FPGA_TX_BYTE((addr >> 8) & 0xff);
    FPGA_TX_BYTE((addr) & 0xff);
    FPGA_DESELECT();
}

static uint16_t usbint_sram_readblock_to(void *buf, uint32_t addr, uint16_t size) {
    uint8_t *tgt = buf;
    uint16_t count = size;
    if (usbint_sram_err) { memset(buf, 0xFF, size); return size; }
    usbint_set_mcu_addr_to(addr);
    if (usbint_sram_err) { memset(buf, 0xFF, size); return size; }
    FPGA_SELECT();
    FPGA_TX_BYTE(0x88);   /* READ */
    while (count--) {
        FPGA_WAIT_RDY_TO_INLINE(usbint_sram_err);
        if (usbint_sram_err) break;
        *(tgt++) = FPGA_RX_BYTE();
    }
    FPGA_DESELECT();
    if (usbint_sram_err) memset(tgt, 0xFF, (uint8_t *)buf + size - tgt);
    return size;
}

static uint16_t usbint_sram_writeblock_to(void *buf, uint32_t addr, uint16_t size) {
    uint8_t *src = buf;
    uint16_t count = size;
    if (usbint_sram_err) return size;
    usbint_set_mcu_addr_to(addr);
    if (usbint_sram_err) return size;
    FPGA_SELECT();
    FPGA_TX_BYTE(0x98);   /* WRITE */
    while (count--) {
        FPGA_TX_BYTE(*src++);
        FPGA_WAIT_RDY_TO_INLINE(usbint_sram_err);
        if (usbint_sram_err) break;
    }
    FPGA_DESELECT();
    return size;
}

// reset
void usbint_set_state(unsigned open) {
    connected = open;
}

/* USB interrupt, on every bus reset: the hardware just dropped whatever the IN
   endpoint was sending. */
void usbint_bus_reset(void) {
    CDC_block_conf();
    usbint_bus_resets++;
    /* half a command from the old host would shift every command of the next one */
    if (!cmdDat) recv_buffer_offset = 0;
}

/* Thread mode only (it may close a file). Drops the transfer in progress and
   leaves the server idle for the next host. */
/* data blocks the interrupt has taken (usbint_recv_block): the PUT wait above times out on it */
static volatile uint32_t usbint_put_blocks;

static void usbint_abort(void) {
    if (server_info.space == USBINT_SERVER_SPACE_FILE
        && (server_info.opcode == USBINT_SERVER_OPCODE_GET || server_info.opcode == USBINT_SERVER_OPCODE_PUT)) {
        f_close(&fh);   /* a PUT keeps what it wrote; a closed file just reports an error */
    }
    server_state = USBINT_SERVER_STATE_IDLE;
    server_info.data_ready = 0;
    server_info.cmd_size = USB_BLOCK_SIZE;
    server_info.block_size = USB_BLOCK_SIZE;
    cmdDat = 0;
    recv_buffer_offset = 0;
    usbint_abort_gen++;
    USB_EnableIRQ();
    printf("[usb] bus reset during a transfer: aborted\n");
}

// TODO: New Design
// - Unify interrupt handler and RAM/FILE IO
// - Add IRQ disable/enable to other code to protect against conflict
// - Need dedicated file pointer since it is retained across interrupts.
// - Figure out which operation still need to be part of the main loop (boot, reset, etc).
// - Support multiple commands in IO commands in flight.
// - Separate input/output USB IRQ disable.

/* commands found again after bytes that were not one (usbint_recv_flit) */
static volatile uint16_t usbint_resyncs;
/* PUTs given up because the host stopped sending (usbint_handler_cmd) */
static uint16_t usbint_put_aborts;

// collect a flit
void usbint_recv_flit(const unsigned char *in, int length) {
    //if (!length) return;

    // read in new flit
    unsigned bytesRead = min(length, (!cmdDat ? USB_BLOCK_SIZE : server_info.block_size) - recv_buffer_offset);
    memcpy(recv_buffer + recv_buffer_offset, in, bytesRead);
    recv_buffer_offset += bytesRead;

    //PRINT_MSG("[ flt]");
    //printf(" l: %d ", length);
    //PRINT_END();

    if (!cmdDat) {
        /* A command starts with "USBA".  Bytes before one are the tail of something the
           server stopped reading (a PUT given up between blocks: the host's remaining data
           arrives as if it were commands): drop them instead of taking every later command
           at the wrong offset, which left the cart deaf to the host until a bus reset. */
        if (recv_buffer_offset >= 4 && memcmp(recv_buffer, "USBA", 4)) {
            unsigned i = 1;
            while (i + 4 <= recv_buffer_offset && memcmp(recv_buffer + i, "USBA", 4)) i++;
            if (i + 4 > recv_buffer_offset) i = recv_buffer_offset - 3;   /* keep a partial "USB" */
            memmove(recv_buffer, recv_buffer + i, recv_buffer_offset - i);
            recv_buffer_offset -= i;
            usbint_resyncs++;
        }
        // check the command type for 64B vs 512B
        if (recv_buffer_offset < 64) {
            // make sure we don't accidentally accept a command that isn't ready.
            server_info.cmd_size = USB_BLOCK_SIZE;
        }
        else {
            server_info.cmd_size = (recv_buffer[4] == USBINT_SERVER_OPCODE_VGET || recv_buffer[4] == USBINT_SERVER_OPCODE_VPUT) ? 64 : 512;
        }
    }

    unsigned size = (!cmdDat ? server_info.cmd_size : server_info.block_size);
    if (recv_buffer_offset >= size) {
        unsigned cmdDat_old = cmdDat;
        if (!cmdDat) {
            server_info.block_size = (recv_buffer[6] & USBINT_SERVER_FLAGS_64BDATA) ? 64 : USB_BLOCK_SIZE;
            // copy the command to its buffer
            memcpy((unsigned char*)cmd_buffer, recv_buffer, size);
            //__DMB2();
        }
        //printf(" cmdDat: %d cmd_size: %d block_size: %d", cmdDat, (int)server_info.cmd_size, (int)server_info.block_size);
        usbint_recv_block();

        // There's a race with NORESP where the data can show up before we have setup the handler.  If it does this then
        // the old code would skip receiving the flit and it would hang because the interrupt handler wouldn't be called again
        // To avoid that we disable the handler here and let the menu loop re-enable it when we have it locked.
        if (!cmdDat_old && cmdDat) USB_DisableIRQ();

        // FIXME: implement proper circular queue.

        // shift extra bytes down
        memmove((unsigned char*)recv_buffer, recv_buffer + size, recv_buffer_offset - size);
        recv_buffer_offset -= size;

        // copy any remaining input bytes
        memcpy((unsigned char*)recv_buffer + recv_buffer_offset, in + bytesRead, length - bytesRead);
        recv_buffer_offset += length - bytesRead;
    }
}

void usbint_recv_block(void) {
    static uint32_t count = 0;
    static uint8_t gen = 0;

    if (gen != usbint_abort_gen) { gen = usbint_abort_gen; count = 0; }

    // check header
    if (!cmdDat) {
        // command operations
        //PRINT_MSG("[ cmd]");

        if (cmd_buffer[0] == 'U' && cmd_buffer[1] == 'S' && cmd_buffer[2] == 'B' && cmd_buffer[3] == 'A') {
            if (cmd_buffer[4] == USBINT_SERVER_OPCODE_PUT || cmd_buffer[4] == USBINT_SERVER_OPCODE_VPUT) {
                // put operations require
                cmdDat = 1;
            }
            //PRINT_FUNCTION();
            //PRINT_MSG("[ cmd]");

            //PRINT_STATE(server_state);
            usbint_cmd_gen = usbint_bus_resets;
            usbint_heard = getticks() | 1;
            server_state = USBINT_SERVER_STATE_HANDLE_CMD;
            //PRINT_STATE(server_state);

            //PRINT_CMD(cmd_buffer);
            //PRINT_END();
        }
    }
    else {
        // data operations
        usbint_put_blocks++;

        if (server_info.space == USBINT_SERVER_SPACE_FILE) {
            /* The block is taken whole whatever the write does: this runs inside the USB interrupt, and a
               write that makes no progress (the file was never opened -- f_open refused it and the host sent
               the data anyway --, the card is full, or the card failed and the file is in error) used to loop
               here forever: nothing else ran, not even the bound of the PUT wait in usbint_handler_cmd nor the
               USB watchdog's requests, and the cart's USB was mute until a power cycle.  A failed file just
               stops being written; its data phase still ends where the host's does. */
            UINT blockBytes = min(server_info.block_size, server_info.size - count);
            UINT bytesRecv = 0;
            if (!server_info.error) server_info.error |= f_lseek(&fh, server_info.offset + count);
            while (bytesRecv < blockBytes) {
                UINT bytesWritten = 0;
                if (!server_info.error) {
                    server_info.error |= f_write(&fh, recv_buffer + bytesRecv, blockBytes - bytesRecv, &bytesWritten);
                }
                if (!bytesWritten) {
                    if (!server_info.error) server_info.error = FR_DENIED;   /* the card is full */
                    bytesWritten = blockBytes - bytesRecv;
                }
                bytesRecv += bytesWritten;
                count += bytesWritten;
            }
        }
        else {
            // write SRAM or CONFIG
            UINT blockBytesWritten = 0;
            //PRINT_MSG("[ dat]");
            do {
                UINT bytesWritten = 0;
                if (server_info.space == USBINT_SERVER_SPACE_SNES) {
                    UINT remainingBytes = min(server_info.block_size - blockBytesWritten, server_info.size - count);
                    /* Xeno Crisis running: the soft CPU's image is not the host's (xc.h) -- consumed, not
                       written, and the command answers an error */
                    if (romprops.has_xc && netblk_current_mode() == NB_MODE_GAME
                        && xc_image_hit(server_info.offset + count, remainingBytes)) {
                        bytesWritten = remainingBytes;
                        server_info.error = 1;
                    } else {
                        bytesWritten = usbint_sram_writeblock_to(recv_buffer + blockBytesWritten, server_info.offset + count, remainingBytes);
                        server_info.error |= usbint_sram_err;
                    }
                }
                else if (server_info.space == USBINT_SERVER_SPACE_CMD) {
                    UINT remainingBytes = min(server_info.block_size - blockBytesWritten, server_info.size - count);
                    bytesWritten = snescmd_writeblock(recv_buffer + blockBytesWritten, server_info.offset + count, remainingBytes);
                }
                else {
                    uint8_t group = server_info.size & 0xFF;
                    uint8_t index = server_info.offset & 0xFF;
                    uint8_t data = (server_info.offset >> 8) & 0xFF;
                    uint8_t invmask = (server_info.offset >> 16) & 0xFF;
                    fpga_write_config(group, index, data, invmask);
                    bytesWritten = 1;
                    server_info.size = 1; // reset size/group-valid field
                }
                blockBytesWritten += bytesWritten;
                count += bytesWritten;

                // generate next offset and size
                if (server_info.opcode == USBINT_SERVER_OPCODE_VPUT && count == server_info.size) {
                    /* ranges 0..7 only (cmd_buffer[32..63]): the 64-byte command leaves cmd_buffer[64..] as
                       the last 512-byte command had it, and a 9th range read from there (a long new name of
                       an MV reaches byte 64) made the server wait for data the host never sends and take
                       its next command as that data -- the replies out of step from then on */
                    while (server_info.vector_count < 7) {
                        server_info.vector_count++;
                        //PRINT_MSG("[ next]");

                        if (cmd_buffer[32 + server_info.vector_count * 4]) {
                            server_info.size = cmd_buffer[32 + server_info.vector_count * 4];

                            server_info.offset  = 0;
                            server_info.offset |= cmd_buffer[33 + server_info.vector_count * 4]; server_info.offset <<= 8;
                            server_info.offset |= cmd_buffer[34 + server_info.vector_count * 4]; server_info.offset <<= 8;
                            server_info.offset |= cmd_buffer[35 + server_info.vector_count * 4]; server_info.offset <<= 0;

                            count = 0;
                            break;
                        }
                    }
                }
            } while (blockBytesWritten != server_info.block_size && count < server_info.size);
            // FIXME: figure out how to copy recv_buffer somewhere
            //count += USB_BLOCK_SIZE;
        }

        if (count >= server_info.size) {
            if (server_info.space == USBINT_SERVER_SPACE_FILE) {
                f_close(&fh);
            }
            //PRINT_FUNCTION();
            //PRINT_MSG("[ datDone]");

            server_info.cmd_size = USB_BLOCK_SIZE;
            server_info.block_size = USB_BLOCK_SIZE;
            cmdDat = 0;
            count = 0;

            // unlock any sram transfer lock
            //PRINT_STATE(server_state);
            if (server_state == USBINT_SERVER_STATE_HANDLE_LOCK) {
                // disable interrupts again to let the command loop finish
                USB_DisableIRQ();
                server_state = USBINT_SERVER_STATE_IDLE;
            }
            //PRINT_STATE(server_state);

            //PRINT_DAT((int)count, (int)server_info.size);

            //PRINT_END();
        }

   }

}

// send a block
void usbint_send_block(int blockSize) {
#ifdef GBC_WEDGE_DIAG
    uint8_t wd_thread = !__get_IPSR();
    WD_SITE_SAVE(wd_prev);
    tick_t wd_t0 = getticks();
    if (wd_thread) WD_SITE(WD_SITE_USB_SEND);
#endif
    uint8_t resets = usbint_cmd_gen;
    // FIXME: don't need to double buffer anymore if using interrupt
    for (;;) {
        /* the check and the send under one mask: nothing of the old host's reply goes out
           to a host that enumerated after it */
        USB_DisableIRQ();
        if (resets != usbint_bus_resets) {   /* that host is gone */
            USB_EnableIRQ();
            break;
        }
        /* -2: called from the USB interrupt with the endpoint busy, nothing would free it */
        if (CDC_block_send((unsigned char*)send_buffer[send_buffer_index], blockSize) != (uint32_t)-1) break;
        /* CDC_block_send returns at once, interrupt still masked, while the previous reply is
           in flight: the IN completions that free it and a bus reset both come only through
           the interrupt, so spinning here masked held the USB server forever */
        USB_EnableIRQ();
        usbint_check_connect();
    }
#ifdef GBC_WEDGE_DIAG
    if (wd_thread) {
        wd_usb_spin(WD_SITE_USB_SEND, getticks() - wd_t0);
        WD_SITE_RESTORE(wd_prev);
    }
#endif
    send_buffer_index = (send_buffer_index + 1) & 0x1;
}

int usbint_server_busy() {
    // LCK isn't considered busy
    // FIXME: stream locks up connection until disconnect
    return server_state == USBINT_SERVER_STATE_HANDLE_CMD || server_state == USBINT_SERVER_STATE_HANDLE_DAT || server_state == USBINT_SERVER_STATE_HANDLE_DATPUSH || server_state == USBINT_SERVER_STATE_HANDLE_STREAM;
}

/* The queued command only reads or writes memory: INFO, VGET/VPUT, GET/PUT of the SNES space,
   without the execute flags.  Never a card file, a boot, a reset or the hook flags. */
static int usbint_cmd_is_mem(void) {
    uint8_t op = cmd_buffer[4], space = cmd_buffer[5], fl = cmd_buffer[6];
    if (fl & (USBINT_SERVER_FLAGS_CLRX | USBINT_SERVER_FLAGS_SETX)) return 0;
    switch (op) {
    case USBINT_SERVER_OPCODE_INFO:
    case USBINT_SERVER_OPCODE_VGET:
    case USBINT_SERVER_OPCODE_VPUT:
        return 1;
    case USBINT_SERVER_OPCODE_GET:
    case USBINT_SERVER_OPCODE_PUT:
        return space == USBINT_SERVER_SPACE_SNES;
    default:
        return 0;
    }
}

/* A command that waited for the server longer than USBINT_CMD_STALE_MS is dropped unanswered.
   Its host gave up on it (the sd2snes+ Link waits 15 s for an answer, then sends the next
   one), so carried out now it would answer a host that no longer waits for it, and a file
   command would do its work behind that host's back: a PUT truncated its file (FA_CREATE_ALWAYS)
   and then took the host's next command block as the first 512 bytes of the data.  A command
   waits that long only while the firmware serves no USB: a game load, the experimental core's
   question inside it (load_confirm_experimental), a long file operation of the menu.  Memory
   commands are left alone: they change nothing, and a newer one replaces them in cmd_buffer.
   Checked under the interrupt's mask, where a newer command cannot come in between; a queued
   PUT keeps the interrupt off (usbint_recv_flit), so it is only turned back on when no PUT
   waits any more.  Thread mode.  1 = dropped, the server is idle. */
#define USBINT_CMD_STALE_MS 12000
static __attribute__((noinline)) int usbint_drop_stale(void) {
    if (server_state != USBINT_SERVER_STATE_HANDLE_CMD) return 0;
    USB_DisableIRQ();
    uint8_t put = cmdDat;
    int drop = server_state == USBINT_SERVER_STATE_HANDLE_CMD && !usbint_cmd_is_mem()
        && (int)(getticks() - usbint_heard) > (int)MS_TO_TICKS(USBINT_CMD_STALE_MS);
    if (drop) {
        server_state = USBINT_SERVER_STATE_IDLE;
        server_info.cmd_size = USB_BLOCK_SIZE;
        server_info.block_size = USB_BLOCK_SIZE;
        cmdDat = 0;   /* a PUT's: no data came, its host holds it back until the answer */
    }
    if (drop || !put) USB_EnableIRQ();
    if (drop) {
        CDC_BulkOut_resume();   /* what came behind it, held in the endpoint */
        printf("[usb] a command that waited too long dropped (opcode %d)\n", cmd_buffer[4]);
    }
    return drop;
}

/* usbint_server_busy for the card: a command queued or running that the card serves (a file,
   a directory, a boot, a stream).  A host that keeps polling memory (the sd2snes+ Link reads
   NETBLK every half second) is not using the card, and the System Information screen, which
   leaves the card alone while the USB server needs it, kept flashing "SD removed/USB busy". */
int usbint_server_card_busy(void) {
    if (server_state == USBINT_SERVER_STATE_HANDLE_CMD) return !usbint_cmd_is_mem();
    return usbint_server_busy();
}

// a host command the interrupt has queued and only usbint_handler() consumes (polled by
// the menu loop's nap; the other busy states never outlive usbint_handler_cmd)
int usbint_cmd_pending(void) {
    return server_state == USBINT_SERVER_STATE_HANDLE_CMD;
}

/* A command the interrupt has queued, served only when it cannot start anything a game load
   must not see under it: INFO, VGET/VPUT, and GET/PUT of memory (never a card file, a boot, a
   reset or the hook flags). Anything else stays queued for the next usbint_handler(). For a
   bounded wait inside load_rom (netblk_bsx_wait). Returns 1 when it served one. */
int usbint_handler_mem(void) {
    usbint_check_connect();
    if (usbint_drop_stale()) return 0;
    if (server_state != USBINT_SERVER_STATE_HANDLE_CMD || !usbint_cmd_is_mem()) return 0;
    usbint_handler_cmd();
    CDC_BulkOut_resume();
    return 1;
}

int usbint_server_dat() {
    // LCK isn't considered busy
    return server_state == USBINT_SERVER_STATE_HANDLE_DAT || server_state == USBINT_SERVER_STATE_HANDLE_STREAM;
}

int usbint_server_reset() { return reset_state; }
uint8_t usbint_boot_refused;   /* usbinterface.h */

/* usbhw.c; a build without the USB device (the host tests) has a bus that always has a host */
__attribute__((weak)) unsigned int USB_LastSOF(void) { return getticks() | 1; }

/* A host that leaves without a bus reset: the cable pulled.  Nobody drives a reset then (and a
   board that senses VBUS ignores one once VBUS is low), so a GET/VGET/LS data phase or a reply
   waiting for the IN endpoint waited for it forever, with the menu loop inside: no menu command
   served, and no netblk_host_watch, so the Link's area and the internet icon stayed.  That host
   has also stopped its SOFs (one every millisecond while a host is on the bus): with none for
   USBINT_HOST_GONE_MS it counts as the bus reset that never came, once per silence.  Thread
   only, from the server's waits (usbint_check_connect). */
#define USBINT_HOST_GONE_MS 500
static void usbint_host_check(void) {
    static unsigned int judged;
    unsigned int sof = USB_LastSOF();
    /* signed: the stamp may be the tick | 1, a tick ahead of getticks() */
    if (!sof || sof == judged || (int)(getticks() - sof) < MS_TO_TICKS(USBINT_HOST_GONE_MS)) return;
    judged = sof;
    USB_DisableIRQ();
    usbint_bus_reset();
    USB_EnableIRQ();
    printf("[usb] no SOF: the host is gone\n");
}

void usbint_check_connect(void) {
    static unsigned connected_prev = 0;

    usbint_host_check();

    if (connected_prev ^ connected) {
        if (!connected) {
            server_state = USBINT_SERVER_STATE_IDLE;
            server_info.data_ready = 0;
            cmdDat = 0;
        }
        //set_usb_status(connected ? USB_SNES_STATUS_SET_CONNECTED : USB_SNES_STATUS_CLR_CONNECTED);

        PRINT_FUNCTION();
        PRINT_MSG(connected ? "[open]" : "[clos]");
        PRINT_END();

        connected_prev = connected;
    }
}

/* cdcuser.c on the cart; a build without the USB device (the host tests) has nothing held */
__attribute__((weak)) void CDC_BulkOut_resume(void) {}

// top level state machine
int usbint_handler(void) {
    int ret = 0;

    usbint_check_connect();

    switch(server_state) {
            case USBINT_SERVER_STATE_HANDLE_CMD: ret = usbint_handler_cmd(); break;
            // FIXME: are these needed anymore?  PUSHDAT was for non-interrupt operation and EXE uses flags now
            case USBINT_SERVER_STATE_HANDLE_DATPUSH: ret = usbint_handler_dat(); break;

            default: break;
    }
    /* a host command that came while the last one was served (cdcuser.c) */
    CDC_BulkOut_resume();

    return ret;
}

/* a big-endian word of the command (size, offset) */
static uint32_t usbint_be32(const volatile unsigned char *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
_Static_assert(USBINT_SERVER_FLAGS_FILEOFF == NB_USB_F_FILEOFF && NB_USB_FILEOFF_AT + 4 <= 252,
               "the file offset's flag and place (netblk.h NB_CAP3_FILEOFF)");

int usbint_handler_cmd(void) {
    int ret = 0;
    uint8_t *stringParam = (uint8_t *)cmd_buffer + 256;
    uint8_t resets = usbint_cmd_gen;

    /* a command its host stopped waiting for: nothing of it runs, no answer goes out */
    if (usbint_drop_stale()) return ret;

    PRINT_FUNCTION();
    PRINT_MSG("[hcmd]");

    // decode command
    server_info.opcode = cmd_buffer[4];
    server_info.space = cmd_buffer[5];
    server_info.flags = cmd_buffer[6];

    server_info.size = usbint_be32(cmd_buffer + 252);

    server_info.total_size = server_info.size;

    server_info.offset = 0;
    server_info.error = 0;
    usbint_sram_err = 0;   /* v2.0d: fresh SRAM-timeout latch per command -- see helpers above */

    fiFlags = cmd_buffer[7];

    // a command from a host that is gone: nothing of it runs
    if (resets != usbint_bus_resets) {
        usbint_abort();
        return ret;
    }

    memset((unsigned char *)send_buffer[send_buffer_index], 0, USB_BLOCK_SIZE);

    if (server_info.space == USBINT_SERVER_SPACE_FILE
        && (server_info.opcode == USBINT_SERVER_OPCODE_PUT || server_info.opcode == USBINT_SERVER_OPCODE_RM
            || server_info.opcode == USBINT_SERVER_OPCODE_MV || server_info.opcode == USBINT_SERVER_OPCODE_MKDIR)) {
        filecrc_forget();
    }

    switch (server_info.opcode) {
    case USBINT_SERVER_OPCODE_GET: {
        if (server_info.space == USBINT_SERVER_SPACE_FILE) {
            fi.lfname = fbuf;
            fi.lfsize = MAX_STRING_LENGTH;
            server_info.error |= f_stat((TCHAR*)stringParam, &fi);
            server_info.error |= f_open(&fh, (TCHAR*)stringParam, FA_READ);
            /* NB_CAP3_FILEOFF: from an offset (netblk.h); past the end is an error */
            if (server_info.flags & USBINT_SERVER_FLAGS_FILEOFF) server_info.offset = usbint_be32(cmd_buffer + NB_USB_FILEOFF_AT);
            if (!server_info.error && server_info.offset > fi.fsize) {
                f_close(&fh);
                server_info.error = FR_INVALID_PARAMETER;
            }
            /* a failed f_stat leaves fi (static) with the previous file's size; with the offset's flag a
               non-zero size in the command (bytes 252..255) is a maximum (NB_CAP3_FILELEN) */
            uint32_t rest = server_info.error ? 0 : fi.fsize - server_info.offset;
            if ((server_info.flags & USBINT_SERVER_FLAGS_FILEOFF) && server_info.size - 1 < rest) rest = server_info.size;
            server_info.size = rest;
            server_info.total_size = server_info.size;
            if(!server_info.error && !server_info.size) f_close(&fh);
        }
        else if (server_info.space == USBINT_SERVER_SPACE_CFG) {
            int found = cfg_get_stringvalue((char *)stringParam, fbuf, MAX_STRING_LENGTH);
            server_info.error |= !found;
            server_info.size = strlen(fbuf) + 1;
            server_info.total_size = server_info.size;
        }
        else {
            server_info.offset = usbint_be32(cmd_buffer + 256);
        }
        break;
    }
    case USBINT_SERVER_OPCODE_PUT: {
        if (server_info.space == USBINT_SERVER_SPACE_FILE) {
            if (server_info.flags & USBINT_SERVER_FLAGS_FILEOFF) {
                /* NB_CAP3_FILEOFF: written from an offset up to the file's size, never truncated
                   (netblk.h); usbint_recv_block writes at server_info.offset + count */
                server_info.offset = usbint_be32(cmd_buffer + NB_USB_FILEOFF_AT);
                server_info.error = f_open(&fh, (TCHAR*)stringParam, FA_WRITE | FA_OPEN_ALWAYS);
                if (!server_info.error && server_info.offset > fh.fsize) {
                    f_close(&fh);
                    server_info.error = FR_INVALID_PARAMETER;
                }
            }
            else server_info.error = f_open(&fh, (TCHAR*)stringParam, FA_WRITE | FA_CREATE_ALWAYS);
        }
        else {
            server_info.offset = usbint_be32(cmd_buffer + 256);
        }
        break;
    }
    case USBINT_SERVER_OPCODE_VGET:
    case USBINT_SERVER_OPCODE_VPUT: {
        // don't support MSU for now
        server_info.error = (server_info.space == USBINT_SERVER_SPACE_FILE);

        if (!server_info.error) {
            // get total size
            server_info.total_size = 0;

            for (unsigned i = 0; i < 8; i++) {
                server_info.total_size += cmd_buffer[32 + i * 4];
            }

            server_info.vector_count = 0;

            // load first offset and size
            server_info.size = cmd_buffer[32 + server_info.vector_count * 4];

            server_info.offset  = 0;
            server_info.offset |= cmd_buffer[33 + server_info.vector_count * 4]; server_info.offset <<= 8;
            server_info.offset |= cmd_buffer[34 + server_info.vector_count * 4]; server_info.offset <<= 8;
            server_info.offset |= cmd_buffer[35 + server_info.vector_count * 4]; server_info.offset <<= 0;

            //for (unsigned i = 0; i < 8; i++) {
            //    unsigned offset = 0;
            //    offset |= cmd_buffer[33 + i * 4]; offset <<= 8;
            //    offset |= cmd_buffer[34 + i * 4]; offset <<= 8;
            //    offset |= cmd_buffer[35 + i * 4]; offset <<= 0;
            //    unsigned size = cmd_buffer[32 + i * 4];
            //    printf("(%i: %06x, %02x) ", i, offset, size);
            //}

            //uint8_t group = server_info.size & 0xFF;
            //uint8_t index = server_info.offset & 0xFF;
            //uint8_t data = (server_info.offset >> 8) & 0xFF;
            //uint8_t invmask = (server_info.offset >> 16) & 0xFF;
            //printf(" [CONFIG] %2x %2x %2x %2x ", group, index, data, invmask);

        }

        break;
    }
    case USBINT_SERVER_OPCODE_LS: {
        fiCont = 0;
        fi.lfname = fbuf;
        fi.lfsize = MAX_STRING_LENGTH;
        server_info.error |= f_opendir(&dh, (TCHAR *)stringParam) != FR_OK;
        server_info.size = 1;
        server_info.total_size = server_info.size;
        break;
    }
    case USBINT_SERVER_OPCODE_MKDIR: {
        server_info.error |= f_mkdir((TCHAR *)stringParam) != FR_OK;
        break;
    }
    case USBINT_SERVER_OPCODE_RM: {
        server_info.error |= f_unlink((TCHAR *)stringParam) != FR_OK;
        break;
    }
    case USBINT_SERVER_OPCODE_RESET: {
        ret = SNES_CMD_RESET;
        break;
    }
    case USBINT_SERVER_OPCODE_MENU_RESET: {
        ret = SNES_CMD_RESET_TO_MENU;
        break;
    }
    case USBINT_SERVER_OPCODE_TIME: {
        /* The cart's own clock (the one the menu's clock and SNES_CMD_SETRTC set), local
           time: [8] sec, [9] min, [10] hour, [11] day 1-31, [12] month 1-12, [13..14] year
           (big-endian, 2000-2099: the STM32 RTC keeps two digits), [15] weekday (ignored,
           set_rtc derives it).  Out-of-range fields are refused (error 1), nothing set. */
        struct tm time;

        time.tm_sec = (uint8_t) cmd_buffer[4+4];
        time.tm_min = (uint8_t) cmd_buffer[5+4];
        time.tm_hour = (uint8_t) cmd_buffer[6+4];
        time.tm_mday = (uint8_t) cmd_buffer[7+4];
        time.tm_mon = (uint8_t) cmd_buffer[8+4];
        time.tm_year = (uint16_t) ((cmd_buffer[9+4] << 8) + cmd_buffer[10+4]);
        time.tm_wday = (uint8_t) cmd_buffer[11+4];

        if(time.tm_sec > 59 || time.tm_min > 59 || time.tm_hour > 23
           || time.tm_mday < 1 || time.tm_mday > 31 || time.tm_mon < 1 || time.tm_mon > 12
           || time.tm_year < 2000 || time.tm_year > 2099) {
          server_info.error = 1;
          break;
        }
        set_rtc(&time);
        STM.rtc_valid = 0;
        /* BS-X: push the new time to the FPGA RTC IMMEDIATELY: the BS-X Time channel serves
           the FPGA clock live -- without this a running Town keeps the stale time until the
           next boot.  (The Town evaluates every program's broadcast schedule against this
           clock; a date mismatch reads as "out of the broadcast window" -> St.GIGA "program
           ended" + the whole city goes offline.)  Only with a BS-X cart loaded: the RTC
           opcode means something else to other cores (0xe5 is the ST018 VSUM start).
           HONOR the same clock policy as memory.c at load time: a user-configured custom
           BS-X time (date-gated Satellaview content) must not be clobbered.
           In the menu (base core) the menu's clock reads the FPGA RTC too: push it there as
           well, as SNES_CMD_SETRTC does, so the new time shows at once. */
        if(romprops.mapper_id == 3) {
          if(CFG.bsx_use_usertime) {
            set_fpga_time(srtctime2bcdtime(CFG.bsx_time));
          } else {
            set_fpga_time(get_bcdtime());
          }
        } else if(netblk_current_mode() == NB_MODE_MENU) {
          set_fpga_time(get_bcdtime());
        }
        break;
    }
    case USBINT_SERVER_OPCODE_MV: {
        // copy string name
        strncpy((TCHAR *)fbuf, (TCHAR *)stringParam, MAX_STRING_LENGTH + 1);
        char *newFileName = fbuf;
        // remove the basename
        if ((newFileName = strrchr(newFileName, '/'))) *(newFileName + 1) = '\0';
        newFileName = fbuf;
        // add the new basename
        strncat((TCHAR *)newFileName, (TCHAR *)cmd_buffer + 8, MAX_STRING_LENGTH - 8 - strlen(fbuf));
        // perform move
        server_info.error |= f_rename((TCHAR *)stringParam, (TCHAR *)newFileName) != FR_OK;
        break;
    }
    case USBINT_SERVER_OPCODE_STREAM: {
        // this is a special opcode that must point to the MSU space for streaming writes
        server_info.error = server_info.space != USBINT_SERVER_SPACE_MSU;

        if (!server_info.error) {
            stream_state = USBINT_SERVER_STREAM_STATE_INIT;

            server_info.offset  = cmd_buffer[256]; server_info.offset <<= 8;
            server_info.offset |= cmd_buffer[257]; server_info.offset <<= 8;
            server_info.offset |= cmd_buffer[258]; server_info.offset <<= 8;
            server_info.offset |= cmd_buffer[259]; server_info.offset <<= 0;
        }
        break;
    }
    case USBINT_SERVER_OPCODE_CRC: {
        /* sizes and CRC-32s of card files, read here (filecrc.h): no data phase. Only the menu
           serves it: in a game the read would hold the game loop (an MSU-1 DAC, the hooks) */
        server_info.total_size = 0;
        if (netblk_current_mode() != NB_MODE_MENU) server_info.error = FILECRC_E_BUSY;
        else filecrc_serve((const uint8_t *)cmd_buffer, (uint8_t *)send_buffer[send_buffer_index], &fh,
                           file_buf, sizeof(file_buf));
        break;
    }
    default: // unrecognized
        server_info.error = 1;
    case USBINT_SERVER_OPCODE_INFO:
    case USBINT_SERVER_OPCODE_BOOT:
    case USBINT_SERVER_OPCODE_POWER_CYCLE:
        // nop
        break;
    }

    // clear the execution cheats
    if (!server_info.error && (server_info.flags & USBINT_SERVER_FLAGS_CLRX)) {
        fpga_set_snescmd_addr(SNESCMD_WRAM_CHEATS);
        fpga_write_snescmd(ASM_RTS);

        // FIXME: this is a hack.  add a proper spinloop with status bit
        // wait to make sure we are out of the code.  one frame should do
        // could add a data region and wait for the write
        sleep_ms(16);
    }

    // boot the ROM
    if (server_info.opcode == USBINT_SERVER_OPCODE_BOOT) {
        // manually control reset in case we want to patch
        if (!(server_info.flags & USBINT_SERVER_FLAGS_ONLYRESET)) {
            /* a game is running: it is left as a reset to the menu leaves it (its saves, the
               GAME_EXIT) before file_lfn names another -- the load below would otherwise put
               the new game's save over RAM the card never got */
            if (netblk_current_mode() == NB_MODE_GAME) prepare_reset();
            usbint_boot_refused = 0;
            strncpy ((char *)file_lfn, (char *)stringParam, 256);
            load_picks_reset(file_lfn);
            cfg_add_listed_game(LAST_FILE, file_lfn, true);
            // assert reset before loading
            assert_reset();
            // there may not be a menu to interact with so don't wait for SNES
            if (load_rom(file_lfn, 0, LOADROM_WITH_SRAM | LOADROM_WITH_FPGA /*| LOADROM_WAIT_SNES*/)) {
                init(file_lfn);
                reset_state = 1;
            } else {
                /* refused (card overlay 5 missing, a .nes on the Mk.II, a core, chip firmware
                   or BIOS missing -- load_check_prereqs, as from the menu --, the file gone...): no
                   game, and the console is not let go into the image it did not get.  Both game
                   loops and the menu's leave for game_start with GAMELOOP (main.c), which takes
                   the console back to the menu; the host gets the error. */
                usbint_boot_refused = 1;
                server_info.error = 1;
            }
        }

        if (usbint_boot_refused) {
            ret = SNES_CMD_GAMELOOP;
        } else if (!(server_info.flags & USBINT_SERVER_FLAGS_SKIPRESET)) {
            deassert_reset();
            // enter the game loop like the menu would
            ret = SNES_CMD_GAMELOOP;
            reset_state = 0;
        }
    }

    PRINT_STATE(server_state);

    // decide next state
    if (server_info.opcode == USBINT_SERVER_OPCODE_GET && !server_info.size) {
        // nothing to send (missing or empty file): the data phase only ends after a beat
        // with data, so entering it would hold the lock below forever
        server_state = USBINT_SERVER_STATE_IDLE;
    }
    else if (server_info.opcode == USBINT_SERVER_OPCODE_GET || server_info.opcode == USBINT_SERVER_OPCODE_VGET || server_info.opcode == USBINT_SERVER_OPCODE_LS) {
        // we lock on data transfers so use interrupt for everything
        server_state = USBINT_SERVER_STATE_HANDLE_DAT;
    }
    else if (server_info.opcode == USBINT_SERVER_OPCODE_PUT || server_info.opcode == USBINT_SERVER_OPCODE_VPUT) {
        server_state = USBINT_SERVER_STATE_HANDLE_LOCK;
    }
    else if (server_info.opcode == USBINT_SERVER_OPCODE_STREAM) {
        server_state = USBINT_SERVER_STATE_HANDLE_STREAM;
    }
    else {
        server_state = USBINT_SERVER_STATE_IDLE;
    }
    PRINT_STATE(server_state);

    PRINT_CMD(cmd_buffer);

    if (server_info.opcode == USBINT_SERVER_OPCODE_BOOT) {
        printf("Boot name: %s ", (char *)file_lfn);
    }

    PRINT_END();

    // create response
    send_buffer[send_buffer_index][0] = 'U';
    send_buffer[send_buffer_index][1] = 'S';
    send_buffer[send_buffer_index][2] = 'B';
    send_buffer[send_buffer_index][3] = 'A';
    // opcode
    send_buffer[send_buffer_index][4] = USBINT_SERVER_OPCODE_RESPONSE;
    // error
    send_buffer[send_buffer_index][5] = server_info.error;
    // size
    send_buffer[send_buffer_index][252] = (server_info.total_size >> 24) & 0xFF;
    send_buffer[send_buffer_index][253] = (server_info.total_size >> 16) & 0xFF;
    send_buffer[send_buffer_index][254] = (server_info.total_size >>  8) & 0xFF;
    send_buffer[send_buffer_index][255] = (server_info.total_size >>  0) & 0xFF;

    if (server_info.opcode == USBINT_SERVER_OPCODE_INFO) {
        send_buffer[send_buffer_index][256] = (CONFIG_FWVER >> 24) & 0xFF;
        send_buffer[send_buffer_index][257] = (CONFIG_FWVER >> 16) & 0xFF;
        send_buffer[send_buffer_index][258] = (CONFIG_FWVER >>  8) & 0xFF;
        send_buffer[send_buffer_index][259] = (CONFIG_FWVER >>  0) & 0xFF;
        strncpy((char *)(send_buffer[send_buffer_index]) + 256 +  4, CONFIG_VERSION, 64);
        strncpy((char *)(send_buffer[send_buffer_index]) + 260 + 64, DEVICE_NAME, 64);

        // features
        send_buffer[send_buffer_index][6] =  current_features        & 0xFF;
        send_buffer[send_buffer_index][7] = (current_features >>  8) & 0xFF;
        send_buffer[send_buffer_index][8] = (current_features >> 16) & 0xFF;
        send_buffer[send_buffer_index][9] = (current_features >> 24) & 0xFF;

        /* the receive path's counters since power-on (bytes 12..15 were unused) */
        send_buffer[send_buffer_index][12] = usbint_resyncs & 0xFF;
        send_buffer[send_buffer_index][13] = usbint_resyncs >> 8;
        send_buffer[send_buffer_index][14] = usbint_put_aborts & 0xFF;
        send_buffer[send_buffer_index][15] = usbint_put_aborts >> 8;

        // cfg switches
        uint16_t current_cfg = 0;
        if(CFG.enable_ingame_hook) current_cfg |= USBINT_SYSCFG_INGAMEHOOK;
        if(CFG.enable_ingame_savestate && CFG.enable_ingame_hook) current_cfg |= USBINT_SYSCFG_SAVESTATES;
        send_buffer[send_buffer_index][10] =  current_cfg       & 0xFF;
        send_buffer[send_buffer_index][11] = (current_cfg >> 8) & 0xFF;

        // capabilities
        // TODO v1.11.2+
        // USB interface command/request capabilites
        // e.g. request list of supported command strings to invoke functions
        //  ("enable/disable savestate handler; select slot; save/load state"
        // "get yaml config key"

        // currently executing ROM
        char *tempFileName = current_filename;
        // chop from the beginning
        if (strlen(tempFileName) > (MAX_STRING_LENGTH - 16)) tempFileName += strlen(tempFileName) - (MAX_STRING_LENGTH - 16);
        strncpy((char *)(send_buffer[send_buffer_index]) + 16, current_filename, MAX_STRING_LENGTH - 16);
#ifdef GBC_WEDGE_DIAG
        /* wedge diagnostic counters in the unused tail 388..511 (wdiag.c) */
        wd_info_fill(send_buffer[send_buffer_index]);
#elif defined(CONFIG_MK3_STM32)
        /* the IN endpoints' counters in that tail, "UIN1" (stm32f4xx/usbhw.h) */
        USB_InStatsFill(send_buffer[send_buffer_index]);
#endif
    }

    // send response.  also triggers data interrupt.
    int push = (server_info.flags & USBINT_SERVER_FLAGS_NORESP) && server_state == USBINT_SERVER_STATE_HANDLE_DAT;
    if (push) server_state = USBINT_SERVER_STATE_HANDLE_DATPUSH;
    server_info.data_ready = push || (server_state == USBINT_SERVER_STATE_HANDLE_DAT) || (server_state == USBINT_SERVER_STATE_HANDLE_STREAM);
    //__DMB2();
    DBG_USBHW printf("send_block: \n");
    DBG_USBHW uart_trace((void*)send_buffer[send_buffer_index], 0, USB_BLOCK_SIZE);
    if (!(server_info.flags & USBINT_SERVER_FLAGS_NORESP)) {
        usbint_send_block(USB_BLOCK_SIZE);
    }
    // NOTE: STREAM should accept the response to avoid the hack below
    else if (push) {
        // send the first data beat to trigger the interrupt
        usbint_handler_dat();
        if (server_state == USBINT_SERVER_STATE_HANDLE_DATPUSH) server_state = USBINT_SERVER_STATE_HANDLE_DAT;
    }

    int dataWait = 0;
    if (server_info.opcode == USBINT_SERVER_OPCODE_PUT || server_info.opcode == USBINT_SERVER_OPCODE_VPUT) {
        // allow the data to come in
        dataWait = 1;
        USB_EnableIRQ();
        /* a VPUT sends its data right behind the command: when both came while the server was
           busy, the data packet is held in the endpoint with no interrupt left (cdcuser.c) --
           without this the wait below timed out and the data was read later as a command */
        CDC_BulkOut_resume();
    }

    // lock process.  this avoids a conflict with the rest of the menu accessing the file system or sram
    // FIXME: streaming blocks saves
#ifdef GBC_WEDGE_DIAG
    WD_SITE_SAVE(wd_prev);
    tick_t wd_t0 = getticks();
    WD_SITE(WD_SITE_USB_LOCK);
#endif
    /* A PUT waits for its data blocks with no bound of its own: a host that restarts in the middle
       of one (no bus reset the firmware sees) froze the MCU here.  The bound is between blocks,
       not on the whole transfer, so a big file that keeps coming is never cut. */
    uint32_t put_seen = usbint_put_blocks;
    tick_t put_t = getticks();
    int put_stuck = 0;
    while(server_state == USBINT_SERVER_STATE_HANDLE_LOCK || server_state == USBINT_SERVER_STATE_HANDLE_DAT || server_state == USBINT_SERVER_STATE_HANDLE_STREAM) {
        usbint_check_connect();
        if (resets != usbint_bus_resets) break;
        if (server_state == USBINT_SERVER_STATE_HANDLE_LOCK) {
            if (usbint_put_blocks != put_seen) { put_seen = usbint_put_blocks; put_t = getticks(); }
            else if (getticks() - put_t > MS_TO_TICKS(1000)) { put_stuck = 1; break; }
        }
    };
    if (put_stuck) {
        usbint_put_aborts++;
        USB_DisableIRQ();
        usbint_abort();
        return ret;
    }
#ifdef GBC_WEDGE_DIAG
    wd_usb_spin(WD_SITE_USB_LOCK, getticks() - wd_t0);
    WD_SITE_RESTORE(wd_prev);
#endif

    // the host went away mid-transfer: drop it, and nothing after the data runs
    if (resets != usbint_bus_resets && server_state != USBINT_SERVER_STATE_IDLE) {
        usbint_abort();
        return ret;
    }
    /* the end of a data phase is the host heard too (usbint_heard) */
    usbint_heard = getticks() | 1;

    // if the execute bit is set then perform operation
    if (server_info.flags & USBINT_SERVER_FLAGS_SETX) {
        usbint_handler_exe();
    }

    // allow next command to come after prior data
    if (dataWait) USB_EnableIRQ();

    if (server_info.opcode == USBINT_SERVER_OPCODE_POWER_CYCLE) {
        NVIC_SystemReset();
    }

    return ret;

}

int usbint_handler_dat(void) {
    int ret = 0;
    static int count = 0;
    static uint8_t gen = 0;
    int bytesSent = 0;
    int streamEnd = 0;

    if (gen != usbint_abort_gen) { gen = usbint_abort_gen; count = 0; }
    if (!server_info.data_ready) return ret;

    switch (server_info.opcode) {
    case USBINT_SERVER_OPCODE_VGET:
    case USBINT_SERVER_OPCODE_GET: {
        if (server_info.space == USBINT_SERVER_SPACE_FILE) {
            server_info.error |= f_lseek(&fh, server_info.offset + count);
            do {
                UINT bytesRead = 0;
                server_info.error |= f_read(&fh, (unsigned char *)send_buffer[send_buffer_index] + bytesSent, server_info.block_size - bytesSent, &bytesRead);
                bytesSent += bytesRead;
                count += bytesRead;
            } while (bytesSent != server_info.block_size && count < server_info.size);

            // close file
            if (count >= server_info.size) {
                f_close(&fh);
            }
        }
        else {
            //PRINT_MSG("[dat]")
            do {
                UINT bytesRead = 0;
                UINT remainingBytes = min(server_info.block_size - bytesSent, server_info.size - count);

                if (server_info.space == USBINT_SERVER_SPACE_SNES) {
                    bytesRead = usbint_sram_readblock_to((uint8_t *)send_buffer[send_buffer_index] + bytesSent, server_info.offset + count, remainingBytes);
                    server_info.error |= usbint_sram_err;
                }
                else if (server_info.space == USBINT_SERVER_SPACE_MSU) {
                    bytesRead = msu_readblock((uint8_t *)send_buffer[send_buffer_index] + bytesSent, server_info.offset + count, remainingBytes);
                }
                else if (server_info.space == USBINT_SERVER_SPACE_CMD) {
                    bytesRead = snescmd_readblock((uint8_t *)send_buffer[send_buffer_index] + bytesSent, server_info.offset + count, remainingBytes);
                }
                else {
                    // config
                    uint8_t group = server_info.size & 0xFF;
                    uint8_t index = server_info.offset & 0xFF;
                    uint8_t data  = fpga_read_config(group, index);
                    //printf(" [CONFIG_RD] %2x %2x %2x ", group, index, data);
                    *(uint8_t *)(send_buffer[send_buffer_index] + bytesSent) = data;
                    bytesRead = 1;
                    server_info.size = 1; // reset size/group-valid field
                }
                bytesSent += bytesRead;
                count += bytesRead;

                // generate next offset and size
                if (server_info.opcode == USBINT_SERVER_OPCODE_VGET && count == server_info.size) {
                    /* ranges 0..7 only, as for the VPUT above: a 9th one from cmd_buffer[64..] sent the host
                       blocks it did not ask for */
                    while (server_info.vector_count < 7) {
                        server_info.vector_count++;

                        if (cmd_buffer[32 + server_info.vector_count * 4]) {
                            server_info.size = cmd_buffer[32 + server_info.vector_count * 4];

                            server_info.offset  = 0;
                            server_info.offset |= cmd_buffer[33 + server_info.vector_count * 4]; server_info.offset <<= 8;
                            server_info.offset |= cmd_buffer[34 + server_info.vector_count * 4]; server_info.offset <<= 8;
                            server_info.offset |= cmd_buffer[35 + server_info.vector_count * 4]; server_info.offset <<= 0;

                            count = 0;
                            break;
                        }
                    }
                }
            } while (bytesSent != server_info.block_size && count < server_info.size);
        }

        break;
    }
    case USBINT_SERVER_OPCODE_LS: {
        uint8_t *name = NULL;
        do {
            int fiContPrev = fiCont;
            fiCont = 0;

            /* Read the next entry */
            if (server_info.error || (!fiContPrev && f_readdir(&dh, &fi) != FR_OK)) {
                send_buffer[send_buffer_index][bytesSent++] = 0xFF;
                count = 1; // signal done
                f_closedir(&dh);
                break;
            }

            /* Abort if none was found */
            if (!fi.fname[0]) {
                send_buffer[send_buffer_index][bytesSent++] = 0xFF;
                count = 1; // signal done
                f_closedir(&dh);
                break;
            }

            /* Skip volume labels */
            if (fi.fattrib & AM_VOL)
                continue;

            /* Select between LFN and 8.3 name */
            if (fi.lfname[0]) {
                name = (uint8_t*)fi.lfname;
            }
            else {
                name = (uint8_t*)fi.fname;
                strlwr((char *)name);
            }

            size_t nameLen = strlen((TCHAR*)name);
            size_t needed = 1 + nameLen + 1;
            if(fiFlags & USBINT_FI_FLAGS_FILESIZE) {
                needed += sizeof(DWORD);
            }
            if(fiFlags & USBINT_FI_FLAGS_FILEDATE) {
                needed += sizeof(WORD);
            }
            if(fiFlags & USBINT_FI_FLAGS_FILETIME) {
                needed += sizeof(WORD);
            }
            if(fiFlags & USBINT_FI_FLAGS_ATTRIBUTE) {
                needed += sizeof(BYTE);
            }

            if (bytesSent + needed <= server_info.block_size) {
                send_buffer[send_buffer_index][bytesSent++] = (fi.fattrib & AM_DIR) ? 0 : 1;

                if(fiFlags & USBINT_FI_FLAGS_FILESIZE) {
                    DWORD fsize = fi.fsize;
                    memcpy((TCHAR*)send_buffer[send_buffer_index] + bytesSent, &fsize, sizeof(fsize));
                    bytesSent += sizeof(fsize);
                }
                if(fiFlags & USBINT_FI_FLAGS_FILEDATE) {
                    WORD fdate = fi.fdate;
                    memcpy((TCHAR*)send_buffer[send_buffer_index] + bytesSent, &fdate, sizeof(fdate));
                    bytesSent += sizeof(fdate);
                }
                if(fiFlags & USBINT_FI_FLAGS_FILETIME) {
                    WORD ftime = fi.ftime;
                    memcpy((TCHAR*)send_buffer[send_buffer_index] + bytesSent, &ftime, sizeof(ftime));
                    bytesSent += sizeof(ftime);
                }
                if(fiFlags & USBINT_FI_FLAGS_ATTRIBUTE) {
                    BYTE fattrib = fi.fattrib;
                    memcpy((TCHAR*)send_buffer[send_buffer_index] + bytesSent, &fattrib, sizeof(fattrib));
                    bytesSent += sizeof(fattrib);
                }
                strcpy((TCHAR*)send_buffer[send_buffer_index] + bytesSent, (TCHAR*)name);
                bytesSent += nameLen + 1;
            }
            else {
                send_buffer[send_buffer_index][bytesSent++] = 2;
                fiCont = 1;
                break;
            }
        } while (bytesSent < server_info.block_size);
        break;
    }
    case USBINT_SERVER_OPCODE_STREAM: {
        static uint32_t preload_count = 0;
        static uint16_t head_pointer = 0;
        // perform stream operation

        if (stream_state == USBINT_SERVER_STREAM_STATE_INIT) {
            count = 0;

            // don't reset the head pointer on burst reads.  it may try and read out the entire buffer which is ok.  that data should be discarded.
            if (!(server_info.flags & USBINT_SERVER_FLAGS_STREAMBURST) || preload_count == 0) head_pointer = get_msu_pointer() & 0xFFFF;

            // burst reads don't preload state
            preload_count = (server_info.flags & USBINT_SERVER_FLAGS_STREAMBURST) ? 0x50000 : 0; // VRAM + PPUREG + CPUREG + DMAREG

            // don't reset the head pointer on burst reads.  it may try and read out the entire buffer which is ok.  that data should be discarded.
            //if (!(server_info.flags & USBINT_SERVER_FLAGS_STREAMBURST)) head_pointer = get_msu_pointer() & 0xFFFF;

            stream_state = USBINT_SERVER_STREAM_STATE_ACTIVE;
        }

        // check preload
        if ((count % 8 == 0) && (preload_count < 0x50000)) {
            UINT bytesRead = 0;

            // send state
            bytesRead = sram_readblock((uint8_t *)send_buffer[send_buffer_index] + bytesSent, 0xF50000 + preload_count, 64 - bytesSent);
            bytesSent += bytesRead;

            preload_count += bytesRead;
        }
        else {
            UINT bytesRead = 0;
             // read queue state
            uint32_t pointers = get_msu_pointer();
            //uint16_t frame_pointer = (pointers >> 16) & 0xFFFF;
            uint16_t tail_pointer = (pointers >> 0) & 0xFFFF;

            //printf("head: %hu, tail: %hu\n", head_pointer, tail_pointer);

            // fill buffer up to pointer
            uint16_t offset = (head_pointer > tail_pointer) ? 0x800 : 0x0;
            uint16_t bytesToRead = (tail_pointer - (head_pointer + offset)) & 0x7FFF;
            bytesRead = msu_readblock((uint8_t *)send_buffer[send_buffer_index] + bytesSent, head_pointer, min(64, bytesToRead));

            bytesSent += bytesRead;
            head_pointer = head_pointer + bytesRead;
            if (head_pointer >= 0x7800) head_pointer = (head_pointer + 0x800) & 0x7FFF;
        }

        count++;

        // Fill remaining part of the buffer with NOPs.
        // FIXME: if we do DMA compression we need to handled odd counts (probably add byte padding)
        memset((unsigned char *)send_buffer[send_buffer_index] + bytesSent, 0xFF, server_info.block_size - bytesSent);
        streamEnd = bytesSent < server_info.block_size ? 1 : 0;
        bytesSent = server_info.block_size;

        break;
    }
    default: {
        // send back a single data beat with all 0xFF's
        memset((unsigned char *)send_buffer[send_buffer_index], 0xFF, server_info.block_size);
        //bytesSent = server_info.block_size;
        break;
    }
    }

    if (server_state != USBINT_SERVER_STATE_HANDLE_STREAM) {
        if (count >= server_info.size) {
            // clear out any remaining portion of the buffer
            memset((unsigned char *)send_buffer[send_buffer_index] + bytesSent, 0x00, server_info.block_size - bytesSent);
        }
    }

    if (bytesSent) {
        // printing state seems to cause some locks
        //PRINT_STATE(server_state);
        enum usbint_server_state_e old_server_state = server_state;

        if (server_state != USBINT_SERVER_STATE_HANDLE_STREAM || ((server_info.flags & USBINT_SERVER_FLAGS_STREAMBURST) && streamEnd)) {
            if (count >= server_info.size || server_state == USBINT_SERVER_STATE_HANDLE_STREAM) {
                //PRINT_FUNCTION();
                //PRINT_MSG("[ldat]")

                //PRINT_STATE(server_state);
                server_info.data_ready = 0;
                server_state = USBINT_SERVER_STATE_IDLE;
                //PRINT_STATE(server_state);

                //PRINT_DAT((int)count, (int)server_info.size);

                count = 0;

                //PRINT_END();
            }
        }

        if (old_server_state == USBINT_SERVER_STATE_HANDLE_DATPUSH) {
            // polling push
            //PRINT_MSG("[push]")
            usbint_send_block(server_info.block_size);
            //PRINT_MSG("[push_done]")
        }
        else {
            // TODO: move buffer fill after this to speed up perf
            // interrupt push
            CDC_block_init((unsigned char*)send_buffer[send_buffer_index], server_info.block_size);
            send_buffer_index = (send_buffer_index + 1) & 0x1;
        }
    }

    return ret;
}

int usbint_handler_exe(void) {
    int ret = 0;

    PRINT_FUNCTION();
    PRINT_MSG("[hexe]")

    if (!server_info.error) {
        // clear out existing patch by overwriting with a 00
        fpga_set_snescmd_addr(SNESCMD_EXE);
        fpga_write_snescmd(0x00);

        // wait to make sure we are out of the code.  one frame should do
        // TODO: could check with the fpga for this
        sleep_ms(16);

        for (int i = 1; i < server_info.size; i++) {
            uint8_t val = sram_readbyte(server_info.offset + i);
            fpga_write_snescmd(val);
        }
        // write exit
        fpga_write_snescmd(0x6C);
        fpga_write_snescmd(0xEA);
        fpga_write_snescmd(0xFF);

        fpga_set_snescmd_addr(SNESCMD_EXE);
        fpga_write_snescmd(sram_readbyte(server_info.offset));
    }

    // TODO: do we need this if we get a EXE opcode?
    //PRINT_STATE(server_state);
    //server_state = USBINT_SERVER_STATE_IDLE;
    //PRINT_STATE(server_state);

    PRINT_END();

    return ret;
}
