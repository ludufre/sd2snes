/* Host shim for src/fpga_spi.h (run_sysinfo.sh): the SNES clock read answers 0x01010101 */
#ifndef HOST_SYSINFO_FPGA_SPI_H
#define HOST_SYSINFO_FPGA_SPI_H
#define FPGA_CMD_GETSYSCLK (0xfe)
#define FPGA_SELECT()      do { } while (0)
#define FPGA_DESELECT()    do { } while (0)
#define FPGA_TX_BYTE(x)    ((void)(x))
#define FPGA_RX_BYTE()     (0x01u)
#endif
