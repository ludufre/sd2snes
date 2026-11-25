/* Host shim for src/timer.h (run_filecrc.sh): every look at the clock moves it host_tick_step ticks of 10 ms,
   so a command of filecrc.c runs out of its time as the case says */
#ifndef HOST_FILECRC_TIMER_H
#define HOST_FILECRC_TIMER_H
typedef unsigned int tick_t;
extern tick_t host_ticks;
extern unsigned host_tick_step;
static inline tick_t getticks(void) { tick_t t = host_ticks; host_ticks += host_tick_step; return t; }
#define MS_TO_TICKS(x) ((x) / 10)
#endif
