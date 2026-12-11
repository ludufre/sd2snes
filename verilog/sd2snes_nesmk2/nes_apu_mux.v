// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
//
// nes_apu_mux.v -- APU do NES com os canais multiplexados NO TEMPO num unico circuito.  Mesma interface e mesmo comportamento (ao nivel do ciclo de CPU) de nes_apu.v,
// escrito do zero a partir da NESdev wiki (copias em ref/web/).  Nenhum codigo de terceiros.
//
// IDEIA.  Cada canal so' precisa avancar uma vez por ciclo de CPU (`ce`, >= 53 clk de 96 MHz).  Em vez de 4 copias de temporizador/comprimento/envelope
// (+ sweep em dois pulsos), UM bloco combinacional processa um canal por "slot" de 4 clk e grava o resultado de volta no arquivo de registradores
// (RAM distribuida, 4 entradas).  Slots depois de cada ce:  0..3 = canais pulso1, pulso2, triangulo, ruido;  4 = DMC;  5..8 = saidas dos 4 canais (mixer).
// Escritas/eventos do ce sao travados (l_*) no proprio ce; tudo o mais so' muda em `eng_adv` (1 a cada 4 clk) => caminhos eng->eng tem 4 periodos (40 ns,
// restricao propria no UCF; NAO herdam o multiciclo de 150 ns do resto do nucleo).  A semantica "todos os registradores atualizam juntos no ce" e' preservada:
// o slot le' o estado ANTIGO do canal, aplica a escrita do CPU e depois timer/envelope/comprimento/sweep (o que vem depois vence, como nas atribuicoes
// nao bloqueantes de nes_apu.v), e so' entao grava.
//
// FONTES (por regra): APU (visao geral), APU_Frame_Counter, APU_Length_Counter, APU_Envelope, APU_Sweep, APU_Pulse, APU_Triangle, APU_Noise, APU_DMC, APU_Mixer
// (NESdev wiki).  Mapa de registradores: canais 0..3 em $4000+4*c (FONTE: APU "Registers"), logo a[4:2] = canal.
`timescale 1ns / 1ps

module nes_apu_mux #(parameter PULSE_HEX = "apu_pulse.hex", TND_HEX = "apu_tnd.hex") (
  input             clk,
  input             rst,
  input             ce,
  input             wr,
  input      [4:0]  a,
  input      [7:0]  d,
  input             rd_status,
  input             par,
  output     [7:0]  status,
  output            irq,
  output            dmc_req,
  output     [15:0] dmc_addr,
  input             dmc_ack,
  input      [7:0]  dmc_data,
  output     [15:0] mix_u16,
  output signed [15:0] sample
);
  // ---- tabelas.  FONTE: APU_Length_Counter ("Length table"), APU_Noise ("Period table" NTSC), APU_DMC ("Pitch table" NTSC) --------------------------------
  function [7:0] len_tab(input [4:0] i);
    case (i)
      5'd0: len_tab = 10;  5'd1: len_tab = 254; 5'd2: len_tab = 20;  5'd3: len_tab = 2;   5'd4: len_tab = 40;  5'd5: len_tab = 4;   5'd6: len_tab = 80;  5'd7: len_tab = 6;
      5'd8: len_tab = 160; 5'd9: len_tab = 8;   5'd10: len_tab = 60; 5'd11: len_tab = 10; 5'd12: len_tab = 14; 5'd13: len_tab = 12; 5'd14: len_tab = 26; 5'd15: len_tab = 14;
      5'd16: len_tab = 12; 5'd17: len_tab = 16; 5'd18: len_tab = 24; 5'd19: len_tab = 18; 5'd20: len_tab = 48; 5'd21: len_tab = 20; 5'd22: len_tab = 96; 5'd23: len_tab = 22;
      5'd24: len_tab = 192; 5'd25: len_tab = 24; 5'd26: len_tab = 72; 5'd27: len_tab = 26; 5'd28: len_tab = 16; 5'd29: len_tab = 28; 5'd30: len_tab = 32; default: len_tab = 30;
    endcase
  endfunction
  function [11:0] noise_tab(input [3:0] i);
    case (i)
      4'd0: noise_tab = 4;   4'd1: noise_tab = 8;   4'd2: noise_tab = 16;  4'd3: noise_tab = 32;  4'd4: noise_tab = 64;  4'd5: noise_tab = 96;  4'd6: noise_tab = 128; 4'd7: noise_tab = 160;
      4'd8: noise_tab = 202; 4'd9: noise_tab = 254; 4'd10: noise_tab = 380; 4'd11: noise_tab = 508; 4'd12: noise_tab = 762; 4'd13: noise_tab = 1016; 4'd14: noise_tab = 2034; default: noise_tab = 4068;
    endcase
  endfunction
  function [8:0] dmc_tab(input [3:0] i);
    case (i)
      4'd0: dmc_tab = 428; 4'd1: dmc_tab = 380; 4'd2: dmc_tab = 340; 4'd3: dmc_tab = 320; 4'd4: dmc_tab = 286; 4'd5: dmc_tab = 254; 4'd6: dmc_tab = 226; 4'd7: dmc_tab = 214;
      4'd8: dmc_tab = 190; 4'd9: dmc_tab = 160; 4'd10: dmc_tab = 142; 4'd11: dmc_tab = 128; 4'd12: dmc_tab = 106; 4'd13: dmc_tab = 84; 4'd14: dmc_tab = 72; default: dmc_tab = 54;
    endcase
  endfunction
  // FONTE: APU_Pulse "Sequence lookup table", indice = fase 0..7
  function duty_bit(input [1:0] duty, input [2:0] pos);
    reg [7:0] row;
    begin
      case (duty)
        2'd0: row = 8'b01000000;
        2'd1: row = 8'b01100000;
        2'd2: row = 8'b01111000;
        default: row = 8'b10011111;
      endcase
      duty_bit = row[7 - pos];
    end
  endfunction
  // alvo do sweep.  FONTE: APU_Sweep: change = periodo >> shift; pulso 1 soma o complemento de um (-c-1), pulso 2 o de dois (-c); alvo negativo vira 0
  function [11:0] target(input [10:0] per, input neg, input [2:0] shf, input one);
    reg [10:0] c; reg signed [13:0] r;
    begin
      c = per >> shf;
      if (neg) begin r = $signed({3'b000, per}) - $signed({3'b000, c}) - (one ? 14'sd1 : 14'sd0); target = (r < 0) ? 12'd0 : r[11:0]; end
      else target = {1'b0, per} + {1'b0, c};
    end
  endfunction

  // ---- parte lenta (so' muda no ce): fase, $4015, contador de quadros -- identicos a nes_apu.v -----------------------------------------------------------
  wire w = wr;
  reg [3:0] en;
  reg       phase;
  always @(posedge clk) if (rst) phase <= 1'b0; else if (ce) phase <= ~phase;

  // FONTE: APU_Frame_Counter.  passos em ciclos de CPU: modo 0: 7457 Q, 14913 Q+H, 22371 Q, 29828/29829/29830 IRQ (29829 Q+H), recomeca em 29830;
  //                                                     modo 1: 7457 Q, 14913 Q+H, 22371 Q, 37281 Q+H, recomeca em 37282.
  reg        fc_mode, fc_inh, fc_irq;
  reg [15:0] fc;
  reg [2:0]  fc_dly;
  reg        fc_apply_m, fc_mode_new;
  wire [15:0] fcn = fc + 16'd1;
  wire q_ev = !fc_mode ? (fcn == 16'd7457 || fcn == 16'd14913 || fcn == 16'd22371 || fcn == 16'd29829)
                       : (fcn == 16'd7457 || fcn == 16'd14913 || fcn == 16'd22371 || fcn == 16'd37281);
  wire h_ev = !fc_mode ? (fcn == 16'd14913 || fcn == 16'd29829) : (fcn == 16'd14913 || fcn == 16'd37281);
  reg q_ev_r, h_ev_r, qh_base_r;
  always @(posedge clk) begin q_ev_r <= q_ev; h_ev_r <= h_ev; qh_base_r <= (fc_dly == 3'd1) && fc_apply_m; end
  wire qh_apply = qh_base_r && !(w && a == 5'h17);
  wire qclk = q_ev_r | qh_apply;
  wire hclk = h_ev_r | qh_apply;
  always @(posedge clk) begin
    if (rst) begin fc_mode <= 1'b0; fc_inh <= 1'b0; fc_irq <= 1'b0; fc <= 16'd0; fc_dly <= 3'd0; fc_apply_m <= 1'b0; fc_mode_new <= 1'b0; end
    else if (ce) begin
      fc <= fcn;
      if (!fc_mode) begin
        if (fcn == 16'd29828 || fcn == 16'd29829 || fcn == 16'd29830) begin if (!fc_inh) fc_irq <= 1'b1; end
        if (fcn == 16'd29830) fc <= 16'd0;
      end else if (fcn == 16'd37282) fc <= 16'd0;
      if (rd_status) fc_irq <= 1'b0;
      if (w && a == 5'h17) begin
        fc_inh <= d[6]; if (d[6]) fc_irq <= 1'b0;
        fc_apply_m <= d[7]; fc_dly <= par ? 3'd3 : 3'd4;
        fc_mode_new <= d[7];
      end else if (fc_dly != 3'd0) begin
        fc_dly <= fc_dly - 3'd1;
        if (fc_dly == 3'd1) begin fc <= 16'd0; fc_mode <= fc_mode_new; end
      end
    end
  end
  always @(posedge clk) if (rst) en <= 4'd0; else if (ce && w && a == 5'h15) en <= d[3:0];

  // ---- trava do ce: o que o motor precisa saber deste ciclo de CPU ---------------------------------------------------------------------------------------
  reg       l_w, l_q, l_h, l_ph, l_ack;
  reg [4:0] l_a;
  reg [7:0] l_d, l_dat;
  always @(posedge clk) begin
    if (rst) begin l_w <= 1'b0; l_q <= 1'b0; l_h <= 1'b0; l_ph <= 1'b0; l_ack <= 1'b0; l_a <= 5'd0; l_d <= 8'd0; l_dat <= 8'd0; end
    else if (ce) begin l_w <= w; l_q <= qclk; l_h <= hclk; l_ph <= phase; l_ack <= dmc_ack; l_a <= a; l_d <= d; l_dat <= dmc_data; end
  end

  // ---- sequenciador dos slots (grupo "eng_": restricao de 4 periodos) -----------------------------------------------------------------------------------
  reg       eng_init, eng_run;
  reg [1:0] eng_sub;
  reg [3:0] eng_s;
  always @(posedge clk) begin
    if (rst) begin eng_init <= 1'b1; eng_run <= 1'b1; eng_sub <= 2'd0; eng_s <= 4'd0; end
    else if (ce && !eng_init) begin eng_run <= 1'b1; eng_sub <= 2'd0; eng_s <= 4'd0; end
    else if (eng_run) begin
      eng_sub <= eng_sub + 2'd1;
      if (eng_sub == 2'd3) begin
        if (eng_s == 4'd8) begin eng_run <= 1'b0; eng_init <= 1'b0; end else eng_s <= eng_s + 4'd1;
      end
    end
  end
  wire eng_adv  = eng_run & (eng_sub == 2'd3);
  wire s_upd    = eng_s < 4'd4;
  wire s_dmc    = eng_s == 4'd4;
  wire s_out    = eng_s > 4'd4;
  wire [1:0] rc = s_out ? (eng_s[1:0] + 2'd3) : eng_s[1:0];         // canal do slot: 0..3 (saidas: s=5..8 -> 0..3)
  wire       rcp = ~rc[1];                                           // canal de pulso

  // ---- arquivo de registradores: campos comuns (4 canais) e de pulso (2) ---------------------------------------------------------------------------------
  // comum: {estart, edec[3:0], ediv[3:0], vol[3:0], cst, halt, len[7:0], per[11:0], tim[11:0]}  (halt = "loop/halt" do envelope+comprimento; no triangulo e' o controle)
  // pulso: {sw_div[2:0], sw_rl, sw_shf[2:0], sw_neg, sw_per[2:0], sw_en, pos[2:0], duty[1:0]}
  reg [46:0] eng_cf [0:3];
  reg [16:0] eng_pf [0:1];
  wire [46:0] cw = eng_cf[rc];
  wire [16:0] pw = eng_pf[rc[0]];
  wire [11:0] o_tim = cw[11:0];   wire [11:0] o_per = cw[23:12]; wire [7:0] o_len = cw[31:24]; wire o_halt = cw[32]; wire o_cst = cw[33];
  wire [3:0] o_vol = cw[37:34];   wire [3:0] o_ediv = cw[41:38]; wire [3:0] o_edec = cw[45:42]; wire o_estart = cw[46];
  wire [1:0] o_duty = pw[1:0];    wire [2:0] o_pos = pw[4:2];    wire o_swen = pw[5];   wire [2:0] o_swper = pw[8:6]; wire o_swneg = pw[9];
  wire [2:0] o_swshf = pw[12:10]; wire o_swrl = pw[13];          wire [2:0] o_swdiv = pw[16:14];
  wire [11:0] tgt = target(o_per[10:0], o_swneg, o_swshf, ~rc[0]);           // pulso 1 (rc=0): complemento de um

  // triangulo e ruido (instancia unica): registradores simples
  reg [6:0] eng_lin_rv, eng_lin; reg eng_trl; reg [4:0] eng_seq;
  reg       eng_mode; reg [14:0] eng_sr;
  reg [3:0] eng_lnz;                                                          // comprimento != 0, por canal (para $4015)
  reg [3:0] eng_o0, eng_o1, eng_o2, eng_o3;                                   // saidas de 4 bits de cada canal (mixer)

  // ---- passo de atualizacao de um canal (combinacional) ----------------------------------------------------------------------------------------------------
  reg [11:0] n_tim, n_per; reg [7:0] n_len; reg n_halt, n_cst, n_estart; reg [3:0] n_vol, n_ediv, n_edec;
  reg [1:0] n_duty; reg [2:0] n_pos, n_swper, n_swshf, n_swdiv; reg n_swen, n_swneg, n_swrl;
  reg [6:0] n_lin_rv, n_lin; reg n_trl; reg [4:0] n_seq; reg n_mode; reg [14:0] n_sr;
  wire wsel = l_w & (l_a[4:2] == {1'b0, rc});
  wire tick = ~rcp | l_ph;                                     // pulsos andam a cada 2 ciclos de CPU (phase), triangulo e ruido a cada ciclo
  wire reld = (o_tim == 12'd0) | ((rc == 2'd3) & (o_tim == 12'd1));
  wire nfb  = eng_sr[0] ^ (eng_mode ? eng_sr[6] : eng_sr[1]);
  always @* begin
    n_tim = o_tim; n_per = o_per; n_len = o_len; n_halt = o_halt; n_cst = o_cst; n_estart = o_estart; n_vol = o_vol; n_ediv = o_ediv; n_edec = o_edec;
    n_duty = o_duty; n_pos = o_pos; n_swper = o_swper; n_swshf = o_swshf; n_swdiv = o_swdiv; n_swen = o_swen; n_swneg = o_swneg; n_swrl = o_swrl;
    n_lin_rv = eng_lin_rv; n_lin = eng_lin; n_trl = eng_trl; n_seq = eng_seq; n_mode = eng_mode; n_sr = eng_sr;
    // 1) escrita do CPU.  FONTE: APU (mapa de registradores)
    if (wsel) begin
      case (l_a[1:0])
        2'd0: begin
          if (rc == 2'd2) begin n_halt = l_d[7]; n_lin_rv = l_d[6:0]; end                    // $4008: controle + recarga do contador linear
          else begin n_halt = l_d[5]; n_cst = l_d[4]; n_vol = l_d[3:0]; if (rcp) n_duty = l_d[7:6]; end
        end
        2'd1: if (rcp) begin n_swen = l_d[7]; n_swper = l_d[6:4]; n_swneg = l_d[3]; n_swshf = l_d[2:0]; n_swrl = 1'b1; end
        2'd2: if (rc == 2'd3) begin n_mode = l_d[7]; n_per = noise_tab(l_d[3:0]); end else n_per[7:0] = l_d;
        default: begin
          if (rc != 2'd3) n_per[10:8] = l_d[2:0];
          if (en[rc]) n_len = len_tab(l_d[7:3]);
          if (rcp) n_pos = 3'd0;                                   // FONTE: APU_Length_Counter: "The envelope is restarted, for pulse channels phase is reset"
          if (rc != 2'd2) n_estart = 1'b1;
          if (rc == 2'd2) n_trl = 1'b1;
        end
      endcase
    end
    if (l_w && l_a == 5'h15 && !l_d[rc]) n_len = 8'd0;          // desabilitar zera o comprimento
    // 2) temporizador.  FONTE: APU_Pulse / APU_Triangle / APU_Noise (o ruido recarrega em 1 ou 0)
    if (tick) begin
      if (reld) begin
        n_tim = o_per;
        if (rcp) n_pos = o_pos - 3'd1;
        if (rc == 2'd2 && o_len != 8'd0 && eng_lin != 7'd0) n_seq = eng_seq + 5'd1;
        if (rc == 2'd3) n_sr = {nfb, eng_sr[14:1]};
      end else n_tim = o_tim - 12'd1;
    end
    // 3) quarto de quadro: envelope (pulsos e ruido) / contador linear (triangulo).  FONTE: APU_Envelope, APU_Triangle
    if (l_q) begin
      if (rc == 2'd2) begin
        if (eng_trl) n_lin = eng_lin_rv; else if (eng_lin != 7'd0) n_lin = eng_lin - 7'd1;
        if (!o_halt) n_trl = 1'b0;
      end else if (!o_estart) begin
        if (o_ediv == 4'd0) begin
          n_ediv = o_vol;
          if (o_edec != 4'd0) n_edec = o_edec - 4'd1; else if (o_halt) n_edec = 4'd15;
        end else n_ediv = o_ediv - 4'd1;
      end else begin n_estart = 1'b0; n_edec = 4'd15; n_ediv = o_vol; end
    end
    // 4) meio quadro: comprimento (todos) e sweep (pulsos).  FONTE: APU_Length_Counter, APU_Sweep
    if (l_h) begin
      if (!o_halt && o_len != 8'd0) n_len = o_len - 8'd1;
      if (rcp) begin
        if (o_swdiv == 3'd0 && o_swen && o_swshf != 3'd0 && !(o_per[10:0] < 11'd8 || tgt > 12'h7FF)) n_per = {1'b0, tgt[10:0]};
        if (o_swdiv == 3'd0 || o_swrl) begin n_swdiv = o_swper; n_swrl = 1'b0; end else n_swdiv = o_swdiv - 3'd1;
      end
    end
  end

  wire        we_c  = eng_adv & s_upd;
  wire [46:0] w_cf  = eng_init ? ((rc == 2'd3) ? ((47'd4 << 12) | 47'd4) : 47'd0)           // reset: ruido com periodo/temporizador 4, resto 0
                               : {n_estart, n_edec, n_ediv, n_vol, n_cst, n_halt, n_len, n_per, n_tim};
  wire [16:0] w_pf  = eng_init ? 17'd0 : {n_swdiv, n_swrl, n_swshf, n_swneg, n_swper, n_swen, n_pos, n_duty};
  always @(posedge clk) begin
    if (we_c) eng_cf[rc] <= w_cf;
    if (we_c & rcp) eng_pf[rc[0]] <= w_pf;
  end
  // regs simples do triangulo/ruido e flags de comprimento
  always @(posedge clk) begin
    if (rst) begin eng_lin_rv <= 7'd0; eng_lin <= 7'd0; eng_trl <= 1'b0; eng_seq <= 5'd0; eng_mode <= 1'b0; eng_sr <= 15'd1; eng_lnz <= 4'd0; end
    else if (eng_adv & ~eng_init & s_upd) begin
      eng_lnz[rc] <= (n_len != 8'd0);
      if (rc == 2'd2) begin eng_lin_rv <= n_lin_rv; eng_lin <= n_lin; eng_trl <= n_trl; eng_seq <= n_seq; end
      if (rc == 2'd3) begin eng_mode <= n_mode; eng_sr <= n_sr; end
    end
  end

  // ---- saidas dos canais (slots 5..8), lendo o estado JA' atualizado ------------------------------------------------------------------------------------
  // pulso: silencia se comprimento 0, periodo < 8, alvo do sweep > $7FF ou bit de sequencia 0.  FONTE: APU_Pulse, APU_Sweep.  Ruido: comprimento 0 ou bit 0 do LFSR.  FONTE: APU_Noise
  wire [3:0] envv  = o_cst ? o_vol : o_edec;
  wire       mute_p = (o_len == 8'd0) || (o_per[10:0] < 11'd8) || (tgt > 12'h7FF) || !duty_bit(o_duty, o_pos);
  wire       mute_n = (o_len == 8'd0) || eng_sr[0];
  wire [3:0] tri_o  = eng_seq[4] ? eng_seq[3:0] : ~eng_seq[3:0];                // 15,14,..,0,0,1,..,15.  FONTE: APU_Triangle
  wire [3:0] outv   = (rc == 2'd2) ? tri_o : ((rcp ? mute_p : mute_n) ? 4'd0 : envv);
  always @(posedge clk) begin
    if (rst) begin eng_o0 <= 4'd0; eng_o1 <= 4'd0; eng_o2 <= 4'd0; eng_o3 <= 4'd0; end
    else if (eng_adv & s_out) begin
      case (rc) 2'd0: eng_o0 <= outv; 2'd1: eng_o1 <= outv; 2'd2: eng_o2 <= outv; default: eng_o3 <= outv; endcase
    end
  end

  // ---- DMC (instancia unica, slot 4).  FONTE: APU_DMC -------------------------------------------------------------------------------------------------------
  reg        d_irq_en, d_loop, d_irq; reg [8:0] d_rate, d_tim; reg [6:0] d_out; reg [7:0] d_sa, d_sl; reg [15:0] d_addr; reg [12:0] d_rem;
  reg [7:0]  d_shift, d_buf; reg d_bufe, d_sil; reg [2:0] d_bits; reg d_pend; reg dmc_en;
  assign dmc_req  = d_pend;
  assign dmc_addr = d_addr;
  wire dmc_step = eng_adv & ~eng_init & s_dmc;
  always @(posedge clk) begin
    if (rst) begin d_irq_en <= 0; d_loop <= 0; d_irq <= 0; d_rate <= 9'd428; d_tim <= 9'd428; d_out <= 0; d_sa <= 0; d_sl <= 0; d_addr <= 16'hC000; d_rem <= 0; d_shift <= 0; d_buf <= 0; d_bufe <= 1; d_sil <= 1; d_bits <= 0; d_pend <= 0; dmc_en <= 0; end
    else if (dmc_step) begin
      if (l_w) case (l_a)
        5'h10: begin d_irq_en <= l_d[7]; d_loop <= l_d[6]; d_rate <= dmc_tab(l_d[3:0]); if (!l_d[7]) d_irq <= 1'b0; end
        5'h11: d_out <= l_d[6:0];
        5'h12: d_sa <= l_d;
        5'h13: d_sl <= l_d;
        5'h15: begin
          dmc_en <= l_d[4]; d_irq <= 1'b0;
          if (!l_d[4]) d_rem <= 13'd0;
          else if (d_rem == 0) begin d_addr <= {2'b11, d_sa, 6'b000000}; d_rem <= {d_sl, 4'b0000} + 13'd1; end
        end
        default: ;
      endcase
      if (d_tim == 9'd0 || d_tim == 9'd1) begin
        d_tim <= d_rate;
        if (!d_sil) begin
          if (d_shift[0]) begin if (d_out < 7'd126) d_out <= d_out + 7'd2; end
          else begin if (d_out > 7'd1) d_out <= d_out - 7'd2; end
          d_shift <= {1'b0, d_shift[7:1]};
        end
        d_bits <= d_bits - 3'd1;
        if (d_bits == 3'd0) begin
          if (d_bufe) d_sil <= 1'b1;
          else begin d_sil <= 1'b0; d_shift <= d_buf; d_bufe <= 1'b1; end
        end
      end else d_tim <= d_tim - 9'd1;
      if (d_bufe && d_rem != 0) d_pend <= 1'b1;
      if (l_ack) begin
        d_pend <= 1'b0; d_buf <= l_dat; d_bufe <= 1'b0; d_addr <= {1'b1, d_addr[14:0] + 15'd1};
        if (d_rem == 13'd1) begin
          if (d_loop) begin d_addr <= {2'b11, d_sa, 6'b000000}; d_rem <= {d_sl, 4'b0000} + 13'd1; end
          else begin d_rem <= 13'd0; if (d_irq_en) d_irq <= 1'b1; end
        end else d_rem <= d_rem - 13'd1;
      end
    end
  end

  // ---- $4015, IRQ e mixer.  FONTE: APU ($4015); APU_Mixer (tabelas) ------------------------------------------------------------------------------------------
  assign status = {d_irq, fc_irq, 1'b0, (d_rem != 0), eng_lnz[3], eng_lnz[2], eng_lnz[1], eng_lnz[0]};
  assign irq = fc_irq | d_irq;
  (* ram_style = "block" *) reg [15:0] pulse_rom [0:31];
  (* ram_style = "block" *) reg [15:0] tnd_rom   [0:255];
  initial begin $readmemh(PULSE_HEX, pulse_rom); $readmemh(TND_HEX, tnd_rom); end
  wire [4:0] pidx = {1'b0, eng_o0} + {1'b0, eng_o1};
  wire [7:0] tidx = {eng_o2, 1'b0} + {2'b0, eng_o2} + {3'b0, eng_o3, 1'b0} + {1'b0, d_out};
  reg [15:0] pv, tv;
  always @(posedge clk) begin pv <= pulse_rom[pidx]; tv <= tnd_rom[tidx]; end
  assign mix_u16 = pv + tv;
  assign sample = $signed({1'b0, mix_u16[15:1]}) - 16'sd16384;
endmodule
