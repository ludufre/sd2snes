CORE = nes_fds

# fpga_nes_fds: the Famicom Disk System on the Mk.III.  Variant of the NES core: the
# sd2snes_nes sources with NES_FDS defined (the VERILOG_MACRO of this main.qsf), which
# swaps the mapper multiplexer of mmu.v for the RAM adapter of the Disk System
# (mmu_fds.v: 32 KB of RAM, the BIOS, 8 KB of CHR-RAM, the disk registers, the drive and
# the sound channel, fds_snd.v) and gives the drive its port to PSRAM in nes_wrap.v.
# The drive and the disk registers are the files of the Mk.II's FDS core
# (../sd2snes_fds/fds_drive.v and fds_regs.v, AndinhoNFS - STorm FDS, NOTICE there and
# here).  mk3 only, like the NES core: no .xise / .ucf.  The firmware loads a .fds onto
# it (src/fdsmk2.c, card overlay 7); the SNES side is the NES renderer (nes_snes.bin).
VSRC_DIR = ../sd2snes_nes

VSRC = address.v dac.v dcm.v main.v mcu_cmd.v msu.v sd_dma.v spi.v \
       nes_wrap.v nes_bridge.v nes_split_capture.v nes_chrsplit_capture.v nes_chrwin_capture.v nes_ppusplit_capture.v nes.v cpu.v MicroCode.v ppu.v apu.v mmu.v nes_eep.v compat.v
VHSRC =

VSRC_LOCAL = mmu_fds.v fds_snd.v ../sd2snes_fds/fds_drive.v ../sd2snes_fds/fds_regs.v

HEADER = ../sd2snes_nes/config.vh

COMMON_IP = dac_buf msu_databuf snescmd_buf

XIL_IP =
XIL_IPCORE_DIR = ../sd2snes_nes/ip/mk2

INT_IP = pll
INT_IP_DIR = ../sd2snes_nes/ip/mk3

include ../settings.mk
include ../common.mk
