// config.vh -- M5.1 "GBC podado" no Mk.II (medicao XST + map).  Combina:
//   * sd2snes_sgb/config.vh do Mk.II (o shell e o main.v do SGB):  SGB_MCU_ACCESS, SGB_SERIAL,
//     SGB_EXTRA_MAPPERS, BRIGHTNESS_PATCH; MSU_AUDIO desligado (msu em stub);
//   * sd2snes_gbc/config.vh (o nucleo):  as macros GBC_FEAT_* e C6_CL_HYST.
// SGB_SAVE_STATES fica DESLIGADO: o config do GBC nao o define e o bloco do main.v depende dos botoes do
// cheat.v, que aqui e stub.  SGB_SPR_INCREASE desligado (o sgb_cpu_xil.v assume NUM_OAM_LUT = 10).
`ifndef _config_vh
`define _config_vh

`define SGB_MCU_ACCESS
`define SGB_SERIAL
`define SGB_EXTRA_MAPPERS
// M5.1b: BRIGHTNESS_PATCH fora (o config do GBC do ludufre nao o define)

`define SGB_FEAT_VOL_BOOST    2:0
`define GBC_FEAT_FORCE_DMG    3:3
`define GBC_FEAT_CGB_HDR      4:4
`define GBC_FEAT_SYNC_EXACT   5:5
`define SGB_FEAT_ENH_OVERRIDE 8:8
`define SGB_FEAT_SPR_INCREASE 9:9
`define SGB_FEAT_SGB1_TIMING  10:10
`define C6_CL_HYST 4'd4

// Host window on the MCU debug path (sgb_cpu_m52f.v), read only, for a host that follows the game
// (achievements): the I/O registers, IE and HRAM, the identification of a GBC core at FF78-FF7A and
// the frame counter at FF7E/FF7F.  The two RAM windows are separate so they can be left out alone.
`define GBC_HOST_DBG
`define GBC_HOST_FRAMECTR
`define GBC_HOST_DBG_VRAM
`define GBC_HOST_DBG_OAM

`endif
