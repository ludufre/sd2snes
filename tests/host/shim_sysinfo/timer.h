/* Host shim for src/timer.h (run_sysinfo.sh): the LPC RIT counter sdtacc.c times a read with */
#ifndef HOST_SYSINFO_TIMER_H
#define HOST_SYSINFO_TIMER_H
#include <stdint.h>
#define RITEN 3
typedef struct { uint32_t RICOMPVAL, RIMASK, RICTRL, RICOUNTER; } host_rit_t;
extern host_rit_t host_rit;
#define LPC_RIT (&host_rit)
#endif
