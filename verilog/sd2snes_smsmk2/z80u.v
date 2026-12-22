// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormSMS (GPL-2.0-only)
//
// z80u.v -- Z80 nossa, microcodificada (escrita do zero; metodo da sm83u_mc do GBC).  Interface fixa no Z1 (a mesma do
//   interface de teste da bancada).  Executa a ROM de microcodigo (z80u_rom.v), a mesma que o nosso simulador roda
//   contra a suite de testes por instrucao.
//
// Como anda:
//   * cada microinstrucao gasta 't' T-estados (campo t; 0 = continua na mesma janela); o acesso a memoria sai no 1o ce
//     depois do comeco da janela (2o T-estado), o de I/O e o reconhecimento da INT no 2o ce (3o T-estado);
//   * entre dois ce ha 26-27 clk: a microinstrucao e executada em passos de 1 clk sobre um banco de registradores em
//     LUT-RAM 32 x 8 (porta de escrita registrada + porta de leitura, com desvio da escrita pendente), lendo os operandos
//     um por vez; A, F, R, DL, IR e o estado ficam em flip-flops;
//   * ordem do passo (igual ao simulador): leitura -> ALU -> dado da escrita -> xfer/adr -> idu -> ime -> seq;
//   * a microinstrucao seguinte e buscada durante a janela atual e comeca no ce que fecha a janela.
// Multiciclo de 2 clk (ucf.extra), como na sm83u_mc:
//   * mc_s*: seletores de registrador ja decodificados (enderecos fisicos do banco) da microinstrucao que esta na saida
//     da ROM; andam todo clk e sao copiados em s_* no comeco da microinstrucao, >= 2 clk depois de a ROM e o contexto
//     (IR, prefixo, memix, banco) pararem;
//   * mc_a*: saida da ALU, capturada 2 clk depois do ultimo operando, com o habilitador alu_cap (fora do grupo de origem).
// Depuracao (so simulacao, Z80U_DBG): dbg_atraso acusa um passo que passou do seu ce OU um valor multiciclo que nao bate
//   com o calculo direto (as duas hipoteses do multiciclo conferidas em todo passo); dbg_folga = menor folga em clk.
`timescale 1ns / 1ps
(* register_balancing = "no" *)   // o balanceamento puxava operandos para dentro da ALU (caminho de 1 clk novo)
module z80u (
  input             clk,
  input             ce,
  input             reset_n,
  output reg        bus_go,
  output reg [15:0] bus_a,
  output reg        bus_wr,
  output reg        bus_io,
  output reg        bus_m1,
  output reg [7:0]  bus_do,
  input      [7:0]  bus_di,
  input             wait_n,
  input             int_n,
  input             nmi_n,
  output            halt_n,
  output            espera         // o ce de agora seria segurado (passo parado esperando a memoria): so medida
`ifdef Z80U_DBG
 ,output reg        dbg_fim,       // pulso no fim de cada instrucao (ou ciclo de HALT, ou entrada de interrupcao)
  output reg [15:0] dbg_tl,        // T-estados logicos desde o reset (soma dos campos t)
  output reg        dbg_atraso,    // fica em 1 se algum passo passou do seu ce ou se o multiciclo foi violado
  output reg [7:0]  dbg_folga      // menor folga vista, em clk, antes do ce em que o passo tinha de estar pronto
`endif
);
`include "z80u_gerado.vh"

  // ------------------------------------------------------------------------------------------------ ROM
  reg  [8:0]  ua; wire [35:0] uq; wire [8:0] daq; wire [8:0] daa;
  z80u_rom u_rom (.clk(clk), .da_a(daa), .da_q(daq), .ub_a(ua), .ub_q(uq));

  // ------------------------------------------------------------------------- banco de registradores
  // fisico: 0-5 B C D E H L (banco 0), 8-13 (banco 1), 6 W, 7 Z, 14 I, 16 IXH 17 IXL 18 IYH 19 IYL 20 SPH 21 SPL
  // 22 PCH 23 PCL 24 A' 25 F'.  Fora do banco: 26 A, 27 F, 28 R, 29 DL, 31 nenhum (le 0)
  localparam [4:0] I_B = 0, I_C = 1, I_D = 2, I_E = 3, I_H = 4, I_L = 5, I_W = 6, I_Z = 7, I_I = 14,
                   I_SPH = 20, I_SPL = 21, I_PCH = 22, I_PCL = 23, I_AA = 24, I_FA = 25, I_A = 26, I_F = 27, I_R = 28,
                   I_DL = 29, I_NADA = 31;
  (* ram_style = "distributed" *) reg [7:0] rf [0:31];   // LUT-RAM: leitura no mesmo clk (o XST queria RAMB16)
  reg  [4:0] rfi;            // leitura: endereco fisico (o dado sai no mesmo clk, rd8)
  reg  [4:0] rfwp;           // escrita: endereco fisico, gravado no clk seguinte (registrada)
  reg        rfwe; reg [7:0] rfwd;
  reg        bank; reg [1:0] exdh;
  reg  [7:0] A, F, R, DL, IR;
  wire [7:0] rfq = (rfwe && rfwp == rfi) ? rfwd : rf[rfi];        // desvio da escrita pendente
  wire [7:0] rd8 = (rfi == I_A) ? A : (rfi == I_F) ? F : (rfi == I_R) ? R : (rfi == I_DL) ? DL :
                   (rfi == I_NADA) ? 8'h00 : rfq;
  always @(posedge clk) if (rfwe && rfwp < 5'd26) rf[rfwp] <= rfwd;
  integer k0; initial for (k0 = 0; k0 < 32; k0 = k0 + 1) rf[k0] = 8'h00;   // = INIT da LUT-RAM no hardware

  // ------------------------------------------------------------------------------- microinstrucao corrente
  reg  [35:0] uw;
  wire [4:0]  brd   = f_br(uw[`UW_BR]);   wire [2:0] m_bus = brd[4:2]; wire [1:0] m_rdw = brd[1:0];
  wire [5:0]  amd   = f_am(uw[`UW_AM]);   wire [3:0] m_addr = amd[5:2]; wire [1:0] m_idu = amd[1:0];
  wire [4:0]  m_op  = uw[`UW_OP];
  wire [5:0]  sqd   = f_sq(uw[`UW_SQ]);   wire [2:0] m_seq = sqd[5:3]; wire [2:0] m_cnd = sqd[2:0];
  wire [8:0]  espd  = f_esp(uw[`UW_ESP]); wire [3:0] m_xfer = espd[8:5]; wire [1:0] m_adr = espd[4:3];
  wire [2:0]  m_ime = espd[2:0];
  wire        m_fl  = f_fl(m_op);
  wire        m_bv  = (mb_de(uw) != B_NONE);

  // --------------------------------------------------------------------------------------- estado da CPU
  reg [1:0] pfx, tbl; reg memix; reg [8:0] uret;
  reg iff1, iff2; reg [1:0] im; reg ei, ei_i, p, ldair, fchg, halted, nmi_pend, nmi_q, bcnz, bnz;
  reg [7:0] q;
  assign halt_n = ~halted;

  // ------------------------------------------------------- decodificacao dos seletores (enderecos fisicos)
  // Tudo por argumento (uma funcao num assign so e reavaliada quando mudam os argumentos).
  // c = {IR, pfx, memix, banco, exdh}: IR = c[12:5], pfx = c[4:3], memix = c[2], banco = c[1]... ver cxv abaixo.
  function [4:0] fis(input [4:0] id, input bk, input [1:0] ex);   // logico -> fisico (EXX e EX DE,HL)
    fis = (id < 5'd6) ? {1'b0, bk, (ex[bk] && id[2:1] != 2'b00) ? id[2:0] ^ 3'b110 : id[2:0]} : id;
  endfunction
  function [2:0] mb_de(input [35:0] w);   // b logico: implicitos (16 bits: PL/PH; BIT de memoria: W) e o campo
    reg [4:0] o; reg [4:0] br;
    begin
      o = w[`UW_OP]; br = f_br(w[`UW_BR]);
      mb_de = (o == OP_ADDL || o == OP_ADCL || o == OP_SBCL) ? B_PL :
              (o == OP_ADDH || o == OP_ADCH || o == OP_SBCH) ? B_PH :
              (o == OP_CB && br[4:2] == BS_MR) ? B_W : f_b2(w[`UW_B]);
    end
  endfunction
  // contexto: {IR[7:0], pfx[1:0], memix, bank, exdh[1:0]} = 14 bits
  function [4:0] fhh(input [13:0] c); fhh = (c[5:4] == 2'd1) ? 5'd16 : (c[5:4] == 2'd2) ? 5'd18 : fis(I_H, c[2], c[1:0]); endfunction
  function [4:0] fhl(input [13:0] c); fhl = (c[5:4] == 2'd1) ? 5'd17 : (c[5:4] == 2'd2) ? 5'd19 : fis(I_L, c[2], c[1:0]); endfunction
  function [4:0] r8(input [2:0] k, input [13:0] c);
    if (k == 3'd6) r8 = I_NADA;
    else if (k == 3'd7) r8 = I_A;
    else if ((k == 3'd4 || k == 3'd5) && c[5:4] != 2'd0 && !c[3]) r8 = (k == 3'd4) ? fhh(c) : fhl(c);
    else r8 = fis({2'b00, k}, c[2], c[1:0]);
  endfunction
  function [9:0] par(input [1:0] k, input [13:0] c);   // {alto, baixo}; par 3 = AF se IR[7]=1, SP se 0
    case (k)
      2'd0: par = {fis(I_B, c[2], c[1:0]), fis(I_C, c[2], c[1:0])};
      2'd1: par = {fis(I_D, c[2], c[1:0]), fis(I_E, c[2], c[1:0])};
      2'd2: par = {fhh(c), fhl(c)};
      default: par = c[13] ? {I_A, I_F} : {I_SPH, I_SPL};
    endcase
  endfunction
  // IR dentro de c: IR[7] = c[13], IR[5:4] = c[11:10], IR[5:3] = c[11:9], IR[4] = c[10], IR[2:0] = c[8:6]
  function [4:0] sel_a(input [3:0] s, input [13:0] c);
    reg [9:0] q2;
    begin
      q2 = par(c[11:10], c);
      case (s)
        A_A: sel_a = I_A;        A_Z: sel_a = I_Z;        A_DL: sel_a = I_DL;
        A_RS: sel_a = r8(c[8:6], c); A_RD: sel_a = r8(c[11:9], c);
        A_PH: sel_a = q2[9:5];   A_PL: sel_a = q2[4:0];   A_HM: sel_a = fhh(c);  A_LM: sel_a = fhl(c);
        A_PCH: sel_a = I_PCH;    A_PCL: sel_a = I_PCL;    A_B: sel_a = fis(I_B, c[2], c[1:0]); A_I: sel_a = I_I;
        default: sel_a = I_R;
      endcase
    end
  endfunction
  function [4:0] sel_d(input [3:0] s, input [13:0] c);
    reg [9:0] q2;
    begin
      q2 = par(c[11:10], c);
      case (s)
        DST_A: sel_d = I_A;      DST_W: sel_d = I_W;      DST_DL: sel_d = I_DL;
        DST_RS: sel_d = r8(c[8:6], c); DST_RD: sel_d = r8(c[11:9], c);
        DST_PL: sel_d = q2[4:0]; DST_PH: sel_d = q2[9:5]; DST_HM: sel_d = fhh(c); DST_LM: sel_d = fhl(c);
        DST_PCH: sel_d = I_PCH;  DST_PCL: sel_d = I_PCL;  DST_B: sel_d = fis(I_B, c[2], c[1:0]); DST_I: sel_d = I_I;
        DST_R: sel_d = I_R;
        default: sel_d = I_NADA;
      endcase
    end
  endfunction
  function [4:0] sel_b(input [2:0] s, input [13:0] c);
    reg [9:0] q2;
    begin
      q2 = par(c[11:10], c);
      case (s)
        B_Z: sel_b = I_Z; B_RS: sel_b = r8(c[8:6], c); B_PL: sel_b = q2[4:0]; B_PH: sel_b = q2[9:5];
        B_DL: sel_b = I_DL; B_W: sel_b = I_W;
        default: sel_b = I_NADA;
      endcase
    end
  endfunction
  function [9:0] sel_end(input [3:0] s, input [13:0] c);   // par do endereco
    case (s)
      ADDR_PC: sel_end = {I_PCH, I_PCL};   ADDR_SP: sel_end = {I_SPH, I_SPL};
      ADDR_HLM: sel_end = c[3] ? {I_W, I_Z} : {fhh(c), fhl(c)};
      ADDR_WZ: sel_end = {I_W, I_Z};
      ADDR_BC: sel_end = {fis(I_B, c[2], c[1:0]), fis(I_C, c[2], c[1:0])};
      ADDR_DE: sel_end = {fis(I_D, c[2], c[1:0]), fis(I_E, c[2], c[1:0])};
      ADDR_RR: sel_end = par(c[11:10], c); ADDR_RB: sel_end = par({1'b0, c[10]}, c);
      default: sel_end = {I_A, I_Z};       // PORTN = A:Z
    endcase
  endfunction
  // todos os seletores de uma microinstrucao: {a, b, dst, end_alto, end_baixo, x, y, z, hl_alto, hl_baixo} = 50 bits
  function [49:0] dec(input [35:0] w, input [13:0] c);
    reg [4:0] o, ix, iy, iz; reg [5:0] am; reg [9:0] e;
    begin
      o = w[`UW_OP]; am = f_am(w[`UW_AM]); e = sel_end(am[5:2], c);
      ix = (o == OP_IOBF || o == OP_BLKF) ? fis(I_B, c[2], c[1:0]) : I_NADA;
      iy = (o == OP_IOBF) ? (c[6] ? fis(I_L, c[2], c[1:0]) : fis(I_C, c[2], c[1:0])) : (o == OP_BLKF) ? I_PCH : I_NADA;
      iz = (o == OP_BLKF) ? I_PCL : I_NADA;
      dec = {sel_a(w[`UW_A], c), sel_b(mb_de(w), c), sel_d(w[`UW_DST], c), e, ix, iy, iz, fhh(c), fhl(c)};
    end
  endfunction
  wire [13:0] cxv = {IR, pfx, memix, bank, exdh};
  // multiciclo: decodifica a palavra que esta na saida da ROM, todo clk (2 clk de prazo)
  (* register_balancing = "no", keep = "true" *) reg [49:0] mc_s;
  always @(posedge clk) mc_s <= dec(uq, cxv);
  reg  [49:0] s_;                     // copia do comeco da microinstrucao
  wire [4:0] ia = s_[49:45], ib = s_[44:40], idst = s_[39:35], eah = s_[34:30], eal = s_[29:25],
             ix_ = s_[24:20], iy_ = s_[19:15], iz_ = s_[14:10], hlh = s_[9:5], hll = s_[4:0];

  wire       lebus = (m_bus == BS_M1 || m_bus == BS_MR || m_bus == BS_MROP || m_bus == BS_IOR || m_bus == BS_INTA);
  wire       escbus = (m_bus == BS_MW || m_bus == BS_IOW);
  wire       xf_end = (m_xfer == XFER_WZA1 || m_xfer == XFER_WZAD || m_xfer == XFER_WZAL1);
  wire       precisa_end = (m_bus != BS_NONE) || (m_idu != IDU_NONE) || xf_end;

  // ------------------------------------------------------------------------------------------------- ALU
  reg  [7:0] av, bvv, xv, yv, zv; wire [7:0] ares, afo; wire awres, awf;
  z80u_alu u_alu (.op(m_op), .ir(IR), .a(av), .b(bvv), .bval(m_bv), .x(xv), .y(yv), .z(zv), .acc(A), .F(F),
                  .q(q), .iff2(iff2), .bcnz(bcnz), .res(ares), .wres(awres), .fo(afo), .wf(awf));
  // captura com prazo de 2 clk: alu_cap vale 1 no clk em que a captura acontece (fora do grupo de origem do multiciclo)
  reg alu_cap;
  (* register_balancing = "no", keep = "true" *) reg [7:0] mc_ar, mc_af;
  (* register_balancing = "no", keep = "true" *) reg       mc_aw, mc_awf;
  always @(posedge clk) if (alu_cap) begin mc_ar <= ares; mc_af <= afo; mc_aw <= awres; mc_awf <= awf; end

  // condicoes (registradas: F e bnz param >= 2 clk antes do fim do passo)
  function cc3(input [2:0] k, input [7:0] f);
    case (k)
      3'd0: cc3 = ~f[6]; 3'd1: cc3 = f[6]; 3'd2: cc3 = ~f[0]; 3'd3: cc3 = f[0];
      3'd4: cc3 = ~f[2]; 3'd5: cc3 = f[2]; 3'd6: cc3 = ~f[7]; default: cc3 = f[7];
    endcase
  endfunction
  function fcc(input [2:0] cnd, input [7:0] ir, input [7:0] f, input bz);
    case (cnd)
      CND_CC3: fcc = cc3(ir[5:3], f);
      CND_JPC: fcc = ir[0] | cc3(ir[5:3], f);
      CND_JRC: fcc = (ir == 8'h18) | cc3({1'b0, ir[4:3]}, f);
      CND_BNZ: fcc = bz;
      CND_PV:  fcc = f[2];
      CND_CPR: fcc = f[2] & ~f[6];
      default: fcc = ~f[6];
    endcase
  endfunction
  reg ccq;
  always @(posedge clk) ccq <= fcc(m_cnd, IR, F, bnz);

  // despacho: tabela na porta A (base 0-255, ED 256-511); CB/DDCB/(IX+d)/prefixos por logica
  assign daa = {tbl == 2'd1, IR};
  wire hlmem = (IR == 8'h76) ? 1'b0 : (IR[7:6] == 2'b01) ? (IR[2:0] == 3'd6 || IR[5:3] == 3'd6) :
               (IR[7:6] == 2'b10) ? (IR[2:0] == 3'd6) : (IR == 8'h34 || IR == 8'h35);
  wire [8:0] cbr = (IR[7:6] == 2'b01) ? ((memix || IR[2:0] == 3'd6) ? U_CBBITHL : U_CBBITR) :
                                         ((memix || IR[2:0] == 3'd6) ? U_CBHL : U_CBR);

  // ---------------------------------------------------------------------------------------- sequenciador
  // (S_UF=4, S_WEND=7, S_START=8: as bancadas esperam por esses numeros)
  localparam S_RST = 0, S_R1 = 1, S_R2 = 2, S_R3 = 3, S_UF = 4, S_UF1 = 5, S_UF2 = 6, S_WEND = 7, S_START = 8,
             S_EA1 = 9, S_EA2 = 10, S_WDAT = 11, S_RDW = 12, S_HL0 = 13, S_HL1 = 14, S_HL2 = 15, S_OA = 16, S_OB = 17,
             S_OX = 18, S_OY = 19, S_OZ = 20, S_A0 = 21, S_A1 = 22, S_ALU = 23, S_XR0 = 24, S_XR1 = 25, S_XC = 26,
             S_XS = 27, S_XW0 = 28, S_XW1 = 29, S_XW2 = 30, S_AF0 = 31, S_AF1 = 32, S_AF2 = 33, S_AF3 = 34, S_ID0 = 35,
             S_ID1 = 36, S_FIM = 37, S_DSP = 38, S_UF3 = 39;
  reg [5:0]  st;
  reg [8:0]  nupc;
  reg [15:0] abus, t16, v1, ax, ay;   // ax/ay: operandos registrados do somador unico de 16 bits
  reg [9:0]  xs, xd1, xd2;      // pares: fonte, destino 1, destino 2 (xfer/adr)
  reg        xsv, xd2v;
  reg [7:0]  tmp, bdat;
  // janela e barramento
  reg [2:0]  wt, tpos;
  reg [1:0]  bst;               // 0 livre, 1 espera o ce do acesso, 2 espera o ce do dado/fim
  reg        boff, bok;
  wire       jan_fim = (tpos >= wt);
  wire [15:0] e16 = {{8{DL[7]}}, DL};
  // Z5b: UM somador de 16 bits para o xfer/adr (PC+e, IX+d, PC-2, PC-1, HL+1, endereco+-1); operandos registrados
  // no estado anterior (ax/ay), entao a conta nao entra em caminho de 1 clk com mux na frente.
  wire [15:0] sum16 = ax + ay;
  // idu (par do endereco +-1): um somador/subtrator so
  wire        idu_dec = !(m_idu == IDU_INC || (m_idu == IDU_IR3 && !IR[3]));
  wire [15:0] iduv = abus + (idu_dec ? 16'hFFFF : 16'h0001);
  // IFF1 depois do ime deste passo (para a aceitacao da INT no fim da instrucao)
  wire iff1n = (m_ime == IME_DI) ? 1'b0 : (m_ime == IME_RETN) ? iff2 : iff1;
  wire eib   = ei_i | (m_ime == IME_EI);

`ifdef Z80U_DBG
  // conferencia das hipoteses do multiciclo (so simulacao)
  wire [49:0] dec_agora = dec(uw, cxv);
  reg  [7:0]  lce;              // clk desde o ultimo ce
  reg  [7:0]  pronto_ha;        // clk desde que o acesso pendente ficou pronto
  // TS_MC, destino mc_a*: todas as entradas da ALU (portas do z80u_alu) paradas no clk anterior a captura
  reg  [79:0] alu_in_q;
  wire [79:0] alu_in = {av, bvv, xv, yv, zv, A, F, q, IR, m_op, m_bv, iff2, bcnz};
  // TS_MC, destino mc_s: todas as entradas do dec() (uq e o contexto) paradas no clk anterior a captura que o WEND usa
  reg  [49:0] mcin_q, mcin_qq;
  wire [49:0] mcin = {uq, cxv};
`endif

  always @(posedge clk) begin
    rfwe <= 1'b0;
    alu_cap <= 1'b0;
`ifdef Z80U_DBG
    dbg_fim <= 1'b0;
    lce <= ce ? 8'd0 : lce + 8'd1;
    if (bst == 2'd1 && pronto_ha != 8'hFF) pronto_ha <= pronto_ha + 8'd1;
    alu_in_q <= alu_in;
    mcin_q <= mcin; mcin_qq <= mcin_q;
`endif
    bus_go <= 1'b0;
    if (nmi_q & ~nmi_n) nmi_pend <= 1'b1;
    nmi_q <= nmi_n;
    // ---- janela e barramento (contam ce)
    if (ce && st > S_R3) begin
      if (bst == 2'd1 && tpos == {2'b00, boff}) begin
        bus_go <= 1'b1; bst <= 2'd2;
`ifdef Z80U_DBG
        if (pronto_ha == 8'hFF) dbg_atraso <= 1'b1;   // escrita sem o dado pronto
        else if (pronto_ha < dbg_folga) dbg_folga <= pronto_ha;
`endif
      end
      // leitura de memoria pedida cedo (no S_EA2, no comeco do T1): o 1o ce (fim do T1) nao amostra nem espera;
      // o dado e o wait_n contam no fim do T2, como antes
      if (!(bst == 2'd2 && !wait_n && tpos != 3'd0)) begin
        if (tpos != 3'd7) tpos <= tpos + 3'd1;
        if (bst == 2'd2 && tpos != 3'd0) begin bst <= 2'd0; bok <= 1'b1; bdat <= bus_di; end
      end
`ifdef Z80U_DBG
      if (jan_fim && wt != 3'd0 && st != S_WEND) dbg_atraso <= 1'b1;
`endif
    end
    if (!reset_n) begin
      st <= S_RST;
    end else case (st)
      // ---- reset: PC = 0000, SP = FFFF (um byte por clk)
      S_RST: begin
        A <= 8'hFF; F <= 8'hFF; R <= 8'h00; DL <= 8'h00; IR <= 8'h00; bank <= 1'b0; exdh <= 2'b00;
        pfx <= 2'd0; tbl <= 2'd0; memix <= 1'b0; iff1 <= 1'b0; iff2 <= 1'b0; im <= 2'd0; ei <= 1'b0; ei_i <= 1'b0;
        p <= 1'b0; q <= 8'h00; ldair <= 1'b0; fchg <= 1'b0; halted <= 1'b0; nmi_pend <= 1'b0; bcnz <= 1'b0;
        bnz <= 1'b0; wt <= 3'd1; tpos <= 3'd0;   // wt = 1: a 1a janela abre num ce
        bst <= 2'd0; bok <= 1'b0;
        bus_wr <= 1'b0; bus_io <= 1'b0; bus_m1 <= 1'b0; bus_a <= 16'h0000; bus_do <= 8'h00; uw <= 36'd0;
`ifdef Z80U_DBG
        dbg_tl <= 16'd0; dbg_atraso <= 1'b0; dbg_folga <= 8'hFF;
`endif
        rfwp <= I_PCH; rfwd <= 8'h00; rfwe <= 1'b1; st <= S_R1;
      end
      S_R1: begin rfwp <= I_PCL; rfwd <= 8'h00; rfwe <= 1'b1; st <= S_R2; end
      S_R2: begin rfwp <= I_SPH; rfwd <= 8'hFF; rfwe <= 1'b1; st <= S_R3; end
      S_R3: begin rfwp <= I_SPL; rfwd <= 8'hFF; rfwe <= 1'b1; nupc <= U_FETCH; st <= S_UF; end
      // ---- busca da microinstrucao: ROM sincrona (1 clk) + 2 clk do multiciclo dos seletores
      S_UF:  begin ua <= nupc; st <= S_UF1; end
      S_UF1: st <= S_UF2;                            // a ROM registra o endereco neste clk
      S_UF2: st <= S_UF3;                            // uq novo: mc_s comeca a calcular
      S_UF3: st <= S_WEND;                           // mc_s captura com 2 clk de prazo; o WEND copia
      S_WEND: if (jan_fim && bst == 2'd0) begin
        uw <= uq; s_ <= mc_s; ua <= ua + 9'd1; st <= S_START;   // ja pede upc+1 a ROM
        tpos <= 3'd0; wt <= uq[`UW_T]; bok <= 1'b0;
`ifdef Z80U_DBG
        dbg_tl <= dbg_tl + {13'd0, uq[`UW_T]};
        if (mcin_q != mcin_qq) dbg_atraso <= 1'b1;   // mc_s copiado tem so 1 clk de prazo
        // transicao atrasada em relacao ao ultimo ce: sobra (26 - lce - 1) clk ate o proximo
        if (((lce >= 8'd25) ? 8'd0 : 8'd25 - lce) < dbg_folga) dbg_folga <= (lce >= 8'd25) ? 8'd0 : 8'd25 - lce;
`endif
      end
      // ---- comeco: endereco (2 leituras do banco)
      S_START: begin
`ifdef Z80U_DBG
        if (s_ != dec_agora) dbg_atraso <= 1'b1;     // seletores multiciclo = calculo direto
`endif
        if (precisa_end) begin rfi <= eah; st <= S_EA1; end else st <= S_HL0;
      end
      S_EA1: begin abus[15:8] <= rd8; rfi <= eal; st <= S_EA2; end
      S_EA2: begin
        abus[7:0] <= rd8;
        bus_a <= {abus[15:8], rd8};
        bus_wr <= escbus; bus_io <= (m_bus == BS_IOR || m_bus == BS_IOW || m_bus == BS_INTA);
        bus_m1 <= (m_bus == BS_M1 || m_bus == BS_INTA);
        boff <= (m_bus == BS_IOR || m_bus == BS_IOW || m_bus == BS_INTA);
        // leitura de memoria (M1 e MR): o pedido sai ja, como a Z80 real poe o endereco no comeco do T1;
        // escrita e E/S esperam o ce, como antes
        if (m_bus != BS_NONE) begin
          if (!escbus && !(m_bus == BS_IOR || m_bus == BS_IOW || m_bus == BS_INTA)) begin bus_go <= 1'b1; bst <= 2'd2; end
          else bst <= 2'd1;
        end
`ifdef Z80U_DBG
        pronto_ha <= escbus ? 8'hFF : 8'd0;          // leitura: pronta agora; escrita: so com o dado (S_XR0)
`endif
        if (lebus) st <= S_WDAT;
        else st <= S_HL0;
      end
      S_WDAT: if (bok) st <= S_RDW;
      S_RDW: begin                                   // dado lido: IR (M1/MROP) ou DL (+ Z/W)
        if (m_bus == BS_M1 || m_bus == BS_MROP) IR <= bdat;
        else begin
          DL <= bdat;
          if (m_rdw != RDW_DL) begin rfwp <= (m_rdw == RDW_W) ? I_W : I_Z; rfwd <= bdat; rfwe <= 1'b1; end
        end
        if (m_bus == BS_M1 || m_bus == BS_INTA) R <= {R[7], R[6:0] + 7'd1};
        st <= S_HL0;
      end
      // ---- WZ <- HL+1 lido antes da ALU
      S_HL0: if (m_xfer == XFER_WZHL1) begin rfi <= hlh; st <= S_HL1; end
             else if (m_op == OP_NOP) begin rfi <= ia; st <= S_XR0; end   // so o dado da escrita
             else begin rfi <= ia; st <= S_OA; end
      S_HL1: begin t16[15:8] <= rd8; rfi <= hll; st <= S_HL2; end
      S_HL2: begin t16 <= {t16[15:8], rd8}; rfi <= ia; st <= (m_op == OP_NOP) ? S_XR0 : S_OA; end
      // ---- operandos (so os necessarios, um por clk)
      S_OA: begin
`ifdef Z80U_DBG
        if (s_ != dec_agora) dbg_atraso <= 1'b1;     // o contexto nao mudou dentro do passo
`endif
        av <= rd8; rfi <= (ib != I_NADA) ? ib : ix_;
        st <= (ib != I_NADA) ? S_OB : (ix_ != I_NADA) ? S_OX : S_A0;
      end
      S_OB: begin bvv <= rd8; rfi <= ix_; st <= (ix_ != I_NADA) ? S_OX : S_A0; end
      S_OX: begin xv  <= rd8; rfi <= iy_; st <= S_OY; end
      S_OY: begin yv  <= rd8; rfi <= iz_; st <= (iz_ != I_NADA) ? S_OZ : S_A0; end
      S_OZ: begin zv  <= rd8; st <= S_A0; end
      // ---- ALU: 2 clk de prazo; captura no S_A1 (alu_cap = 1 nesse clk), grava no S_ALU
      S_A0: begin alu_cap <= 1'b1; st <= S_A1; end
      S_A1: begin
`ifdef Z80U_DBG
        if (alu_in != alu_in_q) dbg_atraso <= 1'b1;  // nenhum operando mudou no clk anterior a captura
`endif
        st <= S_ALU;
      end
      S_ALU: begin
        if (mc_aw && idst != I_NADA) begin
          if (idst == I_A) A <= mc_ar;
          else if (idst == I_R) R <= mc_ar;
          else if (idst == I_DL) DL <= mc_ar;
          else if (idst == I_F) F <= mc_ar;
          else begin rfwp <= idst; rfwd <= mc_ar; rfwe <= 1'b1; end
          if ((idst & 5'b10111) == 5'd0) bnz <= (mc_ar != 8'd0);   // B (banco 0 ou 1)
        end
        if (m_fl && mc_awf) begin F <= mc_af; fchg <= 1'b1; end
        rfi <= ia; st <= S_XR0;                    // dado da escrita = valor de 'a' depois da ALU (le no XR0)
      end
      // ---- xfer / adr
      S_XR0: begin
        if (escbus) begin
          bus_do <= rd8;
`ifdef Z80U_DBG
          pronto_ha <= 8'd0;
`endif
        end
        xd2v <= 1'b0; xsv <= 1'b0;
        case (1'b1)
          (m_adr == ADR_PCE):  begin xsv <= 1'b1; xs <= {I_PCH, I_PCL}; xd1 <= {I_PCH, I_PCL}; xd2 <= {I_W, I_Z}; xd2v <= 1'b1; end
          (m_adr == ADR_IXD):  begin xsv <= 1'b1; xs <= {hlh, hll}; xd1 <= {I_W, I_Z}; end
          (m_adr == ADR_PCM2): begin xsv <= 1'b1; xs <= {I_PCH, I_PCL}; xd1 <= {I_PCH, I_PCL}; xd2 <= {I_W, I_Z}; xd2v <= 1'b1; end
          (m_xfer == XFER_PCWZ): begin xsv <= 1'b1; xs <= {I_W, I_Z}; xd1 <= {I_PCH, I_PCL}; end
          (m_xfer == XFER_SPHL): begin xsv <= 1'b1; xs <= {hlh, hll}; xd1 <= {I_SPH, I_SPL}; end
          (m_xfer == XFER_PCHL): begin xsv <= 1'b1; xs <= {hlh, hll}; xd1 <= {I_PCH, I_PCL}; end
          (m_xfer == XFER_HLWZ): begin xsv <= 1'b1; xs <= {I_W, I_Z}; xd1 <= {hlh, hll}; end
          (m_xfer == XFER_PCRST || m_xfer == XFER_PC66 || m_xfer == XFER_PC38):
            begin xd1 <= {I_PCH, I_PCL}; xd2 <= {I_W, I_Z}; xd2v <= 1'b1; end
          default: xd1 <= {I_W, I_Z};               // WZHL1 / WZA1 / WZAD / WZAL1
        endcase
        // operandos do somador de 16 bits para os casos sem par de origem (os com par sao refeitos no S_XS)
        ay <= 16'h0001;
        case (1'b1)
          (m_xfer == XFER_PCRST): begin ax <= {8'h00, IR & 8'h38}; ay <= 16'h0000; end
          (m_xfer == XFER_PC66):  begin ax <= 16'h0066; ay <= 16'h0000; end
          (m_xfer == XFER_PC38):  begin ax <= 16'h0038; ay <= 16'h0000; end
          (m_xfer == XFER_WZHL1):   ax <= t16;
          (m_xfer == XFER_WZAD):  begin ax <= abus; ay <= IR[3] ? 16'hFFFF : 16'h0001; end
          default:                  ax <= abus;    // WZA1 / WZAL1
        endcase
        if (m_xfer == XFER_EXDE) begin exdh[bank] <= ~exdh[bank]; st <= S_ID0; end
        else if (m_xfer == XFER_EXX) begin bank <= ~bank; st <= S_ID0; end
        else if (m_xfer == XFER_EXAF) begin rfi <= I_AA; st <= S_AF0; end
        else if (m_adr != ADR_NONE || m_xfer == XFER_PCWZ || m_xfer == XFER_SPHL || m_xfer == XFER_PCHL ||
                 m_xfer == XFER_HLWZ) st <= S_XR1;
        else if (m_xfer != XFER_NONE) st <= S_XW0;   // sem par de origem
        else st <= S_ID0;
      end
      S_XR1: begin rfi <= xs[9:5]; st <= S_XC; end
      S_XC:  begin t16[15:8] <= rd8; rfi <= xs[4:0]; st <= S_XS; end
      S_XS:  begin
        ax <= {t16[15:8], rd8};
        ay <= (m_adr == ADR_PCE || m_adr == ADR_IXD) ? e16 : (m_adr == ADR_PCM2) ? 16'hFFFE : 16'h0000;
        st <= S_XW0;
      end
      S_XW0: begin v1 <= (m_adr == ADR_NONE && m_xfer == XFER_WZAL1) ? {A, sum16[7:0]} : sum16; st <= S_XW1; end
      S_XW1: begin
        rfwp <= xd1[9:5]; rfwd <= v1[15:8]; rfwe <= 1'b1;
        ax <= v1; ay <= (m_adr == ADR_PCM2) ? 16'h0001 : 16'h0000;   // 2o destino: o mesmo valor (PC-2 -> WZ = PC-1)
        st <= S_XW2;
      end
      S_XW2: begin
        rfwp <= xd1[4:0]; rfwd <= v1[7:0]; rfwe <= 1'b1;
        if (xd2v) begin xd1 <= xd2; v1 <= sum16; xd2v <= 1'b0; st <= S_XW1; end
        else st <= S_ID0;
      end
      // ---- EX AF,AF'
      S_AF0: begin tmp <= rd8; rfwp <= I_AA; rfwd <= A; rfwe <= 1'b1; st <= S_AF1; end   // A' lido; A' <- A
      S_AF1: begin A <= tmp; rfi <= I_FA; st <= S_AF2; end
      S_AF2: begin tmp <= rd8; rfwp <= I_FA; rfwd <= F; rfwe <= 1'b1; st <= S_AF3; end  // F' lido; F' <- F
      S_AF3: begin F <= tmp; st <= S_ID0; end
      // ---- idu: par do endereco +-1 (a partir do endereco lido no comeco)
      S_ID0: if (m_idu != IDU_NONE) begin
               rfwp <= eah; rfwd <= iduv[15:8]; rfwe <= 1'b1; st <= S_ID1;
               if (m_addr == ADDR_BC) bcnz <= (iduv != 16'd0);
             end else st <= S_FIM;
      S_ID1: begin rfwp <= eal; rfwd <= iduv[7:0]; rfwe <= 1'b1; st <= S_FIM; end
      // ---- ime e sequencia
      S_FIM: begin
        case (m_ime)
          IME_DI:    begin iff1 <= 1'b0; iff2 <= 1'b0; end
          IME_EI:    begin iff1 <= 1'b1; iff2 <= 1'b1; ei_i <= 1'b1; end
          IME_RETN:  iff1 <= iff2;
          IME_IM:    im <= (IR[4:3] == 2'd2) ? 2'd1 : (IR[4:3] == 2'd3) ? 2'd2 : 2'd0;
          IME_INTA:  begin iff1 <= 1'b0; iff2 <= 1'b0; end
          IME_NMIA:  iff1 <= 1'b0;
          IME_LDAIR: ldair <= 1'b1;
          default: ;
        endcase
        st <= S_UF;
        case (m_seq)
          SEQ_NEXT:   st <= S_WEND;                  // upc+1 ja esta na ROM (e em mc_s) desde o comeco do passo
          SEQ_JRET:   nupc <= uret;
          SEQ_CBDISP: nupc <= cbr;
          SEQ_DISP:   st <= S_DSP;
          SEQ_ENDF:   if (ccq) st <= S_WEND; else fim_instr(1'b0);
          SEQ_HALT:   fim_instr(1'b1);
          default:    fim_instr(1'b0);              // END
        endcase
      end
      S_DSP: begin
        st <= S_UF;
        if (tbl == 2'd1) begin tbl <= 2'd0; nupc <= daq; end
        else if (tbl == 2'd2) begin tbl <= 2'd0; nupc <= cbr; end
        else if (IR == 8'hDD || IR == 8'hFD) begin pfx <= IR[5] ? 2'd2 : 2'd1; q <= 8'h00; nupc <= U_FETCH; end
        else if (IR == 8'hED) begin pfx <= 2'd0; tbl <= 2'd1; nupc <= U_FETCH; end
        else if (IR == 8'hCB) begin
          if (pfx != 2'd0) begin memix <= 1'b1; nupc <= U_DDCB; end
          else begin tbl <= 2'd2; nupc <= U_FETCH; end
        end
        else if (pfx != 2'd0 && IR == 8'h36) begin memix <= 1'b1; nupc <= U_IXDN; end
        else if (pfx != 2'd0 && hlmem) begin memix <= 1'b1; uret <= daq; nupc <= U_IXD; end
        else nupc <= daq;
      end
      default: st <= S_RST;
    endcase
  end

  // fim de instrucao: estado, interrupcoes, proxima rotina (chamada em S_FIM, depois da ALU deste passo)
  task fim_instr(input eh_halt);
    begin
      pfx <= 2'd0; tbl <= 2'd0; memix <= 1'b0;
      q <= fchg ? F : 8'h00;
      p <= ldair | (m_ime == IME_LDAIR); ldair <= 1'b0; fchg <= 1'b0;
      ei <= eib; ei_i <= 1'b0;
`ifdef Z80U_DBG
      dbg_fim <= 1'b1;
`endif
      if (nmi_pend || (nmi_q & ~nmi_n)) begin nmi_pend <= 1'b0; halted <= 1'b0; nupc <= U_NMI; end
      else if (iff1n && !int_n && !eib) begin halted <= 1'b0; nupc <= (im == 2'd2) ? U_INT2 : U_INT1; end
      else if (eh_halt || halted) begin halted <= 1'b1; nupc <= U_HALTM1; end
      else nupc <= U_FETCH;
    end
  endtask
  assign espera = bst == 2'd2 && !wait_n && tpos != 3'd0;   // leitura cedo: o 1o ce (fim do T1) nao espera
endmodule
