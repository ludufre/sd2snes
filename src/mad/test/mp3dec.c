/* Decode an MP3 file to raw 16 bit stereo PCM: mp3dec file.mp3 [out.pcm] */

#include <stdio.h>
#include <stdlib.h>
#include "mp3.h"

static FILE *in, *out;
static unsigned long blocks;

static unsigned int io_read(void *ctx, void *buf, unsigned int len) {
  return fread(buf, 1, len, in);
}

static int io_seek(void *ctx, uint32_t pos) {
  return fseek(in, pos, SEEK_SET);
}

static void io_output(void *ctx, int16_t const samples[64]) {
  blocks++;
  if(out) fwrite(samples, 2, 64, out);
}

int main(int argc, char **argv) {
  const mp3_io_t io = { NULL, io_read, io_seek, io_output };
  mp3_t *mp3 = malloc(sizeof(*mp3));
  mp3_work_t *work = malloc(sizeof(*work));
  unsigned int count[4] = { 0 };
  enum mp3_result res;

  if(argc < 2 || !(in = fopen(argv[1], "rb"))
     || (argc > 2 && !(out = fopen(argv[2], "wb")))) {
    fprintf(stderr, "usage: mp3dec file.mp3 [out.pcm]\n");
    return 1;
  }
  mp3_init(mp3, work, &io, 0);
  while((res = mp3_decode_frame(mp3)) != MP3_EOF) count[res]++;
  printf("%u frames, %u skipped, %lu samples, %lu Hz\n", count[MP3_OK],
         count[MP3_SKIPPED], blocks * 32, (unsigned long)mp3->header.samplerate);
  if(out) fclose(out);
  fclose(in);
  free(work);
  free(mp3);
  return 0;
}
