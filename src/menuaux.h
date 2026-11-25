#ifndef MENUAUX_H
#define MENUAUX_H
/* Menu commands served from card overlay 6 (menuaux.c, the switch of menuaux_cmd).  Without
   the overlay the veneer (ovl/stub6.c) answers each one the way a refused command is
   answered; the menu loop's $55 follows every one of them as before. */
#include <stdint.h>

#define ONB_WELCOME_FMV    "/sd2snes/welcome.fmv"

void menuaux_cmd(uint8_t cmd);

#endif
