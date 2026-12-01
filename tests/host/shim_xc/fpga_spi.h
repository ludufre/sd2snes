/* Host shim for src/fpga_spi.h (run_xc.sh): the FPGA as a log of what xc.c sends it */
#ifndef HOST_XC_FPGA_SPI_H
#define HOST_XC_FPGA_SPI_H
#include <stdint.h>
void fpga_select(void);
void fpga_deselect(void);
void spi_tx_byte(uint8_t b);
uint8_t spi_rx_byte(void);
void set_mcu_addr(uint32_t addr);
#define FPGA_SELECT()   fpga_select()
#define FPGA_DESELECT() fpga_deselect()
#define FPGA_TX_BYTE(x) spi_tx_byte(x)
#define FPGA_TX_SYNC()  do {} while(0)
#define FPGA_RX_BYTE()  spi_rx_byte()
#endif
