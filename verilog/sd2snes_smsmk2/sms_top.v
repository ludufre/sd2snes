// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormSMS (GPL-2.0-only)
//
// sms_top.v -- M1b: o Master System no lugar da copiadora da casca (mesmas portas do nes_top do STormNes), escrito do
//   zero.  Z80 nossa (z80u) + mapper Sega (ROM na PSRAM, WRAM na SRAM) + estado do VDP (VRAM em 8 RAMB16) + PSG.
//   Sem tradutor e sem player: o lado do SNES so liga/desliga, passa os controles e le o estado pela janela.
//
// Janela de registradores do SNES ($2020-$202F, reg_addr):
//   escrita  0: controle (bit 0 run = solta o reset da Z80; bit 1 pause = NMI enquanto 1)
//            1: porta DCh (controle 1 + cima/baixo do 2, ativo em 0)    2: porta DDh bits 5-0 (ativo em 0)
//            3: mascara de bancos de 16 KB da ROM (tamanho - 1)          4: base da ROM na PSRAM (x 64 KB)
//            5/6: indice de leitura (baixo/alto): 0000h VRAM crua; 4000h tiles do SNES; 8000h estado do VDP;
//                 8800h CRAM crua; 9000h CRAM do SNES; 9800h mapa do SNES; A000h OAM do SNES; A800h sujos; B000h ROM;
//                 C000h mapper  (M3: vistas do tradutor, sms_trad.v)
//   leitura  0: {run, F do VDP, quadro[5:0]}   1: quadro (8 bits)   7: dado no indice (o indice anda +1 a cada leitura)
`timescale 1ns / 1ps
module sms_top (
  input             clkin,
  input             snes_sysclk,
  input             reset,
  input             enable,
  input      [3:0]  reg_addr,
  input      [7:0]  reg_data_in,
  output     [7:0]  reg_data_out,
  input             reg_oe_falling,
  input             reg_we_rising,
  output            loop_enable,
  output     [1:0]  busy,
  input             BUS_RDY,
  output            BUS_RRQ,
  output            BUS_WRQ,
  output     [23:0] ROM_ADDR,
  output     [15:0] ROM_DATA_OUT,
  input      [15:0] ROM_DATA_IN,
  output            ROM_WORD_ENABLE,
  output     [4:0]  aud_mix,
  output signed [15:0] aud_sample,
  output     [18:0] sram_a,
  inout      [7:0]  sram_d,
  output            sram_oe_n,
  output            sram_we_n
);
  assign loop_enable = 1'b0;
  assign busy = 2'b00;
  assign aud_mix = 5'd0;
  assign BUS_WRQ = 1'b0;
  assign ROM_DATA_OUT = 16'h0000;
  assign ROM_WORD_ENABLE = 1'b1;                    // v25: leitura de palavra (os 2 bytes ligados no endereco par)

  wire zce,started15;
  // ---------------------------------------------------------------- janela do SNES
  reg [7:0]  r_ctl = 8'h00, r_dc = 8'hFF, r_dd = 8'hFF, r_mask = 8'h1F, r_base = 8'h00, r_ia = 8'h00, r_ib = 8'h00;
  reg [7:0]  data_out_r = 8'h00, quadro = 8'h00;
  wire [15:0] idx = {r_ib, r_ia};
  wire [7:0] pk_vram, pk_reg, pk_map; wire [5:0] pk_cram; wire vblank;
  wire [7:0] tv, sj_q; wire e_sujo;
  // M3 r4: as vistas (tv), os registradores do VDP e o mapper passam por um registro antes do multiplexador (+1 clk):
  // a logica da porta B da VRAM termina em t_tv.  O mapa de sujos (sj_q) nao: o sms_trad casa sj_q1 com t_pk.
  reg  [7:0] t_tv = 8'd0, t_rg = 8'd0, t_mp = 8'd0;
  always @(posedge clkin) begin t_tv <= tv; t_rg <= pk_reg; t_mp <= pk_map; end
  wire [7:0] sat_out;
  wire ready;
  wire frozen=(idx[15:11]==5'h14);
  wire [7:0] sx_q;
  // v24 (4d): T da Z80 parados esperando a memoria no ultimo quadro do SMS ($BB00 baixo, $BB01 alto)
  reg [15:0] z_par = 16'd0, z_par_q = 16'd0;
  wire [7:0] pk = idx[15:8]==8'hBB ? (idx[0] ? z_par_q[15:8] : z_par_q[7:0]) :
                  idx[15:8]==8'hBA ? {7'd0,ready} : (idx[15:9] == 7'h5c) ? sx_q : (idx[15:14] == 2'd3) ? t_mp :
                  (idx[15:14] != 2'd2) ? t_tv :
                  (idx[13:11] == 3'd0) ? t_rg : e_sujo ? sj_q : t_tv;
  // O evento do SNES (ou do MCU), o endereco e o dado sao capturados no clk do sinal e usados no clk seguinte: a
  // decodificacao do endereco ($2020-$202F) nao chega aos registradores no mesmo clk.  O byte da janela sai de t_pk,
  // registrado todo clk (2 clk depois do indice com t_tv): o indice fica parado >= 16 clk antes de cada leitura
  // (conferencia dbg_trad).
  reg        we_q = 1'b0, oe_q = 1'b0;
  reg  [3:0] ra_q = 4'd0;
  reg  [7:0] di_q = 8'd0, t_pk = 8'd0;
  always @(posedge clkin) begin
    we_q <= enable && reg_we_rising; oe_q <= enable && reg_oe_falling; ra_q <= reg_addr; di_q <= reg_data_in;
    t_pk <= pk;
    if (reset) r_ctl[0] <= 1'b0;
    if (we_q)
      case (ra_q)
        4'd0: r_ctl <= di_q;  4'd1: r_dc <= di_q;  4'd2: r_dd <= di_q;
        4'd3: r_mask <= di_q; 4'd4: r_base <= di_q; 4'd5: r_ia <= di_q; 4'd6: r_ib <= di_q;
        default: ;
      endcase
    if (oe_q) begin
      case (ra_q)
        4'd0: data_out_r <= {r_ctl[0], vblank, quadro[5:0]};
        4'd1: data_out_r <= quadro;
        4'd7: begin data_out_r <= t_pk; {r_ib, r_ia} <= idx + 16'd1; end
        default: data_out_r <= 8'h00;
      endcase
    end
  end
  assign reg_data_out = data_out_r;
  sync15 u_sync15(clkin,snes_sysclk,r_ctl[0] && !reset,we_q && ra_q==0 && di_q[0],zce,started15);
  wire zrst = ~r_ctl[0] || !started15;
  wire rd_ev  = oe_q && ra_q == 4'd7;
  wire idx_wr = we_q && (ra_q == 4'd5 || ra_q == 4'd6);

  // ---------------------------------------------------------------- Z80
  wire go, wr, io, m1, halt_n; wire [15:0] a; wire [7:0] dout; reg [7:0] di = 8'hFF;
  wire wait_m, int_n;
  wire z_esp;                                        // a Z80 segura o ce de agora (so para o contador z_par)
  reg  wait_q = 1'b1;                                // o di e registrado: o wait so sobe 1 clk depois do dado
  always @(posedge clkin) wait_q <= wait_m;
  wire irq_ready;
  z80u u_cpu (.clk(clkin), .ce(zce), .reset_n(~zrst && irq_ready), .bus_go(go), .bus_a(a), .bus_wr(wr), .bus_io(io), .bus_m1(m1),
              .bus_do(dout), .bus_di(di), .wait_n(wait_m & wait_q), .int_n(int_n), .nmi_n(~r_ctl[1]), .halt_n(halt_n), .espera(z_esp));

  // ---------------------------------------------------------------- memoria
  wire [7:0] mq;
  wire m_rrq, pk_rrq; wire [23:0] m_adr, pk_adr;
  assign BUS_RRQ  = zrst ? pk_rrq : m_rrq;            // Z80 parada: o canal e do tradutor (ROM pela janela)
  assign ROM_ADDR = zrst ? pk_adr : m_adr;
  sms_mem u_mem (.irq_ready(irq_ready),.clk(clkin), .reset(zrst), .go(go & ~io), .a(a), .wr(wr), .d(dout), .q(mq), .wait_n(wait_m),
                 .r_base(r_base), .r_mask(r_mask), .pk_map(pk_map), .pk_sel(idx[1:0]),
                 .BUS_RDY(BUS_RDY), .BUS_RRQ(m_rrq), .ROM_ADDR(m_adr), .ROM_DATA_IN(ROM_DATA_IN),
                 .sram_a(sram_a), .sram_d(sram_d), .sram_oe_n(sram_oe_n), .sram_we_n(sram_we_n));

  // ---------------------------------------------------------------- I/O (decodificacao parcial do SMS: A7, A6, A0)
  wire iog  = go & io & ~m1;                         // INTA (io & m1) le FFh
  wire [7:0] vq, vcnt, hcnt;
  wire [13:0] va; wire [4:0] ca; wire [7:0] r0, r1, r2, r5, r6, vw_blk; wire vw_ev;
  sms_vdp u_vdp (.snap(we_q && ra_q==6 && di_q==8'hBA), .frozen(frozen), .ready(ready), .sat_out(sat_out), .sx_addr(idx[8:0]), .sx_load(we_q && ra_q == 4'd6 && di_q == 8'hB9), .sx_q(sx_q), .clk(clkin), .reset(zrst || !irq_ready), .zce(zce), .io_go(iog && a[7:6] == 2'b10), .io_wr(wr), .io_c(a[0]),
                 .io_d(dout), .q(vq), .vcnt(vcnt), .hcnt(hcnt), .irq_n(int_n),
                 .pk_a(va), .pk_vram(pk_vram), .pk_ca(ca), .pk_cram(pk_cram), .o_r0(r0), .o_r1(r1), .o_r2(r2),
                 .o_r5(r5), .o_r6(r6), .vw_ev(vw_ev), .vw_blk(vw_blk), .pk_reg(pk_reg), .vblank(vblank));
  // Delay both read sources equally. Two cycles preserve alternating X.
  (* keep="true" *) reg [7:0] bus1, bus2;
  always @(posedge clkin) begin
    bus1 <= (frozen && ready) ? sat_out : pk_vram;
    bus2 <= bus1;
  end
  sms_trad u_trad (.clk(clkin), .idx(idx), .rd_ev(rd_ev), .idx_wr(idx_wr), .va(va), .vq(bus2), .ca(ca),
                   .cq(pk_cram), .r0(r0), .r1(r1), .r2(r2), .r5(r5), .r6(r6), .vw_ev(vw_ev), .vw_blk(vw_blk),
                   .tv(tv), .sj_q(sj_q), .e_sujo(e_sujo), .zrst(zrst), .r_base(r_base), .BUS_RDY(BUS_RDY),
                   .pk_rrq(pk_rrq), .pk_adr(pk_adr), .ROM_DATA_IN(ROM_DATA_IN));
`ifdef SMS_DBG
  // conferencia do multiciclo do tradutor (TS_TRAD, 8 clk): numa leitura do dado (fora do mapa de sujos), o indice tem
  // de estar parado ha >= 16 clk e o dado da vista ha >= 8.  Uma mudanca do dado causada pela Z80 bem na hora (escrita
  // na VRAM, CRAM ou registrador lido) conta a parte, em dbg_trad_z80: o bloco fica sujo e e copiado de novo.
  reg [15:0] dq_idx = 16'd0; reg [7:0] dq_pk = 8'd0; reg [7:0] est_idx = 8'd0, est_pk = 8'd0;
  integer dbg_trad = 0, dbg_trad_z80 = 0, dbg_sujo = 0;
  always @(posedge clkin) begin
    dq_idx <= idx; dq_pk <= pk;
    est_idx <= (idx != dq_idx) ? 8'd0 : (est_idx == 8'hFF) ? 8'hFF : est_idx + 8'd1;
    est_pk  <= (pk != dq_pk) ? 8'd0 : (est_pk == 8'hFF) ? 8'hFF : est_pk + 8'd1;
    if (rd_ev && !e_sujo && idx[15:14] != 2'd3) begin
      if (est_idx < 8'd16) dbg_trad = dbg_trad + 1;
      else if (est_pk < 8'd8) dbg_trad_z80 = dbg_trad_z80 + 1;
    end
    // mapa de sujos: uma marca pendente nunca pode ser trocada por outra antes de gravada
    if (vw_ev && u_trad.sj_p && !(u_trad.sj_clr && u_trad.sj_mesmo) && u_trad.sj_clr) dbg_sujo = dbg_sujo + 1;
  end
`endif
  wire signed [15:0] psg_s;
  sms_psg u_psg (.clk(clkin), .reset(zrst), .zce(zce), .wr(iog && wr && a[7:6] == 2'b01), .d(dout),
                 .sample(psg_s));
`ifdef SMS_TOM
  // DIAGNOSTICO do som no console (nunca na entrega): bipe fixo de 1 kHz, +-4096, somado ao PSG, gerado aqui sem a Z80.
  // Bipe e musica: o som chega; bipe sem musica: o PSG nao recebe as escritas; nada: DAC, relogio ou pinos.
`ifdef SMS_84
  localparam [15:0] TOM_MEIO = 16'd42017;          // 84,035 MHz / 2000
`else
  localparam [15:0] TOM_MEIO = 16'd48020;          // 96,04 MHz / 2000
`endif
  reg [15:0] tom_c = 16'd0; reg tom_o = 1'b0;
  always @(posedge clkin) if (tom_c == TOM_MEIO) begin tom_c <= 16'd0; tom_o <= ~tom_o; end else tom_c <= tom_c + 16'd1;
  assign aud_sample = (psg_s >>> 1) + (tom_o ? 16'sd4096 : -16'sd4096);
`else
  assign aud_sample = psg_s;
`endif
  reg [7:0] r_3e = 8'h00, r_3f = 8'hFF;              // controle de memoria (so guarda) e de I/O (TH/TR)
  wire th_a = r_3f[1] ? 1'b1 : r_3f[5];              // console de exportacao: le o nivel que sai
  wire th_b = r_3f[3] ? 1'b1 : r_3f[7];

  // dado lido: escolhido no go, pelo tipo do acesso
  reg [2:0] fonte = 3'd0;                            // 0 memoria, 1 VDP, 2 V, 3 H, 4 DC, 5 DD, 7 FFh
  reg [7:0] iov = 8'hFF;
  always @(posedge clkin) begin
    if (zrst) begin r_3e <= 8'h00; r_3f <= 8'hFF; fonte <= 3'd0; end
    else if (go) begin
      if (!io) fonte <= 3'd0;
      else if (m1) fonte <= 3'd7;
      else case (a[7:6])
        2'b00: begin fonte <= 3'd7; if (wr) begin if (a[0]) r_3f <= dout; else r_3e <= dout; end end
        2'b01: fonte <= a[0] ? 3'd3 : 3'd2;
        2'b10: fonte <= 3'd1;
        default: fonte <= a[0] ? 3'd5 : 3'd4;
      endcase
      if (io) iov <= a[0] ? hcnt : vcnt;               // V/H no instante do acesso
    end
    case (fonte)
      3'd0: di <= mq;
      3'd1: di <= vq;
      3'd2, 3'd3: di <= iov;
      3'd4: di <= r_dc;
      3'd5: di <= {th_b, th_a, r_dd[5:0]};
      default: di <= 8'hFF;
    endcase
  end

  // ---------------------------------------------------------------- quadro (para o lado do SNES)
  reg vb_q = 1'b0;
  always @(posedge clkin) begin
    vb_q <= vblank;
    if (vblank & ~vb_q) quadro <= quadro + 8'd1;
    if (vblank & ~vb_q) begin z_par_q <= z_par; z_par <= 16'd0; end
    else if (zce && z_esp && z_par != 16'hFFFF) z_par <= z_par + 16'd1;
  end
endmodule

// NTSC experimental. 59736 T por 357366 pulsos mestre.
// O segundo RUN e o primeiro comando de controle depois do NMI.
// Soltar perto de 224 linhas depois: proxima captura perto da linha 38.
// Sem segundo RUN, destravar em dois quadros (painel).
module sync15(input clk,input master,input run,input mark,output reg ce,output reg started);
 (* ASYNC_REG = "TRUE" *) reg [1:0] meta = 0;
 reg last=0;
 reg [15:0] phase=0;
 wire [16:0] sum={1'b0,phase}+17'd9956;
 wire tick=meta[1] && !last;
 reg [16:0] wait_t=0;
 reg armed=0;
 initial begin ce=0; started=0; end
 always @(posedge clk) begin
   meta<={meta[0],master};
   last<=meta[1];
   ce<=tick && sum>=17'd59561;
   if(tick) phase<=sum>=17'd59561 ? sum-17'd59561 : sum;
   if(!run) begin started<=0; armed<=0; wait_t<=17'd119472; end
   else if(!started) begin
     if(mark && !armed) begin armed<=1; wait_t<=17'd51072; end
     else if(ce) begin
       if(wait_t==1) started<=1;
       else wait_t<=wait_t-1'b1;
     end
   end
 end
endmodule
