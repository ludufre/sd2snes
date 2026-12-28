#ifndef SNESAMP_TAG_H
#define SNESAMP_TAG_H

#include "mad/mp3.h"

#define SNESAMP_TITLE_LEN       (64)      /* with the 0 at the end */

/* The nearest character that the ROM's font (Latin-1) has, or 0 for one that
   isn't shown by itself */
char snesamp_latin1(uint32_t c);

/* The file's name without the extension */
void snesamp_filename_title(char *title, const char *name);

/* "Title - Artist" from the ID3v2 tag at the start of the file, if it has a
   title; else title stays as it is */
void snesamp_id3_title(char *title, mp3_io_t const *io);

#endif
