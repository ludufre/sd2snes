// bsx: the mk2-only flavour of the base core with the BS-X satellite receiver for the
// over-the-air program download. The variant is selected by the BSX_MK2 Verilog macro,
// which this project's .xise sets globally (Verilog Macros property) -- NOT by this header,
// because the sd2snes_base sources derive their gate from the global macros. This file
// exists to keep the HEADER dependency of common.mk pointing at a file that lives with the
// project, like sd2snes_basex.
`ifndef _config_vh
`define _config_vh

`ifdef MK2
  `ifdef DEBUG
    `define MK2_DEBUG
  `endif
`endif

`endif
