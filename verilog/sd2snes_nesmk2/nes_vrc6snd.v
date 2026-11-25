// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
// nes_vrc6snd.v -- som do Konami VRC6 (mappers 24/26): 2 pulsos (8 larguras + modo digital, volume de 4 bits) e um dente de serra (acumulador de 6 bits).
// Escrito do zero.  FONTE: NESdev wiki VRC6_audio ($9000-$9003, $A000-$A002, $B000-$B002): divisores de 12 bits contados a cada ciclo de CPU; pulso = 16 passos
// (saida = volume enquanto passo <= largura, ou sempre no modo digital); serra = 14 passos do divisor, soma da taxa a cada 2 passos, saida = acumulador >> 3.
// $9003 bit 0 = parar todos os osciladores (os bits de deslocamento x16/x256 de teste nao sao modelados).
module nes_vrc6snd (
  input             clk, input rst,
  input             ce,               // um pulso por ciclo de CPU (M2)
  input             wr,               // escrita num registrador de som (endereco ja' com A0/A1 do mapper)
  input      [1:0]  reg_g,            // 0 = $9000, 1 = $A000, 2 = $B000
  input      [1:0]  reg_i,            // 0..3
  input      [7:0]  d,
  output     [5:0]  out                // soma 0..61
);
  reg [7:0] c0 [0:1]; reg [11:0] per [0:2]; reg en [0:2]; reg [11:0] dv [0:2];
  reg [3:0] st0, st1; reg [5:0] rate; reg [7:0] acc; reg [3:0] sst; reg halt;
  integer k;
  always @(posedge clk) begin
    if (rst) begin
      for (k = 0; k < 3; k = k + 1) begin per[k] <= 12'd0; en[k] <= 1'b0; dv[k] <= 12'd0; end
      c0[0] <= 8'd0; c0[1] <= 8'd0; st0 <= 4'd15; st1 <= 4'd15; rate <= 6'd0; acc <= 8'd0; sst <= 4'd0; halt <= 1'b0;
    end else begin
      if (wr) begin
        if (reg_g == 2'd0 && reg_i == 2'd3) halt <= d[0];
        else if (reg_g != 2'd3) case (reg_i)
          2'd0: if (reg_g == 2'd2) rate <= d[5:0]; else c0[reg_g[0]] <= d;
          2'd1: per[reg_g][7:0] <= d;
          2'd2: begin per[reg_g][11:8] <= d[3:0]; en[reg_g] <= d[7];
                  if (!d[7]) begin if (reg_g == 2'd0) st0 <= 4'd15; else if (reg_g == 2'd1) st1 <= 4'd15; else begin acc <= 8'd0; sst <= 4'd0; end end
                end
          default: ;
        endcase
      end
      if (ce && !halt) begin
        // pulso 1
        if (en[0]) begin if (dv[0] == 12'd0) begin dv[0] <= per[0]; st0 <= st0 - 4'd1; end else dv[0] <= dv[0] - 12'd1; end
        if (en[1]) begin if (dv[1] == 12'd0) begin dv[1] <= per[1]; st1 <= st1 - 4'd1; end else dv[1] <= dv[1] - 12'd1; end
        if (en[2]) begin
          if (dv[2] == 12'd0) begin
            dv[2] <= per[2];
            if (sst == 4'd13) begin sst <= 4'd0; acc <= 8'd0; end
            else begin sst <= sst + 4'd1; if (sst[0]) acc <= acc + {2'b00, rate}; end
          end else dv[2] <= dv[2] - 12'd1;
        end
      end
    end
  end
  wire [3:0] o0 = (en[0] && (c0[0][7] || st0 <= {1'b0, c0[0][6:4]})) ? c0[0][3:0] : 4'd0;
  wire [3:0] o1 = (en[1] && (c0[1][7] || st1 <= {1'b0, c0[1][6:4]})) ? c0[1][3:0] : 4'd0;
  wire [4:0] o2 = en[2] ? acc[7:3] : 5'd0;
  assign out = {2'b00, o0} + {2'b00, o1} + {1'b0, o2};
endmodule
