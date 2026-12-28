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

#include <string.h>
#include "bit.h"
#include "mp3.h"
#include "layer3.h"
#include "synth.h"

/* bytes to search for a frame in one call of mp3_decode_frame() */
#define SEARCH_BYTES    1024

/* header bits that don't change within a file: sync word, MPEG version, layer,
   sample rate */
#define HEADER_FIXED    0xfffe0c00UL

static const uint16_t bitrates[2][15] = {
  { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320 },
  { 0,  8, 16, 24, 32, 40, 48, 56,  64,  80,  96, 112, 128, 144, 160 },
};

static const uint16_t samplerates[3] = { 44100, 48000, 32000 };

/* scalefactor band tables for samplerates[] */
static const uint8_t sfreqis[3] = { 1, 0, 2 };

int mp3_parse_header(struct mp3_header *header, uint32_t word) {
  unsigned int version = (word >> 19) & 3;  /* 0: 2.5, 2: 2, 3: 1 */
  unsigned int bitrate = (word >> 12) & 15;
  unsigned int rate = (word >> 10) & 3;
  unsigned int lsf = version != 3;

  if((word & 0xffe00000UL) != 0xffe00000UL || version == 1
     || ((word >> 17) & 3) != 1 /* Layer III */
     || bitrate == 0 || bitrate == 15 || rate == 3) {
    return 0;
  }

  header->flags = (lsf ? MAD_FLAG_LSF_EXT : 0)
                | (version == 0 ? MAD_FLAG_MPEG_2_5_EXT : 0)
                | (word & 0x10000UL ? 0 : MAD_FLAG_PROTECTION);
  header->bitrate = bitrates[lsf][bitrate] * 1000UL;
  header->samplerate = samplerates[rate] >> (lsf + (version == 0));
  header->sfreqi = sfreqis[rate] + 3 * (lsf + (version == 0));
  header->mode = (word >> 6) & 3;
  header->mode_extension = (word >> 4) & 3;
  header->channels = header->mode == MAD_MODE_SINGLE_CHANNEL ? 1 : 2;
  header->size = (lsf ? 72 : 144) * header->bitrate / header->samplerate
               + ((word >> 9) & 1);
  return 1;
}

static unsigned int mp3_read(mp3_t *mp3, void *buf, unsigned int len) {
  unsigned int count = mp3->io.read(mp3->io.ctx, buf, len);
  mp3->pos += count;
  return count;
}

static uint32_t get_be32(uint8_t const *p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16)
         | ((uint32_t)p[2] << 8) | p[3];
}

/* A wrong sync word in other data is unlikely to be followed by another frame
   at the right distance. Leaves the file after the header at mp3->pos. */
static int mp3_check_next(mp3_t *mp3, uint32_t word) {
  uint8_t next[4];
  struct mp3_header header;
  unsigned int count;

  if(mp3->io.seek(mp3->io.ctx, mp3->pos - 4 + mp3->header.size)) {
    count = 0;
  } else {
    count = mp3->io.read(mp3->io.ctx, next, 4);
  }
  mp3->io.seek(mp3->io.ctx, mp3->pos);
  /* the last frame of the file has nothing after it */
  if(count < 4) return mp3->ref != 0;
  return ((get_be32(next) ^ word) & HEADER_FIXED) == 0
         && mp3_parse_header(&header, get_be32(next));
}

/* Read the next frame's header */
static enum mp3_result mp3_next_header(mp3_t *mp3) {
  uint8_t buf[4];
  uint32_t word;
  unsigned int limit = SEARCH_BYTES;

  if(mp3_read(mp3, buf, 4) < 4) return MP3_EOF;
  word = get_be32(buf);

  for(;;) {
    if((!mp3->ref || !((word ^ mp3->ref) & HEADER_FIXED))
       && mp3_parse_header(&mp3->header, word)
       && (mp3->synced || mp3_check_next(mp3, word))) {
      mp3->synced = 1;
      mp3->ref = word;
      return MP3_OK;
    }
    if(mp3->synced) {
      mp3->synced = 0;
      /* could be a tag in the middle of joined files with other formats */
      mp3->md_len = 0;
    }
    if(!limit--) {
      /* the last 3 bytes may be the start of a header */
      mp3->pos -= 3;
      mp3->io.seek(mp3->io.ctx, mp3->pos);
      return MP3_SEARCHING;
    }
    if(!mp3_read(mp3, buf, 1)) return MP3_EOF;
    word = (word << 8) | buf[0];
  }
}

/* The next frame, with less patience than while playing */
static enum mp3_result mp3_find_header(mp3_t *mp3) {
  unsigned int tries = 64;
  enum mp3_result res;

  do {
    res = mp3_next_header(mp3);
  } while(res == MP3_SEARCHING && --tries);
  return res;
}

/* What the encoder wrote about the file, in place of the first frame's
   samples */
struct mp3_info {
  uint32_t start;               /* of the first frame */
  uint32_t frames;              /* 0: unknown */
  uint32_t bytes;               /* they take */
  uint8_t const *toc;           /* where each percent of the time is, in 1/256
                                   of the bytes; NULL: not there. In mp3->md. */
  uint16_t framelen;            /* samples of one frame */
  uint8_t cbr;
};

static int mp3_read_info(mp3_t *mp3, uint32_t size, struct mp3_info *info) {
  uint8_t *buf = mp3->md;
  uint8_t const *p;
  unsigned int lsf;

  if(mp3_find_header(mp3) != MP3_OK) return 0;
  memset(info, 0, sizeof(*info));
  memset(buf, 0, 160);
  info->start = mp3->pos - 4;
  mp3_read(mp3, buf, 160);

  lsf = mp3->header.flags & MAD_FLAG_LSF_EXT;
  info->framelen = lsf ? 576 : 1152;
  if(mp3->header.channels == 1) p = buf + (lsf ? 9 : 17);
  else p = buf + (lsf ? 17 : 32);
  if(!memcmp(p, "Xing", 4) || !memcmp(p, "Info", 4)) {
    unsigned int flags = p[7];
    info->cbr = p[0] == 'I';
    p += 8;
    if(flags & 1) { info->frames = get_be32(p); p += 4; }
    if(flags & 2) { info->bytes = get_be32(p); p += 4; }
    if(flags & 4) info->toc = p;
  } else if(!memcmp(buf + 32, "VBRI", 4)) {
    info->bytes = get_be32(buf + 32 + 10);
    info->frames = get_be32(buf + 32 + 14);
  }
  /* no frame is smaller than 24 bytes */
  if(info->frames > size / 24) info->frames = 0;
  if(!info->bytes) info->bytes = size - info->start;
  return 1;
}

uint32_t mp3_duration(mp3_t *mp3, uint32_t size) {
  struct mp3_info info;
  uint32_t bitrate, part, seconds;
  unsigned int i, count = 2;

  if(!mp3_read_info(mp3, size, &info)) return 0;
  if(info.frames) return info.frames * info.framelen / mp3->header.samplerate;

  /* The first frame's bit rate is that of the others, or not: look at two,
     then at more of them. */
  bitrate = mp3->header.bitrate;
  size -= info.start;
  for(;;) {
    part = size / (count + 1);
    seconds = 0;                /* 1/16 */
    for(i = 1; i <= count; i++) {
      mp3_seek(mp3, info.start + i * part);
      if(mp3_find_header(mp3) != MP3_OK) mp3->header.bitrate = bitrate;
      if(count == 2 && mp3->header.bitrate != bitrate) break;
      seconds += size / count / (mp3->header.bitrate / 128);
    }
    if(i > count) break;
    count = 16;
  }
  return count == 2 ? size / (bitrate / 8) : seconds / 16;
}

void mp3_seek_second(mp3_t *mp3, uint32_t size, uint32_t second,
                     uint32_t bytes, uint32_t samples) {
  struct mp3_info info;
  uint32_t pos, frame, percent, part;

  if(!mp3_read_info(mp3, size, &info)) {
    mp3_seek(mp3, size);
    return;
  }
  if(info.frames && !info.cbr && (info.toc || !samples)) {
    frame = (uint64_t)second * mp3->header.samplerate / info.framelen;
    if(frame < info.frames) {
      frame *= 100;
      percent = frame / info.frames;
      part = (frame % info.frames) * 256ULL / info.frames;
      if(info.toc) {
        int from = info.toc[percent];
        int to = percent < 99 ? info.toc[percent + 1] : 256;
        pos = 256 * from + (to > from ? (to - from) * part : 0);
      } else {
        pos = (256 * percent + part) * 64 / 25;
      }
      pos = (uint64_t)pos * info.bytes >> 16;
    } else {
      pos = size;
    }
  } else if(samples && !info.cbr) {
    uint64_t far = (uint64_t)second * mp3->header.samplerate * bytes / samples;
    pos = far < size ? far : size;
  } else {
    pos = second * (mp3->header.bitrate / 8);
  }
  mp3_seek(mp3, pos < size - info.start ? info.start + pos : size);
}

static void mp3_mute(mp3_t *mp3) {
  memset(mp3->work->overlap, 0, sizeof(mp3->work->overlap));
  memset(mp3->work->filter, 0, sizeof(mp3->work->filter));
  mp3->phase = 0;
}

void mp3_init(mp3_t *mp3, mp3_work_t *work, mp3_io_t const *io, uint32_t pos) {
  uint8_t tag[10];

  mp3->io = *io;
  mp3->work = work;
  mp3->ref = 0;
  mp3->pos = pos;
  /* ID3v2: "ID3", version, flags, 4 x 7 bits size without header and footer */
  if(mp3_read(mp3, tag, 10) == 10 && !memcmp(tag, "ID3", 3)) {
    pos += 10 + (((uint32_t)(tag[6] & 0x7f) << 21) | ((tag[7] & 0x7f) << 14)
                 | ((tag[8] & 0x7f) << 7) | (tag[9] & 0x7f))
         + (tag[5] & 0x10 ? 10 : 0);
  }
  mp3_seek(mp3, pos);
}

void mp3_seek(mp3_t *mp3, uint32_t pos) {
  mp3->pos = pos;
  mp3->io.seek(mp3->io.ctx, pos);
  mp3->synced = 0;
  mp3->md_len = 0;
  mp3_mute(mp3);
}

/* Synthesize the granule in work->xr and send it to output() */
static void mp3_output_granule(mp3_t *mp3) {
  mp3_work_t *work = mp3->work;
  int16_t samples[64];
  mad_fixed_t pcm[32];
  unsigned int slot, ch, i;

  for(slot = 0; slot < 18; slot++) {
    for(ch = 0; ch < mp3->header.channels; ch++) {
      mp3_synth_slot(work->filter[ch], mp3->phase, &work->xr[ch][slot], pcm);
      for(i = 0; i < 32; i++) {
        mad_fixed_t sample = pcm[i] + (1L << (MAD_F_FRACBITS - 16));
        if(sample >= MAD_F_ONE) sample = MAD_F_ONE - 1;
        if(sample < -MAD_F_ONE) sample = -MAD_F_ONE;
        samples[2 * i + ch] = sample >> (MAD_F_FRACBITS - 15);
      }
    }
    if(ch == 1) {
      for(i = 0; i < 64; i += 2) samples[i + 1] = samples[i];
    }
    mp3->phase = (mp3->phase + 1) & 15;
    mp3->io.output(mp3->io.ctx, samples);
  }
}

enum mp3_result mp3_decode_frame(mp3_t *mp3) {
  struct mp3_header *header = &mp3->header;
  struct mad_bitptr ptr;
  unsigned int si_len, len, skip, gr, granules;
  int bad;
  enum mp3_result res = mp3_next_header(mp3);

  if(res != MP3_OK) return res;

  /* side information; its CRC isn't checked */
  granules = header->flags & MAD_FLAG_LSF_EXT ? 1 : 2;
  if(granules == 1) si_len = header->channels == 1 ? 9 : 17;
  else si_len = header->channels == 1 ? 17 : 32;
  len = 4;
  if(header->flags & MAD_FLAG_PROTECTION) {
    uint8_t crc[2];
    if(mp3_read(mp3, crc, 2) < 2) return MP3_EOF;
    len += 2;
  }
  if(len + si_len > header->size) {
    mp3->synced = 0;
    return MP3_SKIPPED;
  }

  /* keep the reservoir, then add this frame's main_data to it. The space
     after the reservoir holds the side information until it is parsed. */
  if(mp3->md_len > MP3_RESERVOIR) {
    memmove(mp3->md, mp3->md + mp3->md_len - MP3_RESERVOIR, MP3_RESERVOIR);
    mp3->md_len = MP3_RESERVOIR;
  }
  if(mp3_read(mp3, mp3->md + mp3->md_len, si_len) < si_len) return MP3_EOF;
  bad = mp3_layer3_sideinfo(&mp3->si, mp3->md + mp3->md_len, header->channels,
                            header->flags & MAD_FLAG_LSF_EXT);

  skip = mp3->md_len;
  len = header->size - len - si_len;
  if(mp3_read(mp3, mp3->md + mp3->md_len, len) < len) return MP3_EOF;
  mp3->md_len += len;

  if(bad || mp3->si.main_data_begin > skip) return MP3_SKIPPED;
  mad_bit_init(&ptr, mp3->md + skip - mp3->si.main_data_begin);

  for(gr = 0; gr < granules; gr++) {
    if(mp3_layer3_lines(&ptr, mp3->md + mp3->md_len, header, &mp3->si, gr,
                        mp3->work)) {
      return MP3_SKIPPED;
    }
    if(mp3->io.lines) {
      mp3->io.lines(mp3->io.ctx, (mad_fixed_t const (*)[576])mp3->work->xr);
    }
    mp3_layer3_hybrid(header, &mp3->si.gr[gr], mp3->work);
    mp3_output_granule(mp3);
  }
  return MP3_OK;
}
