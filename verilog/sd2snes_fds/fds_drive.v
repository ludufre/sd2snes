// SPDX-License-Identifier: GPL-2.0-only
// Creditos: base sd2snes (ikari / mrehkopf); base brasileira e firmware sd2snes v1.11.2-br (ludufre); referencia tecnica: NESdev wiki; AndinhoNFS / STorm.
// Projeto: AndinhoNFS - STorm FDS (GPL-2.0-only)
//
// fds_drive.v -- drive do FDS sobre lados "esticados" (tools/fds_disco.c) na PSRAM: leitura (cliente 3 do nes_mem), gravacao (fila de escrita do tradutor,
// pelo nes_sys), fim do lado, protecao contra gravacao, troca de lado e "carimbo de disco sujo".
// TUDO anda no pulso `ce` (1 ciclo de CPU): fica dentro de snes_nes/sys, grupo "nes_slow" do ucf.extra.  Nenhum flip-flop daqui muda fora de `ce`.
// (A unica parte que anda a cada clk e' o pedido de escrita no nes_sys, wx_d*, como o wx_* da RAM: grupo nes_xl.)
//
// FONTES
//   NESdev "Family Computer Disk System" (19/11/2026): um byte a cada 1.792 ciclos do relogio mestre = 149 1/3 ciclos de CPU; no modo leitura o sinal de byte so'
//     anda com $4025 bits 6 e 5 em 1 e o motor ligado; no modo gravacao, com os bits 6 e 5 em 1; $4025 bit 6 = "CRC Enabled (0: disable/reset, 1: enable)";
//     bit 4 = "CRC Transfer Control (1: transfer CRC value)"; bit 2 = "Transfer Mode (0: write; 1: read)"; $4024 = "the next 8-bit quantity to load into the
//     shift register"; $4032 bit 1 (pronto) "is set to 1 when the head reaches the end of the disk, and cleared once it returns to the beginning";
//     $4030 bit 6 = fim da cabeca; $4032 bit 2 = "Write protected or disk ejected"; bit 0 = disco.
//     FIM DO LADO (marco 3, decisao do Andre: seguir a NESdev): "The byte transfer flag and IRQ can still be set/asserted past the end of a disk side"
//     ("The FDS BIOS relies on this for detecting truncated disk files").
//   NESdev "FDS disk format": lacuna de zeros terminada num bit 1 (o byte $80 do lado esticado); CRC-16/KERMIT com o bit 1 da marca no calculo.
//   Desmontagem da BIOS (nossa, tools/desmonta6502.py; docs/R1_RELATORIO.md e docs/MARCO3_RELATORIO.md):
//     * partida: $4025 com o motor parado e a varredura em 0 ($26), depois varredura ($27) e motor ($25); espera $4032 bit 1 = 0;
//     * leitura de bloco: liga o bit 6 dentro da lacuna; o 1o byte recebido e' o CODIGO do bloco -> REGRA DA MARCA: o drive procura o $80 e entrega so' o que vem depois;
//     * gravacao de bloco ($E6B0): $4025 sem os bits 7, 6, 4 e 2 (modo gravacao, CRC desligado), espera 10 ms, $4024 = $00, liga o bit 6, depois liga o bit 7 (IRQ):
//       a cada IRQ o tratador ($E1C7) le $4031 e poe o proximo byte em $4024 ($80, codigo, dados...); depois do ultimo byte liga o bit 4 (o CHIP grava o CRC),
//       espera ~6 bytes ($E73E), confere $4032 bit 1 (erro $30) e volta ao modo leitura com o bit 6 em 0 ($E74C).
// MODELO DA GRAVACAO (escolhas nossas, coerentes com a desmontagem):
//   * no modo gravacao, com o motor girando dentro do lado, cada byte que passa pela cabeca e' GRAVADO na posicao: $00 com o bit 6 em 0 (lacuna); com o bit 6 em 1,
//     o byte de $4024 tomado neste instante; com os bits 6 e 4 em 1, os 2 bytes do CRC (baixo primeiro, como tools/fds_disco.c) e depois $00;
//   * o CRC (KERMIT, inicial 0) soma todo byte tomado de $4024 com o bit 6 ligado; o $00 inicial nao muda o CRC, entao CRC = KERMIT($80 + bloco), o mesmo do esticar;
//   * o sinal de byte anda como na leitura (bits 6 e 5); com a protecao ligada nada e' gravado (o sinal continua) -- a BIOS recusa antes (erro $03, $4032 bit 2);
//   * depois do fim do lado nada e' gravado (a BIOS confere $4030 bit 6 / $4032 bit 1: erros $29 / $30).
// FIM DO LADO (etapa 2): passado o ultimo byte o drive fica em FIM: pronto = 1, fim da cabeca = 1, e os bytes continuam no mesmo ritmo, com dado $00 (a lacuna
//   "continua"); com a regra da marca ligada (procurando o $80) nenhum byte chega.  So' sai do FIM quando o programa religa (varredura/motor).
// TROCA DE LADO / EJETAR (etapa 5): entradas ins_req (disco inserido) e lado_req (lado pedido), do registrador 8 do top.  Disco dentro e pedido diferente (tirar,
//   ou outro lado) -> o disco SAI: "sem disco" ($4032 bits 0 e 2 = 1, motor parado) por pelo menos T_FORA ciclos; depois disso, com ins_req = 1, entra o lado pedido.
//   T_FORA = 2^21 ciclos de CPU = 1,17 s: ESCOLHA NOSSA (a NESdev e a desmontagem da BIOS nao dao tempo minimo; os lacos de espera de troca leem $4032 uma vez por
//   quadro, ver docs/MARCO3_RELATORIO.md).  Na partida (reset do console) o estado pedido ja' vale, sem espera.
// CARIMBO DE DISCO SUJO: uma palavra na imagem em CARIMBO_A (fora da BIOS e dos lados): byte baixo = lados gravados (bit n = lado n), byte alto = gravacoes
//   (rajadas de escrita concluidas, modulo 256).  O core e' o UNICO escritor: grava a palavra inteira ao fim de cada rajada (quando sai do modo gravacao), pela
//   mesma fila, DEPOIS dos bytes da rajada.  O firmware zera a palavra antes de ligar o core e so' a le (docs/PROPOSTA_FIRMWARE.md).
`timescale 1ns / 1ps

module fds_drive #(
  parameter [19:0] DISCO_BASE = 20'h10000,   // inicio do lado 0 esticado na imagem (BIOS em 0x00000, RAM em 0xC6000); lado n em DISCO_BASE + n * $14000
  parameter [16:0] LADO_TAM   = 17'd81920,   // FDS_ESTICADO (tools/fds_disco.h)
  parameter [15:0] PARTIDA    = 16'd29781,   // ciclos de CPU de um quadro NTSC (escolha nossa: 1 quadro)
  parameter [19:0] CARIMBO_A  = 20'h0FFF0,   // palavra do carimbo (par)
  parameter        T_FORA_LOG = 21           // tempo minimo "sem disco" = 2^T_FORA_LOG ciclos (16 bits de contador + prescala)
) (
  input             clk,
  input             rst,
  input             ce,
  input      [7:0]  ctl,          // $4025 (fds_regs; com a E/S de disco desligada = $06)
  input      [7:0]  wdata,        // $4024 (fds_regs)
  input             ins_req,      // registrador 8 bit 0: disco inserido (pedido)
  input      [1:0]  lado_req,     // registrador 8 bits 2:1: lado pedido
  input             wprot_in,     // registrador 8 bit 3: protegido contra gravacao
  // leitura (nes_mem, porta 3): endereco na imagem; o dado vale com dk_ok
  output     [19:0] dk_a,
  output            dk_en,
  input      [7:0]  dk_d,
  input             dk_ok,
  // gravacao (nes_sys -> fila de escrita do nes_mem): pulso de 1 ce; endereco na imagem; dw_w = palavra
  output reg        dw_req,
  output reg [19:0] dw_a,
  output reg [15:0] dw_d,
  output reg        dw_w,
  input             dw_busy,      // o pedido anterior ainda nao entrou na fila
  // para fds_regs
  output reg        byte_tick,    // pulso de 1 ce: byte transferido
  output reg [7:0]  byte_d,
  output            ready_n,
  output            end_head,
  output            disk_in,      // disco dentro (efetivo)
  output            wprot,        // protegido (efetivo)
  // diagnostico (bancada)
  output reg [1:0]  estado,
  output reg [16:0] pos,
  output reg [15:0] atrasos,      // bytes em que o dado da PSRAM nao estava pronto no ciclo certo (esperado 0)
  output reg [7:0]  perdas,       // escritas descartadas porque a anterior ainda esperava a fila (esperado 0)
  output reg [1:0]  lado_at,      // lado dentro
  output reg [3:0]  sujo,         // lados gravados
  output reg [7:0]  ngrav         // rajadas de gravacao concluidas
);
  localparam [1:0] PARADO = 2'd0, PARTINDO = 2'd1, GIRANDO = 2'd2, FIM = 2'd3;
  reg  dentro, prot;
  assign disk_in = dentro;
  assign wprot   = prot | ~dentro;
  wire run = dentro & ctl[0] & ~ctl[1];           // varredura ligada e motor ligado
  reg  run_q, sinc;
  reg  [15:0] cont;                                // partida: ciclos; girando: ciclos dentro do byte; fora: tempo sem disco (com a prescala)
  reg  [4:0]  pre;                                 // prescala do tempo sem disco
  reg         fora_ok;                             // ja' passou T_FORA desde que o disco saiu
  reg  [1:0]  fase;                                // 149, 149, 150 ciclos (448 = 3 x 149 1/3)
  wire [15:0] periodo = (fase == 2'd2) ? 16'd150 : 16'd149;
  reg  [19:0] base;                                // DISCO_BASE + lado_at * $14000 (registrado na entrada do disco)
  assign ready_n  = (estado != GIRANDO);
  assign end_head = (estado == FIM);
  assign dk_en    = (estado == GIRANDO);
  assign dk_a     = base + {3'd0, pos};
  wire ler = ctl[2];                                // 1 = leitura, 0 = gravacao
  wire transf = ctl[6] & ctl[5];                    // FONTE: o sinal de byte so' anda com os bits 6 e 5 em 1
  // CRC-16/KERMIT bit a bit (8 ce por byte; ha' 149 entre bytes)
  reg  [15:0] crc; reg [7:0] crc_sh; reg [3:0] crc_n; reg [1:0] ncrc;
  reg         rajada;                              // houve escrita desde que entrou no modo gravacao (falta o carimbo)
  wire [7:0]  crc_byte = (ncrc == 2'd0) ? crc[7:0] : (ncrc == 2'd1) ? crc[15:8] : 8'h00;
  wire [7:0]  wb = !ctl[6] ? 8'h00 : ctl[4] ? crc_byte : wdata;     // byte gravado neste instante (modo gravacao)
  wire [19:0] base_req = DISCO_BASE + {lado_req, 16'h0000} + {2'b00, lado_req, 14'h0000};   // lado * $14000 = lado * $10000 + lado * $4000

  always @(posedge clk) begin
    if (rst) begin
      estado <= PARADO; pos <= 17'd0; cont <= 16'd0; fase <= 2'd0; run_q <= 1'b0; sinc <= 1'b0; byte_tick <= 1'b0; byte_d <= 8'h00; atrasos <= 16'd0;
      // partida: o estado pedido ja' vale (sem espera), como no marco 2
      dentro <= ins_req; lado_at <= lado_req; base <= base_req; prot <= wprot_in; pre <= 5'd0; fora_ok <= 1'b1;
      dw_req <= 1'b0; dw_a <= 20'd0; dw_d <= 16'd0; dw_w <= 1'b0; perdas <= 8'd0; sujo <= 4'd0; ngrav <= 8'd0;
      crc <= 16'd0; crc_sh <= 8'd0; crc_n <= 4'd0; ncrc <= 2'd0; rajada <= 1'b0;
    end else if (ce) begin
      byte_tick <= 1'b0;
      dw_req <= 1'b0;
      run_q <= run;
      prot <= wprot_in;
      if (!ctl[6]) sinc <= 1'b0;                    // bit 6 em 0: volta a procurar a marca no proximo bloco
      // ---- CRC: um passo por ce; bit 6 em 0 zera ----
      if (!ctl[6]) begin crc <= 16'd0; crc_n <= 4'd0; ncrc <= 2'd0; end
      else if (crc_n != 4'd0) begin
        crc <= (crc[0] ^ crc_sh[0]) ? ((crc >> 1) ^ 16'h8408) : (crc >> 1);
        crc_sh <= crc_sh >> 1; crc_n <= crc_n - 4'd1;
      end
      // ---- carimbo: ao sair do modo gravacao depois de uma rajada (a palavra vai DEPOIS dos bytes da rajada, pela mesma fila) ----
      if (rajada && ler && !dw_busy) begin
        rajada <= 1'b0; sujo <= sujo | (4'd1 << lado_at); ngrav <= ngrav + 8'd1;
        dw_req <= 1'b1; dw_a <= CARIMBO_A; dw_d <= {ngrav + 8'd1, 4'd0, sujo | (4'd1 << lado_at)}; dw_w <= 1'b1;
      end
      // ---- motor e cabeca ----
      if (!run) begin
        estado <= PARADO; pos <= 17'd0; sinc <= 1'b0;
      end else case (estado)
        PARADO: if (!run_q) begin estado <= PARTINDO; cont <= 16'd0; end          // religou: motor partindo
        PARTINDO: if (cont == PARTIDA - 16'd1) begin estado <= GIRANDO; pos <= 17'd0; cont <= 16'd0; fase <= 2'd0; sinc <= 1'b0; end
                  else cont <= cont + 16'd1;
        default: begin                                                            // GIRANDO ou FIM (depois do fim: mesmo ritmo, dado $00)
          if (cont < periodo - 16'd1) cont <= cont + 16'd1;
          else if (estado == GIRANDO && !dk_ok) begin if (atrasos != 16'hFFFF) atrasos <= atrasos + 16'd1; end   // dado ainda nao chegou: espera 1 ciclo (contado)
          else begin
            // um byte passou pela cabeca (no FIM: um byte "alem do fim")
            cont <= 16'd0; fase <= (fase == 2'd2) ? 2'd0 : fase + 2'd1;
            if (ler) begin
              if (ctl[6] && !sinc) begin if (estado == GIRANDO && dk_d == 8'h80) sinc <= 1'b1; end      // REGRA DA MARCA: procura o $80; ele nao e' entregue
              else if (ctl[6] && transf) begin byte_tick <= 1'b1; byte_d <= (estado == GIRANDO) ? dk_d : 8'h00; end
            end else begin
              if (transf) begin byte_tick <= 1'b1; byte_d <= 8'h00; end
              if (ctl[6] && !ctl[4]) begin crc_sh <= wb; crc_n <= 4'd8; end              // byte de $4024 tomado: entra no CRC
              if (ctl[6] && ctl[4] && ncrc != 2'd2) ncrc <= ncrc + 2'd1;              // bytes do CRC
              if (estado == GIRANDO && !wprot) begin                                     // grava (dentro do lado e sem protecao)
                if (dw_busy) begin if (perdas != 8'hFF) perdas <= perdas + 8'd1; end
                else begin dw_req <= 1'b1; dw_a <= dk_a; dw_d <= {8'h00, wb}; dw_w <= 1'b0; rajada <= 1'b1; end
              end
            end
            if (estado == GIRANDO) begin
              if (pos == LADO_TAM - 17'd1) begin estado <= FIM; pos <= LADO_TAM; end    // passou do ultimo byte: FIM (pronto = 1, fim da cabeca = 1); os bytes continuam
              else pos <= pos + 17'd1;
            end
          end
        end
      endcase
      // ---- disco: sai / entra (DEPOIS do motor: no ce em que sai, o contador `cont` passa a ser o tempo sem disco) ----
      if (dentro && (!ins_req || lado_req != lado_at)) begin
        dentro <= 1'b0; fora_ok <= 1'b0; cont <= 16'd0; pre <= 5'd0;
      end else if (!dentro) begin
        if (!fora_ok) begin
          pre <= pre + 5'd1;
          if (pre == 5'd31) begin cont <= cont + 16'd1; if (cont == {(T_FORA_LOG - 5){1'b1}}) fora_ok <= 1'b1; end
        end else if (ins_req) begin dentro <= 1'b1; lado_at <= lado_req; base <= base_req; end
      end
    end
  end
endmodule
