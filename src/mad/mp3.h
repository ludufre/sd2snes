/* sd2snes - SD card based universal cartridge for the SNES
   Low memory MP3 decoder (MPEG-1/2/2.5 Layer III), derived from libmad

   Based on libmad, Copyright (C) 2000-2004 Underbit Technologies, Inc.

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
*/

#ifndef MP3_H
#define MP3_H

#include <stdint.h>
#include "fixed.h"

/* Bit reservoir (511 bytes) plus the largest main_data of one frame (320 kbps
   at 32 kHz or 160 kbps at 8 kHz, 1441 bytes with header and side info), plus
   what the bit reader may read past the end of damaged data. */
#define MP3_RESERVOIR   511
#define MP3_MAX_FRAME   1441
#define MP3_MD_GUARD    24
#define MP3_MD_SIZE     (MP3_RESERVOIR + MP3_MAX_FRAME + MP3_MD_GUARD)

/* results of mp3_decode_frame() */
enum mp3_result {
  MP3_OK = 0,   /* a frame was decoded and its samples sent to output() */
  MP3_SKIPPED,  /* a frame was read but can't be decoded (damaged, or it needs
                   data from before a seek); output() may have got a part */
  MP3_SEARCHING,/* no frame found yet, call again */
  MP3_EOF,
};

/* Data source and sample sink. read() returns the number of bytes read, less
   than len only at the end of the file. output() gets 32 stereo samples at a
   time (left first; mono files have both channels the same). lines() may be
   NULL; it gets the frequency lines of the next 576 samples just before them,
   for a display. */
typedef struct {
  void *ctx;
  unsigned int (*read)(void *ctx, void *buf, unsigned int len);
  int (*seek)(void *ctx, uint32_t pos);
  void (*output)(void *ctx, int16_t const samples[64]);
  void (*lines)(void *ctx, mad_fixed_t const xr[2][576]);
} mp3_io_t;

enum {
  MAD_MODE_SINGLE_CHANNEL = 3,
  MAD_MODE_DUAL_CHANNEL   = 2,
  MAD_MODE_JOINT_STEREO   = 1,
  MAD_MODE_STEREO         = 0
};

enum {
  MAD_FLAG_LSF_EXT      = 0x1000,  /* MPEG-2 or 2.5: one granule per frame */
  MAD_FLAG_MPEG_2_5_EXT = 0x4000,
  MAD_FLAG_PROTECTION   = 0x0010,
};

enum mad_error {
  MAD_ERROR_NONE = 0,
  MAD_ERROR_BADBIGVALUES,
  MAD_ERROR_BADBLOCKTYPE,
  MAD_ERROR_BADSCFSI,
  MAD_ERROR_BADPART3LEN,
  MAD_ERROR_BADHUFFTABLE,
  MAD_ERROR_BADHUFFDATA,
  MAD_ERROR_BADSTEREO
};

struct mp3_header {
  uint32_t samplerate;
  uint32_t bitrate;             /* bits per second */
  uint16_t size;                /* whole frame, header included */
  uint16_t flags;
  uint8_t channels;
  uint8_t mode;
  uint8_t mode_extension;
  uint8_t sfreqi;               /* index of the scalefactor band tables */
};

struct mp3_sideinfo {
  unsigned short main_data_begin;
  unsigned char private_bits;
  unsigned char scfsi[2];

  struct mp3_granule {
    struct mp3_channel {
      /* from side info */
      unsigned short part2_3_length;
      unsigned short big_values;
      unsigned short global_gain;
      unsigned short scalefac_compress;

      unsigned char flags;
      unsigned char block_type;
      unsigned char table_select[3];
      unsigned char subblock_gain[3];
      unsigned char region0_count;
      unsigned char region1_count;

      /* from main_data */
      unsigned char scalefac[39];	/* scalefac_l and/or scalefac_s */
    } ch[2];
  } gr[2];
};

/* The large arrays, apart from the rest so they can go to another RAM bank */
typedef struct {
  mad_fixed_t xr[2][576];             /* frequency lines, then subbands */
  mad_fixed_t overlap[2][576];        /* IMDCT overlap */
  mad_fixed_t filter[2][2][2][16][8]; /* polyphase filterbank */
} mp3_work_t;

typedef struct {
  mp3_io_t io;
  mp3_work_t *work;
  struct mp3_header header;     /* of the last frame */
  uint32_t pos;                 /* file position */
  uint32_t ref;                 /* header of the last good frame, 0: none */
  uint16_t md_len;              /* valid bytes in md */
  uint8_t phase;                /* of the filterbank */
  uint8_t synced;
  struct mp3_sideinfo si;
  uint8_t md[MP3_MD_SIZE];
} mp3_t;

/* Parse a 4 byte frame header. Returns 0 if it isn't a valid Layer III header
   (free format isn't supported). */
int mp3_parse_header(struct mp3_header *header, uint32_t word);

/* Start decoding at file position pos, which must be the file's position. An
   ID3v2 tag there is skipped. */
void mp3_init(mp3_t *mp3, mp3_work_t *work, mp3_io_t const *io, uint32_t pos);

/* Go on at file position pos, not necessarily the start of a frame. */
void mp3_seek(mp3_t *mp3, uint32_t pos);

/* Length in seconds of a file of size bytes, 0 if there's no music in it. Call
   it right after mp3_init(); to play the file, start again. Files with a
   variable bit rate have a header (Xing, VBRI) for it; without one the length
   is an estimate. */
uint32_t mp3_duration(mp3_t *mp3, uint32_t size);

/* Go to a second of a file of size bytes. Call it right after mp3_init(), too.
   A second behind the end leads to MP3_EOF. If the file was playing, bytes and
   samples (per channel) say how far it was; this is for files with a variable
   bit rate and no header, where it shows what one second takes. */
void mp3_seek_second(mp3_t *mp3, uint32_t size, uint32_t second,
                     uint32_t bytes, uint32_t samples);

/* Decode the next frame */
enum mp3_result mp3_decode_frame(mp3_t *mp3);

#endif
