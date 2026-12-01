/* Host shim for src/fpga_spi.h (run_netblk.sh): the FPGA calls netblk.c makes */
#ifndef HOST_NB_FPGA_SPI_H
#define HOST_NB_FPGA_SPI_H
#include <stdint.h>
#define FEAT_MSU1 (1 << 3)
#define FEAT_CMD_UNLOCK (1 << 5)
extern uint16_t current_features;
void    fpga_set_features(uint16_t feat);
uint8_t fpga_msu_volume(void);
uint8_t fpga_read_config(uint8_t group, uint8_t index);
#endif
