#ifndef _NOWPLAY_H
#define _NOWPLAY_H

#include <stdint.h>

void nowplay_cmd(uint8_t cmd);
void nowplay_pcm(const uint8_t *path);
void nowplay_idle(void);
void nowplay_game(void);

#endif
