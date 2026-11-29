`timescale 1ns / 1ps
// gsulp: the Link Play flavour of the GSU core, Mk.II only (see Makefile).  The variant is
// selected by the LPMAP and GSU_LP Verilog macros of this project's .xise, NOT by this
// header.  This file keeps the HEADER dependency of common.mk pointing at a file that lives
// with the project.
`ifndef _config_vh
`define _config_vh

`ifdef MK2
  `ifdef DEBUG
    `define MK2_DEBUG
  `endif
`endif

`endif
