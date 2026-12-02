// SPDX-License-Identifier: GPL-2.0-or-later
//
// sm83u_mc.v -- M5.2b, variante MULTICICLO (versao A + calculo em 2 CLK sob enable), para comparar com A+C.
//   O calculo (operandos -> somador/ALU -> resultado) dura 2 CLK; so no 2o (ph = 1, o enable) o resultado e gravado
//   nos registradores do grupo multiciclo: rq, fq, fwe, wq, waq, lo_c, lo_buf.  Um estado de 1 CLK (S_WB*) copia o
//   resultado para a LUT-RAM / F / PC / SP por caminhos curtos (fora do grupo, sob o PERIOD normal).
//   Restricao correspondente (UCF/XCF): FROM (todos os FFs e RAMs, MENOS ph) TO (o grupo) = 2 x periodo.
//   Premissas, conferidas por assercao no testbench (com MC_CHECK):
//     (1) os registradores do grupo so mudam no CLK seguinte a um ciclo de enable;
//     (2) todas as entradas do calculo ficam paradas durante os 2 CLKs.
//
// sm83u.v -- M5.2b: CPU SM83 (Game Boy / Game Boy Color) MICROCODIFICADA, para o Mk.II (XC3S400).
//
// Executa a MESMA ROM empacotada que o simulador de referencia: ucode.hex (parametro UCODE),
// gerada junto com ucode_campos.vh (posicoes de campo e codigos).  O
// simulador bate com o SingleStepTests (500.000 testes, ciclo a ciclo) e com o SameBoy (8 cenarios).
//
// ROM 512 x 36 num RAMB16 dual-port inferido, so leitura, leitura SINCRONA (1 CLK):
//   porta B: microinstrucao em uaddr;  porta A: palavra IR[7:2] do despacho, faixa IR[1:0] escolhida num mux.
//
// Barramento (protocolo do MCT do sgb_cpu.v): REQ e um pulso de 1 CLK; ADDR/WDATA/REQ_WR/REQ_FETCH ficam estaveis
// ate RSP (pulso de 1 CLK, com RDATA na leitura).  Um acesso por M-ciclo no maximo.  BUSY = o M-ciclo corrente ainda
// nao terminou (vai para o CLK_HOLD, como a dilatacao do MCT).
//
// Estado: PC, SP (16 b); B C D E H L A W Z numa LUT-RAM 16 x 8 (2 leituras assincronas, 1 escrita); F (4 b); IR, IR2.
// Todo valor que atravessa CLKs fica em registrador explicito com atribuicao nao bloqueante.
// Ordem de um passo de microcodigo: RD -> ALU -> WR -> xfer/add16 (2 passadas) -> IDU (2 passadas) -> seq.
`timescale 1ns / 1ps
`include "ucode_campos.vh"

module sm83u #(
  parameter UCODE = "ucode.hex"
) (
  input             CLK,
  input             RST,          // sincrono (o cpu_ireset_r do sgb_cpu.v)
  input             BUS_EDGE,     // inicio de M-ciclo (CLK_BUS_EDGE)
  // barramento
  output reg        REQ,
  output reg        REQ_WR,
  output reg        REQ_FETCH,    // busca de opcode (canal IFD do MCT)
  output reg [15:0] ADDR,
  output reg [7:0]  WDATA,
  input             RSP,
  input      [7:0]  RDATA,
  output            BUSY,
  // interrupcoes
  input      [4:0]  IE,
  input      [4:0]  IF,
  output reg [4:0]  IC,           // vetor aceito: o bit fica ate a proxima borda (o REG limpa o IF num CLK_CPU_EDGE)
  output reg        IME,
  // paradas
  input             STALL,        // nao comecar outra instrucao (hdma_cpu_stall / spd_stall)
  input             HLT_REQ,      // o MCU pede a CPU parada numa fronteira
  output            HLT_RSP,
  input             KEY1_ARMED,
  input             CGB_MODE,
  input             BTN_IDLE,     // &P1[3:0]
  output reg        STOP_SWITCH,  // pulso: STOP com troca de velocidade (o REG zera DIV/KEY1, troca e estaciona)
  output reg        HALTED,
  output reg        STOPPED,
  // para o resto do nucleo
  output reg        BOUND,        // fronteira de instrucao
  output reg        NEW_OP,       // pulso: opcode despachado
  output reg [7:0]  OP,
  output reg        CB
);

  // ------------------------------------------------------------------ ROM (1 RAMB16)
  // RAMB16_S36_S36 instanciado (nao inferido): inferida, o XST conta as 2 portas como 2 BRAM antes de junta-las e, num
  // chip com 16/16, manda uma delas para LUT.  Conteudo: ucode_init.vh, gerado do mesmo ucode.hex (UCODE so documenta).
  reg  [8:0]  uaddr;
  wire [35:0] rom_q, disp_q;
  reg  [7:0]  IR, IR2;
  // porta A: no CLK em que o opcode chega (S_RSP de uma busca), o endereco ja vem do RDATA -- assim a palavra de
  // despacho do opcode NOVO esta pronta no CLK seguinte, apesar da leitura sincrona.
  reg  [4:0]  st;
  wire        busca_chega;
  wire [5:0]  disp_ra = busca_chega ? RDATA[7:2] : IR[7:2];
  RAMB16_S36_S36 #(
`include "ucode_init.vh"
  ) u_rom (
    .CLKA(CLK), .ENA(1'b1), .SSRA(1'b0), .WEA(1'b0), .ADDRA(uaddr), .DIA(32'h0), .DIPA(4'h0),
    .DOA(rom_q[31:0]), .DOPA(rom_q[35:32]),
    .CLKB(CLK), .ENB(1'b1), .SSRB(1'b0), .WEB(1'b0), .ADDRB({3'b000, disp_ra}), .DIB(32'h0), .DIPB(4'h0),
    .DOB(disp_q[31:0]), .DOPB(disp_q[35:32]));
  wire [8:0] disp_ua = IR[1] ? (IR[0] ? disp_q[35:27] : disp_q[26:18]) : (IR[0] ? disp_q[17:9] : disp_q[8:0]);

  // (c) a palavra tem duas copias: ue = saida da BRAM (so no S_EXEC, o 1o CLK da palavra: termina em FFs, nao escreve
  //     no rf) e u = u_r, a saida registrada (todos os outros estados).  uaddr nao muda enquanto a palavra executa e
  //     toda palavra nova passa por S_LOAD -> S_EXEC, entao fora desses dois estados u_r == rom_q (assercao em
  //     testbench).  Tira a BRAM (Tbcko + rota) do caminho endereco do rf -> leitura -> escrita no rf.
  wire [31:0] ue = rom_q[31:0];
  (* register_balancing = "no" *) reg [31:0] u_r;
  always @(posedge CLK) u_r <= rom_q[31:0];
  wire [31:0] u = u_r;
  wire       ue_nm   = ue[`UC_NM];
  wire [2:0] ue_seq  = ue[`UC_SEQ];
  wire [1:0] ue_bus  = ue[`UC_BUS];
  wire [2:0] ue_addr = ue[`UC_ADDR];
  wire [1:0] ue_idu  = ue[`UC_IDU];
  wire [2:0] ue_op   = ue[`UC_OP];
  wire [2:0] ue_xfer = ue[`UC_XFER];
  wire [1:0] ue_a16  = ue[`UC_ADD16];
  wire       u_nm   = u[`UC_NM];
  wire [2:0] u_seq  = u[`UC_SEQ];
  wire [1:0] u_bus  = u[`UC_BUS];
  wire [2:0] u_addr = u[`UC_ADDR];
  wire [1:0] u_idu  = u[`UC_IDU];
  wire       u_rdw  = u[`UC_RDW];
  wire [2:0] u_op   = u[`UC_OP];
  wire [3:0] u_a    = u[`UC_A];
  wire [1:0] u_b    = u[`UC_B];
  wire [2:0] u_dst  = u[`UC_DST];
  wire       u_fl   = u[`UC_FL];
  wire [2:0] u_xfer = u[`UC_XFER];
  wire [1:0] u_a16  = u[`UC_ADD16];
  wire [1:0] u_ime  = u[`UC_IME];

  // ------------------------------------------------------------------ estados
  localparam [4:0] S_BOUND = 5'd0,  S_IDLE1 = 5'd1,  S_LOAD = 5'd2,  S_WAIT = 5'd4,
                   S_EXEC  = 5'd5,  S_RSP   = 5'd6,  S_ALU  = 5'd7,  S_WISSUE = 5'd8, S_WRSP = 5'd9,
                   S_X1    = 5'd10, S_X2    = 5'd11, S_IDU1 = 5'd12, S_IDU2 = 5'd13,  S_SEQ = 5'd14,
                   S_WBA   = 5'd15, S_WB1   = 5'd16, S_WB2  = 5'd17;
  // grupo multiciclo (destino) e o enable; register_balancing desligado para o XST nao mover estes FFs
  (* register_balancing = "no" *) reg ph;
  (* register_balancing = "no" *) reg [7:0] rq;
  (* register_balancing = "no" *) reg [3:0] fq;
  (* register_balancing = "no" *) reg fwe, wq;
  (* register_balancing = "no" *) reg [3:0] waq;
  reg         fresco;             // a borda deste M-ciclo ja chegou e nenhuma palavra nm=1 a usou ainda
  reg         ei_tog, halt_bug;
  (* register_balancing = "no" *) reg lo_c;
  (* register_balancing = "no" *) reg [7:0] lo_buf;
  reg  [7:0]  hi_buf;
  reg  [4:0]  ie_lat;
  reg  [15:0] idu_v;              // (b) par lido no S_IDU1; o +-1 e calculado do registrador no S_IDU2
  reg         idu_hi;             // byte alto do IDU pendente: escrito no S_SEQ

  // ------------------------------------------------------------------ registradores
  // LUT-RAM: 0 B, 1 C, 2 D, 3 E, 4 H, 5 L, 7 A (= campo r do opcode), 8 W, 9 Z
  reg  [7:0]  rf [0:15];
  reg  [15:0] PC, SP;
  reg  [3:0]  F;                  // Z N H C

  wire [1:0] p      = IR[5:4];
  wire [3:0] r_rs   = {1'b0, IR[2:0]};
  wire [3:0] r_rd   = {1'b0, IR[5:3]};
  wire [3:0] r_cbr  = {1'b0, IR2[2:0]};
  wire [3:0] r_stkh = (p == 2'd3) ? 4'd7 : {1'b0, p, 1'b0};
  wire [3:0] r_stkl = {1'b0, p, 1'b1};
  wire [3:0] p_hi   = (u_addr == `ADDR_HL) ? 4'd4 : (u_addr == `ADDR_WZ) ? 4'd8 :
                      (u_addr == `ADDR_RR) ? {1'b0, p, 1'b0} : {2'b00, IR[4], 1'b0};       // RRM: BC / DE
  wire       a_pc   = (u_addr == `ADDR_PC);
  wire       a_sp   = (u_addr == `ADDR_SP) | ((u_addr == `ADDR_RR) & (p == 2'd3));
  wire       a_ffz  = (u_addr == `ADDR_FFZ);
  wire       a_ffc  = (u_addr == `ADDR_FFC);
  // as mesmas decisoes, da palavra direto da BRAM (so S_EXEC)
  wire [3:0] p_hi_e  = (ue_addr == `ADDR_HL) ? 4'd4 : (ue_addr == `ADDR_WZ) ? 4'd8 :
                       (ue_addr == `ADDR_RR) ? {1'b0, p, 1'b0} : {2'b00, IR[4], 1'b0};
  wire       a_pc_e  = (ue_addr == `ADDR_PC);
  wire       a_sp_e  = (ue_addr == `ADDR_SP) | ((ue_addr == `ADDR_RR) & (p == 2'd3));
  wire       a_ffz_e = (ue_addr == `ADDR_FFZ);
  wire       a_ffc_e = (ue_addr == `ADDR_FFC);

  function [3:0] ra_a(input [3:0] s);
    case (s)
      `A_A: ra_a = 4'd7;  `A_Z: ra_a = 4'd9;  `A_W: ra_a = 4'd8;  `A_RS: ra_a = r_rs;  `A_RD: ra_a = r_rd;
      `A_STKH: ra_a = r_stkh;  `A_STKL: ra_a = r_stkl;  default: ra_a = r_cbr;
    endcase
  endfunction

  // portas de leitura da LUT-RAM: o endereco depende so do estado e da palavra
  reg  [3:0] ra1, ra2;
  always @(*) begin
    ra1 = ra_a(u_a); ra2 = (u_b == `B_Z) ? 4'd9 : r_rs;
    case (st)
      S_X1, S_X2: begin
        if (u_a16 == `ADD16_HLRR) begin ra1 = (st == S_X1) ? 4'd5 : 4'd4; ra2 = (st == S_X1) ? {1'b0, p, 1'b1} : {1'b0, p, 1'b0}; end
        else if (u_xfer == `XFER_SPHL || u_xfer == `XFER_PCHL) begin ra1 = 4'd4; ra2 = 4'd5; end
        else begin ra1 = 4'd8; ra2 = 4'd9; end                                         // WZ (e Z para PCE/SPE)
      end
      S_IDU1: begin ra1 = p_hi; ra2 = p_hi | 4'd1; end
      default: ;
    endcase
  end
  wire [7:0] rd1 = rf[ra1];
  wire [7:0] rd2 = rf[ra2];
  // (c) portas so do S_EXEC (endereco do acesso -> FF ADDR): o endereco vem da BRAM, por isso nao dividem porta com a
  //     escrita
  wire [3:0] ra1e = p_hi_e;
  wire [3:0] ra2e = a_ffz_e ? 4'd9 : a_ffc_e ? 4'd1 : (p_hi_e | 4'd1);
  wire [7:0] rd1e = rf[ra1e];
  wire [7:0] rd2e = rf[ra2e];

  wire [7:0] val_a = (u_a == `A_STKL && p == 2'd3) ? {F, 4'h0}
                   : (u_a == `A_PCH) ? PC[15:8] : (u_a == `A_PCL) ? PC[7:0]
                   : (u_a == `A_SPL) ? SP[7:0]  : (u_a == `A_SPH) ? SP[15:8] : rd1;
  wire [7:0] val_b = rd2;

  // ------------------------------------------------------------------ ALU com UM somador (M5.2b, passo A)
  // x + (y ^ {8{inv}}) + cin serve ADD ADC SUB SBC CP INC DEC, o DAA (correcao $00/$06/$60/$66 como operando, somada
  // ou subtraida por N) e as somas de 16 bits em duas passadas: S_X1 = byte baixo, S_X2 = byte alto com o carry da
  // passada 1 (ADD HL,rr; SP+e; PC+e).  O carry para o bit 4 (flag H) sai de s[4] ^ x[4] ^ y'[4], sem outro somador.
  wire [2:0] y  = IR[5:3];
  wire [2:0] yc = IR2[5:3];
  wire       x16 = (st == S_X1) | (st == S_X2);
  wire       hip = (st == S_X2);
  wire [7:0] ext = {8{rd2[7]}};                                   // byte alto de Z com sinal (ra2 = 9 no PCE/SPE)
  wire       daa_hi = F[0] | (~F[2] & (val_a > 8'h99));
  wire       daa_lo = F[1] | (~F[2] & (val_a[3:0] > 4'h9));
  reg  [7:0] ad_x, ad_y; reg ad_inv, ad_cin;
  always @(*) begin
    ad_x = val_a; ad_y = val_b; ad_inv = 1'b0; ad_cin = 1'b0;
    if (x16) begin
      case (u_a16)
        `ADD16_HLRR: begin ad_x = rd1; ad_y = (p == 2'd3) ? (hip ? SP[15:8] : SP[7:0]) : rd2; ad_cin = hip & lo_c; end
        `ADD16_PCE:  begin ad_x = hip ? PC[15:8] : PC[7:0]; ad_y = hip ? ext : rd2; ad_cin = hip & lo_c; end
        `ADD16_SPE:  begin ad_x = hip ? SP[15:8] : SP[7:0]; ad_y = hip ? ext : rd2; ad_cin = hip & lo_c; end
        default: ;
      endcase
    end
    else case (u_op)
      `OP_IRALU: case (y)
        3'd1:             ad_cin = F[0];                              // ADC
        3'd2, 3'd7: begin ad_inv = 1'b1; ad_cin = 1'b1;  end          // SUB, CP
        3'd3:       begin ad_inv = 1'b1; ad_cin = ~F[0]; end          // SBC
        default: ;
      endcase
      `OP_INC:   begin ad_y = 8'h00; ad_cin = 1'b1; end
      `OP_DEC:   begin ad_y = 8'h00; ad_inv = 1'b1; end               // a + $FF
      `OP_MISCA: begin ad_y = {1'b0, daa_hi, daa_hi, 2'b00, daa_lo, daa_lo, 1'b0}; ad_inv = F[2]; ad_cin = F[2]; end
      default: ;
    endcase
  end
  wire [7:0] ad_yy = ad_y ^ {8{ad_inv}};
  wire [8:0] ad_s  = {1'b0, ad_x} + {1'b0, ad_yy} + {8'd0, ad_cin};
  wire       ad_h  = ad_s[4] ^ ad_x[4] ^ ad_yy[4];               // carry para o bit 4
  wire       ad_c  = ad_s[8];
  wire       ad_z  = (ad_s[7:0] == 8'd0);

  reg  [7:0] alu_r; reg [3:0] alu_f; reg alu_wr; reg c;
  always @(*) begin
    alu_r = val_a; alu_f = F; alu_wr = 1'b1; c = 1'b0;
    case (u_op)
      `OP_MOV: ;
      `OP_IRALU: case (y)
        3'd0, 3'd1:       begin alu_r = ad_s[7:0]; alu_f = {ad_z, 1'b0, ad_h, ad_c}; end
        3'd2, 3'd3:       begin alu_r = ad_s[7:0]; alu_f = {ad_z, 1'b1, ~ad_h, ~ad_c}; end
        3'd7:             alu_f = {ad_z, 1'b1, ~ad_h, ~ad_c};                           // CP: nao escreve A
        3'd4:    begin alu_r = val_a & val_b; alu_f = {(alu_r == 8'd0), 3'b010}; end
        3'd5:    begin alu_r = val_a ^ val_b; alu_f = {(alu_r == 8'd0), 3'b000}; end
        default: begin alu_r = val_a | val_b; alu_f = {(alu_r == 8'd0), 3'b000}; end
      endcase
      `OP_INC: begin alu_r = ad_s[7:0]; alu_f = {ad_z, 1'b0,  ad_h, F[0]}; end
      `OP_DEC: begin alu_r = ad_s[7:0]; alu_f = {ad_z, 1'b1, ~ad_h, F[0]}; end
      `OP_ROTA: begin
        case (y[1:0])
          2'd0:    begin c = val_a[7]; alu_r = {val_a[6:0], val_a[7]}; end
          2'd1:    begin c = val_a[0]; alu_r = {val_a[0], val_a[7:1]}; end
          2'd2:    begin c = val_a[7]; alu_r = {val_a[6:0], F[0]}; end
          default: begin c = val_a[0]; alu_r = {F[0], val_a[7:1]}; end
        endcase
        alu_f = {3'b000, c};
      end
      `OP_MISCA: case (y[1:0])
        2'd0:    begin alu_r = ad_s[7:0]; alu_f = {ad_z, F[2], 1'b0, daa_hi}; end      // DAA
        2'd1:    begin alu_r = ~val_a; alu_f = {F[3], 2'b11, F[0]}; end              // CPL
        2'd2:    alu_f = {F[3], 3'b001};                                              // SCF
        default: alu_f = {F[3], 2'b00, ~F[0]};                                        // CCF
      endcase
      `OP_CB: case (IR2[7:6])
        2'd0: begin
          case (yc)
            3'd0:    begin c = val_a[7]; alu_r = {val_a[6:0], val_a[7]}; end
            3'd1:    begin c = val_a[0]; alu_r = {val_a[0], val_a[7:1]}; end
            3'd2:    begin c = val_a[7]; alu_r = {val_a[6:0], F[0]}; end
            3'd3:    begin c = val_a[0]; alu_r = {F[0], val_a[7:1]}; end
            3'd4:    begin c = val_a[7]; alu_r = {val_a[6:0], 1'b0}; end
            3'd5:    begin c = val_a[0]; alu_r = {val_a[7], val_a[7:1]}; end
            3'd6:    begin c = 1'b0;     alu_r = {val_a[3:0], val_a[7:4]}; end
            default: begin c = val_a[0]; alu_r = {1'b0, val_a[7:1]}; end
          endcase
          alu_f = {(alu_r == 8'd0), 2'b00, c};
        end
        2'd1:    begin alu_wr = 1'b0; alu_f = {~val_a[yc], 2'b01, F[0]}; end    // BIT
        2'd2:    alu_r = val_a & ~(8'd1 << yc);                                   // RES
        default: alu_r = val_a |  (8'd1 << yc);                                   // SET
      endcase
      default: alu_wr = 1'b0;                                                     // NOP
    endcase
  end
  wire       alu_on = (u_op != `OP_NOP) & ~(u_seq == `SEQ_CBDISP & IR2[2:0] == 3'd6);
  wire [3:0] wa_dst = (u_dst == `DST_A) ? 4'd7 : (u_dst == `DST_Z) ? 4'd9 : (u_dst == `DST_RD) ? r_rd : r_cbr;

  // ------------------------------------------------------------------ 16 bits
  wire [15:0] par_v  = idu_v;
  wire        idu_dec_c = (u_idu == `IDU_DEC) | ((u_idu == `IDU_IR4) & IR[4]);
`ifdef SM83U_IDU_DEC_REG
  // Reserva de temporizacao (desligada; para o par integrado se o caminho u_r -> somador do IDU -> rf faltar):
  // idu_dec so e usado no S_IDU2, e u_r e IR nao mudam entre o S_IDU1 e o S_IDU2 -> registrar no S_IDU1 da o mesmo
  // valor no mesmo CLK (1 FF, 0 CLK) e tira a decodificacao do campo IDU do caminho do somador.
  reg         idu_dec_r;
  always @(posedge CLK) if (st == S_IDU1) idu_dec_r <= idu_dec_c;
  wire        idu_dec = idu_dec_r;
`else
  wire        idu_dec = idu_dec_c;
`endif
  wire [15:0] par_n  = idu_dec ? par_v - 16'd1 : par_v + 16'd1;
  wire        cc_ok  = IR[4] ? (F[0] ^ ~IR[3]) : (F[3] ^ ~IR[3]);                           // NZ Z NC C
  wire [4:0]  pend   = IE & IF;
  wire [4:0]  q_int  = ie_lat & IF;
  wire [2:0]  q_bit  = q_int[0] ? 3'd0 : q_int[1] ? 3'd1 : q_int[2] ? 3'd2 : q_int[3] ? 3'd3 : 3'd4;

  // porta de escrita da LUT-RAM: combinacional no estado ATUAL (escreve no fim deste CLK; le-se no seguinte)
  wire        par_lut = (u_idu != `IDU_NONE) & ~a_pc & ~a_sp & ~a_ffz & ~a_ffc;
  reg         we; reg [3:0] wa; reg [7:0] wd;
  always @(*) begin
    we = 1'b0; wa = 4'd0; wd = 8'h00;
    case (st)
      S_RSP: if (RSP & (u_seq != `SEQ_DISPATCH) & (u_seq != `SEQ_CBDISP)) begin we = 1'b1; wa = u_rdw ? 4'd8 : 4'd9; wd = RDATA; end
      S_WBA, S_WB1, S_WB2: if (wq) begin we = 1'b1; wa = waq; wd = rq; end
      S_X1:
        if ((u_xfer == `XFER_RRWZ || u_xfer == `XFER_STKWZ) && p != 2'd3) begin we = 1'b1; wa = {1'b0, p, 1'b1}; wd = rd2; end
      S_X2:
        if ((u_xfer == `XFER_RRWZ || u_xfer == `XFER_STKWZ) && p != 2'd3) begin we = 1'b1; wa = {1'b0, p, 1'b0}; wd = rd1; end
        else if (u_xfer == `XFER_STKWZ && p == 2'd3) begin we = 1'b1; wa = 4'd7; wd = rd1; end
      S_IDU2: begin we = 1'b1; wa = p_hi | 4'd1; wd = par_n[7:0]; end
      S_SEQ:  if (idu_hi) begin we = 1'b1; wa = p_hi; wd = hi_buf; end
      default: ;
    endcase
  end
  always @(posedge CLK) if (we) rf[wa] <= wd;

  wire need_x1  = (u_xfer != `XFER_NO) | (u_a16 != `ADD16_NO);
  wire need_x2  = (u_xfer == `XFER_RRWZ) | (u_xfer == `XFER_STKWZ) | (u_a16 != `ADD16_NO);   // 16 bits: 2 passadas
  wire need_idu = par_lut;                                              // so pares da LUT-RAM (PC/SP agem no S_EXEC)
  wire [4:0] prox_idu = need_idu ? S_IDU1 : S_SEQ;
  wire [4:0] prox_x   = need_x1 ? S_X1 : prox_idu;
  // (c) as mesmas decisoes no S_EXEC, da palavra direto da BRAM
  wire       idu_dec_e = (ue_idu == `IDU_DEC) | ((ue_idu == `IDU_IR4) & IR[4]);
  wire       par_lut_e = (ue_idu != `IDU_NONE) & ~a_pc_e & ~a_sp_e & ~a_ffz_e & ~a_ffc_e;
  wire       need_x1_e = (ue_xfer != `XFER_NO) | (ue_a16 != `ADD16_NO);
  wire [4:0] prox_x_e  = need_x1_e ? S_X1 : par_lut_e ? S_IDU1 : S_SEQ;
  wire       alu_on_e  = (ue_op != `OP_NOP) & ~(ue_seq == `SEQ_CBDISP & IR2[2:0] == 3'd6);

  assign busca_chega = (st == S_RSP) & RSP & (u_seq == `SEQ_DISPATCH);
  assign BUSY    = ~(st == S_BOUND | st == S_WAIT | st == S_IDLE1);
  // enable do grupo multiciclo (para a assercao do testbench e para documentar a restricao)
  wire   mc_en   = ph & ((st == S_ALU) | ((st == S_X1 | st == S_X2) & (u_a16 != `ADD16_NO)));
  assign HLT_RSP = HLT_REQ & (st == S_BOUND) & ~HALTED & ~STOPPED;

  // ------------------------------------------------------------------ sequenciador
  always @(posedge CLK) begin
    REQ <= 1'b0; NEW_OP <= 1'b0; STOP_SWITCH <= 1'b0;
    if (BUS_EDGE) IC <= 5'd0;
    if (RST) begin
      st <= S_BOUND; uaddr <= `UA_FETCH; PC <= 16'h0000; SP <= 16'h0000; F <= 4'h0; IR <= 8'h00; IR2 <= 8'h00;
      IME <= 1'b0; ei_tog <= 1'b0; halt_bug <= 1'b0; HALTED <= 1'b0; STOPPED <= 1'b0; BOUND <= 1'b1; fresco <= 1'b0;
      REQ_WR <= 1'b0; REQ_FETCH <= 1'b0; ADDR <= 16'h0000; WDATA <= 8'h00; IC <= 5'd0; OP <= 8'h00; CB <= 1'b0;
      lo_c <= 1'b0; hi_buf <= 8'h00; lo_buf <= 8'h00; idu_v <= 16'h0000; idu_hi <= 1'b0; ph <= 1'b0; rq <= 8'h00; fq <= 4'h0; fwe <= 1'b0; wq <= 1'b0; waq <= 4'd0; ie_lat <= 5'd0;
    end
    else case (st)
      // fronteira: na borda decide despacho de interrupcao, busca, ou fica parado
      S_BOUND: if (BUS_EDGE & ~STALL & ~HLT_RSP) begin
        if (STOPPED) begin if (~BTN_IDLE) STOPPED <= 1'b0; end
        else if (HALTED & ~|pend) ;
        else begin
          if (ei_tog) begin IME <= 1'b1; ei_tog <= 1'b0; end
          if (HALTED & ~IME) begin HALTED <= 1'b0; st <= S_IDLE1; end               // acorda sem despacho (M5.3)
          else begin
            HALTED <= 1'b0; BOUND <= 1'b0; fresco <= 1'b1;
            uaddr <= (IME & |pend) ? `UA_INT : `UA_FETCH;
            st <= S_LOAD;
          end
        end
      end
      S_IDLE1: if (BUS_EDGE) begin BOUND <= 1'b0; fresco <= 1'b1; uaddr <= `UA_FETCH; st <= S_LOAD; end
      // a BRAM devolve rom[uaddr] no CLK seguinte
      S_LOAD: st <= S_EXEC;
      S_WAIT: if (BUS_EDGE) begin fresco <= 1'b1; st <= S_EXEC; end
      // palavra na saida da BRAM: se abre M-ciclo e a borda ainda nao chegou para ela, espera; senao executa ja.
      // O endereco do acesso e travado aqui; o IDU de PC/SP age neste mesmo CLK (o endereco ja foi travado).
      // (c) aqui so a palavra direto da BRAM (ue_*, *_e): u_r ainda tem a palavra anterior neste CLK
      S_EXEC: if (ue_nm & ~fresco) st <= S_WAIT;
      else begin
        fresco <= 1'b0; ie_lat <= IE;
        ADDR <= a_pc_e ? PC : a_sp_e ? SP : (a_ffz_e | a_ffc_e) ? {8'hFF, rd2e} : {rd1e, rd2e};
        if (ue_seq == `SEQ_DISPATCH && halt_bug) halt_bug <= 1'b0;               // bug do HALT: esta busca nao avanca
        else if (ue_idu != `IDU_NONE && a_pc_e) PC <= idu_dec_e ? PC - 16'd1 : PC + 16'd1;
        else if (ue_idu != `IDU_NONE && a_sp_e) SP <= idu_dec_e ? SP - 16'd1 : SP + 16'd1;
        if (ue_bus == `BUS_RD) begin
          REQ <= 1'b1; REQ_WR <= 1'b0; REQ_FETCH <= (ue_seq == `SEQ_DISPATCH); st <= S_RSP;
        end
        else if (ue_bus == `BUS_WR) st <= alu_on_e ? S_ALU : S_WISSUE;         // escrita: ALU primeiro, se houver
        else st <= alu_on_e ? S_ALU : prox_x_e;
      end
      S_RSP: if (RSP) begin
        if (u_seq == `SEQ_DISPATCH) begin IR <= RDATA; OP <= RDATA; CB <= 1'b0; end
        else if (u_seq == `SEQ_CBDISP) begin IR2 <= RDATA; CB <= 1'b1; end
        else begin end
        // no CBDISP o IR2 so vale no CLK seguinte: a decisao "tem ALU?" usa o byte que esta chegando
        st <= ((u_op != `OP_NOP) & ~((u_seq == `SEQ_CBDISP) & (RDATA[2:0] == 3'd6))) ? S_ALU : prox_x;
      end
      // calculo em 2 CLK: ph = 0 (as entradas assentam), ph = 1 (enable: grava o grupo multiciclo)
      S_ALU: if (!ph) ph <= 1'b1;
             else begin
               ph <= 1'b0; rq <= alu_r; fq <= alu_f; fwe <= u_fl; wq <= alu_wr & (u_dst != `DST_NO); waq <= wa_dst;
               st <= S_WBA;
             end
      S_WBA: begin if (fwe) F <= fq; st <= (u_bus == `BUS_WR) ? S_WISSUE : prox_x; end
      S_WB1: begin if (fwe) F <= fq; st <= need_x2 ? S_X2 : prox_idu; end
      S_WB2: begin
        if (fwe) F <= fq;
        if (u_a16 == `ADD16_PCE) PC <= {rq, lo_buf};
        else if (u_a16 == `ADD16_SPE && !IR[4]) SP <= {rq, lo_buf};
        st <= prox_idu;
      end
      S_WISSUE: begin                                           // 'a' ja reflete a ALU deste passo
        REQ <= 1'b1; REQ_WR <= 1'b1; REQ_FETCH <= 1'b0; WDATA <= val_a; st <= S_WRSP;
      end
      S_WRSP: if (RSP) st <= prox_x;
      // xfer / add16, passada 1
      S_X1: if (u_a16 != `ADD16_NO) begin
        if (!ph) ph <= 1'b1;
        else begin
          ph <= 1'b0; lo_c <= ad_c; lo_buf <= ad_s[7:0]; rq <= ad_s[7:0];
          fq <= {2'b00, ad_h, ad_c}; fwe <= (u_a16 == `ADD16_SPE);                 // SP+e: flags do byte baixo
          wq <= (u_a16 == `ADD16_HLRR) | ((u_a16 == `ADD16_SPE) & IR[4]); waq <= 4'd5;   // L
          st <= S_WB1;
        end
      end
      else begin
        case (u_xfer)
          `XFER_PCWZ:  PC <= {rd1, rd2};
          `XFER_RRWZ:  if (p == 2'd3) SP <= {rd1, rd2}; else begin end
          `XFER_STKWZ: if (p == 2'd3) F <= rd2[7:4];   else begin end
          `XFER_SPHL:  SP <= {rd1, rd2};
          `XFER_PCHL:  PC <= {rd1, rd2};
          `XFER_PCRST: PC <= {10'd0, IR[5:3], 3'd0};
          `XFER_PCINT: begin
            IME <= 1'b0;
            if (|q_int) begin PC <= {9'd0, 2'b01, q_bit, 3'd0}; IC <= 5'd1 << q_bit; end
            else PC <= 16'h0000;
          end
          default: ;
        endcase
        case (u_a16)
          default: ;
        endcase
        st <= need_x2 ? S_X2 : prox_idu;
      end
      // passada 2: bytes altos
      S_X2: if (u_a16 != `ADD16_NO) begin
        if (!ph) ph <= 1'b1;
        else begin
          ph <= 1'b0; rq <= ad_s[7:0];
          fq <= {F[3], 1'b0, ad_h, ad_c}; fwe <= (u_a16 == `ADD16_HLRR);         // ADD HL: H do bit 11, C do 15
          wq <= (u_a16 == `ADD16_HLRR) | ((u_a16 == `ADD16_SPE) & IR[4]); waq <= 4'd4;   // H
          st <= S_WB2;
        end
      end
      else begin
        if ((u_xfer == `XFER_RRWZ || u_xfer == `XFER_STKWZ) && p != 2'd3) begin end
        else if (u_xfer == `XFER_STKWZ && p == 2'd3) begin end
        st <= prox_idu;
      end
      // IDU no par enderecado: PC/SP direto; pares da LUT-RAM em duas escritas
      // (b) 1o CLK so le o par (ROM -> endereco -> LUT-RAM -> FF); 2o soma +-1 do FF e escreve o byte baixo;
      //     o byte alto vai no S_SEQ (que nao escreve no rf): o mesmo numero de CLKs de antes
      S_IDU1: begin idu_v <= {rd1, rd2}; st <= S_IDU2; end
      S_IDU2: begin hi_buf <= par_n[15:8]; idu_hi <= 1'b1; st <= S_SEQ; end
      // IME e sequencia
      S_SEQ: begin
        idu_hi <= 1'b0;
        case (u_ime)
          `IME_DI:   begin IME <= 1'b0; ei_tog <= 1'b0; end
          `IME_EI:   if (!IME) ei_tog <= 1'b1;
          `IME_RETI: IME <= 1'b1;
          default: ;
        endcase
        case (u_seq)
          `SEQ_NEXT:     begin uaddr <= uaddr + 9'd1; st <= S_LOAD; end
          `SEQ_ENDNCC:   if (cc_ok) begin uaddr <= uaddr + 9'd1; st <= S_LOAD; end
                         else begin st <= S_BOUND; BOUND <= 1'b1; end
          `SEQ_DISPATCH: begin NEW_OP <= 1'b1; uaddr <= disp_ua; st <= S_LOAD; end   // a porta A ja tem a palavra do IR
          `SEQ_CBDISP:   if (IR2[2:0] != 3'd6) begin st <= S_BOUND; BOUND <= 1'b1; end
                         else begin uaddr <= (IR2[7:6] == 2'd1) ? `UA_CBHLBIT : `UA_CBHLRMW; st <= S_LOAD; end
          `SEQ_HALT: begin
            st <= S_BOUND; BOUND <= 1'b1;
            if (|pend) begin if (IME) PC <= PC - 16'd1; else halt_bug <= 1'b1; end
            else HALTED <= 1'b1;
          end
          `SEQ_STOP:
            if (|pend) begin st <= S_BOUND; BOUND <= 1'b1; end                     // o 2o byte executa como opcode
            else begin
              if (KEY1_ARMED & CGB_MODE & BTN_IDLE) STOP_SWITCH <= 1'b1;
              else STOPPED <= BTN_IDLE;
              uaddr <= `UA_STOPRD; st <= S_LOAD;                                   // o byte pulado custa um M-ciclo
            end
          default: begin st <= S_BOUND; BOUND <= 1'b1; end                         // END
        endcase
      end
      default: st <= S_BOUND;
    endcase
  end
endmodule
