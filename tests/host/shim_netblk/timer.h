/* Host shim for src/<arch>/timer.h (run_netblk.sh): a tick the test moves itself */
#ifndef HOST_NB_TIMER_H
#define HOST_NB_TIMER_H
typedef unsigned int tick_t;
extern tick_t host_ticks;
static inline tick_t getticks(void) { return host_ticks; }
#define MS_TO_TICKS(x) ((x) / 10)
void sleep_ms(unsigned int ms);
#endif
