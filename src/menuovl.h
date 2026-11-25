#ifndef MENUOVL_H
#define MENUOVL_H
/* Menu commands served from card overlay 2 (menuovl.c, the switch of menuovl_cmd).  Without
   the overlay the veneer (ovl/stub2.c) answers each one the way a refused command is
   answered; the menu loop's $55 follows every one of them as before. */
#include <stdint.h>

void menuovl_cmd(uint8_t cmd);

#endif
