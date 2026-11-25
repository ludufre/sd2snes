/* Host shim for src/<arch>/sdnative.h (run_sysinfo.sh): counted by the case */
#ifndef HOST_SYSINFO_SDNATIVE_H
#define HOST_SYSINFO_SDNATIVE_H
#include <stdint.h>
uint8_t *sdn_getcid(void);
void sdn_gettacc(uint32_t *tacc_max, uint32_t *tacc_avg);
void sdn_tacc_restart(void);
int sdn_read(uint8_t drv, uint8_t *buffer, uint32_t sector, unsigned int count);
#endif
