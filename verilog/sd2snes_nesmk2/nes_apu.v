// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
//
// nes_apu.v -- APU do NES (2A03) escrita do zero para este projeto a partir da NESdev wiki (copias em ref/web/).  Nenhum codigo de terceiros.
// Canais: 2 pulsos (envelope, sweep, comprimento), triangulo (contador linear, comprimento), ruido (LFSR de 15 bits), DMC (leitura por DMA, IRQ),
// contador de quadros (modo 4/5 passos, IRQ) e mixer nao linear por tabelas.  Unidade de tempo: `ce` = 1 ciclo de CPU (NTSC).
//
// FONTES (por regra, abaixo):  APU (visao geral), APU_Frame_Counter, APU_Length_Counter, APU_Envelope, APU_Sweep, APU_Pulse, APU_Triangle, APU_Noise, APU_DMC, APU_Mixer.
// Limitacoes conhecidas (nao modeladas): corridas de 1 ciclo entre recarga do comprimento e o clock de meio quadro; conflito de $4011 com o clock do DMC; DMA do DMC
// durante OAM DMA; silenciamento de frequencias ultrassonicas do triangulo; filtros passa-alta/baixa do analogico.
`timescale 1ns / 1ps

module nes_apu #(parameter PULSE_HEX = "apu_pulse.hex", TND_HEX = "apu_tnd.hex") (
  input             clk,
  input             rst,
  input             ce,               // 1 ciclo de CPU
  // escritas ($4000-$4017) e leitura de status ($4015)
  input             wr,               // pulso no ce da escrita
  input      [4:0]  a,                // endereco baixo ($4000 + a)
  input      [7:0]  d,
  input             rd_status,        // pulso no ce da leitura de $4015 (zera o IRQ do quadro)
  input             par,              // paridade do ciclo de CPU (para o atraso do $4017: FONTE APU_Frame_Counter)
  output     [7:0]  status,           // valor lido em $4015 (bit 5 = barramento aberto, fornecido pelo sistema)
  output            irq,              // IRQ do quadro ou do DMC (nivel)
  // DMC DMA
  output            dmc_req,
  output     [15:0] dmc_addr,
  input             dmc_ack,          // pulso: dmc_data valido, o byte foi entregue
  input      [7:0]  dmc_data,
  // saida
  output     [15:0] mix_u16,          // mixer nao linear, 0..~65535 (sem sinal)
  output signed [15:0] sample         // mix centrado em 0 (para o I2S)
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
  // FONTE: APU_Pulse "Sequence lookup table" (12,5% / 25% / 50% / 25% negado), indice = fase 0..7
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

  // ---- escrita de registradores --------------------------------------------------------------------------------------------------------------
  wire w = wr;
  reg [3:0] en;                 // $4015 bits 0..3: pulso1, pulso2, triangulo, ruido
  reg       dmc_en;
  reg       phase;              // 0/1 por ciclo de CPU: o APU cycle = 2 ciclos de CPU (os timers de pulso andam em phase==1)
  always @(posedge clk) if (rst) phase <= 1'b0; else if (ce) phase <= ~phase;

  // ---- contador de quadros.  FONTE: APU_Frame_Counter (ref/web/nes_APU_Frame_Counter.html) -----------------------------------------------------------------
  // passos em ciclos de CPU (3728,5 APU = 7457 CPU): modo 0: 7457 Q, 14913 Q+H, 22371 Q, 29828/29829/29830 IRQ (29829 Q+H), recomeca em 29830;
  //                                                  modo 1: 7457 Q, 14913 Q+H, 22371 Q, 37281 Q+H, recomeca em 37282.
  // Escrita em $4017: "effects occur 3 CPU cycles after the write (APU cycle) or 4 (between APU cycles)"; bit 7 gera Q+H ao aplicar; bit 6 inibe/zera o IRQ.
  reg        fc_mode, fc_inh, fc_irq;
  reg [15:0] fc;
  reg [2:0]  fc_dly;
  reg        fc_apply_m, fc_mode_new;
  wire [15:0] fcn = fc + 16'd1;
  wire q_ev = !fc_mode ? (fcn == 16'd7457 || fcn == 16'd14913 || fcn == 16'd22371 || fcn == 16'd29829)
                       : (fcn == 16'd7457 || fcn == 16'd14913 || fcn == 16'd22371 || fcn == 16'd37281);
  wire h_ev = !fc_mode ? (fcn == 16'd14913 || fcn == 16'd29829) : (fcn == 16'd14913 || fcn == 16'd37281);
  // Os eventos dependem so' de registradores que mudam no ce; ficam estaveis por >= 53 clk entre dois ce => copias REGISTRADAS (1 clk de atraso, sem efeito)
  // encurtam o caminho critico a 96 MHz (esqueleto v3: ce -> apu_wr -> qclk -> hclk -> enables = -1,28 ns).  So' o termo "$4017 escrito agora" segue combinacional.
  reg q_ev_r, h_ev_r, qh_base_r;
  always @(posedge clk) begin q_ev_r <= q_ev; h_ev_r <= h_ev; qh_base_r <= (fc_dly == 3'd1) && fc_apply_m; end
  wire qh_apply = qh_base_r && !(w && a == 5'h17);                                 // $4017 com bit 7: Q+H ao aplicar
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

  // ---- envelope (2 pulsos + ruido).  FONTE: APU_Envelope ---------------------------------------------------------------------------------------------
  // quarter clock: se start==0 o divisor anda; senao start=0, nivel=15, divisor recarrega.  Divisor em 0: recarrega com V e anda o nivel (loop => volta a 15).
  // ---- comprimento.  FONTE: APU_Length_Counter: carrega len_tab[L] se o canal esta' habilitado; decrementa no meio quadro se halt=0 e >0 ---------------------
  // ---- pulsos ------------------------------------------------------------------------------------------------------------------------------------
  reg [1:0]  p_duty   [0:1];
  reg        p_halt   [0:1];
  reg        p_const  [0:1];
  reg [3:0]  p_vol    [0:1];
  reg        p_sw_en  [0:1];
  reg [2:0]  p_sw_per [0:1];
  reg        p_sw_neg [0:1];
  reg [2:0]  p_sw_shf [0:1];
  reg        p_sw_rl  [0:1];
  reg [2:0]  p_sw_div [0:1];
  reg [10:0] p_per    [0:1];
  reg [10:0] p_tim    [0:1];
  reg [2:0]  p_pos    [0:1];
  reg [7:0]  p_len    [0:1];
  reg        p_estart [0:1];
  reg [3:0]  p_ediv   [0:1];
  reg [3:0]  p_edec   [0:1];
  reg [3:0]  p_out    [0:1];
  integer i;
  // alvo do sweep.  FONTE: APU_Sweep: change = periodo >> shift; pulso 1 soma o complemento de um (-c-1), pulso 2 o de dois (-c); alvo negativo vira 0
  function [11:0] target(input [10:0] per, input neg, input [2:0] shf, input one);
    reg [10:0] c; reg signed [13:0] r;
    begin
      c = per >> shf;
      if (neg) begin r = $signed({3'b000, per}) - $signed({3'b000, c}) - (one ? 14'sd1 : 14'sd0); target = (r < 0) ? 12'd0 : r[11:0]; end
      else target = {1'b0, per} + {1'b0, c};
    end
  endfunction
  wire [11:0] tgt0 = target(p_per[0], p_sw_neg[0], p_sw_shf[0], 1'b1);
  wire [11:0] tgt1 = target(p_per[1], p_sw_neg[1], p_sw_shf[1], 1'b0);
  wire [11:0] tgt [0:1];
  assign tgt[0] = tgt0; assign tgt[1] = tgt1;
  always @(posedge clk) begin
    if (rst) begin
      for (i = 0; i < 2; i = i + 1) begin
        p_duty[i] <= 0; p_halt[i] <= 0; p_const[i] <= 0; p_vol[i] <= 0; p_sw_en[i] <= 0; p_sw_per[i] <= 0; p_sw_neg[i] <= 0; p_sw_shf[i] <= 0; p_sw_rl[i] <= 0; p_sw_div[i] <= 0;
        p_per[i] <= 0; p_tim[i] <= 0; p_pos[i] <= 0; p_len[i] <= 0; p_estart[i] <= 0; p_ediv[i] <= 0; p_edec[i] <= 0;
      end
    end else if (ce) begin
      for (i = 0; i < 2; i = i + 1) begin
        // registradores
        if (w) begin
          if (a[4:3] == 2'b00 && a[2] == i[0]) case (a[1:0])
            2'd0: begin p_duty[i] <= d[7:6]; p_halt[i] <= d[5]; p_const[i] <= d[4]; p_vol[i] <= d[3:0]; end
            2'd1: begin p_sw_en[i] <= d[7]; p_sw_per[i] <= d[6:4]; p_sw_neg[i] <= d[3]; p_sw_shf[i] <= d[2:0]; p_sw_rl[i] <= 1'b1; end
            2'd2: p_per[i][7:0] <= d;
            default: begin
              p_per[i][10:8] <= d[2:0];
              if (en[i]) p_len[i] <= len_tab(d[7:3]);
              p_pos[i] <= 3'd0; p_estart[i] <= 1'b1;                 // FONTE: APU_Length_Counter: "The envelope is restarted, for pulse channels phase is reset"
            end
          endcase
        end
        if (w && a == 5'h15 && !d[i]) p_len[i] <= 8'd0;           // desabilitar zera o comprimento
        // timer: anda a cada ciclo APU (phase==1).  FONTE: APU_Pulse
        if (phase) begin
          if (p_tim[i] == 11'd0) begin p_tim[i] <= p_per[i]; p_pos[i] <= p_pos[i] - 3'd1; end
          else p_tim[i] <= p_tim[i] - 11'd1;
        end
        // quarter: envelope
        if (qclk) begin
          if (!p_estart[i]) begin
            if (p_ediv[i] == 4'd0) begin
              p_ediv[i] <= p_vol[i];
              if (p_edec[i] != 4'd0) p_edec[i] <= p_edec[i] - 4'd1; else if (p_halt[i]) p_edec[i] <= 4'd15;
            end else p_ediv[i] <= p_ediv[i] - 4'd1;
          end else begin p_estart[i] <= 1'b0; p_edec[i] <= 4'd15; p_ediv[i] <= p_vol[i]; end
        end
        // half: comprimento e sweep.  FONTE: APU_Sweep ("If the divider's counter is zero, the sweep is enabled, and not muting: period = target; if counter is zero or reload: counter = P...")
        if (hclk) begin
          if (!p_halt[i] && p_len[i] != 8'd0) p_len[i] <= p_len[i] - 8'd1;
          if (p_sw_div[i] == 3'd0 && p_sw_en[i] && p_sw_shf[i] != 3'd0 && !(p_per[i] < 11'd8 || tgt[i] > 12'h7FF)) p_per[i] <= tgt[i][10:0];
          if (p_sw_div[i] == 3'd0 || p_sw_rl[i]) begin p_sw_div[i] <= p_sw_per[i]; p_sw_rl[i] <= 1'b0; end
          else p_sw_div[i] <= p_sw_div[i] - 3'd1;
        end
      end
    end
  end
  wire [3:0] env0 = p_const[0] ? p_vol[0] : p_edec[0];
  wire [3:0] env1 = p_const[1] ? p_vol[1] : p_edec[1];
  wire mute0 = (p_len[0] == 0) || (p_per[0] < 11'd8) || (tgt[0] > 12'h7FF) || !duty_bit(p_duty[0], p_pos[0]);
  wire mute1 = (p_len[1] == 0) || (p_per[1] < 11'd8) || (tgt[1] > 12'h7FF) || !duty_bit(p_duty[1], p_pos[1]);
  wire [3:0] pulse0 = mute0 ? 4'd0 : env0;
  wire [3:0] pulse1 = mute1 ? 4'd0 : env1;

  // ---- triangulo.  FONTE: APU_Triangle ---------------------------------------------------------------------------------------------------------------
  reg        t_ctl, t_rl; reg [6:0] t_lin_rv, t_lin; reg [10:0] t_per, t_tim; reg [4:0] t_seq; reg [7:0] t_len;
  always @(posedge clk) begin
    if (rst) begin t_ctl <= 0; t_rl <= 0; t_lin_rv <= 0; t_lin <= 0; t_per <= 0; t_tim <= 0; t_seq <= 0; t_len <= 0; end
    else if (ce) begin
      if (w) case (a)
        5'h08: begin t_ctl <= d[7]; t_lin_rv <= d[6:0]; end
        5'h0A: t_per[7:0] <= d;
        5'h0B: begin t_per[10:8] <= d[2:0]; if (en[2]) t_len <= len_tab(d[7:3]); t_rl <= 1'b1; end
        default: ;
      endcase
      if (w && a == 5'h15 && !d[2]) t_len <= 8'd0;
      // timer a cada ciclo de CPU; o sequenciador anda se comprimento e contador linear sao nao nulos
      if (t_tim == 11'd0) begin t_tim <= t_per; if (t_len != 0 && t_lin != 0) t_seq <= t_seq + 5'd1; end
      else t_tim <= t_tim - 11'd1;
      if (qclk) begin
        if (t_rl) t_lin <= t_lin_rv; else if (t_lin != 0) t_lin <= t_lin - 7'd1;
        if (!t_ctl) t_rl <= 1'b0;
      end
      if (hclk && !t_ctl && t_len != 0) t_len <= t_len - 8'd1;
    end
  end
  wire [3:0] tri_out = t_seq[4] ? (t_seq[3:0]) : ~t_seq[3:0];   // 15,14,..,0,0,1,..,15

  // ---- ruido.  FONTE: APU_Noise -------------------------------------------------------------------------------------------------------------------------
  reg        n_halt, n_const, n_mode, n_estart; reg [3:0] n_vol, n_ediv, n_edec; reg [11:0] n_per, n_tim; reg [14:0] n_sr; reg [7:0] n_len;
  wire n_fb = n_sr[0] ^ (n_mode ? n_sr[6] : n_sr[1]);
  always @(posedge clk) begin
    if (rst) begin n_halt <= 0; n_const <= 0; n_mode <= 0; n_estart <= 0; n_vol <= 0; n_ediv <= 0; n_edec <= 0; n_per <= 12'd4; n_tim <= 12'd4; n_sr <= 15'd1; n_len <= 0; end
    else if (ce) begin
      if (w) case (a)
        5'h0C: begin n_halt <= d[5]; n_const <= d[4]; n_vol <= d[3:0]; end
        5'h0E: begin n_mode <= d[7]; n_per <= noise_tab(d[3:0]); end
        5'h0F: begin if (en[3]) n_len <= len_tab(d[7:3]); n_estart <= 1'b1; end
        default: ;
      endcase
      if (w && a == 5'h15 && !d[3]) n_len <= 8'd0;
      if (n_tim == 12'd1 || n_tim == 12'd0) begin n_tim <= n_per; n_sr <= {n_fb, n_sr[14:1]}; end else n_tim <= n_tim - 12'd1;
      if (qclk) begin
        if (!n_estart) begin
          if (n_ediv == 4'd0) begin
            n_ediv <= n_vol;
            if (n_edec != 4'd0) n_edec <= n_edec - 4'd1; else if (n_halt) n_edec <= 4'd15;
          end else n_ediv <= n_ediv - 4'd1;
        end else begin n_estart <= 1'b0; n_edec <= 4'd15; n_ediv <= n_vol; end
      end
      if (hclk && !n_halt && n_len != 0) n_len <= n_len - 8'd1;
    end
  end
  wire [3:0] noise_out = (n_len == 0 || n_sr[0]) ? 4'd0 : (n_const ? n_vol : n_edec);

  // ---- DMC.  FONTE: APU_DMC -----------------------------------------------------------------------------------------------------------------------------
  wire dmc_en_eff = 1'b1;
  reg        d_irq_en, d_loop, d_irq; reg [8:0] d_rate, d_tim; reg [6:0] d_out; reg [7:0] d_sa, d_sl; reg [15:0] d_addr; reg [12:0] d_rem;
  reg [7:0]  d_shift, d_buf; reg d_bufe, d_sil; reg [2:0] d_bits; reg d_pend;
  assign dmc_req  = d_pend;
  assign dmc_addr = d_addr;
  always @(posedge clk) begin
    if (rst) begin d_irq_en <= 0; d_loop <= 0; d_irq <= 0; d_rate <= 9'd428; d_tim <= 9'd428; d_out <= 0; d_sa <= 0; d_sl <= 0; d_addr <= 16'hC000; d_rem <= 0; d_shift <= 0; d_buf <= 0; d_bufe <= 1; d_sil <= 1; d_bits <= 0; d_pend <= 0; dmc_en <= 0; end
    else if (ce) begin
      if (w) case (a)
        5'h10: begin d_irq_en <= d[7]; d_loop <= d[6]; d_rate <= dmc_tab(d[3:0]); if (!d[7]) d_irq <= 1'b0; end
        5'h11: d_out <= d[6:0];
        5'h12: d_sa <= d;
        5'h13: d_sl <= d;
        5'h15: begin
          dmc_en <= d[4]; d_irq <= 1'b0;
          if (!d[4]) d_rem <= 13'd0;
          else if (d_rem == 0) begin d_addr <= {2'b11, d_sa, 6'b000000}; d_rem <= {d_sl, 4'b0000} + 13'd1; end
        end
        default: ;
      endcase
      // saida: timer em ciclos de CPU
      if (d_tim == 9'd0 || d_tim == 9'd1) begin
        d_tim <= d_rate;
        if (!d_sil) begin
          if (d_shift[0]) begin if (d_out < 7'd126) d_out <= d_out + 7'd2; end
          else begin if (d_out > 7'd1) d_out <= d_out - 7'd2; end
          d_shift <= {1'b0, d_shift[7:1]};
        end
        d_bits <= d_bits - 3'd1;
        if (d_bits == 3'd0) begin                    // 8 bits consumidos
          if (d_bufe) d_sil <= 1'b1;
          else begin d_sil <= 1'b0; d_shift <= d_buf; d_bufe <= 1'b1; end
        end
      end else d_tim <= d_tim - 9'd1;
      // leitor de memoria: pede um byte quando o buffer esta' vazio e ha' bytes restantes
      if (d_bufe && d_rem != 0 && dmc_en_eff) d_pend <= 1'b1;
      if (dmc_ack) begin
        d_pend <= 1'b0; d_buf <= dmc_data; d_bufe <= 1'b0; d_addr <= {1'b1, d_addr[14:0] + 15'd1};
        if (d_rem == 13'd1) begin
          if (d_loop) begin d_addr <= {2'b11, d_sa, 6'b000000}; d_rem <= {d_sl, 4'b0000} + 13'd1; end
          else begin d_rem <= 13'd0; if (d_irq_en) d_irq <= 1'b1; end
        end else d_rem <= d_rem - 13'd1;
      end
    end
  end

  // ---- $4015 e IRQ.  FONTE: APU (registrador $4015) -----------------------------------------------------------------------------------------------------
  always @(posedge clk) if (rst) en <= 4'd0; else if (ce && w && a == 5'h15) en <= d[3:0];
  assign status = {d_irq, fc_irq, 1'b0, (d_rem != 0), (n_len != 0), (t_len != 0), (p_len[1] != 0), (p_len[0] != 0)};
  assign irq = fc_irq | d_irq;

  // ---- mixer.  FONTE: APU_Mixer: pulse_out = tabela[pulso1+pulso2] (95,52/(8128/n+100)); tnd_out = tabela[3*tri + 2*ruido + dmc] (163,67/(24329/n+100)) -----------
  (* ram_style = "block" *) reg [15:0] pulse_rom [0:31];
  (* ram_style = "block" *) reg [15:0] tnd_rom   [0:255];
  initial begin $readmemh(PULSE_HEX, pulse_rom); $readmemh(TND_HEX, tnd_rom); end
  wire [4:0] pidx = {1'b0, pulse0} + {1'b0, pulse1};
  wire [7:0] tidx = {tri_out, 1'b0} + {2'b0, tri_out} + {3'b0, noise_out, 1'b0} + {1'b0, d_out};   // 3*tri + 2*noise + dmc (max 202)
  reg [15:0] pv, tv;
  always @(posedge clk) begin pv <= pulse_rom[pidx]; tv <= tnd_rom[tidx]; end
  assign mix_u16 = pv + tv;
  assign sample = $signed({1'b0, mix_u16[15:1]}) - 16'sd16384;
endmodule
