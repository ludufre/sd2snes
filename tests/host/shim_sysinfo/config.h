/* Host shim for src/config.h (run_sysinfo.sh): the system headers the two files use, and the
   strings the build generates.  __attribute__ stays: sysinfo_blk_t is packed. */
#ifndef HOST_SYSINFO_CONFIG_H
#define HOST_SYSINFO_CONFIG_H
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define DEVICE_NAME "host"
#define CONFIG_CPU_FREQUENCY 96000000
#endif
