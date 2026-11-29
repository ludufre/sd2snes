/* Host shim for src/config.h, for run_netblk.sh (the REAL src/netblk.c): system headers, the
 * placement macro, and nothing that neutralizes __attribute__ (cfg_t and snes_status_t are packed
 * and pinned by offset). The board comes from -DCONFIG_MK2 / -DCONFIG_MK3. */
#ifndef HOST_NETBLK_CONFIG_H
#define HOST_NETBLK_CONFIG_H
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#define IN_AHBRAM
#endif
