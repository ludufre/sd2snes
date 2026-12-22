// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormSMS (GPL-2.0-only)
//
// sms_vdp.v -- estado do VDP do Master System (escrito do zero).  Sem renderizador: o PPU do SNES desenha; aqui ficam
//   so o que a Z80 ve e o que o tradutor vai ler:
//   * registradores 0-10, porta de controle (2 bytes, trava), porta de dados (buffer de leitura, auto-incremento);
//   * VRAM 16 KB em 8 RAMB16 (porta A: Z80; porta B: leitura do lado do SNES), CRAM 32 x 6 em LUT-RAM;
//   * contadores V/H (NTSC, 192 linhas: V 00-DA, D5-FF; H 00-93, E9-FF), linha = 228 ciclos da Z80, 262 linhas;
//   * IRQ de quadro (flag F na linha C1h, reg 1 bit 5) e de linha (contador do reg 10 nas linhas 0-192, reg 0 bit 4).
// Acesso da Z80: io_go (pulso no bus_go de I/O), io_wr, io_c (0 dados / 1 controle), io_d.  O dado lido fica em q no
// clk seguinte ao io_go (a Z80 so le no ce seguinte, ~26 clk depois).
`timescale 1ns / 1ps
module sms_vdp (
 input snap, input frozen, output ready, output [7:0] sat_out,
  input [8:0] sx_addr, input sx_load, output [7:0] sx_q,
  input             clk,
  input             reset,
  input             zce,          // ce da Z80 (conta a linha)
  input             io_go,
  input             io_wr,
  input             io_c,
  input      [7:0]  io_d,
  output reg [7:0]  q,
  output     [7:0]  vcnt,         // porta 7Eh
  output     [7:0]  hcnt,         // porta 7Fh
  output            irq_n,
  // lado do SNES (leitura do estado; o tradutor usa o mesmo caminho depois)
  input      [13:0] pk_a,
  output reg [7:0]  pk_vram,      // VRAM[pk_a], 1 clk depois
  input      [4:0]  pk_ca,
  output     [5:0]  pk_cram,      // CRAM[pk_ca]
  output     [7:0]  o_r0, o_r1, o_r2, o_r5, o_r6,   // para o tradutor (sms_trad.v)
  output            vw_ev,        // escrita da Z80 na VRAM neste clk ...
  output     [7:0]  vw_blk,       // ... neste bloco de 64 bytes
  output reg [7:0]  pk_reg,       // registradores e estado: pk_a[3:0]
  output reg        vblank        // F (para o lado do SNES)
);
  // ---------------------------------------------------------------- registradores e portas
  reg [7:0]  r0, r1, r2, r3, r4, r5, r6, r7, r8, r9, r10;
  reg [13:0] addr;
  reg [1:0]  code;
  reg [7:0]  tmp, rbuf;
  reg        latch, ovr, col, lpend;
  reg [1:0]  pf;                  // leitura antecipada: 1 = endereco posto, 2 = dado na saida da VRAM

  (* ram_style = "block" *) reg [7:0] vram [0:16383];
  reg [7:0]  vq;
  reg        vwe;
  reg [7:0]  vwd;
  reg [13:0] wa;                  // endereco da escrita (addr ja andou quando a escrita acontece)
    reg [7:0]  hc;                  // 0-227 (ciclos da Z80 na linha)
  reg [8:0]  vc;                  // 0-261
// SAT privada solicitada pelo player. A porta da CPU sempre tem prioridade.
reg [7:0] sat[0:255];
reg [7:0] si,sa_q,sat_q,sr0,sr1,sr5,sr6;
reg copying,strobe,valid,dirty;
wire free_a = !vwe && pf==0;
wire take = copying && free_a;
wire conflict = vwe && wa[13:8]==sr5[6:1];
always @(posedge clk) begin
 if(strobe) sat[sa_q]<=vq;
 sat_q<=sat[pk_a[7:0]];
end
always @(posedge clk) begin
 strobe<=take; sa_q<=si;
 if(reset) begin copying<=0;valid<=0;strobe<=0;si<=0;dirty<=0;end
 else if(snap) begin
  sr0<=r0;sr1<=r1;sr5<=r5;sr6<=r6;
  copying<=1;valid<=0;si<=0;dirty<=0;
 end else begin
  if(copying && conflict)dirty<=1;
  if(take) begin
   si<=si+1'b1;
   if(si==255) begin copying<=dirty;dirty<=0;end
  end
  if(strobe && sa_q==255 && !copying)valid<=1;
 end
end
// Dois estagios para manter paridade da leitura alternada X.
(* keep="true" *) reg [7:0] sat1,sat2;
always @(posedge clk) begin sat1<=sat_q; sat2<=sat1; end
assign sat_out=sat2;
assign ready=valid;
// Avaliacao em 192 linhas. Pixels opacos dos primeiros oito.
reg [4:0] state;
reg [7:0] line,clear_x,row,mask;
reg [5:0] sn;
reg [3:0] found;
reg [8:0] px;
reg [7:0] tile;
reg [1:0] plane;
reg [3:0] bitn;
reg [13:0] fetch;
reg occ [0:255];
reg over_ev,hit_ev;
reg [7:0] saved,delta;
reg [13:0] fetch_q;
always @(posedge clk) begin
 fetch_q<=fetch;
 saved<=vq;
 delta<=line-saved-8'd1;
end
wire opaque=mask[7] && !px[8];
wire [7:0] ox=px[7:0];
always @(posedge clk) begin
 if(state==1 || (state==10 && opaque))occ[ox]<=state!=1;
end
always @* begin
 case(state)
  2,14:fetch={r5[6:1],2'b00,sn};
  4,16:fetch={r5[6:1],1'b1,sn,1'b0};
  6,18:fetch={r5[6:1],1'b1,sn,1'b1};
  default:fetch={r6[2],tile,row[2:0],plane};
 endcase
end
always @(posedge clk) begin
 over_ev<=0;hit_ev<=0;
 if(reset) state<=0;
 else if(zce && hc==0) begin
  state<=(vc<192 && r1[6])?1:0;
  line<=vc[7:0];px<=0;clear_x<=0;sn<=0;found<=0;
 end else case(state)
  1:begin px<=px+1'b1;if(px==255)state<=2;end
  2,4,6,8:state<=state+12;
  14,16,18,20:if(free_a && !copying)state<=state+8;
  22:state<=23;
  23:begin row<=saved;state<=3;end
  24,26,28:state<=state-19;
  3:begin
   row<=r1[0]?delta>>1:delta;
   if(row==208)state<=0;
   else if((delta>>(r1[0]+{1'b0,r1[1]}))<8)begin
    if(found==8)begin over_ev<=1;state<=0;end
    else begin found<=found+1'b1;state<=4;end
   end else state<=11;
  end
  5:begin px<={1'b0,saved}-(r0[3]?9'd8:9'd0);state<=6;end
  7:begin tile<=r1[1]?{saved[7:1],row[3]}:saved;plane<=0;mask<=0;state<=8;end
  9:begin mask<=mask|saved;plane<=plane+1'b1;bitn<=0;state<=plane==3?10:8;end
  10:begin
   if(opaque && occ[ox])hit_ev<=1;
   px<=px+1'b1;bitn<=bitn+1'b1;
   if(!r1[0] || bitn[0])mask<={mask[6:0],1'b0};
   if(bitn==(r1[0]?15:7))state<=11;
  end
  11:begin sn<=sn+1'b1;state<=sn==63?0:2;end
  default:state<=0;
 endcase
end

 wire [13:0] va = vwe ? wa : (pf!=0) ? addr : copying ? {sr5[6:1],si} : fetch_q;
  always @(posedge clk) begin
    if (vwe) vram[va] <= vwd;
    vq <= vram[va];
  end
  always @(posedge clk) pk_vram <= vram[pk_a];

  (* ram_style = "distributed" *) reg [5:0] cram [0:31];
  reg        cwe;
  always @(posedge clk) if (cwe) cram[wa[4:0]] <= vwd[5:0];
  assign pk_cram = cram[pk_ca];
  assign o_r0 = frozen && valid ? sr0 : r0; assign o_r1 = frozen && valid ? sr1 : r1; assign o_r2 = r2; assign o_r5 = frozen && valid ? sr5 : r5; assign o_r6 = frozen && valid ? sr6 : r6;
  assign vw_ev = vwe; assign vw_blk = wa[13:6];

  // ---------------------------------------------------------------- linha e quadro


  reg [7:0]  lcnt;
  wire [9:0] h3 = {2'b00, hc} + {1'b0, hc, 1'b0};               // 3 x hc (pixels x 2)
  wire [7:0] hv = h3[9:2];                                       // 0-170
  assign hcnt = (hv > 8'h93) ? hv + 8'h55 : hv;
  assign vcnt = (vc <= 9'd218) ? vc[7:0] : vc[7:0] - 8'd6;
  assign irq_n = ~((vblank & r1[5]) | (lpend & r0[4]));

  always @(posedge clk) begin
    vwe <= 1'b0; cwe <= 1'b0;
    if (reset) begin
      hc <= 8'd0; vc <= 9'd0; lcnt <= 8'hFF;
    end else if (zce) begin
      if (hc == 8'd227) begin
        hc <= 8'd0;
        vc <= (vc == 9'd261) ? 9'd0 : vc + 9'd1;
      end else hc <= hc + 8'd1;
    end
    // ---- porta de controle / dados
    if (reset) begin
      r0 <= 8'h00; r1 <= 8'h00; r2 <= 8'h0E; r3 <= 8'h00; r4 <= 8'h00; r5 <= 8'h7E; r6 <= 8'h00; r7 <= 8'h00;
      r8 <= 8'h00; r9 <= 8'h00; r10 <= 8'hFF;
      addr <= 14'd0; code <= 2'd0; tmp <= 8'h00; rbuf <= 8'h00; latch <= 1'b0; ovr <= 1'b0; col <= 1'b0;
      lpend <= 1'b0; vblank <= 1'b0; pf <= 2'd0; q <= 8'h00;
    end else begin
      // antecipacao da leitura: endereco ja esta em addr (vq sai 1 clk depois)
      if (pf == 2'd1) pf <= 2'd2;
      else if (pf == 2'd2) begin rbuf <= vq; addr <= addr + 14'd1; pf <= 2'd0; end
      if(over_ev) ovr<=1; if(hit_ev) col<=1;
      if (io_go) begin
        if (io_c) begin
          if (io_wr) begin
            if (!latch) begin tmp <= io_d; addr[7:0] <= io_d; latch <= 1'b1; end
            else begin
              latch <= 1'b0; code <= io_d[7:6]; addr[13:8] <= io_d[5:0];
              if (io_d[7:6] == 2'd0) pf <= 2'd1;
              if (io_d[7:6] == 2'd2)
                case (io_d[3:0])
                  4'd0: r0 <= tmp;  4'd1: r1 <= tmp;  4'd2: r2 <= tmp;  4'd3: r3 <= tmp;  4'd4: r4 <= tmp;
                  4'd5: r5 <= tmp;  4'd6: r6 <= tmp;  4'd7: r7 <= tmp;  4'd8: r8 <= tmp;  4'd9: r9 <= tmp;
                  4'd10: r10 <= tmp;
                  default: ;
                endcase
            end
          end else begin
            q <= {vblank, ovr, col, 5'b11111};
            vblank <= 1'b0; ovr <= 1'b0; col <= 1'b0; lpend <= 1'b0; latch <= 1'b0;
          end
        end else begin
          latch <= 1'b0;
          if (io_wr) begin
            vwd <= io_d; wa <= addr; rbuf <= io_d; addr <= addr + 14'd1;
            if (code == 2'd3) cwe <= 1'b1; else vwe <= 1'b1;
          end else begin
            q <= rbuf; pf <= 2'd1;
          end
        end
      end
      // ---- quadro e linha (no ce que fecha a linha)
      if (zce && hc == 8'd227) begin
        if (vc == 9'd192) vblank <= 1'b1;                            // proxima linha = C1h
        if (vc == 9'd261 || vc < 9'd192) begin                       // proxima linha em 0-192: conta
          if (lcnt == 8'd0) begin lcnt <= r10; lpend <= 1'b1; end
          else lcnt <= lcnt - 8'd1;
        end else lcnt <= r10;
      end
    end
  end
  // ---------------------------------------------------------------- estado para o lado do SNES
  always @* begin
    case (pk_a[3:0])
      4'd0: pk_reg = r0;  4'd1: pk_reg = r1;  4'd2: pk_reg = r2;  4'd3: pk_reg = r3;  4'd4: pk_reg = r4;
      4'd5: pk_reg = r5;  4'd6: pk_reg = r6;  4'd7: pk_reg = r7;  4'd8: pk_reg = r8;  4'd9: pk_reg = r9;
      4'd10: pk_reg = r10;
      4'd11: pk_reg = vcnt;
      4'd12: pk_reg = lcnt;
      4'd13: pk_reg = {vblank, ovr, col, lpend, 2'b00, code};
      4'd14: pk_reg = addr[7:0];
      default: pk_reg = {2'b00, addr[13:8]};
    endcase
  end

  // R8 por linha. Leitura do ultimo quadro completo durante a transferencia.
  reg [7:0] sx_ram [0:511];
  reg sx_bank, sx_valid, sx_change, sx_ready, sx_read, sx_use;
  reg [7:0] sx_first, sx_data;
  wire [7:0] sx_now = (r0[6] && vc < 16) ? 8'd0 : 8'd0 - r8;
  wire sx_we = zce && hc == 0 && vc < 192 && !reset;
  always @(posedge clk) begin
    if (sx_we) sx_ram[{sx_bank,vc[7:0]}] <= sx_now;
    sx_data <= sx_ram[{sx_read,sx_addr[8:1]}];
    if (reset) begin
      sx_bank <= 0; sx_valid <= 0; sx_use <= 0; sx_ready <= 0; sx_change <= 0; sx_read <= 0;
    end else begin
      if (sx_load) begin sx_read <= ~sx_bank; sx_use <= sx_valid && sx_ready; end
      if (sx_we) begin
        if (vc == 0) begin sx_first <= sx_now; sx_change <= 0; end
        else if (sx_now != sx_first) sx_change <= 1;
        if (vc == 191) begin
          sx_bank <= ~sx_bank; sx_valid <= 1; sx_ready <= sx_change || sx_now != sx_first;
        end
      end
    end
  end
  assign sx_q = sx_addr == 9'h1ff ? (sx_use ? 8'hA5 : 8'h00) :
                sx_addr[0] ? 8'h00 : sx_data;
endmodule
