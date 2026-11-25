/* host stand-in for src/fpga.h: the core file objects of the Mk.II NES (nesmk2_cli.c defines them) */
#ifndef HOST_FPGA_H
#define HOST_FPGA_H
#include <stdint.h>
#define FPGA_FILE(n) ((const uint8_t*)fpga_file_##n)
extern const uint8_t fpga_file_nesmk2_d[], fpga_file_nesmk2_m1[], fpga_file_nesmk2_c6[],
                     fpga_file_nesmk2_m1k[], fpga_file_nesmk2_ck[], fpga_file_nesmk2_m3k[],
                     fpga_file_nesmk2_m3r[], fpga_file_nesmk2_k1a[], fpga_file_nesmk2_k1b[],
                     fpga_file_nesmk2_k1c[], fpga_file_nesmk2_k1e[], fpga_file_nesmk2_k2b[],
                     fpga_file_nesmk2_m3v[];
#define FPGA_NESMK2_D   FPGA_FILE(nesmk2_d)
#define FPGA_NESMK2_M1  FPGA_FILE(nesmk2_m1)
#define FPGA_NESMK2_C   FPGA_FILE(nesmk2_c6)
#define FPGA_NESMK2_M1K FPGA_FILE(nesmk2_m1k)
#define FPGA_NESMK2_CK  FPGA_FILE(nesmk2_ck)
#define FPGA_NESMK2_M3K FPGA_FILE(nesmk2_m3k)
#define FPGA_NESMK2_M3R FPGA_FILE(nesmk2_m3r)
#define FPGA_NESMK2_K1A FPGA_FILE(nesmk2_k1a)
#define FPGA_NESMK2_K1B FPGA_FILE(nesmk2_k1b)
#define FPGA_NESMK2_K1C FPGA_FILE(nesmk2_k1c)
#define FPGA_NESMK2_K1E FPGA_FILE(nesmk2_k1e)
#define FPGA_NESMK2_K2B FPGA_FILE(nesmk2_k2b)
#define FPGA_NESMK2_M3V FPGA_FILE(nesmk2_m3v)
#endif
