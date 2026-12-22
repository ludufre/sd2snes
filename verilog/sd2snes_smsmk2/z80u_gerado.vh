// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormSMS (GPL-2.0-only)
// Gerado a partir do microcodigo da Z80 (o gerador e do autor e nao faz parte deste repositorio).

// bus: 3 bits
localparam [2:0] BS_NONE = 3'd0;
localparam [2:0] BS_M1 = 3'd1;
localparam [2:0] BS_MR = 3'd2;
localparam [2:0] BS_MW = 3'd3;
localparam [2:0] BS_IOR = 3'd4;
localparam [2:0] BS_IOW = 3'd5;
localparam [2:0] BS_MROP = 3'd6;
localparam [2:0] BS_INTA = 3'd7;
// addr: 4 bits
localparam [3:0] ADDR_PC = 4'd0;
localparam [3:0] ADDR_SP = 4'd1;
localparam [3:0] ADDR_HLM = 4'd2;
localparam [3:0] ADDR_WZ = 4'd3;
localparam [3:0] ADDR_BC = 4'd4;
localparam [3:0] ADDR_DE = 4'd5;
localparam [3:0] ADDR_RR = 4'd6;
localparam [3:0] ADDR_RB = 4'd7;
localparam [3:0] ADDR_PORTN = 4'd8;
// idu: 2 bits
localparam [1:0] IDU_NONE = 2'd0;
localparam [1:0] IDU_INC = 2'd1;
localparam [1:0] IDU_DEC = 2'd2;
localparam [1:0] IDU_IR3 = 2'd3;
// rdw: 2 bits
localparam [1:0] RDW_Z = 2'd0;
localparam [1:0] RDW_W = 2'd1;
localparam [1:0] RDW_DL = 2'd2;
// op: 5 bits
localparam [4:0] OP_NOP = 5'd0;
localparam [4:0] OP_MOV = 5'd1;
localparam [4:0] OP_ALU = 5'd2;
localparam [4:0] OP_INC = 5'd3;
localparam [4:0] OP_DEC = 5'd4;
localparam [4:0] OP_MISC = 5'd5;
localparam [4:0] OP_CB = 5'd6;
localparam [4:0] OP_NEG = 5'd7;
localparam [4:0] OP_ADDL = 5'd8;
localparam [4:0] OP_ADDH = 5'd9;
localparam [4:0] OP_ADCL = 5'd10;
localparam [4:0] OP_ADCH = 5'd11;
localparam [4:0] OP_SBCL = 5'd12;
localparam [4:0] OP_SBCH = 5'd13;
localparam [4:0] OP_RDM = 5'd14;
localparam [4:0] OP_RDA = 5'd15;
localparam [4:0] OP_LDIF = 5'd16;
localparam [4:0] OP_CPIF = 5'd17;
localparam [4:0] OP_IOBF = 5'd18;
localparam [4:0] OP_INF = 5'd19;
localparam [4:0] OP_IRF = 5'd20;
localparam [4:0] OP_DECNF = 5'd21;
localparam [4:0] OP_BLKF = 5'd22;
// a: 4 bits
localparam [3:0] A_A = 4'd0;
localparam [3:0] A_Z = 4'd1;
localparam [3:0] A_DL = 4'd2;
localparam [3:0] A_RS = 4'd3;
localparam [3:0] A_RD = 4'd4;
localparam [3:0] A_PH = 4'd5;
localparam [3:0] A_PL = 4'd6;
localparam [3:0] A_HM = 4'd7;
localparam [3:0] A_LM = 4'd8;
localparam [3:0] A_PCH = 4'd9;
localparam [3:0] A_PCL = 4'd10;
localparam [3:0] A_B = 4'd11;
localparam [3:0] A_I = 4'd12;
localparam [3:0] A_R = 4'd13;
// b: 3 bits
localparam [2:0] B_NONE = 3'd0;
localparam [2:0] B_Z = 3'd1;
localparam [2:0] B_RS = 3'd2;
localparam [2:0] B_PL = 3'd3;
localparam [2:0] B_PH = 3'd4;
localparam [2:0] B_DL = 3'd5;
localparam [2:0] B_W = 3'd6;
// dst: 4 bits
localparam [3:0] DST_NONE = 4'd0;
localparam [3:0] DST_A = 4'd1;
localparam [3:0] DST_W = 4'd2;
localparam [3:0] DST_DL = 4'd3;
localparam [3:0] DST_RS = 4'd4;
localparam [3:0] DST_RD = 4'd5;
localparam [3:0] DST_PL = 4'd6;
localparam [3:0] DST_PH = 4'd7;
localparam [3:0] DST_HM = 4'd8;
localparam [3:0] DST_LM = 4'd9;
localparam [3:0] DST_PCH = 4'd10;
localparam [3:0] DST_PCL = 4'd11;
localparam [3:0] DST_B = 4'd12;
localparam [3:0] DST_I = 4'd13;
localparam [3:0] DST_R = 4'd14;
// xfer: 4 bits
localparam [3:0] XFER_NONE = 4'd0;
localparam [3:0] XFER_PCWZ = 4'd1;
localparam [3:0] XFER_SPHL = 4'd2;
localparam [3:0] XFER_PCHL = 4'd3;
localparam [3:0] XFER_PCRST = 4'd4;
localparam [3:0] XFER_PC66 = 4'd5;
localparam [3:0] XFER_PC38 = 4'd6;
localparam [3:0] XFER_EXDE = 4'd7;
localparam [3:0] XFER_EXX = 4'd8;
localparam [3:0] XFER_EXAF = 4'd9;
localparam [3:0] XFER_HLWZ = 4'd10;
localparam [3:0] XFER_WZHL1 = 4'd11;
localparam [3:0] XFER_WZA1 = 4'd12;
localparam [3:0] XFER_WZAD = 4'd13;
localparam [3:0] XFER_WZAL1 = 4'd14;
// adr: 2 bits
localparam [1:0] ADR_NONE = 2'd0;
localparam [1:0] ADR_PCE = 2'd1;
localparam [1:0] ADR_IXD = 2'd2;
localparam [1:0] ADR_PCM2 = 2'd3;
// seq: 3 bits
localparam [2:0] SEQ_NEXT = 3'd0;
localparam [2:0] SEQ_END = 3'd1;
localparam [2:0] SEQ_ENDF = 3'd2;
localparam [2:0] SEQ_DISP = 3'd3;
localparam [2:0] SEQ_CBDISP = 3'd4;
localparam [2:0] SEQ_JRET = 3'd5;
localparam [2:0] SEQ_HALT = 3'd6;
// cnd: 3 bits
localparam [2:0] CND_CC3 = 3'd0;
localparam [2:0] CND_JPC = 3'd1;
localparam [2:0] CND_JRC = 3'd2;
localparam [2:0] CND_BNZ = 3'd3;
localparam [2:0] CND_PV = 3'd4;
localparam [2:0] CND_CPR = 3'd5;
localparam [2:0] CND_NZF = 3'd6;
// ime: 3 bits
localparam [2:0] IME_NONE = 3'd0;
localparam [2:0] IME_DI = 3'd1;
localparam [2:0] IME_EI = 3'd2;
localparam [2:0] IME_RETN = 3'd3;
localparam [2:0] IME_IM = 3'd4;
localparam [2:0] IME_INTA = 3'd5;
localparam [2:0] IME_NMIA = 3'd6;
localparam [2:0] IME_LDAIR = 3'd7;
// enderecos fixos do microcodigo (logica de despacho)
localparam [8:0] U_FETCH = 9'd128;
localparam [8:0] U_HALTM1 = 9'd129;
localparam [8:0] U_IXD = 9'd130;
localparam [8:0] U_IXDN = 9'd132;
localparam [8:0] U_DDCB = 9'd136;
localparam [8:0] U_INT1 = 9'd138;
localparam [8:0] U_INT2 = 9'd142;
localparam [8:0] U_NMI = 9'd148;
localparam [8:0] U_ADCHL = 9'd152;
localparam [8:0] U_ADDHL = 9'd154;
localparam [8:0] U_ALUHL = 9'd156;
localparam [8:0] U_ALUN = 9'd157;
localparam [8:0] U_ALUR = 9'd158;
localparam [8:0] U_CALL = 9'd159;
localparam [8:0] U_CBBITHL = 9'd164;
localparam [8:0] U_CBBITR = 9'd165;
localparam [8:0] U_CBHL = 9'd166;
localparam [8:0] U_CBR = 9'd168;
localparam [8:0] U_CPI = 9'd169;
localparam [8:0] U_CPIR = 9'd172;
localparam [8:0] U_DECHL = 9'd176;
localparam [8:0] U_DECR = 9'd178;
localparam [8:0] U_DECRR = 9'd179;
localparam [8:0] U_DI = 9'd180;
localparam [8:0] U_DJNZ = 9'd181;
localparam [8:0] U_EDNOP = 9'd184;
localparam [8:0] U_EI = 9'd185;
localparam [8:0] U_EXAF = 9'd186;
localparam [8:0] U_EXDE = 9'd187;
localparam [8:0] U_EXSPHL = 9'd188;
localparam [8:0] U_EXX = 9'd192;
localparam [8:0] U_HALT = 9'd193;
localparam [8:0] U_IM = 9'd194;
localparam [8:0] U_INAN = 9'd195;
localparam [8:0] U_INCHL = 9'd197;
localparam [8:0] U_INCR = 9'd199;
localparam [8:0] U_INCRR = 9'd200;
localparam [8:0] U_INI = 9'd201;
localparam [8:0] U_INIR = 9'd204;
localparam [8:0] U_INRC = 9'd208;
localparam [8:0] U_JP = 9'd209;
localparam [8:0] U_JPHL = 9'd212;
localparam [8:0] U_JR = 9'd213;
localparam [8:0] U_LDAI = 9'd215;
localparam [8:0] U_LDANN = 9'd216;
localparam [8:0] U_LDAR = 9'd219;
localparam [8:0] U_LDARB = 9'd220;
localparam [8:0] U_LDHLN = 9'd221;
localparam [8:0] U_LDHLNN = 9'd223;
localparam [8:0] U_LDHLR = 9'd227;
localparam [8:0] U_LDI = 9'd228;
localparam [8:0] U_LDIA = 9'd231;
localparam [8:0] U_LDIR = 9'd232;
localparam [8:0] U_LDRA = 9'd236;
localparam [8:0] U_LDRHL = 9'd237;
localparam [8:0] U_LDRN = 9'd238;
localparam [8:0] U_LDRR = 9'd239;
localparam [8:0] U_LDRRMM = 9'd240;
localparam [8:0] U_LDRRNN = 9'd244;
localparam [8:0] U_LDSPHL = 9'd246;
localparam [8:0] U_MISC = 9'd247;
localparam [8:0] U_NEG = 9'd248;
localparam [8:0] U_NOP = 9'd249;
localparam [8:0] U_OTIR = 9'd250;
localparam [8:0] U_OUTCR = 9'd254;
localparam [8:0] U_OUTI = 9'd255;
localparam [8:0] U_OUTNA = 9'd258;
localparam [8:0] U_POP = 9'd260;
localparam [8:0] U_PUSH = 9'd262;
localparam [8:0] U_RET = 9'd265;
localparam [8:0] U_RETCC = 9'd267;
localparam [8:0] U_RETN = 9'd270;
localparam [8:0] U_RST = 9'd272;
localparam [8:0] U_RXD = 9'd275;
localparam [8:0] U_SBCHL = 9'd278;
localparam [8:0] U_STNNA = 9'd280;
localparam [8:0] U_STNNHL = 9'd283;
localparam [8:0] U_STNNRR = 9'd287;
localparam [8:0] U_STRBA = 9'd291;
function [4:0] f_br(input [3:0] x);
  case (x)
    4'd0: f_br = 5'b00000;   // ('-', 'Z')
    4'd1: f_br = 5'b00100;   // ('M1', 'Z')
    4'd2: f_br = 5'b01000;   // ('MR', 'Z')
    4'd3: f_br = 5'b01001;   // ('MR', 'W')
    4'd4: f_br = 5'b01010;   // ('MR', 'DL')
    4'd5: f_br = 5'b01100;   // ('MW', 'Z')
    4'd6: f_br = 5'b10010;   // ('IOR', 'DL')
    4'd7: f_br = 5'b10100;   // ('IOW', 'Z')
    4'd8: f_br = 5'b11000;   // ('MROP', 'Z')
    4'd9: f_br = 5'b11100;   // ('INTA', 'Z')
    4'd10: f_br = 5'b11110;   // ('INTA', 'DL')
    default: f_br = 5'b00000;
  endcase
endfunction
function [5:0] f_am(input [4:0] x);
  case (x)
    5'd0: f_am = 6'b000000;   // ('PC', '-')
    5'd1: f_am = 6'b000001;   // ('PC', 'INC')
    5'd2: f_am = 6'b000100;   // ('SP', '-')
    5'd3: f_am = 6'b000101;   // ('SP', 'INC')
    5'd4: f_am = 6'b000110;   // ('SP', 'DEC')
    5'd5: f_am = 6'b001000;   // ('HLM', '-')
    5'd6: f_am = 6'b001011;   // ('HLM', 'IR3')
    5'd7: f_am = 6'b001100;   // ('WZ', '-')
    5'd8: f_am = 6'b001101;   // ('WZ', 'INC')
    5'd9: f_am = 6'b010000;   // ('BC', '-')
    5'd10: f_am = 6'b010010;   // ('BC', 'DEC')
    5'd11: f_am = 6'b010111;   // ('DE', 'IR3')
    5'd12: f_am = 6'b011001;   // ('RR', 'INC')
    5'd13: f_am = 6'b011010;   // ('RR', 'DEC')
    5'd14: f_am = 6'b011100;   // ('RB', '-')
    5'd15: f_am = 6'b100000;   // ('PORTN', '-')
    default: f_am = 6'b000000;
  endcase
endfunction
function [5:0] f_sq(input [3:0] x);
  case (x)
    4'd0: f_sq = 6'b000000;   // ('NEXT', 'CC3')
    4'd1: f_sq = 6'b001000;   // ('END', 'CC3')
    4'd2: f_sq = 6'b011000;   // ('DISP', 'CC3')
    4'd3: f_sq = 6'b100000;   // ('CBDISP', 'CC3')
    4'd4: f_sq = 6'b101000;   // ('JRET', 'CC3')
    4'd5: f_sq = 6'b110000;   // ('HALT', 'CC3')
    4'd6: f_sq = 6'b010000;   // ('ENDF', 'CC3')
    4'd7: f_sq = 6'b010001;   // ('ENDF', 'JPC')
    4'd8: f_sq = 6'b010010;   // ('ENDF', 'JRC')
    4'd9: f_sq = 6'b010011;   // ('ENDF', 'BNZ')
    4'd10: f_sq = 6'b010100;   // ('ENDF', 'PV')
    4'd11: f_sq = 6'b010101;   // ('ENDF', 'CPR')
    4'd12: f_sq = 6'b010110;   // ('ENDF', 'NZF')
    default: f_sq = 6'b001000;
  endcase
endfunction
function [8:0] f_esp(input [4:0] x);
  case (x)
    5'd0: f_esp = 9'b000000000;   // ('-', '-', '-')
    5'd1: f_esp = 9'b000100000;   // ('PCWZ', '-', '-')
    5'd2: f_esp = 9'b001000000;   // ('SPHL', '-', '-')
    5'd3: f_esp = 9'b001100000;   // ('PCHL', '-', '-')
    5'd4: f_esp = 9'b010000000;   // ('PCRST', '-', '-')
    5'd5: f_esp = 9'b010100000;   // ('PC66', '-', '-')
    5'd6: f_esp = 9'b011000000;   // ('PC38', '-', '-')
    5'd7: f_esp = 9'b011100000;   // ('EXDE', '-', '-')
    5'd8: f_esp = 9'b100000000;   // ('EXX', '-', '-')
    5'd9: f_esp = 9'b100100000;   // ('EXAF', '-', '-')
    5'd10: f_esp = 9'b101000000;   // ('HLWZ', '-', '-')
    5'd11: f_esp = 9'b101100000;   // ('WZHL1', '-', '-')
    5'd12: f_esp = 9'b110000000;   // ('WZA1', '-', '-')
    5'd13: f_esp = 9'b110100000;   // ('WZAD', '-', '-')
    5'd14: f_esp = 9'b111000000;   // ('WZAL1', '-', '-')
    5'd15: f_esp = 9'b000001000;   // ('-', 'PCE', '-')
    5'd16: f_esp = 9'b000010000;   // ('-', 'IXD', '-')
    5'd17: f_esp = 9'b000011000;   // ('-', 'PCM2', '-')
    5'd18: f_esp = 9'b000000001;   // ('-', '-', 'DI')
    5'd19: f_esp = 9'b000000010;   // ('-', '-', 'EI')
    5'd20: f_esp = 9'b000000011;   // ('-', '-', 'RETN')
    5'd21: f_esp = 9'b000000100;   // ('-', '-', 'IM')
    5'd22: f_esp = 9'b000000101;   // ('-', '-', 'INTA')
    5'd23: f_esp = 9'b000000110;   // ('-', '-', 'NMIA')
    5'd24: f_esp = 9'b000000111;   // ('-', '-', 'LDAIR')
    5'd25: f_esp = 9'b000100011;   // ('PCWZ', '-', 'RETN')
    default: f_esp = 9'b000000000;
  endcase
endfunction
// b fisico (2 bits) -> b logico
function [2:0] f_b2(input [1:0] x);
  case (x)
    2'd0: f_b2 = B_NONE;
    2'd1: f_b2 = B_DL;
    2'd2: f_b2 = B_RS;
    2'd3: f_b2 = B_Z;
  endcase
endfunction
// a op escreve F (implicito)
function f_fl(input [4:0] x);
  case (x)
    OP_NOP: f_fl = 1'b0;
    OP_MOV: f_fl = 1'b0;
    OP_ALU: f_fl = 1'b1;
    OP_INC: f_fl = 1'b1;
    OP_DEC: f_fl = 1'b1;
    OP_MISC: f_fl = 1'b1;
    OP_CB: f_fl = 1'b1;
    OP_NEG: f_fl = 1'b1;
    OP_ADDL: f_fl = 1'b1;
    OP_ADDH: f_fl = 1'b1;
    OP_ADCL: f_fl = 1'b1;
    OP_ADCH: f_fl = 1'b1;
    OP_SBCL: f_fl = 1'b1;
    OP_SBCH: f_fl = 1'b1;
    OP_RDM: f_fl = 1'b0;
    OP_RDA: f_fl = 1'b1;
    OP_LDIF: f_fl = 1'b1;
    OP_CPIF: f_fl = 1'b1;
    OP_IOBF: f_fl = 1'b1;
    OP_INF: f_fl = 1'b1;
    OP_IRF: f_fl = 1'b1;
    OP_DECNF: f_fl = 1'b0;
    OP_BLKF: f_fl = 1'b1;
    default: f_fl = 1'b0;
  endcase
endfunction
// posicao dos campos fisicos na palavra de 36 bits (do mais alto para o mais baixo)
`define UW_T 35:33
`define UW_BR 32:29
`define UW_AM 28:24
`define UW_OP 23:19
`define UW_A 18:15
`define UW_B 14:13
`define UW_DST 12:9
`define UW_SQ 8:5
`define UW_ESP 4:0
