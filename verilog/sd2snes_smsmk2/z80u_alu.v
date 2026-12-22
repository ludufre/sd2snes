// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormSMS (GPL-2.0-only)
//
// z80u_alu.v -- ALU de 8 bits da Z80 nossa (escrita do zero).  Combinacional.  Mesmas regras do simulador da ROM
// (o nosso simulador), que passa a suite de testes por instrucao inteira: flags documentadas, X/Y, Q do SCF/CCF,
// blocos LDI/CPI/INI/OUTI e as repeticoes (X/Y pelo PC-2; H e P/V nos blocos de I/O).
// Z5b: UM somador de 9 bits para todas as contas (ADD/ADC/SUB/SBC/CP/NEG/INC/DEC, metades de 16 bits, DAA, LDI/CPI,
// blocos de I/O, PC-2 do BLKF).  Subtracao = A + ~B + ~emprestimo; H, C e V saem do mesmo somador.
//   a, b      operandos dos seletores a/b da microinstrucao (bval = 1 se o seletor b existe)
//   x, y, z   operandos implicitos: IOBF x=B, y=C (INI/IND) ou L (OUTI/OUTD); BLKF x=B, y=PCH, z=PCL
`timescale 1ns / 1ps
(* register_balancing = "no" *)
module z80u_alu (
  input      [4:0] op,
  input      [7:0] ir,
  input      [7:0] a,
  input      [7:0] b,
  input            bval,
  input      [7:0] x,
  input      [7:0] y,
  input      [7:0] z,
  input      [7:0] acc,
  input      [7:0] F,
  input      [7:0] q,        // Q da instrucao anterior (0 depois de prefixo)
  input            iff2,
  input            bcnz,     // BC != 0 depois do BC-1 (LDI/CPI)
  output reg [7:0] res,
  output reg       wres,     // o resultado e escrito no destino
  output reg [7:0] fo,
  output reg       wf        // F e escrito
);
`include "z80u_gerado.vh"
  localparam FC = 8'h01, FN = 8'h02, FPV = 8'h04, FX = 8'h08, FH = 8'h10, FY = 8'h20, FZ = 8'h40, FS = 8'h80;
  localparam XY = 8'h28;

  function [7:0] sz(input [7:0] v);      // S, Z, X/Y
    sz = (v & 8'hA8) | ((v == 8'h00) ? FZ : 8'h00);
  endfunction
  function [7:0] pv(input [7:0] v);      // P/V = 1 com paridade par
    pv = (~^v) ? FPV : 8'h00;
  endfunction
  function [7:0] szp(input [7:0] v);
    szp = sz(v) | pv(v);
  endfunction

  wire [2:0] k = ir[5:3];
  wire       c = F[0];

  // ------------------------------------------------------------------ operandos do somador unico
  reg  [7:0] sa, sb, cy8;
  reg        sub, sci, dco;
  reg  [7:0] yid;                        // y+1 / y-1 do INI/IND (8 bits, da volta)
  always @* begin
    sa = a; sb = b; sub = 1'b0; sci = 1'b0;
    cy8 = 8'd0; dco = c; yid = ir[3] ? (y - 8'd1) : (y + 8'd1);
    if ((F[4] || a[3:0] > 4'd9)) cy8 = cy8 | 8'h06;
    if (c || a > 8'h99) begin cy8 = cy8 | 8'h60; dco = 1'b1; end
    case (op)
      OP_ALU: begin                                           // k: 0 ADD 1 ADC 2 SUB 3 SBC 7 CP
        sub = k[1];
        sci = (k == 3'd1) ? c : (k == 3'd3) ? ~c : k[1];
      end
      OP_NEG:  begin sa = 8'd0; sb = a; sub = 1'b1; sci = 1'b1; end
      OP_INC:  begin sb = 8'd1; end
      OP_DEC, OP_DECNF: begin sb = 8'd1; sub = 1'b1; sci = 1'b1; end
      OP_ADDL: ;
      OP_ADCL, OP_ADDH, OP_ADCH: sci = c;
      OP_SBCL, OP_SBCH: begin sub = 1'b1; sci = ~c; end
      OP_MISC: begin sb = cy8; sub = F[1]; sci = F[1]; end      // so o DAA (k=4) usa
      OP_LDIF: sa = acc;
      OP_CPIF: begin sa = acc; sub = 1'b1; sci = 1'b1; end
      OP_IOBF: begin sa = b; sb = ir[0] ? y : yid; end
      OP_BLKF: begin sa = y; sb = 8'd0; sub = 1'b1; sci = ~(z < 8'd2); end   // PCH de PC-2
      default: ;
    endcase
  end
  wire [7:0] sbx = sb ^ {8{sub}};
  wire [8:0] s9  = {1'b0, sa} + {1'b0, sbx} + {8'd0, sci};
  wire [7:0] s   = s9[7:0];
  wire       hf  = sa[4] ^ sbx[4] ^ s[4] ^ sub;   // meio-vai-um (soma) ou meio-emprestimo (subtracao)
  wire       cf  = s9[8] ^ sub;                   // vai-um ou emprestimo
  wire       vf  = ~(sa[7] ^ sbx[7]) & (sa[7] ^ s[7]);
  wire [3:0] t4  = s[3:0] - {3'd0, (op == OP_CPIF) & hf};   // X/Y do LDI (A+n) e do CPI (A-n-H)
  wire [7:0] szs = sz(s);

  // ------------------------------------------------------------------ resultado e flags
  reg [7:0] r, t8, lr, bn, bv;
  reg       co, hh;
  always @* begin
    res = a; wres = 1'b0; fo = F; wf = 1'b0;
    r = 8'd0; t8 = 8'd0; lr = 8'd0; bn = 8'd0; bv = 8'd0; co = 1'b0; hh = 1'b0;
    case (op)
      OP_MOV:   begin res = a; wres = 1'b1; end
      OP_DECNF: begin res = s; wres = 1'b1; end
      OP_ALU, OP_NEG: begin
        lr = (k == 3'd4) ? (a & b) : (k == 3'd5) ? (a ^ b) : (a | b);
        if (op == OP_ALU && k[2] && k != 3'd7) begin           // AND XOR OR
          res = lr; wres = 1'b1; wf = 1'b1; fo = szp(lr) | ((k == 3'd4) ? FH : 8'h00);
        end else begin                                           // ADD ADC SUB SBC NEG CP
          res = s; wres = (op == OP_NEG) || (k != 3'd7); wf = 1'b1;
          fo = (szs & ~XY) | (((op == OP_ALU && k == 3'd7) ? b : s) & XY) | (hf ? FH : 8'h00) | (vf ? FPV : 8'h00) |
               (cf ? FC : 8'h00) | (sub ? FN : 8'h00);
        end
      end
      OP_INC, OP_DEC: begin
        res = s; wres = 1'b1; wf = 1'b1;
        fo = (F & FC) | szs | (hf ? FH : 8'h00) | (vf ? FPV : 8'h00) | (sub ? FN : 8'h00);
      end
      OP_MISC: begin
        wres = 1'b1; wf = 1'b1; t8 = F & (FS | FZ | FPV);
        case (k)
          3'd0: begin r = {a[6:0], a[7]}; fo = t8 | (r & XY) | {7'd0, a[7]}; end
          3'd1: begin r = {a[0], a[7:1]}; fo = t8 | (r & XY) | {7'd0, a[0]}; end
          3'd2: begin r = {a[6:0], c};    fo = t8 | (r & XY) | {7'd0, a[7]}; end
          3'd3: begin r = {c, a[7:1]};    fo = t8 | (r & XY) | {7'd0, a[0]}; end
          3'd4: begin                                            // DAA
            r = s;
            hh = F[1] ? (F[4] & (a[3:0] < 4'd6)) : (a[3:0] > 4'd9);
            fo = szp(s) | (F & FN) | (hh ? FH : 8'h00) | {7'd0, dco};
          end
          3'd5: begin r = ~a; fo = (F & (FS | FZ | FPV | FC)) | FH | FN | (r & XY); end
          3'd6: begin r = a; fo = t8 | ((a | (F ^ q)) & XY) | FC; end
          default: begin r = a; fo = t8 | ((a | (F ^ q)) & XY) | (c ? FH : 8'h00) | {7'd0, ~c}; end
        endcase
        res = r;
      end
      OP_CB: begin
        case (ir[7:6])
          2'd0: begin
            case (k)
              3'd0: begin r = {a[6:0], a[7]}; co = a[7]; end
              3'd1: begin r = {a[0], a[7:1]}; co = a[0]; end
              3'd2: begin r = {a[6:0], c};    co = a[7]; end
              3'd3: begin r = {c, a[7:1]};    co = a[0]; end
              3'd4: begin r = {a[6:0], 1'b0}; co = a[7]; end
              3'd5: begin r = {a[7], a[7:1]}; co = a[0]; end
              3'd6: begin r = {a[6:0], 1'b1}; co = a[7]; end          // SLL
              default: begin r = {1'b0, a[7:1]}; co = a[0]; end
            endcase
            res = r; wres = 1'b1; wf = 1'b1; fo = szp(r) | {7'd0, co};
          end
          2'd1: begin
            t8 = a & (8'd1 << k); bv = bval ? b : a; wf = 1'b1;
            fo = (F & FC) | FH | (bv & XY) | ((t8 == 8'd0) ? (FZ | FPV) : 8'h00) | (t8[7] ? FS : 8'h00);
          end
          2'd2: begin res = a & ~(8'd1 << k); wres = 1'b1; end
          default: begin res = a | (8'd1 << k); wres = 1'b1; end
        endcase
      end
      OP_ADDL: begin res = s; wres = 1'b1; wf = 1'b1; fo = (F & ~FC) | {7'd0, cf}; end
      OP_ADCL, OP_SBCL: begin
        res = s; wres = 1'b1; wf = 1'b1;
        fo = (F & ~(FC | FZ)) | {7'd0, cf} | ((s == 8'd0) ? FZ : 8'h00);
      end
      OP_ADDH: begin
        res = s; wres = 1'b1; wf = 1'b1;
        fo = (F & (FS | FZ | FPV)) | (s & XY) | (hf ? FH : 8'h00) | {7'd0, cf};
      end
      OP_ADCH, OP_SBCH: begin
        res = s; wres = 1'b1; wf = 1'b1;
        fo = (s & (FS | FX | FY)) | (((s == 8'd0) && F[6]) ? FZ : 8'h00) | (hf ? FH : 8'h00) |
             (vf ? FPV : 8'h00) | (sub ? FN : 8'h00) | {7'd0, cf};
      end
      OP_RDM: begin res = ir[3] ? {a[3:0], acc[3:0]} : {acc[3:0], a[7:4]}; wres = 1'b1; end
      OP_RDA: begin
        r = ir[3] ? {acc[7:4], b[7:4]} : {acc[7:4], b[3:0]};
        res = r; wres = 1'b1; wf = 1'b1; fo = szp(r) | (F & FC);
      end
      OP_LDIF: begin
        wf = 1'b1;
        fo = (F & (FS | FZ | FC)) | (bcnz ? FPV : 8'h00) | (t4[3] ? FX : 8'h00) | (t4[1] ? FY : 8'h00);
      end
      OP_CPIF: begin
        wf = 1'b1;
        fo = (F & FC) | (szs & (FS | FZ)) | (hf ? FH : 8'h00) | FN | (bcnz ? FPV : 8'h00) | (t4[3] ? FX : 8'h00) |
             (t4[1] ? FY : 8'h00);
      end
      OP_IOBF: begin
        bn = ir[0] ? x : (x - 8'd1);
        if (!ir[0]) begin res = bn; wres = 1'b1; end
        wf = 1'b1;
        fo = sz(bn) | (b[7] ? FN : 8'h00) | (s9[8] ? (FH | FC) : 8'h00) | pv({5'd0, s[2:0]} ^ bn);
      end
      OP_BLKF: begin
        fo = (F & ~XY) | (s & XY); wf = 1'b1;
        if (ir[1]) begin                                         // INIR/OTIR/INDR/OTDR
          if (F[0]) begin
            if (b[7]) begin t8 = pv({5'd0, x[2:0] - 3'd1}) ^ (F & FPV) ^ FPV; hh = (x[3:0] == 4'h0); end
            else      begin t8 = pv({5'd0, x[2:0] + 3'd1}) ^ (F & FPV) ^ FPV; hh = (x[3:0] == 4'hF); end
          end else begin t8 = pv({5'd0, x[2:0]}) ^ (F & FPV) ^ FPV; hh = 1'b0; end
          fo = (fo & ~(FH | FPV)) | (hh ? FH : 8'h00) | (t8 & FPV);
        end
      end
      OP_INF: begin res = a; wres = 1'b1; wf = 1'b1; fo = szp(a) | (F & FC); end
      OP_IRF: begin res = a; wres = 1'b1; wf = 1'b1; fo = sz(a) | (F & FC) | (iff2 ? FPV : 8'h00); end
      default: ;
    endcase
  end
endmodule
